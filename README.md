# Smart Waste Bin Manager

A local web dashboard for monitoring and managing an IoT-based Smart Waste Bin system.

## Tech Stack

- Python Flask
- SQLite
- HTML
- CSS
- JavaScript
- Chart.js
- ESP32S3 Wi-Fi HTTP integration

## Run Locally

```bash
python3 -m venv venv
source venv/bin/activate
pip install -r requirements.txt
python app.py
```

## ESP32 Telemetry API

### Endpoint
POST /api/ingest

### Example Payload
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

### Example Response
```json
{
  "message": "Telemetry received",
  "bin_accepts": "recyclable"
}
```

## ESP32 Firmware

The ESP32 firmware for the Smart Waste Bin is located in:

firmware/esp32/smart_bin.ino

This firmware is responsible for:
- Fill-level distance readings
- Waste classification with the onboard camera and Edge Impulse model
- Lid control via servo
- Sending telemetry data to the Flask backend via HTTP

## ML Model

The Edge Impulse Arduino export is stored in:

ml/training/ei-cits5506--smart-waste-segregation-model-arduino-1.0.1-impulse-#1.zip

Install this zip as an Arduino library before building the real XIAO ESP32S3 Sense firmware with `WOKWI_MODE` set to `false`. See `ml/README.md` for Arduino CLI setup and compile commands.
