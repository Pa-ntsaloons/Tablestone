#!/usr/bin/env python3
"""Drive the Tablestone debug console: send input commands and grab screenshots as PNG.

usage: dial.py PORT [cmds...]      e.g.  dial.py COM3 s + + p:shot.png
  plain tokens are sent as-is (s, v, +, -, T, L, <, >, U, D, t180,40)
  p:FILE.png takes a screenshot; w:MS waits.
"""
import struct, sys, time, zlib
import serial

def png(path, w, h, rgb565_be):
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        for x in range(w):
            i = (y * w + x) * 2
            v = (rgb565_be[i] << 8) | rgb565_be[i + 1]     # LV_COLOR_16_SWAP: big-endian on the wire
            r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
            rows += bytes(((r * 527 + 23) >> 6, (g * 259 + 33) >> 6, (b * 527 + 23) >> 6))
    def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(bytes(rows), 6)) + chunk(b"IEND", b""))

def main():
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = sys.argv[1], 115200, 2
    s.dtr = False; s.rts = False          # don't reset the chip on open
    s.open()
    time.sleep(0.3); s.reset_input_buffer()
    for tok in sys.argv[2:]:
        if tok.startswith("p:"):
            s.reset_input_buffer(); s.write(b"p")
            deadline = time.time() + 8
            hdr = s.readline().decode(errors="replace").split()
            while hdr[:1] != ["IMG"]:
                if time.time() > deadline: raise SystemExit("no screenshot reply (is the dial running?)")
                hdr = s.readline().decode(errors="replace").split()
            w, h = int(hdr[1]), int(hdr[2])
            data = bytearray()
            while len(data) < w * h * 2:
                chunk = s.read(w * h * 2 - len(data))
                if not chunk: raise SystemExit("screenshot timed out")
                data += chunk
            png(tok[2:], w, h, data); print("saved", tok[2:])
        elif tok.startswith("w:"):
            time.sleep(int(tok[2:]) / 1000)
        else:
            s.write((tok + ("\n" if tok[0] in "tdh" else "")).encode()); time.sleep(0.15)
    time.sleep(0.2)
    out = s.read(s.in_waiting or 0)
    if out: sys.stdout.write(out.decode(errors="replace"))

if __name__ == "__main__":
    main()
