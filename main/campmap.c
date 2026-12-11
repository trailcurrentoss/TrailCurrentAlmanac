#include "campmap.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fonts/fonts.h"

#define KIND_AREA 1
#define KIND_LINE 2
#define KIND_ICON 3
#define KIND_LABEL 4
#define RING_BREAK (-32768)
#define HEADER_BYTES 33

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static int16_t rdi16(const uint8_t *p)
{
    return (int16_t)rd16(p);
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static float rdf32(const uint8_t *p)
{
    const uint32_t bits = rd32(p);
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

// Size of a record's data, or 0 if `kind` is unknown.
static size_t record_bytes(uint8_t kind, uint16_t count)
{
    switch (kind) {
    case KIND_AREA:
    case KIND_LINE:
        return (size_t)count * 4;
    case KIND_ICON:
    case KIND_LABEL:
        return 4 + (size_t)count;
    default:
        return 0;
    }
}

bool campmap_parse(const uint8_t *data, size_t len, campmap_t *out)
{
    memset(out, 0, sizeof(*out));
    if (len < HEADER_BYTES || memcmp(data, "TCMP", 4) != 0 || data[4] != 1) {
        return false;
    }
    const uint8_t status = data[5];
    if (status > CAMPMAP_NO_DATA) {
        return false;
    }
    if (status == CAMPMAP_MAP &&
        (rd16(data + 6) != CAMPMAP_WIDTH || rd16(data + 8) != CAMPMAP_HEIGHT)) {
        return false;
    }
    const size_t name_len = data[32];
    if (HEADER_BYTES + name_len > len || name_len >= sizeof(out->name)) {
        return false;
    }

    // Walk every record so drawing never has to bounds-check.
    const uint16_t count = rd16(data + 10);
    size_t off = HEADER_BYTES + name_len;
    for (uint16_t i = 0; i < count; ++i) {
        if (off + 4 > len) {
            return false;
        }
        const size_t body = record_bytes(data[off], rd16(data + off + 2));
        if (body == 0 || off + 4 + body > len) {
            return false;
        }
        off += 4 + body;
    }

    out->data = data;
    out->len = len;
    out->status = (campmap_status_t)status;
    out->id = rd32(data + 12);
    out->record_count = count;
    out->records_offset = HEADER_BYTES + name_len;
    out->lon0 = (int32_t)rd32(data + 16) / 1e7;
    out->lat0 = (int32_t)rd32(data + 20) / 1e7;
    out->ppx = rdf32(data + 24);
    out->ppy = rdf32(data + 28);
    memcpy(out->name, data + HEADER_BYTES, name_len);
    out->name[name_len] = '\0';
    return true;
}

// --- Record iteration --------------------------------------------------------

typedef struct {
    uint8_t kind;
    uint8_t style;
    uint16_t count;
    const uint8_t *body;
} record_t;

typedef struct {
    const campmap_t *map;
    size_t off;
    uint16_t index;
} record_iter_t;

static void iter_start(record_iter_t *it, const campmap_t *map)
{
    it->map = map;
    it->off = map->records_offset;
    it->index = 0;
}

static bool iter_next(record_iter_t *it, record_t *r)
{
    if (it->index >= it->map->record_count) {
        return false;
    }
    const uint8_t *p = it->map->data + it->off;
    r->kind = p[0];
    r->style = p[1];
    r->count = rd16(p + 2);
    r->body = p + 4;
    it->off += 4 + record_bytes(r->kind, r->count);
    it->index++;
    return true;
}

// --- Drawing context ---------------------------------------------------------

#define MAX_PLACED 96

typedef struct {
    gfx_t *g;
    int ox;
    int oy;
    // Boxes of icons and labels already drawn; later ones that would overlap
    // are skipped.
    struct {
        int x0, y0, x1, y1;
        uint8_t style;
    } placed[MAX_PLACED];
    int placed_count;
} ctx_t;

static bool overlaps(const ctx_t *c, int x0, int y0, int x1, int y1)
{
    for (int i = 0; i < c->placed_count; ++i) {
        if (x0 < c->placed[i].x1 && c->placed[i].x0 < x1 &&
            y0 < c->placed[i].y1 && c->placed[i].y0 < y1) {
            return true;
        }
    }
    return false;
}

// True if an icon of the same style was already placed within `dist` px;
// keeps 20 water taps from turning into 20 tags.
static bool same_style_near(const ctx_t *c, uint8_t style, int cx, int cy,
                            int dist)
{
    for (int i = 0; i < c->placed_count; ++i) {
        if (c->placed[i].style != style) {
            continue;
        }
        const int px = (c->placed[i].x0 + c->placed[i].x1) / 2;
        const int py = (c->placed[i].y0 + c->placed[i].y1) / 2;
        if (abs(px - cx) < dist && abs(py - cy) < dist) {
            return true;
        }
    }
    return false;
}

static void place(ctx_t *c, int x0, int y0, int x1, int y1, uint8_t style)
{
    if (c->placed_count < MAX_PLACED) {
        c->placed[c->placed_count].x0 = x0;
        c->placed[c->placed_count].y0 = y0;
        c->placed[c->placed_count].x1 = x1;
        c->placed[c->placed_count].y1 = y1;
        c->placed[c->placed_count].style = style;
        c->placed_count++;
    }
}

// --- Areas -------------------------------------------------------------------

typedef bool (*pattern_fn)(int x, int y);

static bool pat_solid(int x, int y)
{
    (void)x;
    (void)y;
    return true;
}

static bool pat_wood(int x, int y)
{
    return ((x + y) % 5) == 0;
}

static bool pat_grass(int x, int y)
{
    return (x % 6) == 0 && (y % 6) == 0;
}

static bool pat_sand(int x, int y)
{
    return (x % 3) == 0 && (y % 3) == 0;
}

static bool pat_water(int x, int y)
{
    return (y % 4) == 0 && ((x + y / 4 * 3) % 6) < 4;
}

#define MAX_CROSSINGS 128

static int cmp_int(const void *a, const void *b)
{
    return *(const int *)a - *(const int *)b;
}

// Even-odd scanline fill of every ring in an AREA record, with a pattern.
static void fill_area(ctx_t *c, const record_t *r, pattern_fn pat,
                      gfx_color_t color)
{
    int ymin = 1 << 30;
    int ymax = -(1 << 30);
    for (uint16_t i = 0; i < r->count; ++i) {
        const int16_t x = rdi16(r->body + i * 4);
        const int16_t y = rdi16(r->body + i * 4 + 2);
        if (x == RING_BREAK) {
            continue;
        }
        ymin = y < ymin ? y : ymin;
        ymax = y > ymax ? y : ymax;
    }
    if (ymin < 0) {
        ymin = 0;
    }
    if (ymax > CAMPMAP_HEIGHT - 1) {
        ymax = CAMPMAP_HEIGHT - 1;
    }

    int xs[MAX_CROSSINGS];
    for (int y = ymin; y <= ymax; ++y) {
        const float sy = y + 0.5f;
        int n = 0;
        // Walk ring by ring; each ring closes back to its first point.
        uint16_t start = 0;
        while (start < r->count) {
            uint16_t end = start;
            while (end < r->count && rdi16(r->body + end * 4) != RING_BREAK) {
                ++end;
            }
            for (uint16_t i = start; i < end; ++i) {
                const uint16_t j = (i + 1 < end) ? i + 1 : start;
                const float x0 = rdi16(r->body + i * 4);
                const float y0 = rdi16(r->body + i * 4 + 2);
                const float x1 = rdi16(r->body + j * 4);
                const float y1 = rdi16(r->body + j * 4 + 2);
                if ((y0 <= sy && y1 > sy) || (y1 <= sy && y0 > sy)) {
                    if (n < MAX_CROSSINGS) {
                        xs[n++] = (int)lroundf(x0 + (sy - y0) / (y1 - y0) *
                                                         (x1 - x0));
                    }
                }
            }
            start = end + 1;
        }
        qsort(xs, n, sizeof(int), cmp_int);
        for (int k = 0; k + 1 < n; k += 2) {
            const int xa = xs[k] < 0 ? 0 : xs[k];
            const int xb = xs[k + 1] > CAMPMAP_WIDTH ? CAMPMAP_WIDTH : xs[k + 1];
            for (int x = xa; x < xb; ++x) {
                if (pat(x, y)) {
                    gfx_pixel(c->g, c->ox + x, c->oy + y, color);
                }
            }
        }
    }
}

// Outline of every ring in an AREA record.
static void outline_area(ctx_t *c, const record_t *r, int thickness,
                         gfx_color_t color)
{
    uint16_t start = 0;
    while (start < r->count) {
        uint16_t end = start;
        while (end < r->count && rdi16(r->body + end * 4) != RING_BREAK) {
            ++end;
        }
        for (uint16_t i = start; i < end; ++i) {
            const uint16_t j = (i + 1 < end) ? i + 1 : start;
            gfx_line(c->g, c->ox + rdi16(r->body + i * 4),
                     c->oy + rdi16(r->body + i * 4 + 2),
                     c->ox + rdi16(r->body + j * 4),
                     c->oy + rdi16(r->body + j * 4 + 2), thickness, color);
        }
        start = end + 1;
    }
}

static void draw_area(ctx_t *c, const record_t *r)
{
    switch (r->style) {
    case CM_GRASS:
        fill_area(c, r, pat_grass, GFX_YELLOW);
        break;
    case CM_WOOD:
        fill_area(c, r, pat_wood, GFX_YELLOW);
        break;
    case CM_SAND:
        fill_area(c, r, pat_sand, GFX_YELLOW);
        break;
    case CM_WATER:
        fill_area(c, r, pat_solid, GFX_WHITE);
        fill_area(c, r, pat_water, GFX_BLACK);
        outline_area(c, r, 2, GFX_BLACK);
        break;
    case CM_PLAZA:
    case CM_PARKING:
    case CM_PLAYGROUND:
        fill_area(c, r, pat_solid, GFX_WHITE);
        outline_area(c, r, 1, GFX_BLACK);
        break;
    case CM_PITCH:
        fill_area(c, r, pat_solid, GFX_WHITE);
        outline_area(c, r, 1, GFX_BLACK);
        break;
    case CM_PIER_AREA:
    case CM_BUILDING:
    case CM_CABIN:
        fill_area(c, r, pat_solid, GFX_BLACK);
        break;
    default:
        break;
    }
}

// --- Lines -------------------------------------------------------------------

static void polyline(ctx_t *c, const record_t *r, int thickness, int dash,
                     int gap, gfx_color_t color)
{
    int phase = 0;
    for (uint16_t i = 0; i + 1 < r->count; ++i) {
        const int x0 = c->ox + rdi16(r->body + i * 4);
        const int y0 = c->oy + rdi16(r->body + i * 4 + 2);
        const int x1 = c->ox + rdi16(r->body + (i + 1) * 4);
        const int y1 = c->oy + rdi16(r->body + (i + 1) * 4 + 2);
        if (dash > 0) {
            gfx_dashed_line(c->g, x0, y0, x1, y1, thickness, dash, gap, &phase,
                            color);
        } else {
            gfx_line(c->g, x0, y0, x1, y1, thickness, color);
        }
    }
}

static bool is_road(uint8_t style)
{
    return style == CM_ROAD || style == CM_SERVICE;
}

static void draw_line(ctx_t *c, const record_t *r)
{
    switch (r->style) {
    case CM_CAMP_OUTLINE:
        polyline(c, r, 2, 6, 4, GFX_RED);
        break;
    case CM_STREAM:
        polyline(c, r, 1, 0, 0, GFX_BLACK);
        break;
    case CM_PATH:
        polyline(c, r, 1, 3, 3, GFX_BLACK);
        break;
    case CM_TRACK:
        polyline(c, r, 2, 6, 3, GFX_BLACK);
        break;
    case CM_PIER:
        polyline(c, r, 3, 0, 0, GFX_BLACK);
        break;
    default:
        break;
    }
}

// Roads are drawn as a black casing with a white centre, in two passes so
// junctions merge cleanly.
static void draw_road(ctx_t *c, const record_t *r, bool casing)
{
    const int width = r->style == CM_ROAD ? 7 : 6;
    polyline(c, r, casing ? width : width - 3, 0, 0,
             casing ? GFX_BLACK : GFX_WHITE);
}

// --- Icons and labels --------------------------------------------------------

typedef struct {
    uint8_t style;
    const char *text;
    gfx_color_t bg;
    gfx_color_t fg;
} icon_def_t;

static const icon_def_t ICONS[] = {
    {CM_DUMP, "Dump", GFX_RED, GFX_WHITE},
    {CM_TOILETS, "WC", GFX_BLACK, GFX_WHITE},
    {CM_SHOWER, "Showers", GFX_BLACK, GFX_WHITE},
    {CM_WATER_TAP, "Water", GFX_BLACK, GFX_WHITE},
    {CM_OFFICE, "Office", GFX_BLACK, GFX_WHITE},
    {CM_LAUNDRY, "Laundry", GFX_BLACK, GFX_WHITE},
    {CM_INFO, "Info", GFX_BLACK, GFX_WHITE},
    {CM_SHELTER, "Shelter", GFX_BLACK, GFX_WHITE},
    {CM_PLAYGROUND_ICON, "Play", GFX_BLACK, GFX_WHITE},
    {CM_BOAT, "Boats", GFX_BLACK, GFX_WHITE},
    {CM_PICNIC, "Picnic", GFX_BLACK, GFX_WHITE},
    {CM_PARKING_ICON, "P", GFX_BLACK, GFX_WHITE},
};

static const icon_def_t *icon_for(uint8_t style)
{
    for (size_t i = 0; i < sizeof(ICONS) / sizeof(ICONS[0]); ++i) {
        if (ICONS[i].style == style) {
            return &ICONS[i];
        }
    }
    return NULL;
}

static void draw_icon(ctx_t *c, const record_t *r)
{
    const int x = rdi16(r->body);
    const int y = rdi16(r->body + 2);
    if (r->style == CM_PITCH_POINT) {
        gfx_rect(c->g, c->ox + x - 2, c->oy + y - 2, 5, 5, 1, GFX_BLACK);
        return;
    }
    if (r->style == CM_CABIN_POINT) {
        gfx_fill_rect(c->g, c->ox + x - 3, c->oy + y - 3, 7, 7, GFX_BLACK);
        return;
    }
    const icon_def_t *def = icon_for(r->style);
    if (def == NULL || same_style_near(c, r->style, x, y, 60)) {
        return;
    }
    const gfx_font_t *font = &font_sans_bold_11;
    const int w = gfx_text_width(font, def->text) + 8;
    const int h = 15;
    const int x0 = x - w / 2;
    const int y0 = y - h / 2;
    if (x0 < 1 || y0 < 1 || x0 + w > CAMPMAP_WIDTH - 1 ||
        y0 + h > CAMPMAP_HEIGHT - 1 || overlaps(c, x0 - 1, y0 - 1, x0 + w + 1,
                                                y0 + h + 1)) {
        return;
    }
    // White halo so the tag reads on top of roads and hatching.
    gfx_fill_round_rect(c->g, c->ox + x0 - 1, c->oy + y0 - 1, w + 2, h + 2, 3,
                        GFX_WHITE);
    gfx_fill_round_rect(c->g, c->ox + x0, c->oy + y0, w, h, 2, def->bg);
    gfx_text_center(c->g, font, c->ox + x, c->oy + y0 + 11, def->text, def->fg);
    place(c, x0 - 1, y0 - 1, x0 + w + 1, y0 + h + 1, r->style);
}

// "Cabin 7" -> "7" when the map has room only for the number.
static const char *short_label(const char *text)
{
    static const char *const prefixes[] = {"Cabin ", "Yurt ", "Cottage ",
                                           "Lodge ", "Chalet ", "Site "};
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
        const size_t n = strlen(prefixes[i]);
        if (strncmp(text, prefixes[i], n) == 0 && strlen(text + n) <= 4) {
            return text + n;
        }
    }
    return text;
}

static void draw_label(ctx_t *c, const record_t *r)
{
    char text[32];
    const size_t n = r->count < sizeof(text) - 1 ? r->count : sizeof(text) - 1;
    memcpy(text, r->body + 4, n);
    text[n] = '\0';
    const int x = rdi16(r->body);
    const int y = rdi16(r->body + 2);

    const gfx_font_t *font = &font_sans_bold_11;
    const char *shown = text;
    int dy = 0;
    if (r->style == CM_LABEL_CABIN) {
        shown = short_label(text);
        dy = 12;  // under the cabin
    } else if (r->style == CM_LABEL_BUILDING) {
        font = &font_sans_bold_10;
        dy = 12;
    } else if (r->style == CM_LABEL_WATER) {
        font = &font_sans_bolditalic_11;
    }
    const int w = gfx_text_width(font, shown);
    const int x0 = x - w / 2 - 2;
    const int y0 = y + dy - 10;
    const int x1 = x + w / 2 + 2;
    const int y1 = y + dy + 3;
    if (x0 < 1 || x1 > CAMPMAP_WIDTH - 1 || y0 < 1 ||
        y1 > CAMPMAP_HEIGHT - 1 || overlaps(c, x0, y0, x1, y1)) {
        return;
    }
    gfx_fill_rect(c->g, c->ox + x0, c->oy + y0, x1 - x0, y1 - y0, GFX_WHITE);
    gfx_text_center(c->g, font, c->ox + x, c->oy + y + dy, shown, GFX_BLACK);
    place(c, x0, y0, x1, y1, r->style);
}

// --- Furniture ---------------------------------------------------------------

static void north_arrow(ctx_t *c)
{
    const int cx = c->ox + CAMPMAP_WIDTH - 17;
    const int cy = c->oy + 26;
    gfx_fill_circle(c->g, cx, cy, 14, GFX_WHITE);
    gfx_circle(c->g, cx, cy, 13, 2, GFX_BLACK);
    const gfx_point_t arrow[] = {
        {cx, cy - 8}, {cx + 6, cy + 7}, {cx, cy + 3}, {cx - 6, cy + 7}};
    gfx_fill_polygon(c->g, arrow, 4, GFX_BLACK);
    gfx_text_center(c->g, &font_sans_bold_10, cx, c->oy + 10, "N", GFX_BLACK);
    place(c, CAMPMAP_WIDTH - 32, 0, CAMPMAP_WIDTH, 42, 0);
}

// "© OpenStreetMap contributors", required by the ODbL. The fonts have no
// '©', so the symbol is drawn.
static void attribution(ctx_t *c)
{
    const gfx_font_t *font = &font_sans_regular_12;
    const char *text = "OpenStreetMap contributors";
    const int w = gfx_text_width(font, text) + 14;
    const int x0 = c->ox + CAMPMAP_WIDTH - w - 4;
    const int y0 = c->oy + CAMPMAP_HEIGHT - 16;
    gfx_fill_rect(c->g, x0 - 3, y0 - 1, w + 7, 17, GFX_WHITE);
    gfx_circle(c->g, x0 + 4, y0 + 8, 5, 1, GFX_BLACK);
    gfx_text_center(c->g, &font_sans_bold_10, x0 + 4, y0 + 12, "c", GFX_BLACK);
    gfx_text(c->g, font, x0 + 13, y0 + 12, text, GFX_BLACK);
}

static void you_are_here(ctx_t *c, const campmap_t *map, double lat,
                         double lon)
{
    const int x = (int)lround((lon - map->lon0) * map->ppx);
    const int y = (int)lround((map->lat0 - lat) * map->ppy);
    if (x < 0 || x >= CAMPMAP_WIDTH || y < 0 || y >= CAMPMAP_HEIGHT) {
        return;
    }
    const int cx = c->ox + x;
    const int cy = c->oy + y;
    // A pin whose tip is the position: white outline, red body.
    const gfx_point_t halo[] = {{cx - 9, cy - 13}, {cx + 9, cy - 13},
                                {cx, cy + 1}};
    gfx_fill_circle(c->g, cx, cy - 17, 10, GFX_WHITE);
    gfx_fill_polygon(c->g, halo, 3, GFX_WHITE);
    const gfx_point_t tip[] = {{cx - 7, cy - 13}, {cx + 7, cy - 13},
                               {cx, cy - 1}};
    gfx_fill_circle(c->g, cx, cy - 17, 8, GFX_RED);
    gfx_fill_polygon(c->g, tip, 3, GFX_RED);
    gfx_fill_circle(c->g, cx, cy - 17, 3, GFX_WHITE);
}

// --- Placeholders ------------------------------------------------------------

static void tent(gfx_t *g, int cx, int cy)
{
    const gfx_point_t body[] = {{cx, cy - 34}, {cx + 46, cy + 22},
                                {cx - 46, cy + 22}};
    gfx_polygon(g, body, 3, 3, GFX_BLACK);
    const gfx_point_t door[] = {{cx, cy - 6}, {cx + 14, cy + 22},
                                {cx - 14, cy + 22}};
    gfx_fill_polygon(g, door, 3, GFX_BLACK);
    gfx_fill_rect(g, cx - 64, cy + 22, 128, 3, GFX_BLACK);
}

static void placeholder(gfx_t *g, int x, int y, const char *title,
                        const char *line1, const char *line2)
{
    const int cx = x + CAMPMAP_WIDTH / 2;
    const int cy = y + CAMPMAP_HEIGHT / 2 - 40;
    tent(g, cx, cy);
    gfx_text_center(g, &font_sans_bold_16, cx, cy + 64, title, GFX_BLACK);
    gfx_text_center(g, &font_sans_regular_13, cx, cy + 86, line1, GFX_BLACK);
    gfx_text_center(g, &font_sans_regular_13, cx, cy + 104, line2, GFX_BLACK);
}

void campmap_draw(gfx_t *g, int x, int y, campmap_view_t view,
                  const campmap_t *map, bool have_position, double lat,
                  double lon)
{
    gfx_set_clip(g, x, y, CAMPMAP_WIDTH, CAMPMAP_HEIGHT);
    gfx_fill_rect(g, x, y, CAMPMAP_WIDTH, CAMPMAP_HEIGHT, GFX_WHITE);

    switch (view) {
    case CAMPMAP_VIEW_WAITING:
        placeholder(g, x, y, "Campground map", "Waiting for a map",
                    "from TrailCurrent");
        break;
    case CAMPMAP_VIEW_NONE_NEARBY:
        placeholder(g, x, y, "No campground nearby",
                    "A map appears when you", "arrive at a campground");
        break;
    case CAMPMAP_VIEW_NO_DATA:
        placeholder(g, x, y, "No campground data",
                    "Install a newer map", "bundle on Headwaters");
        break;
    case CAMPMAP_VIEW_MAP: {
        static ctx_t c;  // ~2 KB; keep it off the task stack
        memset(&c, 0, sizeof(c));
        c.g = g;
        c.ox = x;
        c.oy = y;
        record_iter_t it;
        record_t r;

        iter_start(&it, map);
        while (iter_next(&it, &r)) {
            if (r.kind == KIND_AREA) {
                draw_area(&c, &r);
            }
        }
        for (int pass = 0; pass < 3; ++pass) {
            iter_start(&it, map);
            while (iter_next(&it, &r)) {
                if (r.kind != KIND_LINE) {
                    continue;
                }
                if (pass == 0 && !is_road(r.style)) {
                    draw_line(&c, &r);
                } else if (pass > 0 && is_road(r.style)) {
                    draw_road(&c, &r, pass == 1);
                }
            }
        }

        // Furniture first so icons and labels keep clear of it.
        north_arrow(&c);
        place(&c, CAMPMAP_WIDTH - 190, CAMPMAP_HEIGHT - 18, CAMPMAP_WIDTH,
              CAMPMAP_HEIGHT, 0);
        iter_start(&it, map);
        while (iter_next(&it, &r)) {
            if (r.kind == KIND_ICON) {
                draw_icon(&c, &r);
            }
        }
        iter_start(&it, map);
        while (iter_next(&it, &r)) {
            if (r.kind == KIND_LABEL) {
                draw_label(&c, &r);
            }
        }
        attribution(&c);
        if (have_position) {
            you_are_here(&c, map, lat, lon);
        }
        break;
    }
    }

    gfx_reset_clip(g);
}
