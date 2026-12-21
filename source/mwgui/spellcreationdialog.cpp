#include <algorithm>
// Spellmaking at a spellmaker: effects the player's spells have, put together into a new spell
// (Morrowind's cost as OpenMW has it). The effect editor is shared with enchanting.
#include <cmath>
#include "mwgui/brand.hpp"
#include "platform/pad.hpp"
#include <functional>

#include "components/debug/debuglog.hpp"
#include "mwgui/windowmanagerimp.hpp"
#include "mwbase/session.hpp"

static const char* kRangeNames[3] = { "Self", "Touch", "Target" };

// Magic effect flags (MGEF MEDT)
enum { MEF_APPLIED_ONCE = 0x1000, MEF_NO_DURATION = 0x4, MEF_NO_MAGNITUDE = 0x8, MEF_SELF = 0x40, MEF_TOUCH = 0x80, MEF_TARGET = 0x100 };

int Session::effectFlags(int effect)
{
	auto it = w.game.magicEffects.find(effect);
	return it != w.game.magicEffects.end() ? it->second.flags : 0;
}

// One effect's cost: 0.5 x (min + max) x base cost / 10 x (1 + duration) x fEffectCostMult (the target x1.5 is applied
// to the running total: madeSpellCost)
float Session::effectCost(const SpellEffect& e)
{
	auto it = w.game.magicEffects.find(e.effect);
	float base = it != w.game.magicEffects.end() ? it->second.cost : 1.0f;
	int flags = effectFlags(e.effect);
	float mn = (flags & MEF_NO_MAGNITUDE) ? 1.0f : fmaxf(1.0f, (float)e.min);
	float mx = (flags & MEF_NO_MAGNITUDE) ? 1.0f : fmaxf(1.0f, (float)e.max);
	float dur = (flags & MEF_NO_DURATION) ? 1.0f : (float)e.duration;
	if (!(flags & MEF_APPLIED_ONCE))
		dur = fmaxf(1.0f, dur);
	// (OpenMW's calcEffectCost for a spell being made: a duration offset of 1, an area of at least 1)
	float x = 0.5f * (mn + mx) * 0.1f * base * (1.0f + dur) + 0.05f * fmaxf(1.0f, (float)e.area) * base;
	return x * w.game.gmstf("feffectcostmult", 0.5f);
}

// A made spell's magicka cost (OpenMW's spell creation window, as vanilla): each effect adds max(1, its cost), and a
// target effect multiplies the running total by 1.5 (not just its own cost); the spell costs int() of that
float Session::madeSpellCost(const std::vector<SpellEffect>& effects)
{
	float y = 0.0f;
	for (auto& e : effects)
	{
		y += fmaxf(1.0f, effectCost(e));
		if (e.range == 2)
			y *= 1.5f;
	}
	return y;
}

// The list of effects (tap one to change it) and the selected one's range / magnitude / duration.
// Returns true when the effects changed. ranges: which ranges are allowed (bit 0 self, 1 touch, 2 target)
bool Session::effectEditor(std::vector<SpellEffect>& fx, int& sel, int ranges, float y0, int maxRows, bool constant)
{
	float cy = y0 + maxRows * 13 + 4;          // the selected one's controls below the rows
	bool changed = false;
	// Which skill or attribute the selected effect works on: the list in the effects' place until one is tapped (B: the
	// effect taken back out, as OpenMW's Cancel)
	if (makePick && sel >= 0 && sel < (int)fx.size())
	{
		std::vector<std::string> rows;
		int n = makePick == 1 ? 27 : 8;
		for (int k = 0; k < n; k++)
			rows.push_back(makePick == 1 ? skillName(w, k) : attrName(w, k));
		uiText(138, y0 - 2, 0.34f, col::textDim, makePick == 1 ? w.game.gmstLabel("schooseskill", "Which skill?")
			: w.game.gmstLabel("schooseattribute", "Which attribute?"));
		int pick = uiList(makePickList, 136, y0 + 10, 182, 200 - y0 - 10, rows, 0.4f, true);
		if (pick >= 0 && pick < n)
		{
			(makePick == 1 ? fx[sel].skill : fx[sel].attribute) = pick;
			makePick = 0;
			playSound(-1, "Menu Click");
			return true;
		}
		if (uiIn().down & KEY_B)
		{
			uiConsume(KEY_B);
			fx.erase(fx.begin() + sel);
			sel = fx.empty() ? -1 : (int)fx.size() - 1;
			makePick = 0;
			return true;
		}
		return false;
	}
	makePick = 0;
	// The rows are drawn as list rows in a frame, as the effect list beside them: a framed button 12 high has no
	// room left for its text
	if (!fx.empty())
		uiFrame(136, y0 - 1, 182, std::min((int)fx.size(), maxRows) * 13 + 2);
	for (size_t k = 0; k < (size_t)maxRows; k++)
	{
		if (k >= fx.size())
			break;
		const SpellEffect& e = fx[k];
		int flags = effectFlags(e.effect);
		std::string row = effectLabel(e.effect, e.skill, e.attribute);
		if (!(flags & MEF_NO_MAGNITUDE))
			row += " " + std::to_string(e.min) + (e.max != e.min ? "-" + std::to_string(e.max) : "");
		if (!(flags & MEF_NO_DURATION) && !constant)
			row += " " + std::to_string(e.duration) + "s";
		row += std::string(" ") + kRangeNames[e.range];
		float ry = y0 + k * 13;
		if ((int)k == sel)
			uiRect(138, ry, 178, 13, col::select);
		// (the effect's own icon at the row's left, as OpenMW's effect rows have)
		auto me = w.game.magicEffects.find(e.effect);
		bool icon = me != w.game.magicEffects.end() && me->second.iconIx >= 0 && uiIcon(me->second.iconIx, 139, ry + 0.5f, 12.0f);
		float tx = icon ? 153.0f : 141.0f;
		float scale = 0.4f;
		while (scale > 0.33f && uiTextWidth(row, scale) > 316 - tx - 2)
			scale -= 0.02f;
		uiText(tx, ry + (13 - uiLineHeight(scale)) / 2, scale, (int)k == sel ? col::textOver : col::text, row);
		if (uiHit(138, ry, 178, 13))
			sel = k;
	}
	if (sel < 0 || sel >= (int)fx.size())
		return false;
	SpellEffect& e = fx[sel];
	int flags = effectFlags(e.effect);
	int step = (uiIn().held & KEY_R) ? 10 : 1;
	static const char* kRangeKeys[3] = { "srangeself", "srangetouch", "srangetarget" };
	if (uiButton(138, cy, 90, 18, w.game.gmstLabel("srange", "Range") + ": " + w.game.gmstLabel(kRangeKeys[e.range], kRangeNames[e.range])))
	{
		// the next range this effect and this kind of item allow
		for (int k = 1; k <= 3; k++)
		{
			int r = (e.range + k) % 3;
			int bit = r == 0 ? MEF_SELF : r == 1 ? MEF_TOUCH : MEF_TARGET;
			if ((flags & bit) && (ranges & (1 << r)))
			{
				e.range = r;
				break;
			}
		}
		changed = true;
	}
	// (one that works on a skill or an attribute: which, tap to choose again)
	if ((flags & 0x3) && uiButton(222, cy + 42, 94, 18, (flags & 0x1) ? skillName(w, std::max(0, e.skill)) : attrName(w, std::max(0, e.attribute))))
	{
		makePick = (flags & 0x1) ? 1 : 2;
		makePickList = UiList();
		playSound(-1, "Menu Click");
		return false;
	}
	if (uiButton(232, cy, 84, 18, "Remove"))
	{
		fx.erase(fx.begin() + sel);
		sel = fx.empty() ? -1 : 0;
		return true;
	}
	// The - and + are drawn as bars: the font's glyphs sit off centre in a 16 pixel box
	auto stepButton = [&](float bx, float by, bool plus) {
		bool hit = uiButton(bx, by, 16, 16, "");
		uiRect(bx + 5, by + 7, 6, 2, col::text);
		if (plus)
			uiRect(bx + 7, by + 5, 2, 6, col::text);
		return hit;
	};
	auto spin = [&](float x, float y, const char* label, int& v, int lo, int hi) {
		uiText(x, y + 2, 0.38f, col::textDim, label);
		if (stepButton(x + 26, y, false) && v > lo)
		{
			v = std::max(lo, v - step);
			changed = true;
		}
		uiTextCentered(x + 52, y + 2, 0.4f, col::text, std::to_string(v));
		if (stepButton(x + 62, y, true) && v < hi)
		{
			v = std::min(hi, v + step);
			changed = true;
		}
	};
	if (!(flags & MEF_NO_MAGNITUDE))
	{
		spin(138, cy + 22, "Min", e.min, 1, 100);
		spin(222, cy + 22, "Max", e.max, 1, 100);
		if (e.max < e.min)
			e.max = e.min;
	}
	// (a constant effect has no duration: OpenMW's EditEffectDialog hides the box, it lasts while the item is worn)
	if (!(flags & MEF_NO_DURATION) && !constant)
		spin(138, cy + 42, "Dur", e.duration, 1, 300);
	return changed;
}

// The effects the player's spells have, each once (OpenMW's SpellCreationDialog lists magic effects, not the spells'
// versions of them): one that works on a skill or an attribute has it chosen when it is added (OpenMW's Select Skill /
// Select Attribute), any of them, not only those the spells happen to name
std::vector<SpellEffect> Session::knownEffects()
{
	std::vector<SpellEffect> out;
	for (auto& id : knownSpells())
		for (auto& e : w.game.spells[id].effects)
		{
			bool have = false;
			for (auto& f : out)
				have |= f.effect == e.effect;
			if (!have)
			{
				SpellEffect n = e;
				n.skill = n.attribute = -1;
				out.push_back(n);
			}
		}
	return out;
}

// An effect just added that works on a skill or an attribute: the choice of which comes up at once
void Session::askEffectTarget()
{
	if (makeSel < 0 || makeSel >= (int)makeEffects.size())
		return;
	int flags = effectFlags(makeEffects[makeSel].effect);
	makePick = (flags & 0x1) ? 1 : (flags & 0x2) ? 2 : 0;
	makePickList = UiList();
}

// A new effect as it first appears: magnitude 1, a second, the first range it allows
SpellEffect Session::newEffect(const SpellEffect& from, int ranges)
{
	SpellEffect e = { from.effect, from.skill, from.attribute, 1, 1, 1, 0 };
	int flags = effectFlags(e.effect);
	for (int r = 0; r < 3; r++)
		if ((flags & (r == 0 ? MEF_SELF : r == 1 ? MEF_TOUCH : MEF_TARGET)) && (ranges & (1 << r)))
		{
			e.range = r;
			break;
		}
	return e;
}

// The bottom row of spellmaking and enchanting: the name (tap: the system keyboard), Buy / Enchant and Close.
// Returns the button tapped (-1: none)
int Session::makeButtons(const std::string& buy)
{
	int noFocus = -1;
	return buttonRow({ makeName.empty() ? w.game.gmst("sname", "Name") : makeName, buy, w.game.gmst("sclose", "Close") },
		noFocus);
}

void Session::drawSpellmaking()
{
	int gold = w.itemCount("gold_001");
	header(w.game.gmst("sspellmakingmenutitle", "Spellmaking"), "Gold " + std::to_string(gold));
	std::vector<SpellEffect> known = knownEffects();
	if (wideScreen())
	{
		drawWideSpellmaking(known);
		return;
	}
	std::vector<std::string> rows;
	std::vector<int> icons;
	for (auto& e : known)
	{
		rows.push_back(effectLabel(e.effect, e.skill, e.attribute));
		auto me = w.game.magicEffects.find(e.effect);
		icons.push_back(me != w.game.magicEffects.end() ? me->second.iconIx : -1);
	}
	// (a row shorter than the space down to the buttons: the cost and chance go under it)
	// (while the right column asks which skill or attribute, that list alone takes the D-pad, A and a tap)
	bool asking = makePick != 0;
	int pick = uiList(list2, 4, 24, 130, 162, rows, 0.4f, !asking, nullptr, &icons);
	if (!asking && pick >= 0 && pick < (int)known.size() && makeEffects.size() < 8)
	{
		makeEffects.push_back(newEffect(known[pick], 7));
		makeSel = makeEffects.size() - 1;
		askEffectTarget();
		playSound(-1, "Menu Click");
	}
	effectEditor(makeEffects, makeSel, 7);
	float cost = 0.0f;
	int price = spellmakePrice(&cost);
	// The spell's magicka cost and the player's chance to cast it, as OpenMW's window shows them (its chance of the
	// spell as made: calcSpellBaseSuccessChance). Under the effect list: on the right the skill or attribute button and
	// the list to choose one cover where they were
	SpellDef made;
	made.type = 0;
	made.cost = (int)roundf(cost);
	made.effects = makeEffects;
	uiText(6, 191, 0.38f, col::textDim, "Cost " + std::to_string((int)roundf(cost)));
	uiTextRight(132, 191, 0.38f, col::textDim, "Chance " + std::to_string(makeEffects.empty() ? 0 : std::max(0, castChance(made))) + "%");
	int b = makeButtons("Buy (" + std::to_string(price) + ")");
	if (b == 0)
	{
		playSound(-1, "Menu Click");
		wantText = TEXT_MAKENAME;
	}
	else if (b == 1)
		spellmakeConfirm();
	else if (b == 2 || (uiIn().down & KEY_B))
	{
		playSound(-1, "Menu Click");
		makeEffects.clear();
		makeSel = -1;
		makeName.clear();
		screen = SCR_DIALOGUE;
	}
}

// The spell's cost (magicka) and price: fSpellMakingValueMult x the cost
int Session::spellmakePrice(float* costOut)
{
	float cost = madeSpellCost(makeEffects);
	if (costOut)
		*costOut = cost;
	// max(1, int(cost x fSpellMakingValueMult)), then the spellmaker's barter price
	int price = std::max(1, (int)(cost * w.game.gmstf("fspellmakingvaluemult", 7.0f)));
	return barterRef >= 0 && w.refs[barterRef].actor >= 0 ? barterPrice(barterRef, price, true) : price;
}

// The Buy button: the spell is the player's for the price. OpenMW's refusals, in its order (SpellCreationDialog::
// onBuyButtonClicked): no effects, no name, not enough gold (false: refused)
bool Session::spellmakeConfirm()
{
	float cost = 0.0f;
	int price = spellmakePrice(&cost);
	std::string refused;
	if (makeEffects.empty())
		refused = w.game.gmst("snotifymessage30", "You have to add at least one effect to a spell.");
	else if (makeName.empty())
		refused = w.game.gmst("snotifymessage10", "You have to name the spell before buying it.");
	else if (price > w.itemCount("gold_001"))
		refused = w.game.gmst("snotifymessage18", "You don't have enough gold.");
	if (!refused.empty())
	{
		notify(refused);
		logf("spellmaking: refused: %s", refused.c_str());
		return false;
	}
	SpellDef sp;
	sp.type = 0;
	sp.cost = std::max(1, (int)cost);
	sp.effects = makeEffects;
	sp.name = makeName;
	std::string key = makeName + "_";
	for (auto& e : makeEffects)
		key += std::to_string(e.effect) + "_" + std::to_string(e.skill) + "_" + std::to_string(e.attribute) + "_"
			+ std::to_string(e.min) + "_" + std::to_string(e.max) + "_" + std::to_string(e.duration) + "_"
			+ std::to_string(e.range) + "_";
	sp.id = "vwind_spell_" + std::to_string(std::hash<std::string>()(key) % 1000000);
	if (!w.game.spells.count(sp.id))
	{
		w.game.spells[sp.id] = sp;
		w.madeSpells.push_back(sp.id);
	}
	w.stats.spells.push_back(sp.id);
	w.removeItem("gold_001", price);
	if (barterRef >= 0)
		w.refs[barterRef].gold += price;
	playSound(-1, "Item Gold Down");
	notify("You made the spell " + sp.name + ".");
	logf("spellmaking: %s (%s, %zu effects, cost %d, price %d)", sp.id.c_str(), sp.name.c_str(),
		sp.effects.size(), sp.cost, price);
	makeEffects.clear();
	makeSel = -1;
	makeName.clear();
	return true;
}

// ---- the Vita's: the effects known at the left, those put together at the right with the selected one's numbers under them
void Session::wideEffects(const std::vector<SpellEffect>& known, size_t most, int ranges, float top, bool constant, bool keys, bool* above)
{
	namespace B = Brand;
	std::vector<SpellEffect>& fx = makeEffects;
	int& sel = makeSel;
	const UiInput kept = uiIn();
	if (makePick || !keys)
		uiBlock();
	const UiInput& in = uiIn();
	const bool enabled = keys && !makePick;
	if (fx.empty() && (makePane == 1 || makePane == 2))
		makePane = 0;
	const float x = 24, lw = 340, rx = 390, rw = B::kW - 24 - rx, rh = 29;
	// the D-pad from one to the other
	if (enabled && makePane == 0 && (in.down & KEY_RIGHT) && !fx.empty())
	{
		makePane = 1;
		uiConsume(KEY_RIGHT);
	}
	else if (enabled && makePane == 1 && (in.down & KEY_LEFT))
	{
		makePane = 0;
		uiConsume(KEY_LEFT);
	}
	if (in.tapped && in.tapY > top && in.tapY < B::kFoot)
		makePane = in.tapX < rx - 10 ? 0 : 1;
	auto icon = [&](int effect) {
		auto me = w.game.magicEffects.find(effect);
		return me != w.game.magicEffects.end() ? me->second.iconIx : -1;
	};
	B::text(x, top, 0.66f, makePane == 0 ? B::kGold : B::kAsh, "Effects you know");
	std::vector<B::Row> rows;
	for (auto& e : known)
		rows.push_back({ effectLabel(e.effect, e.skill, e.attribute), "", icon(e.effect) });
	const int add = B::rows(list2, x, top + 26, lw, B::kFoot - top - 26, 36, rows, enabled && makePane == 0, above);
	if (rows.empty())
		B::text(x + lw / 2, top + 90, 0.70f, B::kAsh, "None that can be used here", 0);
	if (add >= 0 && fx.size() < most)
	{
		fx.push_back(newEffect(known[add], ranges));
		sel = (int)fx.size() - 1;
		askEffectTarget();
		playSound(-1, "Menu Click");
		uiBlock();
	}
	// ---- those put together
	B::text(rx, top, 0.66f, makePane ? B::kGold : B::kAsh, "Put together  " + std::to_string(fx.size()) + " / " + std::to_string(most));
	std::vector<B::Row> made;
	for (auto& e : fx)
	{
		const int flags = effectFlags(e.effect);
		std::string n;
		if (!(flags & MEF_NO_MAGNITUDE))
			n += std::to_string(e.min) + (e.max != e.min ? " to " + std::to_string(e.max) : "") + " pts  ";
		if (!(flags & MEF_NO_DURATION) && !constant)
			n += std::to_string(e.duration) + " s  ";
		made.push_back({ effectLabel(e.effect, e.skill, e.attribute), n + kRangeNames[e.range], icon(e.effect) });
	}
	const float eh = most * rh;
	makeList.selected = std::max(0, sel);
	if (made.empty())
		B::text(rx + rw / 2, top + 60, 0.70f, B::kAsh, "Choose an effect at the left", 0);
	else
	{
		const bool atEnd = enabled && makePane == 1 && (in.down & KEY_DOWN) && makeList.selected == (int)made.size() - 1;
		const int edit = B::rows(makeList, rx, top + 26, rw, eh, rh, made, enabled && makePane == 1, above);
		sel = makeList.selected;
		if (edit >= 0 || atEnd)
		{
			makePane = 2;
			makeLine = 0;
			uiConsume(KEY_A | KEY_DOWN);
		}
	}
	// ---- the selected one's numbers
	if (sel >= 0 && sel < (int)fx.size())
	{
		SpellEffect& e = fx[sel];
		const int flags = effectFlags(e.effect);
		static const char* kRangeKeys[3] = { "srangeself", "srangetouch", "srangetarget" };
		enum { RANGE, MIN, MAX, DURATION, WHICH };
		struct Line { int what; std::string name, value; };
		std::vector<Line> lines;
		if (flags & 0x3)
			lines.push_back({ WHICH, flags & 0x1 ? "Skill" : "Attribute", flags & 0x1 ? skillName(w, std::max(0, e.skill)) : attrName(w, std::max(0, e.attribute)) });
		lines.push_back({ RANGE, w.game.gmstLabel("srange", "Range"), w.game.gmstLabel(kRangeKeys[e.range], kRangeNames[e.range]) });
		if (!(flags & MEF_NO_MAGNITUDE))
		{
			lines.push_back({ MIN, "At least", std::to_string(e.min) });
			lines.push_back({ MAX, "At most", std::to_string(e.max) });
		}
		if (!(flags & MEF_NO_DURATION) && !constant)
			lines.push_back({ DURATION, "Seconds", std::to_string(e.duration) });
		const float ly = top + 26 + eh + 8;
		uiRect(rx, ly - 4, rw, 1, B::fade(B::kBronze, 0.7f));
		const bool here = enabled && makePane == 2;
		const int n = (int)lines.size();
		makeLine = std::max(0, std::min(makeLine, n - 1));
		if (here && (in.down & KEY_DOWN))
			makeLine = std::min(n - 1, makeLine + 1);
		if (here && (in.down & KEY_UP))
		{
			if (makeLine == 0)
				makePane = 1;
			else
				makeLine--;
		}
		for (int i = 0; i < n; i++)
		{
			const float y = ly + i * rh, vx = rx + rw - 130, my = y + rh / 2 - 1;
			const bool on = here && i == makeLine;
			if (on)
				uiRect(rx, y, rw, rh - 2, B::fade(B::kBronze, 0.55f));
			B::text(rx + 14, y + 4, 0.70f, on ? B::kBone : B::kGold, lines[i].name);
			B::text(vx, y + 4, 0.70f, B::kBone, lines[i].value, 0);
			const u32 ac = on ? B::kGold : B::fade(B::kAsh, 0.5f);
			C2D_DrawTriangle(vx - 106, my, ac, vx - 96, my - 7, ac, vx - 96, my + 7, ac, 0.5f);
			C2D_DrawTriangle(vx + 106, my, ac, vx + 96, my + 7, ac, vx + 96, my - 7, ac, 0.5f);
			const bool less = uiHit(vx - 126, y, 60, rh), more = uiHit(vx + 66, y, 60, rh);
			int d = (on && (in.down & KEY_RIGHT)) || more ? 1 : (on && (in.down & KEY_LEFT)) || less ? -1 : 0;
			if (on && (in.down & KEY_A) && (lines[i].what == WHICH || lines[i].what == RANGE))
				d = 1;
			if (!d)
				continue;
			if (less || more)
				makePane = 2, makeLine = i;
			const int step = in.held & KEY_R ? 10 : 1;
			switch (lines[i].what)
			{
			case WHICH:
				makePick = flags & 0x1 ? 1 : 2;
				makePickList = UiList();
				uiBlock();
				break;
			case RANGE:
				for (int k = 1; k <= 3; k++)
				{
					const int r = (e.range + (d > 0 ? k : 3 - k)) % 3, bit = r == 0 ? MEF_SELF : r == 1 ? MEF_TOUCH : MEF_TARGET;
					if ((flags & bit) && (ranges & (1 << r)))
					{
						e.range = r;
						break;
					}
				}
				break;
			case MIN: e.min = std::max(1, std::min(100, e.min + d * step)); e.max = std::max(e.max, e.min); break;
			case MAX: e.max = std::max(1, std::min(100, e.max + d * step)); e.min = std::min(e.min, e.max); break;
			case DURATION: e.duration = std::max(1, std::min(300, e.duration + d * step)); break;
			}
			playSound(-1, "Menu Click");
		}
		if (enabled && makePane > 0 && makePane < 3 && (in.down & KEY_Y))
		{
			fx.erase(fx.begin() + sel);
			sel = fx.empty() ? -1 : std::min(sel, (int)fx.size() - 1);
			makePane = fx.empty() ? 0 : 1;
			playSound(-1, "Menu Click");
		}
	}
	// ---- which skill or attribute, asked as such an effect is added
	if (makePick && sel >= 0 && sel < (int)fx.size())
	{
		if (keys)
			uiRestore(kept);
		uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, 0.66f));
		const float bw = 420, bx = (B::kW - bw) / 2;
		uiRect(bx, 40, bw, B::kH - 100, B::kNight);
		uiFrame(bx, 40, bw, B::kH - 100, "menu_thin_border", col::border);
		B::text(B::kW / 2, 52, 0.86f, B::kBone, makePick == 1 ? w.game.gmstLabel("schooseskill", "Which skill?") : w.game.gmstLabel("schooseattribute", "Which attribute?"), 0);
		std::vector<B::Row> all;
		for (int k = 0; k < (makePick == 1 ? 27 : 8); k++)
			all.push_back({ makePick == 1 ? skillName(w, k) : attrName(w, k) });
		// (not on the press that asked)
		const int pick = B::rows(makePickList, bx + 10, 90, bw - 24, B::kH - 160, 38, all, keys && add < 0);
		if (pick >= 0)
		{
			(makePick == 1 ? fx[sel].skill : fx[sel].attribute) = pick;
			makePick = 0;
			playSound(-1, "Menu Click");
		}
		else if (uiIn().down & KEY_B)
		{
			fx.erase(fx.begin() + sel);
			sel = fx.empty() ? -1 : (int)fx.size() - 1;
			makePick = 0;
		}
		uiBlock();
	}
	else
		makePick = 0;
}

void Session::drawWideSpellmaking(const std::vector<SpellEffect>& known)
{
	namespace B = Brand;
	const UiInput first = uiIn();
	const bool asking = makePick != 0;
	float cost = 0.0f;
	const int price = spellmakePrice(&cost), gold = w.itemCount("gold_001");
	SpellDef made;
	made.type = 0;
	made.cost = (int)roundf(cost);
	made.effects = makeEffects;
	B::heading(makeName.empty() ? w.game.gmst("sspellmakingmenutitle", "Spellmaking") : makeName,
		(makeEffects.empty() ? "" : "Magicka " + std::to_string((int)roundf(cost)) + "    Chance " + std::to_string(std::max(0, castChance(made))) + "%    Price "
			+ std::to_string(price) + "    ") + "Gold " + std::to_string(gold));
	const int was = makePane;
	wideEffects(known, 8, 7, 72, false, true, nullptr);
	B::hints({ { B::CROSS, asking || makePane == 0 ? "Add" : makePane == 1 ? "Change" : "" }, { B::SQUARE, makePane ? "Remove" : "" },
		{ B::TRIANGLE, makeEffects.empty() ? "" : w.game.gmst("sbuy", "Buy") }, { B::CIRCLE, makePane == 2 ? w.game.gmst("sback", "Back") : w.game.gmst("sclose", "Close") } },
		makePane == 2 ? "Hold R: ten at a time" : "Select: name it");
	if (asking)
		return;
	if (first.down & KEY_SELECT)
		wantText = TEXT_MAKENAME;
	else if ((first.down & KEY_X) && !makeEffects.empty())
	{
		// (one without a name asks for it first)
		if (makeName.empty())
			wantText = TEXT_MAKENAME;
		else
			spellmakeConfirm();
	}
	else if ((first.down & KEY_B) && was == 2)
		makePane = 1;
	else if (first.down & KEY_B)
	{
		playSound(-1, "Menu Click");
		makeEffects.clear();
		makeSel = -1;
		makePane = 0;
		makeName.clear();
		screen = SCR_DIALOGUE;
	}
}
