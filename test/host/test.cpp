// Körs på datorn: se README eller .github/workflows/build.yml
#include <math.h>
#include <stdio.h>

#include "../../src/logic.h"

static int failed = 0;
#define CHECK(x) do { if (!(x)) { failed++; printf("FEL rad %d: %s\n", __LINE__, #x); } } while (0)
using V = std::vector<std::string>;

static Config good() {
  Config c = defaultConfig("a1b2c3", "tempgivare");
  c.wifiSsid = "Hemma";
  c.wifiPass = "hemligt123";
  c.host = "192.168.1.10";
  return c;
}
static void apply(Config& c, const char* json) {
  JsonDocument d;
  CHECK(!deserializeJson(d, json));
  applyJson(c, d.as<JsonObjectConst>());
}

int main() {
  // Platser för givare
  CHECK(assignSlots({}, {"a"}) == V({"a"}));
  CHECK(assignSlots({"a"}, {"b", "a"}) == V({"a", "b"}));       // ordningen på bussen spelar ingen roll
  CHECK(assignSlots({"a", "b"}, {"b"}) == V({"a", "b"}));       // urkopplad givare behåller sin plats
  CHECK(assignSlots({"a", "b"}, {"b", "c"}) == V({"c", "b"}));  // byte av trasig givare
  CHECK(assignSlots({}, {"1", "2", "3", "4", "5"}).size() == MAX_SENSORS);

  // När ska vi skicka?
  float last[MAX_SENSORS] = {21.0f, NAN, NAN, NAN};
  CHECK(!shouldSend({21.1f}, last, 0.2f, 5, 30));
  CHECK(shouldSend({21.2f}, last, 0.2f, 5, 30));
  CHECK(shouldSend({20.8f}, last, 0.2f, 5, 30));
  CHECK(shouldSend({21.0f}, last, 0.2f, 30, 30));
  CHECK(shouldSend({NAN}, last, 0.2f, 5, 30));
  CHECK(!shouldSend({21.0f, NAN}, last, 0.2f, 5, 30));
  CHECK(shouldSend({21.0f}, last, 0, 5, 30));  // 0 = skicka varje mätning

  CHECK(backoffCycles(0, 5) == 0 && backoffCycles(1, 5) == 0 && backoffCycles(2, 5) == 1 && backoffCycles(3, 5) == 3);
  CHECK(backoffCycles(50, 5) == 12 && backoffCycles(50, 1) == 60 && backoffCycles(50, 120) == 0);

  // Validering
  CHECK(validate(good()).empty());
  auto bad = [](const char* json) { Config c = good(); apply(c, json); return !validate(c).empty(); };
  CHECK(bad("{\"wifi_ssid\":\"\"}"));
  CHECK(bad("{\"wifi_pass\":\"kort\"}"));
  CHECK(!bad("{\"wifi_pass\":\"\"}"));
  CHECK(bad("{\"host\":\"mqtt://x\"}") && bad("{\"host\":\"x:1883\"}"));
  CHECK(!bad("{\"host\":\"homeassistant.local\"}"));
  CHECK(bad("{\"port\":0}") && bad("{\"port\":70000}") && bad("{\"port\":\"abc\"}") && !bad("{\"port\":8883}"));
  CHECK(bad("{\"topic\":\"a/#\"}") && bad("{\"topic\":\"/a\"}") && bad("{\"topic\":\"\"}"));
  CHECK(bad("{\"pass\":\"x\"}") && !bad("{\"pass\":\"x\",\"user\":\"u\"}"));
  CHECK(bad("{\"tls\":\"ca\"}") && !bad("{\"tls\":\"ca\",\"ca\":\"pem\"}") && !bad("{\"tls\":\"public\"}"));
  CHECK(bad("{\"tls\":\"public\",\"cert\":\"pem\"}") && !bad("{\"tls\":\"public\",\"cert\":\"pem\",\"key\":\"pem\"}"));
  CHECK(bad("{\"interval\":0}") && bad("{\"interval\":60}") && bad("{\"interval\":-5}") && bad("{\"interval\":null,\"max_silent\":2000}"));
  CHECK(bad("{\"delta\":-1}") && bad("{\"delta\":\"x\"}") && !bad("{\"delta\":1}"));
  CHECK(bad("{\"ip\":\"192.168.1.5\"}") && bad("{\"ip\":\"1.2.3.400\",\"mask\":\"255.255.255.0\",\"gateway\":\"1.2.3.1\"}"));
  CHECK(!bad("{\"ip\":\"192.168.1.5\",\"mask\":\"255.255.255.0\",\"gateway\":\"192.168.1.1\"}"));
  CHECK(bad("{\"setup_pass\":\"kort\"}"));

  // Utelämnade fält behålls, tom sträng rensar
  Config c = good();
  c.user = "johan";
  c.pass = " med mellanslag ";
  apply(c, "{\"name\":\"  Växthus \"}");
  CHECK(c.pass == " med mellanslag " && c.name == "Växthus");

  // Lagring fram och tillbaka
  c.key = "NYCKEL";
  c.tls = Tls::OwnCa;
  c.sensors = {"28aa", "28bb"};
  JsonDocument full;
  toJson(c, full.to<JsonObject>(), true);
  std::string s;
  serializeJson(full, s);
  Config r = defaultConfig("a1b2c3", "tempgivare");
  apply(r, s.c_str());
  CHECK(r.name == c.name && r.pass == c.pass && r.key == c.key && r.tls == Tls::OwnCa && r.sensors == c.sensors);
  CHECK(r.wifiPass == c.wifiPass && fabsf(r.delta - 0.2f) < 1e-6 && r.maxSilentMin == 30);
  apply(c, "{\"pass\":\"\"}");
  CHECK(c.pass.empty());

  // Webbsidan får aldrig hemligheter
  JsonDocument pub;
  c.pass = "MQTTHEMLIS";
  c.setupPass = "SETUPHEMLIS";
  toJson(c, pub.to<JsonObject>(), false);
  std::string p;
  serializeJson(pub, p);
  CHECK(p.find("MQTTHEMLIS") == p.npos && p.find("NYCKEL") == p.npos && p.find("hemligt123") == p.npos && p.find("SETUPHEMLIS") == p.npos);
  CHECK(pub["has_pass"] == true && pub["has_key"] == true && pub["has_ca"] == false);

  // Meddelanden
  Message m = stateMessage(good(), {21.4375f, NAN}, -61);
  CHECK(m.topic == "tempgivare/a1b2c3/state");
  CHECK(m.payload == "{\"temperature\":21.44,\"temperature_2\":null,\"rssi\":-61}");
  CHECK(stateMessage(good(), {-0.5f}, -61).payload == "{\"temperature\":-0.5,\"rssi\":-61}");
  auto vals = valueMessages(good(), {21.4375f, NAN, -5.0f}, -61);
  CHECK(vals.size() == 5);
  CHECK(vals[0].topic == "tempgivare/a1b2c3/temperature" && vals[0].payload == "21.44");
  CHECK(vals[1].topic == "tempgivare/a1b2c3/temperature_2" && vals[1].payload.empty());
  CHECK(vals[2].topic == "tempgivare/a1b2c3/temperature_3" && vals[2].payload == "-5.00");
  CHECK(vals[3].topic == "tempgivare/a1b2c3/rssi" && vals[3].payload == "-61");
  CHECK(vals[4].topic == "tempgivare/a1b2c3/state");
  auto disc = discoveryMessages(good(), 2);
  CHECK(disc.size() == 3);
  CHECK(disc[1].topic == "homeassistant/sensor/tempgivare_a1b2c3/temperature_2/config");
  JsonDocument d;
  CHECK(!deserializeJson(d, disc[0].payload));
  CHECK(d["state_topic"] == m.topic && d["expire_after"] == 3960 && d["value_template"] == "{{ value_json.temperature }}");
  for (auto& x : disc) CHECK(x.payload.size() < 900);
  Config noHa = good();
  noHa.ha = false;
  CHECK(discoveryMessages(noHa, 1).empty());

  printf(failed ? "%d test misslyckades\n" : "Alla test OK\n", failed);
  return failed != 0;
}
