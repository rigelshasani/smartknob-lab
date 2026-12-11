# Security review

**Status: preliminary (2026-12-10).** Question: *is the stock firmware spying on me, and what are its
real risks?*

## Short answer

There is no sign of spying. Nothing in the firmware phones home: it has no hardcoded hosts, no
HTTP/MQTT client, and its radios are off unless you open the matching page. The real risks are the
opposite kind. When its Wi-Fi page is open, **anyone nearby can reflash it**, and it handles
credentials carelessly.

The strongest guarantee is to **stop running the binary we can't fully trace** and flash firmware we
build ourselves from source we have read. That is the first milestone below.

## Method

1. Read the full 16 MB flash over USB (`esptool read-flash`, read-only) and parsed its partitions.
2. Scanned the app image for URLs, domains, IPv4 literals and network-client APIs (`tools/analyze_dump.py --network`).
3. Read the upstream source for every place it uses Wi-Fi, BLE, USB or storage.
4. Inspected the NVS and FAT partitions for stored data.

## Findings

### No evidence of exfiltration

| Check | Result |
|---|---|
| URLs in binary | 2, both harmless: a GCC bug-report message and `https://espressif.github.io/arduino-esp32/webusb.html` (the Arduino core's default WebUSB landing URL) |
| Domain names / IPv4 literals | none |
| HTTP/MQTT/TLS *client* code in the app | none. `smartconfig` and `esp_tls` strings come from ESP-IDF libraries that are precompiled into every Arduino-ESP32 build |
| When Wi-Fi is on | only after you choose the Wi-Fi page, and off again when you leave it |
| When BLE is on | only in Surface Dial mode (`bleKeyboard.begin()`), deinitialised on exit |
| What BLE/USB send | HID dial reports only (rotation and button) |

**Limit:** this is a string-level scan, and the binary is a different revision from the public source.
Code without readable strings (for example an obfuscated IP address) wouldn't show up. Rebuilding from
source closes that gap. A network capture while the Wi-Fi page is open would add evidence cheaply.

### Real issues

| # | Severity | Issue |
|---|---|---|
| S1 | **High** | **Unauthenticated OTA.** `POST /update` accepts any firmware image with no password or signature. While the Wi-Fi page is open, anyone on the network, or anyone in radio range when it is an open AP, can replace the firmware. |
| S2 | **High** | **Open access point.** In AP mode, `WiFi.softAP(ssid, "")` has no password, so S1 is reachable by anyone nearby. |
| S3 | Medium | **Credentials in cleartext.** The Wi-Fi password is POSTed over plain HTTP, printed to the serial log (`Serial.println(wifi_pass)`), and stored in NVS unencrypted. |
| S4 | Medium | **No flash encryption.** The dump was readable plaintext, so physical access means full extraction of stored Wi-Fi credentials and BLE keys. Secure boot status is not yet checked (`espefuse summary`). |
| S5 | Low | **BLE "just works" bonding.** `ESP_LE_AUTH_BOND` with no IO capability or passkey means no MITM protection during pairing. The only data is dial input. |
| S6 | Low | **Unauthenticated file upload.** `POST /upload` writes files into FFat, which the image decoder later parses. Combined with S1 it adds little. |
| S7 | Low (bug) | **Stack overflow** in AP SSID generation (`char mac_tmp[6]` receiving 12 characters). Not remotely triggerable, but it is memory corruption. |
| S8 | Info | **USB bootloader is reachable** with the 1200-baud touch. Physical USB access means full control. This is normal for a dev board. |

## Plan

1. ~~**Build from source.**~~ **Done 2026-12-10.** Upstream `31f84be` built with the pinned toolchain
   (`tools/build.py`) and flashed. The device now runs code we have read. The factory binary is no
   longer executing, though it is kept in `dumps/` for reference and restore.
   Side effect: in this build LVGL's PNG/JPG/filesystem support is off (bundled `lv_conf.h`), so
   uploaded custom images are ignored and the built-in ones are used.
2. **Harden our build:**
   - Remove `/update` and `/upload`, or require a password.
   - Make the AP use WPA2 with a per-device password shown on screen, or drop Wi-Fi entirely if no project needs it.
   - Stop logging secrets.
   - Fix S7.
   - Make radios opt-in at compile time.
3. **Optional, hard to undo:** flash encryption and secure boot v2. These burn eFuses permanently
   and can brick the device if done wrong. **Decide deliberately; don't do it casually.**
4. **Verify:**
   - Capture traffic with the Wi-Fi page open (expect mDNS/DHCP only).
   - Run the BLE advertising scan in each mode.
   - Diff the strings of the new build against this dump.

Raw evidence: `dumps/stock-2026-12-10/` (local only). Full dump SHA-256:
`CD5247D5678FF40F8C624A1B18A034A8AC61B1C6ABB260D81D56AD026CEA6EBD`.
