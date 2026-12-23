#pragma once

// The music card's track list: paths in one pool, sorted the way people number their files (2 before 10, case
// ignored), with an optional shuffled play order. Plain C++ with no Arduino headers, so tools/test_playlist.cpp
// runs it on a PC. Not thread-safe: the radio task owns it.

#include <stdlib.h>
#include <stddef.h>
#include <stdint.h>

static constexpr int PLAYLIST_MAX = 2000;
static constexpr size_t PLAYLIST_POOL = 256 * 1024;

// Allocates the path pool and the index arrays once (ps_malloc on the board, so they sit in PSRAM). False if an
// allocation fails, with what it got handed back to release; until it succeeds every other call is a no-op or
// returns 0, -1 or nullptr.
bool Playlist_Begin(void *(*alloc)(size_t), void (*release)(void *) = free);

bool Playlist_IsAudio(const char *name);           // .mp3 .aac .m4a .wav, any case
int Playlist_Compare(const char *a, const char *b);  // <0, 0, >0: digit runs by value, ASCII letters case-blind

void Playlist_Clear();
bool Playlist_Add(const char *path);  // false when full or the path is over 255 bytes
void Playlist_Sort();                 // sorted order, which is also the play order until shuffled
// on: a random play order (Fisher-Yates with rnd); off: the sorted order. Indices change: find the current track
// again with Playlist_Find.
void Playlist_Shuffle(bool on, uint32_t (*rnd)());

int Playlist_Count();
const char *Playlist_Path(int i);    // the i-th track in play order, nullptr if out of range
int Playlist_Find(const char *path);  // play-order index, -1 if not in the list
