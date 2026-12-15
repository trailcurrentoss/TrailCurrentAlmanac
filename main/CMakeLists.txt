file(GLOB FONT_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/fonts/font_*.c")

idf_component_register(
    SRCS
        "main.c"
        "config.c"
        "conf_file.c"
        "net.c"
        "presenter.c"
        "timezones.c"
        "epd.c"
        "gfx.c"
        "dashboard.c"
        "campmap.c"
        "map_store.c"
        "sdcard.c"
        ${FONT_SRCS}
    INCLUDE_DIRS "."
    PRIV_REQUIRES
        esp_driver_spi esp_driver_gpio esp_driver_sdmmc esp_driver_usb_serial_jtag esp_timer
        nvs_flash fatfs sdmmc esp_wifi esp_netif esp_event mqtt json
)
