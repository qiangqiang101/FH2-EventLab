// EventLab's own solo race, offline, for when Extra Options isn't there (see offline.cpp): Extra Options' offline
// events (its offline_events.c, offline_event_setup.c, offline_event_division.c), ported for EventLab's race alone.
#pragma once

namespace el {

bool offline_eo_present();     // Extra Options is installed (its winmm.dll beside azimuth.exe): EventLab uses its race
void offline_install_files();  // fh2mod_init: the race flow files, when Extra Options isn't there
void offline_install();        // after wait_for_code: the hooks, when the files are EventLab's
bool offline_ready();          // EventLab's own offline race can run (files written, hooks in)
void offline_race_over();      // EventLab's race is over or backed out of: its offline race state cleared

}  // namespace el
