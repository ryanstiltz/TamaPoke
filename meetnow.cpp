#include "meetnow.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <string.h>

// See meetnow.h. Like linknow.cpp: the receive callback runs on the Wi-Fi task and only parks
// the bytes and the sender's MAC in a ring; the main loop drains it into the Meet.

static Meet *gMeet = nullptr;
static bool gUp = false;
static MeetNowStats gStats;
static const uint8_t BROADCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

#define RING_SLOTS 12
struct RingSlot { uint8_t len; uint8_t mac[6]; uint8_t buf[MEET_MAX_PAYLOAD + 10]; };
static RingSlot gRing[RING_SLOTS];
static volatile uint8_t gHead = 0, gTail = 0;

static void onSent(const wifi_tx_info_t *info, esp_now_send_status_t st) {
  (void)info;
  if (st == ESP_NOW_SEND_SUCCESS) gStats.tx++; else gStats.txFail++;
}

static void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (!gUp || !info || !info->src_addr || len <= 0) return;
  if ((size_t)len > sizeof(gRing[0].buf)) { gStats.tooBig++; return; }
  const uint8_t h = gHead, next = (uint8_t)((h + 1) % RING_SLOTS);
  if (next == gTail) { gStats.overflow++; return; }   // full: drop, never block
  gRing[h].len = (uint8_t)len;
  memcpy(gRing[h].mac, info->src_addr, 6);
  memcpy(gRing[h].buf, data, len);
  gHead = next;                                       // published last: the slot is whole first
  gStats.rx++;
}

// A unicast needs its peer added first; the table is small, so when it is full it is cleared
// (it is refilled by the next sends) rather than managed.
static void nowSend(void *, const uint8_t *mac, const uint8_t *buf, uint8_t len) {
  if (!gUp) return;
  const uint8_t *to = mac ? mac : BROADCAST;
  if (mac && !esp_now_is_peer_exist(mac)) {
    esp_now_peer_info_t p = {};
    memcpy(p.peer_addr, mac, 6);
    p.channel = 1;
    p.encrypt = false;
    if (esp_now_add_peer(&p) != ESP_OK) {
      esp_now_peer_num_t n;
      esp_now_get_peer_num(&n);
      // drop every unicast peer, keep the broadcast one
      esp_now_peer_info_t q;
      bool first = true;
      while (esp_now_fetch_peer(first, &q) == ESP_OK) {
        first = false;
        if (memcmp(q.peer_addr, BROADCAST, 6)) esp_now_del_peer(q.peer_addr);
      }
      if (esp_now_add_peer(&p) != ESP_OK) { gStats.txFail++; return; }
    }
  }
  esp_now_send(to, buf, len);
}

void meetNowPoll(uint32_t now) {
  if (!gUp || !gMeet) return;
  while (gTail != gHead) {
    RingSlot &s = gRing[gTail];
    gMeet->onPacket(s.mac, s.buf, s.len, now);
    gTail = (uint8_t)((gTail + 1) % RING_SLOTS);
  }
}

bool meetNowBegin(Meet *m) {
  if (gUp) return true;
  if (WiFi.status() == WL_CONNECTED) return false;   // an update check has the radio
  gMeet = m;
  gHead = gTail = 0;
  gStats = MeetNowStats();
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);    // a fixed channel, or boards never meet
  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW (amigos) init fallo");
    WiFi.mode(WIFI_OFF);
    return false;
  }
  esp_now_register_recv_cb(onRecv);
  esp_now_register_send_cb(onSent);
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BROADCAST, 6);
  peer.channel = 1;
  peer.encrypt = false;
  if (esp_now_add_peer(&peer) != ESP_OK) {
    esp_now_deinit();
    WiFi.mode(WIFI_OFF);
    return false;
  }
  gUp = true;
  m->send = nowSend;
  m->ctx = nullptr;
  Serial.println("ESP-NOW (amigos) listo");
  return true;
}

void meetNowEnd() {
  if (!gUp) return;
  gUp = false;                   // before deinit, so a late callback does nothing
  esp_now_unregister_recv_cb();
  esp_now_unregister_send_cb();
  esp_now_deinit();
  WiFi.mode(WIFI_OFF);
  Serial.printf("ESP-NOW (amigos) fin: rx %u tx %u fallos %u desborde %u grandes %u\n",
                gStats.rx, gStats.tx, gStats.txFail, gStats.overflow, gStats.tooBig);
  gMeet = nullptr;
}

bool meetNowUp() { return gUp; }
const MeetNowStats &meetNowStats() { return gStats; }
