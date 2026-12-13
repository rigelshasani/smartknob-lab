"""Smoke-test the knob firmware's USB protocol. Needs the knob plugged in and running the
knob firmware. It briefly takes control of the knob, then returns it to mode 0.

Usage: python tools/knob_selftest.py [--port COMx]
"""
import argparse
import sys

from knob import Knob


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port")
    a = ap.parse_args()
    failures = 0

    def check(name, result, ok=lambda r: r is not None):
        nonlocal failures
        good = ok(result)
        failures += not good
        print(f"{'PASS' if good else 'FAIL'}  {name}: {result}")

    with Knob(a.port) as k:
        print("port", k.port)
        info = k.hello()
        check("hello", info, lambda r: r and r.get("fw", "").startswith("knob") and len(r.get("modes", [])) > 0)
        k.send("ping")
        check("ping", k.wait_for("pong"))
        k.config(positions=0, width_deg=12, detent=2, tick=1.5, title="Self test", sub="from the PC", hint="turn me")
        check("config", k.wait_for("ok"))
        k.text(value="42")
        check("text", k.wait_for("ok"))
        k.pulse(2.5)
        check("pulse", k.wait_for("ok"))
        k.send("bogus")
        check("unknown cmd -> error", k.wait_for("error"))
        k.link.write(b"{not json\n")
        check("bad json -> error", k.wait_for("error"))
        k.send("config", width_deg=0)
        check("invalid config -> error", k.wait_for("error"))
        k.text(clear_value=True)
        k.wait_for("ok")
        k.mode(0)
        check("mode 0", k.wait_for("mode"), lambda r: r and r.get("index") == 0 and r.get("name") == "Radio")
    print("all passed" if not failures else f"{failures} failed")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
