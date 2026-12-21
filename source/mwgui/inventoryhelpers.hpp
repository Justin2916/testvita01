#pragma once

// What the inventory and magic screens share
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <string>

extern const char* kQuickHint;

// The button that casts, and how a quick key is pressed, in the active layout
static inline std::string castHint() { if (vitaControls()) return "ready magic, then attack"; return g_controlLayout != CONTROLS_CLASSIC ? "L to cast" : "Y, then R to cast"; }

// A list's search: true when q (any case) stands anywhere in text; an empty q finds everything
static inline bool searchHit(const std::string& q, const std::string& text)
{
	if (q.empty()) return true;
	if (q.size() > text.size()) return false;
	for (size_t i = 0; i + q.size() <= text.size(); i++)
	{
		size_t k = 0;
		while (k < q.size() && std::tolower((unsigned char)text[i + k]) == std::tolower((unsigned char)q[k])) k++;
		if (k == q.size()) return true;
	}
	return false;
}
// What the Select hint says while a search is on
static inline std::string searchLabel(const std::string& q) { return "Search: \"" + (q.size() > 18 ? q.substr(0, 17) + "..." : q) + "\""; }
// An item the search finds by its name
static inline bool itemSearched(const Object* o, const std::string& q) { return q.empty() || (o && searchHit(q, o->name.str())); }
