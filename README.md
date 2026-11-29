# ESP32H2 BME680-Zigbee
Module Zigbee Domotique pour Home Assistant  avec un ESP32-H2  et un BME680

<img width="150" height="150" alt="bme680" src="https://github.com/user-attachments/assets/7d2865d8-5d95-4b7c-992e-419e710e0bc6" />
<img width="625" height="302" alt="image" src="https://github.com/user-attachments/assets/a63c0f26-b7ef-4987-b44b-e4673785d47c" />
<img width="898" height="1264" alt="BME680-1" src="https://github.com/user-attachments/assets/073da022-6212-4de1-9613-ee3453cad3d0" />


Transmettre les paramètres d'un BME680 en Zigbee avec un ESP32-H2 vers Z2m de HA
Rôle du programme
Ce programme transforme l'ESP32-H2 en capteur environnemental Zigbee. Il lit 4 mesures physiques depuis le BME680 (I2C), les encode selon le protocole ZCL, et les transmet toutes les 30 secondes vers un coordinateur Zigbee2MQTT. Home Assistant reçoit automatiquement les valeurs via MQTT.

Architecture du programme
setup() — initialisation unique au démarrage
1.	Démarre le BME680 sur I2C (GPIO12=SDA, GPIO22=SCL)
2.	Configure les 4 endpoints Zigbee avec leurs clusters ZCL
3.	Enregistre les endpoints dans le core Zigbee
4.	Lance la radio Zigbee et cherche le coordinateur
5.	Effectue la première mesure dès la connexion

loop() — boucle répétée toutes les ~10ms
Vérifie si l'intervalle de 30s est écoulé. Si oui : lit le BME680, calcule l'IAQ, envoie les 4 valeurs via Zigbee. Surveille aussi la connexion Zigbee.

Dépendances bibliothèques et configuration Arduino IDE v 2.3.9
Zigbee (core 3.3.8) 
Adafruit BME680 
Adafruit Unified Sensor 
Board: ESP32H2 Dev Module 
Partition: Zigbee 4MB with spiffs 
Mode: Zigbee ED (End Device)

Paramètres — les seules valeurs à modifier selon ton matériel sont I2C_SDA, I2C_SCL, BME680_ADDR (0x76 ou 0x77 selon la position de ta broche SDO) et MESURE_INTERVAL_MS si tu veux plus ou moins de fréquence d'envoi.

Variables — l'objet bme de la bibliothèque Adafruit est le pivot central. Après bme.endReading(), ses champs publics (bme.temperature, bme.humidity, bme.pressure, bme.gas_resistance) contiennent directement les mesures brutes dans leurs unités natives (°C, %RH, Pa, Ω).

Endpoints — EP10 est particulier car il héberge deux clusters sur un seul objet C++ (ZigbeeTempSensor). Les EP12 et EP13 utilisent tous les deux le même cluster 0x000C (Analog Input) mais sur des endpoints différents — c'est ce qui les différencie dans Z2M.

Clusters ZCL — les clusters 0x0402, 0x0405 et 0x0403 sont des clusters "mesure" standardisés que Z2M reconnaît immédiatement avec les bonnes unités (°C, %RH, hPa). Le cluster 0x000C est le cluster générique pour tout ce qui n'a pas de cluster dédié — c'est pourquoi l'unité apparaît comme "°C" par défaut dans Z2M (bug du générateur automatique) et doit être corrigée dans le convertisseur externe bme680.js.

API 3.3.8 — la règle absolue est set*() d'abord (écrit en mémoire locale), puis report() (envoie sur le réseau). Si tu appelles report() sans set*() avant, Z2M reçoit la valeur précédente ou zéro.


Paramètres matériels (#define)
Constante	Valeur	Explication
I2C_SDA	12	GPIO SDA du bus I2C — broche de données vers BME680
I2C_SCL	22	GPIO SCL du bus I2C — broche d'horloge vers BME680
BME680_ADDR	0x77	Adresse I2C du BME680. 0x76 si broche SDO reliée à GND. 0x77 si SDO reliée à VCC.
SEA_LEVEL_HPA	1013.25	Pression au niveau de la mer (hPa). Utilisée pour calculer l'altitude — non transmise en Zigbee dans cette version.

Paramètres de timing
Constante	Valeur	Explication
MESURE_INTERVAL_MS	30000 ms	Intervalle entre deux lectures du BME680 et deux envois Zigbee. 30s est un bon compromis entre réactivité et économie de bande passante radio.
ZIGBEE_TIMEOUT_MS	90000 ms	Durée max d'attente du coordinateur au démarrage. Si Z2M ne répond pas en 90s, l'ESP32-H2 redémarre automatiquement.

Numéros d'endpoints (#define)
Constante	Valeur	Justification
EP_TEMP_HUM	10	Endpoint température + humidité. On commence à 10 pour laisser 1-9 libres pour d'autres usages futurs.
EP_PRESSION	11	Endpoint pression atmosphérique. Numéro consécutif pour logique de lecture.
EP_GAZ	12	Endpoint résistance gaz brute en kΩ.
EP_IAQ	13	Endpoint indice de qualité d'air estimé (0-100%).

Les numéros d'endpoints peuvent être n'importe quelle valeur de 1 à 254. Ils doivent simplement être uniques sur le même device. Z2M les utilise pour créer des entités séparées dans HA.





Variables

Objets globaux instanciés
Variable	Type	Rôle
bme	Adafruit_BME680	Objet principal du capteur. Après un appel réussi à bme.endReading(), ses champs publics contiennent les mesures brutes : bme.temperature, bme.humidity, bme.pressure, bme.gas_resistance.
zbTempHum	ZigbeeTempSensor(10)	Endpoint Zigbee 10. Gère les clusters température (0x0402) et humidité (0x0405) sur le même endpoint.
zbPression	ZigbeePressureSensor(11)	Endpoint Zigbee 11. Gère le cluster pression (0x0403).
zbGaz	ZigbeeAnalog(12)	Endpoint Zigbee 12. Cluster Analog Input (0x000C) pour la résistance gaz en kΩ.
zbIAQ	ZigbeeAnalog(13)	Endpoint Zigbee 13. Cluster Analog Input (0x000C) pour l'IAQ estimé 0-100%.
ts_derniere_mesure	uint32_t	Timestamp (millis) de la dernière mesure envoyée. Comparé à millis() dans loop() pour décider si 30s se sont écoulées.

Variables locales dans les fonctions
Variable	Où	Rôle
temp	envoyer_zigbee()	float — température en °C depuis bme.temperature
hum	envoyer_zigbee()	float — humidité en %RH depuis bme.humidity
pression	envoyer_zigbee()	float — pression en hPa = bme.pressure / 100.0f (conversion Pa→hPa)
gas_kohm	envoyer_zigbee()	float — résistance gaz en kΩ = bme.gas_resistance / 1000.0f (conversion Ω→kΩ)
iaq	envoyer_zigbee()	float — IAQ calculé par calculer_iaq(), valeur 0.0 à 100.0
gas_score	calculer_iaq()	Score gaz normalisé (0-100) basé sur log de la résistance
hum_score	calculer_iaq()	Score humidité (0-100), optimum à 40%RH
fin	lire_bme680()	uint32_t — timestamp retourné par bme.beginReading(), 0 si erreur
t0	setup()	uint32_t — timestamp de début d'attente Zigbee, pour calculer le timeout de 90s

Qu'est-ce qu'un endpoint ?

Un endpoint est un point d'accès applicatif sur le device Zigbee, identifié par un numéro 1-254. C'est l'équivalent d'un port réseau. Chaque endpoint héberge un ou plusieurs clusters ZCL. Z2M crée une entité Home Assistant distincte pour chaque endpoint.

EP#	Classe C++	Mesures	Entité HA créée
EP10	ZigbeeTempSensor	Température (°C) + Humidité (%RH)	sensor.*_temperature
sensor.*_humidity
EP11	ZigbeePressureSensor	Pression (hPa)	sensor.*_pressure
EP12	ZigbeeAnalog	Résistance gaz (kΩ)	sensor.*_analog_input
EP13	ZigbeeAnalog	IAQ estimé (0-100%)	sensor.*_analog_input_2

EP10 gère DEUX mesures (température + humidité) sur un seul endpoint. C'est possible car ZigbeeTempSensor inclut nativement les deux clusters 0x0402 et 0x0405. La méthode addHumiditySensor() active le cluster humidité sur le même endpoint.

Déclaration dans setup()
Zigbee.addEndpoint(&zbTempHum); // EP10 Zigbee.addEndpoint(&zbPression); // EP11 Zigbee.addEndpoint(&zbGaz); // EP12 Zigbee.addEndpoint(&zbIAQ); // EP13 Zigbee.begin();

L'ordre d'appel de addEndpoint() n'a pas d'importance pour Zigbee. Ce qui compte c'est que tous les endpoints soient enregistrés AVANT l'appel à Zigbee.begin().


Qu'est-ce qu'un cluster ZCL ?

Un cluster est un groupe standardisé d'attributs et de commandes, identifié par un ID hexadécimal (défini dans la spécification ZCL). Tous les coordinateurs Zigbee reconnaissent les mêmes clusters — c'est ce qui garantit l'interopérabilité. Z2M lit les IDs de clusters et crée automatiquement les entités HA correspondantes.

Cluster ID	Nom ZCL	Endpoint	Attribut utilisé	Unité
0x0402	Temperature Measurement	EP10	measuredValue (int16s) = °C × 100	°C
0x0405	Relative Humidity	EP10	measuredValue (uint16u) = %RH × 100	%RH
0x0403	Pressure Measurement	EP11	measuredValue (int16s) = hPa × 10	hPa
0x000C	Analog Input (Basic)	EP12	presentValue (float32) = kΩ direct	kΩ
0x000C	Analog Input (Basic)	EP13	presentValue (float32) = % direct	%
Les clusters 0x0402, 0x0405 et 0x0403 encodent les valeurs en entiers × 100 ou × 10 en interne. La lib Zigbee d'Espressif fait la conversion automatiquement — tu passes un float en °C et elle encode en int16s. Le cluster 0x000C accepte directement un float32 sans conversion.

Pourquoi Analog Input pour le gaz et l'IAQ ?

Il n'existe pas de cluster ZCL standardisé pour la qualité d'air (IAQ) ni pour la résistance gaz. Le cluster 0x000C Analog Input est le cluster générique ZCL qui accepte n'importe quelle valeur float — c'est le choix pragmatique standard pour les grandeurs sans cluster dédié. Z2M le reconnaît et crée une entité sensor dans HA.



API Zigbee 3.3.8

ZigbeeTempSensor — méthodes utilisées
Méthode	Arguments	Quand	Rôle
setManufacturerAndModel()	"DIY", "BME680"	setup()	Définit le fabricant et le modèle affichés dans Z2M
setPowerSource()	ZB_POWER_SOURCE_MAINS	setup()	Déclare la source d'alim. Attention : ZB_POWER_SOURCE_DC_SOURCE n'existe PAS en 3.3.8 → erreur de compilation
setMinMaxValue()	-40.0f, 85.0f	setup()	Déclare les bornes du capteur à Z2M pour calibrer l'entité HA
setTolerance()	0.5f	setup()	Précision ±0.5°C déclarée dans l'attribut ZCL
addHumiditySensor()	0.0f, 100.0f, 1.0f	setup()	Active le cluster 0x0405 humidité sur le MÊME endpoint. Args: min, max, tolérance
setTemperature()	float °C	envoyer_zigbee()	Écrit la valeur dans l'attribut ZCL local (pas encore envoyé)
setHumidity()	float %RH	envoyer_zigbee()	Écrit l'humidité dans l'attribut ZCL local
report()	aucun	envoyer_zigbee()	Envoie température ET humidité vers le coordinateur en un seul appel





ZigbeePressureSensor — méthodes utilisées
Méthode	Arguments	Rôle
setMinMaxValue()	300.0f, 1100.0f	Plage BME680 en hPa
setTolerance()	1.0f	Précision ±1 hPa
setPressure()	float hPa	Écrit la valeur ZCL locale
report()	aucun	Envoie vers le coordinateur

ZigbeeAnalog — méthodes utilisées
Méthode	Arguments	Rôle
addAnalogInput()	aucun	Active le cluster 0x000C sur cet endpoint. Obligatoire en setup().
setAnalogInputDescription()	const char*	Texte affiché dans Z2M comme nom de la valeur
setAnalogInput()	float	Écrit la valeur courante (kΩ ou % selon l'endpoint)
reportAnalogInput()	aucun	Envoie la valeur vers le coordinateur

Règle fondamentale : set*() écrit la valeur en mémoire locale. report() ou reportAnalogInput() envoie sur le réseau Zigbee. Sans l'appel report(), rien n'est transmis.

Fonctions

calculer_iaq(gas_ohms, humidity)
Calcul de l'indice de qualité d'air estimé
La lib BSEC2 de Bosch (IAQ certifié) n'est pas compatible Arduino/ESP32-H2. Cette fonction fournit une estimation relative basée sur deux facteurs :
Facteur	Poids	Algorithme
Score gaz	75%	Logarithme de la résistance gaz normalisé sur 50kΩ (référence air propre). Résistance haute = air propre = score élevé.
Score humidité	25%	Optimum à 40%RH = 100%. Dégradation linéaire en dessous de 38% et au-dessus de 42%.
gas_score = log(gas_ohms) / log(50000.0f) × 100 // normalisé sur 50kΩ iaq = (gas_score × 0.75) + (hum_score × 0.25) // composite
Un IAQ de 100% = air propre. Un IAQ de 0% = air très pollué. C'est une valeur relative — pas une mesure calibrée comme le standard Bosch IAQ (0-500).


lire_bme680()
Lecture non bloquante du BME680
Le BME680 nécessite un temps de chauffe pour le capteur gaz. La lecture se fait en deux étapes séparées :

1. bme.beginReading() — démarre la mesure, retourne le timestamp de fin estimé
2. delay(bme.remainingReadingMillis()) — attend exactement le temps nécessaire
3. bme.endReading() — récupère les résultats dans les champs de l'objet bme

Retourne true si OK, false si erreur (capteur déconnecté par exemple).

envoyer_zigbee()
Séquence d'envoi des 4 mesures
Appelée uniquement si Zigbee.connected() est vrai. Convertit les unités brutes du BME680, appelle les setters ZCL, puis déclenche les reports :
bme.pressure Pa→÷ 100→hPa float→setPressure()
bme.gas_resistance Ω→÷ 1000→kΩ float→setAnalogInput()


Flux complet

Chemin d'une valeur : capteur → Home Assistant
#	Étape	Ce qui se passe
1	Capteur physique	BME680 mesure la température, humidité, pression et résistance gaz via I2C (GPIO12/22)
2	lire_bme680()	beginReading() démarre, delay() attend, endReading() peuple les champs bme.temperature, bme.humidity, etc.
3	envoyer_zigbee()	Calcule pression en hPa, gaz en kΩ, IAQ estimé
4	Setters ZCL	setTemperature(temp), setHumidity(hum), etc. écrivent les valeurs dans les attributs ZCL locaux en RAM
5	Report ZCL	report(), reportAnalogInput() construisent des trames ZCL "attribute-report" chiffrées AES-128
6	Radio IEEE 802.15.4	L'ESP32-H2 émet les trames sur le canal Zigbee (2.4 GHz)
7	Coordinateur Z2M	Reçoit, déchiffre, décode les clusters ZCL, publie sur MQTT
8	Home Assistant	Lit les topics MQTT → met à jour les entités sensor.*_temperature, etc.



Ordre impératif dans setup()
Ordre	Appel	Pourquoi cet ordre ?
1	Wire.begin(SDA, SCL)	I2C doit être actif avant bme.begin()
2	bme.begin(addr)	Initialise le BME680 sur le bus I2C
3	addHumiditySensor()	Doit être appelé AVANT addEndpoint()
4	Zigbee.addEndpoint()	Enregistre tous les endpoints avant begin()
5	Zigbee.begin()	Démarre la radio — aucun endpoint ne peut être ajouté après
6	Attente Zigbee.connected()	Bloque jusqu'à l'association avec le coordinateur
7	Première mesure	Envoi immédiat dès la connexion pour ne pas attendre 30s





API ZigbeeTempSensor — confirmée 3.3.8
Les logs de debug montrent que setTemperature() attend une valeur float en °C et la convertit en interne en centièmes de degré, et que setHumidity() fonctionne de la même façon. La méthode report() envoie les deux mesures (température et humidité) en un seul appel — pas reportTemperature() et reportHumidity() séparément. 
addHumiditySensor(min, max, tolerance) prend 3 arguments et doit être appelée dans setup() avant Zigbee.addEndpoint() pour activer le cluster humidité sur l'endpoint température. 
API ZigbeePressureSensor — confirmée 3.3.8
setPressure() attend une valeur en hPa, et setMinMaxValue() ainsi que setTolerance() permettent de calibrer les bornes et la précision déclarées à Z2M. 

Architecture des 4 endpoints
EP	Classe	Données	Cluster ZCL
10	ZigbeeTempSensor	Temp + Humidité	0x0402 + 0x0405
11	ZigbeePressureSensor	Pression (hPa)	0x0403
12	ZigbeeAnalog	Résistance gaz (kΩ)	0x000C
13	ZigbeeAnalog	IAQ estimé (0–100%)	0x000C



Note sur l'IAQ
Il n'existe pas encore de cluster ZCL standardisé pour la qualité d'air (IAQ) dans la lib Arduino 3.3.8 — le cluster Analog Input générique est la solution correcte dans ce cas. La valeur IAQ calculée ici est une estimation relative basée sur la résistance gaz brute. Pour un IAQ certifié Bosch, la librairie BSEC2 serait nécessaire mais elle n'est pas encore compatible ESP32-H2 sous Arduino. 

Délais de signe de vie :

Les périphériques Zigbee sur secteur et sur pile n'ont pas les mêmes délais pour signaler qu'ils sont actif.

Par exemple dans Zigbee2MQTT
- Les routeurs et appareils sur secteur ont un délais par défaut de 10 minutes pour se signaler. sans signe de vie (envois de données), Zigbee2MQTT envoie un ping. L’appareil n’est déclaré hors ligne que si le ping échoue.
- appareils sur pile ont un délais par défaut de 25 heures (1500 min) pour envoyer des données sinon il est déclaré hors ligne. Aucun ping possible, car l’appareil dort. Il doit donc émettre de lui-même ,en fait le plus souvent il émet quand il y a une variation des paramètres qu'il surveille (exemple humidité, température etc.)..

Un message du forum Home Assistant indique que le réglage équivalent de "ZHA" est fixé à 6 heures pour les appareils sur pile .

Notre appareil est déclaré sur secteur, donc considéré comme actif par Zigbee2MQTT, avec un délai de 10 minutes :
•	Comme sa radio reste allumée, il répond aux pings. Il n’a donc pas besoin d’envoyer un message toutes les 10 minutes pour rester « en ligne ».
•	Si vous voulez qu’il apparaisse hors ligne plus vite en cas de panne, par exemple après 2 ou 3 minutes, réglez timeout: 3 pour cet appareil dans Zigbee2MQTT.
•	Avec ZHA, ne comptez pas sur un ping : prévoyez plutôt un envoi périodique de vos mesures bien plus fréquent que le délai de disponibilité.

Dans le sketch, vous réglez normalement l’intervalle minimal, l’intervalle maximal et le seuil de variation de chaque capteur (via la méthode setReporting(min, max, delta) des classes Zigbee du core, à vérifier dans votre version). Une valeur courante est un envoi toutes les 30 à 60 s, plus un envoi forcé toutes les 5 à 10 min même sans variation. Ce dernier permet à Home Assistant de voir l’appareil comme « vivant ».
Notez que Zigbee2MQTT ou ZHA peuvent réécrire cette configuration de reporting à l’appairage ou à la reconfiguration, et remplacer vos valeurs.



Câblage BME680
BME680  →  ESP32-H2
VCC     →  3.3V
GND     →  GND
SDA     →  GPIO 12
SCL     →  GPIO 22
SDO     →  GND  (force l'adresse I2C sur 0x76)

