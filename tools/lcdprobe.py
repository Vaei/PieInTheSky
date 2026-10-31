"""Cycle through common 3.5in SPI TFT controller/pinout combos, filling each with a distinct colour."""
import time, spidev, lgpio

h = lgpio.gpiochip_open(0)
spi = spidev.SpiDev(); spi.open(0, 0); spi.max_speed_hz = 16_000_000; spi.mode = 0
W, H = 480, 320

def pin(n, v):
    lgpio.gpio_claim_output(h, n, v)

def setup(dc, rst):
    global DC
    DC = dc
    pin(dc, 0)
    if rst is not None:
        pin(rst, 1); time.sleep(0.05); pin(rst, 0); time.sleep(0.05); pin(rst, 1); time.sleep(0.15)

def send(cmd, data=(), wide=False):
    lgpio.gpio_write(h, DC, 0)
    spi.writebytes2(bytes([0, cmd]) if wide else bytes([cmd]))
    if data:
        lgpio.gpio_write(h, DC, 1)
        spi.writebytes2(bytes(b for d in data for b in (0, d)) if wide else bytes(data))

def fill(pixel, wide=False):
    send(0x2A, (0, 0, (W - 1) >> 8, (W - 1) & 0xFF), wide)
    send(0x2B, (0, 0, (H - 1) >> 8, (H - 1) & 0xFF), wide)
    send(0x2C, (), wide)
    lgpio.gpio_write(h, DC, 1)
    spi.writebytes2(pixel * (W * H))

def rgb565(r, g, b):
    v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
    return bytes([v >> 8, v & 0xFF])

def a_shiftreg_ili9486():
    setup(24, 25); w = True
    send(0xB0, (0,), w); send(0x11, (), w); time.sleep(0.15)
    send(0x3A, (0x55,), w); send(0xC2, (0x44,), w); send(0xC5, (0, 0, 0, 0), w)
    send(0x36, (0x28,), w); send(0x11, (), w); time.sleep(0.15); send(0x29, (), w)
    fill(rgb565(255, 0, 0), w)

def b_native_ili9486():
    setup(24, 25)
    send(0x01); time.sleep(0.15); send(0x11); time.sleep(0.15)
    send(0x3A, (0x66,)); send(0x36, (0x28,)); send(0x29)
    fill(bytes([0, 255, 0]))

def c_st7796():
    setup(24, 25)
    send(0x01); time.sleep(0.15); send(0x11); time.sleep(0.15)
    send(0xF0, (0xC3,)); send(0xF0, (0x96,)); send(0x36, (0x28,)); send(0x3A, (0x55,)); send(0x29)
    fill(rgb565(0, 0, 255))

def d_hx8357d():
    setup(25, None)
    send(0x01); time.sleep(0.15); send(0xB9, (0xFF, 0x83, 0x57)); send(0x3A, (0x55,))
    send(0x36, (0x28,)); send(0x11); time.sleep(0.15); send(0x29)
    fill(rgb565(255, 0, 255))

tests = [("RED  : 16-bit shift-register ILI9486 (Waveshare A/B, goodtft LCD35)", a_shiftreg_ili9486),
         ("GREEN: native SPI ILI9486", b_native_ili9486),
         ("BLUE : ST7796S", c_st7796),
         ("PINK : HX8357D (Adafruit PiTFT 3.5)", d_hx8357d)]
for cycle in range(12):
    for name, fn in tests:
        print(time.strftime("%H:%M:%S"), name, flush=True)
        for n in (24, 25):
            try: lgpio.gpio_free(h, n)
            except Exception: pass
        fn()
        time.sleep(6)
