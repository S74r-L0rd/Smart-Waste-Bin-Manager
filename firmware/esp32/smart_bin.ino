// ============================================================
// Smart Waste Bin — XIAO ESP32S3 Sense
// CITS5506 IoT — Group 3 — Semester 1, 2026
//
//   SENSOR 1 — Proximity  D1=TRIG  D2=ECHO
//   SENSOR 2 — Fill level  D3=TRIG  D4=ECHO
//   D5 = Servo (lid)
//   SDA/SCL = PiicoDev SSD1306 OLED
//   Built-in OV2640 camera = waste classification (TFLite)
//
// ── WOKWI SIMULATION NOTE ────────────────────────────────────
//   Uses board-esp32-devkit-v1 as closest equivalent.
//   Simulation pins: D13/D14 (prox), D26/D27 (fill), D18 (servo)
//   OLED: board-ssd1306 via D21(SDA)/D22(SCL)
//   Camera not simulated — classification stubs cycle through types.
// ============================================================

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ESP32Servo.h>
#include <WiFi.h>
#include <HTTPClient.h>

#define WOKWI_MODE true   // set false on real XIAO ESP32S3 hardware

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
  const int PROX_TRIG  = 13;
  const int PROX_ECHO  = 14;
  const int FILL_TRIG  = 26;
  const int FILL_ECHO  = 27;
  const int SERVO_PIN  = 18;
#else
  const int PROX_TRIG  = 1;
  const int PROX_ECHO  = 2;
  const int FILL_TRIG  = 3;
  const int FILL_ECHO  = 4;
  const int SERVO_PIN  = 5;
#endif

const int PROX_CM      = 30;
const int BIN_DEPTH_CM = 490;
const int FULL_PERCENT = 80;

const unsigned long CLOSE_DELAY   = 5000;
const unsigned long FILL_INTERVAL = 1000;
const unsigned long OLED_INTERVAL = 500;
const unsigned long WIFI_INTERVAL = 1000;

enum WasteType {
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
bool lidWaitingToClose = false;
bool wrongBinAlert     = false;
bool wifiConnected     = false;

unsigned long lidOpenTime  = 0;
unsigned long lastFillRead = 0;
unsigned long lastOLED     = 0;
unsigned long lastWifi     = 0;

int lastFillPct = 0;
uint32_t lastFillDist = 0;
WasteType lastClassification = UNKNOWN;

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

WasteType classifyWaste() {
#if WOKWI_MODE
  static int stub = 0;
  stub = (stub + 1) % 4;
  return (WasteType)stub;
#else
  // Replace this with actual TFLite inference on OV2640 frame.
  return UNKNOWN;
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
  lidWaitingToClose = false;
}

void closeLid() {
  lidServo.write(0);
  lidWaitingToClose = false;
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

  if (BIN_ACCEPTS == 0 || (int)lastClassification == BIN_ACCEPTS) {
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

void updateOLED(uint32_t proxDist) {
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
  display.print(F("Person: "));
  display.print(proxDist);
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

void sendJSON(uint32_t proxDist) {
  const char* lidState = lidOpen ? "open" : "closed";

  String detectedWaste = String(WASTE_LABELS[lastClassification]);
  String acceptedType = getAcceptedTypeLabel();

  String result;

  if (BIN_ACCEPTS == 0 || (int)lastClassification == BIN_ACCEPTS) {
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

  pinMode(PROX_TRIG, OUTPUT);
  pinMode(PROX_ECHO, INPUT);

  pinMode(FILL_TRIG, OUTPUT);
  pinMode(FILL_ECHO, INPUT);

  lidServo.attach(SERVO_PIN);
  closeLid();

  lastFillDist = measureDist(FILL_TRIG, FILL_ECHO);
  lastFillPct = calcFill(lastFillDist);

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
  uint32_t proxDist = measureDist(PROX_TRIG, PROX_ECHO);
  bool near = (proxDist < (uint32_t)PROX_CM);

  if (near && !lidOpen) {
    lastClassification = classifyWaste();

    showClassification();

    bool accepted = (BIN_ACCEPTS == 0) || ((int)lastClassification == BIN_ACCEPTS);

    if (accepted) {
      openLid();
      lidOpen = true;
      wrongBinAlert = false;
    } else {
      rejectedCount++;
      wrongBinAlert = true;
    }

  } else if (!near && lidOpen) {
    if (!lidWaitingToClose) {
      lidWaitingToClose = true;
      lidOpenTime = millis();
    }

    if (millis() - lidOpenTime > CLOSE_DELAY) {
      closeLid();
      lidOpen = false;
      wrongBinAlert = false;
    }

  } else if (near && lidOpen) {
    lidWaitingToClose = false;

  } else if (!near) {
    wrongBinAlert = false;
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
      updateOLED(proxDist);
    }
  }

  if (millis() - lastWifi > WIFI_INTERVAL) {
    lastWifi = millis();
    sendJSON(proxDist);
  }

  delay(100);
}