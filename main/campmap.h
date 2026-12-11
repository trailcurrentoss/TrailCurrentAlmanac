// Campground map: parser and renderer for the drawing list Headwaters
// publishes (retained) on local/almanac/map.
//
// Headwaters finds the campground the vehicle is at in its offline map
// bundle (campgrounds.tcpack, built from OpenStreetMap), projects the
// features to this panel's pixels and sends them as a compact list of
// areas, lines, icons and labels. This module draws that list with gfx.c,
// so the map uses the dashboard's own fonts and colours.
//
// Pure C, no ESP-IDF dependency (the host preview uses it too).
//
// Wire format, version 1 (little-endian):
//   0  "TCMP"  4 u8 version  5 u8 status  6 u16 width  8 u16 height
//   10 u16 record count  12 u32 map id
//   16 i32 lon0 (1e-7 deg)  20 i32 lat0 (1e-7 deg)  top-left corner
//   24 f32 px per deg lon   28 f32 px per deg lat
//   32 u8 name length, name bytes
//   records: u8 kind, u8 style, u16 count, data
//     1 AREA  count x (i16 x, i16 y); a point with x = -32768 starts the
//             next ring (even-odd fill)
//     2 LINE  count x (i16 x, i16 y)
//     3 ICON  i16 x, i16 y, count bytes of label
//     4 LABEL i16 x, i16 y, count bytes of text
// The generator lives in Headwaters:
// containers/backend/src/services/almanac-map-render.js
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx.h"

#define CAMPMAP_WIDTH 268
#define CAMPMAP_HEIGHT 405
#define CAMPMAP_MAX_BYTES (32 * 1024)

typedef enum {
    CAMPMAP_NONE_NEARBY = 0,  // not at a campground
    CAMPMAP_MAP = 1,          // a map to draw
    CAMPMAP_NO_DATA = 2,      // Headwaters' map bundle has no campground data
} campmap_status_t;

// Styles; must match STYLE in almanac-map-render.js.
enum {
    CM_GRASS = 1, CM_WOOD = 2, CM_SAND = 3, CM_WATER = 4, CM_PLAZA = 5,
    CM_PARKING = 6, CM_PLAYGROUND = 7, CM_PIER_AREA = 8, CM_PITCH = 9,
    CM_BUILDING = 10, CM_CABIN = 11,
    CM_CAMP_OUTLINE = 20,
    CM_STREAM = 30, CM_PATH = 31, CM_TRACK = 32, CM_SERVICE = 33,
    CM_ROAD = 34, CM_PIER = 35,
    CM_TOILETS = 40, CM_SHOWER = 41, CM_WATER_TAP = 42, CM_DUMP = 43,
    CM_SHELTER = 44, CM_INFO = 45, CM_PLAYGROUND_ICON = 46, CM_PICNIC = 47,
    CM_OFFICE = 48, CM_BOAT = 49, CM_PARKING_ICON = 50, CM_LAUNDRY = 51,
    CM_PITCH_POINT = 52, CM_CABIN_POINT = 53,
    CM_LABEL_CABIN = 60, CM_LABEL_BUILDING = 61, CM_LABEL_WATER = 62,
};

typedef struct {
    const uint8_t *data;  // the whole message; must outlive this struct
    size_t len;
    campmap_status_t status;
    uint32_t id;
    uint16_t record_count;
    size_t records_offset;
    // Projection: x = (lon - lon0) * ppx, y = (lat0 - lat) * ppy
    double lon0;
    double lat0;
    float ppx;
    float ppy;
    char name[64];
} campmap_t;

// Validate a message and fill `out`. False if it is malformed or for a
// different panel size; nothing in `data` is trusted beyond what this checks.
bool campmap_parse(const uint8_t *data, size_t len, campmap_t *out);

// What the map panel should show.
typedef enum {
    CAMPMAP_VIEW_WAITING = 0,  // no message from Headwaters yet
    CAMPMAP_VIEW_MAP,
    CAMPMAP_VIEW_NONE_NEARBY,
    CAMPMAP_VIEW_NO_DATA,
} campmap_view_t;

// Draw the panel at (x, y): the map (with a "you are here" pin when
// `have_position`), or a placeholder for the other views.
void campmap_draw(gfx_t *g, int x, int y, campmap_view_t view,
                  const campmap_t *map, bool have_position, double lat,
                  double lon);
