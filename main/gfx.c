#include "gfx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

void gfx_init(gfx_t *g, uint8_t *buf, int width, int height)
{
    g->buf = buf;
    g->width = width;
    g->height = height;
    gfx_reset_clip(g);
}

void gfx_reset_clip(gfx_t *g)
{
    g->clip_x0 = 0;
    g->clip_y0 = 0;
    g->clip_x1 = g->width;
    g->clip_y1 = g->height;
}

void gfx_set_clip(gfx_t *g, int x, int y, int w, int h)
{
    g->clip_x0 = x < 0 ? 0 : x;
    g->clip_y0 = y < 0 ? 0 : y;
    g->clip_x1 = x + w > g->width ? g->width : x + w;
    g->clip_y1 = y + h > g->height ? g->height : y + h;
}

void gfx_clear(gfx_t *g, gfx_color_t color)
{
    memset(g->buf, (int)(color * 0x55), gfx_buffer_size(g->width, g->height));
}

static inline void put(gfx_t *g, int x, int y, gfx_color_t color)
{
    if (x < g->clip_x0 || x >= g->clip_x1 || y < g->clip_y0 ||
        y >= g->clip_y1) {
        return;
    }
    const size_t index = (size_t)y * (size_t)g->width + (size_t)x;
    const unsigned shift = 6u - 2u * (unsigned)(index & 3u);
    uint8_t *byte = &g->buf[index >> 2];
    *byte = (uint8_t)((*byte & ~(3u << shift)) | ((unsigned)color << shift));
}

void gfx_pixel(gfx_t *g, int x, int y, gfx_color_t color)
{
    put(g, x, y, color);
}

gfx_color_t gfx_get_pixel(const gfx_t *g, int x, int y)
{
    if (x < 0 || x >= g->width || y < 0 || y >= g->height) {
        return GFX_WHITE;
    }
    const size_t index = (size_t)y * (size_t)g->width + (size_t)x;
    const unsigned shift = 6u - 2u * (unsigned)(index & 3u);
    return (gfx_color_t)((g->buf[index >> 2] >> shift) & 3u);
}

void gfx_fill_rect(gfx_t *g, int x, int y, int w, int h, gfx_color_t color)
{
    int x0 = x < g->clip_x0 ? g->clip_x0 : x;
    int y0 = y < g->clip_y0 ? g->clip_y0 : y;
    int x1 = x + w > g->clip_x1 ? g->clip_x1 : x + w;
    int y1 = y + h > g->clip_y1 ? g->clip_y1 : y + h;
    for (int py = y0; py < y1; ++py) {
        for (int px = x0; px < x1; ++px) {
            put(g, px, py, color);
        }
    }
}

void gfx_rect(gfx_t *g, int x, int y, int w, int h, int thickness,
              gfx_color_t color)
{
    gfx_fill_rect(g, x, y, w, thickness, color);
    gfx_fill_rect(g, x, y + h - thickness, w, thickness, color);
    gfx_fill_rect(g, x, y, thickness, h, color);
    gfx_fill_rect(g, x + w - thickness, y, thickness, h, color);
}

// --- Rounded rectangles ----------------------------------------------------

// Is the centre of pixel (px, py) inside the rounded rectangle?
static bool in_round_rect(float px, float py, float x, float y, float w,
                          float h, float r)
{
    if (px < x || px >= x + w || py < y || py >= y + h) {
        return false;
    }
    if (r <= 0) {
        return true;
    }
    float cx = px < x + r ? x + r : (px > x + w - r ? x + w - r : px);
    float cy = py < y + r ? y + r : (py > y + h - r ? y + h - r : py);
    float dx = px - cx;
    float dy = py - cy;
    return dx * dx + dy * dy <= r * r;
}

void gfx_fill_round_rect(gfx_t *g, int x, int y, int w, int h, int radius,
                         gfx_color_t color)
{
    for (int py = y; py < y + h; ++py) {
        for (int px = x; px < x + w; ++px) {
            if (in_round_rect(px + 0.5f, py + 0.5f, x, y, w, h, radius)) {
                put(g, px, py, color);
            }
        }
    }
}

void gfx_round_rect(gfx_t *g, int x, int y, int w, int h, int radius,
                    int thickness, gfx_color_t color)
{
    const int t = thickness;
    const int inner_r = radius - t > 0 ? radius - t : 0;
    for (int py = y; py < y + h; ++py) {
        for (int px = x; px < x + w; ++px) {
            const float cx = px + 0.5f;
            const float cy = py + 0.5f;
            if (in_round_rect(cx, cy, x, y, w, h, radius) &&
                !in_round_rect(cx, cy, x + t, y + t, w - 2 * t, h - 2 * t,
                               inner_r)) {
                put(g, px, py, color);
            }
        }
    }
}

// --- Lines -----------------------------------------------------------------

static void brush(gfx_t *g, int x, int y, int thickness, gfx_color_t color)
{
    if (thickness <= 1) {
        put(g, x, y, color);
        return;
    }
    const int half = thickness / 2;
    gfx_fill_rect(g, x - half, y - half, thickness, thickness, color);
}

// Bresenham walk. When dash > 0 the brush is only applied during the "on"
// part of the pattern; the pattern position is measured in tenths of a pixel
// so diagonal steps advance it by ~1.41 px.
static void walk_line(gfx_t *g, int x0, int y0, int x1, int y1, int thickness,
                      int dash, int gap, int *phase, gfx_color_t color)
{
    const int dx = abs(x1 - x0);
    const int dy = -abs(y1 - y0);
    const int sx = x0 < x1 ? 1 : -1;
    const int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int local_phase = phase ? *phase : 0;
    const int period = (dash + gap) * 10;

    for (;;) {
        if (dash <= 0 || local_phase < dash * 10) {
            brush(g, x0, y0, thickness, color);
        }
        if (x0 == x1 && y0 == y1) {
            break;
        }
        const int e2 = 2 * err;
        int step = 0;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
            step++;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
            step++;
        }
        if (dash > 0) {
            local_phase = (local_phase + (step == 2 ? 14 : 10)) % period;
        }
    }
    if (phase) {
        *phase = local_phase;
    }
}

void gfx_line(gfx_t *g, int x0, int y0, int x1, int y1, int thickness,
              gfx_color_t color)
{
    walk_line(g, x0, y0, x1, y1, thickness, 0, 0, NULL, color);
}

void gfx_dashed_line(gfx_t *g, int x0, int y0, int x1, int y1, int thickness,
                     int dash, int gap, int *phase, gfx_color_t color)
{
    walk_line(g, x0, y0, x1, y1, thickness, dash, gap, phase, color);
}

// --- Circles and ellipses --------------------------------------------------

static bool in_ellipse(float dx, float dy, float rx, float ry)
{
    if (rx <= 0 || ry <= 0) {
        return false;
    }
    return (dx * dx) / (rx * rx) + (dy * dy) / (ry * ry) <= 1.0f;
}

void gfx_fill_ellipse(gfx_t *g, int cx, int cy, int rx, int ry,
                      gfx_color_t color)
{
    // Radii are measured to the outer edge of the boundary pixels.
    const float frx = rx + 0.5f;
    const float fry = ry + 0.5f;
    for (int py = cy - ry; py <= cy + ry; ++py) {
        for (int px = cx - rx; px <= cx + rx; ++px) {
            if (in_ellipse((float)(px - cx), (float)(py - cy), frx, fry)) {
                put(g, px, py, color);
            }
        }
    }
}

void gfx_ellipse(gfx_t *g, int cx, int cy, int rx, int ry, int thickness,
                 gfx_color_t color)
{
    const float orx = rx + 0.5f;
    const float ory = ry + 0.5f;
    const float irx = orx - thickness;
    const float iry = ory - thickness;
    for (int py = cy - ry; py <= cy + ry; ++py) {
        for (int px = cx - rx; px <= cx + rx; ++px) {
            const float dx = (float)(px - cx);
            const float dy = (float)(py - cy);
            if (in_ellipse(dx, dy, orx, ory) &&
                !in_ellipse(dx, dy, irx, iry)) {
                put(g, px, py, color);
            }
        }
    }
}

void gfx_fill_circle(gfx_t *g, int cx, int cy, int r, gfx_color_t color)
{
    gfx_fill_ellipse(g, cx, cy, r, r, color);
}

void gfx_circle(gfx_t *g, int cx, int cy, int r, int thickness,
                gfx_color_t color)
{
    gfx_ellipse(g, cx, cy, r, r, thickness, color);
}

// --- Polygons --------------------------------------------------------------

#define GFX_MAX_POLY_CROSSINGS 32

static int cmp_float(const void *a, const void *b)
{
    const float fa = *(const float *)a;
    const float fb = *(const float *)b;
    return (fa > fb) - (fa < fb);
}

void gfx_fill_polygon(gfx_t *g, const gfx_point_t *pts, int count,
                      gfx_color_t color)
{
    if (count < 3) {
        return;
    }
    int min_y = pts[0].y;
    int max_y = pts[0].y;
    for (int i = 1; i < count; ++i) {
        if (pts[i].y < min_y) {
            min_y = pts[i].y;
        }
        if (pts[i].y > max_y) {
            max_y = pts[i].y;
        }
    }
    float xs[GFX_MAX_POLY_CROSSINGS];
    for (int y = min_y; y <= max_y; ++y) {
        const float yc = y + 0.5f;
        int n = 0;
        for (int i = 0; i < count && n < GFX_MAX_POLY_CROSSINGS; ++i) {
            const gfx_point_t a = pts[i];
            const gfx_point_t b = pts[(i + 1) % count];
            if ((a.y <= yc && b.y > yc) || (b.y <= yc && a.y > yc)) {
                xs[n++] = a.x + (yc - a.y) * (float)(b.x - a.x) /
                                    (float)(b.y - a.y);
            }
        }
        qsort(xs, (size_t)n, sizeof(xs[0]), cmp_float);
        for (int i = 0; i + 1 < n; i += 2) {
            const int x_start = (int)ceilf(xs[i] - 0.5f);
            const int x_end = (int)ceilf(xs[i + 1] - 0.5f);
            for (int x = x_start; x < x_end; ++x) {
                put(g, x, y, color);
            }
        }
    }
}

void gfx_polygon(gfx_t *g, const gfx_point_t *pts, int count, int thickness,
                 gfx_color_t color)
{
    for (int i = 0; i < count; ++i) {
        const gfx_point_t a = pts[i];
        const gfx_point_t b = pts[(i + 1) % count];
        gfx_line(g, a.x, a.y, b.x, b.y, thickness, color);
    }
}

// --- Text ------------------------------------------------------------------

// Decode one UTF-8 codepoint; advances *s. Invalid bytes decode as U+FFFD.
static uint32_t utf8_next(const char **s)
{
    const uint8_t *p = (const uint8_t *)*s;
    uint32_t cp;
    int extra;
    if (p[0] < 0x80) {
        cp = p[0];
        extra = 0;
    } else if ((p[0] & 0xE0) == 0xC0) {
        cp = p[0] & 0x1F;
        extra = 1;
    } else if ((p[0] & 0xF0) == 0xE0) {
        cp = p[0] & 0x0F;
        extra = 2;
    } else if ((p[0] & 0xF8) == 0xF0) {
        cp = p[0] & 0x07;
        extra = 3;
    } else {
        *s += 1;
        return 0xFFFD;
    }
    p++;
    for (int i = 0; i < extra; ++i, ++p) {
        if ((*p & 0xC0) != 0x80) {
            *s = (const char *)p;
            return 0xFFFD;
        }
        cp = (cp << 6) | (*p & 0x3F);
    }
    *s = (const char *)p;
    return cp;
}

static const gfx_glyph_t *find_glyph(const gfx_font_t *font, uint32_t cp)
{
    int lo = 0;
    int hi = (int)font->glyph_count - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        const uint32_t c = font->glyphs[mid].codepoint;
        if (c == cp) {
            return &font->glyphs[mid];
        }
        if (c < cp) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return NULL;
}

static void draw_glyph(gfx_t *g, const gfx_font_t *font,
                       const gfx_glyph_t *glyph, int x, int y,
                       gfx_color_t color)
{
    const uint8_t *bits = font->bitmap + glyph->offset;
    const int stride = (glyph->width + 7) / 8;
    for (int row = 0; row < glyph->height; ++row) {
        const uint8_t *line = bits + row * stride;
        for (int col = 0; col < glyph->width; ++col) {
            if (line[col >> 3] & (0x80 >> (col & 7))) {
                put(g, x + col, y + row, color);
            }
        }
    }
}

static int text_run(gfx_t *g, const gfx_font_t *font, int x, int y,
                    const char *text, gfx_color_t color)
{
    int pen16 = x * 16;
    while (*text) {
        const uint32_t cp = utf8_next(&text);
        const gfx_glyph_t *glyph = find_glyph(font, cp);
        if (!glyph) {
            continue;
        }
        if (g) {
            const int gx = (pen16 + 8) / 16 + glyph->x_offset;
            draw_glyph(g, font, glyph, gx, y + glyph->y_offset, color);
        }
        pen16 += glyph->advance;
    }
    return (pen16 + 8) / 16;
}

int gfx_text(gfx_t *g, const gfx_font_t *font, int x, int y, const char *text,
             gfx_color_t color)
{
    return text_run(g, font, x, y, text, color);
}

int gfx_text_width(const gfx_font_t *font, const char *text)
{
    return text_run(NULL, font, 0, 0, text, GFX_BLACK);
}

void gfx_text_right(gfx_t *g, const gfx_font_t *font, int right_x, int y,
                    const char *text, gfx_color_t color)
{
    gfx_text(g, font, right_x - gfx_text_width(font, text), y, text, color);
}

void gfx_text_center(gfx_t *g, const gfx_font_t *font, int center_x, int y,
                     const char *text, gfx_color_t color)
{
    gfx_text(g, font, center_x - gfx_text_width(font, text) / 2, y, text,
             color);
}
