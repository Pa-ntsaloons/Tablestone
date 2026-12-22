# Tablestone

A fast life/counter tracker for tabletop games, as custom firmware for the
Waveshare ESP32-S3 Knob Touch LCD 1.8 (360×360 round display, knob, touch, haptics).

- Commander, 60-Card MTG, Lorcana and more; up to 6 players around one dial
- Drag-to-damage with commander, infect, toxic, lifelink, double strike and drain
- Counters (poison, energy, experience, rad), monarch, day/night
- Shared turns: roll for first player, tap the centre to pass (double-tap for the menu), turn timer
- Saved player names (up to 32, 15 letters each) sorted into playgroup folders; seat a whole playgroup in one tap
- Dice roller: any mix of d4, d6, d8, d10, d12, d20 and d100, up to 10 of each, rolled together with a total (home screen or in-game menu)
- Several dials at one table over ESP-NOW (host + joiners, PIN-protected)
- Battery indicator and low-battery warnings at 10 / 5 / 1 %

## Hardware

Tablestone is built for the **Waveshare ESP32-S3 Knob Touch LCD 1.8**.
Nothing else needs to be wired up or soldered.

There are several round knob-display boards around that look much like this
one, but the Waveshare is the easiest to find and buy, so it's the one
Tablestone targets. The firmware is written for this board's exact screen,
touch controller and pin layout, so a lookalike from another maker won't run it
without changes.

- ESP32-S3 (dual-core, 240 MHz) with 16 MB flash and 8 MB PSRAM
- 1.8" round 360×360 touch screen, set into a rotary knob
- Vibration motor for haptics, Wi-Fi (used for ESP-NOW between dials), USB-C
- Built-in battery charging, power button and BOOT button
- CNC metal case in blue or black

### Battery

**Buy it with the battery already installed if you can.** Waveshare sells each
colour with or without a battery; the battery version comes with a 3.7 V
800 mAh LiPo (size code 102035) fitted inside the case and plugged in, so
there's nothing to do. Tablestone reads the battery for its level indicator and
the 10 / 5 / 1 % warnings, and the board charges it whenever USB-C is
connected. Without a battery the dial still works, but only while plugged in.

If you bought it without one, look for:

- **A single-cell 3.7 V LiPo** (4.2 V when full) with a built-in protection
  circuit. Around 800 mAh is the target; a bigger capacity means a bigger cell.
- **A 2-pin 1.25 mm pitch plug.** Waveshare's wiki calls the socket MX1.25 and
  the shop page calls it PH1.25; both are 1.25 mm, 2-pin. Look at the socket on
  your board before ordering.
- **No larger than the stock cell: about 10 × 20 × 35 mm** (thickness × width ×
  length; the "102035" code spells it out). That's the space the case is
  designed around, so a 102035 or a thinner/shorter cell will fit. Anything
  bigger may not let the back close.

**Check the polarity before you plug it in.** Batteries with this kind of plug
are wired both ways round. Match the red wire to the **+** mark next to the
board's battery socket; if it's backwards, swap the pins in the plug (or buy a
cell that matches) rather than forcing it. A reversed battery can destroy the
board.

### Where to buy

- [Waveshare (official store)](https://www.waveshare.com/esp32-s3-knob-touch-lcd-1.8.htm) — ships worldwide; choose colour and battery / no battery
- [The Pi Hut](https://thepihut.com/products/esp32-s3-1-8-knob-display-development-board) (UK) — battery is a separate option at checkout
- Newegg, Amazon and AliExpress also carry it; search for "Waveshare ESP32-S3 Knob Touch LCD 1.8"

Make sure the listing is the **1.8"** knob model; Waveshare sells other round
ESP32-S3 displays that won't run this firmware. Board documentation and
schematics are on the [Waveshare wiki](https://www.waveshare.com/wiki/ESP32-S3-Knob-Touch-LCD-1.8).

## Build and flash

PlatformIO (pioarduino platform):

    pio run -e knob -t upload

PlatformIO finds the dial's port on its own. If more than one device is plugged
in, or it picks the wrong one, name the port yourself:

    pio device list                                   # shows the ports
    pio run -e knob -t upload --upload-port COM5      # Windows
    pio run -e knob -t upload --upload-port /dev/ttyACM0         # Linux
    pio run -e knob -t upload --upload-port /dev/cu.usbmodem101  # macOS

If the upload can't connect, hold the BOOT button while plugging in the USB
cable, then try again.

Flashing a dial that already has a game or names on it keeps them: settings,
players and the saved game live in their own storage, which an upload doesn't
touch.

## Tools

- `tools/dial.py PORT [cmds]` — debug console: taps, swipes, screenshots (`p:shot.png`)
- `tools/make_icons.py` — regenerates `src/fonts/icons.c`
