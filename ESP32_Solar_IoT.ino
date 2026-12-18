// ESP32-S3 SOLAR PANEL MONITOR
// Sensors : BH1750 (light), INA219 (voltage / current), temperature probe
// Sends to: ThingSpeak and/or Google Sheets over WiFi  (+ optional Bluetooth for the dashboard page)
//
// WIRING
//   BH1750 & INA219 : VCC -> 3V3, GND -> GND, SDA -> GPIO1, SCL -> GPIO2
//   DS18B20 probe   : VCC -> 3V3, GND -> GND, DATA -> GPIO4 (+ 4.7k resistor between DATA and 3V3)
//   Solar panel     : panel (+) -> INA219 VIN+ ,  INA219 VIN- -> load (+) ,  load (-) -> panel (-) and ESP32 GND
//
// STEP 1: fill in the SETTINGS below.   STEP 2: upload.   STEP 3: open Serial Monitor (115200).

// =====================  SETTINGS  =====================
const char* WIFI_SSID = "YOUR_WIFI_NAME";        // must be a 2.4 GHz network
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";

// ---- ThingSpeak (remove the // to turn on) ----
#define USE_THINGSPEAK
const char* TS_API_KEY = "YOUR_THINGSPEAK_WRITE_API_KEY";
#define TS_INTERVAL_MS 20000UL                   // free account: minimum 15 s

// ---- Google Sheets (remove the // to turn on) ----
//#define USE_GSHEETS
const char* GS_URL    = "YOUR_APPS_SCRIPT_WEB_APP_URL";   // ends with /exec
const char* GS_SECRET = "YOUR_SECRET_WORD";               // same word as in the Apps Script
#define GS_INTERVAL_MS 60000UL                   // one row per minute

// ---- Bluetooth for the dashboard page (put // in front to turn off) ----
#define USE_BLE

// Panel area in cm2 for efficiency (0 = skip efficiency)
#define PANEL_AREA_CM2 0

// Temperature sensor (keep only ONE line)
#define USE_DS18B20          // metal probe on a cable. If none is found, chip temperature is used
// #define USE_MAX6675
// #define USE_INTERNAL_TEMP

#define I2C_SDA 1
#define I2C_SCL 2
// =====================================================

#include <Wire.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <BH1750.h>
#include <Adafruit_INA219.h>

#ifdef USE_BLE
  #include <BLEDevice.h>
  #include <BLEServer.h>
  #include <BLEUtils.h>
  #include <BLE2902.h>
  #define BLE_NAME "ESP32-Sensors"
  #define SERVICE_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
  #define RX_UUID      "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
  #define TX_UUID      "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"
  BLECharacteristic* txChar;
  bool bleConnected = false;
#endif

#ifdef USE_DS18B20
  #include <OneWire.h>
  #include <DallasTemperature.h>
  #define ONE_WIRE_PIN 4
  OneWire oneWire(ONE_WIRE_PIN);
  DallasTemperature ds18b20(&oneWire);
#endif

#ifdef USE_MAX6675
  #include <max6675.h>
  #define TC_SCK 12
  #define TC_CS  10
  #define TC_SO  13
  MAX6675 thermocouple(TC_SCK, TC_CS, TC_SO);
#endif

BH1750 lightMeter(0x23);
Adafruit_INA219 ina219;

bool bhOK = false, inaOK = false, tempFromChip = false, haveData = false;
unsigned long lastRead = 0, lastRetry = 0, lastEnergy = 0, lastTS = 0, lastGS = 0, lastWiFi = 0;
double energy_mWh = 0;

// latest values (used by the uploaders)
float g_lux = NAN, g_v = NAN, g_mA = NAN, g_mW = NAN, g_t = NAN, g_eff = NAN;

bool configured(const char* s) { return strncmp(s, "YOUR", 4) != 0 && strlen(s) > 0; }

// ---------- Bluetooth ----------
#ifdef USE_BLE
class ServerCB : public BLEServerCallbacks {
  void onConnect(BLEServer* s) override { bleConnected = true; Serial.println("BLE connected"); }
  void onDisconnect(BLEServer* s) override {
    bleConnected = false;
    Serial.println("BLE disconnected - advertising again");
    BLEDevice::startAdvertising();
  }
};
class RxCB : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    auto v = c->getValue();
    if (v.length() > 0 && (v[0] == 'R' || v[0] == 'r')) { energy_mWh = 0; Serial.println("Energy counter reset"); }
  }
};
void bleSend(const String& s) {
  for (size_t i = 0; i < s.length(); i += 20) {
    String part = s.substring(i, i + 20);
    txChar->setValue((uint8_t*)part.c_str(), part.length());
    txChar->notify();
    delay(8);
  }
}
void setupBLE() {
  BLEDevice::init(BLE_NAME);
  BLEDevice::setMTU(185);
  BLEServer* server = BLEDevice::createServer();
  server->setCallbacks(new ServerCB());
  BLEService* svc = server->createService(SERVICE_UUID);
  txChar = svc->createCharacteristic(TX_UUID, BLECharacteristic::PROPERTY_NOTIFY);
  txChar->addDescriptor(new BLE2902());
  BLECharacteristic* rxChar = svc->createCharacteristic(
      RX_UUID, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  rxChar->setCallbacks(new RxCB());
  svc->start();
  BLEAdvertising* adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(SERVICE_UUID);
  adv->setScanResponse(true);
  BLEDevice::startAdvertising();
  Serial.println("BLE advertising as \"" BLE_NAME "\"");
}
#endif

// ---------- sensors ----------
void initBH1750() {
  bhOK = lightMeter.begin(BH1750::CONTINUOUS_HIGH_RES_MODE);
  if (bhOK) lightMeter.setMTreg(32);        // allows strong sunlight readings
  Serial.println(bhOK ? "BH1750 OK" : "BH1750 FAILED - check wiring");
}
void initINA219() {
  inaOK = ina219.begin();
  Serial.println(inaOK ? "INA219 OK" : "INA219 FAILED - check wiring");
}
float readTemp() {
#ifdef USE_DS18B20
  if (!tempFromChip) {
    float t = ds18b20.getTempCByIndex(0);
    ds18b20.requestTemperatures();
    if (t != DEVICE_DISCONNECTED_C && t != 85.0) return t;
    return NAN;
  }
  return temperatureRead();
#elif defined(USE_MAX6675)
  return thermocouple.readCelsius();
#else
  return temperatureRead();
#endif
}
String f(float v, int d) { return isnan(v) ? "nan" : String(v, d); }

// ---------- WiFi ----------
void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("Connecting to WiFi");
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) { delay(500); Serial.print("."); }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("\nWiFi connected, IP: "); Serial.println(WiFi.localIP());
  } else {
    Serial.println("\nWiFi NOT connected yet - will keep trying");
  }
}

// ---------- uploads ----------
String field(const char* name, float v, int d) {
  return isnan(v) ? String("") : String("&") + name + "=" + String(v, d);
}

void uploadThingSpeak() {
#ifdef USE_THINGSPEAK
  if (!configured(TS_API_KEY)) { Serial.println("ThingSpeak: set TS_API_KEY first"); return; }
  String url = String("http://api.thingspeak.com/update?api_key=") + TS_API_KEY +
               field("field1", g_lux, 1) + field("field2", g_v, 3) + field("field3", g_mA, 1) +
               field("field4", g_mW, 1)  + field("field5", g_t, 1) +
               field("field6", (float)energy_mWh, 3) + field("field7", g_eff, 1);
  HTTPClient http;
  http.setTimeout(8000);
  http.begin(url);
  int code = http.GET();
  String body = http.getString();
  http.end();
  Serial.printf("ThingSpeak: HTTP %d, entry %s %s\n", code, body.c_str(),
                (code == 200 && body == "0") ? "(rejected - sending too fast?)" : "");
#endif
}

void uploadGoogleSheets() {
#ifdef USE_GSHEETS
  if (!configured(GS_URL) || !configured(GS_SECRET)) { Serial.println("Google Sheets: set GS_URL and GS_SECRET first"); return; }
  String url = String(GS_URL) + "?key=" + GS_SECRET +
               "&l=" + (isnan(g_lux) ? "" : String(g_lux, 1)) +
               "&v=" + (isnan(g_v)   ? "" : String(g_v, 3)) +
               "&i=" + (isnan(g_mA)  ? "" : String(g_mA, 1)) +
               "&p=" + (isnan(g_mW)  ? "" : String(g_mW, 1)) +
               "&t=" + (isnan(g_t)   ? "" : String(g_t, 1)) +
               "&e=" + String(energy_mWh, 3) +
               "&eff=" + (isnan(g_eff) ? "" : String(g_eff, 1));
  WiFiClientSecure client;
  client.setInsecure();                      // simple; skips certificate check
  HTTPClient http;
  http.setTimeout(10000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.begin(client, url);
  int code = http.GET();
  Serial.printf("Google Sheets: HTTP %d\n", code);
  http.end();
#endif
}

// ---------- main ----------
void setup() {
  Serial.begin(115200);
  delay(1000);

  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(100000);
  delay(100);
  initBH1750();
  initINA219();

#ifdef USE_DS18B20
  ds18b20.begin();
  ds18b20.setWaitForConversion(false);
  ds18b20.requestTemperatures();
  int n = ds18b20.getDeviceCount();
  Serial.printf("DS18B20 probes found: %d\n", n);
  if (n == 0) { tempFromChip = true; Serial.println("No probe found - using chip temperature"); }
#elif defined(USE_INTERNAL_TEMP)
  tempFromChip = true;
#endif

  connectWiFi();
#ifdef USE_BLE
  setupBLE();
#endif
  lastEnergy = millis();
}

void loop() {
  unsigned long now = millis();

  // ---- read sensors once per second ----
  if (now - lastRead >= 1000) {
    lastRead = now;
    float lux = NAN, v = NAN, mA = NAN, mW = NAN;

    if (bhOK) {
      float l = lightMeter.readLightLevel();
      if (l < 0) bhOK = false; else lux = l;
    }
    if (inaOK) {
      v  = ina219.getBusVoltage_V() + ina219.getShuntVoltage_mV() / 1000.0;
      mA = ina219.getCurrent_mA();
      mW = v * mA;
      if (mW < 0) mW = 0;
    }
    float t = readTemp();

    double dtHours = (now - lastEnergy) / 3600000.0;
    lastEnergy = now;
    if (!isnan(mW)) energy_mWh += mW * dtHours;

    float eff = NAN;
#if PANEL_AREA_CM2 > 0
    if (!isnan(lux) && lux > 100 && !isnan(mW)) {
      float irr = lux / 120.0;                              // W/m2 (sunlight estimate)
      float pin_mW = irr * (PANEL_AREA_CM2 / 10000.0) * 1000.0;
      eff = mW / pin_mW * 100.0;
    }
#endif

    g_lux = lux; g_v = v; g_mA = mA; g_mW = mW; g_t = t; g_eff = eff;
    haveData = true;

    String line = "L:" + f(lux, 1) + " V:" + f(v, 3) + " I:" + f(mA, 1) +
                  " P:" + f(mW, 1) + " T:" + f(t, 1) +
                  " E:" + String(energy_mWh, 3) + " TS:" + String(tempFromChip ? 1 : 0) + "\n";
    Serial.print(line);
#ifdef USE_BLE
    if (bleConnected) bleSend(line);
#endif
  }

  // ---- keep WiFi alive ----
  if (WiFi.status() != WL_CONNECTED && now - lastWiFi >= 10000) {
    lastWiFi = now;
    Serial.println("WiFi lost - reconnecting");
    WiFi.reconnect();
  }

  // ---- uploads ----
  if (haveData && WiFi.status() == WL_CONNECTED) {
#ifdef USE_THINGSPEAK
    if (now - lastTS >= TS_INTERVAL_MS) { lastTS = now; uploadThingSpeak(); }
#endif
#ifdef USE_GSHEETS
    if (now - lastGS >= GS_INTERVAL_MS) { lastGS = now; uploadGoogleSheets(); }
#endif
  }

  // ---- retry failed I2C sensors every 5 s ----
  if (now - lastRetry >= 5000) {
    lastRetry = now;
    if (!bhOK)  initBH1750();
    if (!inaOK) initINA219();
  }
}
