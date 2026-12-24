/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file land_shape.h Squares of land with a shape of their own.
 *
 * Normally the corners of the land are shared: a tile only stores the height of its northern corner, and finds the others at its
 * neighbours. A tile with its own shape stores its slope and height itself, so that it does not have to meet its neighbours. Where
 * it does not, there is a cliff.
 *
 * Everything that asks for the slope or the height of a tile gets the right answer without having to know about this. Only what
 * goes from one tile to the next has to look out for cliffs.
 */

#ifndef LAND_SHAPE_H
#define LAND_SHAPE_H

#include "tile_map.h"
#include "command_type.h"
#include "slope_type.h"
#include "map_type.h"

/** Heights of the corners of a tile, in the order in which they follow each other around it: N, W, S, E. */
using CornerHeights = std::array<int, 4>;

CornerHeights GetCornerHeights(TileIndex tile);
bool HasOwnShape(TileIndex tile);
bool CanHaveOwnShape(TileIndex tile);
bool IsCliffBetween(TileIndex tile, DiagDirection dir);
CornerHeights ReshapeCorners(CornerHeights heights, Slope corners, bool up);
TileArea GetLandToolArea(TileIndex tile, uint size);

std::tuple<CommandCost, Money, TileIndex> CmdShapeLand(DoCommandFlags flags, TileIndex tile, TileIndex start_tile, Slope corners, LevelMode mode);

DEF_CMD_TRAIT(Commands::ShapeLand, CmdShapeLand, CommandFlags({CommandFlag::Auto}), CommandType::LandscapeConstruction)

void ShowLandTool(LevelMode mode);
void DrawLandToolOverlay(ZoomLevel zoom);

#endif /* LAND_SHAPE_H */
