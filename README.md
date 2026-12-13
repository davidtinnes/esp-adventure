# Sibylline — ESP32 CYD Adventure Game

A 4-act, 84-scene branching text-and-pixel-art survival RPG built for the **ESP32 Cheap Yellow Display (CYD / ESP32-2432S028R)**, featuring 30 bespoke 16-bit RGB565 locations streamed from microSD, permadeath with `Preferences` state persistence, and a custom 3D-printable Sibylline-themed enclosure.

Inspired by Mary Shelley's *The Last Man* (1826), the campaign spans four acts:
1. **Act I — Cumbrian Fells:** Lake Ulswater, Perdita's Cottage, Fellsman's Inn, the Royal Preserves, Drowned Chapel, Northern Crag, and Earl Adrian's feathered sailing balloon.
2. **Act II — Windsor, Westminster & Sea:** Windsor Castle Great Hall, Castle Forge, rainy Westminster Square, London's back alleys, Thames Quay, and the stormy Mediterranean crossing.
3. **Act III — Siege of Constantinople:** Bosporus Shore, Field Lazaretto, Siege Trenches, abandoned Grand Bazaar, subterranean Basilica Cistern, and the Golden Horn escape galley.
4. **Act IV — Cumae & Finale:** The Cumaean Cliffs, Sibyl's Cavern, Inner Oracle Sanctum, and the Dawn Chronicle vista.

---

## Repository Structure

```text
esp-adventure/
├── firmware/
│   └── adventure.ino              # Complete ESP32 CYD sketch
├── sd_card/
│   ├── art/                       # 30 RGB565 .bin illustrations (128x160, 40,960 bytes each)
│   └── scenes/                    # 84 branching narrative .json scene files
├── story/
│   └── campaign.json              # Master combined campaign JSON
├── case_stl/
│   ├── sibylline_back_case.stl    # Rear housing with USB/microSD cutouts & buttress ribs
│   ├── sibylline_top_bezel.stl    # Front bezel with Sibylline oculus, leaf, balloon & scroll
│   └── sibylline_story_emblems.stl# Standalone emblem set for multi-color prints
├── .gitignore
├── LICENSE
└── README.md
```

---

## Hardware & Libraries

* **Board:** ESP32 CYD (`ESP32-2432S028R`, 320×240 TFT, XPT2046 resistive touch, microSD slot, onboard speaker amp on GPIO 26).
* **Orientation:** Landscape (`tft.setRotation(3)` — USB port on the **left**).
* **Arduino Libraries Required:**
  * `TFT_eSPI` (configured for your CYD display driver in `User_Setup.h`)
  * `ArduinoJson` (v7+)
  * Built-in ESP32 core libraries: `SPI`, `SD`, `Preferences`

---

## Quick Start

### 1. Prepare the microSD Card
1. Format a microSD card as **FAT32**.
2. Copy the `art/` and `scenes/` folders from `sd_card/` directly onto the **root** of the microSD card:
   ```text
   /art/*.bin       (30 files)
   /scenes/*.json   (84 files)
   ```

### 2. Flash the Firmware
1. Open `firmware/adventure.ino` in Arduino IDE.
2. Select **ESP32 Dev Module** and your CYD COM port.
3. Click **Upload**.
4. *(Display Note)* If black backgrounds appear bright white on your specific CYD revision, flip `#define INVERT_DISPLAY true` to `false` at the top of `adventure.ino` and re-upload.

### 3. Controls
* **Choices:** Tap any of the 4 bottom buttons to make a choice (greyed-out buttons require a flag, coin, or rations, or are one-time actions already completed).
* **Narrative Paging:** Tap the right-hand text pane whenever `[1/2 TAP]` appears to turn pages.
* **Restart Anytime:** Tap the top-left HUD title bar (`D# | ...`) to start a fresh run from `s001`.
* **Permadeath:** Reaching `0 HP`, `< 0 FD`, `0 WD`, or a fatal trap wipes the active run in flash and increments your run counter.

---

## 3D-Printable Enclosure (`case_stl/`)

* **Recommended Settings:** PLA or PETG, `0.2 mm` layer height (`0.16 mm` on `sibylline_top_bezel.stl` for crisp emblem detail), `15–25%` infill.
* Dry-fit your CYD PCB in `sibylline_back_case.stl` to confirm USB-left and microSD clearance before snapping or securing `sibylline_top_bezel.stl`.

---

## License

Released under the [MIT License](LICENSE).
