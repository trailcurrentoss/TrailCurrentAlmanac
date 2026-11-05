# Build and run the host preview of the dashboard.
#
#   make -C tools/preview        -> out/dashboard.ppm
#
# Uses the firmware's own drawing code from main/, compiled for the PC.

MAIN := ../../main
OUT  := out

SRCS := preview.c \
        $(MAIN)/gfx.c \
        $(MAIN)/dashboard.c \
        $(MAIN)/campground_map.c \
        $(wildcard $(MAIN)/fonts/font_*.c)

CC     ?= cc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Werror -D_DEFAULT_SOURCE
CFLAGS += -I$(MAIN)

.PHONY: all clean
all: $(OUT)/dashboard.ppm

$(OUT)/preview: $(SRCS) $(wildcard $(MAIN)/*.h) | $(OUT)
	$(CC) $(CFLAGS) -o $@ $(SRCS) -lm

$(OUT)/dashboard.ppm: $(OUT)/preview
	$(OUT)/preview $@

$(OUT):
	mkdir -p $@

clean:
	rm -rf $(OUT)
