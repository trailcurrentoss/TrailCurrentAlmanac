// Parser for the almanac.conf "key = value" format. Pure C, no ESP-IDF
// dependency.
//
//   - One setting per line: key = value. Spaces around the key, the '=' and
//     the value are ignored.
//   - Lines starting with '#' or ';' (after leading spaces) are comments, as
//     are blank lines. There are no trailing comments: everything after the
//     '=' is the value, so a password may contain '#'.
//   - A value wrapped in double quotes keeps its leading/trailing spaces;
//     the quotes themselves are removed.
//   - An empty value (key =) is valid and means "clear this setting".
//   - Windows (CRLF) line endings and a UTF-8 byte-order mark are accepted.
#pragma once

#include <stddef.h>

// Called for each setting. `line` is 1-based. Return 0 to continue.
typedef int (*conf_file_cb_t)(void *ctx, int line, const char *key,
                              const char *value);

// Called for each line that is neither a setting nor a comment.
typedef void (*conf_file_err_cb_t)(void *ctx, int line, const char *text);

// Parse `text` in place (it is modified). Returns the number of settings
// passed to `cb`, or the callback's non-zero return value negated.
int conf_file_parse(char *text, conf_file_cb_t cb, conf_file_err_cb_t err,
                    void *ctx);
