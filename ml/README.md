# ML Model

This folder stores the Edge Impulse Arduino export used by the ESP32 firmware for on-device waste classification.

## Model

- Project: CITS5506 - Smart Waste Segregation Model
- Input: camera image, 96x96 RGB
- Labels: `general`, `organic`, `recyclable`
- Threshold: `0.6`
- Arduino library zip: `training/ei-cits5506--smart-waste-segregation-model-arduino-1.0.1-impulse-#1.zip`

## Arduino Setup

For real XIAO ESP32S3 Sense hardware, install the zip in Arduino IDE:

1. Open Arduino IDE.
2. Select `Sketch > Include Library > Add .ZIP Library...`.
3. Choose `ml/training/ei-cits5506--smart-waste-segregation-model-arduino-1.0.1-impulse-#1.zip`.
4. Build `firmware/esp32/smart_bin.ino` with `WOKWI_MODE` set to `false`.

The Flask app and dashboard do not run the ML model. Classification runs on the ESP32 firmware, and the firmware sends the resulting telemetry to Flask.

## Arduino CLI Versions

Use these versions for reproducible builds:

- Arduino CLI: `1.4.1`
- ESP32 Arduino core: `esp32:esp32@3.3.8`
- Adafruit GFX Library: `1.12.6`
- Adafruit SSD1306: `2.5.16`
- Adafruit BusIO: `1.17.4` (installed as a dependency of Adafruit GFX)
- ESP32Servo: `3.2.0`
- Edge Impulse model library: `1.0.1`
- Hardware board FQBN: `esp32:esp32:XIAO_ESP32S3`

## macOS Setup

Install Arduino CLI with Homebrew:

```bash
brew install arduino-cli
arduino-cli config init
arduino-cli config set board_manager.additional_urls https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
arduino-cli core update-index
arduino-cli core install esp32:esp32@3.3.8
arduino-cli lib install "Adafruit GFX Library@1.12.6" "Adafruit SSD1306@2.5.16" "ESP32Servo@3.2.0"
arduino-cli config set library.enable_unsafe_install true
arduino-cli lib install --zip-path ml/training/ei-cits5506--smart-waste-segregation-model-arduino-1.0.1-impulse-#1.zip
```

## Windows Setup

Install Arduino CLI with Winget:

```powershell
winget install ArduinoSA.CLI
arduino-cli config init
arduino-cli config set board_manager.additional_urls https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
arduino-cli core update-index
arduino-cli core install esp32:esp32@3.3.8
arduino-cli lib install "Adafruit GFX Library@1.12.6" "Adafruit SSD1306@2.5.16" "ESP32Servo@3.2.0"
arduino-cli config set library.enable_unsafe_install true
arduino-cli lib install --zip-path "ml\training\ei-cits5506--smart-waste-segregation-model-arduino-1.0.1-impulse-#1.zip"
```

If Winget is unavailable, install Arduino CLI from the official Arduino CLI releases, then run the same commands after adding `arduino-cli` to `PATH`.

## Build Commands

Compile for real XIAO ESP32S3 Sense hardware:

```bash
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32S3 --build-property compiler.cpp.extra_flags=-DWOKWI_MODE=0 firmware/esp32
```

Compile the Wokwi/stub build:

```bash
arduino-cli compile --fqbn esp32:esp32:esp32 firmware/esp32
```
