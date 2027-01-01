#include "ha.h"
#include "settings.h"
#include "ha_roots.h"
#include "net.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>

// Gabarit évalué par HA (POST /api/template) : une seule requête ramène tout.
// Les thermostats sont listés dynamiquement : aucun nom de pièce dans le code.
static const char HA_TEMPLATE[] PROGMEM =
  "{\"rdc\":{{states('sensor.temperature_moyenne_rdc')|float(-99)}},"
  "\"ext\":{{states('sensor.salon_temperature_exterieure')|float(-99)}},"
  "\"boil\":{{is_state('binary_sensor.chaudiere_en_chauffe','on')|tojson}},"
  "\"pc\":{{states('switch.pc_bureau')|tojson}},"
  "\"pr\":[{% for p in [['Ender','ender','ender3v3ke'],['Neptune','neptune','neptune4max']] %}"
  "{\"n\":{{p[0]|tojson}},\"st\":{{states('sensor.'~p[1]~'_etat')|tojson}},"
  "\"on\":{{is_state('binary_sensor.'~p[1]~'_en_impression','on')|tojson}},"
  "\"sw\":{{is_state('switch.'~p[2],'on')|tojson}},"
  "\"w\":{{states('sensor.'~p[2]~'_consommation_actuelle')|float(0)}},"
  "\"h\":{{states('sensor.'~p[1]~'_impression_aujourd_hui')|float(0)}},"
  "\"u\":{{states('sensor.'~p[1]~'_utilisation_7j')|float(0)}}}"
  "{% if not loop.last %},{% endif %}{% endfor %}],"
  "\"cl\":[{% for s in (states.climate|sort(attribute='entity_id'))[:4] %}"
  "{\"id\":{{s.entity_id|tojson}},\"n\":{{s.name|tojson}},\"st\":{{s.state|tojson}},"
  "\"cur\":{{s.attributes.get('current_temperature',0)|float(0)}},"
  "\"set\":{{s.attributes.get('temperature',0)|float(0)}},"
  "\"step\":{{s.attributes.get('target_temp_step',0.5)|float(0.5)}}}"
  "{% if not loop.last %},{% endif %}{% endfor %}]}";

struct HaAction {
  char path[64];
  char body[160];
};

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static HaData s_data{};
static char s_status[160] = "non configure";
static char s_tlsErr[96] = "";
static volatile bool s_active = false;
static volatile bool s_refresh = true;
static volatile bool s_tasksActive = false;
static volatile bool s_refreshTasks = true;
static HaTasks s_tasks{};
static QueueHandle_t s_queue = nullptr;
static TaskHandle_t s_task = nullptr;

#define STATUS(...) snprintf(s_status, sizeof(s_status), __VA_ARGS__)

// UTF-8 -> ASCII pour les lettres accentuées courantes
static void asciiFold(const char *in, char *out, size_t n) {
  size_t o = 0;
  const unsigned char *p = (const unsigned char *)in;
  while (*p && o + 1 < n) {
    if (*p == 0xC3 && p[1]) {
      unsigned char c = p[1];
      char r = '?';
      if ((c >= 0xA0 && c <= 0xA5)) r = 'a';
      else if (c >= 0x80 && c <= 0x85) r = 'A';
      else if (c == 0xA7) r = 'c';
      else if (c == 0x87) r = 'C';
      else if (c >= 0xA8 && c <= 0xAB) r = 'e';
      else if (c >= 0x88 && c <= 0x8B) r = 'E';
      else if (c >= 0xAC && c <= 0xAF) r = 'i';
      else if (c >= 0xB2 && c <= 0xB6) r = 'o';
      else if (c >= 0xB9 && c <= 0xBC) r = 'u';
      out[o++] = r;
      p += 2;
    } else if (*p >= 0x80) {
      p++;  // autre caractère non ASCII : ignoré
    } else {
      out[o++] = *p++;
    }
  }
  out[o] = 0;
}

// "chambre Leon" -> "Leon" pour gagner de la place
static void shortName(const char *in, char *out, size_t n) {
  char tmp[48];
  asciiFold(in, tmp, sizeof(tmp));
  const char *s = tmp;
  if (strncasecmp(s, "chambre ", 8) == 0) s += 8;
  strlcpy(out, s, n);
  if (out[0] >= 'a' && out[0] <= 'z') out[0] -= 32;
}

static bool request(const char *path, const String &body, String *response, int &code) {
  String base = g_settings.haUrl;
  String token = g_settings.haToken;
  if (base.endsWith("/")) base.remove(base.length() - 1);
  String url = base + path;

  HTTPClient http;
  WiFiClientSecure tls;
  WiFiClient plain;
  bool ok;
  if (url.startsWith("https://")) {
    tls.setCACert(HA_ROOT_CA);  // certificat vérifié : le jeton ne part pas chez n'importe qui
    ok = http.begin(tls, url);
  } else {
    ok = http.begin(plain, url);
  }
  if (!ok) {
    code = -100;
    return false;
  }
  http.setTimeout(8000);
  netTlsLock();
  http.addHeader("Authorization", "Bearer " + token);
  http.addHeader("Content-Type", "application/json");
  code = http.POST(body);
  s_tlsErr[0] = 0;
  if (code < 0 && url.startsWith("https://")) tls.lastError(s_tlsErr, sizeof(s_tlsErr));
  if (response && code == 200) *response = http.getString();
  http.end();
  netTlsUnlock();
  return code >= 200 && code < 300;
}

static void fetch() {
  JsonDocument req;
  req["template"] = FPSTR(HA_TEMPLATE);
  String body;
  serializeJson(req, body);
  String resp;
  int code = 0;
  if (!request("/api/template", body, &resp, code)) {
    if (code == 401) STATUS("jeton refuse (401)");
    else if (code < 0)
      STATUS("connexion impossible (%s) %s | heap %u", HTTPClient::errorToString(code).c_str(), s_tlsErr,
             (unsigned)ESP.getFreeHeap());
    else STATUS("erreur HTTP %d", code);
    return;
  }
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, resp);
  if (err) {
    STATUS("reponse illisible : %s", err.c_str());
    return;
  }
  HaData d{};
  d.valid = true;
  d.rdc = doc["rdc"] | -99.0f;
  d.ext = doc["ext"] | -99.0f;
  d.boiler = doc["boil"] | false;
  strlcpy(d.pc, doc["pc"] | "?", sizeof(d.pc));
  for (int i = 0; i < 2; i++) {
    JsonObject p = doc["pr"][i];
    HaPrinter &o = d.pr[i];
    strlcpy(o.name, p["n"] | "?", sizeof(o.name));
    asciiFold(p["st"] | "?", o.state, sizeof(o.state));
    o.printing = p["on"] | false;
    o.powered = p["sw"] | false;
    o.watts = p["w"] | 0.0f;
    o.todayH = p["h"] | 0.0f;
    o.util7 = p["u"] | 0.0f;
  }
  for (JsonObject c : doc["cl"].as<JsonArray>()) {
    if (d.nClimate >= HA_MAX_CLIMATE) break;
    HaClimate &h = d.cl[d.nClimate++];
    strlcpy(h.id, c["id"] | "", sizeof(h.id));
    shortName(c["n"] | "?", h.name, sizeof(h.name));
    strlcpy(h.state, c["st"] | "?", sizeof(h.state));
    h.cur = c["cur"] | 0.0f;
    h.set = c["set"] | 0.0f;
    h.step = c["step"] | 0.5f;
    if (h.step <= 0) h.step = 0.5f;
  }
  d.fetchedMs = millis();
  portENTER_CRITICAL(&s_mux);
  s_data = d;
  portEXIT_CRITICAL(&s_mux);
  STATUS("OK");
}

// Tâches : service todo.get_items avec réponse (API REST, HA 2024.8+)
static void fetchTasks() {
  String resp;
  int code = 0;
  if (!request("/api/services/todo/get_items?return_response",
               "{\"entity_id\":\"todo.taches\",\"status\":\"needs_action\"}", &resp, code)) {
    if (code == 400 || code == 404) STATUS("liste todo.taches introuvable (%d)", code);
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, resp)) return;
  JsonArray items = doc["service_response"]["todo.taches"]["items"];
  HaTasks t{};
  t.valid = true;
  // tri : échéance la plus proche d'abord, sans échéance à la fin
  size_t total = items.size();
  t.total = total > 255 ? 255 : total;
  bool used[64] = {false};
  size_t lim = total > 64 ? 64 : total;
  for (int k = 0; k < HA_MAX_TASKS && k < (int)lim; k++) {
    int best = -1;
    const char *bestDue = nullptr;
    for (size_t i = 0; i < lim; i++) {
      if (used[i]) continue;
      const char *due = items[i]["due"] | "";
      if (best < 0) { best = i; bestDue = due; continue; }
      bool a = due[0], b = bestDue[0];
      if ((a && !b) || (a && b && strncmp(due, bestDue, 10) < 0)) { best = i; bestDue = due; }
    }
    if (best < 0) break;
    used[best] = true;
    HaTask &o = t.t[t.n++];
    strlcpy(o.uid, items[best]["uid"] | "", sizeof(o.uid));
    asciiFold(items[best]["summary"] | "?", o.summary, sizeof(o.summary));
    strlcpy(o.due, bestDue, sizeof(o.due));
  }
  t.fetchedMs = millis();
  portENTER_CRITICAL(&s_mux);
  s_tasks = t;
  portEXIT_CRITICAL(&s_mux);
}

static void task(void *) {
  uint32_t last = 0, lastTasks = 0;
  for (;;) {
    HaAction a;
    bool hasAction = xQueueReceive(s_queue, &a, pdMS_TO_TICKS(250)) == pdTRUE;
    time_t now = time(nullptr);
    bool ready = haConfigured() && WiFi.status() == WL_CONNECTED && now > 1700000000;  // heure valide pour TLS
    if (!ready) {
      if (!haConfigured()) STATUS("non configure");
      else if (WiFi.status() != WL_CONNECTED) STATUS("pas de Wi-Fi");
      else STATUS("attente de l'heure");
      continue;
    }
    if (hasAction) {
      int code = 0;
      if (!request(a.path, String(a.body), nullptr, code)) STATUS("commande refusee (%d)", code);
      vTaskDelay(pdMS_TO_TICKS(1200));  // laisser HA appliquer avant de relire
      if (strstr(a.path, "/todo/")) s_refreshTasks = true;
      else s_refresh = true;
    }
    uint32_t period = s_active ? 10000UL : 300000UL;
    if (s_refresh || millis() - last > period || last == 0) {
      s_refresh = false;
      last = millis();
      fetch();
    }
    uint32_t tperiod = s_tasksActive ? 30000UL : 300000UL;
    if (s_refreshTasks || millis() - lastTasks > tperiod || lastTasks == 0) {
      s_refreshTasks = false;
      lastTasks = millis();
      fetchTasks();
    }
  }
}

void haBegin() {
  if (s_task) return;
  s_queue = xQueueCreate(6, sizeof(HaAction));
  xTaskCreatePinnedToCore(task, "ha", 12288, nullptr, 1, &s_task, 0);
}

bool haConfigured() { return g_settings.haUrl.length() > 8 && g_settings.haToken.length() > 20; }
void haSetActive(bool v) {
  if (v && !s_active) s_refresh = true;
  s_active = v;
}
void haRefresh() { s_refresh = true; }
const char *haStatus() { return s_status; }

HaData haData() {
  portENTER_CRITICAL(&s_mux);
  HaData d = s_data;
  portEXIT_CRITICAL(&s_mux);
  return d;
}

HaTasks haTasks() {
  portENTER_CRITICAL(&s_mux);
  HaTasks t = s_tasks;
  portEXIT_CRITICAL(&s_mux);
  return t;
}
void haSetTasksActive(bool v) {
  if (v && !s_tasksActive) s_refreshTasks = true;
  s_tasksActive = v;
}
void haCompleteTask(const char *uid) {
  JsonDocument d;
  d["entity_id"] = "todo.taches";
  d["item"] = uid;
  d["status"] = "completed";
  String body;
  serializeJson(d, body);
  haCall("todo", "update_item", body);
}

void haCall(const char *domain, const char *service, const String &jsonBody) {
  if (!s_queue) return;
  HaAction a;
  snprintf(a.path, sizeof(a.path), "/api/services/%s/%s", domain, service);
  strlcpy(a.body, jsonBody.c_str(), sizeof(a.body));
  xQueueSend(s_queue, &a, 0);
}
