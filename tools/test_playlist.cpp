// Host tests for the music card's track list (firmware/src/boards/touch349/gadget/Playlist.cpp).
//
//   g++ -std=c++17 -Wall -Wextra -I firmware/src/boards/touch349/gadget tools/test_playlist.cpp
//       firmware/src/boards/touch349/gadget/Playlist.cpp -o test_playlist
//   ./test_playlist && ./test_playlist nobegin && ./test_playlist beginfail
//
// Prints FAIL lines and exits non-zero when something is wrong; prints "ok" otherwise.

#include "Playlist.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <set>

static int failures = 0;

static void expect(bool cond, const char *name)
{
  if (!cond) {
    printf("FAIL %s\n", name);
    failures++;
  }
}

static bool samePath(int i, const char *path)
{
  const char *p = Playlist_Path(i);
  return p && !strcmp(p, path);
}

static void fill(const char *const *paths, int n)
{
  Playlist_Clear();
  for (int i = 0; i < n; i++) Playlist_Add(paths[i]);
  Playlist_Sort();
}

static uint32_t lcg_state = 12345;
static uint32_t lcg()
{
  lcg_state = lcg_state * 1664525u + 1013904223u;
  return lcg_state;
}

static void testIsAudio()
{
  for (const char *yes : { "a.mp3", "B.MP3", "c.M4a", "d.wav", "e.aac" }) expect(Playlist_IsAudio(yes), "is_audio yes");
  for (const char *no : { "f.flac", "g.ogg", "mp3", ".mp3x", "" }) expect(!Playlist_IsAudio(no), "is_audio no");
}

static void testNaturalOrder()
{
  const char *const in[] = { "/m/10 b.mp3", "/m/2 a.mp3", "/m/1 c.mp3" };
  fill(in, 3);
  expect(Playlist_Count() == 3, "natural_order count");
  expect(samePath(0, "/m/1 c.mp3") && samePath(1, "/m/2 a.mp3") && samePath(2, "/m/10 b.mp3"), "natural_order");
}

static void testCaseInsensitive()
{
  expect(Playlist_Compare("/m/abc.mp3", "/m/ABD.mp3") < 0, "case_insensitive");
  expect(Playlist_Compare("/m/ABD.mp3", "/m/abc.mp3") > 0, "case_insensitive reverse");
}

static void testFoldersGroup()
{
  const char *const in[] = { "/m/B/01.mp3", "/m/A/02.mp3" };
  fill(in, 2);
  expect(samePath(0, "/m/A/02.mp3") && samePath(1, "/m/B/01.mp3"), "folders_group");
}

static void testUtf8()
{
  // UTF-8 lead bytes (0xC3, 0xC5) compare above every ASCII letter, as unsigned bytes.
  const char *const in[] = { "/m/Ölü Şarkı.mp3", "/m/Zebra.mp3", "/m/Café.mp3", "/m/Cafe.mp3" };
  fill(in, 4);
  bool ok = samePath(0, "/m/Cafe.mp3") && samePath(1, "/m/Café.mp3") && samePath(2, "/m/Zebra.mp3") &&
            samePath(3, "/m/Ölü Şarkı.mp3");
  expect(ok, "natural_sort_utf8");
  Playlist_Sort();
  expect(samePath(0, "/m/Cafe.mp3") && samePath(3, "/m/Ölü Şarkı.mp3"), "natural_sort_utf8 stable");
}

static void testFullAndLong()
{
  Playlist_Clear();
  char path[300];
  bool all = true;
  for (int i = 0; i < PLAYLIST_MAX; i++) {
    snprintf(path, sizeof(path), "/music/some folder/track number %d.mp3", i);
    all &= Playlist_Add(path);
  }
  expect(all, "full_and_long all added");
  expect(Playlist_Count() == PLAYLIST_MAX, "full_and_long count");
  expect(!Playlist_Add("/music/one more.mp3"), "full_and_long full");
  Playlist_Clear();
  std::string longPath = "/" + std::string(251, 'x') + ".mp3";  // 256 bytes
  expect(longPath.size() == 256, "full_and_long length");
  expect(!Playlist_Add(longPath.c_str()), "full_and_long too long");
  expect(Playlist_Count() == 0, "full_and_long count unchanged");
  std::string maxPath = "/" + std::string(250, 'x') + ".mp3";  // 255 bytes
  expect(Playlist_Add(maxPath.c_str()), "full_and_long 255 fits");
}

static void testShuffle()
{
  Playlist_Clear();
  char path[64];
  for (int i = 0; i < 50; i++) {
    snprintf(path, sizeof(path), "/m/%02d.mp3", i);
    Playlist_Add(path);
  }
  Playlist_Sort();
  Playlist_Shuffle(true, lcg);
  std::set<std::string> seen;
  bool moved = false;
  for (int i = 0; i < 50; i++) {
    const char *p = Playlist_Path(i);
    if (!p) break;
    seen.insert(p);
    snprintf(path, sizeof(path), "/m/%02d.mp3", i);
    if (strcmp(p, path)) moved = true;
  }
  expect(seen.size() == 50, "shuffle_is_permutation");
  expect(moved, "shuffle moved");
  expect(Playlist_Find("/m/07.mp3") >= 0 && samePath(Playlist_Find("/m/07.mp3"), "/m/07.mp3"), "find after shuffle");
  expect(Playlist_Find("/m/nope.mp3") == -1, "find unknown");
  Playlist_Shuffle(false, lcg);
  bool sorted = true;
  for (int i = 0; i < 50; i++) {
    snprintf(path, sizeof(path), "/m/%02d.mp3", i);
    sorted &= samePath(i, path);
  }
  expect(sorted, "unshuffle restores");
  expect(Playlist_Find("/m/07.mp3") == 7, "find sorted");
  expect(Playlist_Path(50) == nullptr && Playlist_Path(-1) == nullptr, "path out of range");
}

// An allocation that fails part way must hand back what it got, and a later try must still work.
static int allocs = 0, fail_at = 0, released = 0;
static void *flakyAlloc(size_t n) { return ++allocs == fail_at ? nullptr : malloc(n); }
static void countingFree(void *p)
{
  released++;
  free(p);
}

static void testBeginFailure()
{
  allocs = released = 0;
  fail_at = 3;
  expect(!Playlist_Begin(flakyAlloc, countingFree), "begin_failure returns false");
  expect(released == 2, "begin_failure frees the two it got");
  expect(!Playlist_Add("/m/a.mp3"), "begin_failure leaves the list unusable");
  allocs = released = 0;
  fail_at = 0;
  expect(Playlist_Begin(flakyAlloc, countingFree), "begin_failure then works");
  expect(allocs == 3 && released == 0, "begin_failure retry allocates once");
}

int main(int argc, char **argv)
{
  if (argc > 1 && !strcmp(argv[1], "nobegin")) {
    expect(!Playlist_Add("/m/a.mp3"), "before_begin add");
    expect(Playlist_Count() == 0, "before_begin count");
    expect(Playlist_Path(0) == nullptr, "before_begin path");
    expect(Playlist_Find("/m/a.mp3") == -1, "before_begin find");
    Playlist_Sort();
    Playlist_Shuffle(true, lcg);
  } else if (argc > 1 && !strcmp(argv[1], "beginfail")) {
    testBeginFailure();
  } else {
    expect(Playlist_Begin(malloc), "begin");
    testIsAudio();
    testNaturalOrder();
    testCaseInsensitive();
    testFoldersGroup();
    testUtf8();
    testFullAndLong();
    testShuffle();
  }
  if (!failures) printf("ok\n");
  return failures ? 1 : 0;
}
