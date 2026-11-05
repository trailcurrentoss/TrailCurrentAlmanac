// Almanac dashboard: data model + renderer.
//
// The renderer is a pure function of dashboard_model_t, so the live data path
// (WiFi/MQTT from TrailCurrent) only has to fill in the model. Strings are
// display-ready UTF-8; numbers drive graphics (bars, sun position).
#pragma once

#include <stdbool.h>

#include "gfx.h"

#define DASHBOARD_WIDTH 800
#define DASHBOARD_HEIGHT 480

#define DASHBOARD_TANK_COUNT 3
#define DASHBOARD_TILE_COUNT 4

typedef struct {
    char label[16];  // "Fresh"
    int percent;     // 0..100
    bool alarm;      // draw bar + value in red
} dashboard_tank_t;

typedef struct {
    char label[24];  // "Load · 15 min"
    char value[16];  // "~190"
    char unit[8];    // "W" — drawn smaller after the value; may be empty
    char detail[32]; // "Lights 3 on"
} dashboard_tile_t;

typedef struct {
    // Header
    char date[24];        // "Thu, Nov 5"
    char as_of[8];        // "14:30"
    char next_update[8];  // "14:45"

    // Alert banner; hidden when empty.
    char alert[64];

    // Battery
    int battery_percent;
    char battery_detail[40];  // "Charging · full ~16:10"

    dashboard_tank_t tanks[DASHBOARD_TANK_COUNT];

    // Daylight
    char sunset_in[16];     // "2h 22m"
    char solar_today[24];   // "1.84 kWh so far"
    // Sun position across the day arc: 0 = sunrise, 1 = sunset. Values
    // outside 0..1 mean the sun is down and no sun marker is drawn.
    float sun_progress;

    dashboard_tile_t tiles[DASHBOARD_TILE_COUNT];

    // Location footer + map
    char place[40];       // "Cottonwood Bend · Site 27"
    char site_label[16];  // "Site 27" — tag on the map
    char coordinates[32]; // "39.74° N, 104.99° W"
    char position_detail[40];  // "6,412 ft · Tilted right 1.8°"
} dashboard_model_t;

// Fill `model` with the static mock-up values.
void dashboard_model_demo(dashboard_model_t *model);

// Draw the whole 800x480 dashboard into `g`.
void dashboard_render(gfx_t *g, const dashboard_model_t *model);
