#pragma once

#include <cstddef>
#include <cstdint>

// Scheduled sync: while the reader is in deep sleep, a timer wakes it every
// few hours to fetch the files listed in /sync.json, then it goes back to
// sleep. Off by default (Settings > System > Scheduled Sync). The wake runs
// without the UI; main.cpp owns the boot hook and the return to sleep. See
// docs/file-sync.md.
namespace scheduledsync {

// True when this boot is the scheduled-sync timer ending deep sleep, as
// opposed to the power button, USB power or a restart.
bool isTimerWake();

// Arms the deep-sleep timer for the next sync when the setting is on and the
// battery is not low. Call right before powerManager.startDeepSleep(); the
// power button stays armed as usual. The due time survives being woken and
// put back to sleep in between, so using the reader does not postpone it.
void armWakeTimer();

struct Result {
  bool attempted = false;  // false: off, low battery, no list or no saved network
  int updated = 0;
  int total = 0;
};

// Joins the last used saved network, downloads the list, and takes Wi-Fi down
// again. Bounded: a network out of range or a server that is off ends the
// attempt within seconds. Always schedules the next sync one interval ahead.
Result run();

// Content hash of a small file, 0 when it is missing or larger than maxBytes.
// Lets the caller tell whether a sync changed what the sleep screen shows.
uint32_t fingerprint(const char* path, size_t maxBytes);

}  // namespace scheduledsync
