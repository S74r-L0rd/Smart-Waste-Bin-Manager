// ============================================================
// Smart Waste Bin - XIAO ESP32S3 Sense
// CITS5506 IoT - Group 3 - Semester 1, 2026
//
// Hardware:
//   OLED (SSD1306, 128x64)        I2C  SDA=GPIO5, SCL=GPIO6  addr 0x3C
//   VL53L1X laser distance sensor I2C  SDA=GPIO5, SCL=GPIO6  addr 0x29
//   Servo (lid)                   PWM  GPIO7
//   OV2640 camera (built-in)             waste classification via Flask
//
// Logic:
//   1. VL53L1X measures fill level every 1 s.
//   2. If bin >= 80 % full, skip classification and show FULL warning.
//   3. Otherwise camera captures JPEG every 5 s -> POST to Flask /api/classify.
//   4. Flask runs TFLite model and returns a waste label.
//   5. If the label matches the bin's accepted type -> servo opens lid for 5 s.
//   6. Telemetry (fill %, lid state, door count, etc.) POSTed to /api/ingest every 1 s.
//   7. Flask /api/ingest response tells the bin which waste type it should accept.
//
// Serial monitor baud rate: 115200
//
// Flask classification labels:
//   general | recyclable | organic | no_change
// ============================================================

#ifndef WOKWI_MODE
  #define WOKWI_MODE false
#endif

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_VL53L1X.h>
#include <ESP32Servo.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <string.h>

#if !WOKWI_MODE
  #include "esp_camera.h"
#endif

const char* WIFI_SSID     = "FarahiPhone1";
const char* WIFI_PASSWORD = "11111111";
// Update this IP if your Mac's address changes (run: ifconfig | grep "inet ")
const char* FLASK_URL          = "http://10.180.56.149:8000/api/ingest";
const char* FLASK_CLASSIFY_URL = "http://10.180.56.149:8000/api/classify";
const char* FLASK_FRAME_URL    = "http://10.180.56.149:8000/api/frame";

#define SCREEN_WIDTH  128
#define SCREEN_HEIGHT 64
#define OLED_RESET    -1

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// VL53L1X sensor at I2C address 0x29.
// XSHUT and IRQ are not connected, so use -1, -1.
Adafruit_VL53L1X distanceSensor = Adafruit_VL53L1X(-1, -1);

#if WOKWI_MODE
  const int SERVO_PIN = 18;
#else
  const int SERVO_PIN = 7;  // Servo signal moved to GPIO7
#endif

// Fixed I2C pins.
// Keep OLED + VL53L1X on GPIO5/GPIO6.
// Do not scan GPIO6/GPIO7 because GPIO7 is now used by servo.
int ACTIVE_I2C_SDA = 5;
int ACTIVE_I2C_SCL = 6;

// Physical bin depth — used to convert raw distance to fill percentage.
// Measure the interior depth of your bin in cm and set this value.
const int BIN_DEPTH_CM = 10;
// Lid will not open above this fill level to prevent overloading.
const int FULL_PERCENT = 80;

// Servo angles — swap these two values if the lid opens the wrong way.
const int SERVO_OPEN_ANGLE = 90;
const int SERVO_CLOSED_ANGLE = 0;

const unsigned long CLOSE_DELAY = 5000;
const unsigned long CAMERA_SCAN_INTERVAL = 2000;
const unsigned long PREVIEW_INTERVAL = 300;  // send a frame to Flask for live dashboard view
const unsigned long FILL_INTERVAL = 1000;
const unsigned long OLED_INTERVAL = 500;
const unsigned long WIFI_INTERVAL = 1000;

enum WasteType : int {
  NO_CHANGE = -1,
  UNKNOWN = 0,
  ORGANIC = 1,
  RECYCLABLE = 2,
  GENERAL = 3
};

const char* WASTE_LABELS[] = {
  "unknown",
  "organic",
  "recyclable",
  "general"
};

// BIN_ACCEPTS:
// 0 = any
// 1 = organic
// 2 = recyclable
// 3 = general
int BIN_ACCEPTS = 0;

Servo lidServo;

unsigned long doorCount = 0;
unsigned long rejectedCount = 0;

bool lidOpen = false;
bool binFull = false;
bool wrongBinAlert = false;
bool wifiConnected = false;
bool distanceSensorReady = false;

unsigned long lidOpenTime = 0;
unsigned long lastCameraScan = 0;
unsigned long lastPreview = 0;
unsigned long lastFillRead = 0;
unsigned long lastOLED = 0;
unsigned long lastWifi = 0;
unsigned long wrongBinAlertTime = 0;
const unsigned long WRONG_BIN_ALERT_TIMEOUT = 60000;  // 60 seconds

int lastFillPct = 0;
uint32_t lastFillDist = 999;
WasteType lastClassification = UNKNOWN;

#if !WOKWI_MODE

static bool cameraInitialised = false;

static camera_config_t cameraConfig = {
  .pin_pwdn     = -1,
  .pin_reset    = -1,
  .pin_xclk     = 10,
  .pin_sscb_sda = 40,
  .pin_sscb_scl = 39,
  .pin_d7       = 48,
  .pin_d6       = 11,
  .pin_d5       = 12,
  .pin_d4       = 14,
  .pin_d3       = 16,
  .pin_d2       = 18,
  .pin_d1       = 17,
  .pin_d0       = 15,
  .pin_vsync    = 38,
  .pin_href     = 47,
  .pin_pclk     = 13,
  .xclk_freq_hz = 20000000,
  .ledc_timer   = LEDC_TIMER_0,
  .ledc_channel = LEDC_CHANNEL_0,
  .pixel_format = PIXFORMAT_JPEG,
  .frame_size   = FRAMESIZE_QVGA,
  .jpeg_quality = 12,
  .fb_count     = 1,
  .fb_location  = CAMERA_FB_IN_PSRAM,
  .grab_mode    = CAMERA_GRAB_WHEN_EMPTY,
};

bool initCamera();

#endif

byte scanCurrentI2CBus() {
  byte found = 0;

  for (byte address = 1; address < 127; address++) {
    Wire.beginTransmission(address);
    byte error = Wire.endTransmission();

    if (error == 0) {
      Serial.print("I2C device found at 0x");

      if (address < 16) {
        Serial.print("0");
      }

      Serial.println(address, HEX);
      found++;
    }
  }

  return found;
}

uint32_t measureFillDistanceCm() {
#if WOKWI_MODE
  static uint32_t fakeDistance = 12;
  fakeDistance = fakeDistance > 3 ? fakeDistance - 1 : 15;
  return fakeDistance;
#else
  if (!distanceSensorReady) {
    return 999;
  }

  if (distanceSensor.dataReady()) {
    int16_t distanceMm = distanceSensor.distance();
    distanceSensor.clearInterrupt();

    if (distanceMm <= 0) {
      Serial.println(F("{\"error\":\"distance_invalid\"}"));
      return 999;
    }

    return distanceMm / 10;
  }

  if (lastFillDist > 0 && lastFillDist < 999) {
    return lastFillDist;
  }

  return 999;
#endif
}

int calcFill(uint32_t distCm) {
  if (distCm >= (uint32_t)BIN_DEPTH_CM) {
    return 0;
  }

  return constrain(
    (int)(100UL - (distCm * 100UL / (uint32_t)BIN_DEPTH_CM)),
    0,
    100
  );
}

bool isValidFillDistance(uint32_t distCm) {
  return distCm > 0 && distCm < 999;
}

int classifyWaste() {
#if WOKWI_MODE
  static int stub = 0;
  stub = (stub + 1) % 3;
  if (stub == 0) return GENERAL;
  if (stub == 1) return RECYCLABLE;
  return ORGANIC;
#else
  if (!cameraInitialised) {
    Serial.println(F("{\"warning\":\"camera_not_initialised\"}"));
    return UNKNOWN;
  }

  if (!wifiConnected) {
    Serial.println(F("{\"warning\":\"wifi_not_connected_cannot_classify\"}"));
    return UNKNOWN;
  }

  camera_fb_t *frame = esp_camera_fb_get();
  if (!frame) {
    Serial.println(F("{\"error\":\"camera_capture_failed\"}"));
    return UNKNOWN;
  }

  // Skip the on-device JPEG-size check — JPEG size shifts with lighting alone,
  // making it unreliable as a scene-change signal. Flask does a pixel-level
  // grayscale diff which is far more accurate.
  HTTPClient http;
  http.begin(FLASK_CLASSIFY_URL);
  http.setTimeout(15000);  // Groq vision takes 2-5 s; give it 15 s before giving up
  http.addHeader("Content-Type", "image/jpeg");

  int code = http.POST(frame->buf, frame->len);
  esp_camera_fb_return(frame);

  if (code != 200) {
    Serial.print(F("{\"error\":\"classify_http_failed\",\"code\":"));
    Serial.print(code);
    Serial.println(F("}"));
    http.end();
    return UNKNOWN;
  }

  String body = http.getString();
  http.end();

  Serial.print(F("{\"event\":\"classify_response\",\"body\":\""));
  Serial.print(body);
  Serial.println(F("\"}"));

  body.replace(" ", "");
  body.replace("\n", "");
  body.replace("\r", "");
  body.replace("\t", "");

  if (body.indexOf("\"label\":\"no_change\"") >= 0)   return NO_CHANGE;
  if (body.indexOf("\"label\":\"organic\"") >= 0)     return ORGANIC;
  if (body.indexOf("\"label\":\"recyclable\"") >= 0)  return RECYCLABLE;
  if (body.indexOf("\"label\":\"general\"") >= 0)     return GENERAL;

  return UNKNOWN;
#endif
}

String getAcceptedTypeLabel() {
  switch (BIN_ACCEPTS) {
    case ORGANIC:
      return "organic";
    case RECYCLABLE:
      return "recyclable";
    case GENERAL:
      return "general";
    default:
      return "any";
  }
}

bool isAcceptedWaste(int wasteType) {
  // Camera must identify a real waste type before opening.
  if (wasteType == UNKNOWN) {
    return false;
  }

  // BIN_ACCEPTS == 0 means this bin accepts any known waste type.
  if (BIN_ACCEPTS == 0) {
    return true;
  }

  return wasteType == BIN_ACCEPTS;
}

#if !WOKWI_MODE

bool initCamera() {
  if (cameraInitialised) {
    return true;
  }

  esp_err_t err = esp_camera_init(&cameraConfig);

  if (err != ESP_OK) {
    Serial.print(F("{\"error\":\"camera_init_failed\",\"code\":"));
    Serial.print((int)err);
    Serial.println(F("}"));
    return false;
  }

  sensor_t *sensor = esp_camera_sensor_get();
  if (sensor != nullptr) {
    sensor->set_vflip(sensor, 1);
    sensor->set_hmirror(sensor, 1);
    sensor->set_awb_gain(sensor, 1);
  }

  cameraInitialised = true;
  return true;
}

#endif

void updateBinAcceptsFromResponse(String response) {
  Serial.print(F("{\"event\":\"ingest_response\",\"body\":\""));
  Serial.print(response);
  Serial.println(F("\"}"));
  
  // Normalize: remove whitespace so indexOf works correctly
  response.replace(" ", "");
  response.replace("\n", "");
  response.replace("\r", "");
  response.replace("\t", "");
  
  if (response.indexOf("\"bin_accepts\":\"organic\"") >= 0) {
    BIN_ACCEPTS = ORGANIC;
  } else if (response.indexOf("\"bin_accepts\":\"recyclable\"") >= 0) {
    BIN_ACCEPTS = RECYCLABLE;
  } else if (response.indexOf("\"bin_accepts\":\"general\"") >= 0) {
    BIN_ACCEPTS = GENERAL;
  } else if (response.indexOf("\"bin_accepts\":\"any\"") >= 0) {
    BIN_ACCEPTS = 0;
  }
}

void openLid() {
  Serial.print("Opening lid with servo to ");
  Serial.println(SERVO_OPEN_ANGLE);

  lidServo.write(SERVO_OPEN_ANGLE);
  lidOpenTime = millis();
  doorCount++;
}

void closeLid() {
  Serial.print("Closing lid with servo to ");
  Serial.println(SERVO_CLOSED_ANGLE);

  lidServo.write(SERVO_CLOSED_ANGLE);
}

// Helper: print centered text on one line.
void printCentered(const char* text, int y, int textSize = 1) {
  int charW = 6 * textSize;
  int x = (128 - strlen(text) * charW) / 2;
  if (x < 0) x = 0;
  display.setTextSize(textSize);
  display.setCursor(x, y);
  display.print(text);
}

// ── Flash screen shown for 1.5 s after each scan result ──────────────────
void showClassification() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  printCentered("I detected:", 4);

  // Item type — large, centered
  const char* label = WASTE_LABELS[lastClassification];
  display.setTextSize(2);
  display.setCursor(max(0, (128 - (int)strlen(label) * 12) / 2), 18);
  display.print(label);

  // Outcome
  display.setTextSize(1);
  if (isAcceptedWaste(lastClassification)) {
    printCentered("Opening lid...", 42);
    printCentered("Please deposit :)", 54);
  } else {
    printCentered("Wrong bin! See below.", 42);
  }

  display.display();
  delay(200);
}

// ── Persistent screen while a wrong item sits in view ────────────────────
void showWrongBin() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  printCentered("!! WRONG BIN !!", 0);
  display.drawFastHLine(0, 10, 128, SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(0, 14);
  display.print(F("You placed:  "));
  display.print(WASTE_LABELS[lastClassification]);

  display.setCursor(0, 26);
  display.print(F("This bin needs:"));
  display.setCursor(0, 36);
  display.setTextSize(1);
  switch (BIN_ACCEPTS) {
    case ORGANIC:    display.print(F("  ORGANIC"));    break;
    case RECYCLABLE: display.print(F("  RECYCLABLE")); break;
    case GENERAL:    display.print(F("  GENERAL"));    break;
    default:         display.print(F("  ANYTHING"));   break;
  }

  printCentered("Please remove item", 54);
  display.display();
}

// ── Full warning ──────────────────────────────────────────────────────────
void showFullWarning() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  printCentered("BIN IS FULL", 0);
  display.drawFastHLine(0, 10, 128, SSD1306_WHITE);

  // Big fill %
  char buf[5];
  snprintf(buf, sizeof(buf), "%d%%", lastFillPct);
  display.setTextSize(3);
  display.setCursor(max(0, (128 - (int)strlen(buf) * 18) / 2), 16);
  display.print(buf);

  display.setTextSize(1);
  printCentered("Please empty me!", 48);
  printCentered("Lid is locked.", 56);
  display.display();
}

// ── Idle screen — the main consumer-facing view ───────────────────────────
void updateOLED() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  // Fill bar across the top
  display.drawRect(0, 0, 128, 8, SSD1306_WHITE);
  int barW = map(lastFillPct, 0, 100, 0, 126);
  if (barW > 0) display.fillRect(1, 1, barW, 6, SSD1306_WHITE);

  if (lidOpen) {
    // Lid is open — guide the user to deposit
    printCentered("LID IS OPEN", 12);
    printCentered("Deposit item now!", 26);
    printCentered("Lid closes in 5s", 40);
    display.setCursor(0, 56);
    display.print(lastFillPct);
    display.print(F("% full"));
  } else {
    // Normal idle — tell the user what this bin accepts
    printCentered("This bin accepts:", 12);

    const char* typeStr;
    switch (BIN_ACCEPTS) {
      case ORGANIC:    typeStr = "ORGANIC";    break;
      case RECYCLABLE: typeStr = "RECYCLABLE"; break;
      case GENERAL:    typeStr = "GENERAL";    break;
      default:         typeStr = "ANYTHING";   break;
    }
    display.setTextSize(2);
    display.setCursor(max(0, (128 - (int)strlen(typeStr) * 12) / 2), 24);
    display.print(typeStr);

    display.setTextSize(1);
    if (!distanceSensorReady) {
      printCentered("! sensor error", 46);
    } else {
      printCentered("Place item above", 46);
    }

    display.setCursor(0, 56);
    display.print(lastFillPct);
    display.print(F("% full"));
    if (!wifiConnected) {
      display.setCursor(78, 56);
      display.print(F("no wifi"));
    }
  }

  display.display();
}

#if !WOKWI_MODE
// Sends the latest camera frame to Flask for the live dashboard preview.
// Does not trigger classification — just keeps the stream fresh at ~3 fps.
void sendPreviewFrame() {
  if (!wifiConnected || !cameraInitialised) return;

  camera_fb_t *frame = esp_camera_fb_get();
  if (!frame) return;

  HTTPClient http;
  http.begin(FLASK_FRAME_URL);
  http.addHeader("Content-Type", "image/jpeg");
  http.POST(frame->buf, frame->len);
  http.end();
  esp_camera_fb_return(frame);
}
#endif

void sendJSON() {
  const char* lidState = lidOpen ? "open" : "closed";
  String detectedWaste = String(WASTE_LABELS[lastClassification]);
  String acceptedType = getAcceptedTypeLabel();
  String result = isAcceptedWaste(lastClassification) ? "accepted" : "rejected";
  String alert = lastFillPct >= 90 ? "FULL" : "normal";

  String json = "{";
  json += "\"bin_id\":\"BIN_001\",";
  json += "\"fill_pct\":" + String(lastFillPct) + ",";
  json += "\"lid_state\":\"" + String(lidState) + "\",";
  json += "\"detected_waste\":\"" + detectedWaste + "\",";
  json += "\"accepted_type\":\"" + acceptedType + "\",";
  json += "\"result\":\"" + result + "\",";
  json += "\"door_count\":" + String(doorCount) + ",";
  json += "\"rejected_count\":" + String(rejectedCount) + ",";
  json += "\"alert\":\"" + alert + "\"";
  json += "}";

  Serial.println(json);

  if (wifiConnected) {
    HTTPClient http;
    http.begin(FLASK_URL);
    http.addHeader("Content-Type", "application/json");

    int code = http.POST(json);

    if (code == 200 || code == 201) {
      String response = http.getString();
      updateBinAcceptsFromResponse(response);
    } else {
      Serial.print(F("HTTP error: "));
      Serial.println(code);
    }

    http.end();
  }
}

void setup() {
  // 115200 must match the Serial Monitor baud rate you select in Arduino IDE.
  Serial.begin(115200);
  delay(2000);

  Serial.println("BOOTING SMART BIN");
  Serial.println("Servo signal pin = GPIO7");
  Serial.println("I2C fixed pins: SDA GPIO5, SCL GPIO6");

#if !WOKWI_MODE
  Serial.print("Free heap: ");
  Serial.println(ESP.getFreeHeap());

  Serial.print("Free PSRAM: ");
  Serial.println(ESP.getFreePsram());
#endif

  Serial.println("I2C setup fixed: SDA GPIO5, SCL GPIO6");

  ACTIVE_I2C_SDA = 5;
  ACTIVE_I2C_SCL = 6;

  Wire.end();
  Wire.begin(ACTIVE_I2C_SDA, ACTIVE_I2C_SCL);
  delay(300);

  byte found = scanCurrentI2CBus();
  bool i2cFound = (found > 0);

  if (i2cFound) {
    Serial.println("I2C fixed bus OK");
  } else {
    Serial.println("No I2C devices found on fixed GPIO5/GPIO6 bus");
  }

  Serial.println("OLED init...");

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println(F("{\"error\":\"OLED init failed\"}"));
  } else {
    Serial.println("OLED OK");

    display.clearDisplay();
    display.setTextSize(2);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(12, 10);
    display.print(F("SMART"));
    display.setCursor(4, 35);
    display.print(F("BIN"));
    display.display();

    delay(1500);
  }

  Serial.println("Distance sensor init...");

#if WOKWI_MODE
  distanceSensorReady = true;
  Serial.println("Distance sensor stub OK");
#else
  if (!i2cFound) {
    distanceSensorReady = false;
    Serial.println(F("{\"error\":\"no_i2c_bus_found\"}"));
  } else {
    Wire.begin(ACTIVE_I2C_SDA, ACTIVE_I2C_SCL);
    delay(100);

    if (!distanceSensor.begin(0x29, &Wire)) {
      distanceSensorReady = false;
      Serial.print(F("{\"error\":\"VL53L1X init failed\",\"status\":"));
      Serial.print(distanceSensor.vl_status);
      Serial.println(F("}"));
    } else {
      Serial.println("VL53L1X init OK");

      distanceSensor.setTimingBudget(50);

      if (!distanceSensor.startRanging()) {
        distanceSensorReady = false;
        Serial.print(F("{\"error\":\"VL53L1X start ranging failed\",\"status\":"));
        Serial.print(distanceSensor.vl_status);
        Serial.println(F("}"));
      } else {
        distanceSensorReady = true;
        Serial.println("VL53L1X ranging OK");
      }
    }
  }
#endif

  Serial.println("Servo setup start");

  Serial.println("Setting servo frequency...");
  lidServo.setPeriodHertz(50);
  Serial.println("Servo frequency set");

  Serial.print("Attaching servo on GPIO");
  Serial.println(SERVO_PIN);

  int attachResult = lidServo.attach(SERVO_PIN, 500, 2400);

  Serial.print("Servo attach result: ");
  Serial.println(attachResult);

  if (attachResult < 0) {
    Serial.println("Servo attach failed");
  } else {
    Serial.println("Servo attached");

    Serial.print("Writing closed angle: ");
    Serial.println(SERVO_CLOSED_ANGLE);

    lidServo.write(SERVO_CLOSED_ANGLE);
    delay(300);

    Serial.println("Servo closed");
  }

#if !WOKWI_MODE
  Serial.println("Camera init...");

  if (!initCamera()) {
    Serial.println("Camera failed");
  } else {
    Serial.println("Camera OK");
  }

  Serial.print("Free heap after camera: ");
  Serial.println(ESP.getFreeHeap());

  Serial.print("Free PSRAM after camera: ");
  Serial.println(ESP.getFreePsram());
#endif

  Serial.println("Fill read...");
  delay(300);

  lastFillDist = measureFillDistanceCm();
  if (isValidFillDistance(lastFillDist)) {
    lastFillPct = calcFill(lastFillDist);
    binFull = (lastFillPct >= FULL_PERCENT);
  } else {
    lastFillPct = 0;
    binFull = false;
    Serial.println(F("{\"warning\":\"distance_invalid_startup\"}"));
  }

  Serial.print("Initial distance: ");
  Serial.print(lastFillDist);
  Serial.print(" cm, fill: ");
  Serial.print(lastFillPct);
  Serial.println("%");

  Serial.println("WiFi begin...");
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int attempts = 0;

  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    attempts++;
    Serial.print(".");
  }

  Serial.println();

  wifiConnected = (WiFi.status() == WL_CONNECTED);

  if (wifiConnected) {
    Serial.println("WiFi connected");
    Serial.print("IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("WiFi offline mode");
  }

  Serial.println(F("{\"status\":\"boot\",\"msg\":\"Ready\"}"));
}

void loop() {
  // 0. Preview frame — sends JPEG to Flask every 300 ms for live dashboard feed.
#if !WOKWI_MODE
  if (millis() - lastPreview > PREVIEW_INTERVAL) {
    lastPreview = millis();
    sendPreviewFrame();
  }
#endif

  // 1. Always update fill level first.
  // Laser sensor only checks fill level. It does not trigger lid opening.
  if (!lidOpen && millis() - lastFillRead > FILL_INTERVAL) {
    lastFillDist = measureFillDistanceCm();
    if (isValidFillDistance(lastFillDist)) {
      lastFillPct = calcFill(lastFillDist);
      binFull = (lastFillPct >= FULL_PERCENT);
    } else {
      lastFillPct = 0;
      binFull = false;
      Serial.println(F("{\"warning\":\"distance_invalid_read\"}"));
    }
    lastFillRead = millis();

    Serial.print(F("{\"event\":\"fill_read\",\"fill\":"));
    Serial.print(lastFillPct);
    Serial.print(F(",\"distance_cm\":"));
    Serial.print(lastFillDist);
    Serial.print(F(",\"bin_full\":"));
    Serial.print(binFull ? F("true") : F("false"));
    Serial.println(F("}"));
  }

  // 2. If lid is open, close after delay.
  if (lidOpen) {
    if (millis() - lidOpenTime > CLOSE_DELAY) {
      closeLid();
      lidOpen = false;
      wrongBinAlert = false;
      Serial.println("Lid closed");
    }
  }

  // 2b. Auto-clear wrongBinAlert after timeout (1 minute).
  if (wrongBinAlert && millis() - wrongBinAlertTime > WRONG_BIN_ALERT_TIMEOUT) {
    wrongBinAlert = false;
    Serial.println(F("{\"event\":\"wrongbin_timeout_cleared\"}"));
  }

  // 3. If bin is full, do not classify and do not open.
  if (!lidOpen && binFull) {
    wrongBinAlert = false;
  }

  // 4. If bin is not full, use camera classification to decide lid opening.
  else if (!lidOpen && !binFull && millis() - lastCameraScan > CAMERA_SCAN_INTERVAL) {
    lastCameraScan = millis();

    Serial.println("Camera classify...");
    WasteType result = (WasteType)classifyWaste();

    if (result == NO_CHANGE) {
      Serial.println("No scene change - skipping");
    } else {
      lastClassification = result;

      if (isAcceptedWaste(lastClassification)) {
        openLid();
        lidOpen = true;
        wrongBinAlert = false;
        Serial.println("Accepted waste - lid opened");
      } else {
        rejectedCount++;
        wrongBinAlert = true;
        wrongBinAlertTime = millis();
        Serial.println("Rejected waste - lid closed");
      }
      showClassification();
    }
  }

  // 5. OLED update.
  if (millis() - lastOLED > OLED_INTERVAL) {
    lastOLED = millis();

    if (wrongBinAlert) {
      showWrongBin();
    } else if (binFull && (millis() / 3000) % 2 == 0) {
      showFullWarning();
    } else {
      updateOLED();
    }
  }

  // 6. Send JSON / print JSON.
  if (millis() - lastWifi > WIFI_INTERVAL) {
    lastWifi = millis();
    sendJSON();
  }

  delay(100);
}