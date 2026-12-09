// Shared bits of EventLab: logging and settings.
#pragma once

#include "fh2mod.h"
#include "fh2mod_l10n.h"   // FH2_TR, fh2_fill: text in the game's language (l10n/, docs/translating.md in the platform)

#include <string>

namespace el {

extern const FH2ModApi* g_api;
extern FH2Mod* g_mod;

void logf(const char* fmt, ...);   // always, to platform.log
void tracef(const char* fmt, ...); // only with Trace=1
bool trace_on();                   // [EventLab] Trace=1: testing commands, probes and detail in the log

// fh2-mods\EventLab.ini
int ini_int(const char* section, const char* key, int fallback);
float ini_float(const char* section, const char* key, float fallback);
std::string ini_string(const char* section, const char* key, const char* fallback);
std::string text_upper(const std::string& utf8);          // in capitals, any language's letters (é -> É, ж -> Ж)
std::string text_cut(const std::string& utf8, size_t chars); // at most `chars` letters, "..." in the last three if cut
std::string creator_name();   // who makes what EventLab saves: [EventLab] Creator, else Azimuth's player name

} // namespace el
