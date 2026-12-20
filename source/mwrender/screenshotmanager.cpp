#include "mwrender/screenshotmanager.hpp"
#include "components/debug/debuglog.hpp"

// The 3DS build read its two screens' framebuffers back. On the Vita a shot is the GXM renderer's to take (its colour
// surface read back at the end of a frame), so until it draws, none is saved: the callers log the FAILED, and the
// scripted runs go on
bool screenshotSave(const char* path)
{
	monitorOnce("screenshot", "screenshot: none yet on the Vita (%s): the GXM renderer will take them", path);
	return false;
}

bool screenshotSaveTexture(C3D_Tex*, const char*)
{
	return false;
}

void screenshotDrawThisFrame()
{
}

bool screenshotSavesFrame()
{
	return false;
}
