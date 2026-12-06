#include "FileSync.h"

#include <ArduinoJson.h>
#include <HalStorage.h>
#include <LibraryBuilder.h>
#include <Logging.h>
#include <TrustedTime.h>
#include <WiFi.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "CrossPointSettings.h"
#include "network/HttpDownloader.h"
#include "network/ProtectedPaths.h"
#include "util/BookCacheUtils.h"

namespace {

constexpr int LIST_VERSION = 1;
constexpr size_t MAX_LIST_BYTES = 4 * 1024;
constexpr size_t MAX_ITEMS = 8;
constexpr size_t MAX_HOME_LABEL_BYTES = 28;
constexpr char LAST_SYNC_PATH[] = "/.crosspoint/last_sync.txt";

// Cuts a UTF-8 string to at most maxBytes without splitting a character.
void clampUtf8(std::string& s, const size_t maxBytes) {
  if (s.size() <= maxBytes) return;
  size_t cut = maxBytes;
  while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) cut--;
  s.erase(cut);
}

bool isHttpUrl(const std::string& url) { return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0; }

void ensureParentDirectory(const std::string& path) {
  const size_t slash = path.rfind('/');
  if (slash == std::string::npos || slash == 0) return;
  Storage.ensureDirectoryExists(path.substr(0, slash).c_str());
}

// "http://host:8137/a/b" -> host "host", port 8137. The port defaults to the
// scheme's. Returns false for an address it cannot split (IPv6 literals).
bool splitHostPort(const std::string& url, std::string& host, uint16_t& port) {
  const bool https = url.rfind("https://", 0) == 0;
  const size_t start = https ? 8 : 7;
  size_t end = url.find_first_of("/?#", start);
  if (end == std::string::npos) end = url.size();
  std::string authority = url.substr(start, end - start);
  const size_t at = authority.rfind('@');
  if (at != std::string::npos) authority.erase(0, at + 1);
  if (authority.empty() || authority.front() == '[') return false;

  port = https ? 443 : 80;
  const size_t colon = authority.rfind(':');
  if (colon != std::string::npos) {
    const long parsed = strtol(authority.c_str() + colon + 1, nullptr, 10);
    if (parsed <= 0 || parsed > 65535) return false;
    port = static_cast<uint16_t>(parsed);
    authority.erase(colon);
  }
  host = authority;
  return !host.empty();
}

}  // namespace

namespace filesync {

bool loadList(std::vector<Item>& items) {
  items.clear();
  if (!Storage.exists(LIST_PATH)) return false;

  std::string raw;
  if (!Storage.readFileToString("SYNC", LIST_PATH, MAX_LIST_BYTES, raw)) {
    LOG_ERR("SYNC", "Cannot read %s (empty or over %u bytes)", LIST_PATH, static_cast<unsigned>(MAX_LIST_BYTES));
    return false;
  }
  // Windows tools like to prepend a UTF-8 byte order mark.
  if (raw.size() >= 3 && raw.compare(0, 3, "\xEF\xBB\xBF") == 0) raw.erase(0, 3);

  JsonDocument doc;
  const DeserializationError error = deserializeJson(doc, raw);
  if (error || doc["v"].as<int>() != LIST_VERSION) {
    LOG_ERR("SYNC", "Invalid or unsupported %s", LIST_PATH);
    return false;
  }

  for (JsonVariantConst entry : doc["files"].as<JsonArrayConst>()) {
    if (items.size() >= MAX_ITEMS) break;
    Item item;
    item.url = entry["url"] | "";
    item.dest = entry["dest"] | "";
    item.home = entry["home"] | "";
    clampUtf8(item.home, MAX_HOME_LABEL_BYTES);
    // Same guard as plugin downloads: absolute, no parent references, never a
    // credential store.
    if (!isHttpUrl(item.url) || !protectedpaths::isPluginPath(item.dest) || item.dest.back() == '/') {
      LOG_ERR("SYNC", "Skipping unusable entry in %s (dest: %s)", LIST_PATH, item.dest.c_str());
      continue;
    }
    items.push_back(std::move(item));
  }
  return !items.empty();
}

Outcome download(const Item& item) {
  ensureParentDirectory(item.dest);
  const uint32_t before = fingerprint(item.dest);
  // Staged through "<dest>.part" by the downloader, so a failed transfer
  // never replaces the copy already on the card.
  const auto result = HttpDownloader::downloadToFile(item.url, item.dest);
  if (result != HttpDownloader::OK) {
    LOG_ERR("SYNC", "Download failed for %s (error %d, HTTP %d)", item.dest.c_str(), static_cast<int>(result),
            HttpDownloader::lastStatus());
    return Outcome::Failed;
  }
  if (before != 0 && fingerprint(item.dest) == before) {
    LOG_INF("SYNC", "No change in %s", item.dest.c_str());
    return Outcome::Unchanged;
  }
  // Same as an upload that overwrites a book: drop what was cached for the
  // old content.
  clearBookCache(item.dest);
  if (library::isLibraryBookFile(item.dest)) library::markLibraryIndexDirty();
  LOG_INF("SYNC", "Updated %s", item.dest.c_str());
  return Outcome::Updated;
}

uint32_t fingerprint(const std::string& path) {
  if (!Storage.exists(path.c_str())) return 0;
  HalFile file;
  if (!Storage.openFileForRead("SYNC", path, file)) return 0;
  uint32_t hash = 2166136261u;  // FNV-1a
  uint8_t buffer[512];
  int count = 0;
  while ((count = file.read(buffer, sizeof(buffer))) > 0) {
    for (int i = 0; i < count; i++) {
      hash ^= buffer[i];
      hash *= 16777619u;
    }
  }
  file.close();
  return hash == 0 ? 1 : hash;
}

void recordSync() {
  const int64_t now = trustedtime::trustedNow();
  if (now <= 0) return;
  char text[24];
  snprintf(text, sizeof(text), "%lld", static_cast<long long>(now));
  Storage.ensureDirectoryExists("/.crosspoint");
  if (!Storage.writeFile(LAST_SYNC_PATH, String(text))) LOG_ERR("SYNC", "Cannot write %s", LAST_SYNC_PATH);
}

bool lastSyncText(char* out, const size_t len) {
  if (!Storage.exists(LAST_SYNC_PATH)) return false;
  std::string raw;
  if (!Storage.readFileToString("SYNC", LAST_SYNC_PATH, 32, raw)) return false;
  const long long epoch = strtoll(raw.c_str(), nullptr, 10);
  if (epoch <= 0) return false;

  const time_t when = static_cast<time_t>(epoch);
  struct tm local;
  if (!localtime_r(&when, &local)) return false;
  char text[24];
  if (SETTINGS.clockFormat == 1) {
    // 12-hour clock without the leading zero strftime's %I adds.
    char day[8];
    strftime(day, sizeof(day), "%a", &local);
    const int hour = local.tm_hour % 12 == 0 ? 12 : local.tm_hour % 12;
    snprintf(text, sizeof(text), "%s %d:%02d %s", day, hour, local.tm_min, local.tm_hour < 12 ? "AM" : "PM");
  } else if (strftime(text, sizeof(text), "%a %H:%M", &local) == 0) {
    return false;
  }
  snprintf(out, len, "%s", text);
  return true;
}

bool homeShortcut(std::string& label, std::string& path) {
  std::vector<Item> items;
  if (!loadList(items)) return false;
  for (const auto& item : items) {
    if (item.home.empty() || !library::isLibraryBookFile(item.dest) || !Storage.exists(item.dest.c_str())) continue;
    label = item.home;
    path = item.dest;
    return true;
  }
  return false;
}

bool serverReachable(const Item& item, const int timeoutMs) {
  std::string host;
  uint16_t port = 0;
  // An address this cannot split is left for the download itself to judge.
  if (!splitHostPort(item.url, host, port)) return true;
  WiFiClient probe;
  const bool reachable = probe.connect(host.c_str(), port, timeoutMs) == 1;
  probe.stop();
  return reachable;
}

}  // namespace filesync
