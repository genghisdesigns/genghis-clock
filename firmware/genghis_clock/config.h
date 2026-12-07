#pragma once
// ---------------------------------------------------------------------------
//  Genghis Clock — configuration de compilation
//  Les réglages modifiables à chaud (fuseau, ville, luminosité...) sont dans
//  la page web de la carte et stockés en mémoire (NVS), pas ici.
// ---------------------------------------------------------------------------

// Nom réseau : http://genghis-clock.local et Wi-Fi de configuration "Genghis-Clock"
#define DEVICE_NAME      "genghis-clock"
#define PORTAL_AP_NAME   "Genghis-Clock"

// Mot de passe PAR DÉFAUT du Wi-Fi de configuration et de la page web
// (utilisateur "admin"). Change-le au premier usage dans la page web :
// il est alors stocké sur la carte, jamais dans le firmware ni sur GitHub.
#ifndef GENGHIS_PASSWORD
#define GENGHIS_PASSWORD "changeme123"
#endif
#define WEB_USER "admin"

// URL de mise à jour par défaut (release GitHub "latest").
// Remplace TON_COMPTE par ton identifiant GitHub, ou injecte UPDATE_URL au build.
#ifndef UPDATE_URL
#define UPDATE_URL "https://github.com/TON_COMPTE/genghis-clock/releases/latest/download/firmware.bin"
#endif

// Version (injectée par la GitHub Action : build-<numéro>)
#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

// Fuseau "maison" affiché en second quand tu es ailleurs
#define HOME_TZ_NAME "Paris"
#define HOME_TZ      "CET-1CEST,M3.5.0,M10.5.0/3"

// Météo par défaut (Open-Meteo, sans clé API)
#define DEFAULT_CITY "Hegenheim"
#define DEFAULT_LAT  47.56f
#define DEFAULT_LON  7.53f

// Sécurité : délais
#define VALIDATE_AFTER_MS   30000UL   // nouvelle version validée après 30 s sans plantage
#define STABLE_AFTER_MS     300000UL  // compteur de plantages remis à zéro après 5 min
#define CRASHES_FOR_SAFE    3         // 3 redémarrages anormaux de suite -> mode secours
#define BOOT_WINDOW_MS      1500UL    // appui BOOT pendant ce délai -> mode secours

#define PIN_BOOT_BTN 0
