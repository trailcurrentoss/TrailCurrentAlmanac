file(GLOB FONT_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/fonts/font_*.c")

idf_component_register(
    SRCS
        "main.c"
        "epd.c"
        "gfx.c"
        "dashboard.c"
        "campground_map.c"
        ${FONT_SRCS}
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_driver_spi esp_driver_gpio esp_timer
)
