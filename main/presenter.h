// Turns raw readings into a display-ready dashboard_model_t.
//
// Pure C, no ESP-IDF dependency, so the host preview renders exactly what the
// device would. Local time comes from localtime_r(), so the caller sets TZ
// before calling.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "campmap.h"
#include "dashboard.h"
#include "readings.h"

// time() values before this (2025-01-01) mean the clock has not been set.
#define PRESENTER_CLOCK_VALID_AFTER 1735689600LL

// How the most recent refresh went.
typedef enum {
    LINK_NOT_CONFIGURED = 0,  // no WiFi / broker settings in NVS
    LINK_WIFI_FAILED,         // could not join the WiFi network
    LINK_BROKER_FAILED,       // WiFi up, MQTT broker not reached
    LINK_NO_DATA,             // connected, but no TrailCurrent data arrived
    LINK_OK,                  // connected and received data
} presenter_link_t;

typedef struct {
    presenter_link_t link;
    uint32_t cycle;        // current refresh cycle (matches readings_seen_t)
    int64_t now;           // time() when the data was collected
    int64_t next_refresh;  // time() of the next refresh; 0 = none scheduled
    int refresh_minutes;
    campmap_view_t map_view;
    const campmap_t *map;  // valid when map_view == CAMPMAP_VIEW_MAP
} presenter_context_t;

void presenter_build(const readings_t *r, const presenter_context_t *ctx,
                     dashboard_model_t *m);
