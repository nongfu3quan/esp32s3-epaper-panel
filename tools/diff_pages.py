"""Diff every device page against the PC render of the same page, write an
overlay per page and print a one-line mismatch summary for each."""
import os, sys
from PIL import Image

W, H = 800, 480
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PRE = os.path.join(HERE, "preview")
PAGES = ["weather", "calendar", "market", "countdown", "daily", "global"]


def load(path, pc):
    im = Image.open(path).convert("L")
    if im.size != (W, H):
        im = im.resize((W, H))
    # the PC preview keeps its antialiasing; the host quantizes at 195, so apply
    # the same cut here. Device dumps are already 1-bit (0 = ink).
    th = 195 if pc else 128
    return im.point(lambda v: 255 if v < th else 0)


def ink(path, pc=False):
    return load(path, pc)


def compare(name):
    dp, pp = os.path.join(PRE, "device_%s.png" % name), os.path.join(PRE, "pc_%s.png" % name)
    if not (os.path.exists(dp) and os.path.exists(pp)):
        print("%-10s missing input" % name)
        return
    d, p = ink(dp, False).load(), ink(pp, True).load()
    out = Image.new("RGB", (W, H), "white")
    o = out.load()
    both = od = op = 0
    for y in range(H):
        for x in range(W):
            a, b = d[x, y] > 0, p[x, y] > 0
            if a and b: both += 1
            elif a: od += 1; o[x, y] = (230, 0, 0)
            elif b: op += 1; o[x, y] = (0, 80, 255)
    union = both + od + op
    out.save(os.path.join(PRE, "diff_%s.png" % name))
    print("%-10s ink %6d/%-6d  mismatch %5.1f%%  (dev-only %d, pc-only %d)"
          % (name, both + od, both + op, 100.0 * (od + op) / max(1, union), od, op))


if __name__ == "__main__":
    for n in (sys.argv[1:] or PAGES):
        compare(n)
