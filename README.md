# TrailCurrent Almanac

An e-paper status dashboard for the [TrailCurrent](https://trailcurrent.com)
platform, running on the
[Makerfabs MaTouch ESP32-S3 7.5" Quad-Color E-Ink](https://www.makerfabs.com/matouch-esp32-s3-7-5-quad-color-eink-epaper.html)
board. It shows a map of the campground you're at, battery, water tanks,
daylight, cabin climate and position at a glance, and stays readable with
no power draw between refreshes.

Every few minutes (5 by default) it wakes from deep sleep, joins WiFi, reads
the latest values from TrailCurrent over MQTT, redraws the panel and goes
back to sleep. Any section that wasn't updated is marked on screen, so the
panel never passes off old or missing data as current.

The campground map is built from OpenStreetMap data in Headwaters' offline
map bundle: when the vehicle is at a campground, Headwaters sends a drawing
of it and the Almanac draws it with its own fonts. See
[DOCS/CONFIGURATION.md](DOCS/CONFIGURATION.md#campground-map).

## Setup

Settings come from a text file on a microSD card:

1. Copy [almanac.conf.example](almanac.conf.example) to the root of a FAT32
   card as `almanac.conf`.
2. Fill in your WiFi network and the Headwaters MQTT broker details.
3. Insert the card and press RESET.

The settings are copied into flash, so the card can come out afterwards.
[DOCS/CONFIGURATION.md](DOCS/CONFIGURATION.md) covers every setting, the
on-screen status messages, the refresh cycle and troubleshooting.

## Hardware

- **Board:** [MaTouch ESP32-S3 7.5" Eink AI Mic Array](https://wiki.makerfabs.com/MaTouch%20ESP32_S3%207.5%20Eink%20AI%20Mic%20Array.html)
- **MCU:** ESP32-S3R8, 8 MB octal PSRAM, 16 MB flash, WiFi + BLE 5
- **Display:** 7.5" 800×480 e-paper, black / white / yellow / red
  (KEGM075004E05 panel, JD79665 controller, SPI). A full refresh takes about 20 s.
- **Also on board:** microSD (SDMMC 1-bit), ES7210 four-mic array, QMI8658A IMU,
  OV3660 camera, Li-ion charger, native USB-C

The pin map is in [main/board.h](main/board.h).

## Building

Requires ESP-IDF v5.4 or newer (developed on v5.5.2).

```bash
idf.py set-target esp32s3
idf.py build
idf.py -p <port> flash monitor
```

The board's USB-C port is the ESP32-S3's native USB-Serial/JTAG. On Linux it
usually shows up as `/dev/ttyACM0`. Between refreshes the board is in deep
sleep and the port disappears: to flash, hold BOOT, tap RESET, release BOOT,
then run `idf.py flash`.

Configuration changes go in `sdkconfig.defaults`, not `sdkconfig`. That file
only seeds a new `sdkconfig`, so after editing it run
`rm sdkconfig && idf.py build`.

## How the display code is organised

| File | Role |
|---|---|
| [main/main.c](main/main.c) | One refresh per boot: SD import, fetch, render, deep sleep |
| [main/config.c](main/config.c) | Settings in NVS; import of `almanac.conf` from the SD card |
| [main/conf_file.c](main/conf_file.c) | `key = value` parser for `almanac.conf` |
| [main/net.c](main/net.c) | WiFi + MQTT: collects readings from TrailCurrent |
| [main/readings.h](main/readings.h) | Raw readings, kept in RTC memory across deep sleep |
| [main/presenter.c](main/presenter.c) | Readings → display model: freshness, status line, sunrise/sunset |
| [main/timezones.c](main/timezones.c) | IANA timezone name → POSIX TZ table |
| [main/epd.c](main/epd.c) | JD79665 panel driver: SPI, init sequence, full refresh, deep sleep |
| [main/gfx.c](main/gfx.c) | 2-bit-per-pixel drawing: rectangles, rounded rectangles, lines, dashes, circles, ellipses, polygons, UTF-8 text |
| [main/dashboard.c](main/dashboard.c) | Dashboard layout, drawn from a `dashboard_model_t` |
| [main/campmap.c](main/campmap.c) | Campground map: parses and draws the drawing list from Headwaters, or a placeholder |
| [main/map_store.c](main/map_store.c) | Keeps the last campground map in its own flash partition |
| [main/fonts/](main/fonts/) | 1-bit Noto Sans bitmap fonts (generated) |

The framebuffer uses the panel's native colour codes (`0` black, `1` white,
`2` yellow, `3` red, four pixels per byte), so it goes to the controller
without conversion.

`dashboard_render()` depends only on the data in `dashboard_model_t`, which
`presenter_build()` fills in from the raw readings. Each section carries a
status (current, not updated, no data) that the renderer turns into the
on-screen tags.

### Previewing on a PC

`gfx.c`, `presenter.c`, `dashboard.c` and `campmap.c` don't depend on ESP-IDF,
so you can render the dashboard on a PC without flashing (about 20 s per
round trip on the panel). The preview renders four scenarios from sample
readings in [tools/preview/preview.c](tools/preview/preview.c):

```bash
make -C tools/preview [MAP=<campground map message>]
# -> tools/preview/out/unconfigured.ppm   power-on, no settings
# -> tools/preview/out/live.ppm           refresh succeeded
# -> tools/preview/out/offline.ppm        WiFi lost; last values marked
# -> tools/preview/out/nonearby.ppm       not at a campground
```

`MAP` is a message as Headwaters publishes it on `local/almanac/map`. To save
the current one from a running Headwaters:

```bash
mosquitto_sub -h <headwaters> -p 8883 --insecure --cafile <ca.crt> \
  -u <user> -P <password> -t local/almanac/map -C 1 > map.bin
```

Without `MAP`, the live and offline scenarios show the "no campground nearby"
panel.

### Fonts

The fonts are pre-rendered from Noto Sans with FreeType's monochrome hinting.
E-paper has no grey levels, so anti-aliased glyphs would just be thresholded.
To add a size or a character, edit the `FONTS` list in
[tools/gen_fonts.py](tools/gen_fonts.py) and rerun it. It needs Pillow and the
Noto fonts (`fonts-noto-core` on Debian/Ubuntu).

```bash
python3 tools/gen_fonts.py            # finds fonts via fontconfig
python3 tools/gen_fonts.py --font-dir <dir-with-NotoSans-ttfs>
```

## License

MIT, see [LICENSE](LICENSE). The bundled bitmap fonts are derived from Noto
Sans and Noto Sans Mono under the SIL Open Font License 1.1, see
[main/fonts/OFL.txt](main/fonts/OFL.txt).
