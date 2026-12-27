#pragma once
#include <stdint.h>

// Waveshare ESP32-S3-Zero
constexpr uint8_t PIN_ONEWIRE = 4;   // DS18B20 data, 4,7 kohm till 3V3
constexpr uint8_t PIN_BUTTON  = 0;   // BOOT, 10 kohm pull-up på kortet, kan väcka ur djupsömn
constexpr uint8_t PIN_LED     = 21;  // WS2812, färgordning RGB (inte GRB)

// Lösenord till setup-nätet tills användaren valt ett eget.
constexpr const char* DEFAULT_SETUP_PASS = "tempgivare";
