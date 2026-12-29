#include "portal.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>

#include "board.h"
#include "logic.h"
#include "net.h"
#include "sensors.h"
#include "store.h"

extern const char INDEX_HTML[] asm("_binary_web_index_html_start");

static constexpr uint32_t IDLE_CONFIGURED_MS = 10 * 60 * 1000;
static constexpr uint32_t IDLE_NEW_MS = 15 * 60 * 1000;
static constexpr uint32_t IDLE_DONE_MS = 2 * 60 * 1000;
static constexpr uint32_t RESET_HOLD_MS = 8000;

enum class Test : uint8_t { Idle, Wifi, Mqtt, Ok, Failed };

static WebServer web(80);
static DNSServer dnsServer;
static Config active;     // det som är sparat
static Config candidate;  // det som testas
static std::vector<float> temps;
static uint32_t lastRequest;

static volatile Test testState = Test::Idle;
static std::string testError;

// Testet körs i en egen uppgift så att webbsidan svarar under tiden. Uppgiften läser bara
// candidate och temps, som ingen annan rör förrän taskDone är satt.
static volatile bool taskDone, taskOk;
static std::string taskError;

static bool testing() { return testState == Test::Wifi || testState == Test::Mqtt; }

static void sendJson(int code, JsonDocument& d) {
  lastRequest = millis();
  std::string s;
  serializeJson(d, s);
  web.sendHeader("Cache-Control", "no-store");
  web.send(code, "application/json", s.c_str());
}

static void sendError(int code, const std::string& msg) {
  JsonDocument d;
  d["error"] = msg;
  sendJson(code, d);
}

static void handleConfig() {
  JsonDocument d;
  toJson(active, d.to<JsonObject>(), false);
  d["id"] = active.id;
  d["configured"] = active.complete();
  d["default_setup_pass"] = active.setupPass == DEFAULT_SETUP_PASS;
  sendJson(200, d);
}

static void handleStatus() {
  static const char* names[] = {"idle", "wifi", "mqtt", "ok", "failed"};
  JsonDocument d;
  Test t = testState;
  d["test"] = names[(int)t];
  if (t == Test::Failed) d["error"] = testError;
  JsonArray a = d["temps"].to<JsonArray>();
  for (float v : temps) {
    if (isnan(v)) a.add(nullptr);
    else a.add(roundf(v * 10) / 10.0);
  }
  sendJson(200, d);
}

static void handleScan() {
  if (testing()) return sendError(409, "Ett test pågår.");
  int n = WiFi.scanComplete();
  JsonDocument d;
  if (n == WIFI_SCAN_FAILED) WiFi.scanNetworks(true);
  d["done"] = n >= 0;
  JsonArray a = d["networks"].to<JsonArray>();
  for (int i = 0; i < n; i++) {
    String ssid = WiFi.SSID(i);
    if (ssid.isEmpty()) continue;
    bool dup = false;
    for (int j = 0; j < i; j++) dup |= WiFi.SSID(j) == ssid;  // listan är sorterad på styrka
    if (dup) continue;
    JsonObject o = a.add<JsonObject>();
    o["ssid"] = ssid;
    o["rssi"] = WiFi.RSSI(i);
    o["open"] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
  }
  if (n >= 0) WiFi.scanDelete();
  sendJson(200, d);
}

static void testTask(void*) {
  static const volatile bool never = false;
  taskError.clear();
  // En pågående nätverkssökning blockerar anslutningen.
  for (int i = 0; i < 80 && WiFi.scanComplete() == WIFI_SCAN_RUNNING; i++) delay(100);
  WiFi.disconnect();
  delay(100);
  bool ok = wifiConnect(candidate, nullptr, 20000, &never, taskError);
  if (ok) {
    testState = Test::Mqtt;
    std::vector<Message> msgs = discoveryMessages(candidate, candidate.sensors.size());
    for (auto& m : valueMessages(candidate, temps, WiFi.RSSI())) msgs.push_back(m);
    ok = mqttSend(candidate, msgs, 15000, &never, taskError);
  }
  WiFi.disconnect();  // setup-nätet är kvar
  taskOk = ok;
  taskDone = true;
  vTaskDelete(nullptr);
}

static void finishTest() {
  taskDone = false;
  bool ok = taskOk;
  testError = taskError;
  if (ok) {
    active = candidate;
    if (!saveConfig(active)) {
      ok = false;
      testError = "Allt fungerade, men inställningarna kunde inte sparas i flashminnet.";
    }
  }
  testState = ok ? Test::Ok : Test::Failed;
  led(ok ? 0 : 30, ok ? 30 : 0, 0);
  lastRequest = millis();
}

static void handleTest() {
  if (testing()) return sendError(409, "Ett test pågår redan.");
  JsonDocument d;
  if (deserializeJson(d, web.arg("plain")) || !d.is<JsonObject>()) return sendError(400, "Kunde inte läsa formuläret.");
  d.remove("sensors");
  candidate = active;
  applyJson(candidate, d.as<JsonObjectConst>());
  std::string err = validate(candidate);
  if (err.empty()) err = checkPem(candidate);
  if (!err.empty()) return sendError(400, err);
  testState = Test::Wifi;
  led(25, 15, 0);
  JsonDocument ok;
  ok["test"] = "wifi";
  sendJson(200, ok);
  if (xTaskCreate(testTask, "test", 10240, nullptr, 1, nullptr) != pdPASS) {
    testError = "Slut på minne, starta om givaren.";
    testState = Test::Failed;
  }
}

static void handleSaveAnyway() {
  if (testState != Test::Failed) return sendError(409, "Inget att spara.");
  if (!saveConfig(candidate)) return sendError(500, "Kunde inte spara i flashminnet.");
  active = candidate;
  testState = Test::Ok;
  JsonDocument d;
  d["saved"] = true;
  sendJson(200, d);
}

static void restart() {
  led(0, 0, 0);
  delay(300);  // hinner få iväg svaret
  WiFi.mode(WIFI_OFF);
  ESP.restart();
  for (;;) {}
}

static void handleStart() {
  if (testing()) return sendError(409, "Ett test pågår.");
  if (!active.complete()) return sendError(409, "Spara inställningarna först.");
  JsonDocument d;
  d["started"] = true;
  sendJson(200, d);
  restart();
}

static void pollSensors() {
  static uint32_t started = 0;
  static bool converting = false;
  uint32_t now = millis();
  // Temperaturerna används av testet, så låt dem vara under tiden.
  if (testing()) return;
  if (converting && now - started > CONVERT_MS + 50) {
    temps = sensorsRead(active.sensors);
    converting = false;
  } else if (!converting && now - started > 4000) {
    auto slots = assignSlots(active.sensors, sensorsFind());
    if (slots != active.sensors) {
      active.sensors = slots;
      if (active.complete()) saveConfig(active);
    }
    sensorsConvert();
    started = now;
    converting = true;
  }
}

static void pollButton() {
  static uint32_t downSince = 0;
  if (digitalRead(PIN_BUTTON) == HIGH) {
    downSince = 0;
  } else if (!downSince) {
    downSince = millis();
  } else if (millis() - downSince > RESET_HOLD_MS && !testing()) {
    eraseConfig();
    for (int i = 0; i < 5; i++) {
      led(40, 0, 0);
      delay(150);
      led(0, 0, 0);
      delay(150);
    }
    restart();
  }
}

void runPortal(Config cfg) {
  active = std::move(cfg);
  temps.assign(active.sensors.size(), NAN);
  led(0, 0, 30);

  WiFi.persistent(false);
  WiFi.mode(WIFI_AP_STA);
  WiFi.setAutoReconnect(false);
  std::string ap = "Tempgivare-" + active.id;
  WiFi.softAP(ap.c_str(), active.setupPass.c_str());
  delay(100);
  dnsServer.start(53, "*", WiFi.softAPIP());  // alla namn leder hit så att telefonen öppnar sidan själv
  Serial.printf("Setup: anslut till %s och öppna http://%s\n", ap.c_str(), WiFi.softAPIP().toString().c_str());
  WiFi.scanNetworks(true);

  web.on("/", HTTP_GET, [] {
    web.sendHeader("Cache-Control", "no-store");
    web.send_P(200, "text/html; charset=utf-8", INDEX_HTML);
  });
  web.on("/api/config", HTTP_GET, handleConfig);
  web.on("/api/status", HTTP_GET, handleStatus);
  web.on("/api/scan", HTTP_GET, handleScan);
  web.on("/api/test", HTTP_POST, handleTest);
  web.on("/api/save", HTTP_POST, handleSaveAnyway);
  web.on("/api/start", HTTP_POST, handleStart);
  web.onNotFound([] {
    web.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/");
    web.send(302, "text/plain", "");
  });
  web.begin();

  lastRequest = millis();
  for (;;) {
    dnsServer.processNextRequest();
    web.handleClient();
    pollSensors();
    pollButton();
    if (taskDone) finishTest();
    if (testing()) lastRequest = millis();
    // Webbsidan frågar efter status så länge den syns, och det räknas som aktivitet.
    uint32_t limit = testState == Test::Ok ? IDLE_DONE_MS : active.complete() ? IDLE_CONFIGURED_MS : IDLE_NEW_MS;
    if (millis() - lastRequest > limit) {
      if (active.complete()) restart();
      deepSleep(0);
    }
    delay(2);
  }
}
