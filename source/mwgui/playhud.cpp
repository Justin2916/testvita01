// The HUD made for the Vita's one screen (drawn on the canvas, 960 x 544, over the world): Morrowind's own arrangement, the
// three bars, the weapon and the spell low on the left, the map low on the right, and the middle left to the world. What
// the 3DS showed on two screens (hud.cpp, the PC test build's still) is here once. Its places are touched for their menus:
// the bars the character, the weapon the inventory, the spell the magic, the map the map
#include <algorithm>
#include <citro2d.h>
#include <cmath>
#include <cstdio>
#include <string>

#include "components/debug/debuglog.hpp"
#include "mwbase/session.hpp"
#include "mwgui/brand.hpp"
#include "mwgui/windowmanagerimp.hpp"
#include "mwmechanics/magiceffects.hpp"
#include "platform/console.hpp"

using namespace Brand;

static u32 tone(u32 c, float a) { return Brand::fade(c, a); }

extern int g_uiDraws;

namespace
{
// What a weapon or spell is called, for a few seconds after it changes
struct Called { std::string name; float until = 0.0f; bool known = false; };

float shownFor(Called& c, const std::string& now, float time)
{
	if (!c.known || c.name != now || time < c.until - 4.0f)
	{
		c.until = c.known ? time + 3.0f : 0.0f;
		c.name = now;
		c.known = true;
	}
	return std::clamp((c.until - time) / 0.6f, 0.0f, 1.0f);
}

// Where the HUD's time goes, by part (#28: ~9 ms a frame at ~900 pieces, ~1 ms at ~120, and which part not known): each
// part's CPU time and pieces (text glyphs, rectangles, pictures: g_uiDraws), summed over a second for the log's
// "hud parts:" line (hudPartsLog), and a line at once when a frame's pieces jump to twice the last second's peak
enum HudPart { HP_OVER, HP_AIM, HP_ABOVE, HP_BARS, HP_SLOTS, HP_MAP, HP_EFFECTS, HP_SAID, HP_WHEEL, HP_COUNT };
const char* const kHudPartNames[HP_COUNT] = { "over", "aim", "notes", "bars", "slots", "map", "effects", "subtitles", "wheel" };
struct HudParts
{
	u64 ticks[HP_COUNT] = {};
	u32 pieces[HP_COUNT] = {}, peak[HP_COUNT] = {}, frames = 0, framePeak = 0, lastPeak = 0;
	u32 markers = 0, markersPeak = 0;
};
HudParts s_hud;

// Times a part from here to the next mark (or finish)
struct HudClock
{
	int part = -1;
	u64 at = 0;
	int draws = 0;
	u32 frame[HP_COUNT] = {};
	void mark(int next)
	{
		const u64 now = sysTick();
		if (part >= 0)
		{
			s_hud.ticks[part] += now - at;
			const u32 n = (u32)(g_uiDraws - draws);
			s_hud.pieces[part] += n;
			frame[part] += n;
		}
		part = next;
		at = now;
		draws = g_uiDraws;
	}
	void finish()
	{
		mark(-1);
		u32 all = 0;
		for (int i = 0; i < HP_COUNT; i++)
		{
			all += frame[i];
			s_hud.peak[i] = std::max(s_hud.peak[i], frame[i]);
		}
		s_hud.frames++;
		// (a jump: the frame that brought it says what did)
		if (s_hud.lastPeak >= 50 && all >= 2 * s_hud.lastPeak && all > s_hud.framePeak && all >= 300)
		{
			std::string line;
			for (int i = 0; i < HP_COUNT; i++)
				if (frame[i])
					line += std::string(line.empty() ? "" : ", ") + kHudPartNames[i] + " " + std::to_string(frame[i]);
			logf("hud: %u pieces this frame (the last second's most %u): %s", all, s_hud.lastPeak, line.c_str());
		}
		s_hud.framePeak = std::max(s_hud.framePeak, all);
	}
};
}

// Once a second from the main loop's stats: the parts when the HUD was costly (3 ms a frame or more) or drew many pieces
void hudPartsLog(float hudMs)
{
	HudParts& h = s_hud;
	if (h.frames && (hudMs >= 3.0f || h.framePeak >= 400))
	{
		std::string line;
		for (int i = 0; i < HP_COUNT; i++)
		{
			const float ms = sysTicksToMs(h.ticks[i]) / h.frames;
			if (ms < 0.05f && !h.pieces[i])
				continue;
			char part[96];
			snprintf(part, sizeof(part), "%s%s %.2f ms %u pieces (most %u)", line.empty() ? "" : ", ", kHudPartNames[i], ms,
				h.pieces[i] / h.frames, h.peak[i]);
			line += part;
		}
		logf("hud parts a frame: %s; map markers %u (most %u)", line.c_str(), h.markers / h.frames, h.markersPeak);
	}
	h.lastPeak = h.framePeak;
	const u32 keep = h.lastPeak;
	h = HudParts();
	h.lastPeak = keep;
}

void hudNoteMarkers(u32 n)
{
	s_hud.markers += n;
	s_hud.markersPeak = std::max(s_hud.markersPeak, n);
}

void Session::drawPlayHud()
{
	// Its size is the player's (Options > Game > HUD size). The words shrink half as fast as the rest: they are to be read.
	// They take that size after the font's rounding to its crisp pixel size (UiTextSize), which swallowed most steps when
	// it was in their scale; the subtitles below take the reading text size instead
	const float size = g_picture.hud / 100.0f, words = 0.5f + 0.5f * size;
	UiTextSize hudWords(words);
	const float edge = roundf(8.0f + 16.0f * size), kSlot = roundf(60.0f * size), kBarW = roundf(210.0f * size), kMapSize = roundf(164.0f * size);
	const float kTiny = 0.5f, kSmall = 0.62f, kNote = 0.68f;
	HudClock clock;
	clock.mark(HP_OVER);
	// (#37) The parts' first drawing whole after the load (windowmanagerstate.hpp hudFirst): part, has something to show, shown
	if (!hudFirstAt)
		hudFirstAt = sysTick();
	auto hudPart = [this](int part, bool needed, bool shown) {
		if (hudFirstTold || hudFirst[part] >= 0)
			return;
		hudFirstNeeded[part] = hudFirstNeeded[part] || needed;
		if (needed && shown)
			hudFirst[part] = (int)((sysTick() - hudFirstAt) * 1000 / kSysTickHz);
	};
	// ---- over the whole view, under everything else
	if (w.stats.werewolf && !thirdPerson)
	{
		auto fur = w.game.art.hud.find("werewolf_overlay");
		if (fur != w.game.art.hud.end())
			uiArt(fur->second.file, fur->second.w, fur->second.h, 0, 0, kW, kH);
	}
	if (int blind = blindView())
		uiRect(0, 0, kW, kH, C2D_Color32(0, 0, 0, (u8)(blind * 255 / 100)));
	if (hurtFlash > 0.0f)
	{
		// Red at the edges, nothing by the middle
		const u32 red = C2D_Color32(200, 0, 0, (u8)(hurtFlash * 110)), none = C2D_Color32(200, 0, 0, 0);
		auto quad = [&](float x, float y, float qw, float qh, u32 tl, u32 tr, u32 bl, u32 br) {
			C2D_DrawTriangle(x, y, tl, x + qw, y, tr, x, y + qh, bl, 0.5f);
			C2D_DrawTriangle(x, y + qh, bl, x + qw, y, tr, x + qw, y + qh, br, 0.5f);
		};
		quad(0, 0, kW, 110, red, red, none, none);
		quad(0, kH - 110, kW, 110, none, none, red, red);
		quad(0, 0, 160, kH, red, none, red, none);
		quad(kW - 160, 0, 160, kH, none, red, none, red);
	}

	const float cx = kW / 2, cy = kH / 2;
	if (!indicators.empty())
	{
		static u64 last = 0;
		const u64 now = sysTimeMs();
		const float dt = last ? fminf(0.1f, (now - last) / 1000.0f) : 0.0f;
		last = now;
		for (size_t i = 0; i < indicators.size();)
		{
			Indicator& d = indicators[i];
			const u32 c = C2D_Color32((d.rgb >> 16) & 255, (d.rgb >> 8) & 255, d.rgb & 255, 255);
			// (placed in the 3DS's 400 x 240)
			text(d.x * kW / 400, d.y * kH / 240, 0.9f, tone(c, d.timer), d.text, 0);
			d.y -= 24.0f * dt;
			d.timer -= dt;
			if (d.timer <= 0.0f)
				indicators.erase(indicators.begin() + i);
			else
				i++;
		}
	}

	// ---- the middle: where one aims, and at what
	clock.mark(HP_AIM);
	if (!orbiting)
	{
		const u32 shade = C2D_Color32(0, 0, 0, 110), mark = C2D_Color32(255, 255, 255, 200);
		uiRect(cx - 2, cy - 8, 4, 16, shade);
		uiRect(cx - 8, cy - 2, 16, 4, shade);
		uiRect(cx - 1, cy - 7, 2, 14, mark);
		uiRect(cx - 7, cy - 1, 14, 2, mark);
	}
	if (target >= 0 && !orbiting)
	{
		const float scale = 0.78f, small = 0.62f;
		std::vector<std::string> lines = uiWrap(targetLabel(target), 520.0f, scale);
		// what Cross does to it ("A: Open ..." of the 3DS's prompt, its button and the name left out)
		std::string does;
		if (activationOffered(target))
		{
			does = targetPromptText(target);
			size_t colon = does.find(": ");
			does = colon == std::string::npos ? "" : does.substr(colon + 2);
			const std::string label = targetLabel(target);
			if (does.size() >= label.size() && does.compare(does.size() - label.size(), label.size(), label) == 0)
				does.resize(does.size() - label.size());
			while (!does.empty() && does.back() == ' ')
				does.pop_back();
			if (does.empty())
				does = "Use";
		}
		float tw = does.empty() ? 0.0f : uiTextWidth(does, small) + 30;
		for (auto& l : lines)
			tw = fmaxf(tw, uiTextWidth(l, scale));
		const float lh = uiLineHeight(scale), sh = uiLineHeight(small);
		const float h = lines.size() * lh + (does.empty() ? 0.0f : sh + 4) + 12;
		const float top = std::clamp(targetTopOnScreen(target) * kH / 240 - h - 30.0f, 16.0f, cy - h - 24.0f);
		plate(cx - tw / 2 - 16, top, tw + 32, h, 0.70f);
		uiRect(cx - tw / 2 - 16, top, 3, h, w.shownOwned(target) ? col::health : kGold);
		float y = top + 6;
		for (auto& l : lines)
		{
			text(cx, y, scale, w.shownOwned(target) ? C2D_Color32(240, 110, 90, 255) : kBone, l, 0);
			y += lh;
		}
		if (!does.empty())
		{
			const float x = cx - (uiTextWidth(does, small) + 26) / 2;
			button(CROSS, x + 10, y + 3 + sh / 2, 10);
			text(x + 26, y + 3, small, kGold, does);
		}
	}
	if (hidden)
	{
		auto eye = w.game.art.hud.find("sneak");
		if (eye == w.game.art.hud.end() || !uiArt(eye->second.file, eye->second.w, eye->second.h, cx - 20, cy + 40, 40, 40))
			text(cx, cy + 44, 0.62f, kGold, "Hidden", 0);
	}
	if (attackCharge >= 0.0f)
	{
		uiRect(cx - 45, cy + 26, 90, 5, tone(kNight, 0.7f));
		uiRect(cx - 45, cy + 26, 90 * fminf(1.0f, attackCharge), 5, kGold);
	}

	// ---- above: who one fights, the breath under water, what has just happened
	clock.mark(HP_ABOVE);
	float above = 20;
	if (enemyRef >= 0 && w.time < enemyUntil && w.active(enemyRef))
	{
		const Ref& e = w.refs[enemyRef];
		text(cx, above, 0.66f, kBone, targetLabel(enemyRef), 0);
		const float y = above + uiLineHeight(0.66f) + 2;
		uiRect(cx - 130, y, 260, 9, tone(kNight, 0.75f));
		uiRect(cx - 129, y + 1, 258 * std::clamp(e.health / fmaxf(1.0f, e.healthMax), 0.0f, 1.0f), 7, col::health);
		above = y + 18;
	}
	if (breath >= 0.0f)
	{
		const float full = w.game.gmstf("fholdbreathtime", 20.0f);
		text(cx, above, 0.62f, breath > 0.0f ? kBone : col::health, breath > 0.0f ? w.game.gmstLabel("sbreath", "Breath") : "Drowning!", 0);
		const float y = above + uiLineHeight(0.62f) + 2;
		uiRect(cx - 100, y, 200, 8, tone(kNight, 0.75f));
		uiRect(cx - 99, y + 1, 198 * std::clamp(breath / fmaxf(1.0f, full), 0.0f, 1.0f), 6, C2D_Color32(120, 170, 230, 230));
	}
	float ny = edge;
	notesRight = 0.0f;
	for (auto& n : notes)
	{
		const float left = std::clamp((n.until - w.time) / 0.5f, 0.0f, 1.0f), scale = kNote, lh = uiLineHeight(scale);
		std::vector<std::string> lines = uiWrap(n.text, 340, scale);
		float tw = 0.0f;
		for (auto& l : lines)
			tw = fmaxf(tw, uiTextWidth(l, scale));
		plate(edge, ny, tw + 24, lines.size() * lh + 8, 0.62f * left);
		uiRect(edge, ny, 3, lines.size() * lh + 8, tone(kBronze, left));
		for (size_t i = 0; i < lines.size(); i++)
			text(edge + 12, ny + 4 + i * lh, scale, tone(kBone, left), lines[i]);
		notesRight = fmaxf(notesRight, edge + tw + 24);
		ny += lines.size() * lh + 14;
	}

	// ---- low on the left: the bars, the weapon, the spell
	clock.mark(HP_BARS);
	const PlayerStats& s = w.stats;
	const float foot = kH - edge;
	{
		const float cur[3] = { s.health, s.magicka, s.fatigue }, max[3] = { s.healthMax, s.magickaMax, s.fatigueMax };
		const u32 colors[3] = { col::health, col::magicka, col::fatigue };
		const float h = roundf(16 * size), gap = roundf(6 * size), top = foot - 3 * h - 2 * gap;
		for (int i = 0; i < 3; i++)
		{
			const float y = top + i * (h + gap);
			uiRect(edge, y, kBarW, h, tone(kNight, 0.72f));
			uiRect(edge + 1, y + 1, (kBarW - 2) * (max[i] > 0 ? std::clamp(cur[i] / max[i], 0.0f, 1.0f) : 0.0f), h - 2, colors[i]);
			char buf[24];
			snprintf(buf, sizeof(buf), "%d", (int)ceilf(cur[i]));
			text(edge + kBarW - 8, y + h / 2 - uiLineHeight(kTiny) / 2, kTiny, kBone, buf, 1);
		}
		if (uiHit(edge, top, kBarW, foot - top) && (w.menusEnabled & MENU_STATS))
			openScreen(SCR_STATS);
	}
	clock.mark(HP_SLOTS);
	const InventoryItem* weapon = nullptr;
	for (auto& it : w.inventory)
		if (it.equipped)
			if (const Object* o = w.game.object(it))
				if (o->recType == REC_WEAP)
					weapon = &it;
	const Object* wo = weapon ? w.game.object(*weapon) : nullptr;
	float x = edge + kBarW + 14;
	const float slotY = foot - kSlot;
	auto slot = [&](float sx, float sy, float side) {
		uiRect(sx, sy, side, side, tone(kNight, 0.66f));
		uiFrame(sx, sy, side, side, "menu_thin_border", col::border);
	};
	{
		static Called called;
		slot(x, slotY, kSlot);
		const char* hand = wo ? nullptr : hudHandArt();
		bool weaponIcon = false;
		if (hand)
		{
			const auto& art = w.game.art.hud.find(hand)->second;
			uiArt(art.file, art.w, art.h, x + 6 * size, slotY + 6 * size, kSlot - 12 * size, kSlot - 12 * size);
		}
		else if (!(wo && (weaponIcon = uiIcon(wo->iconIx, x + 5 * size, slotY + 5 * size, kSlot - 10 * size))))
			text(x + kSlot / 2, slotY + kSlot / 2 - uiLineHeight(kSmall) / 2, kSmall, kAsh, wo ? wo->name.str().substr(0, 4) : "Fist", 0);
		hudPart(1, wo != nullptr, weaponIcon);
		const std::string name = wo ? wo->name.str() : w.game.gmstLabel("sskillhandtohand", "Hand-to-hand");
		if (float a = shownFor(called, name, w.time))
			text(x, slotY - uiLineHeight(kNote) - 4, kNote, tone(kBone, a), name);
		if (uiHit(x, slotY, kSlot, kSlot) && (w.menusEnabled & MENU_INVENTORY))
			openScreen(SCR_INVENTORY);
		x += kSlot + 8;
	}
	{
		static Called called;
		auto sp = s.selectedSpell.empty() ? w.game.spells.end() : w.game.spells.find(s.selectedSpell);
		const bool have = sp != w.game.spells.end();
		slot(x, slotY, kSlot);
		// (the icon of its first effect, as the spell list's)
		bool drawn = false;
		if (have && !sp->second.effects.empty())
		{
			auto me = w.game.magicEffects.find(sp->second.effects[0].effect);
			drawn = me != w.game.magicEffects.end() && me->second.iconIx >= 0 && uiIcon(me->second.iconIx, x + 10 * size, slotY + 10 * size, kSlot - 20 * size);
		}
		hudPart(2, have && !sp->second.effects.empty(), drawn);
		if (have && !drawn)
			text(x + kSlot / 2, slotY + kSlot / 2 - uiLineHeight(kSmall) / 2, kSmall, col::link, sp->second.name.substr(0, 4), 0);
		if (float a = shownFor(called, have ? sp->second.name : "", w.time))
			text(x, slotY - uiLineHeight(kNote) * 2 - 4, kNote, tone(C2D_Color32(170, 186, 240, 255), a), have ? sp->second.name : "");
		if (uiHit(x, slotY, kSlot, kSlot) && ((w.menusEnabled & MENU_MAGIC) || !w.game.chargen))
			openScreen(SCR_MAGIC);
		x += kSlot + 16;
	}
	// ---- low on the right: the map, where one is, the magic at work
	clock.mark(HP_MAP);
	const bool mapOn = g_picture.minimap;
	if (mapOn)
		ensureMapTexture(false);             // (started indoors too: in by the time the player steps out)
	const float mx = kW - edge - (mapOn ? kMapSize : -10), my = foot - (mapOn ? kMapSize : 0);
	if (mapOn)
	{
		const u64 d0 = sysTick();
		drawMapView(mx, my, kMapSize, kMapSize, 1.25f, false, w.current >= 0 && w.cells[w.current].interior);
		// (#34: with the hand-over's line, where a slow map frame's time went)
		hudPart(0, !w.game.map.file.empty(), mapLoaded);
		if (mapLoaded && !mapFirstDrawTold)
		{
			mapFirstDrawTold = true;
			logf("map: the minimap's first drawing with the picture %.1f ms", (sysTick() - d0) * 1000.0f / kSysTickHz);
		}
		uiFrame(mx, my, kMapSize, kMapSize, "menu_thin_border", col::border);
		std::string here = w.game.cellLabel(w.cellName());
		while (here.size() > 4 && uiTextWidth(here, kSmall) > kMapSize + 70)
			here = here.substr(0, here.size() - 4) + "...";
		hudCaption = here;
		text(kW - edge, my - uiLineHeight(kSmall) - 4, kSmall, kBone, here, 1);
		if (w.bounty > 0)
			text(kW - edge, my - uiLineHeight(kSmall) * 2 - 4, kSmall, C2D_Color32(240, 110, 90, 255),
				w.game.gmstLabel("sbounty", "Bounty") + " " + std::to_string(w.bounty), 1);
		if (uiHit(mx, my, kMapSize, kMapSize) && !w.game.map.file.empty() && ((w.menusEnabled & MENU_MAP) || !w.game.chargen))
			openScreen(SCR_MAP);
	}
	clock.mark(HP_EFFECTS);
	std::vector<ActiveEffect> magic = hudEffects();
	hudEffectIcons = 0;
	int effectIcons = 0;                   // (#37: with an icon to draw)
	for (size_t k = 0; k < magic.size() && k < 12; k++)
	{
		auto me = w.game.magicEffects.find(magic[k].effect);
		const float is = roundf(26 * words), ix = mx - 10 - is - (k % 6) * (is + 4), iy = foot - is - (k / 6) * (is + 4);
		effectIcons += me != w.game.magicEffects.end() && me->second.iconIx >= 0;
		if (me == w.game.magicEffects.end() || me->second.iconIx < 0 || !uiIcon(me->second.iconIx, ix, iy, is))
			continue;
		hudEffectIcons++;
		if (uiHit(ix - 2, iy - 2, is + 4, is + 4))
		{
			const ActiveEffect& sh = magic[k];
			std::string what = effectLabel(sh.effect, sh.skill, sh.attribute);
			if (!(me->second.flags & 0x8))
				what += " " + std::to_string((int)roundf(sh.magnitude)) + " pts";
			const std::string left = sh.remaining > 1e8f ? "Constant" : sh.remaining >= 120.0f
				? std::to_string((int)(sh.remaining / 60.0f)) + " min left" : std::to_string((int)ceilf(sh.remaining)) + " s left";
			effectTip = { what, left + " (" + sh.source + ")" };
			effectTipUntil = w.time + 3.0f;
			playSound(-1, "Menu Click");
		}
	}
	hudPart(3, effectIcons > 0, hudEffectIcons == effectIcons);
	if (!hudFirstTold)
	{
		const int since = (int)((sysTick() - hudFirstAt) * 1000 / kSysTickHz);
		bool waiting = false;
		for (int p = 0; p < 4; p++)
			waiting = waiting || (hudFirstNeeded[p] && hudFirst[p] < 0);
		if (!waiting || since > 30000)
		{
			hudFirstTold = true;
			static const char* const kPart[4] = { "map picture", "weapon icon", "spell icon", "magic at work" };
			std::string line;
			for (int p = 0; p < 4; p++)
				line += std::string(p ? ", " : "") + kPart[p] + " " + (hudFirst[p] >= 0 ? std::to_string(hudFirst[p]) + " ms"
					: hudFirstNeeded[p] ? "not in 30 s" : "nothing to show");
			logf("hud: first drawn after the load (from the HUD's first frame): %s", line.c_str());
		}
	}
	if (w.time < effectTipUntil && !effectTip.empty())
	{
		const float lh = uiLineHeight(0.62f);
		float tw = 0.0f;
		for (auto& l : effectTip)
			tw = fmaxf(tw, uiTextWidth(l, 0.62f));
		const float tx = mx - 10 - tw - 24, ty = foot - 70 - effectTip.size() * lh;
		plate(tx, ty, tw + 24, effectTip.size() * lh + 12, 0.8f);
		for (size_t i = 0; i < effectTip.size(); i++)
			text(tx + 12, ty + 6 + i * lh, 0.62f, i ? kAsh : kBone, effectTip[i]);
	}

	// ---- what is being said, over the bars' height
	clock.mark(HP_SAID);
	if (w.time < subtitleUntil && !subtitle.empty())
	{
		UiTextSize reading(uiReadingSize());
		const float scale = 0.74f, lh = uiLineHeight(scale);
		std::vector<std::string> lines = uiWrap(subtitle, 560, scale);
		float tw = 0.0f;
		for (auto& l : lines)
			tw = fmaxf(tw, uiTextWidth(l, scale));
		const float top = foot - 114 - lines.size() * lh;
		plate(cx - tw / 2 - 16, top - 6, tw + 32, lines.size() * lh + 12, 0.78f);
		for (size_t i = 0; i < lines.size(); i++)
			text(cx, top + i * lh, scale, kBone, lines[i], 0);
		subtitleBottom = top + lines.size() * lh + 6;
	}
	if (fade > 0.0f)
		uiRect(0, 0, kW, kH, C2D_Color32(0, 0, 0, (u8)(fminf(fade, 1.0f) * 255)));
	uiSetTextMult(hudWords.was);                 // (the wheel at its own size)
	clock.mark(HP_WHEEL);
	drawPlayWheel();
	drawPlacingHints();
	clock.finish();
	tip.clear();
	topModal = TopModal();
}
