// Batterisnål temperaturgivare: vakna, mät, skicka bara om det behövs, sov.
#include <Arduino.h>
#include <WiFi.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include <esp_timer.h>

#include "board.h"
#include "logic.h"
#include "net.h"
#include "portal.h"
#include "sensors.h"
#include "store.h"

SET_LOOP_TASK_STACK_SIZE(16 * 1024);  // certifikatkontrollen i setup-läget behöver plats

// Överlever djupsömn men inte strömavbrott eller omstart.
RTC_DATA_ATTR static struct {
  uint8_t announced;  // 0 = discovery inte skickad, annars antal givare + 1
  float last[MAX_SENSORS];
  uint32_t silentMin;
  uint32_t failures, skip;
  uint8_t channel, bssid[6];
} rtc;

static volatile bool buttonPressed = false;
static void IRAM_ATTR onButton() { buttonPressed = true; }

static uint64_t intervalUs = 5 * 60 * 1000000ULL;

void led(uint8_t r, uint8_t g, uint8_t b) {
  // Biblioteket skickar grönt först, kortets lysdiod vill ha rött först.
  neopixelWrite(PIN_LED, g, r, b);
}

void deepSleep(uint64_t us) {
  WiFi.mode(WIFI_OFF);
  // Håll lysdiodens datastift lågt, annars kan den tändas av störningar under sömnen.
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, LOW);
  gpio_hold_en((gpio_num_t)PIN_LED);
  gpio_deep_sleep_hold_en();
  esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_BUTTON, 0);
  if (us) esp_sleep_enable_timer_wakeup(us);
  else esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
  esp_deep_sleep_start();
  for (;;) {}
}

// Sov resten av intervallet så att mätningarna kommer med jämna mellanrum.
static void sleepUntilNext() {
  uint64_t awake = esp_timer_get_time();
  deepSleep(awake + 1000000 < intervalUs ? intervalUs - awake : 1000000);
}

static std::vector<float> measure(const std::vector<std::string>& ids) {
  std::vector<float> t;
  for (int attempt = 0; attempt < 2; attempt++) {
    sensorsConvert();
    esp_sleep_enable_timer_wakeup((CONVERT_MS + 20) * 1000ULL);
    esp_light_sleep_start();
    t = sensorsRead(ids);
    if (!looksLikePowerOn(t)) break;
  }
  return t;
}

static bool sendNow(const Config& cfg, const std::vector<float>& temps) {
  std::string err;
  ApHint hint;
  hint.channel = rtc.channel;
  memcpy(hint.bssid, rtc.bssid, 6);
  bool ok = wifiConnect(cfg, &hint, 12000, &buttonPressed, err);
  if (ok) {
    std::vector<Message> msgs;
    if (rtc.announced != temps.size() + 1) msgs = discoveryMessages(cfg, temps.size());
    for (auto& m : valueMessages(cfg, temps, WiFi.RSSI())) msgs.push_back(m);
    ok = mqttSend(cfg, msgs, 12000, &buttonPressed, err);
  }
  if (ok) {
    ApHint ap = wifiCurrentAp();
    rtc.channel = ap.channel;
    memcpy(rtc.bssid, ap.bssid, 6);
  } else {
    rtc.channel = 0;  // sök upp nätet på nytt nästa gång
    Serial.printf("Kunde inte skicka: %s\n", err.c_str());
  }
  return ok;
}

static void cycle(Config& cfg) {
  if (cfg.sensors.empty()) cfg.sensors = sensorsFind();  // ingen givare var inkopplad vid setup
  std::vector<float> temps = measure(cfg.sensors);
  for (size_t i = 0; i < temps.size(); i++) Serial.printf("Givare %u: %.2f\n", (unsigned)i + 1, temps[i]);

  rtc.silentMin += cfg.intervalMin;
  if (rtc.skip) {
    rtc.skip--;
    return;
  }
  bool due = rtc.announced != temps.size() + 1 || rtc.failures || shouldSend(temps, rtc.last, cfg.delta, rtc.silentMin, cfg.maxSilentMin);
  if (!due) return;

  if (sendNow(cfg, temps)) {
    rtc.announced = temps.size() + 1;
    rtc.silentMin = rtc.failures = 0;
    for (size_t i = 0; i < MAX_SENSORS; i++) rtc.last[i] = i < temps.size() ? temps[i] : NAN;
  } else if (!buttonPressed) {
    rtc.failures++;
    rtc.skip = backoffCycles(rtc.failures, cfg.intervalMin);
  }
}

void setup() {
  bool fromButton = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT0;
  setCpuFrequencyMhz(80);  // lägsta som wifi klarar
  gpio_deep_sleep_hold_dis();
  gpio_hold_dis((gpio_num_t)PIN_LED);
  rtc_gpio_deinit((gpio_num_t)PIN_BUTTON);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);  // vänta inte på en dator som inte är ansluten

  Config cfg = loadConfig();
  if (fromButton || !cfg.complete()) runPortal(cfg);

  intervalUs = cfg.intervalMin * 60 * 1000000ULL;
  attachInterrupt(PIN_BUTTON, onButton, FALLING);

  // Skyddsnät: vad som än hänger sig ska det inte tömma batteriet.
  esp_timer_handle_t guard;
  esp_timer_create_args_t args = {};
  args.callback = [](void*) {
    esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_BUTTON, 0);
    esp_deep_sleep(intervalUs);
  };
  esp_timer_create(&args, &guard);
  esp_timer_start_once(guard, 60 * 1000000ULL);

  cycle(cfg);

  if (buttonPressed) {
    esp_timer_stop(guard);
    detachInterrupt(PIN_BUTTON);
    runPortal(cfg);
  }
  sleepUntilNext();
}

void loop() {}
