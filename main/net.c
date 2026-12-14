#include "net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "cJSON.h"
#include "campmap.h"
#include "esp_heap_caps.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "mqtt_client.h"

static const char *TAG = "net";

#define WIFI_TIMEOUT_MS 20000
#define BROKER_TIMEOUT_MS 15000

// Torrent and Switchback each send one status frame per module (8 channels)
// every 33 ms, so the first device message of a fetch is followed within a
// frame period by every other module's. Listen this long after it so the
// Devices count is not cut short when it is the last group to arrive.
#define DEVICES_SETTLE_MS 200

// How long to wait for the AP to be told we are leaving before deep sleep.
#define WIFI_LEAVE_TIMEOUT_MS 500

#define BIT_GOT_IP BIT0
#define BIT_MQTT_UP BIT1
#define BIT_MQTT_FAILED BIT2
#define BIT_DATA BIT3
#define BIT_WIFI_LEFT BIT4
#define BIT_STA_STARTED BIT5

static EventGroupHandle_t s_events;
static volatile bool s_wifi_leaving;  // wifi_stop() is disconnecting on purpose

// Written by the MQTT task while net_fetch() waits; read only after the
// client has been stopped (or via the atomics for the early-exit check).
static readings_t *s_readings;
static uint32_t s_cycle;
static uint32_t s_groups;
static bool s_time_seen;
static bool s_map_seen;
static net_result_t *s_out;
static int64_t s_devices_first_us;  // first light/relay this fetch, 0 = none

// Reassembly of the campground map, which is larger than esp-mqtt's 1 KB
// receive buffer and so arrives in fragments.
#define MAP_TOPIC "local/almanac/map"
static uint8_t *s_map_buf;   // PSRAM, CAMPMAP_MAX_BYTES
static int s_map_total = -1; // length being assembled, -1 = not assembling

// --- WiFi --------------------------------------------------------------------

static void wifi_event(void *arg, esp_event_base_t base, int32_t id,
                       void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        // net_fetch() runs a diagnostic scan first, then connects.
        xEventGroupSetBits(s_events, BIT_STA_STARTED);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        const wifi_event_sta_connected_t *c = data;
        wifi_ap_record_t ap;
        s_out->wifi_associated = true;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            s_out->wifi_rssi = ap.rssi;
        }
        ESP_LOGI(TAG, "associated on channel %d, RSSI %d; waiting for DHCP",
                 c->channel, s_out->wifi_rssi);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        if (s_wifi_leaving) {
            xEventGroupSetBits(s_events, BIT_WIFI_LEFT);
            return;
        }
        ESP_LOGW(TAG, "WiFi disconnected (reason %d, RSSI %d), retrying",
                 d->reason, d->rssi);
        if (s_out->wifi_disconnects < UINT8_MAX) {
            s_out->wifi_disconnects++;
        }
        s_out->wifi_last_reason = d->reason;
        if (d->rssi != 0) {
            s_out->wifi_rssi = d->rssi;
        }
        esp_wifi_connect();  // net_fetch() gives up at WIFI_TIMEOUT_MS
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ip = data;
        ESP_LOGI(TAG, "got IP " IPSTR, IP2STR(&ip->ip_info.ip));
        xEventGroupSetBits(s_events, BIT_GOT_IP);
    }
}

static esp_netif_t *wifi_start(const almanac_config_t *cfg)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *netif = esp_netif_create_default_wifi_sta();

    // Same hostname scheme as the other TrailCurrent modules.
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char hostname[16];
    snprintf(hostname, sizeof(hostname), "esp32-%02X%02X%02X", mac[3], mac[4],
             mac[5]);
    esp_netif_set_hostname(netif, hostname);

    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    // Credentials come from our own NVS namespace; don't have the WiFi
    // driver write its own copy to flash on every wake.
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                               wifi_event, NULL));

    wifi_config_t wc = {0};
    strlcpy((char *)wc.sta.ssid, cfg->wifi_ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, cfg->wifi_password,
            sizeof(wc.sta.password));
    wc.sta.threshold.authmode =
        cfg->wifi_password[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_LOGI(TAG, "joining WiFi \"%s\" as %s", cfg->wifi_ssid, hostname);
    ESP_ERROR_CHECK(esp_wifi_start());
    return netif;
}

// Diagnostic: one explicit all-channel scan before connecting, recording how
// many APs the radio heard and whether the configured one was among them.
// Some connect scans end in WIFI_REASON_NO_AP_FOUND with the AP a few feet
// away; this tells apart "radio heard nothing" from "heard everything but
// this AP".
#define SCAN_LOG_MAX 20
static void wifi_diag_scan(const almanac_config_t *cfg)
{
    static wifi_ap_record_t recs[SCAN_LOG_MAX];
    const wifi_scan_config_t sc = {
        .show_hidden = true,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
    };
    const int64_t t0 = esp_timer_get_time();
    const esp_err_t err = esp_wifi_scan_start(&sc, true);
    s_out->scan_ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
    uint16_t total = 0;
    esp_wifi_scan_get_ap_num(&total);
    uint16_t n = SCAN_LOG_MAX;
    if (esp_wifi_scan_get_ap_records(&n, recs) != ESP_OK) {
        n = 0;
    }
    s_out->scan_aps = total;
    ESP_LOGI(TAG, "diag scan: %s, %u APs in %lu ms", esp_err_to_name(err),
             total, (unsigned long)s_out->scan_ms);
    for (uint16_t i = 0; i < n; ++i) {
        const bool target =
            strcmp((const char *)recs[i].ssid, cfg->wifi_ssid) == 0;
        ESP_LOGI(TAG, "  ch %2u %4d dBm %02x:%02x:%02x:%02x:%02x:%02x %s%s",
                 recs[i].primary, recs[i].rssi, recs[i].bssid[0],
                 recs[i].bssid[1], recs[i].bssid[2], recs[i].bssid[3],
                 recs[i].bssid[4], recs[i].bssid[5], (const char *)recs[i].ssid,
                 target ? "  <== configured" : "");
        if (target && s_out->scan_target_rssi == 0) {
            s_out->scan_target_rssi = recs[i].rssi;
            s_out->scan_target_ch = recs[i].primary;
        }
    }
}

// Leave the network properly and switch the radio off before deep sleep.
//
// Deep sleep alone cuts the radio without telling the AP, which then keeps
// the station listed as associated (and dozing in power save) for several
// minutes. The next wake comes within that time, and its scans for the AP
// come back empty (WIFI_REASON_NO_AP_FOUND) until the AP drops the stale
// entry -- often for the whole WiFi timeout, so the refresh shows Offline.
// Disconnecting sends a deauthentication, so the AP forgets the station now.
// Stopping WiFi also ends any connect attempt still running after a failed
// join, so the radio is not left scanning through the panel refresh.
static void wifi_stop(void)
{
    s_wifi_leaving = true;
    xEventGroupClearBits(s_events, BIT_WIFI_LEFT);
    if (esp_wifi_disconnect() == ESP_OK && s_out->wifi_associated) {
        xEventGroupWaitBits(s_events, BIT_WIFI_LEFT, pdFALSE, pdFALSE,
                            pdMS_TO_TICKS(WIFI_LEAVE_TIMEOUT_MS));
    }
    esp_wifi_stop();
    esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event);
    esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event);
    s_wifi_leaving = false;
}

// --- Message parsing ---------------------------------------------------------

static void mark(readings_group_t group)
{
    time_t now = time(NULL);
    s_readings->seen[group].at = now > 0 ? now : 1;  // 0 means "never"
    s_readings->seen[group].cycle = s_cycle;
    __atomic_or_fetch(&s_groups, RD_BIT(group), __ATOMIC_RELAXED);
}

static bool get_number(const cJSON *doc, const char *name, double *out)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(doc, name);
    if (!cJSON_IsNumber(item)) {
        return false;
    }
    *out = item->valuedouble;
    return true;
}

// Days from 1970-01-01 to y-m-d (proleptic Gregorian); newlib has no timegm().
static int64_t days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = y - era * 400;
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + doe - 719468;
}

static void parse_energy(const cJSON *doc)
{
    readings_t *r = s_readings;
    double v;
    uint32_t got = 0;
    if (get_number(doc, "battery_percent", &v)) {
        r->battery_percent = (float)v;
        got |= RD_ENERGY_PERCENT;
    }
    if (get_number(doc, "battery_voltage", &v)) {
        r->battery_voltage = (float)v;
        got |= RD_ENERGY_VOLTAGE;
    }
    if (get_number(doc, "battery_watts", &v)) {
        r->battery_watts = (int)v;
        got |= RD_ENERGY_BATTERY_WATTS;
    }
    if (get_number(doc, "consumption_watts", &v)) {
        r->consumption_watts = (int)v;
        got |= RD_ENERGY_CONSUMPTION;
    }
    if (get_number(doc, "solar_watts", &v)) {
        r->solar_watts = (int)v;
        got |= RD_ENERGY_SOLAR;
    }
    if (get_number(doc, "time_remaining_minutes", &v)) {
        r->time_remaining_min = (int)v;
        got |= RD_ENERGY_TIME_LEFT;
    }
    const cJSON *ct = cJSON_GetObjectItemCaseSensitive(doc, "charge_type");
    if (cJSON_IsString(ct)) {
        strlcpy(r->charge_type, ct->valuestring, sizeof(r->charge_type));
        got |= RD_ENERGY_CHARGE_TYPE;
    }
    if (got) {
        // A field missing from this message keeps its earlier value only if
        // it arrived during this same fetch; otherwise forget it.
        if (r->seen[RD_ENERGY].cycle != s_cycle) {
            r->energy_fields = 0;
        }
        r->energy_fields |= got;
        mark(RD_ENERGY);
    }
}

// One Torrent channel (local/lights/<id>/status) or Switchback relay
// (local/relays/<id>/status). Both count towards the Devices tile.
static void parse_light(int id, const cJSON *doc, uint32_t *reporting,
                        uint32_t *on)
{
    readings_t *r = s_readings;
    double state;
    if (id < 1 || id > RD_LIGHT_COUNT || !get_number(doc, "state", &state)) {
        return;
    }
    // Start the count afresh on the first light or relay of each fetch.
    if (r->seen[RD_LIGHTS].cycle != s_cycle) {
        r->lights_reporting = 0;
        r->lights_on = 0;
        r->relays_reporting = 0;
        r->relays_on = 0;
        __atomic_store_n(&s_devices_first_us, esp_timer_get_time(),
                         __ATOMIC_RELAXED);
    }
    const uint32_t bit = 1u << (id - 1);
    *reporting |= bit;
    if (state > 0) {
        *on |= bit;
    } else {
        *on &= ~bit;
    }
    mark(RD_LIGHTS);
}

static void parse_message(const char *topic, const cJSON *doc)
{
    readings_t *r = s_readings;
    double a, b, c;

    if (strcmp(topic, "local/energy/status") == 0) {
        parse_energy(doc);
    } else if (strcmp(topic, "local/water/status") == 0) {
        if (get_number(doc, "fresh", &a) && get_number(doc, "grey", &b) &&
            get_number(doc, "black", &c)) {
            r->fresh = (int)a;
            r->grey = (int)b;
            r->black = (int)c;
            mark(RD_WATER);
        }
    } else if (strcmp(topic, "local/airquality/temphumid") == 0) {
        if (get_number(doc, "tempInF", &a) && get_number(doc, "humidity", &b)) {
            r->temp_f = (float)a;
            r->humidity = (float)b;
            mark(RD_CLIMATE);
        }
    } else if (strcmp(topic, "local/airquality/status") == 0) {
        if (get_number(doc, "eco2_ppm", &a)) {
            r->eco2_ppm = (int)a;
            mark(RD_AIR);
        }
    } else if (strcmp(topic, "local/gps/latlon") == 0) {
        if (get_number(doc, "latitude", &a) &&
            get_number(doc, "longitude", &b) && (a != 0.0 || b != 0.0)) {
            r->latitude = a;
            r->longitude = b;
            mark(RD_GPS);
        }
    } else if (strcmp(topic, "local/gps/alt") == 0) {
        if (get_number(doc, "altitudeFeet", &a)) {
            r->altitude_ft = (int)a;
            r->has_altitude = true;
        }
    } else if (strcmp(topic, "local/level/tilt") == 0) {
        if (get_number(doc, "front_back", &a) &&
            get_number(doc, "side_to_side", &b)) {
            r->pitch = (float)a;
            r->roll = (float)b;
            mark(RD_LEVEL);
        }
    } else if (strncmp(topic, "local/lights/", 13) == 0) {
        parse_light(atoi(topic + 13), doc, &r->lights_reporting,
                    &r->lights_on);
    } else if (strncmp(topic, "local/relays/", 13) == 0) {
        parse_light(atoi(topic + 13), doc, &r->relays_reporting,
                    &r->relays_on);
    } else if (strcmp(topic, "local/gps/time") == 0) {
        double y, mo, d, h, mi, s;
        if (get_number(doc, "year", &y) && get_number(doc, "month", &mo) &&
            get_number(doc, "day", &d) && get_number(doc, "hour", &h) &&
            get_number(doc, "minute", &mi) && get_number(doc, "second", &s) &&
            y >= 2025 && mo >= 1 && mo <= 12 && d >= 1 && d <= 31 &&
            h < 24 && mi < 60 && s < 61) {
            s_out->gps_utc = days_from_civil((int)y, (int)mo, (int)d) * 86400 +
                             (int64_t)h * 3600 + (int64_t)mi * 60 + (int64_t)s;
            s_out->gps_rx_us = esp_timer_get_time();
            s_out->gps_time_valid = true;
            __atomic_store_n(&s_time_seen, true, __ATOMIC_RELAXED);
        }
    } else if (strcmp(topic, "os/timezone/current") == 0) {
        const cJSON *tz = cJSON_GetObjectItemCaseSensitive(doc, "tz");
        if (cJSON_IsString(tz)) {
            strlcpy(s_out->timezone, tz->valuestring,
                    sizeof(s_out->timezone));
        }
    }
}

// --- MQTT --------------------------------------------------------------------

static const char *const TOPICS[] = {
    "local/energy/status",        "local/water/status",
    "local/airquality/temphumid", "local/airquality/status",
    "local/gps/latlon",           "local/gps/alt",
    "local/gps/time",             "local/level/tilt",
    "local/lights/+/status",      "local/relays/+/status",
    "os/timezone/current",
};

// Collect fragments of the map message. Returns true if the event belonged
// to it.
static bool map_fragment(esp_mqtt_event_handle_t e)
{
    if (e->current_data_offset == 0) {
        s_map_total = -1;
        const int tlen = (int)strlen(MAP_TOPIC);
        if (e->topic_len != tlen || strncmp(e->topic, MAP_TOPIC, tlen) != 0) {
            return false;
        }
        if (e->total_data_len <= 0 || e->total_data_len > CAMPMAP_MAX_BYTES) {
            ESP_LOGW(TAG, "campground map of %d bytes ignored",
                     e->total_data_len);
            return true;
        }
        if (s_map_buf == NULL) {
            s_map_buf = heap_caps_malloc(CAMPMAP_MAX_BYTES,
                                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (s_map_buf == NULL) {
                return true;
            }
        }
        s_map_total = e->total_data_len;
    } else if (s_map_total < 0) {
        return false;  // a fragment of something else
    }
    if (e->current_data_offset + e->data_len > s_map_total) {
        s_map_total = -1;
        return true;
    }
    memcpy(s_map_buf + e->current_data_offset, e->data, e->data_len);
    if (e->current_data_offset + e->data_len == s_map_total) {
        free(s_out->map_data);  // an update replaced the retained copy
        s_out->map_data = s_map_buf;
        s_out->map_len = (size_t)s_map_total;
        s_map_buf = NULL;  // handed to the caller
        s_map_total = -1;
        __atomic_store_n(&s_map_seen, true, __ATOMIC_RELAXED);
        xEventGroupSetBits(s_events, BIT_DATA);
    }
    return true;
}

static void mqtt_event(void *arg, esp_event_base_t base, int32_t id,
                       void *data)
{
    (void)arg;
    (void)base;
    esp_mqtt_event_handle_t e = data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "broker connected");
        for (size_t i = 0; i < sizeof(TOPICS) / sizeof(TOPICS[0]); ++i) {
            esp_mqtt_client_subscribe(e->client, TOPICS[i], 0);
        }
        // Retained by Headwaters, so it arrives straight away.
        esp_mqtt_client_subscribe(e->client, MAP_TOPIC, 1);
        xEventGroupSetBits(s_events, BIT_MQTT_UP);
        break;
    case MQTT_EVENT_DISCONNECTED:
        xEventGroupSetBits(s_events, BIT_MQTT_FAILED);
        break;
    case MQTT_EVENT_ERROR:
        if (e->error_handle != NULL) {
            ESP_LOGW(TAG, "broker error: type %d, tls 0x%x, connect code %d",
                     e->error_handle->error_type,
                     e->error_handle->esp_tls_last_esp_err,
                     e->error_handle->connect_return_code);
        }
        xEventGroupSetBits(s_events, BIT_MQTT_FAILED);
        break;
    case MQTT_EVENT_DATA: {
        if (map_fragment(e)) {
            break;
        }
        // Status payloads are small; anything else fragmented is not ours.
        if (e->current_data_offset != 0 || e->data_len != e->total_data_len) {
            break;
        }
        char topic[64];
        if (e->topic_len <= 0 || e->topic_len >= (int)sizeof(topic)) {
            break;
        }
        memcpy(topic, e->topic, e->topic_len);
        topic[e->topic_len] = '\0';
        // Status topics are published live; a retained copy is a reading of
        // unknown age left on the broker by whoever published it.
        if (strncmp(topic, "local/gps/", 10) == 0) {
            ESP_LOGD(TAG, "rx %s%s: %.*s", topic, e->retain ? " (RETAINED)" : "",
                     e->data_len, e->data);
        } else {
            ESP_LOGD(TAG, "rx %s%s", topic, e->retain ? " (RETAINED)" : "");
        }
        cJSON *doc = cJSON_ParseWithLength(e->data, e->data_len);
        if (doc != NULL) {
            parse_message(topic, doc);
            cJSON_Delete(doc);
            xEventGroupSetBits(s_events, BIT_DATA);
        }
        break;
    }
    default:
        break;
    }
}

static int64_t ms_since(int64_t start_us)
{
    return (esp_timer_get_time() - start_us) / 1000;
}

// How much longer to listen so every Torrent and Switchback has reported;
// 0 when no device message has arrived or the settle time has passed.
static int64_t devices_settle_left_ms(void)
{
    const int64_t first =
        __atomic_load_n(&s_devices_first_us, __ATOMIC_RELAXED);
    if (first == 0) {
        return 0;
    }
    const int64_t left = DEVICES_SETTLE_MS - ms_since(first);
    return left > 0 ? left : 0;
}

static void collect(const almanac_config_t *cfg, uint32_t wait_for,
                    bool wait_for_time, bool wait_for_map, net_result_t *out)
{
    char uri[96];
    snprintf(uri, sizeof(uri), "mqtts://%s:%u", cfg->mqtt_host,
             (unsigned)cfg->mqtt_port);
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char client_id[32];
    snprintf(client_id, sizeof(client_id),
             "tc-almanac-%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2],
             mac[3], mac[4], mac[5]);

    const esp_mqtt_client_config_t mc = {
        .broker.address.uri = uri,
        // Headwaters' broker uses a self-signed certificate. Like the other
        // TrailCurrent displays, the device does not verify it
        // (CONFIG_ESP_TLS_INSECURE in sdkconfig.defaults).
        .broker.verification.skip_cert_common_name_check = true,
        .credentials.client_id = client_id,
        .credentials.username = cfg->mqtt_username,
        .credentials.authentication.password = cfg->mqtt_password,
        .session.keepalive = 30,
        .network.timeout_ms = 10000,
        .network.disable_auto_reconnect = true,
        .buffer.size = 1024,
    };
    esp_mqtt_client_handle_t client = esp_mqtt_client_init(&mc);
    if (client == NULL) {
        out->link = LINK_BROKER_FAILED;
        return;
    }
    esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, mqtt_event, NULL);
    ESP_LOGI(TAG, "connecting to %s as %s", uri, cfg->mqtt_username);
    esp_mqtt_client_start(client);

    const EventBits_t bits = xEventGroupWaitBits(
        s_events, BIT_MQTT_UP | BIT_MQTT_FAILED, pdFALSE, pdFALSE,
        pdMS_TO_TICKS(BROKER_TIMEOUT_MS));
    if (!(bits & BIT_MQTT_UP)) {
        ESP_LOGW(TAG, "broker not reached");
        out->link = LINK_BROKER_FAILED;
        esp_mqtt_client_destroy(client);
        return;
    }

    const int64_t start = esp_timer_get_time();
    for (;;) {
        const uint32_t got = __atomic_load_n(&s_groups, __ATOMIC_RELAXED);
        const bool time_ok =
            !wait_for_time || __atomic_load_n(&s_time_seen, __ATOMIC_RELAXED);
        const bool map_ok =
            !wait_for_map || __atomic_load_n(&s_map_seen, __ATOMIC_RELAXED);
        if ((got & wait_for) == wait_for && time_ok && map_ok) {
            const int64_t settle = devices_settle_left_ms();
            if (settle > 0) {
                vTaskDelay(pdMS_TO_TICKS(settle) + 1);
                continue;
            }
            ESP_LOGI(TAG, "all expected readings in after %lld ms",
                     ms_since(start));
            break;
        }
        const int64_t left = NET_COLLECT_TIMEOUT_MS - ms_since(start);
        if (left <= 0) {
            ESP_LOGI(TAG, "collection window closed; missing groups 0x%02lx%s%s",
                     (unsigned long)(wait_for & ~got),
                     time_ok ? "" : ", GPS time", map_ok ? "" : ", map");
            break;
        }
        const EventBits_t b = xEventGroupWaitBits(
            s_events, BIT_DATA | BIT_MQTT_FAILED, pdTRUE, pdFALSE,
            pdMS_TO_TICKS(left));
        if (b & BIT_MQTT_FAILED) {
            ESP_LOGW(TAG, "broker connection dropped during collection");
            break;
        }
    }

    // Stopping joins the MQTT task, so nothing writes the readings after
    // this point.
    esp_mqtt_client_stop(client);
    esp_mqtt_client_destroy(client);
    out->groups = s_groups;
    out->link = (s_groups || out->map_data) ? LINK_OK : LINK_NO_DATA;
}

void net_fetch(const almanac_config_t *cfg, readings_t *r, uint32_t cycle,
               uint32_t wait_for, bool wait_for_time, bool wait_for_map,
               net_result_t *out)
{
    memset(out, 0, sizeof(*out));
    s_events = xEventGroupCreate();
    s_readings = r;
    s_cycle = cycle;
    s_groups = 0;
    s_time_seen = false;
    s_map_seen = false;
    s_map_total = -1;
    s_devices_first_us = 0;
    s_out = out;

    const int64_t t0 = esp_timer_get_time();
    wifi_start(cfg);
    if (xEventGroupWaitBits(s_events, BIT_STA_STARTED, pdFALSE, pdFALSE,
                            pdMS_TO_TICKS(2000)) &
        BIT_STA_STARTED) {
        wifi_diag_scan(cfg);
    }
    esp_wifi_connect();
    const EventBits_t bits = xEventGroupWaitBits(
        s_events, BIT_GOT_IP, pdFALSE, pdFALSE, pdMS_TO_TICKS(WIFI_TIMEOUT_MS));
    out->wifi_ms = (uint32_t)ms_since(t0);
    if (bits & BIT_GOT_IP) {
        ESP_LOGI(TAG, "WiFi up in %lu ms", (unsigned long)out->wifi_ms);
        collect(cfg, wait_for, wait_for_time, wait_for_map, out);
    } else {
        ESP_LOGW(TAG, "WiFi \"%s\" not reached in %d s: %s, %u disconnect(s), "
                      "last reason %u",
                 cfg->wifi_ssid, WIFI_TIMEOUT_MS / 1000,
                 out->wifi_associated ? "associated but no DHCP address"
                                      : "never associated",
                 out->wifi_disconnects, out->wifi_last_reason);
        out->link = LINK_WIFI_FAILED;
    }
    wifi_stop();
    free(s_map_buf);  // a partly received map, if any
    s_map_buf = NULL;
    ESP_LOGI(TAG, "fetch done in %lld ms: groups 0x%02lx", ms_since(t0),
             (unsigned long)out->groups);
}
