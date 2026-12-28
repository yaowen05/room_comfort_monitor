# Room Comfort Monitor

An ESP32 that keeps my room comfortable on its own. It measures how hot the room **feels**, then:

- sets my Wi-Fi ceiling fan to the right speed,
- turns the fan's light on when the room gets dark,
- switches my Mitsubishi air-con on over **infrared** when the fan alone isn't enough,
- switches the air-con off again after an hour,
- serves a dashboard to my phone, and has three buttons on the board, so I can take over by hand at any time,
- and turns everything off with a **double clap** when I leave the room.

It talks to the fan directly over my home network (Tuya local protocol 3.5, which I implemented on the ESP32), so it needs no cloud and no phone app.

**Highlights**
- Encrypted local control of a commercial smart fan (AES-128-GCM + HMAC handshake) on a microcontroller, with no cloud.
- Closed-loop comfort control: heat index, hysteresis, rate limiting, and syncing with changes made from the fan's own app.
- Automation that respects the user: manual overrides from a button or the phone dashboard, which hand control back to the sensors after an hour or with one tap.

<!-- Replace with your own photos and clip -->
<p>
  <img src="docs/dashboard.png" width="260" alt="Phone dashboard">
  <img src="docs/build.jpg" width="360" alt="The finished breadboard">
</p>

▶️ **[30-second demo video]([link])**

---

## Contents

1. [What it does](#what-it-does)
2. [How the system fits together](#how-the-system-fits-together)
3. [Hardware](#hardware)
4. [Wiring](#wiring)
5. [Software setup](#software-setup)
6. [Build it yourself, step by step](#build-it-yourself-step-by-step)
7. [How it works](#how-it-works)
8. [Testing](#testing)
9. [Design choices](#design-choices)
10. [Challenges and how I solved them](#challenges-and-how-i-solved-them)
11. [What I learned](#what-i-learned)
12. [Limitations and future work](#limitations-and-future-work)

---

## What it does

| Feature | How |
| --- | --- |
| Measures temperature and humidity | DHT11 sensor, read once a minute |
| Works out the "feels like" temperature | Heat index from temperature + humidity (humid 30 °C feels hotter than dry 30 °C) |
| Picks a fan speed (0–6) | Temperature bands with **hysteresis**, so the speed doesn't flicker at a boundary |
| Controls the Wi-Fi ceiling fan | Tuya local protocol 3.5 over TCP: encrypted handshake, then encrypted commands |
| Knows what the fan is really doing | Reads the fan's own status messages, so a change made in the Smart Life app is noticed |
| Turns the fan light on when it's dark | Light sensor (LDR) with an on/off gap so the light doesn't switch itself off |
| Turns the air-con on when it's too hot | IR emitter that sends the same 18-byte message as the real remote |
| Limits air-con use | Turns the AC off by itself after 1 hour on |
| Respects the person in the room | A manual change (button or web) puts that output on **MANUAL**, so the automation doesn't undo it a minute later. It goes back to **AUTO** after 1 hour, or with the dashboard's Auto button |
| Three physical buttons | AC on/off, next fan speed (0 → 6 → 0) and fan light on/off |
| Clap switch | A double clap turns the fan, light and AC off and pauses the automation; another double clap starts it again in AUTO |
| Shows the state at a glance | 7-segment display (speed, `A`, `E`, `C`) and two status LEDs |
| Phone dashboard | Web server on the ESP32 with live readings, an AUTO/MANUAL tag on the fan and light, and buttons for the AC, light, fan speed and Auto |
| Recovers by itself | Re-joins Wi-Fi, reconnects and re-handshakes with the fan, keeps the link alive with heartbeats |

### Display symbols

| Shows | Meaning |
| --- | --- |
| `0`–`6` | Fan speed (0 = off) |
| `A` | Too hot for the fan alone: air-con needed |
| `E` | Sensor error (the DHT11 didn't answer) |
| `C` | Connecting to Wi-Fi (at boot) |

### Status LEDs

| LED | On means |
| --- | --- |
| AC LED (GPIO 25) | The ESP32 last told the air-con to turn **on** |
| Wi-Fi/fan LED (GPIO 13) | Something is wrong: no Wi-Fi, can't reach the fan, or the handshake failed |

---

## How the system fits together

```mermaid
flowchart LR
  subgraph Room
    DHT[DHT11<br>temp + humidity]
    LDR[LDR<br>light level]
    BTN[3 buttons<br>AC, fan, light]
    MIC[Sound sensor<br>double clap]
  end

  subgraph ESP32
    LOGIC[Decide<br>fan speed, light, AC]
    WEB[Web server<br>port 80]
  end

  DHT --> LOGIC
  LDR --> LOGIC
  BTN --> LOGIC
  MIC --> LOGIC

  LOGIC -- "Tuya 3.5 over TCP<br>(encrypted, port 6668)" --> FAN[Wi-Fi ceiling fan<br>speed + light]
  FAN -- status messages --> LOGIC
  LOGIC -- "infrared<br>(18-byte message)" --> AC[Mitsubishi air-con]
  LOGIC --> DISP[7-segment display<br>+ LEDs]
  PHONE[Phone browser] <-- "HTTP on home Wi-Fi" --> WEB
  WEB <--> LOGIC
```

Everything stays on the home network. The only internet traffic is a time request to `pool.ntp.org`, because every Tuya command must carry a real timestamp.

---

## Hardware

| Part | Qty | Notes |
| --- | --- | --- |
| ESP32 DevKitC, 38-pin | 1 | Mine has a CP2102 USB chip (needs the Silicon Labs CP210x driver on Windows) |
| DHT11 module (3-pin) | 1 | Module version has the pull-up resistor built in |
| LDR light module, HW-486 | 1 | Use the analog output (AO / S) |
| 5161AS 7-segment display | 1 | Common cathode, single digit |
| 220 Ω resistors | 8 | One per segment (a–g and dp) |
| IR emitter module, HW-489 | 1 | Points at the air-con |
| IR receiver module, HW-477 (VS1838B) | 1 | Only needed once, to record your remote's message |
| Sound sensor module, KY-037 / KY-038 | 1 | Digital output (DO) for the clap switch; has its own sensitivity pot |
| Push buttons | 3 | AC on/off, fan speed, fan light |
| LEDs + 220 Ω resistors | 2 | AC LED and Wi-Fi/fan LED |
| Breadboard and jumper wires | – | |
| Tuya / Smart Life Wi-Fi fan | 1 | Any Tuya device works the same way; mine is a ceiling fan with a light |
| Air-con with an IR remote | 1 | Mine is Mitsubishi Electric; IRremoteESP8266 supports many brands |

---

## Wiring

<!-- docs/wiring.png still shows the old pins: add it back here once it's redrawn -->

| Part | Part pin | ESP32 pin |
| --- | --- | --- |
| DHT11 | S / DATA | GPIO 32 |
| LDR module (HW-486) | S / AO | GPIO 34 |
| AC button | one leg | GPIO 26 (other leg to GND; internal pull-up) |
| Fan button | one leg | GPIO 27 (other leg to GND; internal pull-up) |
| Light button | one leg | GPIO 14 (other leg to GND; internal pull-up) |
| AC LED | + (through 220 Ω) | GPIO 25 |
| Wi-Fi/fan LED | + (through 220 Ω) | GPIO 13 |
| IR emitter (HW-489) | S | GPIO 33 |
| Sound sensor (KY-037/038) | DO | GPIO 35 (input-only pin; the module drives it, so no pull-up) |
| 7-segment a, b, c, d | through 220 Ω each | GPIO 18, 5, 17, 22 |
| 7-segment e, f, g, dp | through 220 Ω each | GPIO 23, 19, 21, 16 |
| 7-segment common (pins 3 and 8) | – | GND |
| All modules | VCC / + | 3V3 |
| All modules | GND / − | GND |

**Why these pins:**

- **The LDR is on GPIO 34 because it's on ADC1.** The ESP32's second ADC (ADC2) is shared with the Wi-Fi radio, so `analogRead()` on an ADC2 pin stops working once Wi-Fi is on. GPIO 32–39 are all ADC1.
- **GPIO 34–39 can only be inputs.** That makes them good for sensors and useless for LEDs.
- **I avoided GPIO 0, 2, 12 and 15.** They're "strapping" pins that decide how the chip boots. GPIO 12 is the worst: if it's held high at boot, the flash voltage is set wrong. (I first put the Wi-Fi LED on 12 and moved it to 13 for this reason.) GPIO 5 is also a strapping pin, but it's fine as an output (a display segment). It may flicker at boot.
- **I avoided GPIO 6–11 and 1/3.** 6–11 are wired to the onboard flash, and 1/3 are the USB serial port.
- **Power the modules from 3V3, not 5 V.** The LDR module's output can rise to its supply voltage, and more than 3.3 V on an input pin can damage the ESP32.

---

## Software setup

### Tools

- [VS Code](https://code.visualstudio.com/) with the [PlatformIO](https://platformio.org/) extension
- Python 3, only for the one-time `tinytuya` step that gets the fan's key

### Project layout

```
room-monitor/
├── platformio.ini
├── include/
│   ├── secret.h          ← your Wi-Fi + fan secrets (git-ignored, NOT in the repo)
│   ├── secret.example.h  ← copy this to secret.h
│   ├── page_head.h       ← the dashboard's fixed HTML + CSS
│   └── Button.h          ← debounced push button class
└── src/
    ├── main.cpp          ← the whole program, in 13 labelled sections
    ├── TuyaFan.h         ← Tuya 3.5 local protocol for the ESP32
    └── TuyaFan.cpp
```

### `platformio.ini`

```ini
[env:esp32dev]
platform = espressif32
board = esp32dev
framework = arduino
monitor_speed = 115200
lib_deps =
    adafruit/DHT sensor library
    adafruit/Adafruit Unified Sensor
    bblanchon/ArduinoJson@^7
    crankyoldgit/IRremoteESP8266@^2.9.0
```

IRremoteESP8266 must be **2.9.0 or newer**, because that's the first version that builds on the ESP32 Arduino core 3.x. The code uses `NetworkClient`, which is also a core 3.x name; on older cores use `WiFiClient` instead.

### `secret.h`

```cpp
#pragma once
#define WIFI_SSID     "your-wifi-name"
#define WIFI_PASS     "your-wifi-password"
#define FAN_DEV_ID    "your-device-id"       // from tinytuya (step 2 below)
#define FAN_LOCAL_KEY "your-16-char-key"     // from tinytuya, treat it like a password
const IPAddress fanIP(192, 168, 1, 50);      // your fan's IP (reserve it in the router)
```

> **Keep `secret.h` out of Git.** The local key lets anyone on your network control the device. Add `include/secret.h` to `.gitignore` before your first commit:
> ```
> .pio/
> .vscode/
> include/secret.h
> ```
> If it was committed once already, `git rm --cached include/secret.h` stops tracking it.

---

## Build it yourself, step by step

Build in stages. If a stage breaks, the bug is in what you just added.

### Step 1: sensors and display (no Wi-Fi)

1. Wire the DHT11, the LDR and the 7-segment display.
2. Flash the test sketches in `tests/`: `step1_dht` prints the temperature and humidity to the Serial Monitor (115200 baud), and `display_test` counts through the digits on the display. Add `Serial.println(analogRead(34))` to check the LDR. <!-- copy steps/step1_dht and steps/display_test into tests/ in the repo -->
3. Check:
   - Breathe on the DHT11: humidity should jump.
   - Cover the LDR: on the HW-486 the reading goes **up** when it's darker.
   - Every digit looks right. If two digits are swapped (for example 4 and 6), your `SEG_PINS` order doesn't match your wiring.

### Step 2: get your fan's local key

Tuya devices only accept commands encrypted with a per-device **local key**. You get it once, from Tuya's developer cloud:

1. Create a free account on [iot.tuya.com](https://iot.tuya.com), create a Cloud project, and link your Smart Life app account to it (scan the QR code in the project's Devices tab).
2. On your laptop: `pip install tinytuya`, then `python -m tinytuya wizard`. Give it the project's Access ID and Secret, and pick the **data center** your Tuya project uses (it's shown in the project's settings).
3. It writes `devices.json` with each device's **id**, **key** and **version**. Copy the id and key into `secret.h`.
4. Run `python -m tinytuya scan` to find the fan's **IP** and **protocol version**. This project needs **3.5**. Use tinytuya's status output to learn the data points (DPs). Mine are:

   | DP | Meaning | Type |
   | --- | --- | --- |
   | 1 | Fan power | bool |
   | 3 | Speed | int 1–6 |
   | 15 | Light | bool |

   Yours may differ. Check them and change the numbers in `updateFan()`, `updateFanStatus()` and `setLight()`.
5. In your router, **reserve that IP** for the fan (DHCP reservation), so it doesn't change after a power cut.
6. Close any laptop script that is connected to the fan before you run the ESP32. The fan may only accept one local connection at a time.

### Step 3: record your air-con's IR message

1. Wire the IR receiver to an input pin (I used GPIO 35).
2. Flash the `IRrecvDumpV2` example from IRremoteESP8266. **Change its `kRecvPin`**: the default is 14, which may clash with your wiring.
3. Point the real remote at it and press power. The Serial Monitor names the protocol (mine: `MITSUBISHI_AC`) and decodes every setting (mode, temperature, fan, vanes).
4. If the protocol is one the library knows, use its class (for me, `IRMitsubishiAC`) and set each setting by name in `setup()`. **Set them all explicitly.** The library's defaults are not your remote's (Mitsubishi's default is Heat at 22 °C).
5. Remove the receiver and wire the IR emitter. Test from where the board will live: IR needs a fairly clear line of sight. If the range is too short, drive the IR LED through an NPN transistor for more current.

**Different AC brand?** IRremoteESP8266 supports dozens of brands, each with its own class (for example `IRDaikinESP`, `IRPanasonicAc`). The dump in step 3 tells you which one. Swap the `#include`, the class in section 3 and the settings in `setup()`. The rest of the code only calls `on()`, `off()` and `send()`.

### Step 4: flash the full program

1. Copy `secret.example.h` to `secret.h` and fill it in.
2. Build and upload. In the Serial Monitor you should see:
   ```
   Connected to WiFi
   IP address: 192.168.x.x
   Connected to fan
   Handshake OK
   Fan status: on=1 speed=3 -> fanActualSpeed=3 lightOn=0
   ```
3. Open `http://<that IP>` on a phone connected to the **same Wi-Fi**.
4. **Reserve the ESP32's IP in the router too**, like the fan's, so the dashboard address doesn't change after a restart.
5. The ESP32 only sees **2.4 GHz** networks.

### Step 5: tune it to your room

All tunable values are in section 2 of `main.cpp` (Settings) and in `fan_speed()`:

| Setting | Default | What it does |
| --- | --- | --- |
| Speed bands in `fan_speed()` | ≤25 °C → 0, ≤27 → 2, ≤30 → 4, ≤33 → 6, >34 → A | Feels-like temperature for each fan speed |
| `lightUpperThreshold` | 1500 | LDR reading above which the fan light turns on (darker = higher) |
| `lightLowerThreshold` | 500 | LDR reading below which it turns off |
| `oneMinute` | 60 000 ms | How often the sensors are read and decisions made |
| `tenMin` | 600 000 ms | After the AC turns on, the fan stays at 2 for this long |
| `oneHour` | 3 600 000 ms | AC auto-off, and how long a manual override lasts |
| `clapLockout` | 50 ms | After a clap, the sensor must be quiet this long before the next clap counts |
| `doubleClapMin` / `doubleClapMax` | 200 / 1000 ms | Allowed gap between the two claps of a double clap |
| Sound module pot | – | Hardware sensitivity: turn it until talking doesn't light the DO LED but a clap does |
| `wifiAndFanCheckInterval` | 15 000 ms | Wi-Fi check + fan heartbeat |
| AC settings in `setup()` | Cool, 26 °C, fan 3, fixed vanes | What the AC is set to every time it's turned on |

**Tuning the light:** at dusk, note the LDR reading when the room *feels* too dark. That's your ON threshold. Set OFF well below it, then check the reading with the fan light on, so the light can't switch itself back off.

### Running it without a fan or air-con

Each part degrades on its own:
- **No Tuya fan:** the Wi-Fi/fan LED stays on and the fan commands are skipped. The sensors, display, AC and dashboard still work.
- **No AC:** leave the IR emitter off. The `A` symbol and the AC LED still show when the AC *would* be on.

### Troubleshooting

| You see | Likely cause |
| --- | --- |
| `E` on the display | DHT11 data wire not on GPIO 32, or VCC/GND swapped |
| `Failed to connect to fan` | Wrong `fanIP`, fan on a different network, or another program connected to it |
| `Handshake failed` | Wrong local key (it changes if you re-pair the fan in the app), or the fan isn't protocol 3.5 |
| Fan obeys, then stops after ~40 s | No heartbeat: the fan hangs up on a silent connection |
| LDR always reads 0 with Wi-Fi on | Sensor on an ADC2 pin; move it to 32–39 |
| AC ignores the IR | Out of range or angle; or the settings in `setup()` don't match what the AC accepts |
| Page won't load | Phone on a different network (mobile data, guest Wi-Fi), or the ESP32 got a new IP (reserve it in the router) |
| A button does nothing | `begin()` not called in `setup()`, so the pin has no pull-up and floats. Or the system is off by clap: double clap to turn it back on |
| Sound module LED always on | Pot set too sensitive. It's a multi-turn pot: keep turning until the LED goes off in a quiet room |
| Random "Clapped twice!" | Sensor too sensitive, or near the fan's airflow, or the fan's beep counting as a clap |

---

## How it works

### The main loop

`loop()` never blocks, so the button and the web page always respond. Each pass does four things:

| Step | How often | What it does |
| --- | --- | --- |
| Web | Every pass | Answers the phone |
| **A** connection | Every 15 s | Re-joins Wi-Fi if needed; reconnects + handshakes with the fan if the link dropped; otherwise sends a heartbeat |
| **B** listen | Every pass | Reads any message from the fan (non-blocking) and updates the known fan state |
| Clap | Every pass | Counts claps; a double clap turns the system off or on. **While off, the loop stops here** |
| **C** buttons | Every pass | Checks the three buttons (debounced, one event per press) |
| **D** timers | Every pass | AC off after 1 hour on; fan and light overrides end after 1 hour |
| **E** decide | Every 60 s, or straight after a button press | Reads the sensors, picks the speed, handles the AC and light, sends changes, updates the display |

The connection steps come before the clap check on purpose: while the system is off, the fan link still gets its heartbeat, so it's ready the moment you clap it back on.

Timing uses `millis()` differences everywhere, never `delay()` (apart from the 1 s steps while waiting for Wi-Fi at boot).

### Choosing the fan speed (hysteresis)

The fan uses even speeds 0, 2, 4 and 6, plus `A` for the air-con. Between each band there is a 1 °C **gap** where the speed stays as it was:

```
feels like (°C):  ≤25 | 25–26 | ≤27 | 27–28 | ≤30 | 30–31 | ≤33 | 33–34 | >34
speed:              0 |  keep |  2  |  keep |  4  |  keep |  6  |  keep |  A
```

Without the gaps, a room sitting at 27.0 °C would make the fan jump between 2 and 4 on every reading as the sensor wobbles by 0.1 °C. "Keep" only holds the old speed if it's one of the two neighbours. If the room jumps straight into a gap from further away, it takes the higher speed. The exception is 33–34 °C, which picks 6, so the AC only switches on once the room is clearly above 34 °C.

### Talking to the fan (Tuya 3.5)

There was no ESP32 library for protocol 3.5, so `TuyaFan` implements it with the ESP32's built-in **mbedTLS**:

1. **Connect:** open TCP to the fan on port 6668.
2. **Handshake** (session key):
   - The ESP32 sends a random 16-byte number (nonce), encrypted with the local key.
   - The fan replies with its own nonce, plus an **HMAC-SHA256** of ours. That proves the fan knows the key.
   - The ESP32 sends back an HMAC of the fan's nonce. That proves the ESP32 knows it too.
   - Both sides mix the two nonces (XOR) and encrypt the result with the local key to get the same **session key**. The key is never sent.
3. **Messages:** every frame is `6699 … 9966`, encrypted with **AES-128-GCM** under the session key. The header is "additional authenticated data": not secret, but any change to it makes the fan reject the frame.
4. **Keep-alive:** the fan drops a silent connection after about 30–40 s, so the ESP32 sends a heartbeat every 15 s.

The message types this project uses:

| cmd | Direction | Meaning |
| --- | --- | --- |
| 13 | → fan | Set data points (`{"1":true}`, `{"3":4}`, `{"15":true}`) |
| 16 | → fan, then reply | Ask for the full status (sent after every handshake) |
| 8 | ← fan | Status report: sent whenever something changes, even from the phone app |
| 9 | ↔ | Heartbeat |

### Knowing what the fan is really doing

The fan can be changed from the Smart Life app or its wall remote, so the ESP32 doesn't just trust what it last sent. It tracks:

| Variable | Meaning |
| --- | --- |
| `fanOn` | DP 1, as last reported by the fan |
| `fanDpSpeed` | DP 3, the speed the fan remembers (kept even while it's off) |
| `fanActualSpeed` | What the fan is really doing: `fanOn ? fanDpSpeed : 0` |
| `lightOn` | DP 15 |

A status message may contain only the DPs that changed, so `updateFanStatus()` updates only what's present. Every decision then compares the wanted speed with `fanActualSpeed`, and sends only when they differ. This also gives a **retry for free**: if a send fails (for example during a Wi-Fi drop), `fanActualSpeed` doesn't change, so the next decision tries again.

**One beep, not two:** the fan beeps for every command. DP 1 (power) is only sent when the fan is actually off, so a speed change is a single command.

### The buttons

The buttons share one small class, `Button` (in `include/Button.h`). Each object keeps its own pin and debounce state, so the three buttons don't need three copies of the same code:

```cpp
Button acBtn(26), fanBtn(27), lightBtn(14);   // section 3
acBtn.begin();                                // setup(): INPUT_PULLUP
if (fanBtn.pressed()) { ... }                 // loop(): true once per press
```

`pressed()` only returns true when the reading has been stable for the debounce time and changed from released to pressed, so holding a button down counts as one press.

| Button | Does |
| --- | --- |
| AC | AC on/off. A manual OFF blocks auto-on (see below) |
| Fan | Next speed: 0 → 1 → … → 6 → 0. Sets the fan to MANUAL |
| Light | Fan light on/off. Sets the light to MANUAL |

The fan and light buttons do the same thing as the matching web buttons, and only set the override if the command reached the fan.

### The clap switch

A KY-037/038 sound module gives a digital HIGH on DO whenever the sound is louder than the level set by its potentiometer. One clap is not one HIGH: it's a burst of HIGHs over a few milliseconds, plus echoes. So the code works in two layers:

1. **Catch it with an interrupt.** A clap's HIGH lasts only a few milliseconds. Polling `digitalRead()` in the loop missed claps that landed while the loop was busy (a DHT read takes ~25 ms, fan sends and handshakes longer). So the pin has an interrupt on the rising edge: the chip runs the tiny function `onClap()` the instant DO goes HIGH, whatever the loop is doing. `onClap()` only leaves a note (`clapFlag` + `clapTime`); `checkClap()` in the loop does the slow work. The shared variables are `volatile`, so the loop always reads the value the interrupt wrote, not a stale copy in a register.
2. **One clap = one event (lockout).** `onClap()` runs on every edge of the burst, but only records a clap if the sensor has been quiet for `clapLockout` (50 ms). Every edge restarts that quiet period, so the whole burst counts once. Unlike the button debounce, it acts on the **first** edge, so the clap's time is accurate.
3. **Two claps = a double clap.** `checkClap()` compares the gap to the previous clap. A gap between 200 and 1000 ms is a double clap. Anything else just becomes the first clap of a new pair. The minimum gap rejects one loud bang that rings for a while.

| Double clap while… | What happens |
| --- | --- |
| System on | `systemOff()`: fan light off, fan to 0, AC off. Buttons, timers and automation pause |
| System off | All overrides cleared (`fanOverwrite`, `lightOverwrite`, `ACOverwrite`), `firstRead` set, so the sensors decide straight away in AUTO |

While the system is off, the dashboard still works, so the phone can still switch things by hand.

### The air-con

IR is **one-way**: the AC never confirms anything. `ACOn` is therefore "what I last told the AC", and the AC LED shows it.

- **Auto-on:** when the speed would be `A` (feels like >34 °C), the ESP32 turns the AC on and drops the fan to 2 for 10 minutes. That stops the fan blasting while the AC cools the room.
- **Auto-off after 1 hour:** when the AC has been on for an hour, the ESP32 turns it off. This keeps the electricity bill down. In my room, the temperature never rises fast enough for the AC to come straight back on.
- **Turning the AC on hands the fan back to AUTO**, so it can drop to speed 2 while the AC cools the room.
- **Every message is the whole state:** a Mitsubishi message carries power, mode, temperature, fan and vanes together (18 bytes, sent twice, with a checksum in the last byte). So the ESP32 sets all of them in `setup()`, and "on" or "off" just flips the power bit.

### Manual overrides

Automation that fights you is worse than none. Each output has an override flag:

| Flag | Set by | Effect |
| --- | --- | --- |
| Flag | Set by | Effect | Cleared by |
| --- | --- | --- | --- |
| `ACOverwrite` | Turning the AC **off** by hand (button or web) | Auto-on is blocked | The room cooling below the `A` band, or turning the AC on by hand |
| `fanOverwrite` | A web speed button or the fan button | The sensor stops changing the speed | 1 hour passing, the dashboard's **Auto** button, or the AC turning on |
| `lightOverwrite` | The web light buttons or the light button | The LDR stops switching the light | 1 hour passing, or the dashboard's **Auto** button |

Each timed override stores `millis()` when it was set, and the loop clears it once `millis() - start >= oneHour`. The check runs on every pass, before the once-a-minute block, so it isn't skipped. Pressing **Auto** also sets `firstRead`, so the sensors take over straight away instead of up to a minute later.

The dashboard shows an **AUTO** or **MANUAL** tag on the fan and light cards. The Auto button under each row of controls is green while that output is already on AUTO.

### The dashboard

The ESP32 runs `WebServer` on port 80:

| Address | Does |
| --- | --- |
| `/` | The dashboard: temperature, humidity, fan speed, light and AC state |
| `/onAC`, `/offAC` | Turn the AC on / off (sets the override like the button) |
| `/onLight`, `/offLight` | Fan light on / off |
| `/fan?speed=N` | Set the fan to speed N (0–6). Anything else (missing, `7`, `abc`) is ignored |
| `/autoFan`, `/autoLight` | Clear that override and let the sensors decide again |

Each button is a link. The handler does the action, then replies with a **303 redirect** back to `/`. That's why refreshing the page never repeats the action. The page reloads every 2 s, so a press of the physical button shows up quickly.

`/fan` uses one handler for all seven speeds and reads the number with `server.arg("speed")`. It checks the argument is a single character from `'0'` to `'6'` before using it, because `toInt()` turns a missing or garbled value into 0, which would switch the fan off.

The fixed HTML and CSS live in `page_head.h` as a raw string literal (`R"rawliteral( … )rawliteral"`), so it can be written as normal HTML without escaping quotes. `page()` adds the live values, and a small `card()` helper builds each reading's box.

## Testing

| What | How it was tested |
| --- | --- |
| Tuya 3.5 handshake and framing | On a PC first, against a simulated fan built from tinytuya's own encryption code. Then on the real fan from the ESP32 |
| Fan control | Off to on, speed changes, off again, a single beep per change, and a speed changed in the Smart Life app being noticed |
| Buttons and dashboard | Every button and web control on the real board, the AUTO/MANUAL tags, and the Auto buttons handing control back |
| Clap switch | Printed every detected clap and the gap; found missed second claps under load, fixed with an interrupt, then 10 double claps in a row |
| Connection recovery | Measured the fan's idle timeout (~40 s), then left it running with heartbeats; reconnect after the fan's line drops |
| Hysteresis | Walked the temperature across each boundary and checked the speed only changes once |
| LDR | Readings in daylight, lamp light and darkness, then thresholds tuned at dusk with the fan light on |
| IR | Captured the remote with a receiver, replayed the raw message, then sent it with the library class from the final position |
| Code | Each feature built as a small step sketch first (`steps/`), then merged |

The final program was flashed and tested on the real fan, air-con, buttons and clap switch on 27–28 Dec 2026.

<!-- Add a long-run result here once you have one, e.g. "ran for N days without a reset" -->

---

## Design choices

| Choice | Why | Alternative I rejected |
| --- | --- | --- |
| **Local control** of the fan instead of the Tuya cloud API | Works without internet, no API quota, faster, and nothing leaves my network | Cloud API: easier, but depends on Tuya's servers and a developer subscription |
| **Implement Tuya 3.5 on the ESP32** | No ESP32 library supported 3.5, and the fan can't be downgraded | A laptop or Raspberry Pi running tinytuya as a bridge: works, but adds a second computer that must always be on |
| **"Feels like" (heat index)** instead of raw temperature | In Singapore humidity matters as much as temperature: 30 °C at 80 % humidity feels like about 38 °C | Raw temperature: simpler, but the fan would be too slow on humid days |
| **Hysteresis gap bands** | Stops the speed flickering at a boundary | Averaging readings, or "N readings in a row": both slower to react, and they still flicker eventually |
| **Decide once a minute** | Room temperature changes slowly, and each fan command beeps | Every 2 s: no comfort gain, lots of beeping |
| **Track the fan's real state** from its status messages | The fan can also be changed from the app; the ESP32 shouldn't assume | Remember only what was sent: breaks the first time someone uses the app |
| **Send only on change, update state only on success** | Fewer beeps, and failed sends retry automatically | Send every minute: beeps every minute |
| **Fixed AC vanes** (Low / Middle) | I don't like the swing; the IR message must carry the vanes anyway | Library defaults: Heat at 22 °C with auto vanes, which is wrong for this room |
| **Override flags** | A person's choice should win over the sensor | Ignore the user: the automation would undo every change within a minute |
| **Overrides end after 1 hour, or with Auto** | A manual choice shouldn't last forever: I forget, and the room changes | Clear on the next reading (too soon), or never (the automation is switched off for good) |
| **AC off after 1 hour** | Saves power; the room stays cool long enough for the fan to carry on | Off when the room has cooled: the DHT11 is too rough to trust for that |
| **A separate button for each output** | One press, one meaning, easy to explain to anyone in the room | Double-click on the AC button: fewer pins, but timing-based and easy to trigger by mistake |
| **A `Button` class** | Three buttons share one debounce logic with their own state | Copy the debounce code three times: three places for the same bug |
| **Double clap, not single** | A single loud noise (a door, a dropped book) is common; two sharp sounds 0.2–1 s apart are rare | Single clap: far too many false triggers |
| **Interrupt for the clap, polling for the buttons** | A clap is a few-ms pulse that polling misses; a button press lasts 100+ ms, so polling is enough and simpler | Interrupts everywhere: more shared `volatile` state for no gain |
| **Clap = everything off + pause** | Leaving the room should be one gesture, and coming back should start fresh in AUTO | Toggle each output separately: needs a clap "language" nobody remembers |
| **Non-blocking loop with `millis()`** | The button, web page and fan messages stay responsive | `delay()`: simpler, but presses and fan replies would be missed |
| **Secrets in a git-ignored header** | The repo can be public without leaking the Wi-Fi password or the fan key | Hard-coded: one `git push` away from a leak |
| **Code in 13 labelled sections** | Someone new can find "where the fan speed is decided" in seconds | One long file in no order |

---

## Challenges and how I solved them

**1. Two digits were swapped on the display (4 showed as 6).**
I wrote a test that lit each segment one at a time and found my `SEG_PINS` order didn't match the wiring. Lesson: test the hardware mapping on its own before building on top of it.

**2. The fan's protocol was 3.5, and nothing on the ESP32 spoke it.**
I first confirmed the protocol from my laptop with tinytuya, which let me check the key, the DPs and the version without touching the ESP32. I then implemented the handshake and AES-GCM framing with mbedTLS, and tested it on a PC against a simulated fan built from tinytuya's own crypto code, before trying the real fan.

**3. The fan hung up after about 40 seconds.**
I measured when the connection dropped (around 30–40 s of silence), then added a heartbeat every 15 s. I also added a check that reconnects and re-handshakes whenever the link is gone.

**4. The speed flickered at band boundaries.**
A room at 27 °C wobbled between speeds 2 and 4. I added a 1 °C gap band between each speed where the previous speed is kept.

**5. The fan wouldn't turn on from off.**
I was updating `previousFanSpeed` *before* calling `updateFan()`, so the "has it changed?" check never fired. I split the two jobs: one variable is "what I decided" (for hysteresis and the display), and one is "what the fan is doing" (for sending).

**6. Every speed change beeped twice.**
I was sending power-on (DP 1) with every speed change. Now DP 1 is only sent when the fan is actually off.

**7. The ESP32 didn't know about changes made in the phone app.**
I parse the fan's status messages (cmd 8 and the reply to a status request, cmd 16) with ArduinoJson, keep `fanOn` and `fanDpSpeed` separately, and work out `fanActualSpeed` from them.

**8. Calibrating the light sensor.**
I tried mapping LDR readings to lux with a phone light-meter app, but the readings were inconsistent between lamp light and daylight. Phone lux apps can be off by 60 % or more. I switched to tuning by feel: note the reading at dusk when the room feels too dark. I also made the on/off gap wide, because the fan's own light brightens the room and could otherwise switch itself off.

**9. Recording the air-con remote.**
The `IRrecvDumpV2` example's default pin clashed with my wiring, so I moved the receiver to GPIO 35. The dump showed the message is sent twice, about 17 ms apart, and both copies were identical. Using the library's class instead of replaying raw bytes means I can change any setting by name.

**10. The automation fought the user.**
If I turned the AC off on a hot day, the next reading turned it straight back on. I added override flags, so a manual action wins until conditions change.

**11. Deciding when an override should end.**
An override that never ends switches the automation off for good; one that ends on the next reading is useless. I settled on 1 hour, plus an Auto button. Two bugs came up on the way: the timer check sat after the loop's once-a-minute early `return`, so it was skipped most of the time; and a fan override stopped the fan from dropping to 2 when the AC came on. I moved the timer checks up, and turning the AC on now clears the fan override.

**12. The new buttons did nothing.**
I had written a `Button` class but never called `begin()`, so the pins had no pull-up and just floated. Lesson: a class that sets up hardware still needs to be told when to do it (in `setup()`, not in the constructor, which runs before the board is ready).

**13. A garbled web request turned the fan off.**
`server.arg("speed").toInt()` returns 0 for a missing or non-numeric value, and 0 means "fan off". I now check that the argument is exactly one character from `'0'` to `'6'`.


**14. The clap switch: one clap printed many times, and the fan came back at 0.**
The sound module's LED stayed on until I found its pot is a multi-turn trimmer. Then each clap gave a burst of readings, so I added a lockout after the first edge. Next, the second clap was often missed: the module's LED flashed, but the program printed only one "Clapped". The loop was busy (DHT read, fan messages) during the few milliseconds the pin was HIGH. I moved the detection into an interrupt (`attachInterrupt`, `IRAM_ATTR`, `volatile` variables), and it now catches every clap. After a clap-off and clap-on, the fan sometimes stayed at 0 for a minute: `systemOff()` turned the fan off but didn't update `fanActualSpeed`, so the next decision thought the fan was still at the old speed and sent nothing. Pausing the whole loop while "off" also let the fan connection time out, so I moved the clap check after the connection upkeep.
---

## What I learned

- **Embedded C++:** a non-blocking loop with `millis()`, debouncing, interrupts (ISRs, `volatile`, `IRAM_ATTR`), state machines, writing my own class (`Button`: constructor initializer lists, public vs private) and using others (`TuyaFan`, `IRMitsubishiAC`), pass-by-reference, lambdas, raw string literals
- **ESP32 hardware:** ADC1 vs ADC2, input-only pins, strapping pins, 3.3 V logic
- **Networking:** Wi-Fi reconnects, TCP sockets, keep-alives, NTP time, an HTTP server with routes, query arguments and redirects
- **Applied cryptography:** nonces, HMAC-SHA256, AES-128-GCM, authenticated headers, session-key derivation
- **Protocols:** reverse-engineered device data points (Tuya DPs), JSON parsing, IR protocols and checksums
- **Control:** hysteresis, rate limiting, and syncing to a device that can be changed from elsewhere
- **Web:** HTML and CSS (grid, cards), building pages on a microcontroller
- **Engineering habits:** build one part at a time, test against a simulation first, keep secrets out of Git, log issues and fix them one by one

---

## Limitations and future work

- **IR is one-way.** If someone uses the real AC remote, the ESP32 doesn't know. An AC current sensor or a temperature sensor on the vent could confirm it.
- **The AC auto-off is a fixed 1 hour.** It doesn't check whether the room has cooled.
- **The ESP32's address depends on the router.** It needs a DHCP reservation; mDNS (`http://roommonitor.local`) would remove that step.
- **The clap switch can false-trigger** in a noisy room. It's tuned by the module's pot and the timing window; ignoring the sensor for ~2 s after each double clap (so the fan's own beep can't count) would make it sturdier.
- **The dashboard doesn't show whether the system is off by clap** yet.
- **The page reloads every 2 s.** Switching to JavaScript `fetch()` of a JSON endpoint would update it without the flicker.
- **The DHT11 is only accurate to about ±2 °C.** A DHT22, SHT31 or BME280 would be better.
- **No history.** Logging readings would allow a daily graph, and the next project (a plant waterer) will log to Google Sheets.
- **OTA updates** would let me flash it without unplugging it.

---

## Acknowledgements

- [tinytuya](https://github.com/jasonacox/tinytuya): for getting the local key and as the reference for the 3.5 protocol
- [IRremoteESP8266](https://github.com/crankyoldgit/IRremoteESP8266): IR decoding and the Mitsubishi AC class
- [ArduinoJson](https://arduinojson.org/), [Adafruit DHT library](https://github.com/adafruit/DHT-sensor-library)
- The `TuyaFan` library and the code formatting were written with help from an AI assistant (Claude). I designed the system, wrote the control logic, and debugged and tested everything on the hardware.
