"""Push full frames to the Waveshare-style ILI9486 at increasing SPI clocks and report fps."""
import time, sys, spidev, lgpio

DC, RST, W, H = 24, 25, 480, 320
h = lgpio.gpiochip_open(0)
lgpio.gpio_claim_output(h, DC, 0); lgpio.gpio_claim_output(h, RST, 1)
spi = spidev.SpiDev(); spi.open(0, 0); spi.mode = 0; spi.max_speed_hz = 16_000_000

def send(cmd, data=()):
    lgpio.gpio_write(h, DC, 0); spi.writebytes2(bytes([0, cmd]))
    if data:
        lgpio.gpio_write(h, DC, 1); spi.writebytes2(bytes(b for d in data for b in (0, d)))

lgpio.gpio_write(h, RST, 0); time.sleep(0.05); lgpio.gpio_write(h, RST, 1); time.sleep(0.15)
send(0xB0, (0,)); send(0x11); time.sleep(0.15)
send(0x3A, (0x55,)); send(0xC2, (0x44,)); send(0xC5, (0, 0, 0, 0)); send(0x36, (0x28,)); send(0x29)

def rgb565(r, g, b):
    v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); return bytes([v >> 8, v & 0xFF])

def frame(offset):
    rows = []
    for y in range(H):
        row = bytearray()
        for x in range(0, W, 8):
            c = rgb565(255, 255, 255) if (x // 8 + offset) % 12 == 0 else rgb565(x // 2, y * 255 // H, 255 - x // 2)
            row += c * 8
        rows.append(bytes(row))
    return b"".join(rows)

frames = [frame(i) for i in range(12)]
for mhz in [int(a) for a in sys.argv[1:]]:
    spi.max_speed_hz = mhz * 1_000_000
    print(f"{mhz} MHz ...", flush=True)
    n, t0 = 0, time.time()
    while time.time() - t0 < 8:
        send(0x2A, (0, 0, (W - 1) >> 8, (W - 1) & 0xFF)); send(0x2B, (0, 0, (H - 1) >> 8, (H - 1) & 0xFF)); send(0x2C)
        lgpio.gpio_write(h, DC, 1); spi.writebytes2(frames[n % 12]); n += 1
    print(f"{mhz} MHz: {n / (time.time() - t0):.1f} fps", flush=True)
