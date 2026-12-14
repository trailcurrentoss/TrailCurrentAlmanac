// One refresh's worth of networking: join WiFi, connect to the TrailCurrent
// MQTT broker (Headwaters), collect readings for a short window, then shut
// the radio down again.
//
// TrailCurrent's status topics are not retained; Headwaters republishes each
// CAN frame as it arrives (most modules every 1-2 s). So after subscribing,
// the device listens until every expected group has arrived or the
// collection window closes.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "config.h"
#include "presenter.h"
#include "readings.h"

// How long to listen for readings after subscribing.
#define NET_COLLECT_TIMEOUT_MS 15000

typedef struct {
    presenter_link_t link;  // LINK_WIFI_FAILED .. LINK_OK
    uint32_t groups;        // RD_BIT()s received during this fetch
    // How the WiFi join went, for the refresh trace: disconnects seen while
    // joining, the last wifi_err_reason_t (0 = none), whether the AP ever
    // accepted the association (false with LINK_WIFI_FAILED: never joined;
    // true: joined but DHCP gave no address), and its RSSI then.
    uint8_t wifi_disconnects;
    uint8_t wifi_last_reason;
    bool wifi_associated;
    int8_t wifi_rssi;
    uint32_t wifi_ms;  // start of WiFi to got-IP, or to giving up
    // Diagnostic scan before connecting: APs heard, and the configured AP's
    // RSSI (0 = not heard) and channel.
    uint16_t scan_aps;
    int8_t scan_target_rssi;
    uint8_t scan_target_ch;
    uint32_t scan_ms;
    // local/gps/time: UTC as unix seconds, and esp_timer_get_time() when it
    // arrived, so the caller can correct for the time since.
    bool gps_time_valid;
    int64_t gps_utc;
    int64_t gps_rx_us;
    // os/timezone/current (retained, from Headwaters): IANA name or "".
    char timezone[48];
    // local/almanac/map (retained, from Headwaters): the campground map
    // message, unparsed, in a PSRAM buffer the caller must free(). NULL if
    // it did not arrive.
    uint8_t *map_data;
    size_t map_len;
} net_result_t;

// Fetch readings into `r`, stamping each group received with `cycle`.
// Listening stops early once every group in `wait_for` has arrived (and GPS
// time if `wait_for_time`, the campground map if `wait_for_map`). Blocks for
// at most roughly WiFi + broker + NET_COLLECT_TIMEOUT_MS.
void net_fetch(const almanac_config_t *cfg, readings_t *r, uint32_t cycle,
               uint32_t wait_for, bool wait_for_time, bool wait_for_map,
               net_result_t *out);
