/**
 * ============================================================
 *  BME680 → Zigbee End Device
 *  ESP32-H2  —  Arduino IDE 2.3.9  —  Core ESP32 3.3.8
 * ============================================================
 *
 *  Paramètres transmis (4 endpoints) :
 *    EP10  ZigbeeTempSensor     → Température (°C) + Humidité (%RH)
 *    EP11  ZigbeePressureSensor → Pression atmosphérique (hPa)
 *    EP12  ZigbeeAnalog         → Résistance gaz brute (kΩ)
 *    EP13  ZigbeeAnalog         → IAQ estimé (0–100 %)
 *
 *  Config Arduino IDE 2.3.9 OBLIGATOIRE :
 *    Tools → Board            : ESP32H2 Dev Module
 *    Tools → Partition Scheme : Zigbee 4MB with spiffs
 *    Tools → Zigbee Mode      : Zigbee ED (End Device)
 *
 *  Bibliothèques (Gestionnaire de bibliothèques) :
 *    Adafruit BME680 Library     (par Adafruit)
 *    Adafruit Unified Sensor     (dépendance automatique)
 *    Zigbee : intégrée dans le core 3.3.8, AUCUNE lib externe
 *
 *  Câblage BME680 (I2C) :
 *    BME680 VCC  → 3.3V
 *    BME680 GND  → GND
 *    BME680 SDA  → GPIO12
 *    BME680 SCL  → GPIO22
 *    BME680 SDO  → GND  (adresse I2C = 0x76)
 *
 *  API 3.3.8 vérifiée :
 *    ZigbeeTempSensor     : setTemperature(float) · setHumidity(float)
 *                           addHumiditySensor(min,max,tolerance)
 *                           report() · setMinMaxValue() · setTolerance()
 *    ZigbeePressureSensor : setPressure(float) · report()
 *                           setMinMaxValue() · setTolerance()
 *    ZigbeeAnalog         : addAnalogInput() · setAnalogInput(float)
 *                           reportAnalogInput()
 *                           setAnalogInputDescription(const char*)
 *    Source d'alim        : ZB_POWER_SOURCE_MAINS  (pas DC_SOURCE)
 * ============================================================
 */

// ── Zigbee TOUJOURS en première ligne ───────────────────────
#ifndef ZIGBEE_MODE_ED
  #error "Sélectionnez : Tools → Zigbee Mode → Zigbee ED (End Device)"
#endif
#include "Zigbee.h"

// ── BME680 ──────────────────────────────────────────────────
#include <Wire.h>
#include <Adafruit_Sensor.h>
#include <Adafruit_BME680.h>

// ============================================================
//  CONFIGURATION
// ============================================================

#define I2C_SDA            12     // GPIO SDA
#define I2C_SCL            22     // GPIO SCL
#define BME680_ADDR      0x77     // SDO=GND → 0x76 / SDO=VCC → 0x77
#define SEA_LEVEL_HPA  1013.25f   // Pression mer pour altitude (non transmis)

#define MESURE_INTERVAL_MS  30000UL   // Mesure + envoi toutes les 30s
#define ZIGBEE_TIMEOUT_MS   90000UL   // Timeout connexion coordinateur

// Numéros d'endpoints (1-254, uniques)
#define EP_TEMP_HUM   10
#define EP_PRESSION   11
#define EP_GAZ        12
#define EP_IAQ        13

// ============================================================
//  OBJETS GLOBAUX
// ============================================================

Adafruit_BME680 bme;

// EP10 — Température + Humidité (cluster 0x0402 + 0x0405)
ZigbeeTempSensor     zbTempHum(EP_TEMP_HUM);

// EP11 — Pression (cluster 0x0403)
ZigbeePressureSensor zbPression(EP_PRESSION);

// EP12 — Résistance gaz brute kΩ (cluster 0x000C Analog Input)
ZigbeeAnalog         zbGaz(EP_GAZ);

// EP13 — IAQ estimé 0-100% (cluster 0x000C Analog Input)
ZigbeeAnalog         zbIAQ(EP_IAQ);

static uint32_t ts_derniere_mesure = 0;

// ============================================================
//  IAQ ESTIMÉ (sans BSEC)
// ============================================================
/**
 * Calcul IAQ simplifié depuis la résistance gaz brute.
 * La lib BSEC2 de Bosch n'est pas encore compatible Arduino/ESP32-H2.
 * Cette formule donne une estimation relative correcte :
 *   Résistance haute = air propre → IAQ élevé (bon)
 *   Résistance basse = air pollué → IAQ faible
 * Référence empirique : ~50 kΩ ≈ air intérieur propre = 100%
 */
static float calculer_iaq(float gas_ohms, float humidity) {
  if (gas_ohms <= 0.0f) return 0.0f;

  // Score gaz (log, normalisé sur 50 kΩ de référence)
  float gas_score = log(gas_ohms) / log(50000.0f) * 100.0f;
  gas_score = constrain(gas_score, 0.0f, 100.0f);

  // Correction humidité (optimum 40 %RH)
  float hum_score;
  if (humidity >= 38.0f && humidity <= 42.0f) {
    hum_score = 100.0f;
  } else if (humidity < 38.0f) {
    hum_score = (humidity / 38.0f) * 100.0f;
  } else {
    hum_score = ((100.0f - humidity) / 58.0f) * 100.0f;
  }

  // IAQ composite : 75% gaz + 25% humidité
  return constrain((gas_score * 0.75f) + (hum_score * 0.25f), 0.0f, 100.0f);
}

// ============================================================
//  LECTURE BME680
// ============================================================
static bool lire_bme680() {
  uint32_t fin = bme.beginReading();
  if (fin == 0) {
    Serial.println("[BME680] Erreur beginReading()");
    return false;
  }
  delay(bme.remainingReadingMillis());
  if (!bme.endReading()) {
    Serial.println("[BME680] Erreur endReading()");
    return false;
  }
  return true;
}

// ============================================================
//  ENVOI ZIGBEE
// ============================================================
static void envoyer_zigbee() {
  if (!Zigbee.connected()) return;

  float temp     = bme.temperature;
  float hum      = bme.humidity;
  float pression = bme.pressure / 100.0f;          // Pa → hPa
  float gas_kohm = bme.gas_resistance / 1000.0f;   // Ω → kΩ
  float iaq      = calculer_iaq(bme.gas_resistance, hum);

  // ── EP10 : Température (°C) ──────────────────────────────
  // setTemperature() attend un float en °C — résolution interne 0.01°C
  zbTempHum.setTemperature(temp);

  // ── EP10 : Humidité (%RH) ────────────────────────────────
  // setHumidity() attend un float en %RH — résolution interne 0.01%
  zbTempHum.setHumidity(hum);

  // report() envoie température ET humidité en un seul appel
  zbTempHum.report();

  // ── EP11 : Pression (hPa) ────────────────────────────────
  // setPressure() attend un float en hPa
  zbPression.setPressure(pression);
  zbPression.report();

  // ── EP12 : Résistance gaz brute (kΩ) ────────────────────
  zbGaz.setAnalogInput(gas_kohm);
  zbGaz.reportAnalogInput();

  // ── EP13 : IAQ estimé (0-100%) ──────────────────────────
  zbIAQ.setAnalogInput(iaq);
  zbIAQ.reportAnalogInput();

  // Debug série
  Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
  Serial.printf("Température : %.2f °C\n",  temp);
  Serial.printf("Humidité    : %.2f %%RH\n", hum);
  Serial.printf("Pression    : %.2f hPa\n", pression);
  Serial.printf("Gaz résist. : %.1f kΩ\n",  gas_kohm);
  Serial.printf("IAQ estimé  : %.1f %%\n",  iaq);
  Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
  Serial.println("[Zigbee] ✓ Données envoyées");
}

// ============================================================
//  SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("==========================================");
  Serial.println("  BME680 → Zigbee  ESP32-H2  Core 3.3.8");
  Serial.println("==========================================");

  // ── BME680 ──────────────────────────────────────────────
  Wire.begin(I2C_SDA, I2C_SCL);
  if (!bme.begin(BME680_ADDR)) {
    Serial.println("[BME680] ERREUR : capteur non trouvé !");
    Serial.println("  → Vérifiez câblage SDA/SCL et adresse I2C");
    while (true) delay(1000);
  }
  // Paramètres de sursampling Bosch recommandés
  bme.setTemperatureOversampling(BME680_OS_8X);
  bme.setHumidityOversampling(BME680_OS_2X);
  bme.setPressureOversampling(BME680_OS_4X);
  bme.setIIRFilterSize(BME680_FILTER_SIZE_3);
  bme.setGasHeater(320, 150);   // 320°C pendant 150ms
  Serial.println("[BME680] Initialisé ✓");

  // ── EP10 : ZigbeeTempSensor (Temp + Humidité) ───────────
  zbTempHum.setManufacturerAndModel("DIY", "BME680");
  zbTempHum.setPowerSource(ZB_POWER_SOURCE_MAINS);
  zbTempHum.setMinMaxValue(-40.0f, 85.0f);   // Plage BME680
  zbTempHum.setTolerance(0.5f);              // ±0.5°C

  // addHumiditySensor(min, max, tolerance) — active le cluster 0x0405
  zbTempHum.addHumiditySensor(0.0f, 100.0f, 1.0f);

  // ── EP11 : ZigbeePressureSensor ─────────────────────────
  zbPression.setManufacturerAndModel("DIY", "BME680");
  zbPression.setPowerSource(ZB_POWER_SOURCE_MAINS);
  zbPression.setMinMaxValue(300.0f, 1100.0f);  // Plage BME680 en hPa
  zbPression.setTolerance(1.0f);               // ±1 hPa

  // ── EP12 : Résistance gaz (Analog Input) ────────────────
  zbGaz.setManufacturerAndModel("DIY", "BME680");
  zbGaz.setPowerSource(ZB_POWER_SOURCE_MAINS);
  zbGaz.addAnalogInput();
  zbGaz.setAnalogInputDescription("Gas resistance kOhm");

  // ── EP13 : IAQ estimé (Analog Input) ────────────────────
  zbIAQ.setManufacturerAndModel("DIY", "BME680");
  zbIAQ.setPowerSource(ZB_POWER_SOURCE_MAINS);
  zbIAQ.addAnalogInput();
  zbIAQ.setAnalogInputDescription("IAQ estimated 0-100pct");

  // ── Enregistrement des 4 endpoints ──────────────────────
  Zigbee.addEndpoint(&zbTempHum);
  Zigbee.addEndpoint(&zbPression);
  Zigbee.addEndpoint(&zbGaz);
  Zigbee.addEndpoint(&zbIAQ);

  // ── Démarrage Zigbee ─────────────────────────────────────
  Serial.println("[Zigbee] Démarrage...");
  if (!Zigbee.begin()) {
    Serial.println("[ERREUR] Zigbee.begin() échoué !");
    Serial.println("  → Tools → Partition Scheme : Zigbee 4MB with spiffs");
    Serial.println("  → Tools → Zigbee Mode : Zigbee ED (End Device)");
    while (true) delay(1000);
  }

  Serial.print("[Zigbee] Recherche coordinateur");
  uint32_t t0 = millis();
  while (!Zigbee.connected()) {
    Serial.print(".");
    delay(250);
    if (millis() - t0 > ZIGBEE_TIMEOUT_MS) {
      Serial.println("\n[Zigbee] Timeout — redémarrage");
      ESP.restart();
    }
  }
  Serial.println("\n[Zigbee] Connecté !");

  // Première mesure immédiate dès la connexion
  if (lire_bme680()) {
    envoyer_zigbee();
    ts_derniere_mesure = millis();
  }
}

// ============================================================
//  LOOP
// ============================================================
void loop() {
  if (millis() - ts_derniere_mesure >= MESURE_INTERVAL_MS) {
    ts_derniere_mesure = millis();
    if (lire_bme680()) {
      envoyer_zigbee();
    } else {
      Serial.println("[BME680] Echec de lecture — nouvelle tentative...");
      ts_derniere_mesure = millis() - MESURE_INTERVAL_MS + 5000UL;
    }
  }

  if (!Zigbee.connected()) {
    Serial.println("[Zigbee] Connexion perdue — reconnexion...");
    delay(3000);
  }

  delay(10);
}
