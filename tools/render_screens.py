"""Render the knob's round screen to PNG, for the docs.

The layout copies firmware/knob/ui.h: 240x240 GC9A01, a 232 px arc ring 8 px wide (orange #FF8A00
on #222222), an orange 20 px title at y-62, a white 48 px value at y-4, a grey 20 px subtitle at
y+44 and a dim 14 px hint at y+80, all Montserrat Medium (LVGL's built-in font), centred, one line
each. Long text ends in "..." (title, value) or scrolls sideways (subtitle, hint); a scrolling
label is drawn at the start of its scroll.

The radio screens come from the real Knob Radio code (apps/radio/radio.py) driving a stand-in
knob, with live data from Radio Browser and a song a top station is playing right now. The
knob-only screens use the texts from firmware/knob/knob.ino.

Usage: python tools/render_screens.py --font Montserrat-Medium.ttf [--country AR] [--out docs/screens]
Needs Pillow, and the radio app's requirements (it imports the app).
"""
from __future__ import annotations

import argparse
import math
import re
import sys
import urllib.request
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
SIZE, SCALE, OUT_SIZE = 240, 4, 480
ORANGE, RING_BG = (0xFF, 0x8A, 0x00), (0x22, 0x22, 0x22)
LABELS = [  # field, font px, colour, y offset from centre, width, long text (ui.h make_label)
    ("title", 20, ORANGE, -62, 160, "dot"),
    ("value", 48, (255, 255, 255), -4, 180, "dot"),
    ("sub", 20, (0xCC, 0xCC, 0xCC), 44, 180, "scroll"),
    ("hint", 14, (0x77, 0x77, 0x77), 80, 132, "scroll"),
]


def fit_dots(draw: ImageDraw.ImageDraw, text: str, font, width: float) -> str:
    """LV_LABEL_LONG_DOT on a one-line label: cut and end in '...'."""
    if draw.textlength(text, font=font) <= width:
        return text
    while text and draw.textlength(text + "...", font=font) > width:
        text = text[:-1]
    return text + "..."


def render(screen: dict, font_path: str, path: Path) -> None:
    s = SCALE
    img = Image.new("RGBA", (SIZE * s, SIZE * s), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.ellipse([0, 0, SIZE * s - 1, SIZE * s - 1], fill=(0, 0, 0, 255))
    # Ring (LVGL angles: 0 = 3 o'clock, clockwise).
    box = [(120 - 116) * s, (120 - 116) * s, (120 + 116) * s, (120 + 116) * s]
    w = 8 * s

    def arc(a0: float, a1: float, color) -> None:
        d.arc(box, a0, a1, fill=color, width=w)
        for a in (a0, a1):  # rounded ends
            r = (116 - 4) * s
            cx, cy = 120 * s + r * math.cos(math.radians(a)), 120 * s + r * math.sin(math.radians(a))
            d.ellipse([cx - w / 2, cy - w / 2, cx + w / 2, cy + w / 2], fill=color)

    n, pos = screen.get("positions", 0), screen.get("position", 0)
    if n > 1:  # bounded: a 270-degree gauge
        arc(135, 405, RING_BG)
        frac = max(0.0, min(1.0, pos / (n - 1)))
        arc(135, 135 + max(frac * 270, 0.01), ORANGE)
    else:      # unbounded: a dot that follows the shaft
        d.ellipse(box, outline=RING_BG, width=w)
        a = (round(pos * screen.get("width_deg", 12)) % 360 + 270) % 360
        arc(a - 6, a + 6, ORANGE)
    # Labels.
    for field, px, color, y, width, long_mode in LABELS:
        text = screen.get(field) or ""
        if field == "value" and text == "" and screen.get("value_shows_position"):
            text = str(pos)
        if not text.strip():
            continue
        font = ImageFont.truetype(font_path, px * s)
        cy = (120 + y) * s
        if long_mode == "dot":
            text = fit_dots(d, text, font, width * s)
        if d.textlength(text, font=font) <= width * s:
            d.text((120 * s, cy), text, font=font, fill=color, anchor="mm")
        else:
            # LV_LABEL_LONG_SCROLL_CIRCULAR: draw the first frame, clipped to the label's box.
            left, right = (120 - width / 2) * s, (120 + width / 2) * s
            layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
            ImageDraw.Draw(layer).text((left, cy), text, font=font, fill=color, anchor="lm")
            mask = Image.new("L", img.size, 0)
            ImageDraw.Draw(mask).rectangle([left, 0, right, img.height], fill=255)
            img.paste(layer, (0, 0), Image.composite(layer, Image.new("RGBA", img.size), mask))
    img = img.resize((OUT_SIZE, OUT_SIZE), Image.LANCZOS)
    # A thin bezel, like the knob's rim.
    rim = Image.new("RGBA", (OUT_SIZE + 24, OUT_SIZE + 24), (0, 0, 0, 0))
    ImageDraw.Draw(rim).ellipse([0, 0, OUT_SIZE + 23, OUT_SIZE + 23], fill=(0x3a, 0x3a, 0x3e, 255))
    rim.alpha_composite(img, (12, 12))
    path.parent.mkdir(parents=True, exist_ok=True)
    rim.save(path)
    print("wrote", path)


class ScreenKnob:
    """Stands in for tools/knob.Knob and keeps what the real knob would show."""
    port = "render"

    def __init__(self):
        self.s = {"title": "", "sub": "", "hint": "", "value": "", "positions": 0, "position": 0,
                  "width_deg": 12, "value_shows_position": True}

    def config(self, positions=0, position=0, width_deg=12.0, title=None, sub=None, hint=None, **_):
        self.s.update(positions=positions, position=position, width_deg=width_deg)
        for k, v in (("title", title), ("sub", sub), ("hint", hint)):
            if v is not None:
                self.s[k] = v

    def text(self, title=None, sub=None, hint=None, value=None, clear_value=False):
        for k, v in (("title", title), ("sub", sub), ("hint", hint), ("value", value)):
            if v is not None:
                self.s[k] = v
        if value is not None:
            self.s["value_shows_position"] = False

    def turn_to(self, pos: int) -> None:
        self.s["position"] = pos

    def pulse(self, *_a, **_k): pass
    def send(self, *_a, **_k): pass
    def close(self): pass
    def snapshot(self) -> dict: return dict(self.s)


def live_title(url: str) -> str:
    """The station's current StreamTitle (ICY metadata), without playing anything."""
    try:
        req = urllib.request.Request(url, headers={"User-Agent": "SmartKnobRadio/0.1", "Icy-MetaData": "1"})
        with urllib.request.urlopen(req, timeout=10) as r:
            metaint = int(r.headers.get("icy-metaint") or 0)
            if not metaint:
                return ""
            r.read(metaint)
            n = r.read(1)[0] * 16
            meta = r.read(n).rstrip(b"\0").decode("utf-8", "replace")
            m = re.search(r"StreamTitle='(.*?)';", meta)
            return m.group(1).strip() if m else ""
    except Exception:
        return ""


def firmware_screens() -> dict[str, dict]:
    n_modes = 17
    base = {"value_shows_position": False}
    return {
        "knob-modes-menu": {**base, "title": "Modes", "sub": "Radio", "hint": "radio on the PC",
                            "value": "1", "positions": n_modes, "position": 0},
        "knob-radio-not-running": {**base, "title": "Radio", "sub": "not running",
                                   "hint": "start it on the PC", "value": "", "positions": 0},
        "knob-bluetooth-code": {**base, "title": "Bluetooth", "sub": "type it on the PC",
                                "hint": "click: cancel", "value": "123456", "positions": 0},
        "knob-clicky": {"title": "Clicky", "sub": "12 deg, strong + tick", "hint": "hold: modes",
                        "value": "", "positions": 0, "position": 7, "width_deg": 12,
                        "value_shows_position": True},
    }


def radio_screens(country: str) -> dict[str, dict]:
    sys.path.insert(0, str(ROOT / "apps" / "radio"))
    import radio  # noqa: E402  (also puts tools/ on the path)

    knob = ScreenKnob()
    rb = radio.RadioBrowser()
    app = radio.RadioApp(lambda *_: knob, rb, country, None)
    app.in_control = True
    out = {}
    app.show_countries()
    out["radio-countries"] = knob.snapshot()
    app.stations = rb.stations(country)
    # A top station, live, with the song it is playing right now: the first of the top 15 that
    # sends an "Artist - Title" (otherwise the top station with whatever it sends).
    pick, title = 0, ""
    for i, st in enumerate(app.stations[:15]):
        t = live_title(st.get("url_resolved") or st["url"])
        print(f"  #{i + 1} {st['name'].strip()[:40]}: {t!r}")
        if " - " in t:
            pick, title = i, t
            break
        if i == 0:
            title = t
    app.si = pick
    app.playing_uuid = app.stations[pick]["stationuuid"]
    app.player.status = "playing"
    app.player.title = title
    app.show_stations()
    out["radio-now-playing"] = knob.snapshot()
    # Browsing: the next station shows how popular it is.
    app.si = pick + 1
    knob.turn_to(pick + 1)
    app.render_station()
    out["radio-browsing"] = knob.snapshot()
    app.show_menu()
    knob.turn_to(2)
    app.on_event({"ev": "turn", "pos": 2, "delta": 2})
    out["radio-menu"] = knob.snapshot()
    app.show_volume()
    out["radio-volume"] = knob.snapshot()
    app.player.stop()
    return out


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--font", required=True, help="Montserrat-Medium.ttf (github.com/JulietaUla/Montserrat)")
    ap.add_argument("--country", default="AR")
    ap.add_argument("--out", default=str(ROOT / "docs" / "screens"))
    a = ap.parse_args()
    screens = {**firmware_screens(), **radio_screens(a.country)}
    for name, s in screens.items():
        render(s, a.font, Path(a.out) / f"{name}.png")


if __name__ == "__main__":
    main()
