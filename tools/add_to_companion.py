#!/usr/bin/env python3
"""Adds the team map to a MeshCore checkout's companion radio firmware.

    python3 tools/add_to_companion.py <path to MeshCore>

It edits examples/companion_radio/main.cpp only (a few lines, each marked
"meshcore-teammap"), and is safe to run twice. Then add this library to the
board's build (see docs/INTEGRATION.md) and build as usual. To undo it:
git checkout examples/companion_radio/main.cpp in the MeshCore checkout.
"""
import pathlib
import sys

MARK = "meshcore-teammap"

GLOBALS = """#include <TeamMapCompanion.h>   // meshcore-teammap
teammap::Companion<MyMesh, FILESYSTEM> team_map(the_mesh, board, sensors, *store.getPrimaryFS(),
                                                the_mesh.getNodePrefs()->node_name);   // meshcore-teammap

"""

SETUP = """#ifdef DISPLAY_CLASS   // meshcore-teammap
  team_map.begin(&ui_task);
#else
  team_map.begin(nullptr);
#endif
"""


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__.strip())
        return 2
    path = pathlib.Path(sys.argv[1]) / "examples" / "companion_radio" / "main.cpp"
    src = path.read_text()
    if MARK in src:
        print(f"{path}: already has the team map")
        return 0
    anchors = {
        "globals": "/* END GLOBAL OBJECTS */",
        "setup": "  board.onBootComplete();\n",
        "loop": "  the_mesh.loop();\n",
    }
    for what, a in anchors.items():
        if src.count(a) != 1:
            print(f"{path}: can't find where the {what} go ({a.strip()!r} found {src.count(a)} times). "
                  "MeshCore changed: add the lines by hand, see docs/INTEGRATION.md")
            return 1
    src = src.replace(anchors["globals"], GLOBALS + anchors["globals"])
    src = src.replace(anchors["setup"], SETUP + anchors["setup"])
    src = src.replace(anchors["loop"], anchors["loop"] + "  team_map.loop();   // meshcore-teammap\n")
    path.write_text(src)
    print(f"{path}: team map added")
    return 0


if __name__ == "__main__":
    sys.exit(main())
