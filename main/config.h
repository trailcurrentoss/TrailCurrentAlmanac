// Device settings: stored in NVS, optionally imported from an SD card.
//
// On a power-on or reset boot (not on a wake from deep sleep), config_import_sd()
// mounts the microSD card and reads /sdcard/almanac.conf. Every setting found
// there replaces the value stored in NVS, so later boots work without the
// card. See DOCS/CONFIGURATION.md and almanac.conf.example for the format.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#define CONFIG_FILE_PATH "/sdcard/almanac.conf"

#define CONFIG_DEFAULT_MQTT_HOST "headwaters.local"  // Headwaters' fixed mDNS name
#define CONFIG_DEFAULT_MQTT_PORT 8883
#define CONFIG_DEFAULT_REFRESH_MINUTES 5

typedef struct {
    char wifi_ssid[33];       // 32 bytes + NUL (802.11 limit)
    char wifi_password[65];   // empty for an open network
    char mqtt_host[65];       // Headwaters hostname or IP; headwaters.local by default
    uint16_t mqtt_port;       // TLS port, 8883 by default
    char mqtt_username[65];
    char mqtt_password[129];
    uint16_t refresh_minutes; // 1..1440, 5 by default
    char timezone[64];        // IANA name or POSIX TZ; "" = from Headwaters
} almanac_config_t;

typedef enum {
    CONFIG_SD_NO_CARD,   // no card, or it could not be mounted
    CONFIG_SD_NO_FILE,   // card present, no almanac.conf on it
    CONFIG_SD_IMPORTED,  // file read; settings it contained are now in NVS
    CONFIG_SD_ERROR,     // file found but could not be read or stored
} config_sd_result_t;

// nvs_flash_init() must have been called first.
config_sd_result_t config_import_sd(void);

// Load settings from NVS, with defaults for anything never set.
void config_load(almanac_config_t *cfg);

// True when there is enough to attempt a refresh: a WiFi SSID and a broker
// username (Headwaters does not accept anonymous clients). The broker host
// defaults to headwaters.local.
bool config_is_complete(const almanac_config_t *cfg);
