# Santa Tracker

A live map of the trip of Santa around the world, on an Arduino GIGA R1 WiFi with a 4" touchscreen.

<img src="images/santa-tracker.jpg" width="400" alt="Santa waves from a snowy chimney next to the words Santa Tracker"> <img src="images/santa-tracker-map.jpg" width="400" alt="The sleigh of Santa flies over a world map, with lights on the cities he has visited">

Santa jumps out of the chimney, then a world map shows his sleigh in real time on December 24 and 25. He reaches each place between midnight and 1 AM local time. The route is stored on the board, so it works offline: no Wi-Fi, no Bluetooth, no accounts and no passwords.

## Parts

| Part | What it does |
|---|---|
| Arduino GIGA R1 WiFi | Stores the map and the whole trip. The Wi-Fi is never used |
| 4" touchscreen | 320 × 480, ST7796S display with FT6336U touch |
| Breadboard | To wire it all up without soldering |
| Jumper wires | From the screen to the board |

## Wiring

| Screen | GIGA |
|---|---|
| Display CS | D10 |
| Display DC / RS | D6 |
| Display RST | D7 |
| Display LED | D5 |
| Display MOSI | D11 |
| Display SCK | D13 |
| Touch RST | D4 |
| Touch SDA | D20 |
| Touch SCL | D21 |

VCC and GND go as marked on your screen.

## Steps

1. **Wire the screen.** Follow the wiring table.
2. **Download the project.** Press the green **Code** button at the top of the repository, then **Download ZIP**, and unzip it. The code alone won't compile: it needs the `src` folder with the map, drawings, fonts and route.
3. **Install the board.** In the Arduino IDE, open Boards Manager and install **Arduino Mbed OS Giga Boards**. Tested with 4.6.0. There are no libraries to install.
4. **Set your time zone.** Open `SantaTracker.ino` and change `UTC_OFFSET_HOURS` to your winter time: UK 0, Germany 1, New York -5, Los Angeles -8. Whole hours only.
5. **Upload it.** Select **Arduino Giga R1**, pick the port and press Upload.
6. **Check the clock.** Set the date and time on the screen and tap **Done**. Without power it forgets the time, unless you connect a 3 V coin cell: + to the VRTC pin, - to GND. Keep coin cells away from small children.
7. **Tap the map.** You get a fast trip around the world in 4 minutes. Tap again to go back to real time. To change the date and time, tap the clock.

## Settings

At the top of `SantaTracker.ino`:

| Setting | Meaning |
|---|---|
| `UTC_OFFSET_HOURS` | Your winter time zone. Change this one |
| `FAST_TRIP_SECONDS` | Length of the fast trip |
| `BRIGHTNESS` | 0 to 255. At 255 the backlight does not flicker on video |
| `CONNECTOR_RIGHT` | Set to 1 if the picture is upside down |
| `SPI_HZ` | Display speed. Lower it if the screen stays white |
| `SCREEN_BGR` | Set to 0 if red and blue are swapped |
| `SCREEN_INVERT` | Set to 1 if the colors look negative |

## License and credits

The code is under the [MIT License](../LICENSE): use it, change it and share it. It comes with no warranty, so check the wiring before you power it.

These files have their own licenses, with the full texts in [THIRD-PARTY-LICENSES.txt](THIRD-PARTY-LICENSES.txt):

- **Fonts** (`src/fonts.h`): Mountains of Christmas and Fredoka, converted to bitmaps. SIL Open Font License 1.1. Google Fonts also lists Mountains of Christmas under the Apache License 2.0.
- **Map** (`src/map.h`): Natural Earth, public domain, converted from world-atlas (ISC License).

The route was made for this project, with time zones from the public domain tz database.

This is an independent project, not affiliated with Google, NORAD, Arduino or any other Santa tracker.
