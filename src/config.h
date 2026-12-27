#pragma once
// Inställningar: ren C++ utan Arduino-beroenden så att den kan testas på datorn.
#include <ArduinoJson.h>
#include <stdint.h>
#include <string>
#include <vector>

constexpr size_t MAX_SENSORS = 4;
constexpr size_t MAX_PEM = 8192;

enum class Tls : uint8_t { None, PublicCa, OwnCa };

struct Config {
  std::string id;  // sex hextecken ur MAC-adressen, sparas inte
  std::string name;

  std::string wifiSsid, wifiPass;
  std::string ip, mask, gateway, dns;  // tomt ip = DHCP

  std::string host;
  uint16_t port = 1883;
  Tls tls = Tls::None;
  bool skipNameCheck = false;
  std::string ca, cert, key;
  std::string user, pass, clientId, topic;

  bool ha = true;
  std::string haPrefix = "homeassistant";

  uint32_t intervalMin = 5;   // mät så här ofta
  uint32_t maxSilentMin = 30; // skicka minst så här ofta
  float delta = 0.2f;         // skicka direkt vid minst så stor ändring

  std::string setupPass;
  std::vector<std::string> sensors;  // ROM-id, platsen i listan styr namnet

  bool complete() const { return !wifiSsid.empty() && !host.empty(); }
};

Config defaultConfig(const std::string& id, const std::string& setupPass);

// Uppdaterar bara de fält som finns i JSON-objektet.
void applyJson(Config& c, JsonObjectConst o);

// Tom sträng = giltig, annars felmeddelande till användaren.
std::string validate(const Config& c);

// secrets=true: för lagring. false: för webbsidan, hemligheter ersätts av has_*-flaggor.
void toJson(const Config& c, JsonObject o, bool secrets);
