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
#include "company_cmd.h"
#include "company_func.h"
#include "engine_base.h"
#include "engine_func.h"
#include "land_shape.h"
#include "landscape_cmd.h"
#include "core/random_func.hpp"
#include "track_builder.h"
#include "track_func.h"
#include "tunnelbridge_map.h"
#include "order_base.h"
#include "order_cmd.h"
#include "rail.h"
#include "rail_cmd.h"
#include "rail_map.h"
#include "signal_func.h"
#include "station_base.h"
#include "station_cmd.h"
#include "strings_func.h"
#include "terraform_cmd.h"
#include "timer/timer.h"
#include "timer/timer_game_calendar.h"
#include "town.h"
#include "waypoint_cmd.h"
#include "water_cmd.h"
#include "road.h"
#include "road_cmd.h"
#include "newgrf_roadstop.h"
#include "train.h"
#include "vehicle_cmd.h"
#include "vehicle_func.h"
#include "viewport_func.h"
#include "window_func.h"

#include "table/strings.h"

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

static DemoSite _demo_site{INVALID_TILE, INVALID_RAILTYPE, 0}; ///< Where the last demonstration was built.
static CompanyID _demo_company = CompanyID::Invalid(); ///< Who owns it.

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

static bool _demo_pending; ///< Whether to build the demonstration as soon as there is a company.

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
		/* When a game has just started there is no company yet, so try again tomorrow. */
		_demo_pending = Map::MaxLayerHeight() >= 0;
		if (!_demo_pending) IConsolePrint(CC_ERROR, "This map is too large to have layers");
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
	_demo_site = site;
	_demo_company = company;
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

static int _test_failures;

/**
 * Check a condition.
 * @param what Description of the test.
 * @param ok The condition.
 */
static void ExpectTrue(std::string_view what, bool ok)
{
	if (!ok) _test_failures++;
	IConsolePrint(ok ? CC_INFO : CC_ERROR, "{} {}", ok ? "ok  " : "FAIL", what);
}

/**
 * Compare the result of a command to what we expect of it.
 * @param what Description of the test.
 * @param cost The result.
 * @param succeed Whether it should have succeeded.
 */
static void Expect(std::string_view what, const CommandCost &cost, bool succeed = true)
{
	UpdateSignalsInBuffer();
	std::string result = cost.Succeeded() ? fmt::format("cost {}", cost.GetCost()) :
			cost.GetErrorMessage() == INVALID_STRING_ID ? std::string{"refused"} : GetString(cost.GetErrorMessage());
	ExpectTrue(fmt::format("{} ({})", what, result), cost.Succeeded() == succeed);
}

/**
 * Reshape land all over the map, and check that nothing but the chosen squares moves.
 * @param keep Leave the result, instead of making the land even again.
 */
static void TestLand(bool keep)
{
	Randomizer random{7};
	uint changed = 0, refused = 0, wrong = 0;
	auto complain = [&wrong](std::string_view what, TileIndex t) {
		if (wrong++ < 10) IConsolePrint(CC_ERROR, "{} at {}x{}", what, TileX(t), TileY(t));
	};
	auto check = [&](TileIndex t) {
		const CornerHeights h = GetCornerHeights(t);
		if (GetTileMaxZ(t) != std::ranges::max(h) || GetTileZ(t) != std::ranges::min(h)) complain("Height does not match", t);
		if (IsTileFlat(t) != (std::ranges::max(h) == std::ranges::min(h))) complain("Flatness does not match", t);
		if (static_cast<int>(TileHeight(t)) != h[0]) complain("Northern corner does not match", t);
		for (uint i = 0; i < 4; i++) {
			if (abs(h[i] - h[(i + 1) % 4]) > 1) complain("Too steep", t);
		}
	};

	for (int round = 0; round < 6000; round++) {
		Company::Get(_current_company)->terraform_limit = UINT32_MAX; // There is a limit per day.
		const TileIndex tile = TileXY(4 + random.Next(Map::SizeX() - 16), 4 + random.Next(Map::SizeY() - 16));
		const uint size = random.Next(3) == 0 ? 1 + random.Next(6) : 1;
		const TileArea area = GetLandToolArea(tile, size);
		const TileIndex end = area.tile + TileDiffXY(area.w - 1, area.h - 1);
		static constexpr std::array<Slope, 4> CORNERS{SLOPE_N, SLOPE_W, SLOPE_S, SLOPE_E};
		const Slope corners = size == 1 && random.Next(2) == 0 ? CORNERS[random.Next(4)] : SLOPE_ELEVATED;
		const LevelMode mode = random.Next(8) == 0 ? LevelMode::Level : random.Next(5) < 3 ? LevelMode::Raise : LevelMode::Lower;

		std::map<TileIndex, CornerHeights> around;
		for (TileIndex t : TileArea(area).Expand(2)) {
			if (!area.Contains(t)) around[t] = GetCornerHeights(t);
		}
		const auto test = std::get<0>(Command<Commands::ShapeLand>::Do(DoCommandFlag::Auto, end, area.tile, corners, mode));
		if (test.Failed()) {
			refused++;
			continue;
		}
		const auto done = std::get<0>(Command<Commands::ShapeLand>::Do(DEMO_FLAGS, end, area.tile, corners, mode));
		if (done.Failed() || done.GetCost() != test.GetCost()) complain("The test said something else", tile);
		changed++;
		for (TileIndex t : area) check(t);
		for (const auto &[t, h] : around) {
			if (GetCornerHeights(t) != h) complain("A neighbour moved", t);
		}
	}

	uint own = 0, cliffs = 0, seen = 0;
	for (TileIndex t : Map::Iterate()) {
		if (!IsValidTile(t)) continue;
		check(t);
		if (HasOwnShape(t)) own++;
		for (DiagDirection dir : {DiagDirection::SE, DiagDirection::SW}) {
			if (!IsValidTile(t + TileOffsByDiagDir(dir))) continue;
			const bool cliff = IsCliffBetween(t, dir);
			if (cliff) cliffs++;
			if (cliff != IsCliffBetween(t + TileOffsByDiagDir(dir), ReverseDiagDir(dir))) complain("Cliff on one side only", t);
			if (cliff && TrackStep(t, dir) == t + TileOffsByDiagDir(dir)) complain("A way over a cliff", t);
			seen++;
		}
	}
	IConsolePrint(CC_INFO, "Changed {}, refused {}: {} squares with their own shape, {} cliffs", changed, refused, own, cliffs);
	ExpectTrue(fmt::format("Land is as it should be ({} mistakes)", wrong), wrong == 0 && changed > 1000 && own > 500 && cliffs > 500);
	if (keep) return;

	/* An even piece of land has to become ordinary land again. */
	uint tried = 0, left = 0;
	for (int i = 0; i < 400; i++) {
		Company::Get(_current_company)->terraform_limit = UINT32_MAX;
		const TileArea area = GetLandToolArea(TileXY(12 + random.Next(Map::SizeX() - 24), 12 + random.Next(Map::SizeY() - 24)), 8);
		const TileIndex end = area.tile + TileDiffXY(area.w - 1, area.h - 1);
		if (std::get<0>(Command<Commands::ShapeLand>::Do(DEMO_FLAGS, end, area.tile, SLOPE_ELEVATED, LevelMode::Level)).Failed()) continue;
		tried++;
		for (TileIndex t : TileArea(area.tile + TileDiffXY(1, 1), end - TileDiffXY(1, 1))) {
			if (HasOwnShape(t)) left++;
		}
	}
	ExpectTrue(fmt::format("Levelled land is ordinary again ({} areas, {} squares left)", tried, left), tried > 5 && left == 0);
}

static uint _cliff_x = 0; ///< Where the vehicles have to stop.

/** Send a bus and a ship to somewhere above a cliff, with a road and a canal that go right up to it on both sides. */
static void TestVehiclesAtCliff()
{
	Company::Get(_current_company)->terraform_limit = UINT32_MAX;
	auto usable = [](const TileArea &area) {
		for (TileIndex t : area) {
			if (!IsTileType(t, TileType::Clear) && !IsTileType(t, TileType::Trees)) return false;
		}
		return true;
	};
	for (TileIndex start : Map::Iterate()) {
		if (TileX(start) < 6 || TileX(start) + 20 > Map::MaxX() || TileY(start) < 6 || TileY(start) + 12 > Map::MaxY()) continue;
		const TileArea low(start, 6, 4);
		const TileArea high(start + TileDiffXY(6, 0), 6, 4);
		if (!usable(low) || !usable(high)) continue;
		auto shape = [](const TileArea &area, LevelMode mode) {
			return DemoCheck("Shape", std::get<0>(Command<Commands::ShapeLand>::Do(DEMO_FLAGS, area.tile + TileDiffXY(area.w - 1, area.h - 1), area.tile, SLOPE_ELEVATED, mode)));
		};
		std::ignore = std::get<0>(Command<Commands::ShapeLand>::Do(DEMO_FLAGS, high.tile + TileDiffXY(5, 3), low.tile, SLOPE_ELEVATED, LevelMode::Level)); // Fails when it is level already.
		if (!shape(high, LevelMode::Raise) || !shape(high, LevelMode::Raise)) continue;
		_cliff_x = TileX(high.tile);

		/* The road, with a depot at the side. */
		const RoadType rt = ROADTYPE_ROAD;
		auto road = [&](int x) { return start + TileDiffXY(x, 0); };
		for (int x = 0; x < 12; x++) DemoCheck("Road", Command<Commands::BuildRoad>::Do(DEMO_FLAGS, road(x), ROAD_X, rt, {}, TownID::Invalid()));
		DemoCheck("Road to the depot", Command<Commands::BuildRoad>::Do(DEMO_FLAGS, road(2), RoadBits{RoadBit::SE}, rt, {}, TownID::Invalid()));
		DemoCheck("Road depot", Command<Commands::BuildRoadDepot>::Do(DEMO_FLAGS, road(2) + TileDiffXY(0, 1), rt, DiagDirection::NW));
		std::array<TileIndex, 2> stops{road(4), road(9)};
		for (TileIndex t : stops) DemoCheck("Bus stop", Command<Commands::BuildRoadStop>::Do(DEMO_FLAGS, t, 1, 1, RoadStopType::Bus, true, DiagDirection::NE, rt, ROADSTOP_CLASS_DFLT, 0, NEW_STATION, true));

		/* The canal, with its depot and a buoy at both ends. */
		const TileIndex canal = start + TileDiffXY(0, 3);
		DemoCheck("Canal", Command<Commands::BuildCanal>::Do(DEMO_FLAGS, canal + TileDiffXY(11, 0), canal, WaterClass::Canal, false));
		DemoCheck("Ship depot", Command<Commands::BuildShipDepot>::Do(DEMO_FLAGS, canal, Axis::X));
		for (int x : {3, 9}) DemoCheck("Buoy", Command<Commands::BuildBuoy>::Do(DEMO_FLAGS, canal + TileDiffXY(x, 0)));

		auto buy = [](VehicleType type, TileIndex depot) -> Vehicle * {
			for (const Engine *e : Engine::IterateType(type)) {
				if (!IsEngineBuildable(e->index, type, _current_company)) continue;
				if (type == VehicleType::Road && RoadTypeIsTram(e->VehInfo<RoadVehicleInfo>().roadtype)) continue;
				auto [cost, id, capacity, mail, cargo] = Command<Commands::BuildVehicle>::Do(DEMO_FLAGS, depot, e->index, true, INVALID_CARGO, ClientID::Invalid);
				if (cost.Succeeded()) return Vehicle::Get(id);
			}
			return nullptr;
		};
		Vehicle *bus = buy(VehicleType::Road, road(2) + TileDiffXY(0, 1));
		Vehicle *ship = buy(VehicleType::Ship, canal);
		ExpectTrue("Bought a bus and a ship", bus != nullptr && ship != nullptr);
		if (bus == nullptr || ship == nullptr) return;
		VehicleOrderID nr = 0;
		for (TileIndex t : stops) {
			Order o{};
			o.MakeGoToStation(GetStationIndex(t));
			o.SetStopLocation(OrderStopLocation::FarEnd);
			DemoCheck("Bus order", Command<Commands::InsertOrder>::Do(DEMO_FLAGS, bus->index, nr++, o));
		}
		nr = 0;
		for (int x : {3, 9}) {
			Order o{};
			o.MakeGoToWaypoint(GetStationIndex(canal + TileDiffXY(x, 0)));
			DemoCheck("Ship order", Command<Commands::InsertOrder>::Do(DEMO_FLAGS, ship->index, nr++, o));
		}
		DemoCheck("Start the bus", Command<Commands::StartStopVehicle>::Do(DEMO_FLAGS, bus->index, false));
		DemoCheck("Start the ship", Command<Commands::StartStopVehicle>::Do(DEMO_FLAGS, ship->index, false));
		ExpectTrue(fmt::format("Cliff at {}", _cliff_x), IsCliffBetween(road(5), DiagDirection::SW) && IsCliffBetween(canal + TileDiffXY(5, 0), DiagDirection::SW));
		return;
	}
	ExpectTrue("Found room", false);
}

/**
 * Let the track builder wander over the map, and check after each piece that it is connected in the way that was promised.
 * In the end everything is removed again, which has to lead back over exactly the same places.
 * @param rt The type of rail.
 */
static void TestTrackBuilder(RailType rt)
{
	struct Done {
		TrackHead head;
		TrackPiece piece;
	};
	Randomizer random{42};
	uint built = 0, surface = 0, tunnels = 0, bridges = 0, ramps = 0, cuttings = 0, climbs = 0, wrong = 0, removed = 0;

	auto complain = [&wrong](std::string_view what, const TrackHead &head, const TrackPiece &piece) {
		if (wrong++ < 10) IConsolePrint(CC_ERROR, "{}: head {}x{} z {} dir {}, piece {}x{} layer {} trackdir {}", what, TileX(head.next), TileY(head.next), head.z, to_underlying(head.dir),
				TileX(piece.tile), TileY(piece.tile), IsLayerTile(piece.tile) ? LayerHeight(piece.tile) : 99, to_underlying(piece.trackdir));
	};
	auto same = [](const TrackHead &a, const TrackHead &b) { return a.next == b.next && a.z == b.z && a.dir == b.dir; };

	for (int walk = 0; walk < 400; walk++) {
		const TileIndex start = TileXY(8 + random.Next(Map::SizeX() - 16), 8 + random.Next(Map::SizeY() - 16));
		TrackHead head = HeadOnGround(start, static_cast<DiagDirection>(random.Next(4)));
		if (random.Next(3) == 0) head.z += static_cast<int>(random.Next(9)) - 4;
		std::vector<Done> done;
		std::set<TileIndex> ours;
		TrackSlope slope = TrackSlope::Follow;

		for (int i = 0; i < 40 && head.IsValid(); i++) {
			TrackBend bend = TrackBend::Ahead;
			switch (random.Next(8)) {
				case 0: bend = TrackBend::Left; break;
				case 1: bend = TrackBend::Right; break;
				case 2: slope = TrackSlope::Up; break;
				case 3: slope = TrackSlope::Down; break;
				case 4: slope = TrackSlope::Level; break;
				case 5: slope = TrackSlope::Follow; break;
				default: break;
			}
			if (bend != TrackBend::Ahead && (slope == TrackSlope::Up || slope == TrackSlope::Down)) slope = TrackSlope::Level;

			const TrackPlan plan = PlanTrack(head, bend, slope, rt);
			if (!plan.IsPossible()) continue;
			/* Leave the demonstration alone. */
			if (std::ranges::any_of(plan.steps, [&](const TrackStepPlan &step) { return GetBuilderTracks(step.tile).Any() && !ours.contains(step.tile); })) break;

			for (const TrackStepPlan &step : plan.steps) {
				const TrackPiece piece{step.tile, step.trackdir};
				if (!step.exists) {
					DoCommandFlags flags = DEMO_FLAGS;
					CommandCost ret = step.IsRamp() ?
							Command<Commands::BuildTrackRamp>::Do(flags, step.tile, rt, step.Uphill()) :
							Command<Commands::BuildRail>::Do(flags.Set(DoCommandFlag::NoWater), step.tile, rt, TrackdirToTrack(step.trackdir), true);
					if (ret.Failed()) {
						/* The first half of a bend may be in the way of the second one. */
						if (plan.steps.size() == 1) complain("Did not build after all", head, piece);
						break;
					}
					built++;
					if (!IsLayerTile(step.tile)) {
						(step.z_in == step.z_out ? surface : climbs)++;
					} else if (step.IsRamp()) {
						ramps++;
					} else if (GetTrackThroughSurface(SurfaceTile(step.tile)) == step.tile) {
						cuttings++;
					} else {
						(LayerHeight(step.tile) < GetTileZ(SurfaceTile(step.tile)) ? tunnels : bridges)++;
					}
					done.push_back({head, piece});
					ours.insert(step.tile);
				}

				if (head.behind.IsValid()) {
					if (TrackStep(head.behind.tile, head.dir) != step.tile) complain("Not connected", head, piece);
					if (TrackStep(step.tile, ReverseDiagDir(head.dir)) != head.behind.tile) complain("Not connected backwards", head, piece);
					if (!FollowPiece(head.behind).IsValid()) complain("Cannot be followed", head, piece);
				}
				const TrackHead next = HeadAfterStep(head, step);
				if (next.IsValid() && !same(next, HeadAfter(piece))) complain("Ends somewhere else", HeadAfter(piece), piece);
				if (!same(head, HeadBefore(piece))) complain("Starts somewhere else", HeadBefore(piece), piece);
				head = next;
				if (!head.IsValid()) break;
			}
		}

		while (!done.empty()) {
			const Done d = done.back();
			done.pop_back();
			if (!CanRemovePiece(d.piece)) complain("Cannot be removed", d.head, d.piece);
			if (!same(d.head, HeadBefore(d.piece))) complain("Does not lead back", HeadBefore(d.piece), d.piece);
			if (Command<Commands::RemoveRail>::Do({DoCommandFlag::Execute, DoCommandFlag::Auto}, d.piece.tile, TrackdirToTrack(d.piece.trackdir)).Succeeded()) {
				removed++;
			} else {
				complain("Not removed", d.head, d.piece);
			}
			if (GetBuilderTracks(d.piece.tile).Test(TrackdirToTrack(d.piece.trackdir))) complain("Still there", d.head, d.piece);
		}
		UpdateSignalsInBuffer();
	}
	IConsolePrint(CC_INFO, "Built {}: {} level and {} climbing on the ground, {} in tunnels, {} on bridges, {} ramps, {} into or off hillsides; removed {}", built, surface, climbs, tunnels, bridges, ramps, cuttings, removed);
	ExpectTrue(fmt::format("Every piece connects ({} do not)", wrong), wrong == 0 && built > 1000 && built == removed);
}

/**
 * Let the track builder make a level line that goes into a hillside or off one, and run a train on it.
 * @param rt The type of rail.
 */
static void TestTrainThroughHill(RailType rt)
{
	static constexpr int LENGTH = 14;
	for (TileIndex depot : Map::Iterate()) {
		if (TileX(depot) < 4 || TileX(depot) + LENGTH + 10 > Map::MaxX() || TileY(depot) < 4 || TileY(depot) + 4 > Map::MaxY()) continue;
		/* Level ground for the depot and the first station. */
		int z;
		bool good = true;
		for (int i = 0; i <= 3; i++) {
			int h;
			const TileIndex t = depot + TileDiffXY(i, 0);
			good = good && IsTileFlat(t, &h) && (i == 0 || h == z) && (IsTileType(t, TileType::Clear) || IsTileType(t, TileType::Trees));
			z = h;
		}
		if (!good) continue;

		/* See what a level line would meet, without building it. */
		int cuttings = 0, tunnels = 0, bridges = 0;
		for (int i = 4; i < 4 + LENGTH; i++) {
			const TileIndex t = depot + TileDiffXY(i, 0);
			good = good && (IsTileType(t, TileType::Clear) || IsTileType(t, TileType::Trees));
			if (z < GetTileZ(t)) tunnels++; else if (z > GetTileMaxZ(t)) bridges++; else if (!IsTileFlat(t)) cuttings++;
		}
		if (!good || cuttings < 2 || tunnels < 1 || bridges < 1) continue;

		DemoCheck("Depot", Command<Commands::BuildRailDepot>::Do(DEMO_FLAGS, depot, rt, DiagDirection::SW));
		DemoCheck("Station", Command<Commands::BuildRailStation>::Do(DEMO_FLAGS, depot + TileDiffXY(1, 0), rt, Axis::X, 1, 3, STAT_CLASS_DFLT, 0, NEW_STATION, true));
		TrackHead head = HeadAfter({depot + TileDiffXY(3, 0), Trackdir::X_SW});
		for (int i = 0; i < LENGTH; i++) {
			const TrackPlan plan = PlanTrack(head, TrackBend::Ahead, TrackSlope::Level, rt);
			if (!plan.IsPossible() || !DemoCheck("Level track", Command<Commands::BuildRail>::Do(DEMO_FLAGS, plan.steps[0].tile, rt, Track::X, true))) {
				ExpectTrue(fmt::format("Level track at piece {}", i), false);
				return;
			}
			head = HeadAfterStep(head, plan.steps[0]);
		}
		/* The second station goes wherever the line has ended up. */
		TileIndex end = LayerTile(head.next, head.z);
		if (IsTileFlat(head.next, &z) && z == head.z) end = head.next;
		if (!DemoCheck("Second station", Command<Commands::BuildRailStation>::Do(DEMO_FLAGS, end, rt, Axis::X, 1, 3, STAT_CLASS_DFLT, 0, NEW_STATION, true))) continue;
		ExpectTrue(fmt::format("Line at {}x{}: {} into or off hillsides, {} in tunnels, {} on bridges", TileX(depot), TileY(depot), cuttings, tunnels, bridges), true);
		DemoTrain(depot, {GetStationIndex(depot + TileDiffXY(1, 0)), GetStationIndex(end)});
		return;
	}
	ExpectTrue("Found a hill", false);
}

/** Try to break the demonstration railway, step by step. @copydoc IConsoleCmdProc */
static bool ConLayerTest(std::span<std::string_view> argv)
{
	if (argv.size() != 2) {
		IConsolePrint(CC_HELP, "Test the layers, after 'layer_demo'. Usage: 'layer_test <build|station|electric|rebuild|builder|hill|land|cliffs|vehicles|bankrupt>'.");
		return true;
	}
	if (_demo_site.middle == INVALID_TILE || !Company::IsValidID(_demo_company)) {
		IConsolePrint(CC_ERROR, "Use 'layer_demo' first");
		return true;
	}

	const DemoSite &s = _demo_site;
	const DoCommandFlags clear{DoCommandFlag::Execute}; // Like the dynamite tool.
	AutoRestoreBackup cur_company(_current_company, _demo_company);
	_test_failures = 0;

	if (argv[1] == "build") {
		/* Things that have to be refused, or have to be free. */
		CommandCost nothing = Command<Commands::LandscapeClear>::Do(clear, s.At(-12, 3, 2));
		Expect("Clearing solid earth", nothing);
		ExpectTrue("Clearing solid earth is free", nothing.GetCost() == 0);
		Expect("Track at ground level on a layer", Command<Commands::BuildRail>::Do(DEMO_FLAGS, LayerTile(s.At(-19, 3), GetTileZ(s.At(-19, 3))), s.rt, Track::X, true), false);
		Expect("Track across a ramp", Command<Commands::BuildRail>::Do(DEMO_FLAGS, s.At(-14, 0, 2), s.rt, Track::Y, true), false);
		Expect("Track above a ramp", Command<Commands::BuildRail>::Do(DEMO_FLAGS, s.At(-14, 0, 1), s.rt, Track::Y, true), false);
		Expect("Lowering the land next to a ramp", std::get<0>(Command<Commands::TerraformLand>::Do(DEMO_FLAGS, s.At(-15, 0), SLOPE_N, false)), false);
		Expect("Raising the land next to a ramp", std::get<0>(Command<Commands::TerraformLand>::Do(DEMO_FLAGS, s.At(-15, 0), SLOPE_N, true)), false);
		Expect("Surface track on a ramp", Command<Commands::BuildRail>::Do(DEMO_FLAGS, s.At(-15, 0), s.rt, Track::Y, true), false);
		Expect("A depot below the line on stilts", Command<Commands::BuildRailDepot>::Do(DEMO_FLAGS, s.At(16, 1), s.rt, DiagDirection::SW), false);
		Expect("A station below the line on stilts", Command<Commands::BuildRailStation>::Do(DEMO_FLAGS, s.At(16, 1), s.rt, Axis::X, 1, 1, STAT_CLASS_DFLT, 0, NEW_STATION, true), false);

		/* An underground depot on a siding. */
		s.Rail(9, 0, 2, Track::Right);
		Expect("Underground depot", Command<Commands::BuildRailDepot>::Do(DEMO_FLAGS, s.At(9, 1, 2), s.rt, DiagDirection::NW));
		Expect("Waypoint underground", Command<Commands::BuildRailWaypoint>::Do(DEMO_FLAGS, s.At(-11, 0, 2), Axis::X, 1, 1, STAT_CLASS_WAYP, 0, NEW_STATION, true));

		/* The tunnel that crosses the main line gets its own train. */
		Expect("Depot at the end of the crossing tunnel", Command<Commands::BuildRailDepot>::Do(DEMO_FLAGS, s.At(-9, -7, 1), s.rt, DiagDirection::SE));
		StationID a = s.Stop(-9, -6, 1, 1, 4, Axis::Y);
		StationID b = s.Stop(-9, 3, 1, 1, 4, Axis::Y);
		ExpectTrue("Stations in the crossing tunnel", a != StationID::Invalid() && b != StationID::Invalid());
		if (a != StationID::Invalid() && b != StationID::Invalid()) DemoTrain(s.At(-9, -7, 1), {b, a});
	} else if (argv[1] == "station") {
		/* Extend, shrink and share a station. */
		Station *st = Station::GetByTile(s.At(-2, 0, 2));
		const StationID id = st->index;
		Expect("Extra platform", Command<Commands::BuildRailStation>::Do(DEMO_FLAGS, s.At(-2, 2, 2), s.rt, Axis::X, 1, 4, STAT_CLASS_DFLT, 0, StationID::Invalid(), false));
		ExpectTrue("It joined", GetStationIndex(s.At(-2, 2, 2)) == id && st->train_station.h == 3 && st->spread.h == 3);
		Expect("Platforms on two levels", Command<Commands::BuildRailStation>::Do(DEMO_FLAGS, s.At(-2, 3, 3), s.rt, Axis::X, 1, 4, STAT_CLASS_DFLT, 0, id, true), false);
		Expect("Remove one end of it", Command<Commands::RemoveFromRailStation>::Do(clear, s.At(1, 2, 2), s.At(1, 2, 2), false));
		Expect("Remove the rest of it", Command<Commands::RemoveFromRailStation>::Do(clear, s.At(-2, 2, 2), s.At(0, 2, 2), false));
		ExpectTrue("It shrank", st->train_station.h == 2 && st->spread.h == 2 && !IsLayerTile(st->spread.tile));
	} else if (argv[1] == "electric") {
		RailType electric = GetRailTypeByLabel(RAILTYPE_LABEL_ELECTRIC);
		Expect("Convert the main line", Command<Commands::ConvertRail>::Do(DEMO_FLAGS, s.At(13, 1, 2), s.At(-13, 0, 2), electric, false));
		Expect("Convert a ramp", Command<Commands::ConvertRail>::Do(DEMO_FLAGS, s.At(-14, 0, 2), s.At(-14, 0, 2), electric, false));
		ExpectTrue("It is electric", GetRailType(s.At(-8, 0, 2)) == electric && GetRailType(s.At(-14, 0, 2)) == electric);
		ExpectTrue("The ramp still goes up", IsLayerRamp(s.At(-14, 0, 2)));
	} else if (argv[1] == "rebuild") {
		/* Take pieces out and put them back, whether or not trains are coming. */
		const TileIndex piece = s.At(-8, 0, 2);
		const RailType rt = GetRailType(piece);
		CommandCost ret = Command<Commands::RemoveRail>::Do(clear, piece, Track::X);
		ExpectTrue("Remove a piece of the main line (or a train is there)", ret.Succeeded() || ret.GetErrorMessage() == STR_ERROR_TRAIN_IN_THE_WAY);
		if (ret.Succeeded()) {
			ExpectTrue("It is gone", IsLayerTileEmpty(piece));
			Expect("Put it back", Command<Commands::BuildRail>::Do(DEMO_FLAGS, piece, rt, Track::X, true));
		}
		/* The dynamite tool on the surface has to take away the ramp. */
		ret = Command<Commands::LandscapeClear>::Do(clear, s.At(15, 0));
		ExpectTrue("Blow up a ramp from above (or a train is there)", ret.Succeeded() || ret.GetErrorMessage() == STR_ERROR_TRAIN_IN_THE_WAY);
		if (ret.Succeeded()) {
			ExpectTrue("The ramp is gone", GetTrackThroughSurface(s.At(15, 0)) == INVALID_TILE && IsLayerTileEmpty(s.At(15, 0, 1)));
			s.Ramp(15, 0, 1, DiagDirection::SW);
			ExpectTrue("The ramp is back", GetTrackThroughSurface(s.At(15, 0)) == s.At(15, 0, 1));
		}
	} else if (argv[1] == "builder") {
		AutoRestoreBackup local_company(_local_company, _demo_company);
		TestTrackBuilder(s.rt);
	} else if (argv[1] == "hill") {
		AutoRestoreBackup local_company(_local_company, _demo_company);
		TestTrainThroughHill(s.rt);
	} else if (argv[1] == "land" || argv[1] == "cliffs") {
		TestLand(argv[1] == "cliffs");
	} else if (argv[1] == "vehicles") {
		TestVehiclesAtCliff();
	} else if (argv[1] == "watch") {
		uint over = 0;
		for (const Vehicle *v : Vehicle::Iterate()) {
			if (v->type != VehicleType::Road && v->type != VehicleType::Ship) continue;
			IConsolePrint(CC_INFO, "{} at {}x{} height {} (cliff at {}) speed {}", v->type == VehicleType::Road ? "Bus" : "Ship", TileX(v->tile), TileY(v->tile), GetTileZ(v->tile), _cliff_x, v->cur_speed);
			if (TileX(v->tile) >= _cliff_x) over++;
		}
		ExpectTrue("Nothing went over the cliff", over == 0);
	} else if (argv[1] == "bankrupt") {
		/* Nothing may be left when the company disappears. */
		_current_company = OWNER_DEITY;
		Command<Commands::CompanyControl>::Do(DoCommandFlag::Execute, CompanyCtrlAction::NewAI, CompanyID::Invalid(), CompanyRemoveReason::None, ClientID::Invalid); // The last company cannot go.
		Expect("Delete the company", Command<Commands::CompanyControl>::Do(DoCommandFlag::Execute, CompanyCtrlAction::Delete, _demo_company, CompanyRemoveReason::Bankrupt, ClientID::Invalid));
		uint left = 0;
		for (TileIndex t : Map::IterateLayers()) {
			if (!IsTileType(t, TileType::Clear)) left++;
		}
		ExpectTrue(fmt::format("Layers are empty ({} left)", left), left == 0);
	}
	IConsolePrint(CC_INFO, "Test {} done with {} failures", argv[1], _test_failures);
	return true;
}

/** Show where the trains are and how the stations are doing. @copydoc IConsoleCmdProc */
static bool ConLayerStatus(std::span<std::string_view> argv)
{
	if (argv.empty()) {
		IConsolePrint(CC_HELP, "Show the trains and stations with their heights. Usage: 'layer_status'.");
		return true;
	}
	uint own = 0;
	uint32_t sum = 0;
	for (TileIndex t : Map::Iterate()) {
		if (HasOwnShape(t)) own++;
		sum = sum * 31 + GetOwnShape(t);
	}
	IConsolePrint(CC_DEFAULT, "Squares with their own shape: {}, checksum {:08x}", own, sum);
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

/** Build a demonstration that was asked for before there was a company. */
static const IntervalTimer<TimerGameCalendar> _pending_demo_timer({TimerGameCalendar::Trigger::Day, TimerGameCalendar::Priority::None}, [](auto) {
	if (!_demo_pending || Company::GetNumItems() == 0) return;
	_demo_pending = false;
	std::string_view args[] = {"layer_demo"};
	ConLayerDemo(args);
});

/** Register the console commands for layers. */
void RegisterLayerConsoleCommands()
{
	IConsole::CmdRegister("layer", ConLayer);
	IConsole::CmdRegister("layer_demo", ConLayerDemo);
	IConsole::CmdRegister("layer_test", ConLayerTest);
	IConsole::CmdRegister("layer_status", ConLayerStatus);
}
