// Minimales Testgerüst für die Host-Tests (test/native): CHECK/CHECK_EQ zählen Fehler, TEST registriert
// nichts — main() ruft die Testfunktionen direkt auf. Keine Abhängigkeiten außer der C++-Standardbibliothek.
#pragma once
#include <cstdio>
#include <cstdint>

inline int g_failures = 0;
inline int g_checks = 0;

#define CHECK(cond)                                                                                   \
    do {                                                                                              \
        g_checks++;                                                                                   \
        if(!(cond)) {                                                                                 \
            g_failures++;                                                                             \
            std::printf("  FEHLER %s:%d: %s\n", __FILE__, __LINE__, #cond);                          \
        }                                                                                             \
    } while(0)

#define CHECK_EQ(a, b)                                                                                \
    do {                                                                                              \
        g_checks++;                                                                                   \
        long long _a = (long long)(a), _b = (long long)(b);                                           \
        if(_a != _b) {                                                                                \
            g_failures++;                                                                             \
            std::printf("  FEHLER %s:%d: %s == %s (%lld != %lld)\n", __FILE__, __LINE__, #a, #b, _a, _b); \
        }                                                                                             \
    } while(0)

#define RUN(test)                                                                                     \
    do {                                                                                              \
        std::printf("%s\n", #test);                                                                   \
        test();                                                                                       \
    } while(0)
