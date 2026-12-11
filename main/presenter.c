#include "presenter.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define COPY(dst, src) snprintf((dst), sizeof(dst), "%s", (src))

static bool clock_valid(int64_t t)
{
    return t >= PRESENTER_CLOCK_VALID_AFTER;
}

static void local_tm(int64_t t, struct tm *out)
{
    const time_t tt = (time_t)t;
    localtime_r(&tt, out);
}

static void format_hhmm(int64_t t, char *out, size_t len)
{
    struct tm tm;
    local_tm(t, &tm);
    snprintf(out, len, "%02d:%02d", tm.tm_hour, tm.tm_min);
}

static void format_duration(int64_t seconds, char *out, size_t len)
{
    if (seconds < 0) {
        seconds = 0;
    }
    if (seconds > 99 * 3600) {
        seconds = 99 * 3600;  // keeps the text short; never reached by sun times
    }
    const int minutes = (int)((seconds + 30) / 60);
    if (minutes >= 60) {
        snprintf(out, len, "%dh %02dm", (minutes / 60) % 100, minutes % 60);
    } else {
        snprintf(out, len, "%dm", minutes % 60);
    }
}

// When a stale reading was taken: a time today, a date before today, or an
// age when the clock was not set.
static void format_since(int64_t at, const presenter_context_t *ctx,
                         char *out, size_t len)
{
    if (clock_valid(ctx->now) && clock_valid(at)) {
        struct tm then;
        struct tm now;
        local_tm(at, &then);
        local_tm(ctx->now, &now);
        if (then.tm_year == now.tm_year && then.tm_yday == now.tm_yday) {
            snprintf(out, len, "%02d:%02d", then.tm_hour, then.tm_min);
        } else {
            char month[8];
            strftime(month, sizeof(month), "%b", &then);
            snprintf(out, len, "%s %d", month, then.tm_mday);
        }
        return;
    }
    const int64_t age = ctx->now - at;
    if (age < 3600) {
        snprintf(out, len, "%d min ago", (int)(age / 60));
    } else if (age < 48 * 3600) {
        snprintf(out, len, "%d h ago", (int)(age / 3600));
    } else {
        snprintf(out, len, "%d days ago", (int)(age / 86400));
    }
}

static void group_status(const readings_t *r, readings_group_t group,
                         const presenter_context_t *ctx,
                         dashboard_status_t *st)
{
    memset(st, 0, sizeof(*st));
    const readings_seen_t *seen = &r->seen[group];
    if (seen->at == 0) {
        st->state = DASH_NO_DATA;
    } else if (seen->cycle == ctx->cycle) {
        st->state = DASH_FRESH;
    } else {
        st->state = DASH_STALE;
        format_since(seen->at, ctx, st->since, sizeof(st->since));
    }
}

// --- Header ------------------------------------------------------------------

static void build_header(const presenter_context_t *ctx, dashboard_model_t *m)
{
    const bool have_clock = clock_valid(ctx->now);
    if (have_clock) {
        struct tm tm;
        local_tm(ctx->now, &tm);
        char head[16];
        strftime(head, sizeof(head), "%a, %b", &tm);
        snprintf(m->date, sizeof(m->date), "%s %d", head, tm.tm_mday);
    }

    char next[24] = "";
    if (ctx->next_refresh != 0) {
        if (have_clock) {
            format_hhmm(ctx->next_refresh, next, sizeof(next));
        } else {
            snprintf(next, sizeof(next), "in %d min", ctx->refresh_minutes);
        }
    }

    m->status_problem = ctx->link != LINK_OK;
    switch (ctx->link) {
    case LINK_NOT_CONFIGURED:
        COPY(m->status_bold, "Not set up");
        COPY(m->status_tail, " · add almanac.conf to the SD card");
        return;
    case LINK_WIFI_FAILED:
        COPY(m->status_bold, "Offline");
        snprintf(m->status_tail, sizeof(m->status_tail),
                 " · WiFi not reached · retry %s", next);
        return;
    case LINK_BROKER_FAILED:
        COPY(m->status_bold, "Offline");
        snprintf(m->status_tail, sizeof(m->status_tail),
                 " · TrailCurrent not reached · retry %s", next);
        return;
    case LINK_NO_DATA:
        COPY(m->status_bold, "No data");
        snprintf(m->status_tail, sizeof(m->status_tail),
                 " · nothing received · retry %s", next);
        return;
    case LINK_OK:
        break;
    }

    if (have_clock) {
        COPY(m->status_lead, "As of ");
        format_hhmm(ctx->now, m->status_bold, sizeof(m->status_bold));
        snprintf(m->status_tail, sizeof(m->status_tail), " · next %s", next);
    } else {
        COPY(m->status_bold, "Updated");
        snprintf(m->status_tail, sizeof(m->status_tail),
                 " · clock not set · next %s", next);
    }
}

// --- Battery and tanks -------------------------------------------------------

static void build_battery(const readings_t *r, const presenter_context_t *ctx,
                          dashboard_model_t *m)
{
    group_status(r, RD_ENERGY, ctx, &m->battery_status);
    if (!(r->energy_fields & RD_ENERGY_PERCENT)) {
        m->battery_status.state = DASH_NO_DATA;
        return;
    }
    m->battery_percent = (int)lroundf(r->battery_percent);

    const bool have_voltage = r->energy_fields & RD_ENERGY_VOLTAGE;
    const bool have_charge = (r->energy_fields & RD_ENERGY_CHARGE_TYPE) &&
                             r->charge_type[0] &&
                             strcmp(r->charge_type, "off") != 0 &&
                             strcmp(r->charge_type, "unknown") != 0;
    char volts[16] = "";
    if (have_voltage) {
        snprintf(volts, sizeof(volts), "%.1f V", r->battery_voltage);
    }

    if (r->energy_fields & RD_ENERGY_BATTERY_WATTS) {
        if (r->battery_watts < 0) {
            if (r->energy_fields & RD_ENERGY_TIME_LEFT) {
                char left[16];
                format_duration((int64_t)r->time_remaining_min * 60, left,
                                sizeof(left));
                snprintf(m->battery_detail, sizeof(m->battery_detail),
                         "Discharging · %s left", left);
            } else {
                snprintf(m->battery_detail, sizeof(m->battery_detail),
                         "Discharging%s%s", have_voltage ? " · " : "", volts);
            }
            return;
        }
        if (r->battery_watts > 0) {
            if (have_charge) {
                snprintf(m->battery_detail, sizeof(m->battery_detail),
                         "Charging · %s", r->charge_type);
            } else {
                snprintf(m->battery_detail, sizeof(m->battery_detail),
                         "Charging%s%s", have_voltage ? " · " : "", volts);
            }
            return;
        }
        snprintf(m->battery_detail, sizeof(m->battery_detail), "Idle%s%s",
                 have_voltage ? " · " : "", volts);
        return;
    }
    if (have_charge) {
        snprintf(m->battery_detail, sizeof(m->battery_detail), "Charger: %s",
                 r->charge_type);
    } else {
        COPY(m->battery_detail, volts);
    }
}

// Reservoir reports in 25 % steps (0, 25, 50, 75, 100). Fresh water warns
// at its last reading before empty and alerts when empty; grey and black
// warn at 75 % and alert when full.
#define FRESH_LOW_PERCENT 25
#define WASTE_HIGH_PERCENT 75

static int clamp_percent(int v)
{
    return v < 0 ? 0 : (v > 100 ? 100 : v);
}

static void build_tanks(const readings_t *r, const presenter_context_t *ctx,
                        dashboard_model_t *m)
{
    group_status(r, RD_WATER, ctx, &m->tanks_status);
    COPY(m->tanks[0].label, "Fresh");
    COPY(m->tanks[1].label, "Grey");
    COPY(m->tanks[2].label, "Black");
    m->tanks[0].percent = clamp_percent(r->fresh);
    m->tanks[1].percent = clamp_percent(r->grey);
    m->tanks[2].percent = clamp_percent(r->black);
    m->tanks[0].warn = m->tanks[0].percent <= FRESH_LOW_PERCENT;
    m->tanks[0].alert = m->tanks[0].percent == 0;
    for (int i = 1; i <= 2; ++i) {
        m->tanks[i].warn = m->tanks[i].percent >= WASTE_HIGH_PERCENT;
        m->tanks[i].alert = m->tanks[i].percent == 100;
    }
}

// --- Daylight ----------------------------------------------------------------

typedef enum {
    SUN_RISES_AND_SETS,
    SUN_ALWAYS_UP,
    SUN_ALWAYS_DOWN,
} sun_kind_t;

// Sunrise and sunset (unix time) for local mean solar day `day` at
// `lat`/`lon` (degrees, east positive). The sunrise equation with the usual
// refraction and solar-disc correction; good to a minute or two.
static sun_kind_t sun_times(double lat, double lon, int64_t day,
                            int64_t *rise, int64_t *set)
{
    const double deg = M_PI / 180.0;
    const double j2000_unix = 946728000.0;  // 2000-01-01 12:00 UTC
    const double noon = (double)day * 86400.0 + 43200.0 - lon / 360.0 * 86400.0;
    const double jstar = (noon - j2000_unix) / 86400.0;

    const double mean_anomaly = fmod(357.5291 + 0.98560028 * jstar, 360.0);
    const double m_rad = mean_anomaly * deg;
    const double center = 1.9148 * sin(m_rad) + 0.0200 * sin(2 * m_rad) +
                          0.0003 * sin(3 * m_rad);
    const double ecliptic_lon =
        fmod(mean_anomaly + center + 180.0 + 102.9372, 360.0) * deg;
    const double transit =
        jstar + 0.0053 * sin(m_rad) - 0.0069 * sin(2 * ecliptic_lon);
    const double sin_decl = sin(ecliptic_lon) * sin(23.4397 * deg);
    const double cos_decl = cos(asin(sin_decl));
    const double cos_hour = (sin(-0.833 * deg) - sin(lat * deg) * sin_decl) /
                            (cos(lat * deg) * cos_decl);
    if (cos_hour > 1.0) {
        return SUN_ALWAYS_DOWN;
    }
    if (cos_hour < -1.0) {
        return SUN_ALWAYS_UP;
    }
    const double half_day = acos(cos_hour) / (2 * M_PI) * 86400.0;
    const double transit_unix = j2000_unix + transit * 86400.0;
    *rise = (int64_t)llround(transit_unix - half_day);
    *set = (int64_t)llround(transit_unix + half_day);
    return SUN_RISES_AND_SETS;
}

static void set_daylight_event(dashboard_model_t *m, const char *lead,
                               int64_t now, int64_t when)
{
    COPY(m->daylight_lead, lead);
    format_duration(when - now, m->daylight_bold, sizeof(m->daylight_bold));
    char at[8];
    format_hhmm(when, at, sizeof(at));
    snprintf(m->daylight_tail, sizeof(m->daylight_tail), " · %s", at);
}

static void build_daylight(const readings_t *r, const presenter_context_t *ctx,
                           dashboard_model_t *m)
{
    m->sun_progress = -1.0f;
    if (r->seen[RD_GPS].at == 0) {
        COPY(m->daylight_lead, "Waiting for a GPS position");
        return;
    }
    if (!clock_valid(ctx->now)) {
        COPY(m->daylight_lead, "Waiting for GPS time");
        return;
    }
    m->daylight_known = true;

    const double lat = r->latitude;
    const double lon = r->longitude;
    const int64_t now = ctx->now;
    const int64_t day = (int64_t)floor(((double)now + lon / 360.0 * 86400.0) /
                                       86400.0);
    int64_t rise = 0;
    int64_t set = 0;
    switch (sun_times(lat, lon, day, &rise, &set)) {
    case SUN_ALWAYS_UP:
        COPY(m->daylight_lead, "Sun up all day");
        m->sun_progress = 0.5f;
        return;
    case SUN_ALWAYS_DOWN:
        COPY(m->daylight_lead, "Sun stays down today");
        return;
    case SUN_RISES_AND_SETS:
        break;
    }

    if (now < rise) {
        set_daylight_event(m, "Sunrise in ", now, rise);
    } else if (now <= set) {
        set_daylight_event(m, "Sunset in ", now, set);
        m->sun_progress = (float)(now - rise) / (float)(set - rise);
    } else if (sun_times(lat, lon, day + 1, &rise, &set) ==
               SUN_RISES_AND_SETS) {
        set_daylight_event(m, "Sunrise in ", now, rise);
    } else {
        COPY(m->daylight_lead, "Sun stays down tomorrow");
    }
}

// --- Tiles -------------------------------------------------------------------

static void build_tiles(const readings_t *r, const presenter_context_t *ctx,
                        dashboard_model_t *m)
{
    dashboard_tile_t *inside = &m->tiles[0];
    COPY(inside->label, "Inside");
    group_status(r, RD_CLIMATE, ctx, &inside->status);
    snprintf(inside->value, sizeof(inside->value), "%ld°F",
             lroundf(r->temp_f));
    snprintf(inside->detail, sizeof(inside->detail), "%ld%% humidity",
             lroundf(r->humidity));

    dashboard_tile_t *air = &m->tiles[1];
    COPY(air->label, "Air");
    group_status(r, RD_AIR, ctx, &air->status);
    COPY(air->value, r->eco2_ppm < 800    ? "Good"
                     : r->eco2_ppm < 1500 ? "Fair"
                                          : "Poor");
    snprintf(air->detail, sizeof(air->detail), "CO₂ %d ppm", r->eco2_ppm);

    dashboard_tile_t *lights = &m->tiles[2];
    COPY(lights->label, "Devices");
    group_status(r, RD_LIGHTS, ctx, &lights->status);
    snprintf(lights->value, sizeof(lights->value), "%d",
             __builtin_popcount(r->lights_on) +
                 __builtin_popcount(r->relays_on));
    COPY(lights->unit, "on");
    snprintf(lights->detail, sizeof(lights->detail), "of %d reporting",
             __builtin_popcount(r->lights_reporting) +
                 __builtin_popcount(r->relays_reporting));

    // Loads = solar in minus net battery flow (positive = charging), the same
    // derivation the Headwaters energy screen uses. Without solar, fall back
    // to the draw reported while discharging.
    dashboard_tile_t *load = &m->tiles[3];
    COPY(load->label, "Load");
    group_status(r, RD_ENERGY, ctx, &load->status);
    const uint32_t f = r->energy_fields;
    int watts;
    if ((f & RD_ENERGY_SOLAR) && (f & RD_ENERGY_BATTERY_WATTS)) {
        watts = r->solar_watts - r->battery_watts;
    } else if (f & RD_ENERGY_CONSUMPTION) {
        watts = r->consumption_watts;
    } else {
        load->status.state = DASH_NO_DATA;
        watts = 0;
    }
    snprintf(load->value, sizeof(load->value), "%d", watts < 0 ? 0 : watts);
    COPY(load->unit, "W");
    if (f & RD_ENERGY_SOLAR) {
        snprintf(load->detail, sizeof(load->detail), "Solar %d W in",
                 r->solar_watts);
    }
}

// --- Location ----------------------------------------------------------------

static void format_thousands(int v, char *out, size_t len)
{
    char digits[16];
    snprintf(digits, sizeof(digits), "%d", abs(v));
    const int n = (int)strlen(digits);
    size_t o = 0;
    if (v < 0 && o + 1 < len) {
        out[o++] = '-';
    }
    for (int i = 0; i < n && o + 1 < len; ++i) {
        if (i > 0 && (n - i) % 3 == 0 && o + 1 < len) {
            out[o++] = ',';
        }
        out[o++] = digits[i];
    }
    out[o] = '\0';
}

// The larger of the two tilts, or "Level" within half a degree.
static void format_level(float pitch, float roll, char *out, size_t len)
{
    if (fabsf(pitch) < 0.5f && fabsf(roll) < 0.5f) {
        snprintf(out, len, "Level");
    } else if (fabsf(roll) >= fabsf(pitch)) {
        snprintf(out, len, "%s side high %.1f°", roll > 0 ? "Right" : "Left",
                 fabsf(roll));
    } else {
        snprintf(out, len, "%s high %.1f°", pitch > 0 ? "Front" : "Rear",
                 fabsf(pitch));
    }
}

static void build_location(const readings_t *r,
                           const presenter_context_t *ctx,
                           dashboard_model_t *m)
{
    m->map_view = ctx->map_view;
    m->map = ctx->map;
    if (ctx->map_view == CAMPMAP_VIEW_MAP && ctx->map != NULL) {
        COPY(m->place, ctx->map->name);
    }
    m->have_position = r->seen[RD_GPS].at != 0;
    m->latitude = r->latitude;
    m->longitude = r->longitude;
    group_status(r, RD_GPS, ctx, &m->location_status);

    snprintf(m->coordinates, sizeof(m->coordinates), "%.2f° %c, %.2f° %c",
             fabs(r->latitude), r->latitude < 0 ? 'S' : 'N',
             fabs(r->longitude), r->longitude < 0 ? 'W' : 'E');

    char altitude[20] = "";
    if (r->has_altitude) {
        char num[12];
        format_thousands(r->altitude_ft, num, sizeof(num));
        snprintf(altitude, sizeof(altitude), "%s ft", num);
    }
    char level[24] = "";
    if (r->seen[RD_LEVEL].at != 0 && r->seen[RD_LEVEL].cycle == ctx->cycle) {
        format_level(r->pitch, r->roll, level, sizeof(level));
    }
    snprintf(m->position_detail, sizeof(m->position_detail), "%s%s%s",
             altitude, (altitude[0] && level[0]) ? " · " : "", level);
}

void presenter_build(const readings_t *r, const presenter_context_t *ctx,
                     dashboard_model_t *m)
{
    memset(m, 0, sizeof(*m));
    build_header(ctx, m);
    build_battery(r, ctx, m);
    build_tanks(r, ctx, m);
    build_daylight(r, ctx, m);
    build_tiles(r, ctx, m);
    build_location(r, ctx, m);
}
