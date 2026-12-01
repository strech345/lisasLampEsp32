#ifndef ROUTE_HANDLERS_H
#define ROUTE_HANDLERS_H
// HTTP-Routen-Handler: registriert alle API-Endpunkte, validiert Anfragen und leitet
// Zustandsänderungen als Aufträge über den Callback an main.cpp (Ausführung in loop()) weiter.

#include <ESPAsyncWebServer.h>
#include "wifi_controller.h"
#include "types.h"

// Merkt sich den Auftrags-Callback und gibt alle Routen zurück. Den globalen Zustand lesen die Handler
// nur über die Schnappschüsse aus shared_state.h (initSharedState() muss vorher gelaufen sein).
std::vector<Route> initRouteHandlers(GenericStateUpdateCallback stateCallback);

#endif // ROUTE_HANDLERS_H
