#pragma once
#include "meet.h"

// The radio half of the friends feature (meet.h is the pure protocol, tested on the desktop).
// ESP-NOW on channel 1, like linknow.cpp, but with no peer lock: beacons are broadcast and
// everything else is a unicast to the MAC a board was last heard from.
//
// UNTESTED on hardware, like linknow.cpp: it needs two boards. The desktop emulator has no
// radio; host_impl.cpp stands in a pretend neighbour so the screen can be driven there.
//
// Radio only while the friends page is open, and never alongside a Wi-Fi update check.

bool meetNowBegin(Meet *m);   // brings up Wi-Fi (station, no network) + ESP-NOW; false if either fails
void meetNowEnd();            // frees the radio again
bool meetNowUp();
// Hands received packets to the Meet on the MAIN loop (the callback only parks bytes).
void meetNowPoll(uint32_t now);

struct MeetNowStats { uint32_t rx, tx, txFail, overflow, tooBig; };
const MeetNowStats &meetNowStats();
