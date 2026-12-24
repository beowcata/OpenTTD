/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file layer_map.h Map layers: building below and above the surface.
 *
 * Every tile index has a layer in its upper bits. Layer 0 is the ordinary surface map, and any other layer is a flat plane at
 * one fixed height. A tile on a plane below the ground is a tunnel, a tile on a plane above it is a bridge: the data and the
 * rules are the same, and only the comparison with the surface height differs. An empty layer tile is TileType::Clear.
 *
 * The planes are joined by ramps. A ramp belongs to the plane of its low end, and stores its uphill direction in the (otherwise
 * unused) height byte of the tile.
 */

#ifndef LAYER_MAP_H
#define LAYER_MAP_H

#include "tile_map.h"
#include "tilearea_type.h"
#include "command_type.h"

/**
 * Is this tile a ramp between two planes?
 * @param t The tile.
 * @return Whether the tile is a ramp on a layer.
 */
inline bool IsLayerRamp(TileIndex t)
{
	return IsLayerTile(t) && Tile(t).height() != 0;
}

/**
 * Get the direction in which a ramp goes up.
 * @param t The ramp.
 * @return The uphill direction.
 */
inline DiagDirection GetLayerRampDirection(TileIndex t)
{
	assert(IsLayerRamp(t));
	return static_cast<DiagDirection>(Tile(t).height() - 1);
}

/**
 * Is there nothing built on this layer tile?
 * @param t The tile, which may be INVALID_TILE.
 * @return Whether the tile is empty (or not on a layer at all).
 */
inline bool IsLayerTileEmpty(TileIndex t)
{
	return !IsLayerTile(t) || IsTileType(t, TileType::Clear);
}

TileIndex LayeredStep(TileIndex tile, DiagDirection dir);

/**
 * Get the tile that track continues on when leaving a tile. Use this rather than TileAddByDiagDir wherever tracks are followed.
 * @param tile The tile being left.
 * @param dir The direction in which it is left.
 * @return The next tile, which may be on another layer. At a cliff, that is an empty tile on a layer.
 */
inline TileIndex TrackStep(TileIndex tile, DiagDirection dir)
{
	if (!Map::HasLayers() && !Map::HasShapes()) return TileAddByDiagDir(tile, dir);
	return LayeredStep(tile, dir);
}

TileIndex GetTrackThroughSurface(TileIndex surface);
bool IsLayerTileExposed(TileIndex tile);
CommandCost ClearForLayerTile(DoCommandFlags flags, TileIndex tile);
CommandCost CheckLayersForNewSurface(TileIndex surface, int z_min, int z_max);
Money GetLayerBuildCost(TileIndex tile);
TileArea SurfaceArea(TileArea area);
bool IsLayerDeckAbove(TileIndex surface);
bool IsLayerTileInWay(TileIndex surface, int z);
bool HasTrackToEdge(TileIndex tile, DiagDirection edge);

/** Height of the plane that is shown and built on, or #LAYER_VIEW_OFF for the ordinary view. Local to each client. */
extern int _layer_view;
static constexpr int LAYER_VIEW_OFF = INT_MAX;

/** Is the client looking at a plane rather than at the surface? @return True iff so. */
inline bool IsLayerViewActive() { return _layer_view != LAYER_VIEW_OFF; }
void SetLayerView(int height);
TileIndex ViewTileVirtXY(uint x, uint y);

#endif /* LAYER_MAP_H */
