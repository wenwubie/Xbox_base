# Troubleshooting — Orange Pi Zero 3W LCD/Touch/LVGL

Root causes and fixes discovered during real bring-up. Read this before debugging from scratch.

## 1. Black screen although LVGL flush callback fires

**Symptom:** `lv_display` flush callback logs area/byte counts, but the panel stays black. No UI appears.

**Root cause:** the kernel spidev driver rejects a single `write()` larger than ~4KB with `EMSGSIZE` ("Message too long"). A full-screen RGB565 buffer exceeds that, so the entire pixel transfer fails while the code silently ignores the return value.

**Fix:** chunk writes to 2048 bytes (safe margin):

```c
static void spi_write_bytes(const uint8_t *buf, size_t len) {
    const size_t CHUNK = 2048;
    while(len > 0) {
        size_t n = len > CHUNK ? CHUNK : len;
        ssize_t w = write(spi_fd, buf, n);
        if(w <= 0) { /* log strerror(errno) */ break; }
        buf += w; len -= (size_t)w;
    }
}
```

In the Python test, `spidev.SpiDev.writebytes()` handles chunking internally; the C LVGL driver must do it manually.

## 2. libgpiod v1 vs v2 API mismatch

**Symptom:** `No such file or directory` / `chip.get_line: AttributeError` / `LINE_REQ_DIR_OUT missing`.

**Root cause:** Armbian trixie ships libgpiod v2. The old Python API (`gpiod.Chip("gpiochip0")`, `chip.get_line(offset)`, `line.request(consumer=..., type=LINE_REQ_DIR_OUT)`, `line.set_value(1)`) is not available.

**Fix (Python v2):**

```python
import gpiod
from gpiod.line import Direction, Value
chip = gpiod.Chip("/dev/gpiochip0")
settings = gpiod.LineSettings(direction=Direction.OUTPUT,
                              output_value=Value.INACTIVE)
req = chip.request_lines(consumer="app", config={offset: settings})
req.set_value(offset, Value.ACTIVE)   # or Value.INACTIVE
```

Keep a v1 fallback for portability by feature-detecting `hasattr(gpiod, "Chip")` and the presence of `LINE_REQ_DIR_OUT`.

**C driver:** uses the legacy `linux/gpio.h` ioctl interface (`GPIO_GET_LINEHANDLE_IOCTL` + `GPIOHANDLE_SET_LINE_VALUES_IOCTL`); include `<linux/gpio.h>` and `<sys/ioctl.h>`, and request lines via `/dev/gpiochip0` with the desired offsets. This works even on v2 systems because the kernel character-device ABI is stable.

## 3. FT6336U answers i2cdetect but register reads return bus errors

**Symptom:** `i2cdetect -y 0` shows `0x38`, but `i2cdump` / `read_i2c_block_data` return `-121` / "Remote I/O error", or the program wrongly reports "FT6336U not found".

**Root cause:** the touch controller's reset line (pin11 / PB0) is held low (or floating). It responds to address probing but is not ready for register access.

**Fix:** pulse the reset before probing registers — set pin11 low, sleep ~20ms, high, sleep ~200ms. Then probe by reading register `0x02` (device mode / number of touch points), not merely by address presence. In the Python test, call `touch.reset(gpio)` BEFORE the address-detection loop, and detect using `bus.read_byte_data(addr, 0x02)`.

Also try the alternate address `0x48` if `0x38` gives no valid data (rare).

## 3b. Chinese glyphs missing / shown as empty boxes (LVGL fmt_txt font)

**Symptom:** UI renders but all Chinese text is invisible or shows as tofu/empty boxes, while ASCII (Montserrat) renders fine.

**Root cause:** `lv_font_conv` generates **RLE-compressed** fonts by default (`.bitmap_format = 1` = `LV_FONT_FMT_TXT_COMPRESSED` in the generated `.c`). If `lv_conf.h` has `#define LV_USE_FONT_COMPRESSED 0`, LVGL's glyph bitmap decoder hits this branch in `src/font/fmt_txt/lv_font_fmt_txt.c`:

```c
#else /*!LV_USE_FONT_COMPRESSED*/
    LV_LOG_WARN("Compressed fonts is used but LV_USE_FONT_COMPRESSED is not enabled");
    return NULL;   /* <-- glyph bitmap never produced */
#endif
```

`get_glyph_dsc` still succeeds (so a glyph-lookup diagnostic reports `ok=1`), which is why this is misleading — the failure is in `get_glyph_bitmap`, not the character map.

**Fix:** enable the decoder in `lv_conf.h` (the build script now does this via sed):
```
#define LV_USE_FONT_COMPRESSED 1
```

**Note on `LV_FONT_FMT_TXT_LARGE`:** keep it at `0` to match `lv_font_conv` output for small fonts. With `LARGE=0`, `bitmap_index` is a 20-bit field (max 1048575), so `bitmap_index` values in the thousands (seen with ~40 CJK glyphs at bpp=4) are perfectly valid — do NOT raise `LARGE` just because those numbers look large. Mismatching `LARGE` against the generator corrupts `adv_w`/offset fields.

**Quick checks:**
```
grep bitmap_format lv_font_cn_16.c     # 1 => compressed => need LV_USE_FONT_COMPRESSED 1
grep -nE "LV_FONT_FMT_TXT_LARGE |LV_USE_FONT_COMPRESSED " lv_conf.h
```

## 4. Dependency / device node checklist

| Check | Command | Expected |
|---|---|---|
| SPI device | `ls /dev/spidev3.0 /dev/spidev3.1` | both exist after `sun60i-a733-spi3-cs0-cs1-spidev` |
| I2C device | `ls /dev/i2c-0` | exists after `sun60i-a733-i2c0` |
| Overlay names | `ls /boot/dtb/allwinner/overlay/ \| grep a733` | lists the three overlays |
| Existing overlay | `grep overlays /boot/armbianEnv.txt` | preserve `opizero3w-lcd` if present |
| Python deps | `python3 -c "import spidev,smbus2,gpiod"` | no error |

Note: on this board the overlay prefix is `sun60i-a733-*` (verified). If a naming mismatch occurs, list the overlay directory rather than guessing.

## 5. Button / touch event not registering in LVGL

If the UI displays but the bottom HOME/ENV/CLOCK buttons do not switch pages:

- Confirm the touchpad read callback maps raw FT6336U coordinates to LVGL `lv_indev_data_t` with `point.x/y` and `LV_INDEV_STATE_PRESSED/RELEASED`.
- Add temporary `printf("BTN ...")` in each button event callback and watch the log while touching.
- Check coordinate orientation; run the Python test with `--swap-xy --invert-y` if touches land in the wrong place, and mirror those corrections in the C driver.

## 6. Permissions

`/dev/spidev*`, `/dev/i2c-*`, `/dev/gpiochip*` are `root:root 600`. Run tests with `sudo`. To avoid password prompts, add a sudoers entry or udev rule for the `erin`/`shawn` user (optional, not done by default).
