#include <algorithm>
// The enchanting screen: at an enchanter, or by the player's own hand
#include <cmath>
#include "mwgui/brand.hpp"
#include "platform/pad.hpp"
#include <functional>

#include "mwgui/windowmanagerimp.hpp"
#include "mwbase/session.hpp"
#include "mwmechanics/enchantinghelpers.hpp"

void Session::openEnchanting(int enchanter)
{
	enchanterRef = enchanter;
	makeEffects.clear();
	makeSel = -1;
	makeName.clear();
	makeNameItem.clear();
	enchantItem = enchantGem = -1;
	enchantType = -1;
	enchantPick = makePane = 0;
	list2 = UiList();
	std::vector<int> items, gems;
	enchantChoices(items, gems);
	if (!items.empty())
		enchantItem = items[0];
	if (!gems.empty())
		enchantGem = gems[0];
	screen = SCR_ENCHANT;
}

// The new item's name starts as the chosen item's own name, again whenever another item is chosen (OpenMW's
// EnchantingDialog::setItem); a name typed in is kept while the item stays
void Session::syncEnchantName()
{
	const std::string id = enchantItem >= 0 && enchantItem < (int)w.inventory.size() ? w.inventory[enchantItem].id : "";
	if (id == makeNameItem)
		return;
	const Object* o = id.empty() ? nullptr : w.game.object(id);
	makeName = o ? o->name : "";
	makeNameItem = id;
}

// A slot as Morrowind's window has one: a framed box with the chosen thing's picture in it (empty: what goes there), its
// caption, name and a note beside it; a tap anywhere on it is the slot's
static bool craftSlot(float x, float y, float w, int icon, const std::string& caption, const std::string& name,
	const std::string& note)
{
	uiFrame(x, y, 36, 36);
	if (icon < 0 || !uiIcon(icon, x + 2, y + 2, 32.0f))
		uiTextCentered(x + 18, y + 13, 0.3f, col::textDim, "?");
	uiText(x + 40, y + 1, 0.32f, col::textDim, caption);
	uiText(x + 40, y + 12, 0.4f, col::text, name);
	if (!note.empty())
		uiText(x + 40, y + 25, 0.3f, col::textDim, note);
	return uiHit(x, y, w, 36);
}

// What each cast type does, under its button (the button alone named it and left the player guessing)
static const char* kCastHelp[4] = { "Used up when cast", "Casts on whoever it strikes", "Cast at will from its charge",
	"Always on while worn" };

void Session::drawEnchanting()
{
	int gold = w.itemCount("gold_001");
	header(w.game.gmst("senchanting", "Enchanting"), "Gold " + std::to_string(gold));
	std::vector<int> items, gems;
	enchantChoices(items, gems);
	auto indexIn = [](const std::vector<int>& v, int x) {
		for (size_t k = 0; k < v.size(); k++)
			if (v[k] == x)
				return (int)k;
		return -1;
	};
	if (indexIn(items, enchantItem) < 0)
		enchantItem = items.empty() ? -1 : items[0];
	if (indexIn(gems, enchantGem) < 0)
		enchantGem = gems.empty() ? -1 : gems[0];
	if (wideScreen())
	{
		drawWideEnchanting(items, gems);
		return;
	}
	int noFocus = -1;
	// Choosing the item or the soul gem: the candidates' pictures in a grid, as the inventory shows them
	if (enchantPick)
	{
		const std::vector<int>& from = enchantPick == 1 ? items : gems;
		uiText(6, 24, 0.4f, col::textDim, enchantPick == 1 ? "Choose the item to enchant" : "Choose a filled soul gem");
		std::vector<UiGridItem> cells;
		for (int i : from)
		{
			const Object* o = w.game.object(w.inventory[i].id);
			std::string label = o ? o->name.str() : w.inventory[i].id;
			if (enchantPick == 2)
				for (auto& a : w.game.actors)
					if (lower(a.id) == w.inventory[i].soul)
						label = a.name + " (" + std::to_string(w.soulValue(w.inventory[i])) + ")";
			cells.push_back({ o ? o->iconIx : -1, w.inventory[i].count, 0, label });
		}
		int pick = uiItemGrid(craftGrid, 4, 40, 312, 140, cells);
		if (craftGrid.selected >= 0 && craftGrid.selected < (int)cells.size())
			uiTextCentered(160, 186, 0.4f, col::text, cells[craftGrid.selected].label);
		if (pick >= 0 && pick < (int)from.size())
		{
			(enchantPick == 1 ? enchantItem : enchantGem) = from[pick];
			enchantPick = 0;
			playSound(-1, "Menu Click");
		}
		else if (buttonRow({ w.game.gmst("sback", "Back") }, noFocus) == 0 || (uiIn().down & KEY_B))
		{
			enchantPick = 0;
			playSound(-1, "Menu Click");
		}
		return;
	}
	const Object* item = enchantItem >= 0 ? w.game.object(w.inventory[enchantItem].id) : nullptr;
	int soul = enchantGem >= 0 ? w.soulValue(w.inventory[enchantGem]) : 0;
	int types = castTypesFor(item);
	if (enchantType < 0 || !(types & (1 << enchantType)))
		for (int t = 0; t < 4; t++)
			if (types & (1 << t))
			{
				enchantType = t;
				break;
			}
	syncEnchantName();
	// The item and the soul gem, each in its slot with its picture: a tap chooses another from a grid
	if (craftSlot(4, 24, 154, item ? item->iconIx : -1, "Item", item ? makeName : "Nothing to enchant",
			items.size() > 1 ? "Tap to choose another" : "") && !items.empty())
	{
		enchantPick = 1;
		craftGrid = UiGrid();
		craftGrid.selected = std::max(0, indexIn(items, enchantItem));
		playSound(-1, "Menu Click");
	}
	const Object* gem = enchantGem >= 0 ? w.game.object(w.inventory[enchantGem].id) : nullptr;
	std::string soulName = "No filled soul gem";
	if (enchantGem >= 0)
	{
		soulName = w.game.gmstLabel("ssoulgem", "Soul");
		for (auto& a : w.game.actors)
			if (lower(a.id) == w.inventory[enchantGem].soul)
				soulName = a.name;
	}
	if (craftSlot(162, 24, 154, gem ? gem->iconIx : -1, w.game.gmstLabel("ssoulgem", "Soul"), soulName,
			enchantGem >= 0 ? "Soul " + std::to_string(soul) : "") && !gems.empty())
	{
		enchantPick = 2;
		craftGrid = UiGrid();
		craftGrid.selected = std::max(0, indexIn(gems, enchantGem));
		playSound(-1, "Menu Click");
	}
	static const char* kCastKeys[4] = { "sitemcastonce", "sitemcastwhenstrikes", "sitemcastwhenused", "sitemcastconstant" };
	if (uiButton(4, 64, 154, 18, enchantType >= 0 ? w.game.gmstLabel(kCastKeys[enchantType], kCastNames[enchantType]) : "-") && types)
	{
		for (int k = 1; k <= 4; k++)
			if (types & (1 << ((enchantType + k) % 4)))
			{
				enchantType = (enchantType + k) % 4;
				break;
			}
		// Constant effects are on the wearer; strikes land on who's hit
		for (auto& e : makeEffects)
			e.range = enchantType == 3 ? 0 : enchantType == 1 && e.range == 0 ? 1 : e.range;
	}
	if (enchantType >= 0)
		uiText(6, 84, 0.3f, col::textDim, kCastHelp[enchantType]);
	// Ranges this cast type allows: constant self only, on strike touch / target
	int ranges = enchantType == 3 ? 1 : enchantType == 1 ? 6 : 7;
	std::vector<SpellEffect> known = knownEffects(), usable;
	std::vector<std::string> rows;
	std::vector<int> icons;
	for (auto& e : known)
	{
		SpellEffect n = newEffect(e, ranges);
		int f = effectFlags(e.effect);
		bool ok = (n.range == 0 && (f & 0x40) && (ranges & 1)) || (n.range == 1 && (ranges & 2)) || (n.range == 2 && (ranges & 4));
		if (!ok)
			continue;
		usable.push_back(n);
		rows.push_back(effectLabel(e.effect, e.skill, e.attribute));
		auto me = w.game.magicEffects.find(e.effect);
		icons.push_back(me != w.game.magicEffects.end() ? me->second.iconIx : -1);
	}
	// (while the right column asks which skill or attribute, that list alone takes the D-pad, A and a tap)
	bool asking = makePick != 0;
	int pick = uiList(list2, 4, 98, 130, 106, rows, 0.4f, !asking, nullptr, &icons);
	if (!asking && pick >= 0 && pick < (int)usable.size() && makeEffects.size() < 4)
	{
		makeEffects.push_back(usable[pick]);
		makeSel = makeEffects.size() - 1;
		askEffectTarget();
		playSound(-1, "Menu Click");
	}
	effectEditor(makeEffects, makeSel, ranges, 92, 3, ENCH_ONCE + enchantType == ENCH_CONSTANT);
	// The numbers OpenMW's window shows: points against what the soul holds, the cast cost, the charge, the price or chance
	EnchantCalc c = enchantCalc();
	char line[64];
	snprintf(line, sizeof(line), "Enchantment %.0f / %.0f", c.points, c.capacity);
	uiText(164, 63, 0.34f, c.points > c.capacity ? col::health : col::textDim, line);
	snprintf(line, sizeof(line), "Cast %d", enchantType == 3 ? 0 : (int)enchantCastCost(c.points));
	uiText(270, 63, 0.34f, col::textDim, line);
	snprintf(line, sizeof(line), "Charge %d", soul);
	uiText(164, 75, 0.34f, col::textDim, line);
	if (enchanterRef >= 0)
		snprintf(line, sizeof(line), "Price %d", c.price);
	else
		snprintf(line, sizeof(line), "Chance %d%%", std::max(0, (int)c.chance));
	uiText(240, 75, 0.34f, col::textDim, line);
	// (the new item's name is in its slot: the first button renames it, no longer a second copy of it)
	// (at an enchanter it is bought, as OpenMW's Buy; by the player's own hand, made)
	std::string make = enchanterRef >= 0 ? w.game.gmst("sbuy", "Buy") + " (" + std::to_string(c.price) + ")" : "Enchant";
	int b = buttonRow({ w.game.gmst("srename", "Rename"), make, w.game.gmst("sclose", "Close") }, noFocus);
	if (b == 0)
	{
		playSound(-1, "Menu Click");
		wantText = TEXT_MAKENAME;
	}
	else if (b == 1)
		enchantConfirm();
	else if (b == 2 || (uiIn().down & KEY_B))
	{
		playSound(-1, "Menu Click");
		makeEffects.clear();
		makeSel = -1;
		makeName.clear();
		makeNameItem.clear();
		screen = enchanterRef >= 0 ? SCR_DIALOGUE : SCR_INVENTORY;
	}
}

// The Vita's: the item, the soul and the way it is cast along the top (up from the lists), then the effects as spellmaking's
void Session::drawWideEnchanting(const std::vector<int>& items, const std::vector<int>& gems)
{
	namespace B = Brand;
	const UiInput first = uiIn();
	const bool asking = makePick != 0, choosing = enchantPick != 0;
	const Object* item = enchantItem >= 0 ? w.game.object(w.inventory[enchantItem].id) : nullptr;
	const Object* gem = enchantGem >= 0 ? w.game.object(w.inventory[enchantGem].id) : nullptr;
	const int soul = enchantGem >= 0 ? w.soulValue(w.inventory[enchantGem]) : 0, types = castTypesFor(item);
	auto settle = [&] {
		// Constant effects are on the wearer; strikes land on who's hit
		for (auto& e : makeEffects)
			e.range = enchantType == 3 ? 0 : enchantType == 1 && e.range == 0 ? 1 : e.range;
	};
	if (enchantType < 0 || !(types & (1 << enchantType)))
		for (int t = 0; t < 4; t++)
			if (types & (1 << t))
			{
				enchantType = t;
				settle();
				break;
			}
	syncEnchantName();
	const EnchantCalc c = enchantCalc();
	B::heading(item ? makeName : w.game.gmst("senchanting", "Enchanting"), enchanterRef >= 0 ? "Price " + std::to_string(c.price) + "    Gold " + std::to_string(w.itemCount("gold_001"))
		: "Chance " + std::to_string(std::max(0, (int)c.chance)) + "%");
	if (choosing)
		uiBlock();
	// ---- the three along the top
	auto soulName = [&](const InventoryItem& it) {
		for (auto& a : w.game.actors)
			if (lower(a.id) == it.soul)
				return a.name.str();
		return it.soul;
	};
	static const char* kCastKeys[4] = { "sitemcastonce", "sitemcastwhenstrikes", "sitemcastwhenused", "sitemcastconstant" };
	const std::string caption[3] = { "Item", w.game.gmstLabel("ssoulgem", "Soul"), "Cast" };
	const std::string name[3] = { item ? item->name.str() : "Nothing to enchant", enchantGem >= 0 ? soulName(w.inventory[enchantGem]) + ", " + std::to_string(soul) : "No filled soul gem",
		enchantType >= 0 ? w.game.gmstLabel(kCastKeys[enchantType], kCastNames[enchantType]) : "-" };
	const std::string help[3] = { items.size() > 1 ? "Cross chooses another" : "", gems.size() > 1 ? "Cross chooses another" : "", enchantType >= 0 ? kCastHelp[enchantType] : "" };
	const int icons[3] = { item ? item->iconIx : -1, gem ? gem->iconIx : -1, -1 };
	const bool onSlots = makePane == 3 && !asking && !choosing;
	if (onSlots)
	{
		if (uiIn().down & KEY_RIGHT) makeSlot = std::min(2, makeSlot + 1);
		if (uiIn().down & KEY_LEFT) makeSlot = std::max(0, makeSlot - 1);
	}
	int open = -1;
	for (int k = 0; k < 3; k++)
	{
		const float x = 24 + k * 306, y = 70, bw = 300;
		const bool on = makePane == 3 && makeSlot == k;
		uiRect(x, y, bw, 62, on ? B::fade(B::kBronze, 0.50f) : B::fade(B::kNight, 0.66f));
		uiRect(x, y + 61, bw, 1, on ? B::kGold : B::fade(B::kBronze, 0.7f));
		float tx = x + 12;
		if (k < 2)
		{
			uiRect(x + 4, y + 4, 54, 54, C2D_Color32(30, 26, 21, 225));
			uiIcon(icons[k], x + 7, y + 7, 48);
			tx = x + 68;
		}
		std::string n = name[k];
		while (n.size() > 4 && uiTextWidth(n, 0.68f) > x + bw - 8 - tx)
			n = n.substr(0, n.size() - 4) + "...";
		B::text(tx, y + 3, 0.54f, B::kAsh, caption[k]);
		B::text(tx, y + 20, 0.68f, B::kBone, n);
		B::text(tx, y + 42, 0.52f, B::kAsh, help[k]);
		if (uiHit(x, y, bw, 62) && !asking && !choosing)
			open = k, makePane = 3, makeSlot = k;
	}
	if (onSlots && (uiIn().down & KEY_A))
		open = makeSlot;
	if (onSlots && (uiIn().down & KEY_DOWN))
		makePane = 0;
	char line[128];
	snprintf(line, sizeof(line), "Enchantment %.0f of %.0f", c.points, c.capacity);
	B::text(24, 138, 0.64f, c.points > c.capacity ? C2D_Color32(240, 110, 90, 255) : B::kBone, line);
	snprintf(line, sizeof(line), "Cast cost %d     Charge %d", enchantType == 3 ? 0 : (int)enchantCastCost(c.points), soul);
	B::text(B::kW - 24, 138, 0.64f, B::kBone, line, 1);
	// Ranges this cast type allows: constant self only, on strike touch / target
	const int ranges = enchantType == 3 ? 1 : enchantType == 1 ? 6 : 7;
	std::vector<SpellEffect> usable;
	for (auto& e : knownEffects())
	{
		const SpellEffect n = newEffect(e, ranges);
		const int f = effectFlags(e.effect);
		if ((n.range == 0 && (f & 0x40) && (ranges & 1)) || (n.range == 1 && (f & 0x80) && (ranges & 2)) || (n.range == 2 && (f & 0x100) && (ranges & 4)))
			usable.push_back(e);
	}
	bool above = false;
	const int was = makePane;
	if (makePane == 3 && !asking)
		uiConsume(KEY_A | KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT);
	wideEffects(usable, 4, ranges, 168, ENCH_ONCE + enchantType == ENCH_CONSTANT, !choosing, &above);
	if (above)
		makePane = 3;
	const std::string make = enchanterRef >= 0 ? w.game.gmst("sbuy", "Buy") : "Enchant";
	B::hints({ { B::CROSS, makePane == 3 ? "Choose" : makePane == 0 ? "Add" : makePane == 1 ? "Change" : "" }, { B::SQUARE, makePane == 1 || makePane == 2 ? "Remove" : "" },
		{ B::TRIANGLE, makeEffects.empty() ? "" : make }, { B::CIRCLE, makePane == 2 ? w.game.gmst("sback", "Back") : w.game.gmst("sclose", "Close") } },
		makePane == 2 ? "Hold R: ten at a time" : "Select: name it");
	if (choosing)
	{
		// ---- the candidates, as the inventory shows them
		uiRestore(first);
		const std::vector<int>& from = enchantPick == 1 ? items : gems;
		uiRect(0, 0, B::kW, B::kH, B::fade(B::kNight, 0.66f));
		const float bw = 600, bh = 410, x = (B::kW - bw) / 2, y = 50;
		uiRect(x, y, bw, bh, B::kNight);
		uiFrame(x, y, bw, bh, "menu_thin_border", col::border);
		B::text(B::kW / 2, y + 14, 0.86f, B::kBone, enchantPick == 1 ? "Choose the item to enchant" : "Choose a filled soul gem", 0);
		std::vector<UiGridItem> cells;
		std::vector<std::string> names;
		for (int i : from)
		{
			const InventoryItem& it = w.inventory[i];
			const Object* o = w.game.object(it.id);
			cells.push_back({ o ? o->iconIx : -1, it.count, 0, o ? o->name.str() : it.id });
			names.push_back(enchantPick == 2 ? soulName(it) + ", " + std::to_string(w.soulValue(it)) : o ? o->name.str() : it.id);
		}
		const int pick = B::grid(craftGrid, x + 20, y + 54, 560, 300, 70, cells, true);
		if (craftGrid.selected >= 0 && craftGrid.selected < (int)names.size())
			B::text(B::kW / 2, y + 368, 0.76f, B::kGold, names[craftGrid.selected], 0);
		B::hints({ { B::CROSS, "Choose" }, { B::CIRCLE, w.game.gmst("sback", "Back") } });
		if (pick >= 0 && pick < (int)from.size())
			(enchantPick == 1 ? enchantItem : enchantGem) = from[pick];
		if (pick >= 0 || (uiIn().down & KEY_B))
		{
			enchantPick = 0;
			playSound(-1, "Menu Click");
		}
		return;
	}
	if (asking)
		return;
	if (open == 2 && types)
	{
		for (int k = 1; k <= 4; k++)
			if (types & (1 << ((enchantType + k) % 4)))
			{
				enchantType = (enchantType + k) % 4;
				break;
			}
		settle();
		playSound(-1, "Menu Click");
	}
	else if ((open == 0 && !items.empty()) || (open == 1 && !gems.empty()))
	{
		enchantPick = open + 1;
		craftGrid = UiGrid();
		const std::vector<int>& from = open == 0 ? items : gems;
		for (size_t k = 0; k < from.size(); k++)
			if (from[k] == (open == 0 ? enchantItem : enchantGem))
				craftGrid.selected = (int)k;
		playSound(-1, "Menu Click");
	}
	else if (first.down & KEY_SELECT)
		wantText = TEXT_MAKENAME;
	else if ((first.down & KEY_X) && !makeEffects.empty())
		enchantConfirm();
	else if ((first.down & KEY_B) && was == 2)
		makePane = 1;
	else if (first.down & KEY_B)
	{
		playSound(-1, "Menu Click");
		makeEffects.clear();
		makeSel = -1;
		makePane = 0;
		makeName.clear();
		makeNameItem.clear();
		screen = enchanterRef >= 0 ? SCR_DIALOGUE : SCR_INVENTORY;
	}
}
