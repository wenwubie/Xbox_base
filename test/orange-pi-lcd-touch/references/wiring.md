# Wiring Reference — Orange Pi Zero 3W + 3.5" ST7796U Touch + Audio

Board: Orange Pi Zero 3W (A733), 40-pin header using Raspberry Pi physical pin numbering.
Verified on Armbian 26.11.3 / kernel 6.6.98.

## Bus / Pin Allocation

| Purpose | Interface | OPi pins used |
|---|---|---|
| ST7796U display | SPI3 | 19 / 21 / 23 / 24 |
| FT6336U touch | TWI0 (I2C0) | 3 / 5 (+ 11 / 13 control) |
| Display assist | GPIO / PWM | 29 / 31 / 33 |
| Mic + amp | I2S0, shared BCLK/LRCK | 12 / 35 / 38 / 40 |

PE2/PE1 (19/23) can be SPI3 or TWI2 — do not use them for touch. Touch uses TWI0 (3/5).

## 3.5" SPI Touch Module (ST7796U + FT6336U, 14-pin)

| Module pin | Name | OPi Zero 3W pin | GPIO | Notes |
|---:|---|---:|---|---|
| 1 | VCC | 2 or 4 (5V) | — | Module rated 5V, do NOT use 3.3V |
| 2 | GND | any GND | — | common ground mandatory |
| 3 | LCD_CS | 24 | PE0 (SPI3_CS0) | active low |
| 4 | LCD_RST | 31 | PE13 | active low reset |
| 5 | LCD_RS (D/C) | 29 | PE12 | high=data, low=command |
| 6 | SDI (MOSI) | 19 | PE2 (SPI3_MOSI) | |
| 7 | SCK | 23 | PE1 (SPI3_CLK) | |
| 8 | LED (backlight) | 33 | PD3 (PWM0_3) | dimmable; polarity unverified |
| 9 | SDO (MISO) | 21 | PE3 (SPI3_MISO) | only for SD card read; can float |
| 10 | CTP_SCL | 5 | PB2 (TWI0_SCK) | |
| 11 | CTP_RST | 11 | PB0 | active low, pulse before I2C reads |
| 12 | CTP_SDA | 3 | PB3 (TWI0_SDA) | FT6336U addr 0x38 (some 0x48) |
| 13 | CTP_INT | 13 | PB1 | low interrupt on touch |
| 14 | SD_CS | 26 | PE4 (SPI3_CS1) | optional (onboard TF card) |

Module has onboard level shifting: logic is 3.3V tolerant, but VCC must still be 5V.

## ICS43434 Microphone (I2S input)

| Module pin | OPi pin | GPIO | Notes |
|---|---:|---|---|
| VDD | 1 or 17 (3.3V) | — | NEVER connect to 5V |
| GND | any GND | — | |
| SCK / BCLK | 12 | PB5 (I2S0_BCLK) | shared with amp |
| WS / LRCK | 35 | PB6 (I2S0_LRCK) | shared with amp |
| SD / DOUT | 38 | PB8 (I2S0_DIN → SoC) | mic data into board |
| L/R (SEL) | GND | — | GND=left channel, 3.3V=right |

## MAX98357 Amplifier (I2S output)

| Module pin | OPi pin | GPIO | Notes |
|---|---:|---|---|
| VIN | 2 or 4 (5V) | — | ~3.2W into 4Ω; allow ~800mA headroom |
| GND | any GND | — | common ground |
| BCLK | 12 | PB5 | share with mic SCK |
| LRC / WS | 35 | PB6 | share with mic WS |
| DIN | 40 | PB7 (I2S0_DOUT ← SoC) | board data to amp |
| GAIN | float / GND | — | float=9dB, GND=12dB, VIN=6dB |
| SD (shutdown) | 3.3V | — | high=active, low=shutdown |
| SPK+ / SPK− | speaker directly | — | BTL output, neither side to ground, 4–8Ω |

## Power

- 5V/3A Type-C to board; backlight ~95mA + amp peak. Use thick wires.
- Confirm pin2/pin4/pin6 with a multimeter before wiring: some online diagrams mislabel pin4 (it is 5V, not GND).

## Pins actually used by the test programs

`1/17 (3.3V)`, `2/4 (5V)`, `3/5 (TWI0)`, `6/9/14/20/25/30/34/39 (GND)`,
`11`, `12`, `13`, `19`, `21`, `23`, `24`, `29`, `31`, `33`, `35`, `38`, `40`.
