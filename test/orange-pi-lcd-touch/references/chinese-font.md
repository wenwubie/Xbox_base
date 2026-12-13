# Adding Chinese Text to the LVGL UI

LVGL's built-in Montserrat fonts contain no Chinese glyphs. To render Chinese, generate a minimal font containing only the characters the UI uses.

## Procedure (done on Windows, host side)

Prerequisite: Node.js/npm available; a Chinese TTF such as `C:\Windows\Fonts\simhei.ttf` (SimHei).

1. Collect every Chinese character used in the UI into one string, e.g.:
   `家庭环境监测详情时钟主页温湿度空气质量模拟数据颗粒物二氧化碳年月日星期一二三四五六日°`
2. Generate one font per needed size with `lv_font_conv` (v1.5.3 works with LVGL 9, emits `lv_font_fmt_txt_dsc_t` + `lv_font_t`):

```bash
npx --yes lv_font_conv \
  --font "C:/Windows/Fonts/simhei.ttf" \
  --size 16 --bpp 4 --format lvgl \
  --lv-font-name lv_font_cn_16 \
  -r 0x20-0x7E \
  --symbols "家庭环境监测详情时钟主页温湿度空气质量模拟数据颗粒物二氧化碳年月日星期一二三四五六日°" \
  -o lv_font_cn_16.c
```

Repeat for sizes 16, 20, 28 (small labels, date/nav, titles). Sizes generated are ~58K/72K/105K bytes — small enough to compile into the binary.

## Wiring the fonts into the C app

1. Declare: `LV_FONT_DECLARE(lv_font_cn_16);` etc. in `home_monitor.c`.
2. Apply to Chinese labels via `lv_obj_set_style_text_font(obj, &lv_font_cn_XX, 0)`.
   - Titles → cn_28; card names / nav buttons / env row labels / note → cn_16; date lines → cn_20.
   - Keep Montserrat for pure numeric readouts (time `48`, values `28`) — digits look better and avoid bloating the Chinese font.
3. Add the font `.c` files to `Makefile` (`FONT_SRCS`) and to the compile command.
4. `build_lvgl_app.sh` must copy `lv_font_cn_*.c` into `~/lvgl_app/` alongside the source.
5. **CRITICAL — enable compressed-font decoding in `lv_conf.h`:** `lv_font_conv` emits RLE-compressed fonts by default (`.bitmap_format = 1` in the generated `.c`). If `lv_conf.h` keeps `#define LV_USE_FONT_COMPRESSED 0`, LVGL's `get_glyph_bitmap` returns NULL for every glyph (see `src/font/fmt_txt/lv_font_fmt_txt.c`; it logs "Compressed fonts is used but LV_USE_FONT_COMPRESSED is not enabled" and returns NULL). Result: ASCII may render but Chinese is blank/tofu, and glyph-lookup diagnostics still report `ok=1` because the character map is fine — only the bitmap decode fails. Fix: `sed -i 's/^#define LV_USE_FONT_COMPRESSED 0/#define LV_USE_FONT_COMPRESSED 1/' lv_conf.h`. `build_lvgl_app.sh` now applies this automatically.
   - Keep `LV_FONT_FMT_TXT_LARGE 0`. Its `bitmap_index` is a 20-bit field (max 1048575), so values in the thousands (observed max 13437 for ~40 CJK glyphs at bpp=4) are valid — do NOT raise `LARGE` just because the numbers look large; mismatching the generator corrupts glyph fields.

## Date with Chinese weekday

`strftime("%a")` yields English weekdays. Map manually:

```c
static const char *week_cn[7] = {
    "星期日","星期一","星期二","星期三","星期四","星期五","星期六"
};
int wday = tm->tm_wday;
if(wday < 0 || wday > 6) wday = 0;
snprintf(buf, sizeof buf, "%04d-%02d-%02d  %s",
         tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday, week_cn[wday]);
```

Apply a Chinese font to that label, otherwise the Chinese weekday renders as boxes.

## Verifying glyph coverage

If a character is missing from the generated font it renders as an empty box. Ensure every character passed to `lv_label_set_text` / `lv_label_set_text_fmt` is in the `--symbols` string (ASCII 0x20-0x7E covered by `-r`).

## Debug log: UI showed only English / Chinese missing (root cause = font compression flag)

Symptom: after wiring Chinese fonts, labels still rendered as tofu boxes or fell back to English-looking output. Full investigation chain that found the real cause:

1. **Check the running binary actually contains Chinese strings.** `strings` skips high-bit UTF-8 bytes and misleads; use byte-level counting instead:
   ```python
   d = open("/home/shawn/lvgl_app/home_monitor","rb").read()
   for s in ["家庭","环境","时钟","温度"]: print(s, d.count(s.encode()))
   ```
   Counts > 0 proved the binary and source were current (compile time also newer than source). So the fault was in rendering, not in stale code.
2. **Check `lv_conf.h` font flags** — the decisive clue:
   ```
   LV_FONT_FMT_TXT_LARGE 0
   LV_USE_FONT_COMPRESSED 0     <-- wrong for compressed fonts
   ```
3. **Check the generated font descriptor** — `grep bitmap_format lv_font_cn_16.c` → `.bitmap_format = 1` (RLE compressed).
4. **Read LVGL source** `src/font/fmt_txt/lv_font_fmt_txt.c` around `LV_USE_FONT_COMPRESSED`: compressed glyphs hit a branch that logs a warning and `return NULL` when the flag is 0. `get_glyph_dsc` still succeeds (hence earlier `diag_font` showed `ok=1 box=16x15`), which is why glyph-lookup diagnostics were a red herring — the failure is in `get_glyph_bitmap`.
5. **Fix:** set `LV_USE_FONT_COMPRESSED 1`, rebuild, re-run. Chinese rendered correctly (confirmed visually by the user via webcam aimed at the LCD).

Rebuild gotchas encountered:
- `Makefile` does not depend on `lv_conf.h`; after editing conf, remove the old binary (`rm`/python) before `make`, else it won't recompile.
- On this board `make -j2` under load caused the SSH/board to drop offline mid-build; use `make -j1`.

Visual verification note: when the user points a USB webcam at the LCD, the camera feed is shown in an on-screen ECap window on the Windows desktop — grab it by screenshotting the desktop (`mss`) and cropping/rotating the preview with Pillow. Direct OpenCV `VideoCapture` could not open this UVC webcam on this host. A dark-theme UI looks washed-out/light through the camera, so judge glyph presence/shape, not theme color, from the photo.
