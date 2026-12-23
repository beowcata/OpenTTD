/* Tycoon Challenges: random map challenges for OpenTTD. Licence: GPL v2. */
class TycoonChallenges extends GSInfo {
	function GetAuthor()      { return "Benjie and Claude"; }
	function GetName()        { return "Tycoon Challenges"; }
	function GetShortName()   { return "TYCH"; }
	function GetDescription() { return "Turns any random map into a challenge with a deadline and bronze, silver and gold medals. Goals are built from what is actually on your map."; }
	function GetVersion()     { return 1; }
	function MinVersionToLoad() { return 1; }
	function GetDate()        { return "2026-12-23"; }
	function CreateInstance() { return "TycoonChallenges"; }
	function GetAPIVersion()  { return "15"; }

	function GetSettings() {
		AddSetting({ name = "theme", description = "Challenge type", min_value = 0, max_value = 6, default_value = 0, flags = CONFIG_NONE });
		AddLabels("theme", { _0 = "Offer me three to choose from", _1 = "Surprise me", _2 = "Freight contract", _3 = "Boom town", _4 = "Join the dots", _5 = "Winning hearts", _6 = "Fortune" });
		AddSetting({ name = "difficulty", description = "Difficulty", min_value = 1, max_value = 4, default_value = 2, flags = CONFIG_NONE });
		AddLabels("difficulty", { _1 = "Easy", _2 = "Medium", _3 = "Hard", _4 = "Expert" });
		AddSetting({ name = "years", description = "Length in years", min_value = 3, max_value = 30, default_value = 10, flags = CONFIG_NONE });
		AddSetting({ name = "twist", description = "Twist", min_value = 0, max_value = 5, default_value = 0, flags = CONFIG_NONE });
		AddLabels("twist", { _0 = "Only on Hard and Expert", _1 = "Never", _2 = "Always, at random", _3 = "Grounded (no aircraft)", _4 = "Shoestring (small loan)", _5 = "Frosty councils (poor ratings)" });
	}
}
RegisterGS(TycoonChallenges());
