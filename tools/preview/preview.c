// Host-side preview: renders the dashboard with the same code the firmware
// uses and writes the framebuffer as a PPM image.
//
//   make -C tools/preview          # writes tools/preview/out/dashboard.ppm
#include <stdio.h>
#include <stdlib.h>

#include "dashboard.h"

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "dashboard.ppm";

    static uint8_t buf[DASHBOARD_WIDTH * DASHBOARD_HEIGHT / 4];
    gfx_t g;
    gfx_init(&g, buf, DASHBOARD_WIDTH, DASHBOARD_HEIGHT);

    dashboard_model_t model;
    dashboard_model_demo(&model);
    dashboard_render(&g, &model);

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
        return EXIT_FAILURE;
    }
    fprintf(f, "P6\n%d %d\n255\n", DASHBOARD_WIDTH, DASHBOARD_HEIGHT);
    for (int y = 0; y < DASHBOARD_HEIGHT; ++y) {
        for (int x = 0; x < DASHBOARD_WIDTH; ++x) {
            fwrite(palette[gfx_get_pixel(&g, x, y)], 1, 3, f);
        }
    }
    fclose(f);
    printf("wrote %s\n", path);
    return EXIT_SUCCESS;
}
