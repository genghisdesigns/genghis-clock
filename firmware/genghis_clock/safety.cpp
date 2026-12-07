#include "safety.h"
#include "config.h"
#include "board.h"
#include <esp_ota_ops.h>
#include <esp_system.h>

// Survit aux redémarrages logiciels et aux plantages, pas aux coupures.
RTC_NOINIT_ATTR static uint32_t s_magic;
RTC_NOINIT_ATTR static uint32_t s_badBoots;
static const uint32_t MAGIC = 0x47454E47;  // "GENG"

// Le bootloader Arduino est compilé avec le retour arrière (rollback) actif.
// En renvoyant true, on dit au core de NE PAS valider la nouvelle version
// automatiquement : c'est safetyLoop() qui le fera, après 30 s sans plantage.
extern "C" bool verifyRollbackLater() { return true; }

static bool abnormalReset(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
    case ESP_RST_BROWNOUT:
      return true;
    default:
      return false;
  }
}

bool safetyShouldEnterSafeMode(String &reason) {
  if (s_magic != MAGIC) {
    s_magic = MAGIC;
    s_badBoots = 0;
  }
  if (abnormalReset(esp_reset_reason())) s_badBoots++;
  else s_badBoots = 0;

  if (s_badBoots >= CRASHES_FOR_SAFE) {
    s_badBoots = 0;  // le prochain redémarrage retentera le mode normal
    reason = "plantages repetes";
    return true;
  }

  // Fenêtre d'appui sur BOOT (appuyer APRES avoir mis sous tension,
  // pas pendant : BOOT maintenu au reset = mode téléchargement USB).
  pinMode(PIN_BOOT_BTN, INPUT_PULLUP);
  gfx->setTextColor(RGB565_DARKGREY);
  gfx->setTextSize(2);
  gfx->setCursor(150, 300);
  gfx->print("BOOT = secours");
  uint32_t t0 = millis();
  while (millis() - t0 < BOOT_WINDOW_MS) {
    if (digitalRead(PIN_BOOT_BTN) == LOW) {
      reason = "bouton BOOT";
      return true;
    }
    delay(20);
  }
  gfx->fillScreen(RGB565_BLACK);
  return false;
}

void safetyLoop(bool networkReady) {
  static bool validated = false;
  static bool stable = false;
  uint32_t now = millis();
  if (!validated && networkReady && now > VALIDATE_AFTER_MS) {
    validated = true;
    esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    Serial.printf("[safety] version validee (%d)\n", (int)err);
  }
  if (!stable && now > STABLE_AFTER_MS) {
    stable = true;
    s_badBoots = 0;
  }
}
