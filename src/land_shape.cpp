/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file land_shape.cpp Squares of land with a shape of their own. */

#include "stdafx.h"
#include "land_shape.h"
#include "bridge_map.h"
#include "command_func.h"
#include "company_base.h"
#include "company_func.h"
#include "core/backup_type.hpp"
#include "economy_func.h"
#include "genworld.h"
#include "landscape.h"
#include "landscape_cmd.h"
#include "layer_map.h"
#include "object_base.h"
#include "pathfinder/water_regions.h"
#include "slope_func.h"
#include "tile_cmd.h"
#include "tunnel_map.h"
#include "viewport_func.h"
#include "water.h"

#include "table/strings.h"

#include "safeguards.h"

/** The corners in the order of #CornerHeights, as bits of a slope. */
static constexpr std::array<Slope, 4> _corner_slopes{SLOPE_N, SLOPE_W, SLOPE_S, SLOPE_E};

/**
 * Get the heights of all corners of a tile.
 * @param tile The tile.
 * @return The heights.
 */
CornerHeights GetCornerHeights(TileIndex tile)
{
	auto [slope, z] = GetTileSlopeZ(tile);
	return {z + GetSlopeZInCorner(slope, Corner::N), z + GetSlopeZInCorner(slope, Corner::W), z + GetSlopeZInCorner(slope, Corner::S), z + GetSlopeZInCorner(slope, Corner::E)};
}

/**
 * Does a tile have a shape of its own, rather than following from the shared corners?
 * @param tile The tile.
 * @return True iff so.
 */
bool HasOwnShape(TileIndex tile)
{
	return GetOwnShape(tile) != 0;
}

/**
 * Can a tile get a shape of its own?
 * @param tile The tile.
 * @return False near the edge of the map, and on maps that are too large for layers.
 */
bool CanHaveOwnShape(TileIndex tile)
{
	return tile < Map::Size() && Map::MaxLayerHeight() > 0 && TileX(tile) >= 2 && TileY(tile) >= 2 && TileX(tile) + 3 <= Map::MaxX() && TileY(tile) + 3 <= Map::MaxY();
}

/**
 * Is there a cliff between two tiles on the surface, so that nothing can go from one to the other?
 * @param tile The first tile.
 * @param dir The direction in which the other one is.
 * @return True iff the tiles do not meet, taking account of foundations.
 */
bool IsCliffBetween(TileIndex tile, DiagDirection dir)
{
	if (!Map::HasShapes() || IsLayerTile(tile)) return false;
	const TileIndex other = tile + TileOffsByDiagDir(dir);
	if (!IsValidTile(other) || (!HasOwnShape(tile) && !HasOwnShape(other))) return false;

	auto [slope, z] = GetFoundationSlope(tile);
	auto [slope_other, z_other] = GetFoundationSlope(other);
	auto [z1, z2] = GetSlopePixelZOnEdge(slope, dir, z * static_cast<int>(TILE_HEIGHT));
	auto [o1, o2] = GetSlopePixelZOnEdge(slope_other, ReverseDiagDir(dir), z_other * static_cast<int>(TILE_HEIGHT));
	/* Track in the corner of a tile only needs its own half of the edge. */
	return z1 != o1 && z2 != o2;
}

/**
 * Get the slope and height that go with four corners.
 * @param h The corners.
 * @return The slope and the lowest height.
 */
static std::tuple<Slope, int> CornersToSlope(const CornerHeights &h)
{
	const int z = std::ranges::min(h);
	Slope slope = std::ranges::max(h) - z >= 2 ? SLOPE_STEEP : SLOPE_FLAT;
	for (uint i = 0; i < 4; i++) {
		if (h[i] > z) slope |= _corner_slopes[i];
	}
	return {slope, z};
}

/**
 * Move corners of a tile by one level. The other corners come along where the slope would get too steep.
 * @param h The heights of the corners.
 * @param corners The corners to move, or #SLOPE_ELEVATED for the whole tile: then a slope first gets flat.
 * @param up Whether to go up or down.
 * @return The new heights.
 */
CornerHeights ReshapeCorners(CornerHeights h, Slope corners, bool up)
{
	const int sign = up ? 1 : -1;
	auto further = [up](int a, int b) { return up ? std::max(a, b) : std::min(a, b); };

	if (corners == SLOPE_ELEVATED) {
		const int limit = (up ? std::ranges::min(h) : std::ranges::max(h)) + sign;
		for (int &c : h) c = further(c, limit);
		return h;
	}

	for (uint i = 0; i < 4; i++) {
		if ((corners & _corner_slopes[i]) == 0) continue;
		h[i] += sign;
		h[(i + 1) % 4] = further(h[(i + 1) % 4], h[i] - sign);
		h[(i + 3) % 4] = further(h[(i + 3) % 4], h[i] - sign);
		h[(i + 2) % 4] = further(h[(i + 2) % 4], h[i] - 2 * sign);
	}
	return h;
}

/**
 * Redraw a tile and the cliffs around it.
 * @param tile The tile.
 */
static void MarkLandDirty(TileIndex tile)
{
	int lowest = GetTileZ(tile);
	int highest = GetTileMaxZ(tile);
	for (DiagDirection dir : {DiagDirection::NE, DiagDirection::SE, DiagDirection::SW, DiagDirection::NW}) {
		lowest = std::min(lowest, GetTileZ(tile + TileOffsByDiagDir(dir)));
		highest = std::max(highest, GetTileMaxZ(tile + TileOffsByDiagDir(dir)));
	}
	const Point top = RemapCoords(TileX(tile) * TILE_SIZE, TileY(tile) * TILE_SIZE, highest * TILE_HEIGHT);
	const Point bottom = RemapCoords((TileX(tile) + 1) * TILE_SIZE, (TileY(tile) + 1) * TILE_SIZE, lowest * TILE_HEIGHT);
	const int margin = static_cast<int>(TILE_PIXELS * ZOOM_BASE);
	MarkAllViewportsDirty(top.x - 2 * margin, top.y - 4 * margin, top.x + 2 * margin, bottom.y + margin);
}

/**
 * Let a tile follow from the shared corners again when it has the same shape.
 * @param tile The tile.
 */
static void DropOwnShape(TileIndex tile)
{
	if (!HasOwnShape(tile)) return;
	auto shared = [tile](int dx, int dy) { return static_cast<int>(SharedCornerHeight(tile + TileDiffXY(dx, dy))); };
	if (GetCornerHeights(tile) == CornerHeights{shared(0, 0), shared(1, 0), shared(1, 1), shared(0, 1)}) Map::Shape(tile) = 0;
}

/**
 * Give a tile a new shape.
 * @param tile The tile.
 * @param heights The heights of its corners.
 */
static void SetCornerHeights(TileIndex tile, const CornerHeights &heights)
{
	auto [slope, z] = CornersToSlope(heights);
	Map::EnableShapes(std::ranges::max(heights));
	Map::Shape(tile) = MakeOwnShape(slope, z);

	/* A shared corner that nobody uses any more can follow the tiles around it when those agree. That way, land that has been
	 * made even again becomes ordinary land. */
	static constexpr std::array<std::pair<int, int>, 4> OFFSETS{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}}; // Position of the corners N, W, S, E.
	for (uint i = 0; i < 4; i++) {
		const TileIndex corner = tile + TileDiffXY(OFFSETS[i].first, OFFSETS[i].second);
		bool free = true;
		for (uint j = 0; j < 4 && free; j++) {
			const TileIndex user = corner - TileDiffXY(OFFSETS[j].first, OFFSETS[j].second);
			free = HasOwnShape(user) && GetCornerHeights(user)[j] == heights[i];
		}
		if (free) Tile(corner).height() = heights[i];
	}
	for (int dx = -1; dx <= 1; dx++) {
		for (int dy = -1; dy <= 1; dy++) DropOwnShape(tile + TileDiffXY(dx, dy));
	}
}

/**
 * Change the shape of one tile.
 * @param flags Operation to perform.
 * @param tile The tile.
 * @param heights The new heights of its corners.
 * @return The cost or an error.
 */
static CommandCost ShapeTile(DoCommandFlags flags, TileIndex tile, const CornerHeights &heights)
{
	if (!CanHaveOwnShape(tile)) return CommandCost(Map::MaxLayerHeight() > 0 ? STR_ERROR_TOO_CLOSE_TO_EDGE_OF_MAP : STR_ERROR_MAP_TOO_LARGE_FOR_CLIFFS);
	auto [slope, z_min] = CornersToSlope(heights);
	const int z_max = std::ranges::max(heights);
	if (z_min < 0) return CommandCost(STR_ERROR_ALREADY_AT_SEA_LEVEL);
	if (z_max > std::min<int>(_settings_game.construction.map_height_limit, Map::MaxLayerHeight() - 1)) return CommandCost(STR_ERROR_TOO_HIGH);

	const CornerHeights old = GetCornerHeights(tile);
	int moved = 0;
	for (uint i = 0; i < 4; i++) moved += abs(heights[i] - old[i]);
	if (moved == 0) return CommandCost(STR_ERROR_ALREADY_LEVELLED);

	CommandCost cost = CheckLayersForNewSurface(tile, z_min, z_max);
	if (cost.Failed()) return cost;
	if (IsBridgeAbove(tile)) {
		const int bridge_height = GetBridgeHeight(GetSouthernBridgeEnd(tile));
		if (bridge_height <= z_max) return CommandCost(STR_ERROR_MUST_DEMOLISH_BRIDGE_FIRST);
		if (bridge_height > z_min + _settings_game.construction.max_bridge_height) return CommandCost(STR_ERROR_BRIDGE_TOO_HIGH_AFTER_LOWER_LAND);
	}
	if (z_min < std::ranges::min(old) && IsTunnelInWay(tile, z_min)) return CommandCost(STR_ERROR_EXCAVATION_WOULD_DAMAGE);

	DoCommandFlags tile_flags = DoCommandFlags{flags}.Set({DoCommandFlag::Auto, DoCommandFlag::ForceClearTile});
	{
		AutoRestoreBackup generating(_generating_world, _generating_world || _game_mode == GameMode::Editor); // Green land in the editor.
		cost = _tile_type_procs[GetTileType(tile)]->terraform_tile_proc(tile, tile_flags, z_min, slope);
	}
	if (cost.Failed()) return cost;

	CommandCost total(ExpensesType::Construction, _price[Price::Terraform] * moved / 4);
	total.AddCost(cost.GetCost());

	if (flags.Test(DoCommandFlag::Execute)) {
		MarkLandDirty(tile);
		SetCornerHeights(tile, heights);
		MarkLandDirty(tile);
		ClearNeighbourNonFloodingStates(tile);
		InvalidateWaterRegion(tile);
	}
	return total;
}

/**
 * Raise, lower or level squares of land without affecting what is next to them.
 * @param flags Operation to perform.
 * @param tile One corner of the area.
 * @param start_tile The other corner. When levelling, this is the tile that has the right height.
 * @param corners Which corners to raise or lower, or #SLOPE_ELEVATED for whole tiles.
 * @param mode What to do.
 * @return The cost or an error, the money that is missing, and the tile where it went wrong.
 */
std::tuple<CommandCost, Money, TileIndex> CmdShapeLand(DoCommandFlags flags, TileIndex tile, TileIndex start_tile, Slope corners, LevelMode mode)
{
	if (tile >= Map::Size() || start_tile >= Map::Size() || corners == SLOPE_FLAT || (corners & ~SLOPE_ELEVATED) != 0) return {CMD_ERROR, 0, INVALID_TILE};
	const TileArea area(tile, start_tile);
	if (mode != LevelMode::Level && corners != SLOPE_ELEVATED && area.w * area.h != 1) return {CMD_ERROR, 0, INVALID_TILE};

	/* A larger area evens out first: only the lowest tiles go up, or the highest ones go down. */
	int limit = mode == LevelMode::Raise ? INT_MAX : INT_MIN;
	for (TileIndex t : area) {
		if (mode == LevelMode::Raise) limit = std::min(limit, GetTileZ(t));
		if (mode == LevelMode::Lower) limit = std::max(limit, GetTileMaxZ(t));
	}
	const int level = GetTileZ(start_tile);

	Company *c = Company::GetIfValid(_current_company);
	uint left = c == nullptr ? UINT_MAX : GB(c->terraform_limit, 16, 16);
	const uint had = left;

	CommandCost total(ExpensesType::Construction);
	bool changed = false;
	for (TileIndex t : area) {
		const CornerHeights old = GetCornerHeights(t);
		CornerHeights heights;
		switch (mode) {
			case LevelMode::Level: heights.fill(level); break;
			case LevelMode::Raise:
				if (GetTileZ(t) != limit) continue;
				heights = ReshapeCorners(old, corners, true);
				break;
			case LevelMode::Lower:
				if (GetTileMaxZ(t) != limit) continue;
				heights = ReshapeCorners(old, corners, false);
				break;
			default: return {CMD_ERROR, 0, INVALID_TILE};
		}
		if (heights == old) continue;
		if (left == 0) return {CommandCost(STR_ERROR_TERRAFORM_LIMIT_REACHED), 0, INVALID_TILE};
		left--;

		CommandCost ret = ShapeTile(flags, t, heights);
		if (ret.Failed()) return {ret, 0, t};
		total.AddCost(ret.GetCost());
		changed = true;
	}
	if (!changed) return {CommandCost(STR_ERROR_ALREADY_LEVELLED), 0, INVALID_TILE};
	if (flags.Test(DoCommandFlag::Execute) && c != nullptr) c->terraform_limit -= (had - left) << 16;
	return {total, 0, tile};
}

/**
 * Get the area that the land tool works on.
 * @param tile The tile in the middle.
 * @param size Its size in both directions.
 * @return The area, inside the map.
 */
TileArea GetLandToolArea(TileIndex tile, uint size)
{
	const uint before = (size - 1) / 2;
	const uint x1 = std::max<int>(TileX(tile) - before, 1);
	const uint y1 = std::max<int>(TileY(tile) - before, 1);
	const uint x2 = std::min(TileX(tile) - before + size - 1, Map::MaxX() - 1);
	const uint y2 = std::min(TileY(tile) - before + size - 1, Map::MaxY() - 1);
	return TileArea(TileXY(x1, y1), TileXY(std::max(x1, x2), std::max(y1, y2)));
}
