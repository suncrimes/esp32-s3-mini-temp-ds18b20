#include "net.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_tls.h>
#include <mbedtls/x509.h>
#include <mqtt_client.h>

// Mozillas CA-lista som följer med ESP-IDF. Deklareras här eftersom Arduino har en egen
// header med samma filnamn.
extern "C" esp_err_t esp_crt_bundle_attach(void* conf);

// ---------- Wifi ----------

static volatile uint8_t wifiReason;  // senaste felorsak, 0 = ansluten till accesspunkten
static volatile bool wifiDown;

static void onWifiDown(WiFiEvent_t, WiFiEventInfo_t info) {
  uint8_t r = info.wifi_sta_disconnected.reason;
  if (r == WIFI_REASON_ASSOC_LEAVE) return;  // vår egen nedkoppling
  wifiReason = r;
  wifiDown = true;
}
static void onWifiUp(WiFiEvent_t, WiFiEventInfo_t) {
  wifiReason = 0;
  wifiDown = false;
}

static std::string wifiError(uint8_t reason) {
  switch (reason) {
    case WIFI_REASON_NO_AP_FOUND:
      return "Hittar inte nätverket. Kortet klarar bara 2,4 GHz, och namnet måste stämma exakt.";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_AUTH_EXPIRE:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_MIC_FAILURE:
      return "Wifi nekade anslutningen. Kontrollera lösenordet.";
    case 0:
      return "Wifi svarade inte i tid (ingen IP-adress).";
    default:
      return "Wifi kunde inte ansluta (orsak " + std::to_string(reason) + ").";
  }
}

bool wifiConnect(const Config& c, const ApHint* hint, uint32_t timeoutMs, const volatile bool* cancel, std::string& err) {
  static bool hooked = false;
  if (!hooked) {
    WiFi.onEvent(onWifiDown, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
    WiFi.onEvent(onWifiUp, ARDUINO_EVENT_WIFI_STA_CONNECTED);
    hooked = true;
  }
  WiFi.persistent(false);
  WiFi.setHostname(("tempgivare-" + c.id).c_str());
  WiFi.enableSTA(true);
  WiFi.setAutoReconnect(false);

  IPAddress ip, mask, gw, dns;
  if (!c.ip.empty()) {
    ip.fromString(c.ip.c_str());
    mask.fromString(c.mask.c_str());
    gw.fromString(c.gateway.c_str());
    if (c.dns.empty() || !dns.fromString(c.dns.c_str())) dns = gw;
  }
  WiFi.config(ip, gw, mask, dns);  // bara nollor = DHCP

  const char* pass = c.wifiPass.empty() ? nullptr : c.wifiPass.c_str();
  bool useHint = hint && hint->channel;
  wifiReason = 0;
  wifiDown = false;
  WiFi.begin(c.wifiSsid.c_str(), pass, useHint ? hint->channel : 0, useHint ? hint->bssid : nullptr);

  uint32_t start = millis(), lastTry = start;
  while (WiFi.status() != WL_CONNECTED) {
    if (*cancel) return false;
    uint32_t now = millis();
    if (now - start > timeoutMs) {
      err = wifiError(wifiReason);
      return false;
    }
    // Försök igen, och då utan sparad accesspunkt.
    if (wifiDown && now - lastTry > (useHint ? 1500 : 4000)) {
      lastTry = now;
      useHint = false;
      wifiDown = false;
      WiFi.begin(c.wifiSsid.c_str(), pass);
    }
    delay(10);
  }
  WiFi.setSleep(false);  // full fart en kort stund är billigare än att vara vaken länge
  return true;
}

ApHint wifiCurrentAp() {
  ApHint h;
  uint8_t* b = WiFi.BSSID();
  if (b) {
    memcpy(h.bssid, b, 6);
    h.channel = WiFi.channel();
  }
  return h;
}

// ---------- MQTT ----------

struct Session {
  volatile bool connected = false, failed = false;
  volatile int acked = 0;
  esp_mqtt_error_codes_t error = {};
};

static void onMqtt(void* arg, esp_event_base_t, int32_t id, void* data) {
  auto* s = static_cast<Session*>(arg);
  auto* e = static_cast<esp_mqtt_event_handle_t>(data);
  switch (id) {
    case MQTT_EVENT_CONNECTED: s->connected = true; break;
    case MQTT_EVENT_PUBLISHED: s->acked = s->acked + 1; break;
    case MQTT_EVENT_ERROR:
      if (e->error_handle) s->error = *e->error_handle;
      break;
    case MQTT_EVENT_DISCONNECTED: s->failed = true; break;
    default: break;
  }
}

static std::string mqttError(const Config& c, const Session& s) {
  const auto& e = s.error;
  if (e.error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
    switch (e.connect_return_code) {
      case MQTT_CONNECTION_REFUSE_BAD_USERNAME: return "Brokern nekade: fel användarnamn eller lösenord.";
      case MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED: return "Brokern nekade: inte behörig. Kontrollera användare, lösenord och ACL.";
      case MQTT_CONNECTION_REFUSE_ID_REJECTED: return "Brokern nekade klient-ID:t.";
      default: return "Brokern nekade anslutningen (kod " + std::to_string((int)e.connect_return_code) + ").";
    }
  }
  if (e.error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
    int flags = e.esp_tls_cert_verify_flags, stack = abs(e.esp_tls_stack_err);
    if (flags & MBEDTLS_X509_BADCERT_CN_MISMATCH)
      return "Serverns certifikat gäller ett annat namn än \"" + c.host +
             "\". Använd namnet i certifikatet, eller slå av namnkontrollen.";
    if (flags || stack == -MBEDTLS_ERR_X509_CERT_VERIFY_FAILED)
      return "Serverns certifikat godkändes inte. Kontrollera att rätt CA är inlagd och att namnet stämmer.";
    if (e.esp_tls_last_esp_err == ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME)
      return "Hittar inte \"" + c.host + "\". Prova med brokerns IP-adress.";
    if (stack) {
      char hex[12];
      snprintf(hex, sizeof hex, "0x%04x", stack);
      return std::string("TLS misslyckades (") + hex + "). Kontrollera porten och om brokern kräver klientcertifikat.";
    }
  }
  if (s.connected) return "Brokern bröt anslutningen vid sändning. Kontrollera att användaren får skriva till topicen (ACL).";
  return "Får ingen MQTT-kontakt med " + c.host + ":" + std::to_string(c.port) + ". Kontrollera adress, port och TLS-val.";
}

bool mqttSend(const Config& c, const std::vector<Message>& msgs, uint32_t timeoutMs, const volatile bool* cancel, std::string& err) {
  Session s;
  esp_mqtt_client_config_t cfg = {};
  cfg.host = c.host.c_str();
  cfg.port = c.port;
  cfg.client_id = c.clientId.c_str();
  if (!c.user.empty()) cfg.username = c.user.c_str();
  if (!c.pass.empty()) cfg.password = c.pass.c_str();
  cfg.transport = c.tls == Tls::None ? MQTT_TRANSPORT_OVER_TCP : MQTT_TRANSPORT_OVER_SSL;
  if (c.tls != Tls::None) {
    if (c.tls == Tls::OwnCa) cfg.cert_pem = c.ca.c_str();
    else cfg.crt_bundle_attach = esp_crt_bundle_attach;
    if (!c.cert.empty()) {
      cfg.client_cert_pem = c.cert.c_str();
      cfg.client_key_pem = c.key.c_str();
    }
    cfg.skip_cert_common_name_check = c.skipNameCheck;
  }
  cfg.disable_auto_reconnect = true;
  cfg.network_timeout_ms = timeoutMs;
  cfg.buffer_size = 2048;
  cfg.task_stack = 8192;

  esp_mqtt_client_handle_t client = esp_mqtt_client_init(&cfg);
  if (!client) {
    err = "MQTT kunde inte starta.";
    return false;
  }
  esp_mqtt_client_register_event(client, MQTT_EVENT_ANY, onMqtt, &s);

  uint32_t start = millis();
  auto waitFor = [&](auto done) {
    while (!done() && !s.failed && !*cancel && millis() - start < timeoutMs) delay(5);
    return done();
  };

  bool ok = esp_mqtt_client_start(client) == ESP_OK && waitFor([&] { return s.connected; });
  if (ok) {
    // QoS 1: givaren somnar först när brokern bekräftat att allt kommit fram.
    for (auto& m : msgs)
      ok = ok && esp_mqtt_client_publish(client, m.topic.c_str(), m.payload.data(), m.payload.size(), 1, 1) >= 0;
    ok = ok && waitFor([&] { return s.acked >= (int)msgs.size(); });
  }
  if (!ok && !*cancel) err = mqttError(c, s);
  if (s.connected && !s.failed) esp_mqtt_client_disconnect(client);
  esp_mqtt_client_stop(client);
  esp_mqtt_client_destroy(client);
  return ok;
}
