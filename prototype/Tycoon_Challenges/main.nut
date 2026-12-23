/* Tycoon Challenges: random map challenges for OpenTTD. Licence: GPL v2. */
const GROWTH_BASE = 100;  // Residents per year any town is asked to gain at Medium.
const GROWTH_SHARE = 8;   // Plus this percentage of its starting size per year.
const SMALL_LOAN = 100000;
require("themes.nut");

enum Phase { NEW, OFFER, PLAY, NONE };
enum Twist { NONE = 0, AIR = 3, LOAN = 4, FROSTY = 5 };

class TycoonChallenges extends GSController {
	phase = Phase.NEW;
	offers = null;      // Up to three challenges to choose from.
	offer_page = -1;
	buttons = null;
	ch = null;          // The accepted challenge.
	twist = 0;
	diff = 2;
	years = 10;
	deadline = 0;
	co = null;          // Company id -> progress.
	last_themes = null;

	constructor() { this.offers = []; this.buttons = []; this.co = {}; this.last_themes = []; }

	function Save() {
		return { phase = this.phase, offers = this.offers, offer_page = this.offer_page, buttons = this.buttons, ch = this.ch,
			twist = this.twist, diff = this.diff, years = this.years, deadline = this.deadline, co = this.co, last_themes = this.last_themes };
	}
	function Load(version, data) {
		foreach (k, v in data) if (k in this) this[k] = v;
	}
}

function TycoonChallenges::Start() {
	if (this.phase == Phase.NEW) {
		this.Sleep(1);
		this.diff = this.GetSetting("difficulty");
		this.years = this.GetSetting("years");
		this.Setup();
	}
	while (true) {
		this.Events();
		if (this.phase == Phase.PLAY) this.Update();
		this.Sleep(this.phase == Phase.OFFER ? 5 : 185);
	}
}

/* ---------- Choosing a challenge ---------- */

function TycoonChallenges::Setup() {
	this.twist = this.ChooseTwist();
	local wanted = this.GetSetting("theme");
	if (wanted == 0) {
		this.MakeOffers();
		if (this.offers.len() > 0) { this.phase = Phase.OFFER; return; }
	} else {
		if (wanted > 1) this.ch = Themes.Generate(wanted, this.diff, this.years);
		if (this.ch == null) {
			/* Surprise me, or the map cannot support the chosen type. */
			foreach (t in Shuffle([2, 3, 4, 5, 6])) {
				this.ch = Themes.Generate(t, this.diff, this.years);
				if (this.ch != null) break;
			}
		}
		if (this.ch != null) { this.Begin(); return; }
	}
	this.phase = Phase.NONE;
	GSNews.Create(GSNews.NT_GENERAL, GSText(GSText.STR_NO_CHALLENGE), GSCompany.COMPANY_INVALID, GSNews.NR_NONE, 0);
}

function TycoonChallenges::ChooseTwist() {
	local s = this.GetSetting("twist");
	if (s >= 3) return s;
	if (s == 1 || (s == 0 && this.diff < 3)) return Twist.NONE;
	return 3 + GSBase.RandRange(3);
}

function TycoonChallenges::MakeOffers() {
	/* Themes not shown last time come first, so a reroll feels fresh. */
	local fresh = [], stale = [];
	foreach (t in Shuffle([2, 3, 4, 5, 6])) (Find(this.last_themes, t) == null ? fresh : stale).push(t);
	fresh.extend(stale);
	this.offers = [];
	this.last_themes = [];
	foreach (t in fresh) {
		if (this.offers.len() == 3) break;
		local c = Themes.Generate(t, this.diff, this.years);
		if (c != null) { this.offers.push(c); this.last_themes.push(t); }
	}
	if (this.offers.len() == 0) return;

	if (GSStoryPage.IsValidStoryPage(this.offer_page)) GSStoryPage.Remove(this.offer_page);
	local p = GSStoryPage.New(GSCompany.COMPANY_INVALID, GSText(GSText.STR_OFFER_TITLE));
	this.offer_page = p;
	this.buttons = [];
	GSStoryPage.NewElement(p, GSStoryPage.SPET_TEXT, 0, GSText(GSText.STR_OFFER_INTRO, this.years, this.DifficultyText()));
	if (this.twist != Twist.NONE) GSStoryPage.NewElement(p, GSStoryPage.SPET_TEXT, 0, this.TwistText());
	foreach (c in this.offers) {
		GSStoryPage.NewElement(p, GSStoryPage.SPET_TEXT, 0, Themes.Name(c));
		GSStoryPage.NewElement(p, GSStoryPage.SPET_TEXT, 0, Themes.Brief(c));
		GSStoryPage.NewElement(p, GSStoryPage.SPET_TEXT, 0, Themes.GoalText(c, 2));
		this.buttons.push(this.Button(p, GSStoryPage.SPBC_GREEN, GSText(GSText.STR_OFFER_BUTTON)));
	}
	this.buttons.push(this.Button(p, GSStoryPage.SPBC_GREY, GSText(GSText.STR_OFFER_REROLL)));
	GSStoryPage.Show(p);
}

function TycoonChallenges::Button(page, colour, text) {
	return GSStoryPage.NewElement(page, GSStoryPage.SPET_BUTTON_PUSH, GSStoryPage.MakePushButtonReference(colour, GSStoryPage.SPBF_NONE), text);
}

function TycoonChallenges::DifficultyText() {
	return GSText(Pick(this.diff, GSText.STR_DIFF_1, GSText.STR_DIFF_2, GSText.STR_DIFF_3, GSText.STR_DIFF_4));
}
function TycoonChallenges::TwistText() {
	if (this.twist == Twist.LOAN) return GSText(GSText.STR_TWIST_LOAN, SMALL_LOAN);
	return GSText(this.twist == Twist.AIR ? GSText.STR_TWIST_AIR : GSText.STR_TWIST_FROSTY);
}

/* ---------- Starting ---------- */

function TycoonChallenges::Begin() {
	local today = GSDate.GetCurrentDate();
	this.deadline = GSDate.GetDate(GSDate.GetYear(today) + this.years, GSDate.GetMonth(today), 1);
	this.offers = [];
	this.buttons = [];
	if (GSStoryPage.IsValidStoryPage(this.offer_page)) GSStoryPage.Remove(this.offer_page);
	this.offer_page = -1;
	this.phase = Phase.PLAY;
	local t = this.ch.targets;
	GSLog.Info("Challenge type " + this.ch.theme + ", twist " + this.twist + ", targets " + t[0] + " / " + t[1] + " / " + t[2]);
	for (local c = GSCompany.COMPANY_FIRST; c <= GSCompany.COMPANY_LAST; c++) {
		if (GSCompany.ResolveCompanyID(c) != GSCompany.COMPANY_INVALID) this.AddCompany(c);
	}
}

function TycoonChallenges::AddCompany(company) {
	if (company in this.co) return;
	local c = this.ch;
	local st = { score = 0, medal = 0, over = false, detail = [], linked = [], goals = [], place_goals = [], time_goal = -1, page = -1, worth = 0, loan = 0, logged = 0 };
	foreach (_ in c.places) { st.detail.push(0); st.linked.push(false); }
	this.co[company] <- st;
	this.ApplyTwist(company, true);
	Themes.Measure(c, company, st); // Also starts the cargo counters.

	local p = GSStoryPage.New(company, Themes.Name(c));
	st.page = p;
	GSStoryPage.NewElement(p, GSStoryPage.SPET_TEXT, 0, Themes.Brief(c));
	if (this.twist != Twist.NONE) GSStoryPage.NewElement(p, GSStoryPage.SPET_TEXT, 0, this.TwistText());
	GSStoryPage.NewElement(p, GSStoryPage.SPET_TEXT, 0, GSText(GSText.STR_PAGE_DEADLINE, this.deadline));
	GSStoryPage.NewElement(p, GSStoryPage.SPET_TEXT, 0, GSText(GSText.STR_PAGE_MEDALS));

	st.time_goal = GSGoal.New(company, GSText(GSText.STR_G_DEADLINE, this.deadline), GSGoal.GT_STORY_PAGE, p);
	for (local i = 0; i < 3; i++) {
		local g = GSGoal.New(company, Themes.GoalText(c, i), GSGoal.GT_STORY_PAGE, p);
		st.goals.push(g);
		GSStoryPage.NewElement(p, GSStoryPage.SPET_GOAL, g, GSText(GSText.STR_EMPTY));
	}
	if (c.theme == Theme.LINK || c.theme == Theme.HEARTS) {
		foreach (t in c.places) {
			st.place_goals.push(GSGoal.New(company, GSText(c.theme == Theme.LINK ? GSText.STR_G_LINK_TOWN : GSText.STR_G_HEARTS_TOWN, t), GSGoal.GT_TOWN, t));
		}
	}
	if (c.places.len() > 0) {
		GSStoryPage.NewElement(p, GSStoryPage.SPET_TEXT, 0, GSText(GSText.STR_PAGE_PLACES));
		local look = clone c.places;
		if (c.theme == Theme.LINK) look.insert(0, c.town);
		foreach (id in look) {
			if (c.theme == Theme.FREIGHT) {
				GSStoryPage.NewElement(p, GSStoryPage.SPET_LOCATION, GSIndustry.GetLocation(id), GSText(GSText.STR_PLACE_INDUSTRY, id));
			} else {
				GSStoryPage.NewElement(p, GSStoryPage.SPET_LOCATION, GSTown.GetLocation(id), GSText(GSText.STR_PLACE_TOWN, id));
			}
		}
	}
	this.UpdateCompany(company, st);
	GSStoryPage.Show(p);
}

function TycoonChallenges::ApplyTwist(company, first) {
	switch (this.twist) {
		case Twist.AIR: {
			/* Repeated regularly, because new models keep being invented. */
			local ban = [];
			{
				local mode = GSCompanyMode(company);
				foreach (e, _ in GSEngineList(GSVehicle.VT_AIR)) if (GSEngine.IsBuildable(e)) ban.push(e);
			}
			foreach (e in ban) GSEngine.DisableForCompany(e, company);
			break;
		}
		case Twist.LOAN:
			if (first) GSCompany.SetMaxLoanAmountForCompany(company, SMALL_LOAN);
			break;
		case Twist.FROSTY:
			if (first) {
				local mode = GSAsyncMode(true);
				foreach (t, _ in GSTownList()) GSTown.ChangeRating(t, company, -150 - GSTown.GetDetailedRating(t, company));
			}
			break;
	}
}

/* ---------- Playing ---------- */

function TycoonChallenges::Events() {
	while (GSEventController.IsEventWaiting()) {
		local e = GSEventController.GetNextEvent();
		switch (e.GetEventType()) {
			case GSEvent.ET_COMPANY_NEW:
				if (this.phase == Phase.PLAY && GSDate.GetCurrentDate() < this.deadline) this.AddCompany(GSEventCompanyNew.Convert(e).GetCompanyID());
				break;
			case GSEvent.ET_COMPANY_BANKRUPT:
				this.DropCompany(GSEventCompanyBankrupt.Convert(e).GetCompanyID());
				break;
			case GSEvent.ET_COMPANY_MERGER:
				this.DropCompany(GSEventCompanyMerger.Convert(e).GetOldCompanyID());
				break;
			case GSEvent.ET_STORYPAGE_BUTTON_CLICK: {
				if (this.phase != Phase.OFFER) break;
				local which = Find(this.buttons, GSEventStoryPageButtonClick.Convert(e).GetElementID());
				if (which == null) break;
				if (which < this.offers.len()) {
					this.ch = this.offers[which];
					this.Begin();
				} else {
					this.MakeOffers();
				}
				break;
			}
		}
	}
}

function TycoonChallenges::DropCompany(id) { if (id in this.co) delete this.co[id]; }

function TycoonChallenges::Update() {
	local ids = [];
	foreach (id, _ in this.co) ids.push(id);
	foreach (id in ids) {
		if (GSCompany.ResolveCompanyID(id) == GSCompany.COMPANY_INVALID) { this.DropCompany(id); continue; }
		this.ApplyTwist(id, false);
		local st = this.co[id];
		if (!st.over) this.UpdateCompany(id, st);
	}
}

function TycoonChallenges::MonthsLeft() {
	local now = GSDate.GetCurrentDate();
	if (now >= this.deadline) return 0;
	return (GSDate.GetYear(this.deadline) - GSDate.GetYear(now)) * 12 + GSDate.GetMonth(this.deadline) - GSDate.GetMonth(now);
}

function TycoonChallenges::UpdateCompany(company, st) {
	local c = this.ch;
	Themes.Measure(c, company, st);
	local months = this.MonthsLeft();
	local time_up = GSDate.GetCurrentDate() >= this.deadline;

	local won = st.medal;
	while (won < 3 && st.score >= c.targets[won]) won++;
	local better = won > st.medal;
	if (better || GSDate.GetYear(GSDate.GetCurrentDate()) != st.logged) {
		st.logged = GSDate.GetYear(GSDate.GetCurrentDate());
		GSLog.Info("Year " + st.logged + ", company " + company + ": score " + st.score + ", medal " + won);
	}
	st.medal = won;
	st.over = time_up || won == 3;

	for (local i = 0; i < 3; i++) {
		if (i < won) {
			if (GSGoal.IsCompleted(st.goals[i])) continue;
			GSGoal.SetProgress(st.goals[i], GSText(GSText.STR_P_DONE));
			GSGoal.SetCompleted(st.goals[i], true);
		} else {
			GSGoal.SetProgress(st.goals[i], st.over ? GSText(GSText.STR_P_MISSED) : this.Progress(st, i));
		}
	}
	foreach (i, g in st.place_goals) {
		local done = false, text = null;
		if (c.theme == Theme.LINK) {
			done = st.linked[i] && st.detail[i] >= c.need;
			text = GSText(st.linked[i] ? GSText.STR_P_LINK_YES : GSText.STR_P_LINK_NO, st.detail[i], c.need);
		} else {
			done = st.detail[i] > c.need;
			local pc = (st.detail[i] < 0 ? 0 : st.detail[i]) * 100 / c.need;
			text = st.detail[i] == -1000 ? GSText(GSText.STR_P_RATING_NONE) : GSText(GSText.STR_P_RATING, done ? 100 : pc > 99 ? 99 : pc);
		}
		GSGoal.SetProgress(g, text);
		if (GSGoal.IsCompleted(g) != done) GSGoal.SetCompleted(g, done);
	}
	GSGoal.SetProgress(st.time_goal, st.over ? GSText(GSText.STR_P_OVER) : GSText(GSText.STR_P_MONTHS, months));

	if (better) {
		GSNews.Create(GSNews.NT_GENERAL, GSText(GSText.STR_MEDAL_NEWS, MedalText(won), company), GSCompany.COMPANY_INVALID, GSNews.NR_NONE, 0);
		if (won < 3 && !time_up) this.Tell(company, GSText(GSText.STR_MEDAL_POPUP, MedalText(won), months, MedalText(won + 1)));
	}
	if (st.over) {
		local text = won == 3 ? GSText(GSText.STR_GOLD_POPUP, months) : won > 0 ? GSText(GSText.STR_END_MEDAL, MedalText(won)) : GSText(GSText.STR_END_NONE);
		GSLog.Info("Company " + company + " finished with medal " + won + ", score " + st.score);
		this.Tell(company, text);
		local p = GSStoryPage.New(company, GSText(GSText.STR_RESULT_TITLE));
		GSStoryPage.NewElement(p, GSStoryPage.SPET_TEXT, 0, text);
		foreach (g in st.goals) GSStoryPage.NewElement(p, GSStoryPage.SPET_GOAL, g, GSText(GSText.STR_EMPTY));
	}
}

function TycoonChallenges::Progress(st, i) {
	local c = this.ch;
	if (c.theme == Theme.FORTUNE) {
		if (st.loan > 0) return GSText(GSText.STR_P_MONEY_LOAN, st.worth, st.loan);
		return GSText(GSText.STR_P_MONEY, st.worth);
	}
	return GSText(GSText.STR_P_NUM, st.score, c.targets[i]);
}

function TycoonChallenges::Tell(company, text) {
	GSGoal.Question(1, company, text, GSGoal.QT_INFORMATION, GSGoal.BUTTON_OK);
}
