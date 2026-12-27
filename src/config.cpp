#include "config.h"

#include <math.h>
#include <stdio.h>

static const char* tlsName(Tls t) {
  return t == Tls::OwnCa ? "ca" : t == Tls::PublicCa ? "public" : "none";
}

static std::string trim(const std::string& s) {
  const char* ws = " \t\r\n";
  size_t a = s.find_first_not_of(ws);
  if (a == std::string::npos) return "";
  return s.substr(a, s.find_last_not_of(ws) - a + 1);
}

Config defaultConfig(const std::string& id, const std::string& setupPass) {
  Config c;
  c.id = id;
  c.name = "Tempgivare " + id;
  c.clientId = "tempgivare-" + id;
  c.topic = "tempgivare/" + id;
  c.setupPass = setupPass;
  return c;
}

void applyJson(Config& c, JsonObjectConst o) {
  auto text = [&](const char* k, std::string& dst) {
    if (o[k].is<const char*>()) dst = trim(o[k].as<std::string>());
  };
  // Lösenord tas exakt som de skrivits, mellanslag kan vara avsiktliga.
  auto raw = [&](const char* k, std::string& dst) {
    if (o[k].is<const char*>()) dst = o[k].as<std::string>();
  };
  text("name", c.name);
  raw("wifi_ssid", c.wifiSsid);
  raw("wifi_pass", c.wifiPass);
  text("ip", c.ip);
  text("mask", c.mask);
  text("gateway", c.gateway);
  text("dns", c.dns);
  text("host", c.host);
  // Utanför giltigt område blir 0 och fastnar i validate().
  if (!o["port"].isNull()) c.port = o["port"].is<uint16_t>() ? o["port"].as<uint16_t>() : 0;
  if (o["tls"].is<const char*>()) {
    std::string t = o["tls"].as<std::string>();
    c.tls = t == "ca" ? Tls::OwnCa : t == "public" ? Tls::PublicCa : Tls::None;
  }
  if (o["skip_name"].is<bool>()) c.skipNameCheck = o["skip_name"];
  text("ca", c.ca);
  text("cert", c.cert);
  text("key", c.key);
  text("user", c.user);
  raw("pass", c.pass);
  text("client_id", c.clientId);
  text("topic", c.topic);
  if (o["ha"].is<bool>()) c.ha = o["ha"];
  text("ha_prefix", c.haPrefix);
  if (!o["interval"].isNull()) c.intervalMin = o["interval"].is<uint32_t>() ? o["interval"].as<uint32_t>() : 0;
  if (!o["max_silent"].isNull()) c.maxSilentMin = o["max_silent"].is<uint32_t>() ? o["max_silent"].as<uint32_t>() : 0;
  if (!o["delta"].isNull()) c.delta = o["delta"].is<float>() ? o["delta"].as<float>() : -1;
  raw("setup_pass", c.setupPass);
  if (o["sensors"].is<JsonArrayConst>()) {
    c.sensors.clear();
    for (JsonVariantConst v : o["sensors"].as<JsonArrayConst>())
      if (v.is<const char*>() && c.sensors.size() < MAX_SENSORS) c.sensors.push_back(v.as<std::string>());
  }
}

static bool isIpv4(const std::string& s) {
  unsigned a, b, c, d;
  char tail;
  return sscanf(s.c_str(), "%3u.%3u.%3u.%3u%c", &a, &b, &c, &d, &tail) == 4 && a < 256 && b < 256 && c < 256 && d < 256;
}

static bool badTopic(const std::string& t) {
  return t.empty() || t.size() > 100 || t.front() == '/' || t.back() == '/' ||
         t.find_first_of("#+ ") != std::string::npos;
}

std::string validate(const Config& c) {
  if (c.name.empty() || c.name.size() > 60) return "Ge givaren ett namn på högst 60 tecken.";
  if (c.wifiSsid.empty() || c.wifiSsid.size() > 32) return "Välj ett wifi-nätverk.";
  if (!c.wifiPass.empty() && (c.wifiPass.size() < 8 || c.wifiPass.size() > 63))
    return "Wifi-lösenordet ska vara 8–63 tecken.";
  if (!c.ip.empty()) {
    if (!isIpv4(c.ip) || !isIpv4(c.mask) || !isIpv4(c.gateway))
      return "Fast IP kräver giltig IP-adress, nätmask och gateway.";
    if (!c.dns.empty() && !isIpv4(c.dns)) return "DNS-adressen är inte giltig.";
  }
  if (c.host.empty()) return "Ange adressen till MQTT-brokern.";
  if (c.host.size() > 128 || c.host.find_first_of("/: ") != std::string::npos)
    return "Ange bara brokerns namn eller IP, utan mqtt:// och port.";
  if (c.port == 0) return "Porten ska vara 1–65535.";
  if (c.clientId.empty() || c.clientId.size() > 64) return "Klient-ID ska vara 1–64 tecken.";
  if (badTopic(c.topic)) return "Topic får inte vara tomt, innehålla # + eller mellanslag, eller börja/sluta med /.";
  if (c.ha && badTopic(c.haPrefix)) return "Discovery-prefixet är inte giltigt.";
  if (!c.pass.empty() && c.user.empty()) return "Lösenord till brokern kräver också ett användarnamn.";
  if (c.ca.size() > MAX_PEM || c.cert.size() > MAX_PEM || c.key.size() > MAX_PEM)
    return "Certifikat och nyckel får vara högst 8 kB var.";
  if (c.tls == Tls::OwnCa && c.ca.empty()) return "Lägg in CA-certifikatet, eller välj publik CA.";
  if (c.tls != Tls::None && c.cert.empty() != c.key.empty())
    return "Klientcertifikat och privat nyckel måste anges tillsammans.";
  if (c.intervalMin < 1 || c.intervalMin > 1440) return "Mätintervallet ska vara 1–1440 minuter.";
  if (c.maxSilentMin < c.intervalMin || c.maxSilentMin > 1440)
    return "\"Skicka minst var\" ska vara minst lika långt som mätintervallet och högst 1440 minuter.";
  if (!(c.delta >= 0 && c.delta <= 20)) return "Ändringsgränsen ska vara 0–20 grader.";
  if (c.setupPass.size() < 8 || c.setupPass.size() > 63) return "Setup-lösenordet ska vara 8–63 tecken.";
  return "";
}

void toJson(const Config& c, JsonObject o, bool secrets) {
  o["name"] = c.name;
  o["wifi_ssid"] = c.wifiSsid;
  o["ip"] = c.ip;
  o["mask"] = c.mask;
  o["gateway"] = c.gateway;
  o["dns"] = c.dns;
  o["host"] = c.host;
  o["port"] = c.port;
  o["tls"] = tlsName(c.tls);
  o["skip_name"] = c.skipNameCheck;
  o["user"] = c.user;
  o["client_id"] = c.clientId;
  o["topic"] = c.topic;
  o["ha"] = c.ha;
  o["ha_prefix"] = c.haPrefix;
  o["interval"] = c.intervalMin;
  o["max_silent"] = c.maxSilentMin;
  o["delta"] = roundf(c.delta * 100) / 100.0;
  auto secret = [&](const char* key, const char* flag, const std::string& v) {
    if (secrets) o[key] = v;
    else o[flag] = !v.empty();
  };
  secret("wifi_pass", "has_wifi_pass", c.wifiPass);
  secret("pass", "has_pass", c.pass);
  secret("ca", "has_ca", c.ca);
  secret("cert", "has_cert", c.cert);
  secret("key", "has_key", c.key);
  if (secrets) {
    o["setup_pass"] = c.setupPass;
    JsonArray a = o["sensors"].to<JsonArray>();
    for (auto& s : c.sensors) a.add(s);
  }
}
