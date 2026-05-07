// ============================================================
// Smart Waste Bin — XIAO ESP32S3 Sense
// CITS5506 IoT — Group 3 — Semester 1, 2026
//
//   SENSOR 1 — Fill level laser/distance sensor  D3=TRIG  D4=ECHO
//   D5 = Servo (lid)
//   SDA/SCL = PiicoDev SSD1306 OLED
//   Built-in OV2640 camera = waste classification (TFLite)
//
// ── WOKWI SIMULATION NOTE ────────────────────────────────────
//   Uses board-esp32-devkit-v1 as closest equivalent.
//   Simulation pins: D26/D27 (fill), D18 (servo)
//   OLED: board-ssd1306 via D21(SDA)/D22(SCL)
//   Camera not simulated — classification stubs cycle through types.
// ============================================================

#ifndef WOKWI_MODE
  #define WOKWI_MODE true   // compile with -DWOKWI_MODE=0 for real XIAO ESP32S3 hardware
#endif

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ESP32Servo.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#if !WOKWI_MODE
  #include <CITS5506_-_Smart_Waste_Segregation_Model_inferencing.h>
  #include "edge-impulse-sdk/dsp/image/image.hpp"
  #include "esp_camera.h"
#endif

const char* WIFI_SSID     = "YourSSID";
const char* WIFI_PASSWORD = "YourPassword";

// Change this to your Mac/server IP.
// If Flask runs on port 8000, keep 8000.
const char* FLASK_URL     = "http://YOUR_MAC_IP:8000/api/ingest";

#define SCREEN_WIDTH  128
#define SCREEN_HEIGHT 64
#define OLED_RESET    -1

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

#if WOKWI_MODE
  const int FILL_TRIG  = 26;
  const int FILL_ECHO  = 27;
  const int SERVO_PIN  = 18;
#else
  const int FILL_TRIG  = 3;
  const int FILL_ECHO  = 4;
  const int SERVO_PIN  = 5;
#endif

const int BIN_DEPTH_CM = 490;
const int FULL_PERCENT = 80;

const unsigned long CLOSE_DELAY = 5000;
const unsigned long CAMERA_SCAN_INTERVAL = 3000;
const unsigned long FILL_INTERVAL = 1000;
const unsigned long OLED_INTERVAL = 500;
const unsigned long WIFI_INTERVAL = 1000;

enum WasteType : int {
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

int BIN_ACCEPTS = 0; // 0 = any, 1 = organic, 2 = recyclable, 3 = general

Servo lidServo;

unsigned long doorCount     = 0;
unsigned long rejectedCount = 0;

bool lidOpen           = false;
bool binFull           = false;
bool wrongBinAlert     = false;
bool wifiConnected     = false;

unsigned long lidOpenTime  = 0;
unsigned long lastCameraScan = 0;
unsigned long lastFillRead = 0;
unsigned long lastOLED     = 0;
unsigned long lastWifi     = 0;

int lastFillPct = 0;
uint32_t lastFillDist = 0;
WasteType lastClassification = UNKNOWN;

#if !WOKWI_MODE
const int XIAO_PWDN_GPIO_NUM = -1;
const int XIAO_RESET_GPIO_NUM = -1;
const int XIAO_XCLK_GPIO_NUM = 10;
const int XIAO_SIOD_GPIO_NUM = 40;
const int XIAO_SIOC_GPIO_NUM = 39;
const int XIAO_Y9_GPIO_NUM = 48;
const int XIAO_Y8_GPIO_NUM = 11;
const int XIAO_Y7_GPIO_NUM = 12;
const int XIAO_Y6_GPIO_NUM = 14;
const int XIAO_Y5_GPIO_NUM = 16;
const int XIAO_Y4_GPIO_NUM = 18;
const int XIAO_Y3_GPIO_NUM = 17;
const int XIAO_Y2_GPIO_NUM = 15;
const int XIAO_VSYNC_GPIO_NUM = 38;
const int XIAO_HREF_GPIO_NUM = 47;
const int XIAO_PCLK_GPIO_NUM = 13;

const int EI_CAMERA_RAW_FRAME_BUFFER_COLS = 320;
const int EI_CAMERA_RAW_FRAME_BUFFER_ROWS = 240;
const int EI_CAMERA_FRAME_BYTE_SIZE = 3;

static bool cameraInitialised = false;
static bool debugNN = false;
static uint8_t *snapshotBuf = nullptr;

static camera_config_t cameraConfig = {
  .pin_pwdn = XIAO_PWDN_GPIO_NUM,
  .pin_reset = XIAO_RESET_GPIO_NUM,
  .pin_xclk = XIAO_XCLK_GPIO_NUM,
  .pin_sscb_sda = XIAO_SIOD_GPIO_NUM,
  .pin_sscb_scl = XIAO_SIOC_GPIO_NUM,
  .pin_d7 = XIAO_Y9_GPIO_NUM,
  .pin_d6 = XIAO_Y8_GPIO_NUM,
  .pin_d5 = XIAO_Y7_GPIO_NUM,
  .pin_d4 = XIAO_Y6_GPIO_NUM,
  .pin_d3 = XIAO_Y5_GPIO_NUM,
  .pin_d2 = XIAO_Y4_GPIO_NUM,
  .pin_d1 = XIAO_Y3_GPIO_NUM,
  .pin_d0 = XIAO_Y2_GPIO_NUM,
  .pin_vsync = XIAO_VSYNC_GPIO_NUM,
  .pin_href = XIAO_HREF_GPIO_NUM,
  .pin_pclk = XIAO_PCLK_GPIO_NUM,
  .xclk_freq_hz = 20000000,
  .ledc_timer = LEDC_TIMER_0,
  .ledc_channel = LEDC_CHANNEL_0,
  .pixel_format = PIXFORMAT_JPEG,
  .frame_size = FRAMESIZE_QVGA,
  .jpeg_quality = 12,
  .fb_count = 1,
  .fb_location = CAMERA_FB_IN_PSRAM,
  .grab_mode = CAMERA_GRAB_WHEN_EMPTY,
};

bool initCamera();
bool captureCameraFrame(uint32_t imgWidth, uint32_t imgHeight, uint8_t *outBuf);
static int getCameraData(size_t offset, size_t length, float *outPtr);
int wasteTypeFromLabel(const char *label);
#endif

uint32_t rawDist(int trig, int echo) {
  digitalWrite(trig, LOW);
  delayMicroseconds(2);

  digitalWrite(trig, HIGH);
  delayMicroseconds(10);

  digitalWrite(trig, LOW);

  uint32_t d = pulseIn(echo, HIGH, 30000);

  return (d == 0) ? 999 : d / 58;
}

uint32_t measureDist(int trig, int echo) {
  const int N = 3;
  uint32_t a[N];

  for (int i = 0; i < N; i++) {
    a[i] = rawDist(trig, echo);
    delay(10);
  }

  for (int i = 1; i < N; i++) {
    uint32_t k = a[i];
    int j = i - 1;

    while (j >= 0 && a[j] > k) {
      a[j + 1] = a[j];
      j--;
    }

    a[j + 1] = k;
  }

  return a[N / 2];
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

int classifyWaste() {
#if WOKWI_MODE
  static int stub = 0;
  stub = (stub + 1) % 4;
  return stub;
#else
  if (!cameraInitialised) {
    return UNKNOWN;
  }

  snapshotBuf = (uint8_t*)malloc(
    EI_CAMERA_RAW_FRAME_BUFFER_COLS *
    EI_CAMERA_RAW_FRAME_BUFFER_ROWS *
    EI_CAMERA_FRAME_BYTE_SIZE
  );

  if (snapshotBuf == nullptr) {
    Serial.println(F("{\"error\":\"camera_buffer_alloc_failed\"}"));
    return UNKNOWN;
  }

  ei::signal_t signal;
  signal.total_length = EI_CLASSIFIER_INPUT_WIDTH * EI_CLASSIFIER_INPUT_HEIGHT;
  signal.get_data = &getCameraData;

  if (!captureCameraFrame(EI_CLASSIFIER_INPUT_WIDTH, EI_CLASSIFIER_INPUT_HEIGHT, snapshotBuf)) {
    free(snapshotBuf);
    snapshotBuf = nullptr;
    return UNKNOWN;
  }

  ei_impulse_result_t result = { 0 };
  EI_IMPULSE_ERROR err = run_classifier(&signal, &result, debugNN);

  free(snapshotBuf);
  snapshotBuf = nullptr;

  if (err != EI_IMPULSE_OK) {
    Serial.print(F("{\"error\":\"classifier_failed\",\"code\":"));
    Serial.print((int)err);
    Serial.println(F("}"));
    return UNKNOWN;
  }

  float bestScore = 0.0f;
  const char *bestLabel = nullptr;

  for (uint16_t i = 0; i < EI_CLASSIFIER_LABEL_COUNT; i++) {
    float score = result.classification[i].value;

    if (score > bestScore) {
      bestScore = score;
      bestLabel = ei_classifier_inferencing_categories[i];
    }
  }

  Serial.print(F("{\"event\":\"classification\",\"label\":\""));
  Serial.print(bestLabel ? bestLabel : "unknown");
  Serial.print(F("\",\"confidence\":"));
  Serial.print(bestScore, 4);
  Serial.println(F("}"));

  if (bestLabel == nullptr || bestScore < EI_CLASSIFIER_THRESHOLD) {
    return UNKNOWN;
  }

  return wasteTypeFromLabel(bestLabel);
#endif
}

String getAcceptedTypeLabel() {
  switch (BIN_ACCEPTS) {
    case 1:
      return "organic";
    case 2:
      return "recyclable";
    case 3:
      return "general";
    default:
      return "any";
  }
}

bool isAcceptedWaste(int wasteType) {
  if (wasteType == UNKNOWN) {
    return false;
  }

  return BIN_ACCEPTS == 0 || (int)wasteType == BIN_ACCEPTS;
}

#if !WOKWI_MODE
int wasteTypeFromLabel(const char *label) {
  if (label == nullptr) {
    return UNKNOWN;
  }

  if (strcmp(label, "organic") == 0) {
    return ORGANIC;
  }

  if (strcmp(label, "recyclable") == 0) {
    return RECYCLABLE;
  }

  if (strcmp(label, "general") == 0) {
    return GENERAL;
  }

  return UNKNOWN;
}

void ei_printf(const char *format, ...) {
  static char printBuffer[256];
  va_list args;
  va_start(args, format);
  int length = vsnprintf(printBuffer, sizeof(printBuffer), format, args);
  va_end(args);

  if (length > 0) {
    Serial.write((uint8_t*)printBuffer, length);
  }
}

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

bool captureCameraFrame(uint32_t imgWidth, uint32_t imgHeight, uint8_t *outBuf) {
  if (!cameraInitialised) {
    Serial.println(F("{\"error\":\"camera_not_initialised\"}"));
    return false;
  }

  camera_fb_t *frame = esp_camera_fb_get();

  if (!frame) {
    Serial.println(F("{\"error\":\"camera_capture_failed\"}"));
    return false;
  }

  bool converted = fmt2rgb888(frame->buf, frame->len, PIXFORMAT_JPEG, outBuf);
  esp_camera_fb_return(frame);

  if (!converted) {
    Serial.println(F("{\"error\":\"camera_rgb_conversion_failed\"}"));
    return false;
  }

  if (imgWidth != EI_CAMERA_RAW_FRAME_BUFFER_COLS || imgHeight != EI_CAMERA_RAW_FRAME_BUFFER_ROWS) {
    ei::image::processing::crop_and_interpolate_rgb888(
      outBuf,
      EI_CAMERA_RAW_FRAME_BUFFER_COLS,
      EI_CAMERA_RAW_FRAME_BUFFER_ROWS,
      outBuf,
      imgWidth,
      imgHeight
    );
  }

  return true;
}

static int getCameraData(size_t offset, size_t length, float *outPtr) {
  size_t pixelIx = offset * 3;
  size_t pixelsLeft = length;
  size_t outPtrIx = 0;

  while (pixelsLeft != 0) {
    outPtr[outPtrIx] =
      (snapshotBuf[pixelIx + 2] << 16) +
      (snapshotBuf[pixelIx + 1] << 8) +
      snapshotBuf[pixelIx];

    outPtrIx++;
    pixelIx += 3;
    pixelsLeft--;
  }

  return 0;
}
#endif

void updateBinAcceptsFromResponse(String response) {
  if (response.indexOf("\"bin_accepts\":\"organic\"") >= 0) {
    BIN_ACCEPTS = 1;
  } else if (response.indexOf("\"bin_accepts\":\"recyclable\"") >= 0) {
    BIN_ACCEPTS = 2;
  } else if (response.indexOf("\"bin_accepts\":\"general\"") >= 0) {
    BIN_ACCEPTS = 3;
  } else if (response.indexOf("\"bin_accepts\":\"any\"") >= 0) {
    BIN_ACCEPTS = 0;
  }
}

void openLid() {
  lidServo.write(90);
  lidOpenTime = millis();
  doorCount++;
}

void closeLid() {
  lidServo.write(0);
}

void showWrongBin() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(20, 2);
  display.print(F("!! WRONG BIN !!"));

  display.setCursor(0, 16);
  display.print(F("This bin accepts:"));

  display.setTextSize(2);
  display.setCursor(10, 30);

  switch (BIN_ACCEPTS) {
    case 1:
      display.print(F("ORGANIC"));
      break;
    case 2:
      display.print(F("RECYCL."));
      break;
    case 3:
      display.print(F("GENERAL"));
      break;
    default:
      display.print(F("ANY"));
      break;
  }

  display.setTextSize(1);
  display.setCursor(0, 52);
  display.print(F("Detected: "));
  display.print(WASTE_LABELS[lastClassification]);

  display.display();
}

void showClassification() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(20, 2);
  display.print(F("WASTE TYPE:"));

  display.setTextSize(2);
  display.setCursor(10, 18);
  display.print(WASTE_LABELS[lastClassification]);

  display.setTextSize(1);
  display.setCursor(0, 42);

  if (isAcceptedWaste(lastClassification)) {
    display.print(F(">>> Opening lid <<<"));
  } else {
    display.print(F(">>> Wrong bin! <<<"));
  }

  display.display();
  delay(1500);
}

void showFullWarning() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(22, 2);
  display.print(F("!! BIN FULL !!"));

  display.setCursor(10, 16);
  display.print(F("Please empty bin"));

  display.setTextSize(2);
  display.setCursor(30, 32);
  display.print(lastFillPct);
  display.print(F("%"));

  display.setTextSize(1);
  display.setCursor(0, 54);
  display.print(F("Opens: "));
  display.print(doorCount);
  display.print(F("  Rej: "));
  display.print(rejectedCount);

  display.display();
}

void updateOLED() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  display.drawRect(0, 0, 128, 8, SSD1306_WHITE);

  int barW = map(lastFillPct, 0, 100, 0, 126);

  if (barW > 0) {
    display.fillRect(1, 1, barW, 6, SSD1306_WHITE);
  }

  display.setTextSize(1);

  display.setCursor(0, 12);
  display.print(F("Fill: "));
  display.print(lastFillPct);
  display.print(F("%"));

  display.setCursor(72, 12);
  display.print(lidOpen ? F("LID:OPEN") : F("LID:CLSD"));

  display.setCursor(0, 24);
  display.print(F("Dist: "));
  display.print(lastFillDist);
  display.print(F(" cm"));

  display.setCursor(0, 36);
  display.print(F("Bin: "));

  switch (BIN_ACCEPTS) {
    case 1:
      display.print(F("ORGANIC"));
      break;
    case 2:
      display.print(F("RECYCL."));
      break;
    case 3:
      display.print(F("GENERAL"));
      break;
    default:
      display.print(F("ANY"));
      break;
  }

  display.setCursor(0, 48);

  if (lastFillPct >= FULL_PERCENT) {
    display.print(F("STATUS: FULL"));
  } else if (lastFillPct >= 60) {
    display.print(F("STATUS: Getting full"));
  } else if (lastFillPct >= 30) {
    display.print(F("STATUS: Moderate"));
  } else {
    display.print(F("STATUS: OK"));
  }

  display.display();
}

void sendJSON() {
  const char* lidState = lidOpen ? "open" : "closed";

  String detectedWaste = String(WASTE_LABELS[lastClassification]);
  String acceptedType = getAcceptedTypeLabel();

  String result;

  if (isAcceptedWaste(lastClassification)) {
    result = "accepted";
  } else {
    result = "rejected";
  }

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
  Serial.begin(115200);

#if WOKWI_MODE
  Wire.begin(21, 22);
#else
  Wire.begin(8, 9);
#endif

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println(F("{\"error\":\"OLED init failed\"}"));
    while (true);
  }

  display.clearDisplay();
  display.setTextSize(2);
  display.setTextColor(SSD1306_WHITE);

  display.setCursor(12, 10);
  display.print(F("SMART"));

  display.setCursor(4, 35);
  display.print(F("BIN"));

  display.display();
  delay(1500);

  pinMode(FILL_TRIG, OUTPUT);
  pinMode(FILL_ECHO, INPUT);

  lidServo.attach(SERVO_PIN);
  closeLid();

#if !WOKWI_MODE
  if (!initCamera()) {
    display.clearDisplay();
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.print(F("Camera init failed"));
    display.display();
    delay(1500);
  }
#endif

  lastFillDist = measureDist(FILL_TRIG, FILL_ECHO);
  lastFillPct = calcFill(lastFillDist);
  binFull = (lastFillPct >= FULL_PERCENT);

  display.clearDisplay();
  display.setTextSize(1);

  display.setCursor(0, 0);
  display.print(F("Connecting WiFi..."));

  display.display();

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int attempts = 0;

  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    attempts++;
  }

  wifiConnected = (WiFi.status() == WL_CONNECTED);

  display.clearDisplay();
  display.setCursor(0, 0);

  if (wifiConnected) {
    display.print(F("WiFi: connected"));
  } else {
    display.print(F("WiFi: offline mode"));
  }

  display.display();
  delay(1500);

  Serial.println(F("{\"status\":\"boot\",\"msg\":\"Ready\"}"));
}

void loop() {
  if (!lidOpen && !binFull && millis() - lastCameraScan > CAMERA_SCAN_INTERVAL) {
    lastCameraScan = millis();
    lastClassification = (WasteType)classifyWaste();

    showClassification();

    if (isAcceptedWaste(lastClassification)) {
      openLid();
      lidOpen = true;
      wrongBinAlert = false;
    } else {
      rejectedCount++;
      wrongBinAlert = true;
    }

  } else if (lidOpen) {
    if (millis() - lidOpenTime > CLOSE_DELAY) {
      closeLid();
      lidOpen = false;
      wrongBinAlert = false;
    }
  }

  if (!lidOpen && millis() - lastFillRead > FILL_INTERVAL) {
    lastFillDist = measureDist(FILL_TRIG, FILL_ECHO);
    lastFillPct = calcFill(lastFillDist);
    lastFillRead = millis();

    Serial.print(F("{\"event\":\"fill_read\",\"fill\":"));
    Serial.print(lastFillPct);
    Serial.println(F("}"));

    binFull = (lastFillPct >= FULL_PERCENT);
  }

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

  if (millis() - lastWifi > WIFI_INTERVAL) {
    lastWifi = millis();
    sendJSON();
  }

  delay(100);
}
