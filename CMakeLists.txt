# TrailCurrent Almanac — Makerfabs MaTouch ESP32-S3 7.5" Quad-Color E-Ink
#
# 800x480 black/white/yellow/red e-paper (JD79665 controller) driven over SPI.
# The dashboard is drawn into a 2-bit-per-pixel framebuffer by plain C code in
# main/ (gfx.c, dashboard.c, campground_map.c) that has no ESP-IDF dependency,
# so the same code also builds on a PC for previews — see tools/preview/.

cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(almanac)
