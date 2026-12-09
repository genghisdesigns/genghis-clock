#pragma once
#include <Arduino.h>

// Écran "Maison" : lecture et commandes Home Assistant via son API REST.
// L'URL et le jeton sont saisis sur la page web de la montre (stockés sur la
// carte, jamais dans le dépôt). Les noms d'entités affichés viennent de HA.

#define HA_MAX_CLIMATE 4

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
  bool printing[2];// Ender, Neptune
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
