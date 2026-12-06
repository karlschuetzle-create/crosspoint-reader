#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The list of files the reader fetches itself, shared by File Transfer > Sync
// and by scheduled sync. See docs/file-sync.md for the list format.
namespace filesync {

// SD card path of the list of files to fetch.
inline constexpr char LIST_PATH[] = "/sync.json";

struct Item {
  std::string url;
  std::string dest;
  // Optional "home" label: shows the file as a shortcut on the home screen.
  std::string home;
};

enum class Outcome { Failed, Unchanged, Updated };

// Reads LIST_PATH into `items` (cleared first), dropping unusable entries.
// Returns false when the file is missing, invalid or lists nothing usable.
bool loadList(std::vector<Item>& items);

// Downloads one entry over the current Wi-Fi connection and replaces the copy
// on the card. A failed transfer leaves the existing copy untouched. When the
// content differs from the copy it replaced, a book's cache (layout, cover,
// reading position) is cleared so the new file opens fresh; an identical
// download keeps it, so fetching the same book again does not lose the page.
Outcome download(const Item& item);

// True when the entry's server accepts a TCP connection within timeoutMs.
// A cheap check before download(), whose own timeouts are sized for slow
// catalog servers and would keep a headless caller awake for a minute.
bool serverReachable(const Item& item, int timeoutMs);

// Content hash of a file, 0 when it is missing or unreadable.
uint32_t fingerprint(const std::string& path);

// Notes the current time as the last sync in which every file arrived.
// Nothing is written while the clock is not trustworthy.
void recordSync();

// Formats the last recorded sync in local time, e.g. "Sat 4:08 PM" (or
// "Sat 16:08", following the clock format setting). False when none is known.
bool lastSyncText(char* out, size_t len);

// The first list entry that carries a "home" label and whose file is a book
// on the card: the home screen offers it as a shortcut.
bool homeShortcut(std::string& label, std::string& path);

}  // namespace filesync
