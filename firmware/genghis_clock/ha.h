#pragma once
#include <Arduino.h>

// Écran "Maison" : lecture et commandes Home Assistant via son API REST.
// L'URL et le jeton sont saisis sur la page web de la montre (stockés sur la
// carte, jamais dans le dépôt). Les noms d'entités affichés viennent de HA.

#define HA_MAX_CLIMATE 4
#define HA_MAX_TASKS 8

struct HaPrinter {
  char name[12];
  char state[20];  // "Eteinte", "Impression"... (texte du capteur HA, sans accents)
  bool printing;
  bool powered;    // prise Tapo allumée
  float watts;
  float todayH;    // heures d'impression aujourd'hui
  float util7;     // utilisation sur 7 jours (%)
};

struct HaTask {
  char uid[40];
  char summary[56];
  char due[12];    // "AAAA-MM-JJ" ou vide
};

struct HaTasks {
  bool valid;
  uint8_t n;       // tâches gardées (max HA_MAX_TASKS)
  uint8_t total;   // tâches à faire au total
  HaTask t[HA_MAX_TASKS];
  uint32_t fetchedMs;
};

struct HaClimate {
  char id[48];
  char name[20];   // sans accents (la police intégrée n'en a pas)
  char state[12];  // "heat", "off", "cool"...
  float cur;
  float set;
  float step;
};

struct HaData {
  bool valid;
  float rdc;       // température moyenne RDC
  float ext;       // température extérieure
  bool boiler;     // chaudière en chauffe
  char pc[12];     // état de switch.pc_bureau
  HaPrinter pr[2];  // Ender, Neptune
  uint8_t nClimate;
  HaClimate cl[HA_MAX_CLIMATE];
  uint32_t fetchedMs;
};

void haBegin();                    // démarre la tâche réseau HA
bool haConfigured();
void haSetActive(bool screenVisible); // interroge HA souvent seulement si l'écran est affiché
void haRefresh();                  // forcer une lecture
HaData haData();
const char *haStatus();            // texte de diagnostic (page web)

// Appel de service, ex. haCall("climate", "turn_off", "{\"entity_id\":\"climate.salon\"}")
void haCall(const char *domain, const char *service, const String &jsonBody);

// Liste de tâches HA (todo.taches)
HaTasks haTasks();
void haSetTasksActive(bool screenVisible);
void haCompleteTask(const char *uid);
