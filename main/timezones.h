// IANA timezone name -> POSIX TZ string, for the zones TrailCurrent is
// likely to be used in. Pure C, no ESP-IDF dependency.
//
// Headwaters publishes the host's timezone as an IANA name (retained on
// os/timezone/current), but newlib's localtime() needs a POSIX TZ rule, and
// the full tz database does not fit on the device.
#pragma once

// POSIX TZ string for `iana`, or NULL if it is not in the table.
const char *timezone_posix_for_iana(const char *iana);

// `name` as a POSIX TZ string: an IANA name from the table is translated,
// anything without a '/' is assumed to be POSIX already. NULL when it is an
// IANA name the table does not know.
const char *timezone_resolve(const char *name);
