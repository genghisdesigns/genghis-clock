# Genghis Clock

Horloge / assistant pour la **Waveshare ESP32-S3-Touch-AMOLED-1.75C** (fonctionne aussi sur la 1.75 standard, même brochage).

- Heure synchronisée par Internet, fuseaux prédéfinis (Paris, Tokyo, Delhi, Londres, New York) + heure de Paris affichée en second quand tu es ailleurs
- Météo du jour (Open-Meteo, sans clé)
- Batterie, mise en veille sur batterie, réveil au toucher, au mouvement ou par le bouton PWR, luminosité réduite la nuit, léger décalage de l'affichage chaque minute (anti-marquage AMOLED)
- **Mise à jour sans câble**, 3 façons : bouton sur la montre (télécharge la dernière release GitHub), page web (envoi d'un `.bin` depuis Safari), ArduinoOTA (depuis un ordinateur)
- **Protection** : une nouvelle version qui plante dans les 30 s est annulée automatiquement au redémarrage suivant (rollback du bootloader), + mode secours

## 1. Mettre le code sur GitHub (une fois)

1. Crée un dépôt **public** `genghis-clock` (public = la montre peut télécharger les mises à jour toute seule ; aucun secret n'est dans le code).
2. Pousse tout le contenu de ce dossier, **y compris le dossier caché `.github/`**.
3. Onglet **Actions** : la compilation se lance (5 à 10 min la première fois). À la fin, une release `build-N` contient :
   - `genghis-clock-factory.bin` : image complète, pour le premier flash USB
   - `firmware.bin` : pour les mises à jour sans fil

## 2. Premier flash (une fois, avec un ordinateur et Chrome/Edge)

1. Branche la carte en USB-C.
2. Ouvre https://espressif.github.io/esptool-js/ → **Connect** → choisis le port.
3. Adresse **0x0**, fichier `genghis-clock-factory.bin` → **Program**.
4. Si la connexion échoue : débranche, maintiens **BOOT**, rebranche le câble, relâche BOOT, puis réessaie.

## 3. Premier démarrage

1. Sur ton téléphone, connecte-toi au Wi-Fi **Genghis-Clock** (mot de passe `changeme123`), choisis ton Wi-Fi.
2. Touche l'écran : l'adresse de la montre s'affiche. Ouvre **http://genghis-clock.local** (ou l'IP) — utilisateur `admin`, mot de passe `changeme123`.
3. Dans **Réglages** : change le mot de passe, vérifie l'URL de mise à jour, la ville et les coordonnées météo.

## 4. Coder depuis l'iPad

1. Sur la page du dépôt, appuie sur la touche **.** (ou remplace `github.com` par `github.dev`) : éditeur de code dans Safari.
2. Modifie, puis **Commit & Push** sur `main`. L'Action compile et publie une release.
3. Sur la montre : touche l'écran → **appui long** sur **Mettre à jour**. Elle télécharge la dernière release, s'installe, redémarre.
   - Alternative : page web → **Mettre à jour (fichier .bin)** avec `firmware.bin` téléchargé dans Fichiers.

## En voyage

- **Wi-Fi d'hôtel** : si le réseau connu est absent, la montre ouvre son Wi-Fi **Genghis-Clock** pour en choisir un autre. Les Wi-Fi avec page de connexion (hôtels) ne marchent pas : utilise le **partage de connexion du téléphone**, idéalement configuré dès le départ.
- **Fuseau** : touche l'écran → bouton **Fuseau** (Paris → Tokyo → Delhi → …), ou page web.
- **Changer de Wi-Fi à la main** : touche l'écran → appui long sur **Changer Wi-Fi**.
- **Pas d'horloge sauvegardée** : la 1.75C n'a pas de puce RTC à pile. Après une coupure complète, l'heure revient dès que le Wi-Fi est là.

## Écrans

Balayer vers la gauche depuis l'horloge : **Maison** (températures, thermostats, PC) → **Atelier** (état des imprimantes, consommation, temps d'impression, prise marche/arrêt par appui long, refusée pendant une impression) → **Tâches** (liste `todo.taches` de Home Assistant, appui long = fait). Balayer vers la droite pour revenir, ou toucher le fond d'un écran.

Home Assistant : URL et jeton longue durée à saisir sur la page web de la montre.

## Si ça plante

| Situation | Ce qui se passe |
|---|---|
| La nouvelle version plante au démarrage ou dans les 30 s | Retour automatique à la version précédente au redémarrage |
| Plantages répétés (3 de suite) | Mode secours automatique |
| Tu veux forcer le mode secours | Mets sous tension, puis appuie sur **BOOT** pendant que « BOOT = secours » s'affiche (1,5 s) |

Le **mode secours** n'affiche que l'IP et la version, et garde la page web de mise à jour : envoie une version corrigée.

⚠️ Ne maintiens pas BOOT *pendant* la mise sous tension : ça passe en mode téléchargement USB (normal, mais rien ne s'affiche).

## Compiler en local (optionnel)

Avec [arduino-cli](https://arduino.github.io/arduino-cli/) et le core `esp32:esp32@3.3.11` :

```sh
scripts/fetch_libs.sh
scripts/build.sh
```

Arduino IDE : réglages équivalents → ESP32S3 Dev Module, PSRAM « OPI PSRAM », Flash 16 MB, partition « 16M Flash (3MB APP/9.9MB FATFS) », USB CDC On Boot « Enabled ». Copier le contenu de `libraries/` dans le dossier des bibliothèques Arduino.

## Structure

```
firmware/genghis_clock/
  genghis_clock.ino   démarrage, mode secours
  config.h            réglages de compilation
  board.*             écran CO5300, tactile CST9217, IMU QMI8658, PMU AXP2101
  ui.*                écrans LVGL (horloge, infos, progression)
  net.*               Wi-Fi, page web, mises à jour, météo
  safety.*            rollback et mode secours
  settings.*          réglages en mémoire (fuseau, ville, mot de passe…)
libraries/lv_conf.h   configuration LVGL 8.4
scripts/              téléchargement des bibliothèques, compilation
.github/workflows/    compilation + release automatiques
```

Police de l'heure : Montserrat Medium 120 px (licence SIL OFL), générée avec lv_font_conv.

Bibliothèques (versions figées) : LVGL 8.4.0, GFX Library for Arduino 1.6.4, SensorLib 0.3.3, XPowersLib 0.2.6 (fournies par Waveshare), WiFiManager 2.0.17, ArduinoJson 7.4.3.
