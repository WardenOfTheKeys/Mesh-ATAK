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

  // CASEVAC and reports: the bytes as MeshCore Open TAK's team_casevac_wire.dart /
  // team_wire.dart lay them out, then across the air and withdrawn.
  {
    teammap::Casevac c;
    const uint8_t k[4] = {0x01, 0x02, 0x03, 0x04};
    memcpy(c.key4, k, 4);
    c.id = 0x0A0B0C0D; c.lat = 1.5; c.lon = -2.25; c.time = 0x65000000;
    snprintf(c.frequency, sizeof c.frequency, "146.52");
    snprintf(c.callsign, sizeof c.callsign, "MEDIC");
    c.urgent = 1; c.priority = 2; c.equipment = 0x02; c.litter = 1; c.ambulatory = 2;
    c.security = 1; c.marking = 2; snprintf(c.markingDetail, sizeof c.markingDetail, "red");
    c.usCivilian = 3; c.terrain = 0x04; c.nbc = 0;
    snprintf(c.place, sizeof c.place, "trailhead"); snprintf(c.remarks, sizeof c.remarks, "leg");
    uint8_t buf[TeamWire::kMaxPayload];
    const size_t n = teammap::encode(c, buf, sizeof buf);
    const uint8_t want[] = {0x43, 1, 2, 3, 4, 0x0A, 0x0B, 0x0C, 0x0D, 0,
                            0x00, 0xE4, 0xE1, 0xC0,   // 1.5e7
                            0xFE, 0xA8, 0xAD, 0x60,   // -2.25e7
                            0x65, 0, 0, 0,
                            6, '1', '4', '6', '.', '5', '2', 5, 'M', 'E', 'D', 'I', 'C',
                            1, 0, 2, 0, 0, 0x02, 1, 2, 1, 2, 3, 'r', 'e', 'd',
                            0, 3, 0, 0, 0, 0, 0x04, 0,
                            9, 't', 'r', 'a', 'i', 'l', 'h', 'e', 'a', 'd', 3, 'l', 'e', 'g'};
    CHECK(n == sizeof want && !memcmp(buf, want, n));
    teammap::Casevac back;
    CHECK(teammap::parse(buf, n, back) && back.id == c.id && back.priority == 2 && back.usCivilian == 3 &&
          !strcmp(back.remarks, "leg") && back.lat == 1.5 && !strcmp(back.precedence(), "URGENT"));

    teammap::Report r;
    memcpy(r.key4, k, 4);
    r.id = 7; r.kind = 1; r.urgency = 3; r.affiliation = 1; r.lat = 0; r.lon = 0; r.observed = 1;
    r.people = 4; snprintf(r.activity, sizeof r.activity, "road washed out");
    const size_t rn = teammap::encode(r, buf, sizeof buf);
    const uint8_t rwant[] = {0x52, 1, 2, 3, 4, 0, 0, 0, 7, 0x13, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 4,
                             0, 0, 15, 'r', 'o', 'a', 'd', ' ', 'w', 'a', 's', 'h', 'e', 'd', ' ', 'o', 'u', 't', 0, 0, 0};
    CHECK(rn == sizeof rwant && !memcmp(buf, rwant, rn));
    teammap::Report rb;
    CHECK(teammap::parse(buf, rn, rb) && rb.general() && rb.urgency == 3 && !strcmp(rb.activity, "road washed out"));

    // Over the air: a's request reaches b, once; then a withdraws it.
    a.enable("ops", "Alpha-1");
    teammap::Casevac mine;
    mine.urgent = 1;
    snprintf(mine.remarks, sizeof mine.remarks, "fall");
    CHECK(a.sendCasevac(mine));
    CHECK(b.reports.count(teammap::kCasevac) == 1 && b.casevacHeard == 1);
    CHECK(a.reports.count(teammap::kCasevac) == 1);   // our own is listed too
    teammap::Casevac seenC;
    int cs = -1;
    for (int i = 0; i < teammap::TeamReports::kMax && cs < 0; i++) if (b.reports.casevac(i, seenC)) cs = i;
    CHECK(cs >= 0 && !strcmp(seenC.callsign, "Alpha-1") && seenC.lat > 47.5);
    CHECK(a.withdrawCasevac(mine));
    CHECK(b.reports.count(teammap::kCasevac) == 0 && b.casevacHeard == 1);
    teammap::Report rep;
    snprintf(rep.activity, sizeof rep.activity, "2 trucks northbound");
    rep.vehicles = 2;
    CHECK(a.sendReport(rep));
    CHECK(b.reports.count(teammap::kReport) == 1 && b.reportsHeard == 1);
    teammap::TeamMap b5(ib);
    b5.begin();
    CHECK(b5.reports.count(teammap::kReport) == 1 && b5.reports.count(teammap::kCasevac) == 0);
  }

  // One-link join: Open TAK's link, found inside a message.
  {
    const uint8_t sec[16] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                             0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    char link[teammap::TeamMap::kInviteMax];
    CHECK(teammap::TeamMap::inviteLink("Red Team", sec, link, sizeof link) > 0);
    CHECK(!strcmp(link, "meshcore://team/join?n=Red%20Team&s=00112233445566778899aabbccddeeff"));
    CHECK(teammap::TeamMap::inviteLink("#public", sec, link, sizeof link) == 0);
    char msg[200];
    snprintf(msg, sizeof msg, "Join us: %s see you there", link);
    teamsetup::Setup su;
    CHECK(teammap::TeamMap::findInvite(msg, su));
    CHECK(!strcmp(su.team.name, "Red Team") && !memcmp(su.team.secret, sec, 16));
    CHECK(!teammap::TeamMap::findInvite("no link here", su));
    CHECK(!teammap::TeamMap::findInvite("meshcore://team/join?n=x&s=zz", su));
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
