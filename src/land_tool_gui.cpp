/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file land_tool_gui.cpp The window for shaping the land. */

#include "stdafx.h"
#include "land_shape.h"
#include "command_func.h"
#include "company_base.h"
#include "company_func.h"
#include "core/backup_type.hpp"
#include "gfx_func.h"
#include "landscape.h"
#include "layer_map.h"
#include "palette_func.h"
#include "slope_func.h"
#include "sound_func.h"
#include "strings_func.h"
#include "terraform_cmd.h"
#include "tilehighlight_func.h"
#include "viewport_func.h"
#include "window_func.h"
#include "window_gui.h"
#include "zoom_func.h"

#include "widgets/land_tool_widget.h"

#include "table/sprites.h"
#include "table/strings.h"

#include "safeguards.h"

static constexpr uint MAX_LAND_TOOL_SIZE = 10;

/** What the land tool is pointing at. There is only one of these windows, and it is local to the client. */
struct LandTool {
	bool active = false; ///< Is the tool in use?
	WidgetID mode = WID_LT_SHAPE; ///< What it does.
	uint size = 1; ///< Size of the area.
	bool smooth = false; ///< Let the land around it come along.
	TileIndex tile = INVALID_TILE; ///< Tile below the mouse.
	Slope corners = SLOPE_ELEVATED; ///< Corners to change.
	bool dragging = false; ///< The mouse button is down, so the selection is fixed.
};
static LandTool _land_tool;

/** Get the area that the tool is pointing at. @return The area. */
static TileArea GetSelectedLand() { return GetLandToolArea(_land_tool.tile, _land_tool.size); }

/** Redraw the outline. */
static void MarkLandToolDirty()
{
	if (_land_tool.tile == INVALID_TILE) return;
	const TileArea area = GetSelectedLand();
	int lowest = INT_MAX;
	int highest = 0;
	for (TileIndex t : area) {
		lowest = std::min(lowest, GetTileZ(t));
		highest = std::max(highest, GetTileMaxZ(t));
	}
	const int size = static_cast<int>(TILE_SIZE);
	const int x = TileX(area.tile) * size;
	const int y = TileY(area.tile) * size;
	const int w = area.w * size;
	const int h = area.h * size;
	static constexpr int MARGIN = 8 * ZOOM_BASE; // The outline is wider when zoomed out.
	MarkAllViewportsDirty(RemapCoords(x + w, y, 0).x - MARGIN, RemapCoords(x, y, highest * static_cast<int>(TILE_HEIGHT)).y - MARGIN,
			RemapCoords(x, y + h, 0).x + MARGIN, RemapCoords(x + w, y + h, lowest * static_cast<int>(TILE_HEIGHT)).y + MARGIN);
}

/**
 * Draw what the land tool is pointing at.
 * @param zoom Zoom level of the viewport. The current drawing area is in pixels on the screen.
 */
void DrawLandToolOverlay(ZoomLevel zoom)
{
	if (!_land_tool.active || _land_tool.tile == INVALID_TILE || _land_tool.mode == WID_LT_LEVEL) return;
	const int width = std::max(1, UnScaleByZoom(2 * ZOOM_BASE, zoom));
	const PixelColour colour = _land_tool.dragging ? PC_YELLOW : PC_WHITE;

	for (TileIndex t : GetSelectedLand()) {
		const CornerHeights h = GetCornerHeights(t);
		const int size = static_cast<int>(TILE_SIZE);
		const int x = TileX(t) * size;
		const int y = TileY(t) * size;
		auto point = [&](int dx, int dy, int z) -> Point {
			const Point pt = RemapCoords(x + dx, y + dy, z * static_cast<int>(TILE_HEIGHT));
			return {UnScaleByZoom(pt.x, zoom), UnScaleByZoom(pt.y, zoom)};
		};
		const std::array<Point, 4> corners{point(0, 0, h[0]), point(size, 0, h[1]), point(size, size, h[2]), point(0, size, h[3])};
		for (uint i = 0; i < 4; i++) {
			const Point &a = corners[i];
			const Point &b = corners[(i + 1) % 4];
			GfxDrawLine(a.x, a.y, b.x, b.y, colour, width);
		}

		/* Only one corner: fill it in. */
		static constexpr std::array<Slope, 4> CORNERS{SLOPE_N, SLOPE_W, SLOPE_S, SLOPE_E};
		for (uint i = 0; i < 4 && _land_tool.corners != SLOPE_ELEVATED; i++) {
			if ((_land_tool.corners & CORNERS[i]) == 0) continue;
			const Point &c = corners[i];
			const Point &before = corners[(i + 3) % 4];
			const Point &after = corners[(i + 1) % 4];
			const std::array<Point, 3> triangle{c, Point{(2 * c.x + before.x) / 3, (2 * c.y + before.y) / 3}, Point{(2 * c.x + after.x) / 3, (2 * c.y + after.y) / 3}};
			GfxFillPolygon(triangle, colour);
		}
	}
}

/** The window for shaping the land. */
struct LandToolWindow : Window {
	Point drag_pos{}; ///< Where the mouse was when the land last moved.
	bool held = false; ///< The mouse button is held down to keep raising or lowering.
	uint held_for = 0; ///< For how long.
	uint since_refresh = 0; ///< Time since the costs were worked out.
	Money raise_cost = -1; ///< Costs of going up, or -1 when that is not possible.
	Money lower_cost = -1; ///< Costs of going down, or -1 when that is not possible.

	LandToolWindow(WindowDesc &desc) : Window(desc)
	{
		this->CreateNestedTree();
		this->FinishInitNested(0);
	}

	void Close([[maybe_unused]] int data = 0) override
	{
		MarkLandToolDirty();
		_land_tool.active = false;
		_land_tool.tile = INVALID_TILE;
		this->Window::Close();
	}

	/**
	 * Start using the tool.
	 * @param mode One of the four mode buttons.
	 */
	void SetMode(WidgetID mode)
	{
		MarkLandToolDirty();
		if (IsLayerViewActive()) SetLayerView(LAYER_VIEW_OFF);
		CursorID cursor = SPR_CURSOR_LEVEL_LAND;
		if (mode == WID_LT_RAISE || mode == WID_LT_SHAPE) cursor = ANIMCURSOR_RAISELAND;
		if (mode == WID_LT_LOWER) cursor = ANIMCURSOR_LOWERLAND;
		SetObjectToPlaceWnd(cursor, PAL_NONE, HT_RECT, this);
		_land_tool.active = true;
		_land_tool.mode = mode;
		_land_tool.dragging = false;
		this->held = false;
		this->UpdateButtons();
	}

	void UpdateButtons()
	{
		for (WidgetID w : {WID_LT_SHAPE, WID_LT_RAISE, WID_LT_LOWER, WID_LT_LEVEL}) this->SetWidgetLoweredState(w, _land_tool.active && _land_tool.mode == w);
		this->SetWidgetLoweredState(WID_LT_SMOOTH, _land_tool.smooth);
		this->SetWidgetDisabledState(WID_LT_SMALLER, _land_tool.size <= 1);
		this->SetWidgetDisabledState(WID_LT_LARGER, _land_tool.size >= MAX_LAND_TOOL_SIZE);
		this->SetDirty();
	}

	/**
	 * Work with whatever command does what is needed.
	 * @param up Go up or down.
	 * @param shape Function for changing only the selected squares.
	 * @param terraform Function for changing one square and what is around it.
	 * @param level Function for changing an area and what is around it.
	 * @return The result of the function.
	 */
	template <typename Tshape, typename Tterraform, typename Tlevel>
	auto WithCommand(bool up, Tshape shape, Tterraform terraform, Tlevel level) const
	{
		const TileArea area = GetSelectedLand();
		const TileIndex end = area.tile + TileDiffXY(area.w - 1, area.h - 1);
		const LevelMode mode = up ? LevelMode::Raise : LevelMode::Lower;
		if (!_land_tool.smooth) return shape(end, area.tile, _land_tool.corners, mode);
		if (_land_tool.size == 1) {
			Slope corners = _land_tool.corners;
			if (corners == SLOPE_ELEVATED) {
				/* A slope gets flat first. The command cannot move corners that have already come along with others. */
				const CornerHeights h = GetCornerHeights(area.tile);
				const int limit = up ? std::ranges::min(h) : std::ranges::max(h);
				static constexpr std::array<Slope, 4> CORNERS{SLOPE_N, SLOPE_W, SLOPE_S, SLOPE_E};
				corners = SLOPE_FLAT;
				for (uint i = 0; i < 4; i++) {
					if (h[i] == limit) corners |= CORNERS[i];
				}
			}
			return terraform(area.tile, corners, up);
		}
		return level(end + TileDiffXY(1, 1), area.tile, mode); // This one works on corners.
	}

	/**
	 * Work out what a change would cost.
	 * @param up Go up or down.
	 * @return The costs, or -1 when it is not possible.
	 */
	Money GetCost(bool up) const
	{
		AutoRestoreBackup cur_company(_current_company, _local_company);
		const DoCommandFlags flags = DoCommandFlag::Auto;
		const CommandCost cost = this->WithCommand(up,
				[&](TileIndex end, TileIndex start, Slope corners, LevelMode mode) { return std::get<0>(Command<Commands::ShapeLand>::Do(flags, end, start, corners, mode)); },
				[&](TileIndex tile, Slope corners, bool dir) { return std::get<0>(Command<Commands::TerraformLand>::Do(flags, tile, corners, dir)); },
				[&](TileIndex end, TileIndex start, LevelMode mode) { return std::get<0>(Command<Commands::LevelLand>::Do(flags, end, start, false, mode)); });
		return cost.Succeeded() ? cost.GetCost() : Money(-1);
	}

	/**
	 * Raise or lower what is selected.
	 * @param up Go up or down.
	 * @return Whether it worked, as far as is known.
	 */
	bool Move(bool up)
	{
		if (_land_tool.tile == INVALID_TILE) return false;
		MarkLandToolDirty();
		const StringID error = up ? STR_ERROR_CAN_T_RAISE_LAND_HERE : STR_ERROR_CAN_T_LOWER_LAND_HERE;
		const bool ok = this->WithCommand(up,
				[&](TileIndex end, TileIndex start, Slope corners, LevelMode mode) { return Command<Commands::ShapeLand>::Post(error, CcTerraform, end, start, corners, mode); },
				[&](TileIndex tile, Slope corners, bool dir) { return Command<Commands::TerraformLand>::Post(error, CcTerraform, tile, corners, dir); },
				[&](TileIndex end, TileIndex start, LevelMode mode) { return Command<Commands::LevelLand>::Post(error, CcTerraform, end, start, false, mode); });
		MarkLandToolDirty();
		this->UpdateCosts();
		return ok;
	}

	void UpdateCosts()
	{
		this->since_refresh = 0;
		const bool any = _land_tool.active && _land_tool.tile != INVALID_TILE && _land_tool.mode != WID_LT_LEVEL;
		this->raise_cost = any ? this->GetCost(true) : Money(-1);
		this->lower_cost = any ? this->GetCost(false) : Money(-1);
		this->SetWidgetDirty(WID_LT_STATUS);
	}

	/** Find out what the mouse points at. */
	void UpdateSelection()
	{
		TileIndex tile = INVALID_TILE;
		Slope corners = SLOPE_ELEVATED;
		const Point pt = FindWindowFromPt(_cursor.pos.x, _cursor.pos.y) == GetMainWindow() ? GetTileBelowCursor() : Point{-1, -1};
		if (pt.x != -1) {
			tile = TileVirtXY(pt.x, pt.y);
			if (!IsValidTile(tile)) tile = INVALID_TILE;
			/* Close to a corner only that one, and otherwise the whole square. */
			const int x = pt.x & TILE_UNIT_MASK;
			const int y = pt.y & TILE_UNIT_MASK;
			auto side = [](int v) { return v < 6 ? -1 : v >= static_cast<int>(TILE_SIZE) - 6 ? 1 : 0; };
			if (_land_tool.size == 1 && side(x) != 0 && side(y) != 0) {
				corners = side(x) < 0 ? (side(y) < 0 ? SLOPE_N : SLOPE_E) : (side(y) < 0 ? SLOPE_W : SLOPE_S);
			}
		}
		if (tile == _land_tool.tile && corners == _land_tool.corners) return;
		MarkLandToolDirty();
		_land_tool.tile = tile;
		_land_tool.corners = corners;
		MarkLandToolDirty();
		this->UpdateCosts();
	}

	void SetSize(uint size)
	{
		MarkLandToolDirty();
		_land_tool.size = Clamp(size, 1U, MAX_LAND_TOOL_SIZE);
		_land_tool.corners = SLOPE_ELEVATED;
		MarkLandToolDirty();
		this->UpdateButtons();
		this->UpdateCosts();
	}

	void OnClick([[maybe_unused]] Point pt, WidgetID widget, [[maybe_unused]] int click_count) override
	{
		if (this->IsWidgetDisabled(widget)) return;
		switch (widget) {
			case WID_LT_SHAPE: case WID_LT_RAISE: case WID_LT_LOWER: case WID_LT_LEVEL:
				SndClickBeep();
				this->SetMode(widget);
				break;
			case WID_LT_SMALLER: this->SetSize(_land_tool.size - 1); break;
			case WID_LT_LARGER: this->SetSize(_land_tool.size + 1); break;
			case WID_LT_SMOOTH:
				SndClickBeep();
				_land_tool.smooth = !_land_tool.smooth;
				this->UpdateButtons();
				this->UpdateCosts();
				break;
			default: break;
		}
	}

	void OnPlaceObject([[maybe_unused]] Point pt, TileIndex tile) override
	{
		if (_land_tool.mode == WID_LT_LEVEL) {
			VpStartPlaceSizing(tile, VPM_X_AND_Y, DDSP_LEVEL_AREA);
			return;
		}
		this->UpdateSelection();
		if (_land_tool.tile == INVALID_TILE) return;
		_land_tool.dragging = true;
		this->drag_pos = _cursor.pos;
		this->held_for = 0;
		this->held = _land_tool.mode != WID_LT_SHAPE && this->Move(_land_tool.mode == WID_LT_RAISE);
		MarkLandToolDirty();
	}

	void OnPlaceDrag(ViewportPlaceMethod select_method, [[maybe_unused]] ViewportDragDropSelectionProcess select_proc, Point pt) override
	{
		VpSelectTilesWithMethod(pt.x, pt.y, select_method);
	}

	void OnPlaceMouseUp([[maybe_unused]] ViewportPlaceMethod select_method, [[maybe_unused]] ViewportDragDropSelectionProcess select_proc, Point pt, TileIndex start_tile, TileIndex end_tile) override
	{
		if (pt.x == -1) return;
		if (_land_tool.smooth) {
			Command<Commands::LevelLand>::Post(STR_ERROR_CAN_T_LEVEL_LAND_HERE, CcTerraform, end_tile, start_tile, false, LevelMode::Level);
		} else {
			Command<Commands::ShapeLand>::Post(STR_ERROR_CAN_T_LEVEL_LAND_HERE, CcTerraform, end_tile, start_tile, SLOPE_ELEVATED, LevelMode::Level);
		}
	}

	void OnPlaceObjectAbort() override
	{
		MarkLandToolDirty();
		_land_tool.active = false;
		_land_tool.dragging = false;
		_land_tool.tile = INVALID_TILE;
		this->UpdateButtons();
	}

	void OnRealtimeTick(uint delta_ms) override
	{
		if (!_land_tool.active) return;
		if (!IsLeftButtonDown() && _land_tool.dragging) {
			_land_tool.dragging = false;
			this->held = false;
			MarkLandToolDirty();
		}

		if (!_land_tool.dragging) {
			this->UpdateSelection();
		} else if (_land_tool.mode == WID_LT_SHAPE) {
			/* One level for each time that the mouse has moved as far as a level is high. */
			const int step = std::max(4, UnScaleByZoom(TILE_HEIGHT * ZOOM_BASE, GetMainWindow()->viewport->zoom));
			while (abs(this->drag_pos.y - _cursor.pos.y) >= step) {
				const bool up = _cursor.pos.y < this->drag_pos.y;
				this->drag_pos.y += up ? -step : step;
				if (!this->Move(up)) {
					/* Do not repeat the error for every bit of movement. */
					this->drag_pos.y = _cursor.pos.y;
					break;
				}
			}
		} else if (this->held) {
			this->held_for += delta_ms;
			if (this->held_for > 600) {
				this->held_for -= 250;
				this->held = this->Move(_land_tool.mode == WID_LT_RAISE);
			}
		}

		this->since_refresh += delta_ms;
		if (this->since_refresh > 1000) this->UpdateCosts();
	}

	std::string GetWidgetString(WidgetID widget, StringID stringid) const override
	{
		if (widget == WID_LT_SIZE) return GetString(STR_LAND_TOOL_SIZE, _land_tool.size, _land_tool.size);
		return this->Window::GetWidgetString(widget, stringid);
	}

	void UpdateWidgetSize(WidgetID widget, Dimension &size, const Dimension &padding, [[maybe_unused]] Dimension &fill, [[maybe_unused]] Dimension &resize) override
	{
		if (widget == WID_LT_SIZE) size.width = std::max(size.width, GetStringBoundingBox(GetString(STR_LAND_TOOL_SIZE, 10, 10)).width + padding.width);
		if (widget == WID_LT_STATUS) size.height = std::max(size.height, 3 * GetCharacterHeight(FontSize::Normal) + padding.height + WidgetDimensions::scaled.framerect.Vertical());
	}

	void DrawWidget(const Rect &r, WidgetID widget) const override
	{
		if (widget != WID_LT_STATUS) return;
		std::string text;
		auto cost = [](Money m) { return m < 0 ? GetString(STR_LAND_TOOL_NOT_POSSIBLE) : GetString(STR_LAND_TOOL_COST, m); };
		if (!_land_tool.active) {
			text = GetString(STR_LAND_TOOL_HINT_IDLE);
		} else if (_land_tool.mode == WID_LT_LEVEL) {
			text = GetString(STR_LAND_TOOL_HINT_LEVEL);
		} else if (_land_tool.tile == INVALID_TILE) {
			text = GetString(_land_tool.mode == WID_LT_SHAPE ? STR_LAND_TOOL_HINT_SHAPE : STR_LAND_TOOL_HINT_CLICK);
		} else {
			text = GetString(STR_LAND_TOOL_STATUS, _land_tool.size > 1 ? STR_LAND_TOOL_AREA : _land_tool.corners == SLOPE_ELEVATED ? STR_LAND_TOOL_WHOLE : STR_LAND_TOOL_CORNER,
					cost(this->raise_cost), cost(this->lower_cost));
		}
		DrawStringMultiLine(r.Shrink(WidgetDimensions::scaled.framerect), text, TextColour::Black, {AlignmentH::Centre, AlignmentV::Middle});
	}
};

static constexpr std::initializer_list<NWidgetPart> _nested_land_tool_widgets = {
	NWidget(NWID_HORIZONTAL),
		NWidget(WWT_CLOSEBOX, Colours::DarkGreen),
		NWidget(WWT_CAPTION, Colours::DarkGreen), SetStringTip(STR_LAND_TOOL_CAPTION, STR_TOOLTIP_WINDOW_TITLE_DRAG_THIS), SetTextStyle(TextColour::White),
		NWidget(WWT_STICKYBOX, Colours::DarkGreen),
	EndContainer(),
	NWidget(WWT_PANEL, Colours::DarkGreen),
		NWidget(NWID_VERTICAL), SetPIP(0, WidgetDimensions::unscaled.vsep_normal, 0), SetPadding(3),
			NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_LT_SHAPE), SetFill(1, 0), SetStringTip(STR_LAND_TOOL_SHAPE, STR_LAND_TOOL_SHAPE_TOOLTIP),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_LT_LEVEL), SetFill(1, 0), SetStringTip(STR_LAND_TOOL_LEVEL, STR_LAND_TOOL_LEVEL_TOOLTIP),
			EndContainer(),
			NWidget(NWID_HORIZONTAL, NWidContainerFlag::EqualSize),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_LT_RAISE), SetFill(1, 0), SetStringTip(STR_LAND_TOOL_RAISE, STR_LAND_TOOL_RAISE_TOOLTIP),
				NWidget(WWT_TEXTBTN, Colours::Grey, WID_LT_LOWER), SetFill(1, 0), SetStringTip(STR_LAND_TOOL_LOWER, STR_LAND_TOOL_LOWER_TOOLTIP),
			EndContainer(),
			NWidget(NWID_HORIZONTAL),
				NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_LT_SMALLER), SetMinimalSize(24, 0), SetStringTip(STR_LAND_TOOL_SMALLER, STR_LAND_TOOL_SIZE_TOOLTIP),
				NWidget(WWT_LABEL, Colours::Invalid, WID_LT_SIZE), SetFill(1, 0),
				NWidget(WWT_PUSHTXTBTN, Colours::Grey, WID_LT_LARGER), SetMinimalSize(24, 0), SetStringTip(STR_LAND_TOOL_LARGER, STR_LAND_TOOL_SIZE_TOOLTIP),
			EndContainer(),
			NWidget(WWT_TEXTBTN, Colours::Grey, WID_LT_SMOOTH), SetFill(1, 0), SetStringTip(STR_LAND_TOOL_SMOOTH, STR_LAND_TOOL_SMOOTH_TOOLTIP),
			NWidget(WWT_EMPTY, Colours::Invalid, WID_LT_STATUS), SetMinimalSize(190, 0), SetFill(1, 0),
		EndContainer(),
	EndContainer(),
};

static WindowDesc _land_tool_desc(
	WindowPosition::Automatic, "land_tool", 0, 0,
	WindowClass::LandTool, WindowClass::None,
	WindowDefaultFlag::Construction,
	_nested_land_tool_widgets
);

/**
 * Open the land tool, or bring it to the front.
 * @param mode What it should do: #LevelMode::Raise lets the player shape the land in both directions by dragging.
 */
void ShowLandTool(LevelMode mode)
{
	if (!Company::IsValidID(_local_company)) return;
	LandToolWindow *w = dynamic_cast<LandToolWindow *>(BringWindowToFrontById(WindowClass::LandTool, 0));
	if (w == nullptr) w = new LandToolWindow(_land_tool_desc);
	w->SetMode(mode == LevelMode::Level ? WID_LT_LEVEL : mode == LevelMode::Lower ? WID_LT_LOWER : WID_LT_SHAPE);
}
