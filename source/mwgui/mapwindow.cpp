// The world map and the interiors' local map
#include "platform/display.hpp"
#include <algorithm>
#include "platform/pad.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>
#include "platform/linear.hpp"
#include "components/debug/debuglog.hpp"
#include "mwgui/windowmanagerimp.hpp"
#include "mwrender/screenshotmanager.hpp"
#include "mwbase/session.hpp"
#include "mwgui/maplabels.hpp"

// Each place's marker size: how many exterior cells carry its name (mwgui/maplabels.hpp: counted once, no longer each
// place against each cell, ~0.6 s of the Vita's in the corner map's first drawing after every load). With
// ux0:data/vitawind/mapcheck present (g_mapCheck) the count before #35 is worked out too and any difference logged (the
// old one used for it): that run still has the old pause
bool g_mapCheck = false;

static std::string lowerForMap(const std::string& s)
{
	return lower(s);
}

void Session::countMapLabelCells()
{
	const MapDef& m = w.game.map;
	const u64 t0 = sysTick();
	mapLabelCells = mapLabelCellCounts(m.labels, w.game.cells, lowerForMap);
	const float ms = (sysTick() - t0) * 1000.0f / kSysTickHz;
	unsigned outdoor = 0;
	for (const auto& c : w.game.cells)
		outdoor += !c.interior;
	logf("map: the places' marker sizes worked out in %.1f ms (%u places, %u cells, %u of them outdoors)", ms,
		(unsigned)m.labels.size(), (unsigned)w.game.cells.size(), outdoor);
	if (!g_mapCheck)
		return;
	const u64 t1 = sysTick();
	const std::vector<int> before = mapLabelCellCountsBefore35(m.labels, w.game.cells, lowerForMap);
	const float msBefore = (sysTick() - t1) * 1000.0f / kSysTickHz;
	unsigned differ = 0;
	for (size_t k = 0; k < m.labels.size(); k++)
		if (before[k] != mapLabelCells[k])
		{
			if (++differ <= 20)
				logf("mapcheck: DIFFERENT for \"%s\": %d cells counted, %d the way before #35 (that one used)",
					m.labels[k].text.c_str(), mapLabelCells[k], before[k]);
			mapLabelCells[k] = before[k];
		}
	logf("mapcheck: %u places compared with the way before #35 (%.1f ms that way): %s", (unsigned)m.labels.size(),
		msBefore, differ ? "DIFFERENCES, see the mapcheck lines" : "all the same");
}

bool Session::ensureMapTexture(bool wait)
{
	const MapDef& m = w.game.map;
	if (mapLoaded || mapFailed || m.file.empty())
		return mapLoaded;
	char path[256];
	snprintf(path, sizeof(path), "%s/%s", w.dataDir, m.file.c_str());
	// The minimap's: read on a thread from the first frame of play (the first frame outdoors read it, 1.5 s of the
	// Vita's stepping out into Vivec); the map screen waits for it
	static std::string s_path;
	if (!mapThread && !wait)
	{
		s_path = path;
		mapReadDone = false;
		mapAskedAt = sysTimeMs();
		mapDoneSeenAt = 0;
		mapEndFrames = 0;
		auto read = [](void* arg) {
			Session& s = *(Session*)arg;
			s.mapReadOk = texImportFile(&s.mapTex, s_path.c_str());
			__sync_synchronize();
			s.mapReadDone = true;
		};
		mapThread = sysThreadCreate(read, this, 64 * 1024, 2, CORE_STREAM, "mw-worldmap");
		if (mapThread)
			return false;
	}
	bool ok;
	const bool threaded = mapThread != nullptr;
	u64 joinUs = 0;
	if (mapThread)
	{
		if (!mapReadDone && !wait)
			return false;
		// (#34: its picture read, the thread still has to end, at the lowest priority on the cells' busy core: the HUD
		// waited 0.65 s for it each load, the game with it. Taken once it has ended; the map screen still waits)
		if (!mapDoneSeenAt)
			mapDoneSeenAt = sysTimeMs();
		if (!wait && !sysThreadEnded(mapThread))
		{
			mapEndFrames++;
			return false;
		}
		const u64 j0 = sysTick();
		sysThreadJoin(mapThread, -1);
		joinUs = (sysTick() - j0) * 1000000ull / kSysTickHz;
		sysThreadFree(mapThread);
		mapThread = nullptr;
		ok = mapReadOk;
	}
	else
		ok = texImportFile(&mapTex, path);
	const u64 h0 = sysTick();
	if (ok)
	{
		texToVramLater(&mapTex);
		C3D_TexSetFilter(&mapTex, GPU_LINEAR, GPU_NEAREST);
		mapLoaded = true;
		mapFirstDrawTold = false;
	}
	if (threaded)
	{
		const u64 now = sysTimeMs();
		logf("map: the world map picture in: its thread said it was done %llu ms after it started, and ended %llu ms after "
			"that (%u frames went on meanwhile%s); the join %.1f ms, handed over in %.1f ms", (unsigned long long)(mapDoneSeenAt - mapAskedAt),
			(unsigned long long)(now - mapDoneSeenAt), mapEndFrames, wait ? ", then the map screen waited" : "", joinUs / 1000.0f,
			(sysTick() - h0) * 1000.0f / kSysTickHz);
	}
	if (!mapLoaded)
	{
		mapFailed = true;
		logf("map: cannot load %s", path);
	}
	return mapLoaded;
}

// One tile of the 2x-detail map, read when the zoomed-in view needs it
bool Session::ensureMapTile(int i)
{
	// On a thread, the base picture shown meanwhile: two of them were 0.6 s of the Vita's each time the map opened
	MapTileTex& t = mapTiles[i];
	if (t.loaded || t.failed)
		return t.loaded;
	if (t.thread)
	{
		if (!t.done || !sysThreadEnded(t.thread))
			return false;                     // (#34: as the base picture's, taken once its thread has ended)
		sysThreadJoin(t.thread, -1);
		sysThreadFree(t.thread);
		t.thread = nullptr;
	}
	else
	{
		for (const MapTileTex& o : mapTiles)
			if (o.thread)
				return false;                 // (one at a time)
		t.path = std::string(w.dataDir) + "/" + w.game.map.tiles[i].file;
		t.done = false;
		auto read = [](void* arg) {
			MapTileTex& t = *(MapTileTex*)arg;
			t.ok = texImportFile(&t.tex, t.path.c_str());
			__sync_synchronize();
			t.done = true;
		};
		t.thread = sysThreadCreate(read, &t, 64 * 1024, 2, CORE_STREAM, "mw-map");
		if (t.thread)
			return false;
		read(&t);
	}
	t.loaded = t.ok;
	if (!t.loaded)
	{
		t.failed = true;
		logf("map: cannot load %s", t.path.c_str());
	}
	return t.loaded;
}

void Session::freeMapTiles()
{
	for (MapTileTex& t : mapTiles)
	{
		if (t.thread)
		{
			sysThreadJoin(t.thread, -1);
			sysThreadFree(t.thread);
			t.thread = nullptr;
			t.loaded = t.ok;
		}
		if (t.loaded)
		{
			LinearGuard guard;
			C3D_TexDelete(&t.tex);
		}
		t.loaded = false;
	}
}

// An interior's local map: the square round everything in it, a little over (its west and south edges, its side)
static bool interiorMapArea(const Cell& cell, float* minX, float* minY, float* size)
{
	float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
	for (auto& b : cell.batches)
		for (int k = 0; k < 2; k++)
		{
			lo[k] = fminf(lo[k], b.bmin[k]);
			hi[k] = fmaxf(hi[k], b.bmax[k]);
		}
	if (lo[0] > hi[0])
		return false;
	*size = fmaxf(hi[0] - lo[0], hi[1] - lo[1]) * 1.04f + 64.0f;
	*minX = (lo[0] + hi[0] - *size) / 2.0f;
	*minY = (lo[1] + hi[1] - *size) / 2.0f;
	return true;
}

void Session::updateLocalMap()
{
	if (w.current < 0 || !w.cells[w.current].live)
		return;
	// A picture still being drawn goes on first (a share of the frame's GPU commands at a time: rendererDrawLocalMap)
	if (!rendererLocalMapMore(w))
		return;
	if (mapCellJob.on && --mapCellJob.frames <= 0)
	{
		// One outdoor cell straight down, as the local map draws (the world map's picture is baked from these):
		// everything loaded inside its square, from above its highest batch
		mapCellJob.on = false;
		const float x0 = mapCellJob.gx * 8192.0f, y0 = mapCellJob.gy * 8192.0f;
		float lo = 1e9f, hi = -1e9f;
		for (LoadedCell* l : w.loaded)
			for (auto& b : l->cell.batches)
				if (b.bmax[0] >= x0 && b.bmin[0] <= x0 + 8192.0f && b.bmax[1] >= y0 && b.bmin[1] <= y0 + 8192.0f)
				{
					lo = fminf(lo, b.bmin[2]);
					hi = fmaxf(hi, b.bmax[2]);
				}
		bool ok = lo <= hi;
		screenshotDrawThisFrame();
		bool drawn = ok && rendererDrawLocalMap(w, x0, y0, 8192.0f, hi + 10.0f, hi - lo + 100.0f, true, true);
		bool saved = drawn && screenshotSaveTexture(rendererLocalMap(), mapCellJob.path.c_str());
		ok = saved;
		localMapCell = -1;                       // (the map screen's own local map renders again when it shows)
		logf("mapcell: %d %d -> %s %s", mapCellJob.gx, mapCellJob.gy, mapCellJob.path.c_str(), ok ? "saved" : "FAILED");
		return;
	}
	if (!w.cells[w.current].interior)
	{
		// Outdoors, only while the map screen shows it (a render costs a frame): a cell and a half from above
		// everything loaded, round the player as the screen opens, then round where the view has panned to, again
		// once that is a sixth of a cell from the picture's middle (so panning goes on past the picture's edge, as far
		// as the loaded cells reach: the picture is kept inside them, nothing past them is drawn). The view stays on
		// the same spot of the world across a new picture
		if (screen != SCR_MAP || !mapLocal)
			return;
		const float size = 12288.0f;
		bool panned = mapViewSet && localMapCell == -2;
		float view[2] = { w.player.feet[0], w.player.feet[1] };
		if (panned)
		{
			view[0] = localMin[0] + mapCX / 256.0f * localSize;
			view[1] = localMin[1] + localSize - mapCY / 256.0f * localSize;
		}
		float lo = 1e9f, hi = -1e9f, area[4] = { 1e9f, 1e9f, -1e9f, -1e9f };
		for (LoadedCell* l : w.loaded)
			for (auto& b : l->cell.batches)
			{
				lo = fminf(lo, b.bmin[2]);
				hi = fmaxf(hi, b.bmax[2]);
				area[0] = fminf(area[0], b.bmin[0]);
				area[1] = fminf(area[1], b.bmin[1]);
				area[2] = fmaxf(area[2], b.bmax[0]);
				area[3] = fmaxf(area[3], b.bmax[1]);
			}
		if (lo > hi)
			return;
		float c[2];
		for (int k = 0; k < 2; k++)
			c[k] = area[k + 2] - area[k] <= size ? (area[k] + area[k + 2]) / 2
				: fmaxf(area[k] + size / 2, fminf(area[k + 2] - size / 2, view[k]));
		if (localMapCell == -2 && fabsf(c[0] - (localMin[0] + localSize / 2)) < 1365.0f
			&& fabsf(c[1] - (localMin[1] + localSize / 2)) < 1365.0f)
			return;
		if (rendererDrawLocalMap(w, c[0] - size / 2, c[1] - size / 2, size, hi + 10.0f, hi - lo + 100.0f))
		{
			localMapCell = -2;
			localMin[0] = c[0] - size / 2;
			localMin[1] = c[1] - size / 2;
			localSize = size;
			localTopZ = hi + 10.0f;
			if (panned)
			{
				mapCX = (view[0] - localMin[0]) / localSize * 256.0f;
				mapCY = (localMin[1] + localSize - view[1]) / localSize * 256.0f;
			}
			logf("map: local map outdoors at %.0f %.0f", c[0], c[1]);
		}
		return;
	}
	// Again on another floor: what's above the player's head is left out
	if (localMapCell == w.current && fabsf(w.player.feet[2] - localTopZ + 220.0f) < 300.0f)
		return;
	float minX, minY, size;
	if (!interiorMapArea(w.here(), &minX, &minY, &size))
		return;
	float topZ = w.player.feet[2] + 220.0f;
	if (rendererDrawLocalMap(w, minX, minY, size, topZ, 4000.0f, false, false, true))
	{
		localMapCell = w.current;
		localMin[0] = minX;
		localMin[1] = minY;
		localSize = size;
		localTopZ = topZ;
	}
}

// (#39) An OpenMW map of an interior (World::OmwFog) onto ours: each of our squares takes the fog at its middle in OpenMW's
// pictures (LocalMap::worldToInteriorMapPosition: turned by the north marker's angle round the centre, then into a segment
// of 8192 units, its rows from the top; isPositionExplored's spacing, the corners' squares on the segment's corners), read
// between the four squares round it. Our squares out of every picture stay fogged. The number made clearer than fog
int fogFromOpenmw(const World::OmwFog& o, const float localMin[2], float localSize, std::vector<u8>& fog)
{
	const int n = World::kMapFog;
	const float square = localSize / n, seg = 8192.0f, c = cosf(o.angle), s = sinf(o.angle);
	int explored = 0;
	for (int j = 0; j < n; j++)
		for (int i = 0; i < n; i++)
		{
			const float x = localMin[0] + (i + 0.5f) * square - o.center[0], y = localMin[1] + localSize - (j + 0.5f) * square - o.center[1];
			const float rx = c * x - s * y + o.center[0], ry = s * x + c * y + o.center[1];
			const int sx = (int)ceilf((rx - o.bounds[0]) / seg) - 1, sy = (int)ceilf((ry - o.bounds[1]) / seg) - 1;
			const std::vector<u8>* t = nullptr;
			for (size_t k = 0; k < o.tex.size() && !t; k++)
				if (o.at[2 * k] == sx && o.at[2 * k + 1] == sy)
					t = &o.tex[k];
			if (!t)
				continue;
			const float u = fminf(1.0f, fmaxf(0.0f, (rx - o.bounds[0] - seg * sx) / seg)) * (o.res - 1);
			const float v = fminf(1.0f, fmaxf(0.0f, 1.0f - (ry - o.bounds[1] - seg * sy) / seg)) * (o.res - 1);
			const int u0 = (int)u, v0 = (int)v, u1 = std::min(u0 + 1, o.res - 1), v1 = std::min(v0 + 1, o.res - 1);
			const float fu = u - u0, fv = v - v0;
			auto at = [&](int uu, int vv) { return (float)(*t)[vv * o.res + uu]; };
			const float level = (at(u0, v0) * (1 - fu) + at(u1, v0) * fu) * (1 - fv) + (at(u0, v1) * (1 - fu) + at(u1, v1) * fu) * fv;
			u8& f = fog[j * n + i];
			f = std::min<u8>(f, (u8)lroundf(level));
			explored += f < 15;
		}
	return explored;
}

// Interior fog of war: the squares within reach of the player come out of it, the nearer the clearer (OpenMW's local
// map: an explore radius of 0.17 of a fog texture's width, 32 squares to an 8192-unit segment, so about 1350 units).
// Every frame, over the interior's local map area whether or not its picture has been drawn yet
void Session::revealLocalMap()
{
	if (w.current < 0 || !w.cells[w.current].live || !w.cells[w.current].interior)
		return;
	float localMin[2], localSize;
	if (!interiorMapArea(w.here(), &localMin[0], &localMin[1], &localSize))
		return;
	const int n = World::kMapFog;
	const std::string key = lower(w.cells[w.current].name);
	std::vector<u8>& fog = w.mapFog[key];
	if (fog.size() != (size_t)(n * n))
	{
		fog.assign(n * n, 15);
		auto omw = w.mapFogOpenmw.find(key);
		if (omw != w.mapFogOpenmw.end())
		{
			const int explored = fogFromOpenmw(omw->second, localMin, localSize, fog);
			logf("map: %s's map from the OpenMW save made ours (%d of its %d squares explored)", w.cells[w.current].name.c_str(),
				explored, n * n);
			w.mapFogOpenmw.erase(omw);
		}
	}
	else if (!w.mapFogOpenmw.empty())
		w.mapFogOpenmw.erase(key);         // (the game's own map of it stands: OpenMW's is never laid over it)
	const float radius = 0.17f * 31.0f * 8192.0f / 32.0f, square = localSize / n;
	float gx = (w.player.feet[0] - localMin[0]) / square, gy = (localMin[1] + localSize - w.player.feet[1]) / square;
	int reach = (int)ceilf(radius / square);
	for (int j = std::max(0, (int)gy - reach); j <= std::min(n - 1, (int)gy + reach); j++)
		for (int i = std::max(0, (int)gx - reach); i <= std::min(n - 1, (int)gx + reach); i++)
		{
			float dx = (i + 0.5f - gx) * square, dy = (j + 0.5f - gy) * square;
			float d2 = (dx * dx + dy * dy) / (radius * radius);
			if (d2 >= 1.0f)
				continue;
			u8 level = (u8)(d2 * 15.0f);
			u8& f = fog[j * n + i];
			if (level < f)
				f = level;
		}
}

// The player: Morrowind's compass arrow when the theme has it, else a red triangle
static void drawPlayerArrow(float sx, float sy, float yaw)
{
	if (uiPieceRotated("compass", sx, sy, 16, 16, yaw))
		return;
	float fx = sinf(yaw), fy = -cosf(yaw);
	u32 c = C2D_Color32(255, 60, 40, 255);
	C2D_DrawTriangle(sx + fx * 8, sy + fy * 8, c, sx - fx * 5 - fy * 5, sy - fy * 5 + fx * 5, c,
		sx - fx * 5 + fy * 5, sy - fy * 5 - fx * 5, c, 0.6f);
}

// A frame t pixels thick round x, y, w, h
static void ringRect(float x, float y, float w, float h, float t, u32 c)
{
	uiRect(x, y, w, t, c);
	uiRect(x, y + h - t, w, t, c);
	uiRect(x, y + t, t, h - 2 * t, c);
	uiRect(x + w - t, y + t, t, h - 2 * t, c);
}

// A map marker as Morrowind draws its door_icon texture: a hollow square, a bright ring between a dark rim outside
// and in, the middle clear, tinted with the font colour (OpenMW's MarkerWidget: normal, normal_over under the mouse)
static void drawMapMarker(float cx, float cy, float size, bool lit)
{
	float x = roundf(cx - size / 2), y = roundf(cy - size / 2), t = size >= 10.0f ? 2.0f : 1.0f;
	u32 c = lit ? col::textOver : col::text;
	u32 dim = C2D_Color32((u8)(((c >> 0) & 0xFF) / 3), (u8)(((c >> 8) & 0xFF) / 3), (u8)(((c >> 16) & 0xFF) / 3), 160);
	ringRect(x, y, size, size, 1.0f, dim);
	ringRect(x + 1, y + 1, size - 2, size - 2, t, c);
	ringRect(x + 1 + t, y + 1 + t, size - 2 - 2 * t, size - 2 - 2 * t, 1.0f, dim);
}

// A map note's marker (Tribunal's notes): a small red square, brighter while its text shows (OpenMW's custom marker)
static const int kMapNoteId = WindowManagerState::kMapNoteId;
static void drawNoteMarker(float cx, float cy, bool lit)
{
	float x = roundf(cx - 4), y = roundf(cy - 4);
	uiRect(x, y, 8, 8, C2D_Color32(20, 8, 6, 200));
	uiRect(x + 1, y + 1, 6, 6, lit ? C2D_Color32(255, 90, 60, 255) : C2D_Color32(200, 40, 30, 255));
}

// A marker's name in a framed box above it (below when there's no room), kept inside the view
static void drawMapTip(const std::string& name, float mx, float my, float x, float y, float vw)
{
	float tw = uiTextWidth(name, 0.45f), lh = uiLineHeight(0.45f);
	float lx = fminf(fmaxf(mx - tw / 2 - 3, x + 2), x + vw - tw - 8);
	float ly = my - 8 - lh - 4 < y + 2 ? my + 8 : my - 8 - lh - 4;
	uiRect(lx, ly, tw + 6, lh + 4, C2D_Color32(0, 0, 0, 200));
	uiFrame(lx, ly, tw + 6, lh + 4);
	uiText(lx + 3, ly + 2, 0.45f, col::header, name);
}

// Detect Animal / Enchantment / Key: what's within the spell's range (magnitude in feet) shows as dots
void Session::drawDetected(const std::function<bool(float, float, float*, float*)>& toScreen)
{
	float animal = w.effectTotal(64) * 22.0f, magic = w.effectTotal(65) * 22.0f, keys = w.effectTotal(66) * 22.0f;
	if (animal <= 0.0f && magic <= 0.0f && keys <= 0.0f)
		return;
	auto isKey = [](const std::string& id) { return id.compare(0, 4, "key_") == 0 || id.find("_key") != std::string::npos; };
	auto enchanted = [&](const std::string& id) { const Object* o = w.game.object(id); return o && !o->ench.empty(); };
	w.forLoadedRefs([&](int i) {
		const Ref& r = w.refs[i];
		if (!r.visible() || r.pickedUp)
			return;
		float dx = r.pos[0] - w.player.feet[0], dy = r.pos[1] - w.player.feet[1];
		float d = sqrtf(dx * dx + dy * dy);
		u32 colour = 0;
		if (animal > 0.0f && d < animal && r.actor >= 0 && !r.dead && w.game.actors[r.actor].creature)
			colour = C2D_Color32(230, 120, 60, 255);
		bool holdsMagic = r.obj && !r.obj->ench.empty(), holdsKey = isKey(r.idLower);
		for (auto& c : r.contents)
		{
			holdsMagic |= enchanted(c.second);
			holdsKey |= isKey(c.second);
		}
		if (!colour && magic > 0.0f && d < magic && holdsMagic)
			colour = C2D_Color32(120, 150, 255, 255);
		if (!colour && keys > 0.0f && d < keys && holdsKey)
			colour = C2D_Color32(250, 230, 90, 255);
		float sx, sy;
		if (colour && toScreen(r.pos[0], r.pos[1], &sx, &sy))
		{
			uiRect(sx - 2, sy - 2, 4, 4, C2D_Color32(0, 0, 0, 200));
			uiRect(sx - 1, sy - 1, 2, 2, colour);
		}
	});
}

// A part of a map picture (srcW x srcH pixels from srcX, srcY of a texW x texH texture) at (sx, sy), scaled.
// Whole-number scales stay crisp (nearest); the others are smoothed.
static void drawMapPart(C3D_Tex* tex, int texW, int texH, int srcX, int srcY, int srcW, int srcH, float sx, float sy, float scale)
{
	if (srcW <= 0 || srcH <= 0)
		return;
	GPU_TEXTURE_FILTER_PARAM filter = fabsf(scale - roundf(scale)) < 0.001f ? GPU_NEAREST : GPU_LINEAR;
	C3D_TexSetFilter(tex, filter, filter);
	Tex3DS_SubTexture sub = { (u16)srcW, (u16)srcH, (float)srcX / texW, 1.0f - (float)srcY / texH,
		(float)(srcX + srcW) / texW, 1.0f - (float)(srcY + srcH) / texH };
	C2D_Image img = { tex, &sub };
	C2D_DrawImageAt(img, sx, sy, 0.5f, nullptr, scale, scale);
}

// The fog of war over an interior's local map as a 32 x 32 texture (black, its alpha the fog), drawn over the picture
// smoothed so the edge of what was seen fades. False when there's none for the cell.
bool Session::drawLocalFog(float ox, float oy, float picture)
{
	if (w.current < 0 || !w.cells[w.current].interior)
		return false;
	auto it = w.mapFog.find(lower(w.cells[w.current].name));
	const int n = World::kMapFog;
	if (it == w.mapFog.end() || it->second.size() != (size_t)(n * n))
		return false;
	if (!fogTexReady)
	{
		if (!C3D_TexInit(&fogTex, n, n, GPU_RGBA8))
			return false;
		C3D_TexSetWrap(&fogTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		fogTexReady = true;
	}
	// The PICA's layout: 8 x 8 tiles in rows, the first row in memory the picture's top (v = 1, as the fog ramp's), Morton
	// order inside a tile; a texel is ABGR (alpha in the low byte). The fog's rows run from the north edge too
	u32* data = (u32*)fogTex.data;
	for (int row = 0; row < n; row++)
		for (int tx = 0; tx < n; tx++)
		{
			int ty = row;
			int m = (tx & 1) | ((ty & 1) << 1) | ((tx & 2) << 1) | ((ty & 2) << 2) | ((tx & 4) << 2) | ((ty & 4) << 3);
			int at = ((ty >> 3) * (n >> 3) + (tx >> 3)) * 64 + m;
			u8 a = (u8)(it->second[row * n + tx] * 17);
			data[at] = ((u32)8 << 24) | ((u32)7 << 16) | ((u32)6 << 8) | a;
		}
	C3D_TexFlush(&fogTex);
	C3D_TexSetFilter(&fogTex, GPU_LINEAR, GPU_LINEAR);
	Tex3DS_SubTexture sub = { (u16)n, (u16)n, 0.0f, 1.0f, 1.0f, 0.0f };
	C2D_Image img = { &fogTex, &sub };
	C2D_DrawImageAt(img, ox, oy, 0.5f, nullptr, picture / n, picture / n);
	return true;
}

// full: the map screen (pannable, the unvisited cells dark, detail tiles when zoomed in, markers whose names show
// under the finger); not full: the HUD's minimap, always round the player. local: the local map, else the world map
void Session::drawMapView(float x, float y, float vw, float vh, float zoom, bool full, bool local)
{
	C2D_Flush();
	C2D_Clip(x, y, vw, vh);
	uiRect(x, y, vw, vh, C2D_Color32(12, 9, 6, 255));
	bool outside = w.current >= 0 && !w.cells[w.current].interior;
	const UiInput& in = uiIn();
	float ax = 0, ay = 0;
	bool arrow = false;
	// The markers in view: where, which (a ref / a label), the name it shows, its size, the square it's under
	struct Marker { float sx, sy, size; int id; std::string name; };
	std::vector<Marker> markers;
	// (the cross: on the screen, and in the world once a view works it out)
	const bool cross = full && mapCrossUi;
	const float crossX = mapCrossFree ? mapCrossSX : x + vw / 2, crossY = mapCrossFree ? mapCrossSY : y + vh / 2;
	if (cross)
		mapCrossWorldOk = false;
	if (!local && ensureMapTexture(full))
	{
		const MapDef& m = w.game.map;
		// Map pixels, north up (the picture's own pixels, 1 = unitsPerPixel world units)
		auto mapX = [&](float wx) { return (wx - m.originX) / m.unitsPerPixel; };
		auto mapY = [&](float wy) { return m.height - (wy - m.originY) / m.unitsPerPixel; };
		// (indoors the world map opens on its middle: the player isn't on it)
		float cx = outside ? mapX(w.player.feet[0]) : m.width / 2.0f, cy = outside ? mapY(w.player.feet[1]) : m.height / 2.0f;
		if (full)
		{
			if (!mapViewSet)
			{
				mapCX = cx;
				mapCY = cy;
				mapViewSet = true;
			}
			cx = mapCX;
			cy = mapCY;
		}
		// The view stays on the map (centred when the map is smaller than the view)
		float halfW = vw / zoom / 2, halfH = vh / zoom / 2;
		cx = halfW * 2 >= m.width ? m.width / 2.0f : fmaxf(halfW, fminf(cx, m.width - halfW));
		cy = halfH * 2 >= m.height ? m.height / 2.0f : fmaxf(halfH, fminf(cy, m.height - halfH));
		if (full)
		{
			mapCX = cx;
			mapCY = cy;
		}
		// Top left of the view, on a whole screen pixel
		float left = roundf((cx - halfW) * zoom) / zoom, top = roundf((cy - halfH) * zoom) / zoom;
		float right = left + vw / zoom, bottom = top + vh / zoom;
		// The detail tiles that show, when zoomed in past the base picture's own pixels
		bool detail = false;
		if (full && zoom > 1.0f && m.detailUnitsPerPixel > 0.0f && !m.tiles.empty())
		{
			float ds = m.unitsPerPixel / m.detailUnitsPerPixel;      // detail pixels to a map pixel
			float zd = zoom / ds;
			bool seen[4] = {}, all = true;
			int count = (int)std::min<size_t>(m.tiles.size(), 4);
			for (int i = 0; i < count; i++)
			{
				const MapTile& t = m.tiles[i];
				seen[i] = t.x < right * ds && t.x + t.w > left * ds && t.y < bottom * ds && t.y + t.h > top * ds;
				all &= !seen[i] || ensureMapTile(i);
			}
			if (all)
			{
				detail = true;
				for (int i = 0; i < count; i++)
				{
					if (!seen[i])
						continue;
					const MapTile& t = m.tiles[i];
					int ix0 = std::max((int)floorf(left * ds), t.x), ix1 = std::min((int)ceilf(right * ds), t.x + t.w);
					int iy0 = std::max((int)floorf(top * ds), t.y), iy1 = std::min((int)ceilf(bottom * ds), t.y + t.h);
					drawMapPart(&mapTiles[i].tex, t.texWidth, t.texHeight, t.ox + ix0 - t.x, t.oy + iy0 - t.y, ix1 - ix0, iy1 - iy0,
						x + (ix0 - left * ds) * zd, y + (iy0 - top * ds) * zd, zd);
				}
			}
			// Memory is tight (not the Vita's: it keeps all four): only two tiles stay loaded beyond the ones in view
			int loaded = kOneScreen ? -count : 0;
			for (int i = 0; i < count; i++)
				loaded += mapTiles[i].loaded;
			for (int i = 0; i < count && loaded > 2; i++)
				if (mapTiles[i].loaded && !seen[i])
				{
					LinearGuard guard;
					C3D_TexDelete(&mapTiles[i].tex);
					mapTiles[i].loaded = false;
					loaded--;
				}
		}
		else if (zoom <= 1.0f && !kOneScreen)
			freeMapTiles();
		if (!detail)
		{
			int sx0 = (int)floorf(fmaxf(left, 0.0f)), sx1 = (int)ceilf(fminf(right, (float)m.width));
			int sy0 = (int)floorf(fmaxf(top, 0.0f)), sy1 = (int)ceilf(fminf(bottom, (float)m.height));
			drawMapPart(&mapTex, m.texWidth, m.texHeight, sx0, sy0, sx1 - sx0, sy1 - sy0, x + (sx0 - left) * zoom, y + (sy0 - top) * zoom, zoom);
		}
		if (cross)
		{
			mapCrossWorld[0] = m.originX + (left + (crossX - x) / zoom) * m.unitsPerPixel;
			mapCrossWorld[1] = m.originY + (m.height - (top + (crossY - y) / zoom)) * m.unitsPerPixel;
			mapCrossWorldOk = true;
		}
		auto toScreen = [&](float mx, float my, float* sx, float* sy) {
			*sx = x + (mapX(mx) - left) * zoom;
			*sy = y + (mapY(my) - top) * zoom;
			return *sx >= x && *sx < x + vw && *sy >= y && *sy < y + vh;
		};
		if (full)
		{
			// Morrowind's unexplored map: the cells never visited (or revealed by ShowMap) are dark
			const float cellPx = 8192.0f / m.unitsPerPixel;
			int gx0 = (int)floorf(m.originX / 8192.0f), gy0 = (int)floorf(m.originY / 8192.0f);
			int nx = (int)ceilf(m.width / cellPx), ny = (int)ceilf(m.height / cellPx);
			auto edgeX = [&](int gx) { return roundf(x + (mapX(gx * 8192.0f) - left) * zoom); };
			auto edgeY = [&](int gy) { return roundf(y + (mapY(gy * 8192.0f) - top) * zoom); };
			u32 fog = C2D_Color32(8, 7, 6, 225);
			for (int gy = gy0; gy < gy0 + ny; gy++)
			{
				float y1 = edgeY(gy), y0 = edgeY(gy + 1);       // its south and north edges
				if (y1 < y || y0 > y + vh)
					continue;
				for (int gx = gx0; gx < gx0 + nx; gx++)
				{
					if (w.mapCellSeen(gx, gy))
						continue;
					int run = gx;
					while (run + 1 < gx0 + nx && !w.mapCellSeen(run + 1, gy))
						run++;
					float x0 = edgeX(gx), x1 = edgeX(run + 1);
					if (x1 > x && x0 < x + vw)
						uiRect(x0, y0, x1 - x0, y1 - y0, fog);
					gx = run;
				}
			}
			}
			// The places the player has been to or learned about, each a marker (OpenMW's global map: a marker a
			// named place, the bigger the more cells it covers; its name under the mouse). The minimap shows them too
			{
			if (mapLabelCells.size() != m.labels.size())
				countMapLabelCells();
			for (size_t k = 0; k < m.labels.size(); k++)
			{
				const MapLabel& l = m.labels[k];
				float sx, sy;
				if (!w.mapKnown.count(lower(l.text)) || !toScreen(l.x, l.y, &sx, &sy))
					continue;
				float size = 12.0f + 2.0f * floorf(sqrtf((float)std::max(1, mapLabelCells[k])) - 1.0f) + (zoom >= 3.0f ? 2.0f : 0.0f);
				markers.push_back({ sx, sy, size, (int)k, l.text });
			}
		}
		// The player's notes outdoors (Tribunal)
		{
			for (size_t k = 0; k < w.mapNotes.size(); k++)
			{
				float sx, sy;
				if (w.mapNotes[k].cell.empty() && toScreen(w.mapNotes[k].x, w.mapNotes[k].y, &sx, &sy))
					markers.push_back({ sx, sy, 8.0f, kMapNoteId + (int)k, w.mapNotes[k].text });
			}
		}
		if (outside)
		{
			drawDetected(toScreen);
			toScreen(w.player.feet[0], w.player.feet[1], &ax, &ay);
			arrow = true;
		}
	}
	else if (local && localMapCell == (outside ? -2 : w.current))
	{
		// The whole picture fits the view at the first zoom step; zoomed in, the map screen opens on the player and
		// pans (the HUD's follows the player)
		const float texSize = 256.0f;
		float s = fminf(vw, vh) / texSize * zoom, picture = texSize * s;
		float px = (w.player.feet[0] - localMin[0]) / localSize * texSize;
		float py = (localMin[1] + localSize - w.player.feet[1]) / localSize * texSize;
		float cx = px, cy = py;
		bool opening = false;
		if (full)
		{
			// (the view starts on the player once the picture round them is there: outdoors a new one may still be
			// coming when the screen opens)
			if (!mapViewSet && px >= 0.0f && px <= texSize && py >= 0.0f && py <= texSize)
			{
				mapCX = px;
				mapCY = py;
				mapViewSet = true;
				opening = true;
			}
			cx = mapCX;
			cy = mapCY;
		}
		// (the map screen: the view opens as it always did, the picture centred if it fits, else on the player kept over
		// the picture; from then on it goes anywhere over the picture, whatever the zoom, the dark beyond it, and outdoors
		// the picture is drawn again round the view as it nears an edge (updateLocalMap). The HUD's stays on the picture)
		bool roam = full && mapViewSet && !opening;
		if (roam)
		{
			cx = fmaxf(0.0f, fminf(texSize, cx));
			cy = fmaxf(0.0f, fminf(texSize, cy));
		}
		float ox = roam ? x + vw / 2 - cx * s : picture <= vw ? x + (vw - picture) / 2.0f
			: fminf(x, fmaxf(x + vw - picture, x + vw / 2 - cx * s));
		float oy = roam ? y + vh / 2 - cy * s : picture <= vh ? y + (vh - picture) / 2.0f
			: fminf(y, fmaxf(y + vh - picture, y + vh / 2 - cy * s));
		ox = roundf(ox);
		oy = roundf(oy);
		if (cross)
		{
			mapCrossWorld[0] = localMin[0] + (crossX - ox) / s / texSize * localSize;
			mapCrossWorld[1] = localMin[1] + localSize - (crossY - oy) / s / texSize * localSize;
			mapCrossWorldOk = true;
		}
		if (full)
		{
			// (the view's centre as it ended up, kept on the picture)
			mapCX = roam ? cx : picture <= vw ? texSize / 2 : (x + vw / 2 - ox) / s;
			mapCY = roam ? cy : picture <= vh ? texSize / 2 : (y + vh / 2 - oy) / s;
		}
		// (the markers below don't need the picture)
		if (C3D_Tex* tex = rendererLocalMap())
		{
			Tex3DS_SubTexture sub = { 256, 256, 0.0f, 1.0f, 1.0f, 0.0f };
			C2D_Image img = { tex, &sub };
			C2D_DrawImageAt(img, ox, oy, 0.5f, nullptr, s, s);
		}
		// Doors, as Morrowind marks them; under the fog of war indoors, as OpenMW draws them (and no name shows)
		auto fog = !outside ? w.mapFog.find(lower(w.cells[w.current].name)) : w.mapFog.end();
		const int fn = World::kMapFog;
		w.forLoadedRefs([&](int i) {
			const Ref& r = w.refs[i];
			if (!r.hasDest || !r.visible() || r.destCell.empty())
				return;
			float tx = (r.pos[0] - localMin[0]) / localSize * texSize, ty = (localMin[1] + localSize - r.pos[1]) / localSize * texSize;
			float dx = roundf(ox + tx * s), dy = roundf(oy + ty * s);
			if (dx < x - 6 || dx > x + vw + 6 || dy < y - 6 || dy > y + vh + 6)
				return;
			if (fog != w.mapFog.end() && fog->second.size() == (size_t)(fn * fn))
			{
				int gi = std::max(0, std::min(fn - 1, (int)(tx / texSize * fn))), gj = std::max(0, std::min(fn - 1, (int)(ty / texSize * fn)));
				if (fog->second[gj * fn + gi] >= 12)
					return;
			}
			markers.push_back({ dx, dy, full ? 14.0f : 11.0f, i, w.game.cellLabel(r.destCell) });
		});
		// The player's notes here (Tribunal): an interior's own, or the outdoors'
		{
			std::string here = outside ? std::string() : lower(w.cells[w.current].name.str());
			for (size_t k = 0; k < w.mapNotes.size(); k++)
			{
				const World::MapNote& nt = w.mapNotes[k];
				if (nt.cell != here)
					continue;
				float tx = (nt.x - localMin[0]) / localSize * texSize, ty = (localMin[1] + localSize - nt.y) / localSize * texSize;
				float dx = roundf(ox + tx * s), dy = roundf(oy + ty * s);
				if (dx >= x && dx <= x + vw && dy >= y && dy <= y + vh)
					markers.push_back({ dx, dy, 8.0f, kMapNoteId + (int)k, nt.text });
			}
		}
		drawDetected([&](float mx, float my, float* sx, float* sy) {
			*sx = ox + (mx - localMin[0]) / localSize * texSize * s;
			*sy = oy + (localMin[1] + localSize - my) / localSize * texSize * s;
			return *sx >= x && *sx < x + vw && *sy >= y && *sy < y + vh;
		});
		ax = ox + px * s;
		ay = oy + py * s;
		arrow = true;
		// the fog over the picture, the markers under it drawn first (notes over it: the player wrote them)
		for (auto& mk : markers)
			if (mk.id < kMapNoteId)
				drawMapMarker(mk.sx, mk.sy, mk.size, false);
		drawLocalFog(ox, oy, picture);
		for (auto& mk : markers)
			if (mk.id >= kMapNoteId)
				drawNoteMarker(mk.sx, mk.sy, false);
	}
	else
		uiTextCentered(x + vw / 2, y + vh / 2 - 8, 0.45f, col::textDim, outside && !local ? "No map" : "...");
	if (!full)
	{
		extern void hudNoteMarkers(u32 n);
		hudNoteMarkers((u32)markers.size());
	}
	// A marker's name on the map screen: tap it, and it stays until the next tap (a finger dragged on the map pans it)
	int& pinned = local ? mapDoorTip : mapPlaceTip;
	auto markerAt = [&](float px, float py, float slack) {
		int found = -1;
		float best = 1e9f;
		for (auto& mk : markers)
		{
			float reach = fmaxf(11.0f, mk.size / 2 + 4) + slack;
			float ddx = px - mk.sx, ddy = py - mk.sy;
			if (fabsf(ddx) <= reach && fabsf(ddy) <= reach && ddx * ddx + ddy * ddy < best)
			{
				best = ddx * ddx + ddy * ddy;
				found = (int)(&mk - markers.data());
			}
		}
		return found;
	};
	if (cross)
	{
		// The cross: a tap puts it there (on a marker, onto it), a second tap on the same marker takes it away; whatever
		// marker it is over is the one whose name shows
		if (in.tapped && in.tapY >= y && in.tapY < y + vh && in.tapX >= x && in.tapX < x + vw)
		{
			const int k = markerAt(in.tapX, in.tapY, 0.0f);
			if (k >= 0 && markers[k].id == pinned && !mapCrossHidden)
				mapCrossHidden = true, mapCrossFree = false;
			else
			{
				mapCrossHidden = false;
				mapCrossFree = true;
				mapCrossEdge = false;
				mapCrossSX = k >= 0 ? markers[k].sx : (float)in.tapX;
				mapCrossSY = k >= 0 ? markers[k].sy : (float)in.tapY;
			}
			if (k >= 0)
				playSound(-1, "Menu Click");
		}
		const float hx = mapCrossFree ? mapCrossSX : x + vw / 2, hy = mapCrossFree ? mapCrossSY : y + vh / 2;
		const int k = mapCrossHidden || in.touching ? -1 : markerAt(hx, hy, 2.0f);
		const int over = k >= 0 ? markers[k].id : -1;
		if (over != mapCrossOver)
			pinned = over;
		mapCrossOver = over;
	}
	else if (full && in.tapped && in.tapY >= y && in.tapY < y + vh && in.tapX >= x && in.tapX < x + vw)
	{
		int tapped = -1;
		float best = 1e9f;
		for (auto& mk : markers)
		{
			float reach = fmaxf(11.0f, mk.size / 2 + 4);
			float ddx = in.tapX - mk.sx, ddy = in.tapY - mk.sy;
			if (fabsf(ddx) <= reach && fabsf(ddy) <= reach && ddx * ddx + ddy * ddy < best)
			{
				best = ddx * ddx + ddy * ddy;
				tapped = mk.id;
			}
		}
		pinned = tapped == pinned ? -1 : tapped;
		if (tapped >= 0)
			playSound(-1, "Menu Click");
	}
	if (!local)
		for (auto& mk : markers)
		{
			if (mk.id >= kMapNoteId)
				drawNoteMarker(mk.sx, mk.sy, mk.id == pinned);
			else
				drawMapMarker(mk.sx, mk.sy, mk.size, mk.id == pinned);
		}
	else
		for (auto& mk : markers)
			if (mk.id == pinned)
			{
				if (mk.id >= kMapNoteId)
					drawNoteMarker(mk.sx, mk.sy, true);
				else
					drawMapMarker(mk.sx, mk.sy, mk.size, true);
			}
	if (arrow)
		drawPlayerArrow(ax, ay, w.player.yaw);
	for (auto& mk : markers)
		if (mk.id == pinned)
			drawMapTip(mk.name, mk.sx, mk.sy, x, y, vw);
	C2D_Flush();
	C2D_ClipOff();
	uiFrame(x, y, vw, vh);
}

void Session::drawMap()
{
	static const float kMapZooms[kMapZoomSteps] = { 1.0f, 1.5f, 2.0f, 3.0f, 4.0f };
	const UiInput& in = uiIn();
	bool outside = w.current >= 0 && !w.cells[w.current].interior;
	header((mapLocal ? w.game.gmstLabel("slocal", "Local") : w.game.gmstLabel("sworld", "World")) + " " +
		w.game.gmstLabel("smap", "Map"), w.game.cellLabel(w.cellName()));
	// L / R step the zoom (about the view's centre); the D-pad and circle pad pan, so does a finger dragged on the map
	if ((in.down & KEY_L) && mapZoomIdx > 0)
		mapZoomIdx--;
	if ((in.down & KEY_R) && mapZoomIdx < kMapZoomSteps - 1)
		mapZoomIdx++;
	float zoom = kMapZooms[mapZoomIdx];
	if (mapViewSet)
	{
		// (the view's centre is in map pixels on the world map, in local map picture pixels on the local map)
		float unit = mapLocal ? 184.0f / 256.0f * zoom : zoom;
		const float panSpeed = 160.0f;                  // screen pixels a second
		float step = panSpeed * frameDt / unit;
		if (in.held & KEY_LEFT) mapCX -= step;
		if (in.held & KEY_RIGHT) mapCX += step;
		if (in.held & KEY_UP) mapCY -= step;
		if (in.held & KEY_DOWN) mapCY += step;
		if (in.touching && in.touchY >= 22 && in.touchY < 206)
		{
			mapCX -= in.dragDX / unit;
			mapCY -= in.dragDY / unit;
		}
	}
	drawMapView(0, 22, 320, 184, zoom, true, mapLocal);
	// Tribunal's map notes: Y writes one at the view's centre (its cross), X edits the one whose text shows, Y on it asks
	// to delete it (sDeleteNote); with the add-on only
	if (w.game.tribunal())
		mapNotesUi(zoom, outside);
	// The other map (Morrowind's World / Local button), zoom - and +, Close. The D-pad pans, so it doesn't move
	// the buttons' focus
	uiConsume(KEY_LEFT | KEY_RIGHT);
	if (uiButton(4, 208, 148, 28, (mapLocal ? w.game.gmstLabel("sworld", "World") : w.game.gmstLabel("slocal", "Local")) + " " +
		w.game.gmstLabel("smap", "Map")))
	{
		playSound(-1, "Menu Click");
		mapLocal = !mapLocal;
		if (outside)
			mapLocalOutdoors = mapLocal;
		mapDoorTip = -1;
		mapPlaceTip = -1;
		mapViewSet = false;
	}
	// (the - and + as bars: the font's glyphs sit off centre in a button)
	auto zoomButton = [&](float bx, bool plus, bool enabled) {
		bool hit = uiButton(bx, 208, 36, 28, "", false, enabled);
		u32 c = enabled ? col::text : col::textDim;
		uiRect(bx + 12, 221, 12, 2, c);
		if (plus)
			uiRect(bx + 17, 216, 2, 12, c);
		return hit;
	};
	if (zoomButton(156, false, mapZoomIdx > 0))
		mapZoomIdx--;
	if (zoomButton(196, true, mapZoomIdx < kMapZoomSteps - 1))
		mapZoomIdx++;
	if (uiButton(236, 208, 80, 28, w.game.gmst("sclose", "Close")) || (in.down & KEY_B))
		closeScreen();
}

// Tribunal's map notes on the map screen (OpenMW: a custom marker, its note written in sEditNote's dialog and deleted
// after sDeleteNote's question): Y writes a new one at the view's centre, X edits the one whose text shows, Y on it asks
// to delete it. Notes are the outdoors' (cell "") or an interior's
void Session::mapNotesUi(float zoom, bool outside)
{
	const UiInput& in = uiIn();
	(void)zoom;
	int& pinned = mapLocal ? mapDoorTip : mapPlaceTip;
	int note = pinned >= kMapNoteId && pinned - kMapNoteId < (int)w.mapNotes.size() ? pinned - kMapNoteId : -1;
	// the cross the new note goes under, the hint
	uiRect(158, 22 + 92 - 0.5f, 5, 1, col::textDim);
	uiRect(160 - 0.5f, 22 + 90, 1, 5, col::textDim);
	uiText(4, 192, 0.36f, col::textDim, note >= 0 ? "X: edit note   Y: delete" : "Y: note here");
	if (mapNoteAsk)
	{
		uiPanel(70, 80, 180, 70);
		uiTextCentered(160, 92, 0.45f, col::text, w.game.gmst("sdeletenote", "Delete Note?"));
		bool yes = uiButton(84, 116, 70, 24, w.game.gmst("syes", "Yes")) || (in.down & KEY_A);
		bool no = uiButton(166, 116, 70, 24, w.game.gmst("sno", "No")) || (in.down & KEY_B);
		if (yes && note >= 0)
		{
			w.mapNotes.erase(w.mapNotes.begin() + note);
			pinned = -1;
			logf("map: note deleted (%d notes)", (int)w.mapNotes.size());
		}
		if (yes || no)
		{
			mapNoteAsk = false;
			playSound(-1, "Menu Click");
		}
		uiConsume(KEY_A | KEY_B | KEY_X | KEY_Y);
		return;
	}
	if ((in.down & KEY_X) && note >= 0)
	{
		mapNoteEdit = note;
		wantText = TEXT_MAPNOTE;
		playSound(-1, "Menu Click");
	}
	else if ((in.down & KEY_Y) && note >= 0)
		mapNoteAsk = true;
	else if (in.down & KEY_Y)
	{
		// the view's centre as a world spot
		if (mapLocal)
		{
			// (before the local map is drawn its bounds aren't known: the note goes where the player stands)
			bool ready = localMapCell == (outside ? -2 : w.current);
			mapNoteAt[0] = ready ? localMin[0] + mapCX / 256.0f * localSize : w.player.feet[0];
			mapNoteAt[1] = ready ? localMin[1] + localSize - mapCY / 256.0f * localSize : w.player.feet[1];
			mapNoteCell = outside ? std::string() : lower(w.cells[w.current].name.str());
		}
		else
		{
			const MapDef& m = w.game.map;
			mapNoteAt[0] = m.originX + mapCX * m.unitsPerPixel;
			mapNoteAt[1] = m.originY + (m.height - mapCY) * m.unitsPerPixel;
			mapNoteCell.clear();
		}
		mapNoteEdit = -1;
		wantText = TEXT_MAPNOTE;
		playSound(-1, "Menu Click");
	}
	uiConsume(KEY_X | KEY_Y);
}
