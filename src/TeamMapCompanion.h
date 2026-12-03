// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// teammap::Companion: the team map added to MeshCore's own companion radio
// firmware (examples/companion_radio), on any board it builds for, with a few
// lines in its main.cpp and nothing changed in MeshCore itself.
//
// It listens to the mesh through MyMesh's listener (MeshEventListener), passing everything on to
// the listener that was there (the screen's UI task, on boards with one), so
// the phone app and the screen work exactly as before. See docs/INTEGRATION.md.
//
// The radio beacons its own GPS position (or the one set in the app) to the
// team, and keeps the team's members, pins and alerts, with no phone needed.

#include "TeamMapMeshCore.h"

// MeshCore renamed MyMesh::Listener to MeshEventListener (same calls); either works.
#if __has_include(<helpers/MeshEventListener.h>)
#include <helpers/MeshEventListener.h>
#define TEAMMAP_HAS_EVENT_LISTENER 1
#endif

namespace teammap {

template <class MeshT>
struct ListenerOf {
#if TEAMMAP_HAS_EVENT_LISTENER
  using type = MeshEventListener;
#else
  using type = typename MeshT::Listener;
#endif
};

// MeshT: the companion's MyMesh. FS_T: its file system type (FILESYSTEM).
template <class MeshT, class FS_T>
class Companion : public ListenerOf<MeshT>::type {
 public:
  Companion(MeshT& mesh, mesh::MainBoard& board, SensorManager& sensors, FS_T& fs, const char* nodeName)
      : io(mesh, board, sensors, fs, nodeName), team(io), mesh_(mesh) {}

  // After the_mesh.begin() and after any setListener() of its own.
  // inner: the listener that was set (&ui_task on boards with a screen), or nullptr.
  void begin(typename ListenerOf<MeshT>::type* inner) {
    inner_ = inner;
    mesh_.setListener(this);
    team.begin();
#if defined(TEAMMAP_CHANNEL)
    // Built for one team: switched on with that channel (and callsign) from the start.
    if (!team.core.cfg.enabled || strcmp(team.core.cfg.channel, TEAMMAP_CHANNEL) != 0) {
#if defined(TEAMMAP_CALLSIGN)
      team.enable(TEAMMAP_CHANNEL, TEAMMAP_CALLSIGN);
#else
      team.enable(TEAMMAP_CHANNEL);
#endif
    }
#endif
  }
  void loop() { team.loop(); }

  MeshCoreIo<FS_T> io;
  TeamMap team;

  // ---- the listener: the team takes a look, then the old listener gets it all ----
  void onChannelMessageRecv(mesh::Packet* pkt, ChannelDetails& ch, const char* text) override {
    const uint32_t ts = mesh_.getRTCClock()->getCurrentTime();
    if (team.onChannelText(ch.name, text, ts)) return;   // MeshCore TEAM's tracking line: not for the screen
    if (inner_) inner_->onChannelMessageRecv(pkt, ch, text);
  }
  void onChannelDataRecv(mesh::Packet* pkt, const mesh::GroupChannel& channel, uint16_t data_type,
                         const uint8_t* data, size_t data_len) override {
    char name[sizeof(ChannelDetails::name) + 1];
    if (channelName(mesh_, channel, name, sizeof name)) team.onChannelData(name, data_type, data, data_len);
    if (inner_) inner_->onChannelDataRecv(pkt, channel, data_type, data, data_len);
  }
  void onMessageRecv(mesh::Packet* pkt, const ContactInfo& from, uint8_t txt_type, uint32_t sender_timestamp,
                     const char* text) override {
    if (inner_) inner_->onMessageRecv(pkt, from, txt_type, sender_timestamp, text);
  }
  void onQueueSizeChanged(int msgcount) override { if (inner_) inner_->onQueueSizeChanged(msgcount); }
  void onDiscoveredContact(ContactInfo& contact, bool is_new, uint8_t path_len, const uint8_t* path) override {
    if (inner_) inner_->onDiscoveredContact(contact, is_new, path_len, path);
  }
  void onControlDataRecv(const mesh::Packet* pkt) override { if (inner_) inner_->onControlDataRecv(pkt); }
  void onACKRecv(uint32_t ack_crc) override { if (inner_) inner_->onACKRecv(ack_crc); }
  uint8_t onUnhandledRequest(const ContactInfo& contact, uint32_t sender_timestamp, const uint8_t* data, uint8_t len,
                             uint8_t* reply) override {
    return inner_ ? inner_->onUnhandledRequest(contact, sender_timestamp, data, len, reply) : 0;
  }
  bool onUnhandledResponse(const ContactInfo& from, uint32_t tag, const uint8_t* data, uint8_t len) override {
    return inner_ ? inner_->onUnhandledResponse(from, tag, data, len) : false;
  }
  void onTraceRecv(mesh::Packet* pkt, uint32_t tag, uint32_t auth_code, uint8_t flags, const uint8_t* path_snrs,
                   const uint8_t* path_hashes, uint8_t path_len) override {
    if (inner_) inner_->onTraceRecv(pkt, tag, auth_code, flags, path_snrs, path_hashes, path_len);
  }
  void onRawDataRecv(mesh::Packet* pkt) override { if (inner_) inner_->onRawDataRecv(pkt); }

 private:
  MeshT& mesh_;
  typename ListenerOf<MeshT>::type* inner_ = nullptr;
};

}  // namespace teammap
