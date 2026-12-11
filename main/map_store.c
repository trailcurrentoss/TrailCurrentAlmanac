#include "map_store.h"

#include <stdlib.h>
#include <string.h>

#include "campmap.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"

static const char *TAG = "map_store";

#define PARTITION_SUBTYPE 0x40
#define PARTITION_LABEL "campmap"
#define MAGIC 0x434d4354u  // "TCMC"
#define HEADER_BYTES 12    // magic, length, crc32

static const esp_partition_t *partition(void)
{
    const esp_partition_t *p = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, PARTITION_SUBTYPE, PARTITION_LABEL);
    if (p == NULL) {
        ESP_LOGE(TAG, "no \"%s\" partition; flash the partition table "
                      "(idf.py flash)",
                 PARTITION_LABEL);
    }
    return p;
}

bool map_store_load(uint8_t **data, size_t *len)
{
    *data = NULL;
    *len = 0;
    const esp_partition_t *p = partition();
    if (p == NULL) {
        return false;
    }
    uint32_t header[3];
    if (esp_partition_read(p, 0, header, sizeof(header)) != ESP_OK ||
        header[0] != MAGIC || header[1] == 0 ||
        header[1] > CAMPMAP_MAX_BYTES ||
        header[1] + HEADER_BYTES > p->size) {
        return false;
    }
    uint8_t *buf = heap_caps_malloc(header[1], MALLOC_CAP_SPIRAM |
                                                   MALLOC_CAP_8BIT);
    if (buf == NULL) {
        return false;
    }
    if (esp_partition_read(p, HEADER_BYTES, buf, header[1]) != ESP_OK ||
        esp_rom_crc32_le(0, buf, header[1]) != header[2]) {
        ESP_LOGW(TAG, "stored map is damaged; ignoring it");
        free(buf);
        return false;
    }
    *data = buf;
    *len = header[1];
    return true;
}

esp_err_t map_store_save(const uint8_t *data, size_t len)
{
    const esp_partition_t *p = partition();
    if (p == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    if (len == 0 || len > CAMPMAP_MAX_BYTES || len + HEADER_BYTES > p->size) {
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t *old = NULL;
    size_t old_len = 0;
    if (map_store_load(&old, &old_len)) {
        const bool same = old_len == len && memcmp(old, data, len) == 0;
        free(old);
        if (same) {
            return ESP_OK;
        }
    }

    const uint32_t header[3] = {MAGIC, (uint32_t)len,
                                esp_rom_crc32_le(0, data, len)};
    const size_t total = HEADER_BYTES + len;
    const size_t erase = (total + p->erase_size - 1) / p->erase_size *
                         p->erase_size;
    esp_err_t err = esp_partition_erase_range(p, 0, erase);
    if (err == ESP_OK) {
        err = esp_partition_write(p, HEADER_BYTES, data, len);
    }
    // Header last: a power cut mid-write leaves no valid magic.
    if (err == ESP_OK) {
        err = esp_partition_write(p, 0, header, sizeof(header));
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "saving map failed: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "saved new campground map (%u bytes)", (unsigned)len);
    }
    return err;
}
