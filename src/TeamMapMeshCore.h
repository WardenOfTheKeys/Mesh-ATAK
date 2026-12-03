// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// teammap::MeshCoreIo: the team::Io for a firmware built on MeshCore's
// BaseChatMesh (the companion radio, and firmwares made from it), on any board
// MeshCore runs on. It uses what every MeshCore build already has:
//
//   - the mesh: channels, GRP_DATA, channel text, contacts, the node's key and clock
//   - the board: battery millivolts
//   - the sensors: the GPS fix, or the position set in the app (node_lat/node_lon)
//   - the file system MeshCore stores its own files on (SPIFFS, LittleFS, InternalFS)
//
// Header-only and compiled only inside a MeshCore firmware. See docs/INTEGRATION.md.

#include <Arduino.h>
#include <Mesh.h>
#include <helpers/BaseChatMesh.h>
#include <helpers/SensorManager.h>
#include <helpers/sensors/LocationProvider.h>

#include "TeamMap.h"

namespace teammap {

// MeshCore's well-known Public channel: never a team channel (everyone has its key).
static const uint8_t kPublicKey[16] = {0x8b, 0x33, 0x87, 0xe9, 0xc5, 0xcd, 0xea, 0x6a,
                                       0xc9, 0xe5, 0xed, 0xba, 0xa1, 0x15, 0xcd, 0x72};

// A team channel must be private: not Public, and not a #hashtag channel
// (its key comes from its name, so anyone can listen).
inline bool privateChannel(const ChannelDetails& ch) {
  return ch.name[0] && ch.name[0] != '#' && memcmp(ch.channel.secret, kPublicKey, sizeof kPublicKey) != 0;
}

// A rough Li-ion percentage, for boards that only report millivolts.
inline int batteryPctFromMv(int mv) {
  if (mv <= 0) return -1;
  const int pct = (mv - 3300) * 100 / (4150 - 3300);
  return pct < 0 ? 0 : pct > 100 ? 100 : pct;
}

template <class FS_T>
class MeshCoreIo : public team::Io {
 public:
  // nodeName: the node's name as MeshCore keeps it (e.g. NodePrefs::node_name).
  MeshCoreIo(BaseChatMesh& mesh, mesh::MainBoard& board, SensorManager& sensors, FS_T& fs, const char* nodeName)
      : mesh_(mesh), board_(board), sensors_(sensors), fs_(fs), name_(nodeName) {}

  // Told when teammates, pins or alerts change (redraw a screen), and when a
  // teammate's alert goes active (sound, vibrate, show it). Optional.
  void (*onChanged)() = nullptr;
  void (*onAlarm)(const team::AlertRec& alert) = nullptr;

  int channelIdx(const char* name) {
    if (!name || !name[0]) return -1;
    for (int i = 0; i < MAX_GROUP_CHANNELS; i++) {
      ChannelDetails ch;
      if (mesh_.getChannel(i, ch) && privateChannel(ch) && !strcmp(ch.name, name)) return i;
    }
    return -1;
  }

  // The 16-byte secret of a private channel, by name (for TeamMap::inviteLink).
  bool channelSecret(const char* name, uint8_t out[16]) {
    const int i = channelIdx(name);
    ChannelDetails ch;
    if (i < 0 || !mesh_.getChannel(i, ch)) return false;
    memcpy(out, ch.channel.secret, 16);
    return true;
  }

  uint32_t nowMs() override { return millis(); }
  uint32_t epoch() override {
    const uint32_t t = mesh_.getRTCClock()->getCurrentTime();
    return t > 1700000000UL ? t : 0;   // before the clock is set: unknown
  }
  uint32_t random32() override {
    uint32_t r = 0;
    mesh_.getRNG()->random((uint8_t*)&r, sizeof r);
    return r;
  }
  void selfKey4(uint8_t out[4]) override { memcpy(out, mesh_.self_id.pub_key, 4); }
  bool selfKey6(uint8_t out[6]) override { memcpy(out, mesh_.self_id.pub_key, 6); return true; }
  const char* nodeName() override { return name_ ? name_ : ""; }

  bool fix(team::Fix& f) override {
    f = team::Fix();
    LocationProvider* gps = sensors_.getLocationProvider();
    if (gps && gps->isValid()) {
      f.lat = gps->getLatitude() / 1e6;
      f.lon = gps->getLongitude() / 1e6;
      f.has_alt = true;
      f.alt_m = (int)(gps->getAltitude() / 1000);   // millimetres
      f.accuracy_m = 10;
      f.gps = true;
      return f.lat != 0 || f.lon != 0;
    }
    if (sensors_.node_lat == 0 && sensors_.node_lon == 0) return false;   // nothing set by hand either
    f.lat = sensors_.node_lat;
    f.lon = sensors_.node_lon;
    return true;
  }
  int batteryMv() override { return board_.getBattMilliVolts(); }
  int batteryPct() override { return batteryPctFromMv(board_.getBattMilliVolts()); }

  bool channelOk(const char* name) override { return channelIdx(name) >= 0; }
  bool send(const char* name, const uint8_t* d, size_t n) override {
    ChannelDetails ch;
    const int idx = channelIdx(name);
    if (idx < 0 || !mesh_.getChannel(idx, ch)) return false;
    return mesh_.sendGroupData(ch.channel, nullptr, OUT_PATH_UNKNOWN, TeamWire::kDataType, d, (int)n);
  }
  bool sendText(const char* name, const char* text) override {
    ChannelDetails ch;
    const int idx = channelIdx(name);
    if (idx < 0 || !mesh_.getChannel(idx, ch)) return false;
    return mesh_.sendGroupMessage(mesh_.getRTCClock()->getCurrentTimeUnique(), ch.channel, nodeName(), text,
                                  (int)strlen(text));
  }
  void advert() override {
    mesh::Packet* pkt = mesh_.createSelfAdvert(nodeName());
    if (pkt) mesh_.sendFlood(pkt);
  }
  bool contactKey4(const char* name, uint8_t out[4]) override {
    if (!name || !name[0]) return false;
    ContactsIterator it = mesh_.startContactsIterator();
    ContactInfo c;
    while (it.hasNext(&mesh_, c))
      if (!strcmp(c.name, name)) { memcpy(out, c.id.pub_key, 4); return true; }
    return false;
  }

  bool readFile(const char* name, uint8_t* buf, size_t cap, size_t* len) override {
    char path[24];
    snprintf(path, sizeof path, "/%s", name);
    if (!fs_.exists(path)) return false;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    File f = fs_.open(path, FILE_O_READ);
#else
    File f = fs_.open(path, "r");
#endif
    if (!f) return false;
    const size_t n = f.size();
    if (n > cap) { f.close(); return false; }
    *len = f.read(buf, n);
    f.close();
    return *len == n;
  }
  bool writeFile(const char* name, const uint8_t* d, size_t n) override {
    char path[24];
    snprintf(path, sizeof path, "/%s", name);
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    fs_.remove(path);   // InternalFS appends otherwise
    File f = fs_.open(path, FILE_O_WRITE);
#else
    File f = fs_.open(path, "w");
#endif
    if (!f) return false;
    const size_t w = f.write(d, n);
    f.close();
    return w == n;
  }

  void changed() override { if (onChanged) onChanged(); }
  void alarm(const team::AlertRec& r) override { if (onAlarm) onAlarm(r); }

 private:
  BaseChatMesh& mesh_;
  mesh::MainBoard& board_;
  SensorManager& sensors_;
  FS_T& fs_;
  const char* name_;
};

// The channel's name, for TeamMap::onChannelData / onChannelText, from the
// channel MeshCore hands to onChannelDataRecv / onChannelMessageRecv.
inline bool channelName(BaseChatMesh& mesh, const mesh::GroupChannel& ch, char* out, size_t cap) {
  const int idx = mesh.findChannelIdx(ch);
  ChannelDetails d;
  if (idx < 0 || !mesh.getChannel(idx, d)) return false;
  snprintf(out, cap, "%s", d.name);
  return true;
}

}  // namespace teammap
