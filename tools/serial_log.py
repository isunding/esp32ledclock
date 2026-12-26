"""Reset the board over USB-Serial/JTAG and print the TM1637 diagnostic lines.

Usage: python tools/serial_log.py [port] [seconds]
"""
import sys
import time

import serial

port = sys.argv[1] if len(sys.argv) > 1 else "COM6"
seconds = float(sys.argv[2]) if len(sys.argv) > 2 else 8.0
keys = ("TM1637", "DISP", "RTC", "NET", "NTP")

s = serial.Serial(port, 115200, timeout=0.2)
time.sleep(0.3)
s.dtr = False
s.rts = True
time.sleep(0.12)
s.rts = False
t0 = time.time()
buf = b""
out = []
while time.time() - t0 < seconds:
    d = s.read(512)
    if d:
        buf += d
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            out.append(line.decode("utf-8", "replace").rstrip())
s.close()
print("\n".join(l for l in out if any(k in l for k in keys))[:4000])