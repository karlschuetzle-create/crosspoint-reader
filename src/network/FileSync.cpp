#include "FileSync.h"

#include <ArduinoJson.h>
#include <HalStorage.h>
#include <LibraryBuilder.h>
#include <Logging.h>
#include <WiFi.h>

#include <cstdlib>

#include "network/HttpDownloader.h"
#include "network/ProtectedPaths.h"

namespace {

constexpr int LIST_VERSION = 1;
constexpr size_t MAX_LIST_BYTES = 4 * 1024;
constexpr size_t MAX_ITEMS = 8;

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

bool download(const Item& item) {
  ensureParentDirectory(item.dest);
  // Staged through "<dest>.part" by the downloader, so a failed transfer
  // never replaces the copy already on the card.
  const auto result = HttpDownloader::downloadToFile(item.url, item.dest);
  if (result != HttpDownloader::OK) {
    LOG_ERR("SYNC", "Download failed for %s (error %d, HTTP %d)", item.dest.c_str(), static_cast<int>(result),
            HttpDownloader::lastStatus());
    return false;
  }
  if (library::isLibraryBookFile(item.dest)) library::markLibraryIndexDirty();
  LOG_INF("SYNC", "Updated %s", item.dest.c_str());
  return true;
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
