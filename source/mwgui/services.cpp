// The Vita's windows for what people sell and do, and for the rest of a day, on its whole display: a list with what is known of
// the one chosen beside it (spells, training, travel, repair, recharging, persuasion), trade, books, rest, saves, alchemy.
// Each window's rules stay in its own file, where the PC test build's two-screen window is too
#include <algorithm>
#include <citro2d.h>
#include <cmath>

#include "components/debug/debuglog.hpp"
#include "mwbase/session.hpp"
#include "mwgui/brand.hpp"
#include "mwgui/inventoryhelpers.hpp"
#include "mwgui/savegamedialog.hpp"
#include "mwgui/windowmanagerimp.hpp"
#include "mwmechanics/alchemyhelpers.hpp"
#include "platform/pad.hpp"

namespace B = Brand;

// A list to choose from (list2), the tip's card beside it when there is one. 0: the one selected was chosen, 1: closed, -1
int Session::wideService(const std::string& title, const std::string& note, const std::vector<Brand::Row>& rows, const std::string& verb,
	const std::string& empty, int icon)
{
	B::heading(title, note);
	const float y = 78, h = B::kFoot - y, lw = tip.empty() ? B::kW - 2 * B::kMargin - 200 : 540, x = tip.empty() ? B::kMargin + 100 : B::kMargin;
	const int pick = B::rows(list2, x, y, lw, h, 48, rows, true);
	if (rows.empty())
		B::text(x + lw / 2, y + 120, 0.8f, B::kAsh, empty, 0);
	if (!tip.empty())
		drawTipCard(590, y, B::kW - B::kMargin - 590, h, icon);
	B::hints({ { B::CROSS, rows.empty() ? "" : verb }, { B::CIRCLE, w.game.gmst("sback", "Back") } });
	if (pick >= 0 && !rows[pick].dim)
		return 0;
	return uiIn().down & KEY_B ? 1 : -1;
}

// How many: the D-pad one or ten at a time, or a finger on the bar. 1: taken, 0: not, -1: still asking
int Session::wideCount(const std::string& title, const std::string& verb, int& n, int lo, int hi, const std::string& note)
{
	const UiInput& in = uiIn();
	n += ((in.down & KEY_RIGHT) ? 1 : 0) - ((in.down & KEY_LEFT) ? 1 : 0) + ((in.down & KEY_UP) ? 10 : 0) - ((in.down & KEY_DOWN) ? 10 : 0)
		+ ((in.down & KEY_R) ? 100 : 0) - ((in.down & KEY_L) ? 100 : 0);
	uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, 0.6f));
	const float pw = 520, ph = 210, x = B::kW / 2 - pw / 2, y = B::kH / 2 - ph / 2;
	uiRect(x, y, pw, ph, B::kNight);
	uiFrame(x, y, pw, ph, "menu_thin_border", col::border);
	float ts = 0.8f;
	while (ts > 0.5f && uiTextWidth(title, ts) > pw - 30)
		ts -= 0.05f;
	B::text(B::kW / 2, y + 16, ts, B::kBone, title, 0);
	const float tx = x + 60, tw = pw - 120, ty = y + 98;
	if (in.touching && in.touchY > ty - 30 && in.touchY < ty + 30 && in.touchX > tx - 20 && in.touchX < tx + tw + 20)
		n = lo + (int)roundf(std::clamp((in.touchX - tx) / tw, 0.0f, 1.0f) * (hi - lo));
	n = std::max(lo, std::min(hi, n));
	const float at = hi > lo ? tw * (n - lo) / (hi - lo) : tw;
	uiRect(tx, ty - 3, tw, 6, B::fade(B::kAsh, 0.3f));
	uiRect(tx, ty - 3, at, 6, B::kGold);
	uiDisc(tx + at, ty, 10, B::kBone);
	B::text(B::kW / 2, ty - 42, 0.9f, B::kGold, std::to_string(n) + " / " + std::to_string(hi), 0);
	if (!note.empty())
		B::text(B::kW / 2, ty + 18, 0.66f, B::kAsh, note, 0);
	const float by = y + ph - 54, bw = (pw - 80) / 2;
	const bool yes = B::choice(x + 30, by, bw, 40, verb, "", false) || (in.down & KEY_A);
	const bool no = B::choice(x + 50 + bw, by, bw, 40, w.game.gmst("scancel", "Cancel"), "", false) || (in.down & KEY_B);
	B::button(B::CROSS, x + 34, by + 20, 11);
	B::button(B::CIRCLE, x + 54 + bw, by + 20, 11);
	return yes ? 1 : no ? 0 : -1;
}

// A question with its answers one under another (a guard's arrest). The answer chosen, or -1
int Session::wideChoices(const std::string& title, const std::string& text, const std::vector<std::string>& answers)
{
	const UiInput& in = uiIn();
	const int n = (int)answers.size();
	uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, 0.5f));
	const std::vector<std::string> lines = uiWrap(text, 560, 0.8f);
	const float lh = uiLineHeight(0.8f), rh = 44, h = 74 + lines.size() * lh + n * rh + 24, x = B::kW / 2 - 310, y = (B::kH - h) / 2;
	uiRect(x, y, 620, h, B::fade(B::kNight, 0.96f));
	uiFrame(x, y, 620, h, "menu_thin_border", col::border);
	B::text(x + 30, y + 16, 0.98f, B::kGold, title);
	for (size_t i = 0; i < lines.size(); i++)
		B::text(x + 30, y + 56 + i * lh, 0.8f, B::kBone, lines[i]);
	if (in.down & KEY_DOWN)
		focus = (focus + 1) % n;
	if (in.down & KEY_UP)
		focus = (focus + n - 1) % n;
	focus = std::max(0, std::min(focus, n - 1));
	int hit = -1;
	for (int i = 0; i < n; i++)
		if (B::choice(x + 20, y + 68 + lines.size() * lh + i * rh, 580, rh - 4, answers[i], "", i == focus) || (i == focus && (in.down & KEY_A)))
			hit = i;
	return hit;
}

// ---- trade: both sides at once, the deal put together with Cross, then one offer, which can be haggled

void Session::drawWideBarter()
{
	const UiInput kept = uiIn();
	if (barterCounting || barterOffering)
		uiBlock();
	const UiInput& in = uiIn();
	Ref& m = w.refs[barterRef];
	const int gold = w.itemCount("gold_001");
	uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, 0.74f));
	auto inDeal = [&](bool sold, int from, int index) {
		for (const BarterLine& l : barterDeal)
			if (l.sell == sold && l.from == from && l.index == index)
				return l.count;
		return 0;
	};
	struct Side { std::vector<std::pair<int, int>> where; std::vector<UiGridItem> cells; } sides[2];
	{
		const std::vector<std::pair<int, int>> goods = merchantGoods(barterRef);
		std::vector<int> order;
		for (size_t k = 0; k < goods.size(); k++)
			order.push_back((int)k);
		sortListed(w.game, order, [&](int k) {
			ContentItem good = merchantGood(goods[k]);
			return ItemListed{ w.game.object(good.second), false, good.condition, good.charge };
		});
		for (int k : order)
		{
			const ContentItem good = merchantGood(goods[k]);
			const Object* o = w.game.object(good.second);
			if (!merchantTrades(barterRef, o))
				continue;
			const int dealt = inDeal(false, goods[k].first, goods[k].second), left = stockCount(good.first) - dealt;
			UiGridItem c = gridItem(o, good.second, left, dealt > 0);
			if (left <= 0)
				c.flags |= UIGRID_DIM;
			sides[0].where.push_back(goods[k]);
			sides[0].cells.push_back(c);
		}
		order.clear();
		for (size_t i = 0; i < w.inventory.size(); i++)
			order.push_back((int)i);
		sortListed(w.game, order, [&](int i) {
			const InventoryItem& it = w.inventory[i];
			return ItemListed{ w.game.object(it.id), it.equipped, it.condition, it.charge };
		});
		for (int i : order)
		{
			const Object* o = w.game.object(w.inventory[i].id);
			if (!merchantTrades(barterRef, o))
				continue;
			const int dealt = inDeal(true, -1, i), left = w.inventory[i].count - dealt;
			UiGridItem c = gridItem(o, w.inventory[i].id, left, dealt > 0);       // (the gold line: in the deal, as on their side)
			if (left <= 0)
				c.flags |= UIGRID_DIM;
			sides[1].where.emplace_back(-1, i);
			sides[1].cells.push_back(c);
		}
	}
	// ---- from one side to the other, as a chest's
	const int cols = 4;
	const float cell = 70, gw = cols * cell, gy = 76, gh = 350, xs[2] = { 24, B::kW - 24 - gw - 8 };
	auto change = [&](bool to) {
		containerGrid[barterSell ? 1 : 0] = grid;
		grid = containerGrid[to ? 1 : 0];
		barterSell = to;
	};
	if ((in.down & (KEY_L | KEY_R)) || (!barterSell && (in.down & KEY_RIGHT) && (grid.selected % cols == cols - 1 || grid.selected + 1 >= (int)sides[0].cells.size()))
		|| (barterSell && (in.down & KEY_LEFT) && grid.selected % cols == 0))
	{
		change(!barterSell);
		uiConsume(KEY_L | KEY_R | KEY_LEFT | KEY_RIGHT);
		playSound(-1, "Menu Click");
	}
	const std::string titles[2] = { w.game.actors[m.actor].name.str(), w.game.gmst("sinventory", "Inventory") };
	const int purse[2] = { m.gold, gold };
	int picked = -1;
	for (int s = 0; s < 2; s++)
	{
		const bool on = s == (barterSell ? 1 : 0);
		std::string title = titles[s];
		while (title.size() > 4 && uiTextWidth(title, 0.86f) > gw - 90)
			title = title.substr(0, title.size() - 4) + "...";
		B::text(xs[s], 32, 0.86f, on ? B::kBone : B::kAsh, title);
		B::text(xs[s] + gw, 38, 0.62f, B::kGold, std::to_string(purse[s]) + " gold", 1);
		uiRect(xs[s], 62, gw, on ? 2 : 1, on ? B::kGold : B::fade(B::kBronze, 0.6f));
		UiGrid& g = on ? grid : containerGrid[s];
		const int was = g.selected;
		const int pick = B::grid(g, xs[s], gy, gw, gh, cell, sides[s].cells, on);
		if (sides[s].cells.empty())
			B::text(xs[s] + gw / 2, gy + 110, 0.7f, B::kAsh, s ? "Nothing they would buy" : "Nothing for sale", 0);
		if (on)
			picked = pick;
		else if (pick >= 0 || g.selected != was)
		{
			change(s == 1);
			picked = -1;
			break;
		}
	}
	const Side& side = sides[barterSell ? 1 : 0];
	const int sel = grid.selected >= 0 && grid.selected < (int)side.where.size() ? grid.selected : -1;
	int have = 0, dealt = 0, price = 0;
	const Object* o = nullptr;
	if (sel >= 0)
	{
		const std::pair<int, int> at = side.where[sel];
		InventoryItem state;
		if (barterSell)
			state = w.inventory[at.second];
		else
		{
			const ContentItem e = merchantGood(at);
			state = InventoryItem{ lower(e.second), stockCount(e.first), false, e.condition, e.soul, e.charge };
		}
		have = state.count;
		dealt = inDeal(barterSell, at.first, at.second);
		price = barterPrice(barterRef, w.itemValue(state.id, state.soul), !barterSell);
		o = w.game.object(state.id);
		itemTip(o, &state);
	}
	// ---- the one chosen and its price, between them; the deal under that
	const float mx = xs[0] + gw + 24, mw = xs[1] - xs[0] - gw - 48;
	drawTipCard(mx, gy, mw, 350 - 54, o ? o->iconIx : -1);
	if (o)
	{
		B::plate(mx, gy + 304, mw, 46, 0.62f);
		B::text(mx + 14, gy + 316, 0.66f, B::kAsh, barterSell ? w.game.gmstLabel("ssell", "Sell") : w.game.gmstLabel("sbuy", "Buy"));
		B::text(mx + mw - 14, gy + 313, 0.8f, B::kGold, std::to_string(price) + " gold", 1);
	}
	const int balance = barterBalance();
	int goesIn = 0, goesOut = 0;
	for (auto& l : barterDeal)
		(l.sell ? goesOut : goesIn) += l.count;
	B::plate(24, 438, B::kW - 48, 48, 0.70f);
	uiRect(24, 438, B::kW - 48, 1, B::fade(B::kBronze, 0.8f));
	if (barterDeal.empty())
		B::text(B::kW / 2, 451, 0.70f, B::kAsh, "Put together what you buy and sell, then make one offer", 0);
	else
	{
		B::text(40, 451, 0.70f, B::kBone, "Buying " + std::to_string(goesIn) + ",  selling " + std::to_string(goesOut));
		B::text(B::kW - 40, 449, 0.8f, balance < 0 && gold < -balance ? C2D_Color32(240, 110, 90, 255) : B::kGold,
			(balance < 0 ? "You pay " : "You get ") + std::to_string(abs(balance)) + " gold", 1);
	}
	B::hints({ { B::CROSS, sel < 0 ? "" : dealt ? have > 1 ? "Change" : "Take out" : barterSell ? w.game.gmstLabel("ssell", "Sell") : w.game.gmstLabel("sbuy", "Buy") },
		{ B::TRIANGLE, barterDeal.empty() ? "" : w.game.gmst("soffer", "Offer") }, { B::SQUARE, barterDeal.empty() ? "" : "Clear" },
		{ B::CIRCLE, w.game.gmst("sdone", "Done") } });
	auto setDealt = [&](int n) {
		haggleOffer = -1;                         // (a new deal: the offer is its balance again, as OpenMW's)
		for (size_t k = 0; k < barterDeal.size(); k++)
			if (barterDeal[k].sell == barterSell && barterDeal[k].from == side.where[sel].first && barterDeal[k].index == side.where[sel].second)
			{
				if (n > 0)
					barterDeal[k].count = n;
				else
					barterDeal.erase(barterDeal.begin() + k);
				return;
			}
		if (n > 0)
			barterDeal.push_back({ barterSell, side.where[sel].first, side.where[sel].second, n });
	};
	if (barterCounting)
	{
		uiRestore(kept);
		if (sel < 0)
		{
			barterCounting = false;
			return;
		}
		const int low = dealt > 0 ? 0 : 1;         // (none takes one already in the deal out)
		const int answer = wideCount((barterSell ? w.game.gmstLabel("ssell", "Sell") : w.game.gmstLabel("sbuy", "Buy")) + " " + (o ? o->name.str() : ""),
			barterCount ? "Into the deal" : "Take out", barterCount, low, have, std::to_string(price * barterCount) + " gold");
		barterCountMax = have;
		if (answer == 1)
			setDealt(barterCount);
		if (answer >= 0)
		{
			barterCounting = false;
			playSound(-1, "Menu Click");
		}
		return;
	}
	if (barterOffering)
	{
		// the offer: the balance itself, or haggled from it
		uiRestore(kept);
		const int price0 = abs(balance);
		int offer = barterHaggled(price0);
		const int step = std::max(1, (int)(price0 * 0.05f));
		if (in.down & KEY_UP) offer += step - 10;       // (wideCount's own step for these is ten)
		if (in.down & KEY_DOWN) offer -= step - 10;
		const int answer = wideCount(balance < 0 ? "You offer to pay" : "You ask for", w.game.gmst("soffer", "Offer"), offer, 0,
			std::max(price0 * 2, price0 + 10), offer == price0 ? "Their price" : offer > price0 == balance < 0 ? "More generous than their price" : "They may refuse");
		haggleOffer = offer == price0 ? -1 : offer;
		if (answer == 1)
			barterOffer();
		if (answer >= 0)
			barterOffering = false;
		if (answer == 0)
			haggleOffer = -1;
		return;
	}
	if (picked >= 0 && picked == sel)
	{
		if (have > 1)
		{
			barterCounting = true;
			barterCount = dealt > 0 ? dealt : 1;
		}
		else
			setDealt(dealt > 0 ? 0 : 1);
		playSound(-1, "Menu Click");
	}
	else if ((in.down & KEY_X) && !barterDeal.empty())
	{
		barterOffering = true;
		haggleOffer = -1;
		playSound(-1, "Menu Click");
	}
	else if ((in.down & KEY_Y) && !barterDeal.empty())
	{
		barterDeal.clear();
		haggleOffer = -1;
		playSound(-1, "Menu Click");
	}
	else if (in.down & KEY_B)
	{
		barterRef = -1;
		barterDeal.clear();
		containerGrid[0] = containerGrid[1] = UiGrid();
		screen = SCR_DIALOGUE;
		playSound(-1, "Menu Click");
	}
}

// ---- rest and wait

void Session::drawWideRest()
{
	PlayerStats& s = w.stats;
	const UiInput& in = uiIn();
	const bool passing = restDone >= 0;
	uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, passing ? 0.82f : 0.6f));
	const float pw = 560, x = (B::kW - pw) / 2, y = 64, ph = 396, cx = B::kW / 2;
	uiRect(x, y, pw, ph, B::fade(B::kNight, 0.92f));
	uiFrame(x, y, pw, ph, "menu_thin_border", col::border);
	B::text(x + 30, y + 18, 1.05f, B::kBone, w.game.gmst(restSleep ? "srest" : "swait", restSleep ? "Rest" : "Wait"));
	B::text(x + pw - 30, y + 26, 0.66f, B::kAsh, dateText(), 1);
	const float cur[3] = { s.health, s.magicka, s.fatigue }, max[3] = { s.healthMax, s.magickaMax, s.fatigueMax };
	const u32 colors[3] = { col::health, col::magicka, col::fatigue };
	for (int i = 0; i < 3; i++)
	{
		const float by = y + 70 + i * 24;
		uiRect(x + 30, by, pw - 60, 18, B::fade(B::kNight, 0.9f));
		uiRect(x + 31, by + 1, (pw - 62) * (max[i] > 0 ? std::clamp(cur[i] / max[i], 0.0f, 1.0f) : 0.0f), 16, colors[i]);
		B::text(cx, by + 9 - uiLineHeight(0.54f) / 2, 0.54f, B::kBone, std::to_string((int)cur[i]) + " / " + std::to_string((int)max[i]), 0);
	}
	const float tx = x + 60, tw = pw - 120, ty = y + 244;
	auto bar = [&](float part, bool knob) {
		uiRect(tx, ty - 3, tw, 6, B::fade(B::kAsh, 0.3f));
		uiRect(tx, ty - 3, tw * part, 6, B::kGold);
		if (knob)
			uiDisc(tx + tw * part, ty, 10, B::kBone);
	};
	if (passing)
	{
		B::text(cx, ty - 50, 0.9f, B::kGold, std::string(restSleep ? "Resting" : "Waiting") + "  " + std::to_string(restDone) + " / " + std::to_string(restTotal), 0);
		bar(restTotal > 0 ? (float)restDone / restTotal : 1.0f, false);
		B::hints({ { B::CIRCLE, restSleep ? "Wake up" : "Stop" } });
		restPass(in.down & KEY_B);
		return;
	}
	const std::string ask = restSleep ? w.game.gmst("srestmenu1", "How many hours?")
		: w.stats.werewolf ? w.game.gmst("swerewolfrestmessage", "You cannot rest in werewolf form.")
		: w.game.gmst("srestillegal", "Resting here is illegal. You'll need to find a bed.");
	const std::vector<std::string> lines = uiWrap(ask, pw - 60, 0.7f);
	for (size_t i = 0; i < lines.size() && i < 2; i++)
		B::text(cx, y + 150 + i * uiLineHeight(0.7f), 0.7f, restSleep ? B::kAsh : C2D_Color32(240, 110, 90, 255), lines[i], 0);
	if (in.down & KEY_RIGHT) restHours++;
	if (in.down & KEY_LEFT) restHours--;
	if (in.down & KEY_UP) restHours += 6;
	if (in.down & KEY_DOWN) restHours -= 6;
	if (in.touching && in.touchY > ty - 30 && in.touchY < ty + 30 && in.touchX > tx - 20 && in.touchX < tx + tw + 20)
		restHours = 1 + (int)roundf(std::clamp((in.touchX - tx) / tw, 0.0f, 1.0f) * 23.0f);
	restHours = std::max(1, std::min(24, restHours));
	bar((restHours - 1) / 23.0f, true);
	B::text(cx, ty + 18, 0.86f, B::kGold, std::to_string(restHours) + " " + w.game.gmst("srestmenu2", "Hours"), 0);
	if (restSleep && s.levelProgress >= levelUpTotal())
		B::text(cx, ty + 50, 0.66f, B::kGold, "You will level up when you wake.", 0);
	const std::string go = w.game.gmst(restSleep ? "srest" : "swait", restSleep ? "Rest" : "Wait"), heal = w.game.gmst("suntilhealed", "Until Healed");
	const float by = y + ph - 62, bw = (pw - 80) / 2;
	const bool rest = B::choice(x + 30, by, bw, 42, go, "", false) || (in.down & KEY_A);
	const bool healed = restSleep && (B::choice(x + 50 + bw, by, bw, 42, heal, "", false) || (in.down & KEY_X));
	B::button(B::CROSS, x + 34, by + 21, 11);
	if (restSleep)
		B::button(B::TRIANGLE, x + 54 + bw, by + 21, 11);
	B::hints({ { B::CROSS, go }, { B::TRIANGLE, restSleep ? heal : "" }, { B::CIRCLE, w.game.gmst("scancel", "Cancel") } });
	if (rest || healed)
		startRest(healed ? restHoursToHeal() : restHours);
	else if (in.down & KEY_B)
		closeScreen();
}

// ---- the saves

void Session::drawWideSaves()
{
	const UiInput kept = uiIn();
	if (deletingSave || savingOver)
		uiBlock();
	const UiInput& in = uiIn();
	// Whose: every character's, or one's (L and R)
	const std::vector<std::string> people = saveCharacters(saveList);
	std::vector<std::string> names = { "All characters" };
	int at = 0;
	for (auto& p : people)
	{
		names.push_back(p);
		if (p == saveFilter.name)
			at = (int)names.size() - 1;
	}
	uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, 0.2f));
	const int to = people.size() > 1 && people.size() < 7 ? B::tabs(names, at) : B::tabs({ "Saves" }, 0);
	if (to >= 0 && to != at)
	{
		saveFilter.name = to ? names[to] : "";
		list = UiList();
	}
	const std::vector<int> shownAt = saveFiltered(saveFilter, saveList);
	const bool canSave = pendingMenus.empty() && !wantName && !playerDead;     // (not amid character creation; dead: load only)
	std::vector<B::Row> rows;
	if (canSave)
		rows.push_back({ "New save", "" });
	std::vector<SaveInfo> shown;
	for (int i : shownAt)
		shown.push_back(saveList[i]);
	for (size_t i = 0; i < shown.size(); i++)
	{
		std::string left, right;
		saveRow(shown, i, left, right);
		rows.push_back({ left, right });
	}
	const int pick = B::rows(list, 120, B::kTop + 4, B::kW - 240, B::kFoot - B::kTop - 12, 50, rows, true);
	if (rows.empty())
		B::text(B::kW / 2, 220, 0.8f, B::kAsh, "No saves yet", 0);
	const int sel = list.selected - (canSave ? 1 : 0), save = sel >= 0 && sel < (int)shownAt.size() ? shownAt[sel] : -1;
	const bool canDelete = save >= 0 && !saveList[save].bundled;
	// (over one of the player's own: not a starting point that came with the game, nor the autosave, the game's own)
	const bool canOver = canSave && canDelete && !saveList[save].autosave;
	B::hints({ { B::CROSS, rows.empty() ? "" : save < 0 ? "Save" : "Load" }, { B::SQUARE, canDelete ? w.game.gmstLabel("sdelete", "Delete") : "" },
		{ B::TRIANGLE, canOver ? "Save over" : "" }, { B::CIRCLE, w.game.gmst("sback", "Back") } });
	if (savingOver)
	{
		uiRestore(kept);
		const int answer = canOver ? wideConfirm("Save over " + saveList[save].title + "?", w.game.gmstLabel("syes", "Yes"),
			w.game.gmstLabel("sno", "No")) : 0;
		if (answer == 1 && makeSave(saveList[save].path))
			list.selected = canSave ? 1 : 0;      // (the save, now at the top of the player's own)
		if (answer >= 0)
			savingOver = false;
		return;
	}
	if (deletingSave)
	{
		uiRestore(kept);
		const int answer = canDelete ? wideConfirm(w.game.gmstLabel("sdelete", "Delete") + " " + saveList[save].title + "?",
			w.game.gmstLabel("syes", "Yes"), w.game.gmstLabel("sno", "No")) : 0;
		if (answer == 1)
			deleteSave(save);
		if (answer >= 0)
			deletingSave = false;
		return;
	}
	if ((in.down & KEY_Y) && canDelete)
		deletingSave = true;
	else if ((in.down & KEY_X) && canOver)
		savingOver = true;
	else if (pick >= 0 && canSave && pick == 0)
	{
		if (makeSave())
			list.selected = 1;
	}
	else if (pick >= 0 && save >= 0)
	{
		reloadPath = saveList[save].path;
		wantReload = true;
		closeScreen();
	}
	else if (in.down & KEY_B)
	{
		if (playerDead)
			openScreen(SCR_DEATH);         // (no way back into the game but a load)
		else
			closeScreen();
	}
}

// ---- alchemy

void Session::drawWideAlchemy()
{
	const UiInput& in = uiIn();
	B::heading(w.game.gmst("salchemy", "Alchemy"), "");
	float q[4];
	bestApparatus(w, q);
	s_alchemyWorld = &w;
	std::vector<std::string> ids;
	std::vector<UiGridItem> cells;
	for (auto& it : w.inventory)
		if (const Object* o = w.game.object(it.id))
			if (o->recType == REC_INGR)
			{
				const int used = (int)std::count(alchemySlots.begin(), alchemySlots.end(), it.id);
				if (it.count > used)
				{
					ids.push_back(it.id);
					cells.push_back({ o->iconIx, it.count - used, 0, o->name.str() });
				}
			}
	const float gy = 78, gh = B::kFoot - gy - 44, cell = 70;
	const int pick = B::grid(craftGrid, 24, gy, 6 * cell, gh, cell, cells, true);
	if (cells.empty())
		B::text(24 + 3 * cell, gy + 120, 0.8f, B::kAsh, "No ingredients", 0);
	const Object* chosen = craftGrid.selected >= 0 && craftGrid.selected < (int)ids.size() ? w.game.object(ids[craftGrid.selected]) : nullptr;
	if (chosen)
	{
		// its own effects, those the player knows
		itemTip(chosen, nullptr);
		std::string does = chosen->name.str() + ":";
		for (size_t i = 1; i < tip.size(); i++)
			if (tip[i].first.find(':') == std::string::npos)
				does += (does.back() == ':' ? " " : ", ") + tip[i].first;
		while (does.size() > 4 && uiTextWidth(does, 0.60f) > 6 * cell)
			does = does.substr(0, does.size() - 4) + "...";
		B::text(24, gy + gh + 10, 0.60f, B::kBone, does);
	}
	const float x = 480, pw = B::kW - 24 - x;
	auto head = [&](float hy, const std::string& t) { B::text(x, hy, 0.66f, B::kGold, t); };
	head(gy, w.game.gmstLabel("singredients", "Ingredients"));
	for (int k = 0; k < 4; k++)
	{
		const Object* o = k < (int)alchemySlots.size() ? w.game.object(alchemySlots[k]) : nullptr;
		const float sx = x + k * 82, sy = gy + 28;
		uiRect(sx, sy, 72, 72, C2D_Color32(30, 26, 21, 225));
		uiFrame(sx, sy, 72, 72, "menu_thin_border", col::border);
		if (o)
			uiIcon(o->iconIx, sx + 8, sy + 8, 56);
		if (o && uiHit(sx, sy, 72, 72))
		{
			alchemySlots.erase(alchemySlots.begin() + k);
			playSound(-1, "Menu Click");
			break;
		}
	}
	head(gy + 116, w.game.gmstLabel("sapparatus", "Apparatus"));
	for (int k = 0; k < 4; k++)
	{
		const Object* best = nullptr;
		for (auto& it : w.inventory)
			if (const Object* o = w.game.object(it.id))
				if (o->recType == REC_APPA && o->subtype == k && (!best || o->quality > best->quality))
					best = o;
		const float sx = x + k * 82, sy = gy + 142;
		uiRect(sx, sy, 52, 52, C2D_Color32(30, 26, 21, best ? 225 : 120));
		if (best)
			uiIcon(best->iconIx, sx + 4, sy + 4, 44);
		char ql[16];
		snprintf(ql, sizeof(ql), "%.1f", q[k]);
		B::text(sx + 26, sy + 54, 0.54f, B::kAsh, best ? ql : "-", 0);
	}
	head(gy + 226, w.game.gmstLabel("screatedeffects", "Created Effects"));
	B::plate(x, gy + 252, pw, B::kFoot - gy - 252, 0.6f);
	float y = gy + 262;
	size_t index = 0;
	for (auto& e : commonEffects(w, alchemySlots))
	{
		const bool seen = alchemyEffectKnown(index++);
		B::text(x + 14, y, 0.70f, seen ? B::kBone : B::kAsh, seen ? effectLabel(e.effect, e.skill, e.attribute) : "?");
		y += 24;
		if (y > B::kFoot - 24)
			break;
	}
	tip.clear();
	const bool ready = alchemySlots.size() >= 2;
	B::hints({ { B::CROSS, chosen && alchemySlots.size() < 4 ? "Add" : "" }, { B::SQUARE, alchemySlots.empty() ? "" : "Take back" },
		{ B::TRIANGLE, ready ? w.game.gmst("screate", "Create") : "" }, { B::CIRCLE, w.game.gmst("sclose", "Close") } });
	if (pick >= 0 && pick < (int)ids.size() && alchemySlots.size() < 4 && std::find(alchemySlots.begin(), alchemySlots.end(), ids[pick]) == alchemySlots.end())
	{
		alchemySlots.push_back(ids[pick]);
		playSound(-1, "Item Ingredient Up");
	}
	else if ((in.down & KEY_Y) && !alchemySlots.empty())
	{
		alchemySlots.pop_back();
		playSound(-1, "Menu Click");
	}
	else if ((in.down & KEY_X) && ready)
		brewPotion();
	else if (in.down & KEY_B)
	{
		playSound(-1, "Menu Click");
		alchemySlots.clear();
		screen = SCR_INVENTORY;
	}
}

// ---- a level gained

void Session::drawWideLevelUp(size_t need)
{
	const PlayerStats& s = w.stats;
	const UiInput& in = uiIn();
	const int next = s.level + 1;
	B::heading(w.game.gmst("slevelup", "Level Up"), w.game.gmst("slevel", "Level") + " " + std::to_string(next));
	auto words = w.game.levelUpText.find("level" + std::to_string(next));
	if (words == w.game.levelUpText.end())
		words = w.game.levelUpText.find("default");
	std::string text = w.game.gmst("slevelupmenu1", "You have ascended to Level ") + std::to_string(next) + ".";
	if (words != w.game.levelUpText.end())
		text += "\n" + words->second;
	float y = 80;
	auto art = w.game.art.levelup.find(lower(s.cls));
	if (art != w.game.art.levelup.end() && art->second.h > 0)
	{
		const float pw = 400, ph = art->second.h * pw / art->second.w;
		uiArt(art->second.file, art->second.w, art->second.h, 24, y, pw, ph);
		y += ph + 14;
	}
	for (auto& l : uiWrap(text, 400, 0.70f))
	{
		if (y > B::kFoot - 20)
			break;
		B::text(24, y, 0.70f, B::kBone, l);
		y += uiLineHeight(0.70f);
	}
	const float x = 470, lw = B::kW - 24 - x, rh = 46;
	B::text(x, 80, 0.70f, B::kGold, "Raise " + std::to_string(need) + " attributes:  " + std::to_string(levelPicks.size()) + " chosen");
	for (int i = 0; i < 8; i++)
	{
		const bool can = s.attributes[i] < 100, picked = std::find(levelPicks.begin(), levelPicks.end(), i) != levelPicks.end();
		const int m = attrMultiplier(i);
		const std::string note = picked ? std::to_string(s.attributes[i]) + " > " + std::to_string(std::min(100, s.attributes[i] + m)) : std::to_string(s.attributes[i]) + (m > 1 && can ? "   x" + std::to_string(m) : "");
		const float ry = 112 + i * rh;
		if (picked)
			uiRect(x, ry, lw, rh - 5, B::fade(B::kGold, 0.22f));
		if (B::choice(x, ry, lw, rh - 5, attrName(w, i), "", i == levelCursor, can))
			levelToggle = i, levelCursor = i;
		B::text(x + lw - 16, ry + (rh - 5 - uiLineHeight(0.8f)) / 2, 0.8f, picked ? B::kGold : can ? B::kBone : B::kAsh, note, 1);
	}
	B::hints({ { B::CROSS, "Choose" }, { B::TRIANGLE, levelPicks.size() == need ? w.game.gmst("sok", "OK") : "" } });
	if (in.down & KEY_DOWN)
		levelCursor = (levelCursor + 1) % 8;
	if (in.down & KEY_UP)
		levelCursor = (levelCursor + 7) % 8;
	if (in.down & KEY_A)
		levelToggle = levelCursor;
}
