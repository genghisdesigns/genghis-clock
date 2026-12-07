#pragma once
#include <Arduino.h>

// Décide au démarrage s'il faut passer en mode secours :
//  - BOOT appuyé pendant la fenêtre de démarrage, ou
//  - plusieurs redémarrages anormaux d'affilée (plantage, watchdog).
bool safetyShouldEnterSafeMode(String &reason);

// À appeler régulièrement : valide la version courante auprès du bootloader
// après VALIDATE_AFTER_MS (sinon il revient à la version précédente au
// prochain redémarrage) et remet le compteur de plantages à zéro.
void safetyLoop(bool networkReady);
