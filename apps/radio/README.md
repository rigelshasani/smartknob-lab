# Knob Radio

Browse the world's live radio stations with the SmartKnob. Runs on the PC; the knob is the remote.
Station data comes from [Radio Browser](https://www.radio-browser.info), a free community database.
Audio is decoded by ffmpeg and played on the PC.

## Run it

```
pip install -r apps/radio/requirements.txt     # plus ffmpeg on PATH
python apps/radio/radio.py --usb               # knob plugged in (recommended)
python apps/radio/radio.py                     # USB if plugged in, otherwise Bluetooth
python apps/radio/radio.py --list-devices      # audio outputs
python apps/radio/radio.py --device "MAG"      # play on a specific output
python apps/radio/radio.py --country AR        # start on a country
```

Quitting the app (or killing it) hands the knob back to its own modes.

## Controls

| Screen | Turn | Click | Other |
|---|---|---|---|
| **Countries** | pick a country (fine 5° clicks) | open it | |
| **Stations** | tune; it plays after ~0.7 s at rest | pause / resume | double-click: back to countries |
| **Radio menu** (long press) | Volume, Countries, Knob modes, Back | choose | closes by itself after 8 s |
| **Volume** | 0–100 | back | closes by itself after 4 s |

- Stations are ranked by popularity: 60% long-term votes, 40% plays in the last day. The screen
  shows the rank and, e.g., "11.4k votes 42/day".
- While a station plays, the hint line shows the **current song or show** when the station sends one
  (ICY `StreamTitle`), and the console prints it.
- The last station is remembered.

## Switching between the radio and the knob's own modes

- **To the knob's modes:** long press > **Knob modes**, or hold the button 3 s.
- **Back to the radio:** long press (the knob's mode menu) > **Radio** (first entry) > click.

While the knob is in another mode the radio keeps playing but ignores the knob.

## Connection

The app reconnects by itself: it checks USB every 3 s, and searches Bluetooth at most about once a
minute for 6 s, because the PC's Bluetooth adapter also serves the mouse and keyboard. While the
knob is plugged in, its own Bluetooth is off (see [knob-firmware.md](../../docs/knob-firmware.md#bluetooth)).

## Troubleshooting

| Symptom | Fix |
|---|---|
| "tuning" / "live" but no sound | Audio goes to the Windows default output. Check `--list-devices` and pass `--device`. |
| Knob says "not running on the PC" | Start the app, then click on the knob. |
| Knob doesn't respond to the radio | Hold the button 3 s to take it back, then pick Radio again. |
| Stations in one country sound alike | Many stations play international music; the song title shows what's on. |
