#include "net.h"
#include "config.h"
#include "settings.h"
#include "board.h"
#include "ha.h"
#include <WiFi.h>
#include <WiFiManager.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <Update.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <time.h>

static WiFiManager wm;
static WebServer server(80);
static bool s_safe = false;
static bool s_servicesUp = false;
static bool s_pullRequested = false;
static bool s_portalRequested = false;
static bool s_updating = false;
static volatile bool s_weatherRequested = true;
static UpdateProgressCb s_progress = nullptr;

static portMUX_TYPE s_wxMux = portMUX_INITIALIZER_UNLOCKED;
static Weather s_weather{false, 0, 0, 0, 0, 0};
static char s_wxStatus[96] = "pas encore interrogee";  // diagnostic affiché sur la page web
#define WX_STATUS(...) snprintf(s_wxStatus, sizeof(s_wxStatus), __VA_ARGS__)
static TaskHandle_t s_wxTask = nullptr;
static SemaphoreHandle_t s_tls = nullptr;  // créé dans netBegin(), avant les tâches
void netTlsLock() { if (s_tls) xSemaphoreTake(s_tls, portMAX_DELAY); }
void netTlsUnlock() { if (s_tls) xSemaphoreGive(s_tls); }

// --------------------------------------------------------------------------
//  Utilitaires
// --------------------------------------------------------------------------
static String htmlEscape(const String &s) {
  String o;
  o.reserve(s.length() + 8);
  for (char c : s) {
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      default: o += c;
    }
  }
  return o;
}

static bool auth() {
  if (!server.authenticate(WEB_USER, g_settings.password.c_str())) {
    server.requestAuthentication(BASIC_AUTH, "Genghis Clock");
    return false;
  }
  return true;
}

static void report(int pct, const char *msg) {
  Serial.printf("[ota] %d%% %s\n", pct, msg);
  if (s_progress) s_progress(pct, msg);
}

const char *weatherLabel(int code) {
  // Codes WMO d'Open-Meteo. Libellés sans accents : la police intégrée n'en a pas.
  if (code == 0) return "Clair";
  if (code <= 2) return "Peu nuageux";
  if (code == 3) return "Couvert";
  if (code == 45 || code == 48) return "Brouillard";
  if (code >= 51 && code <= 57) return "Bruine";
  if (code >= 61 && code <= 67) return "Pluie";
  if (code >= 71 && code <= 77) return "Neige";
  if (code >= 80 && code <= 82) return "Averses";
  if (code >= 85 && code <= 86) return "Averses neige";
  if (code >= 95) return "Orage";
  return "?";
}

// --------------------------------------------------------------------------
//  Page web
// --------------------------------------------------------------------------
static const char PAGE_HEAD[] PROGMEM = R"HTML(<!doctype html><html lang="fr"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Genghis Clock</title><style>
body{font-family:-apple-system,system-ui,sans-serif;background:#111;color:#eee;margin:0;padding:16px;max-width:560px}
h1{font-size:22px;margin:0 0 4px}h2{font-size:16px;margin:24px 0 8px;color:#f5a623}
.card{background:#1c1c1e;border-radius:12px;padding:14px;margin-bottom:12px}
label{display:block;font-size:13px;color:#aaa;margin-top:10px}
input,select{width:100%;box-sizing:border-box;padding:10px;border-radius:8px;border:1px solid #333;background:#000;color:#eee;font-size:16px}
button{margin-top:12px;width:100%;padding:12px;border:0;border-radius:8px;background:#f5a623;color:#000;font-size:16px;font-weight:600}
button.sec{background:#333;color:#eee}.muted{color:#888;font-size:13px}.warn{color:#ff6b6b}
td{padding:2px 8px 2px 0}
</style></head><body>)HTML";

static void handleRoot() {
  if (!auth()) return;
  BatteryInfo b = boardBattery();
  time_t now = time(nullptr);
  struct tm lt;
  localtime_r(&now, &lt);
  char tbuf[32];
  strftime(tbuf, sizeof(tbuf), "%d/%m/%Y %H:%M:%S", &lt);

  String h;
  h.reserve(6000);
  h += FPSTR(PAGE_HEAD);
  h += "<h1>Genghis Clock</h1><div class=muted>Version " FW_VERSION;
  if (s_safe) h += " &middot; <span class=warn>MODE SECOURS</span>";
  h += "</div>";
  if (g_settings.password == GENGHIS_PASSWORD)
    h += "<div class='card warn'>Mot de passe par defaut : change-le dans Reglages.</div>";

  h += "<div class=card><table>";
  h += "<tr><td>Heure</td><td>" + String(tbuf) + " (" + htmlEscape(g_settings.tzName) + ")</td></tr>";
  h += "<tr><td>Wi-Fi</td><td>" + htmlEscape(WiFi.SSID()) + " (" + String(WiFi.RSSI()) + " dBm)</td></tr>";
  h += "<tr><td>IP</td><td>" + WiFi.localIP().toString() + "</td></tr>";
  if (b.present)
    h += "<tr><td>Batterie</td><td>" + String(b.percent) + " % &middot; " + String(b.mv / 1000.0f, 2) + " V" +
         (b.charging ? " &middot; en charge" : "") + "</td></tr>";
  h += "<tr><td>Meteo</td><td>" + htmlEscape(String(s_wxStatus)) + "</td></tr>";
  h += "<tr><td>Home Assistant</td><td>" + htmlEscape(String(haStatus())) + "</td></tr>";
  h += "<tr><td>Memoire</td><td>" + String(ESP.getFreeHeap() / 1024) + " ko libres</td></tr>";
  h += "</table></div>";

  h += "<h2>Mettre a jour (fichier .bin)</h2><div class=card>"
       "<form method=POST action=/update enctype=multipart/form-data>"
       "<input type=file name=fw accept=.bin required>"
       "<button>Envoyer et redemarrer</button></form>"
       "<p class=muted>Utilise <b>firmware.bin</b> (pas le fichier factory). "
       "Si la nouvelle version plante au demarrage, la carte revient seule a la precedente.</p></div>";

  h += "<h2>Mettre a jour depuis GitHub</h2><div class=card>"
       "<form method=POST action=/pull><label>URL du firmware.bin</label>"
       "<input name=url value=\"" + htmlEscape(g_settings.updateUrl) + "\">"
       "<button>Telecharger et installer</button></form></div>";

  if (!s_safe) {
    h += "<h2>Reglages</h2><div class=card><form method=POST action=/settings>"
         "<label>Fuseau horaire</label><select name=tzp>";
    bool matched = false;
    for (size_t i = 0; i < TZ_PRESET_COUNT; i++) {
      bool sel = g_settings.tz == TZ_PRESETS[i].posix;
      matched |= sel;
      h += "<option value=" + String(i) + (sel ? " selected" : "") + ">" + TZ_PRESETS[i].name + "</option>";
    }
    h += String("<option value=custom") + (matched ? "" : " selected") + ">Autre (POSIX ci-dessous)</option></select>";
    h += "<label>Fuseau POSIX personnalise</label><input name=tz value=\"" + htmlEscape(g_settings.tz) + "\">";
    h += "<label>Nom du lieu (fuseau)</label><input name=tzn value=\"" + htmlEscape(g_settings.tzName) + "\">";
    h += "<label>Ville meteo</label><input name=city value=\"" + htmlEscape(g_settings.city) + "\">";
    h += "<label>Latitude</label><input name=lat inputmode=decimal value=\"" + String(g_settings.lat, 4) + "\">";
    h += "<label>Longitude</label><input name=lon inputmode=decimal value=\"" + String(g_settings.lon, 4) + "\">";
    h += "<label>Luminosite (10-255)</label><input name=br type=number min=10 max=255 value=" + String(g_settings.brightness) + ">";
    h += "<label>Extinction sur batterie (s, 0 = jamais)</label><input name=sl type=number min=0 max=3600 value=" + String(g_settings.sleepS) + ">";
    h += "<label>Home Assistant : URL (ex. https://xxx.ts.net)</label><input name=hau inputmode=url value=\"" + htmlEscape(g_settings.haUrl) + "\">";
    h += String("<label>Home Assistant : jeton longue duree (") + (g_settings.haToken.length() ? "defini, vide = inchange" : "absent") + ")</label><input name=hat type=password autocomplete=off>";
    h += "<button>Enregistrer</button></form></div>";

    // Formulaire séparé : évite que le navigateur y glisse un mot de passe généré
    h += "<h2>Mot de passe</h2><div class=card><form method=POST action=/password>"
         "<label>Nouveau mot de passe (8 a 63 caracteres)</label>"
         "<input name=pw1 type=text autocomplete=off autocapitalize=off spellcheck=false>"
         "<label>Confirmation</label>"
         "<input name=pw2 type=text autocomplete=off autocapitalize=off spellcheck=false>"
         "<button>Changer le mot de passe</button></form>"
         "<p class=muted>Oublie ? Sur la montre : ecran d'infos, appui long sur le titre "
         "\"Genghis Clock\" : il revient a la valeur par defaut.</p></div>";
  }

  h += "<h2>Systeme</h2><div class=card>"
       "<form method=POST action=/reboot><button class=sec>Redemarrer</button></form>"
       "<form method=POST action=/wifireset onsubmit=\"return confirm('Oublier ce Wi-Fi ?')\">"
       "<button class=sec>Oublier le Wi-Fi (reconfigurer)</button></form></div>";
  h += "</body></html>";
  server.send(200, "text/html; charset=utf-8", h);
}

static void sendMsg(const String &msg, bool back = true) {
  String h = FPSTR(PAGE_HEAD);
  h += "<h1>Genghis Clock</h1><div class=card>" + msg + "</div>";
  if (back) h += "<p><a href=/ style='color:#f5a623'>Retour</a></p>";
  h += "</body></html>";
  server.send(200, "text/html; charset=utf-8", h);
}

static void handleSettings() {
  if (!auth()) return;
  String p = server.arg("tzp");
  if (p == "custom") {
    if (server.arg("tz").length()) g_settings.tz = server.arg("tz");
    if (server.arg("tzn").length()) g_settings.tzName = server.arg("tzn");
  } else {
    int i = p.toInt();
    if (i >= 0 && (size_t)i < TZ_PRESET_COUNT) {
      g_settings.tz = TZ_PRESETS[i].posix;
      g_settings.tzName = TZ_PRESETS[i].name;
    }
  }
  if (server.arg("city").length()) g_settings.city = server.arg("city");
  if (server.arg("lat").length()) g_settings.lat = server.arg("lat").toFloat();
  if (server.arg("lon").length()) g_settings.lon = server.arg("lon").toFloat();
  g_settings.brightness = constrain(server.arg("br").toInt(), 10, 255);
  g_settings.sleepS = constrain(server.arg("sl").toInt(), 0, 3600);
  if (server.hasArg("hau")) {
    String u = server.arg("hau");
    u.trim();
    g_settings.haUrl = u;
  }
  String tok = server.arg("hat");
  tok.trim();
  if (tok.length() > 20) g_settings.haToken = tok;
  haRefresh();
  settingsSave();
  settingsApplyTz();
  boardSetBrightness(g_settings.brightness);
  netRequestWeather();
  sendMsg("Reglages enregistres.");
}

static void handlePassword() {
  if (!auth()) return;
  String a = server.arg("pw1"), b = server.arg("pw2");
  if (a != b) return sendMsg("<span class=warn>Les deux saisies ne correspondent pas.</span>");
  if (a.length() < 8 || a.length() > 63) return sendMsg("<span class=warn>8 a 63 caracteres.</span>");
  g_settings.password = a;
  settingsSave();
  ArduinoOTA.setPassword(g_settings.password.c_str());
  sendMsg("Mot de passe change. Reconnecte-toi avec le nouveau (utilisateur admin).");
}

static bool s_uploadAuthorized = false;

static void handleUploadDone() {
  if (!s_uploadAuthorized) {
    server.requestAuthentication(BASIC_AUTH, "Genghis Clock");
    return;
  }
  if (Update.hasError()) {
    sendMsg(String("<span class=warn>Echec : ") + Update.errorString() + "</span>");
    s_updating = false;
    return;
  }
  sendMsg("Mise a jour installee. Redemarrage... recharge la page dans 20 s.", false);
  report(100, "Redemarrage");
  delay(800);
  ESP.restart();
}

static void handleUploadChunk() {
  HTTPUpload &up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    s_uploadAuthorized = server.authenticate(WEB_USER, g_settings.password.c_str());
    if (!s_uploadAuthorized) return;
    s_updating = true;
    report(0, "Reception...");
    if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) Update.printError(Serial);
  } else if (!s_uploadAuthorized) {
    return;
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (Update.write(up.buf, up.currentSize) != up.currentSize) Update.printError(Serial);
    static uint32_t lastReport = 0;
    if (millis() - lastReport > 500) {
      lastReport = millis();
      report(-2, (String(up.totalSize / 1024) + " ko recus").c_str());
    }
  } else if (up.status == UPLOAD_FILE_END) {
    if (!Update.end(true)) Update.printError(Serial);
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    s_updating = false;
  }
}

static void handlePull() {
  if (!auth()) return;
  String url = server.arg("url");
  url.trim();
  if (url.startsWith("http")) {
    g_settings.updateUrl = url;
    settingsSave();
  }
  sendMsg("Telechargement lance. Suis la progression sur l'ecran ; la carte redemarre si tout va bien.");
  netRequestPull();
}

static void registerRoutes() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/settings", HTTP_POST, handleSettings);
  server.on("/password", HTTP_POST, handlePassword);
  server.on("/update", HTTP_POST, handleUploadDone, handleUploadChunk);
  server.on("/pull", HTTP_POST, handlePull);
  server.on("/reboot", HTTP_POST, []() {
    if (!auth()) return;
    sendMsg("Redemarrage...", false);
    delay(500);
    ESP.restart();
  });
  server.on("/wifireset", HTTP_POST, []() {
    if (!auth()) return;
    sendMsg("Wi-Fi oublie. Connecte-toi au reseau " PORTAL_AP_NAME " pour en choisir un autre.", false);
    delay(500);
    wm.resetSettings();
    ESP.restart();
  });
  server.onNotFound([]() { server.send(404, "text/plain", "404"); });
}

static void startServices() {
  if (s_servicesUp) return;
  static bool routesRegistered = false;
  if (!routesRegistered) {
    routesRegistered = true;
    configTzTime(g_settings.tz.c_str(), "pool.ntp.org", "time.google.com", "ntp.nict.jp");
    registerRoutes();
  }
  server.begin();

  ArduinoOTA.setHostname(DEVICE_NAME);
  ArduinoOTA.setPassword(g_settings.password.c_str());
  ArduinoOTA.onStart([]() { s_updating = true; report(0, "OTA USB/Wi-Fi..."); });
  ArduinoOTA.onProgress([](unsigned int c, unsigned int t) { report(t ? (c * 100 / t) : 0, "Installation"); });
  ArduinoOTA.onError([](ota_error_t) { s_updating = false; report(-1, "Echec OTA"); });
  ArduinoOTA.begin();  // démarre aussi mDNS
  MDNS.addService("http", "tcp", 80);

  s_servicesUp = true;
  Serial.printf("[net] en ligne : http://%s.local  (%s)\n", DEVICE_NAME, WiFi.localIP().toString().c_str());
}

static void stopServices() {
  if (!s_servicesUp) return;
  server.stop();
  ArduinoOTA.end();
  MDNS.end();
  s_servicesUp = false;
}

// --------------------------------------------------------------------------
//  Météo (tâche séparée pour ne pas figer l'affichage)
// --------------------------------------------------------------------------
static void fetchWeather() {
  char url[320];
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,weather_code&daily=temperature_2m_max,temperature_2m_min"
           "&timezone=auto&forecast_days=1",
           g_settings.lat, g_settings.lon);
  WiFiClientSecure client;
  client.setInsecure();  // pas de vérification du certificat : suffisant pour la météo
  HTTPClient http;
  http.setTimeout(8000);
  if (!http.begin(client, url)) {
    WX_STATUS("connexion impossible");
    return;
  }
  int code = http.GET();
  if (code == 200) {
    // getString() gère le transfert "chunked" ; lire getStream() directement
    // mélangeait les tailles de blocs au JSON (bug de la v1).
    String body = http.getString();
    JsonDocument doc;
    DeserializationError jerr = deserializeJson(doc, body);
    if (jerr) {
      WX_STATUS("JSON invalide : %s", jerr.c_str());
    } else {
      Weather w;
      w.valid = true;
      w.temp = doc["current"]["temperature_2m"] | 0.0f;
      w.code = doc["current"]["weather_code"] | -1;
      w.tmax = doc["daily"]["temperature_2m_max"][0] | 0.0f;
      w.tmin = doc["daily"]["temperature_2m_min"][0] | 0.0f;
      w.fetchedMs = millis();
      portENTER_CRITICAL(&s_wxMux);
      s_weather = w;
      portEXIT_CRITICAL(&s_wxMux);
      WX_STATUS("OK (%.1f C, code %d)", w.temp, w.code);
    }
  } else {
    WX_STATUS("erreur HTTP %d %s", code, HTTPClient::errorToString(code).c_str());
    Serial.printf("[meteo] HTTP %d\n", code);
  }
  http.end();
}

static void weatherTask(void *) {
  uint32_t last = 0;
  for (;;) {
    bool due = s_weatherRequested || (millis() - last > 15UL * 60UL * 1000UL);
    if (due && WiFi.status() == WL_CONNECTED && !s_updating) {
      s_weatherRequested = false;
      netTlsLock();
      fetchWeather();
      netTlsUnlock();
      last = millis();
    }
    vTaskDelay(pdMS_TO_TICKS(2000));
  }
}

// --------------------------------------------------------------------------
//  Mise à jour depuis une URL
// --------------------------------------------------------------------------
static void doPull() {
  s_updating = true;
  report(0, "Telechargement...");
  WiFiClientSecure client;
  client.setInsecure();
  httpUpdate.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  httpUpdate.rebootOnUpdate(false);
  httpUpdate.onProgress([](int cur, int total) {
    static int lastPct = -1;
    int pct = total > 0 ? (int)((int64_t)cur * 100 / total) : 0;
    if (pct != lastPct) { lastPct = pct; report(pct, "Installation"); }
  });
  netTlsLock();
  t_httpUpdate_return r = httpUpdate.update(client, g_settings.updateUrl);
  netTlsUnlock();
  if (r == HTTP_UPDATE_OK) {
    report(100, "OK, redemarrage");
    delay(1000);
    ESP.restart();
  }
  String err = r == HTTP_UPDATE_NO_UPDATES ? String("Aucune mise a jour") : httpUpdate.getLastErrorString();
  Serial.printf("[ota] echec : %s\n", err.c_str());
  report(-1, err.c_str());
  s_updating = false;
}

// --------------------------------------------------------------------------
//  API
// --------------------------------------------------------------------------
void netBegin(bool safeMode) {
  s_safe = safeMode;
  if (!s_tls) s_tls = xSemaphoreCreateMutex();
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(DEVICE_NAME);
  wm.setHostname(DEVICE_NAME);
  wm.setTitle("Genghis Clock");
  wm.setConfigPortalBlocking(false);
  wm.setConnectTimeout(12);
  wm.setConnectRetries(1);
  wm.setShowInfoUpdate(false);  // pas de mise à jour via le portail
  wm.autoConnect(PORTAL_AP_NAME, g_settings.password.c_str());  // ouvre le portail si échec
  if (!safeMode && !s_wxTask) {
    xTaskCreatePinnedToCore(weatherTask, "meteo", 12288, nullptr, 1, &s_wxTask, 0);
    haBegin();
  }
}

void netLoop() {
  wm.process();

  if (s_portalRequested) {
    s_portalRequested = false;
    stopServices();
    wm.setConfigPortalBlocking(false);
    wm.startConfigPortal(PORTAL_AP_NAME, g_settings.password.c_str());
  }

  bool connected = WiFi.status() == WL_CONNECTED;
  if (connected && !wm.getConfigPortalActive()) startServices();

  if (s_servicesUp) {
    server.handleClient();
    ArduinoOTA.handle();
  }

  if (s_pullRequested && connected) {
    s_pullRequested = false;
    doPull();
  }
}

NetState netState() {
  if (wm.getConfigPortalActive()) return NetState::Portal;
  if (WiFi.status() == WL_CONNECTED) return NetState::Online;
  return NetState::Connecting;
}

bool netReady() { return s_servicesUp || wm.getConfigPortalActive(); }
String netIp() { return WiFi.localIP().toString(); }
String netSsid() { return WiFi.SSID(); }
void netStartPortal() { s_portalRequested = true; }
void netRequestPull() { s_pullRequested = true; }
void netRequestWeather() { s_weatherRequested = true; }
void netSetProgressCallback(UpdateProgressCb cb) { s_progress = cb; }

Weather netWeather() {
  portENTER_CRITICAL(&s_wxMux);
  Weather w = s_weather;
  portEXIT_CRITICAL(&s_wxMux);
  return w;
}
