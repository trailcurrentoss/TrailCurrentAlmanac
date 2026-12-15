// microSD card: mounting, and the refresh log kept on it.
//
// The card is mounted only for as long as one operation needs it, so it can
// be pulled out between refreshes.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#define SDCARD_MOUNT_POINT "/sdcard"

// Refresh log, appended to on every refresh. When it passes
// SDCARD_LOG_MAX_BYTES it is renamed to almanac.old (replacing the previous
// one) and a new log is started, so the card holds at most twice that.
#define SDCARD_LOG_PATH SDCARD_MOUNT_POINT "/almanac.log"
#define SDCARD_LOG_OLD_PATH SDCARD_MOUNT_POINT "/almanac.old"
#define SDCARD_LOG_MAX_BYTES (512 * 1024)

// Mount the card at SDCARD_MOUNT_POINT. Every successful mount must be
// followed by sdcard_unmount().
esp_err_t sdcard_mount(void);
void sdcard_unmount(void);

// Append `header` and then each of `lines` (one per line) to the log.
// Returns false if there is no card or the write failed.
bool sdcard_log_append(const char *header, const char *const *lines,
                       size_t count);

// Print the last `bytes` of the log to the console.
void sdcard_log_print_tail(size_t bytes);
