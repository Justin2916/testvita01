// platform/textinput.hpp on the Vita: the system's own keyboard (SceImeDialog). It is a common dialog, which draws itself over
// each frame between its scene's end and its turn on the display (Gxm::present, while Gxm::dialogOpen), so the game goes on
// making frames, with nothing but the question on them, until it closes
#include <psp2/apputil.h>
#include <psp2/ime_dialog.h>
#include <cstring>
#include <string>

#include <citro2d.h>

#include "components/debug/debuglog.hpp"
#include "mwgui/brand.hpp"
#include "mwgui/widgets.hpp"
#include "mwsound/soundmanagerimp.hpp"
#include "platform/pad.hpp"
#include "platform/textinput.hpp"
#include "platform/vita/gxm.hpp"

namespace
{
// UTF-8 and back (the keyboard's text is UTF-16; what it types lies in its first plane but for pictures, which are dropped)
void toWide(const char* s, SceWChar16* out, size_t most)
{
	size_t n = 0;
	const u8* p = (const u8*)s;
	while (*p && n + 1 < most)
	{
		u32 c = *p++;
		const int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
		if (more)
			c &= 0x3F >> more;
		for (int i = 0; i < more && (*p & 0xC0) == 0x80; i++)
			c = c << 6 | (*p++ & 0x3F);
		if (c < 0x10000)
			out[n++] = (SceWChar16)c;
	}
	out[n] = 0;
}

std::string fromWide(const SceWChar16* s)
{
	std::string out;
	for (; *s; s++)
	{
		const u32 c = *s;
		if (c >= 0xD800 && c < 0xE000)
			continue;
		if (c < 0x80)
			out += (char)c;
		else if (c < 0x800)
			out += (char)(0xC0 | c >> 6), out += (char)(0x80 | (c & 0x3F));
		else
			out += (char)(0xE0 | c >> 12), out += (char)(0x80 | (c >> 6 & 0x3F)), out += (char)(0x80 | (c & 0x3F));
	}
	return out;
}

// The console's language and which button confirms, once
void configure()
{
	static bool done = false;
	if (done)
		return;
	done = true;
	SceAppUtilInitParam init;
	SceAppUtilBootParam boot;
	memset(&init, 0, sizeof(init));
	memset(&boot, 0, sizeof(boot));
	sceAppUtilInit(&init, &boot);
	SceCommonDialogConfigParam config;
	sceCommonDialogConfigParamInit(&config);
	int v = 0;
	if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &v) >= 0)
		config.language = (SceSystemParamLang)v;
	if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &v) >= 0)
		config.enterButtonAssign = (SceSystemParamEnterButtonAssign)v;
	sceCommonDialogSetConfigParam(&config);
}

void frame(const char* hint)
{
	audioUpdate();
	UiInput none = {};
	uiBeginFrame(none);
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	C3D_RenderTargetClear(C2D_Canvas(), C3D_CLEAR_ALL, 0x000000FF, 0);
	C2D_SceneBegin(C2D_Canvas());
	uiRect(0, 0, Brand::kW, Brand::kH, Brand::kNight);
	Brand::text(Brand::kW / 2, 40, 1.0f, Brand::kBone, hint ? hint : "", 0);
	uiRect(Brand::kW / 2 - 160, 84, 320, 1, Brand::kBronze);
	C3D_FrameEnd(0);
}
}

bool textInput(char* out, size_t outSize, const char* hint, const char* initial, TextInputKind kind, int maxChars, bool notBlank)
{
	if (!out || outSize == 0)
		return false;
	out[0] = 0;
	// (the dialog reads them for as long as it is open)
	static SceWChar16 title[SCE_IME_DIALOG_MAX_TITLE_LENGTH], first[512], typed[512];
	toWide(hint ? hint : "", title, SCE_IME_DIALOG_MAX_TITLE_LENGTH);
	toWide(initial ? initial : "", first, 512);
	memset(typed, 0, sizeof(typed));
	configure();
	std::string text;
	bool entered = false;
	if (!Gxm::ready())
		return false;
	for (;;)
	{
		SceImeDialogParam p;
		sceImeDialogParamInit(&p);
		p.type = kind == TEXT_INPUT_NUMBER ? SCE_IME_TYPE_NUMBER : SCE_IME_TYPE_BASIC_LATIN;
		p.option = SCE_IME_OPTION_NO_ASSISTANCE;
		p.dialogMode = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
		p.textBoxMode = SCE_IME_DIALOG_TEXTBOX_MODE_WITH_CLEAR;
		p.title = title;
		p.maxTextLength = (SceUInt32)(maxChars > 0 && maxChars < 511 ? maxChars : 511);
		p.initialText = first;
		p.inputTextBuffer = typed;
		const int r = sceImeDialogInit(&p);
		if (r < 0)
		{
			logf("text input: the keyboard didn't open (%08x)", (unsigned)r);
			return false;
		}
		Gxm::dialogOpen(true);
		while (sceImeDialogGetStatus() == SCE_COMMON_DIALOG_STATUS_RUNNING)
			frame(hint);
		SceImeDialogResult result;
		memset(&result, 0, sizeof(result));
		sceImeDialogGetResult(&result);
		sceImeDialogTerm();
		Gxm::dialogOpen(false);
		entered = result.button == SCE_IME_DIALOG_BUTTON_ENTER;
		text = entered ? fromWide(typed) : "";
		// (one that can't be left blank asks again, as the 3DS's keyboard refused its OK)
		if (entered && notBlank && text.find_first_not_of(' ') == std::string::npos)
			continue;
		break;
	}
	strncpy(out, text.c_str(), outSize - 1);
	out[outSize - 1] = 0;
	// (cut within a letter: the rest of it goes)
	size_t n = strlen(out);
	if (n + 1 == outSize)
		while (n > 0 && ((u8)out[n - 1] & 0xC0) == 0x80)
			out[--n] = 0;
	logf("text input: \"%s\" %s \"%s\"", hint ? hint : "", entered ? "answered" : "cancelled", out);
	// (the button that closed it is the keyboard's, not the game's)
	padScan();
	return entered;
}
