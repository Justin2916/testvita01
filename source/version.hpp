#pragma once
// (#36) Which build this is: the number the builds are counted by (one up for each build sent for testing), shown on the
// title screen and the game menu and written first in the log. CI adds the commit (VITAWIND_COMMIT: CMakeLists.txt)
// so a log names the exact code; a build made elsewhere says "local". (Not CI's run number: a rebuild of the same code
// must come out byte for byte the same, for the workflow's compare_run check)
static const int kVitaWindBuild = 36;

#ifndef VITAWIND_COMMIT
#define VITAWIND_COMMIT "local"
#endif
