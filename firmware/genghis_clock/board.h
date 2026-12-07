#pragma once
#include <Arduino.h>
#include <Arduino_GFX_Library.h>

extern Arduino_CO5300 *gfx;

struct BatteryInfo {
  bool present;
  bool charging;
  bool usb;
  int percent;      // -1 si inconnu
  uint16_t mv;
};

bool boardBegin();                 // I2C, écran, PMU, tactile, IMU
void boardSetBrightness(uint8_t v);// 0 = écran éteint
bool boardTouchRead(int16_t &x, int16_t &y);
bool boardTouchActivity();         // vrai si un appui a eu lieu depuis le dernier appel
bool boardPowerKeyPressed();       // appui court sur PWR (à appeler ~4x/s)
bool boardMotionDetected();        // la carte a bougé
BatteryInfo boardBattery();
