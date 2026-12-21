// Talking and the services NPCs offer: dialogue, barter, spells, training, travel, arrest
#include <cmath>
#include "platform/pad.hpp"
#include <cstdio>
#include <cstring>
#include "components/debug/debuglog.hpp"
#include "mwgui/windowmanagerimp.hpp"
#include "mwbase/session.hpp"
#include "mwgui/brand.hpp"
#include <algorithm>

void Session::layoutDialogue(float width)
{
	words.clear();
	linkTopics = dlg.topics;
	std::vector<std::string> linkNames, linkIds;
	for (auto& t : linkTopics)
	{
		linkNames.push_back(lower(w.game.topicKeyword(t)));
		linkIds.push_back(lower(t));
	}
	float lh = uiLineHeight(dlgTextScale), space = uiTextWidth(" ", dlgTextScale);
	float y = 0.0f, lastEntryY = 0.0f;

	auto addText = [&](const std::string& raw, u32 color, int forcedAction) {
		HyperText h = forcedAction == -1 ? dialogueHyperText(w.game, raw, linkNames, linkIds) : HyperText{ raw, {} };
		const std::string& text = h.text;
		std::vector<int> linkAt(text.size(), -1);
		if (forcedAction == -1)
			for (auto& m : h.links)
				for (size_t k = m.begin; k < m.end; k++)
					linkAt[k] = m.keyword;
		float x = 0.0f;
		size_t i = 0;
		while (i < text.size())
		{
			if (text[i] == '\n')
			{
				x = 0.0f;
				y += lh;
				i++;
				continue;
			}
			if (text[i] == ' ')
			{
				i++;
				continue;
			}
			size_t e = i;
			while (e < text.size() && text[e] != ' ' && text[e] != '\n')
				e++;
			std::string word = text.substr(i, e - i);
			float ww = uiTextWidth(word, dlgTextScale);
			if (x > 0.0f && x + ww > width)
			{
				x = 0.0f;
				y += lh;
			}
			int action = forcedAction != -1 ? forcedAction : linkAt[i];
			bool link = action >= 0 || (action <= -2 && action > -1000);
			words.push_back({ word, x, y, ww, link ? col::link : color, action });
			x += ww + space;
			i = e;
		}
		y += lh;
	};

	for (auto& e : dlg.history)
	{
		lastEntryY = y;
		if (!e.header.empty())
			addText(e.header, col::header, -1000);
		addText(e.text, col::text, -1);
		y += lh * 0.5f;
	}
	for (size_t i = 0; i < dlg.choices.size(); i++)
		addText(std::to_string(i + 1) + ". " + dlg.choices[i].first, col::link, -2 - (int)i);
	wordsHeight = y;

	// Show the newest response from its first line
	dlgScroll = lastEntryY;
	wordsRevision = dlg.revision;
}

void Session::drawDialogue()
{
	if (!dlg.open)
	{
		closeScreen();
		return;
	}
	const Ref& speaker = w.refs[dlg.ref];
	const std::string name = speaker.actor >= 0 ? w.game.actors[speaker.actor].name.str() : speaker.id.str();
	// (on the Vita the talk lies low over the world, the speaker seen above it: what is said at the left, what can be asked
	// at the right)
	const bool wide = wideScreen();
	const float tx = wide ? 40 : 4, ty = wide ? 214 : 24, tw = wide ? 600 : 206, th = wide ? 272 : 212;
	const float px = wide ? 672 : 214, py = wide ? 214 : 24, pw = wide ? 264 : 104, ph = wide ? 272 : 180, ps = wide ? 0.72f : 0.38f;
	dlgTextScale = wide ? 0.76f : 0.5f;
	if (wide)
	{
		Brand::plate(24, 160, Brand::kW - 48, 332, 0.84f);
		uiRect(24, 160, Brand::kW - 48, 2, Brand::fade(Brand::kBronze, 0.9f));
		Brand::text(40, 170, 0.98f, Brand::kBone, name);
		if (speaker.recType == REC_NPC_)
		{
			// how they feel about the player
			const int d = std::max(0, std::min(100, w.disposition(dlg.ref)));
			uiRect(672, 180, 264, 14, Brand::fade(Brand::kNight, 0.9f));
			uiRect(674, 182, 260.0f * d / 100, 10, d < 30 ? col::health : d < 60 ? Brand::kBronze : col::fatigue);
			Brand::text(804, 176, 0.56f, Brand::kBone, std::to_string(d) + " / 100", 0);
		}
		uiRect(656, 208, 1, 276, Brand::fade(Brand::kBronze, 0.6f));
	}
	else
		header(name);
	// What is said and the topics at the player's text size (Options > Game > Text size): laid out again when it changes
	UiTextSize reading(uiReadingSize());
	static float laidAt = 0.0f;
	if (laidAt != uiReadingSize())
		laidAt = uiReadingSize(), wordsRevision = -1;
	if (wordsRevision != dlg.revision)
		layoutDialogue(tw - 6);
	const float wordH = uiLineHeight(dlgTextScale);
	const UiInput& in = uiIn();
	if (in.touching && in.touchX < tx + tw && in.touchY > ty)
		dlgScroll -= in.dragDY;
	if (in.held & KEY_R) dlgScroll += wide ? 7 : 3;
	if (in.held & KEY_L) dlgScroll -= wide ? 7 : 3;
	dlgScroll += uiStickScroll() * (wide ? 2.0f : 1.0f);
	dlgScroll = fmaxf(0.0f, fminf(dlgScroll, fmaxf(0.0f, wordsHeight - th)));

	if (wide)
		Brand::scrollbar(tx + tw + 6, ty, th, dlgScroll, wordsHeight);
	else
		uiPanel(tx - 2, ty - 2, tw + 2, th + 2);
	int clicked = -1000;
	C2D_Flush();
	C2D_Clip(tx, ty, tw, th);
	for (auto& wd : words)
	{
		float y = ty + 2 + wd.y - dlgScroll;
		if (y + wordH < ty || y > ty + th)
			continue;
		uiText(tx + 3 + wd.x, y, dlgTextScale, wd.color, wd.text);
		if (wd.action != -1 && wd.action != -1000 && uiHit(tx + 3 + wd.x, y, wd.w, wordH))
			clicked = wd.action;
	}
	C2D_Flush();
	C2D_ClipOff();

	bool choosing = !dlg.choices.empty();
	bool merchant = isMerchant(dlg.ref);
	bool travels = speaker.actor >= 0 && !w.game.actors[speaker.actor].travel.empty();
	// (the Spells service flag, as OpenMW's: every NPC knows its spells, only a spell merchant sells them)
	bool sells = speaker.actor >= 0 && (w.game.actors[speaker.actor].services & 0x800);
	bool trains = speaker.actor >= 0 && (w.game.actors[speaker.actor].services & 0x4000);
	bool persuades = speaker.recType == REC_NPC_;
	bool makesSpells = speaker.actor >= 0 && (w.game.actors[speaker.actor].services & 0x8000);
	bool enchants = speaker.actor >= 0 && (w.game.actors[speaker.actor].services & 0x10000);
	bool repairs = speaker.actor >= 0 && (w.game.actors[speaker.actor].services & 0x20000);
	bool shares = isCompanion(dlg.ref);         // (Tribunal's companions: their script's "companion" not 0)
	// The services lead the topic list and scroll with it, a line under them (OpenMW's DialogueWindow::updateTopicsPane,
	// its order); none while a choice is asked or after a Goodbye
	enum { SV_PERSUADE, SV_BARTER, SV_SPELLS, SV_TRAVEL, SV_SPELLMAKE, SV_ENCHANT, SV_TRAIN, SV_REPAIR, SV_SHARE };
	std::vector<int> svc;
	std::vector<std::string> rows;
	if (!choosing && !dlg.goodbye)
	{
		auto offer = [&](bool has, int kind, const char* gmst, const char* fallback) {
			if (!has)
				return;
			svc.push_back(kind);
			rows.push_back(w.game.gmst(gmst, fallback));
		};
		offer(persuades, SV_PERSUADE, "spersuasion", "Persuasion");
		offer(merchant, SV_BARTER, "sbarter", "Barter");
		offer(sells, SV_SPELLS, "sspells", "Spells");
		offer(travels, SV_TRAVEL, "stravel", "Travel");
		offer(makesSpells, SV_SPELLMAKE, "sspellmakingmenutitle", "Spellmaking");
		offer(enchants, SV_ENCHANT, "senchanting", "Enchanting");
		offer(trains, SV_TRAIN, "strain", "Training");
		offer(repairs, SV_REPAIR, "srepair", "Repair");
		// Share: the companion's things and the player's, both ways, no barter (OpenMW: never refused)
		offer(shares, SV_SHARE, "scompanionshare", "Share");
		rows.insert(rows.end(), dlg.topics.begin(), dlg.topics.end());
	}
	const int lead = (int)svc.size();
	int pick = uiWrapList(list, px, py, pw, ph, rows, ps, !choosing, lead);
	if (pick >= 0 && pick < lead)
	{
		switch (svc[pick])
		{
		case SV_PERSUADE:
			list2 = UiList();
			screen = SCR_PERSUADE;
			playSound(-1, "Menu Click");
			return;
		case SV_SHARE:
			containerRef = dlg.ref;
			companionSharing = true;
			companionWarning = pickpocketing = containerPutting = false;
			grid = UiGrid();
			screen = SCR_CONTAINER;
			playSound(-1, "Menu Click");
			return;
		case SV_BARTER:
			if (serviceRefused())
				break;
			openBarter(dlg.ref);
			playSound(-1, "Menu Click");
			return;
		case SV_TRAVEL:
			if (serviceRefused())
				break;
			openTravel();
			return;
		case SV_SPELLS:
			if (serviceRefused())
				break;
			barterRef = dlg.ref;
			list2 = UiList();
			screen = SCR_SPELLS;
			playSound(-1, "Menu Click");
			return;
		case SV_TRAIN:
			if (serviceRefused())
				break;
			barterRef = dlg.ref;
			list2 = UiList();
			screen = SCR_TRAINING;
			playSound(-1, "Menu Click");
			return;
		case SV_SPELLMAKE:
			if (serviceRefused())
				break;
			list2 = UiList();
			makeEffects.clear();
			makeSel = -1;
			makeName.clear();
			barterRef = dlg.ref;               // (the price is their barter offer)
			screen = SCR_SPELLMAKE;
			playSound(-1, "Menu Click");
			return;
		case SV_ENCHANT:
			if (serviceRefused())
				break;
			openEnchanting(dlg.ref);
			playSound(-1, "Menu Click");
			return;
		case SV_REPAIR:
			if (serviceRefused())
				break;
			openRepair(dlg.ref, -1);
			playSound(-1, "Menu Click");
			return;
		}
		pick = -1;
	}
	if (choosing)
	{
		// choices: tap them in the text, or press 1-3 style with D-pad + A
		std::vector<std::string> texts;
		for (auto& ch : dlg.choices)
			texts.push_back(ch.first);
		static UiList choiceList;
		if (choiceList.selected < 0 || choiceList.selected >= (int)texts.size())
			choiceList.selected = 0;
		int c = uiWrapList(choiceList, px, py, pw, ph, texts, ps, true);
		focus = choiceList.selected;
		if (c >= 0)
			clicked = -2 - c;
	}
	if (pick >= lead && pick < (int)rows.size())
		clicked = -3000 - pick;
	uiSetTextMult(reading.was);                  // (the hints and the Goodbye button at their own size)
	if (wide)
		Brand::hints({ { Brand::CROSS, choosing ? "Answer" : dlg.goodbye ? "" : "Ask" }, { Brand::CIRCLE, choosing ? "" : w.game.gmst("sgoodbye", "Goodbye") } },
			w.game.gmstLabel("sgold", "Gold") + " " + std::to_string(w.itemCount("gold_001")));
	bool bye = wide ? !choosing && ((in.down & KEY_B) || uiHit(120, Brand::kH - 46, 160, 46))
		: uiButton(216, 208, 100, 28, w.game.gmst("sgoodbye", "Goodbye"), false, !choosing) || (!choosing && (in.down & KEY_B));

	if (clicked <= -3000)
	{
		playSound(-1, "Menu Click");
		dialogueTopic(dlg, w, *this, rows[-3000 - clicked]);
	}
	else if (clicked >= 0 && clicked < (int)linkTopics.size() && !choosing && !dlg.goodbye)
	{
		playSound(-1, "Menu Click");
		dialogueTopic(dlg, w, *this, linkTopics[clicked]);
	}
	else if (clicked <= -2 && clicked > -1000 && choosing)
	{
		int i = -2 - clicked;
		playSound(-1, "Menu Click");
		focus = 0;
		dialogueChoose(dlg, w, *this, dlg.choices[i].second);
	}
	else if (bye)
		closeScreen();
}

// ---- persuasion

bool Session::serviceRefused()
{
	if (!dialogueReact(dlg, w, *this, "Service Refusal"))
		return false;
	wordsRevision = -1;
	return true;
}

// Admire / intimidate / taunt / bribe, then back to the talk with their reaction
void Session::drawPersuade()
{
	const Ref& npc = w.refs[dlg.ref];
	if (!wideScreen())
		header(w.game.gmst("spersuasion", "Persuasion"), "Disposition " + std::to_string(w.disposition(dlg.ref)));
	int gold = w.itemCount("gold_001");
	static const char* gm[6] = { "sadmire", "sintimidate", "staunt", "sbribe 10 gold", "sbribe 100 gold", "sbribe 1000 gold" };
	static const char* fallback[6] = { "Admire", "Intimidate", "Taunt", "Bribe 10 Gold", "Bribe 100 Gold", "Bribe 1000 Gold" };
	static const int cost[6] = { 0, 0, 0, 10, 100, 1000 };
	if (wideScreen())
	{
		namespace B = Brand;
		const int d = std::max(0, std::min(100, w.disposition(dlg.ref)));
		B::plate(24, 160, B::kW - 48, 332, 0.84f);
		uiRect(24, 160, B::kW - 48, 2, B::fade(B::kBronze, 0.9f));
		B::text(40, 170, 0.98f, B::kBone, npc.actor >= 0 ? w.game.actors[npc.actor].name.str() : npc.id.str());
		B::text(40, 212, 0.70f, B::kAsh, w.game.gmst("spersuasion", "Persuasion"));
		// how they feel about the player, large: it is what this changes
		uiRect(40, 262, 380, 20, B::fade(B::kNight, 0.9f));
		uiRect(42, 264, 376.0f * d / 100, 16, d < 30 ? col::health : d < 60 ? B::kBronze : col::fatigue);
		B::text(40, 236, 0.66f, B::kGold, "Disposition");
		B::text(420, 236, 0.66f, B::kBone, std::to_string(d) + " / 100", 1);
		// (what they said to the last try)
		if (!dlg.history.empty())
		{
			float y = 300;
			for (auto& l : uiWrap(dlg.history.back().text, 380, 0.70f))
			{
				if (y > 466)
					break;
				B::text(40, y, 0.70f, B::kBone, l);
				y += uiLineHeight(0.70f);
			}
		}
		uiRect(450, 176, 1, 304, B::fade(B::kBronze, 0.6f));
		std::vector<B::Row> rows;
		for (int k = 0; k < 6; k++)
			rows.push_back({ w.game.gmst(gm[k], fallback[k]), "", -1, false, cost[k] > gold });
		const int pick = B::rows(list2, 466, 176, 456, 304, 50, rows, true);
		B::hints({ { B::CROSS, "Try it" }, { B::CIRCLE, w.game.gmst("sback", "Back") } }, w.game.gmstLabel("sgold", "Gold") + " " + std::to_string(gold));
		if (pick >= 0 && cost[pick] <= gold)
		{
			playSound(-1, "Menu Click");
			persuade(pick);
			screen = SCR_PERSUADE;            // (more than one try in a row, the answer read here)
		}
		else if (uiIn().down & KEY_B)
		{
			playSound(-1, "Menu Click");
			screen = SCR_DIALOGUE;
		}
		return;
	}
	for (int k = 0; k < 6; k++)
		if (uiButton(60, 30 + k * 28, 200, 24, w.game.gmst(gm[k], fallback[k]), false, cost[k] <= gold) && cost[k] <= gold)
		{
			playSound(-1, "Menu Click");
			persuade(k);
			return;
		}
	uiText(8, 202, 0.42f, col::textDim, w.game.gmstLabel("sgold", "Gold") + " " + std::to_string(gold));
	if (uiButton(216, 208, 100, 28, w.game.gmst("sback", "Back")) || (uiIn().down & KEY_B))
	{
		playSound(-1, "Menu Click");
		screen = SCR_DIALOGUE;
	}
}

// Morrowind's persuasion (OpenMW's getPersuasionDispositionChange): ratings from Speechcraft / Mercantile,
// Personality, Luck, reputation and level, the player's against the NPC's, scaled by how far their disposition is
// from 50. The result is a temporary change (gone at Goodbye) and a permanent one; Intimidate and Taunt also
// move Fight and Flee, a bribe costs its gold only when it works, and the NPC keeps it
void Session::persuade(int kind)
{
	Ref& npc = w.refs[dlg.ref];
	if (npc.actor < 0)
		return;
	const ActorDef& def = w.game.actors[npc.actor];
	auto g = [&](const char* name, float fb) { return w.game.gmstf(name, fb); };
	int disp = w.disposition(dlg.ref);     // what they feel now
	float t = persuadeChance(dlg.ref, kind);              // (mwmechanics/formulas.cpp)
	float minChange = g("iperminchange", 5.0f), dieMult = g("fperdierollmult", 0.15f), tempMult = g("fpertempmult", 1.0f);
	int roll = persuadeRoll >= 0 ? persuadeRoll : rand() % 100;
	bool ok = roll <= t;
	float x = 0.0f, y = 0.0f;
	int fight = npc.fight >= 0 ? npc.fight : def.fight;
	int flee = npc.flee >= 0 ? npc.flee : def.flee;
	if (kind == 0)
	{
		float c = floorf(dieMult * (t - roll));
		x = ok ? fmaxf(minChange, c) : c;
	}
	else if (kind == 1)
	{
		float r = roll != (int)t ? floorf(t - roll) : 1.0f;
		if (ok)
		{
			float s = floorf(r * dieMult * tempMult);
			flee = std::max(0, std::min(100, flee + (int)fmaxf(minChange, s)));
			fight = std::max(0, std::min(100, fight + (int)fminf(-minChange, -s)));
		}
		float c = -fabsf(floorf(r * dieMult));
		if (ok)
		{
			if (fabsf(c) < minChange)
				y = x = minChange;
			else
			{
				x = -floorf(c * tempMult);
				y = c;
			}
		}
		else
		{
			x = floorf(c * tempMult);
			y = c;
		}
	}
	else if (kind == 2)
	{
		float c = fabsf(floorf(t - roll));
		if (ok)
		{
			float s = c * dieMult * tempMult;
			flee = std::max(0, std::min(100, flee + std::min(-(int)minChange, (int)-s)));
			fight = std::max(0, std::min(100, fight + std::max((int)minChange, (int)s)));
		}
		x = floorf(-c * dieMult);
		if (ok && fabsf(x) < minChange)
			x = -minChange;
	}
	else
	{
		float c = floorf((t - roll) * dieMult);
		x = ok ? fmaxf(minChange, c) : c;
		static const int bribe[3] = { 10, 100, 1000 };
		if (ok)
		{
			w.removeItem("gold_001", bribe[kind - 3]);
			npc.gold += bribe[kind - 3];
		}
	}
	int temp = (int)(kind == 1 ? x : x * tempMult);
	temp = std::max(-disp, std::min(100 - disp, temp));
	int perm = kind == 1 ? (ok ? -(int)(temp / tempMult) : (int)y) : (int)(temp / tempMult);
	npc.fight = fight;
	npc.flee = flee;
	dialoguePersuaded(dlg, w, temp, perm);
	useSkill(25, ok ? 0 : 1);             // Speechcraft: a success, or (less) a failure
	logf("persuade: %d on %s, roll %d, %s, disposition %d -> %d (temp %d, perm %d), fight %d", kind, npc.id.c_str(), roll,
		ok ? "success" : "fail", disp, w.disposition(dlg.ref), temp, perm, fight);
	static const char* topics[6][2] = { { "Admire Fail", "Admire Success" }, { "Intimidate Fail", "Intimidate Success" },
		{ "Taunt Fail", "Taunt Success" }, { "Bribe Fail", "Bribe Success" }, { "Bribe Fail", "Bribe Success" },
		{ "Bribe Fail", "Bribe Success" } };
	dialogueReact(dlg, w, *this, topics[kind][ok]);
	wordsRevision = -1;
	screen = SCR_DIALOGUE;
}
