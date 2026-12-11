// The last campground map received from Headwaters, kept in its own flash
// partition ("campmap", see partitions.csv) so it survives deep sleep and
// power cuts and is still shown when a refresh can't reach the broker.
//
// The message is small (Headwaters caps it at 24 KB) and only changes when
// the vehicle arrives at a different campground, so flash wear is not a
// concern; map_store_save() also skips the write when nothing changed.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

// Load the stored map into a new PSRAM buffer (free with free()). False if
// nothing valid is stored.
bool map_store_load(uint8_t **data, size_t *len);

// Store `data` unless an identical copy is already there.
esp_err_t map_store_save(const uint8_t *data, size_t len);
