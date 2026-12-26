#include "mwgui/brand.hpp"

#include <algorithm>
#include <cmath>

#include "mwgui/widgets.hpp"
#include "platform/pad.hpp"

namespace
{
// A thick line between two points
void line(float x0, float y0, float x1, float y1, float w, u32 c)
{
	float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
	if (l <= 0.0f)
		return;
	float nx = -dy / l * w * 0.5f, ny = dx / l * w * 0.5f;
	C2D_DrawTriangle(x0 + nx, y0 + ny, c, x1 + nx, y1 + ny, c, x1 - nx, y1 - ny, c, 0.5f);
	C2D_DrawTriangle(x0 + nx, y0 + ny, c, x1 - nx, y1 - ny, c, x0 - nx, y0 - ny, c, 0.5f);
}
}

namespace Brand
{
void backdrop(float dim)
{
	// (400 x 240 of the picture; the canvas is a little wider: its sides whole, a strip of its top and foot left off)
	const float h = kW * 240.0f / 400.0f;
	uiRect(0, 0, kW, kH, kNight);
	uiArt("art/menu_morrowind.t3x", 400, 240, 0, (kH - h) / 2, kW, h);
	if (dim > 0.0f)
		uiRect(0, 0, kW, kH, fade(kNight, dim));
}

void text(float x, float y, float scale, u32 color, const std::string& s, int align)
{
	if (align >= 0)
		x -= uiTextWidth(s, scale) * (align ? 1.0f : 0.5f);
	x = roundf(x), y = roundf(y);
	uiText(x + 1.5f, y + 2.0f, scale, C2D_Color32(0, 0, 0, (color >> 24) * 190 / 255), s);
	uiText(x, y, scale, color, s);
}

void plate(float x, float y, float w, float h, float a)
{
	uiRect(x, y, w, h, fade(kNight, a));
}

static std::string fitted(const std::string& s, float scale, float room);

bool choice(float x, float y, float w, float h, const std::string& label, const std::string& note, bool focused, bool enabled)
{
	if (focused)
	{
		// (strongest where the stroke starts, gone by its end)
		const u32 on = fade(kBronze, 0.62f), off = fade(kBronze, 0.0f);
		C2D_DrawTriangle(x, y, on, x + w, y, off, x, y + h, on, 0.5f);
		C2D_DrawTriangle(x, y + h, on, x + w, y, off, x + w, y + h, off, 0.5f);
		uiRect(x, y, 4, h, kGold);
	}
	float scale = note.empty() ? 1.0f : 0.82f;
	while (scale > 0.5f && uiTextWidth(label, scale) > w - 36)
		scale -= 0.04f;
	const float lh = uiLineHeight(scale), nh = note.empty() ? 0.0f : uiLineHeight(0.58f);
	const float top = y + (h - lh - nh) / 2;
	text(x + 20, top, scale, !enabled ? fade(kAsh, 0.55f) : focused ? kBone : kGold, label);
	// (#37: cut to the choice's width with "..." after it. The title's Continue told the newest save's place in full, under
	// New game and Load game beside it when the place's name was long: the interface preview's first catch, UI_QUALITY.md)
	if (!note.empty())
		text(x + 20, top + lh - 2, 0.58f, enabled ? kAsh : fade(kAsh, 0.55f), fitted(note, 0.58f, w - 28));
	return enabled && uiHit(x, y, w, h);
}

void button(Button b, float cx, float cy, float r)
{
	static const u32 kColor[4] = { C2D_Color32(124, 178, 232, 255), C2D_Color32(240, 110, 102, 255), C2D_Color32(226, 140, 200, 255),
		C2D_Color32(112, 206, 170, 255) };
	const u32 c = kColor[b];
	uiDisc(cx, cy, r, C2D_Color32(20, 22, 28, 235));
	uiRing(cx, cy, r - 1.5f, r, C2D_Color32(120, 120, 126, 255));
	const float k = r * 0.50f, w = std::max(1.6f, r * 0.17f);
	if (b == CROSS)
	{
		line(cx - k * 0.85f, cy - k * 0.85f, cx + k * 0.85f, cy + k * 0.85f, w, c);
		line(cx - k * 0.85f, cy + k * 0.85f, cx + k * 0.85f, cy - k * 0.85f, w, c);
	}
	else if (b == CIRCLE)
		uiRing(cx, cy, k - w / 2, k + w / 2, c);
	else if (b == SQUARE)
	{
		const float s = k * 0.85f;
		line(cx - s, cy - s, cx + s, cy - s, w, c);
		line(cx + s, cy - s, cx + s, cy + s, w, c);
		line(cx + s, cy + s, cx - s, cy + s, w, c);
		line(cx - s, cy + s, cx - s, cy - s, w, c);
	}
	else
	{
		const float s = k * 1.05f;
		line(cx, cy - s, cx + s * 0.95f, cy + s * 0.62f, w, c);
		line(cx + s * 0.95f, cy + s * 0.62f, cx - s * 0.95f, cy + s * 0.62f, w, c);
		line(cx - s * 0.95f, cy + s * 0.62f, cx, cy - s, w, c);
	}
}

static float s_hintScale = 0.66f, s_hintGap = 24.0f;   // (hints() narrows them when a row's too long for the screen)

float hint(Button b, float x, float y, const std::string& what)
{
	const float scale = s_hintScale, lh = uiLineHeight(scale);
	button(b, x + 11, y + lh / 2, 11);
	text(x + 28, y, scale, kBone, what);
	return x + 28 + uiTextWidth(what, scale) + s_hintGap;
}

int tabs(const std::vector<std::string>& names, int at)
{
	uiRect(0, 0, kW, kH, fade(kNight, 0.74f));
	uiRect(0, 0, kW, 62, fade(kNight, 0.80f));
	uiRect(0, 62, kW, 1, fade(kBronze, 0.8f));
	const int n = (int)names.size();
	const float scale = 0.86f, lh = uiLineHeight(scale);
	float total = 0.0f;
	for (auto& t : names)
		total += uiTextWidth(t, scale) + 44;
	float x = (kW - total) / 2;
	int to = -1;
	// (L and R as the keys they are, at either end)
	auto shoulder = [&](float sx, const char* name) {
		uiRect(sx, 18, 34, 26, C2D_Color32(44, 42, 40, 255));
		uiRect(sx, 18, 34, 1, C2D_Color32(120, 116, 108, 255));
		text(sx + 17, 31 - uiLineHeight(0.62f) / 2, 0.62f, kBone, name, 0);
		return uiHit(sx - 14, 4, 62, 56);
	};
	if (n > 1)
	{
		if (shoulder(x - 48, "L") || (uiIn().down & KEY_L))
			to = (at + n - 1) % n;
		if (shoulder(x + total + 14, "R") || (uiIn().down & KEY_R))
			to = (at + 1) % n;
	}
	for (int i = 0; i < n; i++)
	{
		const float w = uiTextWidth(names[i], scale) + 44;
		if (i == at)
		{
			const u32 on = fade(kBronze, 0.55f), off = fade(kBronze, 0.0f);
			C2D_DrawTriangle(x, 62, on, x + w, 62, on, x, 12, off, 0.5f);
			C2D_DrawTriangle(x, 12, off, x + w, 62, on, x + w, 12, off, 0.5f);
			uiRect(x, 60, w, 3, kGold);
		}
		text(x + w / 2, 31 - lh / 2, scale, i == at ? kBone : kAsh, names[i], 0);
		if (uiHit(x, 0, w, 62) && i != at)
			to = i;
		x += w;
	}
	return to;
}

int filters(const std::vector<std::string>& names, int at, float x, float y, float w, bool focused)
{
	const int n = (int)names.size();
	if (focused && (uiIn().down & KEY_LEFT))
		at = (at + n - 1) % n;
	if (focused && (uiIn().down & KEY_RIGHT))
		at = (at + 1) % n;
	const float each = w / n;
	uiRect(x, y, w, 34, fade(kNight, 0.5f));
	for (int i = 0; i < n; i++)
	{
		float scale = 0.66f;
		while (scale > 0.4f && uiTextWidth(names[i], scale) > each - 8)
			scale -= 0.03f;
		const float fx = x + i * each;
		if (i == at)
			uiRect(fx, y, each, 34, fade(kBronze, focused ? 0.75f : 0.35f));
		text(fx + each / 2, y + 17 - uiLineHeight(scale) / 2, scale, i == at ? kBone : kAsh, names[i], 0);
		if (uiHit(fx, y - 4, each, 42))
			at = i;
	}
	uiRect(x, y + 34, w, 1, fade(kBronze, focused ? 1.0f : 0.5f));
	return at;
}

static float s_hintsEnd = kMargin;      // (where the last hints ended: selectHint goes on from there)

void hints(const std::vector<Hint>& list, const std::string& right)
{
	uiRect(0, kH - 46, kW, 46, fade(kNight, 0.97f));       // (a window's over another's: the one under it doesn't show)
	uiRect(0, kH - 46, kW, 1, fade(kBronze, 0.8f));
	// Too long for the row (with the right-hand text and room for a Select hint): smaller text, closer together
	float words = 0.0f, fixed = 0.0f;
	for (auto& h : list)
		if (!h.what.empty())
			words += uiTextWidth(h.what, 0.66f), fixed += 28.0f + 24.0f;
	const float room = kW - 2 * kMargin - (right.empty() ? 0.0f : uiTextWidth(right, 0.62f) + 24.0f) - 140.0f;
	s_hintScale = 0.66f, s_hintGap = 24.0f;
	if (words + fixed > room && words > 0.0f)
	{
		s_hintGap = 14.0f;
		const float fixedTight = fixed - list.size() * 10.0f;
		s_hintScale = std::max(0.46f, 0.66f * std::min(1.0f, (room - fixedTight) / words));
	}
	float x = kMargin;
	for (auto& h : list)
		if (!h.what.empty())
			x = hint(h.b, x, kH - 23 - uiLineHeight(s_hintScale) / 2, h.what);
	s_hintsEnd = x;
	s_hintScale = 0.66f, s_hintGap = 24.0f;
	if (!right.empty())
		text(kW - kMargin, kH - 23 - uiLineHeight(0.62f) / 2, 0.62f, kAsh, right, 1);
}

bool selectHint(const std::string& what)
{
	if (what.empty())
		return false;
	const float x = s_hintsEnd, tagScale = 0.46f, scale = 0.66f;
	const std::string tag = "SELECT";
	const float tw = uiTextWidth(tag, tagScale) + 12;
	uiRect(x, kH - 23 - 10, tw, 20, fade(kAsh, 0.30f));
	text(x + 6, kH - 23 - uiLineHeight(tagScale) / 2, tagScale, kBone, tag);
	text(x + tw + 8, kH - 23 - uiLineHeight(scale) / 2, scale, kBone, what);
	const float whole = tw + 8 + uiTextWidth(what, scale);
	s_hintsEnd = x + whole + 24;
	return uiHit(x - 4, kH - 46, whole + 8, 46);
}

void scrollbar(float x, float y, float h, float scroll, float content)
{
	if (content <= h + 0.5f)
		return;
	uiRect(x, y, 4, h, fade(kAsh, 0.20f));
	uiRect(x, y + h * scroll / content, 4, std::max(18.0f, h * h / content), kBronze);
}

// Text cut to fit a width with "..." after it: the longest start that fits, found by halves (cut a letter at a time,
// each try measured whole, a quest's first journal entry under its title took 100 ms a frame of the journal)
static std::string fitted(const std::string& s, float scale, float room)
{
	if (uiTextWidth(s, scale) <= room)
		return s;
	std::string t = s.substr(0, std::min<size_t>(s.size(), 240));
	size_t lo = 1, hi = t.size();
	while (lo < hi)
	{
		const size_t mid = (lo + hi + 1) / 2;
		if (uiTextWidth(t.substr(0, mid) + "...", scale) <= room)
			lo = mid;
		else
			hi = mid - 1;
	}
	while (lo > 1 && (t[lo - 1] & 0xC0) == 0x80)
		lo--;                              // (not inside a letter of two bytes or more)
	return t.substr(0, lo) + "...";
}

int rows(UiList& list, float x, float y, float w, float h, float rowH, const std::vector<Row>& items, bool keys, bool* above)
{
	const UiInput& in = uiIn();
	const int n = (int)items.size();
	list.selected = std::max(0, std::min(list.selected, n - 1));
	int chosen = -1;
	if (keys && n > 0)
	{
		int to = list.selected;
		if (in.down & KEY_DOWN)
			to = std::min(n - 1, to + 1);
		if (in.down & KEY_UP)
		{
			if (to == 0 && above && !(uiRepeated() & KEY_UP))
				*above = true;
			to = std::max(0, to - 1);
		}
		if (to != list.selected)
			list.shownSel = -1;
		list.selected = to;
		if (in.down & KEY_A)
			chosen = to;
	}
	const float content = n * rowH;
	if (in.touching && in.touchX >= x && in.touchX < x + w && in.touchY >= y && in.touchY < y + h)
		list.scroll -= in.dragDY;
	if (keys)
		list.scroll += uiStickScroll() * 2.0f;
	if (list.shownSel != list.selected)
	{
		list.scroll = std::min(std::max(list.scroll, list.selected * rowH + rowH - h), list.selected * rowH);
		list.shownSel = list.selected;
	}
	list.scroll = std::max(0.0f, std::min(list.scroll, content - h));
	C2D_Clip(x, y, w, h);
	const float scale = rowH >= 48 ? 0.80f : 0.70f, lh = uiLineHeight(scale), icon = rowH - 12;
	for (int i = 0; i < n; i++)
	{
		const float ry = y + i * rowH - list.scroll;
		if (ry + rowH < y || ry > y + h)
			continue;
		const Row& r = items[i];
		const bool on = i == list.selected;
		if (on)
		{
			const u32 a = fade(kBronze, keys ? 0.66f : 0.30f), b = fade(kBronze, keys ? 0.16f : 0.06f);
			C2D_DrawTriangle(x, ry, a, x + w, ry, b, x, ry + rowH - 2, a, 0.5f);
			C2D_DrawTriangle(x, ry + rowH - 2, a, x + w, ry, b, x + w, ry + rowH - 2, b, 0.5f);
			if (keys)
				uiRect(x, ry, 3, rowH - 2, kGold);
		}
		float tx = x + 14;
		if (r.icon >= 0)
		{
			uiIcon(r.icon, tx, ry + 5, icon);
			tx += icon + 12;
		}
		if (r.mark)
		{
			uiDisc(tx + 5, ry + rowH / 2 - 1, 4, kGold);
			tx += 18;
		}
		const float ns = scale * 0.82f, nw = r.note.empty() ? 0.0f : uiTextWidth(r.note, ns) + 14;
		const std::string t = fitted(r.text, scale, x + w - 14 - nw - tx);
		if (r.sub.empty())
			text(tx, ry + (rowH - 2 - lh) / 2, scale, r.dim ? fade(kAsh, 0.6f) : on ? kBone : kGold, t);
		else
		{
			// two lines: the text, and under it the sub, smaller and dim (a quest's title and how it began)
			const float ss = scale * 0.78f, sl = uiLineHeight(ss), top = ry + (rowH - 2 - lh - sl) / 2;
			text(tx, top, scale, r.dim ? fade(kAsh, 0.6f) : on ? kBone : kGold, t);
			const std::string u = fitted(r.sub, ss, x + w - 14 - tx);
			text(tx, top + lh, ss, fade(kAsh, r.dim ? 0.5f : 0.85f), u);
		}
		if (!r.note.empty())
			text(x + w - 14, ry + (rowH - 2 - uiLineHeight(ns)) / 2, ns, on ? kBone : kAsh, r.note, 1);
		if (uiHit(x, std::max(ry, y), w, std::min(ry + rowH, y + h) - std::max(ry, y)))
		{
			if (on)
				chosen = i;
			list.selected = list.shownSel = i;
		}
	}
	C2D_ClipOff();
	scrollbar(x + w + 4, y, h, list.scroll, content);
	return chosen;
}

int grid(UiGrid& g, float x, float y, float w, float h, float cell, const std::vector<UiGridItem>& items, bool keys, bool* above)
{
	const UiInput& in = uiIn();
	const int n = (int)items.size(), cols = std::max(1, (int)(w / cell));
	g.selected = std::max(0, std::min(g.selected, n - 1));
	int chosen = -1;
	const int was = g.selected;
	if (keys && n > 0)
	{
		int to = g.selected;
		if ((in.down & KEY_RIGHT) && to + 1 < n) to++;
		if ((in.down & KEY_LEFT) && to > 0) to--;
		if (in.down & KEY_DOWN) to = to + cols < n ? to + cols : to / cols < (n - 1) / cols ? n - 1 : to;
		if (in.down & KEY_UP)
		{
			if (to < cols && above && !(uiRepeated() & KEY_UP))
				*above = true;
			to = to >= cols ? to - cols : to;
		}
		g.selected = to;
		if (in.down & KEY_A)
			chosen = to;
	}
	const float content = ((n + cols - 1) / cols) * cell;
	if (in.touching && in.touchX >= x && in.touchX < x + w && in.touchY >= y && in.touchY < y + h)
		g.scroll -= in.dragDY;
	if (keys)
		g.scroll += uiStickScroll() * 2.0f;
	if (g.selected != was)
		g.scroll = std::min(std::max(g.scroll, (g.selected / cols + 1) * cell - h), (g.selected / cols) * cell);
	g.scroll = std::max(0.0f, std::min(g.scroll, content - h));
	C2D_Clip(x, y, w, h);
	for (int i = 0; i < n; i++)
	{
		const float cx = x + (i % cols) * cell, cy = y + (i / cols) * cell - g.scroll;
		if (cy + cell < y || cy > y + h)
			continue;
		const UiGridItem& it = items[i];
		const bool worn = it.flags & UIGRID_EQUIPPED, magic = it.flags & UIGRID_MAGIC, on = i == g.selected;
		uiRect(cx + 2, cy + 2, cell - 4, cell - 4, on && keys ? fade(kBronze, 0.60f) : worn ? C2D_Color32(74, 54, 26, 235) : C2D_Color32(30, 26, 21, 225));
		if (magic)
			uiPiecePart("menu_icon_magic", cx + 2, cy + 2, cell - 4, cell - 4, 44.0f / 64.0f);
		const float pad = cell * 0.14f;
		if (!uiIcon(it.icon, cx + pad, cy + pad, cell - 2 * pad))
			text(cx + cell / 2, cy + cell / 2 - uiLineHeight(0.56f) / 2, 0.56f, kAsh, it.label.substr(0, 5), 0);
		if (it.flags & UIGRID_DIM)
			uiRect(cx + 2, cy + 2, cell - 4, cell - 4, C2D_Color32(0, 0, 0, 150));
		if (worn)
			uiRect(cx + 2, cy + cell - 5, cell - 4, 3, kGold);
		if (it.count > 1)
			text(cx + cell - 7, cy + cell - uiLineHeight(0.56f) - 5, 0.56f, kBone,
				it.count > 9999 ? std::to_string(it.count / 1000) + "k" : std::to_string(it.count), 1);
		if (on)
		{
			const u32 c = keys ? kGold : fade(kGold, 0.45f);
			uiRect(cx + 1, cy + 1, cell - 2, 2, c);
			uiRect(cx + 1, cy + cell - 3, cell - 2, 2, c);
			uiRect(cx + 1, cy + 1, 2, cell - 2, c);
			uiRect(cx + cell - 3, cy + 1, 2, cell - 2, c);
		}
		if (uiHit(cx, std::max(cy, y), cell, std::min(cy + cell, y + h) - std::max(cy, y)))
		{
			if (on)
				chosen = i;
			g.selected = i;
		}
	}
	C2D_ClipOff();
	scrollbar(x + cols * cell + 4, y, h, g.scroll, content);
	return chosen;
}

void heading(const std::string& title, const std::string& note)
{
	uiRect(0, 0, kW, kH, fade(kNight, 0.72f));
	float ts = 1.0f;
	const float nw = note.empty() ? 0.0f : uiTextWidth(note, 0.70f) + 30;
	while (ts > 0.6f && uiTextWidth(title, ts) > kW - 2 * kMargin - nw)
		ts -= 0.04f;
	text(kMargin, 20, ts, kBone, title);
	if (!note.empty())
		text(kW - kMargin, 27, 0.70f, kGold, note, 1);
	uiRect(kMargin, 60, kW - 2 * kMargin, 1, fade(kBronze, 0.9f));
}
}
