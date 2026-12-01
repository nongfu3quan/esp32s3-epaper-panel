"""Print the firmware's serial log for N seconds (no reset: keeps DTR/RTS low)."""
import sys, time
import serial

PORT = "COM5"
secs = int(sys.argv[1]) if len(sys.argv) > 1 else 40

sp = serial.Serial(PORT, 115200, timeout=1)
sp.setDTR(False); sp.setRTS(False)
t0 = time.time()
while time.time() - t0 < secs:
    line = sp.readline().decode("utf-8", "ignore").strip()
    if line:
        print("%5.1f %s" % (time.time() - t0, line))
sp.close()
