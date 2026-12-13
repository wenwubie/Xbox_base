CC      := gcc
LVGL    := /home/shawn/lvgl-v9.6.0-lite

CFLAGS  := -O2 -std=gnu11 -DLV_CONF_INCLUDE_SIMPLE \
           -I. -I$(LVGL) -I$(LVGL)/src -I$(LVGL)/include \
           -I$(LVGL)/include/lvgl -I$(LVGL)/include/lvgl_private \
           -Wno-unused-variable -Wno-unused-but-set-variable \
           -Wno-sign-compare -Wno-maybe-uninitialized

LV_SRCS   := $(shell find $(LVGL)/src -name '*.c')
FONT_SRCS := lv_font_cn_16.c lv_font_cn_20.c lv_font_cn_28.c

.PHONY: all clean
all: home_monitor

home_monitor: home_monitor.c $(FONT_SRCS) $(LV_SRCS)
	$(CC) $(CFLAGS) home_monitor.c $(FONT_SRCS) $(LV_SRCS) -o $@ -lm -lpthread

clean:
	rm -f home_monitor
