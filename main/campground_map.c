#include "campground_map.h"

#include <math.h>

#include "fonts/fonts.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// All coordinates below are relative to the map's top-left corner.

// Loop road: outer edge, and the two blocks of sites it surrounds.
#define LOOP_X 33
#define LOOP_Y 83
#define LOOP_W 205
#define LOOP_H 250
#define LOOP_R 16
#define BLOCK_X 46
#define BLOCK_W 178
#define BLOCK_TOP_Y 96
#define BLOCK_TOP_H 108
#define BLOCK_BOTTOM_Y 217
#define BLOCK_BOTTOM_H 103
#define BLOCK_R 6
#define ROAD_LINE 3

// Entrance road leaving the bottom of the loop.
#define ENTRANCE_X 128
#define ENTRANCE_W 14

// Rows of pads inside the blocks.
#define PADS_PER_ROW 9
#define PAD_FIRST_X 69
#define PAD_PITCH 16
#define PAD_W 10
#define PAD_H 18
#define PAD_ANGLE (-25.0f)
// Which pad in the bottom block's top row is ours.
#define OUR_PAD_INDEX 3

typedef struct {
    int ox;
    int oy;
    gfx_t *g;
} map_ctx_t;

static void rotated_rect(const map_ctx_t *m, float cx, float cy, float w,
                         float h, float angle_deg, gfx_color_t fill)
{
    const float a = angle_deg * (float)M_PI / 180.0f;
    const float c = cosf(a);
    const float s = sinf(a);
    const float hx[4] = {-w / 2, w / 2, w / 2, -w / 2};
    const float hy[4] = {-h / 2, -h / 2, h / 2, h / 2};
    gfx_point_t pts[4];
    for (int i = 0; i < 4; ++i) {
        pts[i].x = m->ox + (int)lroundf(cx + hx[i] * c - hy[i] * s);
        pts[i].y = m->oy + (int)lroundf(cy + hx[i] * s + hy[i] * c);
    }
    gfx_fill_polygon(m->g, pts, 4, fill);
    gfx_polygon(m->g, pts, 4, 2, GFX_BLACK);
}

static void pad_row(const map_ctx_t *m, int cy, int highlight_index)
{
    for (int i = 0; i < PADS_PER_ROW; ++i) {
        const gfx_color_t fill = i == highlight_index ? GFX_RED : GFX_WHITE;
        rotated_rect(m, PAD_FIRST_X + i * PAD_PITCH, cy, PAD_W, PAD_H,
                     PAD_ANGLE, fill);
    }
}

static void outlined_circle(const map_ctx_t *m, int x, int y, int r,
                            gfx_color_t fill)
{
    gfx_fill_circle(m->g, m->ox + x, m->oy + y, r, fill);
    gfx_circle(m->g, m->ox + x, m->oy + y, r, 2, GFX_BLACK);
}

// A clump of three trees. Autumn clumps get two yellow crowns.
static void tree_clump(const map_ctx_t *m, int x, int y, bool autumn)
{
    const gfx_color_t crown = autumn ? GFX_YELLOW : GFX_WHITE;
    outlined_circle(m, x + 1, y - 4, 8, crown);
    outlined_circle(m, x - 6, y + 3, 7, crown);
    outlined_circle(m, x + 8, y + 3, 7, GFX_WHITE);
}

// Filled label with centred text.
static void tag(const map_ctx_t *m, int cx, int cy, const char *text,
                gfx_color_t bg, gfx_color_t fg)
{
    const gfx_font_t *font = &font_sans_bold_12;
    const int w = gfx_text_width(font, text) + 14;
    const int h = 18;
    const int x = m->ox + cx - w / 2;
    const int y = m->oy + cy - h / 2;
    gfx_fill_round_rect(m->g, x, y, w, h, 2, bg);
    gfx_text_center(m->g, font, m->ox + cx, y + 13, text, fg);
}

static void pond(const map_ctx_t *m)
{
    const int cx = m->ox + 78;
    const int cy = m->oy + 38;
    const int rx = 62;
    const int ry = 23;
    gfx_fill_ellipse(m->g, cx, cy, rx, ry, GFX_WHITE);

    // Ripples: rows of short sine waves, clipped to the inside of the shore.
    const float inner_rx = rx - 3.0f;
    const float inner_ry = ry - 3.0f;
    for (int row = -ry + 5; row <= ry - 4; row += 5) {
        float prev = row + 1.2f * sinf(2.0f * (float)M_PI * (cx - rx) / 9.0f);
        for (int dx = -rx; dx <= rx; ++dx) {
            const float wave =
                row + 1.2f * sinf(2.0f * (float)M_PI * (cx + dx) / 9.0f);
            const int y0 = (int)lroundf(fminf(prev, wave));
            const int y1 = (int)lroundf(fmaxf(prev, wave));
            for (int dy = y0; dy <= y1; ++dy) {
                const float nx = dx / inner_rx;
                const float ny = dy / inner_ry;
                if (nx * nx + ny * ny <= 1.0f) {
                    gfx_pixel(m->g, cx + dx, cy + dy, GFX_BLACK);
                }
            }
            prev = wave;
        }
    }
    gfx_ellipse(m->g, cx, cy, rx, ry, 2, GFX_BLACK);

    const gfx_font_t *font = &font_sans_bolditalic_11;
    const int w = gfx_text_width(font, "Pond") + 8;
    gfx_fill_rect(m->g, cx - w / 2, cy - 7, w, 14, GFX_WHITE);
    gfx_text_center(m->g, font, cx, cy + 4, "Pond", GFX_BLACK);
}

static void compass(const map_ctx_t *m)
{
    const int cx = m->ox + 251;
    const int cy = m->oy + 26;
    gfx_circle(m->g, cx, cy, 13, 2, GFX_BLACK);
    const gfx_point_t arrow[] = {
        {cx, cy - 8}, {cx + 6, cy + 7}, {cx, cy + 3}, {cx - 6, cy + 7}};
    gfx_fill_polygon(m->g, arrow, 4, GFX_BLACK);
    gfx_text_center(m->g, &font_sans_bold_10, cx, m->oy + 10, "N",
                    GFX_BLACK);
}

static void roads(const map_ctx_t *m)
{
    gfx_t *g = m->g;
    const int ox = m->ox;
    const int oy = m->oy;
    gfx_round_rect(g, ox + LOOP_X, oy + LOOP_Y, LOOP_W, LOOP_H, LOOP_R,
                   ROAD_LINE, GFX_BLACK);
    gfx_round_rect(g, ox + BLOCK_X, oy + BLOCK_TOP_Y, BLOCK_W, BLOCK_TOP_H,
                   BLOCK_R, ROAD_LINE, GFX_BLACK);
    gfx_round_rect(g, ox + BLOCK_X, oy + BLOCK_BOTTOM_Y, BLOCK_W,
                   BLOCK_BOTTOM_H, BLOCK_R, ROAD_LINE, GFX_BLACK);

    // Entrance: open the loop's bottom edge and run two kerb lines down to
    // the bottom of the map.
    const int loop_bottom = oy + LOOP_Y + LOOP_H;
    gfx_fill_rect(g, ox + ENTRANCE_X + ROAD_LINE, loop_bottom - ROAD_LINE,
                  ENTRANCE_W - ROAD_LINE, ROAD_LINE, GFX_WHITE);
    gfx_fill_rect(g, ox + ENTRANCE_X, loop_bottom - ROAD_LINE, ROAD_LINE,
                  CAMPGROUND_MAP_HEIGHT, GFX_BLACK);
    gfx_fill_rect(g, ox + ENTRANCE_X + ENTRANCE_W, loop_bottom - ROAD_LINE,
                  ROAD_LINE, CAMPGROUND_MAP_HEIGHT, GFX_BLACK);
}

static void sites(const map_ctx_t *m)
{
    pad_row(m, 110, -1);
    pad_row(m, 190, -1);
    pad_row(m, 231, OUR_PAD_INDEX);
    pad_row(m, 306, -1);

    // Pull-through sites outside the loop.
    for (int i = 0; i < 12; ++i) {
        rotated_rect(m, 250, 108 + i * 17.6f, 19, 10, -25.0f, GFX_WHITE);
    }
    for (int i = 0; i < 5; ++i) {
        rotated_rect(m, 19, 236 + i * 19, 19, 10, -25.0f, GFX_WHITE);
    }
}

// Dashed route from our site to the dump station.
static void dump_route(const map_ctx_t *m)
{
    const gfx_point_t route[] = {
        {118, 210}, {41, 210}, {41, 325}, {135, 325}, {135, 367}, {112, 367},
    };
    int phase = 0;
    for (size_t i = 0; i + 1 < sizeof(route) / sizeof(route[0]); ++i) {
        gfx_dashed_line(m->g, m->ox + route[i].x, m->oy + route[i].y,
                        m->ox + route[i + 1].x, m->oy + route[i + 1].y, 3, 5,
                        3, &phase, GFX_RED);
    }
}

static void our_site_tag(const map_ctx_t *m, const char *label)
{
    const int pad_x = PAD_FIRST_X + OUR_PAD_INDEX * PAD_PITCH;
    const int cx = pad_x;
    const int cy = 262;
    // Leader line from the pad down to the tag.
    gfx_fill_rect(m->g, m->ox + pad_x, m->oy + 236, 1, cy - 236, GFX_BLACK);

    const gfx_font_t *font = &font_sans_bold_12;
    const int w = gfx_text_width(font, label) + 14;
    const int h = 18;
    const int x = m->ox + cx - w / 2;
    const int y = m->oy + cy - h / 2;
    gfx_fill_round_rect(m->g, x, y, w, h, h / 2, GFX_WHITE);
    gfx_round_rect(m->g, x, y, w, h, h / 2, 2, GFX_RED);
    gfx_text_center(m->g, font, m->ox + cx, y + 13, label, GFX_RED);
}

void campground_map_draw(gfx_t *g, int x, int y, const char *site_label)
{
    const map_ctx_t m = {.ox = x, .oy = y, .g = g};
    gfx_set_clip(g, x, y, CAMPGROUND_MAP_WIDTH, CAMPGROUND_MAP_HEIGHT);

    pond(&m);
    roads(&m);
    sites(&m);
    dump_route(&m);

    static const struct {
        short x, y;
        bool autumn;
    } trees[] = {
        {151, 33, false}, {220, 42, true},  {16, 122, true},
        {21, 172, false}, {117, 154, false}, {190, 151, true},
        {101, 268, true}, {170, 272, false}, {135, 284, false},
        {18, 381, true},  {71, 394, false}, {204, 383, true},
        {251, 371, false},
    };
    for (size_t i = 0; i < sizeof(trees) / sizeof(trees[0]); ++i) {
        tree_clump(&m, trees[i].x, trees[i].y, trees[i].autumn);
    }

    tag(&m, 135, 151, "Bath", GFX_BLACK, GFX_WHITE);
    tag(&m, 90, 368, "Dump", GFX_RED, GFX_WHITE);
    tag(&m, 175, 367, "Office", GFX_BLACK, GFX_WHITE);
    our_site_tag(&m, site_label);
    compass(&m);

    gfx_reset_clip(g);
}
