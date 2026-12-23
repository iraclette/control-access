# Desk enroller

A small box for giving cards to flats without a phone or computer: enter the PIN, type the
flat, hold the card to it. Built from an ESP32-C3 SuperMini and an RM6300 reader.

![Screens](images/enroller-screens.png)

## Using it

1. PIN, then `#`.
2. Flat number, then `#`. `45` and `045` are the same flat.
3. Hold a card to the reader. Green = added. Keep going with more cards for the same flat.
4. `*` goes back or erases. From an empty flat number it locks the box; it also locks
   itself after 3 minutes.

Amber means the card belongs to another flat: `#` moves it, `*` leaves it. Red means nothing
was changed. A card starts opening doors when the controllers next sync (up to 2 hours).

## Parts

| Part | Notes |
|---|---|
| ESP32-C3 SuperMini | |
| RM6300 (RDM6300) with its coil | runs on 5V |
| 1.54" ST7789 screen, 240x240, SPI, 8 pins | must have a `CS` pin and run on 3.3V |
| 12 push buttons, 6x6 mm, with caps | the taller 9-12 mm kind, to reach through the lid |
| PCF8574 I2C module | reads the 12 buttons over 2 wires |
| Passive piezo buzzer | "passive": it needs a tone. Not a magnetic one, those draw too much for a pin |
| Resistors: 10k, 20k, 100 ohm | |
| Capacitor: 100 uF, 10V or more | between 5V and GND, near the reader |
| LiPo cell, 1000 mAh or a little more, **with protection** | flat pouch, at most 50x34x8 mm |
| TP4056 charger board, USB-C, **with battery protection** (6 pads: B+ B- OUT+ OUT- and two for power) | |
| MT3608 boost board | makes 5V from the battery |
| Slide switch | on/off |
| 2 resistors 100k, for the battery level | |
| Resistor 10k and capacitor 1 uF, for the screen's `RES` | |
| Perfboard, about 5x7 cm | |
| Plastic box, about 100x60x35 mm inside | not metal: the reader can't work through it |

Measure the real parts before buying the box or cutting anything.

## Wiring

Everything shares GND. GPIO 2, 8 and 9 stay empty: they decide how the board starts.

| C3 pin | Goes to |
|---|---|
| 5V | MT3608 `VOUT+`, RM6300 `VCC`, capacitor + |
| 3V3 | screen `VCC`, PCF8574 `VCC` (**not 5V**, its signals would be 5V too) |
| GPIO 0 | battery level, through two resistors (see Battery) |
| GPIO 1 | screen `CS` |
| GPIO 3 | screen `DC` |
| GPIO 7 | screen `SCL`/`CLK` |
| GPIO 10 | screen `SDA`/`MOSI` |
| GPIO 21 | screen `BL` |
| GPIO 5 | PCF8574 `SDA` |
| GPIO 6 | PCF8574 `SCL` |
| GPIO 20 | 100 ohm, then buzzer; buzzer's other leg to GND |
| GPIO 4 | reader signal, through the two resistors below |

The reader's `TX` can be 5V and the C3 only takes 3.3V:

```
RM6300 TX ──[ 10k ]──┬── GPIO 4
                     │
                  [ 20k ]
                     │
                    GND
```

The screen's `RES` gets no pin: 10k from `RES` to 3V3, and 1 uF from `RES` to GND.

Buttons, each one between its row and its column:

| | P4 | P5 | P6 |
|---|---|---|---|
| **P0** | 1 | 2 | 3 |
| **P1** | 4 | 5 | 6 |
| **P2** | 7 | 8 | 9 |
| **P3** | * | 0 | # |

A push button has 4 legs, joined in pairs inside: use two legs that are diagonal.

## Layout

```
  front                    side
 ┌──────────────┐          ┌─┬────────┐
 │  ┌────────┐  │  screen  │ │ C3     │ coil flat against
 │  │        │  │          │ │ reader ▐ the back, behind
 │  └────────┘  │          │ │        ▐ the screen half
 │  [1] [2] [3] │          │ │        │
 │  [4] [5] [6] │  buttons │ │ PCF8574│
 │  [7] [8] [9] │  on the  │ │ buzzer │
 │  [*] [0] [#] │  board   │ │        │
 └──────────────┘          └─┴────────┘
```

Buttons go on the front of the perfboard, 5 holes apart; the modules go behind it. The card
is held to the **back** of the box. Keep the coil as far from the screen, the C3 and any
battery as the box allows (battery behind the buttons, coil behind the screen), since metal shortens its range. Try the range with the parts
taped in place before fixing anything; if it's poor, use a longer box with the coil below
the buttons.

## Building it, one step at a time

Test after each step with `pio device monitor -e desk-enroller`:

Do steps 1-4 on the C3's own USB cable, with the battery parts not connected yet.

1. C3 alone: it prints `DEVICE_ID=...`.
2. Screen: it shows the connecting screen, then the PIN screen.
3. PCF8574 and buttons: it prints `keypad chip: found at 0x..`, and each key beeps.
4. Reader. **Measure the voltage at GPIO 4's end of the resistors first**: about 3.3V, never
   more. A card then prints `card read`.
5. Battery parts, as in the next section.

## Setting it up

1. `esp32/controller/src/desk_enroller/`: copy `secrets.h.example` to `secrets.h` (never
   committed) and fill it in. `TAG_SALT` has to match the door controllers'.
2. `pio run -e desk-enroller -t upload` in `esp32/controller`.
3. In `/staff/dev`: register the printed device ID as type `enroller` **with its building**,
   then press **Set PIN** on its row.

Test against a local backend first. If the box is lost, press **Disable** on its row. It
holds the same `DEVICE_SECRET`, WiFi password and `TAG_SALT` as the controllers, so treat a
lost box like a stolen controller.

## Battery

```
USB-C ─ TP4056 ─ B+/B- ── LiPo
           │
          OUT+ ──[ switch ]── MT3608 VIN+    VOUT+ ── C3 5V
          OUT- ────────────── MT3608 VIN-    VOUT- ── C3 GND

LiPo + (B+) ──[ 100k ]──┬──[ 100k ]── GND
                        └── GPIO 0
```

In this order:

1. **Set the MT3608 to 5.0V before anything is connected to its output.** It can arrive set
   much higher, which would destroy the C3 and the reader. Turn its screw while measuring
   `VOUT` with a multimeter.
2. Check the battery's + and - with the multimeter too: the plug colours aren't standard.
3. Connect the output to the C3 and switch on. The level shows at the top right of the screen.

Rules:

- **Never have the switch on while a cable is in the C3's own USB.** That port is only for
  loading firmware; charging is through the TP4056's port, the only one that needs a hole.
- Most TP4056 boards charge at 1 A. Only use a cell that allows that, or replace the board's
  1.2k `RPROG` resistor with 2.4k for about 0.5 A, which also keeps it cooler in a closed box.
- Don't bend, puncture or press the cell, keep solder points and screws away from it, and
  replace it if it swells. Don't leave the first few charges unattended.

The light dims after 30 seconds on the PIN screen and goes off after 2 minutes; the first
key press only turns it back on. The reader and WiFi keep running, so it should be switched
off after use. Expect something like 3 hours on 1000 mAh: an estimate, to be measured.

## Code

- `esp32/controller/lib/enroller_core`: steps, screens, reader and buttons, no hardware
  (`pio test -e native -f test_enroller`).
- `esp32/controller/src/desk_enroller`: the C3 pins and WiFi.
- `backend/tests/test_enroller_host.py`: the same steps against the real backend code.
