# TrailCurrent Almanac

An e-paper status dashboard for the [TrailCurrent](https://trailcurrent.com)
platform, running on the
[Makerfabs MaTouch ESP32-S3 7.5" Quad-Color E-Ink](https://www.makerfabs.com/matouch-esp32-s3-7-5-quad-color-eink-epaper.html)
board. It shows the campsite map, battery, water tanks, daylight and
solar, cabin climate and active alerts at a glance, and stays readable with
no power draw between refreshes.

**Status:** the dashboard layout renders from static demo data. Connecting
to TrailCurrent over WiFi, with settings loaded from the SD card into NVS,
comes next.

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
usually shows up as `/dev/ttyACM0`.

Configuration changes go in `sdkconfig.defaults`, not `sdkconfig`. That file
only seeds a new `sdkconfig`, so after editing it run
`rm sdkconfig && idf.py build`.

## How the display code is organised

| File | Role |
|---|---|
| [main/epd.c](main/epd.c) | JD79665 panel driver: SPI, init sequence, full refresh, deep sleep |
| [main/gfx.c](main/gfx.c) | 2-bit-per-pixel drawing: rectangles, rounded rectangles, lines, dashes, circles, ellipses, polygons, UTF-8 text |
| [main/dashboard.c](main/dashboard.c) | Dashboard layout, drawn from a `dashboard_model_t` |
| [main/campground_map.c](main/campground_map.c) | The illustrated campsite map in the left panel |
| [main/fonts/](main/fonts/) | 1-bit Noto Sans bitmap fonts (generated) |

The framebuffer uses the panel's native colour codes (`0` black, `1` white,
`2` yellow, `3` red, four pixels per byte), so it goes to the controller
without conversion.

`dashboard_render()` depends only on the data in `dashboard_model_t`. Live data
only has to fill in that struct; nothing in the layout code changes.

### Previewing on a PC

`gfx.c`, `dashboard.c` and `campground_map.c` don't depend on ESP-IDF, so you
can render the dashboard on a PC without flashing (about 20 s per round trip on
the panel):

```bash
make -C tools/preview
# -> tools/preview/out/dashboard.ppm
```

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
