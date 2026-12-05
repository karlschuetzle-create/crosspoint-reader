#include "FileSyncActivity.h"

#include <ArduinoJson.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <LibraryBuilder.h>
#include <Logging.h>
#include <WiFi.h>

#include <algorithm>
#include <cstdio>

#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/HttpDownloader.h"
#include "network/ProtectedPaths.h"

namespace {

constexpr int LIST_VERSION = 1;
constexpr size_t MAX_LIST_BYTES = 4 * 1024;
constexpr size_t MAX_ITEMS = 8;

bool isHttpUrl(const std::string& url) { return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0; }

// "/Books/Daily Digest.epub" -> "Daily Digest.epub"
const char* fileName(const std::string& path) {
  const size_t slash = path.rfind('/');
  return path.c_str() + (slash == std::string::npos ? 0 : slash + 1);
}

void ensureParentDirectory(const std::string& path) {
  const size_t slash = path.rfind('/');
  if (slash == std::string::npos || slash == 0) return;
  Storage.ensureDirectoryExists(path.substr(0, slash).c_str());
}

}  // namespace

bool FileSyncActivity::loadList() {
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

void FileSyncActivity::onEnter() {
  Activity::onEnter();

  if (!loadList()) {
    state = NO_LIST;
    requestUpdate();
    return;
  }
  state = SYNCING;

  if (WiFi.status() == WL_CONNECTED) {
    requestUpdate();
    return;
  }

  shouldTearDownWifiOnExit = true;
  launchWifiSelection();
}

void FileSyncActivity::onExit() {
  Activity::onExit();

  // Same teardown as the other Wi-Fi screens: drop the connection and reboot
  // silently to Home to give the Wi-Fi stack's memory back.
  if (shouldTearDownWifiOnExit && WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
    silentRestart();
  }
}

void FileSyncActivity::launchWifiSelection() {
  WiFi.mode(WIFI_STA);
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) { onWifiSelectionComplete(!result.isCancelled); });
}

void FileSyncActivity::onWifiSelectionComplete(const bool connected) {
  if (!connected) {
    LOG_INF("SYNC", "Wi-Fi selection cancelled");
    finish();
    return;
  }
  state = SYNCING;
  requestUpdate();
}

void FileSyncActivity::runSync() {
  if (WiFi.status() != WL_CONNECTED) {
    state = NO_WIFI;
    requestUpdate();
    return;
  }

  for (auto& item : items) {
    item.status = ItemStatus::Active;
    requestUpdateAndWait();

    ensureParentDirectory(item.dest);
    // Staged through "<dest>.part" by the downloader, so a failed transfer
    // never replaces the copy already on the card.
    const auto result = HttpDownloader::downloadToFile(item.url, item.dest);
    if (result == HttpDownloader::OK) {
      item.status = ItemStatus::Ok;
      if (library::isLibraryBookFile(item.dest)) library::markLibraryIndexDirty();
      LOG_INF("SYNC", "Updated %s", item.dest.c_str());
    } else {
      item.status = ItemStatus::Failed;
      LOG_ERR("SYNC", "Download failed for %s (error %d, HTTP %d)", item.dest.c_str(), static_cast<int>(result),
              HttpDownloader::lastStatus());
    }
  }

  state = DONE;
  requestUpdate();
}

void FileSyncActivity::loop() {
  if (state == SYNCING) {
    // Draw the list first, then run the (blocking) downloads.
    requestUpdateAndWait();
    runSync();
    return;
  }

  int x = 0;
  int y = 0;
  if (mappedInput.wasPressed(MappedInputManager::Button::Back) || mappedInput.wasScreenTapped(x, y)) {
    finish();
  }
}

void FileSyncActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();
  const int side = metrics.contentSidePadding;
  const int contentW = pageWidth - 2 * side;

  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, tr(STR_FILE_SYNC));

  const int midY = pageHeight / 2;

  if (state == NO_LIST) {
    renderer.drawCenteredText(UI_12_FONT_ID, midY - 20, tr(STR_FILE_SYNC_NO_LIST), true, EpdFontFamily::BOLD);
    renderer.drawCenteredText(UI_10_FONT_ID, midY + 10, tr(STR_FILE_SYNC_NO_LIST_HINT));
  } else if (state == NO_WIFI) {
    renderer.drawCenteredText(UI_12_FONT_ID, midY - 20, tr(STR_CLOCK_SYNC_NO_WIFI), true, EpdFontFamily::BOLD);
    renderer.drawCenteredText(UI_10_FONT_ID, midY + 10, tr(STR_CLOCK_SYNC_NO_WIFI_HINT));
  } else {
    // One row per file: name on the left, status on the right.
    const int rowH = renderer.getLineHeight(UI_12_FONT_ID) + 12;
    int y = metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing + 10;
    int okCount = 0;
    for (const auto& item : items) {
      const char* status = "";
      switch (item.status) {
        case ItemStatus::Active:
          status = tr(STR_DOWNLOADING);
          break;
        case ItemStatus::Ok:
          status = tr(STR_DONE);
          okCount++;
          break;
        case ItemStatus::Failed:
          status = tr(STR_FAILED_LOWER);
          break;
        case ItemStatus::Pending:
          break;
      }
      const int statusW = *status ? renderer.getTextWidth(UI_10_FONT_ID, status, EpdFontFamily::BOLD) : 0;
      renderer.drawText(UI_12_FONT_ID, side, y,
                        renderer.truncatedText(UI_12_FONT_ID, fileName(item.dest), contentW - statusW - 16).c_str());
      renderer.drawText(UI_10_FONT_ID, pageWidth - side - statusW, y + 4, status, true, EpdFontFamily::BOLD);
      y += rowH;
    }

    if (state == DONE) {
      char summary[64];
      snprintf(summary, sizeof(summary), tr(STR_FILE_SYNC_SUMMARY), okCount, static_cast<int>(items.size()));
      renderer.drawCenteredText(UI_12_FONT_ID, y + 16, summary, true, EpdFontFamily::BOLD);
      if (okCount < static_cast<int>(items.size())) {
        renderer.drawCenteredText(UI_10_FONT_ID, y + 16 + rowH, tr(STR_FILE_SYNC_FAIL_HINT));
      }
    }
  }

  if (state != SYNCING) {
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }

  renderer.displayBuffer();
}
