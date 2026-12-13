#!/bin/bash
set -e
LVGL=/home/shawn/lvgl-v9.6.0-lite
APP=$HOME/lvgl_app
mkdir -p "$APP"
cp -f home_monitor.c Makefile lv_font_cn_16.c lv_font_cn_20.c lv_font_cn_28.c "$APP/"
cd "$APP"

cp -f "$LVGL/lv_conf_template.h" lv_conf.h
sed -i 's|^#if 0 /\* Set this to "1" to enable content \*/|#if 1|' lv_conf.h
sed -i 's/^#define LV_FONT_MONTSERRAT_20 0/#define LV_FONT_MONTSERRAT_20 1/' lv_conf.h
sed -i 's/^#define LV_FONT_MONTSERRAT_28 0/#define LV_FONT_MONTSERRAT_28 1/' lv_conf.h
sed -i 's/^#define LV_FONT_MONTSERRAT_48 0/#define LV_FONT_MONTSERRAT_48 1/' lv_conf.h
# 中文字体由 lv_font_conv 以 LV_FONT_FMT_TXT_LARGE=0 生成，此处必须保持一致
sed -i 's/^#define LV_FONT_FMT_TXT_LARGE 1/#define LV_FONT_FMT_TXT_LARGE 0/' lv_conf.h
# 关键：lv_font_conv 默认生成 RLE 压缩字体(bitmap_format=1)，必须启用解码，否则 get_glyph_bitmap 返回 NULL，中文字形渲染为空
sed -i 's/^#define LV_USE_FONT_COMPRESSED 0/#define LV_USE_FONT_COMPRESSED 1/' lv_conf.h

grep -n '^#if 1' lv_conf.h | head -1
make clean
make -j1
