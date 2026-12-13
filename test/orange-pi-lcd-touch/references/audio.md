# Audio Bring-up — MAX98357 amp + ICS43434 mic on I2S0

Board: Orange Pi Zero 3W (A733), Armbian 26.11.3 / 6.6.98-vendor-sun60iw2.
Goal: register an I2S sound card for a "dumb" I2S DAC (MAX98357) and I2S mic (ICS43434) sharing BCLK/LRCK, then verify both directions.

## Wiring (recap, see wiring.md)
- BCLK = PB5 (pin12), LRCK = PB6 (pin35), DOUT→amp = PB7 (pin40), DIN←mic = PB8 (pin38), MCK = PB4.
- MAX98357 has no I2C/control interface; ICS43434 is a 24-bit I2S mic (SEL=GND → left slot).

## The problem
Out of the box `/proc/asound/cards` shows only `allwinner-hdmi`. Kernel log:
```
platform soc@3000000:i2s0_mach: deferred probe pending
sunxi:sound-mach:[ERR]: simple_parse_of(): simple_dai_link_of failed
```
The base DTB defines `i2s0_plat@2532000` with `status="disabled"`, and `i2s0_mach` bound to `soundcard-mach,name="allwinner-ac101"` whose codec node is an AC101 chip at I2C 0x1a that is NOT populated. So the AC101 codec probe fails and i2s0_mach never binds.

## What the kernel DOES have
- `CONFIG_SND_SOC_SUNXI_I2S=y`, `SND_SOC_SUNXI_MACH=y`, `snd-soc-dummy` built in.
- Machine-driver strings `sndi2s%d` → the "pure I2S" machine mode exists.
- Other mach nodes (`i2s1_mach` name="sndi2s1", etc.) are templates: they have a codec child with NO `sound-dai` property, so ASoC uses the dummy codec — exactly right for dumb DAC/mic.
- HDMI uses i2s3_plat, so i2s0 is free.
- Kernel headers exist but are trimmed (no sound sources) → cannot build new kernel modules. So the fix must be pure DTB.

## The fix (script: assets/make_audio_dtb.sh)
Decompile the running DTB, patch the i2s0 nodes, recompile, install to BOTH dtb dirs, reboot:
1. `i2s0_plat@2532000`: `status="disabled"` → `"okay"`.
2. `i2s0_mach`:
   - name `allwinner-ac101` → `sndi2s0`
   - `slot-num 0x04` → `0x02` (2 slots / stereo)
   - `slot-width 0x10` → `0x20` (32-bit slot — ICS43434 is 24-bit; 16-bit slot corrupts data)
   - DELETE codec `sound-dai = <0x13e>` (the missing AC101 phandle) → dummy codec.
   - DELETE all AC101 DAPM props: `soundcard-mach,jack-support`, `soundcard-mach,pin-switches`, `soundcard-mach,routing`. Leaving them causes `snd_soc_bind_card()` to fail adding routes like `MIC1P_PIN` and the whole card rolls back (dmesg shows the release_card_device stack).
3. Backup originals to `*.dtb.bak-before-audio` before installing (two copies: `/boot/dtb-<kver>/allwinner/` and `/boot/dtb/allwinner/`). Reboot.

Result:
```
card 0: sndi2s0 [sndi2s0], device 0: sunxi-snd-plat-i2s-snd-soc-dummy-dai
```
Both playback (MAX98357) and capture (ICS43434) on hw:0,0.

To revert: copy the `.bak-before-audio` DTBs back over the two DTB paths and reboot.

## Testing (objective, no listening needed)
Generate tones with Python `wave`. Capture format is `S32_LE` (24-bit mic data sits in the high 24 bits of each 32-bit sample; `S24_3LE` returns EIO — hardware doesn't support packed 24-bit).

- **Amp test:** generate a 2 kHz stereo WAV, `sudo aplay -D hw:0,0 tone.wav`. Have a PC microphone record nearby; FFT must show a huge peak at 2 kHz. Verified: PC USB mic saw 2 kHz at ~600x the noise floor (mag 0.24 vs <0.002), FFT top bin 1998 Hz. Amp OK.
- **Mic test:** play a 2 kHz tone from the PC speaker while the board records `sudo arecord -D hw:0,0 -f S32_LE -r 48000 -c 2 -d N mic.wav`; FFT the high-24-bit samples. Verified: 2 kHz peak ~200x noise. Mic OK.
- A board playback + board record loopback also shows a strong 2 kHz peak, but part of that is electrical shared-bus coupling, so the cross-device (PC↔board) tests above are the authoritative ones.

## Gotchas
- Editing `lv_conf`/DTB then not rebuilding/not rebooting gives stale results — always confirm the card list after reboot.
- `amixer -c 0` only has debug controls (clk en post delay, loopback debug, rx sync/tx hub/tx trigger bypass). No volume control; MAX98357 GAIN pin sets gain in hardware.
- `dmesg` needs sudo. Look for `deferred probe pending` and `simple_parse_of failed` to diagnose a mach that didn't bind.
