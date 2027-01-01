// Checks the engine's reading of Morrowind's own files on the PC (no console): components/vfs (archives and loose files)
// and components/resource/image (DDS, TGA, BMP, DXT decoding) against tools/test/vita/make_assets.py's stand-in
// Data Files and Pillow's decoding of each picture. Built and run by tools/test/vita/run_assets_test.py.
#include <utime.h>
#include <sys/stat.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <dirent.h>
#include <map>
#include <string>
#include <sys/stat.h>
#include <vector>

#include "components/resource/image.hpp"
#include "components/vfs/manager.hpp"
#include "mwsound/decoder.hpp"

// ---- what the two components ask of the platform, on the host
u64 sysTimeMs() { return (u64)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }
void sysLock(SysLock*) {}
void sysUnlock(SysLock*) {}
u64 sysTick() { return (u64)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
bool sysIsMainThread() { return true; }
SysThread* sysThreadCreate(void (*)(void*), void*, size_t, int, SysCore, const char*) { return nullptr; }
bool sysThreadJoin(SysThread*, s64) { return true; }
void sysThreadFree(SysThread*) {}
void sysSleepNs(s64) {}
ThreadSlot& sysThreadSlot() { static thread_local ThreadSlot s; return s; }
int sysThreadBusy(SysThreadBusy*, int) { return 0; }
bool sysListDirStat(const char* path, const std::function<void(const SysDirEntry&)>& fn)
{
	std::string dir = std::string(path);
	DIR* d = ::opendir(dir.c_str());
	if (!d)
		return false;
	while (dirent* e = ::readdir(d))
	{
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		struct stat st;
		std::string full = dir + "/" + e->d_name;
		const bool got = ::stat(full.c_str(), &st) == 0;
		fn(SysDirEntry{ e->d_name, got && S_ISDIR(st.st_mode), got ? (u64)st.st_size : 0, got ? (u64)st.st_mtime : 0 });
	}
	::closedir(d);
	return true;
}
bool sysListDir(const char* path, const std::function<void(const char*, bool)>& fn)
{
	DIR* d = opendir(path);
	if (!d)
		return false;
	while (dirent* e = readdir(d))
	{
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		struct stat st;
		std::string full = std::string(path) + "/" + e->d_name;
		fn(e->d_name, stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode));
	}
	closedir(d);
	return true;
}
void logf(const char* fmt, ...)
{
	va_list a;
	va_start(a, fmt);
	vprintf(fmt, a);
	va_end(a);
	printf("\n");
}
void monitorOnce(const char*, const char*, ...) {}

static int s_failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { s_failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static std::vector<u8> readFile(const std::string& path)
{
	std::vector<u8> d;
	if (FILE* f = fopen(path.c_str(), "rb"))
	{
		fseek(f, 0, SEEK_END);
		d.resize(ftell(f));
		fseek(f, 0, SEEK_SET);
		if (fread(d.data(), 1, d.size(), f) != d.size())
			d.clear();
		fclose(f);
	}
	return d;
}

static std::string str(const std::vector<u8>& v)
{
	return std::string(v.begin(), v.end());
}

// The picture decoded, against Pillow's texels: exact for the uncompressed ones, within `tolerance` for DXT (the two
// decoders round the interpolated colours their own ways)
static void checkPicture(const std::string& root, const std::string& key, int tolerance, ImageFormat want)
{
	std::vector<u8> file;
	CHECK(Vfs::read(key, file), "%s: not found", key.c_str());
	Image img;
	std::string err;
	bool ok = imageDecode(file.data(), file.size(), key, img, &err);
	CHECK(ok, "%s: %s", key.c_str(), err.c_str());
	if (!ok)
		return;
	CHECK(img.format == want, "%s: format %d, wanted %d", key.c_str(), (int)img.format, (int)want);
	bool compressed = imageCompressed(img.format);
	if (compressed)
		imageToRgba(img);
	std::string base = key.substr(key.rfind('/') + 1);
	std::vector<u8> expect = readFile(root + "/expected/" + base + ".rgba");
	CHECK(expect.size() >= 8, "%s: no expected texels", key.c_str());
	if (expect.size() < 8)
		return;
	u32 w, h;
	memcpy(&w, expect.data(), 4);
	memcpy(&h, expect.data() + 4, 4);
	CHECK(img.width == w && img.height == h, "%s: %ux%u, wanted %ux%u", key.c_str(), img.width, img.height, w, h);
	if (img.width != w || img.height != h)
		return;
	int worst = 0, at = -1;
	for (u32 i = 0; i < w * h * 4; i++)
	{
		int d = abs((int)img.data[i] - (int)expect[8 + i]);
		if (d > worst)
			worst = d, at = (int)i;
	}
	CHECK(worst <= tolerance, "%s: a texel off by %d (byte %d: texel %d, %d)", key.c_str(), worst, at, (at / 4) % (int)w,
		(at / 4) / (int)w);
	printf("ok %-24s %ux%u %s, %u level%s, worst %d%s\n", base.c_str(), w, h,
		want == IMAGE_DXT1 ? "DXT1" : want == IMAGE_DXT3 ? "DXT3" : want == IMAGE_DXT5 ? "DXT5" : "RGBA8", img.levels,
		img.levels == 1 ? "" : "s", worst, img.alpha ? ", alpha" : "");
}

// --scan <Data Files>: every picture in a real Data Files decoded, a count of each kind and of what didn't decode
static int scan(const std::string& dir)
{
	if (!Vfs::init(dir))
		return 1;
	const char* kinds[] = { "RGBA8", "DXT1", "DXT3", "DXT5" };
	int count[4] = {}, npot = 0, mipless = 0, failed = 0, alpha = 0;
	size_t bytes = 0;
	std::map<std::string, int> reasons;
	auto t0 = std::chrono::steady_clock::now();
	std::vector<std::string> names;
	for (const char* ext : { ".dds", ".tga", ".bmp" })
		for (auto& n : Vfs::list("", ext, 1000000))
			names.push_back(n);
	std::vector<u8> file;
	for (const std::string& name : names)
	{
		Image img;
		std::string err;
		if (!Vfs::read(name, file))
		{
			failed++;
			reasons["unreadable"]++;
			continue;
		}
		bytes += file.size();
		if (!imageDecode(file.data(), file.size(), name, img, &err))
		{
			failed++;
			if (reasons[err]++ < 3)
				printf("  %s: %s\n", name.c_str(), err.c_str());
			continue;
		}
		count[img.format]++;
		bool pot = !(img.width & (img.width - 1)) && !(img.height & (img.height - 1));
		if (!pot)
			npot++;
		if (imageCompressed(img.format) && img.levels == 1 && img.width > 4 && img.height > 4)
			mipless++;
		if (img.alpha)
			alpha++;
	}
	double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	printf("%zu pictures (%.1f MB) decoded in %.2f s: ", names.size(), bytes / 1048576.0, secs);
	for (int k = 0; k < 4; k++)
		printf("%s %d%s", kinds[k], count[k], k < 3 ? ", " : "\n");
	printf("  not a power of two: %d (become RGBA8 on the Vita), DXT with no mip levels: %d, with alpha: %d, failed: %d\n",
		npot, mipless, alpha, failed);
	for (auto& r : reasons)
		printf("  failed: %d x %s\n", r.second, r.first.c_str());

	// Every sound, decoded whole as the game decodes effects and voices (kept apart: the runner checks some lengths
	// against ffmpeg's, from the list this writes), and one music track streamed against its whole decode
	t0 = std::chrono::steady_clock::now();
	int sounds = 0, soundFailed = 0;
	double seconds = 0;
	size_t soundBytes = 0;
	std::map<std::string, int> formats;
	FILE* list = fopen("audio-lengths.txt", "w");
	std::vector<std::string> audio;
	for (const char* ext : { ".wav", ".mp3" })
		for (auto& n : Vfs::list("", ext, 1000000))
			audio.push_back(n);
	std::string music;
	for (const std::string& name : audio)
	{
		if (!Vfs::read(name, file))
			continue;
		soundBytes += file.size();
		PcmSound pcm;
		std::string err;
		if (!soundDecode(file.data(), file.size(), false, pcm, &err))
		{
			if (soundFailed++ < 5)
				printf("  %s: %s\n", name.c_str(), err.c_str());
			continue;
		}
		sounds++;
		seconds += (double)pcm.frames / pcm.rate;
		char k[64];
		snprintf(k, sizeof(k), "%s %u Hz %s", name.substr(name.size() - 3).c_str(), pcm.rate, pcm.channels == 2 ? "stereo" : "mono");
		formats[k]++;
		if (list)
			fprintf(list, "%s\t%u\t%u\t%u\n", name.c_str(), pcm.frames, pcm.rate, pcm.channels);
		if (music.empty() && name.rfind("music/explore/", 0) == 0)
			music = name;
	}
	if (list)
		fclose(list);
	secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	printf("%d sounds (%.1f MB, %.0f minutes) decoded in %.1f s, %d failed\n", sounds, soundBytes / 1048576.0, seconds / 60, secs,
		soundFailed);
	for (auto& f : formats)
		printf("  %5d x %s\n", f.second, f.first.c_str());
	if (!music.empty() && Vfs::read(music, file))
	{
		PcmSound whole;
		soundDecode(file.data(), file.size(), false, whole);
		SoundStream st;
		CHECK(st.open(std::vector<u8>(file)), "%s: the stream didn't open", music.c_str());
		std::vector<s16> buf(32768 * 2), all;
		u32 got;
		while ((got = st.read(buf.data(), 32768)) > 0)
			all.insert(all.end(), buf.begin(), buf.begin() + got * st.channels());
		CHECK(all.size() == whole.pcm.size() && all == whole.pcm, "%s: streamed %zu samples, whole %zu", music.c_str(), all.size(),
			whole.pcm.size());
		printf("  %s streamed: %u Hz, %u channels, %zu frames, the same as decoded whole\n", music.c_str(), st.rate(),
			st.channels(), all.size() / st.channels());
	}
	return failed || soundFailed || s_failures ? 1 : 0;
}

int main(int argc, char** argv)
{
	if (argc >= 3 && std::string(argv[1]) == "--scan")
		return scan(argv[2]);
	if (argc < 2)
	{
		printf("usage: assets_test <folder from make_assets.py> | --scan <Data Files>\n");
		return 2;
	}
	std::string root = argv[1];
	CHECK(Vfs::init(root + "/Data Files"), "Vfs::init failed");

	// Look-ups in any case and with either slash; a loose file over the archive's; Tribunal over Morrowind
	std::vector<u8> d;
	CHECK(Vfs::read("Sound\\Fx\\override.wav", d) && str(d) == "loose", "loose file not over the archive's: '%s'", str(d).c_str());
	CHECK(Vfs::read("icons/only.txt", d) && str(d) == "archive only", "the archive's own file: '%s'", str(d).c_str());
	CHECK(Vfs::read("ICONS\\LATER.TXT", d) && str(d) == "tribunal", "Tribunal's not over Morrowind's: '%s'", str(d).c_str());
	CHECK(!Vfs::exists("morrowind.esm"), "the root's own files counted as game files");
	CHECK(!Vfs::exists("textures/none.dds"), "a file that isn't there");
	CHECK(Vfs::size("icons/only.txt") == 12, "size %u", Vfs::size("icons/only.txt"));
	CHECK(Vfs::list("textures/", ".dds", 10).size() == 4, "%zu DDS listed", Vfs::list("textures/", ".dds", 10).size());

	// The loose files' list kept between starts (components/vfs/manager.cpp): made at the first start, used at the next,
	// a file added or taken away since found by the check (here at once: no threads) and in use, a damaged list not used
	{
		const std::string list = root + "/datafiles-list.bin", df = root + "/Data Files";
		FILE* f = fopen(list.c_str(), "rb");
		CHECK(f != nullptr, "no list kept after the first start");
		if (f)
			fclose(f);
		CHECK(Vfs::init(df), "Vfs::init from the kept list failed");
		CHECK(Vfs::read("Sound\\Fx\\override.wav", d) && str(d) == "loose", "the kept list: loose not over the archive's");
		CHECK(Vfs::list("textures/", ".dds", 10).size() == 4, "the kept list: %zu DDS", Vfs::list("textures/", ".dds", 10).size());
		// (the folders' dates put back as they were: the card's file system needn't change a folder's date for what
		// changes inside it, so the check, not the key, has to find these)
		struct stat tex, snd;
		stat((df + "/Textures").c_str(), &tex);
		stat((df + "/Sound").c_str(), &snd);
		const std::string added = df + "/Textures/added_later.dds";
		if (FILE* a = fopen(added.c_str(), "wb"))
		{
			fputs("new", a);
			fclose(a);
		}
		const std::string over = df + "/Sound/Fx/Override.WAV", aside = root + "/override.wav.aside";
		CHECK(rename(over.c_str(), aside.c_str()) == 0, "couldn't move the loose file aside");
		struct utimbuf ut = { tex.st_atime, tex.st_mtime };
		utime((df + "/Textures").c_str(), &ut);
		ut = { snd.st_atime, snd.st_mtime };
		utime((df + "/Sound").c_str(), &ut);
		CHECK(Vfs::init(df), "Vfs::init after the change failed");
		CHECK(Vfs::exists("textures/added_later.dds"), "a loose file added since the list was kept: not found");
		CHECK(Vfs::read("Sound/Fx/override.wav", d) && str(d) != "loose", "a loose file gone: '%s', not the archive's", str(d).c_str());
		CHECK(Vfs::init(df) && Vfs::exists("textures/added_later.dds"), "the list kept after the check: the added file lost");
		remove(added.c_str());
		rename(aside.c_str(), over.c_str());
		if (FILE* b = fopen(list.c_str(), "r+b"))
		{
			fseek(b, 40, SEEK_SET);
			fputc('#', b);
			fclose(b);
		}
		CHECK(Vfs::init(df), "Vfs::init with a damaged list failed");
		CHECK(Vfs::read("Sound/Fx/override.wav", d) && str(d) == "loose" && !Vfs::exists("textures/added_later.dds"),
			"a damaged list: not listed from the card again");
		printf("the loose files' list: kept, used, a change found, a damaged one listed again\n");
	}

	// The converter's archive of the loose pictures (tools/convert/picturepack.py): over the loose copy an older conversion
	// left of the same file, under a loose file put there after it and under data/files; the other loose files as before
	{
		const std::string df = root + "/Data Files", pack = df + "/vitawind-pictures.bsa";
		const std::string left = df + "/Icons/shadow.txt";
		mkdir((df + "/Icons").c_str(), 0755);
		if (FILE* a = fopen(left.c_str(), "wb"))
		{
			fputs("an old loose copy", a);
			fclose(a);
		}
		CHECK(rename((root + "/vitawind-pictures.bsa").c_str(), pack.c_str()) == 0, "couldn't put the pictures' archive in");
		CHECK(Vfs::init(df), "Vfs::init with the pictures' archive failed");
		CHECK(Vfs::read("icons/Shadow.txt", d) && str(d) == "from the pack", "the archive not over an old loose copy: '%s'", str(d).c_str());
		CHECK(Vfs::read("ICONS\\PACKONLY.TXT", d) && str(d) == "pack only", "the archive's own file: '%s'", str(d).c_str());
		CHECK(Vfs::read("textures/deep/inner.dds", d) && str(d) == "deep in the pack", "a file in a folder of the archive: '%s'", str(d).c_str());
		CHECK(Vfs::read("Sound/Fx/override.wav", d) && str(d) == "loose", "a loose file it doesn't hold: '%s'", str(d).c_str());
		CHECK(Vfs::read("icons/only.txt", d) && str(d) == "archive only", "Morrowind.bsa's own file: '%s'", str(d).c_str());
		// A loose file added after (the kept list's check finds it): over the archive's
		struct stat ic;
		stat((df + "/Icons").c_str(), &ic);
		const std::string later = df + "/Icons/PackOnly.txt";
		if (FILE* a = fopen(later.c_str(), "wb"))
		{
			fputs("added later", a);
			fclose(a);
		}
		struct utimbuf ut = { ic.st_atime, ic.st_mtime };
		utime((df + "/Icons").c_str(), &ut);
		CHECK(Vfs::init(df), "Vfs::init after a loose file was added failed");
		CHECK(Vfs::read("icons/packonly.txt", d) && str(d) == "added later", "a loose file added after the archive: '%s'", str(d).c_str());
		CHECK(Vfs::read("icons/shadow.txt", d) && str(d) == "from the pack", "the old loose copy again: '%s'", str(d).c_str());
		// data/files over everything
		const std::string over = root + "/overlay";
		mkdir(over.c_str(), 0755);
		mkdir((over + "/icons").c_str(), 0755);
		if (FILE* a = fopen((over + "/icons/shadow.txt").c_str(), "wb"))
		{
			fputs("data/files", a);
			fclose(a);
		}
		CHECK(Vfs::addLooseRoot(over), "addLooseRoot failed");
		CHECK(Vfs::read("icons/shadow.txt", d) && str(d) == "data/files", "data/files not over the archive: '%s'", str(d).c_str());
		remove(pack.c_str());
		remove(left.c_str());
		remove(later.c_str());
		CHECK(Vfs::init(df), "Vfs::init with the archive taken away failed");
		CHECK(!Vfs::exists("icons/packonly.txt") && Vfs::read("Sound/Fx/override.wav", d) && str(d) == "loose", "after the archive was taken away");
		printf("the pictures' archive: over an old loose copy, under a newer loose file and data/files\n");
	}

	checkPicture(root, "textures/t_dxt1.dds", 8, IMAGE_DXT1);
	checkPicture(root, "textures/t_dxt3.dds", 8, IMAGE_DXT3);
	checkPicture(root, "textures/t_dxt5.dds", 8, IMAGE_DXT5);
	checkPicture(root, "textures/t_bgra.dds", 0, IMAGE_RGBA8);
	checkPicture(root, "textures/t_rle.tga", 0, IMAGE_RGBA8);
	checkPicture(root, "textures/t_raw.tga", 0, IMAGE_RGBA8);
	checkPicture(root, "textures/t_rgb.bmp", 0, IMAGE_RGBA8);
	checkPicture(root, "textures/t_pal.bmp", 0, IMAGE_RGBA8);

	// A truncated file fails cleanly
	std::vector<u8> full;
	Vfs::read("textures/t_dxt5.dds", full);
	Image img;
	std::string err;
	CHECK(!imageDecode(full.data(), 100, "x.dds", img, &err), "a DDS cut to 100 bytes decoded");
	CHECK(!imageDecode(full.data(), 130, "x.dds", img, &err), "a DDS with no level whole decoded");

	printf(s_failures ? "%d FAILED\n" : "all passed\n", s_failures);
	return s_failures ? 1 : 0;
}
