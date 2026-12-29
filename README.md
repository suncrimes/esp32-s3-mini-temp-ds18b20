# Tempgivare

Batterisnål temperaturgivare med ESP32-S3-Zero och DS18B20 som skickar till en MQTT-broker.
Wifi, broker, lösenord och certifikat ställs in på en webbsida från mobil eller dator.
Inga hemligheter ligger i koden.

## Koppling

| DS18B20 | ESP32-S3-Zero |
|---|---|
| VDD (oftast röd) | 3V3 |
| GND (oftast svart) | GND |
| DATA (oftast gul eller vit) | GPIO4 |

Sätt ett motstånd på 4,7 kΩ mellan DATA och 3V3. Upp till fyra givare kan dela samma tre
ledare, och då räcker ett motstånd. Kabelfärgerna varierar, så kontrollera dem mot databladet.

Ström matas via USB-C eller med 3,7–6 V på stiftet **5V**.

> **Varning:** Stiftet 5V sitter direkt ihop med USB-kontakten. Koppla bort batteriet innan du
> ansluter USB. Kortet har ingen laddare och inget skydd mot djupurladdning, så använd en cell
> med inbyggt skydd.

## Ladda firmware

Installera [PlatformIO](https://platformio.org/) (finns som tillägg till VS Code).

1. Håll in BOOT medan du ansluter USB-kabeln.
2. Kör `pio run -t upload`.
3. Tryck på RESET.

Inställningarna ligger i en egen del av flashminnet och finns kvar när du laddar ny firmware.

## Ställ in

1. Lysdioden är blå när givaren är i setup-läge. En ny givare startar där.
2. Anslut till wifi-nätet `Tempgivare-xxxxxx` med lösenordet `tempgivare`.
3. Sidan öppnas själv. Annars: gå till <http://192.168.4.1>.
4. Fyll i och tryck på **Testa och spara**. Givaren ansluter till wifi och brokern på riktigt och
   visar vad som är fel om något inte fungerar. Inget sparas förrän testet gått bra.
5. Tryck på **Starta givaren**.

| BOOT-knappen | |
|---|---|
| Kort tryck när givaren sover | Öppnar setup-läget igen |
| Håll in 8 sekunder i setup-läget | Raderar alla inställningar |

Setup-läget stängs av sig självt efter tio minuter utan aktivitet.

## MQTT

Allt skickas med QoS 1 och retain. Varje värde finns i en egen topic, med bara siffran i:

| Topic | Payload |
|---|---|
| `tempgivare/<id>/temperature` | `21.44` (°C) |
| `tempgivare/<id>/rssi` | `-61` (dBm) |

Samma värden finns samlade som JSON i `tempgivare/<id>/state`, som Home Assistant använder:

```json
{"temperature": 21.44, "rssi": -61}
```

Början, `tempgivare/<id>`, byts under **Avancerat**.

Fler givare heter `temperature_2`, `temperature_3` och så vidare. När en givare inte svarar skickas
ett tomt meddelande till dess topic, så att brokern inte sparar ett gammalt värde, och i JSON blir
den `null`. Byter du en trasig givare tar den nya över platsen nästa gång du öppnar setup-läget.

Home Assistant hittar givaren själv via MQTT discovery. Den blir "otillgänglig" när två
sändningsperioder i rad har uteblivit.

### TLS

- **Eget CA-certifikat** för en egen broker, till exempel Mosquitto med egen CA.
- **Publik CA** för certifikat från Let's Encrypt och liknande.
- Klientcertifikat och privat nyckel (PEM, utan lösenord) läggs till om brokern kräver det.

Certifikatets giltighetstid kontrolleras inte, eftersom givaren inte har någon klocka.

## Strömförbrukning

Givaren vaknar var 5:e minut och mäter med wifi avstängt. Den skickar bara om temperaturen
ändrats minst 0,2 °C, eller om det gått 30 minuter. Alla tre värdena går att ändra. Om nätet
eller brokern är nere glesas försöken ut till högst ungefär en timme.

Kortets lysdiod får ström hela tiden, även när den är släckt, och drar troligen mer än resten
av givaren tillsammans under sömnen. För lång batteritid är det bästa enskilda ingreppet att löda bort
WS2812-dioden. Firmware fungerar lika bra utan den.

## Säkerhet

- Lösenord och nycklar ligger okrypterade i flashminnet. Den som har kortet i handen kan läsa ut dem,
  så ge givaren en egen användare i brokern som bara får skriva till sina egna topics:
  `tempgivare/<id>/#` och `homeassistant/sensor/tempgivare_<id>/#`.
- Setup-nätets standardlösenord är offentligt. Byt det under **Avancerat**. Nätet finns bara när
  någon tryckt på knappen.
- Webbsidan skickar aldrig tillbaka sparade lösenord eller nycklar.

## Kod

| Fil | |
|---|---|
| `src/main.cpp` | Vakna, mät, skicka, sov |
| `src/logic.cpp` | När något ska skickas, och MQTT-meddelandena |
| `src/config.cpp` | Inställningar och validering |
| `src/store.cpp` | Lagring i flash, certifikatkontroll |
| `src/net.cpp` | Wifi och MQTT |
| `src/sensors.cpp` | DS18B20 |
| `src/portal.cpp`, `web/index.html` | Setup-läget |

`logic.cpp` och `config.cpp` testas på datorn av `test/host/test.cpp`. GitHub Actions bygger och
testar vid varje push.
