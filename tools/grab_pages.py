"""Walk the standalone firmware through every page and dump each frame, so each
page can be diffed against the PC's own still.  One serial session, no resets."""
import sys, time, os
import serial
from PIL import Image

PORT = "COM5"
W, H = 800, 480
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PAGES = {2: "calendar", 3: "market", 4: "countdown", 5: "daily", 6: "global"}


def read_until(sp, pred, timeout):
    t0 = time.time()
    while time.time() - t0 < timeout:
        line = sp.readline().decode("ascii", "ignore").strip()
        if not line:
            continue
        if pred(line):
            return line
    return None


def dump(sp):
    sp.write(b"D\n")
    lines, started = [], False
    t0 = time.time()
    while time.time() - t0 < 60:
        line = sp.readline().decode("ascii", "ignore").strip()
        if line.startswith("PAGE"):
            print(" ", line)
        elif line == "BEGIN":
            started = True
        elif line == "END":
            break
        elif started and len(line) >= 100:
            lines.append(line)
    if len(lines) < H:
        print("  short dump", len(lines))
        return None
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


def main():
    sp = serial.Serial(PORT, 115200, timeout=5)
    sp.setDTR(False); sp.setRTS(False)
    time.sleep(6)
    sp.reset_input_buffer()
    print("waiting for first page")
    if read_until(sp, lambda l: l.startswith("page="), 150) is None:
        raise SystemExit("device never reported a page")
    # p<n> now lands exactly on page n
    for n in (2, 3, 4, 5, 6):
        print("jump p%d" % n)
        sp.write(("p%d\n" % n).encode())
        line = read_until(sp, lambda l: l.startswith("page="), 120)
        if line is None:
            print("  no page log")
            continue
        name = line.split("page=")[1].split()[0]
        print("  now on", name)
        time.sleep(1.5)
        img = dump(sp)
        if img is not None:
            out = os.path.join(HERE, "preview", "device_%s.png" % name)
            img.save(out)
            print("  saved", out)
    sp.close()


if __name__ == "__main__":
    main()
