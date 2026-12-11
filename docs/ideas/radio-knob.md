# Idea: radio knob (Radio Garden-style)

> **Status (2026-12-10):** v0.1 is working on the PC as `apps/radio/radio.py`. It uses the hierarchical
> layout (Option A below: countries → stations → volume), with Radio Browser for data and ffmpeg for audio.
> The host protocol it needed is in [../protocol.md](../protocol.md). Still to do: the globe/map UI on
> the 7" screen, running on the Jetson, favourites, and the spatial Option B.

Turn the knob to travel the world's live radio stations, with a globe or map on the 7" screen and the
current station on the knob's round display.

## Pieces

```
 MaTouch SmartKnob ──USB (or BLE)──> Jetson Orin ──HDMI──> Waveshare 7" LCD
   haptic detents                     station browser       globe/map UI
   round display  <── station info ── audio playback  ──>  speakers
```

## Station data

- **[Radio Browser](https://www.radio-browser.info/)** is the likely candidate for the "open API". It is a
  free, community-maintained database of tens of thousands of stations with stream URLs and an open HTTP API
  (`https://<mirror>.api.radio-browser.info/json/...`). Many stations carry latitude/longitude
  (`geo_lat`, `geo_long`) as well as country, tags and codec. **To confirm with the user that this is
  the site they saw.**
- Radio Garden itself has **no official public API**. Its internal endpoints are undocumented and could
  break or breach its terms, so don't build on them.
- Respect the API etiquette: pick a mirror via DNS, send a descriptive User-Agent, cache results locally.

## Why this knob suits it

The firmware can change the *feel* at runtime, so the knob can match the content:
- **One detent per station** in the current list, with **end stops** at the ends of the list.
- **Stronger detents** for favourites. Light "texture" while panning the globe.
- A **haptic bump** when you cross a country border or time zone.

This needs our own firmware: the stock firmware only sends fixed ±10° dial steps, and only in Surface
Dial mode.

## Interaction sketch (open question)

| Gesture | Option A: hierarchical | Option B: spatial |
|---|---|---|
| Rotate | Next/previous item in the current list | Pan along the globe (longitude) |
| Press + rotate | Volume | Zoom / latitude |
| Click | Play / pause | Play the nearest station |
| Double-click | Go up a level (station → city → country → region) | Toggle favourites-only |
| Long press | Add to favourites | Back to home station |
| Touch on knob screen | Swipe between "now playing" and "browse" | n/a |

Still to decide: what the knob screen shows compared with the 7" screen, and how to move between them.

## Host protocol (prerequisite)

Define a small bidirectional protocol over USB CDC (and later BLE):
- Knob → host: position, delta, button and touch events.
- Host → knob: haptic config (`KnobConfig`: detent count and width, strength, end stops), text and images for the round display, a haptic "play click".

This is the same split SmartKnob upstream uses (it does this with protobuf over serial). That protocol
unlocks every project, not just this one.

## Next steps

1. Confirm the Jetson model and its OS / JetPack version, and the station site the user saw.
2. Host protocol + firmware mode (see the security plan: build our own firmware first).
3. Prototype the station browser on the PC with the knob as plain USB HID, then move it to the Jetson.
