#pragma once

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
};

// Reads LIST_PATH into `items` (cleared first), dropping unusable entries.
// Returns false when the file is missing, invalid or lists nothing usable.
bool loadList(std::vector<Item>& items);

// Downloads one entry over the current Wi-Fi connection and replaces the copy
// on the card. A failed transfer leaves the existing copy untouched.
bool download(const Item& item);

// True when the entry's server accepts a TCP connection within timeoutMs.
// A cheap check before download(), whose own timeouts are sized for slow
// catalog servers and would keep a headless caller awake for a minute.
bool serverReachable(const Item& item, int timeoutMs);

}  // namespace filesync
