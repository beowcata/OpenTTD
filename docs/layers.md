# Map layers (prototype)

Building below and above the ground, as one system.

## How it works

* A tile index has a layer in its upper bits. Layer 0 is the ordinary map. Every other layer is a flat plane at one fixed height, from 16 below sea level to 46 above it.
* A tile on a plane below the ground is a tunnel; a tile on a plane above it is a bridge. Only the comparison with the surface height differs.
* Ramps join two planes, or a plane and the surface. A ramp belongs to the plane of its low end.
* `TrackStep()` in `src/layer_map.h` answers "which tile comes next along the track?". Trains, signals, path reservation and the pathfinder all use it.
* Memory for the layers is only used where something is built. Savegames get a `LAYR` chunk with just the tiles in use.
* Digging costs more with depth, and supports cost more with height.

## Trying it

* `[` and `]` look one level lower or higher, `\` returns to the surface.
* In that view the normal railway tools build at the chosen height. The tunnel tool builds a ramp that fits on to the track next to it; with Ctrl it goes up towards the side of the tile that is clicked.
* Console: `layer_demo` builds an example below and next to a town, `layer_status` lists the trains and stations, `layer <height>` changes the view. `layer_test <name>` tries to break the example.
* Every push to this branch builds the web version, and a change to `prototype-mac.yml` builds the Mac app.

## Not done yet

* Rail only: no roads, trams or canals on layers.
* One station cannot have platforms on several levels.
* No layers on maps of more than 1024x1024 tiles (512x512 in the web version).
* Placeholder graphics for ramps, supports and the cutaway view. No smoke below ground.
* Scripts and AIs do not know about layers.
* Savegames with layers cannot be opened by the official game.

OpenTTD itself does not accept contributions written by AI tools (see `AGENTS.md`). This work is for this fork only.
