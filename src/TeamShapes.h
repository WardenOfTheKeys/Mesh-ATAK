// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The team's drawings: lines, freehand, polygons, rectangles and circles drawn
// in ATAK or MeshCore Open TAK and shared on the team channel (TeamWire shape
// messages, 0x44). Routes go to team::Core (which follows them); everything
// else is kept here, so a radio with a screen can draw it.
//
// Kept as they arrived (at most one packet each) and parsed when drawn. A newer
// edit wins; a delete is kept as a marker so a late copy doesn't bring it back.
// Saved in the file "teamshapes".

#include <new>
#include <stdlib.h>
#include <string.h>

#include "team/TeamCore.h"

namespace teammap {

class TeamShapes {
 public:
  static constexpr int kMax = 16;
  // Shape kinds, the app's order (TeamWire::kShapeRoute is 5).
  enum Kind : uint8_t { Line = 0, Freehand = 1, Polygon = 2, Rectangle = 3, Circle = 4 };

  explicit TeamShapes(team::Io& io) : io_(io) {}

  void begin() { load(); }

  // A shape payload heard on the team channel. True when it changed something.
  bool onPayload(const uint8_t* p, size_t n) {
    if (n < 2 || n > TeamWire::kMaxPayload || p[0] != TeamWire::kShape) return false;
    TeamWire::Shape* s = parsed(p, n);
    if (!s) return false;
    bool changed = false;
    if (!s->isRoute()) {
      int slot = find(s->key4, s->id);
      if (slot >= 0) {
        Rec& r = recs_[slot];
        // A newer edit wins; at the same time, a delete wins.
        if (s->time > r.time || (s->time == r.time && s->deleted && !r.deleted)) {
          put(r, *s, p, n);
          changed = true;
        }
      } else if (!s->deleted) {
        slot = freeSlot();
        put(recs_[slot], *s, p, n);
        changed = true;
      }
    }
    free(s);
    if (changed) { save(); io_.changed(); }
    return changed;
  }

  // The live shape in slot i (0..kMax-1), parsed into `out`; false for an empty or
  // deleted slot. A Shape is large (about 1 KB): keep one around, not on a small stack.
  bool shape(int i, TeamWire::Shape& out) const {
    if (i < 0 || i >= kMax || !recs_[i].used || recs_[i].deleted) return false;
    out = TeamWire::Shape();
    return TeamWire::parse(recs_[i].raw, recs_[i].len, out) && !out.deleted;
  }
  int count() const {
    int n = 0;
    for (const Rec& r : recs_) if (r.used && !r.deleted) n++;
    return n;
  }

 private:
  struct Rec {
    bool used = false, deleted = false;
    uint8_t key4[4] = {0};
    uint32_t id = 0, time = 0;
    uint8_t len = 0;
    uint8_t raw[TeamWire::kMaxPayload] = {0};
  };
  team::Io& io_;
  Rec recs_[kMax];
  bool loading_ = false;

  static TeamWire::Shape* parsed(const uint8_t* p, size_t n) {
    TeamWire::Shape* s = (TeamWire::Shape*)malloc(sizeof(TeamWire::Shape));
    if (!s) return nullptr;
    new (s) TeamWire::Shape();
    if (!TeamWire::parse(p, n, *s)) { free(s); return nullptr; }
    return s;
  }
  int find(const uint8_t key4[4], uint32_t id) const {
    for (int i = 0; i < kMax; i++)
      if (recs_[i].used && recs_[i].id == id && !memcmp(recs_[i].key4, key4, 4)) return i;
    return -1;
  }
  int freeSlot() const {
    for (int i = 0; i < kMax; i++) if (!recs_[i].used) return i;
    int slot = 0;   // full: the oldest goes, deleted ones first
    for (int i = 1; i < kMax; i++) {
      const Rec& a = recs_[i];
      const Rec& b = recs_[slot];
      if ((a.deleted && !b.deleted) || (a.deleted == b.deleted && a.time < b.time)) slot = i;
    }
    return slot;
  }
  static void put(Rec& r, const TeamWire::Shape& s, const uint8_t* p, size_t n) {
    r.used = true;
    r.deleted = s.deleted;
    memcpy(r.key4, s.key4, 4);
    r.id = s.id;
    r.time = s.time;
    r.len = (uint8_t)n;
    memcpy(r.raw, p, n);
  }
  // "/teamshapes": [len u8][payload as it arrived] ...
  void save() {
    if (loading_) return;
    uint8_t* buf = (uint8_t*)malloc(kMax * (TeamWire::kMaxPayload + 1));
    if (!buf) return;
    size_t n = 0;
    for (const Rec& r : recs_) {
      if (!r.used || !r.len) continue;
      buf[n++] = r.len;
      memcpy(buf + n, r.raw, r.len);
      n += r.len;
    }
    io_.writeFile("teamshapes", buf, n);
    free(buf);
  }
  void load() {
    const size_t cap = kMax * (TeamWire::kMaxPayload + 1);
    uint8_t* buf = (uint8_t*)malloc(cap);
    if (!buf) return;
    size_t n = 0;
    if (io_.readFile("teamshapes", buf, cap, &n)) {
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
