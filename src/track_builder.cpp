/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file track_builder.cpp How pieces of track fit together, for building piece by piece. */

#include "stdafx.h"
#include "track_builder.h"
#include "bridge_map.h"
#include "command_func.h"
#include "company_func.h"
#include "core/backup_type.hpp"
#include "landscape.h"
#include "layer_map.h"
#include "rail.h"
#include "rail_cmd.h"
#include "rail_map.h"
#include "road_map.h"
#include "slope_func.h"
#include "station_map.h"
#include "tile_cmd.h"
#include "track_func.h"
#include "tunnel_map.h"
#include "tunnelbridge.h"
#include "tunnelbridge_map.h"
#include "viewport_func.h"
#include "window_func.h"
#include "window_gui.h"
#include "zoom_func.h"

#include "table/strings.h"

#include "safeguards.h"

/** Is this step a ramp between two planes? @return True iff so. */
bool TrackStepPlan::IsRamp() const { return IsLayerTile(this->tile) && this->z_in != this->z_out; }

/** In which direction does this step go up? @return The direction, if it is not level. */
DiagDirection TrackStepPlan::Uphill() const
{
	const DiagDirection exit = TrackdirToExitdir(this->trackdir);
	return this->z_out > this->z_in ? exit : ReverseDiagDir(exit);
}

/** Is there nothing left to build? @return True iff so. */
bool TrackPlan::AllExists() const
{
	return std::ranges::all_of(this->steps, &TrackStepPlan::exists);
}

/**
 * Get the direction in which something goes that follows a track.
 * @param trackdir The track.
 * @return The direction.
 */
Direction TrackdirToHeading(Trackdir trackdir)
{
	switch (trackdir) {
		case Trackdir::X_NE: return Direction::NE;
		case Trackdir::X_SW: return Direction::SW;
		case Trackdir::Y_SE: return Direction::SE;
		case Trackdir::Y_NW: return Direction::NW;
		case Trackdir::Upper_E: case Trackdir::Lower_E: return Direction::E;
		case Trackdir::Upper_W: case Trackdir::Lower_W: return Direction::W;
		case Trackdir::Left_S: case Trackdir::Right_S: return Direction::S;
		case Trackdir::Left_N: case Trackdir::Right_N: return Direction::N;
		default: NOT_REACHED();
	}
}

/**
 * Get the direction in which a tile is entered.
 * @param trackdir The track that is followed.
 * @return The direction.
 */
DiagDirection TrackdirToEnterdir(Trackdir trackdir)
{
	return ReverseDiagDir(TrackdirToExitdir(ReverseTrackdir(trackdir)));
}

/**
 * Get the tracks of the local company that can be built on to.
 * @param tile The tile, on any layer.
 * @return The tracks. Depots, tunnels and bridges have the track that leads out of them.
 */
TrackBits GetBuilderTracks(TileIndex tile)
{
	if (tile == INVALID_TILE || (IsLayerTile(tile) && IsLayerTileEmpty(tile))) return {};
	switch (GetTileType(tile)) {
		case TileType::Railway:
			if (!IsTileOwner(tile, _local_company)) return {};
			if (IsRailDepot(tile)) return GetRailDepotTrack(tile);
			return GetTrackBits(tile);

		case TileType::Road:
			if (!IsLevelCrossing(tile) || !IsTileOwner(tile, _local_company)) return {};
			return GetCrossingRailTrack(tile);

		case TileType::Station:
			if (!HasStationRail(tile) || !IsTileOwner(tile, _local_company)) return {};
			return GetRailStationTrack(tile);

		case TileType::TunnelBridge:
			if (GetTunnelBridgeTransportType(tile) != TransportType::Rail || !IsTileOwner(tile, _local_company)) return {};
			return DiagDirToDiagTrack(GetTunnelBridgeDirection(tile));

		default: return {};
	}
}

/**
 * Get the only direction in which a tile can be left, for tiles where track ends.
 * @param tile The tile.
 * @return The direction, or DiagDirection::Invalid for all other tiles.
 */
static DiagDirection GetOnlyExit(TileIndex tile)
{
	if (IsRailDepotTile(tile)) return GetRailDepotDirection(tile);
	if (IsTileType(tile, TileType::TunnelBridge)) return ReverseDiagDir(GetTunnelBridgeDirection(tile));
	return DiagDirection::Invalid;
}

/**
 * Get the height at which track crosses an edge of a surface tile.
 * @param tile The surface tile.
 * @param bits All tracks on the tile, including the one in question.
 * @param track The track.
 * @param edge The edge that it leads to.
 * @param[out] z The height.
 * @return Whether the ground can carry those tracks.
 */
static bool GetTrackHeightOnSurface(TileIndex tile, TrackBits bits, Track track, DiagDirection edge, int &z)
{
	auto [slope, base] = GetTileSlopeZ(tile);
	const Foundation f = GetRailFoundation(slope, bits);
	if (f == Foundation::Invalid) return false;
	z = base + ApplyFoundationToSlope(f, slope);

	if (IsDiagonalTrack(track)) {
		auto [z1, z2] = GetSlopePixelZOnEdge(RemoveHalftileSlope(slope), edge, 0);
		z += std::min(z1, z2) / static_cast<int>(TILE_HEIGHT);
		return true;
	}

	Corner corner;
	switch (track) {
		case Track::Left: corner = Corner::W; break;
		case Track::Right: corner = Corner::E; break;
		case Track::Upper: corner = Corner::N; break;
		case Track::Lower: corner = Corner::S; break;
		default: NOT_REACHED();
	}
	z += GetSlopeZInCorner(RemoveHalftileSlope(slope), corner);
	return true;
}

/**
 * Get the height at which a piece of track crosses one of its edges.
 * @param tile The tile, on any layer.
 * @param track The track.
 * @param edge The edge.
 * @return The height.
 */
static int GetPieceEdgeHeight(TileIndex tile, Track track, DiagDirection edge)
{
	if (IsLayerTile(tile)) return LayerHeight(tile) + (IsLayerRamp(tile) && GetLayerRampDirection(tile) == edge ? 1 : 0);
	int z;
	if (IsPlainRailTile(tile) && GetTrackHeightOnSurface(tile, GetTrackBits(tile), track, edge, z)) return z;
	auto [slope, base] = GetFoundationSlope(tile);
	auto [z1, z2] = GetSlopePixelZOnEdge(slope, edge, base * static_cast<int>(TILE_HEIGHT));
	return std::min(z1, z2) / static_cast<int>(TILE_HEIGHT);
}

/**
 * Get the same piece of track, followed in the other direction.
 * @param piece The piece.
 * @return The reverse, which is not valid when there is no way in that direction.
 */
TrackPiece ReversePiece(const TrackPiece &piece)
{
	if (!piece.IsValid() || GetOnlyExit(piece.tile) != DiagDirection::Invalid) return {};
	return {piece.tile, ReverseTrackdir(piece.trackdir)};
}

/**
 * Get the piece of track that follows. At a junction, that is the one that bends the least.
 * @param piece Where to start.
 * @return The next piece, which is not valid at the end of the track.
 */
TrackPiece FollowPiece(const TrackPiece &piece)
{
	if (!piece.IsValid()) return {};
	const DiagDirection dir = TrackdirToExitdir(piece.trackdir);
	const DiagDirection only = GetOnlyExit(piece.tile);
	if (only != DiagDirection::Invalid && only != dir) return {}; // Going into a depot.

	const TileIndex next = TrackStep(piece.tile, dir);
	if (next == INVALID_TILE || !IsValidTile(SurfaceTile(next))) return {};

	const TrackBits tracks = GetBuilderTracks(next) & DiagdirReachesTracks(dir);
	if (tracks.None()) return {};

	if (IsTileType(next, TileType::TunnelBridge)) {
		if (GetTunnelBridgeDirection(next) != dir) return {};
		return {GetOtherTunnelBridgeEnd(next), DiagDirToDiagTrackdir(dir)};
	}
	if (IsRailDepotTile(next) && GetRailDepotDirection(next) != ReverseDiagDir(dir)) return {};

	const Direction heading = TrackdirToHeading(piece.trackdir);
	TrackPiece best;
	int best_turn = INT_MAX;
	for (Track track : tracks) {
		const Trackdir trackdir = TrackEnterdirToTrackdir(track, dir);
		const int diff = to_underlying(DirDifference(TrackdirToHeading(trackdir), heading));
		const int turn = std::min(diff, 8 - diff);
		if (turn < best_turn) {
			best_turn = turn;
			best = {next, trackdir};
		}
	}
	return best;
}

/**
 * Get the piece of track that leads to another one.
 * @param piece The piece.
 * @return The piece before it, followed in the same direction, which is not valid at the end of the track.
 */
TrackPiece PieceBefore(const TrackPiece &piece)
{
	const TrackPiece back = FollowPiece(ReversePiece(piece));
	/* What leads out of a depot, a tunnel or a bridge can only be followed that way. */
	if (back.IsValid() && IsTileType(back.tile, TileType::TunnelBridge)) {
		const TileIndex near_end = GetOtherTunnelBridgeEnd(back.tile);
		return {near_end, ReverseTrackdir(back.trackdir)};
	}
	return back.IsValid() ? TrackPiece{back.tile, ReverseTrackdir(back.trackdir)} : TrackPiece{};
}

/**
 * Follow the track until it ends.
 * @param piece Where to start.
 * @return The last piece, or \a piece itself when the track goes around in a circle.
 */
TrackPiece LastPiece(TrackPiece piece)
{
	const TrackPiece start = piece;
	for (uint i = 0; i < 4096; i++) {
		const TrackPiece next = FollowPiece(piece);
		if (!next.IsValid()) return piece;
		if (next == start) return start;
		piece = next;
	}
	return start;
}

/**
 * Can a piece be removed here? Stations, depots and so on have their own tools.
 * @param piece The piece.
 * @return True iff so.
 */
bool CanRemovePiece(const TrackPiece &piece)
{
	return piece.IsValid() && (IsPlainRailTile(piece.tile) || IsLevelCrossingTile(piece.tile)) && GetBuilderTracks(piece.tile).Test(TrackdirToTrack(piece.trackdir));
}

/**
 * Get the place where track that follows a piece would start.
 * @param piece The piece.
 * @return The place.
 */
TrackHead HeadAfter(const TrackPiece &piece)
{
	if (!piece.IsValid()) return {};
	const DiagDirection dir = TrackdirToExitdir(piece.trackdir);
	const TileIndex next = SurfaceTile(piece.tile) + TileOffsByDiagDir(dir);
	if (!IsValidTile(next)) return {};
	return {next, dir, GetPieceEdgeHeight(piece.tile, TrackdirToTrack(piece.trackdir), dir), TrackdirToHeading(piece.trackdir), piece};
}

/**
 * Get the place where a piece itself starts, to replace it by something else.
 * @param piece The piece.
 * @return The place.
 */
TrackHead HeadBefore(const TrackPiece &piece)
{
	if (!piece.IsValid()) return {};
	const DiagDirection dir = TrackdirToEnterdir(piece.trackdir);
	const TrackPiece before = PieceBefore(piece);
	return {SurfaceTile(piece.tile), dir, GetPieceEdgeHeight(piece.tile, TrackdirToTrack(piece.trackdir), ReverseDiagDir(dir)),
			before.IsValid() ? TrackdirToHeading(before.trackdir) : DiagDirToDir(dir), before};
}

/**
 * Get a place to start new track on the ground.
 * @param surface The surface tile.
 * @param dir The direction in which the track should go.
 * @return The place.
 */
TrackHead HeadOnGround(TileIndex surface, DiagDirection dir)
{
	TrackHead head{surface, dir, 0, DiagDirToDir(dir), {}};
	const Track track = DiagDirToDiagTrack(dir);
	TrackBits bits = track;
	if (IsPlainRailTile(surface)) bits.Set(GetTrackBits(surface));
	if (!GetTrackHeightOnSurface(surface, bits, track, ReverseDiagDir(dir), head.z)) head.z = GetTileZ(surface);
	return head;
}

/**
 * Get the place where the track continues after a step.
 * @param head Where the step starts.
 * @param step The step.
 * @return The next place.
 */
TrackHead HeadAfterStep([[maybe_unused]] const TrackHead &head, const TrackStepPlan &step)
{
	const DiagDirection dir = TrackdirToExitdir(step.trackdir);
	const TileIndex next = SurfaceTile(step.tile) + TileOffsByDiagDir(dir);
	if (!IsValidTile(next)) return {};
	return {next, dir, step.z_out, TrackdirToHeading(step.trackdir), {step.tile, step.trackdir}};
}

/**
 * Is an edge level, so that track can change between the surface and the planes there?
 * @param slope The slope of the tile, with its foundation.
 * @param edge The edge.
 * @return True iff so.
 */
static bool IsEdgeLevel(Slope slope, DiagDirection edge)
{
	auto [z1, z2] = GetSlopePixelZOnEdge(slope, edge, 0);
	return z1 == z2;
}

/**
 * Work out on which layer a single tile of track has to be.
 * @param head Where it starts.
 * @param trackdir The track.
 * @param slope What it should do vertically.
 * @return The step, or nothing when it does not fit.
 */
static std::optional<TrackStepPlan> PlanStep(const TrackHead &head, Trackdir trackdir, TrackSlope slope)
{
	const Track track = TrackdirToTrack(trackdir);
	const DiagDirection back = ReverseDiagDir(head.dir);
	const DiagDirection exit = TrackdirToExitdir(trackdir);
	const TileIndex surface = head.next;
	const TileIndex taken = GetTrackThroughSurface(surface);
	const bool from_layer = head.behind.IsValid() && IsLayerTile(head.behind.tile);

	/* On the ground? */
	const TrackBits existing = IsPlainRailTile(surface) ? GetTrackBits(surface) : TrackBits{};
	const TrackBits bits = existing | track;
	int z_in;
	int z_out;
	if (taken == INVALID_TILE && GetTrackHeightOnSurface(surface, bits, track, back, z_in) && GetTrackHeightOnSurface(surface, bits, track, exit, z_out) && z_in == head.z) {
		bool wanted = false;
		switch (slope) {
			case TrackSlope::Follow: wanted = true; break;
			case TrackSlope::Level: wanted = z_out == z_in; break;
			case TrackSlope::Down: wanted = z_out < z_in; break;
			case TrackSlope::Up: wanted = z_out > z_in; break;
		}
		if (from_layer) {
			Slope tileh = GetTileSlope(surface);
			ApplyFoundationToSlope(GetRailFoundation(tileh, bits), tileh);
			if (!IsEdgeLevel(tileh, back)) wanted = false;
		}
		if (wanted) return TrackStepPlan{surface, trackdir, z_in, z_out, GetBuilderTracks(surface).Test(track) && GetOnlyExit(surface) == DiagDirection::Invalid};
	}

	/* Then it has to be below or above it. The track can only leave the ground over a level edge. */
	if (head.behind.IsValid() && !from_layer && !IsEdgeLevel(std::get<Slope>(GetFoundationSlope(head.behind.tile)), head.dir)) return std::nullopt;
	if (Map::MaxLayerHeight() < Map::MinLayerHeight()) return std::nullopt;

	z_out = head.z;
	if (slope == TrackSlope::Up) z_out++;
	if (slope == TrackSlope::Down) z_out--;
	const TileIndex tile = LayerTile(surface, std::min(head.z, z_out));
	if (tile == INVALID_TILE) return std::nullopt;
	TrackStepPlan step{tile, trackdir, head.z, z_out, false};
	if (!IsLayerTileEmpty(tile) && GetBuilderTracks(tile).Test(track)) {
		step.exists = step.IsRamp() ? IsLayerRamp(tile) && GetLayerRampDirection(tile) == step.Uphill() : !IsLayerRamp(tile);
	}
	return step;
}

/**
 * Work out what has to be built to continue the track, and what that costs.
 * @param head Where to start.
 * @param bend Which way to go.
 * @param slope What to do vertically. A slope only goes together with going straight on.
 * @param railtype The type of rail.
 * @return The plan.
 */
TrackPlan PlanTrack(const TrackHead &head, TrackBend bend, TrackSlope slope, RailType railtype)
{
	TrackPlan plan;
	if (!head.IsValid()) {
		plan.error = STR_ERROR_TOO_CLOSE_TO_EDGE_OF_MAP;
		return plan;
	}

	const Direction wanted = ChangeDir(head.heading, bend == TrackBend::Left ? DirDiff::Left45 : bend == TrackBend::Right ? DirDiff::Right45 : DirDiff::Same);
	const bool sloped = slope == TrackSlope::Up || slope == TrackSlope::Down;
	if (sloped && wanted != DiagDirToDir(head.dir)) {
		plan.error = STR_TRACK_BUILDER_SLOPE_NEEDS_STRAIGHT;
		return plan;
	}

	TrackHead at = head;
	do {
		/* Take the track that goes the right way, or else the one that comes closest to it. */
		Trackdir trackdir = Trackdir::Invalid;
		int best = INT_MAX;
		for (Track track : DiagdirReachesTracks(at.dir)) {
			const Trackdir td = TrackEnterdirToTrackdir(track, at.dir);
			const int diff = to_underlying(DirDifference(TrackdirToHeading(td), wanted));
			const int turn = std::min(diff, 8 - diff);
			if (turn < best) {
				best = turn;
				trackdir = td;
			}
		}

		const std::optional<TrackStepPlan> step = PlanStep(at, trackdir, slope);
		if (!step.has_value()) {
			plan.error = STR_TRACK_BUILDER_DOES_NOT_FIT;
			return plan;
		}
		plan.steps.push_back(*step);
		if (TrackdirToHeading(trackdir) == wanted) break;
		at = HeadAfterStep(at, *step);
		if (!at.IsValid()) {
			plan.error = STR_ERROR_TOO_CLOSE_TO_EDGE_OF_MAP;
			return plan;
		}
	} while (plan.steps.size() < 2);

	/* Ask the commands themselves, so that what we show is what is going to happen. */
	AutoRestoreBackup cur_company(_current_company, _local_company);
	for (const TrackStepPlan &step : plan.steps) {
		if (step.exists) continue;
		CommandCost cost;
		if (step.IsRamp()) {
			cost = Command<Commands::BuildTrackRamp>::Do(CommandFlagsToDCFlags(GetCommandFlags<Commands::BuildTrackRamp>()), step.tile, railtype, step.Uphill());
		} else {
			cost = Command<Commands::BuildRail>::Do(CommandFlagsToDCFlags(GetCommandFlags<Commands::BuildRail>()), step.tile, railtype, TrackdirToTrack(step.trackdir), _settings_client.gui.auto_remove_signals);
		}
		if (cost.Failed()) {
			plan.error = cost.GetErrorMessage();
			if (cost.GetErrorOwner() != CompanyID::Invalid()) plan.error = STR_ERROR_AREA_IS_OWNED_BY_ANOTHER; // The other message needs the name of the owner.
			if (plan.error == INVALID_STRING_ID) plan.error = STR_TRACK_BUILDER_DOES_NOT_FIT;
			return plan;
		}
		plan.cost += cost.GetCost();
	}
	return plan;
}

/**
 * Find the piece of track closest to a point on a tile.
 * @param tile The tile, on any layer.
 * @param fx Position on the tile along the X axis, 0 to TILE_SIZE - 1.
 * @param fy Position on the tile along the Y axis.
 * @param[out] distance How far away it is.
 * @return The piece, followed towards the side of the tile that the point is on.
 */
static TrackPiece FindPieceOnTile(TileIndex tile, int fx, int fy, int &distance)
{
	static constexpr int H = TILE_SIZE / 2;
	auto edge_point = [](DiagDirection dir) -> Point {
		switch (dir) {
			case DiagDirection::NE: return {0, H};
			case DiagDirection::SE: return {H, 2 * H};
			case DiagDirection::SW: return {2 * H, H};
			case DiagDirection::NW: return {H, 0};
			default: NOT_REACHED();
		}
	};

	TrackPiece best;
	distance = INT_MAX;
	for (Track track : GetBuilderTracks(tile)) {
		const Trackdir td = TrackToTrackdir(track);
		const Point a = edge_point(TrackdirToExitdir(ReverseTrackdir(td)));
		const Point b = edge_point(TrackdirToExitdir(td));
		/* Distance to a few points along the track is good enough. */
		for (int i = 0; i <= 8; i++) {
			const int dx = a.x + (b.x - a.x) * i / 8 - fx;
			const int dy = a.y + (b.y - a.y) * i / 8 - fy;
			const int d = dx * dx + dy * dy;
			if (d < distance) {
				distance = d;
				best = {tile, i < 4 ? ReverseTrackdir(td) : td};
			}
		}
	}

	if (best.IsValid()) {
		const DiagDirection only = GetOnlyExit(tile);
		if (only != DiagDirection::Invalid) best.trackdir = DiagDirToDiagTrackdir(only);
	}
	return best;
}

/**
 * Find the piece of track below the mouse, on the surface or on any plane that can be seen.
 * @param x Screen position.
 * @param y Screen position.
 * @return The piece, which is not valid when there is none.
 */
TrackPiece FindPieceAt(int x, int y)
{
	Window *w = GetMainWindow();
	if (w == nullptr || w->viewport == nullptr) return {};
	const Viewport &vp = *w->viewport;
	if (!IsInsideBS(x, vp.left, vp.width) || !IsInsideBS(y, vp.top, vp.height)) return {};
	const int vx = ScaleByZoom(x - vp.left, vp.zoom) + vp.virtual_left;
	const int vy = ScaleByZoom(y - vp.top, vp.zoom) + vp.virtual_top;

	/* What is higher is in front of what is lower. Half of the height of a ramp is added to be on its middle. */
	if (Map::HasLayers()) {
		TrackPiece best;
		int best_distance = 40; // At least this close to the track, so that things in between can still be clicked.
		for (int h = Map::MaxLayerHeight(); h >= Map::MinLayerHeight(); h--) {
			for (bool ramp : {true, false}) {
				const int z = h * static_cast<int>(TILE_HEIGHT) + (ramp ? static_cast<int>(TILE_HEIGHT) / 2 : 0);
				const Point pt = InverseRemapCoords(vx, vy + z * static_cast<int>(ZOOM_BASE));
				if (pt.x < 0 || pt.y < 0 || pt.x >= static_cast<int>(Map::MaxX() * TILE_SIZE) || pt.y >= static_cast<int>(Map::MaxY() * TILE_SIZE)) continue;
				const TileIndex surface = TileVirtXY(pt.x, pt.y);
				const TileIndex tile = LayerTile(surface, h);
				if (IsLayerTileEmpty(tile) || IsLayerRamp(tile) != ramp) continue;
				if (!IsLayerTileExposed(tile) && !(IsLayerViewActive() && _layer_view < GetTileZ(surface))) continue;
				int distance;
				const TrackPiece piece = FindPieceOnTile(tile, pt.x & TILE_UNIT_MASK, pt.y & TILE_UNIT_MASK, distance);
				/* Prefer the plane that is being looked at when several are close. */
				if (h == _layer_view) distance /= 2;
				if (piece.IsValid() && distance < best_distance) {
					best_distance = distance;
					best = piece;
				}
			}
		}
		if (best.IsValid()) return best;
	}

	/* The surface, as if we were not looking at a plane. */
	AutoRestoreBackup view(_layer_view, LAYER_VIEW_OFF);
	const Point pt = InverseRemapCoords2(vx, vy, true);
	const TileIndex tile = TileVirtXY(pt.x, pt.y);
	int distance;
	const TrackPiece piece = FindPieceOnTile(tile, pt.x & TILE_UNIT_MASK, pt.y & TILE_UNIT_MASK, distance);
	return piece.IsValid() && distance < 64 ? piece : TrackPiece{};
}
