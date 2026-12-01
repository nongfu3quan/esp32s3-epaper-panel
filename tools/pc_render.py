"""Render the PC pages to PNG without touching the serial port, so the standalone
build can be compared against exactly what the computer would have sent."""
import os, sys, importlib

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "z08host"))
os.chdir(os.path.join(os.path.dirname(HERE), "z08host"))

MODS = {"weather": "weather_board", "calendar": "calendar_page", "market": "market_page",
        "countdown": "countdown_page", "daily": "daily_page", "global": "global_page"}


def main(names=None):
    outs = os.path.join(HERE, "preview")
    os.makedirs(outs, exist_ok=True)
    for name, mod in MODS.items():
        if names and name not in names:
            continue
        m = importlib.import_module(mod)
        img = m.render()
        p = os.path.join(outs, "pc_%s.png" % name)
        img.save(p)
        print("rendered", p)


if __name__ == "__main__":
    main(sys.argv[1:] or None)
