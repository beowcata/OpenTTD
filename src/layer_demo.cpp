/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file layer_demo.cpp Console commands to look at the layers, and to build a demonstration railway with the ordinary commands. */

#include "stdafx.h"
#include "layer_map.h"
#include "console_func.h"
#include "console_internal.h"
#include "core/backup_type.hpp"
#include "core/string_consumer.hpp"
#include "command_func.h"
#include "company_base.h"
#include "company_func.h"
#include "engine_base.h"
#include "engine_func.h"
#include "landscape_cmd.h"
#include "order_base.h"
#include "order_cmd.h"
#include "rail_cmd.h"
#include "rail_map.h"
#include "signal_func.h"
#include "station_base.h"
#include "station_cmd.h"
#include "strings_func.h"
#include "terraform_cmd.h"
#include "town.h"
#include "train.h"
#include "vehicle_cmd.h"
#include "vehicle_func.h"
#include "viewport_func.h"
#include "window_func.h"

#include "safeguards.h"

static const DoCommandFlags DEMO_FLAGS{DoCommandFlag::Execute, DoCommandFlag::Auto};
static Money _demo_cost;
static int _demo_errors;

/**
 * Keep track of the results of the commands that build the demonstration.
 * @param what What was being built.
 * @param cost The result.
 * @return Whether it succeeded.
 */
static bool DemoCheck(std::string_view what, const CommandCost &cost)
{
	UpdateSignalsInBuffer(); // Normally done after each command from the player.

	if (cost.Succeeded()) {
		_demo_cost += cost.GetCost();
		return true;
	}
	_demo_errors++;
	IConsolePrint(CC_ERROR, "{}: {}", what, cost.GetErrorMessage() == INVALID_STRING_ID ? "failed" : GetString(cost.GetErrorMessage()));
	return false;
}

/** Everything is laid out along the X axis, relative to the middle of a town. */
struct DemoSite {
	TileIndex middle;
	RailType rt;
	int ground;

	TileIndex At(int i, int j) const { return TileXY(TileX(this->middle) + i, TileY(this->middle) + j); }
	TileIndex At(int i, int j, int depth) const { return depth == 0 ? this->At(i, j) : LayerTile(this->At(i, j), this->ground - depth); }

	void Rail(int i, int j, int depth, Track track) const
	{
		DemoCheck(fmt::format("Track at {},{} depth {}", i, j, depth), Command<Commands::BuildRail>::Do(DEMO_FLAGS, this->At(i, j, depth), this->rt, track, true));
	}

	void RailX(int from, int to, int j, int depth) const
	{
		for (int i = from; i <= to; i++) this->Rail(i, j, depth, Track::X);
	}

	void Ramp(int i, int j, int depth, DiagDirection uphill) const
	{
		DemoCheck(fmt::format("Ramp at {},{} depth {}", i, j, depth), Command<Commands::BuildTrackRamp>::Do(DEMO_FLAGS, LayerTile(this->At(i, j), this->ground - depth), this->rt, uphill));
	}

	void Signal(int i, int j, int depth, DiagDirection heading) const
	{
		Trackdir td = heading == DiagDirection::SW ? Trackdir::X_SW : Trackdir::X_NE;
		DemoCheck(fmt::format("Signal at {},{}", i, j), Command<Commands::BuildSignal>::Do(DEMO_FLAGS, this->At(i, j, depth), Track::X, SignalType::Path,
				SignalVariant::Electric, false, false, false, SignalType::Path, SignalType::Path, 0, SignalAlongTrackdir(td)));
	}

	StationID Stop(int i, int j, int depth, int platforms, int length, Axis axis = Axis::X) const
	{
		TileIndex tile = this->At(i, j, depth);
		if (!DemoCheck("Station", Command<Commands::BuildRailStation>::Do(DEMO_FLAGS, tile, this->rt, axis, platforms, length, STAT_CLASS_DFLT, 0, NEW_STATION, true))) return StationID::Invalid();
		return GetStationIndex(tile);
	}
};

/**
 * Build a train and send it on its way.
 * @param depot The depot to build in.
 * @param stops The stations to visit.
 */
static void DemoTrain(TileIndex depot, std::initializer_list<StationID> stops)
{
	EngineID loco = EngineID::Invalid();
	EngineID wagon = EngineID::Invalid();
	for (const Engine *e : Engine::IterateType(VehicleType::Train)) {
		if (!IsEngineBuildable(e->index, VehicleType::Train, _current_company)) continue;
		const RailVehicleInfo &rvi = e->VehInfo<RailVehicleInfo>();
		if (!rvi.railtypes.Test(GetRailType(depot))) continue;
		if (rvi.railveh_type == RailVehicleType::Wagon) {
			if (wagon == EngineID::Invalid() && IsCargoInClass(e->GetDefaultCargoType(), CargoClass::Passengers)) wagon = e->index;
		} else if (loco == EngineID::Invalid() || e->GetPower() > Engine::Get(loco)->GetPower()) {
			loco = e->index;
		}
	}
	if (loco == EngineID::Invalid() || wagon == EngineID::Invalid()) {
		IConsolePrint(CC_ERROR, "No suitable trains in this year");
		return;
	}

	for (int i = 0; i < 5; i++) {
		DemoCheck("Wagon", std::get<0>(Command<Commands::BuildVehicle>::Do(DoCommandFlag::Execute, depot, wagon, true, INVALID_CARGO, ClientID::Invalid)));
	}
	auto [cost, id, refit, mail, cargoes] = Command<Commands::BuildVehicle>::Do(DoCommandFlag::Execute, depot, loco, true, INVALID_CARGO, ClientID::Invalid);
	if (!DemoCheck("Locomotive", cost)) return;

	VehicleOrderID n = 0;
	for (StationID st : stops) {
		Order order;
		order.MakeGoToStation(st);
		order.SetStopLocation(OrderStopLocation::FarEnd);
		DemoCheck("Order", Command<Commands::InsertOrder>::Do(DoCommandFlag::Execute, id, n++, order));
	}
	DemoCheck("Start", Command<Commands::StartStopVehicle>::Do(DoCommandFlag::Execute, id, false));
}

/** Build two surface stations with an underground one between them. @copydoc IConsoleCmdProc */
static bool ConLayerDemo(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Build a demonstration railway beneath a town. Usage: 'layer_demo'.");
		return true;
	}
	CompanyID company = _local_company;
	if (!Company::IsValidID(company)) {
		for (const Company *c : Company::Iterate()) {
			company = c->index;
			break;
		}
	}
	if (!Company::IsValidID(company) || Map::MaxLayerHeight() < 0) {
		IConsolePrint(CC_ERROR, "This needs a company, and a map with layers");
		return true;
	}

	/* The biggest town that is far enough from the edges. */
	const Town *town = nullptr;
	for (const Town *t : Town::Iterate()) {
		if (!IsInsideMM(TileX(t->xy), 26, Map::MaxX() - 26) || !IsInsideMM(TileY(t->xy), 14, Map::MaxY() - 14)) continue;
		if (town == nullptr || t->cache.population > town->cache.population) town = t;
	}
	if (town == nullptr) {
		IConsolePrint(CC_ERROR, "No suitable town");
		return true;
	}

	AutoRestoreBackup cur_company(_current_company, company);
	_demo_cost = 0;
	_demo_errors = 0;

	DemoSite site{town->xy, RAILTYPE_RAIL, GetTileMaxZ(town->xy)};
	const TileIndex reference = town->xy;
	for (int side : {-1, 1}) {
		/* Level the ground for the surface stations at the height of the town. */
		Command<Commands::LevelLand>::Do(DEMO_FLAGS, site.At(side * 13, side == 1 ? -12 : -4), reference, false, LevelMode::Level);
		int reach = side == 1 ? 12 : 4;
		Command<Commands::LevelLand>::Do(DEMO_FLAGS, site.At(side * 24, reach), site.At(side * 13, -reach), false, LevelMode::Level);
		for (int i = 13; i <= 24; i++) {
			for (int j = 0; j <= 1; j++) Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, site.At(side * i, j));
		}
	}

	/* West side: depot, station, and down in two steps. */
	DemoCheck("Depot", Command<Commands::BuildRailDepot>::Do(DEMO_FLAGS, site.At(-22, 0), site.rt, DiagDirection::SW));
	StationID west = site.Stop(-21, 0, 0, 1, 4);
	site.RailX(-17, -16, 0, 0);
	site.Signal(-17, 0, 0, DiagDirection::SW);
	site.Ramp(-15, 0, 1, DiagDirection::NE);
	site.Ramp(-14, 0, 2, DiagDirection::NE);

	/* The main line, two levels below the town, with a station and a passing loop. */
	site.RailX(-13, -3, 0, 2);
	StationID middle = site.Stop(-2, 0, 2, 2, 4);
	site.RailX(2, 13, 0, 2);
	site.Rail(-6, 0, 2, Track::Right);
	site.Rail(-6, 1, 2, Track::Left);
	site.RailX(-5, -3, 1, 2);
	site.RailX(2, 4, 1, 2);
	site.Rail(5, 1, 2, Track::Upper);
	site.Rail(5, 0, 2, Track::Lower);
	for (int j : {0, 1}) {
		site.Signal(-3, j, 2, DiagDirection::NE);
		site.Signal(2, j, 2, DiagDirection::SW);
	}

	/* East side: up again. */
	site.Ramp(14, 0, 2, DiagDirection::SW);
	site.Ramp(15, 0, 1, DiagDirection::SW);
	site.RailX(16, 17, 0, 0);
	site.Signal(17, 0, 0, DiagDirection::NE);
	StationID east = site.Stop(18, 0, 0, 1, 4);
	DemoCheck("Depot", Command<Commands::BuildRailDepot>::Do(DEMO_FLAGS, site.At(22, 0), site.rt, DiagDirection::NE));

	/* Another tunnel, that crosses right above the main line. */
	for (int j = -5; j <= 5; j++) site.Rail(-9, j, 1, Track::Y);

	/* The same again, but upwards: a line on stilts that crosses over the main line on the surface. */
	for (int j = -12; j <= 11; j++) Command<Commands::LandscapeClear>::Do(DoCommandFlag::Execute, site.At(16, j == 0 ? 1 : j));
	DemoCheck("Depot", Command<Commands::BuildRailDepot>::Do(DEMO_FLAGS, site.At(16, -12), site.rt, DiagDirection::SE));
	StationID north = site.Stop(16, -11, 0, 1, 4, Axis::Y);
	for (int j : {-7, -6, -5, 5, 6}) site.Rail(16, j, 0, Track::Y);
	site.Ramp(16, -4, 0, DiagDirection::SE);
	site.Ramp(16, -3, -1, DiagDirection::SE);
	for (int j = -2; j <= 2; j++) site.Rail(16, j, -2, Track::Y);
	site.Ramp(16, 3, -1, DiagDirection::NW);
	site.Ramp(16, 4, 0, DiagDirection::NW);
	StationID south = site.Stop(16, 7, 0, 1, 4, Axis::Y);
	if (north != StationID::Invalid() && south != StationID::Invalid()) DemoTrain(site.At(16, -12), {south, north});

	if (west != StationID::Invalid() && middle != StationID::Invalid() && east != StationID::Invalid()) {
		DemoTrain(site.At(-22, 0), {middle, east, middle, west});
		DemoTrain(site.At(22, 0), {middle, west, middle, east});
	}

	IConsolePrint(CC_INFO, "Built with {} errors, costing {}. Town at {}x{}, height {}", _demo_errors, _demo_cost, TileX(town->xy), TileY(town->xy), site.ground);
	ScrollMainWindowToTile(town->xy, true);
	return true;
}

/** Show where the trains are and how the stations are doing. @copydoc IConsoleCmdProc */
static bool ConLayerStatus(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Show the trains and stations with their heights. Usage: 'layer_status'.");
		return true;
	}
	for (const Train *t : Train::Iterate()) {
		if (!t->IsFrontEngine()) continue;
		IConsolePrint(CC_DEFAULT, "Train {} at {}x{} height {} speed {} order {} profit {}{}{}", t->unitnumber, TileX(t->tile), TileY(t->tile), GetTileZ(t->tile), t->cur_speed,
				t->cur_real_order_index, t->GetDisplayProfitThisYear() + t->GetDisplayProfitLastYear(), t->vehstatus.Test(VehState::Crashed) ? " CRASHED" : "", t->vehicle_flags.Test(VehicleFlag::PathfinderLost) ? " LOST" : "");
		uint cars = 0, capacity = 0, load = 0;
		for (const Train *u = t; u != nullptr; u = u->Next()) {
			cars++;
			capacity += u->cargo_cap;
			load += u->cargo.StoredCount();
		}
		IConsolePrint(CC_DEFAULT, "  {} cars, carrying {} of {}, {}", cars, load, capacity, t->current_order.IsType(OT_LOADING) ? "loading" : "moving");
	}
	for (const Station *st : Station::Iterate()) {
		if (!st->facilities.Test(StationFacility::Train)) continue;
		uint waiting = 0;
		uint rated = 0;
		for (const GoodsEntry &ge : st->goods) {
			waiting += ge.TotalCount();
			if (ge.HasRating()) rated++;
		}
		IConsolePrint(CC_DEFAULT, "Station {} height {}: waiting {}, cargoes served {}", st->GetCachedName(), GetTileZ(st->train_station.tile), waiting, rated);
		IConsolePrint(CC_DEFAULT, "  trains have stopped here: {}", st->time_since_load != 255 ? "yes" : "no");
	}
	return true;
}

/** Choose what to look at. @copydoc IConsoleCmdProc */
static bool ConLayer(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Look at, and build at, a height. Usage: 'layer <height>' or 'layer off'.");
		return true;
	}
	auto height = ParseInteger<int>(argv[1]);
	SetLayerView(height.has_value() ? *height : LAYER_VIEW_OFF);
	return true;
}

/** Register the console commands for layers. */
void RegisterLayerConsoleCommands()
{
	IConsole::CmdRegister("layer", ConLayer);
	IConsole::CmdRegister("layer_demo", ConLayerDemo);
	IConsole::CmdRegister("layer_status", ConLayerStatus);
}
