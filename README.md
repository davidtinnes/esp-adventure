# Sibylline — ESP32 CYD Narrative Survival Adventure

A 4-act, **130-scene** dark-fantasy survival adventure game built for the **ESP32-2432S028R ("Cheap Yellow Display" / CYD)**, loosely inspired by Mary Shelley's *The Last Man* (1826). Features **30 bespoke 16-bit pixel-art locations**, hardware-RNG risk/reward encounters, permadeath with NVS auto-save, a non-blocking 80's retro chiptune audio engine, and a custom 3D-printable Sibylline-themed enclosure.

---

## Features

* **4 Acts, 130 Scenes & Dual Endings:** Journey from the Cumbrian Fells (Act I) through Windsor, Westminster, and the Mediterranean (Act II), the Siege of Constantinople (Act III), to the Sibyl's Cavern at Cumae (Act IV).
* **30 Unique Pixel-Art Locations:** Streamed directly from microSD as `128×160` RGB565 `.bin` files in 16-line strips with anti-flicker caching.
* **Hardcore Survival & Risk/Reward Engine:**
  * Tight starting resources (`HP: 8`, `FD: 3`, `CN: 4`, `WD: 8`) with spoiler-free choice buttons—read the narrative carefully to judge costs and hazards.
  * Hidden gamble mechanics powered by ESP32 hardware RNG (`esp_random()`), where reckless actions can backfire unless mitigated by the right gear (Storm Lantern, Hemp Rope, Keeper's Pass, Plague Cloth, etc.).
  * 64-bit story flag tracking (`uint64_t`) with `forbid_flag` locks to prevent repeatable loot exploits.
* **Permadeath & Auto-Save:** State and run counters persist automatically in ESP32 NVS (`Preferences`). Death wipes the active run.
* **17 One-Shot 80's Retro Chiptune Cues:** Non-blocking `millis()` sequencer featuring 15 distinct location/situation themes (each tracked via a `heardCues` bitmask so it plays once per run when first discovered), plus dedicated Death, Victory, Boot, Click, and Hazard-Fail stings.
* **Custom 3D-Printable Case:** Multi-part Sibylline-themed enclosure STLs included in `case_stl/`.

---

## Repository Structure

```text
esp-adventure/
├── firmware/
│   └── firmware.ino                # Main ESP32 CYD Arduino sketch
├── sd_card/
│   ├── art/                        # 30 RGB565 .bin files (128x160, 40,960 bytes each)
│   └── scenes/                     # 130 validated scene .json files
├── story/
│   └── campaign.json               # Master combined campaign narrative
├── case_stl/
│   ├── sibylline_back_case.stl
│   ├── sibylline_top_bezel.stl
│   └── sibylline_story_emblems.stl
├── scripts/
│   └── verify_campaign.py          # Automated scene, flag, UI, and art validator
├── .gitignore
├── LICENSE
└── README.md
```

---

## Hardware Requirements

* **Board:** ESP32-2432S028R (2.8" ILI9341/ST7789 CYD with XPT2046 resistive touch, used in landscape with USB on the left).
* **Storage:** FAT32-formatted microSD card.
* **Audio (Optional):**
  * **KY-006 Passive Buzzer** connected to `CN1` or `P3` via a **4-pin 1.25mm Molex PicoBlade (MX1.25)** cable.
  * *Or* a **2-pin 8-ohm mini speaker (1W–3W)** plugged into the `SPEAK` port via a **2-pin MX1.25** connector.

### KY-006 Passive Buzzer Wiring (`CN1` or `P3`)

> **Warning:** Unplug USB power before wiring. Leave the middle pin on the KY-006 completely disconnected, and insulate unused `3.3V` / `IO27` leads.

| KY-006 Pin | CYD Pin (`CN1` / `P3`) | Notes |
| :--- | :--- | :--- |
| **`S`** (Signal) | **`IO22`** (GPIO 22) | Default `AUDIO_PIN` in `firmware.ino` |
| **Middle pin** | *Not connected* | Leave open |
| **`-`** (GND) | **`GND`** | Ground return |

*(If using a 2-pin 8-ohm speaker on the `SPEAK` socket instead, change `#define AUDIO_PIN 22` to `#define AUDIO_PIN 26` in `firmware/firmware.ino`.)*

---

## Setup & Installation

### 1. Prepare the microSD Card
1. Format a microSD card as **FAT32**.
2. Copy the `art/` and `scenes/` folders from `sd_card/` directly to the **root** of the microSD card:
   ```text
   <SD_ROOT>/art/*.bin       (30 files)
   <SD_ROOT>/scenes/*.json   (130 files)
   ```

### 2. Flash the Firmware
1. Install the required libraries in Arduino IDE:
   * **TFT_eSPI** (configured for the ESP32-2432S028R CYD)
   * **ArduinoJson** (v7+)
2. Open `firmware/firmware.ino` in Arduino IDE.
3. Verify the hardware defines at the top of the sketch:
   * `#define INVERT_DISPLAY true` (flip to `false` if black renders as bright white on your panel)
   * `#define AUDIO_PIN 22` (`22` for KY-006 on `CN1`/`P3`, `26` for mini speaker on `SPEAK`)
4. Select **ESP32 Dev Module** and upload to your CYD.

### 3. Controls
* **Bottom 4 Buttons:** Select a story choice (greyed-out buttons indicate locked requirements or one-time actions already completed).
* **Right Text Pane (`[1/2 TAP]`):** Tap to flip pages on multi-page scenes.
* **Top-Left HUD Bar (`D# | Location`):** Tap to wipe the current save and start a fresh run from `s001`.

---

## Editing & Validating the Campaign

If you modify or add scenes in `sd_card/scenes/`, run the automated verifier before copying files to your microSD card:

```powershell
python scripts/verify_campaign.py
```

The script checks for broken scene links, soft-locks, `forbid_flag`/`req_flag` timing bugs, HUD/button text overflows, and missing or mis-sized `.bin` art files.

---

## License

Code and story JSON are released under the [MIT License](LICENSE). Story inspired by Mary Shelley's *The Last Man* (1826, public domain).