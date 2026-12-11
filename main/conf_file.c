#include "conf_file.h"

#include <ctype.h>
#include <string.h>

static char *trim(char *s)
{
    while (*s && isspace((unsigned char)*s)) {
        ++s;
    }
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) {
        *--end = '\0';
    }
    return s;
}

int conf_file_parse(char *text, conf_file_cb_t cb, conf_file_err_cb_t err,
                    void *ctx)
{
    // UTF-8 byte-order mark, as written by Windows Notepad.
    if ((unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF) {
        text += 3;
    }

    int count = 0;
    int line_no = 0;
    char *line = text;
    while (line != NULL) {
        char *next = strchr(line, '\n');
        if (next != NULL) {
            *next++ = '\0';
        }
        ++line_no;

        char *s = trim(line);  // also drops a trailing '\r'
        if (*s == '\0' || *s == '#' || *s == ';') {
            line = next;
            continue;
        }
        char *eq = strchr(s, '=');
        if (eq == NULL) {
            if (err) {
                err(ctx, line_no, s);
            }
            line = next;
            continue;
        }
        *eq = '\0';
        char *key = trim(s);
        char *value = trim(eq + 1);
        const size_t vlen = strlen(value);
        if (vlen >= 2 && value[0] == '"' && value[vlen - 1] == '"') {
            value[vlen - 1] = '\0';
            ++value;
        }
        if (*key == '\0') {
            if (err) {
                err(ctx, line_no, "(missing key)");
            }
            line = next;
            continue;
        }
        const int rc = cb(ctx, line_no, key, value);
        if (rc != 0) {
            return -rc;
        }
        ++count;
        line = next;
    }
    return count;
}
