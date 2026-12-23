#ifdef BOARD_TOUCH349

#include "SdCard.h"
#include "Playlist.h"
#include <SD_MMC.h>
#include <esp_heap_caps.h>

#define SD_CLK_PIN 41
#define SD_CMD_PIN 39
#define SD_D0_PIN 40
#define SD_D3_PIN 38       // card D3: high keeps the card in SD mode, not SPI
#define SD_FREQ_KHZ 20000  // SDMMC default speed. 40000 played a 1 h soak cleanly on one card (2026-12-12), but
                           // music needs ~40 KB/s of the ~2 MB/s 20 MHz gives: not worth the margin on other cards
#define SCAN_DEPTH 3       // folders below the root that are still scanned

static bool mounted = false;
#ifdef PHOSPHOR_TEST_COMMANDS
static char root_override[64] = "";  // SdCard_SetRoot
#endif
static const char *root = "/music";

static void scanDir(const char *path, int depth, void (*pump)(), int &entries)
{
  File dir = SD_MMC.open(path);
  if (!dir || !dir.isDirectory()) return;
  for (;;) {
    bool is_dir = false;
    String name = dir.getNextFileName(&is_dir);  // the path under the mount, without opening the file
    if (!name.length()) break;
    if (pump && ++entries % 16 == 0) pump();
    int slash = name.lastIndexOf('/');
    if (name[slash + 1] == '.') continue;  // hidden files and macOS "._" companions
    if (is_dir) {
      if (depth < SCAN_DEPTH) scanDir(name.c_str(), depth + 1, pump, entries);
    } else if (Playlist_IsAudio(name.c_str())) {
      Playlist_Add(name.c_str());  // false when full or the path is too long: skipped
    }
  }
  dir.close();
}

CardStatus SdCard_Load(void (*pump)())
{
  if (!Playlist_Begin(ps_malloc)) {
    Serial.println("card: no PSRAM for the track list");
    return CardStatus::NoCard;
  }
  Playlist_Clear();
  SdCard_Unmount();  // a fresh mount each time: the card may have been swapped
  pinMode(SD_D3_PIN, INPUT_PULLUP);
  // The S3's default SDMMC pins are the octal PSRAM's: begin() without setPins would reboot in a loop.
  if (!SD_MMC.setPins(SD_CLK_PIN, SD_CMD_PIN, SD_D0_PIN) ||
      !SD_MMC.begin("/sdcard", true /* 1-bit */, false /* never format */, SD_FREQ_KHZ, 5)) {
    Serial.println("card: no card (or not FAT32)");
    SD_MMC.end();
    return CardStatus::NoCard;
  }
  mounted = true;
  root = SD_MMC.exists("/music") ? "/music" : "/";
#ifdef PHOSPHOR_TEST_COMMANDS
  if (root_override[0]) root = root_override;
#endif
  uint32_t t0 = millis();
  int entries = 0;
  scanDir(root, 0, pump, entries);
  Playlist_Sort();
  Serial.printf("card: %llu MB, %d tracks under %s (%d entries, %lu ms), internal free=%u\n",
                SD_MMC.cardSize() / (1024 * 1024), Playlist_Count(), root, entries, (unsigned long)(millis() - t0),
                heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  return Playlist_Count() ? CardStatus::Ready : CardStatus::Empty;
}

void SdCard_Unmount()
{
  if (!mounted) return;
  SD_MMC.end();
  mounted = false;
}

bool SdCard_Exists(const char *path) { return mounted && SD_MMC.exists(path); }

bool SdCard_Present()
{
  if (!mounted || SD_MMC.cardType() == CARD_NONE) return false;  // readRAW needs a mounted drive
  alignas(4) uint8_t sector[512];
  return SD_MMC.readRAW(sector, 0);
}

const char *SdCard_Root() { return root; }

#ifdef PHOSPHOR_TEST_COMMANDS
void SdCard_SetRoot(const char *dir)
{
  if (dir) strlcpy(root_override, dir, sizeof(root_override));
  else root_override[0] = 0;
}
#endif

#endif
