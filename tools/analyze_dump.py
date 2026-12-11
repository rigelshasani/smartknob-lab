"""Analyse a full ESP32 flash dump: partitions, app description, NVS usage, FAT usage, and
(with --network) every network-looking string in the app image. Reads the file only.

Usage: python -I tools/analyze_dump.py dumps/<dir>/flash_full_16MB.bin [--network] [--strings OUT]
"""
import argparse
import re
import struct


def partitions(flash: bytes):
    table = flash[0x8000:0x9000]
    for i in range(0, len(table), 32):
        e = table[i:i + 32]
        if e[:2] != b"\xaa\x50":
            break
        typ, sub = e[2], e[3]
        off, size = struct.unpack("<II", e[4:12])
        yield e[12:28].rstrip(b"\0").decode(errors="replace"), typ, sub, off, size


def app_desc(img: bytes):
    d = img[0x20:0x20 + 256]  # esp_app_desc_t follows the image + first segment headers
    if struct.unpack("<I", d[:4])[0] != 0xABCD5432:
        return None
    s = lambda a, b: d[a:b].rstrip(b"\0").decode(errors="replace")
    return {"version": s(16, 48), "project": s(48, 80), "time": s(80, 96),
            "date": s(96, 112), "idf": s(112, 144)}


def used_sectors(part: bytes) -> int:
    return sum(1 for i in range(0, len(part), 4096) if part[i:i + 4096].count(b"\xff") != 4096)


NETWORK_PATTERNS = {
    "URLs": r"(?i)\b(https?|wss?|mqtts?|ftp)://",
    "domain-like": r"(?i)\b[a-z0-9-]+\.(com|net|org|cn|io|cc|top|xyz|info|tech|me|ru|de|uk)\b",
    "IPv4 literals": r"\b\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3}\b",
    "client APIs": r"(?i)esp_http_client|HTTPClient|WiFiClient|mqtt|sntp|pool\.ntp|telemetry|"
                   r"analytics|getaddrinfo|gethostbyname|rainmaker|insights|aliyun|tuya",
}


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("dump")
    ap.add_argument("--network", action="store_true", help="scan app strings for network indicators")
    ap.add_argument("--strings", metavar="OUT", help="write printable strings of app0 to OUT")
    a = ap.parse_args()
    flash = open(a.dump, "rb").read()
    print(f"dump size: {len(flash)} bytes")

    app0 = b""
    for name, typ, sub, off, size in partitions(flash):
        part = flash[off:off + size]
        print(f"{name:10s} type={typ} sub=0x{sub:02x} off=0x{off:06x} size={size // 1024:>6} KB "
              f"used 4K sectors={used_sectors(part)}")
        if typ == 0 and part[:1] == b"\xe9":
            print(f"           app: {app_desc(part)}")
            app0 = app0 or part.rstrip(b"\xff")
        if name == "nvs":
            keys = [k for k in ("eeprom", "frist", "ffat", "wifi_name", "wifi_code", "sta.ssid",
                                "ap.ssid", "bt_cfg_key0", "cal_data") if k.encode() in part]
            print(f"           notable NVS keys present: {keys}")

    if a.strings and app0:
        strs = re.findall(rb"[\x20-\x7e]{5,}", app0)
        open(a.strings, "w", encoding="utf-8").write("\n".join(s.decode() for s in strs))
        print(f"wrote {len(strs)} strings to {a.strings}")

    if a.network and app0:
        strs = {m.group().decode() for m in re.finditer(rb"[\x20-\x7e]{4,}", app0)}
        for label, pat in NETWORK_PATTERNS.items():
            hits = sorted(s for s in strs if re.search(pat, s))
            print(f"== {label}: {len(hits)}")
            for h in hits[:50]:
                print("   ", h[:160])


if __name__ == "__main__":
    main()
