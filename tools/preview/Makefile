# Build and run the host preview of the dashboard.
#
#   make -C tools/preview [MAP=file] -> out/{unconfigured,live,offline,nonearby}.ppm
#
# MAP: a campground map message from Headwaters (local/almanac/map).
#
# Uses the firmware's own presenter and drawing code from main/, compiled for
# the PC.

MAIN := ../../main
OUT  := out

SRCS := preview.c \
        $(MAIN)/gfx.c \
        $(MAIN)/presenter.c \
        $(MAIN)/dashboard.c \
        $(MAIN)/campmap.c \
        $(wildcard $(MAIN)/fonts/font_*.c)

SCENARIOS := unconfigured live offline

CC     ?= cc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Werror -D_DEFAULT_SOURCE
CFLAGS += -I$(MAIN)

.PHONY: all clean
all: $(OUT)/.rendered

$(OUT)/preview: $(SRCS) $(wildcard $(MAIN)/*.h) | $(OUT)
	$(CC) $(CFLAGS) -o $@ $(SRCS) -lm

MAP ?=

.PHONY: $(OUT)/.rendered
$(OUT)/.rendered: $(OUT)/preview
	$(OUT)/preview $(OUT) "$(MAP)"
	touch $@

$(OUT):
	mkdir -p $@

clean:
	rm -rf $(OUT)
