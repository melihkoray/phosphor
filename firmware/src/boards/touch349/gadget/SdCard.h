#pragma once

// The microSD card on the 3.49 board: TF slot wired for 1-bit SDMMC (CLK 41, CMD 39, D0 40, D3 38), always powered,
// no card-detect line. Mounting and scanning fill the Playlist with the playable files under /music (or the whole
// card when it has no /music folder). Call only from the radio task: it is the one task that reads the card.

#include <Arduino.h>

enum class CardStatus : uint8_t { Unknown, NoCard, Empty, Ready };

// (Re)mounts the card, scans it and sorts the list. pump runs every 16 directory entries, so a stream keeps playing
// during a long scan. Returns the card's status.
CardStatus SdCard_Load(void (*pump)());
void SdCard_Unmount();
bool SdCard_Exists(const char *path);
bool SdCard_Present();                 // the mounted card still answers (reads a sector, not the file system's cache)
const char *SdCard_Root();             // the folder the last load scanned, "/music" or "/"
#ifdef PHOSPHOR_TEST_COMMANDS
void SdCard_SetRoot(const char *dir);  // tests: scan this folder instead; nullptr = the default
#endif
