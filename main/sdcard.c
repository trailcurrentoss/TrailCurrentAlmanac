#include "sdcard.h"

#include <stdio.h>
#include <sys/stat.h>

#include "board.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"

static const char *TAG = "sdcard";

static sdmmc_card_t *s_card;

esp_err_t sdcard_mount(void)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = BOARD_SD_CLK;
    slot.cmd = BOARD_SD_CMD;
    slot.d0 = BOARD_SD_D0;
    // Only D0 is wired. The ESP32-S3 defaults for D1-D7 are real GPIOs
    // (D4-D7 are the octal PSRAM pins), so mark them unused explicitly.
    slot.d1 = GPIO_NUM_NC;
    slot.d2 = GPIO_NUM_NC;
    slot.d3 = GPIO_NUM_NC;
    slot.d4 = GPIO_NUM_NC;
    slot.d5 = GPIO_NUM_NC;
    slot.d6 = GPIO_NUM_NC;
    slot.d7 = GPIO_NUM_NC;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    const esp_vfs_fat_sdmmc_mount_config_t mount = {
        .format_if_mount_failed = false,
        .max_files = 2,
        .allocation_unit_size = 0,
    };
    return esp_vfs_fat_sdmmc_mount(SDCARD_MOUNT_POINT, &host, &slot, &mount,
                                   &s_card);
}

void sdcard_unmount(void)
{
    if (s_card != NULL) {
        esp_vfs_fat_sdcard_unmount(SDCARD_MOUNT_POINT, s_card);
        s_card = NULL;
    }
}

bool sdcard_log_append(const char *header, const char *const *lines,
                       size_t count)
{
    const esp_err_t err = sdcard_mount();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "refresh log not written: no SD card (%s)",
                 esp_err_to_name(err));
        return false;
    }
    struct stat st;
    if (stat(SDCARD_LOG_PATH, &st) == 0 && st.st_size > SDCARD_LOG_MAX_BYTES) {
        remove(SDCARD_LOG_OLD_PATH);
        rename(SDCARD_LOG_PATH, SDCARD_LOG_OLD_PATH);
    }
    bool ok = false;
    FILE *f = fopen(SDCARD_LOG_PATH, "a");
    if (f != NULL) {
        ok = fprintf(f, "%s\n", header) > 0;
        for (size_t i = 0; ok && i < count; ++i) {
            ok = fprintf(f, "  %s\n", lines[i]) > 0;
        }
        // fclose() flushes; a write error can first show up here.
        ok = fclose(f) == 0 && ok;
    }
    if (!ok) {
        ESP_LOGW(TAG, "could not write %s", SDCARD_LOG_PATH);
    }
    sdcard_unmount();
    return ok;
}

void sdcard_log_print_tail(size_t bytes)
{
    if (sdcard_mount() != ESP_OK) {
        return;
    }
    FILE *f = fopen(SDCARD_LOG_PATH, "r");
    if (f != NULL) {
        struct stat st;
        long start = 0;
        if (stat(SDCARD_LOG_PATH, &st) == 0 && st.st_size > (off_t)bytes) {
            start = (long)(st.st_size - (off_t)bytes);
        }
        fseek(f, start, SEEK_SET);
        if (start > 0) {
            // Skip the partial line the seek landed in.
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') {
            }
        }
        ESP_LOGI(TAG, "--- last %u bytes of %s ---", (unsigned)bytes,
                 SDCARD_LOG_PATH);
        char line[160];
        while (fgets(line, sizeof(line), f) != NULL) {
            fputs(line, stdout);
        }
        fflush(stdout);
        ESP_LOGI(TAG, "--- end of log ---");
        fclose(f);
    }
    sdcard_unmount();
}
