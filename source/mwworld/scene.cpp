// The loaded cells: entering, streaming exterior cells, memory, eviction
#include "components/debug/measure.hpp"
#include "mwrender/objectpaging.hpp"
#include "mwworld/worldimp.hpp"
#include "mwrender/npcanimation.hpp"
#include "platform/gpumem.hpp"
#include "components/files/datapath.hpp"

#include "platform/sys.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "platform/linear.hpp"
#include "platform/memstat.hpp"
#include <malloc.h>
#include "components/debug/debuglog.hpp"
#include "mwworld/worldhelpers.hpp"
#include <array>
#include <functional>
#include <sys/stat.h>
#include <tex3ds.h>
#include <citro2d.h>
#include "mwbase/session.hpp"
#include "mwsound/soundmanagerimp.hpp"

int World::refsInMemory() const
{
	int n = 0;
	for (auto& c : cells)
		if (c.refsLoaded)
			n += c.refCount;
	return n;
}

void World::rebuildScriptIndex()
{
	for (auto& r : refs)
		r.script = -1;
	for (size_t k = 0; k < scripts.size(); k++)
		if (scripts[k].ref >= 0 && scripts[k].item.empty())
			refs[scripts[k].ref].script = k;
}

bool World::evictCell(int c)
{
	LevelCell& lc = cells[c];
	// (out of heap putting its changes together: the cell stays, changes and all, and memory is given back first. A
	// null text taken for a string crashed an Old 3DS at Fort Frostmoth)
	bool failed = false;
	std::string state = cellStateText(c, &failed);
	if (failed)
	{
		logf("world: %s objects stay: no heap to keep their changes", lc.file.c_str());
		g_memoryLow = true;
		return false;
	}
	if (!state.empty())
		storeCellState(lc.file, state);
	// References placed while playing in this cell go (they aren't kept)
	for (size_t k = 0; k < spawned.size();)
	{
		int i = spawned[k];
		if (refs[i].cell != c || !refs[i].spawnedRef)
		{
			k++;
			continue;
		}
		if (refs[i].dropped)
		{
			if (!refs[i].pickedUp)
			{
				DroppedItem d;
				d.item = { refs[i].idLower, refs[i].count, false, refs[i].dropState.condition, refs[i].dropState.soul,
					refs[i].dropState.charge };
				d.cell = lc.file;
				memcpy(d.pos, refs[i].pos, sizeof(d.pos));
				d.yaw = refs[i].rot[2];
				d.tilt = refs[i].rot[0];
				d.spin = refs[i].rot[1];
				droppedWaiting.push_back(d);
			}
		}
		else if (!refs[i].ally)
		{
			PendingSpawn p = { refs[i].idLower, lc.file, { refs[i].pos[0], refs[i].pos[1], refs[i].pos[2] },
				refs[i].rot[2], refs[i].health, refs[i].dead, true, refs[i].contents };
			pendingSpawns.push_back(p);
			logf("world: placed %s waits for %s", p.id.c_str(), p.cell.c_str());
		}
		for (size_t s = 0; s < scripts.size(); s++)
			if (scripts[s].ref == i && scripts[s].item.empty())
			{
				scripts.erase(scripts.begin() + s);
				break;
			}
		refs[i] = Ref();
		refs[i].cell = -1;
		freeRefSlots(*this, i, 1);
		spawned.erase(spawned.begin() + k);
	}
	// Its own people moved elsewhere (PositionCell) go with it: where they stand is in its changes ("at"), and the cell
	// is read back, them with it, when that place loads (readMovedIn)
	spawned.erase(std::remove_if(spawned.begin(), spawned.end(),
		[&](int i) { return refs[i].cell == c && !refs[i].spawnedRef; }), spawned.end());
	int first = lc.refBase, last = lc.refBase + lc.refCount;
	// Their scripts stop (the locals went into the state); carried items' scripts carry on alone.
	// Compacted in place: a fresh full-size vector per eviction moved the whole block across the heap
	// every few seconds, leaving a same-sized hole behind each move (fragmentation the Old 3DS can't afford)
	size_t keep = 0;
	for (size_t si = 0; si < scripts.size(); si++)
	{
		ScriptInstance& s = scripts[si];
		// a global script started on one of them (ref->StartScript) keeps it by cell file + index: the slot is freed
		// and reused by other cells, so the number alone would point at another object or at nothing
		if (s.target >= first && s.target < last)
		{
			s.targetCell = lc.file;
			s.targetIndex = s.target - first;
			s.target = -1;
		}
		if (s.ref >= first && s.ref < last)
		{
			if (s.item.empty())
				continue;
			s.ref = -1;
		}
		if (keep != si)
			scripts[keep] = std::move(s);
		keep++;
	}
	scripts.resize(keep);
	for (int i = first; i < last; i++)
	{
		refs[i] = Ref();
		refs[i].cell = -1;
	}
	freeRefSlots(*this, first, lc.refCount);
	for (int i = lc.pathBase; i < lc.pathBase + lc.pathCount; i++)
	{
		// the neighbours' links into these points go too (the slots get reused)
		for (int nb : pathPoints[i].links)
			if (nb < lc.pathBase || nb >= lc.pathBase + lc.pathCount)
			{
				auto& l = pathPoints[nb].links;
				l.erase(std::remove_if(l.begin(), l.end(), [&](int x) { return x >= lc.pathBase && x < lc.pathBase + lc.pathCount; }),
					l.end());
			}
		pathPoints[i].links.clear();
		pathPoints[i].cell = -1;
	}
	if (lc.pathCount)
		freeSlots(freePaths, lc.pathBase, lc.pathCount);
	logf("world: %s objects out of memory (%d, %s)", lc.file.c_str(), lc.refCount,
		state.empty() ? "unchanged" : "changes kept");
	lc.refsLoaded = false;
	lc.refBase = lc.refCount = lc.pathBase = lc.pathCount = 0;
	lc.droppedAt = time;
	rebuildScriptIndex();
	return true;
}

int World::evictCells(int budget, const std::function<bool(int)>& inUse, bool now_)
{
	int total = refsInMemory(), evicted = 0;
	while (total > budget)
	{
		int best = -1;
		for (size_t c = 0; c < cells.size(); c++)
		{
			const LevelCell& lc = cells[c];
			if (!lc.refsLoaded || lc.live || (int)c == current || (best >= 0 && lc.lastUsed >= cells[best].lastUsed))
				continue;
			// ... nor one a script asked for in the last seconds: it would be read straight back. On an Old 3DS
			// out of heap, a quest script's remote ref read Caius Cosades's house back every few frames as fast
			// as it went (heap churn on the edge of running out). Game seconds, not the machine's: a busy PC ran fewer frames
			// in 10 of its own, kept other cells, and a test's later fights went another way (uber-main-quest in a full suite)
			// One read back within a minute of going (a global script asking after someone far away every 15 to 20
			// seconds: Carius in Fort Frostmoth, the Cavern of the Incarnate, Therana's chamber) stays two minutes after
			// each ask: dropped at 10, an Old 3DS read four such cells back every 17 seconds, 75 to 400 ms each, and
			// the heap went to holes no cell fitted. Not while the cells near the player wait for room in the heap:
			// they come first
			if (time - lc.askedAt < (lc.askedBack && !heapShort ? 120.0f : 10.0f) && !now_)
				continue;
			bool busy = false;
			// (or one of its own people a quest moved into a loaded place, PositionCell: freed, they went from beside the player)
			for (int i = lc.refBase; i < lc.refBase + lc.refCount && !busy; i++)
				busy = inUse(i) || (refs[i].at >= 0 && cells[refs[i].at].live);
			// ... or one of its references stands in a loaded cell now (PositionCell). One standing somewhere far is kept
			// in the cell's changes ("at") and read back with the cell when that place loads: Mehra Milo moved to
			// Holamayan kept the Library of Vivec's 467 objects in memory for the rest of the game
			for (int s : spawned)
				busy |= refs[s].cell == (int)c && refs[s].at >= 0 && cells[refs[s].at].live;
			// ... or a path someone in a loaded cell is walking
			for (size_t i = 0; i < refs.size() && !busy; i++)
				if (refs[i].cell >= 0 && active(i))
					for (int pt : refs[i].path)
						busy |= pt >= lc.pathBase && pt < lc.pathBase + lc.pathCount;
			if (!busy)
				best = c;
		}
		if (best < 0)
			break;
		total -= cells[best].refCount;
		if (!evictCell(best))
			break;
		evicted++;
	}
	return evicted;
}

// Why evictCells would keep a cell's objects now, in a few words ("" when it wouldn't): the log's answer to "what is
// filling the heap" on a console, where a test's checks can't look
std::string World::holdReason(int c, const std::function<bool(int)>& inUse) const
{
	const LevelCell& lc = cells[c];
	if (!lc.refsLoaded)
		return "";
	if (lc.live)
		return "loaded";
	if ((int)c == current)
		return "the player's cell";
	if (time - lc.askedAt < (lc.askedBack && !heapShort ? 120.0f : 10.0f))
		return "a script asked for it";
	for (int i = lc.refBase; i < lc.refBase + lc.refCount; i++)
	{
		if (inUse(i))
			return "in use: " + refs[i].idLower;
		if (refs[i].at >= 0 && cells[refs[i].at].live)
			return refs[i].idLower + " of it stands in " + cells[refs[i].at].file;
	}
	for (size_t i = 0; i < refs.size(); i++)
		if (refs[i].cell >= 0 && active(i))
			for (int pt : refs[i].path)
				if (pt >= lc.pathBase && pt < lc.pathBase + lc.pathCount)
					return refs[i].idLower + " walks its path";
	return "";
}

// What character creation's scripts leave behind that later play needs: the Census and Excise Office's inner door, which the
// guard's CharGenDoorGuardTalker unlocks once the player has the papers (Socucius Ergalla is behind it), and the scripts as they
// end: the people's "state" at -1 (CharGenClassNPC then lets Socucius Ergalla talk, at 0 an A on him started the class menu over),
// the one-shot doors and messages "done"
void World::postChargenRef(Ref& r)
{
	static const char* const kDone[][2] = { { "chargen class", "state" }, { "chargen name", "state" }, { "chargen dock guard", "state" },
		{ "chargen boat guard 2", "state" }, { "chargen captain", "state" }, { "chargen door guard", "done" }, { "chargen captain", "done" },
		{ "chargen exit door", "done" }, { "chargen door captain", "done" }, { "chargen_shipdoor", "done" }, { "chargendoorjournal", "done" },
		{ "chargen_bed", "done" }, { "chargen barrel fatigue", "done" }, { "chargen dagger", "done" } };
	if (r.idLower.compare(0, 7, "chargen") != 0)
		return;
	if (r.idLower == "chargen door hall" && r.lockLevel > 0)
		r.lockLevel = -r.lockLevel;
	for (const auto& d : kDone)
		if (r.idLower == d[0])
		{
			float* v = r.script >= 0 ? scripts[r.script].local(d[1]) : nullptr;
			if (v)
				*v = strcmp(d[1], "state") == 0 ? -1.0f : 1.0f;
		}
}

bool World::cellExits(int ci, std::vector<DoorExit>& out)
{
	out.clear();
	if (ci < 0)
		return false;
	auto take = [&](const Ref& d) {
		if (d.recType != REC_DOOR || !d.hasDest || d.destUnconverted)
			return;
		DoorExit e;
		e.outdoors = d.destHasGrid;
		memcpy(e.pos, d.destPos, sizeof(e.pos));
		e.yaw = d.destRot[2];
		e.cell = d.destHasGrid ? -1 : cellIndex(d.destCell);
		out.push_back(e);
	};
	if (cells[ci].refsLoaded)
	{
		for (int i = cells[ci].refBase; i < cells[ci].refBase + cells[ci].refCount; i++)
			take(refs[i]);
		return true;
	}
	// (parsed and dropped: from Tribunal's cells, whose doors never lead outdoors, an Intervention's search read the
	// whole of Mournhold, Old Mournhold, Bamz-Amschend and Norenen-dur into memory, about 12000 objects of 832 bytes,
	// and the Old 3DS ran out of heap at the next town)
	ParsedRefs p;
	if (!parseRefs(*this, ci, p, fillLevel(ci)))
		return false;
	for (const Ref& d : p.refs)
		take(d);
	return true;
}

bool g_scriptRunning = false;          // (#36) a script is running (scriptsRun): what read a cell's objects, in the log

bool World::ensureRefs(int cellIndex)
{
	if (cellIndex >= 0)
		cells[cellIndex].askedAt = time;
	if (cellIndex < 0 || cells[cellIndex].refsLoaded)
		return cellIndex >= 0;
	ParsedRefs p;
	u64 start = sysTimeMs();
	if (!parseRefs(*this, cellIndex, p, fillLevel(cellIndex)))
		return false;
	appendRefs(*this, cellIndex, p);
	LevelCell& lc = cells[cellIndex];
	lc.reads++;
	lc.askedBack |= time - lc.droppedAt < 60.0f;
	// (#36: the card's part and the text's: a script's first run in Vivec read two cells' objects for 0.3 s each, on
	// the first frame after the load)
	logf("world: read %s objects (%d) in %llu ms (card %.1f, text %.1f)%s%s", lc.file.c_str(), lc.refCount, sysTimeMs() - start,
		p.readTicks * 1000.0f / kSysTickHz, p.parseTicks * 1000.0f / kSysTickHz,
		g_scriptRunning ? ", for a script" : "", lc.askedBack ? ", kept longer now (asked back soon after it went)" : "");
	return true;
}

Actor* World::actorOf(int ri)
{
	ActorSet* set = actorsOf(ri);
	return set && refs[ri].anim >= 0 ? &set->actors[refs[ri].anim] : nullptr;
}

// Puts an NPC's mesh and collision where its reference is (after moving) and lays the dead down
void World::syncActor(int ri)
{
	Ref& r = refs[ri];
	r.fitBox();
	Cell* c = cellOf(ri);
	if (c && r.cellActor >= 0)
	{
		CellActor& ca = c->actors[r.cellActor];
		memcpy(ca.pos, r.pos, sizeof(ca.pos));
		ca.yaw = r.rot[2];
		// (SetScale: the cylinder grows with them. None while disabled: Siege at Firemoth's crew, switched off on the Seyda
		// Neen dock until the quest, stood there as invisible walls, one where the player comes off the prison ship)
		ca.radius = r.dead || !r.visible() ? 0.0f : 28.0f * r.scaleFactor;
		// a creature's own box, at its size (a Grizzly's record makes it 1.5): a bear blocked only as a cylinder 28 across
		// at its middle, and the player walked into its head and its back
		const ActorDef& def = game.actors[r.actor];
		ca.box = def.hasBox && !r.werewolf;
		if (ca.box)
		{
			float s = r.scale > 0.0f ? r.scale : 1.0f;
			if (const Actor* m = actorOf(ri))
				s = sqrtf(m->place[0] * m->place[0] + m->place[4] * m->place[4] + m->place[8] * m->place[8]);
			ca.half[0] = def.box[2] * s;
			ca.half[1] = def.box[3] * s;
			ca.off[0] = def.box[0] * s;
			ca.off[1] = def.box[1] * s;
		}
	}
	Actor* a = actorOf(ri);
	if (!a)
		return;
	if (a->scaleFactor != r.scaleFactor)
	{
		// SetScale since its place was made (a cell read again starts from the level's size): its size, not its spot
		float k = r.scaleFactor / a->scaleFactor;
		for (int i = 0; i < 12; i++)
			if (i % 4 != 3)
				a->place[i] *= k;
		a->scaleFactor = r.scaleFactor;
	}
	if (r.moved)
		actorSetPlacement(*a, r.pos[0], r.pos[1], r.pos[2] + r.boxLift, r.rot[2]);
	ActorSet& set = *actorsOf(ri);
	// a corpse that was already lying there is laid down at once; one that has just died keeps playing its fall
	int group = a->group;
	AnimMode mode = a->mode;
	if (r.dead && actorPlay(set, *a, r.deathGroup, ANIM_HOLD) && (a->group != group || a->mode != mode))
		a->time = actorSkeleton(set, a->skeleton).groups[a->group].stop;
}

void World::refreshHidden()
{
	for (LoadedCell* l : loaded)
	{
		const LevelCell& lc = cells[l->index];
		for (int i = lc.refBase; i < lc.refBase + lc.refCount; i++)
			if (refs[i].visible())
			{
				showRanges(*this, refs[i]);
				if (refs[i].colGone)
					hideCollision(*this, refs[i]);
			}
			else
				hideRanges(*this, refs[i]);
	}
}

int World::cellIndex(const std::string& name) const
{
	if (nameIndexOf != cells.size() || nameIndex.empty())
	{
		nameIndex.clear();
		nameIndex.reserve(cells.size() * 2);
		for (size_t i = 0; i < cells.size(); i++)
		{
			nameIndex.emplace(lower(cells[i].name), (int)i);
			nameIndex.emplace(cells[i].file, (int)i);
		}
		nameIndexOf = cells.size();
	}
	auto it = nameIndex.find(lower(name));
	return it == nameIndex.end() ? -1 : it->second;
}

int World::gridCell(int gx, int gy) const
{
	auto it = gridIndex.find(((long long)gx << 32) ^ (unsigned)gy);
	return it == gridIndex.end() ? -1 : it->second;
}

bool World::isStartCell() const
{
	std::string l = lower(game.cellName);
	return lower(cells[current].name) == l || cells[current].file == l;
}

bool World::sameSpace(int a, int b) const
{
	const LevelCell& ca = cells[placeOf(a)];
	const LevelCell& cb = cells[placeOf(b)];
	return placeOf(a) == placeOf(b) || (!ca.interior && !cb.interior);
}

Scene World::scene()
{
	Scene s;
	for (LoadedCell* l : loaded)
		s.cells.push_back(&l->cell);
	s.here = current >= 0 && cells[current].live ? &cells[current].live->cell : nullptr;
	// Outdoors, whether the cell under the player's feet is loaded (a neighbour still streaming in: the feet are held
	// where they are until it is, playerUpdate). Off the level's cells (the sea past the island) counts as loaded: as ever
	if (current >= 0 && !cells[current].interior)
	{
		int under = gridCell((int)floorf(player.feet[0] / 8192.0f), (int)floorf(player.feet[1] / 8192.0f));
		s.groundThere = under < 0 || cells[under].live != nullptr;
	}
	return s;
}

// ---- cells only to be seen (World::scenery)

// A cell's geometry kept to be looked at: what isn't there now (taken, disabled) hidden for good, the doors where they
// stand, its people and its collision let go. fresh: just read, its references still counted from the cell's first
static void makeScenery(World& w, int index, LoadedCell* l, bool fresh)
{
	LevelCell& lc = w.cells[index];
	const int base = fresh ? lc.refBase : 0;
	Cell& c = l->cell;
	auto there = [&](int ref) { return ref < 0 || ref >= (int)w.refs.size() || w.refs[ref].visible(); };
	if (fresh)
		for (int i = lc.refBase; i < lc.refBase + lc.refCount; i++)
			if (!w.refs[i].visible())
				for (auto& r : w.refs[i].ranges)
				{
					const MergedAt at = r.batch >= 0 && r.batch < (int)l->merged.size() ? l->merged[r.batch] : MergedAt();
					if (at.batch >= 0 && at.batch < (int)c.batches.size() && c.batches[at.batch].indices
						&& at.first + r.first + r.count <= c.batches[at.batch].numIndices)
					{
						u16* idx = c.batches[at.batch].indices + at.first + r.first;
						std::fill(idx, idx + r.count, idx[0]);
						gpuMemFlush(idx, r.count * 2);
					}
				}
	for (auto& p : c.places)
	{
		// (one that isn't there: drawn nowhere, a placement's place in the list is its colours')
		if (p.ref >= 0 && !there(p.ref + base))
			for (int k = 0; k < 3; k++)
				p.bmin[k] = p.bmax[k] = 1e8f;
		p.ref = -1;
	}
	l->doorAt.clear();
	for (auto& d : c.doors)
	{
		std::array<float, 12> at = {};
		const int ref = d.ref + base;
		if (ref >= 0 && ref < (int)w.refs.size() && w.refs[ref].visible())
		{
			const Ref& r = w.refs[ref];
			C3D_Mtx m;
			Mtx_Identity(&m);
			Mtx_Translate(&m, r.pos[0], r.pos[1], r.pos[2], true);
			Mtx_RotateX(&m, -r.rot[0], true);
			Mtx_RotateY(&m, -r.rot[1], true);
			Mtx_RotateZ(&m, -r.rot[2], true);
			Mtx_RotateZ(&m, -r.doorAngle, true);
			Mtx_Scale(&m, r.scale, r.scale, r.scale);
			for (int k = 0; k < 3; k++)
				at[k * 4] = m.r[k].x, at[k * 4 + 1] = m.r[k].y, at[k * 4 + 2] = m.r[k].z, at[k * 4 + 3] = m.r[k].w;
		}
		l->doorAt.push_back(at);               // (all zero: not there)
	}
	actorsFree(l->actors);
	c.collision = CollisionMesh();
	c.actors = {};
	c.blockers = {};
	l->glowRefs.clear();
	l->lightRefs.clear();
	lc.far = l;
	w.scenery.push_back(l);
}

static void freeSceneryCell(World& w, int index)
{
	LoadedCell* l = w.cells[index].far;
	if (!l)
		return;
	cellFree(l->cell, w.textures);
	w.scenery.erase(std::remove(w.scenery.begin(), w.scenery.end(), l), w.scenery.end());
	w.cells[index].far = nullptr;
	delete l;
}

void World::freeScenery(int keepRadius)
{
	for (int i = (int)scenery.size() - 1; i >= 0; i--)
	{
		const LevelCell& l = cells[scenery[i]->index];
		if (keepRadius < 0 || current < 0 || (!cells[current].interior
			&& (abs(l.gx - cells[current].gx) > keepRadius || abs(l.gy - cells[current].gy) > keepRadius)))
			freeSceneryCell(*this, scenery[i]->index);
	}
}

// Room for more of it: what the loaded cells, the sounds and the menus may still ask for stays free
static bool roomForScenery()
{
	return gpuMemAvail() > (32u << 20) && heapInUse() + (40u << 20) < sysHeapBytes();
}

// Makes a freshly loaded cell part of the world: its references find their meshes
// How long the parts of a cell's joining take, told when they are more than a frame has to spare
struct JoinTimes
{
	u64 at = sysTick();
	std::string line;
	float total = 0.0f;
	void part(const char* name)
	{
		const u64 now = sysTick();
		const float ms = (float)(now - at) * 1000.0f / kSysTickHz;
		at = now;
		total += ms;
		char t[48];
		snprintf(t, sizeof(t), " %s %.1f", name, ms);
		if (ms >= 1.0f)
			line += t;
	}
};

static void integrateLevelCell(World& w, int index, LoadedCell* l)
{
	LevelCell& lc = w.cells[index];
	JoinTimes times;
	w.respawnCell(index);               // before it is live: revived actors come in standing
	times.part("respawn");
	// (water a script moved stays where it was put)
	if (lc.interior)
	{
		auto wl = w.waterLevels.find(lower(lc.name.str()));
		if (wl != w.waterLevels.end())
			moveCellWater(l->cell, wl->second);
	}
	freeSceneryCell(w, index);          // (seen until now)
	lc.live = l;
	lc.loadedAt = w.time;
	w.loaded.push_back(l);
	char map[256];
	if (heapMapLine(map, sizeof(map)))
		logf("heapmap: %s in, %d KB used, arena %u KB used (biggest free %u KB): %s", lc.file.c_str(), mallinfo().uordblks / 1024,
			(unsigned)(cellArenaUsed() / 1024), (unsigned)(cellArenaLargest() / 1024), map);
	// A cell that comes back within a few seconds of being freed: the border between two cells thrashes it
	if (!lc.interior && w.time - lc.freedAt < 3.0f)
		monitorOnce(("cellthrash:" + lc.file).c_str(), "%s was freed and loaded again within %.1f s", lc.file.c_str(),
			w.time - lc.freedAt);
	times.part("lists");
	// Cell files number references within the cell
	for (auto& a : l->actors.actors)
		if (a.ref >= 0)
			a.ref += lc.refBase;
	for (auto& d : l->cell.doors)
		d.ref += lc.refBase;
	for (auto& p : l->cell.places)
		p.ref += lc.refBase;
	// (one that stands in another cell now keeps its mesh and place there: its entries here go unused, and
	// that cell's, when it is loaded too, are left alone)
	for (size_t k = 0; k < l->actors.actors.size(); k++)
		if (l->actors.actors[k].ref >= 0)
		{
			if (w.refs[l->actors.actors[k].ref].at >= 0)
				l->actors.actors[k].ref = -1;
			else
				w.refs[l->actors.actors[k].ref].anim = k;
		}
	// Cell::actors lists the cell's NPCs in reference order
	int cylinder = 0;
	for (int i = lc.refBase; i < lc.refBase + lc.refCount; i++)
		if (w.refs[i].actor >= 0 && cylinder < (int)l->cell.actors.size())
		{
			if (w.refs[i].at >= 0)
				l->cell.actors[cylinder].radius = 0.0f;
			else
				w.refs[i].cellActor = cylinder;
			cylinder++;
		}
	for (int i = lc.refBase; i < lc.refBase + lc.refCount; i++)
	{
		if (w.refs[i].at >= 0)
		{
			if (!w.cells[w.refs[i].at].live)
				w.refs[i].anim = w.refs[i].cellActor = -1;
			continue;                      // it stands in another cell now
		}
		if (w.refs[i].relib || w.refs[i].look > 0)
		{
			// a leveled pick, or a look for the player's level (ActorDef::looks): drawn from its own library, not the
			// cell's; the look in the light the cell placed it in
			u8 tint[3] = {};
			const Actor* placed = w.refs[i].look > 0 ? w.actorOf(i) : nullptr;
			if (placed)
				memcpy(tint, placed->tint, sizeof(tint));
			const u64 from = sysTick();
			w.detachActor(i);
			w.attachSpawned(i, placed ? tint : nullptr);
			if (sysTick() - from > kSysTickHz / 200)
				logf("world: %s from its own library in %.1f ms", w.refs[i].id.c_str(), (float)(sysTick() - from) * 1000.0f / kSysTickHz);
			continue;
		}
		w.syncActor(i);
		w.actorGear(i);
		w.refs[i].humanAnim = -1;
		if (w.refs[i].werewolf)
			w.werewolfBody(i);             // still in wolf form from before
		if (!w.refs[i].visible())
			hideRanges(w, w.refs[i]);
		else if (w.refs[i].colGone)
			hideCollision(w, w.refs[i]);
		// enchanted things lying about shimmer: listed once here, not looked for every frame (mwrender/renderingmanager.cpp)
		const Ref& r = w.refs[i];
		if (r.obj && !r.obj->ench.empty() && !r.ranges.empty())
			if (u32 glow = w.game.enchantGlow(r.id))
				l->glowRefs.push_back({ i, glow });
		// (lights, listed once too: Session lights people by those near where they stand now)
		if (r.obj && r.obj->recType == REC_LIGH && r.obj->lightRadius > 0 && !(r.obj->flags & 0x20))     // (LHDT 0x20: off by default)
			l->lightRefs.push_back(i);
	}
	times.part("objects");
	lc.lastUsed = ++w.useTick;
	w.readMovedIn(index);
	times.part("moved in");
	for (int i : w.spawned)
		if (w.placeOf(i) == index)
			w.attachSpawned(i);
	times.part("spawned");
	w.rebuildLoadedLists();
	times.part("loaded lists");
	if (times.total > 10.0f)
		logf("world: %s joined in %.1f ms:%s", lc.file.c_str(), times.total, times.line.c_str());
}

// The single free block of heap a cell read wants: 1.5 MB for its collision's arrays, the biggest it takes; 512 KB while
// the cells' arena has a megabyte for them (they come from there: platform/cellarena.hpp), the rest of a cell being
// smaller blocks, its actors' through tryResize. (Kept at 1.5 MB, Skaal Village's neighbours never came with the arena
// all but empty and the heap's biggest block 1.1 MB)
static size_t cellHeapBlockNeeded()
{
	return g_cellArena.largest() >= (1u << 20) ? 512u * 1024u : 1536u * 1024u;
}

// Room for a cell's load: a block of what it asks of the heap, in the heap; or in the cells' arena when it has one
// for the cell and the ask both (what the heap can't give comes from the arena's room: arenaOverflowAlloc). Asked of
// the heap alone, an Old 3DS's forest cells waited with the heap in holes of 300 KB and the arena mostly empty
static bool cellLoadHasRoom()
{
	// (the arena's room counts only with some heap besides: a read's thread, its inflate and its object lists come from
	// the heap. Down to a 16 KB block with the arena 3 MB free, an Old 3DS took every read for one there was room for)
	return heapInUse() + (5u << 20) < sysHeapBytes()
		&& (heapLargestBlock() >= cellHeapBlockNeeded() || (g_cellArena.largest() >= (3u << 20) && heapLargestBlock() >= 512u * 1024u));
}

// Reads a cell's files (safe on the streaming thread: touches nothing shared but the locked
// linear heap and texture cache)
static bool readLevelCell(const char* dataDir, const std::string& file, TextureCache& cache, LoadedCell* l, bool scenery = false)
{
	g_heapProbeFailed = false;
	CellScope scope;                  // (all it builds goes with the cell: the cells' arena, platform/cellarena.hpp)
	// (a slow one says where its time went: its pictures read, decoded and made textures, the rest of its .cel, its people)
	loadSplit() = LoadSplit();
	const u64 at0 = sysTick();
	u64 at1 = 0, celTex = 0;
	struct Said
	{
		const std::string& file;
		const u64& at0;
		const u64& at1;
		const u64& celTex;
		~Said()
		{
			const u64 end = sysTick(), cel = (at1 ? at1 : end) - at0;
			const LoadSplit& s = loadSplit();
			if (end - at0 < 300 * kSysTickHz / 1000)
				return;
			logf("cell: %s read in %.0f ms: pictures %d (%llu KB) read %.0f, decoded %.0f, made %.0f; the rest of the .cel %.0f; "
				"people %.0f", file.c_str(), sysTicksToMs(end - at0), s.textures, (unsigned long long)(s.texBytes >> 10),
				sysTicksToMs(s.texRead), sysTicksToMs(s.texDecode), sysTicksToMs(s.texMake),
				sysTicksToMs(cel) - sysTicksToMs(at1 ? celTex : s.texRead + s.texDecode + s.texMake), at1 ? sysTicksToMs(end - at1) : 0.0f);
			// (all of its card reads, pictures and its own files: the wait for an archive another thread was reading, the
			// seeks, the reads, the opening of loose files; and how many shared the card with another thread's read)
			const float io = sysTicksToMs(s.ioWait + s.ioSeek + s.ioRead + s.ioOpen);
			logf("cell: %s card %d reads (%llu KB) %.0f ms: queue %.0f, seek %.0f, read %.0f, open %.0f; %.2f MB/s; %d while "
				"another read ran", file.c_str(), s.ioReads, (unsigned long long)(s.ioBytes >> 10), io, sysTicksToMs(s.ioWait),
				sysTicksToMs(s.ioSeek), sysTicksToMs(s.ioRead), sysTicksToMs(s.ioOpen),
				io > 0.0f ? (s.ioBytes / 1048576.0f) / (io / 1000.0f) : 0.0f, s.ioOverlapped);
		}
	} said{ file, at0, at1, celTex };
	const bool celOk = cellLoad(l->cell, dataDir, (file + ".cel").c_str(), cache);
	at1 = sysTick();
	{ const LoadSplit& ls = loadSplit(); celTex = ls.texRead + ls.texDecode + ls.texMake; }
	if (!celOk || (g_streamCancel && !sysIsMainThread()))
	{
		cellFree(l->cell, cache);
		return false;
	}
	if (scenery)
	{
		// (nobody in it, nothing to walk on, and in as few draws as it can be: it is never nearer than a cell off)
		l->cell.collision = CollisionMesh();
		cellMerge(l->cell, 8192.0f, g_profile.detailScale, l->merged);
		return true;
	}
	// A missing .act (actors.empty()) still loads the cell, as ever. A read that broke off midway
	// (linear or heap memory short: readMesh / tryResize said no) frees the partials and fails the
	// cell cleanly — it waits and is streamed again when there is room. Partial actor sets used to be
	// kept, and a failed cell's textures and meshes used to leak with the job
	if (!actorsLoad(l->actors, cellPath(dataDir, file, ".act").c_str(), dataDir, l->cell.textureNames)
		&& !(l->actors.actors.empty() && l->actors.skeletons.empty()))
	{
		actorsFree(l->actors);
		cellFree(l->cell, cache);
		return false;
	}
	if (!sysIsMainThread())
		g_workerAt = "readLevelCell: actors read";
	return true;
}

static bool loadLevelCell(World& w, int index)
{
	MARK("loadLevelCell");
	LevelCell& lc = w.cells[index];
	if (lc.live)
		return true;
	const u64 t0 = sysTimeMs();
	if (!w.ensureRefs(index))
		return false;
	LoadedCell* l = new LoadedCell();
	l->index = index;
	logf("world: loading %s", lc.file.c_str());
	const u64 t1 = sysTimeMs();
	if (!readLevelCell(w.dataDir, lc.file, w.textures, l))
	{
		delete l;
		return false;
	}
	const u64 t2 = sysTimeMs();
	integrateLevelCell(w, index, l);
	const u64 t3 = sysTimeMs();
	// (a load that held the game up a second or more: which part. Raven Rock's Factor's Estate took 7.5 s as a save came in)
	if (t3 - t0 >= 1000)
		logf("world: %s loaded in %llu ms (its objects %llu, its files %llu, joined %llu)", lc.file.c_str(),
			(unsigned long long)(t3 - t0), (unsigned long long)(t1 - t0), (unsigned long long)(t2 - t1), (unsigned long long)(t3 - t2));
	return true;
}

// ---- Streaming thread: one exterior cell at a time, while the game keeps running

struct StreamJob
{
	int index;
	LoadedCell* cell;
	std::string file;
	const char* dataDir;
	TextureCache* cache;
	const World* world;
	bool scenery = false;             // only to be seen (World::scenery)
	bool parseObjects = false;        // the cell's objects weren't read yet: read them on the thread too
	int level = 1;                    // ... their packs filled for this player level (World::fillLevel)
	ParsedRefs objects;
	bool objectsOk = false;
	// Then, once the main thread has put its objects in and picked its creatures: those drawn from libraries of their own
	struct Person { int ref; std::string lib; int skeleton; u8 tint[3]; };
	std::vector<Person> people;
	bool peopleAsked = false;
	SysThread* thread = nullptr;
	volatile bool done = false;
	bool ok = false;
	u64 started = 0;
};

static void streamWorker(void* arg)
{
	StreamJob* j = (StreamJob*)arg;
	crashHandlerInstall(1);
	g_workerAt = "parseRefs";
	if (j->parseObjects)
		j->objectsOk = parseRefs(*j->world, j->index, j->objects, j->level);
	g_workerAt = "readLevelCell";
	j->ok = readLevelCell(j->dataDir, j->file, *j->cache, j->cell, j->scenery);
	g_workerAt = "done";
	__sync_synchronize();
	j->done = true;
}

// A wild creature is picked as its cell's objects come in, and its meshes are a file and its pictures, 20 to 120 ms on the
// Vita: read as the cell joined, a cell with eight of them held the game up for a third of a second
static void peopleWorker(void* arg)
{
	StreamJob* j = (StreamJob*)arg;
	crashHandlerInstall(1);
	g_workerAt = "its creatures";
	static const float kPlace[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
	for (auto& p : j->people)
	{
		if (g_streamCancel)
			break;
		int at = actorsAddFromLibrary(j->cell->actors, j->cell->cell, *j->cache, j->dataDir, p.lib, -1, p.skeleton, kPlace, p.tint);
		if (at >= 0)
			j->cell->ready.push_back({ p.ref, p.lib, p.skeleton, at });
	}
	g_workerAt = "done";
	__sync_synchronize();
	j->done = true;
}

// Those of the job's cell integrateLevelCell will draw from a library of their own, in the light each stands in
static void askPeople(const World& w, StreamJob& j)
{
	auto ask = [&](int i, const u8* tint) {
		StreamJob::Person p;
		p.ref = i;
		if (!ownLibrary(w, i, p.lib, p.skeleton))
			return;
		memcpy(p.tint, tint, sizeof(p.tint));
		j.people.push_back(p);
	};
	const LevelCell& lc = w.cells[j.index];
	const ActorSet& set = j.cell->actors;
	for (int i = lc.refBase; i < lc.refBase + lc.refCount; i++)
	{
		const Ref& r = w.refs[i];
		if (r.at >= 0 || r.actor < 0 || (!r.relib && r.look <= 0))
			continue;
		const u8* tint = set.cellLight;
		for (const Actor& a : set.actors)
			if (r.look > 0 && a.ref == i - lc.refBase)
				tint = a.tint;
		ask(i, tint);
	}
	for (int i : w.spawned)
		if (w.refs[i].cell >= 0 && w.refs[i].actor >= 0 && w.placeOf(i) == j.index)
			ask(i, set.cellLight);
}

// Takes in a finished (or, with wait, the running) job: integrates the cell if it's still wanted
static void finishStreamJob(World& w, bool wait)
{
	StreamJob* j = w.streamJob;
	if (!j || (!wait && !j->done))
		return;
	MARK("finishStreamJob: join");
	// (in steps: the streaming thread that runs out of memory waits for the main thread to give some back,
	// Session::relieveMemory, instead of the two waiting on each other for good)
	while (!sysThreadJoin(j->thread, 100000000LL))
		if (g_memoryLow && w.memoryLowHook)
			w.memoryLowHook(false);
	MARK("finishStreamJob: integrate");
	sysThreadFree(j->thread);
	w.streamJob = nullptr;
	if (j->parseObjects && j->objectsOk && !j->peopleAsked)
		appendRefs(w, j->index, j->objects);            // no-op if they were read meanwhile
	if (j->ok && j->peopleAsked && g_streamCancel)
	{
		actorsFree(j->cell->actors);
		cellFree(j->cell->cell, w.textures);
		j->ok = false;
	}
	const LevelCell& c = w.cells[j->index];
	const LevelCell* here = w.current >= 0 ? &w.cells[w.current] : nullptr;
	const int reach = j->scenery ? g_profile.sceneryCells : 1;
	bool wanted = here && !here->interior && abs(c.gx - here->gx) <= reach && abs(c.gy - here->gy) <= reach && !c.live
		&& c.refsLoaded;
	if (j->ok && wanted && !j->scenery && !wait && !j->peopleAsked)
	{
		j->peopleAsked = true;
		askPeople(w, *j);
		j->done = false;
		j->thread = j->people.empty() ? nullptr : sysThreadCreate(peopleWorker, j, 64 * 1024, 1, CORE_STREAM, "mw-people");
		if (j->thread)
		{
			w.streamJob = j;
			return;
		}
	}
	if (j->ok && wanted && j->scenery)
	{
		freeSceneryCell(w, j->index);      // (one left behind as it was: this is it joined)
		makeScenery(w, j->index, j->cell, true);
		logf("world: %s in sight in %llu ms (%d cells past the loaded), textures %lu KB, linear free %lu KB, heap used %d KB",
			j->file.c_str(), sysTimeMs() - j->started, (int)w.scenery.size(), w.textures.bytes / 1024, gpuMemAvail() / 1024,
			(int)(heapUsedLately() / 1024));
	}
	else if (j->ok && wanted && !j->scenery)
	{
		integrateLevelCell(w, j->index, j->cell);
		logf("world: streamed %s in %llu ms (in the background), textures %lu KB, linear free %lu KB, heap used %d KB",
			j->file.c_str(), sysTimeMs() - j->started, w.textures.bytes / 1024, gpuMemAvail() / 1024, (int)(heapUsedLately() / 1024));
	}
	else
	{
		if (j->ok)
		{
			actorsFree(j->cell->actors);
			cellFree(j->cell->cell, w.textures);
		}
		else if (g_streamCancel)
			logf("world: stopped reading %s (the world is let go of)", j->file.c_str());
		else
		{
			logf("world: failed to load %s", j->file.c_str());
			w.streamRetryAt = sysTimeMs() + 1500;       // (not the same read again every frame: it failed on memory)
		}
		delete j->cell;
	}
	delete j;
}

static void startStreamJob(World& w, int index, bool scenery = false)
{
	StreamJob* j = new StreamJob();
	j->index = index;
	j->scenery = scenery;
	j->cell = new LoadedCell();
	j->cell->index = index;
	j->file = w.cells[index].file;
	j->dataDir = w.dataDir;
	j->cache = &w.textures;
	j->world = &w;
	j->parseObjects = !w.cells[index].refsLoaded;
	j->level = w.fillLevel(index);
	j->started = sysTimeMs();
	// On a core of its own (the Vita's second), a step below the main thread's priority
	j->thread = sysThreadCreate(streamWorker, j, 64 * 1024, 1, CORE_STREAM, "mw-stream");
	if (j->thread)
		w.streamThreaded = true;
	if (!j->thread && heapLargestBlock() < 256u * 1024u)
	{
		// No thread, for want of heap for its stack: memory back first, the cell asked for again later (read here at
		// once, out of heap as it was, each read failed and was asked for again the next frame, an Old 3DS stuck at it)
		logf("world: no streaming thread for %s (heap's biggest block %u KB): memory back first", j->file.c_str(),
			(unsigned)(heapLargestBlock() / 1024));
		g_memoryLow = true;
		delete j->cell;
		delete j;
		return;
	}
	if (!j->thread && scenery)
	{
		if (w.ensureRefs(index) && readLevelCell(w.dataDir, j->file, w.textures, j->cell, true))
		{
			makeScenery(w, index, j->cell, true);
			logf("world: %s in sight (%d cells past the loaded), linear free %lu KB", j->file.c_str(), (int)w.scenery.size(), gpuMemAvail() / 1024);
		}
		else
			delete j->cell;
		delete j;
		return;
	}
	if (!j->thread)
	{
		// No thread could be made: load it right here instead
		logf("world: no streaming thread, loading %s now", j->file.c_str());
		if (w.ensureRefs(index) && readLevelCell(w.dataDir, j->file, w.textures, j->cell))
			integrateLevelCell(w, index, j->cell);
		else
			delete j->cell;
		delete j;
		return;
	}
	w.streamJob = j;
}

// One fighting the player who has gone out of this exterior cell into a loaded one goes on in that cell (OpenMW moves an
// actor into the cell it goes into, World::moveObject). Tied to the cell it was placed in, a cliff racer chasing the
// player two cells on dropped out of the fight and out of sight when that cell unloaded behind them. Only fighters:
// people placed a little over their cell's edge stay where the data lists them
static bool goOnInLoadedCell(World& w, int i, int index)
{
	Ref& r = w.refs[i];
	if (r.actor < 0 || r.dead || r.ai != AI_COMBAT || r.duelFoe >= 0 || w.cells[index].interior)
		return false;
	int c = w.gridCell((int)floorf(r.pos[0] / 8192.0f), (int)floorf(r.pos[1] / 8192.0f));
	if (c < 0 || c == index || !w.cells[c].live)
		return false;
	float pos[3] = { r.pos[0], r.pos[1], r.pos[2] };
	w.relocate(i, c, pos, r.rot[2]);
	return true;
}

// keep: its geometry stays to be seen
static void unloadLevelCell(World& w, int index, bool keep = false)
{
	MARK("unloadLevelCell");
	LevelCell& lc = w.cells[index];
	if (!lc.live)
		return;
	for (int i = lc.refBase; i < lc.refBase + lc.refCount; i++)
		if (w.refs[i].at < 0)
			goOnInLoadedCell(w, i, index);
	std::vector<int> movedHere;
	for (int i : w.spawned)
		if (w.placeOf(i) == index)
			movedHere.push_back(i);
	for (int i : movedHere)
		goOnInLoadedCell(w, i, index);
	// The index buffers holding hidden references go away with the geometry
	for (int i = lc.refBase; i < lc.refBase + lc.refCount; i++)
	{
		// Capacity given back, not kept: a resident ref's empty-but-allocated buffer is a small pinned
		// block, and thousands of them cut the Old 3DS heap into holes no cell file fits
		w.refs[i].savedIndices = std::vector<u16>();
		w.refs[i].savedCol = std::vector<u32>();     // the collision goes too; hidden again when it loads
		if (w.refs[i].at >= 0)
			continue;                        // standing in another cell: drawn there
		w.refs[i].anim = w.refs[i].cellActor = -1;
		w.refs[i].ai = AI_IDLE;
	}
	for (int i : w.spawned)
		if (w.placeOf(i) == index)
		{
			w.refs[i].anim = w.refs[i].cellActor = -1;
			w.refs[i].ai = AI_IDLE;
		}
	for (size_t i = 0; i < w.loaded.size(); i++)
		if (w.loaded[i] == lc.live)
		{
			w.loaded.erase(w.loaded.begin() + i);
			break;
		}
	if (keep && !lc.far)
		makeScenery(w, index, lc.live, false);
	else
	{
		actorsFree(lc.live->actors);
		cellFree(lc.live->cell, w.textures);
		delete lc.live;
	}
	lc.live = nullptr;
	lc.freedAt = w.time;
	w.rebuildLoadedLists();
}

void World::waitForStream()
{
	finishStreamJob(*this, true);
}

bool World::dropFarthestLiveNeighbour()
{
	if (!scenery.empty())
	{
		logf("memory: %d cells past the loaded let go", (int)scenery.size());
		freeScenery(-1);
		sceneryRetryAt = time + 60.0f;
		return true;
	}
	if (current < 0 || cells[current].interior)
		return false;
	int gx = cells[current].gx, gy = cells[current].gy;
	int best = -1, bestDist = 0;
	for (LoadedCell* l : loaded)
	{
		if (l->index == current)
			continue;
		const LevelCell& lc = cells[l->index];
		int d = abs(lc.gx - gx) + abs(lc.gy - gy);
		if (d > bestDist)
		{
			bestDist = d;
			best = l->index;
		}
	}
	if (best < 0)
		return false;
	logf("memory: unloading %s for its memory (it streams back when there is room)", cells[best].name.c_str());
	unloadLevelCell(*this, best);
	return true;
}

void World::freeAll()
{
	u64 t0 = sysTimeMs();
	bool streaming = streamJob != nullptr;
	const char* streamAt = g_workerAt;
	g_streamCancel = true;
	finishStreamJob(*this, true);
	npcPiecesStop(*this);
	g_streamCancel = false;
	u64 t1 = sysTimeMs();
	int n = (int)loaded.size();
	freeScenery(-1);
	while (!loaded.empty())
	{
		LoadedCell* l = loaded.back();
		unloadLevelCell(*this, l->index);
		// (a loaded cell its LevelCell doesn't point at isn't unloaded there: this loop would spin, at the main thread's
		// priority, with the watchdog under it never running to say so)
		if (!loaded.empty() && loaded.back() == l)
		{
			monitorOnce("freeall", "cell %d is in the loaded list but not live: dropped", l->index);
			loaded.pop_back();
		}
	}
	logf("world: freed %d cells in %llu ms (%s %llu ms%s%s)", n, sysTimeMs() - t1, streaming ? "the cell streaming in stopped in"
		: "nothing streaming,", t1 - t0, streaming ? ", it was at " : "", streaming ? streamAt : "");
}

bool World::enterCell(int index)
{
	current = index;
	if (!cells[index].interior)
	{
		terrainWatchArrived();
		streamExterior(true);
		// The arrival is in the cell under the feet, which streamExterior made the current one: a spot asked for in
		// one cell but standing in the next (a Mark cast just over a border keeps the cell left) is whole once that
		// one is in. Asked of the cell given, Recall to such a Mark loaded the right cell, then called it a failure
		// ("out of memory?" with 24 MB free) and left the player at the old room's height under the land
		bool in = cells[current].live != nullptr;
		// The neighbours whose ground is in clear sight of the arrival (nearer than the fog's start) load now too, behind
		// the loading screen; the rest stream in, inside the fog. With the player's own cell alone, a silt strider stop or
		// a door near a cell's edge showed the bare distant land beside the player until the next one came
		// (the Vita: only those whose ground is within 800, a step or two away; the rest stream in in a second or two.
		// User, 2026-12-21: two Vivec cells 1300 units off held the way out of the High Fane up 2.2 s of its 6)
		if (in)
			loadCellsNear(player.feet, kExteriorFogStart);
		logf("world: outside in %s (%d cells loaded), linear free %lu KB", cells[current].name.c_str(),
			(int)loaded.size(), gpuMemAvail() / 1024);
		return in;
	}
	finishStreamJob(*this, true);
	bool freed = false;
	for (int i = (int)loaded.size() - 1; i >= 0; i--)
		if (loaded[i]->index != index)
		{
			// (what was round the door outside stays to be seen on the way out, while there is plenty of room)
			unloadLevelCell(*this, loaded[i]->index, g_profile.sceneryCells > 1 && !cells[loaded[i]->index].interior && roomForScenery());
			freed = true;
		}
	if (!scenery.empty() && !roomForScenery())
	{
		freeScenery(-1);
		freed = true;
	}
	// The cells just left give their memory back only once the GPU is done with them: now, before this one is
	// read (a busy town left for a shop had the shop's first textures fail, drawn plain until it was entered again)
	if (freed)
		linearReclaim();
	bool ok = loadLevelCell(*this, index);
	logf("world: entered %s (%d refs), textures %lu KB, linear free %lu KB", cells[index].name.c_str(),
		cells[index].refCount, textures.bytes / 1024, gpuMemAvail() / 1024);
	return ok;
}

// Outdoors an actor on its way somewhere (following, escorting, travelling) who walked over into a cell that
// stays loaded goes on in that one when its own is freed. OpenMW's World::moveObject puts an actor in the
// exterior cell under it at every step; here only as the old cell goes, so pacing at a border loads nothing.
// A follower vanished with the cell it started in, two cells behind the player
static void handOverWalkers(World& w, int index, const LevelCell& here)
{
	const LevelCell& lc = w.cells[index];
	std::vector<int> walkers;
	for (int i = lc.refBase; i < lc.refBase + lc.refCount; i++)
		if (w.refs[i].at < 0)
			walkers.push_back(i);
	for (int i : w.spawned)
		if (w.placeOf(i) == index)
			walkers.push_back(i);
	for (int i : walkers)
	{
		Ref& r = w.refs[i];
		if (r.cell < 0 || r.actor < 0 || r.dead
			|| (r.aiPackage != AIPKG_FOLLOW && r.aiPackage != AIPKG_ESCORT && r.aiPackage != AIPKG_TRAVEL))
			continue;
		int g = w.gridCell((int)floorf(r.pos[0] / 8192.0f), (int)floorf(r.pos[1] / 8192.0f));
		if (g < 0 || g == index || !w.cells[g].live || abs(w.cells[g].gx - here.gx) > 1 || abs(w.cells[g].gy - here.gy) > 1)
			continue;
		// (where it stands and its home stay as they are)
		float pos[3] = { r.pos[0], r.pos[1], r.pos[2] }, home[3] = { r.home[0], r.home[1], r.home[2] };
		w.relocate(i, g, pos, r.rot[2]);
		memcpy(r.home, home, sizeof(home));
	}
}

bool g_facingCellOrder = true;     // (#36: the cells in front first; ux0:data/vitawind/fixedcellorder, as before)

// (#36) How soon the land comes in, three ways, after each load, each arrival through a door and each crossing into
// another cell: the ground around the player (their own cell and the eight next to it, drawn in full: they are walked
// on), what is in front (every cell of the view within 60 degrees of where the player faced when it started, in full
// or as scenery past the loaded) and all the cells in view. Each counted from the moment it started: a load from its
// "save: loaded" line, the rest from the frame the cell under the player changed. One line when all three are in, or
// when the player went on before, or after 60 s. A load says what kind: the first of this run of the game, the place
// the player was already in (a reload), or somewhere else. Read only: it changes nothing that loads
namespace
{
struct TerrainWatch
{
	int centre = -1;              // the cell it is for; -1: none
	u64 began = 0;
	const char* kind = "";
	std::vector<int> around, front, all;
	u32 aroundMs = 0, frontMs = 0, allMs = 0;      // 0: not yet
	float yaw = 0.0f;
};
TerrainWatch s_watch;
const char* s_watchNext = nullptr;        // the kind of the next one, given by a load or an arrival
u64 s_watchNextAt = 0;
int s_watchLoads = 0;                     // loads of this run of the game
int s_watchLastPlace = -1;                // the cell the player was in at the last frame played, indoors or out
}

static int s_watchSaidFor = -1;       // the cell whose line was written last (watchSay)

static void watchSay(const World& w, const char* how)
{
	TerrainWatch& t = s_watch;
	if (t.centre < 0 || t.centre >= (int)w.cells.size())
		return;
	auto ms = [](u32 v, char* b) { if (v) snprintf(b, 16, "%.1f s", v / 1000.0f); else snprintf(b, 16, "not yet"); return b; };
	char a[16], f[16], l[16];
	logf("terrain: %s %s: around you %s (9 cells), in front %s (%d), all in view %s (%d)%s", t.kind,
		w.cells[t.centre].file.c_str(), ms(t.aroundMs, a), ms(t.frontMs, f), (int)t.front.size(), ms(t.allMs, l),
		(int)t.all.size(), how);
	s_watchSaidFor = t.centre;
	t.centre = -1;
}

static void watchTick(const World& w, bool played)
{
	// (only the frames played: a load's own call and a door's are already in the place they go to, and the next frame
	// starts its watch)
	if (!played)
		return;
	TerrainWatch& t = s_watch;
	const int here = w.current;
	if (here >= 0)
		s_watchLastPlace = here;
	if (here < 0 || w.cells[here].interior)
	{
		if (t.centre >= 0)
			watchSay(w, ", went indoors before");
		s_watchSaidFor = -1;
		return;
	}
	// (#37: a cell already told of isn't watched again until the player leaves it or a load comes: #36 started a new
	// watch on the very next frame, everything already in, and wrote a 0.0 s line every frame)
	if (t.centre != here && (here != s_watchSaidFor || s_watchNext))
	{
		if (t.centre >= 0)
			watchSay(w, ", went on before");
		const LevelCell& c = w.cells[here];
		t = TerrainWatch();
		t.centre = here;
		t.kind = s_watchNext ? s_watchNext : "after crossing into";
		t.began = s_watchNext && s_watchNextAt ? s_watchNextAt : sysTimeMs();
		s_watchNext = nullptr;
		t.yaw = w.player.yaw;
		const float fx = sinf(t.yaw), fy = cosf(t.yaw);
		const int r = std::max(1, g_profile.sceneryCells);
		for (int dy = -r; dy <= r; dy++)
			for (int dx = -r; dx <= r; dx++)
			{
				const int ci = w.gridCell(c.gx + dx, c.gy + dy);
				if (ci < 0)
					continue;
				t.all.push_back(ci);
				if (abs(dx) <= 1 && abs(dy) <= 1)
					t.around.push_back(ci);
				// (the cell's middle seen from the player's feet)
				const float mx = (c.gx + dx) * 8192.0f + 4096.0f - w.player.feet[0];
				const float my = (c.gy + dy) * 8192.0f + 4096.0f - w.player.feet[1];
				const float d = sqrtf(mx * mx + my * my);
				if ((dx || dy) && d > 1.0f && (mx * fx + my * fy) / d > 0.5f)
					t.front.push_back(ci);
			}
	}
	if (t.centre < 0)
		return;                          // (told already: nothing watched until the player moves on)
	const u32 now = (u32)(sysTimeMs() - t.began);
	// (as the streaming's own test, and a cell with nothing to draw, open sea, is in once it was read)
	auto in = [&](int ci) {
		const LoadedCell* f = w.cells[ci].far;
		return w.cells[ci].live || (f && (!f->merged.empty() || f->cell.batches.empty()));
	};
	auto allIn = [&](const std::vector<int>& v, bool live) {
		for (int ci : v)
			if (live ? !w.cells[ci].live : !in(ci))
				return false;
		return true;
	};
	if (!t.aroundMs && allIn(t.around, true))
		t.aroundMs = std::max(now, 1u);
	if (!t.frontMs && allIn(t.front, false))
		t.frontMs = std::max(now, 1u);
	if (!t.allMs && allIn(t.all, false))
		t.allMs = std::max(now, 1u);
	if (t.aroundMs && t.frontMs && t.allMs)
		watchSay(w, "");
	else if (now > 60000)
		watchSay(w, ", 60 s on");
}

void World::terrainWatchLoaded()
{
	s_watchNext = s_watchLoads == 0 ? "after the first load of the game in" : current == s_watchLastPlace
		? "after reloading in the same place," : "after loading somewhere else,";
	s_watchNextAt = sysTimeMs();
	s_watchLoads++;
	watchSay(*this, ", a load came before");      // (a load starts it over, the same cell or not)
}

void World::terrainWatchArrived()
{
	watchSay(*this, ", a door came before");
	s_watchNext = "after arriving in";
	s_watchNextAt = sysTimeMs();
}

// (#37) clipcheck: each person and creature within 4000 units of the player, measured against the collision around it,
// logged when something looks wrong: a surface inside its body (the floor above its feet, between them and its middle),
// standing below the floor under it, a walker hanging over the floor, a creature's model reaching under the ground (its
// box's bottom below the floor), no floor under it. For an ordinator in a Vivec bridge and a netch in the ground.
// (#38) Always on (ux0:data/vitawind/clipcheck did it every 5 s for all at once in #37): a few actors a frame, each
// looked at every 5 s or so; a line for one actor at most once a minute (the ordinator was logged every 5 s); swimmers
// and fliers not taken for "no floor under it" (#37's false alarms: a fish over deep water, a cliff racer over a gorge).
// Nothing is moved
// What looks wrong about where an actor stands ("" nothing): the clipping check's, and Note this moment's (#38)
std::string clipDescribe(World& w, int ri)
{
	const Ref& r = w.refs[ri];
	const ActorDef& def = w.game.actors[r.actor];
	const float s = r.scale > 0.0f ? r.scale : 1.0f;
	// the floor under it as the game finds it (from a little above its feet down), and any surface inside its body
	float below = -1e9f, inside = -1e9f;
	for (LoadedCell* l : w.loaded)
	{
		float z;
		if (collisionFloor(l->cell.collision, r.pos[0], r.pos[1], r.pos[2] + 40.0f, r.pos[2] - 600.0f, &z))
			below = fmaxf(below, z);
		if (collisionFloor(l->cell.collision, r.pos[0], r.pos[1], r.pos[2] + 64.0f * s, r.pos[2] + 15.0f, &z))
			inside = fmaxf(inside, z);
	}
	const bool flier = def.creature && (def.afloat & 0x20), swimmer = def.creature && (def.afloat & 0x10);
	const bool flies = flier, swims = swimmer && w.underWater(r.pos[2]);
	std::string what;
	if (inside > -1e8f)
		what += " a surface " + std::to_string((int)(inside - r.pos[2])) + " above its feet;";
	if (below > -1e8f && below > r.pos[2] + 10.0f)
		what += " " + std::to_string((int)(below - r.pos[2])) + " below the floor under it;";
	if (below > -1e8f && !flies && !swims && !r.falling && !w.actorLevitating(r) && r.pos[2] - below > 40.0f)
		what += " " + std::to_string((int)(r.pos[2] - below)) + " over the floor;";
	if (def.creature && def.hasBox && below > -1e8f)
	{
		const float bottom = r.pos[2] + r.boxLift - def.box[4] * s;
		if (bottom < below - 20.0f)
			what += " its model " + std::to_string((int)(below - bottom)) + " into the ground (its box's bottom " +
				std::to_string((int)(def.box[4] * s)) + " under where it stands, drawn " + std::to_string((int)r.boxLift) + " up);";
	}
	if (below < -1e8f && !flier && !swimmer && !w.underWater(r.pos[2]))
		what += " no floor under it;";
	return what;
}

static void clipLook(World& w, int ri, int& odd)
{
	const Ref& r = w.refs[ri];
	const float* p = w.player.feet;
	const float dx = r.pos[0] - p[0], dy = r.pos[1] - p[1];
	if (dx * dx + dy * dy > 4000.0f * 4000.0f)
		return;
	const std::string what = clipDescribe(w, ri);
	if (what.empty())
		return;
	const ActorDef& def = w.game.actors[r.actor];
	const bool flies = def.creature && (def.afloat & 0x20), swims = def.creature && (def.afloat & 0x10) && w.underWater(r.pos[2]);
	static std::unordered_map<int, float> s_told;
	auto it = s_told.find(ri);
	if (it != s_told.end() && w.time >= it->second && w.time - it->second < 60.0f)
		return;
	s_told[ri] = w.time;
	odd++;
	logf("clipcheck: %s (%s%s) at %.0f %.0f %.0f, %.0f from you:%s", r.id.c_str(), def.creature ? "creature" : "person",
		flies ? ", flies" : swims ? ", swims" : "", r.pos[0], r.pos[1], r.pos[2], sqrtf(dx * dx + dy * dy), what.c_str());
}

static void clipTick(World& w)
{
	static size_t s_cursor = 0;
	static float s_roundStart = -1.0f;
	static int s_odd = 0;
	if (g_measureQuiet || w.refs.empty())
		return;
	MeasureScope cost(MEASURE_CLIP);
	// (a round of every reference takes about 5 s of frames: up to 256 references a frame looked over, 3 actors measured)
	int looked = 0;
	for (int k = 0; k < 256 && looked < 3; k++)
	{
		if (s_cursor >= w.refs.size())
		{
			if (s_roundStart >= 0.0f && w.time > s_roundStart && w.time - s_roundStart < 5.0f)
				return;                       // (round done early: wait for its 5 s)
			if (s_odd)
				logf("clipcheck: %d people and creatures near you looked wrong in the last round", s_odd);
			s_odd = 0;
			s_cursor = 0;
			s_roundStart = w.time;
		}
		const int ri = (int)s_cursor++;
		const Ref& r = w.refs[ri];
		if (r.actor < 0 || r.dead || !r.enabled || !w.active(ri))
			continue;
		looked++;
		clipLook(w, ri, s_odd);
	}
}

void World::streamExterior(bool all)
{
	MARK("streamExterior");
	watchTick(*this, !all);
	clipTick(*this);
	if (current < 0 || cells[current].interior)
		return;
	// Walked into another grid cell?
	int gx = (int)floorf(player.feet[0] / 8192.0f), gy = (int)floorf(player.feet[1] / 8192.0f);
	int under = gridCell(gx, gy);
	// Just over the line into a next-door cell, the cell the player was in stays "current": a player pacing on a border
	// freed the row of cells behind and loaded the row ahead on every crossing (uber bug 39). Past 512 units, or
	// farther than a neighbour, it changes. Not, with the cells streaming in on a thread, when the cell under the player
	// isn't there (the console reads one in 1 to 5 s, and after a door only the player's own is loaded): it loads now,
	// below. Kept as current, it stayed unloaded for those 512 units, there was no ground under the player, and the body
	// fell and was under the land when the cell came. (Without a thread, the PC build of the tests, a neighbour is read
	// on the spot a frame after it is asked for: the rule as it was, so the quest runs keep their timing. Not for an Old 3DS's
	// profile: it holds neighbours back for room, thread or none, and the console's own rule is the one that holds)
	bool nearEdge = false;
	if (under >= 0 && under != current)
	{
		const LevelCell& cur = cells[current];
		float ox = fmaxf(fmaxf(cur.gx * 8192.0f - player.feet[0], player.feet[0] - (cur.gx + 1) * 8192.0f), 0.0f);
		float oy = fmaxf(fmaxf(cur.gy * 8192.0f - player.feet[1], player.feet[1] - (cur.gy + 1) * 8192.0f), 0.0f);
		nearEdge = abs(cells[under].gx - cur.gx) <= 1 && abs(cells[under].gy - cur.gy) <= 1 && ox < 512.0f && oy < 512.0f
			&& cur.live && (cells[under].live || (!streamThreaded && !g_profile.streamWaitsForBlock));
	}
	if (under >= 0 && under != current && !nearEdge)
	{
		current = under;
		logf("world: outside in %s (%d %d)", cells[current].name.c_str(), gx, gy);
	}
	const LevelCell& c = cells[current];
	// Free what is no longer next to the player (and any interior)
	bool freed = false;
	for (int i = (int)loaded.size() - 1; i >= 0; i--)
	{
		const LevelCell& l = cells[loaded[i]->index];
		if (l.interior || abs(l.gx - c.gx) > 1 || abs(l.gy - c.gy) > 1)
		{
			if (!l.interior)
				handOverWalkers(*this, loaded[i]->index, c);
			unloadLevelCell(*this, loaded[i]->index, !l.interior && abs(l.gx - c.gx) <= g_profile.sceneryCells
				&& abs(l.gy - c.gy) <= g_profile.sceneryCells && g_profile.sceneryCells > 1 && roomForScenery());
			freed = true;
		}
	}
	if (!scenery.empty())
		freeScenery(g_profile.sceneryCells > 1 ? g_profile.sceneryCells : -1);
	// Where the player is heading: the feet's way since the last look, eased over about half a second (a door or a
	// teleport, a jump of more than a cell's half, starts it over)
	float dt = time - streamFeetAt;
	if (streamFeetAt >= 0.0f && dt > 0.0f)
	{
		float mx = player.feet[0] - streamFeet[0], my = player.feet[1] - streamFeet[1];
		if (mx * mx + my * my > 4096.0f * 4096.0f)
			streamHeading[0] = streamHeading[1] = 0.0f;
		else
		{
			float k = fminf(1.0f, dt * 2.0f);
			streamHeading[0] += (mx / dt - streamHeading[0]) * k;
			streamHeading[1] += (my / dt - streamHeading[1]) * k;
		}
	}
	streamFeet[0] = player.feet[0];
	streamFeet[1] = player.feet[1];
	streamFeetAt = time;
	// Load the missing neighbours, the player's own cell first: all now (behind a loading screen),
	// or one at a time on the streaming thread
	finishStreamJob(*this, all);
	int own = gridCell(c.gx, c.gy);
	if (own >= 0 && !cells[own].live)
	{
		// Never walk around in a cell that isn't there: the player's own cell loads now,
		// the neighbours follow on the streaming thread (they start past the fog anyway)
		finishStreamJob(*this, true);
		if (freed && !cells[own].live)
			linearReclaim();              // (the cells freed above: their memory, before this one is read)
		for (int tries = 0; !cells[own].live && !loadLevelCell(*this, own); tries++)
		{
			// No free block of heap for it: memory given back (far cells, skeletons, a neighbour's geometry), then again
			if (!g_heapProbeFailed || tries >= 3 || !memoryLowHook)
			{
				logf("world: failed to load %s", cells[own].file.c_str());
				break;
			}
			logf("world: %s waits for heap: giving memory back (try %d)", cells[own].file.c_str(), tries + 1);
			memoryLowHook(true);
		}
	}
	// The neighbours, the one that matters most first (an Old 3DS: room for two or three of them): the nearest edge, the
	// one ahead counting up to 1500 nearer (at a run). A fixed order (north, east, south, west, then the corners) gave an Old 3DS's room for two or three
	// neighbours to whichever came first in it, often behind the player, and the cell ahead came only once walked into
	float speed = sqrtf(streamHeading[0] * streamHeading[0] + streamHeading[1] * streamHeading[1]);
	// (#36) The Vita: the way the player looks counts too, up to `facing` nearer for a cell straight ahead (its middle
	// from the feet); one behind counts that much farther off. Asked each time a cell is picked, so a turn changes what
	// comes next at once. The eight next to the player 2000 (the nearest edge still leads: a cell one is about to walk
	// into comes first wherever one looks), those past them 4000 (one in sight ahead before one as near behind).
	// ux0:data/vitawind/fixedcellorder present: the order as before #36 (north, east, south, west, the corners; past
	// them by distance and the way walked only)
	const bool facingOrder = streamThreaded && g_facingCellOrder;
	const float fwd[2] = { sinf(player.yaw), cosf(player.yaw) };
	float facing = 0.0f;
	auto score = [&](int ci, float* edge) {
		float x0 = cells[ci].gx * 8192.0f, y0 = cells[ci].gy * 8192.0f;
		float ox = fmaxf(fmaxf(x0 - player.feet[0], player.feet[0] - (x0 + 8192.0f)), 0.0f);
		float oy = fmaxf(fmaxf(y0 - player.feet[1], player.feet[1] - (y0 + 8192.0f)), 0.0f);
		*edge = sqrtf(ox * ox + oy * oy);
		float s = *edge;
		float dx = x0 + 4096.0f - player.feet[0], dy = y0 + 4096.0f - player.feet[1], d = sqrtf(dx * dx + dy * dy);
		if (speed > 50.0f && d > 1.0f)
			s -= 1500.0f * fminf(1.0f, speed / 300.0f) * (dx * streamHeading[0] + dy * streamHeading[1]) / (d * speed);
		if (facing > 0.0f && d > 1.0f)
			s -= facing * (dx * fwd[0] + dy * fwd[1]) / d;
		return s;
	};
	facing = facingOrder ? 2000.0f : 0.0f;
	int best = -1, nearest = -1;
	float bestScore = 1e9f, nearestEdge = 1e9f;
	for (int dy = -1; dy <= 1; dy++)
		for (int dx = -1; dx <= 1; dx++)
		{
			int ci = gridCell(c.gx + dx, c.gy + dy);
			if ((dx == 0 && dy == 0) || ci < 0 || cells[ci].live)
				continue;
			float e, s = score(ci, &e);
			if (e < nearestEdge)
			{
				nearestEdge = e;
				nearest = ci;
			}
			// (the fixed order the quest runs were tuned with, unless streamAhead: in the Hlaalu questline the other order
			// moved the timing so that the player fell through the Council Manor's floor, to be looked into)
			if ((!streamAhead || !g_profile.streamWaitsForBlock) && !facingOrder)
			{
				static const int ord[3][3] = { { 7, 2, 6 }, { 3, 9, 1 }, { 5, 0, 4 } };   // [dy+1][dx+1]: N E S W, then NE NW SE SW
				s = (float)ord[dy + 1][dx + 1];
			}
			if (s < bestScore)
			{
				bestScore = s;
				best = ci;
			}
		}
	if (best < 0)
	{
		streamWanted = -1;
		// All nine in: the cells past them, to be seen, the nearest ahead first
		if (all || streamJob || freed || streamPaused || g_profile.sceneryCells < 2 || sysTimeMs() < streamRetryAt
			|| time < sceneryRetryAt || !roomForScenery())
			return;
		facing = facingOrder ? 4000.0f : 0.0f;
		for (int dy = -g_profile.sceneryCells; dy <= g_profile.sceneryCells; dy++)
			for (int dx = -g_profile.sceneryCells; dx <= g_profile.sceneryCells; dx++)
			{
				int ci = gridCell(c.gx + dx, c.gy + dy);
				if (std::max(abs(dx), abs(dy)) < 2 || ci < 0 || cells[ci].live || (cells[ci].far && !cells[ci].far->merged.empty()))
					continue;
				// (those that aren't there at all first, then those left behind in all their pieces)
				float e, s = score(ci, &e) + (cells[ci].far ? 1e6f : 0.0f);
				if (s < bestScore)
				{
					bestScore = s;
					best = ci;
				}
			}
		if (best >= 0)
			startStreamJob(*this, best, true);
		return;
	}
	int ci = best;
	// The cell room was made for (below) comes before the order, while it is still a missing neighbour
	if (streamWanted >= 0)
	{
		const LevelCell& wc = cells[streamWanted];
		if (wc.live || wc.interior || abs(wc.gx - c.gx) > 1 || abs(wc.gy - c.gy) > 1)
			streamWanted = -1;
		else
			ci = streamWanted;
	}
	// (not in the update that freed cells: their memory comes back after the next frame begins)
	// An Old 3DS leaves a neighbour unloaded rather than start one with under 5 MB of heap left: a cell read that
	// runs the heap dry stops the game (the distant land covers the view until memory comes back)
	static bool noRoomNoted = false;
	// ... or with no free block of 1.5 MB (a heap with room in total but only in small holes: a cell's collision
	// and object lists are single blocks of several hundred KB). Probed twice a second at most, and again once a cell
	// or its objects came in since (useTick): cells that came in quicker than that (small ones, a fast card, the native
	// build) each started on the last probe's word, and Solstheim's Skaal Village ran the heap to its last 600 KB.
	// By the game's clock, not the wall's: the PC build runs many game seconds in a real one, and its probe went stale
	static float probedAt = -1e9f;
	static u32 probedTick = 0;
	static bool probedRoom = true;
	bool probedNow = false;
	// (only between jobs: the probe holds the biggest free block for a moment, and the streaming
	// thread allocating right then failed for nothing — no job starts while one runs anyway)
	if (g_profile.streamWaitsForBlock && !streamJob && (time - probedAt > 0.5f || time < probedAt || probedTick != useTick))
	{
		probedAt = time;
		probedNow = true;
		probedTick = useTick;
		probedRoom = cellLoadHasRoom();
	}
	bool room = !g_profile.streamWaitsForBlock || probedRoom;
	heapShort = !room;
	if (!room && !noRoomNoted)
	{
		noRoomNoted = true;
		logf("world: %d KB of heap used, biggest free block %u KB, the cells' arena %u KB used with %u KB in its biggest: the neighbouring cells wait for room",
			mallinfo().uordblks / 1024, (unsigned)(heapLargestBlock() / 1024), (unsigned)(cellArenaUsed() / 1024),
			(unsigned)(cellArenaLargest() / 1024));
	}
	// ... nor with under 5 MB of linear memory left (a cell takes 1 to 3 MB of it, its actors and sounds more): the 22 MB of an Old 3DS ran dry
	// with Seyda Neen's nine cells in, and the actors, the cells' last batches (white walls), the item icons and a
	// book's pages had none. The neighbours past it wait (the distant land stands in), as for the heap
	static bool noLinearNoted = false;
	bool linearRoom = !g_profile.streamWaitsForBlock || gpuMemAvail() >= (5u << 20);
	if (!linearRoom && !noLinearNoted)
		logf("world: %lu KB of linear memory left: the neighbouring cells wait for room", (unsigned long)(gpuMemAvail() / 1024));
	noLinearNoted = !linearRoom;
	room = room && linearRoom;
	if (room)
		noRoomNoted = false;
	// No room (an Old 3DS), and the player within 2000 of a missing neighbour's edge: the loaded neighbour farthest off goes
	// for it, if it is in the fog (past 3000) and 3000 farther than the one wanted, and has been in for 5 s (a player on a
	// corner doesn't swap two cells back and forth); the one wanted streams in next, whatever the order says. Its walkers go
	// on in the cells that stay, as when a cell is left behind. One at a time, each on a fresh probe's word (the last
	// probe's word stood for half a second, and three went at once). In Skaal Village late in the game the heap had room
	// for four of the eight, the order filled them with the cells to the north and east, and Rolf Long-Tooth's cell, at
	// the player's feet, waited until the player stood in it
	// (2 s after one goes before the next: a heap short of one big enough block stayed short however many went, their
	// memory coming back as holes between what stays, and four went in a moment for one cell)
	static float droppedAt = -1e9f;
	if (!room && probedNow && !streamJob && !freed && !streamPaused && nearest >= 0 && nearestEdge < 2000.0f
		&& (time - droppedAt > 2.0f || time < droppedAt))
	{
		int drop = -1;
		float dropEdge = 0.0f;
		for (LoadedCell* l : loaded)
		{
			const LevelCell& lc = cells[l->index];
			if (l->index == current || lc.interior || time - lc.loadedAt < 5.0f)
				continue;
			float e;
			score(l->index, &e);
			if (e > kExteriorFogStart && e > nearestEdge + 3000.0f && e > dropEdge)
			{
				dropEdge = e;
				drop = l->index;
			}
		}
		if (drop >= 0)
		{
			logf("world: %s let go for %s (%.0f units to its edge)", cells[drop].file.c_str(), cells[nearest].file.c_str(), nearestEdge);
			handOverWalkers(*this, drop, c);
			unloadLevelCell(*this, drop);
			streamWanted = nearest;
			droppedAt = time;
			probedAt = -1e9f;              // (probed again as soon as its memory is back)
			return;
		}
	}
	if (!streamJob && !freed && room && !streamPaused && sysTimeMs() >= streamRetryAt)
		startStreamJob(*this, ci);
}

// The neighbouring exterior cells within `reach` of a point, loaded now rather than on the streaming thread; returns
// how many. For an arrival behind the loading screen whose ground is another cell's: the Gnisis silt strider stop
// stands 650 units from the cell to the north, whose rock the player lands on, and on the console that cell streamed
// in a moment after the player had fallen through to the gully below
int World::loadCellsNear(const float pos[3], float reach)
{
	if (current < 0 || cells[current].interior)
		return 0;
	const LevelCell& c = cells[current];
	int n = 0;
	for (int dy = -1; dy <= 1; dy++)
		for (int dx = -1; dx <= 1; dx++)
		{
			int ci = gridCell(c.gx + dx, c.gy + dy);
			if (ci < 0 || cells[ci].live)
				continue;
			float x0 = cells[ci].gx * 8192.0f, y0 = cells[ci].gy * 8192.0f;
			float ox = fmaxf(fmaxf(x0 - pos[0], pos[0] - (x0 + 8192.0f)), 0.0f);
			float oy = fmaxf(fmaxf(y0 - pos[1], pos[1] - (y0 + 8192.0f)), 0.0f);
			if (ox * ox + oy * oy > reach * reach)
				continue;
			// (an Old 3DS reads one only with room for it, as streamExterior: a cell read that runs the heap dry stops the
			// game; it streams in once there is room)
			if (g_profile.streamWaitsForBlock
				&& !cellLoadHasRoom())
				continue;
			finishStreamJob(*this, true);
			if (!cells[ci].live && loadLevelCell(*this, ci))
			{
				logf("world: %s loaded with the arrival (its ground is %.0f units away)", cells[ci].file.c_str(), sqrtf(ox * ox + oy * oy));
				n++;
			}
		}
	return n;
}

void World::retryMissingTextures(float dt)
{
	// Textures a loaded cell couldn't read (linear memory full when it loaded) are tried again every few seconds:
	// one stayed plain, in its vertex colours, until the cell was entered again
	retryTimer += dt;
	if (retryTimer < 3.0f)
		return;
	retryTimer = 0.0f;
	keptTexturesTrim();        // (#36: the kept textures given back while graphics memory is short)
	for (LoadedCell* l : loaded)
		for (size_t i = 0; i < l->cell.textures.size(); i++)
			if (!l->cell.textures[i] && !l->cell.textureNames[i].empty())
				l->cell.textures[i] = textures.retry(dataDir, l->cell.textureNames[i]);
}

bool Session::refInUse(int ri) const
{
	if (ri == target || ri == enemyRef || ri == repairRef || ri == barterRef || ri == bookRef || ri == containerRef
		|| ri == arrestingGuard || ri == dlg.ref || w.followsPlayer(ri))
		return true;
	// one fighting the player near enough to go on: their cell's objects stay (an assassin going for the player as the
	// player goes out of Arrille's door). Left behind by a far trip the fight is over, as npcCombat ends it at
	// kHostileGiveUp when they are loaded: kept, a cell with anyone fighting when the player Recalled away stayed in
	// memory for the rest of the game
	const Ref& r = w.refs[ri];
	if (r.ai == AI_COMBAT && r.duelFoe < 0 && !r.dead && r.actor >= 0 && w.distanceToPlayer(ri) < 5000.0f)   // (npcCombat's kHostileGiveUp)
		return true;
	// speaking now (an entry stayed for everyone who ever said a line: a cell where someone once greeted the player was
	// never let go of, so memory filled with them and saves carried them whole)
	auto say = sayUntil.find(ri);
	if (say != sayUntil.end() && w.time < say->second)
		return true;
	for (auto& p : projectiles)
		if (p.owner == ri)
			return true;
	return false;
}


int Session::refBudget() const
{
	int budget = g_profile.refBudget;
	// The heap filling up (past four fifths): fewer still, whatever the console. The heap outside the arenas: objects live
	// there, not in a cell's arena room (counted as free, it kept an Old 3DS 5000 objects where it had kept 2000, and the
	// heap the rest of the game has was cut into small pieces)
	size_t arenas = g_cellArena.size() + g_scriptArena.size(), used = heapUsedLately();
	if (used > arenas && used - arenas > (sysHeapBytes() - arenas) / 5 * 4)
		budget = std::min(budget, w.refsInMemory() * 3 / 4);
	return budget;
}

// The skeletons no loaded actor uses go (read again when met). Returns the KB freed
int Session::trimSkeletons()
{
	std::vector<int> keep;
	for (LoadedCell* l : w.loaded)
		for (const Actor& a : l->actors.actors)
			keep.push_back(a.skeleton);
	for (const Actor& a : body.set.actors)
		keep.push_back(a.skeleton);
	if (body.skel >= 0)
		keep.push_back(body.skel);
	int kb = skeletonsTrim(keep);
	if (kb > 0)
		logf("memory: %d KB of animation skeletons let go, heap used %d KB", kb, mallinfo().uordblks / 1024);
	return kb;
}

void Session::cleanForLoad()
{
	int before = mallinfo().uordblks / 1024;
	w.waitForStream();                 // (no cell streaming: its actors may be reading a skeleton)
	// (behind the loading screen anything far goes, a cell a script asked for a moment ago or keeps asking for too: it
	// is read back if asked again. Kept, an Old 3DS on a Recall held 7,500 objects of a 5,000 budget, the heap down to a
	// 32 KB block, and Curio Manor couldn't be unpacked: the player stood in an empty cell)
	evictFarCells(0, true);
	freeMapTiles();
	audioCacheClear();
	trimSkeletons();
	Atom::prefill();
	logf("memory: cleaned for the load: heap used %d KB (was %d KB), biggest free block %u KB", mallinfo().uordblks / 1024, before,
		(unsigned)(heapLargestBlock() / 1024));
}

void Session::relieveMemory(bool force)
{
	// (at most a few times a second: while nothing more can go, every frame would scan the cells again)
	static u64 last = 0;
	u64 now = sysTimeMs();
	if (!force && now - last < 250)
		return;
	last = now;
	int before = mallinfo().uordblks / 1024;
	// (first the distant big objects' block: one block, megabytes, and nothing seen goes with it, builds read the card)
	distantGiveBack();
	evictFarCells(0);
	freeMapTiles();
	memoryReserveTake();
	// Still spent: the first round freed nothing contiguous (far cells were already gone). Escalate, or
	// the streaming thread retries its allocation forever against the same holes — the step-631 freeze:
	// unused skeletons first, then a loaded neighbour's geometry (its collision arrays are the large
	// single blocks the loader wants; the cell streams back in once there is room)
	if (!memoryReserveHeld())
	{
		trimSkeletons();
		memoryReserveTake();
		if (!memoryReserveHeld() && w.dropFarthestLiveNeighbour())
			memoryReserveTake();
	}
	int after = mallinfo().uordblks / 1024;
	static int lastLogged = -1;
	if (after != lastLogged || memoryReserveHeld())
		logf("memory: the heap ran out: far cells and map tiles freed, %d KB used (was %d KB), reserve %s", after,
			before, memoryReserveHeld() ? "taken again" : "still spent");
	lastLogged = after;
}

void Session::evictFarCells(int budget, bool now)
{
	if (budget < 0)
		budget = refBudget();
	// lines said and done are forgotten (their references' slots go to other cells' objects)
	for (auto it = sayUntil.begin(); it != sayUntil.end();)
		it = w.time >= it->second ? sayUntil.erase(it) : std::next(it);
	dropDeadLoops();
	auto inUse = [this](int ri) { return refInUse(ri); };
	int n = w.evictCells(budget, inUse, now);
	if (n)
		logf("world: %d cells' objects out of memory, %d objects in memory, %d cells' changes kept",
			n, w.refsInMemory(), (int)w.cellStates.size());
	// Over the budget with nothing more to let go, on an Old 3DS: once a minute, what holds each cell (a console's log
	// is all there is to go on: an Old 3DS crashed with thirteen far cells kept, and the log didn't say why)
	static float lastHeld = -1e9f;
	if (g_profile.cleanAtDoors && w.refsInMemory() > budget && w.time - lastHeld > 60.0f)
	{
		lastHeld = w.time;
		int listed = 0;
		for (size_t c = 0; c < w.cells.size() && listed < 12; c++)
		{
			if (!w.cells[c].refsLoaded || w.cells[c].live)
				continue;
			std::string why = w.holdReason((int)c, inUse);
			if (!why.empty())
			{
				logf("world: %s (%d objects) stays: %s", w.cells[c].file.c_str(), w.cells[c].refCount, why.c_str());
				listed++;
			}
		}
		logf("world: %d objects in memory over the budget of %d", w.refsInMemory(), budget);
	}
}
