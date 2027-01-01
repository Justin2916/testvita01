#pragma once
// (#45) A spell on its way to someone who is moving is aimed where they will be (OpenMW's #9345, predictHitPosition and
// shouldLeadTarget in mwworld/projectilemanager.cpp, as Morrowind does): only past 512 units and only a target moving
// faster than 1 unit a second. The lead is level with the ground, but by the target's whole speed (a jump makes it longer),
// which Morrowind takes as 1.25 times what it is; the flight's time is worked out to where the target is, then once more to
// where it would be by then. Arrows and bolts from bows are not led, there or here.
#include <cmath>

// The point to aim at: `caster` its feet, `from` where the spell leaves it, `at` the target's point, `vel` its speed a second
inline void leadTarget(const float caster[3], const float from[3], const float at[3], const float vel[3], float spellSpeed,
	float out[3])
{
	const float kSpeedMult = 1.25f, kMinDistance = 512.0f, kMinSpeed = 1.0f;
	for (int k = 0; k < 3; k++)
		out[k] = at[k];
	const float dx = at[0] - caster[0], dy = at[1] - caster[1], dz = at[2] - caster[2];
	const float speed = sqrtf(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]) * kSpeedMult;
	const float level = sqrtf(vel[0] * vel[0] + vel[1] * vel[1]);
	if (speed <= kMinSpeed || sqrtf(dx * dx + dy * dy + dz * dz) <= kMinDistance || spellSpeed <= 0.0f || level <= 1e-6f)
		return;
	for (int pass = 0; pass < 2; pass++)
	{
		const float ox = out[0] - from[0], oy = out[1] - from[1];
		const float flight = sqrtf(ox * ox + oy * oy) / spellSpeed;
		out[0] = at[0] + vel[0] / level * speed * flight;
		out[1] = at[1] + vel[1] / level * speed * flight;
	}
}
