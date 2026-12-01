"""Grab the ESP32's current frame over USB serial and rebuild it as a PNG, so the
standalone render can be diffed against the PC preview stills."""
import sys, time
import serial
from PIL import Image

PORT = "COM5"
W, H = 800, 480


def grab(port=PORT):
    sp = serial.Serial(port, 115200, timeout=5)
    sp.setDTR(False); sp.setRTS(False)
    time.sleep(6)          # opening the port resets the board: let it boot first
    sp.reset_input_buffer()
    # wait until a page has actually been pushed, otherwise we dump the white splash
    t1 = time.time()
    while time.time() - t1 < 60:
        line = sp.readline().decode("ascii", "ignore").strip()
        if line.startswith("page="):
            break
    sp.write(b"D\n")
    lines, started = [], False
    t0 = time.time()
    while time.time() - t0 < 60:
        line = sp.readline().decode("ascii", "ignore").strip()
        if line.startswith("PAGE"):
            print(line)
        elif line == "BEGIN":
            started = True
        elif line == "END":
            break
        elif started and len(line) >= 100:
            lines.append(line)
    sp.close()
    if len(lines) < H:
        raise SystemExit("只收到 %d 行" % len(lines))
    img = Image.new("1", (W, H), 0)
    px = img.load()
    for y in range(H):
        row = bytes.fromhex(lines[y])
        for xb in range(W // 8):
            b = row[xb]
            for bit in range(8):
                if b & (0x80 >> bit):
                    px[xb * 8 + bit, y] = 255
    return img


if __name__ == "__main__":
    im = grab(sys.argv[1] if len(sys.argv) > 1 else PORT)
    out = r"C:\Users\Administrator\Desktop\工具\E-Paper_ESP8266_Driver_Board_Code\GDEY075Z08_Standalone\preview\device_page.png"
    im.save(out)
    print("saved", out)




