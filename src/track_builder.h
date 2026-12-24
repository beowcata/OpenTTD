/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file track_builder.h Building track piece by piece, starting from an end of the track.
 *
 * Everything works from a #TrackHead: the edge that the next piece of track starts from, the height there and the way it is
 * going. This part knows how the pieces fit together, and #TrackBuilderWindow is what the player sees of it.
 */

#ifndef TRACK_BUILDER_H
#define TRACK_BUILDER_H

#include "command_type.h"
#include "direction_type.h"
#include "rail_type.h"
#include "strings_type.h"
#include "tile_type.h"
#include "track_type.h"
#include "zoom_type.h"

/** A piece of track that exists, and the direction in which it is followed. */
struct TrackPiece {
	TileIndex tile = INVALID_TILE; ///< The tile, on any layer.
	Trackdir trackdir = Trackdir::Invalid; ///< The track on it.

	bool IsValid() const { return this->tile != INVALID_TILE; }
	bool operator==(const TrackPiece &) const = default;
};

/** The place where the next piece of track starts. */
struct TrackHead {
	TileIndex next = INVALID_TILE; ///< Surface tile that is going to be entered.
	DiagDirection dir = DiagDirection::NE; ///< Direction in which it is entered.
	int z = 0; ///< Height of the edge.
	Direction heading = Direction::NE; ///< Where the track was going. This differs from #dir after a bend.
	TrackPiece behind; ///< The piece that leads to this place, when there is one.

	bool IsValid() const { return this->next != INVALID_TILE; }
};

/** Which way the track is going to bend. */
enum class TrackBend : int8_t {
	Left = -1, ///< 45 degrees to the left.
	Ahead = 0, ///< Straight on.
	Right = 1, ///< 45 degrees to the right.
};

/** What the track is going to do vertically. */
enum class TrackSlope : uint8_t {
	Follow, ///< Stay on the ground, or level when there is no ground to follow.
	Level, ///< Stay at the same height, through hills and over valleys.
	Down, ///< One level down.
	Up, ///< One level up.
};

/** One tile of what is going to be built. */
struct TrackStepPlan {
	TileIndex tile; ///< Where, on any layer.
	Trackdir trackdir; ///< The track.
	int z_in; ///< Height at which the tile is entered.
	int z_out; ///< Height at which it is left.
	bool exists; ///< Is it there already?

	bool IsRamp() const;
	DiagDirection Uphill() const;
};

/** What is going to be built: one tile, or two for bends that need an extra tile. */
struct TrackPlan {
	std::vector<TrackStepPlan> steps; ///< The tiles, empty when it cannot be done.
	StringID error = INVALID_STRING_ID; ///< Why not.
	Money cost = 0; ///< What it costs.

	bool IsPossible() const { return !this->steps.empty() && this->error == INVALID_STRING_ID; }
	bool AllExists() const;
};

Direction TrackdirToHeading(Trackdir trackdir);
DiagDirection TrackdirToEnterdir(Trackdir trackdir);

TrackBits GetBuilderTracks(TileIndex tile);
TrackPiece FollowPiece(const TrackPiece &piece);
TrackPiece PieceBefore(const TrackPiece &piece);
TrackPiece ReversePiece(const TrackPiece &piece);
TrackPiece LastPiece(TrackPiece piece);
bool CanRemovePiece(const TrackPiece &piece);
TrackHead HeadAfter(const TrackPiece &piece);
TrackHead HeadBefore(const TrackPiece &piece);
TrackHead HeadOnGround(TileIndex surface, DiagDirection dir);
TrackHead HeadAfterStep(const TrackHead &head, const TrackStepPlan &step);
TrackPlan PlanTrack(const TrackHead &head, TrackBend bend, TrackSlope slope, RailType railtype);
TrackPiece FindPieceAt(int x, int y);

bool TrackBuilderClick(int x, int y);
void DrawTrackBuilderOverlay(ZoomLevel zoom);
void DrawTrackBuilderSprites();
void ShowTrackBuilder();
void CcTrackBuilder(Commands cmd, const CommandCost &result, TileIndex tile);

#endif /* TRACK_BUILDER_H */
