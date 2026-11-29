/**
 * ============================================================
 *  BME680 → Zigbee End Device  —  VERSION 3
 *  ESP32-H2  —  Arduino IDE 2.3.9  —  Core ESP32 3.3.8
 * ============================================================
 *
 *  NOUVEAUTÉS v3 par rapport à v2 :
 *    + EP14 ZigbeeAnalog → Pression ramenée au niveau de la mer
 *                          (QNH en hPa) corrigée par l'altitude
 *    + EP15 ZigbeeAnalog → Tendance de pression sur 3 heures
 *                          (-3=dépression forte → 0=stable → +3=anticyclone)
 *
 *  PARAMÈTRES TRANSMIS (6 endpoints) :
 *    EP10  ZigbeeTempSensor     → Température (°C) + Humidité (%RH)
 *    EP11  ZigbeePressureSensor → Pression locale brute (hPa)
 *    EP12  ZigbeeAnalog         → Résistance gaz brute (kΩ)
 *    EP13  ZigbeeAnalog         → IAQ estimé (0–100 %)
 *    EP14  ZigbeeAnalog         → Pression QNH niveau mer (hPa) ← NOUVEAU
 *    EP15  ZigbeeAnalog         → Tendance pression (-3 à +3)   ← NOUVEAU
 *
 *  CONFIGURATION OBLIGATOIRE :
 *    1. Définir ALTITUDE_METRES avec l'altitude de ton lieu
 *       (trouver l'altitude exacte sur maps.google.com ou geoportail.fr)
 *    2. Aucune modification de HA nécessaire — EP14/EP15 apparaissent
 *       automatiquement dans Z2M comme nouvelles entités
 *
 *  TENDANCE DE PRESSION — CODE ET INTERPRÉTATION :
 *    -3 : Forte dépression  (chute > 3 hPa / 3h) → tempête probable
 *    -2 : Dépression modérée (chute 1.5 à 3 hPa / 3h) → pluie
 *    -1 : Légère baisse     (chute 0.5 à 1.5 hPa / 3h) → nuages
 *     0 : Stable            (variation < 0.5 hPa / 3h) → beau temps stable
 *    +1 : Légère hausse     (hausse 0.5 à 1.5 hPa / 3h) → amélioration
 *    +2 : Anticyclone modéré (hausse 1.5 à 3 hPa / 3h) → beau temps
 *    +3 : Fort anticyclone  (hausse > 3 hPa / 3h) → grand beau
 *
 *  FORMULE QNH (OACI) :
 *    QNH = P_locale × (1 + 0.0065 × altitude / T_Kelvin) ^ 5.2561
 *    Précision : ±0.5 hPa pour des altitudes < 1000m
 *
 *  Config Arduino IDE 2.3.9 OBLIGATOIRE :
 *    Tools → Board            : ESP32H2 Dev Module
 *    Tools → Partition Scheme : Zigbee 4MB with spiffs
 *    Tools → Zigbee Mode      : Zigbee ED (End Device)
 *
 *  Câblage BME680 (I2C) :
 *    BME680 SDA → GPIO12  |  BME680 SCL → GPIO22
 *    BME680 SDO → GND (adresse 0x76) ou VCC (0x77)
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
#include <math.h>

// ============================================================
//  CONFIGURATION — À ADAPTER À TON INSTALLATION
// ============================================================

#define I2C_SDA             12     // GPIO SDA
#define I2C_SCL             22     // GPIO SCL
#define BME680_ADDR       0x77     // 0x76 si SDO=GND / 0x77 si SDO=VCC

// ── ALTITUDE DE TON LIEU EN MÈTRES ──────────────────────────
// Trouver ton altitude sur : https://www.geoportail.gouv.fr
// Cliquer sur la carte → "Altitude" s'affiche en bas à gauche
// Exemple : Pignans (Var) ≈ 185 m
#define ALTITUDE_METRES     479.0f

// ── INTERVALLES MESURE ──────────────────────────────────────
#define MESURE_INTERVAL_MS   30000UL  // Mesure toutes les 30s
#define ZIGBEE_TIMEOUT_MS    90000UL  // Timeout connexion coordinateur

// ── FENÊTRE DE CALCUL DE TENDANCE ───────────────────────────
// Nombre de mesures mémorisées pour calculer la tendance
// Avec MESURE_INTERVAL_MS=30s et FENETRE_TENDANCE=360 → 3 heures
// Avec MESURE_INTERVAL_MS=30s et FENETRE_TENDANCE=120 → 1 heure
// Mémoire utilisée : FENETRE_TENDANCE × 4 octets (float)
// → 360 mesures × 4 = 1440 octets ≈ 1.4 Ko
#define FENETRE_TENDANCE     360      // 360 × 30s = 3 heures

// ── SEUILS DE TENDANCE (hPa / fenêtre) ──────────────────────
#define SEUIL_FORTE          3.0f    // > 3 hPa → forte variation
#define SEUIL_MODERATE       1.5f    // 1.5-3 hPa → variation modérée
#define SEUIL_LEGERE         0.5f    // 0.5-1.5 hPa → légère variation
// < 0.5 hPa → stable (code 0)

// ── ENDPOINTS ───────────────────────────────────────────────
#define EP_TEMP_HUM    10
#define EP_PRESSION    11
#define EP_GAZ         12
#define EP_IAQ         13
#define EP_QNH         14   // NOUVEAU : pression niveau mer
#define EP_TENDANCE    15   // NOUVEAU : tendance -3 à +3

// ============================================================
//  OBJETS ZIGBEE
// ============================================================

Adafruit_BME680  bme;

ZigbeeTempSensor     zbTempHum(EP_TEMP_HUM);
ZigbeePressureSensor zbPression(EP_PRESSION);
ZigbeeAnalog         zbGaz(EP_GAZ);
ZigbeeAnalog         zbIAQ(EP_IAQ);
ZigbeeAnalog         zbQNH(EP_QNH);         // NOUVEAU
ZigbeeAnalog         zbTendance(EP_TENDANCE); // NOUVEAU

// ============================================================
//  BUFFER CIRCULAIRE POUR LA TENDANCE DE PRESSION
// ============================================================
// Mémorise les FENETRE_TENDANCE dernières valeurs de pression QNH
// Utilise un tableau circulaire pour optimiser la mémoire RAM

static float  buffer_pression[FENETRE_TENDANCE];
static uint16_t buf_index = 0;       // Index d'écriture courant
static uint16_t buf_count = 0;       // Nombre de mesures valides en mémoire
static uint32_t ts_derniere_mesure = 0;

// ============================================================
//  CALCUL IAQ (identique v2)
// ============================================================
static float calculer_iaq(float gas_ohms, float humidity) {
  if (gas_ohms <= 0.0f) return 0.0f;

  float gas_score = log(gas_ohms) / log(50000.0f) * 100.0f;
  gas_score = constrain(gas_score, 0.0f, 100.0f);

  float hum_score;
  if (humidity >= 38.0f && humidity <= 42.0f) {
    hum_score = 100.0f;
  } else if (humidity < 38.0f) {
    hum_score = (humidity / 38.0f) * 100.0f;
  } else {
    hum_score = ((100.0f - humidity) / 58.0f) * 100.0f;
  }

  return constrain((gas_score * 0.75f) + (hum_score * 0.25f), 0.0f, 100.0f);
}

// ============================================================
//  CALCUL QNH — Pression ramenée au niveau de la mer (OACI)
// ============================================================
/**
 * Formule OACI (Organisation de l'Aviation Civile Internationale)
 * utilisée par tous les aéroports et stations météo.
 *
 * QNH = P × (1 + (L × h) / T0) ^ (g / (R × L))
 *
 * Où :
 *   P  = pression locale mesurée (hPa)
 *   h  = altitude du lieu (m)
 *   L  = gradient de température 0.0065 K/m
 *   T0 = température actuelle + 273.15 (Kelvin)
 *   g  = 9.80665 m/s² (gravité)
 *   R  = 287.05 J/(kg·K) (constante gaz air sec)
 *   exposant = g/(R×L) = 9.80665/(287.05×0.0065) = 5.2561
 *
 * Précision : meilleure que la formule simplifiée car elle utilise
 * la température réelle du moment (T_actuelle) au lieu de 15°C fixe.
 */
static float calculer_qnh(float pression_hpa, float temp_celsius) {
  float T_kelvin = temp_celsius + 273.15f;
  float exposant = 5.2561f;
  float ratio    = 1.0f + (0.0065f * ALTITUDE_METRES) / T_kelvin;
  return pression_hpa * powf(ratio, exposant);
}

// ============================================================
//  CALCUL TENDANCE DE PRESSION
// ============================================================
/**
 * Compare la pression QNH actuelle avec la plus ancienne valeur
 * mémorisée dans le buffer circulaire.
 * Retourne un code entier de -3 à +3.
 *
 * Le buffer doit contenir au moins 2 valeurs pour calculer
 * une tendance significative. Pendant le remplissage initial
 * (< FENETRE_TENDANCE mesures), la tendance est calculée sur
 * la fenêtre disponible — le code reste valide.
 */
static float calculer_tendance(float qnh_actuel) {
  // Pas assez de données encore
  if (buf_count < 2) {
    Serial.println("[Tendance] Collecte des données en cours...");
    return 0.0f;
  }

  // Récupérer la valeur la plus ancienne dans le buffer circulaire
  // L'index de la valeur la plus ancienne est (buf_index) quand le
  // buffer est plein, ou 0 si le buffer n'est pas encore plein.
  uint16_t idx_ancien;
  if (buf_count >= FENETRE_TENDANCE) {
    // Buffer plein : la plus ancienne valeur est juste après l'index courant
    idx_ancien = (buf_index) % FENETRE_TENDANCE;
  } else {
    // Buffer en cours de remplissage : la plus ancienne est en index 0
    idx_ancien = 0;
  }

  float qnh_ancien = buffer_pression[idx_ancien];
  float delta      = qnh_actuel - qnh_ancien;

  // Durée réelle de la fenêtre en heures
  float heures = (float)buf_count * (MESURE_INTERVAL_MS / 1000.0f) / 3600.0f;

  Serial.printf("[Tendance] Delta = %.2f hPa sur %.1f h\n", delta, heures);

  // Encodage en code -3 à +3
  float code;
  if      (delta > SEUIL_FORTE)      code = +3.0f;
  else if (delta > SEUIL_MODERATE)   code = +2.0f;
  else if (delta > SEUIL_LEGERE)     code = +1.0f;
  else if (delta < -SEUIL_FORTE)     code = -3.0f;
  else if (delta < -SEUIL_MODERATE)  code = -2.0f;
  else if (delta < -SEUIL_LEGERE)    code = -1.0f;
  else                                code =  0.0f;

  return code;
}

// ============================================================
//  AJOUT DANS LE BUFFER CIRCULAIRE
// ============================================================
static void stocker_pression(float qnh) {
  buffer_pression[buf_index] = qnh;
  buf_index = (buf_index + 1) % FENETRE_TENDANCE;
  if (buf_count < FENETRE_TENDANCE) buf_count++;
}

// ============================================================
//  LECTURE BME680 (identique v2)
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

  // ── NOUVEAU : QNH et tendance ────────────────────────────
  float qnh      = calculer_qnh(pression, temp);
  stocker_pression(qnh);
  float tendance = calculer_tendance(qnh);

  // ── EP10 : Température + Humidité ───────────────────────
  zbTempHum.setTemperature(temp);
  zbTempHum.setHumidity(hum);
  zbTempHum.report();

  // ── EP11 : Pression locale brute ────────────────────────
  zbPression.setPressure(pression);
  zbPression.report();

  // ── EP12 : Résistance gaz ───────────────────────────────
  zbGaz.setAnalogInput(gas_kohm);
  zbGaz.reportAnalogInput();

  // ── EP13 : IAQ ──────────────────────────────────────────
  zbIAQ.setAnalogInput(iaq);
  zbIAQ.reportAnalogInput();

  // ── EP14 : QNH — pression niveau de la mer ──────────────
  zbQNH.setAnalogInput(qnh);
  zbQNH.reportAnalogInput();

  // ── EP15 : Tendance de pression (-3 à +3) ───────────────
  zbTendance.setAnalogInput(tendance);
  zbTendance.reportAnalogInput();

  // ── Debug série ──────────────────────────────────────────
  const char* libelle_tendance;
  switch ((int)tendance) {
    case -3: libelle_tendance = "FORTE DEPRESSION (-3)";    break;
    case -2: libelle_tendance = "Depression moderee (-2)";  break;
    case -1: libelle_tendance = "Legere baisse (-1)";       break;
    case  0: libelle_tendance = "Stable (0)";               break;
    case +1: libelle_tendance = "Legere hausse (+1)";       break;
    case +2: libelle_tendance = "Anticyclone modere (+2)";  break;
    case +3: libelle_tendance = "FORT ANTICYCLONE (+3)";    break;
    default: libelle_tendance = "En cours de calcul...";    break;
  }

  Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
  Serial.printf("Température  : %.2f °C\n",    temp);
  Serial.printf("Humidité     : %.2f %%RH\n",  hum);
  Serial.printf("Pression loc.: %.2f hPa\n",   pression);
  Serial.printf("QNH (mer)    : %.2f hPa\n",   qnh);
  Serial.printf("Gaz résist.  : %.1f kΩ\n",    gas_kohm);
  Serial.printf("IAQ estimé   : %.1f %%\n",    iaq);
  Serial.printf("Tendance     : %s\n",          libelle_tendance);
  Serial.printf("Mesures mém. : %u / %u\n",    buf_count, FENETRE_TENDANCE);
  Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
  Serial.println("[Zigbee] ✓ 6 endpoints envoyés");
}

// ============================================================
//  SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("==========================================");
  Serial.println("  BME680 → Zigbee  ESP32-H2  v3");
  Serial.printf ("  Altitude : %.0f m — QNH + Tendance\n", ALTITUDE_METRES);
  Serial.println("==========================================");

  // ── Initialisation buffer ────────────────────────────────
  memset(buffer_pression, 0, sizeof(buffer_pression));

  // ── BME680 ──────────────────────────────────────────────
  Wire.begin(I2C_SDA, I2C_SCL);
  if (!bme.begin(BME680_ADDR)) {
    Serial.println("[BME680] ERREUR : capteur non trouvé !");
    Serial.println("  → Vérifiez câblage SDA/SCL et adresse I2C");
    while (true) delay(1000);
  }
  bme.setTemperatureOversampling(BME680_OS_8X);
  bme.setHumidityOversampling(BME680_OS_2X);
  bme.setPressureOversampling(BME680_OS_4X);
  bme.setIIRFilterSize(BME680_FILTER_SIZE_3);
  bme.setGasHeater(320, 150);
  Serial.println("[BME680] Initialisé ✓");

  // ── EP10 : ZigbeeTempSensor ──────────────────────────────
  zbTempHum.setManufacturerAndModel("DIY", "BME680");
  zbTempHum.setPowerSource(ZB_POWER_SOURCE_MAINS);
  zbTempHum.setMinMaxValue(-40.0f, 85.0f);
  zbTempHum.setTolerance(0.5f);
  zbTempHum.addHumiditySensor(0.0f, 100.0f, 1.0f);

  // ── EP11 : ZigbeePressureSensor ─────────────────────────
  zbPression.setManufacturerAndModel("DIY", "BME680");
  zbPression.setPowerSource(ZB_POWER_SOURCE_MAINS);
  zbPression.setMinMaxValue(300.0f, 1100.0f);
  zbPression.setTolerance(1.0f);

  // ── EP12 : Résistance gaz ───────────────────────────────
  zbGaz.setManufacturerAndModel("DIY", "BME680");
  zbGaz.setPowerSource(ZB_POWER_SOURCE_MAINS);
  zbGaz.addAnalogInput();
  zbGaz.setAnalogInputDescription("Gas resistance kOhm");

  // ── EP13 : IAQ ──────────────────────────────────────────
  zbIAQ.setManufacturerAndModel("DIY", "BME680");
  zbIAQ.setPowerSource(ZB_POWER_SOURCE_MAINS);
  zbIAQ.addAnalogInput();
  zbIAQ.setAnalogInputDescription("IAQ estimated 0-100pct");

  // ── EP14 : QNH NOUVEAU ───────────────────────────────────
  zbQNH.setManufacturerAndModel("DIY", "BME680");
  zbQNH.setPowerSource(ZB_POWER_SOURCE_MAINS);
  zbQNH.addAnalogInput();
  zbQNH.setAnalogInputDescription("QNH sea level hPa");

  // ── EP15 : Tendance NOUVEAU ──────────────────────────────
  zbTendance.setManufacturerAndModel("DIY", "BME680");
  zbTendance.setPowerSource(ZB_POWER_SOURCE_MAINS);
  zbTendance.addAnalogInput();
  zbTendance.setAnalogInputDescription("Pressure trend -3 to +3");

  // ── Enregistrement des 6 endpoints ──────────────────────
  Zigbee.addEndpoint(&zbTempHum);
  Zigbee.addEndpoint(&zbPression);
  Zigbee.addEndpoint(&zbGaz);
  Zigbee.addEndpoint(&zbIAQ);
  Zigbee.addEndpoint(&zbQNH);       // NOUVEAU
  Zigbee.addEndpoint(&zbTendance);  // NOUVEAU

  // ── Démarrage Zigbee ─────────────────────────────────────
  Serial.println("[Zigbee] Démarrage...");
  if (!Zigbee.begin()) {
    Serial.println("[ERREUR] Zigbee.begin() échoué !");
    Serial.println("  → Partition Scheme : Zigbee 4MB with spiffs");
    Serial.println("  → Zigbee Mode      : Zigbee ED (End Device)");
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

  // Première mesure immédiate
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
      Serial.println("[BME680] Echec — nouvelle tentative dans 5s...");
      ts_derniere_mesure = millis() - MESURE_INTERVAL_MS + 5000UL;
    }
  }

  if (!Zigbee.connected()) {
    Serial.println("[Zigbee] Connexion perdue — reconnexion...");
    delay(3000);
  }

  delay(10);
}
