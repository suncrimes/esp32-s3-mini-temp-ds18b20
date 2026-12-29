#pragma once
// Beslutslogik och MQTT-meddelanden. Ren C++, testas på datorn.
#include <stdint.h>
#include <string>
#include <vector>

#include "config.h"

struct Message {
  std::string topic, payload;
};

// Behåller givarnas platser. En ny givare tar platsen efter en som försvunnit
// (byte av trasig givare), annars nästa lediga.
std::vector<std::string> assignSlots(const std::vector<std::string>& known, const std::vector<std::string>& found);

// NAN = givaren svarar inte.
bool shouldSend(const std::vector<float>& now, const float* last, float delta, uint32_t silentMin, uint32_t maxSilentMin);

// Antal mätningar att hoppa över sändning efter n misslyckade försök i rad (högst ca en timme).
uint32_t backoffCycles(uint32_t failures, uint32_t intervalMin);

Message stateMessage(const Config& c, const std::vector<float>& temps, int rssi);
// Allt som skickas vid en mätning: en topic per värde med bara siffran, och JSON-meddelandet.
std::vector<Message> valueMessages(const Config& c, const std::vector<float>& temps, int rssi);
std::vector<Message> discoveryMessages(const Config& c, size_t sensorCount);
