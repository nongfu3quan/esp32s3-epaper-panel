# Compare the device frame (serial dump) with the PC preview of the same page:
# prints ink counts and mismatch ratio, writes an overlay where blue = PC ink only,
# red = device ink only, black = both.
import sys, os
from PIL import Image

W, H = 800, 480
here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
dev_path = os.path.join(here, "preview", "device_page.png")
pc_path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
    os.path.dirname(here), "z08host", "preview", "weather_board.png")

dev = Image.open(dev_path).convert("L").point(lambda v: 255 if v < 128 else 0)
pc = Image.open(pc_path).convert("L").point(lambda v: 255 if v < 128 else 0)
if dev.size != (W, H): dev = dev.resize((W, H))
if pc.size != (W, H): pc = pc.resize((W, H))

d = dev.load(); p = pc.load()
out = Image.new("RGB", (W, H), "white")
o = out.load()
both = only_d = only_p = 0
for y in range(H):
    for x in range(W):
        a, b = d[x, y] > 0, p[x, y] > 0
        if a and b: both += 1
        elif a: only_d += 1; o[x, y] = (255, 0, 0)
        elif b: only_p += 1; o[x, y] = (0, 90, 255)
ink_d = both + only_d; ink_p = both + only_p
diff = only_d + only_p
print("device ink=%d  pc ink=%d  both=%d  device-only=%d  pc-only=%d" % (ink_d, ink_p, both, only_d, only_p))
print("mismatch %.1f%% of union (%d)" % (100.0 * diff / max(1, ink_d + only_p), diff))

bands = [(0, 66, "header"), (66, 298, "main"), (298, 480, "7day")]
for y0, y1, name in bands:
    c = sum(1 for y in range(y0, y1) for x in range(W) if (d[x, y] > 0) != (p[x, y] > 0))
    print("%-8s mismatch=%d" % (name, c))

out.save(os.path.join(here, "preview", "diff_page.png"))
print("wrote preview/diff_page.png")
