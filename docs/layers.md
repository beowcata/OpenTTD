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

## The land

* The corners of the land are normally shared: a tile stores its northern corner and finds the others at its neighbours. A tile can also have a shape of its own (`Map::Shape`), and then it does not have to meet its neighbours. Where it does not, there is a cliff.
* Everything that asks for a slope or a height gets the right answer without knowing about this. `IsCliffBetween()` in `src/land_shape.h` is for what goes from one tile to the next, and `TrackStep()` takes account of it.
* Land that has been made even again goes back to shared corners by itself, so that a map does not fill up with special cases.
* The land tool replaces raising, lowering and levelling in the landscaping toolbar. It moves whole squares or single corners, in areas of up to 10x10. "Slope the land around it" is the old way, where the neighbours come along.
* Towns, industries and scripts still use the old command, and work with shared corners.
* Savegames get a `SHAP` chunk with the tiles that have a shape of their own.
* The idea of moving squares and corners separately comes from RollerCoaster Tycoon and OpenRCT2. No code was taken from either.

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
* In that view the normal railway tools build at the chosen height. The bridge and tunnel buttons for railways are gone, because the track builder makes both; they only come back on maps that are too large for layers.
* Console: `layer_demo` builds an example below and next to a town, `layer_status` lists the trains and stations, `layer <height>` changes the view. `layer_test <name>` tries to break the example; `layer_test builder` lets the track builder wander over the map and `layer_test hill` runs a train through a hill. `layer_test land` reshapes land all over the map, and `layer_test vehicles` sends a bus and a ship to a cliff.
* Every push to this branch builds the web version, and a change to `prototype-mac.yml` builds the Mac app.

## Not done yet

* Rail only: no roads, trams or canals on layers.
* One station cannot have platforms on several levels.
* No layers or cliffs on maps of more than 1024x1024 tiles (512x512 in the web version).
* Placeholder graphics for ramps, supports, cliffs and the cutaway view. No smoke below ground.
* Scripts and AIs do not know about layers.
* Savegames with layers cannot be opened by the official game.

OpenTTD itself does not accept contributions written by AI tools (see `AGENTS.md`). This work is for this fork only.
