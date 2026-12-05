#pragma once

class GfxRenderer;

// "Dashboard" sleep screen: a day-at-a-glance page drawn from a small JSON
// file on the SD card (see docs/sleep-dashboard.md for the format).
namespace SleepDashboard {

// SD card path of the dashboard data file.
inline constexpr char DATA_PATH[] = "/dashboard.json";

// Draws the dashboard into the framebuffer (portrait, black on white).
// Returns false, leaving the framebuffer untouched, when the data file is
// missing, too large, not valid JSON or not a supported version, so the
// caller can fall back to another sleep screen. The caller pushes the frame.
bool draw(GfxRenderer& renderer);

}  // namespace SleepDashboard
