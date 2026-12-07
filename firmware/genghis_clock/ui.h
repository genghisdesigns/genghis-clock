#pragma once
#include <Arduino.h>

void uiBegin();              // initialise LVGL et construit les écrans
void uiLoop();               // à appeler dans loop() (~toutes les 5 ms)
void uiShowProgress(int percent, const char *msg);  // écran de mise à jour
void uiWake();               // rallume l'écran et relance le délai d'extinction
