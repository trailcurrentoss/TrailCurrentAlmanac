// Illustrated campground map for the dashboard's left panel.
//
// Static artwork for now: a loop road with two blocks of pads, trees, a pond
// and the amenities, with the occupied site highlighted and the route to the
// dump station dashed in red.
#pragma once

#include "gfx.h"

#define CAMPGROUND_MAP_WIDTH 268
#define CAMPGROUND_MAP_HEIGHT 405

// Draw the map with its top-left corner at (x, y). Drawing is clipped to the
// map's own rectangle.
void campground_map_draw(gfx_t *g, int x, int y, const char *site_label);
