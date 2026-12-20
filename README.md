# Switch 2 Ocarina MIDI Controller

A low-latency **BLE MIDI + UART MIDI to Nintendo Switch 2** hardware bridge built on a **Pro Micro nRF52840 (nice!nano)**. Play the Ocarina in *The Legend of Zelda: Ocarina of Time* using any Bluetooth MIDI keyboard (including MPE controllers like the ROLI LUMI Keys) or wired TRS MIDI, and configure everything live over **Web Bluetooth**.

## Features

- **Pure Single-Interface Switch 2 HID:** Strips CDC Serial and enumerates cleanly as a wired HORI Switch gamepad (`VID 0x0F0D` / `PID 0x00C1`).
- **Dual-Role BLE (`7.5 ms` Low Latency):** Connects to your BLE MIDI keyboard as a Central while simultaneously hosting a Web Bluetooth configuration & live-streaming service as a Peripheral.
- **Full 19-Note Chromatic Ocarina Range (B4–F6):** Maps all 19 playable semitones using exact digital **D-Pad Up/Down** (±1 semitone) and **Left Stick Full Up/Down** (±2 semitones), plus octave shifting (`-2` to `+2`).
- **Last-Note Priority & MPE Vibrato:** Holding one key while tapping another cleanly returns to the first key on release. Includes per-channel MPE pitch-bend isolation with adjustable **Vibrato Gain** and **Max Depth** for ROLI LUMI Keys Glide expression.
- **Web Bluetooth Configurator & Live `.mid` Streamer:** Adjust pitch bends, layouts, utility keys, **On Connect** macros, **Pin 017** button macros, and stream `.mid` files directly from Chrome or Edge—all saved to internal flash (`InternalFS`).

---

## Hardware & Wiring

- **Board:** Pro Micro nRF52840 (nice!nano clone)
- **Physical Macro Button (Optional):** Connect a momentary push-button between **Pin `017` (`P0.17`)** and **`GND`** to trigger your custom Pin 017 sequence on demand.
- **Wired UART MIDI Fallback (Optional):** Connect a 3.3V TRS MIDI optoisolator circuit to `RX` (`Serial1`).
- **Cable:** Use a **USB-A to USB-C data cable** plugged into a **Switch 2 Dock USB-A port** (or a USB-C OTG adapter in handheld mode). Direct C-to-C cables often fail role negotiation on Pro Micro clones.

### Onboard Blue LED (`P0.15`) Status
- **Slow 500 ms blink:** Scanning for a BLE MIDI keyboard.
- **Solid ON:** Connected to BLE MIDI keyboard.
- **Quick flicker:** Active MIDI traffic received.

---

## Arduino IDE Setup & Flashing

1. **Install Board Support:**
   - In Arduino IDE, go to **File → Preferences** and add the Adafruit nRF52 Board Manager URL:
     `https://adafruit.github.io/arduino-board-index/package_adafruit_index.json`
   - Open **Boards Manager** and install **Adafruit nRF52 by Adafruit**.
2. **Install Required Libraries:**
   - **Adafruit TinyUSB Library** (Library Manager)
   - **MIDI Library** by Forty Seven Effects (Library Manager)
   - **switch_tinyusb** (Install via ZIP from GitHub)
3. **Select Board:**
   - **Tools → Board → Adafruit nRF52 → Adafruit Feather nRF52840 Express**
4. **Flash the Firmware:**
   - Open `firmware/switch2_ocarina_midi/switch2_ocarina_midi.ino`.
   - **Double-tap `RST` to `GND`** on the Pro Micro to enter bootloader mode.
   - Select the bootloader COM port and click **Upload**.

> **Note for future updates:** Because this firmware disables the USB Serial COM port for Switch 2 compatibility, Arduino IDE cannot auto-reset the board. Always **double-tap `RST` to `GND`** before uploading a new sketch.

---

## Nintendo Switch 2 Setup

1. On the Switch 2, go to **System Settings → Controllers and Sensors** and turn **Pro Controller Wired Communication** to **On**.
2. Open **Controllers → Change Grip/Order** (or plug in while in-game).
3. Plug the Pro Micro into a **Switch 2 Dock USB-A port**.
4. The default **On Connect** sequence automatically runs **L + R → A → D-Pad Left** to register the controller and equip the Ocarina.

---

## Web Bluetooth Configurator & MIDI Player

1. Open the hosted configurator in **Google Chrome** or **Microsoft Edge** (do **not** pair the dongle in Windows Bluetooth Settings first).
   - **GitHub Pages:** [Click here for Bluetooth Configurator](https://josephpauljohnston.github.io/switch2-ocarina-midi/)
   - **Local Server:** Run `py -m http.server 8000` inside the `docs/` folder and open `http://localhost:8000`.
2. Click **Connect BLE** and select **`Switch2-Ocarina-MIDI`**.
3. Adjust any setting live while plugged into the Switch 2 and click **Apply & Save All to Flash**.
4. To play a `.mid` file, load it in the **MIDI File Player** panel, select the melody track, click **Auto-Fit**, and hit **▶ Play**.

---

## Default 19-Note Keyboard Mapping (B4–F6 / MIDI 71–89)

| Key | MIDI | Normal Layout | Left Stick Y | D-Pad |
| :--- | :---: | :---: | :---: | :---: |
| **B4** | 71 | `L` | Full Down (`255`) | **Down** |
| **C5** | 72 | `L` | Full Down (`255`) | — |
| **C#5 / Db5** | 73 | `L` | Center (`128`) | **Down** |
| **D5** | 74 | `L` | Center (`128`) | — |
| **D#5 / Eb5** | 75 | `L` | Center (`128`) | **Up** |
| **E5** | 76 | `L` | Full Up (`0`) | — |
| **F5** | 77 | `R` | Center (`128`) | — |
| **F#5 / Gb5** | 78 | `R` | Center (`128`) | **Up** |
| **G5** | 79 | `R` | Full Up (`0`) | — |
| **G#5 / Ab5** | 80 | `A` | Center (`128`) | **Down** |
| **A5** | 81 | `A` | Center (`128`) | — |
| **A#5 / Bb5** | 82 | `A` | Center (`128`) | **Up** |
| **B5** | 83 | `Y` | Center (`128`) | — |
| **C6** | 84 | `X` | Full Down (`255`) | — |
| **C#6 / Db6** | 85 | `X` | Center (`128`) | **Down** |
| **D6** | 86 | `X` | Center (`128`) | — |
| **D#6 / Eb6** | 87 | `X` | Center (`128`) | **Up** |
| **E6** | 88 | `X` | Full Up (`0`) | — |
| **F6** | 89 | `X` | Full Up (`0`) | **Up** |

### Utility Controls
- **C3 (MIDI 48)** or **Sustain Pedal (CC 64):** D-Pad Left (Equip Ocarina)
- **D3 (MIDI 50):** Hold `L + R` (Manual controller pairing)
- **Pitch Bend / LUMI Key Wiggle:** Left Stick Y vibrato (configurable gain & max depth)

## License

MIT
