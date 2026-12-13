"""Knob Radio: browse the world's live radio stations with the SmartKnob.

Station data comes from Radio Browser (https://www.radio-browser.info), a free community
database with an open API. Audio is decoded by ffmpeg and played through the default output.

Controls
  Countries : turn = pick a country (fine 5-degree clicks)   click = open it
  Stations  : most popular first (long-term votes + plays today); the screen shows the rank
              turn = tune (rest ~0.7 s to play) click = pause/resume
              double-click = back to countries
  Long press: radio menu (Volume, Countries, Knob modes); it closes by itself after a few seconds
  Volume    : turn = 0-100                     click = back
  On the knob, the "Radio" entry at the top of its mode menu hands the knob back to the radio.

Usage: python apps/radio/radio.py [--ble | --usb] [--port COMx] [--country DE] [--device NAME]
Uses USB if the knob is plugged in, otherwise Bluetooth; reconnects by itself if the knob goes away.
Needs: ffmpeg on PATH, and `pip install -r apps/radio/requirements.txt`.
"""
from __future__ import annotations

import argparse
import json
import math
import random
import re
import shutil
import subprocess
import sys
import threading
import time
import unicodedata
import urllib.parse
import urllib.request
from pathlib import Path

import numpy as np
import sounddevice as sd

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from knob import Knob  # noqa: E402

USER_AGENT = "SmartKnobRadio/0.1"
STATE_FILE = Path.home() / ".smartknob-radio.json"
SETTLE_SECONDS = 0.7
VOLUME_IDLE_SECONDS = 4.0  # the volume and menu screens go back by themselves after this
RADIO_MENU = ["Volume", "Countries", "Knob modes", "Back"]
STATIONS_PER_COUNTRY = 150


# ------------------------------------------------------------------------ Radio Browser

class RadioBrowser:
    def __init__(self):
        servers = self._get("https://all.api.radio-browser.info/json/servers")
        names = sorted({s["name"] for s in servers}) or ["de1.api.radio-browser.info"]
        self.base = "https://" + random.choice(names)

    @staticmethod
    def _get(url: str):
        req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
        with urllib.request.urlopen(req, timeout=15) as r:
            return json.load(r)

    def countries(self) -> list[dict]:
        rows = self._get(self.base + "/json/countries?order=stationcount&reverse=true&hidebroken=true")
        return [r for r in rows if r.get("iso_3166_1") and r.get("stationcount", 0) > 0]

    def stations(self, countrycode: str, limit: int = STATIONS_PER_COUNTRY) -> list[dict]:
        """A country's stations, most popular first (see popularity())."""
        rows = []
        for order in ("votes", "clickcount"):  # the top of both lists, so neither kind is missed
            q = urllib.parse.urlencode({"countrycode": countrycode, "order": order, "reverse": "true",
                                        "hidebroken": "true", "limit": 300})
            rows += self._get(self.base + "/json/stations/search?" + q)
        seen_uuid, seen_key, out = set(), set(), []
        for r in rows:  # drop duplicates and entries without a playable URL
            key = (r.get("name", "").strip().lower(), r.get("url_resolved"))
            if r.get("url_resolved") and r["stationuuid"] not in seen_uuid and key not in seen_key:
                seen_uuid.add(r["stationuuid"])
                seen_key.add(key)
                out.append(r)
        popularity(out)
        out.sort(key=lambda r: -r["_score"])
        return out[:limit]

    def count_click(self, uuid: str) -> None:
        """Radio Browser asks clients to report plays; it feeds their popularity ranking."""
        try:
            self._get(self.base + "/json/url/" + uuid)
        except Exception:
            pass


# ------------------------------------------------------------------------ Audio

class Player:
    """Plays a stream and tracks its live "now playing" title.

    Python reads the HTTP stream itself (asking for ICY metadata, which carries the song or
    show title), strips the metadata and pipes the audio into ffmpeg, which decodes anything
    (MP3/AAC/...) to PCM for sounddevice. Playlists and HLS go straight to ffmpeg (no titles).
    """
    RATE, CHANNELS, CHUNK = 48000, 2, 2048

    def __init__(self, device: int | str | None = None):
        self.device = device  # None = the system default output
        if not shutil.which("ffmpeg"):
            sys.exit("ffmpeg not found on PATH")
        self.volume = 0.6
        self.status = "stopped"  # stopped | connecting | playing | failed
        self.title = ""          # live song/show title from the stream, if it sends one
        self._session: dict | None = None

    def play(self, url: str) -> None:
        self.stop()
        sess = {"stop": threading.Event(), "proc": None, "resp": None}
        self._session = sess
        self.status, self.title = "connecting", ""
        threading.Thread(target=self._run, args=(sess, url), daemon=True).start()

    def stop(self) -> None:
        sess, self._session = self._session, None
        if sess:
            sess["stop"].set()
            for key in ("proc", "resp"):
                obj = sess.get(key)
                try:
                    obj and (obj.kill() if key == "proc" else obj.close())
                except Exception:
                    pass
        self.status, self.title = "stopped", ""

    # -- internals (each play() gets its own session, so an old stream can never leak into a new one)
    def _run(self, sess: dict, url: str) -> None:
        stop = sess["stop"]
        resp, metaint = None, 0
        try:
            resp = urllib.request.urlopen(urllib.request.Request(
                url, headers={"User-Agent": USER_AGENT, "Icy-MetaData": "1"}), timeout=15)
            ctype = (resp.headers.get("Content-Type") or "").lower()
            if any(t in ctype for t in ("mpegurl", "x-scpls", "html")):
                resp.close()
                resp = None  # playlist or HLS: let ffmpeg handle it
            else:
                metaint = int(resp.headers.get("icy-metaint") or 0)
        except Exception:
            resp = None
        if stop.is_set():
            resp and resp.close()
            return
        cmd = ["ffmpeg", "-nostdin", "-loglevel", "error"]
        cmd += ["-i", "pipe:0"] if resp else ["-reconnect", "1", "-reconnect_streamed", "1",
                                              "-reconnect_delay_max", "5", "-i", url]
        cmd += ["-vn", "-f", "s16le", "-ac", str(self.CHANNELS), "-ar", str(self.RATE), "pipe:1"]
        proc = subprocess.Popen(cmd, stdin=subprocess.PIPE if resp else subprocess.DEVNULL,
                                stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        sess["proc"], sess["resp"] = proc, resp
        if stop.is_set():
            proc.kill()
            return
        if resp:
            threading.Thread(target=self._feed, args=(sess, resp, proc, metaint), daemon=True).start()
        self._pump(sess, proc)

    def _feed(self, sess: dict, resp, proc, metaint: int) -> None:
        def read_exact(n: int) -> bytes:
            buf = b""
            while len(buf) < n:
                part = resp.read(n - len(buf))
                if not part:
                    return b""
                buf += part
            return buf
        try:
            while not sess["stop"].is_set():
                audio = read_exact(metaint) if metaint else resp.read(8192)
                if not audio:
                    break
                proc.stdin.write(audio)
                if metaint:
                    n = resp.read(1)
                    if not n:
                        break
                    if n[0]:
                        raw = read_exact(n[0] * 16).rstrip(b"\0")
                        try:
                            meta = raw.decode("utf-8")
                        except UnicodeDecodeError:
                            meta = raw.decode("latin-1")
                        m = re.search(r"StreamTitle='(.*?)';", meta)
                        if m and self._session is sess:
                            self.title = m.group(1).strip()
        except Exception:
            pass
        finally:
            try:
                proc.stdin.close()
            except Exception:
                pass

    def _pump(self, sess: dict, proc) -> None:
        nbytes = self.CHUNK * self.CHANNELS * 2
        try:
            with sd.RawOutputStream(samplerate=self.RATE, channels=self.CHANNELS, dtype="int16",
                                    blocksize=self.CHUNK, device=self.device) as out:
                while not sess["stop"].is_set():
                    data = proc.stdout.read(nbytes)
                    if not data:
                        if not sess["stop"].is_set() and self._session is sess:
                            self.status = "failed"
                        return
                    if self._session is sess:
                        self.status = "playing"
                    pcm = np.frombuffer(data, dtype=np.int16)
                    out.write((pcm * (self.volume ** 2)).astype(np.int16).tobytes())  # perceptual curve
        except Exception:
            if self._session is sess:
                self.status = "failed"
        finally:
            try:
                proc.kill()
            except Exception:
                pass


# ------------------------------------------------------------------------ Helpers

def ascii_text(s: str, limit: int = 40) -> str:
    """The knob's fonts are ASCII-only: strip accents, drop what can't be shown."""
    s = unicodedata.normalize("NFKD", s or "")
    s = "".join(c for c in s if not unicodedata.combining(c) and 32 <= ord(c) < 127)
    s = " ".join(s.split())
    return s[:limit]


def station_label(st: dict, index: int) -> str:
    return ascii_text(st.get("name", "")) or ascii_text(st.get("tags", "").split(",")[0]).title() or f"Station {index + 1}"


def popularity(stations: list[dict]) -> None:
    """Score each station 0..1: 60% long-term votes, 40% plays in the last 24 hours.

    Votes are stable but slow to change; daily plays show what people listen to now but are
    small and noisy outside big countries (the top Greek stations get 25-60 a day). Both are
    log-scaled, because a few giants would otherwise drown everything else.
    """
    top_votes = max((math.log1p(s.get("votes", 0)) for s in stations), default=0) or 1
    top_clicks = max((math.log1p(s.get("clickcount", 0)) for s in stations), default=0) or 1
    for s in stations:
        s["_score"] = (0.6 * math.log1p(s.get("votes", 0)) / top_votes
                       + 0.4 * math.log1p(s.get("clickcount", 0)) / top_clicks)


def short_number(n: int) -> str:
    if n >= 100_000:
        return f"{round(n / 1000)}k"
    return f"{n / 1000:.1f}k".replace(".0k", "k") if n >= 1000 else str(n)


def station_popularity(st: dict) -> str:
    """Fits the knob's hint line (about 20 characters at the bottom of the round screen)."""
    return f"{short_number(st.get('votes', 0))} votes  {short_number(st.get('clickcount', 0))}/day"


def station_detail(st: dict) -> str:
    tags = ascii_text(", ".join(t for t in st.get("tags", "").split(",")[:2] if t), 24)
    codec = st.get("codec") if st.get("codec") not in (None, "UNKNOWN") else ""
    kbps = f"{st['bitrate']}k" if st.get("bitrate") else ""
    return "  ".join(x for x in (tags, codec, kbps) if x)


def load_state() -> dict:
    try:
        return json.loads(STATE_FILE.read_text())
    except Exception:
        return {}


def save_state(state: dict) -> None:
    try:
        STATE_FILE.write_text(json.dumps(state))
    except Exception:
        pass


# ------------------------------------------------------------------------ App

class RadioApp:
    def __init__(self, connect, rb: RadioBrowser, start_country: str | None, device=None):
        self.connect = connect  # () -> Knob; called again to reconnect
        self.k, self.rb, self.player = connect(), rb, Player(device)
        self.state = load_state()
        self.player.volume = self.state.get("volume", 60) / 100
        self.countries = rb.countries()
        code = (start_country or self.state.get("country") or "US").upper()
        self.ci = next((i for i, c in enumerate(self.countries) if c["iso_3166_1"] == code), 0)
        self.stations: list[dict] = []
        self.si = 0
        self.view = "countries"
        self.pending_tune_at = 0.0
        self.playing_uuid = None
        self.paused = False
        self.in_control = False     # False while the knob is in one of its own modes
        self.return_view = "countries"
        self.menu_i = 0
        self.view_idle_at = 0.0     # volume/menu screens return to return_view after this
        self._last_title = ""

    # -- control handoff --
    def take_control(self) -> None:
        self.in_control = True
        view = self.view if self.view in ("countries", "stations") else self.return_view
        if view == "stations" and self.stations:
            self.show_stations()
        else:
            self.show_countries()
        print("radio has the knob", flush=True)

    def lose_control(self, why: str) -> None:
        if self.in_control:
            print(f"knob back to its own modes ({why}); the radio keeps playing. "
                  "Pick 'Radio' in the knob's menu to come back.", flush=True)
        self.in_control = False
        if self.view in ("volume", "menu"):
            self.view = self.return_view

    # -- views --
    def show_countries(self) -> None:
        self.view = "countries"
        c = self.countries[self.ci]
        self.k.config(positions=len(self.countries), position=self.ci, width_deg=5, detent=1.2,
                      endstop=2.5, tick=1.2, title="Country", sub=ascii_text(c["name"], 30),
                      hint=f"{c['stationcount']} stations - click")
        self.k.text(value=c["iso_3166_1"])

    def open_country(self) -> None:
        c = self.countries[self.ci]
        self.k.text(title=c["iso_3166_1"], sub="loading...", hint="", value="...")
        try:
            self.stations = self.rb.stations(c["iso_3166_1"])
        except Exception as e:
            self.k.text(sub="network error", hint=ascii_text(str(e), 30))
            self.k.pulse(3)
            return
        if not self.stations:
            self.k.text(sub="no stations", hint="double-click: back")
            return
        self.state["country"] = c["iso_3166_1"]
        save_state(self.state)
        saved = self.state.get("station_by_country", {}).get(c["iso_3166_1"])
        # Remembered by station id: the ranking moves from day to day. (Older versions saved an index.)
        self.si = next((i for i, st in enumerate(self.stations) if st["stationuuid"] == saved), 0)
        self.show_stations()
        self.pending_tune_at = time.time()  # tune the remembered station straight away

    def show_stations(self) -> None:
        self.view = "stations"
        self.k.config(positions=len(self.stations), position=self.si, width_deg=12, detent=2.0,
                      endstop=2.5, tick=1.5)
        self.render_station()

    def render_station(self) -> None:
        st = self.stations[self.si]
        c = self.countries[self.ci]["iso_3166_1"]
        live = st["stationuuid"] == self.playing_uuid
        status = {"playing": "LIVE", "connecting": "tuning...", "failed": "no signal"}.get(
            self.player.status, "paused" if self.paused else "")
        if live and self.player.status == "playing" and self.player.title:
            status = ascii_text(self.player.title, 30)  # the song or show on air right now
        self.k.text(title=f"{c}  #{self.si + 1} of {len(self.stations)}", sub=station_label(st, self.si),
                    hint=(status if live else station_popularity(st)) or " ", value=str(self.si + 1))

    def show_volume(self) -> None:
        self.view = "volume"
        self.view_idle_at = time.time() + VOLUME_IDLE_SECONDS
        v = round(self.player.volume * 100)
        self.k.config(positions=101, position=v, width_deg=2.5, detent=0.6, endstop=2.0, tick=0.5,
                      title="Volume", sub=" ", hint="click: back")
        self.k.text(value=str(v))

    def show_menu(self) -> None:
        """Long press anywhere in the radio: a small menu, like the knob's own."""
        if self.view in ("countries", "stations"):
            self.return_view = self.view
        self.view = "menu"
        self.menu_i = 0
        self.view_idle_at = time.time() + VOLUME_IDLE_SECONDS * 2
        self.k.config(positions=len(RADIO_MENU), position=0, width_deg=30, detent=2.0, endstop=2.0,
                      tick=1.8, title="Radio", sub=RADIO_MENU[0], hint="turn, then click")
        self.k.text(value=" ")

    def back_to(self, view: str) -> None:
        save_state(self.state)
        if view == "stations" and self.stations:
            self.show_stations()
        else:
            self.show_countries()

    def menu_choose(self) -> None:
        item = RADIO_MENU[self.menu_i]
        if item == "Volume":
            self.show_volume()
        elif item == "Countries":
            self.show_countries()
        elif item == "Knob modes":
            self.in_control = False
            self.view = self.return_view
            self.k.send("menu")  # the knob opens its own mode menu
            print("knob modes opened; the radio keeps playing", flush=True)
        else:
            self.back_to(self.return_view)

    # -- actions --
    def tune(self) -> None:
        st = self.stations[self.si]
        self.paused = False
        self.playing_uuid = st["stationuuid"]
        self.player.play(st["url_resolved"])
        threading.Thread(target=self.rb.count_click, args=(st["stationuuid"],), daemon=True).start()
        self.state.setdefault("station_by_country", {})[self.countries[self.ci]["iso_3166_1"]] = st["stationuuid"]
        save_state(self.state)
        print(f"> #{self.si + 1} {st.get('name', '').strip()}  [{st.get('country', '')}]  "
              f"{station_popularity(st)}  {station_detail(st)}  {st['url_resolved']}", flush=True)
        self.render_station()

    def toggle_pause(self) -> None:
        if self.player.status in ("playing", "connecting") and not self.paused:
            self.player.stop()
            self.paused = True
        else:
            self.tune()
        self.render_station()

    # -- event loop --
    def on_event(self, ev: dict) -> None:
        kind = ev.get("ev")
        # Control handoff with the knob's own modes.
        if kind == "app" and ev.get("name") == "radio":
            self.take_control()
            return
        if kind == "released" or (kind == "menu" and ev.get("state") == "open"):
            self.lose_control(kind)
            return
        if kind == "mode" and ev.get("name") != "Radio":
            self.lose_control("mode " + str(ev.get("name")))
            return
        if not self.in_control:
            return  # the knob is doing something else; turns there are not for us
        if kind == "turn":
            if self.view == "countries":
                self.ci = ev["pos"]
                c = self.countries[self.ci]
                self.k.text(sub=ascii_text(c["name"], 30), hint=f"{c['stationcount']} stations - click",
                            value=c["iso_3166_1"])
            elif self.view == "stations":
                self.si = ev["pos"]
                self.pending_tune_at = time.time() + SETTLE_SECONDS
                self.render_station()
            elif self.view == "volume":
                self.view_idle_at = time.time() + VOLUME_IDLE_SECONDS
                self.player.volume = ev["pos"] / 100
                self.state["volume"] = ev["pos"]
                self.k.text(value=str(ev["pos"]))
            elif self.view == "menu":
                self.view_idle_at = time.time() + VOLUME_IDLE_SECONDS * 2
                self.menu_i = max(0, min(len(RADIO_MENU) - 1, ev["pos"]))
                self.k.text(sub=RADIO_MENU[self.menu_i])
        elif kind == "button":
            t = ev.get("type")
            if t == "long":
                if self.view in ("volume", "menu"):
                    self.back_to(self.return_view)
                else:
                    self.show_menu()
            elif self.view == "countries" and t == "click":
                self.open_country()
            elif self.view == "stations":
                if t == "click":
                    self.toggle_pause()
                elif t == "double":
                    self.show_countries()
            elif self.view == "volume" and t == "click":
                self.back_to(self.return_view)
            elif self.view == "menu" and t == "click":
                self.menu_choose()

    def reconnect(self) -> None:
        """The knob went away (unplugged, out of range, asleep). Keep playing and wait for it."""
        why = getattr(self.k.link, "last_error", "")
        print(f"knob disconnected{f' ({why})' if why else ''}; the radio keeps playing. "
              "Waiting for it to come back...", flush=True)
        try:
            self.k.close()
        except Exception:
            pass
        tries = 0
        while True:
            # USB is cheap to check, so every few seconds. A Bluetooth search shares the PC's
            # adapter with other devices (mouse, keyboard), so only once a minute, and briefly.
            use_ble = tries % 20 == 19
            tries += 1
            try:
                self.k = self.connect(None if use_ble else "usb")
                hello = self.k.hello()
                if hello:
                    break
                self.k.close()
            except Exception:
                pass
            time.sleep(3)
        print(f"knob back on {self.k.port}", flush=True)
        self.in_control = False
        if hello.get("mode_name") == "Radio" or hello.get("mode") == -1:
            self.take_control()  # the knob is on Radio (or still ours after a reboot of the link)

    def tick(self) -> None:
        if self.view == "stations" and self.pending_tune_at and time.time() >= self.pending_tune_at:
            self.pending_tune_at = 0
            if self.stations[self.si]["stationuuid"] != self.playing_uuid or self.paused:
                self.k.pulse(2.5)  # "lock-on" feel when the station tunes in
                self.tune()
        if self.view in ("volume", "menu") and self.in_control and time.time() > self.view_idle_at:
            self.back_to(self.return_view)  # don't leave the knob stuck on volume or the menu
        # Reflect connecting -> playing / failed, and the live title, on the knob.
        status, title = self.player.status, self.player.title
        if status != getattr(self, "_last_status", None) or title != self._last_title:
            if title != self._last_title and title:
                print(f"   now playing: {title}", flush=True)
            self._last_status, self._last_title = status, title
            if self.view == "stations" and self.in_control:
                self.render_station()

    def run(self) -> None:
        self.take_control()
        print("Knob Radio running. Ctrl+C to quit.", flush=True)
        try:
            while True:
                for ev in self.k.events(timeout=0.05):
                    if ev.get("ev") == "disconnected":
                        self.reconnect()
                        break
                    self.on_event(ev)
                self.tick()
        except KeyboardInterrupt:
            pass
        finally:
            self.player.stop()
            save_state(self.state)
            try:
                self.k.release()
            except Exception:
                pass  # knob already gone (unplugged)


def main() -> None:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", help="serial port, or a Bluetooth address with --ble")
    ap.add_argument("--ble", action="store_true", help="use Bluetooth even if the knob is plugged in")
    ap.add_argument("--usb", action="store_true", help="USB only")
    ap.add_argument("--country", help="ISO code to start on, e.g. DE")
    ap.add_argument("--device", help="audio output: index or part of a name from --list-devices")
    ap.add_argument("--list-devices", action="store_true", help="list audio outputs and exit")
    a = ap.parse_args()
    if a.list_devices:
        default_out = sd.default.device[1]
        for i, d in enumerate(sd.query_devices()):
            if d["max_output_channels"] > 0 and sd.query_hostapis(d["hostapi"])["name"] == "MME":
                print(f"{i:3}{' *' if i == default_out else '  '} {d['name']}")
        print("(* = default)")
        return
    device = int(a.device) if a.device and a.device.isdigit() else a.device
    if device is not None:
        sd.check_output_settings(device=device, samplerate=Player.RATE, channels=Player.CHANNELS, dtype="int16")
        print("Audio output:", sd.query_devices(device)["name"], flush=True)
    rb = RadioBrowser()
    print("Radio Browser server:", rb.base, flush=True)
    transport = "ble" if a.ble else "usb" if a.usb else "auto"

    def connect(override: str | None = None) -> Knob:
        return Knob(a.port, override or transport)

    try:
        k = connect()
    except RuntimeError as e:
        sys.exit(str(e))
    if not k.hello():
        sys.exit("knob did not answer: is it running the knob firmware?")
    print("Knob on", k.port, flush=True)
    app = RadioApp(lambda *_: k, rb, a.country, device)
    app.connect = connect
    try:
        app.run()
    finally:
        app.k.close()


if __name__ == "__main__":
    main()
