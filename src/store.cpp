#include "store.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_system.h>
#include <mbedtls/pk.h>
#include <mbedtls/x509_crt.h>

#include "board.h"

// Egen flashpartition: rymmer stora certifikat och ligger kvar när ny firmware laddas.
static constexpr const char* PARTITION = "cfg";
static constexpr const char* NAMESPACE = "cfg";
static constexpr const char* KEY = "json";

static std::string deviceId() {
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char s[7];
  snprintf(s, sizeof s, "%02x%02x%02x", mac[3], mac[4], mac[5]);
  return s;
}

Config loadConfig() {
  Config c = defaultConfig(deviceId(), DEFAULT_SETUP_PASS);
  Preferences p;
  if (!p.begin(NAMESPACE, true, PARTITION)) return c;  // finns inte förrän något sparats
  size_t n = p.getBytesLength(KEY);
  if (n) {
    std::vector<char> buf(n);
    JsonDocument d;
    if (p.getBytes(KEY, buf.data(), n) == n && !deserializeJson(d, buf.data(), n))
      applyJson(c, d.as<JsonObjectConst>());
  }
  p.end();
  return c;
}

bool saveConfig(const Config& c) {
  JsonDocument d;
  toJson(c, d.to<JsonObject>(), true);
  std::string s;
  serializeJson(d, s);
  Preferences p;
  if (!p.begin(NAMESPACE, false, PARTITION)) return false;
  bool ok = p.putBytes(KEY, s.data(), s.size()) == s.size();
  p.end();
  return ok;
}

void eraseConfig() {
  Preferences p;
  if (p.begin(NAMESPACE, false, PARTITION)) {
    p.clear();
    p.end();
  }
}

static bool parses(const std::string& pem, mbedtls_x509_crt* crt) {
  // Längden ska räkna med avslutande nolla för PEM.
  return mbedtls_x509_crt_parse(crt, (const uint8_t*)pem.c_str(), pem.size() + 1) == 0;
}

std::string checkPem(const Config& c) {
  std::string err;
  if (c.tls == Tls::None) return err;
  mbedtls_x509_crt ca, crt;
  mbedtls_pk_context key;
  mbedtls_x509_crt_init(&ca);
  mbedtls_x509_crt_init(&crt);
  mbedtls_pk_init(&key);
  if (c.tls == Tls::OwnCa && !parses(c.ca, &ca)) {
    err = "CA-certifikatet går inte att läsa. Det ska vara i PEM-format (-----BEGIN CERTIFICATE-----).";
  } else if (!c.cert.empty()) {
    if (!parses(c.cert, &crt))
      err = "Klientcertifikatet går inte att läsa. Det ska vara i PEM-format.";
    else if (mbedtls_pk_parse_key(&key, (const uint8_t*)c.key.c_str(), c.key.size() + 1, nullptr, 0) != 0)
      err = "Den privata nyckeln går inte att läsa. Den ska vara i PEM-format och utan lösenord.";
    else if (mbedtls_pk_check_pair(&crt.pk, &key) != 0)
      err = "Den privata nyckeln hör inte ihop med klientcertifikatet.";
  }
  mbedtls_pk_free(&key);
  mbedtls_x509_crt_free(&crt);
  mbedtls_x509_crt_free(&ca);
  return err;
}
