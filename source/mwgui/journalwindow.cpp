// The journal screen: entries by questline, pages
#include <algorithm>
#include "platform/pad.hpp"
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "components/debug/debuglog.hpp"
#include "mwgui/windowmanagerimp.hpp"
#include "mwbase/session.hpp"
#include "mwgui/brand.hpp"

// The questlines the journal's entries can be narrowed to, told apart by the start of the quest's id (A1_ / B5_ / C3_
// main quest, MG_ Mages Guild ...); every other quest is "Other"
static const struct { const char* name; const char* prefixes; } kQuestLines[] = {
	{ "Main Quest", "a1_ a2_ b1_ b2_ b2a b2b b2c b3_ b4_ b5_ b6_ b7_ b8_ c0_ c2_ c3_ cx_" },
	{ "Blades", "blades_" }, { "Fighters Guild", "fg_" }, { "Mages Guild", "mg_" }, { "Thieves Guild", "tg_" },
	{ "Morag Tong", "mt_" }, { "Imperial Legion", "il_" }, { "Imperial Cult", "ic" }, { "Tribunal Temple", "tt_" },
	{ "House Hlaalu", "hh_" }, { "House Redoran", "hr_" }, { "House Telvanni", "ht_" }, { "Daedric Quests", "da_" },
	{ "Vampires", "va_" },
	// (Tribunal's, with the add-on: its main quest TR_ / TR05_ ..., Mournhold's own MS_ and Calvus's Merc_)
	{ "Tribunal", "tr_ tr0" }, { "Mournhold", "ms_ merc_" },
	// (Bloodmoon's: its main quest and Solstheim's BM_, Raven Rock's CO_ and Colony_update)
	{ "Bloodmoon", "bm_" }, { "Raven Rock", "co_ colony_" }, { "Other", "" },
};
static const int kQuestLineCount = (int)(sizeof(kQuestLines) / sizeof(kQuestLines[0]));
static const int kJournalPageEntries = 10;

// The questline of a quest (lowercase id): the index in kQuestLines
static int questLine(const std::string& quest)
{
	for (int i = 0; i < kQuestLineCount - 1; i++)
	{
		const char* p = kQuestLines[i].prefixes;
		while (*p)
		{
			const char* e = strchr(p, ' ');
			size_t n = e ? (size_t)(e - p) : strlen(p);
			// ("ic" is followed by the quest's number: IC0_ ... IC30_)
			if (quest.compare(0, n, p, n) == 0 && (n != 2 || (quest.size() > 2 && (isdigit((u8)quest[2]) || quest[2] == '_'))))
				return i;
			p += n;
			while (*p == ' ')
				p++;
		}
	}
	return kQuestLineCount - 1;
}

void Session::drawJournal()
{
	if (journalCat > kQuestLineCount)
		journalCat = 0;               // (the Vita's Active quests)
	header(w.game.gmst("sjournal", "Journal"));
	// Entries / Topics (L / R or tap), and Search
	const UiInput& in = uiIn();
	int tab = journalTab;
	if ((in.down & (KEY_L | KEY_R)) && !journalPicking) tab = 1 - tab;
	if (uiButton(4, 24, 100, 18, "Entries", tab == 0) && !journalPicking) tab = 0;
	if (uiButton(108, 24, 100, 18, w.game.gmst("stopics", "Topics"), tab == 1) && !journalPicking) tab = 1;
	// Search (tap: the system keyboard): the topics whose name holds the text, the entries that do
	// (A belongs to the text's links and the topic index, so neither the tabs nor Search answer it)
	bool searching = !journalSearch.empty();
	if (uiButton(212, 24, searching ? 82 : 104, 18, searching ? journalSearch : "Search", searching) && !(in.down & KEY_A)
		&& !journalPicking)
	{
		playSound(-1, "Menu Click");
		wantText = TEXT_SEARCH;
	}
	// one tap on the X empties the search again
	if (searching && uiButton(298, 24, 18, 18, "", false) && !journalPicking)
	{
		playSound(-1, "Menu Click");
		journalSearch.clear();
	}
	if (searching)       // (the letter drawn by hand: the glyph sits a pixel right of a centred X)
		uiText(298 + (18 - uiTextWidth("X", 0.5f)) / 2 - 1.0f, 24 + (18 - uiLineHeight(0.5f)) / 2, 0.5f, col::text, "X");
	if (tab != journalTab)
	{
		journalTab = tab;
		list2 = UiList();
		journalTopic.clear();
	}
	std::string find = lower(journalSearch);
	auto found = [&](const std::string& text) { return find.empty() || lower(text).find(find) != std::string::npos; };
	// The topics the journal has are links in its text, and open that topic (OpenMW's JournalBooks); the page is
	// built and laid out again only when what it shows changes
	std::vector<std::string> topics, topicKeys, topicIds;
	for (auto& t : w.topicLog)
	{
		topics.push_back(t.first);
		topicKeys.push_back(lower(w.game.topicKeyword(t.first)));
		topicIds.push_back(lower(t.first));
	}
	auto page = [&](const std::string& key, auto build, size_t skip) {
		long rev = (long)(std::hash<std::string>()(key + "|" + std::to_string(w.journal.size()) + "|"
			+ std::to_string(w.topicLog.size())) & 0x7fffffff);
		std::string text;
		std::vector<UiLink> links;
		if (rev != journalText.revision)
		{
			HyperText h = dialogueHyperText(w.game, build(), topicKeys, topicIds);
			text = h.text;
			for (auto& m : h.links)
				if (m.begin >= skip)
					links.push_back({ m.begin, m.end, m.keyword });
		}
		uiPanel(4, 44, 312, 160);
		int hit = uiLinkTextBox(journalText, rev, 6, 46, 308, 156, text, links, 0.5f, !journalPicking);
		if (hit >= 0 && hit < (int)topics.size() && !journalPicking)
		{
			playSound(-1, "Menu Click");
			journalTab = 1;
			journalTopic = topics[hit];
			list2 = UiList();
			logf("journal: link to %s", journalTopic.c_str());
		}
	};
	auto entryText = [&](const JournalLine& l) {
		auto j = w.game.journals.find(l.quest);
		// the quest's name (its "quest name" INFO); Morrowind.esm has none, and the id is no title
		std::string title = j != w.game.journals.end() ? j->second.title : "";
		return (title.empty() ? "" : title + "\n") + dialogueSubstitute(w, l.text, -1);
	};
	int pages = 1;
	if (journalTab == 0)
	{
		// ZL / ZR: the questline before / after, past those with no entries (here, before the list below is
		// built, so the page shows the new one at once)
		if (!journalPicking && journalCatCount.size() == (size_t)kQuestLineCount + 1 && (in.down & (KEY_ZL | KEY_ZR)))
		{
			do
				journalCat = (journalCat + ((in.down & KEY_ZR) ? 1 : kQuestLineCount)) % (kQuestLineCount + 1);
			while (journalCat != 0 && journalCatCount[journalCat] == 0);
			journalPage = 0;
		}
		// The entries in the questline and the search, newest first, worked out again only when one of them changes
		long key = (long)(std::hash<std::string>()(std::to_string(journalCat) + "|" + find + "|"
			+ std::to_string(w.journal.size())) & 0x7fffffff);
		if (key != journalShownKey)
		{
			journalShownKey = key;
			journalShown.clear();
			journalCatCount.assign(kQuestLineCount + 1, 0);
			for (int i = (int)w.journal.size() - 1; i >= 0; i--)
			{
				int line = questLine(lower(w.journal[i].quest));
				if (!find.empty() && !found(entryText(w.journal[i])))
					continue;
				journalCatCount[0]++;
				journalCatCount[line + 1]++;
				if (journalCat == 0 || journalCat == line + 1)
					journalShown.push_back(i);
			}
		}
		pages = std::max(1, ((int)journalShown.size() + kJournalPageEntries - 1) / kJournalPageEntries);
		// Y / X: the page before / after (the D-pad belongs to the text's links)
		if (!journalPicking && (in.down & KEY_Y) && journalPage > 0)
			journalPage--;
		if (!journalPicking && (in.down & KEY_X) && journalPage < pages - 1)
			journalPage++;
		journalPage = std::max(0, std::min(journalPage, pages - 1));
		page("entries|" + std::to_string(journalCat) + "|" + std::to_string(journalPage) + "|" + find, [&]() {
			std::string text;
			for (int k = journalPage * kJournalPageEntries; k < (int)journalShown.size() && k < (journalPage + 1) * kJournalPageEntries; k++)
				text += entryText(w.journal[journalShown[k]]) + "\n\n";
			if (text.empty())
				text = !find.empty() ? "Nothing found." : w.journal.empty() ? "No entries yet." : "No entries for this questline.";
			return text;
		}, 0);
	}
	else if (journalTopic.empty())
	{
		// the topics heard about, alphabetically
		std::vector<std::string> names;
		for (auto& t : topics)
			if (found(t))
				names.push_back(t);
		if (names.empty())
			uiTextCentered(160, 110, 0.45f, col::textDim, topics.empty() ? "No topics yet." : "Nothing found.");
		int pick = uiList(list2, 4, 44, 312, 160, names, 0.45f, true);
		if (pick >= 0 && pick < (int)names.size())
			journalTopic = names[pick];
	}
	else
	{
		// the topic's name above what was said about it; the name itself is no link
		page("topic|" + journalTopic, [&]() {
			std::string text = journalTopic + "\n\n";
			for (auto& l : w.topicLog[journalTopic])
				text += l + "\n\n";
			return text;
		}, journalTopic.size());
	}
	// The questline list, over the page: every questline with entries, how many each
	if (journalTab == 0 && journalPicking)
	{
		std::vector<std::string> rows;
		std::vector<int> cats;
		for (int c = 0; c <= kQuestLineCount; c++)
			if (c == 0 || journalCatCount[c] > 0)
			{
				rows.push_back(std::string(c == 0 ? "All Quests" : kQuestLines[c - 1].name) + "  (" + std::to_string(journalCatCount[c]) + ")");
				cats.push_back(c);
			}
		uiRect(4, 44, 312, 160, C2D_Color32(0, 0, 0, 255));      // (the page under it hidden)
		uiFrame(4, 44, 312, 160);
		int pick = uiList(journalCatList, 6, 46, 308, 156, rows, 0.5f, true);
		if (pick >= 0 && pick < (int)cats.size())
		{
			playSound(-1, "Menu Click");
			journalCat = cats[pick];
			journalPage = 0;
			journalPicking = false;
		}
		else if (in.down & KEY_B)
			journalPicking = false;
		uiConsume(KEY_A | KEY_B | KEY_UP | KEY_DOWN);
	}
	// the buttons below are for touch and B: the D-pad and A choose and open the links above
	if (journalTab == 1 && !journalTopic.empty())
	{
		int b = -1;
		std::string labels[2] = { w.game.gmst("sback", "Back"), w.game.gmst("sclose", "Close") };
		for (int i = 0; i < 2; i++)
			if (uiButton(4 + i * 158, 208, 154, 28, labels[i], false))
				b = i;
		if (b == 0 || (in.down & KEY_B))
			journalTopic.clear();
		else if (b == 1)
			closeScreen();
		return;
	}
	if (journalTab == 0)
	{
		// The questline (tap: the list of them), the page before / after, Close
		std::string cat = journalCat == 0 ? "All Quests" : kQuestLines[journalCat - 1].name;
		if (uiButton(4, 208, 118, 28, cat, journalPicking))
		{
			playSound(-1, "Menu Click");
			journalPicking = !journalPicking;
			// (the list opens on the questline shown)
			journalCatList = UiList();
			for (int c = 1; c <= journalCat; c++)
				journalCatList.selected += journalCatCount[c] > 0 || c == journalCat;
		}
		auto arrow = [&](float bx, bool right, bool enabled) {
			bool hit = uiButton(bx, 208, 32, 28, "", false, enabled);
			u32 c = enabled ? col::text : col::textDim;
			for (int k = 0; k < 5; k++)     // a small triangle, drawn by hand as the map's - and +
				uiRect(right ? bx + 13 + k : bx + 18 - k, 222 - (4 - k), 1, (4 - k) * 2 + 1, c);
			return hit;
		};
		// (the pages are the entries': the questline list over them has none, it scrolls)
		if (!journalPicking)
		{
			if (arrow(126, false, journalPage > 0))
			{
				playSound(-1, "Menu Click");
				journalPage--;
			}
			uiTextCentered(180, 208 + (28 - uiLineHeight(0.45f)) / 2, 0.45f, col::text,
				std::to_string(journalPage + 1) + "/" + std::to_string(pages));
			if (arrow(202, true, journalPage < pages - 1))
			{
				playSound(-1, "Menu Click");
				journalPage++;
			}
		}
		if ((uiButton(238, 208, 78, 28, w.game.gmst("sclose", "Close"), false) || (in.down & KEY_B)) && !journalPicking)
			closeScreen();
		return;
	}
	if (uiButton(4, 208, 312, 28, w.game.gmst("sclose", "Close"), false) || (in.down & KEY_B))
		closeScreen();
}

// The Vita's (a tab of mwgui/menus.cpp), as OpenMW's journal in our style. Quests: the lists at the left (Active, All,
// the whole journal by date, the questlines); one chosen, its quests by title (how each began under it), the page at
// the right the highlighted quest's whole history. Topics: the letters, then a letter's topics. Right or Cross goes into
// the page, whose topics are links; Circle back a step
void Session::wideJournal()
{
	namespace B = Brand;
	const UiInput& in = uiIn();
	const std::string find = lower(journalSearch);
	const int tab = B::filters({ "Quests", w.game.gmst("stopics", "Topics") }, journalTab, 24, B::kTop, 272, menuAbove);
	if (tab != journalTab)
	{
		journalTab = tab;
		journalTopic.clear();
		journalQuest.clear();
		list2 = journalCatList = UiList();
		journalPicking = journalInCat = false;
		journalLetter = 0;
		playSound(-1, "Menu Click");
	}
	if (menuAbove && (in.down & (KEY_DOWN | KEY_A)))
	{
		menuAbove = false;
		uiConsume(KEY_DOWN | KEY_A);
	}
	std::vector<std::string> topics, topicKeys, topicIds;
	for (auto& t : w.topicLog)
	{
		topics.push_back(t.first);
		topicKeys.push_back(lower(w.game.topicKeyword(t.first)));
		topicIds.push_back(lower(t.first));
	}
	auto entryText = [&](const JournalLine& l) {
		auto j = w.game.journals.find(l.quest);
		const std::string title = j != w.game.journals.end() ? j->second.title : "";
		return (title.empty() ? "" : title + "\n") + dialogueSubstitute(w, l.text, -1);
	};
	// The quests by title, worked out again when the journal or what's finished changes
	const long qkey = (long)(std::hash<std::string>()(std::to_string(w.journal.size()) + "|" + std::to_string(w.questFinished.size())) & 0x7fffffff);
	if (qkey != journalQuestsKey)
	{
		journalQuestsKey = qkey;
		journalQuests.clear();
		std::unordered_map<std::string, int> at;
		for (int i = 0; i < (int)w.journal.size(); i++)
		{
			const std::string quest = lower(w.journal[i].quest);
			auto j = w.game.journals.find(quest);
			if (j == w.game.journals.end() || j->second.title.empty())
				continue;                          // (untitled: OpenMW doesn't list them either)
			const std::string key = lower(j->second.title);
			auto it = at.find(key);
			if (it == at.end())
			{
				it = at.emplace(key, (int)journalQuests.size()).first;
				JournalQuest q;
				q.title = j->second.title;
				q.first = dialogueSubstitute(w, w.journal[i].text, -1);
				q.line = questLine(quest);
				journalQuests.push_back(q);
			}
			JournalQuest& q = journalQuests[it->second];
			q.lines.push_back(i);
			q.done = q.done || w.questFinished.count(quest);
		}
		std::sort(journalQuests.begin(), journalQuests.end(), [](const JournalQuest& a, const JournalQuest& b) { return lower(a.title) < lower(b.title); });
	}
	// The lists: kActive the quests not done, 0 all of them, kByDate every entry newest first, 1 + a questline's index
	const int kActive = kQuestLineCount + 1, kByDate = kQuestLineCount + 2;
	auto inList = [&](const JournalQuest& q, int cat) {
		return cat == kActive ? !q.done : cat == 0 || q.line == cat - 1;
	};
	const long key = (long)(std::hash<std::string>()("wide|" + find + "|" + std::to_string(w.journal.size())) & 0x7fffffff);
	if (key != journalShownKey)
	{
		journalShownKey = key;
		journalShown.clear();
		for (int i = (int)w.journal.size() - 1; i >= 0; i--)
			if (find.empty() || lower(entryText(w.journal[i])).find(find) != std::string::npos)
				journalShown.push_back(i);
	}
	// The topics by their first letter (anything else: #)
	auto letterOf = [](const std::string& t) {
		const int c = t.empty() ? '#' : toupper((u8)t[0]);
		return (char)(c >= 'A' && c <= 'Z' ? c : '#');
	};
	// ---- the list. (journalPicking: here, that the D-pad is in the page)
	const float ly = B::kTop + 44, lh = B::kFoot - ly;
	const bool inPage = journalPicking && !menuAbove;
	std::vector<B::Row> rows;
	bool above = false;
	int pages = 1;
	std::string letterPage;           // the letters shown: the lit one's topics
	std::string listPage;             // a list lit, not chosen: its quests' titles
	std::vector<UiLink> listDone;     // (the done ones' lines in it, dimmed as in the list itself)
	if (journalTab == 0)
	{
		// The lists stay at the left throughout; one chosen, the right side has its quests, then a quest's history
		std::vector<int> cats = { kActive, 0, kByDate };
		std::vector<int> count(kQuestLineCount + 3, 0);
		for (auto& q : journalQuests)
		{
			count[0]++;
			count[kActive] += !q.done;
			count[q.line + 1]++;
		}
		count[kByDate] = (int)journalShown.size();
		for (int c = 1; c <= kQuestLineCount; c++)
			if (count[c] > 0)
				cats.push_back(c);
		for (int c : cats)
			rows.push_back({ c == kActive ? "Active quests" : c == 0 ? "All quests" : c == kByDate ? "By date"
				: kQuestLines[c - 1].name, c == kByDate ? "" : std::to_string(count[c]) });
		const int pick = B::rows(journalCatList, 24, ly, 272, lh, 38, rows, !journalInCat && !inPage && !menuAbove, &above);
		const int cat = cats[std::max(0, std::min(journalCatList.selected, (int)cats.size() - 1))];
		if (cat != journalCat)
		{
			journalCat = cat;
			journalPage = 0;
			journalInCat = journalPicking = false;   // (another list touched: back to it)
			list2 = UiList();
		}
		if (cat == kByDate)
		{
			pages = std::max(1, ((int)journalShown.size() + kJournalPageEntries - 1) / kJournalPageEntries);
			journalPage = std::max(0, std::min(journalPage, pages - 1));
		}
		else
		{
			for (auto& q : journalQuests)
				if (inList(q, cat))
				{
					const size_t at = listPage.size();
					listPage += q.title + (q.done ? "  (done)\n" : "\n");
					if (q.done)
						listDone.push_back({ at, listPage.size() - 1, kUiDimText });
				}
			if (listPage.empty())
				listPage = cat == kActive ? "No quests under way." : "No quests yet.";
		}
		// Cross (or Right) on a list: its quests at the right; on the whole journal, into its pages
		if (!journalInCat && !inPage && !menuAbove && (pick >= 0 || ((in.down & KEY_RIGHT) && cat != kByDate)))
		{
			if (cat == kByDate)
				journalPicking = true;
			else
			{
				journalInCat = true;
				journalQuest.clear();
				list2 = UiList();
			}
			uiConsume(KEY_A | KEY_RIGHT);
			playSound(-1, "Menu Click");
		}
	}
	else if (journalLetter == 0 && !journalTopicWanted)
	{
		// The letters first (Tribunal's journal's index): those with no topic dimmed
		std::string have;
		for (auto& t : topics)
			if (have.find(letterOf(t)) == std::string::npos)
				have += letterOf(t);
		std::vector<UiGridItem> letters;
		std::string order;
		for (char c = 'A'; c <= 'Z'; c++)
			order += c;
		if (have.find('#') != std::string::npos)
			order += '#';
		for (char c : order)
			letters.push_back({ -1, 0, have.find(c) == std::string::npos ? (u32)UIGRID_DIM : 0u, std::string(1, c) });
		const int pick = B::grid(journalLetters, 24, ly, 272, lh, 54, letters, !menuAbove, &above);
		const char lit = order[std::max(0, std::min(journalLetters.selected, (int)order.size() - 1))];
		if (pick >= 0 && have.find(order[pick]) != std::string::npos)
		{
			journalLetter = order[pick];
			list2 = UiList();
			uiConsume(KEY_A);
			playSound(-1, "Menu Click");
		}
		// (the page: the lit letter's topics, each a link)
		journalTopic.clear();
		letterPage = std::string(1, lit) + "\n\n";
		for (auto& t : topics)
			if (letterOf(t) == lit)
				letterPage += t + "\n";
	}
	else
	{
		if (journalTopicWanted && !journalTopic.empty())
			journalLetter = letterOf(journalTopic);
		std::vector<std::string> names;
		for (auto& t : topics)
			if (letterOf(t) == journalLetter && (find.empty() || lower(t).find(find) != std::string::npos))
			{
				names.push_back(t);
				rows.push_back({ t });
			}
		B::rows(list2, 24, ly, 272, lh, 38, rows, !inPage && !menuAbove, &above);
		// (a link followed in the page: the list goes to its topic)
		if (!journalTopic.empty() && journalTopicWanted)
			for (size_t i = 0; i < names.size(); i++)
				if (names[i] == journalTopic)
					list2.selected = (int)i, list2.shownSel = -1;
		journalTopicWanted = false;
		journalTopic = names.empty() ? "" : names[std::max(0, std::min(list2.selected, (int)names.size() - 1))];
	}
	if (above)
		menuAbove = true;
	// ---- the page
	const float px = 322, py = B::kTop, pw = B::kW - 24 - px, ph = B::kFoot - py;
	B::plate(px, py, pw, ph, 0.62f);
	uiRect(px, py, pw, 1, B::fade(inPage ? B::kGold : B::kBronze, 0.9f));
	const bool byDate = journalTab == 0 && journalCat == kByDate;
	const bool questRows = journalTab == 0 && journalInCat && !journalPicking;    // the chosen list's quests, at the right
	if (questRows)
	{
		std::vector<const JournalQuest*> shown;
		std::vector<B::Row> qrows;
		for (auto& q : journalQuests)
			if (inList(q, journalCat))
			{
				shown.push_back(&q);
				B::Row r = { q.title };
				r.sub = q.first;
				r.dim = q.done;
				qrows.push_back(r);
			}
		if (qrows.empty())
			B::text(px + pw / 2, py + 30, 0.76f, B::kAsh, journalCat == kActive ? "No quests under way." : "No quests yet.", 0);
		const int qp = B::rows(list2, px + 8, py + 8, pw - 24, ph - 16, 54, qrows, !menuAbove);
		journalQuest = shown.empty() ? "" : shown[std::max(0, std::min(list2.selected, (int)shown.size() - 1))]->title;
		if (qp >= 0 && !journalQuest.empty())
		{
			journalPicking = true;            // its history, in the page
			uiConsume(KEY_A);
			playSound(-1, "Menu Click");
		}
	}
	const std::string what = journalTab == 1 ? (!letterPage.empty() ? "wide letter|" + letterPage : "wide topic|" + journalTopic)
		: byDate ? "wide date|" + std::to_string(journalPage) + "|" + find
		: journalInCat ? "wide quest|" + journalQuest : "wide list|" + listPage;
	const long rev = (long)(std::hash<std::string>()(what + "|" + std::to_string(w.journal.size()) + "|" + std::to_string(w.topicLog.size())
		+ "|" + std::to_string(journalQuestsKey)) & 0x7fffffff);
	std::string text;
	std::vector<UiLink> links;
	if (rev != journalText.revision)
	{
		size_t skip = 0;
		if (byDate)
			for (int k = journalPage * kJournalPageEntries; k < (int)journalShown.size() && k < (journalPage + 1) * kJournalPageEntries; k++)
				text += entryText(w.journal[journalShown[k]]) + "\n\n";
		else if (journalTab == 0 && !journalInCat)
		{
			text = listPage;
			skip = text.size();           // (the titles no links)
		}
		else if (journalTab == 0)
		{
			for (auto& q : journalQuests)
				if (q.title == journalQuest)
				{
					text = q.title + (q.done ? "  (done)" : "") + "\n\n";
					skip = text.size();
					for (int i : q.lines)
						text += dialogueSubstitute(w, w.journal[i].text, -1) + "\n\n";
				}
		}
		else if (!letterPage.empty())
		{
			text = letterPage;
			skip = 1;                 // (the letter itself no link)
		}
		else if (!journalTopic.empty())
		{
			text = journalTopic + "\n\n";
			skip = journalTopic.size();
			for (auto& l : w.topicLog[journalTopic])
				text += l + "\n\n";
		}
		if (text.empty())
			text = !find.empty() ? "Nothing found." : "Nothing here yet.";
		HyperText h = dialogueHyperText(w.game, text, topicKeys, topicIds);
		text = h.text;
		for (auto& m : h.links)
			if (m.begin >= skip)
				links.push_back({ m.begin, m.end, m.keyword });
		if (journalTab == 0 && !journalInCat && !byDate && text == listPage)
			links.insert(links.end(), listDone.begin(), listDone.end());
	}
	const int hit = questRows ? -1 : uiLinkTextBox(journalText, rev, px + 14, py + 10, pw - 28, ph - 20, text, links, 0.76f, inPage);
	const bool letters = !letterPage.empty(), lists = journalTab == 0 && !journalInCat && !byDate;
	const bool back = journalTab == 0 ? journalInCat : journalLetter != 0;
	B::hints({ { B::CROSS, inPage ? "Open the topic" : letters || lists ? "Choose" : "Read" },
		{ B::SQUARE, byDate && journalPage < pages - 1 ? "Older" : "" }, { B::TRIANGLE, byDate && journalPage > 0 ? "Newer" : "" },
		{ B::CIRCLE, inPage || back ? w.game.gmst("sback", "Back") : w.game.gmst("sclose", "Close") } },
		byDate && pages > 1 ? std::to_string(journalPage + 1) + " / " + std::to_string(pages) : dateText());
	if (hit >= 0 && hit < (int)topics.size())
	{
		playSound(-1, "Menu Click");
		journalTab = 1;
		journalTopic = topics[hit];
		journalTopicWanted = true;
		journalPicking = false;
	}
	else if (byDate && (in.down & KEY_Y) && journalPage < pages - 1)
		journalPage++;
	else if (byDate && (in.down & KEY_X) && journalPage > 0)
		journalPage--;
	else if (inPage && (in.down & KEY_B))
		journalPicking = false;
	else if (journalTab == 0 && journalInCat && !inPage && (in.down & (KEY_B | KEY_LEFT)))
	{
		journalInCat = false;             // back to the lists, on the one left
		journalQuest.clear();
		playSound(-1, "Menu Click");
	}
	else if (journalTab == 1 && journalLetter && (in.down & KEY_B))
	{
		// back to the letters, on the one left
		const size_t at = std::string("ABCDEFGHIJKLMNOPQRSTUVWXYZ#").find(journalLetter);
		journalLetters.selected = at == std::string::npos ? 0 : (int)at;
		journalLetter = 0;
		journalTopic.clear();
		playSound(-1, "Menu Click");
	}
	else if (in.down & KEY_B)
		closeScreen();
	else if (!inPage && !menuAbove && !letters && !lists && !questRows && (in.down & (KEY_A | KEY_RIGHT)))
		journalPicking = true;
}
