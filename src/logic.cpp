#include "logic.h"

#include <algorithm>
#include <math.h>
#include <stdio.h>

static bool has(const std::vector<std::string>& v, const std::string& s) {
  return std::find(v.begin(), v.end(), s) != v.end();
}

static std::string stateKey(size_t i) { return i == 0 ? "temperature" : "temperature_" + std::to_string(i + 1); }

std::vector<std::string> assignSlots(const std::vector<std::string>& known, const std::vector<std::string>& found) {
  std::vector<std::string> slots = known;
  for (auto& f : found) {
    if (has(slots, f)) continue;
    auto dead = std::find_if(slots.begin(), slots.end(), [&](const std::string& s) { return !has(found, s); });
    if (dead != slots.end()) *dead = f;
    else if (slots.size() < MAX_SENSORS) slots.push_back(f);
  }
  return slots;
}

bool shouldSend(const std::vector<float>& now, const float* last, float delta, uint32_t silentMin, uint32_t maxSilentMin) {
  if (silentMin >= maxSilentMin) return true;
  for (size_t i = 0; i < now.size(); i++) {
    if (isnan(now[i]) != isnan(last[i])) return true;
    // Liten marginal så att 0,2 grader räknas som 0,2 trots avrundning.
    if (!isnan(now[i]) && fabsf(now[i] - last[i]) >= delta - 0.001f) return true;
  }
  return false;
}

uint32_t backoffCycles(uint32_t failures, uint32_t intervalMin) {
  if (failures == 0) return 0;
  uint32_t cycles = (1u << std::min<uint32_t>(failures - 1, 6)) - 1;
  return std::min(cycles, 60 / std::max<uint32_t>(intervalMin, 1));
}

Message stateMessage(const Config& c, const std::vector<float>& temps, int rssi) {
  JsonDocument d;
  for (size_t i = 0; i < temps.size(); i++) {
    if (isnan(temps[i])) d[stateKey(i)] = nullptr;
    else d[stateKey(i)] = round(temps[i] * 100.0) / 100.0;
  }
  d["rssi"] = rssi;
  Message m{c.topic + "/state", ""};
  serializeJson(d, m.payload);
  return m;
}

std::vector<Message> valueMessages(const Config& c, const std::vector<float>& temps, int rssi) {
  std::vector<Message> out;
  for (size_t i = 0; i < temps.size(); i++) {
    char s[16] = "";  // tomt meddelande tar bort det sparade värdet ur brokern när givaren inte svarar
    if (!isnan(temps[i])) snprintf(s, sizeof s, "%.2f", temps[i]);
    out.push_back({c.topic + "/" + stateKey(i), s});
  }
  out.push_back({c.topic + "/rssi", std::to_string(rssi)});
  out.push_back(stateMessage(c, temps, rssi));
  return out;
}

std::vector<Message> discoveryMessages(const Config& c, size_t sensorCount) {
  std::vector<Message> out;
  if (!c.ha) return out;
  const std::string dev = "tempgivare_" + c.id;
  auto add = [&](const std::string& key, const std::string& name, const char* cls, const char* unit, int decimals, bool diag) {
    JsonDocument d;
    d["name"] = name;
    d["unique_id"] = dev + "_" + key;
    d["state_topic"] = c.topic + "/state";
    d["value_template"] = "{{ value_json." + key + " }}";
    d["device_class"] = cls;
    d["state_class"] = "measurement";
    d["unit_of_measurement"] = unit;
    d["suggested_display_precision"] = decimals;
    if (diag) d["entity_category"] = "diagnostic";
    // Blir "otillgänglig" när två hela perioder uteblivit.
    d["expire_after"] = c.maxSilentMin * 120 + c.intervalMin * 60 + 60;
    JsonObject o = d["device"].to<JsonObject>();
    o["identifiers"][0] = dev;
    o["name"] = c.name;
    o["manufacturer"] = "Waveshare";
    o["model"] = "ESP32-S3-Zero + DS18B20";
    Message m{c.haPrefix + "/sensor/" + dev + "/" + key + "/config", ""};
    serializeJson(d, m.payload);
    out.push_back(m);
  };
  for (size_t i = 0; i < sensorCount; i++)
    add(stateKey(i), i == 0 ? "Temperatur" : "Temperatur " + std::to_string(i + 1), "temperature", "°C", 1, false);
  add("rssi", "Wifi-signal", "signal_strength", "dBm", 0, true);
  return out;
}
