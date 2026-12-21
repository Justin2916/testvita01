// The menus made for the Vita (960 x 544, over the world): Inventory, Magic, Map, Character and Journal as tabs of one
// screen, L and R between them, and the quick wheel. What a menu does is the 3DS windows' code (inventorywindow.cpp,
// spellwindow.cpp ...), which the PC test build still draws; this is how it looks and is held here
#include <algorithm>
#include <citro2d.h>
#include <cmath>

#include "components/debug/debuglog.hpp"
#include "mwbase/session.hpp"
#include "mwgui/brand.hpp"
#include "mwgui/inventoryhelpers.hpp"
#include "mwgui/windowmanagerimp.hpp"
#include "mwinput/bindings.hpp"
#include "platform/display.hpp"
#include "platform/pad.hpp"

namespace B = Brand;

// Which screens are drawn here, on the whole display, rather than in the 3DS's two places
bool Session::wideScreen() const
{
	if (!kOneScreen || wantName)
		return false;
	if (!messages.empty())
		return true;
	switch (screen)
	{
	case SCR_INVENTORY: case SCR_MAGIC: case SCR_MAP: case SCR_STATS: case SCR_JOURNAL: case SCR_GAMEMENU: case SCR_OPTIONS:
	case SCR_AUDIO: case SCR_DISPLAY: case SCR_LOOK: case SCR_CONTROLS: case SCR_DIALOGUE: case SCR_CONTAINER: case SCR_PERSUADE:
	case SCR_BARTER: case SCR_SPELLS: case SCR_TRAINING: case SCR_TRAVEL: case SCR_REPAIR: case SCR_RECHARGE: case SCR_REST: case SCR_SAVES:
	case SCR_BOOK: case SCR_ARREST: case SCR_LEVELUP: case SCR_ALCHEMY: case SCR_RACE: case SCR_BIRTH: case SCR_REVIEW:
	case SCR_CLASS_METHOD: case SCR_CLASS_LIST: case SCR_CLASS_QUIZ: case SCR_CLASS_RESULT: case SCR_CLASS_CREATE: case SCR_END:
	case SCR_DEATH: case SCR_CONSOLE: case SCR_SPELLMAKE: case SCR_ENCHANT:
		return true;
	default:
		return false;
	}
}

void Session::drawWide()
{
	g_ownHeading = true;
	if (!messages.empty())
		drawWideMessage();
	else
		switch (screen)
		{
		case SCR_GAMEMENU: drawWideGameMenu(); break;
		case SCR_OPTIONS: case SCR_AUDIO: case SCR_DISPLAY: case SCR_LOOK: case SCR_CONTROLS: drawWideOptions(); break;
		case SCR_DIALOGUE: drawDialogue(); break;
		case SCR_CONTAINER: drawWideContainer(); break;
		case SCR_INVENTORY: case SCR_MAGIC: case SCR_MAP: case SCR_STATS: case SCR_JOURNAL: drawWideTabs(); break;
		default: drawBottom(); break;             // (their windows draw themselves wide: services.cpp)
		}
	// what has just happened, over the foot in the middle (a menu's own answers: "Equipped", "You can't do that"). The world's
	// clock stands still in a menu, so they age by the display's
	notes.erase(std::remove_if(notes.begin(), notes.end(), [&](Note& n) { n.until -= frameDt; return n.until <= w.time; }), notes.end());
	float y = B::kFoot - 4;
	for (size_t k = wheelAssign.empty() ? notes.size() : 0; k-- > 0;)          // (not over the wheel: its lowest place is there)
	{
		const Note& n = notes[k];
		const float left = std::clamp((n.until - w.time) / 0.5f, 0.0f, 1.0f);
		const std::vector<std::string> lines = uiWrap(n.text, 560, 0.70f);
		const float lh = uiLineHeight(0.70f), h = lines.size() * lh + 12;
		float tw = 0.0f;
		for (auto& l : lines)
			tw = std::max(tw, uiTextWidth(l, 0.70f));
		y -= h + 4;
		uiRect(B::kW / 2 - tw / 2 - 18, y, tw + 36, h, B::fade(B::kNight, 0.94f * left));
		uiRect(B::kW / 2 - tw / 2 - 18, y, tw + 36, 1, B::fade(B::kBronze, left));
		for (size_t i = 0; i < lines.size(); i++)
			B::text(B::kW / 2, y + 6 + i * lh, 0.70f, B::fade(B::kBone, left), lines[i], 0);
	}
	tip.clear();
	topModal = TopModal();
	g_ownHeading = false;
}

// What is known of an item or a spell (the tooltip's lines, itemTip / spellTip) as a card: its picture, its name, the rest
void Session::drawTipCard(float x, float y, float cw, float ch, int icon)
{
	B::plate(x, y, cw, ch, 0.62f);
	uiRect(x, y, cw, 1, B::fade(B::kBronze, 0.8f));
	if (tip.empty())
		return;
	float tx = x + 16, ty = y + 14;
	if (icon >= 0)
	{
		uiRect(tx, ty, 72, 72, C2D_Color32(30, 26, 21, 225));
		uiIcon(icon, tx + 4, ty + 4, 64);
		tx += 86;
	}
	float ny = ty;
	for (auto& l : uiWrap(tip[0].first, x + cw - 12 - tx, 0.86f))
	{
		B::text(tx, ny, 0.86f, B::kBone, l);
		ny += uiLineHeight(0.86f);
	}
	ty = std::max(ny, ty + (icon >= 0 ? 72.0f : 0.0f)) + 12;
	const float lh = uiLineHeight(0.62f);
	for (size_t i = 1; i < tip.size(); i++)
		for (auto& l : uiWrap(tip[i].first, cw - 32, 0.62f))
		{
			if (ty + lh > y + ch - 6)
				return;
			B::text(x + 16, ty, 0.62f, tip[i].second == col::header ? B::kGold : tip[i].second == col::textDim ? B::kAsh : B::kBone, l);
			ty += lh;
		}
}

// A question over a menu: Cross, or Circle. 1: yes, 0: no, -1: not answered yet
int Session::wideConfirm(const std::string& question, const std::string& yes, const std::string& no)
{
	uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, 0.6f));
	std::vector<std::string> lines = uiWrap(question, 480, 0.8f);
	const float lh = uiLineHeight(0.8f), h = lines.size() * lh + 100, x = B::kW / 2 - 280, y = B::kH / 2 - h / 2;
	uiRect(x, y, 560, h, B::kNight);
	uiFrame(x, y, 560, h, "menu_thin_border", col::border);
	for (size_t i = 0; i < lines.size(); i++)
		B::text(B::kW / 2, y + 22 + i * lh, 0.8f, B::kBone, lines[i], 0);
	const float by = y + h - 54;
	const bool a = B::choice(x + 30, by, 240, 40, yes, "", false) || (uiIn().down & KEY_A);
	const bool b = B::choice(x + 290, by, 240, 40, no, "", false) || (uiIn().down & KEY_B);
	B::button(B::CROSS, x + 34, by + 20, 11);
	B::button(B::CIRCLE, x + 294, by + 20, 11);
	return a ? 1 : b ? 0 : -1;
}

// ---- the tabs

void Session::drawWideTabs()
{
	static const struct { Screen s; const char* key; const char* name; int menu; } kAll[5] = {
		{ SCR_INVENTORY, "sinventory", "Inventory", MENU_INVENTORY }, { SCR_MAGIC, "smagic", "Magic", MENU_MAGIC },
		{ SCR_MAP, "smap", "Map", MENU_MAP }, { SCR_STATS, "sstats", "Character", MENU_STATS }, { SCR_JOURNAL, "sjournal", "Journal", 0 } };
	std::vector<Screen> have;
	std::vector<std::string> names;
	int at = 0;
	for (auto& t : kAll)
	{
		// (what character creation hasn't given yet isn't there; a werewolf has no things and no magic)
		const bool is = t.s == screen;
		if (!is && ((t.menu && !(w.menusEnabled & t.menu)) || (t.s == SCR_JOURNAL && w.journal.empty())
			|| (w.stats.werewolf && (t.s == SCR_INVENTORY || t.s == SCR_MAGIC)) || (t.s == SCR_MAP && w.game.map.file.empty())))
			continue;
		if (is)
			at = (int)have.size();
		have.push_back(t.s);
		// ("sMagic" is the bar's "Magicka", "sStats" the 3DS button's)
		names.push_back(t.s == SCR_STATS || t.s == SCR_MAGIC ? std::string(t.name) : w.game.gmstLabel(t.key, t.name));
	}
	// (a question or the wheel over the menu: the menu under it neither moves nor hears)
	const UiInput kept = uiIn();
	const bool over = !wheelAssign.empty() || dropCounting || deletingSpell || mapNoteAsk || mapNoteMenu || magicTools;
	if (over)
		uiBlock();
	const int to = B::tabs(names, at);
	if (to >= 0 && to != at)
	{
		openScreen(have[to]);
		menuAbove = false;
		uiBlock();
	}
	switch (screen)
	{
	case SCR_INVENTORY: wideInventory(kept); break;
	case SCR_MAGIC: wideMagic(kept); break;
	case SCR_MAP: wideMap(kept); break;
	case SCR_STATS: wideStats(); break;
	case SCR_JOURNAL: wideJournal(); break;
	default: break;
	}
	if (!wheelAssign.empty())
	{
		uiRestore(kept);
		assignWheel();
	}
}

bool Session::searchAsked(std::string& q, const UiInput& in)
{
	const bool tapped = B::selectHint(q.empty() ? std::string("Search") : searchLabel(q));
	if (!tapped && !(in.down & KEY_SELECT))
		return false;
	wantText = TEXT_LISTSEARCH;
	playSound(-1, "Menu Click");
	return true;
}

void Session::wideInventory(const UiInput& kept)
{
	const UiInput& in = uiIn();
	std::vector<std::string> names;
	for (int t = 0; t < 5; t++)
		names.push_back(w.game.gmstLabel(kTabKeys[t], kTabs[t]));
	const int tab = B::filters(names, invTab, 24, B::kTop, 574, menuAbove);
	if (tab != invTab)
	{
		invTab = tab;
		grid = UiGrid();
		playSound(-1, "Menu Click");
	}
	std::vector<int> index;
	for (size_t i = 0; i < w.inventory.size(); i++)
		if (w.inventory[i].id != "gold_001" && inTab(w.game.object(w.inventory[i].id), invTab) && itemSearched(w.game.object(w.inventory[i].id), invSearch))
			index.push_back((int)i);
	sortListed(w.game, index, [&](int i) {
		const InventoryItem& it = w.inventory[i];
		return ItemListed{ w.game.object(it.id), it.equipped, it.condition, it.charge };
	});
	std::vector<UiGridItem> cells;
	gridShown.clear();
	for (int i : index)
	{
		const InventoryItem& it = w.inventory[i];
		cells.push_back(gridItem(w.game.object(it.id), it.id, it.count, it.equipped));
		gridShown.push_back(it.id);
	}
	const float gy = B::kTop + 44, gh = B::kFoot - gy;
	if (menuAbove && (in.down & (KEY_DOWN | KEY_A)))
	{
		menuAbove = false;
		uiConsume(KEY_DOWN | KEY_A);
	}
	bool above = false;
	const int pick = B::grid(grid, 24, gy, 574, gh, 71.75f, cells, !menuAbove, &above);
	if (above || cells.empty())
		menuAbove = true;
	if (cells.empty())
		B::text(24 + 287, gy + 120, 0.8f, B::kAsh, invSearch.empty() ? "Nothing" : "Nothing matches the search", 0);
	const int sel = grid.selected >= 0 && grid.selected < (int)index.size() ? index[grid.selected] : -1;
	const Object* o = sel >= 0 ? w.game.object(w.inventory[sel].id) : nullptr;
	itemTip(o, sel >= 0 ? &w.inventory[sel] : nullptr);

	// what is carried, and what can be
	const float dx = 622, dw = B::kW - 24 - dx, cardH = gh - 18;
	drawTipCard(dx, B::kTop, dw, cardH, o ? o->iconIx : -1);
	const float weight = w.encumbrance(), carry = w.game.gmstf("fencumbrancestrmult", 5.0f) * w.stats.attributes[ATTR_STRENGTH];
	const float by = B::kTop + cardH + 12;
	char load[48];
	snprintf(load, sizeof(load), "%d / %d", (int)ceilf(weight - 0.001f), (int)carry);
	B::text(dx, by, 0.64f, B::kAsh, w.game.gmstLabel("sweight", "Weight"));
	B::text(dx + dw, by, 0.64f, weight > carry ? C2D_Color32(240, 110, 90, 255) : B::kBone, load, 1);
	uiRect(dx, by + 24, dw, 6, B::fade(B::kAsh, 0.25f));
	uiRect(dx, by + 24, dw * std::clamp(weight / fmaxf(1.0f, carry), 0.0f, 1.0f), 6, weight > carry ? col::health : B::kBronze);
	const std::string gold = std::to_string(w.itemCount("gold_001")) + " " + w.game.gmstLabel("sgold", "Gold");
	const std::string first = sel >= 0 ? inventoryFirst(sel) : "";
	B::hints({ { B::CROSS, menuAbove ? "" : first }, { B::SQUARE, o ? w.game.gmst("sdrop", "Drop") + " (hold: Place)" : "" },
		{ B::TRIANGLE, sel < 0 ? "" : w.inventory[sel].soul.empty() ? "Quick wheel" : "Recharge" }, { B::CIRCLE, w.game.gmst("sclose", "Close") } }, gold);
	if (searchAsked(invSearch, in))
		return;

	if (dropCounting)
	{
		// how many of the stack: left and right one at a time, up and down ten
		uiRestore(kept);
		if (sel < 0)
		{
			dropCounting = false;
			return;
		}
		const int answer = wideCount(w.game.gmst("sdrop", "Drop") + " " + (o ? o->name.str() : ""), w.game.gmst("sdrop", "Drop"), dropCount, 1, w.inventory[sel].count, "");
		if (answer == 1)
			dropFromInventory(sel, dropCount);
		if (answer >= 0)
			dropCounting = false;
		return;
	}
	if (in.down & KEY_B)
		closeScreen();
	else if (pick >= 0 && pick < (int)index.size() && !first.empty())
		inventoryAct(first, index[pick]);
	else if ((in.down & KEY_Y) && o)
	{
		// (let go soon: Drop, as before; held: Place)
		invSquareHeld = 0.0f;
		invSquareId = w.inventory[sel].id;
	}
	else if (invSquareHeld >= 0.0f)
	{
		const bool same = o && w.inventory[sel].id == invSquareId;
		if (!same)
			invSquareHeld = -1.0f;
		else if (in.held & KEY_Y)
		{
			if ((invSquareHeld += in.dt) >= 0.35f)
			{
				invSquareHeld = -1.0f;
				if (!isBoundItem(w.inventory[sel].id))
				{
					placeStart(w.inventory[sel], 1);
					closeScreen();
					uiConsume(~0u);
					playSound(-1, "Menu Click");
				}
				else
					notify(w.game.gmst("sbarterdialog12", "You cannot drop summoned items!"));
			}
		}
		else
		{
			invSquareHeld = -1.0f;
			if (w.inventory[sel].count > 1)
			{
				dropCounting = true;
				dropCount = w.inventory[sel].count;
				playSound(-1, "Menu Click");
			}
			else
				dropFromInventory(sel, 1);
		}
	}
	else if ((in.down & KEY_X) && o)
	{
		if (!w.inventory[sel].soul.empty())
			inventoryAct("Recharge", sel);
		else
			wheelStartAssign("inv:" + w.inventory[sel].id, o->name.str());
	}
}

void Session::wideMagic(const UiInput& kept)
{
	const UiInput& in = uiIn();
	static const char* kSchool[6] = { "Alteration", "Conjuration", "Destruction", "Illusion", "Mysticism", "Restoration" };
	static const char* kSchoolKey[6] = { "sschoolalteration", "sschoolconjuration", "sschooldestruction", "sschoolillusion",
		"sschoolmysticism", "sschoolrestoration" };
	std::vector<std::string> names = { "All" };
	for (int i = 0; i < 6; i++)
		names.push_back(w.game.gmstLabel(kSchoolKey[i], kSchool[i]));
	names.push_back("Most used");                 // (7: what was cast, the most first)
	const int tab = B::filters(names, magicTab, 24, B::kTop, B::kW - 48, menuAbove);
	if (tab != magicTab)
	{
		magicTab = tab;
		list = UiList();
		playSound(-1, "Menu Click");
	}
	// (the tab, then the search: in the name or in any of its effects' names)
	auto castsOf = [&](const std::string& id) {
		auto c = w.stats.castCounts.find(id);
		return c != w.stats.castCounts.end() ? c->second : 0;
	};
	auto shown = [&](const SpellDef& sp, const std::string& id, const std::string& name) {
		if (magicTab == 7 ? castsOf(id) <= 0 : magicTab != 0 && spellSchool(sp) != magicTab - 1)
			return false;
		if (magicSearch.empty() || searchHit(magicSearch, name))
			return true;
		for (auto& e : sp.effects)
		{
			auto me = w.game.magicEffects.find(e.effect);
			if (me != w.game.magicEffects.end() && searchHit(magicSearch, me->second.name))
				return true;
		}
		return false;
	};
	struct Order { std::string name; int cost, chance, casts; bool item; };
	std::vector<Order> order;
	auto icon = [&](const SpellDef& sp) {
		auto me = sp.effects.empty() ? w.game.magicEffects.end() : w.game.magicEffects.find(sp.effects[0].effect);
		return me != w.game.magicEffects.end() ? me->second.iconIx : -1;
	};
	std::vector<std::string> ids;
	std::vector<B::Row> rows;
	for (auto& id : knownSpells())
	{
		const SpellDef& sp = w.game.spells[id];
		if (!shown(sp, id, sp.name))
			continue;
		const int chance = castChance(sp);
		ids.push_back(id);
		rows.push_back({ sp.name, sp.type == 5 ? "Power" : std::to_string(sp.cost) + " magicka,  " + std::to_string(chance) + "%",
			icon(sp), id == w.stats.selectedSpell });
		order.push_back({ lower(sp.name), sp.type == 5 ? 0 : sp.cost, chance, castsOf(id), false });
	}
	for (auto& it : w.inventory)
		if (const SpellDef* en = w.enchantmentOf(it))
			if (en->type == ENCH_USE || en->type == ENCH_ONCE)
			{
				const std::string id = "item:" + it.id;
				const Object* o = w.game.object(it.id);
				if (!o || !shown(*en, id, o->name.str()) || std::find(ids.begin(), ids.end(), id) != ids.end())
					continue;
				ids.push_back(id);
				rows.push_back({ o->name.str(), en->type == ENCH_ONCE ? "Scroll" : std::to_string((int)w.chargeOf(it)) + " / " + std::to_string(en->charge),
					icon(*en), id == w.stats.selectedSpell });
				order.push_back({ lower(o->name.str()), en->cost, -1, castsOf(id), true });     // (things: after the spells by chance and by name)
			}
	// The order chosen (Select: Sort by); Most used is always the most cast first. Ties keep the order they came in
	{
		const int by = magicTab == 7 ? 3 : magicSort;
		std::vector<int> k(ids.size());
		for (size_t i = 0; i < k.size(); i++)
			k[i] = (int)i;
		std::stable_sort(k.begin(), k.end(), [&](int a, int b) {
			const Order &x = order[a], &y = order[b];
			if (by == 1 && x.cost != y.cost) return x.cost < y.cost;
			if (by == 2 && x.chance != y.chance) return x.chance > y.chance;
			if (by == 3 && x.casts != y.casts) return x.casts > y.casts;
			if (by == 0 && x.item != y.item) return y.item;
			return by == 0 || by == 3 ? x.name < y.name : false;
		});
		std::vector<std::string> ids2;
		std::vector<B::Row> rows2;
		for (int i : k)
			ids2.push_back(ids[i]), rows2.push_back(rows[i]);
		ids.swap(ids2);
		rows.swap(rows2);
	}
	const float gy = B::kTop + 44, gh = B::kFoot - gy;
	if (menuAbove && (in.down & (KEY_DOWN | KEY_A)))
	{
		menuAbove = false;
		uiConsume(KEY_DOWN | KEY_A);
	}
	bool above = false;
	const int pick = B::rows(list, 24, gy, 540, gh, 46, rows, !menuAbove, &above);
	if (above || rows.empty())
		menuAbove = true;
	if (rows.empty())
		B::text(294, gy + 120, 0.8f, B::kAsh, !magicSearch.empty() ? "Nothing matches the search" : magicTab == 7 ? "Nothing cast yet"
			: magicTab ? "No spells of this school" : "You know no spells", 0);
	magicShown = (int)rows.size();
	magicIcons = 0;
	for (auto& r : rows)
		magicIcons += r.icon >= 0;
	const int sel = list.selected >= 0 && list.selected < (int)ids.size() ? list.selected : -1;
	const bool item = sel >= 0 && ids[sel].compare(0, 5, "item:") == 0;
	const Object* io = item ? w.game.object(ids[sel].substr(5)) : nullptr;
	if (io)
	{
		const InventoryItem* ii = nullptr;
		for (auto& x : w.inventory)
			if (x.id == ids[sel].substr(5))
				ii = &x;
		itemTip(io, ii);
	}
	else if (sel >= 0)
		spellTip(w.game.spells[ids[sel]]);
	drawTipCard(590, gy, B::kW - 24 - 590, gh, sel < 0 ? -1 : io ? io->iconIx : rows[sel].icon);
	char mana[48];
	snprintf(mana, sizeof(mana), "%s %d / %d", w.game.gmstLabel("smagic", "Magicka").c_str(), (int)w.stats.magicka, (int)w.stats.magickaMax);
	B::hints({ { B::CROSS, sel >= 0 && !menuAbove ? "Ready" : "" }, { B::SQUARE, sel >= 0 && !item ? w.game.gmstLabel("sdelete", "Delete") : "" },
		{ B::TRIANGLE, sel >= 0 ? "Quick wheel" : "" }, { B::CIRCLE, w.game.gmst("sclose", "Close") } }, mana);
	static const char* const kSorts[4] = { "Name", "Cost", "Chance", "Most used" };
	const bool toolsTapped = B::selectHint(magicSearch.empty() ? std::string("Search / Sort") : searchLabel(magicSearch));
	if (magicTools)
	{
		// Select's panel: Search (the keyboard), Sort by (left and right), Clear search
		uiRestore(kept);
		const UiInput& pin = uiIn();
		uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, 0.6f));
		const float pw = 420, ph = 220, px = B::kW / 2 - pw / 2, py = B::kH / 2 - ph / 2;
		uiRect(px, py, pw, ph, B::kNight);
		uiFrame(px, py, pw, ph, "menu_thin_border", col::border);
		B::text(B::kW / 2, py + 14, 0.8f, B::kGold, "Magic", 0);
		const std::string labels[3] = { magicSearch.empty() ? std::string("Search...") : searchLabel(magicSearch),
			std::string("Sort by: < ") + kSorts[magicSort] + " >", magicSearch.empty() ? std::string("") : std::string("Clear search") };
		const int count = magicSearch.empty() ? 2 : 3;
		magicToolsAt = std::max(0, std::min(magicToolsAt, count - 1));
		if (pin.down & KEY_DOWN) magicToolsAt = std::min(count - 1, magicToolsAt + 1);
		if (pin.down & KEY_UP) magicToolsAt = std::max(0, magicToolsAt - 1);
		int chosen = -1;
		for (int k = 0; k < count; k++)
			if (B::choice(px + 30, py + 56 + k * 50, pw - 60, 40, labels[k], "", k == magicToolsAt))
				chosen = k, magicToolsAt = k;
		if (pin.down & KEY_A)
			chosen = magicToolsAt;
		const int turn = magicToolsAt == 1 ? ((pin.down & KEY_RIGHT) ? 1 : (pin.down & KEY_LEFT) ? -1 : chosen == 1 ? 1 : 0) : 0;
		if (turn)
		{
			magicSort = (magicSort + turn + 4) % 4;
			list = UiList();
			playSound(-1, "Menu Click");
		}
		if (chosen == 0)
		{
			magicTools = false;
			wantText = TEXT_LISTSEARCH;
			playSound(-1, "Menu Click");
		}
		else if (chosen == 2)
		{
			magicSearch.clear();
			list = UiList();
			magicTools = false;
			playSound(-1, "Menu Click");
		}
		if (pin.down & (KEY_B | KEY_SELECT))
		{
			magicTools = false;
			playSound(-1, "Menu Click");
		}
		return;
	}
	if ((in.down & KEY_SELECT) || toolsTapped)
	{
		magicTools = true;
		magicToolsAt = 0;
		playSound(-1, "Menu Click");
		return;
	}
	if (deletingSpell)
	{
		uiRestore(kept);
		if (sel < 0 || item)
		{
			deletingSpell = false;
			return;
		}
		std::string q = w.game.gmst("squestiondeletespell", "Delete %s?");
		const size_t at = q.find("%s");
		if (at != std::string::npos)
			q.replace(at, 2, w.game.spells[ids[sel]].name);
		const int answer = wideConfirm(q, w.game.gmstLabel("syes", "Yes"), w.game.gmstLabel("sno", "No"));
		if (answer == 1)
			deleteSpell(ids[sel]);
		if (answer >= 0)
			deletingSpell = false;
		return;
	}
	if (in.down & KEY_B)
		closeScreen();
	else if (pick >= 0)
	{
		w.stats.selectedSpell = ids[pick];
		notify((io ? io->name.str() : w.game.spells[ids[pick]].name) + " is ready.");
		playSound(-1, "Menu Click");
	}
	else if ((in.down & KEY_Y) && sel >= 0 && !item)
	{
		if (inherentSpell(ids[sel]))
			notify(w.game.gmst("sdeletespellerror", "You cannot delete this spell."));
		else
			deletingSpell = true;
	}
	else if ((in.down & KEY_X) && sel >= 0)
		wheelStartAssign("magic:" + ids[sel], rows[sel].text);
}

void Session::wideMap(const UiInput& kept)
{
	const UiInput& in = uiIn();
	static const int kSteps = 5;
	static const float kZooms[kSteps] = { 1.0f, 1.5f, 2.0f, 3.0f, 4.0f };
	const bool outside = w.current >= 0 && !w.cells[w.current].interior;
	const int zoomWas = mapZoomIdx;
	if ((in.down & KEY_Y) && mapZoomIdx > 0)
		mapZoomIdx--;
	if ((in.down & KEY_X) && mapZoomIdx < kSteps - 1)
		mapZoomIdx++;
	// (the cross goes back to the view's middle as the view moves: the stick, the D-pad, a zoom or a finger panning)
	bool recentre = mapZoomIdx != zoomWas || !mapViewSet;
	const float x = 24, y = B::kTop - 4, vw = B::kW - 48, vh = B::kFoot - y, zoom = kZooms[mapZoomIdx] * (mapLocal ? 1.0f : 1.5f);
	// The stick at the map's edge: the view goes no farther, so the cross does (back toward the middle first as the
	// stick turns round, then the view again). Off the middle, in screen pixels
	float offX = mapCrossFree && mapCrossEdge ? mapCrossSX - (x + vw / 2) : 0.0f;
	float offY = mapCrossFree && mapCrossEdge ? mapCrossSY - (y + vh / 2) : 0.0f;
	float wantCX = mapCX, wantCY = mapCY, edgeUnit = 0.0f;
	bool sticking = false;
	if (mapViewSet && !mapNoteMenu && !mapNoteAsk)
	{
		const float unit = mapLocal ? std::min(vw, vh) / 256.0f * zoom : zoom;
		// (as fast as the stick is pushed; the D-pad all the way)
		float sx, sy;
		const PadStick ls = padLeftStick();
		stickAxes(ls.dx, ls.dy, stickZone(), sx, sy);
		if (in.held & KEY_DLEFT) sx = -1.0f;
		if (in.held & KEY_DRIGHT) sx = 1.0f;
		if (in.held & KEY_DUP) sy = 1.0f;
		if (in.held & KEY_DDOWN) sy = -1.0f;
		float mx = sx * 520.0f * frameDt, my = -sy * 520.0f * frameDt;
		sticking = sx != 0.0f || sy != 0.0f;
		auto back = [](float& off, float& move) {
			if (off * move < 0.0f)
			{
				const float r = fminf(fabsf(move), fabsf(off)), dir = move > 0.0f ? 1.0f : -1.0f;
				off += dir * r;
				move -= dir * r;
			}
		};
		back(offX, mx);
		back(offY, my);
		mapCX += mx / unit;
		mapCY += my / unit;
		wantCX = mapCX, wantCY = mapCY, edgeUnit = unit;
		// (a cross a finger put somewhere goes back to the middle as the stick moves the view)
		recentre |= sticking && ((mapCrossFree && !mapCrossEdge) || mapCrossHidden);
		if (in.touching && in.touchY > y && in.touchY < y + vh)
		{
			mapCX -= in.dragDX / unit;
			mapCY -= in.dragDY / unit;
			recentre |= in.dragDX != 0 || in.dragDY != 0;
		}
	}
	if (recentre)
		mapCrossFree = mapCrossHidden = mapCrossEdge = false, offX = offY = 0.0f;
	else if (sticking && mapCrossEdge)
	{
		mapCrossSX = x + vw / 2 + offX;      // (where the turn back left it, before the view moves)
		mapCrossSY = y + vh / 2 + offY;
	}
	mapCrossUi = true;
	drawMapView(x, y, vw, vh, zoom, true, mapLocal);
	mapCrossUi = false;
	if (sticking && edgeUnit > 0.0f)
	{
		// what the view couldn't take (it stops at the map's edge) moves the cross, kept inside the view
		offX = fmaxf(-vw / 2 + 12, fminf(vw / 2 - 12, offX + (wantCX - mapCX) * edgeUnit));
		offY = fmaxf(-vh / 2 + 12, fminf(vh / 2 - 12, offY + (wantCY - mapCY) * edgeUnit));
		const bool off = fabsf(offX) >= 0.5f || fabsf(offY) >= 0.5f;
		mapCrossEdge = mapCrossFree = off;
		mapCrossHidden = mapCrossHidden && !off;
		mapCrossSX = x + vw / 2 + offX;
		mapCrossSY = y + vh / 2 + offY;
	}
	const std::string here = w.game.cellLabel(w.cellName());
	B::plate(x + 1, y + 1, uiTextWidth(here, 0.8f) + 32, 38, 0.75f);
	B::text(x + 16, y + 8, 0.8f, B::kBone, here);
	int& pinned = mapLocal ? mapDoorTip : mapPlaceTip;
	const int note = pinned >= kMapNoteId && pinned - kMapNoteId < (int)w.mapNotes.size() ? pinned - kMapNoteId : -1;
	const bool notesOn = w.game.tribunal();
	if (!mapCrossHidden && !in.touching)
	{
		// the cross: the marker under it shows its name, and Select writes a note there. The view's middle, or where a
		// finger tapped; gone while a finger pans the map (bright over a marker)
		const float cx = mapCrossFree ? mapCrossSX : x + vw / 2, cy = mapCrossFree ? mapCrossSY : y + vh / 2;
		for (int k = 0; k < 2; k++)
		{
			const u32 c = k ? (pinned >= 0 ? B::kBone : B::kGold) : B::fade(B::kNight, 0.8f);
			const float o = k ? 0.0f : 1.0f;
			uiRect(cx - 12 - o, cy - 1 - o, 9 + 2 * o, 2 + 2 * o, c);
			uiRect(cx + 3 - o, cy - 1 - o, 9 + 2 * o, 2 + 2 * o, c);
			uiRect(cx - 1 - o, cy - 12 - o, 2 + 2 * o, 9 + 2 * o, c);
			uiRect(cx - 1 - o, cy + 3 - o, 2 + 2 * o, 9 + 2 * o, c);
		}
	}
	B::hints({ { B::CROSS, (mapLocal ? w.game.gmstLabel("sworld", "World") : w.game.gmstLabel("slocal", "Local")) + " " + w.game.gmstLabel("smap", "Map") },
		{ B::SQUARE, mapZoomIdx > 0 ? "Zoom out" : "" }, { B::TRIANGLE, mapZoomIdx < kSteps - 1 ? "Zoom in" : "" },
		{ B::CIRCLE, w.game.gmst("sclose", "Close") } }, notesOn ? (note >= 0 ? "Select: edit or delete the note" : "Select: write a note at the cross") : dateText());
	if (mapNoteMenu)
	{
		// a note under the cross: write more in it (the keyboard opens on its words), take it away, or neither
		uiRestore(kept);
		if (note < 0)
		{
			mapNoteMenu = false;
			return;
		}
		uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, 0.6f));
		std::vector<std::string> lines = uiWrap("\"" + w.mapNotes[note].text + "\"", 600, 0.8f);
		if (lines.size() > 4)
			lines.resize(4), lines[3] += "...";
		const float lh = uiLineHeight(0.8f), h = lines.size() * lh + 100, bx = B::kW / 2 - 340, by0 = B::kH / 2 - h / 2;
		uiRect(bx, by0, 680, h, B::kNight);
		uiFrame(bx, by0, 680, h, "menu_thin_border", col::border);
		for (size_t i = 0; i < lines.size(); i++)
			B::text(B::kW / 2, by0 + 22 + i * lh, 0.8f, B::kBone, lines[i], 0);
		const float by = by0 + h - 54;
		const bool edit = B::choice(bx + 20, by, 200, 40, "Edit", "", false) || (uiIn().down & KEY_A);
		const bool del = B::choice(bx + 240, by, 200, 40, w.game.gmstLabel("sdelete", "Delete"), "", false) || (uiIn().down & KEY_Y);
		const bool cancel = B::choice(bx + 460, by, 200, 40, w.game.gmstLabel("scancel", "Cancel"), "", false) || (uiIn().down & KEY_B);
		B::button(B::CROSS, bx + 24, by + 20, 11);
		B::button(B::SQUARE, bx + 244, by + 20, 11);
		B::button(B::CIRCLE, bx + 464, by + 20, 11);
		if (edit)
		{
			mapNoteEdit = note;
			wantText = TEXT_MAPNOTE;
		}
		else if (del)
			mapNoteAsk = true;
		if (edit || del || cancel)
		{
			mapNoteMenu = false;
			playSound(-1, "Menu Click");
		}
		return;
	}
	if (mapNoteAsk)
	{
		uiRestore(kept);
		const int answer = note < 0 ? 0 : wideConfirm(w.game.gmst("sdeletenote", "Delete Note?"), w.game.gmst("syes", "Yes"), w.game.gmst("sno", "No"));
		if (answer == 1)
		{
			w.mapNotes.erase(w.mapNotes.begin() + note);
			pinned = -1;
		}
		if (answer >= 0)
			mapNoteAsk = false;
		return;
	}
	if (in.down & KEY_B)
		closeScreen();
	else if (in.down & KEY_A)
	{
		playSound(-1, "Menu Click");
		mapLocal = !mapLocal;
		if (outside)
			mapLocalOutdoors = mapLocal;
		mapDoorTip = mapPlaceTip = -1;
		mapViewSet = false;
	}
	else if (notesOn && (in.down & KEY_SELECT))
	{
		if (note >= 0)
			mapNoteMenu = true;
		else if (mapViewSet)
		{
			// (the cross as a place in the world)
			if (mapCrossWorldOk)
			{
				mapNoteAt[0] = mapCrossWorld[0];
				mapNoteAt[1] = mapCrossWorld[1];
				mapNoteCell = mapLocal && !outside ? lower(w.cells[w.current].name.str()) : std::string();
			}
			else if (mapLocal)
			{
				const bool ready = localMapCell == (outside ? -2 : w.current);
				mapNoteAt[0] = ready ? localMin[0] + mapCX / 256.0f * localSize : w.player.feet[0];
				mapNoteAt[1] = ready ? localMin[1] + localSize - mapCY / 256.0f * localSize : w.player.feet[1];
				mapNoteCell = outside ? std::string() : lower(w.cells[w.current].name.str());
			}
			else
			{
				const MapDef& m = w.game.map;
				mapNoteAt[0] = m.originX + mapCX * m.unitsPerPixel;
				mapNoteAt[1] = m.originY + (m.height - mapCY) * m.unitsPerPixel;
				mapNoteCell.clear();
			}
			mapNoteEdit = -1;
			wantText = TEXT_MAPNOTE;
		}
	}
}

// review: at the end of character creation, where Cross goes on
void Session::wideStats(bool review)
{
	const UiInput& in = uiIn();
	const PlayerStats& s = w.stats;
	const GameData& g = w.game;
	const float y0 = B::kTop, h = B::kFoot - y0, row = 21.8f, small = 0.62f;
	const ClassDef* c = w.playerClass();
	auto head = [&](float x, float y, float cw, const std::string& t) {
		B::text(x, y, 0.72f, B::kGold, t);
		uiRect(x, y + 24, cw, 1, B::fade(B::kBronze, 0.8f));
	};
	// ---- who one is
	const float x1 = 24, w1 = 288;
	B::plate(x1, y0, w1, h, 0.55f);
	float x = x1 + 16, y = y0 + 10;
	const float cw1 = w1 - 32;
	std::string race, cls = c ? c->name : "", sign;
	for (auto& r : g.races)
		if (lower(r.id) == lower(s.race))
			race = r.name;
	if (const BirthDef* b = w.birthsign())
		sign = b->name;
	B::text(x, y, 1.0f, B::kBone, s.name);
	y += uiLineHeight(1.0f);
	B::text(x, y, small, B::kAsh, race + " " + cls);
	y += 20;
	B::text(x, y, small, B::kAsh, sign);
	y += 26;
	const int total = levelUpTotal();
	B::text(x, y, small, B::kGold, g.gmstLabel("slevel", "Level") + " " + std::to_string(s.level));
	B::text(x + cw1, y, small, s.levelProgress >= total ? B::kGold : B::kAsh, std::to_string(s.levelProgress) + " / " + std::to_string(total), 1);
	uiRect(x, y + 21, cw1, 5, B::fade(B::kAsh, 0.25f));
	uiRect(x, y + 21, cw1 * (total > 0 ? std::clamp((float)s.levelProgress / total, 0.0f, 1.0f) : 0.0f), 5, B::kBronze);
	y += 36;
	const float cur[3] = { s.health, s.magicka, s.fatigue }, mx[3] = { s.healthMax, s.magickaMax, s.fatigueMax };
	const u32 colors[3] = { col::health, col::magicka, col::fatigue };
	for (int i = 0; i < 3; i++)
	{
		uiRect(x, y, cw1, 17, B::fade(B::kNight, 0.8f));
		uiRect(x + 1, y + 1, (cw1 - 2) * (mx[i] > 0 ? std::clamp(cur[i] / mx[i], 0.0f, 1.0f) : 0.0f), 15, colors[i]);
		B::text(x + cw1 / 2, y, 0.54f, B::kBone, std::to_string((int)cur[i]) + " / " + std::to_string((int)mx[i]), 0);
		y += 21;
	}
	y += 8;
	for (int i = 0; i < 8; i++)
	{
		// (what the next level would give it, when that is more than one)
		const int mult = std::min(attrMultiplier(i), 100 - std::min(100, s.attrCreation[i] + s.attrBonus[i]));
		B::text(x, y, small, B::kBone, attrName(w, i));
		if (mult > 1)
			B::text(x + cw1 - 44, y, 0.54f, B::kGold, "x" + std::to_string(mult), 1);
		B::text(x + cw1, y, small, B::kBone, std::to_string(s.attributes[i]), 1);
		y += 20;
	}
	// ---- what one can
	auto skills = [&](float sx, float sy, float cw, const std::string& title, auto wanted) {
		head(sx, sy, cw, title);
		sy += 30;
		for (int k = 0; k < 27; k++)
			if (wanted(k))
			{
				B::text(sx, sy, small, B::kBone, skillName(w, k));
				B::text(sx + cw, sy, small, B::kBone, std::to_string(s.skills[k]), 1);
				const float p = s.skills[k] < 100 ? std::clamp(s.skillProgress[k] / fmaxf(0.001f, skillNeed(k)), 0.0f, 1.0f) : 1.0f;
				uiRect(sx, sy + 18.5f, cw, 2, B::fade(B::kAsh, 0.20f));
				uiRect(sx, sy + 18.5f, cw * p, 2, B::kBronze);
				sy += row;
			}
		return sy;
	};
	auto has = [](const int* a, int k) { for (int i = 0; i < 5; i++) if (a[i] == k) return true; return false; };
	const float x2 = 328, w2 = 296, x3 = 640, w3 = B::kW - 24 - 640;
	B::plate(x2, y0, w2, h, 0.55f);
	B::plate(x3, y0, w3, h, 0.55f);
	if (c)
	{
		const float ny = skills(x2 + 16, y0 + 10, w2 - 32, g.gmstLabel("sskillclassmajor", "Major Skills"), [&](int k) { return has(c->major, k); });
		skills(x2 + 16, ny + 14, w2 - 32, g.gmstLabel("sskillclassminor", "Minor Skills"), [&](int k) { return has(c->minor, k); });
	}
	if (!statsBonusShown)
		skills(x3 + 16, y0 + 10, w3 - 32, g.gmstLabel("sskillclassmisc", "Misc Skills"),
			[&](int k) { return !c || (!has(c->major, k) && !has(c->minor, k)); });
	else
	{
		// ---- whom one belongs to
		head(x3 + 16, y0 + 10, w3 - 32, "Factions");
		// (as many as fit above Reputation and Bounty, scrolled by Up / Down, the right stick or a drag: fourteen of them ran
		// down over the two and off the panel)
		const float rowH = 44.0f, listTop = y0 + 42, listBottom = y0 + h - 64;
		const int fit = std::max(1, (int)((listBottom - listTop) / rowH)), count = (int)w.pcRank.size();
		const int most = std::max(0, count - fit);
		if (in.down & KEY_DOWN)
			statsFactionTop += 1.0f;
		if (in.down & KEY_UP)
			statsFactionTop -= 1.0f;
		statsFactionTop += uiStickScroll() / rowH;
		if (in.touching && uiHit(x3, y0, w3, h))
			statsFactionTop -= in.dragDY / rowH;
		statsFactionTop = std::clamp(statsFactionTop, 0.0f, (float)most);
		const int first = (int)(statsFactionTop + 0.5f);
		float fy = listTop;
		int k = -1;
		for (auto& f : w.pcRank)
		{
			if (++k < first || k >= first + fit)
				continue;
			B::text(x3 + 16, fy, small, B::kBone, g.factionName(f.first));
			std::string r = w.pcExpelled.count(f.first) ? "Expelled" : g.rankName(f.first, f.second);
			auto rep = w.pcFacRep.find(f.first);
			if (rep != w.pcFacRep.end() && rep->second)
				r += ", reputation " + std::to_string(rep->second);
			B::text(x3 + 16, fy + 18, 0.54f, B::kAsh, r);
			fy += 44;
		}
		if (w.pcRank.empty())
			B::text(x3 + 16, fy, small, B::kAsh, "None yet");
		if (first > 0)
			B::text(x3 + w3 - 16, y0 + 10, 0.54f, B::kGold, "more above", 1);
		if (first + fit < count)
			B::text(x3 + w3 - 16, listBottom - 6, 0.54f, B::kGold, "more below", 1);
		B::text(x3 + 16, y0 + h - 56, small, B::kBone, g.gmstLabel("sreputation", "Reputation"));
		B::text(x3 + w3 - 16, y0 + h - 56, small, B::kBone, std::to_string(w.pcReputation), 1);
		B::text(x3 + 16, y0 + h - 32, small, B::kBone, g.gmstLabel("sbounty", "Bounty"));
		B::text(x3 + w3 - 16, y0 + h - 32, small, w.bounty > 0 ? C2D_Color32(240, 110, 90, 255) : B::kBone, std::to_string(w.bounty), 1);
	}
	if (review)
	{
		B::hints({ { B::CROSS, g.gmst("sok", "OK") } });
		statsBonusShown = false;
		return;
	}
	B::hints({ { B::TRIANGLE, statsBonusShown ? g.gmstLabel("sskillclassmisc", "Misc Skills") : "Factions" }, { B::CIRCLE, g.gmst("sclose", "Close") } }, dateText());
	if ((in.down & KEY_X) || uiHit(x3, y0, w3, h))
	{
		statsBonusShown = !statsBonusShown;
		playSound(-1, "Menu Click");
	}
	else if (in.down & KEY_B)
		closeScreen();
}

// ---- the quick wheel: eight places round the middle. Held open in play the world waits, a stick points at one and letting go
// uses it; from the inventory or the magic menu it is where a thing is put

static const int kSlots = PlayerStats::kQuickSlots;

// The slot a stick points at (0 at the top, then clockwise), or -1: resting
static int slotAt(float x, float y)
{
	if (x * x + y * y < 0.30f)
		return -1;
	const float turn = atan2f(x, y) / 6.2831853f;
	return (int)floorf(turn * kSlots + 0.5f + kSlots) % kSlots;
}

static int slotPointed()
{
	float x, y;
	const PadStick l = padLeftStick(), r = padRightStick();
	stickAxes(l.dx, l.dy, stickZone(), x, y);
	const int at = slotAt(x, y);
	if (at >= 0)
		return at;
	stickAxes(r.dx, r.dy, stickZone(), x, y);
	return slotAt(x, y);
}

// What a slot holds: its picture and name
std::string Session::wheelName(int k, int* icon)
{
	const std::string& q = w.stats.quickKeys[k];
	*icon = -1;
	if (q.empty())
		return "";
	const bool magic = q.compare(0, 6, "magic:") == 0;
	std::string id = magic ? q.substr(6) : q.compare(0, 4, "inv:") == 0 ? q.substr(4) : q;
	if (id.compare(0, 5, "item:") == 0)
		id = id.substr(5);
	else if (magic)
	{
		auto sp = w.game.spells.find(id);
		if (sp == w.game.spells.end())
			return id;
		if (!sp->second.effects.empty())
		{
			auto me = w.game.magicEffects.find(sp->second.effects[0].effect);
			if (me != w.game.magicEffects.end())
				*icon = me->second.iconIx;
		}
		return sp->second.name;
	}
	const Object* o = w.game.object(id);
	if (o)
		*icon = o->iconIx;
	return o ? o->name.str() : id;
}

// Returns the slot touched, or -1
int Session::drawWheel(int at, const std::string& title)
{
	const float cx = B::kW / 2, cy = B::kH / 2 + 8, r = 152, disc = 42;
	uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, 0.55f));
	// the ring behind, and the wedge pointed at
	uiRing(cx, cy, r - disc - 14, r + disc + 14, B::fade(B::kNight, 0.72f));
	uiRing(cx, cy, r + disc + 13, r + disc + 15, B::fade(B::kBronze, 0.9f));
	uiRing(cx, cy, r - disc - 15, r - disc - 13, B::fade(B::kBronze, 0.9f));
	int touched = -1;
	for (int k = 0; k < kSlots; k++)
	{
		const float a = k * 6.2831853f / kSlots, x = cx + sinf(a) * r, y = cy - cosf(a) * r;
		const bool on = k == at;
		const float d = on ? disc + 6 : disc;
		int icon = -1;
		const std::string name = wheelName(k, &icon);
		uiDisc(x, y, d, on ? C2D_Color32(96, 66, 30, 255) : C2D_Color32(34, 29, 23, name.empty() ? 190 : 245));
		uiRing(x, y, d - (on ? 4 : 2), d, on ? B::kGold : B::fade(B::kBronze, name.empty() ? 0.45f : 0.95f));
		const float size = d * 1.24f;
		if (icon >= 0)
			uiIcon(icon, x - size / 2, y - size / 2, size);
		else if (!name.empty())
			B::text(x, y - uiLineHeight(0.6f) / 2, 0.6f, B::kBone, name.substr(0, 6), 0);
		if (uiHit(x - d, y - d, d * 2, d * 2))
			touched = k;
	}
	// the middle: what is pointed at
	std::string middle = title;
	if (at >= 0)
	{
		int icon;
		middle = wheelName(at, &icon);
		if (middle.empty())
			middle = title.empty() ? "Empty" : title;
	}
	std::vector<std::string> lines = uiWrap(middle, 190, 0.72f);
	const float lh = uiLineHeight(0.72f);
	for (size_t i = 0; i < lines.size() && i < 4; i++)
		B::text(cx, cy - lines.size() * lh / 2 + i * lh, 0.72f, at >= 0 ? B::kBone : B::kAsh, lines[i], 0);
	return touched;
}

// In play: open while its button is down. Returns true while it is (the rest of the player's input waits)
bool Session::updateWheel(const PlayerInput& in, bool menu)
{
	if (!wheelOpen)
	{
		if (!in.wheel || wheelWaits || menu || playerDead || !w.controlsEnabled)
		{
			wheelWaits = wheelWaits && in.wheel;
			return false;
		}
		wheelOpen = true;
		wheelSel = -1;
		playSound(-1, "Menu Click");
	}
	// (the one pointed at stays when the stick springs back: the thumb leaves the stick as the button is let go)
	const int at = slotPointed();
	if (at >= 0 && at != wheelSel)
		wheelSel = at;
	if (in.wheel && wheelTouched < 0 && !playerDead)
		return true;
	const int use = wheelTouched >= 0 ? wheelTouched : wheelSel;
	wheelOpen = false;
	wheelTouched = -1;
	wheelWaits = in.wheel;                    // (chosen by touch: the button still down doesn't open it again)
	if (use >= 0 && !w.stats.quickKeys[use].empty() && !playerDead && !werewolfRefused())
		useQuickKey(use);
	return true;
}

void Session::drawPlayWheel()
{
	if (!wheelOpen)
		return;
	bool any = false;
	for (auto& q : w.stats.quickKeys)
		any = any || !q.empty();
	const int touched = drawWheel(wheelSel, any ? "Point with a stick, let go to use" : "Fill the wheel from your inventory or magic, with Triangle");
	if (touched >= 0)
		wheelTouched = touched;
}

void Session::wheelStartAssign(const std::string& entry, const std::string& name)
{
	wheelAssign = entry;
	wheelAssignName = name;
	// (where it lies already, else the first empty place)
	wheelSel = -1;
	for (int k = kSlots - 1; k >= 0; k--)
		if (w.stats.quickKeys[k].empty())
			wheelSel = k;
	for (int k = 0; k < kSlots; k++)
		if (w.stats.quickKeys[k] == entry)
			wheelSel = k;
	if (wheelSel < 0)
		wheelSel = 0;
	playSound(-1, "Menu Click");
}

void Session::assignWheel()
{
	const UiInput& in = uiIn();
	const int at = slotPointed();
	if (at >= 0)
		wheelSel = at;
	if (in.down & (KEY_DRIGHT | KEY_DDOWN))
		wheelSel = (wheelSel + 1) % kSlots;
	if (in.down & (KEY_DLEFT | KEY_DUP))
		wheelSel = (wheelSel + kSlots - 1) % kSlots;
	const int touched = drawWheel(wheelSel, wheelAssignName);
	uiRect(0, 0, B::kW, 62, B::kNight);
	uiRect(0, B::kH - 46, B::kW, 46, B::kNight);
	B::text(B::kW / 2, 18, 0.86f, B::kBone, "Where should " + wheelAssignName + " go?", 0);
	const bool full = !w.stats.quickKeys[wheelSel].empty();
	B::hints({ { B::CROSS, "Put it here" }, { B::SQUARE, full ? "Empty this place" : "" }, { B::CIRCLE, w.game.gmst("scancel", "Cancel") } });
	if (touched >= 0)
		wheelSel = touched;
	if ((in.down & KEY_A) || touched >= 0)
	{
		// (one place each: it moves)
		for (auto& q : w.stats.quickKeys)
			if (q == wheelAssign)
				q.clear();
		w.stats.quickKeys[wheelSel] = wheelAssign;
		wheelAssign.clear();
		playSound(-1, "Menu Click");
	}
	else if (in.down & KEY_Y)
		w.stats.quickKeys[wheelSel].clear();
	else if (in.down & KEY_B)
		wheelAssign.clear();
}
