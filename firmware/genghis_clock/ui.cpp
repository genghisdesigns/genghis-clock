#include "ui.h"
#include "config.h"
#include "board.h"
#include "net.h"
#include "settings.h"
#include <lvgl.h>
#include <time.h>

#define W 466
#define H 466
#define C_ACCENT lv_color_hex(0xF5A623)
#define C_DIM    lv_color_hex(0x8E8E93)
#define C_RING   lv_color_hex(0x1C1C1E)

static lv_disp_draw_buf_t s_drawBuf;
static lv_disp_drv_t s_dispDrv;
static lv_indev_drv_t s_indevDrv;

static lv_obj_t *scrClock, *scrInfo, *scrProg;
static lv_obj_t *arcSec, *cont, *lblTime, *lblDate, *lblWx, *lblWxSub, *lblHome, *lblStatus;
static lv_obj_t *lblInfo, *lblTzBtn;
static lv_obj_t *arcProg, *lblProgPct, *lblProgMsg;

static bool s_sleeping = false;
static uint32_t s_lastActivity = 0;
static uint32_t s_ignoreTouchUntil = 0;
static uint8_t s_currentBrightness = 0;

static const char *JOURS[] = {"dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi"};

// --------------------------------------------------------------------------
//  Pilotes LVGL
// --------------------------------------------------------------------------
static void flushCb(lv_disp_drv_t *disp, const lv_area_t *a, lv_color_t *px) {
  uint32_t w = a->x2 - a->x1 + 1;
  uint32_t h = a->y2 - a->y1 + 1;
#if (LV_COLOR_16_SWAP != 0)
  gfx->draw16bitBeRGBBitmap(a->x1, a->y1, (uint16_t *)&px->full, w, h);
#else
  gfx->draw16bitRGBBitmap(a->x1, a->y1, (uint16_t *)&px->full, w, h);
#endif
  lv_disp_flush_ready(disp);
}

// Le CO5300 exige des zones alignées sur 2 pixels.
static void rounderCb(lv_disp_drv_t *, lv_area_t *a) {
  if (a->x1 % 2) a->x1--;
  if (a->y1 % 2) a->y1--;
  if (a->x2 % 2 == 0) a->x2++;
  if (a->y2 % 2 == 0) a->y2++;
}

static void touchCb(lv_indev_drv_t *, lv_indev_data_t *d) {
  int16_t x, y;
  bool pressed = boardTouchRead(x, y);
  if (pressed && s_sleeping) {
    uiWake();
    s_ignoreTouchUntil = millis() + 600;  // ce toucher sert seulement à réveiller
  }
  if (pressed && millis() > s_ignoreTouchUntil) {
    d->state = LV_INDEV_STATE_PR;
    d->point.x = x;
    d->point.y = y;
    s_lastActivity = millis();
  } else {
    d->state = LV_INDEV_STATE_REL;
  }
}

// --------------------------------------------------------------------------
//  Luminosité / veille
// --------------------------------------------------------------------------
static uint8_t targetBrightness() {
  time_t now = time(nullptr);
  struct tm lt;
  localtime_r(&now, &lt);
  uint8_t b = g_settings.brightness;
  bool night = lt.tm_year > 120 && (lt.tm_hour >= 22 || lt.tm_hour < 7);
  if (night) b = max<uint8_t>(10, b / 3);
  return b;
}

static void applyBrightness() {
  uint8_t b = s_sleeping ? 0 : targetBrightness();
  if (b != s_currentBrightness) {
    boardSetBrightness(b);
    s_currentBrightness = b;
  }
}

void uiWake() {
  s_lastActivity = millis();
  if (s_sleeping) {
    s_sleeping = false;
    applyBrightness();
  }
}

static void goSleep() {
  s_sleeping = true;
  lv_scr_load(scrClock);
  applyBrightness();
}

// --------------------------------------------------------------------------
//  Construction des écrans
// --------------------------------------------------------------------------
static lv_obj_t *mkLabel(lv_obj_t *parent, const lv_font_t *font, lv_color_t col, int y) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, col, 0);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(l, "");
  lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
  return l;
}

static lv_obj_t *mkScreen() {
  lv_obj_t *s = lv_obj_create(nullptr);
  lv_obj_set_style_bg_color(s, lv_color_black(), 0);
  lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
  return s;
}

static lv_obj_t *mkButton(lv_obj_t *parent, const char *txt, int y, lv_event_cb_t cb, lv_event_code_t code,
                          lv_obj_t **labelOut = nullptr) {
  lv_obj_t *b = lv_btn_create(parent);
  lv_obj_set_size(b, 280, 52);
  lv_obj_align(b, LV_ALIGN_CENTER, 0, y);
  lv_obj_set_style_bg_color(b, lv_color_hex(0x2C2C2E), 0);
  lv_obj_set_style_radius(b, 26, 0);
  lv_obj_add_event_cb(b, cb, code, nullptr);
  lv_obj_t *l = lv_label_create(b);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
  lv_label_set_text(l, txt);
  lv_obj_center(l);
  if (labelOut) *labelOut = l;
  return b;
}

static void refreshInfo();
static void refreshClock(bool force);

static void onClockTap(lv_event_t *) {
  refreshInfo();
  lv_scr_load(scrInfo);
}
static void onInfoBgTap(lv_event_t *e) {
  if (lv_event_get_target(e) == scrInfo) {
    lv_scr_load(scrClock);
    refreshClock(true);
  }
}
static void onTzBtn(lv_event_t *) {
  settingsNextTzPreset();
  refreshInfo();
  refreshClock(true);
}
static void onUpdBtn(lv_event_t *) { netRequestPull(); }
static void onWifiBtn(lv_event_t *) {
  netStartPortal();
  refreshInfo();
}
static void onProgTap(lv_event_t *) {
  lv_scr_load(scrClock);
  refreshClock(true);
}

static void buildClock() {
  scrClock = mkScreen();
  lv_obj_add_event_cb(scrClock, onClockTap, LV_EVENT_CLICKED, nullptr);

  arcSec = lv_arc_create(scrClock);
  lv_obj_set_size(arcSec, W - 14, H - 14);
  lv_obj_center(arcSec);
  lv_arc_set_rotation(arcSec, 270);
  lv_arc_set_bg_angles(arcSec, 0, 360);
  lv_arc_set_range(arcSec, 0, 60);
  lv_arc_set_value(arcSec, 0);
  lv_obj_remove_style(arcSec, nullptr, LV_PART_KNOB);
  lv_obj_clear_flag(arcSec, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_width(arcSec, 5, LV_PART_MAIN);
  lv_obj_set_style_arc_color(arcSec, C_RING, LV_PART_MAIN);
  lv_obj_set_style_arc_width(arcSec, 5, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(arcSec, C_ACCENT, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(arcSec, false, LV_PART_INDICATOR);

  // Conteneur décalé de quelques pixels chaque minute (anti-marquage AMOLED)
  cont = lv_obj_create(scrClock);
  lv_obj_set_size(cont, W, H);
  lv_obj_set_style_bg_opa(cont, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(cont, 0, 0);
  lv_obj_set_style_pad_all(cont, 0, 0);
  lv_obj_clear_flag(cont, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);

  lblWx = mkLabel(cont, &lv_font_montserrat_28, lv_color_white(), -128);
  lblWxSub = mkLabel(cont, &lv_font_montserrat_20, C_DIM, -94);
  lblTime = mkLabel(cont, &lv_font_montserrat_48, lv_color_white(), -6);
  lv_obj_set_style_transform_zoom(lblTime, 540, 0);  // ~2,1x : la plus grande police intégrée fait 48 px
  lblDate = mkLabel(cont, &lv_font_montserrat_28, C_ACCENT, 78);
  lblHome = mkLabel(cont, &lv_font_montserrat_20, C_DIM, 118);
  lblStatus = mkLabel(cont, &lv_font_montserrat_20, C_DIM, 162);
}

static void buildInfo() {
  scrInfo = mkScreen();
  lv_obj_add_event_cb(scrInfo, onInfoBgTap, LV_EVENT_CLICKED, nullptr);
  lv_obj_t *t = mkLabel(scrInfo, &lv_font_montserrat_24, C_ACCENT, -175);
  lv_label_set_text(t, "Genghis Clock");
  lblInfo = mkLabel(scrInfo, &lv_font_montserrat_18, lv_color_white(), -80);
  lv_label_set_long_mode(lblInfo, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(lblInfo, 330);
  mkButton(scrInfo, "", 30, onTzBtn, LV_EVENT_CLICKED, &lblTzBtn);
  mkButton(scrInfo, LV_SYMBOL_DOWNLOAD " Mettre a jour", 92, onUpdBtn, LV_EVENT_LONG_PRESSED);
  mkButton(scrInfo, LV_SYMBOL_WIFI " Changer Wi-Fi", 154, onWifiBtn, LV_EVENT_LONG_PRESSED);
  lv_obj_t *hint = mkLabel(scrInfo, &lv_font_montserrat_14, C_DIM, 200);
  lv_label_set_text(hint, "appui long sur les 2 derniers boutons");
}

static void buildProgress() {
  scrProg = mkScreen();
  lv_obj_add_event_cb(scrProg, onProgTap, LV_EVENT_CLICKED, nullptr);
  arcProg = lv_arc_create(scrProg);
  lv_obj_set_size(arcProg, 380, 380);
  lv_obj_center(arcProg);
  lv_arc_set_rotation(arcProg, 270);
  lv_arc_set_bg_angles(arcProg, 0, 360);
  lv_arc_set_range(arcProg, 0, 100);
  lv_obj_remove_style(arcProg, nullptr, LV_PART_KNOB);
  lv_obj_clear_flag(arcProg, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_color(arcProg, C_RING, LV_PART_MAIN);
  lv_obj_set_style_arc_color(arcProg, C_ACCENT, LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(arcProg, 14, LV_PART_MAIN);
  lv_obj_set_style_arc_width(arcProg, 14, LV_PART_INDICATOR);
  lblProgPct = mkLabel(scrProg, &lv_font_montserrat_48, lv_color_white(), -10);
  lblProgMsg = mkLabel(scrProg, &lv_font_montserrat_20, C_DIM, 50);
  lv_label_set_long_mode(lblProgMsg, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(lblProgMsg, 300);
}

// --------------------------------------------------------------------------
//  Rafraîchissement
// --------------------------------------------------------------------------
static const char *batterySymbol(int pct) {
  if (pct >= 85) return LV_SYMBOL_BATTERY_FULL;
  if (pct >= 60) return LV_SYMBOL_BATTERY_3;
  if (pct >= 35) return LV_SYMBOL_BATTERY_2;
  if (pct >= 12) return LV_SYMBOL_BATTERY_1;
  return LV_SYMBOL_BATTERY_EMPTY;
}

static void setTimeText(const char *txt) {
  if (strcmp(lv_label_get_text(lblTime), txt) == 0) return;
  lv_label_set_text(lblTime, txt);
  lv_obj_update_layout(lblTime);
  // pivot au centre pour que le zoom reste centré
  lv_obj_set_style_transform_pivot_x(lblTime, lv_obj_get_width(lblTime) / 2, 0);
  lv_obj_set_style_transform_pivot_y(lblTime, lv_obj_get_height(lblTime) / 2, 0);
}

static void refreshClock(bool force) {
  static time_t lastSec = 0;
  static int lastMin = -1;
  time_t now = time(nullptr);
  if (!force && now == lastSec) return;
  lastSec = now;

  struct tm lt;
  localtime_r(&now, &lt);
  bool synced = lt.tm_year > 120;  // > 2020

  lv_arc_set_value(arcSec, synced ? lt.tm_sec : 0);
  if (!force && lt.tm_min == lastMin && lt.tm_sec % 10 != 0) return;  // le reste : 1x / 10 s
  lastMin = lt.tm_min;

  char buf[64];
  if (synced) {
    snprintf(buf, sizeof(buf), "%02d:%02d", lt.tm_hour, lt.tm_min);
    setTimeText(buf);
    snprintf(buf, sizeof(buf), "%s %d.%d", JOURS[lt.tm_wday], lt.tm_mday, lt.tm_mon + 1);
    lv_label_set_text(lblDate, buf);
  } else {
    setTimeText("--:--");
    lv_label_set_text(lblDate, "synchro de l'heure...");
  }

  // Heure "maison" si on est ailleurs
  if (synced && g_settings.tz != HOME_TZ) {
    setenv("TZ", HOME_TZ, 1);
    tzset();
    struct tm ht;
    localtime_r(&now, &ht);
    settingsApplyTz();
    snprintf(buf, sizeof(buf), "%s  %02d:%02d   |   %s", HOME_TZ_NAME, ht.tm_hour, ht.tm_min,
             g_settings.tzName.c_str());
    lv_label_set_text(lblHome, buf);
  } else {
    lv_label_set_text(lblHome, g_settings.tzName.c_str());
  }

  Weather w = netWeather();
  if (w.valid) {
    snprintf(buf, sizeof(buf), "%.0f\xC2\xB0  %s", w.temp, weatherLabel(w.code));
    lv_label_set_text(lblWx, buf);
    snprintf(buf, sizeof(buf), "%s  " LV_SYMBOL_DOWN "%.0f\xC2\xB0 " LV_SYMBOL_UP "%.0f\xC2\xB0",
             g_settings.city.c_str(), w.tmin, w.tmax);
    lv_label_set_text(lblWxSub, buf);
  } else {
    lv_label_set_text(lblWx, "");
    lv_label_set_text(lblWxSub, g_settings.city.c_str());
  }

  String st;
  BatteryInfo b = boardBattery();
  if (b.present && b.percent >= 0) {
    st += batterySymbol(b.percent);
    st += " " + String(b.percent) + "%";
    if (b.charging) st += " " LV_SYMBOL_CHARGE;
  } else if (b.usb) {
    st += LV_SYMBOL_USB;
  }
  st += "    ";
  switch (netState()) {
    case NetState::Online: st += LV_SYMBOL_WIFI; break;
    case NetState::Portal: st += "Wi-Fi: " PORTAL_AP_NAME; break;
    default: st += LV_SYMBOL_WIFI " ..."; break;
  }
  lv_label_set_text(lblStatus, st.c_str());

  // Anti-marquage : petit décalage différent chaque minute
  static const int8_t SHIFT[][2] = {{0, 0}, {3, 2}, {-3, 3}, {2, -3}, {-2, -2}, {3, -1}};
  const int8_t *s = SHIFT[lt.tm_min % 6];
  lv_obj_set_pos(cont, s[0], s[1]);
}

static void refreshInfo() {
  String t;
  BatteryInfo b = boardBattery();
  switch (netState()) {
    case NetState::Online:
      t += "http://" DEVICE_NAME ".local\n" + netIp() + "\nWi-Fi : " + netSsid() + "\n";
      break;
    case NetState::Portal:
      t += "Connecte-toi au Wi-Fi\n" PORTAL_AP_NAME "\npuis ouvre 192.168.4.1\n";
      break;
    default:
      t += "Connexion Wi-Fi...\n";
  }
  if (b.present) {
    t += "Batterie " + String(b.percent) + "%  " + String(b.mv / 1000.0f, 2) + " V";
    if (b.charging) t += " (charge)";
    t += "\n";
  }
  t += "Version " FW_VERSION;
  lv_label_set_text(lblInfo, t.c_str());
  String tz = String(LV_SYMBOL_REFRESH " Fuseau : ") + g_settings.tzName;
  lv_label_set_text(lblTzBtn, tz.c_str());
}

// --------------------------------------------------------------------------
//  API
// --------------------------------------------------------------------------
void uiBegin() {
  lv_init();
  const size_t lines = H / 10;
  size_t bytes = W * lines * sizeof(lv_color_t);
  lv_color_t *b1 = (lv_color_t *)heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  lv_color_t *b2 = (lv_color_t *)heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  lv_disp_draw_buf_init(&s_drawBuf, b1, b2, W * lines);

  lv_disp_drv_init(&s_dispDrv);
  s_dispDrv.hor_res = W;
  s_dispDrv.ver_res = H;
  s_dispDrv.flush_cb = flushCb;
  s_dispDrv.rounder_cb = rounderCb;
  s_dispDrv.draw_buf = &s_drawBuf;
  lv_disp_drv_register(&s_dispDrv);

  lv_indev_drv_init(&s_indevDrv);
  s_indevDrv.type = LV_INDEV_TYPE_POINTER;
  s_indevDrv.read_cb = touchCb;
  lv_indev_drv_register(&s_indevDrv);

  buildClock();
  buildInfo();
  buildProgress();
  lv_scr_load(scrClock);
  refreshClock(true);
  s_lastActivity = millis();
  applyBrightness();
}

void uiShowProgress(int percent, const char *msg) {
  if (s_sleeping) uiWake();
  if (lv_scr_act() != scrProg) lv_scr_load(scrProg);
  if (percent >= 0) {
    lv_arc_set_value(arcProg, percent);
    lv_label_set_text_fmt(lblProgPct, "%d%%", percent);
    lv_obj_set_style_arc_color(arcProg, C_ACCENT, LV_PART_INDICATOR);
  } else if (percent == -1) {
    lv_label_set_text(lblProgPct, "Echec");
    lv_obj_set_style_arc_color(arcProg, lv_color_hex(0xFF453A), LV_PART_INDICATOR);
  } else {
    lv_label_set_text(lblProgPct, LV_SYMBOL_DOWNLOAD);
  }
  lv_label_set_text(lblProgMsg, msg ? msg : "");
  if (percent == -1) {
    char m[160];
    snprintf(m, sizeof(m), "%s\n\ntoucher pour revenir", msg ? msg : "");
    lv_label_set_text(lblProgMsg, m);
  }
  lv_refr_now(nullptr);  // on est dans une opération bloquante : dessiner tout de suite
}

void uiLoop() {
  // Réveil : bouton PWR, mouvement, toucher
  static uint32_t lastPoll = 0;
  if (millis() - lastPoll > 250) {
    lastPoll = millis();
    if (boardPowerKeyPressed()) {
      if (s_sleeping) uiWake();
      else goSleep();
    }
    if (boardMotionDetected() && s_sleeping) uiWake();
    if (boardTouchActivity()) uiWake();

    BatteryInfo b = boardBattery();
    bool onBattery = b.present && !b.usb;
    if (!s_sleeping && onBattery && g_settings.sleepS > 0 &&
        millis() - s_lastActivity > (uint32_t)g_settings.sleepS * 1000UL) {
      goSleep();
    }
    if (!onBattery) s_lastActivity = millis();  // sur USB : toujours allumé
    applyBrightness();
  }

  if (!s_sleeping) {
    lv_obj_t *act = lv_scr_act();
    if (act == scrClock) refreshClock(false);
    static uint32_t lastInfo = 0;
    if (act == scrInfo && millis() - lastInfo > 1000) {
      lastInfo = millis();
      refreshInfo();
    }
  }
  lv_timer_handler();
}
