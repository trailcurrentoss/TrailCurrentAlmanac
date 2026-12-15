// TrailCurrent Almanac — e-paper status dashboard.
//
// Every refresh is one pass through app_main(), followed by deep sleep:
//
//   1. On a power-on or reset (not a wake from deep sleep), import
//      /sdcard/almanac.conf into NVS if a card is present.
//   2. Load settings from NVS.
//   3. If WiFi and the broker are configured: join WiFi, collect readings
//      from TrailCurrent over MQTT, set the clock from GPS time.
//   4. Keep the campground map Headwaters sent (in flash, so it survives
//      power cuts and shows while offline), render the dashboard and run a
//      full e-paper refresh.
//   5. Deep sleep until the next refresh (refresh_minutes after this one
//      started). Without settings the board sleeps until it is reset.
//
// Readings live in RTC memory, which survives deep sleep but not a power
// cut, so the panel can show the last known values marked as not updated
// when a refresh fails.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "campmap.h"
#include "config.h"
#include "dashboard.h"
#include "driver/usb_serial_jtag.h"
#include "epd.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gfx.h"
#include "map_store.h"
#include "net.h"
#include "nvs_flash.h"
#include "presenter.h"
#include "readings.h"
#include "sdcard.h"
#include "timezones.h"

static const char *TAG = "almanac";

_Static_assert(DASHBOARD_WIDTH == EPD_WIDTH && DASHBOARD_HEIGHT == EPD_HEIGHT,
               "dashboard and panel sizes differ");

// Never sleep less than this, so a slow refresh cannot turn into a tight
// loop that keeps the radio and panel busy.
#define MIN_SLEEP_SECONDS 30

#define RTC_MAGIC 0x414c4d33u  // "ALM3"; change when rtc_state_t changes

typedef struct {
    uint32_t magic;
    uint32_t cycle;           // refreshes since power-on
    uint32_t ever_expected;   // groups seen since power-on (wait for these)
    bool gps_time_seen;       // GPS time has arrived since power-on
    bool map_seen;            // a campground map has arrived since power-on
    char tz_posix[64];        // last timezone from Headwaters, as POSIX
    readings_t readings;
} rtc_state_t;

RTC_DATA_ATTR static rtc_state_t s_rtc;

// A short log of each refresh, kept in RTC memory that survives deep sleep
// and crash/watchdog/brownout resets. The next wake prints it, so a refresh
// can be diagnosed even when its own USB log was lost. Each refresh's lines
// are also appended to the log on the SD card just before deep sleep; a
// refresh that never got that far is written at the next boot instead.
#define TRACE_MAGIC 0x54524332u  // "TRC2"; change when trace_t changes
#define TRACE_LINES 32
#define TRACE_LEN 64
typedef struct {
    uint32_t magic;
    uint32_t count;
    uint32_t refresh_start;  // index of this refresh's first line
    bool logged;             // this refresh's lines are on the SD card
    char line[TRACE_LINES][TRACE_LEN];
} trace_t;
RTC_NOINIT_ATTR static trace_t s_trace;

static void step(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void step(const char *fmt, ...)
{
    if (s_trace.magic != TRACE_MAGIC) {
        s_trace.magic = TRACE_MAGIC;
        s_trace.count = 0;
        s_trace.refresh_start = 0;
        s_trace.logged = false;
    }
    char text[TRACE_LEN - 10];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    snprintf(s_trace.line[s_trace.count % TRACE_LINES], TRACE_LEN, "%6lu %s",
             (unsigned long)esp_log_timestamp(), text);
    s_trace.count++;
    ESP_LOGI(TAG, "step: %s", text);
}

// Print the trace of the previous refreshes (it keeps the last TRACE_LINES
// lines across boots).
static void trace_report(void)
{
    if (s_trace.magic == TRACE_MAGIC && s_trace.count > 0) {
        const uint32_t n = s_trace.count;
        const uint32_t first = n > TRACE_LINES ? n - TRACE_LINES : 0;
        ESP_LOGW(TAG, "trace of previous refreshes:");
        for (uint32_t i = first; i < n; ++i) {
            ESP_LOGW(TAG, "  %s", s_trace.line[i % TRACE_LINES]);
        }
    } else {
        s_trace.magic = TRACE_MAGIC;
        s_trace.count = 0;
        s_trace.refresh_start = 0;
        s_trace.logged = true;  // nothing to write
    }
}

// Append the current refresh's trace lines to the SD card log.
static void trace_write_sd(const char *what)
{
    const uint32_t n = s_trace.count;
    uint32_t first = s_trace.refresh_start;
    if (first > n || n - first > TRACE_LINES) {
        first = n > TRACE_LINES ? n - TRACE_LINES : 0;  // overwritten
    }
    const char *lines[TRACE_LINES];
    size_t count = 0;
    for (uint32_t i = first; i < n; ++i) {
        lines[count++] = s_trace.line[i % TRACE_LINES];
    }

    char when[40];
    const time_t now = time(NULL);
    if (now >= PRESENTER_CLOCK_VALID_AFTER) {
        struct tm tm;
        localtime_r(&now, &tm);
        strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S %Z", &tm);
    } else {
        strlcpy(when, "clock not set", sizeof(when));
    }
    char header[120];
    snprintf(header, sizeof(header), "=== refresh %lu, %s: %s",
             (unsigned long)s_rtc.cycle, when, what);
    if (sdcard_log_append(header, lines, count)) {
        s_trace.logged = true;
    }
}

// On a power-on or reset with a computer on the USB port, print the end of
// the SD card log, so recent refreshes (including ones on battery) can be
// read by plugging in and pressing reset. The port re-enumerates at every
// reset and anything printed before the host reopens it is lost, so wait
// first. The connection check assumes a host until it has seen none for a
// few ticks, which the wait also covers.
#define USB_HOST_WAIT_MS 2500
static void print_log_if_usb_host(void)
{
    vTaskDelay(pdMS_TO_TICKS(USB_HOST_WAIT_MS));
    if (usb_serial_jtag_is_connected()) {
        sdcard_log_print_tail(6 * 1024);
    }
}

static void init_nvs(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
        err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS partition needs erasing (%s); settings are lost",
                 esp_err_to_name(err));
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

static void apply_timezone(const almanac_config_t *cfg)
{
    const char *tz = NULL;
    if (cfg->timezone[0]) {
        tz = timezone_resolve(cfg->timezone);
    }
    if (tz == NULL && s_rtc.tz_posix[0]) {
        tz = s_rtc.tz_posix;
    }
    setenv("TZ", tz ? tz : "UTC0", 1);
    tzset();
}

// Set the system clock from GPS time and move every stored timestamp by the
// same amount, so reading ages stay right across the jump.
static void apply_gps_time(const net_result_t *net, int64_t *cycle_start)
{
    if (!net->gps_time_valid) {
        return;
    }
    const int64_t utc =
        net->gps_utc + (esp_timer_get_time() - net->gps_rx_us) / 1000000;
    const int64_t delta = utc - (int64_t)time(NULL);
    if (llabs(delta) < 2) {
        return;
    }
    const struct timeval tv = {.tv_sec = (time_t)utc, .tv_usec = 0};
    settimeofday(&tv, NULL);
    readings_shift_time(&s_rtc.readings, delta);
    *cycle_start += delta;
    ESP_LOGI(TAG, "clock set from GPS (moved %lld s)", (long long)delta);
}

// Which map panel to show for the stored message (if any).
static campmap_view_t map_view_for(bool have_map, const campmap_t *map)
{
    if (!have_map) {
        return CAMPMAP_VIEW_WAITING;
    }
    switch (map->status) {
    case CAMPMAP_MAP:
        return CAMPMAP_VIEW_MAP;
    case CAMPMAP_NO_DATA:
        return CAMPMAP_VIEW_NO_DATA;
    case CAMPMAP_NONE_NEARBY:
    default:
        return CAMPMAP_VIEW_NONE_NEARBY;
    }
}

// Replace the shown map with a newly received one if it is valid, and store
// it. Takes ownership of `data`.
static void accept_map(uint8_t *data, size_t len, uint8_t **map_data,
                       campmap_t *map, bool *have_map)
{
    campmap_t parsed;
    if (!campmap_parse(data, len, &parsed)) {
        ESP_LOGW(TAG, "campground map from Headwaters is malformed (%u "
                      "bytes); keeping the stored one",
                 (unsigned)len);
        free(data);
        return;
    }
    if (!*have_map || map->id != parsed.id || map->status != parsed.status) {
        ESP_LOGI(TAG, "campground map: %s",
                 parsed.status == CAMPMAP_MAP       ? parsed.name
                 : parsed.status == CAMPMAP_NO_DATA ? "(bundle has no data)"
                                                     : "(none nearby)");
    }
    map_store_save(data, len);
    free(*map_data);
    *map_data = data;
    *map = parsed;
    *have_map = true;
}

static void show(const dashboard_model_t *model)
{
    uint8_t *framebuffer =
        heap_caps_malloc(EPD_FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (framebuffer == NULL) {
        ESP_LOGE(TAG, "no memory for %d-byte framebuffer", EPD_FRAME_BYTES);
        return;
    }
    gfx_t g;
    gfx_init(&g, framebuffer, EPD_WIDTH, EPD_HEIGHT);
    const int64_t t0 = esp_timer_get_time();
    step("render, free internal %u PSRAM %u",
         (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
         (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    dashboard_render(&g, model);
    step("rendered in %lld ms", (esp_timer_get_time() - t0) / 1000);
    ESP_LOGI(TAG, "dashboard rendered in %lld ms; updating panel",
             (esp_timer_get_time() - t0) / 1000);

    step("panel init");
    esp_err_t err = epd_init();
    step("panel init: %s", esp_err_to_name(err));
    if (err == ESP_OK) {
        const int64_t t1 = esp_timer_get_time();
        err = epd_display(framebuffer, EPD_FRAME_BYTES);
        step("panel refresh: %s after %lld ms", esp_err_to_name(err),
             (esp_timer_get_time() - t1) / 1000);
    }
    if (err == ESP_OK) {
        err = epd_sleep();
        step("panel sleep: %s", esp_err_to_name(err));
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "panel update failed: %s", esp_err_to_name(err));
    }
    heap_caps_free(framebuffer);
}

// Deep sleep, after letting the USB console send what is still buffered;
// without the pause the last log lines of every refresh are lost.
static void deep_sleep(void)
{
    step("deep sleep");
    trace_write_sd("finished");
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_deep_sleep_start();
}

void app_main(void)
{
    const esp_sleep_wakeup_cause_t wake = esp_sleep_get_wakeup_cause();
    const bool timer_wake = wake == ESP_SLEEP_WAKEUP_TIMER;
    if (s_rtc.magic != RTC_MAGIC) {
        memset(&s_rtc, 0, sizeof(s_rtc));
        s_rtc.magic = RTC_MAGIC;
    }
    trace_report();
    // A refresh that crashed, browned out or lost power before deep sleep
    // never wrote its lines to the card; this boot's reset reason says why.
    if (!s_trace.logged && s_trace.count > s_trace.refresh_start) {
        char what[64];
        snprintf(what, sizeof(what),
                 "DID NOT FINISH (next boot's reset reason %d)",
                 (int)esp_reset_reason());
        trace_write_sd(what);
    }
    s_rtc.cycle++;
    s_trace.refresh_start = s_trace.count;
    s_trace.logged = false;
    if (!timer_wake) {
        print_log_if_usb_host();
    }
    step("=== boot: %s, reset reason %d",
         timer_wake ? "timer wake" : "reset", (int)esp_reset_reason());
    ESP_LOGI(TAG, "TrailCurrent Almanac: refresh %lu (%s)",
             (unsigned long)s_rtc.cycle,
             timer_wake ? "timer wake" : "power-on / reset");

    init_nvs();
    if (!timer_wake) {
        step("sd import");
        config_import_sd();
    }
    // The larger structs are static to keep them off the main task's stack,
    // which WiFi and TLS start-up need most of.
    static almanac_config_t cfg;
    config_load(&cfg);
    apply_timezone(&cfg);

    // The last campground map, from flash.
    uint8_t *map_data = NULL;
    size_t map_len = 0;
    static campmap_t map;
    bool have_map = map_store_load(&map_data, &map_len) &&
                    campmap_parse(map_data, map_len, &map);

    int64_t cycle_start = time(NULL);
    const int64_t refresh_s = (int64_t)cfg.refresh_minutes * 60;
    presenter_link_t link = LINK_NOT_CONFIGURED;

    if (config_is_complete(&cfg)) {
        // Wait for whatever has turned up since power-on; on the first
        // refresh that is unknown, so listen for everything.
        // GPS time is only worth waiting for while the clock is unset; once
        // set, the RTC carries it across deep sleep and any GPS time that
        // arrives anyway corrects drift.
        uint32_t wait_for = s_rtc.ever_expected;
        bool wait_for_time = s_rtc.gps_time_seen &&
                             time(NULL) < PRESENTER_CLOCK_VALID_AFTER;
        if (wait_for == 0) {
            wait_for = RD_ALL_GROUPS;
            wait_for_time = true;
        }

        // The map is retained, so once Headwaters has sent one it arrives
        // on every connect; until then don't hold the radio on for it.
        const bool wait_for_map = s_rtc.map_seen || s_rtc.ever_expected == 0;

        step("network");
        static net_result_t net;
        net_fetch(&cfg, &s_rtc.readings, s_rtc.cycle, wait_for, wait_for_time,
                  wait_for_map, &net);
        step("wifi: %lu ms, %s, %u disc, reason %u, rssi %d",
             (unsigned long)net.wifi_ms, net.wifi_associated ? "assoc" : "no assoc",
             net.wifi_disconnects, net.wifi_last_reason, net.wifi_rssi);
        step("fetch: link %d, groups 0x%02lx, map %u B", (int)net.link,
             (unsigned long)net.groups, (unsigned)net.map_len);
        link = net.link;
        s_rtc.ever_expected |= net.groups;
        s_rtc.gps_time_seen |= net.gps_time_valid;
        if (net.map_data != NULL) {
            s_rtc.map_seen = true;
            accept_map(net.map_data, net.map_len, &map_data, &map, &have_map);
        }

        apply_gps_time(&net, &cycle_start);
        if (net.timezone[0]) {
            const char *posix = timezone_posix_for_iana(net.timezone);
            if (posix != NULL) {
                strlcpy(s_rtc.tz_posix, posix, sizeof(s_rtc.tz_posix));
            } else {
                ESP_LOGW(TAG, "timezone \"%s\" from Headwaters is not in the "
                              "table; set timezone= in almanac.conf",
                         net.timezone);
            }
            apply_timezone(&cfg);
        }
    } else {
        ESP_LOGW(TAG, "not configured: put almanac.conf on the SD card and "
                      "reset the board");
    }

    const bool scheduled = link != LINK_NOT_CONFIGURED;
    const presenter_context_t ctx = {
        .link = link,
        .cycle = s_rtc.cycle,
        .now = time(NULL),
        .next_refresh = scheduled ? cycle_start + refresh_s : 0,
        .refresh_minutes = cfg.refresh_minutes,
        .map_view = map_view_for(have_map, &map),
        .map = have_map ? &map : NULL,
    };
    static dashboard_model_t model;
    step("presenter");
    presenter_build(&s_rtc.readings, &ctx, &model);
    show(&model);

    if (!scheduled) {
        ESP_LOGI(TAG, "sleeping until reset");
        deep_sleep();
    }
    int64_t sleep_s = cycle_start + refresh_s - (int64_t)time(NULL);
    if (sleep_s < MIN_SLEEP_SECONDS) {
        sleep_s = MIN_SLEEP_SECONDS;
    }
    step("sleeping %lld s", (long long)sleep_s);
    esp_sleep_enable_timer_wakeup((uint64_t)sleep_s * 1000000ULL);
    deep_sleep();
}
