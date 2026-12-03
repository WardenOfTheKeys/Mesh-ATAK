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

#include "TeamReports.h"
#include "TeamShapes.h"
#include "team/TeamSetup.h"
#include "team/TeamCore.h"

namespace teammap {

constexpr uint16_t kDataType = TeamWire::kDataType;

class TeamMap {
 public:
  explicit TeamMap(team::Io& io) : core(&io), shapes(io), reports(io), io_(io) {}

  // Loads the saved settings, pins, roles and routes. Call once, after the
  // file system and the mesh are up.
  void begin() {
    core.begin();
    shapes.begin();
    reports.begin();
  }

  // Call often (every loop is fine): position beacons, alert repeats.
  void loop() { core.tick(); }

  // One-link team join, in MeshCore Open TAK's format (team/TeamSetup.h):
  //   meshcore://team/join?n=<channel>&s=<32 hex>
  // The link to share our team: its channel's name and 16-byte secret. 0 if it
  // doesn't fit `cap` (kInviteMax is always enough).
  static constexpr size_t kInviteMax = 128;
  static size_t inviteLink(const char* channel, const uint8_t secret[16], char* out, size_t cap) {
    if (!channel || !channel[0] || channel[0] == '#' || !secret) return 0;
    teamsetup::Setup s;
    snprintf(s.team.name, sizeof s.team.name, "%s", channel);
    memcpy(s.team.secret, secret, 16);
    return teamsetup::toLink(s, out, cap);
  }
  // A join link anywhere in a message (a DM, a scanned code). True with `s`
  // filled when there is one and it reads properly.
  static bool findInvite(const char* text, teamsetup::Setup& s) {
    const char* p = text ? strstr(text, teamsetup::kPrefix) : nullptr;
    if (!p) return false;
    char link[teamsetup::kMaxLink + 1];
    size_t n = 0;
    while (p[n] && p[n] != ' ' && p[n] != '\n' && p[n] != '\r' && p[n] != '\t' && n < sizeof link - 1) n++;
    memcpy(link, p, n);
    link[n] = 0;
    return teamsetup::parse(link, s) && s.team.name[0] && s.team.name[0] != '#';
  }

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
    // CASEVAC requests and SALUTE / general reports.
    if (len > 5 && (data[0] == kCasevac || data[0] == kReport) && core.cfg.enabled &&
        !strcmp(channel, core.cfg.channel)) {
      uint8_t me[4];
      io_.selfKey4(me);
      if (memcmp(data + 1, me, 4) != 0 && reports.onPayload(data, len)) {
        if (data[0] == kCasevac) {
          Casevac c;
          if (parse(data, len, c) && !c.deleted) casevacHeard++;
        } else {
          reportsHeard++;
        }
      }
    }
  }

  // Send a CASEVAC request (the 9 lines in `c`; its position, id, time and key are
  // filled in here when left empty). Repeats with the same id are edits. False when
  // the team is off or the radio refused it.
  bool sendCasevac(Casevac& c) {
    if (!active()) return false;
    io_.selfKey4(c.key4);
    if (!c.id) c.id = io_.random32() | 1;
    c.time = io_.epoch();
    if (c.lat == 0 && c.lon == 0) {
      team::Fix f;
      if (io_.fix(f)) { c.lat = f.lat; c.lon = f.lon; }
    }
    if (!c.callsign[0]) snprintf(c.callsign, sizeof c.callsign, "%s", core.callsign());
    uint8_t buf[TeamWire::kMaxPayload];
    const size_t n = encode(c, buf, sizeof buf);
    if (!n || !io_.send(core.cfg.channel, buf, n)) return false;
    reports.onPayload(buf, n);
    return true;
  }
  bool withdrawCasevac(Casevac& c) { c.deleted = true; return sendCasevac(c); }

  // Send a SALUTE report, or a general one (r.kind = 1, the text in r.activity).
  bool sendReport(Report& r) {
    if (!active()) return false;
    io_.selfKey4(r.key4);
    if (!r.id) r.id = io_.random32() | 1;
    r.observed = io_.epoch();
    if (r.lat == 0 && r.lon == 0) {
      team::Fix f;
      if (io_.fix(f)) { r.lat = f.lat; r.lon = f.lon; }
    }
    uint8_t buf[TeamWire::kMaxPayload];
    const size_t n = encode(r, buf, sizeof buf);
    if (!n || !io_.send(core.cfg.channel, buf, n)) return false;
    reports.onPayload(buf, n);
    return true;
  }
  bool withdrawReport(Report& r) { r.withdrawn = true; return sendReport(r); }

  // Go up when a teammate's new CASEVAC request or report arrives: a screen can
  // compare them to sound an alert once.
  uint32_t casevacHeard = 0, reportsHeard = 0;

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
  // CASEVAC requests and reports (TeamReports.h).
  TeamReports reports;

 private:
  team::Io& io_;
};

}  // namespace teammap
