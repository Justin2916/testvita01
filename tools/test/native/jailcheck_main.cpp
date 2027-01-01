// (#44) A jail term as OpenMW 0.53 serves it (World::goToJail, JailScreen; its #9449), on the game's own code
// (mwgui/jailscreen.cpp): the bounty goes at once, a day for each iDaysinPrisonMod gold of it; the screen fades out,
// then a day passes each frame, each a day's sleep (health, magicka and fatigue come back, as OpenMW's rest(24, true));
// the bar runs at least 100 sixtieths of a second; then the release. A GoToJail while a talk is open waits for it to
// close. Built by tools/test/jailcheck.py with the PC build's objects. One line a fact: "<name> <value>"
#include <cmath>
#include <cstdio>
#include <memory>

#include "mwbase/session.hpp"

void platformRunOver() {}
bool platformFailFast() { return false; }

static std::unique_ptr<Session> make(int bounty)
{
	auto s = std::make_unique<Session>();
	World& w = s->w;
	w.cells.resize(1);
	w.cells[0].interior = true;
	w.current = 0;
	w.gameHour = 10.0f;
	w.bounty = bounty;
	PlayerStats& p = w.stats;
	p.attributes[ATTR_ENDURANCE] = 40;
	p.attributes[ATTR_INTELLIGENCE] = 40;
	p.health = 10, p.healthMax = 100, p.magicka = 5, p.magickaMax = 80, p.fatigue = 1, p.fatigueMax = 200;
	return s;
}

int main()
{
	// 1. 5 days (500 gold at 100 a day)
	{
		auto s = make(500);
		World& w = s->w;
		s->goToJail();
		printf("screen-open %d\n", s->screen == SCR_JAIL ? 1 : 0);
		printf("bounty-gone %d\n", w.bounty);
		printf("days %d\n", s->jailDays);
		int frames = 0, dayFrames = 0, inJailAll = 1, fadeFrames = -1;
		float hourWas = w.gameHour;
		bool oneADay = true;
		while (s->screen == SCR_JAIL && frames < 2000)
		{
			s->frameDt = 1.0f / 30.0f;
			const int servedWas = s->jailServed;
			s->drawJail();
			frames++;
			if (s->jailServed > servedWas)
			{
				dayFrames++;
				oneADay &= s->jailServed == servedWas + 1 && fabsf(w.gameHour - hourWas - 24.0f) < 0.01f;
				if (fadeFrames < 0)
					fadeFrames = frames - 1;
			}
			hourWas = w.gameHour;
			inJailAll &= w.pcInJail > 0;
		}
		printf("closed %d\n", s->screen == SCR_NONE ? 1 : 0);
		printf("frames-with-a-day %d\n", dayFrames);
		printf("one-day-a-frame %d\n", oneADay ? 1 : 0);
		printf("frames-before-the-first-day %d\n", fadeFrames);
		printf("frames-in-all %d\n", frames);
		printf("in-jail-throughout %d\n", inJailAll);
		printf("hours-passed %.0f\n", w.gameHour - 10.0f);
		// (full: the release works the maximums out again from the made-up character's stats)
		printf("health-full %d\n", w.stats.health >= w.stats.healthMax - 0.5f ? 1 : 0);
		printf("magicka-full %d\n", w.stats.magicka >= w.stats.magickaMax - 0.5f ? 1 : 0);
		printf("fatigue-full %d\n", w.stats.fatigue >= w.stats.fatigueMax - 0.5f ? 1 : 0);
		printf("health-was-low %d\n", w.stats.healthMax > 20.0f ? 1 : 0);
		bool told = false;
		for (auto& n : s->notes)
			told |= n.text.find("released after 5 days") != std::string::npos;
		printf("released-message %d\n", told ? 1 : 0);
		printf("fading-in %d\n", s->fadeTarget == 0.0f ? 1 : 0);
	}
	// 2. 50 gold: a day at least
	{
		auto s = make(50);
		s->goToJail();
		printf("small-bounty-days %d\n", s->jailDays);
	}
	// 3. A script's GoToJail in a talk: the term waits for the talk to close, the bounty goes at once
	{
		auto s = make(300);
		s->dlg.open = true;
		s->goToJail();
		printf("talk-waits %d\n", s->screen != SCR_JAIL && s->jailPending ? 1 : 0);
		printf("talk-bounty-gone %d\n", s->w.bounty);
		s->goToJail();                             // (a second GoToJail: one term)
		s->dlg.open = false;
		s->startJailIfReady();
		printf("talk-then-jail %d\n", s->screen == SCR_JAIL ? 1 : 0);
		printf("talk-days %d\n", s->jailDays);
	}
	return 0;
}
