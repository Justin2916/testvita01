// Items: books, containers, the inventory, the magic menu
#include <cmath>
#include "platform/pad.hpp"
#include <cstdio>
#include <cstring>
#include "mwgui/windowmanagerimp.hpp"
#include "mwbase/session.hpp"
#include "mwphysics/physicssystem.hpp"
#include "mwinput/bindings.hpp"
#include "components/debug/debuglog.hpp"

namespace B = Brand;

// How a quick key is set from Inventory / Magic: the D-pad moves the selection there, so a button is held with it. Y,
// which an Old 3DS has (no ZL there); ZL still does it on a New 3DS (Session::assignQuickKey)
const char* kQuickHint = "Hold Y + D-pad: set quick key";

// What one does first with an item (equip, read, drink, use), as its button says it; "" for what is only carried
std::string Session::inventoryFirst(int sel)
{
	const InventoryItem& it = w.inventory[sel];
	const Object* o = w.game.object(it.id);
	if (!o)
		return "";
	if (o->recType == REC_BOOK)
		return "Read";
	if (!o->effects.empty() && (o->recType == REC_ALCH || o->recType == REC_INGR))
		return o->recType == REC_ALCH ? "Drink" : "Eat";
	if (o->recType == REC_APPA || o->recType == REC_REPA || !it.soul.empty())
		return w.game.gmstLabel("suse", "Use");
	if (o->recType == REC_WEAP || o->recType == REC_ARMO || o->recType == REC_CLOT || o->recType == REC_LIGH || o->recType == REC_LOCK
		|| o->recType == REC_PROB)
		return it.equipped ? w.game.gmstLabel("sunequip", "Unequip") : w.game.gmstLabel("sequip", "Equip");
	return "";
}

void Session::inventoryAct(const std::string& what, int sel)
{
	const Object* o = w.game.object(w.inventory[sel].id);
	const std::string useLabel = w.game.gmstLabel("suse", "Use");
	if (what == "Drink" || what == "Eat")
		consume(w.inventory[sel].id);
	else if (what == "Recharge")
	{
		rechargeGem = w.inventory[sel].soul;
		list2 = UiList();
		screen = SCR_RECHARGE;
		playSound(-1, "Menu Click");
	}
	else if (what == useLabel && o->recType == REC_REPA)
	{
		openRepair(-1, sel);
		playSound(-1, "Menu Click");
	}
	else if (what == useLabel && !w.inventory[sel].soul.empty())
	{
		openEnchanting(-1);
		playSound(-1, "Menu Click");
	}
	else if (what == useLabel)
	{
		alchemySlots.clear();
		list2 = UiList();
		screen = SCR_ALCHEMY;
		playSound(-1, "Menu Click");
	}
	else if (what == "Read")
	{
		if (readRefused())
			return;
		std::string id = w.inventory[sel].id;
		// its script holds PCSkipEquip 1: not read, only OnPCEquip set for the script to act (OpenMW's useItem: the
		// sealed Hlaalu treasury papers, Bloodmoon's Sovngarde book)
		if (float* skip = w.itemScriptLocal(id, "pcskipequip"); skip && *skip == 1.0f)
		{
			w.setItemScriptLocal(id, "onpcequip", 1.0f);
			return;
		}
		bookItemsGrid = grid;
		openScreen(SCR_BOOK);
		bookFromItems = true;
		bookItem = id;
		playSound(-1, o->scroll ? "scroll" : "Book Open");
	}
	else
	{
		if (w.inventory[sel].equipped)
		{
			w.inventory[sel].equipped = false;
			playSound(-1, "Item Misc Up");
			w.refreshStats();
		}
		else
			equipItem(sel);
	}
}

void Session::drawInventory()
{
	int gold = w.itemCount("gold_001");
	header(w.game.gmst("sinventory", "Inventory"), "Gold " + std::to_string(gold));
	// Filter tabs (L / R), and the load against what the player can carry
	const UiInput& in = uiIn();
	int tab = invTab;
	bool counting = dropCounting;
	if ((in.down & KEY_L) && !counting) tab = (tab + 4) % 5;
	if ((in.down & KEY_R) && !counting) tab = (tab + 1) % 5;
	for (int t = 0; t < 5; t++)
		if (uiButton(4 + t * 50, 24, 48, 18, w.game.gmstLabel(kTabKeys[t], kTabs[t]), t == tab))
			tab = t;
	if (tab != invTab)
	{
		invTab = tab;
		grid = UiGrid();
		playSound(-1, "Menu Click");
	}
	// The load as it slows the player, Feather and Burden in (OpenMW shows it rounded up): a worn Feather ring showed
	// the bare pack weight
	float weight = w.encumbrance();
	float carry = w.game.gmstf("fencumbrancestrmult", 5.0f) * w.stats.attributes[ATTR_STRENGTH];
	char load[32];
	snprintf(load, sizeof(load), "%d/%d", (int)ceilf(weight - 0.001f), (int)carry);
	uiTextRight(316, 26, 0.4f, weight > carry ? col::health : col::textDim, load);

	std::vector<int> index;
	std::vector<UiGridItem> cells;
	for (size_t i = 0; i < w.inventory.size(); i++)
	{
		const InventoryItem& it = w.inventory[i];
		if (it.id == "gold_001")
			continue;
		const Object* o = w.game.object(it.id);
		if (!inTab(o, invTab))
			continue;
		index.push_back(i);
	}
	// (in OpenMW's order: what is worn and held first, then by kind and name)
	sortListed(w.game, index, [&](int i) {
		const InventoryItem& it = w.inventory[i];
		return ItemListed{ w.game.object(it.id), it.equipped, it.condition, it.charge };
	});
	gridShown.clear();
	for (int i : index)
	{
		const InventoryItem& it = w.inventory[i];
		cells.push_back(gridItem(w.game.object(it.id), it.id, it.count, it.equipped));
		gridShown.push_back(it.id);
	}
	if (cells.empty())
		uiTextCentered(160, 100, 0.5f, col::textDim, "Nothing");
	int before = grid.selected;
	bool aKey = in.down & KEY_A;
	if (grid.selected >= 0 && grid.selected < (int)index.size())
	{
		const InventoryItem& qi = w.inventory[index[grid.selected]];
		const Object* qo = w.game.object(qi.id);
		assignQuickKey("inv:" + qi.id, qo ? qo->name.str() : qi.id);
	}
	int pick = uiItemGrid(grid, 4, 45, 312, 132, cells);
	if (counting)
	{
		grid.selected = before;           // the D-pad picks the count now, not the item
		pick = -1;
	}
	uiText(6, 178, 0.36f, col::textDim, kQuickHint);
	int sel = grid.selected >= 0 && grid.selected < (int)index.size() ? index[grid.selected] : -1;
	const Object* o = sel >= 0 ? w.game.object(w.inventory[sel].id) : nullptr;
	std::string soulNote;
	if (sel >= 0 && !w.inventory[sel].soul.empty())
	{
		soulNote = w.game.gmstLabel("ssoulgem", "Soul") + ": " + w.inventory[sel].soul;
		for (auto& a : w.game.actors)
			if (lower(a.id) == w.inventory[sel].soul)
				soulNote = w.game.gmstLabel("ssoulgem", "Soul") + ": " + a.name;
	}
	itemInfo(o, 191, soulNote);
	if (sel >= 0)
		itemTip(o, &w.inventory[sel]);

	// How many of a stack to drop (OpenMW's count dialog, starting at the whole stack): [-] Drop 5 [+] Cancel, left and
	// right one at a time, up and down ten; A drops them, B goes back to the item's buttons
	if (counting)
	{
		if (sel < 0)
		{
			dropCounting = false;
			return;
		}
		int have = w.inventory[sel].count;
		if (in.down & KEY_LEFT) dropCount -= 1;
		if (in.down & KEY_RIGHT) dropCount += 1;
		if (in.down & KEY_DOWN) dropCount -= 10;
		if (in.down & KEY_UP) dropCount += 10;
		bool set = false;
		if (uiButton(4, 208, 40, 28, "-", false))
			dropCount--;
		if (uiButton(212, 208, 40, 28, "+", false))
			dropCount++;
		dropCount = std::max(1, std::min(have, dropCount));
		if (uiButton(48, 208, 160, 28, w.game.gmst("sdrop", "Drop") + " " + std::to_string(dropCount), true))
			set = true;
		bool cancel = uiButton(256, 208, 60, 28, w.game.gmst("scancel", "Cancel"), false) || (in.down & KEY_B);
		uiConsume(KEY_A | KEY_B | KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN);
		if (cancel)
		{
			dropCounting = false;
			playSound(-1, "Menu Click");
		}
		else if (set || aKey)
		{
			dropFromInventory(sel, dropCount);
			dropCounting = false;
			grid.selected = -1;
		}
		return;
	}
	std::vector<std::string> labels;
	const std::string useLabel = w.game.gmstLabel("suse", "Use");
	if (o)
	{
		if (o->recType == REC_BOOK)
			labels.push_back("Read");
		else if (!o->effects.empty() && (o->recType == REC_ALCH || o->recType == REC_INGR))
			labels.push_back(o->recType == REC_ALCH ? "Drink" : "Eat");
		else if (o->recType == REC_APPA || o->recType == REC_REPA || !w.inventory[sel].soul.empty())
			labels.push_back(useLabel);
		if (!w.inventory[sel].soul.empty())
			labels.push_back("Recharge");
		else if (o->recType == REC_WEAP || o->recType == REC_ARMO || o->recType == REC_CLOT || o->recType == REC_LIGH
			|| o->recType == REC_LOCK || o->recType == REC_PROB)
			labels.push_back(w.inventory[sel].equipped ? w.game.gmstLabel("sunequip", "Unequip") : w.game.gmstLabel("sequip", "Equip"));
	}
	if (o)
	{
		labels.push_back(w.game.gmst("sdrop", "Drop"));
	}
	labels.push_back(w.game.gmst("sclose", "Close"));
	uiConsume(KEY_A | KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN);
	int noFocus = -1;
	int b = buttonRow(labels, noFocus);
	// A, or tapping the selected item again, uses it (equip, drink, read)
	if (labels.size() > 1 && ((aKey && pick >= 0) || (!aKey && pick >= 0 && pick == before)))
		b = 0;
	if (b >= 0 && b < (int)labels.size() - 1 && o)
	{
		if (labels[b] == w.game.gmst("sdrop", "Drop"))
		{
			// one goes at once; a stack asks how many first
			if (w.inventory[sel].count > 1)
			{
				dropCounting = true;
				dropCount = w.inventory[sel].count;
				playSound(-1, "Menu Click");
			}
			else
			{
				dropFromInventory(sel, 1);
				grid.selected = -1;
			}
		}
		else
			inventoryAct(labels[b], sel);
	}
	else if (b == (int)labels.size() - 1 || (in.down & KEY_B))
		closeScreen();
}

// Next / Previous Weapon (OpenMW's InventoryWindow::cycle; the Classic layout's X + L / R): through the carried weapons,
// lockpicks and probes, by kind and name as the inventory lists them, past the broken ones, round from the last to the
// first. Never ammunition; not in the middle of a blow or a cast, nor as a werewolf
void Session::cycleWeapon(int dir)
{
	if (attackCharge >= 0.0f || castBusy() || vm.action == VM_FOLLOW || vm.action == VM_CAST || werewolfRefused())
		return;
	std::vector<int> index;
	for (size_t i = 0; i < w.inventory.size(); i++)
	{
		const InventoryItem& it = w.inventory[i];
		const Object* o = w.game.object(it.id);
		bool hand = o && ((o->recType == REC_WEAP && o->subtype < WEAP_ARROW) || o->recType == REC_LOCK || o->recType == REC_PROB);
		if (hand && (it.equipped || it.condition != 0))
			index.push_back(i);
	}
	// (the one in hand is not put first here: the order must not change as the hand does)
	sortListed(w.game, index, [&](int i) {
		const InventoryItem& it = w.inventory[i];
		return ItemListed{ w.game.object(it.id), false, it.condition, it.charge };
	});
	int n = index.size(), at = -1;
	for (int k = 0; k < n; k++)
		if (w.inventory[index[k]].equipped)
			at = k;
	for (int step = 1; step <= n; step++)
	{
		int k = at < 0 ? (dir > 0 ? step - 1 : n - step) : ((at + dir * step) % n + n) % n;
		if (k == at)
			break;
		std::string name = w.game.object(w.inventory[index[k]].id)->name.str();
		if (equipItem(index[k]))
		{
			notify(name);
			return;
		}
	}
}

// Where an item would stand: where the crosshair meets something within reach, if a face there is flat enough to stand
// it on (OpenMW's placeObject / canPlaceObject: a ray from the camera, a face no steeper than 30 degrees): a table, a
// shelf, the floor. False: nothing there, or a wall
bool Session::placeSpotAhead(float reach, float out[3], float* wallYaw)
{
	if (wallYaw)
		*wallYaw = NAN;
	float eye[3] = { w.player.feet[0], w.player.feet[1], playerEyeZ(w.player) };
	float cp = cosf(w.player.pitch);
	float end[3] = { eye[0] + sinf(w.player.yaw) * cp * reach, eye[1] + cosf(w.player.yaw) * cp * reach,
		eye[2] + sinf(w.player.pitch) * reach };
	float best = 2.0f, normal[3] = { 0.0f, 0.0f, 1.0f };
	for (LoadedCell* l : w.loaded)
	{
		float t, n[3];
		if (collisionRaycast(l->cell.collision, eye, end, &t, n) && t < best)
		{
			best = t;
			memcpy(normal, n, sizeof(normal));
		}
	}
	if (best > 1.0f)
		return false;
	float hit[3] = { eye[0] + (end[0] - eye[0]) * best, eye[1] + (end[1] - eye[1]) * best, eye[2] + (end[2] - eye[2]) * best };
	// a flat face there: its top within a few units of the hit, found looking down (30 degrees at most); a wall struck
	// from the side has none so near
	float top = -1e9f;
	for (LoadedCell* l : w.loaded)
	{
		float z;
		if (collisionFloor(l->cell.collision, hit[0], hit[1], hit[2] + 4.0f, hit[2] - 8.0f, &z, 30.0f, 30.0f) && z > top)
			top = z;
	}
	if (top <= -1e9f)
	{
		// a wall (steeper than 70 degrees) for Place: the item lies flat on it, a unit out from it
		if (!wallYaw || fabsf(normal[2]) > 0.34f)
			return false;
		const float flat = sqrtf(normal[0] * normal[0] + normal[1] * normal[1]);
		if (flat < 0.01f)
			return false;
		*wallYaw = atan2f(normal[0], normal[1]);
		out[0] = hit[0] + normal[0] / flat;
		out[1] = hit[1] + normal[1] / flat;
		out[2] = hit[2];
		return true;
	}
	out[0] = hit[0];
	out[1] = hit[1];
	out[2] = top;
	return true;
}

// The inventory's Drop: that many of the stack go into the world (they can be picked up again)
void Session::dropFromInventory(int sel, int count, const float* at, float yaw, float tilt, float spin)
{
	if (sel < 0 || sel >= (int)w.inventory.size() || count <= 0)
		return;
	// a conjured item can't go to the ground (OpenMW's DragAndDrop::drop): left there, it would outlast its spell
	if (isBoundItem(w.inventory[sel].id))
	{
		notify(w.game.gmst("sbarterdialog12", "You cannot drop summoned items!"));
		return;
	}
	InventoryItem it = w.inventory[sel];
	int n = std::min(count, it.count);
	it.count = n;
	it.equipped = false;
	if (w.inventory[sel].equipped)
	{
		w.inventory[sel].equipped = false;
		w.refreshStats();
	}
	if ((w.inventory[sel].count -= n) <= 0)
		w.inventory.erase(w.inventory.begin() + sel);
	w.itemLeft(it.id);
	float spot[3];
	if (at)
		w.dropItem(it, at, yaw, -1, tilt, spin);
	else if (placeSpotAhead(200.0f, spot))
		w.dropItem(it, spot, w.player.yaw);
	else
		w.dropItemAt(it, w.player.feet, w.player.yaw, 50.0f);       // (OpenMW's dropObjectOnGround)
	playSound(-1, "Item Misc Down");
}

// ---- Place

static const float kPlaceReach = 220.0f;          // (a little past what Cross reaches: a table across from you)
static const float kPlaceHold = 0.35f;            // Square or Cross held this long: Place, not Drop / just Take
static const float kPlaceStep = 0.2617994f;       // 15 degrees
static const float kPlaceTurnSpeed = 2.0f;        // turned freely: radians a second

// The stack in the inventory the item placed comes from: the same thing in the same state, one not worn first
static int placeSource(const World& w, const InventoryItem& item)
{
	int found = -1;
	for (size_t i = 0; i < w.inventory.size(); i++)
	{
		const InventoryItem& it = w.inventory[i];
		if (it.id != item.id || it.soul != item.soul || it.condition != item.condition || it.charge != item.charge)
			continue;
		if (!it.equipped)
			return (int)i;
		if (found < 0)
			found = (int)i;
	}
	return found;
}

void Session::placeStart(const InventoryItem& item, int count)
{
	if (isBoundItem(item.id))
	{
		notify(w.game.gmst("sbarterdialog12", "You cannot drop summoned items!"));
		return;
	}
	placing = true;
	placeItem = item;
	placeItem.count = std::max(1, count);
	placeItem.equipped = false;
	// (a model's front is its +Y: turned half round from the way the player looks, it faces them, the way a
	// shop's things face you; on a wall that same half turn stands it the right way up)
	const float facing = w.player.yaw + 3.14159265f;
	placeYaw = placeSnap ? roundf(facing / kPlaceStep) * kPlaceStep : facing;
	placeOk = placeWall = false;
	placeSpin = 3.14159265f;
	logf("place: %d x %s", placeItem.count, placeItem.id.c_str());
}

// Taken from the world with Cross: kept in mind while Cross stays down, to be placed (World::pickUp has it then)
void Session::grabAfterPickUp(int ref)
{
	const Ref& r = w.refs[ref];
	grabId.clear();
	grabHeld = -1.0f;
	if (r.idLower.rfind("gold_", 0) == 0 || !(uiIn().held & padKey(buttonFor(ACT_ACTIVATE))))
		return;
	grabId = r.idLower;
	grabCount = r.count > 0 ? r.count : 1;
	grabHeld = 0.0f;
}

// A frame of Place: true while it holds the buttons (the caller keeps only walking and looking)
bool Session::updatePlacing(bool menu, float dt)
{
	const UiInput& in = uiIn();
	// Cross still down on what was just taken: past the hold, it is in the hands to place
	if (grabHeld >= 0.0f)
	{
		const u32 activate = padKey(buttonFor(ACT_ACTIVATE));
		if (menu || !(in.held & activate) || placing)
			grabHeld = -1.0f;
		else if ((grabHeld += dt) >= kPlaceHold)
		{
			grabHeld = -1.0f;
			for (const InventoryItem& it : w.inventory)
				if (lower(it.id) == grabId)
				{
					placeStart(it, std::min(grabCount, it.count));
					break;
				}
			uiConsume(activate);
		}
	}
	if (!placing)
		return false;
	if (menu)
		return false;                          // (the pause menu over it: Place goes on after)
	const int from = placeSource(w, placeItem);
	if (from < 0 || playerDead)
	{
		placing = false;
		return false;
	}
	float wallYaw;
	placeOk = placeSpotAhead(kPlaceReach, placePos, &wallYaw);
	placeWall = placeOk && !std::isnan(wallYaw);
	if (placeWall)
		placeWallYaw = wallYaw;
	float& turn = placeWall ? placeSpin : placeYaw;     // (on a wall L / R turn it there, about the wall's face)
	// turning: a step a press while snapping, else smoothly while held (L / R, or the D-pad left / right)
	const u32 left = KEY_L | KEY_DLEFT, right = KEY_R | KEY_DRIGHT;
	if (placeSnap)
	{
		if (in.down & left) turn -= kPlaceStep;
		if (in.down & right) turn += kPlaceStep;
	}
	else
	{
		if (in.held & left) turn -= kPlaceTurnSpeed * dt;
		if (in.held & right) turn += kPlaceTurnSpeed * dt;
	}
	if (in.down & KEY_X)
	{
		placeSnap = !placeSnap;
		if (placeSnap)
		{
			placeYaw = roundf(placeYaw / kPlaceStep) * kPlaceStep;
			placeSpin = roundf(placeSpin / kPlaceStep) * kPlaceStep;
		}
		playSound(-1, "Menu Click");
	}
	// Cross: set it down (all of what was taken together, else one); Square: one, and the next in the hands
	const bool all = (in.down & KEY_A) != 0, one = (in.down & KEY_Y) != 0;
	if ((all || one) && !placeOk)
		notify("There is nowhere to set it down there.");
	else if (all || one)
	{
		const int n = one ? 1 : std::min(placeItem.count, w.inventory[from].count);
		dropFromInventory(from, n, placePos, placeWall ? placeWallYaw : placeYaw, placeWall ? kPlaceTilt : 0.0f, placeSpin);
		placeItem.count = std::max(1, placeItem.count - n);
		placing = one && placeSource(w, placeItem) >= 0;
	}
	else if (in.down & KEY_B)
	{
		placing = false;
		playSound(-1, "Menu Click");
	}
	uiConsume(KEY_A | KEY_B | KEY_X | KEY_Y | KEY_L | KEY_R | KEY_DLEFT | KEY_DRIGHT | KEY_DUP | KEY_DDOWN);
	return true;
}

void Session::drawPlacingHints()
{
	if (!placing || menuOpen())
		return;
	const int from = placeSource(w, placeItem);
	const Object* o = w.game.object(placeItem.id);
	std::string what = o ? o->name.str() : placeItem.id;
	if (placeItem.count > 1)
		what += " (" + std::to_string(placeItem.count) + ")";
	B::text(B::kW / 2, 360, 0.8f, B::kBone, !placeOk ? what + ": nowhere to set it there" : placeWall ? what + ", against the wall" : what, 0);
	const bool more = from >= 0 && w.inventory[from].count > 1;
	B::hints({ { B::CROSS, placeItem.count > 1 ? "Set them down" : "Set down" }, { B::SQUARE, more ? "Set one down, keep going" : "" },
		{ B::TRIANGLE, placeSnap ? "Turn freely" : "Turn in steps" }, { B::CIRCLE, "Cancel" } }, "L / R: turn");
}
