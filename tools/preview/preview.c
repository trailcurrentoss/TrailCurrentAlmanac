// Host-side preview: renders the dashboard with the same code the firmware
// uses (presenter + renderer) and writes each scenario as a PPM image.
//
//   make -C tools/preview [MAP=<drawing list>]
//     -> out/unconfigured.ppm  power-on, no SD card / no settings
//     -> out/live.ppm          refresh succeeded, every group fresh
//     -> out/offline.ppm       WiFi failed; last readings shown as stale
//     -> out/nonearby.ppm      not at a campground
//
// MAP is a campground map message as Headwaters publishes it on
// local/almanac/map (see DOCS/CONFIGURATION.md for how to save one). Without
// it, the live and offline scenarios show the "no campground nearby" panel.
//
// The readings below are preview fixtures only; the firmware never shows
// them.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "campmap.h"
#include "dashboard.h"
#include "presenter.h"

static int write_ppm(const char *path, const gfx_t *g)
{
    // Approximate on-panel ink colours.
    static const uint8_t palette[4][3] = {
        [GFX_BLACK] = {0x10, 0x10, 0x10},
        [GFX_WHITE] = {0xf4, 0xf4, 0xef},
        [GFX_YELLOW] = {0xf2, 0xc8, 0x00},
        [GFX_RED] = {0xc8, 0x1e, 0x1e},
    };
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror(path);
        return -1;
    }
    fprintf(f, "P6\n%d %d\n255\n", DASHBOARD_WIDTH, DASHBOARD_HEIGHT);
    for (int y = 0; y < DASHBOARD_HEIGHT; ++y) {
        for (int x = 0; x < DASHBOARD_WIDTH; ++x) {
            fwrite(palette[gfx_get_pixel(g, x, y)], 1, 3, f);
        }
    }
    fclose(f);
    printf("wrote %s\n", path);
    return 0;
}

static int render(const char *dir, const char *name, const readings_t *r,
                  const presenter_context_t *ctx)
{
    static uint8_t buf[DASHBOARD_WIDTH * DASHBOARD_HEIGHT / 4];
    gfx_t g;
    gfx_init(&g, buf, DASHBOARD_WIDTH, DASHBOARD_HEIGHT);

    dashboard_model_t model;
    presenter_build(r, ctx, &model);
    dashboard_render(&g, &model);

    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
    return write_ppm(path, &g);
}

static void fill_readings(readings_t *r, int64_t at, uint32_t cycle)
{
    memset(r, 0, sizeof(*r));
    for (int i = 0; i < RD_GROUP_COUNT; ++i) {
        r->seen[i] = (readings_seen_t){.at = at, .cycle = cycle};
    }
    r->energy_fields = RD_ENERGY_PERCENT | RD_ENERGY_VOLTAGE |
                       RD_ENERGY_BATTERY_WATTS | RD_ENERGY_CONSUMPTION |
                       RD_ENERGY_SOLAR | RD_ENERGY_CHARGE_TYPE;
    r->battery_percent = 86.6f;
    r->battery_voltage = 13.4f;
    r->battery_watts = 120;
    r->solar_watts = 310;
    snprintf(r->charge_type, sizeof(r->charge_type), "bulk");
    r->fresh = 25;
    r->grey = 75;
    r->black = 100;
    r->temp_f = 70.6f;
    r->humidity = 44.2f;
    r->eco2_ppm = 640;
    r->latitude = 39.7392;
    r->longitude = -104.9903;
    r->has_altitude = true;
    r->altitude_ft = 6412;
    r->roll = 1.8f;
    r->pitch = 0.4f;
    r->lights_reporting = 0xff;
    r->lights_on = 0x0b;
}

// Read a map message; on success, also move the fixture position to a spot
// inside the map so the "you are here" pin shows.
static bool load_map(const char *path, uint8_t *buf, size_t size,
                     campmap_t *map, readings_t *r)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        perror(path);
        return false;
    }
    const size_t n = fread(buf, 1, size, f);
    fclose(f);
    if (!campmap_parse(buf, n, map)) {
        fprintf(stderr, "%s: not a valid campground map message\n", path);
        return false;
    }
    if (map->status == CAMPMAP_MAP) {
        r->longitude = map->lon0 + (CAMPMAP_WIDTH * 0.45) / map->ppx;
        r->latitude = map->lat0 - (CAMPMAP_HEIGHT * 0.55) / map->ppy;
    }
    printf("map: \"%s\", %u records, %u bytes\n", map->name,
           map->record_count, (unsigned)n);
    return true;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    const char *map_path = argc > 2 && argv[2][0] ? argv[2] : NULL;
    setenv("TZ", "MST7MDT,M3.2.0,M11.1.0", 1);
    tzset();

    // Thu 5 Nov 2026, 14:30 MST.
    const int64_t now = 1793914200;
    const int refresh = 5;
    int rc = 0;

    readings_t r;
    memset(&r, 0, sizeof(r));
    presenter_context_t ctx = {
        .link = LINK_NOT_CONFIGURED,
        .cycle = 1,
        .now = 30,  // clock not set after power-on
        .next_refresh = 0,
        .refresh_minutes = refresh,
    };
    rc |= render(dir, "unconfigured", &r, &ctx);

    fill_readings(&r, now, 7);
    static uint8_t map_buf[CAMPMAP_MAX_BYTES];
    campmap_t map;
    const bool have_map =
        map_path != NULL && load_map(map_path, map_buf, sizeof(map_buf), &map, &r);
    if (map_path != NULL && !have_map) {
        return EXIT_FAILURE;
    }
    ctx = (presenter_context_t){
        .link = LINK_OK,
        .cycle = 7,
        .now = now,
        .next_refresh = now + refresh * 60,
        .refresh_minutes = refresh,
        .map_view = have_map ? CAMPMAP_VIEW_MAP : CAMPMAP_VIEW_NONE_NEARBY,
        .map = have_map ? &map : NULL,
    };
    rc |= render(dir, "live", &r, &ctx);

    // Three refreshes later the WiFi is gone: everything is 15 min old.
    ctx.link = LINK_WIFI_FAILED;
    ctx.cycle = 10;
    ctx.now = now + 15 * 60;
    ctx.next_refresh = ctx.now + refresh * 60;
    rc |= render(dir, "offline", &r, &ctx);

    ctx.link = LINK_OK;
    ctx.cycle = 11;
    fill_readings(&r, ctx.now, 11);
    ctx.map_view = CAMPMAP_VIEW_NONE_NEARBY;
    ctx.map = NULL;
    rc |= render(dir, "nonearby", &r, &ctx);

    return rc == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
