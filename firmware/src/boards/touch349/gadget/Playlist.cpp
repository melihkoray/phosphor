#include "Playlist.h"

#include <string.h>
#include <algorithm>

static char *pool = nullptr;        // the paths, each with its terminating zero
static uint32_t *offset = nullptr;  // offset[i]: track i (sorted) in the pool
static uint16_t *order = nullptr;   // order[n]: the sorted index of the n-th track to play
static size_t used = 0;
static int count = 0;

bool Playlist_Begin(void *(*alloc)(size_t), void (*release)(void *))
{
  if (pool) return true;
  char *p = (char *)alloc(PLAYLIST_POOL);
  uint32_t *o = (uint32_t *)alloc(PLAYLIST_MAX * sizeof(uint32_t));
  uint16_t *r = (uint16_t *)alloc(PLAYLIST_MAX * sizeof(uint16_t));
  if (!p || !o || !r) {  // each try would otherwise keep what it got
    if (p) release(p);
    if (o) release(o);
    if (r) release(r);
    return false;
  }
  pool = p;
  offset = o;
  order = r;
  return true;
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c; }
static bool digit(char c) { return c >= '0' && c <= '9'; }

bool Playlist_IsAudio(const char *name)
{
  const char *dot = strrchr(name, '.');
  if (!dot || dot == name) return false;
  static const char *const EXT[] = { ".mp3", ".aac", ".m4a", ".wav" };
  for (const char *e : EXT) {
    size_t i = 0;
    while (e[i] && lower(dot[i]) == e[i]) i++;
    if (!e[i] && !dot[i]) return true;
  }
  return false;
}

int Playlist_Compare(const char *a, const char *b)
{
  while (*a && *b) {
    if (digit(*a) && digit(*b)) {
      // compare the numbers: skip leading zeros, then the longer run is larger, then digit by digit
      while (*a == '0' && digit(a[1])) a++;
      while (*b == '0' && digit(b[1])) b++;
      const char *ea = a, *eb = b;
      while (digit(*ea)) ea++;
      while (digit(*eb)) eb++;
      if (ea - a != eb - b) return (ea - a) < (eb - b) ? -1 : 1;
      for (; a < ea; a++, b++) {
        if (*a != *b) return *a < *b ? -1 : 1;
      }
      continue;
    }
    unsigned char ca = (unsigned char)lower(*a), cb = (unsigned char)lower(*b);
    if (ca != cb) return ca < cb ? -1 : 1;
    a++;
    b++;
  }
  return *a ? 1 : *b ? -1 : 0;
}

void Playlist_Clear()
{
  used = 0;
  count = 0;
}

bool Playlist_Add(const char *path)
{
  if (!pool || count >= PLAYLIST_MAX) return false;
  size_t len = strlen(path);
  if (len > 255 || used + len + 1 > PLAYLIST_POOL) return false;
  memcpy(pool + used, path, len + 1);
  offset[count] = used;
  order[count] = count;
  used += len + 1;
  count++;
  return true;
}

void Playlist_Sort()
{
  if (!pool) return;
  std::sort(offset, offset + count, [](uint32_t x, uint32_t y) { return Playlist_Compare(pool + x, pool + y) < 0; });
  for (int i = 0; i < count; i++) order[i] = i;
}

void Playlist_Shuffle(bool on, uint32_t (*rnd)())
{
  if (!pool) return;
  for (int i = 0; i < count; i++) order[i] = i;
  if (!on) return;
  for (int i = count - 1; i > 0; i--) {
    int j = rnd() % (uint32_t)(i + 1);
    std::swap(order[i], order[j]);
  }
}

int Playlist_Count() { return pool ? count : 0; }

const char *Playlist_Path(int i)
{
  if (!pool || i < 0 || i >= count) return nullptr;
  return pool + offset[order[i]];
}

int Playlist_Find(const char *path)
{
  if (!pool) return -1;
  for (int i = 0; i < count; i++) {
    if (!strcmp(pool + offset[order[i]], path)) return i;
  }
  return -1;
}
