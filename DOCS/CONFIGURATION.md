# Configuring the Almanac

The Almanac needs to know two things before it can show anything: which WiFi
network to join, and how to reach the TrailCurrent MQTT broker on Headwaters.
You give it both with a text file on a microSD card.

- [Quick start](#quick-start)
- [The settings file](#the-settings-file)
- [Settings reference](#settings-reference)
- [When the file is read](#when-the-file-is-read)
- [Changing or clearing settings](#changing-or-clearing-settings)
- [What the screen tells you](#what-the-screen-tells-you)
- [Refresh cycle and deep sleep](#refresh-cycle-and-deep-sleep)
- [Campground map](#campground-map)
- [Clock and timezone](#clock-and-timezone)
- [Data the Almanac reads from TrailCurrent](#data-the-almanac-reads-from-trailcurrent)
- [Security notes](#security-notes)
- [Troubleshooting](#troubleshooting)

## Quick start

1. Format a microSD card as **FAT32** (most cards up to 32 GB already are).
2. Copy [`almanac.conf.example`](../almanac.conf.example) to the root of the
   card and rename it to **`almanac.conf`**.
3. Edit it: set `wifi_ssid`, `wifi_password`, `mqtt_username` and
   `mqtt_password`. `mqtt_host` already points at `headwaters.local`.
4. Put the card in the Almanac and press **RESET** (or power it on).

About 30–60 seconds later the panel shows live values, with
"As of *hh:mm* · next *hh:mm*" in the top-right corner. The settings now
live in the board's flash, so you can take the card out.

## The settings file

| | |
|---|---|
| File name | `almanac.conf`, lower case is fine. FAT is case-insensitive. |
| Location | Root of the card: `/almanac.conf`, not inside a folder |
| Card format | FAT32 (or FAT16). exFAT is not supported. |
| Encoding | Plain text, UTF-8 or ASCII. A UTF-8 byte-order mark is ignored. |
| Line endings | Unix (LF) or Windows (CRLF) |
| Maximum size | 4 KB |

### Format

```ini
# A comment. Lines starting with # or ; are ignored, as are blank lines.
wifi_ssid = MyRigWiFi
wifi_password = change-me
mqtt_password = "  spaces kept  "
timezone =
```

- One `key = value` setting per line. Spaces around the key, the `=` and the
  value are trimmed.
- **Everything after the first `=` is the value.** There are no trailing
  comments, so a password may contain `#`, `;` or `=`.
- Wrap a value in double quotes to keep leading or trailing spaces. The quotes
  are removed. Quotes in the middle of a value are kept as-is.
- An empty value (`key =`) **clears** that setting on the device, so the
  default applies.
- Settings that are not in the file are left as they are on the device. A
  file containing only `refresh_minutes = 10` changes only the refresh
  interval.
- Unknown keys and malformed lines are skipped with a warning on the serial
  log. The rest of the file is still applied.
- An invalid value (too long, out of range) is skipped with a warning, and the
  device keeps its previous value for that setting.

## Settings reference

| Key | Required | Default | Limits | Meaning |
|---|---|---|---|---|
| `wifi_ssid` | yes | — | 1–32 bytes | WiFi network name. 2.4 GHz networks only (the ESP32-S3 has no 5 GHz radio). |
| `wifi_password` | for secured networks | empty | 8–64 characters, or empty | WPA/WPA2/WPA3-Personal passphrase. Leave empty for an open network. |
| `mqtt_host` | no | `headwaters.local` | up to 64 bytes | Hostname or IP address of Headwaters' MQTT broker. Headwaters always answers to `headwaters.local` over mDNS; set this only to use an IP address or another name. |
| `mqtt_port` | no | `8883` | 1–65535 | Broker TLS port. Headwaters uses 8883. |
| `mqtt_username` | yes | — | up to 64 bytes | Broker username: `MQTT_USERNAME` in Headwaters' `.env`. |
| `mqtt_password` | yes, in practice | empty | up to 128 bytes | Broker password: `MQTT_PASSWORD` in Headwaters' `.env`. |
| `refresh_minutes` | no | `5` | 1–1440 | Minutes between refreshes. |
| `timezone` | no | from Headwaters | up to 63 bytes | Local timezone for the clock. Empty: use the timezone Headwaters is set to. See [Clock and timezone](#clock-and-timezone). |

The Almanac counts as "set up" once it has `wifi_ssid` and `mqtt_username`. Until then it shows **Not set up** and does not try to
connect.

The connection always uses TLS (`mqtts://`). There is no setting for a
plain-text broker, since Headwaters does not offer one.

## When the file is read

The card is checked **only on a power-on or a reset** (the RESET button, or
after flashing). Waking from deep sleep for a scheduled refresh does not
touch the card. That keeps each refresh short and means a card left in the
slot costs nothing.

On those boots:

1. The card is mounted. If there is no card, or it can't be read, the
   device carries on with the settings it already has.
2. If `/almanac.conf` exists, every valid setting in it is written into the
   board's NVS flash, replacing what was there. A setting is only rewritten if
   its value actually changed, to avoid wearing the flash.
3. The card is unmounted and the device continues with the merged settings.

Because the settings persist in flash, the card is only needed when you
want to change something. Leaving it in is harmless.

## Changing or clearing settings

- **Change a setting:** put a file containing just that line (or the whole
  file) on the card and press RESET.
- **Clear a setting:** include it with an empty value, e.g. `timezone =`.
- **Forget everything:** erase the NVS partition with
  `idf.py -p <port> erase-flash` and flash the firmware again, or use
  `parttool.py erase_partition --partition-name nvs`.

## What the screen tells you

The panel never shows made-up values. Each section is in one of three
states:

| State | What you see | Meaning |
|---|---|---|
| Current | Values, no tag | Received during the latest refresh. |
| **NOT UPDATED** | The last value, with a red **NOT UPDATED** tag (tiles and the location footer say "Not updated · *time*") and the time of that last reading | The latest refresh did not deliver this data. The value may be out of date. |
| **NO DATA** | `--` and an outlined **NO DATA** tag, or "No reading yet" | Nothing has been received since the board was powered on. |

The status line in the top-right corner describes the latest refresh:

| Status line | Meaning |
|---|---|
| As of **14:30** · next 14:35 | Refresh succeeded at 14:30, next one at 14:35. |
| **Not set up** · add almanac.conf to the SD card | No WiFi/broker settings. The device does not refresh until it is reset with a valid card. |
| **Offline** · WiFi not reached · retry 14:35 | Could not join the WiFi network within 20 s. |
| **Offline** · TrailCurrent not reached · retry 14:35 | WiFi works but the MQTT broker refused or did not answer. Check `mqtt_host`, `mqtt_port`, username and password. |
| **No data** · nothing received · retry 14:35 | Connected to the broker but no TrailCurrent data arrived within 15 s. Is Headwaters' CAN bridge running? |
| **Updated** · clock not set · next in 5 min | Refresh worked but there has been no GPS time yet, so times are not shown. |

Problems are drawn in red. Readings are kept in memory that survives deep
sleep but not a power cut. After power-on everything starts as **NO DATA**
until the first successful refresh.

Some sections only appear when the matching TrailCurrent module is
installed. With no Reservoir, for example, the tanks stay at **NO DATA**.

## Refresh cycle and deep sleep

Each refresh:

1. Wake from deep sleep (or boot).
2. Join WiFi (up to 20 s) and connect to the broker over TLS (up to 15 s).
3. Listen for readings. TrailCurrent's status topics are not retained;
   Headwaters republishes each module's data as it arrives, every 1–2 s for
   most modules. The Almanac listens until every kind of data it has seen
   before has arrived again, or 15 s have passed. The very first refresh
   after power-on always listens for the full 15 s, because it doesn't yet
   know which modules exist.
4. Turn WiFi off, draw the dashboard and run a full e-paper refresh (about
   20 s; the panel holds the image with no power).
5. Deep sleep until `refresh_minutes` after the start of this refresh.

The interval is measured from the start of one refresh to the start of the
next, so the cadence stays at e.g. 5 minutes no matter how long a refresh
takes. When the device is not set up, it sleeps until it is reset.

### Flashing a sleeping board

The USB port goes away while the ESP32-S3 is in deep sleep, so
`idf.py flash` may not find it. Put the board in download mode first: hold
**BOOT**, press and release **RESET**, then release **BOOT**. After flashing,
press **RESET** to run the new firmware. To watch the log, press **RESET**
while `idf.py monitor` is running; the log stops each time the board goes
back to sleep.

## Campground map

The map panel, top right, shows the campground you're at, built from
OpenStreetMap data. Headwaters does the work:

1. The offline map bundle installed on Headwaters includes
   `campgrounds.tcpack`: every campground in the bundle's region with the
   OSM features inside it (outline, campsites, cabins, buildings, roads,
   paths, water, toilets, showers, water taps, dump stations and so on).
2. When the GPS position is inside a campground's mapped outline (or
   within 100 m of it), or within 250 m of a campground mapped only as a
   point, Headwaters projects that campground onto the panel and publishes
   it, retained, on `local/almanac/map`.
3. The Almanac receives it on its next refresh, draws it, and keeps a copy
   in flash. The red pin is drawn from the Almanac's own GPS reading, so it
   follows you around the campground without a new map.

What the panel shows:

| Panel | Meaning |
|---|---|
| The map | You're at a campground. Its name appears in the footer. |
| **No campground nearby** | Headwaters has GPS but you aren't at a campground in its map data. |
| **No campground data** | The map bundle on Headwaters predates campground maps. Build and install a new bundle. |
| **Campground map · Waiting for a map** | Nothing received from Headwaters yet, e.g. right after setup, or Headwaters has no GPS fix. |

The map shows only what OpenStreetMap has. Many campgrounds have an
outline, roads and amenities but no individual campsites, and some are
mapped only as a single point. Improving the campground on
[openstreetmap.org](https://www.openstreetmap.org) improves your map after
the next bundle build.

The last map is kept in the `campmap` flash partition (see
`partitions.csv`), so it survives power cuts and still shows when a
refresh can't reach Headwaters. Flashing with `idf.py flash` writes the
partition table; the map partition itself starts empty.

Map data © OpenStreetMap contributors, available under the Open Database
License. The attribution is drawn on the map.

## Clock and timezone

The Almanac has no internet time source. It sets its clock from the GPS time
that TrailCurrent publishes (`local/gps/time`, from Milepost/Bearing). The
clock keeps running through deep sleep and is corrected on every refresh that
receives GPS time. After a power cut it is unset until GPS time arrives
again. Until then the header shows "clock not set" and the daylight section
waits.

The timezone comes from, in order:

1. `timezone` in the settings, if set.
2. The timezone configured in Headwaters (published on `os/timezone/current`).
3. UTC.

`timezone` accepts either a POSIX TZ string, e.g. `MST7MDT,M3.2.0,M11.1.0` or
`AEST-10`, which works for any zone, or one of these IANA names:

```
America/New_York       America/Detroit        America/Toronto
America/Indiana/Indianapolis                  America/Kentucky/Louisville
America/Chicago        America/Winnipeg       America/Regina
America/Denver         America/Boise          America/Edmonton
America/Phoenix        America/Los_Angeles    America/Vancouver
America/Anchorage      America/Juneau         Pacific/Honolulu
America/Halifax        America/St_Johns       America/Puerto_Rico
America/Mexico_City    Europe/London          Europe/Dublin
Europe/Lisbon          Europe/Paris           Europe/Berlin
Europe/Amsterdam       Europe/Madrid          Europe/Rome
Europe/Stockholm       Europe/Helsinki        Australia/Sydney
Australia/Melbourne    Australia/Brisbane     Australia/Adelaide
Australia/Perth        Pacific/Auckland       Etc/UTC
```

If Headwaters is set to a zone not in this list, the serial log says so.
Set `timezone` to a POSIX string in that case. The list lives in
[`main/timezones.c`](../main/timezones.c).

## Data the Almanac reads from TrailCurrent

| Section | MQTT topic | Fields used | Source module |
|---|---|---|---|
| Battery, Load tile | `local/energy/status` | `battery_percent`, `battery_voltage`, `battery_watts`, `consumption_watts`, `solar_watts`, `charge_type`, `time_remaining_minutes` | Battery monitor and solar charger, via Headwaters |
| Water tanks | `local/water/status` | `fresh`, `grey`, `black` | Reservoir |
| Inside tile | `local/airquality/temphumid` | `tempInF`, `humidity` | Borealis |
| Air tile | `local/airquality/status` | `eco2_ppm` (Good < 800, Fair < 1500, else Poor) | Borealis |
| Devices tile | `local/lights/+/status`, `local/relays/+/status` | `state` (Torrent channels and Switchback relays counted together, as Headwaters does) | Torrent, Switchback |
| Location footer, Daylight | `local/gps/latlon`, `local/gps/alt` | `latitude`, `longitude`, `altitudeFeet` | Milepost / Bearing |
| Location footer | `local/level/tilt` | `front_back`, `side_to_side` | Plateau |
| Clock | `local/gps/time` | `year` … `second` (UTC) | Milepost / Bearing |
| Timezone | `os/timezone/current` (retained) | `tz` | Headwaters |
| Campground map | `local/almanac/map` (retained, binary) | drawing list, see `main/campmap.h` | Headwaters (`almanac-map` service) |

Sunrise and sunset are calculated on the device from the GPS position and
the clock.

The Almanac only subscribes; it never publishes. Its MQTT client ID is
`tc-almanac-<mac>`, and its WiFi hostname is `esp32-XXXXXX` (the last three
bytes of the MAC), like other TrailCurrent modules.

## Security notes

- `almanac.conf` holds your WiFi and broker passwords **in plain text**. Take
  the card out after setup, or wipe the file, if others can get at the
  device. The repository's `.gitignore` excludes `almanac.conf`; only the
  `.example` belongs in git.
- Settings in NVS are not encrypted, so anyone with physical access and a USB
  cable can read them back.
- Like the other TrailCurrent displays, the Almanac does **not verify the
  broker's TLS certificate** (Headwaters uses a self-signed one). The link is
  encrypted but not authenticated, so a device impersonating the broker on
  your network could feed the panel false readings. The Almanac only ever
  displays data, so it cannot be used to control anything.
- Passwords are never written to the serial log.

## Troubleshooting

Watch the serial log (`idf.py -p <port> monitor`, then press RESET). Useful
lines:

| Log line | Meaning |
|---|---|
| `no SD card (...); using NVS settings` | No card, or it is not FAT-formatted. |
| `SD card has no almanac.conf` | Card mounted but the file isn't in the root, or has a different name (watch for `almanac.conf.txt` from Windows hiding extensions). |
| `almanac.conf imported: N setting(s) changed, M ignored` | Import worked. `M` counts skipped lines; the warnings above it say why. |
| `wifi "..." (password set), broker ...` | The settings in use after import. |
| `WiFi "..." not reached in 20 s` | Wrong SSID or password, 5 GHz-only network, or out of range. |
| `couldn't get hostname for :headwaters.local: getaddrinfo() returns 202` | Nothing on the network answered the mDNS lookup. Check that Headwaters is up and on the same network (another machine on that network should resolve `headwaters.local`), or set `mqtt_host` to its IP address. |
| `broker error: type ..., tls 0x..., connect code 5` | Code 5 = wrong username or password. A TLS error usually means the wrong port. |
| `collection window closed; missing groups 0x..` | Some modules didn't report within 15 s. Groups: 0x01 energy, 0x02 water, 0x04 climate, 0x08 air, 0x10 GPS, 0x20 level, 0x40 lights. "map" means no campground map message arrived (Headwaters too old, or it has no GPS fix yet). |
| `campground map: <name>` | A new campground map arrived and was stored. |
| `campground map from Headwaters is malformed` | The message failed validation; the stored map is kept. Usually a version mismatch between Headwaters and the Almanac firmware. |
| `clock set from GPS` | The clock is now valid. |
