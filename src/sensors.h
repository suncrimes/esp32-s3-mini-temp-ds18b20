#pragma once
#include <string>
#include <vector>

// ROM-id för alla DS18B20 på bussen.
std::vector<std::string> sensorsFind();

// Starta mätning på alla givare, tar 750 ms.
constexpr uint32_t CONVERT_MS = 750;
void sensorsConvert();

// Läs resultatet i samma ordning som ids. NAN = inget giltigt svar.
std::vector<float> sensorsRead(const std::vector<std::string>& ids);

// DS18B20 svarar exakt 85,0 om den startat om innan mätningen blev klar.
bool looksLikePowerOn(const std::vector<float>& temps);
