// (#36) The picture's dials (platform/console.cpp): a setting from before #36 put in #36's terms, View moving the other two
// with it, each back where it was when View is, and the distances they come to, against #35's sums. Prints one line
// per check and "picturecheck: PASS" or FAIL; tools/test/picturecheck.py builds and runs it
#include "platform/console.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

static int failed = 0, checks = 0;
static void check(bool ok, const char* what)
{
	checks++;
	if (!ok)
		failed++, printf("  FAIL: %s\n", what);
}

// #35's clutter reach in the nine cells (2500 x view x small things) and people's (6000 to 100 %, 60 x above, 8000 at most)
static float clutter35(int view, int detail) { return 2500.0f * view / 100.0f * detail / 100.0f; }
static float clutter36(const PictureDials& d) { return 2500.0f * kSmallUnit * d.detail / 100.0f; }

int main()
{
	// Every setting #35's menu could hold (view 60-600 by 20, small things 50-300 by 25, people 100-300 by 25): put in #36's
	// terms, the clutter reaches where it did to half a step of the dial's ten (or the dial's limit where it is past it),
	// people's full detail distance the same (to the ten), View no more than 400
	int converted = 0;
	float worst = 0.0f;
	for (int v = 60; v <= 600; v += 20)
		for (int s = 50; s <= 300; s += 25)
			for (int p = 100; p <= 300; p += 25)
			{
				PictureDials d;
				d.view = v, d.detail = s, d.people = p;
				pictureFromBefore36(d);
				converted++;
				// (the exact Small things for the same reach, and the dial's: within half a step of ten, or at a limit)
				const float was = clutter35(v, s), now = clutter36(d), exact = was / (2500.0f * kSmallUnit) * 100.0f;
				const bool capped = d.detail == kDetailMaxPct && now < was, floored = d.detail == kDetailMinPct && now > was;
				if (!capped && !floored)
					worst = fmaxf(worst, fabsf(d.detail - exact));
				check(capped || floored || fabsf(d.detail - exact) <= 5.0f + 1e-3f, "clutter reach kept");
				check(d.view == (v > 400 ? 400 : v), "view kept, 400 at most");
				check(d.people == p / 10 * 10, "people kept");
				check(d.detail % 10 == 0 && d.view % 10 == 0, "in steps of ten");
			}
	printf("  %d settings from before #36 converted: Small things at most %.1f points from the exact same clutter reach "
		"(outside the dial's limits)\n", converted, worst);
	// Your setting, 300 / 300 / 300: 300 / 310 / 300
	{
		PictureDials d;
		d.view = 300, d.detail = 300, d.people = 300;
		pictureFromBefore36(d);
		printf("  300 / 300 / 300 from #35: %d / %d / %d (clutter %.0f, was %.0f)\n", d.view, d.detail, d.people, clutter36(d),
			clutter35(300, 300));
		check(d.view == 300 && d.detail == 310 && d.people == 300, "300/300/300 becomes 300/310/300");
		// (#37) ... and then 300 / 300 / 300, Very high's now; the share of View the same (1000 thousandths)
		check(pictureFrom36(d) && d.view == 300 && d.detail == 300 && d.people == 300 && d.detailShare == 1000
			&& d.peopleShare == 1000, "#36's Very high becomes 300/300/300");
		printf("  #36's Very high 300 / 310 / 300 from #37: %d / %d / %d\n", d.view, d.detail, d.people);
	}
	// (#37) Nothing but #36's Very high moves: every other setting is left as it is
	{
		int moved = 0, n = 0;
		for (int v = kViewMinPct; v <= kViewMaxPct; v += 10)
			for (int dt = kDetailMinPct; dt <= kDetailMaxPct; dt += 10)
				for (int p = kPeopleMinPct; p <= kPeopleMaxPct; p += 10)
				{
					PictureDials d;
					d.view = v, d.detail = dt, d.people = p;
					pictureShareOf(d);
					const PictureDials was = d;
					const bool m = pictureFrom36(d);
					moved += m;
					n++;
					if (!m)
						check(d.view == was.view && d.detail == was.detail && d.people == was.people
							&& d.detailShare == was.detailShare && d.peopleShare == was.peopleShare, "other settings untouched");
				}
		check(moved == 1, "only 300/310/300 moves");
		printf("  %d settings read from #36: %d moved (300 / 310 / 300), the rest as they were\n", n, moved);
	}
	// (#37) A new player's settings are Very high's
	{
		PictureDials d;
		check(d.view == 300 && d.detail == 300 && d.people == 300 && d.detailShare == 1000 && d.peopleShare == 1000,
			"a new player's setting is 300/300/300");
	}
	// The presets from #35 (Light and Ultra changed on purpose, as planned)
	{
		static const int k35[3][3] = { { 140, 150, 150 }, { 200, 200, 200 }, { 300, 300, 300 } }, k36[3][3] = { { 140, 70, 150 },
			{ 200, 140, 200 }, { 300, 310, 300 } };
		for (int i = 0; i < 3; i++)
		{
			PictureDials d;
			d.view = k35[i][0], d.detail = k35[i][1], d.people = k35[i][2];
			pictureFromBefore36(d);
			check(d.view == k36[i][0] && d.detail == k36[i][1] && d.people == k36[i][2], "a #35 preset becomes #36's");
		}
	}
	// (#37) The master: View moved from any setting, Small things and People set to View's own %, within their limits;
	// then either set on its own stays set
	int walks = 0;
	for (int s = kDetailMinPct; s <= kDetailMaxPct; s += 10)
		for (int p = kPeopleMinPct; p <= kPeopleMaxPct; p += 30)
			for (int v0 = kViewMinPct; v0 <= kViewMaxPct; v0 += 10)
			{
				PictureDials d;
				d.view = v0, d.detail = s, d.people = p;
				pictureShareOf(d);
				d.view = std::min(kViewMaxPct, v0 + 10);
				pictureFollowView(d);
				walks++;
				check(d.detail == std::clamp(d.view, kDetailMinPct, kDetailMaxPct), "Small things set to View's %");
				check(d.people == std::clamp(d.view, kPeopleMinPct, kPeopleMaxPct), "People set to View's %");
				d.detail = s;                        // (set on its own after: stays)
				pictureShareOf(d);
				check(d.detail == s, "Small things set on its own stays");
			}
	// In proportion: your example, View 100 -> 150 with the two at 100: all at 150
	{
		PictureDials d;
		d.view = 100, d.detail = 100, d.people = 100;
		pictureShareOf(d);
		d.view = 150;
		pictureFollowView(d);
		printf("  View 100 to 150 with the two at 100: %d / %d\n", d.detail, d.people);
		check(d.detail == 150 && d.people == 150, "proportional");
	}
	// No double scaling: the clutter's reach doesn't move with View (only with Small things); people's limit as planned
	{
		PictureDials d;
		d.view = 100, d.detail = 200, d.people = 100;
		pictureApply();
		g_picture = d;
		pictureApply();
		const float a = g_profile.smallScale;
		g_picture.view = 400;
		pictureApply();
		check(g_profile.smallScale == a, "Small things not multiplied by View");
		check(fabsf(g_profile.smallScale * 2500.0f - 7168.0f * 2.0f) < 1.0f, "Small things 200 %: the smallest to 2 x 7168");
		g_picture.people = 100;
		pictureApply();
		check(fabsf(g_profile.actorViewLimit - 7168.0f) < 1.0f, "People 100 %: 7168");
		g_picture.people = 300;
		pictureApply();
		check(g_profile.actorViewLimit == 8000.0f, "People past 112 %: the loaded cells' 8000");
		printf("  people drawn to: 50 %% %.0f, 100 %% %.0f, 112 %% %.0f, 300 %% %.0f\n", 71.68f * 50, 71.68f * 100,
			fminf(8000.0f, 71.68f * 112), fminf(8000.0f, 71.68f * 300));
	}
	printf("  %d moves of View from every setting\n", walks);
	printf("picturecheck: %s: %d checks, %d failed\n", failed ? "FAIL" : "PASS", checks, failed);
	return failed ? 1 : 0;
}
