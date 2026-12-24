/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file layer_map.cpp Map layers: building below and above the surface. */

#include "stdafx.h"
#include "layer_map.h"
#include "landscape.h"
#include "rail_map.h"
#include "rail.h"
#include "rail_cmd.h"
#include "rail_gui.h"
#include "landscape_cmd.h"
#include "tunnel_map.h"
#include "bridge_map.h"
#include "command_func.h"
#include "company_base.h"
#include "company_func.h"
#include "company_gui.h"
#include "economy_func.h"
#include "signal_func.h"
#include "gfx_func.h"
#include "viewport_func.h"
#include "slope_func.h"
#include "station_map.h"
#include "track_func.h"
#include "pathfinder/yapf/yapf_cache.h"

#include "table/strings.h"

#include "safeguards.h"

int _layer_view = LAYER_VIEW_OFF;

/**
 * Get the height of one edge of a surface tile, including foundations.
 * @param tile The surface tile.
 * @param edge The edge.
 * @param[out] height The height of the edge.
 * @return Whether the edge is level, so that track can cross it onto a plane.
 */
static bool GetSurfaceEdgeHeight(TileIndex tile, DiagDirection edge, int &height)
{
	if (!IsValidTile(tile)) return false;
	auto [slope, z] = GetFoundationSlope(tile);
	auto [z1, z2] = GetSlopePixelZOnEdge(slope, edge, z * static_cast<int>(TILE_HEIGHT));
	height = z1 / static_cast<int>(TILE_HEIGHT);
	return z1 == z2;
}

/**
 * Implementation of #TrackStep for maps that use layers.
 * @param tile The tile being left.
 * @param dir The direction in which it is left.
 * @return The next tile.
 */
TileIndex LayeredStep(TileIndex tile, DiagDirection dir)
{
	const TileIndex next = SurfaceTile(tile) + TileOffsByDiagDir(dir);
	const DiagDirection back = ReverseDiagDir(dir);

	/* At which height do we cross the edge? */
	int edge;
	if (IsLayerTile(tile)) {
		edge = LayerHeight(tile);
		if (IsLayerRamp(tile) && GetLayerRampDirection(tile) == dir) edge++;
	} else if (!GetSurfaceEdgeHeight(tile, dir, edge)) {
		return next;
	}

	/* Something on the plane at that height, or the top of a ramp on the plane below? */
	const TileIndex level = LayerTile(next, edge);
	if (!IsLayerTileEmpty(level) && (!IsLayerRamp(level) || GetLayerRampDirection(level) == dir)) return level;
	const TileIndex below = LayerTile(next, edge - 1);
	if (!IsLayerTileEmpty(below) && IsLayerRamp(below) && GetLayerRampDirection(below) == back) return below;

	/* From the surface to the surface, or out into the open. */
	if (!IsLayerTile(tile)) return next;
	int surface_edge;
	if (GetSurfaceEdgeHeight(next, back, surface_edge) && surface_edge == edge) return next;
	return level == INVALID_TILE ? next : level;
}

/**
 * Get the track on a layer that takes up a surface tile, because it breaks through the ground or stands on it.
 * That is any ramp that touches the ground, and any level track that runs into or off a slope.
 * @param surface The surface tile.
 * @return The layer tile, or INVALID_TILE when there is none.
 */
TileIndex GetTrackThroughSurface(TileIndex surface)
{
	if (!Map::HasLayers()) return INVALID_TILE;
	const int z_min = GetTileZ(surface);
	const int z_max = GetTileMaxZ(surface);
	for (int h = z_min - 1; h <= z_max; h++) {
		TileIndex t = LayerTile(surface, h);
		if (!IsLayerTileEmpty(t) && (IsLayerRamp(t) || (h >= z_min && z_min != z_max))) return t;
	}
	return INVALID_TILE;
}

/**
 * Can a layer tile be seen from the surface?
 * @param tile The layer tile.
 * @return True for everything above ground and for track that comes out of it.
 */
bool IsLayerTileExposed(TileIndex tile)
{
	return LayerHeight(tile) + (IsLayerRamp(tile) ? 1 : 0) >= GetTileZ(SurfaceTile(tile));
}

/**
 * Give the surface tile to a piece of track that breaks through it, or that stands on it.
 * @param flags Operation to perform.
 * @param tile The layer tile of the track.
 * @return The cost of clearing the surface, or an error.
 */
static CommandCost TakeSurfaceTile(DoCommandFlags flags, TileIndex tile)
{
	const TileIndex surface = SurfaceTile(tile);
	if (IsBridgeAbove(surface)) return CommandCost(STR_ERROR_MUST_DEMOLISH_BRIDGE_FIRST);
	if (IsTunnelInWay(surface, LayerHeight(tile))) return CommandCost(STR_ERROR_ANOTHER_TUNNEL_IN_THE_WAY);
	return Command<Commands::LandscapeClear>::Do(DoCommandFlags{flags}.Set({DoCommandFlag::Auto, DoCommandFlag::NoWater}), surface);
}

/**
 * Check whether there is room for a flat piece of infrastructure on a layer tile, and make it.
 * @param flags Operation to perform.
 * @param tile The layer tile.
 * @return The cost of clearing the surface when that is needed, or an error.
 */
CommandCost ClearForLayerTile(DoCommandFlags flags, TileIndex tile)
{
	const TileIndex surface = SurfaceTile(tile);
	const int z = LayerHeight(tile);

	/* The top of a ramp below would come through here. */
	TileIndex below = LayerTile(tile, z - 1);
	if (!IsLayerTileEmpty(below) && IsLayerRamp(below)) return CommandCost(STR_ERROR_MUST_REMOVE_RAILROAD_TRACK);

	if (z < GetTileZ(surface)) {
		if (IsTunnelInWay(surface, z)) return CommandCost(STR_ERROR_ANOTHER_TUNNEL_IN_THE_WAY);
		return CommandCost();
	}
	if (z > GetTileMaxZ(surface)) {
		if (IsBridgeAbove(surface)) return CommandCost(STR_ERROR_MUST_DEMOLISH_BRIDGE_FIRST);
		switch (GetTileType(surface)) {
			case TileType::House: return CommandCost(STR_ERROR_BUILDING_MUST_BE_DEMOLISHED);
			case TileType::Industry:
			case TileType::Station:
			case TileType::Object:
			case TileType::TunnelBridge: return CommandCost(STR_ERROR_SITE_UNSUITABLE);
			default: return CommandCost();
		}
	}
	/* Level track that runs into a hillside, or off one. */
	if (!IsTileFlat(surface)) return TakeSurfaceTile(flags, tile);
	/* On level ground, things belong on the surface itself. */
	return CommandCost(STR_ERROR_SITE_UNSUITABLE);
}

/**
 * Check whether everything on the layers still fits when the ground is reshaped.
 * @param surface The surface tile.
 * @param z_min Its new lowest height.
 * @param z_max Its new highest height.
 * @return Success, or an error.
 */
CommandCost CheckLayersForNewSurface(TileIndex surface, int z_min, int z_max)
{
	if (!Map::HasLayers()) return CommandCost();
	const int old_min = GetTileZ(surface);
	for (int h = Map::MinLayerHeight(); h <= Map::MaxLayerHeight(); h++) {
		TileIndex t = LayerTile(surface, h);
		if (IsLayerTileEmpty(t)) continue;
		if (GetTrackThroughSurface(surface) == t) return CommandCost(STR_ERROR_MUST_REMOVE_RAILROAD_TRACK);
		if (h < old_min) {
			if (h + (IsLayerRamp(t) ? 1 : 0) >= z_min) return CommandCost(STR_ERROR_EXCAVATION_WOULD_DAMAGE);
		} else if (h <= z_max) {
			return CommandCost(STR_ERROR_MUST_REMOVE_RAILROAD_TRACK);
		}
	}
	return CommandCost();
}

/**
 * Get the part of the surface that is right above or below an area.
 * @param area The area, on any layer.
 * @return The same area on the surface.
 */
TileArea SurfaceArea(TileArea area)
{
	if (area.tile != INVALID_TILE) area.tile = SurfaceTile(area.tile);
	return area;
}

/**
 * Is anything on a layer hanging over this surface tile, so that nothing tall can be built on it?
 * @param surface The tile. The answer is always no for tiles on a layer.
 * @return True iff there is.
 */
bool IsLayerDeckAbove(TileIndex surface)
{
	if (!Map::HasLayers() || IsLayerTile(surface)) return false;
	for (int h = GetTileMaxZ(surface); h <= Map::MaxLayerHeight(); h++) {
		if (!IsLayerTileEmpty(LayerTile(surface, h))) return true;
	}
	return false;
}

/**
 * Is anything on a layer in the way of something else at a certain height, like an ordinary tunnel or bridge?
 * @param surface The surface tile.
 * @param z The height.
 * @return True iff there is.
 */
bool IsLayerTileInWay(TileIndex surface, int z)
{
	if (!Map::HasLayers()) return false;
	if (!IsLayerTileEmpty(LayerTile(surface, z))) return true;
	TileIndex below = LayerTile(surface, z - 1);
	return !IsLayerTileEmpty(below) && IsLayerRamp(below);
}

/**
 * The extra cost of building one tile below or above the ground. It grows with the distance from the surface.
 * @param tile The layer tile.
 * @return The cost.
 */
Money GetLayerBuildCost(TileIndex tile)
{
	const TileIndex surface = SurfaceTile(tile);
	const int z = LayerHeight(tile);
	const int depth = GetTileZ(surface) - z;
	if (depth > 0) return _price[Price::BuildTunnel] * (3 + depth) / 4;
	return _price[Price::BuildFoundation] * std::max(1, 1 + z - GetTileMaxZ(surface));
}

/**
 * Build a ramp between two planes, or between a plane and the surface.
 * @param flags Operation to perform.
 * @param tile Layer tile of the low end of the ramp.
 * @param railtype The type of rail.
 * @param uphill The direction in which the ramp goes up.
 * @return The cost of this operation or an error.
 */
CommandCost CmdBuildTrackRamp(DoCommandFlags flags, TileIndex tile, RailType railtype, DiagDirection uphill)
{
	if (!ValParamRailType(railtype) || !IsValidDiagDirection(uphill) || !IsLayerTile(tile)) return CMD_ERROR;

	const TileIndex surface = SurfaceTile(tile);
	const int z = LayerHeight(tile);
	const TileIndex above = LayerTile(tile, z + 1);
	const TileIndex below = LayerTile(tile, z - 1);

	if (!IsLayerTileEmpty(tile) || !IsLayerTileEmpty(above)) return CommandCost(STR_ERROR_MUST_REMOVE_RAILROAD_TRACK);
	if (!IsLayerTileEmpty(below) && IsLayerRamp(below)) return CommandCost(STR_ERROR_MUST_REMOVE_RAILROAD_TRACK);

	CommandCost cost(ExpensesType::Construction, RailBuildCost(railtype) + GetLayerBuildCost(tile));

	const int z_min = GetTileZ(surface);
	CommandCost ret;
	if (z + 1 < z_min || z > GetTileMaxZ(surface)) {
		/* Completely in the ground, or completely in the air. */
		ret = ClearForLayerTile(flags, tile);
		if (ret.Succeeded() && z + 1 < z_min && IsTunnelInWay(surface, z + 1)) return CommandCost(STR_ERROR_ANOTHER_TUNNEL_IN_THE_WAY);
	} else {
		/* The ramp needs the surface tile for itself. */
		ret = TakeSurfaceTile(flags, tile);
	}
	if (ret.Failed()) return ret;
	cost.AddCost(ret.GetCost());

	if (flags.Test(DoCommandFlag::Execute)) {
		Map::EnableLayers();
		const Track track = DiagDirToDiagTrack(uphill);
		MakeRailNormal(tile, _current_company, track, railtype);
		SetRailGroundType(tile, RailGroundType::Barren);
		Tile(tile).height() = to_underlying(uphill) + 1;
		Company::Get(_current_company)->infrastructure.rail[railtype]++;
		DirtyCompanyInfrastructureWindows(_current_company);
		MarkTileDirtyByTile(tile);
		MarkTileDirtyByTile(surface);
		AddTrackToSignalBuffer(tile, track, _current_company);
		YapfNotifyTrackLayoutChange(tile, track);
	}
	return cost;
}

/**
 * Does track on a tile lead over one of its edges?
 * @param tile The tile, which may be INVALID_TILE.
 * @param edge The edge.
 * @return True iff so.
 */
static bool HasTrackToEdge(TileIndex tile, DiagDirection edge)
{
	if (tile == INVALID_TILE) return false;
	if (IsTileType(tile, TileType::Station)) return HasStationRail(tile) && GetRailStationAxis(tile) == DiagDirToAxis(edge);
	if (!IsPlainRailTile(tile)) return false;
	for (Track track : GetTrackBits(tile)) {
		if (TrackdirToExitdir(TrackToTrackdir(track)) == edge || TrackdirToExitdir(ReverseTrackdir(TrackToTrackdir(track))) == edge) return true;
	}
	return false;
}

/**
 * Work out which way a new ramp should go up from the track around it.
 * @param tile Layer tile where the ramp is going to be.
 * @param preferred The direction to use when the surroundings are not clear about it.
 * @return The uphill direction.
 */
DiagDirection GuessRampDirection(TileIndex tile, DiagDirection preferred)
{
	if (!IsLayerTile(tile)) return preferred;
	const int z = LayerHeight(tile);
	uint best = 0;
	DiagDirection result = preferred;

	for (DiagDirection up : {DiagDirection::NE, DiagDirection::SE, DiagDirection::SW, DiagDirection::NW}) {
		/* Look for track at the low end and at the high end, on the planes as well as on the surface. */
		auto connects = [&](DiagDirection side, int height) {
			TileIndex next = SurfaceTile(tile) + TileOffsByDiagDir(side);
			const DiagDirection back = ReverseDiagDir(side);
			if (HasTrackToEdge(LayerTile(next, height), back)) return true;
			int edge;
			return GetSurfaceEdgeHeight(next, back, edge) && edge == height && HasTrackToEdge(next, back);
		};
		uint score = (connects(ReverseDiagDir(up), z) ? 1 : 0) + (connects(up, z + 1) ? 1 : 0);
		if (score > best || (score == best && score > 0 && up == preferred)) {
			best = score;
			result = up;
		}
	}
	return result;
}

/**
 * Change the plane that this client looks at.
 * @param height The height of the plane, or #LAYER_VIEW_OFF.
 */
void SetLayerView(int height)
{
	if (height != LAYER_VIEW_OFF) height = Clamp(height, Map::MinLayerHeight(), Map::MaxLayerHeight());
	if (Map::MaxLayerHeight() < Map::MinLayerHeight()) height = LAYER_VIEW_OFF;
	_layer_view = height;
	MarkWholeScreenDirty();
}

/**
 * Get the tile at a map position on the plane that this client looks at.
 * @param x The virtual x coordinate.
 * @param y The virtual y coordinate.
 * @return The tile.
 */
TileIndex ViewTileVirtXY(uint x, uint y)
{
	TileIndex tile = TileVirtXY(x, y);
	return IsLayerViewActive() ? LayerTile(tile, _layer_view) : tile;
}
