// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// CASEVAC (9-line) requests and SALUTE / general reports, in MeshCore Open TAK's
// own formats (lib/team/team_casevac_wire.dart and team_wire.dart there), so a
// radio, the phone app and ATAK (which shows a CASEVAC as a MEDEVAC) agree.
//
//   casevac [0x43][key4][id u32][op u8 (1 = withdrawn)][lat i32][lon i32][time u32]
//           L2 [freq][callsign]   L3 urgent, urgentSurgical, priority, routine, convenience
//           L4 equipment flags    L5 litter, ambulatory   L6 security   L7 marking, [detail]
//           L8 usMil, usCiv, nonUsMil, nonUsCiv, epw, child   L9 terrain flags, nbc
//           [place][remarks]
//   report  [0x52][key4][id u32][kind<<4|urgency][affiliation][lat i32][lon i32]
//           [observed u32][vehicles u8][people u8][place][size][activity][unit]
//           [equipment][attachMode u8 (+ sid4, packets u8, extra u16)][withdrawn u8]?
//
// Strings are a length byte and UTF-8; coordinates degrees x 1e7; big-endian.

#include <stdlib.h>
#include <string.h>

#include "team/TeamCore.h"

namespace teammap {

constexpr uint8_t kCasevac = 0x43;
constexpr uint8_t kReport = 0x52;

struct Casevac {
  uint8_t key4[4] = {0};
  uint32_t id = 0;
  bool deleted = false;
  double lat = 0, lon = 0;
  uint32_t time = 0;                                   // unix seconds
  char frequency[13] = {0}, callsign[13] = {0};       // line 2
  uint8_t urgent = 0, urgentSurgical = 0, priority = 0, routine = 0, convenience = 0;   // line 3
  uint8_t equipment = 0;   // line 4 flags: 1 none, 2 hoist, 4 extraction, 8 ventilator, 16 other
  uint8_t litter = 0, ambulatory = 0;                 // line 5
  uint8_t security = 0;    // line 6: 0 no enemy, 1 possible, 2 enemy (caution), 3 armed escort
  uint8_t marking = 3;     // line 7: 0 panels, 1 pyro, 2 smoke, 3 none, 4 other
  char markingDetail[13] = {0};
  uint8_t usMilitary = 0, usCivilian = 0, nonUsMilitary = 0, nonUsCivilian = 0, epw = 0, child = 0;   // line 8
  uint8_t terrain = 0;     // line 9 flags: 1 flat/none, 2 slope, 4 rough, 8 loose, 16 other
  uint8_t nbc = 0;         // 0 none, 1 nuclear, 2 biological, 3 chemical
  char place[21] = {0}, remarks[41] = {0};

  int patients() const { return urgent + urgentSurgical + priority + routine + convenience; }
  const char* precedence() const {
    return urgent + urgentSurgical ? "URGENT" : priority ? "PRIORITY" : routine ? "ROUTINE" : convenience ? "CONVENIENCE" : "CASEVAC";
  }
};

struct Report {
  uint8_t key4[4] = {0};
  uint32_t id = 0;
  uint8_t kind = 0;          // 0 SALUTE, 1 general (free text in activity)
  uint8_t urgency = 1;       // 0 other, 1 observed, 2 active, 3 critical
  uint8_t affiliation = 0;   // 0 unknown, 1 hostile, 2 neutral, 3 friendly
  double lat = 0, lon = 0;
  uint32_t observed = 0;     // unix seconds
  uint8_t vehicles = 0, people = 0;
  char place[25] = {0}, size[13] = {0}, activity[101] = {0}, unit[25] = {0}, equipment[29] = {0};
  uint8_t attMode = 0, attSid[4] = {0}, attPackets = 0;
  uint16_t attExtra = 0;
  bool withdrawn = false;

  bool general() const { return kind == 1; }
};

inline const char* urgencyName(int i) {
  static const char* const n[] = {"OTHER", "OBSERVED", "ACTIVE", "CRITICAL"};
  return i >= 0 && i < 4 ? n[i] : n[1];
}
inline const char* affiliationName(int i) {
  static const char* const n[] = {"Unknown", "Hostile", "Neutral", "Friendly"};
  return i >= 0 && i < 4 ? n[i] : n[0];
}

inline size_t encode(const Casevac& x, uint8_t* out, size_t cap) {
  TeamWire::W w{out, cap};
  w.u8(kCasevac);
  w.raw(x.key4, 4);
  w.u32(x.id);
  w.u8(x.deleted ? 1 : 0);
  w.u32((uint32_t)TeamWire::deg7(x.lat));
  w.u32((uint32_t)TeamWire::deg7(x.lon));
  w.u32(x.time);
  w.str(x.frequency, 12);
  w.str(x.callsign, 12);
  const uint8_t l3[5] = {x.urgent, x.urgentSurgical, x.priority, x.routine, x.convenience};
  for (uint8_t v : l3) w.u8(v);
  w.u8(x.equipment);
  w.u8(x.litter);
  w.u8(x.ambulatory);
  w.u8(x.security);
  w.u8(x.marking);
  w.str(x.markingDetail, 12);
  const uint8_t l8[6] = {x.usMilitary, x.usCivilian, x.nonUsMilitary, x.nonUsCivilian, x.epw, x.child};
  for (uint8_t v : l8) w.u8(v);
  w.u8(x.terrain);
  w.u8(x.nbc);
  w.str(x.place, 20);
  w.str(x.remarks, 40);
  return w.ok ? w.n : 0;
}

inline bool parse(const uint8_t* p, size_t n, Casevac& x) {
  TeamWire::R r{p, n};
  if (!r.has(22) || r.u8() != kCasevac) return false;
  memcpy(x.key4, p + 1, 4);
  r.o = 5;
  x.id = r.u32();
  x.deleted = r.u8() == 1;
  x.lat = TeamWire::undeg7(r.i32());
  x.lon = TeamWire::undeg7(r.i32());
  if (fabs(x.lat) > 90 || fabs(x.lon) > 180) return false;
  x.time = r.u32();
  if (!r.str(x.frequency, sizeof x.frequency) || !r.str(x.callsign, sizeof x.callsign) || !r.has(10)) return false;
  x.urgent = r.u8(); x.urgentSurgical = r.u8(); x.priority = r.u8(); x.routine = r.u8(); x.convenience = r.u8();
  x.equipment = r.u8();
  x.litter = r.u8(); x.ambulatory = r.u8();
  x.security = r.u8(); if (x.security > 3) x.security = 0;
  x.marking = r.u8(); if (x.marking > 4) x.marking = 3;
  if (!r.str(x.markingDetail, sizeof x.markingDetail) || !r.has(8)) return false;
  x.usMilitary = r.u8(); x.usCivilian = r.u8(); x.nonUsMilitary = r.u8(); x.nonUsCivilian = r.u8();
  x.epw = r.u8(); x.child = r.u8();
  x.terrain = r.u8();
  x.nbc = r.u8(); if (x.nbc > 3) x.nbc = 0;
  return r.str(x.place, sizeof x.place) && r.str(x.remarks, sizeof x.remarks);
}

inline size_t encode(const Report& x, uint8_t* out, size_t cap) {
  TeamWire::W w{out, cap};
  w.u8(kReport);
  w.raw(x.key4, 4);
  w.u32(x.id);
  w.u8((uint32_t)((x.kind << 4) | (x.urgency & 0x0F)));
  w.u8(x.affiliation);
  w.u32((uint32_t)TeamWire::deg7(x.lat));
  w.u32((uint32_t)TeamWire::deg7(x.lon));
  w.u32(x.observed);
  w.u8(x.vehicles);
  w.u8(x.people);
  w.str(x.place, 24);
  w.str(x.size, 12);
  w.str(x.activity, x.general() ? 100 : 32);
  w.str(x.unit, 24);
  w.str(x.equipment, 28);
  w.u8(x.attMode);
  if (x.attMode) { w.raw(x.attSid, 4); w.u8(x.attPackets); w.u16(x.attExtra); }
  if (x.withdrawn) w.u8(1);
  return w.ok ? w.n : 0;
}

inline bool parse(const uint8_t* p, size_t n, Report& x) {
  TeamWire::R r{p, n};
  if (!r.has(25) || r.u8() != kReport) return false;
  memcpy(x.key4, p + 1, 4);
  r.o = 5;
  x.id = r.u32();
  const uint32_t ku = r.u8();
  x.kind = (uint8_t)(ku >> 4) > 1 ? 0 : (uint8_t)(ku >> 4);
  x.urgency = (uint8_t)(ku & 0x0F) > 3 ? 1 : (uint8_t)(ku & 0x0F);
  x.affiliation = r.u8(); if (x.affiliation > 3) x.affiliation = 0;
  x.lat = TeamWire::undeg7(r.i32());
  x.lon = TeamWire::undeg7(r.i32());
  if (fabs(x.lat) > 90 || fabs(x.lon) > 180) return false;
  x.observed = r.u32();
  x.vehicles = r.u8(); x.people = r.u8();
  if (!r.str(x.place, sizeof x.place) || !r.str(x.size, sizeof x.size) || !r.str(x.activity, sizeof x.activity) ||
      !r.str(x.unit, sizeof x.unit) || !r.str(x.equipment, sizeof x.equipment))
    return false;
  x.attMode = 0;
  x.withdrawn = false;
  if (r.has(1)) {
    x.attMode = r.u8();
    if (x.attMode && r.has(7)) {
      memcpy(x.attSid, p + r.o, 4);
      r.o += 4;
      x.attPackets = r.u8();
      x.attExtra = (uint16_t)r.u16();
    } else if (x.attMode) {
      x.attMode = 0;
    }
    if (r.has(1)) x.withdrawn = r.u8() & 1;
  }
  return true;
}

// The team's CASEVAC requests and reports, as heard (and our own as sent): the
// newest edit of each wins, and a withdrawn one is kept as withdrawn. Saved in
// "teamreports".
class TeamReports {
 public:
  static constexpr int kMax = 16;
  explicit TeamReports(team::Io& io) : io_(io) {}
  void begin() { load(); }

  // A payload heard on the team channel (or sent by us). True when it changed something.
  bool onPayload(const uint8_t* p, size_t n) {
    if (n < 5 || n > TeamWire::kMaxPayload || (p[0] != kCasevac && p[0] != kReport)) return false;
    uint32_t id, time;
    bool gone;
    if (!summary(p, n, id, time, gone)) return false;
    int slot = -1;
    for (int i = 0; i < kMax; i++)
      if (recs_[i].used && recs_[i].type == p[0] && recs_[i].id == id && !memcmp(recs_[i].key4, p + 1, 4)) slot = i;
    if (slot >= 0) {
      Rec& r = recs_[slot];
      if (r.gone) return false;                                  // withdrawn stays withdrawn
      if (!gone && time < r.time) return false;                  // an older copy
      if (!gone && time == r.time && r.len == n && !memcmp(r.raw, p, n)) return false;   // a repeat
    } else {
      slot = freeSlot();
    }
    Rec& r = recs_[slot];
    r.used = true;
    r.type = p[0];
    memcpy(r.key4, p + 1, 4);
    r.id = id;
    r.time = time;
    r.gone = gone;
    r.heard_ms = io_.nowMs();
    r.len = (uint8_t)n;
    memcpy(r.raw, p, n);
    if (!loading_) { save(); io_.changed(); }
    return true;
  }

  // Slot i, parsed: false when empty, another type, or withdrawn.
  bool casevac(int i, Casevac& out) const { return live(i, kCasevac) && parse(recs_[i].raw, recs_[i].len, out); }
  bool report(int i, Report& out) const { return live(i, kReport) && parse(recs_[i].raw, recs_[i].len, out); }
  uint32_t heardMs(int i) const { return (i >= 0 && i < kMax) ? recs_[i].heard_ms : 0; }
  int count(uint8_t type) const {
    int c = 0;
    for (int i = 0; i < kMax; i++) if (live(i, type)) c++;
    return c;
  }

 private:
  struct Rec {
    bool used = false, gone = false;
    uint8_t type = 0, key4[4] = {0};
    uint32_t id = 0, time = 0, heard_ms = 0;
    uint8_t len = 0;
    uint8_t raw[TeamWire::kMaxPayload] = {0};
  };
  team::Io& io_;
  Rec recs_[kMax];
  bool loading_ = false;

  bool live(int i, uint8_t type) const {
    return i >= 0 && i < kMax && recs_[i].used && !recs_[i].gone && recs_[i].type == type;
  }
  static bool summary(const uint8_t* p, size_t n, uint32_t& id, uint32_t& time, bool& gone) {
    if (p[0] == kCasevac) {
      Casevac c;
      if (!parse(p, n, c)) return false;
      id = c.id; time = c.time; gone = c.deleted;
    } else {
      Report rp;
      if (!parse(p, n, rp)) return false;
      id = rp.id; time = rp.observed; gone = rp.withdrawn;
    }
    return true;
  }
  int freeSlot() const {
    for (int i = 0; i < kMax; i++) if (!recs_[i].used) return i;
    int slot = 0;   // full: the oldest heard goes, withdrawn ones first
    for (int i = 1; i < kMax; i++) {
      const Rec& a = recs_[i];
      const Rec& b = recs_[slot];
      if ((a.gone && !b.gone) || (a.gone == b.gone && (int32_t)(a.heard_ms - b.heard_ms) < 0)) slot = i;
    }
    return slot;
  }
  void save() {
    uint8_t* buf = (uint8_t*)malloc(kMax * (TeamWire::kMaxPayload + 1));
    if (!buf) return;
    size_t n = 0;
    for (const Rec& r : recs_) {
      if (!r.used || !r.len) continue;
      buf[n++] = r.len;
      memcpy(buf + n, r.raw, r.len);
      n += r.len;
    }
    io_.writeFile("teamreports", buf, n);
    free(buf);
  }
  void load() {
    const size_t cap = kMax * (TeamWire::kMaxPayload + 1);
    uint8_t* buf = (uint8_t*)malloc(cap);
    if (!buf) return;
    size_t n = 0;
    if (io_.readFile("teamreports", buf, cap, &n)) {
      loading_ = true;
      for (size_t o = 0; o < n;) {
        const size_t len = buf[o++];
        if (!len || o + len > n) break;
        onPayload(buf + o, len);
        o += len;
      }
      loading_ = false;
    }
    free(buf);
  }
};

}  // namespace teammap
