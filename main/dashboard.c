#include "dashboard.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "campground_map.h"
#include "fonts/fonts.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// --- Layout ----------------------------------------------------------------

#define MAP_X 0
#define MAP_Y 0
#define FOOTER_Y CAMPGROUND_MAP_HEIGHT
#define LEFT_W CAMPGROUND_MAP_WIDTH

#define DIVIDER_W 3  // between the map and the right-hand panels
#define RULE_W 2     // between sections on the right
#define RIGHT_X (LEFT_W + DIVIDER_W)
#define RIGHT_EDGE (DASHBOARD_WIDTH - 12)  // right margin for text
#define PAD_X 14                           // left margin inside a section

#define HEADER_H 35
#define ALERT_Y (HEADER_H + 3)
#define ALERT_H 29
#define MID_Y (ALERT_Y + ALERT_H)
#define MID_SPLIT_X 469
#define DAYLIGHT_Y 251
#define TILES_Y 386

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

static void icon_warning(gfx_t *g, int x, int y, gfx_color_t fg,
                         gfx_color_t bg)
{
    const gfx_point_t tri[] = {{x + 8, y}, {x + 16, y + 15}, {x, y + 15}};
    gfx_fill_polygon(g, tri, 3, fg);
    gfx_fill_rect(g, x + 7, y + 5, 2, 5, bg);
    gfx_fill_rect(g, x + 7, y + 11, 2, 2, bg);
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

// --- Sections ----------------------------------------------------------------

static void draw_header(gfx_t *g, const dashboard_model_t *m)
{
    gfx_text(g, &font_sans_bold_20, RIGHT_X + PAD_X, 26, m->date, GFX_BLACK);
    const text_run_t runs[] = {
        {&font_sans_regular_14, "As of "},
        {&font_sans_bold_14, m->as_of},
        {&font_sans_regular_14, " · next "},
        {&font_sans_regular_14, m->next_update},
    };
    draw_runs_right(g, RIGHT_EDGE, 24, runs, 4, GFX_BLACK);
    gfx_fill_rect(g, RIGHT_X, HEADER_H, DASHBOARD_WIDTH - RIGHT_X, 3,
                  GFX_BLACK);
}

static void draw_alert(gfx_t *g, const dashboard_model_t *m)
{
    if (m->alert[0] == '\0') {
        return;
    }
    gfx_fill_rect(g, RIGHT_X, ALERT_Y, DASHBOARD_WIDTH - RIGHT_X, ALERT_H,
                  GFX_RED);
    icon_warning(g, RIGHT_X + PAD_X, ALERT_Y + 7, GFX_WHITE, GFX_RED);
    gfx_text(g, &font_sans_bold_16, RIGHT_X + PAD_X + 24, ALERT_Y + 21,
             m->alert, GFX_WHITE);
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
    const int x = RIGHT_X + PAD_X;
    icon_battery(g, x, MID_Y + 15);
    gfx_text(g, &font_sans_bold_14, x + 21, MID_Y + 25, "Battery", GFX_BLACK);

    char pct[8];
    snprintf(pct, sizeof(pct), "%d", m->battery_percent);
    const int after = gfx_text(g, &font_sans_bold_74, x - 2, MID_Y + 102, pct,
                               GFX_BLACK);
    gfx_text(g, &font_sans_bold_28, after + 2, MID_Y + 102, "%", GFX_BLACK);

    draw_bar(g, x, MID_Y + 127, 170, 22, m->battery_percent, GFX_BLACK);
    gfx_text(g, &font_sans_regular_14, x, MID_Y + 171, m->battery_detail,
             GFX_BLACK);
}

static void draw_tanks(gfx_t *g, const dashboard_model_t *m)
{
    const int x = MID_SPLIT_X + RULE_W + PAD_X;
    icon_drop(g, x + 6, MID_Y + 20);
    gfx_text(g, &font_sans_bold_14, x + 22, MID_Y + 25, "Water Tanks",
             GFX_BLACK);

    for (int i = 0; i < DASHBOARD_TANK_COUNT; ++i) {
        const dashboard_tank_t *t = &m->tanks[i];
        const int cy = MID_Y + 56 + i * 39;
        const gfx_color_t accent = t->alarm ? GFX_RED : GFX_BLACK;
        gfx_text(g, &font_sans_regular_15, x, cy + 5, t->label, GFX_BLACK);
        draw_bar(g, 537, cy - 13, 190, 27, t->percent, accent);
        char value[8];
        snprintf(value, sizeof(value), "%d%%", t->percent);
        gfx_text_right(g, &font_sans_bold_20, RIGHT_EDGE, cy + 7, value,
                       accent);
    }
}

static void draw_daylight(gfx_t *g, const dashboard_model_t *m)
{
    const int top = DAYLIGHT_Y + RULE_W;
    const int x = RIGHT_X + PAD_X;
    icon_sun(g, x + 7, top + 19);
    gfx_text(g, &font_sans_bold_14, x + 21, top + 24, "Daylight", GFX_BLACK);

    char solar[32];
    snprintf(solar, sizeof(solar), " · %s", m->solar_today);
    const text_run_t runs[] = {
        {&font_sans_regular_14, "Sunset in "},
        {&font_sans_bold_14, m->sunset_in},
        {&font_sans_regular_14, solar},
    };
    draw_runs_right(g, RIGHT_EDGE, top + 24, runs, 3, GFX_BLACK);

    // Horizon and the sun's path across the sky.
    const int horizon = 366;
    const int arc_x0 = 336;
    const int arc_x1 = 731;
    const float arc_h = 74.0f;
    gfx_fill_rect(g, 306, horizon, 458, 2, GFX_BLACK);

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

    if (m->sun_progress >= 0.0f && m->sun_progress <= 1.0f) {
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
        const int x = x0 + 13;
        gfx_text(g, &font_sans_regular_13, x, top + 23, t->label, GFX_BLACK);
        const int after =
            gfx_text(g, &font_sans_bold_28, x - 1, top + 59, t->value,
                     GFX_BLACK);
        if (t->unit[0]) {
            gfx_text(g, &font_sans_bold_18, after + 4, top + 59, t->unit,
                     GFX_BLACK);
        }
        gfx_text(g, &font_sans_regular_12, x, top + 81, t->detail, GFX_BLACK);
    }
}

static void draw_footer(gfx_t *g, const dashboard_model_t *m)
{
    gfx_fill_rect(g, 0, FOOTER_Y, LEFT_W, DASHBOARD_HEIGHT - FOOTER_Y,
                  GFX_BLACK);
    icon_pin(g, 22, FOOTER_Y + 16, GFX_RED, GFX_BLACK);
    gfx_text(g, &font_sans_regular_13, 36, FOOTER_Y + 25, m->place,
             GFX_WHITE);
    gfx_text(g, &font_mono_bold_17, 14, FOOTER_Y + 47, m->coordinates,
             GFX_WHITE);
    gfx_text(g, &font_sans_regular_12, 14, FOOTER_Y + 67, m->position_detail,
             GFX_WHITE);
}

void dashboard_render(gfx_t *g, const dashboard_model_t *m)
{
    gfx_clear(g, GFX_WHITE);

    campground_map_draw(g, MAP_X, MAP_Y, m->site_label);
    draw_footer(g, m);
    gfx_fill_rect(g, LEFT_W, 0, DIVIDER_W, DASHBOARD_HEIGHT, GFX_BLACK);

    draw_header(g, m);
    draw_alert(g, m);
    draw_battery(g, m);
    gfx_fill_rect(g, MID_SPLIT_X, MID_Y, RULE_W, DAYLIGHT_Y - MID_Y,
                  GFX_BLACK);
    draw_tanks(g, m);
    gfx_fill_rect(g, RIGHT_X, DAYLIGHT_Y, DASHBOARD_WIDTH - RIGHT_X, RULE_W,
                  GFX_BLACK);
    draw_daylight(g, m);
    gfx_fill_rect(g, RIGHT_X, TILES_Y, DASHBOARD_WIDTH - RIGHT_X, RULE_W,
                  GFX_BLACK);
    draw_tiles(g, m);
}

// --- Demo data ---------------------------------------------------------------

#define COPY(dst, src) snprintf((dst), sizeof(dst), "%s", (src))

void dashboard_model_demo(dashboard_model_t *m)
{
    memset(m, 0, sizeof(*m));
    COPY(m->date, "Thu, Nov 5");
    COPY(m->as_of, "14:30");
    COPY(m->next_update, "14:45");
    COPY(m->alert, "Rear Hatch Open · Black Tank 82%");

    m->battery_percent = 87;
    COPY(m->battery_detail, "Charging · full ~16:10");

    static const dashboard_tank_t tanks[DASHBOARD_TANK_COUNT] = {
        {"Fresh", 72, false},
        {"Grey", 41, false},
        {"Black", 82, true},
    };
    memcpy(m->tanks, tanks, sizeof(tanks));

    COPY(m->sunset_in, "2h 22m");
    COPY(m->solar_today, "1.84 kWh so far");
    m->sun_progress = 0.77f;

    static const dashboard_tile_t tiles[DASHBOARD_TILE_COUNT] = {
        {"Inside", "71°F", "", "Heat to 70°F"},
        {"Outside", "58°F", "", "44% RH inside"},
        {"Air", "Good", "", "CO₂ under 1000"},
        {"Load · 15 min", "~190", "W", "Lights 3 on"},
    };
    memcpy(m->tiles, tiles, sizeof(tiles));

    COPY(m->place, "Cottonwood Bend · Site 27");
    COPY(m->site_label, "Site 27");
    COPY(m->coordinates, "39.74° N, 104.99° W");
    COPY(m->position_detail, "6,412 ft · Tilted right 1.8°");
}
