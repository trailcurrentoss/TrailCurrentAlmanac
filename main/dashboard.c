#include "dashboard.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "campmap.h"
#include "fonts/fonts.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// --- Layout ----------------------------------------------------------------
//
//   +-------------+------------------------------+
//   | date, status|                              |
//   | Battery     |                              |
//   |-------------|        campground map        |
//   | Water Tanks |                              |
//   |-------------|                              |
//   | Daylight    |------------------------------|
//   |             | location                     |
//   |             |-------+-------+------+-------|
//   |             | tile  | tile  | tile | tile  |
//   +-------------+-------+-------+------+-------+

#define LEFT_W 300
#define DIVIDER_W 3  // between the left column and the map
#define RULE_W 2     // between sections
#define RIGHT_X (LEFT_W + DIVIDER_W)
#define PAD_X 14                           // left margin inside a section
#define LEFT_EDGE (LEFT_W - 12)            // right margin for text, left column
#define RIGHT_EDGE (DASHBOARD_WIDTH - 12)  // right margin for text, map side

// Left column: header, then three sections separated by rules.
#define HEADER_H 58
#define BATTERY_Y (HEADER_H + 3)
#define TANKS_Y 170
#define DAYLIGHT_Y 318

// Map side: the map, the location band under it, then the tiles.
#define MAP_X RIGHT_X
#define MAP_Y 0
#define FOOTER_Y CAMPMAP_HEIGHT
#define FOOTER_H 50
#define TILES_Y (FOOTER_Y + FOOTER_H)

_Static_assert(RIGHT_X + CAMPMAP_WIDTH == DASHBOARD_WIDTH,
               "the map must reach the right edge of the panel");
_Static_assert(TILES_Y + 94 == DASHBOARD_HEIGHT,
               "the tile row must be 94 px tall");

// --- Mixed-font text runs ----------------------------------------------------

typedef struct {
    const gfx_font_t *font;
    const char *text;
} text_run_t;

static int runs_width(const text_run_t *runs, int count)
{
    int w = 0;
    for (int i = 0; i < count; ++i) {
        w += gfx_text_width(runs[i].font, runs[i].text);
    }
    return w;
}

static void draw_runs_right(gfx_t *g, int right_x, int y,
                            const text_run_t *runs, int count,
                            gfx_color_t color)
{
    int x = right_x - runs_width(runs, count);
    for (int i = 0; i < count; ++i) {
        x = gfx_text(g, runs[i].font, x, y, runs[i].text, color);
    }
}

// --- Icons -------------------------------------------------------------------

static void icon_battery(gfx_t *g, int x, int y)
{
    gfx_round_rect(g, x, y, 15, 10, 2, 1, GFX_BLACK);
    gfx_fill_rect(g, x + 15, y + 3, 2, 4, GFX_BLACK);
    const gfx_point_t bolt[] = {{x + 8, y + 1}, {x + 4, y + 5}, {x + 7, y + 5},
                                {x + 6, y + 9}, {x + 11, y + 4}, {x + 8, y + 4}};
    gfx_fill_polygon(g, bolt, 6, GFX_BLACK);
}

static void icon_drop(gfx_t *g, int cx, int cy)
{
    // Tip at the top, round belly centred on (cx, cy).
    gfx_point_t pts[20];
    int n = 0;
    pts[n++] = (gfx_point_t){cx, cy - 10};
    for (int deg = -40; deg <= 220; deg += 20) {
        const float a = deg * (float)M_PI / 180.0f;
        pts[n++] = (gfx_point_t){cx + (int)lroundf(5.5f * cosf(a)),
                                 cy + (int)lroundf(5.5f * sinf(a))};
    }
    gfx_polygon(g, pts, n, 1, GFX_BLACK);
}

static void icon_sun(gfx_t *g, int cx, int cy)
{
    gfx_circle(g, cx, cy, 3, 1, GFX_BLACK);
    for (int i = 0; i < 8; ++i) {
        const float a = i * (float)M_PI / 4.0f;
        gfx_line(g, cx + (int)lroundf(5.5f * cosf(a)),
                 cy + (int)lroundf(5.5f * sinf(a)),
                 cx + (int)lroundf(7.5f * cosf(a)),
                 cy + (int)lroundf(7.5f * sinf(a)), 1, GFX_BLACK);
    }
}

static void icon_pin(gfx_t *g, int cx, int cy, gfx_color_t color,
                     gfx_color_t hole)
{
    gfx_fill_circle(g, cx, cy, 5, color);
    const gfx_point_t tip[] = {{cx - 5, cy + 2}, {cx + 6, cy + 2},
                               {cx, cy + 10}};
    gfx_fill_polygon(g, tip, 3, color);
    gfx_fill_circle(g, cx, cy, 1, hole);
}

// --- Data-status tags --------------------------------------------------------

// A small rounded tag after a section title, `baseline` being the title's
// baseline. Red and filled for stale data, black outline for no data.
// Returns the tag's right edge.
static int draw_tag(gfx_t *g, int x, int baseline, const char *text,
                    bool stale)
{
    const gfx_font_t *font = &font_sans_bold_11;
    const int w = gfx_text_width(font, text) + 12;
    const int h = 17;
    const int y = baseline - 13;
    if (stale) {
        gfx_fill_round_rect(g, x, y, w, h, 4, GFX_RED);
        gfx_text(g, font, x + 6, y + 13, text, GFX_WHITE);
    } else {
        gfx_round_rect(g, x, y, w, h, 4, 1, GFX_BLACK);
        gfx_text(g, font, x + 6, y + 13, text, GFX_BLACK);
    }
    return x + w;
}

// Tag for a section's status; nothing for fresh data. `with_since` adds the
// time of the last reading where the section has room for it.
static void draw_status_tag(gfx_t *g, int x, int baseline,
                            const dashboard_status_t *st, bool with_since)
{
    if (st->state == DASH_NO_DATA) {
        draw_tag(g, x, baseline, "NO DATA", false);
    } else if (st->state == DASH_STALE) {
        char text[48];
        if (with_since && st->since[0]) {
            snprintf(text, sizeof(text), "NOT UPDATED · %s", st->since);
        } else {
            snprintf(text, sizeof(text), "NOT UPDATED");
        }
        draw_tag(g, x, baseline, text, true);
    }
}

// --- Sections ----------------------------------------------------------------

static void draw_header(gfx_t *g, const dashboard_model_t *m)
{
    const gfx_color_t color = m->status_problem ? GFX_RED : GFX_BLACK;
    gfx_text(g, &font_sans_bold_20, PAD_X, 26,
             m->date[0] ? m->date : "Almanac", GFX_BLACK);
    const text_run_t when[] = {
        {&font_sans_regular_14, m->status_lead},
        {&font_sans_bold_14, m->status_bold},
    };
    draw_runs_right(g, LEFT_EDGE, 24, when, 2, color);

    // The tail gets its own line; it starts with the " · " that joined it to
    // the bold run, which a line break replaces.
    const char *tail = m->status_tail;
    if (strncmp(tail, " · ", 4) == 0) {
        tail += 4;
    }
    gfx_text(g, &font_sans_regular_13, PAD_X, 48, tail, color);
    gfx_fill_rect(g, 0, HEADER_H, LEFT_W, 3, GFX_BLACK);
}

static void draw_bar(gfx_t *g, int x, int y, int w, int h, int percent,
                     gfx_color_t fill)
{
    if (percent < 0) {
        percent = 0;
    }
    if (percent > 100) {
        percent = 100;
    }
    gfx_rect(g, x, y, w, h, 2, GFX_BLACK);
    const int inset = 4;
    const int inner_w = w - 2 * inset;
    gfx_fill_rect(g, x + inset, y + inset, inner_w * percent / 100,
                  h - 2 * inset, fill);
}

static void draw_battery(gfx_t *g, const dashboard_model_t *m)
{
    const dashboard_status_t *st = &m->battery_status;
    const bool have = st->state != DASH_NO_DATA;
    const int x = PAD_X;
    const int baseline = BATTERY_Y + 27;
    icon_battery(g, x, baseline - 10);
    const int title_end = gfx_text(g, &font_sans_bold_14, x + 21, baseline,
                                   "Battery", GFX_BLACK);
    draw_status_tag(g, title_end + 8, baseline, st, false);

    if (have) {
        char pct[8];
        snprintf(pct, sizeof(pct), "%d", m->battery_percent);
        const text_run_t runs[] = {
            {&font_sans_bold_28, pct},
            {&font_sans_bold_18, "%"},
        };
        draw_runs_right(g, LEFT_EDGE, baseline + 2, runs, 2, GFX_BLACK);
    } else {
        gfx_text_right(g, &font_sans_bold_28, LEFT_EDGE, baseline + 2, "--",
                       GFX_BLACK);
    }

    draw_bar(g, x, BATTERY_Y + 44, LEFT_EDGE - x, 22,
             have ? m->battery_percent : 0, GFX_BLACK);

    if (st->state == DASH_STALE) {
        char text[48];
        snprintf(text, sizeof(text), "Last reading %s", st->since);
        gfx_text(g, &font_sans_bold_14, x, BATTERY_Y + 90, text, GFX_RED);
    } else {
        gfx_text(g, &font_sans_regular_14, x, BATTERY_Y + 90,
                 have ? m->battery_detail : "No reading yet", GFX_BLACK);
    }
}

static void draw_tanks(gfx_t *g, const dashboard_model_t *m)
{
    const dashboard_status_t *st = &m->tanks_status;
    const bool have = st->state != DASH_NO_DATA;
    const int x = PAD_X;
    const int baseline = TANKS_Y + RULE_W + 25;
    icon_drop(g, x + 6, baseline - 5);
    const int title_end = gfx_text(g, &font_sans_bold_14, x + 22, baseline,
                                   "Water Tanks", GFX_BLACK);
    draw_status_tag(g, title_end + 8, baseline, st, false);

    for (int i = 0; i < DASHBOARD_TANK_COUNT; ++i) {
        const dashboard_tank_t *t = &m->tanks[i];
        const int cy = baseline + 30 + i * 33;
        // A low tank is a warning, not a fault: yellow fill, black text
        // (yellow text is too faint on white).
        // Empty fresh / full waste: label and value go red (an empty bar has
        // nothing to colour).
        const gfx_color_t fill = have && t->warn ? GFX_YELLOW : GFX_BLACK;
        const gfx_color_t text = have && t->alert ? GFX_RED : GFX_BLACK;
        gfx_text(g, &font_sans_regular_14, x, cy + 5, t->label, text);
        draw_bar(g, x + 56, cy - 12, 160, 24, have ? t->percent : 0, fill);
        char value[8];
        if (have) {
            snprintf(value, sizeof(value), "%d%%", t->percent);
        } else {
            snprintf(value, sizeof(value), "--");
        }
        gfx_text_right(g, &font_sans_bold_18, LEFT_EDGE, cy + 6, value, text);
    }
}

static void draw_daylight(gfx_t *g, const dashboard_model_t *m)
{
    const int top = DAYLIGHT_Y + RULE_W;
    const int x = PAD_X;
    icon_sun(g, x + 7, top + 19);
    gfx_text(g, &font_sans_bold_14, x + 21, top + 24, "Daylight", GFX_BLACK);

    const text_run_t runs[] = {
        {&font_sans_regular_14, m->daylight_lead},
        {&font_sans_bold_14, m->daylight_bold},
        {&font_sans_regular_14, m->daylight_tail},
    };
    draw_runs_right(g, LEFT_EDGE, top + 24, runs, 3, GFX_BLACK);

    // Horizon and the sun's path across the sky.
    const int horizon = DASHBOARD_HEIGHT - 28;
    const int arc_x0 = 40;
    const int arc_x1 = LEFT_W - 40;
    const float arc_h = 78.0f;
    gfx_fill_rect(g, PAD_X, horizon, LEFT_W - 2 * PAD_X, 2, GFX_BLACK);

    int phase = 0;
    int prev_x = arc_x0;
    int prev_y = horizon;
    for (int i = 1; i <= 120; ++i) {
        const float t = i / 120.0f;
        const int px = arc_x0 + (int)lroundf(t * (arc_x1 - arc_x0));
        const int py = horizon - (int)lroundf(arc_h * sinf((float)M_PI * t));
        gfx_dashed_line(g, prev_x, prev_y, px, py, 2, 4, 4, &phase,
                        GFX_BLACK);
        prev_x = px;
        prev_y = py;
    }

    if (m->daylight_known && m->sun_progress >= 0.0f &&
        m->sun_progress <= 1.0f) {
        const float t = m->sun_progress;
        const int sx = arc_x0 + (int)lroundf(t * (arc_x1 - arc_x0));
        const int sy = horizon - (int)lroundf(arc_h * sinf((float)M_PI * t));
        gfx_fill_rect(g, sx - 1, sy, 2, horizon - sy, GFX_BLACK);
        gfx_fill_circle(g, sx, sy, 16, GFX_WHITE);
        gfx_fill_circle(g, sx, sy, 15, GFX_YELLOW);
        gfx_circle(g, sx, sy, 15, 2, GFX_BLACK);
    }
}

static void draw_tiles(gfx_t *g, const dashboard_model_t *m)
{
    const int top = TILES_Y + RULE_W;
    const int span = DASHBOARD_WIDTH - RIGHT_X;
    for (int i = 0; i < DASHBOARD_TILE_COUNT; ++i) {
        const int x0 = RIGHT_X + span * i / DASHBOARD_TILE_COUNT;
        if (i > 0) {
            gfx_fill_rect(g, x0 - 1, top, RULE_W, DASHBOARD_HEIGHT - top,
                          GFX_BLACK);
        }
        const dashboard_tile_t *t = &m->tiles[i];
        const bool have = t->status.state != DASH_NO_DATA;
        const int x = x0 + 13;
        gfx_text(g, &font_sans_regular_13, x, top + 23, t->label, GFX_BLACK);
        const int after =
            gfx_text(g, &font_sans_bold_28, x - 1, top + 59,
                     have ? t->value : "--", GFX_BLACK);
        if (have && t->unit[0]) {
            gfx_text(g, &font_sans_bold_18, after + 4, top + 59, t->unit,
                     GFX_BLACK);
        }
        if (t->status.state == DASH_STALE) {
            gfx_text(g, &font_sans_bold_12, x, top + 81, "Not updated",
                     GFX_RED);
        } else {
            gfx_text(g, &font_sans_regular_12, x, top + 81,
                     have ? t->detail : "No reading yet", GFX_BLACK);
        }
    }
}

// The location band under the map: campground name, then coordinates with
// altitude and level on the same line.
static void draw_footer(gfx_t *g, const dashboard_model_t *m)
{
    const dashboard_status_t *st = &m->location_status;
    const int x = RIGHT_X + PAD_X;
    gfx_fill_rect(g, RIGHT_X, FOOTER_Y, DASHBOARD_WIDTH - RIGHT_X, FOOTER_H,
                  GFX_BLACK);
    icon_pin(g, RIGHT_X + 22, FOOTER_Y + 12, GFX_RED, GFX_BLACK);
    gfx_text(g, &font_sans_regular_13, RIGHT_X + 36, FOOTER_Y + 21,
             m->place[0] ? m->place : "Location", GFX_WHITE);

    const int line2 = FOOTER_Y + 43;
    if (st->state == DASH_NO_DATA) {
        gfx_text(g, &font_mono_bold_17, x, line2, "Position unknown",
                 GFX_WHITE);
        gfx_text_right(g, &font_sans_bold_12, RIGHT_EDGE, line2,
                       "No GPS reading yet", GFX_YELLOW);
        return;
    }
    gfx_text(g, &font_mono_bold_17, x, line2, m->coordinates, GFX_WHITE);
    if (st->state == DASH_STALE) {
        gfx_text_right(g, &font_sans_bold_12, RIGHT_EDGE, line2, "Not updated",
                       GFX_YELLOW);
    } else {
        gfx_text_right(g, &font_sans_regular_12, RIGHT_EDGE, line2,
                       m->position_detail, GFX_WHITE);
    }
}

void dashboard_render(gfx_t *g, const dashboard_model_t *m)
{
    gfx_clear(g, GFX_WHITE);

    draw_header(g, m);
    draw_battery(g, m);
    gfx_fill_rect(g, 0, TANKS_Y, LEFT_W, RULE_W, GFX_BLACK);
    draw_tanks(g, m);
    gfx_fill_rect(g, 0, DAYLIGHT_Y, LEFT_W, RULE_W, GFX_BLACK);
    draw_daylight(g, m);
    gfx_fill_rect(g, LEFT_W, 0, DIVIDER_W, DASHBOARD_HEIGHT, GFX_BLACK);

    campmap_draw(g, MAP_X, MAP_Y, m->map_view, m->map, m->have_position,
                 m->latitude, m->longitude);
    draw_footer(g, m);
    gfx_fill_rect(g, RIGHT_X, TILES_Y, DASHBOARD_WIDTH - RIGHT_X, RULE_W,
                  GFX_BLACK);
    draw_tiles(g, m);
}
