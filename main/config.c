#include "config.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "conf_file.h"
#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "nvs.h"
#include "sdmmc_cmd.h"
#include "timezones.h"

static const char *TAG = "config";

#define NVS_NAMESPACE "almanac"
#define SD_MOUNT_POINT "/sdcard"
#define CONFIG_FILE_MAX 4096

typedef enum { SETTING_STRING, SETTING_U16 } setting_type_t;

// One row per setting. `key` is the name in almanac.conf, `nvs_key` the NVS
// key (15 characters at most).
typedef struct {
    const char *key;
    const char *nvs_key;
    setting_type_t type;
    size_t offset;
    size_t size;     // string buffer size, including the NUL
    uint16_t min;    // SETTING_U16 range, and SETTING_STRING minimum length
    uint16_t max;    // (0 = no minimum) when the value is not empty
    bool secret;     // never logged
} setting_t;

#define STR(k, nk, field, minlen, secret_)                                   \
    {k, nk, SETTING_STRING, offsetof(almanac_config_t, field),               \
     sizeof(((almanac_config_t *)0)->field), minlen, 0, secret_}
#define U16(k, nk, field, lo, hi)                                            \
    {k, nk, SETTING_U16, offsetof(almanac_config_t, field), 0, lo, hi, false}

static const setting_t SETTINGS[] = {
    STR("wifi_ssid", "wifi_ssid", wifi_ssid, 0, false),
    STR("wifi_password", "wifi_pass", wifi_password, 8, true),
    STR("mqtt_host", "mqtt_host", mqtt_host, 0, false),
    U16("mqtt_port", "mqtt_port", mqtt_port, 1, 65535),
    STR("mqtt_username", "mqtt_user", mqtt_username, 0, false),
    STR("mqtt_password", "mqtt_pass", mqtt_password, 0, true),
    U16("refresh_minutes", "refresh_min", refresh_minutes, 1, 1440),
    STR("timezone", "timezone", timezone, 0, false),
};
#define SETTING_COUNT (sizeof(SETTINGS) / sizeof(SETTINGS[0]))

static void set_defaults(almanac_config_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    strlcpy(cfg->mqtt_host, CONFIG_DEFAULT_MQTT_HOST, sizeof(cfg->mqtt_host));
    cfg->mqtt_port = CONFIG_DEFAULT_MQTT_PORT;
    cfg->refresh_minutes = CONFIG_DEFAULT_REFRESH_MINUTES;
}

void config_load(almanac_config_t *cfg)
{
    set_defaults(cfg);
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        ESP_LOGI(TAG, "no settings in NVS yet");
        return;
    }
    for (size_t i = 0; i < SETTING_COUNT; ++i) {
        const setting_t *s = &SETTINGS[i];
        uint8_t *field = (uint8_t *)cfg + s->offset;
        if (s->type == SETTING_STRING) {
            size_t len = s->size;
            // Not set: keep the default from set_defaults().
            char value[129];
            if (s->size <= sizeof(value) &&
                nvs_get_str(h, s->nvs_key, value, &len) == ESP_OK) {
                memcpy(field, value, len);
            }
        } else {
            uint16_t v;
            if (nvs_get_u16(h, s->nvs_key, &v) == ESP_OK && v >= s->min &&
                v <= s->max) {
                *(uint16_t *)field = v;
            }
        }
    }
    nvs_close(h);

    ESP_LOGI(TAG,
             "wifi \"%s\" (password %s), broker %s:%u as \"%s\", refresh "
             "every %u min, timezone \"%s\"",
             cfg->wifi_ssid, cfg->wifi_password[0] ? "set" : "none",
             cfg->mqtt_host[0] ? cfg->mqtt_host : "(none)",
             (unsigned)cfg->mqtt_port, cfg->mqtt_username,
             (unsigned)cfg->refresh_minutes, cfg->timezone);
}

bool config_is_complete(const almanac_config_t *cfg)
{
    return cfg->wifi_ssid[0] != '\0' && cfg->mqtt_host[0] != '\0' &&
           cfg->mqtt_username[0] != '\0';
}

// --- SD-card import ----------------------------------------------------------

typedef struct {
    nvs_handle_t nvs;
    int stored;
    int rejected;
} import_ctx_t;

static const setting_t *find_setting(const char *key)
{
    for (size_t i = 0; i < SETTING_COUNT; ++i) {
        if (strcmp(SETTINGS[i].key, key) == 0) {
            return &SETTINGS[i];
        }
    }
    return NULL;
}

// Validate one setting and write it to NVS if it differs from what is
// stored there (so a card left in the slot costs no flash wear).
static int import_setting(void *arg, int line, const char *key,
                          const char *value)
{
    import_ctx_t *ctx = arg;
    const setting_t *s = find_setting(key);
    if (s == NULL) {
        ESP_LOGW(TAG, "almanac.conf line %d: unknown setting \"%s\", ignored",
                 line, key);
        ++ctx->rejected;
        return 0;
    }

    if (s->type == SETTING_U16) {
        if (value[0] == '\0') {
            if (nvs_erase_key(ctx->nvs, s->nvs_key) == ESP_OK) {
                ESP_LOGI(TAG, "%s: cleared (default applies)", key);
                ++ctx->stored;
            }
            return 0;
        }
        char *end = NULL;
        const long v = strtol(value, &end, 10);
        if (end == value || *end != '\0' || v < s->min || v > s->max) {
            ESP_LOGW(TAG, "almanac.conf line %d: %s must be %u..%u, got "
                          "\"%s\"; ignored",
                     line, key, s->min, s->max, value);
            ++ctx->rejected;
            return 0;
        }
        uint16_t old;
        if (nvs_get_u16(ctx->nvs, s->nvs_key, &old) == ESP_OK &&
            old == (uint16_t)v) {
            return 0;
        }
        if (nvs_set_u16(ctx->nvs, s->nvs_key, (uint16_t)v) == ESP_OK) {
            ESP_LOGI(TAG, "%s: set to %ld", key, v);
            ++ctx->stored;
        }
        return 0;
    }

    const size_t len = strlen(value);
    if (len >= s->size) {
        ESP_LOGW(TAG, "almanac.conf line %d: %s is %u bytes, the limit is "
                      "%u; ignored",
                 line, key, (unsigned)len, (unsigned)(s->size - 1));
        ++ctx->rejected;
        return 0;
    }
    if (len > 0 && len < s->min) {
        ESP_LOGW(TAG, "almanac.conf line %d: %s must be at least %u "
                      "characters; ignored",
                 line, key, (unsigned)s->min);
        ++ctx->rejected;
        return 0;
    }
    if (strcmp(key, "timezone") == 0 && len > 0 &&
        timezone_resolve(value) == NULL) {
        ESP_LOGW(TAG, "almanac.conf line %d: timezone \"%s\" is not a "
                      "known name; use a POSIX TZ string instead. Ignored.",
                 line, value);
        ++ctx->rejected;
        return 0;
    }

    char old[129];
    size_t old_len = sizeof(old);
    if (nvs_get_str(ctx->nvs, s->nvs_key, old, &old_len) == ESP_OK &&
        strcmp(old, value) == 0) {
        return 0;
    }
    if (len == 0) {
        nvs_erase_key(ctx->nvs, s->nvs_key);
        ESP_LOGI(TAG, "%s: cleared", key);
        ++ctx->stored;
        return 0;
    }
    if (nvs_set_str(ctx->nvs, s->nvs_key, value) == ESP_OK) {
        ESP_LOGI(TAG, "%s: %s", key, s->secret ? "updated" : value);
        ++ctx->stored;
    }
    return 0;
}

static void import_bad_line(void *arg, int line, const char *text)
{
    import_ctx_t *ctx = arg;
    (void)text;  // may hold a password; never logged
    ESP_LOGW(TAG, "almanac.conf line %d: not a \"key = value\" line, ignored",
             line);
    ++ctx->rejected;
}

static config_sd_result_t import_file(void)
{
    FILE *f = fopen(CONFIG_FILE_PATH, "r");
    if (f == NULL) {
        ESP_LOGI(TAG, "SD card has no almanac.conf; keeping NVS settings");
        return CONFIG_SD_NO_FILE;
    }
    char *text = heap_caps_malloc(CONFIG_FILE_MAX + 1, MALLOC_CAP_8BIT);
    if (text == NULL) {
        fclose(f);
        return CONFIG_SD_ERROR;
    }
    const size_t n = fread(text, 1, CONFIG_FILE_MAX, f);
    const bool too_big = n == CONFIG_FILE_MAX && fgetc(f) != EOF;
    fclose(f);
    text[n] = '\0';
    if (too_big) {
        ESP_LOGE(TAG, "almanac.conf is larger than %d bytes; not imported",
                 CONFIG_FILE_MAX);
        free(text);
        return CONFIG_SD_ERROR;
    }

    import_ctx_t ctx = {0};
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &ctx.nvs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS open failed: %s", esp_err_to_name(err));
        free(text);
        return CONFIG_SD_ERROR;
    }
    conf_file_parse(text, import_setting, import_bad_line, &ctx);
    err = nvs_commit(ctx.nvs);
    nvs_close(ctx.nvs);
    // The buffer held passwords.
    memset(text, 0, CONFIG_FILE_MAX + 1);
    free(text);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS commit failed: %s", esp_err_to_name(err));
        return CONFIG_SD_ERROR;
    }
    ESP_LOGI(TAG, "almanac.conf imported: %d setting(s) changed, %d "
                  "ignored",
             ctx.stored, ctx.rejected);
    return CONFIG_SD_IMPORTED;
}

config_sd_result_t config_import_sd(void)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = BOARD_SD_CLK;
    slot.cmd = BOARD_SD_CMD;
    slot.d0 = BOARD_SD_D0;
    // Only D0 is wired. The ESP32-S3 defaults for D1-D7 are real GPIOs
    // (D4-D7 are the octal PSRAM pins), so mark them unused explicitly.
    slot.d1 = GPIO_NUM_NC;
    slot.d2 = GPIO_NUM_NC;
    slot.d3 = GPIO_NUM_NC;
    slot.d4 = GPIO_NUM_NC;
    slot.d5 = GPIO_NUM_NC;
    slot.d6 = GPIO_NUM_NC;
    slot.d7 = GPIO_NUM_NC;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    const esp_vfs_fat_sdmmc_mount_config_t mount = {
        .format_if_mount_failed = false,
        .max_files = 2,
        .allocation_unit_size = 0,
    };

    sdmmc_card_t *card = NULL;
    const esp_err_t err =
        esp_vfs_fat_sdmmc_mount(SD_MOUNT_POINT, &host, &slot, &mount, &card);
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "no SD card (%s); using NVS settings",
                 esp_err_to_name(err));
        return CONFIG_SD_NO_CARD;
    }
    const config_sd_result_t result = import_file();
    esp_vfs_fat_sdcard_unmount(SD_MOUNT_POINT, card);
    return result;
}
