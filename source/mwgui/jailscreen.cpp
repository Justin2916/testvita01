// Arrest: a guard's crime greeting, and the time in jail
#include <cmath>
#include <cstdio>
#include <cstring>
#include "mwgui/brand.hpp"
#include "components/debug/debuglog.hpp"
#include "mwgui/windowmanagerimp.hpp"
#include "mwbase/session.hpp"
#include "platform/display.hpp"
#include <algorithm>

void Session::drawArrest()
{
	const bool wide = wideScreen();
	int gold = w.itemCount("gold_001");
	const std::string words = "Stop right there, criminal scum! You violated the law. Pay the court a fine of "
		+ std::to_string(w.bounty) + " gold or serve your sentence.";
	if (!wide)
	{
		header("Guard");
		uiPanel(4, 24, 312, 120);
		uiTextBox(scroll, 10, 30, 300, 110, words, 0.5f, false);
	}
	std::vector<std::string> labels;
	if (gold >= w.bounty)
		labels.push_back("Pay " + std::to_string(w.bounty) + "g");
	labels.push_back("Go to jail");
	labels.push_back("Resist");
	int b = wide ? wideChoices("Guard", words, labels) : buttonRow(labels, focus, 170, 30);
	if (b < 0)
		return;
	auto calm = [&]() {
		w.forLoadedRefs([&](int i) {
			Ref& r = w.refs[i];
			if (r.ai == AI_COMBAT && !r.aggressor)
			{
				r.ai = AI_IDLE;
				if (Actor* a = w.actorOf(i))
					a->showWeapon = false;
			}
		});
	};
	if (labels[b].rfind("Pay", 0) == 0)
	{
		w.removeItem("gold_001", w.bounty);
		w.bounty = 0;
		w.crimePaid();
		calm();
		playSound(-1, "Item Gold Down");
		closeScreen();
	}
	else if (labels[b] == "Go to jail")
	{
		calm();
		closeScreen();
		goToJail();
	}
	else
	{
		if (arrestingGuard >= 0)
			makeHostile(arrestingGuard);
		closeScreen();
	}
	w.globals["pccrimelevel"] = (float)w.bounty;
}

// The land map (tools/convert/worldmap.py), centred on the player, with town names and an arrow for them
// ---- maps: the world map outdoors, the local map (a top-down render) indoors

// Jail (OpenMW 0.53's World::goToJail and JailScreen): the bounty goes and stolen goods are taken at once, a day for each
// iDaysinPrisonMod gold of it (at least one); the screen fades out, the player is taken to the nearest prison's release
// spot, and the days pass one a frame (#44: OpenMW's #9449, "so that scripts see every day pass"; they all went by in one
// go here), each a day's sleep: health, magicka and fatigue come back and spell effects run their course, as OpenMW's
// rest(24, true), which a term here didn't do. Then a skill a day changes (Security and Sneak rise, the others fall)
void Session::goToJail()
{
	if (screen == SCR_JAIL || jailPending)
		return;
	const int perDay = std::max(1, (int)w.game.gmstf("idaysinprisonmod", 100.0f));
	jailDays = std::max(1, w.bounty / perDay);
	jailServed = 0;
	jailFadeOut = 0.5f;
	jailBar = 0.0f;
	jailMoved = false;
	w.pcInJail = 2;                      // (GetPCInJail: the scripts running now and the next ones see the term)
	w.bounty = 0;
	w.crimePaid();
	w.globals["pccrimelevel"] = 0.0f;
	w.confiscateStolen();
	// (the term itself once no menu is open: OpenMW's goToJail waits so "the player should be able to read the dialog
	// text first", a script's GoToJail in a guard's talk)
	jailPending = true;
	startJailIfReady();
}

void Session::startJailIfReady()
{
	if (!jailPending)
		return;
	w.pcInJail = 2;
	if (menuOpen())
		return;
	jailPending = false;
	sheathe();                           // (OpenMW: setDrawState(Nothing))
	fadeTo(1.0f, 0.5f);
	openScreen(SCR_JAIL);
}

// One day inside: 24 hours' sleep, and Corprus doesn't worsen (OpenMW's skipWorsenings)
void Session::serveJailDay()
{
	const bool sleptWas = restSleep;
	const int doneWas = restDone;
	restSleep = true;
	for (int h = 0; h < 24; h++)
		restHour();
	restSleep = sleptWas;
	restDone = doneWas;
	if (w.corprusSince >= 0.0f)
		w.corprusSince += 24.0f;
	jailServed++;
}

void Session::finishJail()
{
	const int days = jailDays;
	for (int d = 0; d < days; d++)
	{
		int k = rand() % 27;
		bool rises = k == 18 || k == 19;       // Security, Sneak: learned inside (UESP's Crime: a point gained, not lost)
		if (rises)
			w.stats.skillBonus[k]++;
		else if (w.stats.skills[k] > 0)
			w.stats.skillBonus[k]--;
	}
	w.recomputeStats();
	closeScreen();
	fade = 1.0f;
	fadeTo(0.0f, 0.5f);                  // (OpenMW's onJailFinished: fadeScreenIn(0.5))
	char msg[160];
	snprintf(msg, sizeof(msg), w.game.gmst(days == 1 ? "snotifymessage42" : "snotifymessage43",
		days == 1 ? "You have been released after %d day." : "You have been released after %d days.").c_str(), days);
	notify(msg);
	logf("jail: %d days served, %s", days, dateText().c_str());
	jailDays = jailServed = 0;
}

// The term as it passes: black, the words "In prison" and a bar (openmw_jail_screen.layout)
void Session::drawJail()
{
	namespace B = Brand;
	w.pcInJail = 2;
	fade = 1.0f;
	fadeTarget = 1.0f;
	const float dt = std::clamp(frameDt, 0.0f, 0.25f);
	if (jailFadeOut > 0.0f)
	{
		jailFadeOut -= dt;
		fade = 1.0f - std::max(0.0f, jailFadeOut) / 0.5f;      // (the world seen darkening behind)
	}
	else if (!jailMoved)
	{
		jailMoved = true;
		// Nearest prison (from the last spot outdoors when inside), let out at the marker itself, outdoors
		// (OpenMW teleportToClosestMarker). Its door destination only says where the stolen goods go: Ebonheart's
		// lies outside the garrison's walls, under every floor.
		const float* at = w.cells[w.current].interior ? w.lastOutside : w.player.feet;
		const GameData::PrisonMarker* best = nullptr;
		int bestCell = -1;
		float bestD = 1e30f;
		for (auto& m : w.game.prisonMarkers)
		{
			float dx = m.pos[0] - at[0], dy = m.pos[1] - at[1], d = dx * dx + dy * dy;
			int c = w.gridCell((int)floorf(m.pos[0] / 8192.0f), (int)floorf(m.pos[1] / 8192.0f));
			if (d < bestD && c >= 0)
			{
				bestD = d;
				best = &m;
				bestCell = c;
			}
		}
		if (best)
			teleportPlayer(bestCell, best->pos, 0.0f);
		logf("jail: %d days, released outside %s", jailDays, best ? best->cell.c_str() : "nowhere (stays in place)");
	}
	else if (travelCell < 0)
	{
		// (a day a frame; the bar's 100 steps at a sixtieth of a second each, OpenMW's TimeAdvancer, and it follows the
		// days served when they take longer)
		if (jailServed < jailDays)
			serveJailDay();
		jailBar = std::min(1.0f, jailBar + dt * 60.0f / 100.0f);
	}
	const float shown = jailDays > 0 ? std::min(jailBar, (float)jailServed / jailDays) : 1.0f;
	if (fade >= 1.0f)
	{
		const std::string title = w.game.gmst("sinprisontitle", "You are in prison");
		if (kOneScreen)
		{
			uiRect(0, 0, B::kW, B::kH, 0x000000FF);
			const float pw = 420, ph = 96, x = (B::kW - pw) / 2, y = (B::kH - ph) / 2;
			uiRect(x, y, pw, ph, B::fade(B::kNight, 0.92f));
			uiFrame(x, y, pw, ph, "menu_thin_border", col::border);
			B::text(B::kW / 2, y + 20, 0.8f, B::kBone, B::fitted(title, 0.8f, pw - 40), 0);
			uiRect(x + 30, y + 64, pw - 60, 8, B::fade(B::kAsh, 0.3f));
			uiRect(x + 30, y + 64, (pw - 60) * shown, 8, B::kGold);
		}
		else
		{
			uiRect(0, 0, 320, 240, 0x000000FF);
			uiTextCentered(160, 100, 0.5f, col::text, B::fitted(title, 0.5f, 280));
			uiBar(40, 126, 240, 10, shown, col::header);
		}
	}
	if (jailMoved && travelCell < 0 && jailServed >= jailDays && jailBar >= 1.0f)
		finishJail();
}
