#pragma once
#include <stdint.h>

#include "logic.h"

struct ApHint {  // senaste accesspunkten, sparar en kanalsökning per sändning
  uint8_t channel = 0;
  uint8_t bssid[6] = {};
};

// Båda avbryts om *cancel blir sann. Vid fel får err ett meddelande till användaren.
bool wifiConnect(const Config& c, const ApHint* hint, uint32_t timeoutMs, const volatile bool* cancel, std::string& err);
ApHint wifiCurrentAp();
bool mqttSend(const Config& c, const std::vector<Message>& msgs, uint32_t timeoutMs, const volatile bool* cancel, std::string& err);
