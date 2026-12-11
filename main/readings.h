// Raw readings received from TrailCurrent over MQTT.
//
// Pure C, no ESP-IDF dependency (the host preview builds presenter.c against
// it). The firmware keeps one instance in RTC memory so the last values
// survive deep sleep between refreshes. A power cut or reset clears it, so
// after power-on every section starts out as "no data".
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Data groups. Each MQTT topic feeds exactly one group, and freshness is
// tracked per group.
typedef enum {
    RD_ENERGY = 0,  // local/energy/status
    RD_WATER,       // local/water/status
    RD_CLIMATE,     // local/airquality/temphumid
    RD_AIR,         // local/airquality/status
    RD_GPS,         // local/gps/latlon (+ local/gps/alt)
    RD_LEVEL,       // local/level/tilt
    RD_LIGHTS,      // local/lights/<n>/status + local/relays/<n>/status
    RD_GROUP_COUNT
} readings_group_t;

#define RD_BIT(group) (1u << (group))
#define RD_ALL_GROUPS ((1u << RD_GROUP_COUNT) - 1u)

// Bits in readings_t.energy_fields: local/energy/status is a merged
// accumulator in Headwaters, so any one message may carry only some fields.
#define RD_ENERGY_PERCENT (1u << 0)
#define RD_ENERGY_VOLTAGE (1u << 1)
#define RD_ENERGY_BATTERY_WATTS (1u << 2)
#define RD_ENERGY_CONSUMPTION (1u << 3)
#define RD_ENERGY_SOLAR (1u << 4)
#define RD_ENERGY_CHARGE_TYPE (1u << 5)
#define RD_ENERGY_TIME_LEFT (1u << 6)

#define RD_LIGHT_COUNT 24

typedef struct {
    int64_t at;      // time() when last received; 0 = never
    uint32_t cycle;  // refresh cycle it was received in
} readings_seen_t;

typedef struct {
    readings_seen_t seen[RD_GROUP_COUNT];

    // RD_ENERGY
    uint32_t energy_fields;
    float battery_percent;
    float battery_voltage;
    int battery_watts;      // + charging, - discharging (Victron convention)
    int consumption_watts;  // draw while discharging, else 0
    int solar_watts;
    int time_remaining_min;
    char charge_type[16];   // "bulk", "absorption", "float", "off", ...

    // RD_WATER, percent
    int fresh;
    int grey;
    int black;

    // RD_CLIMATE
    float temp_f;
    float humidity;

    // RD_AIR
    int eco2_ppm;

    // RD_GPS
    double latitude;
    double longitude;
    bool has_altitude;
    int altitude_ft;

    // RD_LEVEL, degrees. pitch > 0: front high. roll > 0: right side high.
    float pitch;
    float roll;

    // RD_LIGHTS. Headwaters keeps Torrent channels (local/lights/<n>) and
    // Switchback relays (local/relays/<n>) in one list; the Devices tile
    // counts both. bit n = channel n+1 on each topic family.
    uint32_t lights_reporting;
    uint32_t lights_on;
    uint32_t relays_reporting;
    uint32_t relays_on;
} readings_t;

// Add `delta` seconds to every "received at" timestamp. Used when the clock
// is set from GPS so ages stay correct across the jump.
static inline void readings_shift_time(readings_t *r, int64_t delta)
{
    for (int i = 0; i < RD_GROUP_COUNT; ++i) {
        if (r->seen[i].at != 0) {
            r->seen[i].at += delta;
        }
    }
}

// Groups received at least once since power-on.
static inline uint32_t readings_known_groups(const readings_t *r)
{
    uint32_t mask = 0;
    for (int i = 0; i < RD_GROUP_COUNT; ++i) {
        if (r->seen[i].at != 0) {
            mask |= RD_BIT(i);
        }
    }
    return mask;
}
