# Mesh-ATAK

A free, ATAK-style team map for **any MeshCore radio**. Teammates see where everyone is, share pins (a hazard, water, a meeting point) and send a team SOS. It all goes over one private MeshCore channel, with no internet, no cell service and nothing to buy.

It speaks the same radio language as:

- **ATAK** on Android (free on Google Play), with the free **[MeshCore Open TAK](https://github.com/jade-on-mesh/meshcore-open-tak)** app and its ATAK plugin
- **[Wadamesh-tak](https://github.com/jade-on-mesh/wadamesh)** radios with screens (T-Deck, T-LoRa Pager, ThinkNode M9 and others)
- **RabbitMesh** T-Decks with the Team tool
- people using the **MeshCore TEAM** app on the same channel

So a radio with this add-on, an ATAK phone and a T-Deck on the same team channel all see each other.

## It's opt-in

This is an add-on, not part of any firmware. Nothing changes on a radio unless someone builds the firmware with it, and even then it stays silent until a team channel is set. Regular MeshCore users on other channels never see it.

## Do I even need it?

**For a phone user: no.** Any MeshCore radio on regular firmware already carries team traffic for a phone running MeshCore Open TAK. The phone does the work, and the radio just passes the messages along.

**You want this add-on when the radio should be on the team by itself:**

- a radio with GPS on a dog, a vehicle or a hiker's pack, showing up on everyone's map with no phone paired
- a firmware with its own screen that wants to show the team map (like RabbitMesh does)
- a radio that should keep the team's pins and alerts while no phone is connected

## What it does

| | |
|---|---|
| **Position** | Sends the radio's GPS position (or the one set in the app) once it has moved 75 m, at most every 45 seconds, and every 10 minutes while it stays put, so the channel stays quiet. With no position it still says "here, no position". |
| **Teammates** | Keeps everyone heard: callsign, role, colour, status, battery, position and when last heard (live for 25 minutes, stale up to an hour, then lost). |
| **Pins** | Keeps the team's pins and can drop new ones. |
| **Routes and drawings** | Keeps routes (and can follow one, turn by turn) and the lines, areas and circles teammates draw in ATAK, so a radio with a screen can show them. |
| **CASEVAC and reports** | Sends and keeps 9-line CASEVAC requests (ATAK shows them as a MEDEVAC), SALUTE reports and plain "something to know, here" reports, in MeshCore Open TAK's own format. They can be withdrawn. |
| **One-link join** | Makes and reads MeshCore Open TAK's team link (`meshcore://team/join?n=…&s=…`), the same one its QR codes carry. Send it in a message and the other radio (or phone) offers to join. |
| **SOS** | Sends an alert three times (now, after 15 s, after 45 s), then with every position until cancelled. A teammate's alert can sound a buzzer or light an LED (`onAlarm`). |
| **Safe channels only** | The Public channel and `#hashtag` channels are refused, because anyone can listen to those. |
| **Small** | Every message fits one MeshCore packet (at most 163 bytes), sent as channel data (type `0x5654`), so it doesn't show as chat. |

## Adding it to a firmware

The quick way, for MeshCore's own companion radio firmware on any board:

```bash
git clone https://github.com/meshcore-dev/MeshCore
python3 tools/add_to_companion.py MeshCore        # adds about 10 lines to its main.cpp
ln -s "$PWD" MeshCore/lib/Mesh-ATAK        # or add this repo to the board's lib_deps
cd MeshCore && pio run -e Heltec_v3_companion_radio_ble -t upload
```

To have the radio join a team from its first start, build with
`-D TEAMMAP_CHANNEL=\"ops\"` (and optionally `-D TEAMMAP_CALLSIGN=\"Rover\"`), and join a private channel called `ops` from the MeshCore app.

For other firmwares, and the details, see **[docs/INTEGRATION.md](docs/INTEGRATION.md)**.

Checked so far: it builds into MeshCore's companion firmware for the Heltec V3 (ESP32-S3) and the RAK4631 (nRF52), and the tests below pass. It has **not been tested on real radios yet**.

## Tests

```bash
test/run.sh
```

These tests check the radio format against the same sample bytes MeshCore Open TAK's own tests use, check MeshCore TEAM's text lines, and have two pretend radios swap positions, pins and an SOS. GitHub runs them on every push, and also builds the Heltec V3 and RAK4631 firmware with the add-on.

## Credits and licence

GPL-3.0-or-later. The team format and its rules (`src/team/`) are Wadamesh-tak's own, by Kaj Schittecat and the wadamesh contributors (GPL-3.0), kept unchanged so every team app agrees on the bytes. The format is MeshCore Open TAK's (MIT). Built for [MeshCore](https://github.com/meshcore-dev/MeshCore) (MIT). See [NOTICE](NOTICE).
