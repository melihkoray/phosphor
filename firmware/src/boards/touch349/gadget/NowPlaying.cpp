#ifdef BOARD_TOUCH349
#include "NowPlaying.h"
#include "Vfd.h"
#include <NimBLEDevice.h>
#include <atomic>

namespace {
using namespace vfd;
using Characteristic = NimBLERemoteCharacteristic;
constexpr uint16_t offline = BLE_HS_CONN_HANDLE_NONE;
std::atomic<uint16_t> peer{offline};
std::atomic<bool> encrypted{false}, failed{false};
QueueHandle_t commands;
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
struct Media {
  char title[196], artist[196], player[196];
  bool playing, ready;
  uint8_t supported;
};
Media media{};

class Phone : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*, NimBLEConnInfo &info) override {
    peer = info.getConnHandle();
    NimBLEDevice::startSecurity(info.getConnHandle());
  }
  void onAuthenticationComplete(NimBLEConnInfo &info) override {
    encrypted = info.isEncrypted();
    if (!encrypted) NimBLEDevice::getServer()->disconnect(info);
  }
  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) override {
    encrypted = false;
    peer = offline;
  }
};
Phone phone;

void update(Characteristic*, uint8_t *data, size_t n, bool)
{
  if (n < 3) return;
  portENTER_CRITICAL(&lock);
  if (data[0] == 0 && data[1] == 1) media.playing = n > 3 && data[3] == '1';
  if ((data[0] == 0 && data[1] == 0) || (data[0] == 2 && (data[1] == 0 || data[1] == 2))) {
    char *dest = data[0] == 0 ? media.player : data[1] == 0 ? media.artist : media.title;
    size_t len = std::min(n - 3, sizeof(media.title) - 1);
    memcpy(dest, data + 3, len);
    dest[len] = 0;
  }
  portEXIT_CRITICAL(&lock);
}

void capabilities(Characteristic*, uint8_t *data, size_t n, bool)
{
  uint8_t mask = 0;
  for (size_t i = 0; i < n; ++i) if (data[i] < 7) mask |= 1 << data[i];
  portENTER_CRITICAL(&lock);
  media.supported = mask;
  portEXIT_CRITICAL(&lock);
}

// The iPhone is the BLE central but hosts the AMS GATT service.
// Keep discovery and acknowledged writes off the display and NimBLE tasks.
Characteristic *subscribe(NimBLEClient *client)
{
  auto service = client->getService(NimBLEUUID("89D3502B-0F36-433A-8EF4-C502AD55F8DC"));
  if (!service) return nullptr;
  auto remote = service->getCharacteristic(NimBLEUUID("9B3C81D8-57B1-4A8A-B8DF-0E56F7CA51C2"));
  auto entity = service->getCharacteristic(NimBLEUUID("2F7CABCE-808D-411F-9A0C-BB92BA96C102"));
  const uint8_t player[] = {0, 0, 1}, track[] = {2, 0, 2};
  if (!remote || !entity || !remote->subscribe(true, capabilities, true) ||
      !entity->subscribe(true, update, true) ||
      !entity->writeValue(player, sizeof player, true) ||
      !entity->writeValue(track, sizeof track, true)) return nullptr;
  return remote;
}

void worker(void*)
{
  if (!NimBLEDevice::init("Phosphor")) { failed = true; vTaskDelete(nullptr); return; }
  NimBLEDevice::setSecurityAuth(true, false, true);
  auto server = NimBLEDevice::createServer();
  server->setCallbacks(&phone, false);
  server->advertiseOnDisconnect(false);
  auto adv = server->getAdvertising();
  NimBLEAdvertisementData ad, scan;
  ad.setFlags(0x06);
  // 128-bit service solicitation, AMS UUID in Bluetooth byte order.
  const uint8_t solicitation[] = {17, 0x15, 0xdc,0xf8,0x55,0xad,0x02,0xc5,0xf4,0x8e,
                                 0x3a,0x43,0x36,0x0f,0x2b,0x50,0xd3,0x89};
  ad.addData(solicitation, sizeof solicitation);
  scan.setName("Phosphor");
  adv->enableScanResponse(true);
  adv->setAdvertisementData(ad);
  adv->setScanResponseData(scan);
  for (;;) {
    adv->start();
    while (peer == offline) delay(100);
    uint32_t start = millis();
    while (peer != offline && !encrypted && millis() - start < 45000) delay(100);
    auto client = encrypted ? server->getClient(peer.load()) : nullptr;
    Characteristic *remote = nullptr;
    while (client && encrypted && !remote) {
      remote = subscribe(client);
      if (!remote) delay(2500);
    }
    portENTER_CRITICAL(&lock);
    media.ready = remote && encrypted;
    portEXIT_CRITICAL(&lock);
    while (remote && encrypted) {
      uint8_t cmd;
      if (xQueueReceive(commands, &cmd, pdMS_TO_TICKS(100)) && encrypted &&
          !remote->writeValue(&cmd, 1, true)) break;
    }
    if (peer != offline) server->disconnect(peer.load());
    while (peer != offline) delay(100);
    portENTER_CRITICAL(&lock);
    media = {};
    portEXIT_CRITICAL(&lock);
    xQueueReset(commands);
  }
}

void line(const char *s, int y, int pitch, Ink ink)
{
  int w = textWidth(s, pitch);
  int x = (W - w) / 2;
  if (w > 600) {
    int travel = w - 600;
    int pos = (millis() / 35) % (2 * travel + 100);
    x = 20 - constrain(abs(pos - travel - 50) - 25, 0, travel);
  }
  clip(18, 0, 622, H);
  text(s, x, y, pitch, ink);
  noClip();
}
}

void NowPlaying_Command(uint8_t cmd)
{
  portENTER_CRITICAL(&lock);
  bool enabled = media.ready && (media.supported & (1 << cmd));
  portEXIT_CRITICAL(&lock);
  if (enabled) xQueueSend(commands, &cmd, 0);
}

void NowPlaying_Draw()
{
  using namespace vfd;
  static TaskHandle_t task;
  if (!task) {
    if (!commands) commands = xQueueCreate(6, sizeof(uint8_t));
    if (commands) xTaskCreate(worker, "ams", 5120, nullptr, 2, &task);
  }
  portENTER_CRITICAL(&lock);
  Media m = media;
  portEXIT_CRITICAL(&lock);
  clear();
  line(m.ready && *m.player ? m.player : "NOW PLAYING", 12, 2, HOT_INK);
  if (!m.ready) {
    line((!task || failed) ? "BLE ERROR" : peer == offline ? "PAIR PHOSPHOR" : "CONNECTING", 60, 4, LIT_INK);
    line("IPHONE / SETTINGS / BLUETOOTH", 119, 2, DIM_INK);
    return;
  }
  line(*m.title ? m.title : "IPHONE", 37, 4, LIT_INK);
  line(m.artist, 77, 2, DIM_INK);
  const char *labels[] = {"PREV", m.playing ? "PAUSE" : "PLAY", "NEXT"};
  const int bits[] = {4, 2, 3};
  for (int i = 0; i < 3; ++i) {
    int cx = 107 + 213 * i;
    Ink ink = !(m.supported & (1 << bits[i])) ? GHOST_INK : i == 1 ? HOT_INK : LIT_INK;
    frame(cx - 94, 105, 188, 54, ink.c);
    text(labels[i], cx - textWidth(labels[i], 3) / 2, 121, 3, ink);
  }
}
#endif
