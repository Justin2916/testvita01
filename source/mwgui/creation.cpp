// The Vita's character creation, on its whole display: the race with the face turning in the middle, the birthsign. The class's
// windows are in class.cpp beside their rules, the review is the character page (menus.cpp, wideStats)
#include <algorithm>
#include <citro2d.h>
#include <cmath>

#include "components/debug/debuglog.hpp"
#include "mwbase/session.hpp"
#include "mwgui/brand.hpp"
#include "mwgui/windowmanagerimp.hpp"
#include "platform/pad.hpp"

namespace B = Brand;

void Session::drawWideRace()
{
	const UiInput& in = uiIn();
	std::vector<const RaceDef*> races;
	std::vector<B::Row> rows;
	for (auto& r : w.game.races)
		if (r.playable)
		{
			races.push_back(&r);
			rows.push_back({ r.name });
		}
	if (races.empty())
		return;
	// (the middle is left to the face, which the world's camera shows)
	B::plate(0, 0, 290, B::kH, 0.78f);
	B::plate(640, 0, B::kW - 640, B::kH, 0.78f);
	uiRect(290, 0, 1, B::kH, B::fade(B::kBronze, 0.8f));
	uiRect(640, 0, 1, B::kH, B::fade(B::kBronze, 0.8f));
	B::text(24, 20, 0.95f, B::kBone, "Choose your race");
	const int pick = B::rows(list, 24, 72, 250, 420, 41, rows, true);
	const RaceDef* r = races[std::max(0, std::min(list.selected, (int)races.size() - 1))];
	if (lower(w.stats.race) != lower(r->id))
	{
		w.stats.race = r->id;
		w.stats.head.clear();
		w.stats.hair.clear();
	}
	const bool female = w.stats.female;

	// ---- what the race is
	const float x = 656, tw = B::kW - 24 - x;
	B::text(x, 20, 0.95f, B::kGold, r->name);
	float y = 60;
	auto head = [&](const std::string& t) {
		B::text(x, y, 0.66f, B::kGold, t);
		y += 22;
	};
	head("Skill bonuses");
	int k = 0;
	for (auto& b : r->skillBonus)
	{
		const float cx = x + (k % 2) * (tw / 2 + 4);
		B::text(cx, y, 0.58f, B::kBone, skillName(w, b.first));
		B::text(cx + tw / 2 - 8, y, 0.58f, B::kBone, "+" + std::to_string(b.second), 1);
		if (++k % 2 == 0)
			y += 19;
	}
	y += (k % 2 ? 19 : 0) + 8;
	head(w.game.gmstLabel("sattributes", "Attributes"));
	for (int i = 0; i < 8; i++)
	{
		const float cx = x + (i % 2) * (tw / 2 + 4);
		B::text(cx, y, 0.58f, B::kBone, attrName(w, i));
		B::text(cx + tw / 2 - 8, y, 0.58f, B::kBone, std::to_string(r->attributes[i][female ? 1 : 0]), 1);
		if (i % 2)
			y += 19;
	}
	y += 8;
	for (auto& id : r->spells)
	{
		auto sp = w.game.spells.find(lower(id));
		if (sp == w.game.spells.end() || y > 330)
			continue;
		auto me = sp->second.effects.empty() ? w.game.magicEffects.end() : w.game.magicEffects.find(sp->second.effects[0].effect);
		if (me != w.game.magicEffects.end())
			uiIcon(me->second.iconIx, x, y, 18);
		B::text(x + 24, y, 0.58f, C2D_Color32(170, 186, 240, 255), sp->second.name);
		y += 21;
	}
	y += 8;
	const std::vector<std::string> desc = uiWrap(r->desc, tw, 0.56f);
	const float lh = uiLineHeight(0.56f);
	for (auto& l : desc)
	{
		if (y + lh > B::kFoot)
			break;
		B::text(x, y, 0.56f, B::kAsh, l);
		y += lh;
	}

	// ---- the face: its number and the hair's under it, the sex, the right stick to turn it
	previewSpin += in.stickX * 2.6f * in.dt;
	if (in.touching && in.touchX > 290 && in.touchX < 640 && in.touchY < 390)
		previewSpin += in.dragDX * 0.01f;
	const float mx = 465;
	for (int hair = 0; hair < 2; hair++)
	{
		const auto* from = playerHeadChoices(w, hair != 0);
		const int n = from ? (int)from->size() : 0;
		int cur = 0;
		std::string& chosen = hair ? w.stats.hair : w.stats.head;
		for (int i = 0; i < n; i++)
			if ((*from)[i].first == chosen)
				cur = i;
		const float ry = 400 + hair * 44;
		B::plate(330, ry, 270, 38, 0.72f);
		const u32 c = B::kGold;
		C2D_DrawTriangle(342, ry + 19, c, 354, ry + 10, c, 354, ry + 28, c, 0.5f);
		C2D_DrawTriangle(588, ry + 19, c, 576, ry + 28, c, 576, ry + 10, c, 0.5f);
		B::text(mx, ry + 9, 0.70f, B::kBone, (hair ? w.game.gmst("shair", "Hair") : w.game.gmst("sface", "Face")) + "  "
			+ std::to_string(n ? cur + 1 : 0) + " / " + std::to_string(n), 0);
		const int step = (in.down & (hair ? KEY_LEFT : KEY_L)) || uiHit(330, ry, 60, 38) ? -1
			: (in.down & (hair ? KEY_RIGHT : KEY_R)) || uiHit(540, ry, 60, 38) ? 1 : 0;
		if (step && n)
		{
			chosen = (*from)[(cur + step + n) % n].first;
			playSound(-1, "Menu Click");
		}
	}
	B::plate(365, 20, 200, 36, 0.72f);
	B::text(415, 28, 0.70f, female ? B::kAsh : B::kGold, "Male", 0);
	B::text(515, 28, 0.70f, female ? B::kGold : B::kAsh, "Female", 0);
	if ((in.down & KEY_Y) || uiHit(365, 20, 200, 36))
	{
		w.stats.female = !female;
		playSound(-1, "Menu Click");
	}
	B::hints({ { B::CROSS, w.game.gmst("sok", "OK") }, { B::SQUARE, female ? "Male" : "Female" } }, "L, R: face    Left, right: hair    Right stick: turn");
	if (pick >= 0)
	{
		w.stats.race = r->id;
		w.recomputeStats();
		logf("chargen: race %s %s", r->id.c_str(), w.stats.female ? "female" : "male");
		closeScreen();
	}
}

void Session::drawWideBirth()
{
	B::heading("Choose your birthsign", "");
	std::vector<B::Row> rows;
	for (auto& b : w.game.birthsigns)
		rows.push_back({ b.name });
	const int pick = B::rows(list, 24, 72, 250, 420, 32, rows, true);
	const BirthDef& b = w.game.birthsigns[std::max(0, std::min(list.selected, (int)rows.size() - 1))];
	const float x = 300, y0 = 72, cw = B::kW - 24 - x;
	B::plate(x, y0, cw, 420, 0.66f);
	uiRect(x, y0, cw, 1, B::fade(B::kBronze, 0.8f));
	float tw = cw - 32;
	auto art = w.game.art.birthsign.find(lower(b.id));
	if (art != w.game.art.birthsign.end() && art->second.h > 0)
	{
		const float ah = 160, aw = art->second.w * ah / art->second.h;
		uiArt(art->second.file, art->second.w, art->second.h, x + cw - 16 - aw, y0 + 16, aw, ah);
		uiFrame(x + cw - 16 - aw, y0 + 16, aw, ah, "menu_thin_border", col::border);
		tw -= aw + 20;
	}
	B::text(x + 16, y0 + 14, 1.0f, B::kBone, b.name);
	float y = y0 + 52;
	for (auto& l : uiWrap(b.desc, tw, 0.62f))
	{
		B::text(x + 16, y, 0.62f, B::kAsh, l);
		y += uiLineHeight(0.62f);
	}
	y = std::max(y, y0 + 186);
	// what it gives: abilities, powers, spells, each with its effects (OpenMW's birthsign menu)
	static const struct { int type; const char* key; const char* text; } kGroups[] = {
		{ 1, "sbirthsignmenu1", "Abilities:" }, { 5, "sbirthsignmenu2", "Powers:" }, { 0, "sbirthsignmenu3", "Spells:" } };
	birthIcons = 0;
	for (auto& g : kGroups)
	{
		bool head = false;
		for (auto& id : b.spells)
		{
			auto it = w.game.spells.find(lower(id));
			if (it == w.game.spells.end() || it->second.type != g.type)
				continue;
			if (!head)
			{
				B::text(x + 16, y, 0.66f, B::kGold, w.game.gmstLabel(g.key, g.text));
				y += 24;
				head = true;
			}
			B::text(x + 30, y, 0.66f, C2D_Color32(170, 186, 240, 255), it->second.name);
			y += 22;
			for (auto& e : it->second.effects)
			{
				auto me = w.game.magicEffects.find(e.effect);
				if (me != w.game.magicEffects.end() && me->second.iconIx >= 0)
				{
					uiIcon(me->second.iconIx, x + 30, y, 18);
					birthIcons++;
				}
				for (auto& l : uiWrap(effectLine(e, false), cw - 90, 0.60f))
				{
					B::text(x + 56, y, 0.60f, B::kBone, l);
					y += 21;
				}
			}
			y += 4;
		}
	}
	B::hints({ { B::CROSS, w.game.gmst("sok", "OK") } });
	if (pick >= 0)
	{
		w.stats.birthsign = b.id;
		w.recomputeStats();
		logf("chargen: birthsign %s", b.id.c_str());
		closeScreen();
	}
}
