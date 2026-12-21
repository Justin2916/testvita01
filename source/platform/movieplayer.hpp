#pragma once

// A movie file played by the console's own decoder: on the Vita H.264 and AAC in an MP4 (SceAvPlayer, platform/vita/movie.cpp;
// tools/convert/vita.py makes them from Morrowind's .bik). It keeps its own time and plays its own sound; the game draws its
// picture. One at a time. The PC test build has none (movieOpen false)
#include <citro3d.h>

bool movieOpen(const char* path);
// Still going (false once it has ended, or never began)
bool movieGoes();
// The picture due now, to draw this frame; nullptr before the first
C3D_Tex* moviePicture();
void movieClose();
