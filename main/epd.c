#include "epd.h"

#include <stdbool.h>
#include <string.h>

#include "board.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define EPD_SPI_HOST SPI2_HOST
#define EPD_SPI_CLOCK_HZ (10 * 1000 * 1000)
// The framebuffer lives in PSRAM; it is copied through this internal DMA
// buffer in chunks.
#define EPD_CHUNK_BYTES 4096
#define EPD_BUSY_TIMEOUT_MS 60000

// JD79665 commands used here.
#define CMD_PANEL_SETTING 0x00
#define CMD_POWER_SETTING 0x01
#define CMD_POWER_OFF 0x02
#define CMD_POWER_ON 0x04
#define CMD_BOOSTER_SOFT_START 0x06
#define CMD_DEEP_SLEEP 0x07
#define CMD_DATA_START 0x10
#define CMD_DISPLAY_REFRESH 0x12
#define CMD_PLL_CONTROL 0x30
#define CMD_TEMP_SENSOR_SELECT 0x41
#define CMD_VCOM_DATA_INTERVAL 0x50
#define CMD_RESOLUTION 0x61
#define CMD_GATE_SOURCE_START 0x65

#define DEEP_SLEEP_CHECK_CODE 0xA5

static const char *TAG = "epd";
static spi_device_handle_t s_spi;
static uint8_t *s_dma_buf;

static esp_err_t write_bytes(bool is_data, const uint8_t *bytes, size_t len)
{
    gpio_set_level(BOARD_EPD_DC, is_data ? 1 : 0);
    spi_transaction_t t = {.length = len * 8};
    if (len <= sizeof(t.tx_data)) {
        t.flags = SPI_TRANS_USE_TXDATA;
        memcpy(t.tx_data, bytes, len);
    } else {
        ESP_RETURN_ON_FALSE(len <= EPD_CHUNK_BYTES, ESP_ERR_INVALID_SIZE, TAG,
                            "transfer of %u bytes too large", (unsigned)len);
        if (bytes != s_dma_buf) {
            memcpy(s_dma_buf, bytes, len);
        }
        t.tx_buffer = s_dma_buf;
    }
    return spi_device_polling_transmit(s_spi, &t);
}

static esp_err_t command(uint8_t cmd)
{
    return write_bytes(false, &cmd, 1);
}

static esp_err_t command_data(uint8_t cmd, const uint8_t *data, size_t len)
{
    ESP_RETURN_ON_ERROR(command(cmd), TAG, "command 0x%02x", cmd);
    return write_bytes(true, data, len);
}

static esp_err_t wait_ready(const char *what)
{
    const int64_t start = esp_timer_get_time();
    while (gpio_get_level(BOARD_EPD_BUSY) == 0) {
        if (esp_timer_get_time() - start > EPD_BUSY_TIMEOUT_MS * 1000LL) {
            ESP_LOGE(TAG, "BUSY timeout during %s", what);
            return ESP_ERR_TIMEOUT;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return ESP_OK;
}

static esp_err_t bus_init(void)
{
    const gpio_config_t outputs = {
        .pin_bit_mask = (1ULL << BOARD_EPD_RST) | (1ULL << BOARD_EPD_DC),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&outputs), TAG, "RST/DC gpio");

    const gpio_config_t busy = {
        .pin_bit_mask = 1ULL << BOARD_EPD_BUSY,
        .mode = GPIO_MODE_INPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&busy), TAG, "BUSY gpio");

    const spi_bus_config_t bus = {
        .mosi_io_num = BOARD_EPD_MOSI,
        .miso_io_num = GPIO_NUM_NC,
        .sclk_io_num = BOARD_EPD_SCLK,
        .quadwp_io_num = GPIO_NUM_NC,
        .quadhd_io_num = GPIO_NUM_NC,
        .max_transfer_sz = EPD_CHUNK_BYTES,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(EPD_SPI_HOST, &bus, SPI_DMA_CH_AUTO),
                        TAG, "SPI bus");

    const spi_device_interface_config_t dev = {
        .clock_speed_hz = EPD_SPI_CLOCK_HZ,
        .mode = 0,
        .spics_io_num = BOARD_EPD_CS,
        .queue_size = 1,
    };
    esp_err_t err = spi_bus_add_device(EPD_SPI_HOST, &dev, &s_spi);
    if (err != ESP_OK) {
        spi_bus_free(EPD_SPI_HOST);
        return err;
    }

    s_dma_buf = heap_caps_malloc(EPD_CHUNK_BYTES, MALLOC_CAP_DMA);
    if (s_dma_buf == NULL) {
        spi_bus_remove_device(s_spi);
        spi_bus_free(EPD_SPI_HOST);
        s_spi = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t epd_init(void)
{
    if (s_spi == NULL) {
        ESP_RETURN_ON_ERROR(bus_init(), TAG, "bus init");
    }

    gpio_set_level(BOARD_EPD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(100));
    gpio_set_level(BOARD_EPD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    ESP_RETURN_ON_ERROR(wait_ready("reset"), TAG, "reset");

    // Panel initialisation sequence from the Makerfabs reference firmware
    // for this panel. Registers 0x4D, 0xF0, 0xE3, 0xE0, 0xBA and 0xE9 are
    // undocumented vendor settings.
    static const struct {
        uint8_t cmd;
        uint8_t len;
        uint8_t data[7];
    } init_seq[] = {
        {0x4D, 1, {0x78}},
        {CMD_PANEL_SETTING, 2, {0x2F, 0x29}},
        {CMD_POWER_SETTING, 2, {0x07, 0x00}},
        {CMD_BOOSTER_SOFT_START, 7, {0x0D, 0x0B, 0x33, 0x0A, 0x20, 0x12, 0x16}},
        {CMD_PLL_CONTROL, 1, {0x08}},
        {CMD_TEMP_SENSOR_SELECT, 1, {0x00}},
        {CMD_VCOM_DATA_INTERVAL, 1, {0x37}},
        // 800 x 480
        {CMD_RESOLUTION, 4, {EPD_WIDTH >> 8, EPD_WIDTH & 0xFF, EPD_HEIGHT >> 8,
                             EPD_HEIGHT & 0xFF}},
        {CMD_GATE_SOURCE_START, 4, {0x00, 0x00, 0x00, 0x00}},
        {0xF0, 1, {0x7D}},
        {0xE3, 2, {0x08, 0x00}},
        {0xE0, 1, {0x00}},
        {0xBA, 1, {0x5A}},
        {0xE9, 1, {0x01}},
    };
    for (size_t i = 0; i < sizeof(init_seq) / sizeof(init_seq[0]); ++i) {
        ESP_RETURN_ON_ERROR(command_data(init_seq[i].cmd, init_seq[i].data,
                                         init_seq[i].len),
                            TAG, "init register 0x%02x", init_seq[i].cmd);
    }
    ESP_LOGI(TAG, "panel initialised (%dx%d)", EPD_WIDTH, EPD_HEIGHT);
    return ESP_OK;
}

esp_err_t epd_display(const uint8_t *frame, size_t length)
{
    ESP_RETURN_ON_FALSE(s_spi != NULL, ESP_ERR_INVALID_STATE, TAG,
                        "epd_init() not called");
    ESP_RETURN_ON_FALSE(frame != NULL && length == EPD_FRAME_BYTES,
                        ESP_ERR_INVALID_ARG, TAG, "bad frame");

    const int64_t start = esp_timer_get_time();
    ESP_RETURN_ON_ERROR(command(CMD_DATA_START), TAG, "data start");
    for (size_t off = 0; off < length; off += EPD_CHUNK_BYTES) {
        size_t n = length - off;
        if (n > EPD_CHUNK_BYTES) {
            n = EPD_CHUNK_BYTES;
        }
        memcpy(s_dma_buf, frame + off, n);
        ESP_RETURN_ON_ERROR(write_bytes(true, s_dma_buf, n), TAG,
                            "frame data at %u", (unsigned)off);
    }

    ESP_RETURN_ON_ERROR(command(CMD_POWER_ON), TAG, "power on");
    ESP_RETURN_ON_ERROR(wait_ready("power on"), TAG, "power on");
    vTaskDelay(pdMS_TO_TICKS(50));
    const uint8_t refresh_mode = 0x00;
    ESP_RETURN_ON_ERROR(command_data(CMD_DISPLAY_REFRESH, &refresh_mode, 1),
                        TAG, "refresh");
    ESP_RETURN_ON_ERROR(wait_ready("refresh"), TAG, "refresh");
    ESP_LOGI(TAG, "refresh done in %lld ms",
             (esp_timer_get_time() - start) / 1000);
    return ESP_OK;
}

esp_err_t epd_sleep(void)
{
    const uint8_t zero = 0x00;
    const uint8_t check = DEEP_SLEEP_CHECK_CODE;
    ESP_RETURN_ON_ERROR(command_data(CMD_POWER_OFF, &zero, 1), TAG,
                        "power off");
    ESP_RETURN_ON_ERROR(wait_ready("power off"), TAG, "power off");
    vTaskDelay(pdMS_TO_TICKS(50));
    return command_data(CMD_DEEP_SLEEP, &check, 1);
}
