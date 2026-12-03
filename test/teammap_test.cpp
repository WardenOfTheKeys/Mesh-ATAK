// Two radios on a pretend mesh: what one sends, the other hears. Checks the
// front door (TeamMap) end to end: off until enabled, positions, pins, SOS,
// the wrong channel ignored, and MeshCore TEAM lines kept out of chat.
//
//   g++ -std=c++17 -I src test/teammap_test.cpp src/team/TeamCore.cpp -o teammap_test && ./teammap_test

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>

#include "../src/TeamMap.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

struct Air;   // the pretend mesh

class FakeIo : public team::Io {
 public:
  FakeIo(Air* air, uint8_t id, const char* name) : air_(air), name_(name) { memset(key_, id, sizeof key_); }
  uint32_t* clock = nullptr;
  bool has_fix = true;
  double lat = 47.6, lon = -122.3;
  std::map<std::string, std::vector<uint8_t>> files;
  std::vector<std::string> channels{"Public", "ops"};
  int alarms = 0;

  uint32_t nowMs() override { return *clock; }
  uint32_t epoch() override { return 1764800000UL + *clock / 1000; }
  uint32_t random32() override { return 12345; }
  void selfKey4(uint8_t out[4]) override { memcpy(out, key_, 4); }
  const char* nodeName() override { return name_; }
  bool fix(team::Fix& f) override {
    if (!has_fix) return false;
    f = team::Fix();
    f.lat = lat; f.lon = lon; f.gps = true; f.accuracy_m = 5;
    return true;
  }
  int batteryPct() override { return 80; }
  bool channelOk(const char* name) override {
    for (auto& c : channels) if (c == name) return true;
    return false;
  }
  bool send(const char* channel, const uint8_t* data, size_t len) override;
  bool readFile(const char* name, uint8_t* buf, size_t cap, size_t* len) override {
    auto it = files.find(name);
    if (it == files.end() || it->second.size() > cap) return false;
    memcpy(buf, it->second.data(), it->second.size());
    *len = it->second.size();
    return true;
  }
  bool writeFile(const char* name, const uint8_t* data, size_t len) override {
    files[name] = std::vector<uint8_t>(data, data + len);
    return true;
  }
  void changed() override {}
  void alarm(const team::AlertRec&) override { alarms++; }
  int sent = 0;

 private:
  Air* air_;
  const char* name_;
  uint8_t key_[4];
};

struct Air {
  std::vector<teammap::TeamMap*> radios;
  std::vector<FakeIo*> ios;
  void carry(FakeIo* from, const char* channel, const uint8_t* d, size_t n) {
    for (size_t i = 0; i < radios.size(); i++)
      if (ios[i] != from) radios[i]->onChannelData(channel, teammap::kDataType, d, n);
  }
};

bool FakeIo::send(const char* channel, const uint8_t* data, size_t len) {
  sent++;
  air_->carry(this, channel, data, len);
  return true;
}

static int members(teammap::TeamMap& t) {
  int n = 0;
  for (int i = 0; i < team::kMaxMembers; i++) if (t.core.member(i)) n++;
  return n;
}
static int pins(teammap::TeamMap& t) {
  int n = 0;
  for (int i = 0; i < team::kMaxMarkers; i++) if (t.core.marker(i)) n++;
  return n;
}

int main() {
  uint32_t now = 1000;
  Air air;
  FakeIo ia(&air, 0xA1, "alpha"), ib(&air, 0xB2, "bravo");
  ia.clock = ib.clock = &now;
  ib.lat = 47.61;
  teammap::TeamMap a(ia), b(ib);
  air.radios = {&a, &b};
  air.ios = {&ia, &ib};
  a.begin();
  b.begin();

  // Off until switched on: nothing on the air.
  for (int i = 0; i < 10; i++) { now += 1000; a.loop(); b.loop(); }
  CHECK(ia.sent == 0 && ib.sent == 0);
  CHECK(!a.active());

  // On: each beacons, and each sees the other.
  a.enable("ops", "Alpha-1");
  b.enable("ops");
  CHECK(a.active() && b.active());
  for (int i = 0; i < 10; i++) { now += 1000; a.loop(); b.loop(); }
  CHECK(ia.sent >= 1 && ib.sent >= 1);
  CHECK(members(a) == 1 && members(b) == 1);
  team::Member* seen = nullptr;
  for (int i = 0; i < team::kMaxMembers && !seen; i++) seen = b.core.member(i);
  CHECK(seen && !strcmp(seen->pos.callsign, "Alpha-1"));
  CHECK(seen && seen->pos.lat > 47.59 && seen->pos.lat < 47.61);
  CHECK(seen && seen->pos.battery_pct == 80);
  // The settings were saved.
  CHECK(ia.files.count("teamcfg") == 1);

  // A pin dropped on one shows on the other.
  CHECK(a.core.putMarker(nullptr, 4, 47.605, -122.31, "Downed tree", "road blocked") != nullptr);
  CHECK(pins(b) == 1);
  TeamWire::Marker* pin = nullptr;
  for (int i = 0; i < team::kMaxMarkers && !pin; i++) pin = b.core.marker(i);
  CHECK(pin && !strcmp(pin->label, "Downed tree") && pin->kind == 4);

  // SOS: the other side is alarmed once, and it ends when cancelled.
  a.core.raiseAlert(0, "hurt ankle");
  for (int i = 0; i < 60; i++) { now += 1000; a.loop(); b.loop(); }
  CHECK(ib.alarms == 1);
  team::AlertRec* al = b.core.firstUnacked();
  CHECK(al && al->a.active && !strcmp(al->a.note, "hurt ankle"));
  a.core.cancelAlert();
  for (int i = 0; i < 30; i++) { now += 1000; a.loop(); b.loop(); }
  bool still = false;
  for (int i = 0; i < team::kMaxAlerts; i++) {
    team::AlertRec* r = b.core.alert(i);
    if (r && r->a.active) still = true;
  }
  CHECK(!still);

  // Another channel's data is ignored.
  {
    FakeIo ic(&air, 0xC3, "charlie");
    ic.clock = &now;
    teammap::TeamMap c(ic);
    c.begin();
    c.enable("ops");
    uint8_t buf[TeamWire::kMaxPayload];
    TeamWire::Position p;
    memset(p.key4, 0xC3, 4);
    p.lat = 1; p.lon = 2;
    snprintf(p.callsign, sizeof p.callsign, "elsewhere");
    const size_t n = TeamWire::encode(p, buf, sizeof buf);
    const int before = members(b);
    b.onChannelData("Public", teammap::kDataType, buf, n);
    CHECK(members(b) == before);
    b.onChannelData("ops", 0x1234, buf, n);   // not the team's data type
    CHECK(members(b) == before);
    b.onChannelData("ops", teammap::kDataType, buf, n);
    CHECK(members(b) == before + 1);
  }

  // MeshCore TEAM's tracking lines aren't chat; ordinary text is.
  CHECK(b.onChannelText("ops", "trailcam: #CAP:R:-:trailcam", now / 1000) == true);
  CHECK(b.onChannelText("ops", "alpha: on my way", now / 1000) == false);

  // Drawings: a teammate's polygon is kept, a route goes to the core, a newer delete removes it.
  {
    static TeamWire::Shape sh;
    static uint8_t buf[TeamWire::kMaxPayload];
    sh = TeamWire::Shape();
    memset(sh.key4, 0xA1, 4);
    sh.id = 77; sh.kind = teammap::TeamShapes::Polygon; sh.color = 5; sh.time = 1000;
    snprintf(sh.label, sizeof sh.label, "search area");
    sh.n = 4;
    const int32_t la[4] = {4760000, 4761000, 4761000, 4760000}, lo[4] = {-12230000, -12230000, -12229000, -12229000};
    memcpy(sh.lat5, la, sizeof la); memcpy(sh.lon5, lo, sizeof lo);
    size_t n = TeamWire::encode(sh, buf, sizeof buf);
    CHECK(n > 0);
    b.onChannelData("ops", teammap::kDataType, buf, n);
    CHECK(b.shapes.count() == 1);
    static TeamWire::Shape got;
    int slot = -1;
    for (int i = 0; i < teammap::TeamShapes::kMax && slot < 0; i++) if (b.shapes.shape(i, got)) slot = i;
    CHECK(slot >= 0 && got.n == 4 && !strcmp(got.label, "search area") && got.lat5[2] == 4761000);
    // Our own copy echoed back, or one on another channel: ignored.
    a.onChannelData("ops", teammap::kDataType, buf, n);
    CHECK(a.shapes.count() == 0);
    b.onChannelData("Public", teammap::kDataType, buf, n);
    CHECK(b.shapes.count() == 1);
    // An older edit doesn't win; a newer delete does, and stays deleted after a restart.
    sh.time = 900; snprintf(sh.label, sizeof sh.label, "old");
    n = TeamWire::encode(sh, buf, sizeof buf);
    b.onChannelData("ops", teammap::kDataType, buf, n);
    CHECK(b.shapes.shape(slot, got) && !strcmp(got.label, "search area"));
    // A route is the core's, not a drawing.
    sh.id = 78; sh.kind = TeamWire::kShapeRoute; sh.time = 1001;
    n = TeamWire::encode(sh, buf, sizeof buf);
    b.onChannelData("ops", teammap::kDataType, buf, n);
    CHECK(b.shapes.count() == 1);
    CHECK(b.core.route(0) != nullptr);
    teammap::TeamMap b3(ib);
    b3.begin();
    CHECK(b3.shapes.count() == 1);
    sh.id = 77; sh.kind = teammap::TeamShapes::Polygon; sh.time = 1100; sh.deleted = true;
    n = TeamWire::encode(sh, buf, sizeof buf);
    b.onChannelData("ops", teammap::kDataType, buf, n);
    CHECK(b.shapes.count() == 0);
    teammap::TeamMap b4(ib);
    b4.begin();
    CHECK(b4.shapes.count() == 0);
  }

  // Switched off: quiet again.
  a.disable();
  const int sentBefore = ia.sent;
  for (int i = 0; i < 700; i++) { now += 1000; a.loop(); }
  CHECK(ia.sent == sentBefore);

  // Settings survive a restart.
  teammap::TeamMap b2(ib);
  b2.begin();
  CHECK(b2.core.cfg.enabled && !strcmp(b2.core.cfg.channel, "ops"));

  if (fails) { printf("teammap: %d failed\n", fails); return 1; }
  printf("teammap: all passed\n");
  return 0;
}
