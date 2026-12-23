// The game menu (save, load, options, quit), death and the end
#include <cmath>
#include "platform/pad.hpp"
#include <cstdio>
#include <cstring>

#include "mwgui/windowmanagerimp.hpp"
#include "mwbase/session.hpp"
#include <algorithm>
#include <array>
#include <functional>
#include <sys/stat.h>
#include <tex3ds.h>
#include <citro2d.h>
#include <cstdlib>
#include <malloc.h>
#include <cctype>
#include "mwgui/statshelpers.hpp"
#include "mwgui/brand.hpp"
#include "components/debug/debuglog.hpp"

// START: the game menu (Morrowind's Esc menu)
void Session::toggleGameMenu()
{
	if (screen == SCR_GAMEMENU)
		closeScreen();
	else if (screen == SCR_NONE && messages.empty() && !dlg.open && !wantName)
	{
		quitAsk = false;
		openScreen(SCR_GAMEMENU);
		playSound(-1, "Menu Click");
	}
}

void Session::drawGameMenu()
{
	if (quitAsk && !quitSaving)
	{
		drawQuitAsk();
		return;
	}
	header("Menu", w.game.cellLabel(w.cellName()));
	// Save and quit: "Saving..." on screen first, then the save (a long campaign's takes seconds: it looked frozen),
	// then "Closing..." for the quit itself: a screen that stays says which of the two it is stuck in. A save that
	// failed doesn't quit (its notice shows, the menu stays)
	if (quitSaving < 0)
	{
		uiTextCentered(160, 110, 0.6f, col::text, "Game saved. Closing...");
		wantQuit = true;
		return;
	}
	if (quitSaving > 0)
	{
		uiTextCentered(160, 110, 0.6f, col::text, w.game.gmstLabel("snotifymessage4", "Saving..."));
		if (++quitSaving > 2)
			quitSaving = save() ? -1 : 0;
		return;
	}
	const UiInput& in = uiIn();
	bool rest = restEnabled();
	std::vector<std::string> labels = { "Return to game", "Save / Load", w.game.gmst("srestmenuxbox", "Rest / Wait"),
		w.game.gmst("soptions", "Options"), "Quit" };
	bool enabled[5] = { true, !wantName, rest, true, true };
	int n = labels.size();
	if (in.down & KEY_DOWN) focus = (focus + 1) % n;
	if (in.down & KEY_UP) focus = (focus + n - 1) % n;
	int hit = -1;
	for (int i = 0; i < n; i++)
		if (uiButton(50, 32 + i * 40, 220, 34, labels[i], i == focus, enabled[i]))
			hit = i;
	if (hit == 0 || (in.down & KEY_B))
		closeScreen();
	else if (hit == 1)
	{
		saveList = savesList(dataDir);
		closeScreen();
		openScreen(SCR_SAVES);
	}
	else if (hit == 2)
	{
		closeScreen();
		openRest(false);
	}
	else if (hit == 3)
	{
		closeScreen();
		focus = 0;
		openScreen(SCR_OPTIONS);
	}
	else if (hit == 4)
	{
		quitAsk = true;
		focus = 0;
	}
}

// Quit, asked: save and quit (as before), quit without saving (no save is written: every save on the card stays as it
// is, and a save of the player's the writer thread still has is finished first, engine.cpp's shutdown), or back to the
// menu. Without a save to be made (a menu waiting, the name not chosen) the first is greyed, the others aren't
void Session::drawQuitAsk()
{
	const UiInput& in = uiIn();
	const bool wide = wideScreen();
	enum { SAVE_QUIT, QUIT_ONLY, BACK, COUNT };
	const std::string names[COUNT] = { "Save and quit", "Quit without saving", "Cancel" };
	const bool enabled[COUNT] = { !wantName && pendingMenus.empty(), true, true };
	if (in.down & KEY_DOWN)
		focus = (focus + 1) % COUNT;
	if (in.down & KEY_UP)
		focus = (focus + COUNT - 1) % COUNT;
	int hit = -1;
	if (wide)
	{
		namespace B = Brand;
		const float mw = 380, mh = 56, x = 84, y = (B::kH - COUNT * mh) / 2;
		B::plate(0, 0, x + mw + 40, B::kH, 0.66f);
		uiRect(x + mw + 40, 0, 1, B::kH, B::fade(B::kBronze, 0.8f));
		B::text(x, y - 40, 0.9f, B::kBone, "Quit the game?");
		for (int i = 0; i < COUNT; i++)
			if (B::choice(x, y + i * mh, mw, mh - 6, names[i], "", i == focus, enabled[i]) ||
				(i == focus && enabled[i] && (in.down & KEY_A)))
				hit = i;
		B::text(x + mw + 84, y + mh / 2, 0.72f, B::kAsh, focus == QUIT_ONLY ? "Progress since your last save is lost."
			: focus == SAVE_QUIT ? "Saves to the autosave, then quits." : "Back to the menu.");
		B::hints({ { B::CROSS, "Choose" }, { B::CIRCLE, "Cancel" } }, B::kName);
	}
	else
	{
		header("Quit the game?");
		for (int i = 0; i < COUNT; i++)
			if (uiButton(50, 32 + i * 40, 220, 34, names[i], i == focus, enabled[i]))
				hit = i;
		uiTextCentered(160, 160, 0.45f, col::text, focus == QUIT_ONLY ? "Progress since your last save is lost." : "");
	}
	if (hit < 0 && !(in.down & KEY_B))
		return;
	playSound(-1, "Menu Click");
	if (hit == SAVE_QUIT)
	{
		quitAsk = false;
		quitSaving = 1;
	}
	else if (hit == QUIT_ONLY)
	{
		quitAsk = false;
		logf("quit: without saving (the saves on the card are left as they are)");
		wantQuit = true;
	}
	else
	{
		quitAsk = false;
		focus = wide ? 5 : 4;          // (back on Quit)
	}
}

void Session::drawDeath()
{
	// Morrowind and OpenMW: death leads to loading a game, never a getting up again where one fell
	const bool wide = wideScreen();
	bool haveSave = !deathSave.empty();
	const std::string words = haveSave ? "Load your last save, or choose another."
		: deathAnySave ? "Choose a save to load." : "There is no save yet. Start over.";
	if (!wide)
	{
		header("You have died");
		uiPanel(4, 24, 312, 150);
		uiTextBox(scroll, 10, 30, 300, 140, words, 0.5f, false);
	}
	std::vector<std::string> labels;
	if (haveSave)
		labels.push_back("Load last save");
	if (deathAnySave)
		labels.push_back("Choose a save");
	else
		labels.push_back("Start over");
	int b = wide ? wideChoices("You have died", words, labels) : buttonRow(labels, focus);
	if (b >= 0 && labels[b] == "Load last save")
	{
		reloadPath = deathSave;
		wantReload = true;
	}
	else if (b >= 0 && labels[b] == "Choose a save")
	{
		saveList = savesList(dataDir);
		list.selected = saveList.empty() ? -1 : 0;
		openScreen(SCR_SAVES);
	}
	else if (b >= 0)
	{
		reloadPath = kAutosavePath;     // (none there: a new game)
		wantReload = true;
	}
}

void Session::drawEnd()
{
	if (wideScreen())
	{
		if (wideChoices("Released", "You step out of the Census and Excise Office, a free " + std::string(w.stats.female ? "woman" : "man")
			+ " in Vvardenfell.", { "Keep exploring" }) == 0)
			closeScreen();
		return;
	}
	header("Released");
	std::string text = "You step out of the Census and Excise Office, a free " +
		std::string(w.stats.female ? "woman" : "man") + " in Vvardenfell.\n\n" +
		statsText(*this, false);
	uiPanel(4, 24, 312, 178);
	uiTextBox(scroll, 6, 26, 308, 174, text, 0.45f, true);
	if (buttonRow({ "Keep exploring" }, focus) == 0)
		closeScreen();
}
