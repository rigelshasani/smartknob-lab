"""Reproducible firmware build for the MaTouch SmartKnob, using arduino-cli.

The toolchain, core and libraries live in <repo>/.arduino (git-ignored) at pinned versions,
so a build never depends on whatever is installed globally on the machine.

  python tools/build.py setup                  # once: install core + pinned libraries
  python tools/build.py build [SKETCH_DIR]     # compile (default: the upstream example)
  python tools/build.py flash PORT [SKETCH_DIR]
      # write ONLY the app partition (0x10000). Bootloader, partition table, NVS settings
      # and the FAT partition are left alone. PORT must be the ROM bootloader port
      # (see tools/enter_bootloader.py).

Requires arduino-cli on PATH (or ARDUINO_CLI=/path/to/arduino-cli). flash also needs esptool.
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
ARDUINO_DIR = REPO / ".arduino"
BUILD_DIR = REPO / "build"
DEFAULT_SKETCH = REPO / "firmware" / "upstream" / "example" / "matouch_knob"
UPSTREAM_LIBS = REPO / "firmware" / "upstream" / "libraries"

ESP32_INDEX = "https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json"
CORE = "esp32:esp32@2.0.17"

# Versions from firmware/upstream/README.md. Libraries bundled with the core (BLE, USB, WiFi,
# FS, FFat, SPIFFS, EEPROM, Preferences, Update, ESPmDNS, SPI, Wire) come with CORE.
LIBRARIES = [
    "Simple FOC@2.3.2",
    "OneButton@2.5.0",
    "AsyncTCP@1.1.4",          # dvarrel's fork, what ESPAsyncWebSrv expects
    "ESPAsyncWebSrv@1.2.7",
    "ArduinoJson@7.0.4",
]
ZIP_LIBRARIES = ["lvgl.zip", "GFX_Library_for_Arduino.zip"]  # lvgl 8.3.11 (with lv_conf.h), GFX 1.3.1

# Matches the stock device: 16 MB flash, OPI PSRAM, 3MB app / 9.9MB FAT partitions,
# TinyUSB (USB-OTG) with CDC on boot (the stock firmware exposes a CDC port and honours
# the 1200-baud reset, which only happens with CDC on boot).
FQBN = ("esp32:esp32:esp32s3:"
        "PSRAM=opi,FlashMode=qio,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,"
        "USBMode=default,CDCOnBoot=cdc,CPUFreq=240,UploadMode=default")
APP_OFFSET = 0x10000


def cli(*args: str) -> None:
    exe = os.environ.get("ARDUINO_CLI") or shutil.which("arduino-cli")
    if not exe:
        sys.exit("arduino-cli not found: install it or set ARDUINO_CLI")
    env = dict(os.environ,
               ARDUINO_DIRECTORIES_DATA=str(ARDUINO_DIR / "data"),
               ARDUINO_DIRECTORIES_DOWNLOADS=str(ARDUINO_DIR / "staging"),
               ARDUINO_DIRECTORIES_USER=str(ARDUINO_DIR / "user"),
               ARDUINO_BOARD_MANAGER_ADDITIONAL_URLS=ESP32_INDEX,
               ARDUINO_LIBRARY_ENABLE_UNSAFE_INSTALL="true",  # needed for --zip-path
               ARDUINO_UPDATER_ENABLE_NOTIFICATION="false")
    print("$ arduino-cli", " ".join(args), flush=True)
    subprocess.run([exe, *args], env=env, check=True)


def setup() -> None:
    cli("core", "update-index")
    cli("core", "install", CORE)
    for lib in LIBRARIES:
        cli("lib", "install", lib)
    for z in ZIP_LIBRARIES:
        cli("lib", "install", "--zip-path", str(UPSTREAM_LIBS / z))
    cli("lib", "list")


def build_path(sketch: Path) -> Path:
    return BUILD_DIR / sketch.name


def build(sketch: Path) -> None:
    cli("compile", "--fqbn", FQBN, "--build-path", str(build_path(sketch)),
        "--warnings", "default", str(sketch))
    app = build_path(sketch) / f"{sketch.name}.ino.bin"
    print(f"\napp image: {app} ({app.stat().st_size} bytes)")


def flash(port: str, sketch: Path) -> None:
    # A sketch path in the port slot (e.g. an empty port variable shifting the arguments) must
    # never flash the default sketch. Note: Path("COM4").exists() is True on Windows, so check
    # for path separators instead.
    if not port or "\\" in port or ("/" in port and not port.startswith("/dev/")):
        sys.exit(f"flash: {port!r} doesn't look like a serial port (usage: flash PORT [SKETCH_DIR])")
    app = build_path(sketch) / f"{sketch.name}.ino.bin"
    if not app.exists():
        sys.exit(f"{app} not found: run build first")
    subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32s3", "--port", port,
                    "--before", "no-reset", "--after", "hard-reset",
                    "write-flash", hex(APP_OFFSET), str(app)], check=True)


def main() -> None:
    if len(sys.argv) < 2 or sys.argv[1] not in ("setup", "build", "flash"):
        sys.exit(__doc__)
    cmd = sys.argv[1]
    if cmd == "setup":
        setup()
    elif cmd == "build":
        build(Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else DEFAULT_SKETCH)
    else:
        if len(sys.argv) < 3:
            sys.exit("flash needs PORT")
        flash(sys.argv[2], Path(sys.argv[3]).resolve() if len(sys.argv) > 3 else DEFAULT_SKETCH)


if __name__ == "__main__":
    main()
