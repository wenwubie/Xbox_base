#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Orange Pi Zero 3W — ST7796U (SPI) 屏 + FT6336U (I2C) 电容触摸 测试程序

接线（物理引脚号，树莓派标准编号）：
  屏: VCC=2/4(5V) GND=6  MOSI=19  SCK=23  CS=24  DC=29  RST=31  LED=33  MISO=21(可选)
  触摸: SDA=3  SCL=5  RST=11  INT=13

使用前准备：
  1) /boot/orangepiEnv.txt 中启用 spi3-cs0-cs1-spidev 与 TWI0，
     确认 /dev/spidev3.0 和 /dev/i2c-0 存在。
  2) 安装依赖（任选其一）：
       sudo apt install -y python3-spidev python3-smbus2 python3-libgpiod
       pip3 install spidev smbus2 wiringpi
  3) 运行：
       python3 lcd_touch_test.py
       python3 lcd_touch_test.py --spi-bus 3 --i2c-bus 0 --width 320 --height 480
       python3 lcd_touch_test.py --color-only          # 只测显示
       python3 lcd_touch_test.py --touch-only          # 只测触摸（需已初始化屏）

如果颜色偏红/偏蓝：改 --madctl（常用 0x48 / 0x28 / 0x68）。
如果触摸坐标方向不对：改 TOUCH_SWAP_XY / TOUCH_INVERT_X / TOUCH_INVERT_Y。
"""

import sys
import time
import argparse

# ---------------------------------------------------------------- 依赖检查
try:
    import spidev
except ImportError:
    sys.exit("缺少 spidev：sudo apt install -y python3-spidev  或  pip3 install spidev")

try:
    import smbus2 as smbus
except ImportError:
    try:
        import smbus
    except ImportError:
        smbus = None

# ---------------------------------------------------------------- GPIO 抽象
GPIO_PINS = {
    "DC":     (29, 140),   # (物理引脚, gpiochip0 line offset)
    "RST":    (31, 141),
    "BLK":    (33, 99),
    "T_RST":  (11, 32),
    "T_INT":  (13, 33),
}


class GPIO:
    """优先 libgpiod（v2 / v1 都支持），失败再回退 wiringOP。"""

    def __init__(self):
        self.backend = None
        self._lines = {}
        self._requested = set()
        self._v2 = False
        try:
            import gpiod
            self.gpiod = gpiod
            self.chip = gpiod.Chip("/dev/gpiochip0")
            if hasattr(gpiod, "LineSettings"):
                from gpiod.line import Direction, Value
                self.Direction = Direction
                self.Value = Value
                self.backend = "gpiod-v2"
                self._v2 = True
            else:
                self.backend = "gpiod-v1"
        except Exception:
            try:
                import wiringpi
                wiringpi.wiringPiSetupPhys()
                self.wp = wiringpi
                self.backend = "wiringpi"
            except Exception as exc:
                sys.exit("GPIO 初始化失败：需要 python3-libgpiod 或 wiringOP (%s)" % exc)

    def _line(self, name):
        if name in self._lines:
            return self._lines[name]
        phys, offset = GPIO_PINS[name]
        line = self.chip.get_line(offset)
        self._lines[name] = line
        return line

    def out(self, name, value):
        phys, offset = GPIO_PINS[name]
        if self.backend == "wiringpi":
            self.wp.pinMode(phys, 1)
            self.wp.digitalWrite(phys, 1 if value else 0)
        elif self._v2:
            val = self.Value.ACTIVE if value else self.Value.INACTIVE
            req = self._lines.get(name)
            if req is None:
                settings = self.gpiod.LineSettings(
                    direction=self.Direction.OUTPUT, output_value=val)
                req = self.chip.request_lines(consumer="lcd_touch_test",
                                              config={offset: settings})
                self._lines[name] = req
            else:
                req.set_value(offset, val)
        else:
            line = self._line(name)
            if name not in self._requested:
                try:
                    line.request(consumer="lcd_touch_test",
                                 type=self.gpiod.LINE_REQ_DIR_OUT)
                except TypeError:
                    line.request("lcd_touch_test", self.gpiod.LINE_REQ_DIR_OUT)
                self._requested.add(name)
            line.set_value(1 if value else 0)

    def inp(self, name):
        phys, offset = GPIO_PINS[name]
        if self.backend == "wiringpi":
            self.wp.pinMode(phys, 0)
            return self.wp.digitalRead(phys)
        if self._v2:
            req = self._lines.get(name)
            if req is None:
                settings = self.gpiod.LineSettings(
                    direction=self.Direction.INPUT)
                req = self.chip.request_lines(consumer="lcd_touch_test",
                                              config={offset: settings})
                self._lines[name] = req
            return 1 if req.get_value(offset) == self.Value.ACTIVE else 0
        line = self._line(name)
        if name not in self._requested:
            try:
                line.request(consumer="lcd_touch_test",
                             type=self.gpiod.LINE_REQ_DIR_IN)
            except TypeError:
                line.request("lcd_touch_test", self.gpiod.LINE_REQ_DIR_IN)
            self._requested.add(name)
        return line.get_value()


# ---------------------------------------------------------------- 5x7 字体
FONT = {
    " ": (0, 0, 0, 0, 0, 0, 0),
    "0": (0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E),
    "1": (0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E),
    "2": (0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F),
    "3": (0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E),
    "4": (0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02),
    "5": (0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E),
    "6": (0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E),
    "7": (0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08),
    "8": (0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E),
    "9": (0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C),
    "A": (0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11),
    "C": (0x0F, 0x10, 0x10, 0x10, 0x10, 0x10, 0x0F),
    "E": (0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F),
    "F": (0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10),
    "H": (0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11),
    "K": (0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11),
    "L": (0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F),
    "O": (0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E),
    "P": (0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10),
    "R": (0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11),
    "S": (0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E),
    "T": (0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04),
    "U": (0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E),
    "X": (0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11),
    "Y": (0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04),
    ":": (0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00),
    "-": (0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00),
    ".": (0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C),
}


def rgb565(r, g, b):
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


RED = rgb565(255, 0, 0)
GREEN = rgb565(0, 255, 0)
BLUE = rgb565(0, 0, 255)
WHITE = rgb565(255, 255, 255)
BLACK = rgb565(0, 0, 0)
CYAN = rgb565(0, 255, 255)
MAGENTA = rgb565(255, 0, 255)
YELLOW = rgb565(255, 255, 0)
BG = BLACK


# ---------------------------------------------------------------- ST7796U
class ST7796U:
    def __init__(self, spi, gpio, width=320, height=480, madctl=0x48):
        self.spi = spi
        self.gpio = gpio
        self.w = width
        self.h = height
        self.madctl = madctl

    def _write(self, data):
        buf = bytes(data)
        try:
            self.spi.writebytes2(buf)
        except AttributeError:
            self.spi.writebytes(list(buf))

    def cmd(self, c, *params):
        self.gpio.out("DC", 0)
        self.spi.writebytes([c & 0xFF])
        if params:
            self.gpio.out("DC", 1)
            self._write(params)

    def reset(self):
        self.gpio.out("RST", 1)
        time.sleep(0.02)
        self.gpio.out("RST", 0)
        time.sleep(0.05)
        self.gpio.out("RST", 1)
        time.sleep(0.12)

    def init(self):
        self.reset()
        self.cmd(0x01)                 # SWRESET
        time.sleep(0.15)
        self.cmd(0x11)                 # SLPOUT
        time.sleep(0.12)
        self.cmd(0x3A, 0x55)           # COLMOD 16bit
        self.cmd(0x36, self.madctl)    # MADCTL
        self.cmd(0x20)                 # INVON (ST7796 通常需要)
        self.cmd(0x29)                 # DISPON
        time.sleep(0.03)
        self.gpio.out("BLK", 1)
        self.fill(BLACK)
        print("ST7796U 初始化完成  %dx%d  MADCTL=0x%02X" %
              (self.w, self.h, self.madctl))

    def set_window(self, x0, y0, x1, y1):
        self.cmd(0x2A, x0 >> 8, x0 & 0xFF, x1 >> 8, x1 & 0xFF)
        self.cmd(0x2B, y0 >> 8, y0 & 0xFF, y1 >> 8, y1 & 0xFF)

    def fill(self, color):
        self.fill_rect(0, 0, self.w, self.h, color)

    def fill_rect(self, x, y, w, h, color):
        x0, y0 = max(0, x), max(0, y)
        x1, y1 = min(self.w - 1, x + w - 1), min(self.h - 1, y + h - 1)
        if x1 < x0 or y1 < y0:
            return
        self.set_window(x0, y0, x1, y1)
        self.gpio.out("DC", 1)
        self.cmd(0x2C)
        self.gpio.out("DC", 1)
        row = bytes([color >> 8, color & 0xFF]) * (x1 - x0 + 1)
        buf = row * (y1 - y0 + 1)
        try:
            self.spi.writebytes2(buf)
        except AttributeError:
            self.spi.writebytes(list(buf))

    def pixel(self, x, y, color):
        self.fill_rect(x, y, 1, 1, color)

    def hline(self, x, y, length, color):
        self.fill_rect(x, y, length, 1, color)

    def vline(self, x, y, length, color):
        self.fill_rect(x, y, 1, length, color)

    def char(self, ch, x, y, color, scale=2):
        pattern = FONT.get(ch.upper(), FONT[" "])
        for row, bits in enumerate(pattern):
            for col in range(5):
                if bits & (1 << (4 - col)):
                    self.fill_rect(x + col * scale, y + row * scale,
                                   scale, scale, color)

    def text(self, s, x, y, color=WHITE, scale=2):
        for ch in s:
            self.char(ch, x, y, color, scale)
            x += 6 * scale

    def color_bars(self):
        colors = [RED, GREEN, BLUE, WHITE, CYAN, MAGENTA, YELLOW, BLACK]
        bw = self.w // len(colors)
        for i, c in enumerate(colors):
            self.fill_rect(i * bw, 0, bw, self.h, c)

    def demo(self):
        for c in (RED, GREEN, BLUE, WHITE, BLACK):
            self.fill(c)
            time.sleep(0.35)
        self.color_bars()
        time.sleep(0.5)
        self.fill(BG)
        self.hline(0, self.h // 2, self.w, WHITE)
        self.vline(self.w // 2, 0, self.h, WHITE)
        self.text("ST7796U OK", 12, 12, WHITE, 3)
        self.text("TOUCH TEST", 12, 48, YELLOW, 2)
        print("显示测试完成：颜色 -> 彩条 -> 十字线")

    def cross(self, x, y, color=YELLOW, size=10):
        self.hline(max(0, x - size), y, min(2 * size + 1, self.w - x + size), color)
        self.vline(x, max(0, y - size), min(2 * size + 1, self.h - y + size), color)


# ---------------------------------------------------------------- FT6336U
class FT6336U:
    ADDR_CANDIDATES = (0x38, 0x48)

    def __init__(self, bus, gpio=None, swap_xy=False, invert_x=False,
                 invert_y=False, width=320, height=480):
        if bus is None:
            sys.exit("缺少 smbus2/smbus：pip3 install smbus2")
        self.bus = bus
        self.swap_xy = swap_xy
        self.invert_x = invert_x
        self.invert_y = invert_y
        self.w = width
        self.h = height
        self.addr = None
        # 先复位再探测：FT6336U 处于复位态时只响应地址扫描，不响应寄存器读取
        if gpio is not None:
            self.reset(gpio)
        for addr in self.ADDR_CANDIDATES:
            try:
                bus.read_byte_data(addr, 0x02)
                self.addr = addr
                break
            except Exception:
                pass
        if self.addr is None:
            sys.exit("未找到 FT6336U，请检查 I2C 总线号与接线；已尝试 0x38 / 0x48")

    def reset(self, gpio):
        gpio.out("T_RST", 0)
        time.sleep(0.02)
        gpio.out("T_RST", 1)
        time.sleep(0.15)
        gpio.inp("T_INT")   # 仅初始化为输入，实际用轮询

    def read(self):
        try:
            data = self.bus.read_i2c_block_data(self.addr, 0x02, 6)
        except Exception:
            return None
        n = data[0] & 0x0F
        if n == 0:
            return None
        x = ((data[1] & 0x0F) << 8) | data[2]
        y = ((data[3] & 0x0F) << 8) | data[4]
        if self.swap_xy:
            x, y = y, x
        if self.invert_x:
            x = self.w - 1 - x
        if self.invert_y:
            y = self.h - 1 - y
        return x, y


# ---------------------------------------------------------------- main
def main():
    ap = argparse.ArgumentParser(description="ST7796U + FT6336U 测试")
    ap.add_argument("--spi-bus", type=int, default=3)
    ap.add_argument("--spi-dev", type=int, default=0)
    ap.add_argument("--speed", type=int, default=40000000)
    ap.add_argument("--i2c-bus", type=int, default=0)
    ap.add_argument("--width", type=int, default=320)
    ap.add_argument("--height", type=int, default=480)
    ap.add_argument("--madctl", type=lambda x: int(x, 0), default=0x48)
    ap.add_argument("--color-only", action="store_true")
    ap.add_argument("--touch-only", action="store_true")
    ap.add_argument("--swap-xy", action="store_true")
    ap.add_argument("--invert-x", action="store_true")
    ap.add_argument("--invert-y", action="store_true")
    args = ap.parse_args()

    gpio = GPIO()

    spi = spidev.SpiDev()
    try:
        spi.open(args.spi_bus, args.spi_dev)
    except Exception as exc:
        sys.exit("SPI 打开失败 /dev/spidev%d.%d：%s" %
                 (args.spi_bus, args.spi_dev, exc))
    spi.max_speed_hz = args.speed
    spi.mode = 0
    spi.bits_per_word = 8
    spi.cshigh = False
    spi.lsbfirst = False

    lcd = ST7796U(spi, gpio, args.width, args.height, args.madctl)
    lcd.init()

    if not args.touch_only:
        lcd.demo()

    if args.color_only:
        print("只测显示模式结束")
        return

    touch = FT6336U(smbus.SMBus(args.i2c_bus) if smbus else None, gpio,
                    args.swap_xy, args.invert_x, args.invert_y,
                    args.width, args.height)
    print("FT6336U 找到，I2C 地址 0x%02X，总线 /dev/i2c-%d" %
          (touch.addr, args.i2c_bus))
    print("进入触摸测试：触摸屏幕会在对应位置画十字，Ctrl+C 退出")

    last = None
    try:
        while True:
            point = touch.read()
            if point:
                x, y = point
                if last:
                    lx, ly = last
                    lcd.fill_rect(max(0, lx - 12), max(0, ly - 12),
                                  25, 25, BG)
                    lcd.hline(0, args.height // 2, args.width, WHITE)
                    lcd.vline(args.width // 2, 0, args.height, WHITE)
                lcd.cross(x, y, YELLOW, 12)
                label = "X:%03d Y:%03d" % (x, y)
                lcd.fill_rect(0, 0, 6 * len(label) * 3 + 6, 26, BG)
                lcd.text(label, 6, 6, WHITE, 3)
                print("\r%s" % label, end="", flush=True)
                last = point
            time.sleep(0.02)
    except KeyboardInterrupt:
        print("\n测试结束")
    finally:
        spi.close()


if __name__ == "__main__":
    main()
