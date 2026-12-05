#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "activities/Activity.h"

// File Transfer > Sync. Joins Wi-Fi (reusing the normal Wi-Fi selection flow,
// which auto-connects to a saved network), downloads every file listed in
// /sync.json to the SD card, shows what happened, and takes Wi-Fi down again
// when the screen is left. See docs/file-sync.md for the list format.
class FileSyncActivity final : public Activity {
 public:
  // SD card path of the list of files to fetch.
  static constexpr char LIST_PATH[] = "/sync.json";

  explicit FileSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("FileSync", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  bool skipLoopDelay() override { return true; }
  bool preventAutoSleep() override { return state == SYNCING; }
  void render(RenderLock&&) override;

 private:
  enum State { SYNCING, DONE, NO_LIST, NO_WIFI };
  enum class ItemStatus { Pending, Active, Ok, Failed };
  struct Item {
    std::string url;
    std::string dest;
    ItemStatus status = ItemStatus::Pending;
  };

  State state = SYNCING;
  std::vector<Item> items;
  bool shouldTearDownWifiOnExit = false;

  bool loadList();
  void runSync();
  void launchWifiSelection();
  void onWifiSelectionComplete(bool connected);
};
