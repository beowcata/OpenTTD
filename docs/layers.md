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
* In that view the normal railway tools build at the chosen height. The tunnel tool builds a ramp that goes up towards the side of the tile that is clicked.
* Console: `layer_demo` builds an example below and next to a town, `layer_status` lists the trains and stations, `layer <height>` changes the view.

## Not done yet

* Rail only: no roads, trams or canals on layers, and no depots or waypoints that have been tested there.
* One station cannot have platforms on several levels.
* No layers on maps of more than 1024x1024 tiles.
* Placeholder graphics for ramps, supports and the cutaway view. No smoke below ground.
* Removing things, bankruptcy, multiplayer and electrified rail on layers need testing.
* Scripts and AIs do not know about layers.
* Savegames with layers cannot be opened by the official game.

OpenTTD itself does not accept contributions written by AI tools (see `AGENTS.md`). This work is for this fork only.
