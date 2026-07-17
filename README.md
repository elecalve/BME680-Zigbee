# BME680-Zigbee
Module Zigbee Domotique pour Home Assistant  avec un ESP32-H2  et un BME680

Ce programme lit 4 mesures physiques depuis le BME680 (I2C), les encode selon le protocole ZCL, et les transmet toutes les 30 secondes vers un coordinateur Zigbee2MQTT. Home Assistant reçoit automatiquement les valeurs via MQTT.

/**
 * Sidewinder - Defcon4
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
