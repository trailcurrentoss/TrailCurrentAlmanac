// Minimal 2-bit-per-pixel drawing library for a four-colour e-paper panel.
//
// Pure C, no ESP-IDF dependency: the same file builds for the device and for
// the host preview tool (tools/preview).
//
// Framebuffer layout matches what the JD79665 controller expects on its 0x10
// data command: row-major, 4 pixels per byte, leftmost pixel in bits 7..6.
// The colour codes below are the panel's native codes, so the buffer can be
// streamed to the controller without conversion.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    GFX_BLACK = 0,
    GFX_WHITE = 1,
    GFX_YELLOW = 2,
    GFX_RED = 3,
} gfx_color_t;

typedef struct {
    uint32_t codepoint;
    uint32_t offset;   // byte offset into the font's bitmap array
    uint8_t width;     // bitmap width in pixels
    uint8_t height;    // bitmap height in pixels
    int16_t x_offset;  // left edge relative to the pen position
    int16_t y_offset;  // top edge relative to the baseline (negative = above)
    uint16_t advance;  // pen advance, in 1/16 pixel
} gfx_glyph_t;

typedef struct {
    const uint8_t *bitmap;     // 1 bit per pixel, each row padded to a byte
    const gfx_glyph_t *glyphs; // sorted by codepoint
    uint16_t glyph_count;
    uint8_t size_px;           // nominal pixel size the font was rendered at
    int8_t ascent;             // pixels above baseline (positive)
    int8_t descent;            // pixels below baseline (positive)
    int8_t cap_height;         // height of 'H' above baseline
} gfx_font_t;

typedef struct {
    uint8_t *buf;
    int width;
    int height;
    // Clip rectangle, inclusive min / exclusive max.
    int clip_x0, clip_y0, clip_x1, clip_y1;
} gfx_t;

typedef struct {
    int x;
    int y;
} gfx_point_t;

// Bytes needed for a width x height framebuffer.
static inline size_t gfx_buffer_size(int width, int height)
{
    return (size_t)width * (size_t)height / 4;
}

void gfx_init(gfx_t *g, uint8_t *buf, int width, int height);
void gfx_clear(gfx_t *g, gfx_color_t color);
void gfx_set_clip(gfx_t *g, int x, int y, int w, int h);
void gfx_reset_clip(gfx_t *g);

void gfx_pixel(gfx_t *g, int x, int y, gfx_color_t color);
gfx_color_t gfx_get_pixel(const gfx_t *g, int x, int y);

void gfx_fill_rect(gfx_t *g, int x, int y, int w, int h, gfx_color_t color);
void gfx_rect(gfx_t *g, int x, int y, int w, int h, int thickness,
              gfx_color_t color);
void gfx_fill_round_rect(gfx_t *g, int x, int y, int w, int h, int radius,
                         gfx_color_t color);
void gfx_round_rect(gfx_t *g, int x, int y, int w, int h, int radius,
                    int thickness, gfx_color_t color);

// Lines are drawn with a square brush `thickness` pixels wide centred on the
// ideal line.
void gfx_line(gfx_t *g, int x0, int y0, int x1, int y1, int thickness,
              gfx_color_t color);
// Dashed variant. `phase` carries the dash state between calls so a polyline
// built from several segments has continuous dashes; pass NULL to start fresh.
void gfx_dashed_line(gfx_t *g, int x0, int y0, int x1, int y1, int thickness,
                     int dash, int gap, int *phase, gfx_color_t color);

void gfx_fill_circle(gfx_t *g, int cx, int cy, int r, gfx_color_t color);
void gfx_circle(gfx_t *g, int cx, int cy, int r, int thickness,
                gfx_color_t color);
void gfx_fill_ellipse(gfx_t *g, int cx, int cy, int rx, int ry,
                      gfx_color_t color);
void gfx_ellipse(gfx_t *g, int cx, int cy, int rx, int ry, int thickness,
                 gfx_color_t color);

// Filled polygon (even-odd rule) and its outline.
void gfx_fill_polygon(gfx_t *g, const gfx_point_t *pts, int count,
                      gfx_color_t color);
void gfx_polygon(gfx_t *g, const gfx_point_t *pts, int count, int thickness,
                 gfx_color_t color);

// Text. `y` is the baseline. Strings are UTF-8; codepoints missing from the
// font are skipped. Return the x coordinate after the last glyph.
int gfx_text(gfx_t *g, const gfx_font_t *font, int x, int y, const char *text,
             gfx_color_t color);
int gfx_text_width(const gfx_font_t *font, const char *text);
// Right-aligned: the text ends at `right_x`.
void gfx_text_right(gfx_t *g, const gfx_font_t *font, int right_x, int y,
                    const char *text, gfx_color_t color);
void gfx_text_center(gfx_t *g, const gfx_font_t *font, int center_x, int y,
                     const char *text, gfx_color_t color);
