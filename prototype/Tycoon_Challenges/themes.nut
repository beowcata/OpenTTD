/* Challenge themes. Each one builds its targets from what is on the map.
 * A challenge is a plain table, so it can go straight into a savegame. */
enum Theme { FREIGHT = 2, TOWN = 3, LINK = 4, HEARTS = 5, FORTUNE = 6 };

function RoundNice(n) {
	if (n < 20) return n < 1 ? 1 : n;
	local step = 1;
	while (step * 100 < n) step *= 10;
	if (n / step < 20) return (n + step / 2) / step * step;
	return (n + step * 5 / 2) / (step * 5) * (step * 5);
}

function Pick(diff, a, b, c, d) { return diff == 1 ? a : diff == 2 ? b : diff == 3 ? c : d; }
function Shuffle(arr) {
	for (local i = arr.len() - 1; i > 0; i--) {
		local j = GSBase.RandRange(i + 1);
		local t = arr[i]; arr[i] = arr[j]; arr[j] = t;
	}
	return arr;
}
function Find(arr, value) {
	foreach (i, v in arr) if (v == value) return i;
	return null;
}
function MedalText(m) {
	return GSText(m == 1 ? GSText.STR_TIER_BRONZE : m == 2 ? GSText.STR_TIER_SILVER : GSText.STR_TIER_GOLD);
}
function PassengerCargo() {
	foreach (c, _ in GSCargoList()) if (GSCargo.GetTownEffect(c) == GSCargo.TE_PASSENGERS) return c;
	return -1;
}
/* Snow and desert towns that cannot grow without food or water. */
function TownNeedsSupplies(t) {
	return GSTown.GetCargoGoal(t, GSCargo.TE_FOOD) > 0 || GSTown.GetCargoGoal(t, GSCargo.TE_WATER) > 0;
}
/* Number of medal steps out of n places: always 1 <= bronze < silver < gold = n. */
function CountTiers(n) {
	local b = n * 40 / 100, s = n * 70 / 100;
	if (b < 1) b = 1;
	if (s <= b) s = b + 1;
	return [b, s, n];
}

Themes <- {
	function Generate(theme, diff, years) {
		switch (theme) {
			case Theme.FREIGHT: return Themes.GenFreight(diff, years);
			case Theme.TOWN:    return Themes.GenTown(diff, years);
			case Theme.LINK:    return Themes.GenLink(diff, years);
			case Theme.HEARTS:  return Themes.GenHearts(diff, years);
			case Theme.FORTUNE: return Themes.GenFortune(diff, years);
		}
		return null;
	}

	function GenFreight(diff, years) {
		local options = [];
		foreach (cargo, _ in GSCargoList()) {
			if (!GSCargo.IsFreight(cargo)) continue;
			local takers = GSIndustryList_CargoAccepting(cargo);
			if (takers.IsEmpty()) continue;
			local good = [];
			foreach (ind, _ in GSIndustryList_CargoProducing(cargo)) {
				local made = GSIndustry.GetLastMonthProduction(ind, cargo);
				if (made < 20) continue;
				/* A supplier is suitable when some customer is a sensible distance away. */
				local here = GSIndustry.GetLocation(ind);
				foreach (t, _ in takers) {
					local d = GSMap.DistanceManhattan(here, GSIndustry.GetLocation(t));
					if (d >= 20 && d <= 200) { good.push({ id = ind, made = made }); break; }
				}
			}
			if (good.len() > 0) options.push({ cargo = cargo, good = good });
		}
		if (options.len() == 0) return null;
		local o = options[GSBase.RandRange(options.len())];
		o.good.sort(function(a, b) { return b.made - a.made; });
		local use = Pick(diff, 1, 2, 3, 4);
		if (use > o.good.len()) use = o.good.len();
		local monthly = 0, places = [];
		for (local i = 0; i < use; i++) { monthly += o.good[i].made; places.push(o.good[i].id); }
		/* Gold: move this share of their output, allowing a year to get going. */
		local gold = monthly * 12 * (years - 1) * Pick(diff, 50, 75, 95, 115) / 100;
		return { theme = Theme.FREIGHT, cargo = o.cargo, found = o.good.len(), used = use, places = places,
			targets = [RoundNice(gold * 35 / 100), RoundNice(gold * 65 / 100), RoundNice(gold)] };
	}

	function GenTown(diff, years) {
		local list = GSTownList();
		list.Valuate(GSTown.GetPopulation);
		list.KeepAboveValue(200);
		list.Sort(GSList.SORT_BY_VALUE, false);
		local options = [];
		foreach (t, pop in list) if (!TownNeedsSupplies(t)) options.push(t);
		if (options.len() == 0) return null;
		/* Skip the giants when there are enough towns; growing a middling place is more fun. */
		local from = options.len() > 8 ? options.len() / 8 : 0;
		local span = (options.len() - from + 1) / 2;
		local town = options[from + GSBase.RandRange(span)];
		local pop = GSTown.GetPopulation(town);
		/* Extra residents wanted per year, as a base for everyone plus a share of the current size. */
		local gain = (GROWTH_BASE + pop * GROWTH_SHARE / 100) * years * Pick(diff, 60, 100, 145, 200) / 100;
		return { theme = Theme.TOWN, town = town, start = pop, places = [town],
			targets = [RoundNice(pop + gain * 35 / 100), RoundNice(pop + gain * 65 / 100), RoundNice(pop + gain)] };
	}

	/* The n largest towns within reach of the hub, kept apart from each other. */
	function TownsAround(hub, n, reach) {
		local near = GSTownList();
		near.Valuate(GSTown.GetDistanceManhattanToTile, GSTown.GetLocation(hub));
		near.KeepBetweenValue(14, reach);
		near.Valuate(GSTown.GetPopulation);
		near.KeepAboveValue(100);
		near.Sort(GSList.SORT_BY_VALUE, false);
		local chosen = [];
		foreach (t, _ in near) {
			if (chosen.len() >= n) break;
			local ok = true;
			foreach (c in chosen) if (GSTown.GetDistanceManhattanToTile(t, GSTown.GetLocation(c)) < 14) { ok = false; break; }
			if (ok) chosen.push(t);
		}
		return chosen;
	}

	/* Try hubs, widening the search, until there are enough towns for three medals. */
	function Cluster(n, reach) {
		local big = GSTownList();
		big.Valuate(GSTown.GetPopulation);
		big.Sort(GSList.SORT_BY_VALUE, false);
		big.KeepTop(10);
		local hubs = [];
		foreach (t, _ in big) hubs.push(t);
		Shuffle(hubs);
		local best = null;
		foreach (r in [reach, reach * 2, 100000]) {
			foreach (h in hubs) {
				local towns = Themes.TownsAround(h, n, r);
				if (best == null || towns.len() > best.towns.len()) best = { hub = h, towns = towns };
				if (towns.len() == n) return best;
			}
		}
		return (best != null && best.towns.len() >= 3) ? best : null;
	}

	function GenLink(diff, years) {
		local n = Pick(diff, 4, 6, 9, 12);
		if (years < 8) n = n * 2 / 3;
		if (n < 3) n = 3;
		local c = Themes.Cluster(n, Pick(diff, 60, 90, 130, 200));
		if (c == null) return null;
		return { theme = Theme.LINK, town = c.hub, places = c.towns, need = RoundNice(years * Pick(diff, 100, 250, 450, 700)), targets = CountTiers(c.towns.len()) };
	}

	function GenHearts(diff, years) {
		local n = Pick(diff, 3, 6, 10, 15);
		local c = Themes.Cluster(n, Pick(diff, 60, 90, 130, 200));
		if (c == null) return null;
		return { theme = Theme.HEARTS, town = c.hub, places = c.towns, need = diff >= 2 ? 800 : 600, targets = CountTiers(c.towns.len()) };
	}

	function GenFortune(diff, years) {
		/* Income snowballs, so the target grows with the square of the time allowed. */
		local gold = 40000 * years * years * Pick(diff, 60, 100, 170, 280) / 100;
		if (gold < 400000) gold = 400000;
		return { theme = Theme.FORTUNE, places = [], targets = [RoundNice(gold * 30 / 100), RoundNice(gold * 60 / 100), RoundNice(gold)] };
	}

	/* --- Wording --- */
	function Name(c) {
		switch (c.theme) {
			case Theme.FREIGHT: return GSText(GSText.STR_NAME_FREIGHT, 1 << c.cargo);
			case Theme.TOWN:    return GSText(GSText.STR_NAME_TOWN, c.town);
			case Theme.LINK:    return GSText(GSText.STR_NAME_LINK, c.town);
			case Theme.HEARTS:  return GSText(GSText.STR_NAME_HEARTS, c.town);
			default:            return GSText(GSText.STR_NAME_FORTUNE);
		}
	}
	function Brief(c) {
		switch (c.theme) {
			case Theme.FREIGHT: return GSText(GSText.STR_BRIEF_FREIGHT, 1 << c.cargo, c.found, c.used);
			case Theme.TOWN:    return GSText(GSText.STR_BRIEF_TOWN, c.town, c.start);
			case Theme.LINK:    return GSText(GSText.STR_BRIEF_LINK, c.town, c.places.len(), c.need, c.town);
			case Theme.HEARTS:  return GSText(GSText.STR_BRIEF_HEARTS, c.places.len(), c.town, GSText(c.need >= 800 ? GSText.STR_RATING_OUTSTANDING : GSText.STR_RATING_EXCELLENT));
			default:            return GSText(GSText.STR_BRIEF_FORTUNE);
		}
	}
	function Target(c, i) {
		local n = c.targets[i];
		switch (c.theme) {
			case Theme.FREIGHT: return GSText(GSText.STR_T_FREIGHT, c.cargo, n);
			case Theme.TOWN:    return GSText(GSText.STR_T_TOWN, c.town, n);
			case Theme.LINK:    return GSText(GSText.STR_T_LINK, n, c.town);
			case Theme.HEARTS:  return GSText(GSText.STR_T_HEARTS, n);
			default:            return GSText(GSText.STR_T_FORTUNE, n);
		}
	}

	/* "Gold: deliver 500 tonnes of coal". The string must state how many values its inner text uses. */
	function GoalText(c, i) {
		local one = c.theme == Theme.HEARTS || c.theme == Theme.FORTUNE;
		return GSText(one ? GSText.STR_GOAL_1 : GSText.STR_GOAL_2, MedalText(i + 1), Themes.Target(c, i));
	}

	/* --- Measuring. Updates st.score, and st.detail for challenges that list towns. --- */
	function Measure(c, company, st) {
		switch (c.theme) {
			case Theme.FREIGHT:
				foreach (ind, _ in GSIndustryList_CargoAccepting(c.cargo)) {
					local got = GSCargoMonitor.GetIndustryDeliveryAmount(company, c.cargo, ind, true);
					if (got > 0) st.score += got;
				}
				break;
			case Theme.TOWN:
				st.score = GSTown.GetPopulation(c.town);
				break;
			case Theme.LINK:
				Themes.MeasureLink(c, company, st);
				break;
			case Theme.HEARTS: {
				local won = 0;
				foreach (i, t in c.places) {
					local none = GSTown.GetRating(t, company) == GSTown.TOWN_RATING_NONE;
					local r = none ? -1000 : GSTown.GetDetailedRating(t, company);
					st.detail[i] = r;
					/* The game calls a rating Excellent above 600 and Outstanding above 800. New arrivals start at 500. */
					if (r > c.need) won++;
				}
				st.score = won;
				break;
			}
			case Theme.FORTUNE: {
				st.worth = GSCompany.GetQuarterlyCompanyValue(company, GSCompany.CURRENT_QUARTER);
				local mode = GSCompanyMode(company);
				st.loan = GSCompany.GetLoanAmount();
				st.score = st.loan > 0 ? 0 : st.worth;
				break;
			}
		}
	}

	function MeasureLink(c, company, st) {
		local pax = PassengerCargo();
		foreach (i, t in c.places) {
			local got = GSCargoMonitor.GetTownDeliveryAmount(company, pax, t, true);
			if (got > 0) st.detail[i] += got;
		}
		/* Which towns do vehicles join up? Follow orders outward from the hub. */
		local joins = [];
		{
			local mode = GSCompanyMode(company);
			local seen = {};
			foreach (v, _ in GSVehicleList()) {
				if (GSVehicle.GetCapacity(v, pax) <= 0) continue;
				local towns = {};
				for (local o = 0; o < GSOrder.GetOrderCount(v); o++) {
					if (!GSOrder.IsGotoStationOrder(v, o)) continue;
					local s = GSStation.GetStationID(GSOrder.GetOrderDestination(v, o));
					if (GSStation.IsValidStation(s)) towns[GSStation.GetNearestTown(s)] <- true;
				}
				if (towns.len() < 2) continue;
				local ids = [];
				foreach (t, _ in towns) ids.push(t);
				ids.sort();
				local key = "";
				foreach (t in ids) key += t + ",";
				if (key in seen) continue;
				seen[key] <- true;
				joins.push(towns);
			}
		}
		local reached = {};
		reached[c.town] <- true;
		local grew = true;
		while (grew) {
			grew = false;
			foreach (towns in joins) {
				local touch = false;
				foreach (t, _ in towns) if (t in reached) { touch = true; break; }
				if (!touch) continue;
				foreach (t, _ in towns) if (!(t in reached)) { reached[t] <- true; grew = true; }
			}
		}
		st.score = 0;
		foreach (i, t in c.places) {
			st.linked[i] = t in reached;
			if (st.linked[i] && st.detail[i] >= c.need) st.score++;
		}
	}
};
