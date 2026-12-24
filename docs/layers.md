# Map layers (prototype)

Building below and above the ground, as one system.

## How it works

* A tile index has a layer in its upper bits. Layer 0 is the ordinary map. Every other layer is a flat plane at one fixed height, from 16 below sea level to 46 above it.
* A tile on a plane below the ground is a tunnel; a tile on a plane above it is a bridge. Only the comparison with the surface height differs.
* Ramps join two planes, or a plane and the surface. A ramp belongs to the plane of its low end.
* `TrackStep()` in `src/layer_map.h` answers "which tile comes next along the track?". Trains, signals, path reservation and the pathfinder all use it.
* Memory for the layers is only used where something is built. Savegames get a `LAYR` chunk with just the tiles in use.
* Digging costs more with depth, and supports cost more with height.

* Level track can run into a hillside or off a hilltop. It then takes up the surface tile, just like a ramp that breaks through the ground.

## The track builder

The button with the yellow line in the railway toolbar opens it (`src/track_builder.h`, `track_builder.cpp` for the rules, `track_builder_gui.cpp` for the window).

* It works from a `TrackHead`: the edge where the next piece starts, its height and the way the track is going. Every button acts on that place.
* New track: a ghost of the first piece follows the mouse. "Start lower" and "Start higher", or Shift and moving the mouse, change the height; Ctrl takes over the height of what is pointed at.
* End of track: a ghost of the next piece, with its real price because the building command itself is asked. Build adds it and moves on. Remove takes the last piece away and offers the same one again.
* Selected piece: click on any track, or walk with Back and Forward. Choosing a direction or a slope starts a branch there.
* "Follow the ground" goes up and down with the hills. "Level" goes through them and over valleys.
* The view goes below ground and comes back by itself.
* The idea of building from a moving cursor comes from RollerCoaster Tycoon and OpenRCT2. No code was taken from either, and OpenRCT2 has a licence (GPL version 3) that would not allow it here.

Keys while the window is in front: 4/Q left, W ahead, 6/E right, 2/D down, F level, 8/G up, H follow, 5/Enter build, 0/Backspace remove, comma and full stop to walk, slash to turn around, N new track.

## Trying it

* `[` and `]` look one level lower or higher, `\` returns to the surface.
* In that view the normal railway tools build at the chosen height. The tunnel tool builds a ramp that fits on to the track next to it; with Ctrl it goes up towards the side of the tile that is clicked.
* Console: `layer_demo` builds an example below and next to a town, `layer_status` lists the trains and stations, `layer <height>` changes the view. `layer_test <name>` tries to break the example; `layer_test builder` lets the track builder wander over the map and `layer_test hill` runs a train through a hill.
* Every push to this branch builds the web version, and a change to `prototype-mac.yml` builds the Mac app.

## Not done yet

* Rail only: no roads, trams or canals on layers.
* One station cannot have platforms on several levels.
* No layers on maps of more than 1024x1024 tiles (512x512 in the web version).
* Placeholder graphics for ramps, supports and the cutaway view. No smoke below ground.
* Scripts and AIs do not know about layers.
* Savegames with layers cannot be opened by the official game.

OpenTTD itself does not accept contributions written by AI tools (see `AGENTS.md`). This work is for this fork only.
