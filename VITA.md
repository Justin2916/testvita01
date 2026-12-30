# Vita-Wind: the engine on the PS Vita

This branch (`vita`) makes the Vita-Wind engine a PS Vita game. The game itself is shared with the 3DS version: world,
mechanics, dialogue, scripts, saves and the scripted tests. The 3DS layers under it are rebuilt on the Vita's own APIs:
GXM for drawing, SceAudio for sound, SceCtrl and SceTouch for input, and the kernel's threads and memory. Nothing goes
through vitaGL, SDL or another wrapper.

> [!IMPORTANT]
> The same rule as the 3DS version: you need your own copy of Morrowind, and converted data and builds made from it are
> never shared.

## Status

| Part | State |
|---|---|
| Build, VPK | Done: `CMakeLists.txt`, VitaSDK |
| Platform: threads, locks, clock, memory | Done (`source/platform/vita/`). Three cores: main, cell streaming and saves, sound. `stdio.cpp` adds the lock VitaSDK's C library leaves out of `fopen` |
| GPU memory | Done: uncached main memory and CDRAM pools (`platform/vita/gpumem.cpp`) |
| Sound | Done: a software mixer (`mwsound/mixer.cpp`) on its own core, Morrowind's own WAVs and MP3s (minimp3, NEON) read and decoded on a thread of their own, the music streamed in stereo |
| Input | Buttons, both sticks, front and rear touch, the motion sensors (`platform/vita/pad.cpp`) |
| Morrowind's own files | Read directly: its `.bsa` archives with loose files over them (`components/vfs`), DDS / TGA / BMP decoded for the GPU (`components/resource/image.cpp`) |
| GXM | Up, and checked on a console: display, depth, shader patcher, Cg shaders compiled on the console and cached, textures (DXT swizzled by the transfer engine), 2D drawing (`platform/vita/gxm.cpp`, `draw2d.cpp`) |
| Drawing the game | The whole game: the world, sky, water, actors, effects, menus. The renderer's state becomes small Cg shaders, compiled once and shipped in the VPK (`platform/vita/legacygpu.cpp`). A frame is built while the GPU still fills in the last one |
| Screens made for the Vita | All of them: the HUD (`mwgui/playhud.cpp`), title and loading, the tabbed menus and the quick wheel (`mwgui/menus.cpp`), the game menu, options, messages and containers (`mwgui/systemmenus.cpp`), dialogue, trade, services, rest, saves, books, alchemy, level-up (`mwgui/services.cpp`), character creation (`mwgui/creation.cpp`, `class.cpp`), spellmaking, enchanting, the console |
| Keyboard | The system's own (`platform/vita/ime.cpp`, SceImeDialog) |
| Movies | Morrowind's .bik as MP4s, made by the converter with ffmpeg (`tools/convert/vita.py`), played by the console's decoder (`platform/vita/movie.cpp`, SceAvPlayer) |
| Gyro aim | Options > Controls, off by default (`platform/vita/pad.cpp`) |

## Vita-shaped data

The converter does what only a PC does quickly. It batches each cell's static objects into a few large meshes,
bakes their lights, builds collision, and compiles the game's records. Everything the Vita can take as Morrowind
ships it, it reads from your own `Data Files`:

- **Textures:** DDS stays DXT1/3/5, which the GPU samples natively, at full size with its mip levels. TGA and BMP are
  decoded at load.
- **Sounds and music:** the original WAV and MP3 files. Morrowind's are 16-bit WAVs at 11 to 44 kHz and 44 kHz MP3s
  (the voices mono, the music stereo).

The Vita converter (`tools/vita/convert.py`: the 3DS converter with `VITAWIND_TARGET=vita`, `tools/convert/vita.py`)
writes no textures and no sounds. A cell, a sound record and a voice line name Morrowind's own file by its Data Files
path, so it needs no tex3ds (no devkitPro) and does no audio work. What the console needs beyond Data Files goes in
`data/files`, which the game lays over Data Files like a mod folder:

- **The converter's own pictures**, as DDS: spell strips drawn whiter, particle loop sheets, the water's frames, the
  world map, the UI's sheets.
- **Mods' textures:** the folders laid over Data Files at conversion.
- **The 271 textures Morrowind ships without mip levels**, with their levels added. The full-size level is kept as
  it is.

Still to come: the geometry laid out for GXM (the 3DS's grid-snapped positions, flipped V and small bone palettes go
with the GXM renderer that reads them).

The renderer still speaks the 3DS's graphics calls (`source/legacy/`), which `platform/vita/legacygpu.cpp` draws with GXM.
Parts rebuilt on GXM directly stop using it, and the folder goes when none does.

## Build

You need [VitaSDK](https://vitasdk.org/) (`VITASDK` set) and CMake 3.16 or newer.

```sh
cmake -S . -B build-vita
cmake --build build-vita -j 8
```

Give `-j` a number: alone it starts a compiler for every file at once, which runs a Mac or PC out of memory.

This writes `build-vita/vitawind.vpk` (title ID `VWND00001`). The VPK asks for the extended memory budget
(`ATTRIBUTE2=12`): 192 MB of heap, 128 MB of GPU memory in main memory and 96 MB of CDRAM. GXM's own 16 MB parameter
buffer comes out of CDRAM first, so `Gxm::startLibrary` runs before the pools are taken.

## Install and run

1. Convert your Morrowind with Vita-Wind Converter, on a Windows, Mac or Linux computer. It comes with each release
   (`Vita-Wind-Converter.zip`): unpack it and open `Windows.bat`, `Mac.command` or `Linux.sh`. Nothing has to be installed
   first: it fetches a Python of its own into its folder ([uv](https://github.com/astral-sh/uv), checked by its SHA-256). You
   choose your Morrowind folder (the one with `Data Files` in it), or "Find it for me" looks in the usual places of Steam and
   GOG. The Steam version is recommended: it is the one this is tested with.
2. Copy the `vitawind` folder it makes into `ux0:data`. It holds all the game needs, about 2 GB: `data`, what the converter
   made, and `Data Files`, Morrowind's own archives, sounds and music (and any loose files mods added), read as they are.
   From #39 the loose pictures (Textures, Icons, BookArt) come packed in `vitawind-pictures.bsa`, as the card opens a file in a
   folder of thousands slowly. Over an older conversion, delete `ux0:data/vitawind/data` first (old files left in its
   folders are still searched), and the old `Textures`, `Icons` and `BookArt` in `Data Files` can go.
3. Install `vitawind.vpk` with VitaShell and start it. When something is missing, cut short or a folder too deep, it says what
   and what to do (`mwgui/setupscreen.cpp`). The first start counts the converted files, about four seconds.

(Without a `Data Files` of its own the game reads that of OpenMW's Vita port, where it is installed, and never writes to it.)

### Converting from the repository

With Python 3.10+, numpy, Pillow and ffmpeg (or `pip install imageio-ffmpeg`), and `VITAWIND_MORROWIND_DIR` (in `.env` or the
environment) set to your Morrowind folder:

```sh
python tools/vita/convert.py                                   # Seyda Neen, Balmora and the land between
python tools/vita/convert.py --world --tribunal --bloodmoon    # the whole game: about 3 minutes on a recent Mac
python tools/converter/pack.py                                 # the download for players: build/release
```

`out/vita/data` is what goes to `ux0:data/vitawind/data`. `--mods` lays the Optimization Patch and Project Atlas over Data
Files (fetched the first time, about 550 MB). `converted.txt`, written last, lists how many files each folder holds and the
layout's number (`tools/convert/manifest.py` `FORMAT`, `setupscreen.hpp` `kDataFormat`): put both up by one whenever older
converted data stops working, and the game asks for a new conversion.

### Shaders

The package carries every shader the game asks for (`vita/shaders`), so a player needs no compiler. After a change to a
`.cg` file or to how something is drawn, `tools/vita/shaders.py` lists what is missing, from what the PC build notes while
its tests draw, has a Vita with `ur0:data/libshacccg.suprx` (the ShaRKBR33D homebrew extracts it) compile them, and brings them
back. One that is missing all the same is drawn plainly, not left out.

### While playing

To start straight in a place, put its name in `ux0:data/vitawind/start.txt` (`Seyda Neen`). Options >
Game > Performance shows the frame rate, the CPU's work, its waits and the memory left over the game.

On the title, Load game lists the saves; Square on one asks "Delete ...?" as the game menu's Saves page does (from #37).
Starting points, and a save being written, can't be deleted.

The log is `ux0:data/vitawind/log.txt`. A stall writes `watchdog.txt` next to it. Saves and settings live in
`ux0:data/vitawind/` too. A crash leaves the system's own report (`.psp2dmp` under `ux0:data`): attach it with the log.

### Saves from OpenMW

Saves of OpenMW (`.omwsave`) copied to `ux0:data/vitawind/saves` are listed under Load game as "OpenMW: ...", and so are those
of its Vita port, where it is installed (`ux0:data/openmw/saves`). Picking one turns it
into this game's in memory; the original is only read (`mwstate/omwsave.cpp`, and `World::saveGame` refuses that folder).
The autosave there was is kept among the saves first, then the character brought over becomes the autosave.

What comes over: the character with custom class, skills and level progress, what they carry and wear, potions, spells and
items made in play, quests, journal, topics, factions, crimes, kills, the mark, and what changed in the world (containers,
the dead, doors, locks, things dropped or taken, scripts), the objects of the plugins the data was converted with included
(a plugin's fort cleared, its doors opened), and from #39 the explored parts of interiors' maps (each made the game's own
the first time you're in it, never over a map the game already has of it). What doesn't: things of plugins the data
wasn't converted with, spell effects still running. Creatures from levelled lists are rolled again. Format 37 (OpenMW 0.49) is what it was
made for; format 16 (OpenMW 0.48, which wrote ids as plain names, cells as SPAC and CIDX, counts as COUN and effects by number)
reads too.

It needs `refnums.bin` in the data folder, which the converter writes last (with the plugins' objects since it names them:
data converted before then brings over only Morrowind's, Tribunal's and Bloodmoon's). For data converted before it did:
`python tools/convert/refnums.py --data out/vita/data`. `tools/test/openmw_saves.py` loads a folder of such saves in the PC
build and compares each with the original.

### Controls

Every button but Start has a tap and a hold action, set in Options > Buttons, with three layouts to start from
(`mwinput/bindings.cpp`). The first one, OpenMW Vita:

| Button | Tap | Hold |
|---|---|---|
| Cross | Activate | |
| Circle | Menus | Rest / wait |
| Square / Triangle | Ready weapon / ready magic | |
| L / R | Jump / attack or cast | |
| Up | Next weapon | Quick wheel: point with a stick, let go to use |
| Down | Previous weapon | Sneak |
| Left / Right | Previous / next spell | |
| Select | Journal | Change view |
| Start | Game menu (always) | |
| Front touch screen | The bars, the weapon, the spell and the map open their menus; everything in the menus | |

In the menus L and R change tabs, and Triangle on an item or a spell puts it on the quick wheel.

### Picture

Options > Picture (`PictureDials` in `platform/console.hpp`). From #36 each of the three distances is a share of the
original game's farthest view, 7,168 units, which drew everything that far: 100% is the original's for all three.

- **View distance** (60% to 400%) is the master. Moving it sets Small things and People to its own value (from #37; in
  #36 they moved in proportion and kept their share). Either of the two can still be set on its own afterwards. Past
  the nine loaded cells (8,192 units or more away) the view is the distant land.
- **Small things** (20% to 400%): the smallest clutter is drawn to 7,168 x this, bigger things (carts, houses) farther,
  as their size allows. Before #36 it was also multiplied by View behind the scenes (300% and 300% drew clutter to
  22,500 units); now it isn't. Only the fog of the weather shortens it.
- **People** (50% to 400%): people are drawn to 7,168 x this, but never past the loaded cells, which they stand in:
  8,000 units, reached at about 112%. Above that the dial sets how far their hands and faces stay in full detail
  (1,800 units x the dial), as it did above 133% before #36.

| Quality | View | Small things | People | Movement |
|---|---|---|---|---|
| Light | 100% | 40% | 90% | Light |
| Balanced | 140% | 70% | 150% | Smooth |
| High | 200% | 140% | 200% | Smooth |
| Very high (the default) | 300% | 300% | 300% | Smoothest |
| Ultra | 400% | 400% | 400% | Smoothest |

Balanced, High and Very high draw what they did in #35; Light and Ultra changed (Ultra's View was 600%, more than the
original game's farthest view by six). A settings file from before #36 is put in these terms once, at the first start,
the picture kept the same (`pictureFromBefore36`: 300/300/300 becomes 300/310/300), and the file then says
`pictureversion=36`. From #37 Very high is 300/300/300, and a file with #36's 300/310/300 is moved to it once
(`pictureFrom36`; the file then says `pictureversion=37`); any other setting is left as it is.

**The view never closes in by itself (#36).** Keep it smooth and the Frame rate line ("60, view adapts", "40, full view")
are gone: what is set is what is drawn, and **Frame rate limit** (20, 30, 40, 45, 50 or 60 a second) alone holds the
speed. The 3DS's View distance Min / Mid / Max / Auto stays only in the 3DS's own menu.

Far detail, off unless asked for and not part of Quality, brings one or two more rings of cells in at full detail, to be seen
only (`World::scenery`: no people, scripts or collision; their batches joined, `cellMerge`). Measured with 300% near Seyda
Neen: 58 frames a second with it off, 51 with one ring, 50 with two. Small things there keep their distance from before
#36. What the hills hide is never drawn (`horizonHides`): that alone saved 4 ms of a frame there.

The build number (`source/version.hpp`) shows on the title screen and in the game menu, and the log's first line names
it with its commit. Antialiasing is read as the game starts.

### While developing

With VitaShell's FTP server running (Select in VitaShell) and `VITA_HOST` set to the Vita's address:

```sh
python tools/vita/deploy.py eboot               # the new build into the installed app, without reinstalling
python tools/vita/deploy.py data                # out/vita/data, only what changed
python tools/vita/deploy.py data out/vita/world --was out/vita/data   # the whole world in place of the starting area
python tools/vita/deploy.py start "Seyda Neen"  # the cell to start in ("" for the title screen)
python tools/vita/deploy.py overlay             # the numbers over the game (overlay off)
python tools/vita/deploy.py logs                # the log, the watchdog's, and the compiled shaders, to out/vita/logs
python tools/vita/crash.py <file>.psp2dmp       # a crash dump (ux0:data) read back to source lines
```

## Measuring

TESTING.md (from #38) is how a build is tested on the Vita: the logs kept per launch, the Testing page, Note this moment,
the automatic benchmark, and Pack logs' one file to send.

The log has the numbers each second (`display: 59.9 fps, cpu 8.9 ms ...`, then what the frame's time went to), and a `slow
frame` line names the parts of any frame over 24 ms. On a Vita at 444 MHz: Seyda Neen and Balmora hold 60 fps with 9 to 14 ms
of CPU work, a room inside takes 5. If GXM or its shaders can't start, the CPU draws a plain screen that says why.

## Checks on the PC

`python tools/test/vita/run_assets_test.py` builds the archive, image and sound readers with the host's compiler and
checks them against a stand-in Data Files (an archive, loose files over it, every picture format) and Pillow's own
decoding. It needs no console and no game data.

With `--scan "<Morrowind>/Data Files"` it also reads a real install whole: every picture and every sound decoded, a
music track streamed against its whole decode, and some sounds' lengths compared with ffmpeg's. The Steam Morrowind
with both add-ons has 20,946 files, 6,256 pictures (4,181 DXT1, 1,971 DXT3, 104 uncompressed; 271 DXT without mip
levels) and 7,174 sounds, and all of them decode.

`python tools/test/fightterm_check.py` (#34, run by CI) builds `tools/test/native/fightterm_check.cpp` with zig's and
the host's compilers, floating-point fusing off and on, and checks the attack on sight's shortcut
(`source/mwmechanics/fightterm.hpp`) against the full sum over every input: whenever it says a person can't reach 100,
no disposition 0 to 100 may reach it. It also checks the full sum is the one used before #34.

`python tools/test/maplabels_check.py` (#35, run by CI) checks the world map's marker sizes, counted once
(`source/mwgui/maplabels.hpp`), against the count before #35 over awkward cell names and made-up worlds.
`python tools/test/posecheck.py` (#35, run by CI, after `tools/test/native/build.py`) runs the game's own animation code
on made-up skeletons twice, posing as before and leaving the bones behind their clock as offscreenposes does (normal play
from #36), and requires every clock and every read of the bones to come out the same. From #36 it runs at each posing
rate the People's movement settings use (60, 30, 15 and 10 a second) as well as at the frame rate, so the saving is
checked for Light, Smooth and Smoothest alike.

`python tools/test/canfight_check.py` (#36, run by CI) checks the rule for creatures and the water
(`source/mwmechanics/canfight.hpp`) against OpenMW's own, written out in the script, over all 256 movement flags a
creature's record can carry and every place the player can be: dry land, wading, swimming, standing on the water.

`python tools/test/picturecheck.py` (#36, run by CI) checks the Picture dials (`source/platform/console.cpp`): every
setting #35's menu could hold put in #36's terms with the same clutter distance, View setting the other two (#37), #36's
Very high moved to 300/300/300 and every other setting left alone, and the distances they come to.

From #37, all run by CI:
- `python tools/test/actordata_check.py`: the converter (`build_game.npc_info`) and the game together, on 96 made-up
  creature records written in Morrowind's own format: what the converter records of a creature's movement and what the
  game then decides about the water, against OpenMW's rule, on #36's data and #37's.
- `python tools/test/swimcheck.py` (after `tools/test/native/build.py`): the game's own animation code asked for each
  movement the way a fight asks for it, every weapon kind, in the water and out: a swimming group in the water.
- `python tools/test/report_check.py`: the report tool against real lines from a #36 log and #37's line formats (which
  it also looks for in `source/`).
- `python tools/test/uipreview.py` (after `tools/test/native/build.py`): the interface preview, UI_QUALITY.md.

From #38: `report_check.py` also checks #38's lines (launch, switches, `measure:`, `mark:`, `benchmark:`), and
`uipreview.py` draws Options > Testing and presses Pack logs. Testing on the Vita itself (the Testing page, Note this
moment, the benchmark, Pack logs) is described in TESTING.md.

## The PC test build

The scripted tests still run on a PC (`tools/test/native`, see its README). The game logic is the same, with the
Vita's platform API stood in by `native_stubs.cpp`, and it runs the Vita's profile (192 MB heap, 128 MB of GPU memory).
On a Mac it builds with the system's clang (`python tools/test/native/build.py`; zig's own C++ library doesn't build
there). To run on the Vita's data, point the game's Data Files at an install with `VITAWIND_DATA_FILES`:

```sh
export VITAWIND_DATA_FILES="<Morrowind>/Data Files"
python tools/test/run_test.py mq-ch1 --native --data out/vita/data --start "Seyda Neen"
```

On the default level's Vita data, the main quest's first chapter meets all 23 of its expectations. Its only warnings are
doors into places the level leaves out.

## Where things are

| Path | What |
|---|---|
| `CMakeLists.txt` | The Vita build and VPK |
| `source/platform/sys.hpp`, `gpumem.hpp`, `pad.hpp`, `audioout.hpp`, `display.hpp`, `textinput.hpp` | The platform API the game uses |
| `source/platform/vita/` | Its Vita implementation, and the entry (`main.cpp`, `boot.cpp`) |
| `source/mwsound/mixer.cpp` | The software mixer, shared with the PC test build |
| `source/components/vfs/`, `source/components/resource/image.cpp` | Morrowind's own files: archives, loose files, pictures |
| `source/platform/vita/gxm.cpp`, `draw2d.cpp`, `shaders/` | GXM, 2D drawing, the Cg shaders |
| `source/legacy/` | The temporary 3DS graphics layer (see Status) |
| `vita/shaders/` | Compiled shaders the VPK carries (from a console's `ux0:data/vitawind/shaders`) |
| `vita/sce_sys/` | The VPK's LiveArea |
