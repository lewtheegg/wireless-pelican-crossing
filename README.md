# Wireless Pelican Crossing

A working UK pelican crossing built from three cheap ESP32 relay boards. There is a set of traffic lights, a red/green man and a push-button box with a WAIT panel and beeper. The three boxes talk to each other over the air, so the only wires they need are for power. A phone page lets you watch and control it.

<p align="center"><img src="media/controller-demo.gif" alt="The phone control page running a full crossing: green, WAIT, amber, red, green man, flashing, back to green" width="380"></p>
<p align="center"><em>The phone control page through one full crossing, at real speed.</em></p>

<!-- Real footage of the lights goes here, e.g. media/real-crossing.gif -->

**Try it without any hardware:** open [`simulator/index.html`](simulator/index.html) in a browser. Save the file, or download the repo as a ZIP, then double-click it. It is the controller's own page with a pretend button unit behind it, using the same timings and beeps.

It's good for props, film sets, escape rooms, model villages, road-safety lessons, or just bringing a set of salvaged traffic lights back to life.

> ⚠️ **Not for real roads.** This is a model or prop. Real traffic signals need certified controllers. See [Safety](#safety).

---

## How it works

### Three boxes, one brain

```mermaid
flowchart LR
    phone["📱 Phone<br/>(control page)"]
    button["<b>Button unit</b> (the brain)<br/>push button · WAIT panel · beeper<br/>runs the crossing sequence<br/>hosts the Wi-Fi + web page"]
    lights["<b>Traffic light unit</b><br/>red · amber · green"]
    ped["<b>Pedestrian unit</b><br/>red man · green man"]

    phone <-- "Wi-Fi<br/>Traffic-Light-Control" --> button
    button -- "ESP-NOW broadcast<br/>10× a second" --> lights
    button -- "ESP-NOW broadcast<br/>10× a second" --> ped
```

All three boards run the **same sketch**. Before flashing, you pick which job each board does with one line at the top: traffic light, pedestrian or button.

- **The button unit is the brain.** It reads the push button, runs the crossing sequence, drives the WAIT panel and beeper, and hosts the phone page.
- **The other two just obey.** Ten times a second the button unit broadcasts the full state of every lamp: red, amber, green, red man, green man, WAIT. Each board switches its own relays to match. They ignore messages from anything except a button unit.
- **No pairing, no router.** It uses [ESP-NOW](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/network/esp_now.html), Espressif's direct board-to-board radio, sent as a broadcast. Nothing needs pairing by MAC address, and nothing needs your home Wi-Fi.
- **Self-healing.** Each message holds the whole picture, not just a change. A message lost to interference is corrected by the next one 100 ms later.

### The crossing sequence

```mermaid
stateDiagram-v2
    direction LR
    [*] --> Green
    Green --> Wait: button pressed
    Wait --> Amber: vehicles have had ≥ 6 s of green
    Amber --> AllRed: 3 s
    AllRed --> GreenMan: 1 s
    GreenMan --> Flashing: 6 s
    Flashing --> Green: 6 s

    Green: Vehicles green · red man
    Wait: Vehicles green · red man · WAIT lit
    Amber: Steady amber · red man · WAIT lit
    AllRed: Vehicles red · red man · WAIT lit
    GreenMan: Vehicles red · green man · beeping
    Flashing: Flashing amber · flashing green man
```

| Phase | Traffic light | Man | WAIT | Beeper | How long |
|---|---|---|---|---|---|
| Green | 🟢 green | 🔴 red | off | — | until someone presses |
| Wait | 🟢 green | 🔴 red | **lit** | — | until vehicles have had 6 s of green since the last crossing |
| Amber | 🟠 steady amber | 🔴 red | **lit** | — | 3 s |
| All red | 🔴 red | 🔴 red | **lit** | — | 1 s, so the road is clear before anyone steps out |
| Green man | 🔴 red | 🟢 green | off | **beeps** | 6 s |
| Flashing | 🟠 flashing amber | 🟢 flashing | off | — | 6 s: drivers may go if clear, walkers finish crossing |

The flashing amber and flashing green man run together and flash in step, once a second. That flashing phase is what makes it a *pelican* crossing rather than a puffin or toucan. Every time is a constant near the top of the sketch, so you can change them.

### The beeper

During the steady green man, the button unit plays a 3 kHz tone, 150 ms on and 150 ms off. This is the sound that tells blind and partially sighted people it is safe to cross. The tone is generated live on the ESP32 and sent to a MAX98357A amplifier over I2S, without blocking anything else. The volume is set from the phone page, and 0 turns it off.

### The phone page

The button unit makes its own Wi-Fi network called **Traffic-Light-Control**. When you join it, the control page pops up by itself, the same way hotel Wi-Fi does: the board answers every web address with its own page. If it doesn't pop up, go to `http://192.168.4.1`.

- **AUTO:** watch the live state of every lamp, press **Request Crossing** (it works the same as the real button), and set the sound level.
- **MANUAL:** the sequence stops and you can switch any lamp on or off by tapping it. This is useful for testing your wiring or for posed photos. Switching back to AUTO starts again from vehicles green.

The page checks the board four times a second, so it stays in step with the real lamps.

### The push button

Any push switch works, whether it's **normally open or normally closed**. At power-up the button unit reads the input and treats whatever it sees as "not pressed". Any change from that counts as a press, so you don't need to know which kind of contact you've wired. It has a 30 ms debounce, so a bouncing contact counts as one press. Presses during a crossing are ignored, as on a real crossing.

> Don't hold the button while the button unit powers up, or it will learn "pressed" as normal.

---

## What you need

| Part | Qty | Notes |
|---|---|---|
| ESP32 4-channel relay board | 3 | The common "ESP32 4-Channel Relay Board" (ESP32-RELAY04 type, AC/DC powered), widely sold on eBay and AliExpress. One per unit. |
| MAX98357A I2S amplifier module | 1 | Button unit only |
| Small speaker, 4–8 Ω, about 3 W | 1 | Button unit only |
| Push button | 1 | Normally open or normally closed, either works |
| Traffic light head (red/amber/green) | 1 | Or three lamps/LED modules |
| Red man / green man head | 1 | Or two lamps/LED modules |
| WAIT panel or lamp | 1 | Anything the relay can switch |
| Power for each board, and for the lamps | | See your relay board's rating |
| USB-to-serial adapter (3.3 V) | 1 | Only if your relay board has no USB port, for flashing |

## Wiring

The relay outputs are dry contacts: each relay is a switch in series with that lamp's power. Wire each lamp through a relay's **COM** and **NO** terminals.

**Traffic light unit**

| Relay | GPIO | Lamp |
|---|---|---|
| 1 | 32 | Red |
| 2 | 33 | Amber |
| 3 | 25 | Green |

**Pedestrian unit**

| Relay | GPIO | Lamp |
|---|---|---|
| 1 | 32 | Red man |
| 2 | 33 | Green man |

**Button unit**

| Connection | GPIO | Notes |
|---|---|---|
| Relay 1 | 32 | WAIT panel |
| Push button | 4 | Between GPIO 4 and GND. The internal pull-up is used. |
| MAX98357A BCLK | 27 | |
| MAX98357A LRC | 14 | |
| MAX98357A DIN | 13 | |
| MAX98357A VIN / GND | 5 V / GND | Speaker on the module's + and − |

These GPIOs are right for the ESP32-RELAY04 board this was built on. If your board is different, check its pinout and change the `#define`s near the top of the sketch.

## Setting it up

1. Install the [Arduino IDE](https://www.arduino.cc/en/software) and the **ESP32 board package by Espressif, version 3.x** (Boards Manager → "esp32"). No extra libraries are needed.
2. Open `wireless-pelican-crossing.ino`. Change `AP_PASSWORD` near the top from the default to your own (8 characters or more). Leave it as `""` for an open network.
3. Near the top, uncomment **one** role:
   ```cpp
   // #define BOARD_ROLE UNIT_TRAFFIC_LIGHT
   // #define BOARD_ROLE UNIT_PEDESTRIAN_MAN
    #define BOARD_ROLE UNIT_BUTTON
   ```
4. Board: **ESP32 Dev Module**. Upload.
5. Repeat steps 3–4 for the other two boards, with a different role each time.
6. Power all three. Join the **Traffic-Light-Control** Wi-Fi on your phone, then press the button.

No addresses or pairing to set up: the units find each other.

## Changing it

Everything you're likely to want to change is near the top of the sketch:

| What | Where |
|---|---|
| Phase times | `T_MIN_VEH_GREEN`, `T_VEH_AMBER`, `T_ALL_RED`, `T_GREEN_MAN`, `T_FLASHING_CLEAR` |
| Flash speed | `FLASH_HALF_PERIOD` |
| Beep pitch and rhythm | `BEEP_FREQ_HZ`, `BEEP_ON_MS`, `BEEP_OFF_MS` |
| Loudest volume | `BEEP_AMPLITUDE_MAX` |
| Wi-Fi name, password, channel | `AP_SSID`, `AP_PASSWORD`, `WIFI_CHANNEL` |
| Pins | `RELAY_1`–`RELAY_4`, `INPUT_BUTTON_PIN`, `I2S_*_PIN` |

After changing the sketch, run `python tools/make_simulator.py` to rebuild the simulator. It copies the control page and timings straight out of the sketch, so the simulator always matches.

## Safety

- **Mains voltage.** Many real traffic light heads run on 230 V, and these relay boards can switch it. Mains wiring can kill. If you aren't qualified, use low-voltage LED lamps (12 V or 24 V) instead. If you do use mains, put everything in a closed, earthed enclosure.
- **Props only.** It has no fault monitoring, and the radio link is unencrypted. If the button unit loses power, the other two hold their last state. Never use it to control real traffic or people on a real road.
- **Password.** Change the default Wi-Fi password before you use it anywhere public.

## Files

| Path | What it is |
|---|---|
| `wireless-pelican-crossing.ino` | The whole sketch: all three roles, the phone page and the sequence |
| `simulator/index.html` | Browser simulator, generated from the sketch |
| `tools/make_simulator.py` | Rebuilds the simulator from the sketch |
| `media/` | GIFs for this README |

## Licence

MIT. See [LICENSE](LICENSE).
