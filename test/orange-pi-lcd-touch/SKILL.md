---
name: orange-pi-lcd-touch
description: Configure an Orange Pi Zero 3W (Allwinner A733, Armbian) to drive a 3.5inch ST7796U SPI capacitive touchscreen, and run display/touch tests or deploy an LVGL 9.6 UI. Use this skill whenever the task involves setting up SPI/I2C overlays on Orange Pi Zero 3W, wiring or testing the ST7796U + FT6336U panel, running lcd_touch_test.py, or building/deploying the home_monitor LVGL app over SSH.
agent_created: true
---

# Orange Pi Zero 3W LCD & Touch Setup

## Overview

This skill captures the complete, field-tested procedure for bringing up a 3.5inch SPI capacitive touchscreen (ST7796U display + FT6336U touch) on an Orange Pi Zero 3W running Armbian, verifying it with a Python test program, and deploying an LVGL 9.6.0-lite C application. It also covers audio wiring (ICS43434 mic + MAX98357 amp) on the same board.

## When to Use This Skill

- A task asks to configure, SSH into, or test an Orange Pi Zero 3W with an SPI touchscreen.
- A task asks to run `lcd_touch_test.py` or build/deploy `home_monitor` (LVGL UI) on the board.
- Symptoms include: black screen despite LVGL flush running, touch chip visible to `i2cdetect` but register reads failing, `libgpiod` v2 API errors, or uncertainty about pin numbers/overlays.

## Hardware Summary

- Board: Orange Pi Zero 3W, A733, 40-pin header (Raspberry Pi physical numbering), Armbian 26.x / kernel 6.6.x.
- Display: ST7796U, SPI3, 320x480, RGB565. Touch: FT6336U on I2C (TWI0), address **0x38**.
- Bus allocation (avoids pin conflicts):
  - Display SPI3: MOSI=pin19 (PE2), MISO=pin21 (PE3), SCK=pin23 (PE1), CS0=pin24 (PE0)
  - Display GPIO: DC=pin29 (PE12), RST=pin31 (PE13), LED/PWM=pin33 (PD3)
  - Touch TWI0: SDA=pin3 (PB3), SCL=pin5 (PB2), RST=pin11 (PB0), INT=pin13 (PB1)
  - Power: 5V=pin2/pin4 (screen VCC and amp VIN), 3.3V=pin1/pin17 (mic VDD), common GND
  - I2S0 (audio): BCLK=pin12 (PB5), LRCK=pin35 (PB6), DIN from mic=pin38 (PB8), DOUT to amp=pin40 (PB7)
- Pin 4 is **5V**, not GND, even though some diagrams mislabel it. Always confirm with a multimeter before powering the panel.

Full pin-by-pin wiring table: read `references/wiring.md`.

## Workflow

Follow these steps in order for a fresh board. Skip steps already satisfied after checking.

### Step 1: SSH into the board non-interactively

The host environment may lack `sshpass`. Use an `SSH_ASKPASS` helper instead. Provided script: `scripts/ssh_run.sh`.

```bash
SSH="C:/Users/Administrator/WorkBuddy/2026-12-06-19-31-08/.ssh_askpass.sh"
# helper writes a temp askpass file that echoes the password, then:
SSH_ASKPASS="$SSH" SSH_ASKPASS_REQUIRE=force DISPLAY=:0 \
  ssh -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null \
  <user>@<ip> '<remote command>'
```

Read credentials from the user-provided `*_ssh.txt` file (e.g. `C:\Users\Administrator\Desktop\ErinWen\shawn_ssh.txt`); do not hardcode them into deliverables. Verify login with `hostname; uname -a; id`.

### Step 2: Inspect current state

```bash
cat /etc/os-release | head -4
cat /boot/armbianEnv.txt                 # look for existing overlays= line
ls -l /dev/spidev* /dev/i2c* /dev/gpiochip*
python3 -c "import spidev,smbus2,gpiod"  # expect failure on fresh board
```

IMPORTANT: if `overlays=opizero3w-lcd` (DSI panel) already exists, **preserve it** and append new overlays on the same line. Never replace the whole line blindly.

### Step 3: Install dependencies

```bash
echo <password> | sudo -S env DEBIAN_FRONTEND=noninteractive apt-get update -qq
echo <password> | sudo -S env DEBIAN_FRONTEND=noninteractive apt-get install -y \
  python3-spidev python3-smbus2 python3-libgpiod i2c-tools
```

### Step 4: Enable overlays and reboot

Append to `/boot/armbianEnv.txt` (keep any existing overlay names):

```
overlays=opizero3w-lcd sun60i-a733-i2c0 sun60i-a733-spi3-cs0-cs1-spidev sun60i-a733-pwm3
```

Back up first: `sudo cp /boot/armbianEnv.txt /boot/armbianEnv.txt.bak-before-lcd-test`. Then `sudo reboot`, wait ~20-40s, reconnect.

Verified overlay names on this board: `sun60i-a733-i2c0`, `sun60i-a733-spi3-cs0-cs1-spidev`, `sun60i-a733-pwm3`. Confirm availability with `ls /boot/dtb/allwinner/overlay/ | grep a733`.

### Step 5: Verify devices and scan touch

```bash
ls -l /dev/spidev3.0 /dev/spidev3.1 /dev/i2c-0
echo <password> | sudo -S i2cdetect -y 0     # expect 0x38 for FT6336U
echo <password> | sudo -S i2cdetect -y 9     # alternate bus, usually empty
```

### Step 6: Run the Python display/touch test

Upload `assets/lcd_touch_test.py` to `~/lcd_touch_test.py`, then:

```bash
echo <password> | sudo -S timeout -s INT 15 python3 -u ~/lcd_touch_test.py
echo <password> | sudo -S python3 ~/lcd_touch_test.py --color-only     # display only
```

Expected: color bars + crosshair on screen, `ST7796U OK`, `Found FT6336U @ 0x38`, live coordinates when touched. Create `run_lcd_test.sh` wrapping `sudo python3 -u lcd_touch_test.py "$@"`.

### Step 7: Build and run the LVGL 9.6 UI

Source lives on the board at `~/lvgl-v9.6.0-lite`. Copy `assets/home_monitor.c`, `assets/Makefile`, `assets/build_lvgl_app.sh` into `~/lvgl_app/`, then build with `make -j1` (j2 can drop the board offline under load). Run with `sudo ./home_monitor`. Provide `run_home_monitor.sh` (`cd ~/lvgl_app; sudo ./home_monitor`). If you change `lv_conf.h`, remove the old binary first — Makefile has no dependency on it.

The UI has four screens (home clock + sensor cards, ENV bar graphs, clock analog arc, AUDIO record/play) switched by bottom buttons. Sensor values are simulated in `update_cb()`; replace them with real sensor reads when hardware is attached. The current `assets/home_monitor.c` is the **Chinese (中文) version**: labels read 家庭环境监测 / 主页 / 环境 / 时钟 / 音频 / 温度 / 湿度 / 空气质量 / 环境详情, with a Chinese weekday date. To add or change Chinese text, regenerate the minimal fonts — see `references/chinese-font.md`. Pure numeric readouts stay on Montserrat.

The AUDIO screen has three buttons: 录音 / 播放 (record 6 s to `/tmp/audio_rec.wav` and play back), and a red 关机 (power-off) button at the bottom. Audio runs as forked `system()` children so the LVGL loop stays responsive; a 200 ms timer reaps them with `waitpid(WNOHANG)` and updates the status label. Record: `arecord -D hw:0,0 -f S32_LE -r 48000 -c 2 -d 6`. Play: `aplay -D plughw:0,0` — **must use plughw**, because the 24-bit recording must be converted to the 16-bit format MAX98357 accepts (plain `hw:` fails). Keep `REC_FILE` on `/tmp` (not a user home): a hard-coded `/home/shawn/...` breaks on any other board/user. For command-line testing, `assets/audio_test.sh` provides `play|rec|all` (all = loopback tone + FFT analysis); run as `sudo ./audio_test.sh all`.

The red 关机 button **requires confirmation**: tapping it opens an LVGL 9 message box (`lv_msgbox_create(NULL)` + `add_title("关机提示")` + `add_text("确定要关机吗？")` + two `add_footer_button` 取消/确定). Only the 确定 button forks `system("sync; /sbin/poweroff")`. LVGL 9 msgbox has NO `lv_msgbox_add_button()` / `lv_msgbox_get_active_btn()` (those are v8); use `add_footer_button()` and per-button `LV_EVENT_CLICKED` callbacks instead. The dialog needs extra glyphs 提示确定要吗取消 — regenerate all three fonts with the expanded `--symbols` set or they render as tofu. Poweroff works because the systemd service runs as root; if launched manually use `sudo ./home_monitor`.

### Step 8: Make the UI auto-start at boot (systemd)

Use `assets/setup_autostart.sh <user> <ip> <password>` (run from Windows/Git Bash). It generates `/etc/systemd/system/home-monitor.service` on the board with `Type=simple`, `User=root`, `WorkingDirectory=/home/<user>/lvgl_app`, `ExecStart=/home/<user>/lvgl_app/home_monitor`, `Restart=always`, `RestartSec=5`, `WantedBy=multi-user.target`, then runs `systemctl daemon-reload && systemctl enable --now home-monitor.service`. Verify with `systemctl is-enabled/is-active home-monitor.service`, `pgrep -a home_monitor`, and by rebooting (`ActiveEnterTimestamp` should be after boot, `NRestarts=0`). Do not rely on `rc.local` (empty by default) or a backgrounded SSH process. The service runs as root so `/dev/gpiochip0`, `/dev/spidev3.0`, `/dev/i2c-0` and `/dev/snd/*` are accessible; `Environment=PATH=...` ensures `arecord`/`aplay` are found by the forked audio children.

## Critical Gotchas (learned on real hardware)

These issues caused silent failures. Consult `references/troubleshooting.md` for full detail before debugging from scratch.

1. **spidev write limit:** a single `write()` larger than ~4KB returns `EMSGSIZE` ("Message too long"); the whole pixel block is silently dropped and the screen stays black even though LVGL flush callbacks fire. Always chunk pixel data to **2048 bytes** per `write()`.
2. **libgpiod v2 API:** board ships v2 (`gpiod.Chip("/dev/gpiochip0")`, `LineSettings`, `Value.ACTIVE/INACTIVE`), not the v1 `chip.get_line()` / `LINE_REQ_DIR_OUT` API. The Python test and C driver must use v2-compatible calls.
3. **FT6336U needs a hardware reset:** it answers `i2cdetect` but returns bus errors on register reads until RST (pin11) is pulsed low→high. Reset the touch controller before probing registers; probe by reading register `0x02`, not just address presence.
4. **Chinese shows as boxes / only English while glyph lookup succeeds:** `lv_font_conv` fonts are RLE-compressed (`.bitmap_format = 1`); `lv_conf.h` MUST have `LV_USE_FONT_COMPRESSED 1` or `get_glyph_bitmap` returns NULL and Chinese is invisible. Keep `LV_FONT_FMT_TXT_LARGE 0`. `build_lvgl_app.sh` sets both. After editing `lv_conf.h`, delete the old binary before `make` (Makefile has no conf dependency) and build with `make -j1` (j2 dropped the board offline). Full debug chain in `chinese-font.md` and troubleshooting §3b.
5. **Portability across boards/users:** `Makefile` hard-codes `LVGL := /home/shawn/lvgl-v9.6.0-lite` — on a different board/user (e.g. `erin`), change it to that home before `make` or compilation fails. `build_lvgl_app.sh` uses relative `cp` paths, so run it from the directory containing the sources. `REC_FILE` in `home_monitor.c` must stay on `/tmp` (see above). Audio bring-up (`make_audio_dtb.sh`) is portable as long as the board has the same base DTB structure/phandle (`0x13e`, verified identical on two boards); it backs up to `*.bak-before-audio`.

Also: if LVGL flush callbacks run but nothing appears, verify GPIO line requests and SPI write return counts before suspecting UI code.

## Resources

### scripts/
- `ssh_run.sh` — non-interactive SSH wrapper using SSH_ASKPASS (no sshpass required).
- `setup_autostart.sh` — deploy the LVGL UI as a root systemd service that starts on boot and restarts on crash.

### references/
- `wiring.md` — full 40-pin mapping and module wiring tables (display, touch, mic, amp).
- `troubleshooting.md` — detailed root-cause notes and fixes for the critical gotchas (incl. §3b compressed-font flag).
- `chinese-font.md` — how to generate minimal Chinese LVGL fonts with `lv_font_conv`, apply them, and the full debug log for tofu/English-only rendering.
- `audio.md` — bring-up of the MAX98357 amp + ICS43434 mic I2S0 sound card via DTB patch (`sndi2s0` + dummy codec), plus objective tone/FFT tests for both directions.

### assets/
- Ready-to-upload copies of `lcd_touch_test.py`, `home_monitor.c` (Chinese UI with AUDIO page), `Makefile`, `build_lvgl_app.sh`, `make_audio_dtb.sh`, `audio_test.sh` (CLI play/record test), and the three generated fonts `lv_font_cn_16.c` / `_20.c` / `_28.c`. Identical to the files in `C:\Users\Administrator\Desktop\ErinWen\Xbox_base\test`.

A self-contained copy of this entire skill is archived at `C:\Users\Administrator\Desktop\ErinWen\Xbox_base\test\orange-pi-lcd-touch\` (SKILL.md + assets/ + references/ + scripts/).
