# Smart Waste Bin Manager

A local web dashboard for monitoring and managing an IoT-based Smart Waste Bin system.

## Tech Stack

- Python Flask + SQLite (backend + dashboard)
- Edge Impulse TFLite model (waste classification, runs on the Flask server)
- XIAO ESP32S3 Sense (fill sensor, camera, servo, OLED)
- Chart.js (dashboard charts)

## Project Structure

```
waste-code-new/
├── app.py                          Flask backend + classification API
├── model.tflite                    Trained Edge Impulse waste model
├── requirements.txt
├── database/
│   ├── schema.sql                  SQLite table definitions
│   └── smart_bin.db                Auto-created on first run
├── firmware/
│   └── esp32/
│       └── smart_bin/
│           ├── smart_bin.ino       Main ESP32 firmware (primary sketch file)
│           ├── esp32.ino           Forward declaration stub (needed by Arduino)
│           └── ei_psram_alloc.cpp  Routes Edge Impulse allocations to PSRAM
├── ml/
│   └── training/
│       └── ei-cits5506-...-1.0.1-impulse-#1.zip   Edge Impulse Arduino library
├── static/
│   ├── css/styles.css
│   └── js/dashboard.js
└── templates/
    └── dashboard.html
```

---

## Part 1 — Run the Flask Dashboard (VS Code or any terminal)

```bash
cd waste-code-new
python3 -m venv venv
source venv/bin/activate
pip install -r requirements.txt
python app.py
```

Open `http://localhost:8000` in your browser. The dashboard auto-refreshes every 5 seconds.

---

## Part 2 — Flash the ESP32 Firmware

### Recommended for first-timers: Arduino IDE

Arduino IDE is the easiest option — board selection, port, library install, and the Serial Monitor baud rate are all point-and-click.

#### Step 1 — Install Arduino IDE

Download from [https://www.arduino.cc/en/software](https://www.arduino.cc/en/software) (version 2.x).

#### Step 2 — Add the ESP32 board package

1. Open Arduino IDE → **Preferences**.
2. In **Additional boards manager URLs**, paste:
   ```
   https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
   ```
3. Go to **Tools → Board → Boards Manager**, search `esp32`, install **esp32 by Espressif Systems** version **3.3.8**.

#### Step 3 — Install libraries

Go to **Sketch → Include Library → Manage Libraries** and install these exact versions:

| Library | Version |
|---|---|
| Adafruit GFX Library | 1.12.6 |
| Adafruit SSD1306 | 2.5.16 |
| Adafruit VL53L1X | latest |
| ESP32Servo | 3.2.0 |

Then install the Edge Impulse model library as a .zip:

**Sketch → Include Library → Add .ZIP Library…** → select:
```
ml/training/ei-cits5506--smart-waste-segregation-model-arduino-1.0.1-impulse-#1.zip
```

#### Step 4 — Open the sketch

**File → Open** → navigate to `firmware/esp32/smart_bin/smart_bin.ino`.

#### Step 5 — Select board and port

- **Tools → Board → esp32 → XIAO_ESP32S3**
- **Tools → Port** → select the port that appears when you plug in the ESP32 (on Mac it looks like `/dev/cu.usbmodem...`)

#### Step 6 — Upload

Click the **Upload** button (→ arrow). Wait for "Done uploading."

#### Step 7 — Open Serial Monitor

**Tools → Serial Monitor**. Set the baud rate dropdown to **115200**. You should see JSON logs like:
```
{"event":"fill_read","fill":12,"distance_cm":9,"bin_full":false}
```

---

### Alternative: Arduino CLI (VS Code terminal)

Use these versions for reproducible builds:

| Tool | Version |
|---|---|
| Arduino CLI | 1.4.1 |
| ESP32 Arduino core | esp32:esp32@3.3.8 |
| Adafruit GFX Library | 1.12.6 |
| Adafruit SSD1306 | 2.5.16 |
| ESP32Servo | 3.2.0 |
| Edge Impulse model library | 1.0.1 |
| Board FQBN | esp32:esp32:XIAO_ESP32S3 |

#### macOS setup

```bash
brew install arduino-cli
arduino-cli config init
arduino-cli config set board_manager.additional_urls https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
arduino-cli core update-index
arduino-cli core install esp32:esp32@3.3.8
arduino-cli lib install "Adafruit GFX Library@1.12.6" "Adafruit SSD1306@2.5.16" "Adafruit VL53L1X" "ESP32Servo@3.2.0"
arduino-cli config set library.enable_unsafe_install true
arduino-cli lib install --zip-path "ml/training/ei-cits5506--smart-waste-segregation-model-arduino-1.0.1-impulse-#1.zip"
```

#### Windows setup

```powershell
winget install ArduinoSA.CLI
arduino-cli config init
arduino-cli config set board_manager.additional_urls https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
arduino-cli core update-index
arduino-cli core install esp32:esp32@3.3.8
arduino-cli lib install "Adafruit GFX Library@1.12.6" "Adafruit SSD1306@2.5.16" "Adafruit VL53L1X" "ESP32Servo@3.2.0"
arduino-cli config set library.enable_unsafe_install true
arduino-cli lib install --zip-path "ml\training\ei-cits5506--smart-waste-segregation-model-arduino-1.0.1-impulse-#1.zip"
```

#### Compile and upload

```bash
# Find your port first
arduino-cli board list

# Compile for real hardware
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32S3 \
  --build-property compiler.cpp.extra_flags=-DWOKWI_MODE=0 \
  firmware/esp32/smart_bin

# Upload (replace /dev/cu.usbmodem... with your actual port)
arduino-cli upload -p /dev/cu.usbmodem... \
  --fqbn esp32:esp32:XIAO_ESP32S3 \
  firmware/esp32/smart_bin

# Open Serial Monitor at 115200 baud
arduino-cli monitor -p /dev/cu.usbmodem... --config baudrate=115200
```

#### Wokwi/stub build (no hardware)

```bash
arduino-cli compile --fqbn esp32:esp32:esp32 firmware/esp32/smart_bin
```

---

## ESP32 Telemetry API

The ESP32 POSTs telemetry to Flask every 1 second.

### POST /api/ingest

```json
{
  "bin_id": "BIN_001",
  "fill_pct": 72,
  "lid_state": "closed",
  "detected_waste": "recyclable",
  "accepted_type": "recyclable",
  "result": "accepted",
  "door_count": 18,
  "rejected_count": 3,
  "alert": "normal"
}
```

Response tells the ESP32 which waste type the bin is currently set to accept:

```json
{
  "message": "Telemetry received",
  "bin_accepts": "recyclable"
}
```

### POST /api/classify

The ESP32 POSTs a raw JPEG every 5 seconds. Flask runs the TFLite model and returns:

```json
{
  "label": "recyclable",
  "confidence": 0.94,
  "scores": {"general": 0.02, "organic": 0.04, "recyclable": 0.94},
  "bin_accepts": "any"
}
```

### GET/POST /api/config

Dashboard uses this to change which waste type the bin accepts. The ESP32 reads the new value from the next `/api/ingest` response.

---

## Timestamps

All timestamps are stored in UTC in the database. The dashboard displays them in **Perth time (AWST, UTC+8)**.
