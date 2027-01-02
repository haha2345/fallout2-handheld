// Nintendo Switch platform glue for fallout2-handheld.
//
// The game's file layer (master.dat, critter.dat, mods/, DATA/, fallout2.cfg,
// SAVE.DAT, handheld_meta.ini, ...) is relative to the current working
// directory. On a desktop that is the folder the player launched the game
// from; on Android the app chdir()s into the imported game folder
// (platform/android/paths.cc). On Switch there is no launcher, so the player
// copies the HF 1.6.2D game folder to the SD card and we chdir() into it.

#pragma once

namespace fallout {

// Mounts the SD card (sdmc:) and makes the game folder the working directory.
// The folder is created when missing so the first launch can drop a marker
// file the player can find. Returns true when the game folder is the cwd.
bool switchMountAndEnterGameFolder(const char* gameFolder = "sdmc:/switch/fallout2-handheld");

// Unmounts the SD card. Call right before the process exits; skipping it can
// corrupt the FAT/exFAT volume.
void switchUnmountSd();

} // namespace fallout
