// ===========================================================================
//  Genghis Clock — horloge / assistant pour Waveshare ESP32-S3-Touch-AMOLED-1.75(C)
//
//  Fonctions : heure NTP + fuseaux, météo Open-Meteo, batterie, veille,
//  configuration Wi-Fi depuis le téléphone, mise à jour sans câble
//  (page web, URL GitHub, ArduinoOTA), retour automatique à la version
//  précédente en cas de plantage, mode secours.
// ===========================================================================
#include "config.h"
#include "settings.h"
#include "board.h"
#include "safety.h"
#include "net.h"
#include "ui.h"

static bool g_safeMode = false;

static void onUpdateProgress(int pct, const char *msg) {
  if (g_safeMode) {
    gfx->fillRect(60, 300, 346, 40, RGB565_BLACK);
    gfx->setCursor(80, 310);
    gfx->setTextColor(RGB565_ORANGE);
    if (pct >= 0) gfx->printf("MAJ %d%%", pct);
    else gfx->print(msg);
  } else {
    uiShowProgress(pct, msg);
  }
}

// --------------------------------------------------------------------------
//  Mode secours : pas de LVGL, uniquement Wi-Fi + page de mise à jour.
// --------------------------------------------------------------------------
static void safeScreen(const String &reason) {
  static String last;
  String ip;
  switch (netState()) {
    case NetState::Online: ip = netIp(); break;
    case NetState::Portal: ip = "Wi-Fi " PORTAL_AP_NAME " > 192.168.4.1"; break;
    default: ip = "connexion Wi-Fi..."; break;
  }
  if (ip == last) return;
  last = ip;
  gfx->fillScreen(RGB565_BLACK);
  gfx->setTextColor(RGB565_RED);
  gfx->setTextSize(3);
  gfx->setCursor(110, 140);
  gfx->print("MODE SECOURS");
  gfx->setTextSize(2);
  gfx->setTextColor(RGB565_LIGHTGREY);
  gfx->setCursor(90, 190);
  gfx->print("(" + reason + ")");
  gfx->setTextColor(RGB565_WHITE);
  gfx->setCursor(60, 240);
  gfx->print(ip);
  gfx->setCursor(60, 270);
  gfx->print("Version " FW_VERSION);
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n[genghis] demarrage " FW_VERSION);

  settingsLoad();
  settingsApplyTz();
  boardBegin();

  String reason;
  g_safeMode = safetyShouldEnterSafeMode(reason);
  netSetProgressCallback(onUpdateProgress);

  if (g_safeMode) {
    Serial.println("[genghis] MODE SECOURS : " + reason);
    boardSetBrightness(120);
    netBegin(true);
    for (;;) {
      netLoop();
      safetyLoop(netReady());
      safeScreen(reason);
      delay(10);
    }
  }

  uiBegin();
  netBegin(false);
}

void loop() {
  netLoop();
  safetyLoop(netReady());
  uiLoop();
  delay(5);
}
