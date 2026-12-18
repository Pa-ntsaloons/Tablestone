# Tablestone

A fast life/counter tracker for tabletop games, as custom firmware for the
Waveshare ESP32-S3 Knob Touch LCD 1.8 (360×360 round display, knob, touch, haptics).

- Commander, 60-Card MTG, Lorcana and more; up to 6 players around one dial
- Drag-to-damage with commander, infect, toxic, lifelink, double strike and drain
- Counters (poison, energy, experience, rad), monarch, day/night
- Shared turns: roll for first player, tap the centre to pass (double-tap for the menu), turn timer
- Saved player names (up to 32, 15 letters each) sorted into playgroup folders; seat a whole playgroup in one tap
- Several dials at one table over ESP-NOW (host + joiners, PIN-protected)
- Battery indicator and low-battery warnings at 10 / 5 / 1 %

## Build and flash

PlatformIO (pioarduino platform):

    pio run -e knob -t upload --upload-port COM3

## Tools

- `tools/dial.py PORT [cmds]` — debug console: taps, swipes, screenshots (`p:shot.png`)
- `tools/make_icons.py` — regenerates `src/fonts/icons.c`
