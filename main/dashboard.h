// Almanac dashboard: data model + renderer.
//
// The renderer is a pure function of dashboard_model_t. presenter.c turns the
// raw readings received from TrailCurrent into this model; nothing here knows
// where the values came from. Strings are display-ready UTF-8; numbers drive
// graphics (bars, sun position).
//
// Every section carries a dashboard_status_t so the panel can show, at a
// glance, whether what it is drawing is current:
//
//   DASH_NO_DATA  nothing has ever been received for this section since the
//                 board was powered on. Values are drawn as "--" with a
//                 "NO DATA" tag.
//   DASH_FRESH    received during the most recent refresh.
//   DASH_STALE    the most recent refresh did not deliver it; the last value
//                 received is drawn with a red "NOT UPDATED" tag and the time
//                 of that reading.
#pragma once

#include <stdbool.h>

#include "campmap.h"
#include "gfx.h"

#define DASHBOARD_WIDTH 800
#define DASHBOARD_HEIGHT 480

#define DASHBOARD_TANK_COUNT 3
#define DASHBOARD_TILE_COUNT 4

typedef enum {
    DASH_NO_DATA = 0,
    DASH_FRESH,
    DASH_STALE,
} dashboard_freshness_t;

typedef struct {
    dashboard_freshness_t state;
    char since[24];  // when STALE: "14:30", "Nov 4 14:30" or "25 min ago"
} dashboard_status_t;

typedef struct {
    char label[16];  // "Fresh"
    int percent;     // 0..100; ignored when the tank section has no data
    bool warn;       // nearly empty (fresh) or nearly full: yellow bar
    bool alert;      // empty (fresh) or full: label and value in red
} dashboard_tank_t;

typedef struct {
    dashboard_status_t status;
    char label[24];  // "Inside"
    char value[16];  // "71°F"
    char unit[8];    // "W" — drawn smaller after the value; may be empty
    char detail[32]; // "44% RH"
} dashboard_tile_t;

typedef struct {
    // Header. `date` empty means the clock is not set yet. The status line is
    // drawn as three runs: regular `status_lead`, bold `status_bold`, regular
    // `status_tail`. `status_problem` draws it in red.
    char date[24];          // "Thu, Nov 5"
    char status_lead[16];   // "As of "
    char status_bold[24];   // "14:30"
    char status_tail[64];   // " · next 14:35"
    bool status_problem;

    // Battery
    dashboard_status_t battery_status;
    int battery_percent;
    char battery_detail[40];  // "Charging (bulk) · 13.4 V"

    dashboard_status_t tanks_status;
    dashboard_tank_t tanks[DASHBOARD_TANK_COUNT];

    // Daylight, computed from GPS position + clock. Drawn as three runs like
    // the header status. `daylight_known` false hides the sun marker.
    bool daylight_known;
    char daylight_lead[32];   // "Sunset in "
    char daylight_bold[16];   // "2h 22m"
    char daylight_tail[24];   // " · 17:48"
    // Sun position across the day arc: 0 = sunrise, 1 = sunset. Values
    // outside 0..1 mean the sun is down and no sun marker is drawn.
    float sun_progress;

    dashboard_tile_t tiles[DASHBOARD_TILE_COUNT];

    // Campground map (top right). `map` is only used for
    // CAMPMAP_VIEW_MAP; the position drives the "you are here" pin.
    campmap_view_t map_view;
    const campmap_t *map;
    bool have_position;
    double latitude;
    double longitude;

    // Location footer
    dashboard_status_t location_status;
    char place[64];            // campground name; "" shows "Location"
    char coordinates[32];      // "39.74° N, 104.99° W"
    char position_detail[48];  // "6,412 ft · Right side high 1.8°"
} dashboard_model_t;

// Draw the whole 800x480 dashboard into `g`.
void dashboard_render(gfx_t *g, const dashboard_model_t *model);
