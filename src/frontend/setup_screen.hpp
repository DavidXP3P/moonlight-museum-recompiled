// First start without a ROM: a screen that asks for the player's Kaze no Klonoa ROM and, if they
// have one, a translation patch.  Files are dropped on the window or picked in the system's file
// dialog (zenity or kdialog on Linux, the common dialog on Windows, AppleScript on macOS).
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace mmr {

class Sdl2Platform;

struct SetupChoice {
    bool done = false;                   // false: the player closed the window
    std::filesystem::path rom, patch;    // patch empty: play in Japanese
};

// `problem` is shown at the top when the ROM given before could not be used.
SetupChoice run_setup(Sdl2Platform& platform, const std::string& problem, bool swap);

// A file picked in the system's dialog; empty when cancelled or when there is no dialog.
std::filesystem::path browse_for_file(const std::string& title, const std::string& filter_name,
                                      const std::vector<std::string>& extensions);

}  // namespace mmr
