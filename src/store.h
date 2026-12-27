#pragma once
#include "config.h"

Config loadConfig();
bool saveConfig(const Config& c);
void eraseConfig();

// Kontrollerar att certifikat och nyckel går att läsa och hör ihop. Tom sträng = ok.
std::string checkPem(const Config& c);
