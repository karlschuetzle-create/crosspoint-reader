#include "SleepDashboard.h"

#include <ArduinoJson.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "fontIds.h"
#include "network/FileSync.h"

namespace {

constexpr int SCHEMA_VERSION = 1;
// The file holds a handful of short strings; anything larger is not ours.
constexpr size_t MAX_FILE_BYTES = 16 * 1024;

constexpr int MARGIN = 22;
constexpr int MAX_TODAY_ROWS = 5;
constexpr int MAX_UPCOMING_ROWS = 3;

#ifndef OMIT_FONTS
constexpr int DATE_FONT = NOTOSANS_18_FONT_ID;
#else
constexpr int DATE_FONT = NOTOSANS_14_FONT_ID;
#endif
constexpr int LABEL_FONT = UI_10_FONT_ID;
constexpr int BODY_FONT = UI_12_FONT_ID;
constexpr int META_FONT = UI_10_FONT_ID;
constexpr int FOOTER_FONT = SMALL_FONT_ID;

const char* text(JsonVariantConst value) {
  const char* s = value.as<const char*>();
  return s ? s : "";
}

bool load(JsonDocument& doc) {
  if (!Storage.exists(SleepDashboard::DATA_PATH)) return false;

  std::string raw;
  if (!Storage.readFileToString("DASH", SleepDashboard::DATA_PATH, MAX_FILE_BYTES, raw)) {
    LOG_ERR("DASH", "Cannot read %s (empty or over %u bytes)", SleepDashboard::DATA_PATH,
            static_cast<unsigned>(MAX_FILE_BYTES));
    return false;
  }
  // Windows tools like to prepend a UTF-8 byte order mark.
  if (raw.size() >= 3 && raw.compare(0, 3, "\xEF\xBB\xBF") == 0) raw.erase(0, 3);

  const DeserializationError error = deserializeJson(doc, raw);
  if (error) {
    LOG_ERR("DASH", "Invalid JSON in %s: %s", SleepDashboard::DATA_PATH, error.c_str());
    return false;
  }
  if (!doc.is<JsonObjectConst>() || doc["v"].as<int>() != SCHEMA_VERSION) {
    LOG_ERR("DASH", "Unsupported dashboard version in %s", SleepDashboard::DATA_PATH);
    return false;
  }
  return true;
}

}  // namespace

bool SleepDashboard::draw(GfxRenderer& renderer) {
  JsonDocument doc;
  if (!load(doc)) return false;

  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  const int contentW = width - 2 * MARGIN;
  const int timeW = width / 4;
  const int bodyX = MARGIN + timeW;
  const int bodyW = width - MARGIN - bodyX;

  const int labelH = renderer.getLineHeight(LABEL_FONT);
  const int bodyH = renderer.getLineHeight(BODY_FONT);
  const int metaH = renderer.getLineHeight(META_FONT);
  const int footerTextH = renderer.getLineHeight(FOOTER_FONT);
  // Puts a LABEL_FONT string on the same baseline as BODY_FONT text beside it.
  const int labelDrop = renderer.getFontAscenderSize(BODY_FONT) - renderer.getFontAscenderSize(LABEL_FONT);

  const auto bold = EpdFontFamily::BOLD;
  const auto fit = [&renderer](const int fontId, const char* s, const int maxWidth,
                               const EpdFontFamily::Style style = EpdFontFamily::REGULAR) {
    return renderer.truncatedText(fontId, s, maxWidth, style);
  };
  // Section heading with a rule under it; returns the y of the first row.
  const auto section = [&](const char* label, const int top) {
    renderer.drawText(LABEL_FONT, MARGIN, top, fit(LABEL_FONT, label, contentW, bold).c_str(), true, bold);
    const int ruleY = top + labelH + 2;
    renderer.fillRect(MARGIN, ruleY, contentW, 2);
    return ruleY + 9;
  };
  const int sectionH = labelH + 11;

  renderer.clearScreen();

  // --- Header band: weekday and date on the left; on the right a short badge
  // and, under it, when the reader last fetched its files itself (File
  // Transfer > Sync or scheduled sync; absent until a first sync is recorded) ---
  const int headerH = 8 + labelH + renderer.getLineHeight(DATE_FONT) + 4;
  renderer.fillRect(0, 0, width, headerH);
  const std::string badge = fit(META_FONT, text(doc["badge"]), contentW / 2);
  const int badgeW = badge.empty() ? 0 : renderer.getTextWidth(META_FONT, badge.c_str());
  renderer.drawText(META_FONT, width - MARGIN - badgeW, 8, badge.c_str(), false);
  renderer.drawText(LABEL_FONT, MARGIN, 8, fit(LABEL_FONT, text(doc["day"]), contentW - badgeW - 12, bold).c_str(),
                    false, bold);
  char synced[48] = "";
  char syncedWhen[24];
  if (filesync::lastSyncText(syncedWhen, sizeof(syncedWhen))) {
    snprintf(synced, sizeof(synced), tr(STR_FILE_SYNC_LAST), syncedWhen);
  }
  const int syncedW = synced[0] ? renderer.getTextWidth(FOOTER_FONT, synced) : 0;
  const int dateY = 8 + labelH - 4;
  if (syncedW > 0) {
    // On the date's baseline.
    const int syncedY = dateY + renderer.getFontAscenderSize(DATE_FONT) - renderer.getFontAscenderSize(FOOTER_FONT);
    renderer.drawText(FOOTER_FONT, width - MARGIN - syncedW, syncedY, synced, false);
  }
  const int dateW = contentW - (syncedW > 0 ? syncedW + 14 : 0);
  renderer.drawText(DATE_FONT, MARGIN, dateY, fit(DATE_FONT, text(doc["date"]), dateW, bold).c_str(), false, bold);

  // --- Footer band ---
  const int footerH = footerTextH + 10;
  renderer.fillRect(0, height - footerH, width, footerH);
  renderer.drawText(FOOTER_FONT, MARGIN, height - footerH + 5, fit(FOOTER_FONT, text(doc["footer"]), contentW).c_str(),
                    false);
  const int bottom = height - footerH - 6;

  // "Coming up" sits at a fixed height above the footer; "Needs you" fills
  // whatever is left between it and "Today".
  const JsonArrayConst upcoming = doc["upcoming"].as<JsonArrayConst>();
  const int upcomingCount = std::min<int>(static_cast<int>(upcoming.size()), MAX_UPCOMING_ROWS);
  const int upcomingRowH = bodyH + 2;
  const int upcomingH = upcomingCount > 0 ? sectionH + upcomingRowH * upcomingCount + 4 : 0;
  const int needsBottom = bottom - upcomingH;
  // Room kept for the "Needs you" heading plus one item.
  const int needsMinH = sectionH + bodyH + metaH + 8;

  char line[48];
  int y = headerH + 12;

  // --- Today ---
  y = section("TODAY", y);
  const JsonArrayConst today = doc["today"].as<JsonArrayConst>();
  const int todayCount = static_cast<int>(today.size());
  if (todayCount == 0) {
    renderer.drawText(BODY_FONT, MARGIN, y, "Nothing scheduled");
    y += bodyH + 6;
  }
  int todayShown = 0;
  for (JsonVariantConst row : today) {
    if (todayShown >= MAX_TODAY_ROWS) break;
    const auto lines = renderer.wrappedText(BODY_FONT, text(row["text"]), bodyW, 2);
    const int rowH = std::max<int>(1, static_cast<int>(lines.size())) * bodyH;
    if (y + rowH + metaH + 10 > needsBottom - needsMinH) break;
    renderer.drawText(LABEL_FONT, MARGIN, y + labelDrop, fit(LABEL_FONT, text(row["when"]), timeW - 8, bold).c_str(),
                      true, bold);
    int lineY = y;
    for (const auto& wrapped : lines) {
      renderer.drawText(BODY_FONT, bodyX, lineY, wrapped.c_str());
      lineY += bodyH;
    }
    y += rowH + 5;
    todayShown++;
  }
  if (todayCount > todayShown) {
    snprintf(line, sizeof(line), "+ %d more", todayCount - todayShown);
    renderer.drawText(META_FONT, bodyX, y, line);
    y += metaH + 4;
  }
  y += 6;

  // --- Needs you ---
  const JsonArrayConst needs = doc["needs"].as<JsonArrayConst>();
  const int needsListed = static_cast<int>(needs.size());
  // The file may list fewer items than exist; needsTotal carries the real count.
  const int needsTotal = std::max<int>(doc["needsTotal"] | needsListed, needsListed);
  snprintf(line, sizeof(line), "NEEDS YOU (%d)", needsTotal);
  y = section(line, y);
  if (needsTotal == 0) {
    for (const auto& wrapped :
         renderer.wrappedText(BODY_FONT, "Nothing overdue, due today or high priority", contentW, 2)) {
      renderer.drawText(BODY_FONT, MARGIN, y, wrapped.c_str());
      y += bodyH;
    }
  }
  int needsShown = 0;
  for (JsonVariantConst item : needs) {
    // Keep one line free for "+ N more" while items remain after this one.
    const int fixed = metaH + 8 + (needsTotal - needsShown - 1 > 0 ? metaH + 2 : 0);
    // Prefer a two-line title; use one line when that is all the space left.
    int titleLines = 2;
    if (y + 2 * bodyH + fixed > needsBottom) titleLines = 1;
    if (y + titleLines * bodyH + fixed > needsBottom) break;
    for (const auto& wrapped : renderer.wrappedText(BODY_FONT, text(item["title"]), contentW, titleLines, bold)) {
      renderer.drawText(BODY_FONT, MARGIN, y, wrapped.c_str(), true, bold);
      y += bodyH;
    }
    renderer.drawText(META_FONT, MARGIN, y, fit(META_FONT, text(item["meta"]), contentW).c_str());
    y += metaH + 8;
    needsShown++;
  }
  if (needsTotal > needsShown && y + metaH <= needsBottom) {
    snprintf(line, sizeof(line), "+ %d more in the digest", needsTotal - needsShown);
    renderer.drawText(META_FONT, MARGIN, y, line);
  }

  // --- Coming up ---
  if (upcomingCount > 0) {
    y = section("COMING UP", bottom - upcomingH + 2);
    int shown = 0;
    for (JsonVariantConst row : upcoming) {
      if (shown >= upcomingCount) break;
      renderer.drawText(LABEL_FONT, MARGIN, y + labelDrop,
                        fit(LABEL_FONT, text(row["when"]), timeW - 8, bold).c_str(), true, bold);
      renderer.drawText(BODY_FONT, bodyX, y, fit(BODY_FONT, text(row["text"]), bodyW).c_str());
      y += upcomingRowH;
      shown++;
    }
  }

  return true;
}
