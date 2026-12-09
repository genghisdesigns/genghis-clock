#pragma once
#include <Arduino.h>

struct Weather {
  bool valid;
  float temp;
  float tmin;
  float tmax;
  int code;
  uint32_t fetchedMs;
};

enum class NetState { Connecting, Portal, Online };

void netBegin(bool safeMode);
void netLoop();
NetState netState();
bool netReady();                 // en ligne ou portail de config actif
String netIp();
String netSsid();
void netStartPortal();           // forcer la configuration d'un nouveau Wi-Fi
void netRequestPull();           // lancer la mise à jour depuis l'URL (traitée dans netLoop)
void netRequestWeather();        // forcer une actualisation météo
Weather netWeather();
const char *weatherLabel(int code);

// Rappel pendant une mise à jour : progression 0..100, ou -1 = échec
typedef void (*UpdateProgressCb)(int percent, const char *msg);
void netSetProgressCallback(UpdateProgressCb cb);

// Une seule connexion TLS à la fois (météo, HA, mise à jour) pour ménager la RAM
void netTlsLock();
void netTlsUnlock();
