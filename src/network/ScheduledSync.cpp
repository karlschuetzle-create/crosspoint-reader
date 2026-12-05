#include "ScheduledSync.h"

#include <HalPowerManager.h>
#include <HalStorage.h>
#include <Logging.h>
#include <TrustedTime.h>
#include <WiFi.h>
#include <esp_attr.h>
#include <esp_rtc_time.h>
#include <esp_sleep.h>
#include <esp_system.h>

#include <string>
#include <vector>

#include "CrossPointSettings.h"
#include "WifiCredentialStore.h"
#include "network/FileSync.h"

namespace {

constexpr uint32_t DUE_MAGIC = 0x53594E43;  // "SYNC"
constexpr uint64_t US_PER_SECOND = 1000ULL * 1000ULL;
// A sync that is already due when the reader goes to sleep still waits this
// long, so a sleep followed straight by a wake is not interrupted.
constexpr uint64_t MIN_WAIT_US = 60 * US_PER_SECOND;
constexpr uint16_t MIN_BATTERY_PERCENT = 20;
constexpr unsigned long WIFI_JOIN_TIMEOUT_MS = 10000;
constexpr int SERVER_PROBE_TIMEOUT_MS = 3000;

// When the next sync is due, on the RTC counter: it keeps counting through
// deep sleep and restarts, and unlike the wall clock is never set, so a time
// sync cannot move the schedule. Both values are garbage after a power loss;
// the magic and the range check in dueOrReset() cover that.
RTC_NOINIT_ATTR uint32_t dueMagic;
RTC_NOINIT_ATTR uint64_t dueRtcUs;

uint64_t intervalUs() {
  uint64_t hours = 0;
  switch (SETTINGS.scheduledSync) {
    case CrossPointSettings::SCHEDULED_SYNC_1H:
      hours = 1;
      break;
    case CrossPointSettings::SCHEDULED_SYNC_3H:
      hours = 3;
      break;
    case CrossPointSettings::SCHEDULED_SYNC_6H:
      hours = 6;
      break;
    case CrossPointSettings::SCHEDULED_SYNC_12H:
      hours = 12;
      break;
    case CrossPointSettings::SCHEDULED_SYNC_24H:
      hours = 24;
      break;
    default:
      break;
  }
  return hours * 3600ULL * US_PER_SECOND;
}

void scheduleNext(const uint64_t interval) {
  dueRtcUs = esp_rtc_get_time_us() + interval;
  dueMagic = DUE_MAGIC;
}

// The stored due time, or a fresh one an interval ahead when nothing valid is
// stored or it lies further out than one interval (power loss, or the
// interval was shortened in Settings).
uint64_t dueOrReset(const uint64_t interval) {
  const uint64_t now = esp_rtc_get_time_us();
  if (dueMagic != DUE_MAGIC || dueRtcUs > now + interval) scheduleNext(interval);
  return dueRtcUs;
}

bool joinSavedNetwork() {
  WIFI_STORE.loadFromFile();
  const auto cred = WIFI_STORE.findCredential(WIFI_STORE.getLastConnectedSsid());
  if (!cred) {
    LOG_INF("SYNC", "Scheduled sync: no saved network to join");
    return false;
  }
  WiFi.mode(WIFI_STA);
  WiFi.begin(cred->ssid.c_str(), cred->password.c_str());
  const unsigned long deadline = millis() + WIFI_JOIN_TIMEOUT_MS;
  while (WiFi.status() != WL_CONNECTED && millis() < deadline) {
    delay(100);
  }
  return WiFi.status() == WL_CONNECTED;
}

void shutDownWifi() {
  if (WiFi.getMode() == WIFI_MODE_NULL) return;
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

}  // namespace

namespace scheduledsync {

bool isTimerWake() {
  return esp_reset_reason() == ESP_RST_DEEPSLEEP && esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER;
}

void armWakeTimer() {
  const uint64_t interval = intervalUs();
  if (interval == 0) {
    dueMagic = 0;
    return;
  }
  // Below the floor the reader sleeps on the power button alone; scheduled
  // sync resumes with the first sleep after a charge.
  if (powerManager.getBatteryPercentage() < MIN_BATTERY_PERCENT) return;

  const uint64_t now = esp_rtc_get_time_us();
  const uint64_t due = dueOrReset(interval);
  uint64_t wait = due > now ? due - now : 0;
  if (wait < MIN_WAIT_US) wait = MIN_WAIT_US;
  esp_sleep_enable_timer_wakeup(wait);
  LOG_INF("SYNC", "Scheduled sync in %u min", static_cast<unsigned>(wait / (60 * US_PER_SECOND)));
}

Result run() {
  Result result;
  const uint64_t interval = intervalUs();
  if (interval == 0) return result;
  // One attempt per interval, whatever its outcome: a failed attempt is not
  // retried early, which keeps the battery cost of a dead server bounded.
  scheduleNext(interval);

  if (powerManager.getBatteryPercentage() < MIN_BATTERY_PERCENT) {
    LOG_INF("SYNC", "Scheduled sync skipped: battery low");
    return result;
  }
  std::vector<filesync::Item> items;
  if (!filesync::loadList(items)) return result;
  result.total = static_cast<int>(items.size());

  if (!joinSavedNetwork()) {
    LOG_INF("SYNC", "Scheduled sync: Wi-Fi join failed");
    shutDownWifi();
    return result;
  }
  result.attempted = true;
  trustedtime::startSync();  // snap the clock floor while the network is up

  // Entries usually share one server; when it is off, stop at the first probe
  // instead of waiting out a connect timeout per file.
  if (filesync::serverReachable(items.front(), SERVER_PROBE_TIMEOUT_MS)) {
    for (const auto& item : items) {
      if (filesync::download(item)) result.updated++;
    }
  } else {
    LOG_INF("SYNC", "Scheduled sync: server not reachable");
  }

  shutDownWifi();
  LOG_INF("SYNC", "Scheduled sync: %d of %d files updated", result.updated, result.total);
  return result;
}

uint32_t fingerprint(const char* path, const size_t maxBytes) {
  if (!Storage.exists(path)) return 0;
  std::string content;
  if (!Storage.readFileToString("SYNC", path, maxBytes, content)) return 0;
  uint32_t hash = 2166136261u;  // FNV-1a
  for (const unsigned char c : content) {
    hash ^= c;
    hash *= 16777619u;
  }
  return hash == 0 ? 1 : hash;
}

}  // namespace scheduledsync
