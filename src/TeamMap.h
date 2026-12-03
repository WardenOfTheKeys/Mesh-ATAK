// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Mesh-ATAK: an ATAK-style team map for any MeshCore device.
//
// Teammates' positions, shared pins and SOS alerts travel as small binary
// messages (GRP_DATA, data type 0x5654) on one private channel, in the format
// MeshCore Open TAK, its ATAK plugin and Wadamesh-tak use. The rules (when to
// beacon, alert repeats, merging pins, MeshCore TEAM's text lines) are
// Wadamesh-tak's own host-tested core, in src/team/.
//
// TeamMap is the small front door a firmware talks to. It needs a team::Io:
// either your own, or teammap::MeshCoreIo (TeamMapMeshCore.h) for a firmware
// built on MeshCore's BaseChatMesh. Nothing here is Arduino-specific, so it is
// tested on a computer (test/teammap_test.cpp).

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "TeamShapes.h"
#include "team/TeamCore.h"

namespace teammap {

constexpr uint16_t kDataType = TeamWire::kDataType;

class TeamMap {
 public:
  explicit TeamMap(team::Io& io) : core(&io), shapes(io), io_(io) {}

  // Loads the saved settings, pins, roles and routes. Call once, after the
  // file system and the mesh are up.
  void begin() {
    core.begin();
    shapes.begin();
  }

  // Call often (every loop is fine): position beacons, alert repeats.
  void loop() { core.tick(); }

  // Off unless switched on: nothing goes on the air until then.
  // channel: a private channel this radio has joined, by name.
  void enable(const char* channel, const char* callsign = nullptr) {
    snprintf(core.cfg.channel, sizeof core.cfg.channel, "%s", channel ? channel : "");
    if (callsign) snprintf(core.cfg.callsign, sizeof core.cfg.callsign, "%s", callsign);
    core.cfg.enabled = true;
    core.identityChanged();   // saves, and beacons soon
  }
  void disable() {
    core.cfg.enabled = false;
    core.saveSettings();
  }
  bool active() { return core.active(); }

  // From the mesh: channel data heard on `channel` (its name).
  void onChannelData(const char* channel, uint16_t dataType, const uint8_t* data, size_t len) {
    if (dataType != kDataType || !channel || !data) return;
    core.onPayload(channel, data, len);   // positions, alerts, pins, roles, routes
    // Drawings (not routes) are kept here, from teammates on the team channel only.
    if (len > 5 && data[0] == TeamWire::kShape && core.cfg.enabled && !strcmp(channel, core.cfg.channel)) {
      uint8_t me[4];
      io_.selfKey4(me);
      if (memcmp(data + 1, me, 4) != 0) shapes.onPayload(data, len);
    }
  }

  // From the mesh: channel text as MeshCore delivers it ("Name: message").
  // True when it is MeshCore TEAM's tracking line (#TEL:, #CAP:, #WAY: ...),
  // which a firmware with its own chat screen should not show as chat.
  bool onChannelText(const char* channel, const char* text, uint32_t sentEpoch) {
    if (!channel || !text) return false;
    char who[33] = "";
    const char* body = text;
    const char* sep = strstr(text, ": ");
    if (sep && (size_t)(sep - text) < sizeof who) {
      memcpy(who, text, sep - text);
      who[sep - text] = 0;
      body = sep + 2;
    }
    if (core.onText(channel, who, body)) return true;
    core.noteChannelText(channel, who, sentEpoch, body);
    return false;
  }

  // What the team knows (members, pins, alerts, routes) and everything else:
  // team::Core in team/TeamCore.h.
  team::Core core;
  // The team's drawings: lines, areas and circles (TeamShapes.h).
  TeamShapes shapes;

 private:
  team::Io& io_;
};

}  // namespace teammap
