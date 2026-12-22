# Arcade Console

Two games for an Arduino GIGA R1 WiFi with a 4" touchscreen: Sky Hop, where a bird dodges pillars, and UFO Strike, a space shooter.

<img src="images/sky-hop.png" width="260" alt="Sky Hop: a blue bird flies between orange pillars"> <img src="images/ufo-strike.png" width="260" alt="UFO Strike: a spaceship fires at a flying saucer">

## Parts

| Part | What it does |
|---|---|
| Arduino GIGA R1 WiFi | Runs both games and keeps every frame in its SDRAM |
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
| Touch INT | D3 |
| Touch SDA | D20 |
| Touch SCL | D21 |

VCC and GND go as marked on your screen.

## Steps

1. **Wire the screen.** Follow the wiring table.
2. **Download the project.** Press the green **Code** button at the top of the repository, then **Download ZIP**, and unzip it.
3. **Install the board.** In the Arduino IDE, open Boards Manager and install **Arduino Mbed OS Giga Boards**.
4. **Install the library.** Open Library Manager and install **GFX Library for Arduino**.
5. **Upload it.** Open `arcade_console.ino`, select **Arduino Giga R1**, pick the port and press Upload.
6. **Play.** Tap a game to start. In Sky Hop, tap to fly. In UFO Strike, slide your finger to move the ship.

The code compiles with version 4.6.0 of the board and 1.6.9 of the library.

## License and credits

The code is under the [MIT License](../LICENSE): use it, change it and share it. It comes with no warranty, so check the wiring before you power it.

The graphics are drawn by the code itself, with no outside images or sounds.

It uses GFX Library for Arduino by Moon On Our Nation, based on Adafruit GFX (BSD License). You install it separately.

This is an independent project, not affiliated with Arduino.
