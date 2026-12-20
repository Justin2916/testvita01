# Vita-Wind

*The Elder Scrolls III: Morrowind* on the **PlayStation Vita**: an engine written for the console, drawing with its own GPU
library (GXM), reading Morrowind's own files. It runs on real hardware at 960 x 544, 60 frames a second in Seyda Neen and
Balmora. It is under development: expect rough edges.

> [!IMPORTANT]
> **You need your own copy of Morrowind** (the Steam version is recommended: it is the one this is tested with). Nothing here contains its game files. What the converter makes from yours, and any
> build carrying it, is for you alone: never share it. An unofficial fan project, not affiliated with or endorsed by Bethesda
> Softworks or ZeniMax Media.

How to build, install, convert and test it, and how it is made: **[VITA.md](VITA.md)**.

## Credits

Vita-Wind grew out of [MW3DS](https://github.com/3ds-conspiracy/mw3ds), a from-scratch Morrowind engine for the Nintendo 3DS:
the game's rules, its converter and its scripted tests come from there. The 3DS's graphics, sound, input and screens are
replaced by the Vita's own. Many of Morrowind's rules were worked out against [OpenMW](https://openmw.org).

The LiveArea pictures are those of the OpenMW Vita port.

## License

GNU General Public License v3.0 or later ([`LICENSE`](LICENSE)), as MW3DS. Under their own:
[cJSON](https://github.com/DaveGamble/cJSON) (`source/extern/cjson`, MIT), [minimp3](https://github.com/lieff/minimp3)
(`source/extern/minimp3`, CC0), the PSPSDK's debug font (`source/extern/debugfont`, BSD) and OpenMW's Mystic Cards font
(`source/extern/mysticcards`, SIL Open Font License). The license covers this
repository's code; it grants no rights to Morrowind or its artwork.
