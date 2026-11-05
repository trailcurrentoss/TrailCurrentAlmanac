// TrailCurrent Almanac — e-paper status dashboard.
//
// Current stage: renders the dashboard once from static demo data and leaves
// it on the panel. Next stage: read WiFi/TrailCurrent settings from the SD
// card into NVS, then refresh from live data on a schedule.
#include "dashboard.h"
#include "epd.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "gfx.h"

static const char *TAG = "almanac";

_Static_assert(DASHBOARD_WIDTH == EPD_WIDTH && DASHBOARD_HEIGHT == EPD_HEIGHT,
               "dashboard and panel sizes differ");

void app_main(void)
{
    ESP_LOGI(TAG, "TrailCurrent Almanac starting");

    uint8_t *framebuffer =
        heap_caps_malloc(EPD_FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (framebuffer == NULL) {
        ESP_LOGE(TAG, "no memory for %d-byte framebuffer", EPD_FRAME_BYTES);
        return;
    }

    gfx_t g;
    gfx_init(&g, framebuffer, EPD_WIDTH, EPD_HEIGHT);

    dashboard_model_t model;
    dashboard_model_demo(&model);

    const int64_t t0 = esp_timer_get_time();
    dashboard_render(&g, &model);
    ESP_LOGI(TAG, "rendered dashboard in %lld ms",
             (esp_timer_get_time() - t0) / 1000);

    ESP_ERROR_CHECK(epd_init());
    ESP_ERROR_CHECK(epd_display(framebuffer, EPD_FRAME_BYTES));
    ESP_ERROR_CHECK(epd_sleep());
    ESP_LOGI(TAG, "dashboard on screen; panel asleep");
}
