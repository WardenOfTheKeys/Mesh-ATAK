# Adding the team map to a MeshCore firmware

There are three ways in, from least work to most.

## 1. MeshCore's companion radio firmware (any board)

`tools/add_to_companion.py <MeshCore checkout>` does this for you. By hand, the lines go in `examples/companion_radio/main.cpp`. Nothing else in MeshCore changes.

**With the global objects**, after `MyMesh the_mesh(...)`:

```cpp
#include <TeamMapCompanion.h>
teammap::Companion<MyMesh, FILESYSTEM> team_map(the_mesh, board, sensors, *store.getPrimaryFS(),
                                                the_mesh.getNodePrefs()->node_name);
```

**At the end of `setup()`**, after the UI task has set its listener:

```cpp
#ifdef DISPLAY_CLASS
  team_map.begin(&ui_task);
#else
  team_map.begin(nullptr);
#endif
```

**In `loop()`**, after `the_mesh.loop();`:

```cpp
  team_map.loop();
```

**Then add the library to the build.** Use one of these:

- `lib_deps = https://github.com/WardenOfTheKeys/Mesh-ATAK` in the board's environment
- a link to it in MeshCore's `lib/` folder

**How it fits in.** `Companion` puts itself in as MyMesh's listener and passes every event on to the listener that was there before (the screen's UI task on boards with one). So the phone app, the screen and the companion protocol all behave exactly as before. MeshCore TEAM's tracking lines (`#TEL:` and so on) are kept off the screen but still go to the phone, as on stock firmware.

**Switching it on.** A team only starts when it has a channel. Build with

```ini
build_flags = ${...} -D TEAMMAP_CHANNEL=\"ops\" -D TEAMMAP_CALLSIGN=\"Rover\"
```

and join a private channel called `ops` from the MeshCore app. The setting is saved on the radio. Without `TEAMMAP_CHANNEL` the radio stays silent until your own code calls `team_map.team.enable("ops")`.

**Where the position comes from.** It uses the board's GPS (`sensors.getLocationProvider()`) when it has a fix. Otherwise it uses the position set in the MeshCore app (`sensors.node_lat/node_lon`). With neither, it beacons "here, no position".

**Alerts.** For a buzzer or an LED when a teammate sends an SOS:

```cpp
team_map.io.onAlarm = [](const team::AlertRec& a) { /* buzz */ };
```

## 2. Another firmware built on BaseChatMesh

Use `teammap::MeshCoreIo` (`TeamMapMeshCore.h`) and `teammap::TeamMap` (`TeamMap.h`) yourself. This is what a firmware with its own screen would do:

```cpp
#include <TeamMapMeshCore.h>

teammap::MeshCoreIo<FILESYSTEM> team_io(the_mesh, board, sensors, SPIFFS, prefs.node_name);
teammap::TeamMap team(team_io);

// setup, after the mesh and file system are up
team.begin();

// loop
team.loop();

// in your MyMesh::onChannelDataRecv(channel, pkt, data_type, data, len)
char name[33];
if (teammap::channelName(*this, channel, name, sizeof name)) team.onChannelData(name, data_type, data, len);

// in your MyMesh::onChannelMessageRecv(channel, pkt, ts, text): skip showing it when this is true
if (teammap::channelName(*this, channel, name, sizeof name) && team.onChannelText(name, text, ts)) return;
```

## 3. Anything else

Write your own `team::Io` (`src/team/TeamCore.h`). It covers the clock, a random number, your key and name, the position, the battery, the channel, sending, two small files, and "something changed". Then hand it to `teammap::TeamMap`. `test/teammap_test.cpp` has a complete one that runs on a computer.

## What the team knows

`team.core` (a `team::Core`) holds it all:

- `member(i)` (up to 32) and `freshness(m)`: teammates, and whether they're live, stale or lost
- `marker(i)` (up to 64): pins. `putMarker(nullptr, kind, lat, lon, "label", "note")` drops one and `deleteMarker(m)` removes it.
- `alert(i)`, `firstUnacked()` and `acknowledge(r)`: teammates' alerts. `raiseAlert(0, "note")` sends your own SOS, and `cancelAlert()` ends it.
- `route(i)` and `routeShape(i, shape)`: shared routes. `followRoute(i, reverse)` follows one with turn cues.
- `team.shapes` (a `teammap::TeamShapes`), not `core`: the lines, areas and circles teammates drew. `shape(i, out)` parses slot `i` into `out` (a large struct, so keep one around).
- `team.reports` (a `teammap::TeamReports`): CASEVAC requests and reports. `team.sendCasevac(c)` and `team.sendReport(r)` send them, and `withdrawCasevac` and `withdrawReport` take them back. `team.casevacHeard` goes up when a teammate's new request arrives.
- `cfg`: the settings (channel, callsign, role, colour, status, share my position). Call `identityChanged()` after changing them.

## Files on the radio

The add-on keeps six small files in the firmware's file system: `/teamcfg`, `/teampins`, `/teamroles`, `/teamroutes`, `/teamshapes` and `/teamreports`. Together they are at most about 16 KB.
