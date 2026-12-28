SDK_ROOT := ../..
LVGL_SRC := $(SDK_ROOT)/third_party/lvgl/source
LVGL_CONF_ORIG := $(SDK_ROOT)/third_party/lvgl/include/lvgl/src/lv_conf.h

HOST_CC ?= gcc
HOST_AR ?= ar
SIM_DIR := build/sim
SIM_BIN := $(SIM_DIR)/BitPlay_sim
SIM_LVGL_CONF := $(SIM_DIR)/lv_conf.h
SIM_LVGL_LIB := $(SIM_DIR)/liblvgl_sim.a

SDL_CFLAGS := $(shell pkg-config --cflags sdl2)
SDL_LIBS := $(shell pkg-config --libs sdl2)

# Exclude FreeType/extra font wrapper on host when libfreetype-dev isn't installed.
LVGL_ALL_SRCS := $(shell find $(LVGL_SRC)/src -name '*.c' ! -name 'lv_freetype.c')
LVGL_OBJS := $(patsubst $(LVGL_SRC)/src/%.c,$(SIM_DIR)/lvgl_obj/%.o,$(LVGL_ALL_SRCS))

CORE_SRCS := src/core/atomic_io.c src/core/library.c src/core/player_logic.c \
             src/core/playlist.c src/core/queue.c src/core/lyrics.c src/core/eq.c \
             src/core/liked.c src/core/browse.c src/core/settings.c src/core/m3u.c \
             src/core/csv_import.c
PLATFORM_SRCS := src/platform/img_cache.c src/platform/art_baker.c src/platform/audio_sim.c
UI_SRCS := src/ui/fonts/sp_font_dot_15.c src/ui/fonts/sp_font_dot_18.c \
           src/ui/fonts/sp_font_dot_30.c src/ui/fonts/sp_font_dot_80.c \
           src/ui/icons.c src/ui/theme.c src/ui/rim_scroll.c src/ui/screen_home.c \
           src/ui/screen_playlist.c src/ui/screen_browse.c src/ui/screen_settings.c \
           src/ui/screen_nowplaying.c src/ui/screen_vinyl.c src/ui/screen_queue.c \
           src/ui/screen_lyrics.c src/ui/screen_eq.c src/ui/quick_settings.c \
           src/ui/overlays.c src/ui/ui.c
APP_SRCS := sim.c $(CORE_SRCS) $(PLATFORM_SRCS) $(UI_SRCS)
APP_OBJS := $(patsubst %.c,$(SIM_DIR)/app_obj/%.o,$(APP_SRCS))

COMMON_INC := -I. -Isrc -I$(SIM_DIR) -I$(LVGL_SRC) -I$(LVGL_SRC)/src
LV_CONF_FLAG := -DLV_CONF_PATH=$(abspath $(SIM_LVGL_CONF)) -DLV_LVGL_H_INCLUDE_SIMPLE
LVGL_FLAGS := -O2 -w $(LV_CONF_FLAG) -D_GNU_SOURCE
APP_FLAGS := -std=c11 -O2 -g -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L \
             $(LV_CONF_FLAG) $(SDL_CFLAGS)

.PHONY: all clean run

all: $(SIM_BIN)

$(SIM_DIR)/lvgl:
	@mkdir -p $(SIM_DIR)
	@ln -sfn $(abspath $(LVGL_SRC)) $(SIM_DIR)/lvgl

$(SIM_LVGL_CONF): $(LVGL_CONF_ORIG) | $(SIM_DIR)/lvgl
	@mkdir -p $(SIM_DIR)
	sed -e 's/#define LV_USE_FREETYPE 1/#define LV_USE_FREETYPE 0/' \
	    -e 's/#define LV_USE_FS_POSIX 1/#define LV_USE_FS_POSIX 0/' \
	    -e 's/#define LV_USE_FS_STDIO 1/#define LV_USE_FS_STDIO 0/' \
	    $(LVGL_CONF_ORIG) > $@

$(SIM_DIR)/lvgl_obj/%.o: $(LVGL_SRC)/src/%.c $(SIM_LVGL_CONF) | $(SIM_DIR)/lvgl
	@mkdir -p $(dir $@)
	$(HOST_CC) $(LVGL_FLAGS) -I$(SIM_DIR) -I$(LVGL_SRC) -I$(LVGL_SRC)/src -c $< -o $@

$(SIM_LVGL_LIB): $(LVGL_OBJS)
	$(HOST_AR) rcs $@ $^

$(SIM_DIR)/app_obj/%.o: %.c $(SIM_LVGL_CONF) | $(SIM_DIR)/lvgl
	@mkdir -p $(dir $@)
	$(HOST_CC) $(APP_FLAGS) $(COMMON_INC) -c $< -o $@

$(SIM_BIN): $(APP_OBJS) $(SIM_LVGL_LIB)
	$(HOST_CC) $(APP_OBJS) $(SIM_LVGL_LIB) $(SDL_LIBS) -lm -lpthread -o $@

run: $(SIM_BIN)
	$(SIM_BIN)

clean:
	rm -rf $(SIM_DIR)
