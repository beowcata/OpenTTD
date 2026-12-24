/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file track_builder_gui.cpp The window for building track piece by piece, and what it shows in the world. */

#include "stdafx.h"
#include "track_builder.h"
#include "command_func.h"
#include "company_base.h"
#include "company_func.h"
#include "core/backup_type.hpp"
#include "core/geometry_func.hpp"
#include "error.h"
#include "gfx_func.h"
#include "hotkeys.h"
#include "landscape.h"
#include "layer_map.h"
#include "newgrf_railtype.h"
#include "palette_func.h"
#include "rail.h"
#include "rail_cmd.h"
#include "rail_gui.h"
#include "rail_map.h"
#include "settings_type.h"
#include "slope_func.h"
#include "sound_func.h"
#include "strings_func.h"
#include "tilehighlight_func.h"
#include "track_func.h"
#include "viewport_func.h"
#include "window_func.h"
#include "window_gui.h"
#include "zoom_func.h"

#include "widgets/track_builder_widget.h"

#include "table/sprites.h"
#include "table/strings.h"

#include "safeguards.h"

/** What the track builder is doing. */
enum class TrackBuilderMode : uint8_t {
	Idle, ///< Waiting for the player to choose something.
	Placing, ///< The first piece follows the mouse.
	Building, ///< The next piece is shown at the end of the track.
	Selected, ///< A piece in the middle of the track is selected.
};

/** What the player is building. There is only one of these windows, and it is local to the client. */
struct TrackBuilder {
	TrackBuilderMode mode = TrackBuilderMode::Idle;
	TrackHead head; ///< Where the next piece starts, when placing or building.
	TrackPiece selected; ///< The selected piece.
	TrackBend bend = TrackBend::Ahead;
	TrackSlope slope = TrackSlope::Follow;
	TrackPlan plan; ///< What is shown.
	DiagDirection start_dir = DiagDirection::NE; ///< Direction of the first piece.
	int start_height = 0; ///< Height of the first piece, relative to the ground.
	bool flash = false; ///< The arrow is blinking.
	Rect dirty = {0, 0, -1, -1}; ///< What was drawn last time.

	/** A command that was sent, and that has not been carried out yet. In network games that takes a moment. */
	struct {
		bool active = false;
		bool remove = false;
		size_t step = 0; ///< Step of the plan that is being built.
		TileIndex tile = INVALID_TILE;
		TrackHead after; ///< Where to go on when a piece has been removed.
		TrackBend bend = TrackBend::Ahead; ///< What the removed piece looked like.
		TrackSlope slope = TrackSlope::Follow;
	} pending;
};
static TrackBuilder _builder;

/** Is there anything to show in the world? @return True iff so. */
static bool IsBuilderVisible() { return _builder.mode != TrackBuilderMode::Idle; }

/**
 * Get the piece that the arrow belongs to: what is going to be built, or else what is selected.
 * @param[out] dir The direction of the arrow.
 * @param[out] tile Surface tile that the arrow leaves.
 * @param[out] z The height.
 * @return False when there is no arrow.
 */
static bool GetArrow(DiagDirection &dir, TileIndex &tile, int &z)
{
	if (_builder.mode == TrackBuilderMode::Selected) {
		const TrackHead after = HeadAfter(_builder.selected);
		dir = TrackdirToExitdir(_builder.selected.trackdir);
		tile = SurfaceTile(_builder.selected.tile);
		z = after.IsValid() ? after.z : GetTileZ(_builder.selected.tile);
		return true;
	}
	if (!_builder.head.IsValid()) return false;
	if (_builder.plan.steps.empty()) {
		dir = _builder.head.dir;
		tile = _builder.head.next - TileOffsByDiagDir(dir);
		z = _builder.head.z;
	} else {
		const TrackStepPlan &last = _builder.plan.steps.back();
		dir = TrackdirToExitdir(last.trackdir);
		tile = SurfaceTile(last.tile);
		z = last.z_out;
	}
	return true;
}

/** Redraw the part of the world where something is or was shown. */
static void MarkBuilderDirty()
{
	auto mark = [](const Rect &r) {
		if (r.right > r.left) MarkAllViewportsDirty(r.left, r.top, r.right, r.bottom);
	};
	mark(_builder.dirty);
	_builder.dirty = {0, 0, -1, -1};
	if (!IsBuilderVisible()) return;

	const TileIndex tile = _builder.mode == TrackBuilderMode::Selected ? SurfaceTile(_builder.selected.tile) : _builder.head.next;
	if (tile == INVALID_TILE) return;
	const int z = (_builder.mode == TrackBuilderMode::Selected ? GetTileZ(_builder.selected.tile) : _builder.head.z);
	const int ground = GetTileZ(tile);
	const int size = static_cast<int>(TILE_SIZE);
	const Point top = RemapCoords(TileX(tile) * size, TileY(tile) * size, (std::max(z, ground) + 3) * static_cast<int>(TILE_HEIGHT));
	const Point bottom = RemapCoords(TileX(tile) * size, TileY(tile) * size, (std::min(z, ground) - 3) * static_cast<int>(TILE_HEIGHT));
	const int margin = 4 * static_cast<int>(TILE_PIXELS * ZOOM_BASE);
	_builder.dirty = {top.x - margin, top.y - margin, bottom.x + margin, bottom.y + margin};
	mark(_builder.dirty);
}

/**
 * Get the sprite of a single track without the ground below it.
 * @param rti The type of rail.
 * @param step The track.
 * @return The sprite.
 */
static SpriteID GetStepSprite(const RailTypeInfo *rti, const TrackStepPlan &step)
{
	const Track track = TrackdirToTrack(step.trackdir);
	if (rti->UsesOverlay()) {
		RailTrackOffset offset;
		if (step.z_in != step.z_out) {
			switch (step.Uphill()) {
				case DiagDirection::NE: offset = RailTrackOffset::SlopeNE; break;
				case DiagDirection::SE: offset = RailTrackOffset::SlopeSE; break;
				case DiagDirection::SW: offset = RailTrackOffset::SlopeSW; break;
				default: offset = RailTrackOffset::SlopeNW; break;
			}
		} else {
			switch (track) {
				case Track::X: offset = RailTrackOffset::X; break;
				case Track::Y: offset = RailTrackOffset::Y; break;
				case Track::Upper: offset = RailTrackOffset::N; break;
				case Track::Lower: offset = RailTrackOffset::S; break;
				case Track::Right: offset = RailTrackOffset::E; break;
				default: offset = RailTrackOffset::W; break;
			}
		}
		return GetCustomRailSprite(rti, SurfaceTile(step.tile), RailSpriteType::Overlay) + to_underlying(offset);
	}
	if (step.z_in != step.z_out) return rti->base_sprites.single_sloped + InclinedSlope(step.Uphill()) - 1;
	switch (track) {
		case Track::X: return rti->base_sprites.single_x;
		case Track::Y: return rti->base_sprites.single_y;
		case Track::Upper: return rti->base_sprites.single_n;
		case Track::Lower: return rti->base_sprites.single_s;
		case Track::Right: return rti->base_sprites.single_e;
		default: return rti->base_sprites.single_w;
	}
}

/**
 * Draw one piece of track on top of everything else.
 * @param step The piece.
 * @param pal Its colour.
 */
static void DrawStep(const TrackStepPlan &step, PaletteID pal)
{
	const TileIndex surface = SurfaceTile(step.tile);
	const int size = static_cast<int>(TILE_SIZE);
	const Point pt = RemapCoords(TileX(surface) * size, TileY(surface) * size, std::min(step.z_in, step.z_out) * static_cast<int>(TILE_HEIGHT));
	const Slope slope = step.z_in != step.z_out ? InclinedSlope(step.Uphill()) : SLOPE_FLAT;
	DrawSpriteViewport(SPR_SELECT_TILE + SlopeToSpriteOffset(slope), pal, pt.x, pt.y);
	DrawSpriteViewport(GetStepSprite(GetRailTypeInfo(GetCurrentRailType()), step), PAL_NONE, pt.x, pt.y);
}

/** Get the selected piece in the same form as a piece to be built. @return The piece. */
static TrackStepPlan GetSelectedStep()
{
	const TrackPiece &piece = _builder.selected;
	const TrackHead before = HeadBefore(piece);
	const TrackHead after = HeadAfter(piece);
	return {piece.tile, piece.trackdir, before.z, after.IsValid() ? after.z : before.z, true};
}

/** Draw the ghost of the next piece, or the marks on the selected one. The current drawing area is that of a viewport. */
void DrawTrackBuilderSprites()
{
	switch (_builder.mode) {
		case TrackBuilderMode::Placing:
		case TrackBuilderMode::Building:
			for (const TrackStepPlan &step : _builder.plan.steps) {
				DrawStep(step, _builder.plan.error != INVALID_STRING_ID ? PALETTE_SEL_TILE_RED : step.exists ? PAL_NONE : PALETTE_SEL_TILE_BLUE);
			}
			break;

		case TrackBuilderMode::Selected:
			if (_builder.flash) DrawStep(GetSelectedStep(), PAL_NONE);
			break;

		default: break;
	}
}

/**
 * Draw the arrow that shows which way we are going, and how far we are from the ground.
 * @param zoom Zoom level of the viewport. The current drawing area is in pixels on the screen.
 */
void DrawTrackBuilderOverlay(ZoomLevel zoom)
{
	if (!IsBuilderVisible()) return;

	/* The rails of the ghost, bright enough to be seen on dark earth. */
	const int size = static_cast<int>(TILE_SIZE);
	auto draw_rails = [&](const TrackStepPlan &step, PixelColour colour) {
		const TileIndex surface = SurfaceTile(step.tile);
		/* Position of the middle of an edge, moved along the edge. */
		auto edge_point = [&](DiagDirection edge, int offset, int height) -> Point {
			int x = static_cast<int>(TileX(surface)) * size;
			int y = static_cast<int>(TileY(surface)) * size;
			switch (edge) {
				case DiagDirection::NE: y += size / 2 + offset; break;
				case DiagDirection::SW: x += size; y += size / 2 - offset; break;
				case DiagDirection::SE: x += size / 2 + offset; y += size; break;
				default: x += size / 2 - offset; break;
			}
			const Point pt = RemapCoords(x, y, height * static_cast<int>(TILE_HEIGHT));
			return {UnScaleByZoom(pt.x, zoom), UnScaleByZoom(pt.y, zoom)};
		};
		const DiagDirection in = ReverseDiagDir(TrackdirToEnterdir(step.trackdir));
		const DiagDirection out = TrackdirToExitdir(step.trackdir);
		for (int side : {-2, 2}) {
			const Point from = edge_point(in, side, step.z_in);
			const Point to = edge_point(out, -side, step.z_out);
			GfxDrawLine(from.x, from.y, to.x, to.y, colour, std::max(1, UnScaleByZoom(2 * ZOOM_BASE, zoom)));
		}
	};
	if (_builder.mode == TrackBuilderMode::Selected) {
		if (_builder.flash) draw_rails(GetSelectedStep(), PC_WHITE);
	} else {
		const PixelColour colour = _builder.plan.error != INVALID_STRING_ID ? PC_RED : PC_LIGHT_BLUE;
		for (const TrackStepPlan &step : _builder.plan.steps) draw_rails(step, step.exists ? PC_WHITE : colour);
	}

	DiagDirection dir;
	TileIndex tile;
	int z;
	if (!GetArrow(dir, tile, z)) return;

	/* Work with a position along the direction of the arrow and one across it, in 1/16 tile from the middle of the edge. */
	const auto [step_x, step_y] = [dir]() -> std::pair<int, int> {
		switch (dir) {
			case DiagDirection::NE: return {-1, 0};
			case DiagDirection::SE: return {0, 1};
			case DiagDirection::SW: return {1, 0};
			default: return {0, -1};
		}
	}();
	const int edge_x = static_cast<int>(TileX(tile)) * size + size / 2 + step_x * size / 2;
	const int edge_y = static_cast<int>(TileY(tile)) * size + size / 2 + step_y * size / 2;
	auto at = [&](int along, int across, int height) -> Point {
		const Point pt = RemapCoords(edge_x + step_x * along - step_y * across, edge_y + step_y * along + step_x * across, height * static_cast<int>(TILE_HEIGHT));
		return {UnScaleByZoom(pt.x, zoom), UnScaleByZoom(pt.y, zoom)};
	};

	/* A line to the ground, because it is hard to see how high something is. */
	const int ground = GetTileZ(tile);
	if (ground != z) {
		const Point from = at(0, 0, z);
		const Point to = at(0, 0, ground);
		GfxDrawLine(from.x, from.y, to.x, to.y, PC_WHITE, ScaleGUITrad(1), ScaleGUITrad(3));
		const Point corners[] = {at(-2, 0, ground), at(0, 2, ground), at(2, 0, ground), at(0, -2, ground)};
		GfxFillPolygon(corners, PC_WHITE);
	}

	const Point outline[] = {at(-1, -3, z), at(5, -3, z), at(5, -7, z), at(14, 0, z), at(5, 7, z), at(5, 3, z), at(-1, 3, z)};
	const Point shape[] = {at(0, -2, z), at(6, -2, z), at(6, -5, z), at(12, 0, z), at(6, 5, z), at(6, 2, z), at(0, 2, z)};
	GfxFillPolygon(outline, PC_BLACK);
	GfxFillPolygon(shape, _builder.plan.error != INVALID_STRING_ID && _builder.mode != TrackBuilderMode::Selected ? PC_RED : _builder.flash ? PC_WHITE : PC_YELLOW);
}

/**
 * Get a tile below the mouse, on the ground or on a plane at a fixed height.
 * @param view The height of the plane, or #LAYER_VIEW_OFF for the ground.
 * @param pos Position on the screen.
 * @return The tile, or INVALID_TILE.
 */
static TileIndex GetTileAtHeight(int view, Point pos)
{
	Window *w = GetMainWindow();
	if (w == nullptr || FindWindowFromPt(pos.x, pos.y) != w) return INVALID_TILE;
	AutoRestoreBackup backup(_layer_view, view);
	const Point pt = TranslateXYToTileCoord(*w->viewport, pos.x, pos.y, false);
	if (pt.x < 0 || pt.y < 0 || pt.x >= static_cast<int>(Map::MaxX() * TILE_SIZE) || pt.y >= static_cast<int>(Map::MaxY() * TILE_SIZE)) return INVALID_TILE;
	const TileIndex tile = TileVirtXY(pt.x, pt.y);
	return IsValidTile(tile) ? tile : INVALID_TILE;
}

/** The window for building track piece by piece. */
struct TrackBuilderWindow : Window {
	WidgetID held = INVALID_WIDGET; ///< Button that is held down, to repeat it.
	uint held_for = 0; ///< For how long.
	uint since_refresh = 0; ///< Time since the plan was last checked.
	uint since_flash = 0; ///< Time since the arrow last blinked.
	bool copy_height = false; ///< Ctrl is held: start at the height of what was pointed at.
	int copied_height = 0; ///< That height.
	bool drag_height = false; ///< Shift is held: the mouse changes the height.
	Point drag_start{}; ///< Where the mouse was when that began.
	int drag_from = 0; ///< What the height was.

	TrackBuilderWindow(WindowDesc &desc) : Window(desc)
	{
		this->CreateNestedTree();
		this->FinishInitNested(0);
		_builder = TrackBuilder{};
		this->StartPlacing();
	}

	void Close([[maybe_unused]] int data = 0) override
	{
		_builder.mode = TrackBuilderMode::Idle;
		_builder.pending.active = false;
		MarkBuilderDirty();
		SetLayerView(LAYER_VIEW_OFF);
		this->Window::Close(); // This also puts the tool away.
	}

	/** Work out again what the next piece looks like. */
	void Replan()
	{
		if (_builder.mode == TrackBuilderMode::Placing || _builder.mode == TrackBuilderMode::Building) {
			if (_builder.head.IsValid()) {
				_builder.plan = PlanTrack(_builder.head, _builder.bend, _builder.slope, GetCurrentRailType());
			} else {
				_builder.plan = TrackPlan{};
				if (_builder.mode == TrackBuilderMode::Building) _builder.plan.error = STR_ERROR_TOO_CLOSE_TO_EDGE_OF_MAP;
			}
		} else {
			_builder.plan = TrackPlan{};
		}
	}

	/** Something changed: update the ghost, the buttons and the view. */
	void Update()
	{
		this->Replan();
		this->UpdateView();
		this->UpdateButtons();
		_builder.flash = false;
		this->since_flash = 0;
		MarkBuilderDirty();
		this->SetDirty();
	}

	/** Look into the ground when that is where the next piece goes, and at the surface otherwise. */
	void UpdateView()
	{
		TileIndex tile = INVALID_TILE;
		int z = 0;
		if (_builder.mode == TrackBuilderMode::Selected) {
			tile = _builder.selected.tile;
		} else if (_builder.mode != TrackBuilderMode::Idle && _builder.head.IsValid()) {
			if (!_builder.plan.steps.empty()) {
				tile = _builder.plan.steps.front().tile;
			} else if (_builder.head.z < GetTileZ(_builder.head.next)) {
				tile = LayerTile(_builder.head.next, _builder.head.z);
			}
		} else if (_builder.mode == TrackBuilderMode::Placing) {
			return; // The mouse is somewhere else.
		}
		z = tile != INVALID_TILE && IsLayerTile(tile) ? LayerHeight(tile) : LAYER_VIEW_OFF;
		if (z != _layer_view) SetLayerView(z);
	}

	/** Make sure that the player can see where the next piece goes. */
	void ScrollIntoView()
	{
		const TileIndex tile = _builder.mode == TrackBuilderMode::Selected ? SurfaceTile(_builder.selected.tile) : _builder.head.next;
		const Window *w = GetMainWindow();
		if (tile == INVALID_TILE || w == nullptr) return;
		const Viewport &vp = *w->viewport;
		const Point pt = RemapCoords(TileX(tile) * TILE_SIZE + TILE_SIZE / 2, TileY(tile) * TILE_SIZE + TILE_SIZE / 2, GetTilePixelZ(tile));
		const int margin_x = vp.virtual_width / 12;
		const int margin_y = vp.virtual_height / 8;
		if (pt.x < vp.virtual_left + margin_x || pt.x > vp.virtual_left + vp.virtual_width - margin_x ||
				pt.y < vp.virtual_top + margin_y || pt.y > vp.virtual_top + vp.virtual_height - margin_y ||
				(IsInsideMM(UnScaleByZoom(pt.x - vp.virtual_left, vp.zoom) + vp.left, this->left, this->left + this->width) &&
				IsInsideMM(UnScaleByZoom(pt.y - vp.virtual_top, vp.zoom) + vp.top, this->top, this->top + this->height))) {
			ScrollMainWindowToTile(tile);
		}
	}

	void UpdateButtons()
	{
		const TrackBuilderMode mode = _builder.mode;
		const bool building = mode == TrackBuilderMode::Building;
		const bool placing = mode == TrackBuilderMode::Placing;
		const bool selected = mode == TrackBuilderMode::Selected;

		/* A slope needs straight track. After a bend, that is only possible when the track goes straight again. */
		const TrackHead head = selected ? HeadAfter(_builder.selected) : _builder.head;
		const bool can_slope = placing || (head.IsValid() && head.heading == DiagDirToDir(head.dir));
		const bool any = building || placing || selected;
		this->SetWidgetDisabledState(WID_TB_LEFT, !any);
		this->SetWidgetDisabledState(WID_TB_AHEAD, !any);
		this->SetWidgetDisabledState(WID_TB_RIGHT, !any);
		this->SetWidgetDisabledState(WID_TB_FOLLOW, !any);
		this->SetWidgetDisabledState(WID_TB_LEVEL, !any);
		this->SetWidgetDisabledState(WID_TB_DOWN, !any || !can_slope);
		this->SetWidgetDisabledState(WID_TB_UP, !any || !can_slope);

		this->SetWidgetLoweredState(WID_TB_LEFT, (building || placing) && _builder.bend == TrackBend::Left);
		this->SetWidgetLoweredState(WID_TB_AHEAD, (building || placing) && _builder.bend == TrackBend::Ahead);
		this->SetWidgetLoweredState(WID_TB_RIGHT, (building || placing) && _builder.bend == TrackBend::Right);
		this->SetWidgetLoweredState(WID_TB_FOLLOW, (building || placing) && _builder.slope == TrackSlope::Follow);
		this->SetWidgetLoweredState(WID_TB_LEVEL, (building || placing) && _builder.slope == TrackSlope::Level);
		this->SetWidgetLoweredState(WID_TB_DOWN, (building || placing) && _builder.slope == TrackSlope::Down);
		this->SetWidgetLoweredState(WID_TB_UP, (building || placing) && _builder.slope == TrackSlope::Up);

		this->SetWidgetDisabledState(WID_TB_DEMOLISH, !CanRemovePiece(selected ? _builder.selected : building ? _builder.head.behind : TrackPiece{}));
		this->SetWidgetDisabledState(WID_TB_PREVIOUS, !(selected || (building && _builder.head.behind.IsValid())));
		this->SetWidgetDisabledState(WID_TB_NEXT, !(selected || (building && FollowPiece(_builder.head.behind).IsValid())));
		this->SetWidgetDisabledState(WID_TB_TURN, !(placing || selected || (building && _builder.head.behind.IsValid())));
		this->SetWidgetLoweredState(WID_TB_NEW, placing);
		this->SetWidgetDisabledState(WID_TB_LOWER, !placing);
		this->SetWidgetDisabledState(WID_TB_HIGHER, !placing);
	}

	/** Let the player choose where to start. */
	void StartPlacing()
	{
		_builder.pending.active = false;
		SetObjectToPlaceWnd(GetRailTypeInfo(GetCurrentRailType())->cursor.autorail, PAL_NONE, HT_RECT, this);
		_builder.mode = TrackBuilderMode::Placing;
		_builder.head = {};
		_builder.bend = TrackBend::Ahead;
		_builder.slope = TrackSlope::Follow;
		this->copy_height = false;
		this->drag_height = false;
		this->Update();
	}

	/**
	 * Go on building from somewhere.
	 * @param head Where to start.
	 */
	void StartBuilding(const TrackHead &head)
	{
		_builder.mode = TrackBuilderMode::Building;
		_builder.head = head;
		_builder.selected = {};
		if (_thd.GetCallbackWnd() == this) ResetObjectToPlace();
		this->Update();
		this->ScrollIntoView();
	}

	/**
	 * Select a piece of existing track.
	 * @param piece The piece.
	 */
	void Select(const TrackPiece &piece)
	{
		_builder.mode = TrackBuilderMode::Selected;
		_builder.selected = piece;
		_builder.head = {};
		_builder.bend = TrackBend::Ahead;
		_builder.slope = TrackSlope::Follow;
		if (_thd.GetCallbackWnd() == this) ResetObjectToPlace();
		this->Update();
		this->ScrollIntoView();
	}

	/**
	 * Continue from a piece that the player pointed at: from the end of the track when it is there, and otherwise select it.
	 * @param piece The piece.
	 */
	void PickUp(const TrackPiece &piece)
	{
		_builder.bend = TrackBend::Ahead;
		_builder.slope = TrackSlope::Follow;
		if (!FollowPiece(piece).IsValid()) {
			this->StartBuilding(HeadAfter(piece));
		} else if (const TrackPiece reverse = ReversePiece(piece); reverse.IsValid() && !FollowPiece(reverse).IsValid()) {
			this->StartBuilding(HeadAfter(reverse));
		} else {
			this->Select(piece);
		}
	}

	/**
	 * Choose the bend and the slope that give a certain piece.
	 * @param piece The piece.
	 * @param heading Where the track was going before it.
	 * @param[out] bend The bend.
	 * @param[out] slope The slope.
	 */
	static void MatchPiece(const TrackPiece &piece, Direction heading, TrackBend &bend, TrackSlope &slope)
	{
		switch (DirDifference(TrackdirToHeading(piece.trackdir), heading)) {
			case DirDiff::Left45: bend = TrackBend::Left; break;
			case DirDiff::Right45: bend = TrackBend::Right; break;
			default: bend = TrackBend::Ahead; break;
		}
		if (!IsLayerTile(piece.tile)) {
			slope = TrackSlope::Follow;
		} else if (!IsLayerRamp(piece.tile)) {
			slope = TrackSlope::Level;
		} else {
			slope = GetLayerRampDirection(piece.tile) == TrackdirToExitdir(piece.trackdir) ? TrackSlope::Up : TrackSlope::Down;
		}
	}

	/** Build the piece that is shown. */
	void Build()
	{
		if (_builder.pending.active || !_builder.plan.IsPossible()) return;
		_builder.pending = {};
		_builder.pending.active = true;
		this->BuildStep();
	}

	/** Build the next step of the plan, or finish when there are no more. */
	void BuildStep()
	{
		/* What is there already does not have to be built. */
		while (_builder.pending.step < _builder.plan.steps.size() && _builder.plan.steps[_builder.pending.step].exists) this->Advance();

		if (_builder.pending.step >= _builder.plan.steps.size()) {
			_builder.pending.active = false;
			_builder.bend = TrackBend::Ahead;
			/* When this joins on to existing track, go along with that. */
			if (const TrackPiece next = FollowPiece(_builder.head.behind); next.IsValid()) MatchPiece(next, _builder.head.heading, _builder.bend, _builder.slope);
			this->StartBuilding(_builder.head);
			return;
		}

		const TrackStepPlan step = _builder.plan.steps[_builder.pending.step];
		_builder.pending.tile = step.tile;
		AutoRestoreBackup keys(_input_pressed, ControlInputs{_input_pressed}.Reset(ControlInput::Shift)); // Shift has another meaning here than showing the costs.
		bool sent;
		if (step.IsRamp()) {
			sent = Command<Commands::BuildTrackRamp>::Post(STR_ERROR_CAN_T_BUILD_RAILROAD_TRACK, CcTrackBuilder, step.tile, GetCurrentRailType(), step.Uphill());
		} else {
			sent = Command<Commands::BuildRail>::Post(STR_ERROR_CAN_T_BUILD_RAILROAD_TRACK, CcTrackBuilder, step.tile, GetCurrentRailType(), TrackdirToTrack(step.trackdir), _settings_client.gui.auto_remove_signals);
		}
		if (!sent && _builder.pending.active) this->OnFailed();
	}

	/** Move over the step that has just been built. */
	void Advance()
	{
		_builder.head = HeadAfterStep(_builder.head, _builder.plan.steps[_builder.pending.step]);
		_builder.pending.step++;
	}

	/** Remove the last piece, or the one that is selected. */
	void Demolish()
	{
		if (_builder.pending.active) return;
		const TrackPiece piece = _builder.mode == TrackBuilderMode::Selected ? _builder.selected : _builder.head.behind;
		if (!CanRemovePiece(piece)) return;

		const TrackHead after = HeadBefore(piece);
		_builder.pending = {};
		_builder.pending.active = true;
		_builder.pending.remove = true;
		_builder.pending.tile = piece.tile;
		_builder.pending.after = after;

		/* Offer the same piece again, so that something removed by accident can be put back. */
		MatchPiece(piece, after.heading, _builder.pending.bend, _builder.pending.slope);

		AutoRestoreBackup keys(_input_pressed, ControlInputs{_input_pressed}.Reset(ControlInput::Shift));
		const bool sent = Command<Commands::RemoveRail>::Post(STR_ERROR_CAN_T_REMOVE_RAILROAD_TRACK, CcTrackBuilder, piece.tile, TrackdirToTrack(piece.trackdir));
		if (!sent && _builder.pending.active) this->OnFailed();
	}

	/** The command did not work. The game has shown why. */
	void OnFailed()
	{
		_builder.pending.active = false;
		/* The first half of a bend may have been built. */
		if (_builder.pending.step > 0) _builder.mode = TrackBuilderMode::Building;
		this->held = INVALID_WIDGET;
		this->Update();
	}

	/** The command has been carried out. */
	void OnDone()
	{
		if (_builder.pending.remove) {
			_builder.pending.active = false;
			_builder.bend = _builder.pending.bend;
			_builder.slope = _builder.pending.slope;
			this->StartBuilding(_builder.pending.after);
			return;
		}
		this->Advance();
		this->BuildStep();
	}

	/**
	 * Move along the track.
	 * @param forward Go in the direction of the arrow, rather than back.
	 */
	void Walk(bool forward)
	{
		if (_builder.pending.active) return;
		if (_builder.mode == TrackBuilderMode::Building) {
			const TrackPiece piece = forward ? FollowPiece(_builder.head.behind) : _builder.head.behind;
			if (piece.IsValid()) this->Select(piece);
			return;
		}
		if (_builder.mode != TrackBuilderMode::Selected) return;

		const TrackPiece current = _builder.selected;
		const TrackPiece piece = forward ? FollowPiece(current) : PieceBefore(current);
		if (piece.IsValid()) {
			this->Select(piece);
			return;
		}
		/* This is the end of the track, so go on building there. */
		this->held = INVALID_WIDGET;
		const TrackPiece end = forward ? current : ReversePiece(current);
		if (end.IsValid()) this->StartBuilding(HeadAfter(end));
	}

	/** Turn around. At the end of the track, that means going to the other end. */
	void Turn()
	{
		if (_builder.pending.active) return;
		switch (_builder.mode) {
			case TrackBuilderMode::Placing:
				_builder.start_dir = ChangeDiagDir(_builder.start_dir, DiagDirDiff::Right90);
				this->UpdateStart();
				this->Update();
				break;

			case TrackBuilderMode::Building: {
				const TrackPiece reverse = ReversePiece(_builder.head.behind);
				if (!reverse.IsValid()) break;
				_builder.bend = TrackBend::Ahead;
				_builder.slope = TrackSlope::Follow;
				this->StartBuilding(HeadAfter(LastPiece(reverse)));
				break;
			}

			case TrackBuilderMode::Selected: {
				const TrackPiece reverse = ReversePiece(_builder.selected);
				if (reverse.IsValid()) this->Select(reverse);
				break;
			}

			default: break;
		}
	}

	/**
	 * Choose the next piece. When a piece in the middle of the track is selected, this starts a branch there.
	 * @param bend Which way to go.
	 * @param slope What to do vertically.
	 */
	void Choose(TrackBend bend, TrackSlope slope)
	{
		if (_builder.pending.active || _builder.mode == TrackBuilderMode::Idle) return;
		_builder.bend = bend;
		_builder.slope = slope;
		if (_builder.mode == TrackBuilderMode::Selected) {
			this->StartBuilding(HeadAfter(_builder.selected));
		} else {
			this->Update();
		}
	}

	/** Work out where the first piece goes from where the mouse is. @return Whether that changed. */
	bool UpdateStart()
	{
		Point pos = _cursor.pos;

		if (IsCtrlPressed() && !this->copy_height) {
			const TrackPiece piece = FindPieceAt(pos.x, pos.y);
			const TileIndex tile = GetTileAtHeight(LAYER_VIEW_OFF, pos);
			if (piece.IsValid() || tile != INVALID_TILE) {
				this->copied_height = piece.IsValid() ? GetTileZ(piece.tile) : GetTileZ(tile);
				this->copy_height = true;
			}
		} else if (!IsCtrlPressed()) {
			this->copy_height = false;
		}

		if (IsShiftPressed() && !this->drag_height) {
			this->drag_height = true;
			this->drag_start = pos;
			this->drag_from = _builder.start_height;
		} else if (!IsShiftPressed()) {
			this->drag_height = false;
		}
		if (this->drag_height) {
			const int moved = ScaleByZoom(this->drag_start.y - pos.y, GetMainWindow()->viewport->zoom) / static_cast<int>(TILE_HEIGHT * ZOOM_BASE);
			this->SetStartHeight(this->drag_from + moved);
			pos = this->drag_start;
		}

		TrackHead head;
		if (this->copy_height) {
			const int z = this->copied_height + (this->drag_height ? _builder.start_height : 0);
			const TileIndex tile = GetTileAtHeight(z, pos);
			if (tile != INVALID_TILE) {
				head = HeadOnGround(tile, _builder.start_dir);
				head.z = z;
			}
		} else {
			const TileIndex tile = GetTileAtHeight(LAYER_VIEW_OFF, pos);
			if (tile != INVALID_TILE) {
				head = HeadOnGround(tile, _builder.start_dir);
				if (_builder.start_height != 0) head.z = GetTileZ(tile) + _builder.start_height;
			}
		}

		if (head.next == _builder.head.next && head.z == _builder.head.z && head.dir == _builder.head.dir) return false;
		_builder.head = head;
		return true;
	}

	void SetStartHeight(int height)
	{
		height = Clamp(height, -Map::LAYER_BASEMENT, 16);
		if (height == _builder.start_height) return;
		_builder.start_height = height;
		this->SetDirty();
	}

	void OnPlaceObject([[maybe_unused]] Point pt, [[maybe_unused]] TileIndex tile) override
	{
		if (_builder.mode != TrackBuilderMode::Placing || _builder.pending.active) return;

		/* Clicking on track means going on from there. */
		if (!this->copy_height && !this->drag_height) {
			const TrackPiece piece = FindPieceAt(_cursor.pos.x, _cursor.pos.y);
			if (piece.IsValid()) {
				this->PickUp(piece);
				return;
			}
		}

		this->UpdateStart();
		this->Update();
		if (!_builder.head.IsValid()) return;
		if (_builder.plan.IsPossible()) {
			this->Build();
		} else {
			ShowErrorMessage(GetEncodedString(STR_ERROR_CAN_T_BUILD_RAILROAD_TRACK), GetEncodedString(_builder.plan.error), WarningLevel::Info);
		}
	}

	void OnPlaceObjectAbort() override
	{
		if (_builder.mode != TrackBuilderMode::Placing) return;
		_builder.mode = TrackBuilderMode::Idle;
		_builder.head = {};
		this->Update();
	}

	/**
	 * Do what a button does.
	 * @param widget The button.
	 */
	void Press(WidgetID widget)
	{
		const bool sloped = _builder.slope == TrackSlope::Up || _builder.slope == TrackSlope::Down;
		switch (widget) {
			case WID_TB_LEFT: this->Choose(TrackBend::Left, sloped ? TrackSlope::Follow : _builder.slope); break;
			case WID_TB_AHEAD: this->Choose(TrackBend::Ahead, _builder.slope); break;
			case WID_TB_RIGHT: this->Choose(TrackBend::Right, sloped ? TrackSlope::Follow : _builder.slope); break;
			case WID_TB_FOLLOW: this->Choose(_builder.bend, TrackSlope::Follow); break;
			case WID_TB_LEVEL: this->Choose(_builder.bend, TrackSlope::Level); break;
			case WID_TB_DOWN: this->Choose(TrackBend::Ahead, TrackSlope::Down); break;
			case WID_TB_UP: this->Choose(TrackBend::Ahead, TrackSlope::Up); break;
			case WID_TB_BUILD: if (_builder.mode == TrackBuilderMode::Building) this->Build(); break;
			case WID_TB_DEMOLISH: this->Demolish(); break;
			case WID_TB_PREVIOUS: this->Walk(false); break;
			case WID_TB_NEXT: this->Walk(true); break;
			case WID_TB_TURN: this->Turn(); break;
			case WID_TB_NEW: this->StartPlacing(); break;
			case WID_TB_LOWER: this->SetStartHeight(_builder.start_height - 1); break;
			case WID_TB_HIGHER: this->SetStartHeight(_builder.start_height + 1); break;
			default: break;
		}
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		if (widget < WID_TB_LEFT || widget == WID_TB_STATUS || this->IsWidgetDisabled(widget)) return;
		SndClickBeep();
		switch (widget) {
			case WID_TB_BUILD: case WID_TB_DEMOLISH: case WID_TB_PREVIOUS: case WID_TB_NEXT: case WID_TB_LOWER: case WID_TB_HIGHER:
				this->held = widget;
				this->held_for = 0;
				break;
			default: break;
		}
		this->Press(widget);
	}

	EventState OnHotkey(int hotkey) override
	{
		if (this->IsWidgetDisabled(hotkey)) return EventState::NotHandled; // The key may do something else elsewhere.
		this->Press(hotkey);
		return EventState::Handled;
	}

	void OnRealtimeTick(uint delta_ms) override
	{
		/* Repeat a button that is held down. */
		if (!IsLeftButtonDown()) this->held = INVALID_WIDGET;
		if (this->held != INVALID_WIDGET) {
			this->held_for += delta_ms;
			if (this->held_for > 600) {
				this->held_for -= 150;
				if (!this->IsWidgetDisabled(this->held)) this->Press(this->held);
			}
		}

		if (_builder.pending.active) return;
		this->since_refresh += delta_ms;
		this->since_flash += delta_ms;

		if (_builder.mode == TrackBuilderMode::Placing && this->UpdateStart()) {
			this->since_refresh = 0;
			this->Update();
		}
		if (this->since_flash > 400 && IsBuilderVisible()) {
			this->since_flash = 0;
			_builder.flash = !_builder.flash;
			MarkBuilderDirty();
		}
		if (this->since_refresh > 500) {
			this->since_refresh = 0;
			this->CheckPieces();
		}
	}

	/** The world may have changed: check whether everything is still there. */
	void CheckPieces()
	{
		auto gone = [](const TrackPiece &piece) { return piece.IsValid() && !GetBuilderTracks(piece.tile).Test(TrackdirToTrack(piece.trackdir)); };
		if (_builder.mode == TrackBuilderMode::Selected && gone(_builder.selected)) {
			_builder.mode = TrackBuilderMode::Idle;
			this->Update();
			return;
		}
		if (_builder.mode == TrackBuilderMode::Building && gone(_builder.head.behind)) _builder.head.behind = {};
		this->Replan();
		this->UpdateButtons();
		this->SetDirty();
	}

	std::string GetHeightText(int z, int ground) const
	{
		if (z == ground) return GetString(STR_TRACK_BUILDER_ON_GROUND);
		return z < ground ? GetString(STR_TRACK_BUILDER_BELOW_GROUND, ground - z) : GetString(STR_TRACK_BUILDER_ABOVE_GROUND, z - ground);
	}

	/** Describe what is going on. @return The text. */
	std::string GetStatus() const
	{
		switch (_builder.mode) {
			case TrackBuilderMode::Placing: return GetString(STR_TRACK_BUILDER_STATUS_PLACING, _builder.head.IsValid() ? this->GetHeightText(_builder.head.z, GetTileZ(_builder.head.next)) : this->GetHeightText(_builder.start_height, 0));
			case TrackBuilderMode::Building: return _builder.head.IsValid() ? GetString(STR_TRACK_BUILDER_STATUS_BUILDING, this->GetHeightText(_builder.head.z, GetTileZ(_builder.head.next))) : std::string{};
			case TrackBuilderMode::Selected: return GetString(STR_TRACK_BUILDER_STATUS_SELECTED, this->GetHeightText(GetTileZ(_builder.selected.tile), GetTileZ(SurfaceTile(_builder.selected.tile))));
			default: return GetString(STR_TRACK_BUILDER_STATUS_IDLE);
		}
	}

	/** Describe the next piece. @return The text. */
	std::string GetBuildText() const
	{
		switch (_builder.mode) {
			case TrackBuilderMode::Placing:
			case TrackBuilderMode::Building:
				if (_builder.plan.error != INVALID_STRING_ID) return GetString(STR_TRACK_BUILDER_BLOCKED, _builder.plan.error);
				if (_builder.plan.steps.empty()) return GetString(STR_TRACK_BUILDER_HINT_PLACING);
				if (_builder.mode == TrackBuilderMode::Placing) return GetString(STR_TRACK_BUILDER_CLICK_TO_START, _builder.plan.cost);
				if (_builder.plan.AllExists()) return GetString(STR_TRACK_BUILDER_EXISTS);
				return GetString(STR_TRACK_BUILDER_BUILD, _builder.plan.cost);
			case TrackBuilderMode::Selected: return GetString(STR_TRACK_BUILDER_HINT_SELECTED);
			default: return GetString(STR_TRACK_BUILDER_HINT_IDLE);
		}
	}

	std::string GetWidgetString(WidgetID widget, StringID stringid) const override
	{
		if (widget == WID_TB_CAPTION) return GetString(STR_TRACK_BUILDER_CAPTION, GetRailTypeInfo(GetCurrentRailType())->strings.name);
		return this->Window::GetWidgetString(widget, stringid);
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, [[maybe_unused]] const Dimension &padding, [[maybe_unused]] Dimension &fill, [[maybe_unused]] Dimension &resize) override
	{
		switch (widget) {
			case WID_TB_LEFT: case WID_TB_AHEAD: case WID_TB_RIGHT:
			case WID_TB_FOLLOW: case WID_TB_LEVEL: case WID_TB_DOWN: case WID_TB_UP:
				size.width = std::max<uint>(size.width, ScaleGUITrad(46));
				size.height = std::max<uint>(size.height, ScaleGUITrad(32));
				break;
			case WID_TB_STATUS:
				size.height = std::max<uint>(size.height, 2 * GetCharacterHeight(FontSize::Normal) + padding.height);
				break;
			case WID_TB_BUILD:
				size.width = std::max<uint>(size.width, ScaleGUITrad(190));
				size.height = std::max<uint>(size.height, ScaleGUITrad(TILE_PIXELS) + 3 * GetCharacterHeight(FontSize::Normal) + padding.height);
				break;
			default: break;
		}
	}

	/** Draw an arrow, or a line that shows a slope. */
	static void DrawIcon(const Rect &r, WidgetID widget, PixelColour colour)
	{
		const int cx = CentreBounds(r.left, r.right, 0);
		const int cy = CentreBounds(r.top, r.bottom, 0);
		const int u = std::max(1, ScaleGUITrad(3) / 2);
		const int w = 2 * u;

		auto arrow_head = [&](int x, int y, int dx, int dy) {
			/* A triangle that points in the direction (dx, dy), in units of one tenth. */
			const int len = 7 * u;
			const Point tip[] = {
				{x + dx * len / 10, y + dy * len / 10},
				{x - dy * len / 12, y + dx * len / 12},
				{x + dy * len / 12, y - dx * len / 12},
			};
			GfxFillPolygon(tip, colour);
		};

		switch (widget) {
			case WID_TB_AHEAD:
				GfxDrawLine(cx, cy + 9 * u, cx, cy - 2 * u, colour, w);
				arrow_head(cx, cy - 2 * u, 0, -10);
				break;
			case WID_TB_LEFT:
			case WID_TB_RIGHT: {
				const int s = widget == WID_TB_LEFT ? -1 : 1;
				GfxDrawLine(cx - s * 3 * u, cy + 9 * u, cx - s * 3 * u, cy + 2 * u, colour, w);
				GfxDrawLine(cx - s * 3 * u, cy + 2 * u, cx + s * 3 * u, cy - 4 * u, colour, w);
				arrow_head(cx + s * 3 * u, cy - 4 * u, s * 7, -7);
				break;
			}
			case WID_TB_LEVEL:
				GfxDrawLine(cx - 11 * u, cy, cx + 4 * u, cy, colour, w);
				arrow_head(cx + 4 * u, cy, 10, 0);
				break;
			case WID_TB_DOWN:
			case WID_TB_UP: {
				const int s = widget == WID_TB_DOWN ? 1 : -1;
				GfxDrawLine(cx - 10 * u, cy - s * 5 * u, cx + 4 * u, cy + s * 3 * u, colour, w);
				arrow_head(cx + 4 * u, cy + s * 3 * u, 9, s * 5);
				break;
			}
			case WID_TB_FOLLOW:
				/* Over a hill. */
				GfxDrawLine(cx - 12 * u, cy + 4 * u, cx - 7 * u, cy + 4 * u, colour, w);
				GfxDrawLine(cx - 7 * u, cy + 4 * u, cx - 2 * u, cy - 3 * u, colour, w);
				GfxDrawLine(cx - 2 * u, cy - 3 * u, cx + 2 * u, cy - 3 * u, colour, w);
				GfxDrawLine(cx + 2 * u, cy - 3 * u, cx + 6 * u, cy + 3 * u, colour, w);
				arrow_head(cx + 6 * u, cy + 3 * u, 5, 9);
				break;
			default: break;
		}
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		switch (widget) {
			case WID_TB_LEFT: case WID_TB_AHEAD: case WID_TB_RIGHT:
			case WID_TB_FOLLOW: case WID_TB_LEVEL: case WID_TB_DOWN: case WID_TB_UP:
				DrawIcon(r.Translate(this->IsWidgetLowered(widget) ? ScaleGUITrad(1) : 0, this->IsWidgetLowered(widget) ? ScaleGUITrad(1) : 0), widget, this->IsWidgetLowered(widget) ? PC_WHITE : PC_BLACK);
				break;

			case WID_TB_STATUS:
				DrawStringMultiLine(r.Shrink(WidgetDimensions::scaled.framerect), this->GetStatus(), TextColour::Black, {AlignmentH::Centre, AlignmentV::Middle});
				break;

			case WID_TB_BUILD: {
				const Rect ir = r.Shrink(WidgetDimensions::scaled.framerect);
				Rect text = ir;
				if (!_builder.plan.steps.empty() && _builder.plan.error == INVALID_STRING_ID) {
					/* A picture of the piece, as it is going to be. */
					const RailTypeInfo *rti = GetRailTypeInfo(GetCurrentRailType());
					const TrackStepPlan &first = _builder.plan.steps.front();
					const int x = CentreBounds(ir.left, ir.right, 0) - (_builder.plan.steps.size() > 1 ? ScaleSpriteTrad(8) : 0);
					const int y = ir.top + ScaleSpriteTrad(8);
					for (const TrackStepPlan &step : _builder.plan.steps) {
						const int dx = static_cast<int>(TileX(step.tile)) - static_cast<int>(TileX(first.tile));
						const int dy = static_cast<int>(TileY(step.tile)) - static_cast<int>(TileY(first.tile));
						DrawSprite(GetStepSprite(rti, step), PAL_NONE, x + ScaleSpriteTrad((dy - dx) * 32), y + ScaleSpriteTrad((dy + dx) * 16));
					}
					text.top = ir.top + ScaleGUITrad(TILE_PIXELS);
				}
				DrawStringMultiLine(text, this->GetBuildText(), TextColour::Black, {AlignmentH::Centre, AlignmentV::Middle});
				break;
			}

			default: break;
		}
	}

	void OnInvalidateData([[maybe_unused]] int data = 0, [[maybe_unused]] bool gui_scope = true) override
	{
		if (gui_scope) this->Update();
	}

	/* The first part is for the numeric keypad and the same as in other games, the second for keyboards that do not have one. */
	static inline HotkeyList hotkeys{"trackbuilder", {
		Hotkey({'4', 'Q'}, "left", WID_TB_LEFT),
		Hotkey({'W'}, "ahead", WID_TB_AHEAD),
		Hotkey({'6', 'E'}, "right", WID_TB_RIGHT),
		Hotkey({'2', 'D'}, "down", WID_TB_DOWN),
		Hotkey({'F'}, "level", WID_TB_LEVEL),
		Hotkey({'8', 'G'}, "up", WID_TB_UP),
		Hotkey({'H'}, "follow", WID_TB_FOLLOW),
		Hotkey({'5', WKC_RETURN, WKC_NUM_ENTER}, "build", WID_TB_BUILD),
		Hotkey({'0', WKC_BACKSPACE}, "demolish", WID_TB_DEMOLISH),
		Hotkey({WKC_COMMA}, "previous", WID_TB_PREVIOUS),
		Hotkey({WKC_PERIOD}, "next", WID_TB_NEXT),
		Hotkey({WKC_SLASH}, "turn", WID_TB_TURN),
		Hotkey({'N'}, "new", WID_TB_NEW),
		Hotkey({WKC_L_BRACKET}, "lower", WID_TB_LOWER),
		Hotkey({WKC_R_BRACKET}, "higher", WID_TB_HIGHER),
	}};
};

/**
 * Callback for the commands of the track builder.
 * @param result Whether it worked.
 * @param tile The tile of the command.
 */
void CcTrackBuilder(Commands, const CommandCost &result, TileIndex tile)
{
	if (result.Succeeded() && _settings_client.sound.confirm) SndPlayTileFx(SND_20_CONSTRUCTION_RAIL, SurfaceTile(tile));

	/* The player may have done something else in the meantime. */
	TrackBuilderWindow *w = dynamic_cast<TrackBuilderWindow *>(FindWindowById(WindowClass::BuildTrackPieces, 0));
	if (w == nullptr || !_builder.pending.active || _builder.pending.tile != tile) return;
	if (result.Succeeded()) {
		w->OnDone();
	} else {
		w->OnFailed();
	}
}

/**
 * The player clicked on the world without using a tool.
 * @param x Position on the screen.
 * @param y Position on the screen.
 * @return Whether that was meant for the track builder.
 */
bool TrackBuilderClick(int x, int y)
{
	TrackBuilderWindow *w = dynamic_cast<TrackBuilderWindow *>(FindWindowById(WindowClass::BuildTrackPieces, 0));
	if (w == nullptr || _builder.pending.active) return false;
	const TrackPiece piece = FindPieceAt(x, y);
	if (!piece.IsValid()) return false;
	SndClickBeep();
	w->PickUp(piece);
	return true;
}

static constexpr std::initializer_list<NWidgetPart> _nested_track_builder_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::DarkGreen),
		NWidget(WWT_CAPTION, Colours::DarkGreen, WID_TB_CAPTION), SetTextStyle(TextColour::White),
		NWidget(WWT_STICKYBOX, Colours::DarkGreen),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::DarkGreen),
		NWidget(NWID_VERTICAL), SetPIP(0, WidgetDimensions::unscaled.vsep_normal, 0), SetPadding(3),
			NWidget(WWT_LABEL, Colours::Invalid), SetStringTip(STR_TRACK_BUILDER_DIRECTION), SetFill(1, 0),
			NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
				NWidget(WWT_PANEL, Colours::Grey, WID_TB_LEFT), SetFill(1, 0), SetToolTip(STR_TRACK_BUILDER_LEFT_TOOLTIP), EndContainer(),
				NWidget(WWT_PANEL, Colours::Grey, WID_TB_AHEAD), SetFill(1, 0), SetToolTip(STR_TRACK_BUILDER_AHEAD_TOOLTIP), EndContainer(),
				NWidget(WWT_PANEL, Colours::Grey, WID_TB_RIGHT), SetFill(1, 0), SetToolTip(STR_TRACK_BUILDER_RIGHT_TOOLTIP), EndContainer(),
			EndContainer(),
			NWidget(WWT_LABEL, Colours::Invalid), SetStringTip(STR_TRACK_BUILDER_SLOPE), SetFill(1, 0),
			NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
				NWidget(WWT_PANEL, Colours::Grey, WID_TB_FOLLOW), SetFill(1, 0), SetToolTip(STR_TRACK_BUILDER_FOLLOW_TOOLTIP), EndContainer(),
				NWidget(WWT_PANEL, Colours::Grey, WID_TB_DOWN), SetFill(1, 0), SetToolTip(STR_TRACK_BUILDER_DOWN_TOOLTIP), EndContainer(),
				NWidget(WWT_PANEL, Colours::Grey, WID_TB_LEVEL), SetFill(1, 0), SetToolTip(STR_TRACK_BUILDER_LEVEL_TOOLTIP), EndContainer(),
				NWidget(WWT_PANEL, Colours::Grey, WID_TB_UP), SetFill(1, 0), SetToolTip(STR_TRACK_BUILDER_UP_TOOLTIP), EndContainer(),
			EndContainer(),
			NWidget(WWT_EMPTY, Colours::Invalid, WID_TB_STATUS), SetFill(1, 0),
			NWidget(WWT_PANEL, Colours::Grey, WID_TB_BUILD), SetFill(1, 0), EndContainer(),
			NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_TB_DEMOLISH), SetFill(1, 0), SetStringTip(STR_TRACK_BUILDER_DEMOLISH, STR_TRACK_BUILDER_DEMOLISH_TOOLTIP),
			NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
				NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_TB_PREVIOUS), SetFill(1, 0), SetStringTip(STR_TRACK_BUILDER_PREVIOUS, STR_TRACK_BUILDER_PREVIOUS_TOOLTIP),
				NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_TB_NEXT), SetFill(1, 0), SetStringTip(STR_TRACK_BUILDER_NEXT, STR_TRACK_BUILDER_NEXT_TOOLTIP),
			EndContainer(),
			NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
				NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_TB_TURN), SetFill(1, 0), SetStringTip(STR_TRACK_BUILDER_TURN, STR_TRACK_BUILDER_TURN_TOOLTIP),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_TB_NEW), SetFill(1, 0), SetStringTip(STR_TRACK_BUILDER_NEW, STR_TRACK_BUILDER_NEW_TOOLTIP),
			EndContainer(),
			NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
				NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_TB_LOWER), SetFill(1, 0), SetStringTip(STR_TRACK_BUILDER_LOWER, STR_TRACK_BUILDER_HEIGHT_TOOLTIP),
				NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_TB_HIGHER), SetFill(1, 0), SetStringTip(STR_TRACK_BUILDER_HIGHER, STR_TRACK_BUILDER_HEIGHT_TOOLTIP),
			EndContainer(),
		EndContainer(),
	EndContainer(),
};

static WindowDesc _track_builder_desc(
	WindowPosition::Automatic, "track_builder", 0, 0,
	WindowClass::BuildTrackPieces, WindowClass::None,
	WindowDefaultFlag::Construction,
	_nested_track_builder_widgets,
	&TrackBuilderWindow::hotkeys
);

/** Open the track builder, or bring it to the front. */
void ShowTrackBuilder()
{
	if (!Company::IsValidID(_local_company) || !ValParamRailType(GetCurrentRailType())) return;
	if (BringWindowToFrontById(WindowClass::BuildTrackPieces, 0) != nullptr) return;
	new TrackBuilderWindow(_track_builder_desc);
}
