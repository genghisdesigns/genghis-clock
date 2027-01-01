#include "ui.h"
#include "config.h"
#include "board.h"
#include "net.h"
#include "settings.h"
#include "ha.h"
#include <lvgl.h>
#include <time.h>

LV_FONT_DECLARE(font_time_120);  // chiffres 0-9, ":" et "-" en Montserrat Medium 120 px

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
static lv_obj_t *scrHome, *lblHomeTitle, *lblHomeTop, *lblHomePr, *lblHomeMsg, *pcRow;
static lv_obj_t *scrShop, *lblShopTitle, *lblShopMsg;
static lv_obj_t *scrTasks, *lblTasksTitle, *lblTasksMore, *lblTasksMsg;

struct PrinterCard {
  lv_obj_t *card, *name, *state, *stats, *pwr;
};
static PrinterCard pcards[2];
static uint32_t s_shopFlashUntil = 0;

struct TaskRow {
  lv_obj_t *btn, *dot, *label;
  char uid[40];
  uint32_t doneAt;  // coché localement, en attente de confirmation HA
};
#define TASK_ROWS 6
static TaskRow trows[TASK_ROWS];

struct ClimRow {
  lv_obj_t *row, *name, *cur, *set, *pwr;
  float pendingSet;
  uint8_t pendingState;  // 0 rien, 1 à envoyer, 2 envoyé
  uint32_t lastPress;
};
static ClimRow rows[HA_MAX_CLIMATE];
static uint32_t s_homeFlashUntil = 0;
static uint32_t s_infoHoldUntil = 0;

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
// Mot de passe oublié : appui long sur le titre "Genghis Clock" de l'écran d'infos.
// Il faut avoir la montre en main, c'est la preuve d'accès.
static void onResetPassword(lv_event_t *) {
  g_settings.password = GENGHIS_PASSWORD;
  settingsSave();
  lv_label_set_text(lblInfo, "Mot de passe remis a\n" GENGHIS_PASSWORD "\n(utilisateur admin)");
  s_infoHoldUntil = millis() + 6000;
}

static void onProgTap(lv_event_t *) {
  lv_scr_load(scrClock);
  refreshClock(true);
}

// --------------------------------------------------------------------------
//  Balayage gauche/droite entre l'horloge et l'écran Maison
// --------------------------------------------------------------------------
// Ordre des écrans : Horloge <-> Maison <-> Atelier <-> Tâches
static void onGesture(lv_event_t *e) {
  lv_obj_t *order[] = {scrClock, scrHome, scrShop, scrTasks};
  const int n = sizeof(order) / sizeof(order[0]);
  lv_obj_t *scr = lv_event_get_current_target(e);
  lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_get_act());
  int i = 0;
  while (i < n && order[i] != scr) i++;
  if (i == n) return;
  if (dir == LV_DIR_LEFT && i + 1 < n) {
    lv_scr_load_anim(order[i + 1], LV_SCR_LOAD_ANIM_MOVE_LEFT, 200, 0, false);
  } else if (dir == LV_DIR_RIGHT && i > 0) {
    lv_scr_load_anim(order[i - 1], LV_SCR_LOAD_ANIM_MOVE_RIGHT, 200, 0, false);
    if (i - 1 == 0) refreshClock(true);
  } else {
    return;
  }
  lv_indev_wait_release(lv_indev_get_act());  // pas de "clic" à la fin du balayage
}

// Toucher le fond d'un écran secondaire ramène à l'horloge
static void onBgTapToClock(lv_event_t *e) {
  if (lv_event_get_target(e) == lv_event_get_current_target(e)) {
    lv_scr_load(scrClock);
    refreshClock(true);
  }
}

// --------------------------------------------------------------------------
//  Écran Maison (Home Assistant)
// --------------------------------------------------------------------------
static void homeFlash(const char *msg) {
  lv_label_set_text(lblHomeTitle, msg);
  s_homeFlashUntil = millis() + 2000;
}

static void onStep(lv_event_t *e) {
  int code = (int)(intptr_t)lv_event_get_user_data(e);
  int i = code & 0x0F;
  int dir = (code & 0x10) ? 1 : -1;
  HaData d = haData();
  if (!d.valid || i >= d.nClimate) return;
  ClimRow &r = rows[i];
  float base = r.pendingState ? r.pendingSet : d.cl[i].set;
  float v = base + dir * d.cl[i].step;
  if (v < 7) v = 7;
  if (v > 32) v = 32;
  r.pendingSet = v;
  r.pendingState = 1;
  r.lastPress = millis();
  lv_label_set_text_fmt(r.set, "%.1f", v);
}

static void onClimPower(lv_event_t *e) {
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  HaData d = haData();
  if (!d.valid || i >= d.nClimate) return;
  bool isOff = strcmp(d.cl[i].state, "off") == 0;
  haCall("climate", isOff ? "turn_on" : "turn_off", String("{\"entity_id\":\"") + d.cl[i].id + "\"}");
  lv_obj_set_style_bg_color(rows[i].pwr, lv_color_hex(0x48484A), 0);
  homeFlash(isOff ? "Allumage..." : "Arret...");
}

static void onPcOn(lv_event_t *) {
  haCall("switch", "turn_on", "{\"entity_id\":\"switch.pc_bureau\"}");
  homeFlash("PC : allumage...");
}
static void onPcSleep(lv_event_t *) {
  haCall("script", "turn_on", "{\"entity_id\":\"script.pc_veille\"}");
  homeFlash("PC : mise en veille...");
}
static void onHomeBgTap(lv_event_t *e) {
  if (lv_event_get_target(e) == scrHome) {
    lv_scr_load(scrClock);
    refreshClock(true);
  }
}

static lv_obj_t *smallBtn(lv_obj_t *parent, const char *txt, int x, int w, lv_event_cb_t cb, void *ud,
                          lv_event_code_t code = LV_EVENT_CLICKED) {
  lv_obj_t *b = lv_btn_create(parent);
  lv_obj_set_size(b, w, 40);
  lv_obj_align(b, LV_ALIGN_LEFT_MID, x, 0);
  lv_obj_set_style_bg_color(b, lv_color_hex(0x2C2C2E), 0);
  lv_obj_set_style_radius(b, 20, 0);
  lv_obj_set_style_pad_all(b, 0, 0);
  lv_obj_set_ext_click_area(b, 4);
  lv_obj_add_event_cb(b, cb, code, ud);
  lv_obj_t *l = lv_label_create(b);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
  lv_label_set_text(l, txt);
  lv_obj_center(l);
  return b;
}

static void buildHome() {
  scrHome = mkScreen();
  lv_obj_add_event_cb(scrHome, onGesture, LV_EVENT_GESTURE, nullptr);
  lv_obj_add_event_cb(scrHome, onHomeBgTap, LV_EVENT_CLICKED, nullptr);

  lblHomeTitle = mkLabel(scrHome, &lv_font_montserrat_24, C_ACCENT, -182);
  lv_label_set_text(lblHomeTitle, LV_SYMBOL_HOME " Maison");
  lblHomeTop = mkLabel(scrHome, &lv_font_montserrat_20, lv_color_white(), -146);

  for (int i = 0; i < HA_MAX_CLIMATE; i++) {
    ClimRow &r = rows[i];
    r.row = lv_obj_create(scrHome);
    lv_obj_set_size(r.row, 362, 46);
    lv_obj_align(r.row, LV_ALIGN_CENTER, 0, -96 + i * 54);
    lv_obj_set_style_bg_opa(r.row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(r.row, 0, 0);
    lv_obj_set_style_pad_all(r.row, 0, 0);
    lv_obj_clear_flag(r.row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(r.row, LV_OBJ_FLAG_CLICKABLE);

    r.name = lv_label_create(r.row);
    lv_obj_set_style_text_font(r.name, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(r.name, lv_color_white(), 0);
    lv_label_set_long_mode(r.name, LV_LABEL_LONG_DOT);
    lv_obj_set_width(r.name, 92);
    lv_obj_align(r.name, LV_ALIGN_LEFT_MID, 2, -9);

    r.cur = lv_label_create(r.row);
    lv_obj_set_style_text_font(r.cur, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(r.cur, C_DIM, 0);
    lv_obj_align(r.cur, LV_ALIGN_LEFT_MID, 2, 12);

    smallBtn(r.row, LV_SYMBOL_MINUS, 100, 44, onStep, (void *)(intptr_t)(i));
    r.set = lv_label_create(r.row);
    lv_obj_set_style_text_font(r.set, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(r.set, lv_color_white(), 0);
    lv_obj_set_width(r.set, 62);
    lv_obj_set_style_text_align(r.set, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(r.set, LV_ALIGN_LEFT_MID, 146, 0);
    smallBtn(r.row, LV_SYMBOL_PLUS, 210, 44, onStep, (void *)(intptr_t)(i | 0x10));
    r.pwr = smallBtn(r.row, LV_SYMBOL_POWER, 268, 90, onClimPower, (void *)(intptr_t)i);
  }

  pcRow = lv_obj_create(scrHome);
  lv_obj_set_size(pcRow, 300, 46);
  lv_obj_align(pcRow, LV_ALIGN_CENTER, 0, 128);
  lv_obj_set_style_bg_opa(pcRow, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(pcRow, 0, 0);
  lv_obj_set_style_pad_all(pcRow, 0, 0);
  lv_obj_clear_flag(pcRow, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(pcRow, LV_OBJ_FLAG_CLICKABLE);
  smallBtn(pcRow, LV_SYMBOL_POWER " PC", 0, 144, onPcOn, nullptr, LV_EVENT_LONG_PRESSED);
  smallBtn(pcRow, "Veille PC", 156, 144, onPcSleep, nullptr, LV_EVENT_LONG_PRESSED);

  lblHomePr = mkLabel(scrHome, &lv_font_montserrat_16, C_DIM, 172);
  lblHomeMsg = mkLabel(scrHome, &lv_font_montserrat_20, C_DIM, 0);
  lv_label_set_long_mode(lblHomeMsg, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(lblHomeMsg, 320);
  lv_obj_t *hint = mkLabel(scrHome, &lv_font_montserrat_14, C_DIM, 202);
  lv_label_set_text(hint, "PC : appui long");
}

static void refreshHome() {
  HaData d = haData();
  bool ok = haConfigured() && d.valid;
  for (int i = 0; i < HA_MAX_CLIMATE; i++) {
    if (ok && i < d.nClimate) lv_obj_clear_flag(rows[i].row, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(rows[i].row, LV_OBJ_FLAG_HIDDEN);
  }
  if (ok) {
    lv_obj_clear_flag(pcRow, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(lblHomeMsg, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(pcRow, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(lblHomeMsg, LV_OBJ_FLAG_HIDDEN);
    if (!haConfigured())
      lv_label_set_text(lblHomeMsg, "Home Assistant non configure.\nRenseigne l'URL et le jeton sur la page web de la montre.");
    else
      lv_label_set_text_fmt(lblHomeMsg, "Home Assistant :\n%s", haStatus());
    lv_label_set_text(lblHomeTop, "");
    lv_label_set_text(lblHomePr, "");
    return;
  }

  if (millis() > s_homeFlashUntil) {
    bool old = millis() - d.fetchedMs > 30000;
    lv_label_set_text(lblHomeTitle, old ? LV_SYMBOL_HOME " Maison (ancien)" : LV_SYMBOL_HOME " Maison");
  }
  char buf[96];
  snprintf(buf, sizeof(buf), "RDC %.1f\xC2\xB0   Ext %.0f\xC2\xB0   %s", d.rdc, d.ext,
           d.boiler ? LV_SYMBOL_CHARGE " chaudiere" : "chaudiere off");
  lv_label_set_text(lblHomeTop, buf);
  lv_obj_set_style_text_color(lblHomeTop, d.boiler ? C_ACCENT : lv_color_white(), 0);

  for (int i = 0; i < d.nClimate; i++) {
    ClimRow &r = rows[i];
    const HaClimate &c = d.cl[i];
    lv_label_set_text(r.name, c.name);
    lv_label_set_text_fmt(r.cur, "%.1f\xC2\xB0 %s", c.cur, c.state);
    // consigne en attente : on l'envoie 1,2 s après le dernier appui
    if (r.pendingState == 1 && millis() - r.lastPress > 1200) {
      char body[120];
      snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"temperature\":%.1f}", c.id, r.pendingSet);
      haCall("climate", "set_temperature", String(body));
      r.pendingState = 2;
      r.lastPress = millis();
    }
    if (r.pendingState == 2 && (fabsf(c.set - r.pendingSet) < 0.05f || millis() - r.lastPress > 15000)) {
      r.pendingState = 0;
    }
    float shown = r.pendingState ? r.pendingSet : c.set;
    lv_label_set_text_fmt(r.set, "%.1f", shown);
    lv_obj_set_style_text_color(r.set, r.pendingState ? C_ACCENT : lv_color_white(), 0);
    bool on = strcmp(c.state, "off") != 0;
    lv_obj_set_style_bg_color(r.pwr, on ? C_ACCENT : lv_color_hex(0x2C2C2E), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(r.pwr, 0), on ? lv_color_black() : lv_color_white(), 0);
  }
  snprintf(buf, sizeof(buf), "Ender %s   Neptune %s", d.pr[0].printing ? "imprime" : "libre",
           d.pr[1].printing ? "imprime" : "libre");
  lv_label_set_text(lblHomePr, buf);
}

// --------------------------------------------------------------------------
//  Écran Atelier (imprimantes 3D)
// --------------------------------------------------------------------------
static void onPrinterPower(lv_event_t *e) {
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  HaData d = haData();
  if (!d.valid) return;
  static const char *SW[] = {"switch.ender3v3ke", "switch.neptune4max"};
  if (d.pr[i].powered && d.pr[i].printing) {
    // jamais couper le courant pendant une impression
    lv_label_set_text(lblShopTitle, "Impression en cours !");
    s_shopFlashUntil = millis() + 2500;
    return;
  }
  String body = String("{\"entity_id\":\"") + SW[i] + "\"}";
  haCall("switch", d.pr[i].powered ? "turn_off" : "turn_on", body);
  lv_label_set_text(lblShopTitle, d.pr[i].powered ? "Extinction..." : "Allumage...");
  s_shopFlashUntil = millis() + 2000;
}

static void buildShop() {
  scrShop = mkScreen();
  lv_obj_add_event_cb(scrShop, onGesture, LV_EVENT_GESTURE, nullptr);
  lv_obj_add_event_cb(scrShop, onBgTapToClock, LV_EVENT_CLICKED, nullptr);
  lblShopTitle = mkLabel(scrShop, &lv_font_montserrat_24, C_ACCENT, -175);
  lv_label_set_text(lblShopTitle, "Atelier 3D");

  for (int i = 0; i < 2; i++) {
    PrinterCard &c = pcards[i];
    c.card = lv_obj_create(scrShop);
    lv_obj_set_size(c.card, 370, 118);
    lv_obj_align(c.card, LV_ALIGN_CENTER, 0, -72 + i * 132);
    lv_obj_set_style_bg_color(c.card, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_border_width(c.card, 0, 0);
    lv_obj_set_style_radius(c.card, 22, 0);
    lv_obj_set_style_pad_all(c.card, 0, 0);
    lv_obj_clear_flag(c.card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(c.card, LV_OBJ_FLAG_CLICKABLE);

    c.name = lv_label_create(c.card);
    lv_obj_set_style_text_font(c.name, &lv_font_montserrat_24, 0);
    lv_obj_align(c.name, LV_ALIGN_TOP_LEFT, 18, 10);
    c.state = lv_label_create(c.card);
    lv_obj_set_style_text_font(c.state, &lv_font_montserrat_20, 0);
    lv_obj_align(c.state, LV_ALIGN_TOP_LEFT, 18, 44);
    c.stats = lv_label_create(c.card);
    lv_obj_set_style_text_font(c.stats, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(c.stats, C_DIM, 0);
    lv_obj_align(c.stats, LV_ALIGN_TOP_LEFT, 18, 76);

    c.pwr = lv_btn_create(c.card);
    lv_obj_set_size(c.pwr, 78, 78);
    lv_obj_align(c.pwr, LV_ALIGN_RIGHT_MID, -14, 0);
    lv_obj_set_style_radius(c.pwr, 39, 0);
    lv_obj_add_event_cb(c.pwr, onPrinterPower, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
    lv_obj_t *l = lv_label_create(c.pwr);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_28, 0);
    lv_label_set_text(l, LV_SYMBOL_POWER);
    lv_obj_center(l);
  }
  lblShopMsg = mkLabel(scrShop, &lv_font_montserrat_20, C_DIM, 0);
  lv_label_set_long_mode(lblShopMsg, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(lblShopMsg, 320);
  lv_obj_t *hint = mkLabel(scrShop, &lv_font_montserrat_14, C_DIM, 190);
  lv_label_set_text(hint, "prise : appui long");
}

static void refreshShop() {
  HaData d = haData();
  bool ok = haConfigured() && d.valid;
  for (int i = 0; i < 2; i++) {
    if (ok) lv_obj_clear_flag(pcards[i].card, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(pcards[i].card, LV_OBJ_FLAG_HIDDEN);
  }
  if (!ok) {
    lv_obj_clear_flag(lblShopMsg, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text_fmt(lblShopMsg, "Home Assistant :\n%s", haConfigured() ? haStatus() : "non configure");
    return;
  }
  lv_obj_add_flag(lblShopMsg, LV_OBJ_FLAG_HIDDEN);
  if (millis() > s_shopFlashUntil) lv_label_set_text(lblShopTitle, "Atelier 3D");
  for (int i = 0; i < 2; i++) {
    const HaPrinter &p = d.pr[i];
    PrinterCard &c = pcards[i];
    lv_label_set_text(c.name, p.name);
    lv_obj_set_style_text_color(c.name, p.printing ? C_ACCENT : lv_color_white(), 0);
    lv_label_set_text(c.state, p.state);
    lv_obj_set_style_text_color(c.state, p.printing ? C_ACCENT : lv_color_white(), 0);
    lv_label_set_text_fmt(c.stats, "%.0f W   auj. %.1f h   7j %.0f%%", p.watts, p.todayH, p.util7);
    lv_obj_set_style_bg_color(c.pwr, p.powered ? C_ACCENT : lv_color_hex(0x2C2C2E), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(c.pwr, 0), p.powered ? lv_color_black() : lv_color_white(), 0);
  }
}

// --------------------------------------------------------------------------
//  Écran Tâches (liste HA todo.taches)
// --------------------------------------------------------------------------
static void onTaskDone(lv_event_t *e) {
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  TaskRow &r = trows[i];
  if (!r.uid[0] || r.doneAt) return;
  haCompleteTask(r.uid);
  r.doneAt = millis();
  lv_obj_set_style_text_color(r.label, C_DIM, 0);
  lv_obj_set_style_text_decor(r.label, LV_TEXT_DECOR_STRIKETHROUGH, 0);
  lv_obj_set_style_bg_color(r.dot, C_ACCENT, 0);
}

static void buildTasks() {
  scrTasks = mkScreen();
  lv_obj_add_event_cb(scrTasks, onGesture, LV_EVENT_GESTURE, nullptr);
  lv_obj_add_event_cb(scrTasks, onBgTapToClock, LV_EVENT_CLICKED, nullptr);
  lblTasksTitle = mkLabel(scrTasks, &lv_font_montserrat_24, C_ACCENT, -178);
  lv_label_set_text(lblTasksTitle, LV_SYMBOL_LIST " Taches");

  for (int i = 0; i < TASK_ROWS; i++) {
    TaskRow &r = trows[i];
    r.btn = lv_obj_create(scrTasks);
    lv_obj_set_size(r.btn, 340, 46);
    lv_obj_align(r.btn, LV_ALIGN_CENTER, 0, -126 + i * 50);
    lv_obj_set_style_bg_opa(r.btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_side(r.btn, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(r.btn, lv_color_hex(0x2C2C2E), 0);
    lv_obj_set_style_border_width(r.btn, 1, 0);
    lv_obj_set_style_radius(r.btn, 0, 0);
    lv_obj_set_style_pad_all(r.btn, 0, 0);
    lv_obj_clear_flag(r.btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(r.btn, onTaskDone, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);

    r.dot = lv_obj_create(r.btn);
    lv_obj_set_size(r.dot, 24, 24);
    lv_obj_align(r.dot, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_set_style_radius(r.dot, 12, 0);
    lv_obj_set_style_bg_color(r.dot, lv_color_black(), 0);
    lv_obj_set_style_border_color(r.dot, C_ACCENT, 0);
    lv_obj_set_style_border_width(r.dot, 2, 0);
    lv_obj_clear_flag(r.dot, LV_OBJ_FLAG_CLICKABLE);

    r.label = lv_label_create(r.btn);
    lv_obj_set_style_text_font(r.label, &lv_font_montserrat_18, 0);
    lv_label_set_long_mode(r.label, LV_LABEL_LONG_DOT);
    lv_obj_set_width(r.label, 290);
    lv_obj_align(r.label, LV_ALIGN_LEFT_MID, 44, 0);
  }
  lblTasksMore = mkLabel(scrTasks, &lv_font_montserrat_16, C_DIM, 178);
  lblTasksMsg = mkLabel(scrTasks, &lv_font_montserrat_20, C_DIM, 0);
  lv_label_set_long_mode(lblTasksMsg, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(lblTasksMsg, 320);
  lv_obj_t *hint = mkLabel(scrTasks, &lv_font_montserrat_14, C_DIM, 204);
  lv_label_set_text(hint, "appui long = fait");
}

static void refreshTasks() {
  HaTasks t = haTasks();
  if (!haConfigured() || !t.valid) {
    for (int i = 0; i < TASK_ROWS; i++) lv_obj_add_flag(trows[i].btn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(lblTasksMsg, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text_fmt(lblTasksMsg, "Home Assistant :\n%s", haConfigured() ? haStatus() : "non configure");
    lv_label_set_text(lblTasksMore, "");
    return;
  }
  time_t now = time(nullptr);
  struct tm lt;
  localtime_r(&now, &lt);
  char today[12];
  strftime(today, sizeof(today), "%Y-%m-%d", &lt);

  lv_label_set_text_fmt(lblTasksTitle, LV_SYMBOL_LIST " Taches (%d)", t.total);
  if (t.n == 0) {
    for (int i = 0; i < TASK_ROWS; i++) lv_obj_add_flag(trows[i].btn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(lblTasksMsg, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(lblTasksMsg, LV_SYMBOL_OK " Rien a faire.\nAjoute des taches dans la liste \"Taches\" de Home Assistant.");
    lv_label_set_text(lblTasksMore, "");
    return;
  }
  lv_obj_add_flag(lblTasksMsg, LV_OBJ_FLAG_HIDDEN);
  for (int i = 0; i < TASK_ROWS; i++) {
    TaskRow &r = trows[i];
    if (i >= t.n) {
      lv_obj_add_flag(r.btn, LV_OBJ_FLAG_HIDDEN);
      r.uid[0] = 0;
      continue;
    }
    const HaTask &k = t.t[i];
    lv_obj_clear_flag(r.btn, LV_OBJ_FLAG_HIDDEN);
    if (strcmp(r.uid, k.uid) != 0) {  // nouvelle tâche à cette ligne : remettre à zéro l'état "coché"
      strlcpy(r.uid, k.uid, sizeof(r.uid));
      r.doneAt = 0;
    }
    if (r.doneAt && millis() - r.doneAt > 15000) r.doneAt = 0;  // HA n'a pas confirmé
    bool overdue = k.due[0] && strcmp(k.due, today) < 0;
    bool dueToday = k.due[0] && strcmp(k.due, today) == 0;
    char txt[80];
    if (overdue) snprintf(txt, sizeof(txt), "%s  (%s)", k.summary, k.due + 5);
    else if (dueToday) snprintf(txt, sizeof(txt), "%s  (auj.)", k.summary);
    else if (k.due[0]) snprintf(txt, sizeof(txt), "%s  (%s)", k.summary, k.due + 5);
    else snprintf(txt, sizeof(txt), "%s", k.summary);
    lv_label_set_text(r.label, txt);
    if (r.doneAt) continue;  // garder l'aspect "coché"
    lv_obj_set_style_text_decor(r.label, LV_TEXT_DECOR_NONE, 0);
    lv_obj_set_style_bg_color(r.dot, lv_color_black(), 0);
    lv_obj_set_style_text_color(r.label, overdue ? lv_color_hex(0xFF6B6B) : lv_color_white(), 0);
  }
  if (t.total > TASK_ROWS) lv_label_set_text_fmt(lblTasksMore, "+ %d autres", t.total - TASK_ROWS);
  else lv_label_set_text(lblTasksMore, "");
}

static void buildClock() {
  scrClock = mkScreen();
  lv_obj_add_event_cb(scrClock, onClockTap, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(scrClock, onGesture, LV_EVENT_GESTURE, nullptr);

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
  lblTime = mkLabel(cont, &font_time_120, lv_color_white(), -6);
  lblDate = mkLabel(cont, &lv_font_montserrat_28, C_ACCENT, 78);
  lblHome = mkLabel(cont, &lv_font_montserrat_20, C_DIM, 118);
  lblStatus = mkLabel(cont, &lv_font_montserrat_20, C_DIM, 162);
}

static void buildInfo() {
  scrInfo = mkScreen();
  lv_obj_add_event_cb(scrInfo, onInfoBgTap, LV_EVENT_CLICKED, nullptr);
  lv_obj_t *t = mkLabel(scrInfo, &lv_font_montserrat_24, C_ACCENT, -175);
  lv_label_set_text(t, "Genghis Clock");
  lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(t, 12);
  lv_obj_add_event_cb(t, onResetPassword, LV_EVENT_LONG_PRESSED, nullptr);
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
  HaTasks tk = haTasks();
  if (tk.valid && tk.total > 0) st += "    " LV_SYMBOL_LIST " " + String(tk.total);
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
  buildHome();
  buildShop();
  buildTasks();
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
    static uint32_t lastHome = 0;
    haSetActive(act == scrHome || act == scrShop);
    haSetTasksActive(act == scrTasks);
    if (millis() - lastHome > 400) {
      lastHome = millis();
      if (act == scrHome) refreshHome();
      else if (act == scrShop) refreshShop();
      else if (act == scrTasks) refreshTasks();
    }
    static uint32_t lastInfo = 0;
    if (act == scrInfo && millis() - lastInfo > 1000 && millis() > s_infoHoldUntil) {
      lastInfo = millis();
      refreshInfo();
    }
  }
  lv_timer_handler();
}
