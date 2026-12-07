#include "board.h"
#include <Wire.h>
#include "pin_config.h"       // brochage Waveshare 1.75C (bibliothèque board_config)
#include "TouchDrvCSTXXX.hpp"
#include <SensorQMI8658.hpp>
#include <XPowersLib.h>

static Arduino_DataBus *bus = new Arduino_ESP32QSPI(
  LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
Arduino_CO5300 *gfx = new Arduino_CO5300(
  bus, LCD_RESET, 0 /* rotation */, LCD_WIDTH, LCD_HEIGHT, 6, 0, 0, 0);

static TouchDrvCST92xx touch;
static SensorQMI8658 imu;
static XPowersPMU pmu;

static bool touchOk = false, imuOk = false, pmuOk = false;
static volatile bool touchIrq = false;
static bool touchActivity = false;
static int16_t lastX = 0, lastY = 0;
static uint32_t lastTouchMs = 0;
static bool displayIsOn = true;

static void IRAM_ATTR onTouchIrq() { touchIrq = true; }

bool boardBegin() {
  Wire.begin(IIC_SDA, IIC_SCL);

  // --- Gestion d'alimentation (AXP2101) ---
  pmuOk = pmu.begin(Wire, AXP2101_SLAVE_ADDRESS, IIC_SDA, IIC_SCL);
  if (pmuOk) {
    pmu.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
    pmu.setChargeTargetVoltage(XPOWERS_AXP2101_CHG_VOL_4V2);
    pmu.clearIrqStatus();
    pmu.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ);
    pmu.enableBattDetection();
    pmu.enableBattVoltageMeasure();
    pmu.enableVbusVoltageMeasure();
    pmu.enableSystemVoltageMeasure();
  } else {
    Serial.println("[board] PMU absent");
  }

  // --- Écran ---
  if (!gfx->begin()) {
    Serial.println("[board] ecran KO");
    return false;
  }
  gfx->fillScreen(RGB565_BLACK);
  gfx->setBrightness(180);

  // --- Tactile CST9217 (séquence reprise de l'exemple Waveshare) ---
  pinMode(TP_RST, OUTPUT);
  digitalWrite(TP_RST, LOW);
  delay(30);
  digitalWrite(TP_RST, HIGH);
  delay(80);
  touch.setPins(TP_RST, TP_INT);
  touchOk = touch.begin(Wire, 0x5A, IIC_SDA, IIC_SCL);
  if (touchOk) {
    touch.reset();
    touch.setMaxCoordinates(LCD_WIDTH, LCD_HEIGHT);
    touch.setMirrorXY(true, true);
    pinMode(TP_INT, INPUT_PULLUP);
    attachInterrupt(TP_INT, onTouchIrq, FALLING);
  } else {
    Serial.println("[board] tactile absent");
  }

  // --- IMU QMI8658 (réveil au mouvement) ---
  imuOk = imu.begin(Wire, QMI8658_L_SLAVE_ADDRESS, IIC_SDA, IIC_SCL);
  if (imuOk) {
    imu.configAccelerometer(SensorQMI8658::ACC_RANGE_4G, SensorQMI8658::ACC_ODR_62_5Hz,
                            SensorQMI8658::LPF_MODE_0);
    imu.enableAccelerometer();
  } else {
    Serial.println("[board] IMU absente");
  }
  return true;
}

void boardSetBrightness(uint8_t v) {
  if (v == 0) {
    if (displayIsOn) {
      gfx->setBrightness(0);
      gfx->displayOff();
      displayIsOn = false;
    }
    return;
  }
  if (!displayIsOn) {
    gfx->displayOn();
    displayIsOn = true;
  }
  gfx->setBrightness(v);
}

bool boardTouchRead(int16_t &x, int16_t &y) {
  if (!touchOk) return false;
  if (touchIrq) {
    touchIrq = false;
    int16_t xs[5], ys[5];
    uint8_t n = touch.getPoint(xs, ys, touch.getSupportTouchPoint());
    if (n > 0) {
      lastX = xs[0];
      lastY = ys[0];
      lastTouchMs = millis();
      touchActivity = true;
    }
  }
  // Le CST9217 envoie des impulsions tant que le doigt est posé :
  // on considère l'appui maintenu pendant 80 ms après la dernière.
  if (millis() - lastTouchMs < 80) {
    x = lastX;
    y = lastY;
    return true;
  }
  return false;
}

bool boardTouchActivity() {
  bool a = touchActivity || touchIrq;
  touchActivity = false;
  return a;
}

bool boardPowerKeyPressed() {
  if (!pmuOk) return false;
  pmu.getIrqStatus();
  bool pressed = pmu.isPekeyShortPressIrq();
  pmu.clearIrqStatus();
  return pressed;
}

bool boardMotionDetected() {
  if (!imuOk || !imu.getDataReady()) return false;
  static float px = 0, py = 0, pz = 0;
  static bool first = true;
  float x, y, z;
  if (!imu.getAccelerometer(x, y, z)) return false;
  float d = fabsf(x - px) + fabsf(y - py) + fabsf(z - pz);
  px = x; py = y; pz = z;
  if (first) { first = false; return false; }
  return d > 0.35f;  // en g, somme des 3 axes
}

BatteryInfo boardBattery() {
  BatteryInfo b{false, false, false, -1, 0};
  if (!pmuOk) return b;
  b.present = pmu.isBatteryConnect();
  b.usb = pmu.isVbusIn();
  b.charging = pmu.isCharging();
  if (b.present) {
    b.percent = pmu.getBatteryPercent();
    b.mv = pmu.getBattVoltage();
  }
  return b;
}
