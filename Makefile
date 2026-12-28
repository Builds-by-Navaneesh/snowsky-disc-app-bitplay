ifeq ($(OS),Windows_NT)
$(error Build with WSL2 or Linux; toolchain binaries are Linux x86_64)
endif

SDK_ROOT := ../..
THIRD_PARTY := $(SDK_ROOT)/third_party

TOOLCHAIN := $(SDK_ROOT)/toolchain/bin/mips-linux-gnu-
ifeq ($(wildcard $(TOOLCHAIN)gcc),)
CROSS_COMPILE ?= mips-linux-gnu-
else
CROSS_COMPILE ?= $(TOOLCHAIN)
endif
CC := $(CROSS_COMPILE)gcc
HOST_CC ?= gcc

LVGL ?= $(THIRD_PARTY)/lvgl
FREETYPE ?= $(THIRD_PARTY)/freetype
LV_DRIVERS ?= $(THIRD_PARTY)/lv_drivers
TINYALSA ?= $(THIRD_PARTY)/tinyalsa
DISC_HW ?= $(SDK_ROOT)
FIIO_DECODER ?= $(THIRD_PARTY)/fiio_decoder

CPPFLAGS += -I. -Isrc
CPPFLAGS += -I$(LVGL)/include -I$(LVGL)/include/lvgl/src
CPPFLAGS += -I$(FREETYPE)/include/freetype2
CPPFLAGS += -I$(LV_DRIVERS) -I$(LV_DRIVERS)/display -I$(LV_DRIVERS)/indev
CPPFLAGS += -I$(TINYALSA)/include/tinyalsa
CPPFLAGS += -I$(DISC_HW)/include -I$(FIIO_DECODER)/include
CPPFLAGS += -D_GNU_SOURCE -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE
CPPFLAGS += -DMAKE_SCREEN_RESOLUTION=2 -DMAKE_FBIO_WAITFORVSYNC -DLV_MAKE_BY_MIPS
CPPFLAGS += -DSPOTIPLAY_TARGET_DISC=1
CFLAGS += -std=c11 -O2 -Wall -Wextra -Werror -pthread -MMD -MP
LDLIBS += -pthread -lm -ldl

DYNAMIC_LINKER ?= /lib/ld-linux-mipsn8.so.1
LDFLAGS += -no-pie -Wl,--dynamic-linker=$(DYNAMIC_LINKER)

TARGET := build/BitPlay
PACKAGE_DIR := build/tfcard/apps/BitPlay

CORE_SRCS := src/core/atomic_io.c src/core/library.c src/core/player_logic.c \
             src/core/playlist.c src/core/queue.c src/core/lyrics.c src/core/eq.c \
             src/core/liked.c src/core/browse.c src/core/settings.c src/core/m3u.c \
             src/core/csv_import.c
PLATFORM_SRCS := src/platform/display_disc.c src/platform/input_disc.c \
                 src/platform/img_cache.c src/platform/art_baker.c src/platform/audio_disc.c
UI_SRCS := src/ui/fonts/sp_font_dot_15.c src/ui/fonts/sp_font_dot_18.c \
           src/ui/fonts/sp_font_dot_30.c src/ui/fonts/sp_font_dot_80.c \
           src/ui/icons.c src/ui/theme.c src/ui/rim_scroll.c src/ui/screen_home.c \
           src/ui/screen_playlist.c src/ui/screen_browse.c src/ui/screen_settings.c \
           src/ui/screen_nowplaying.c src/ui/screen_vinyl.c src/ui/screen_queue.c \
           src/ui/screen_lyrics.c src/ui/screen_eq.c src/ui/quick_settings.c \
           src/ui/overlays.c src/ui/ui.c
APP_SRCS := main.c $(CORE_SRCS) $(PLATFORM_SRCS) $(UI_SRCS)

APP_OBJS := $(patsubst %.c,build/%.o,$(APP_SRCS))
DRV_OBJS := build/fbdev.o build/evdev.o
OBJECTS := $(APP_OBJS) $(DRV_OBJS)

DISC_HW_LIB := $(DISC_HW)/lib/libdisc_hw.so.1
TINYALSA_LIB := $(TINYALSA)/lib/libtinyalsa.so
LIBS := $(LVGL)/lib/liblvgl.a $(FREETYPE)/lib/libfreetype.a $(DISC_HW_LIB) $(TINYALSA_LIB)

HOST_TEST_BIN := build/host/test_runner
HOST_TEST_SRCS := $(CORE_SRCS) tests/test_main.c tests/test_library.c tests/test_player_logic.c tests/test_playlist.c tests/test_queue.c tests/test_lyrics.c tests/test_eq.c tests/test_batch2.c tests/test_settings.c tests/test_m3u.c tests/test_csv.c
HOST_CFLAGS := -std=c11 -O2 -g -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L -Isrc

.PHONY: all package test clean

all: $(TARGET)

# Package NEVER includes or overwrites data/playlists.dat or data/state.dat.
package: $(TARGET) app.json
	mkdir -p $(PACKAGE_DIR)
	install -m 0755 $(TARGET) $(PACKAGE_DIR)/BitPlay
	install -m 0755 $(DISC_HW_LIB) $(PACKAGE_DIR)/libdisc_hw.so.1
	install -m 0644 app.json $(PACKAGE_DIR)/app.json
	@if [ -f icon.png ]; then install -m 0644 icon.png $(PACKAGE_DIR)/icon.png; fi
	@if [ -f Doto-LICENSE.txt ]; then install -m 0644 Doto-LICENSE.txt $(PACKAGE_DIR)/Doto-LICENSE.txt; fi
	@if [ -f THIRD_PARTY_LICENSES.txt ]; then install -m 0644 THIRD_PARTY_LICENSES.txt $(PACKAGE_DIR)/THIRD_PARTY_LICENSES.txt; fi
	@echo "Packaged to $(PACKAGE_DIR) (data/playlists.dat and data/state.dat intentionally excluded)"

$(TARGET): $(OBJECTS) $(LIBS) Makefile
	$(CC) $(LDFLAGS) -Wl,-rpath,'$$ORIGIN' $(OBJECTS) $(LIBS) $(LDLIBS) -o $@

build/%.o: %.c | build
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build/fbdev.o: $(LV_DRIVERS)/display/fbdev.c | build
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(filter-out -std=c11 -Wextra -Werror,$(CFLAGS)) -c $< -o $@

build/evdev.o: $(LV_DRIVERS)/indev/evdev.c | build
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(filter-out -std=c11 -Wextra -Werror,$(CFLAGS)) -c $< -o $@

test: $(HOST_TEST_SRCS) Makefile
	@mkdir -p $(dir $(HOST_TEST_BIN))
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_TEST_SRCS) -lm -o $(HOST_TEST_BIN)
	$(HOST_TEST_BIN)

build:
	mkdir -p $@

clean:
	rm -rf build

-include $(APP_OBJS:.o=.d)
