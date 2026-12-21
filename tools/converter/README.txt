Vita-Wind Converter
===================

Makes the files Vita-Wind needs from your own copy of Morrowind. You do this once.

You need Morrowind and about 7 GB of free space while it works (2 GB of it are kept). Nothing else has to be installed.
The Steam version is recommended: it is the one this is tested with. Others, such as GOG's, should work too.

1. Unzip it all (Windows: right-click the zip, Extract All), then start it:
     Windows   double-click Windows.bat. If Windows warns that it doesn't know the program: More info, then Run anyway.
     Mac       double-click Mac.command. If the Mac says it can't be opened: System Settings > Privacy & Security,
               then Open Anyway, at the bottom.
     Linux     sh Linux.sh
   The first time it fetches what it needs (about 100 MB) into its own folder. Delete that folder and all of it is gone.

2. Choose your Morrowind folder: the one the game is installed in, with Morrowind.exe and a folder named Data Files in
   it. "Find it for me" looks in the usual places:
     Steam     Steam/steamapps/common/Morrowind
     GOG       GOG Games/Morrowind
     Mac       in CrossOver, Whisky or Wine, on the bottle's drive C. Or copy the whole folder over from a PC.
   Choose where to save. Under "Plugins" every .esp / .esm in your Data Files is listed: tick the ones to play with
   (Bethesda's official ones, such as LeFemmArmor.esp, EBQ_Artifact.esp for the Helm of Tohan, entertainers.esp,
   master_index.esp, Siege at Firemoth.esp, adamantiumarmor.esp, AreaEffectArrows.esp, bcsounds.esp, and other mods).
   One that can't be used is greyed, with why: it needs an add-on you don't have, or another plugin ticked first.
   Then press Convert. With both add-ons it takes about 3 minutes on a fast computer and up to 15 or
   so on an older one; it says how long is left. Your Morrowind folder is only read. The cores it uses can be changed with
   - and +, also while it works.

3. Press "Open folder" and copy the "vitawind" folder into ux0:data on the Vita: everything the game needs is in it. In
   VitaShell, press Select to copy over USB. It is about 2 GB.

4. Install vitawind.vpk with VitaShell and start Vita-Wind. If anything is missing or in the wrong place, it says what.

   When it is done with plugins ticked, it says which of them use script commands the Vita doesn't run yet: those may
   only half work. All it said is in vitawind/converter-log.txt.

Convert again only when you add an add-on or change the plugins, or if a new Vita-Wind asks for it. Your saves are kept either way.

Saves from OpenMW (.omwsave) can be copied to ux0:data/vitawind/saves: they are listed under Load game.
OpenMW 0.48 and 0.49 saves both load. Tick the same plugins the save was made with, so that their quests' places
(doors, enemies, chests) come across as you left them.
