#pragma once
#include <Arduino.h>

struct TzPreset {
  const char *name;
  const char *posix;
};

extern const TzPreset TZ_PRESETS[];
extern const size_t TZ_PRESET_COUNT;

struct Settings {
  String tzName;      // "Tokyo"
  String tz;          // POSIX TZ, ex. "JST-9"
  String city;        // affichage météo
  float lat;
  float lon;
  String updateUrl;   // firmware.bin à télécharger
  uint8_t brightness; // 10..255
  uint16_t sleepS;    // extinction écran sur batterie (0 = jamais)
  String password;    // page web + Wi-Fi de config (8 car. min)
  String haUrl;       // ex. https://xxx.ts.net ou http://192.168.1.x:8123
  String haToken;     // jeton d'accès longue durée HA
};

extern Settings g_settings;

void settingsLoad();
void settingsSave();
void settingsApplyTz();          // applique g_settings.tz à l'heure système
void settingsNextTzPreset();     // fait défiler les fuseaux prédéfinis
