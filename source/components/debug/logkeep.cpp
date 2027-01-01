#include "components/debug/logkeep.hpp"
#include "components/debug/debuglog.hpp"
#include "version.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <set>
#include <sys/stat.h>

static const char* const kLogTxt = "ux0:data/vitawind/log.txt";
static const char* const kCounter = VITAWIND_LOG_DIR "/launches.txt";
static const char* const kPackedList = VITAWIND_LOG_DIR "/packed.txt";
static const unsigned long long kLimitBytes = 100ULL * 1024 * 1024;
static const int kAlwaysKept = 5;
// The marker the first line of log.txt carries (debuglog.cpp logInit writes it): the name the log is kept under
static const char* const kNameMark = "log: this launch is ";

static char s_name[64] = "";
static int s_number = 0;
static std::string s_movedAs;          // the last launch's log, as kept (empty: there was none)
static bool s_moveFailed = false;
static int s_deleted = 0;
static unsigned long long s_deletedBytes = 0, s_keptBytes = 0;
static int s_kept = 0;

LogDate logDateOf(u64 ms1900)
{
	// days from 1 January 1900 to 1 January 1970: 25567; then the civil date of a day count (H. Hinnant's days_from_civil
	// turned round)
	const long long secs = (long long)(ms1900 / 1000ULL);
	long long z = secs / 86400 - 25567 + 719468;
	const long long era = (z >= 0 ? z : z - 146096) / 146097;
	const unsigned doe = (unsigned)(z - era * 146097);
	const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	const unsigned mp = (5 * doy + 2) / 153;
	LogDate d;
	d.day = (int)(doy - (153 * mp + 2) / 5 + 1);
	d.month = (int)(mp < 10 ? mp + 3 : mp - 9);
	d.year = (int)(yoe + era * 400 + (d.month <= 2));
	const long long inDay = secs % 86400;
	d.hour = (int)(inDay / 3600), d.minute = (int)(inDay / 60 % 60), d.second = (int)(inDay % 60);
	return d;
}

static bool exists(const std::string& path)
{
	struct stat st;
	return stat(path.c_str(), &st) == 0;
}

// (only names the game itself gives: letters, digits, '-' and '_')
static bool plainName(const std::string& s)
{
	if (s.empty() || s.size() > 48)
		return false;
	for (char c : s)
		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_'))
			return false;
	return true;
}

// The name in the first line of the last launch's log.txt; "" for a log from before #38
static std::string nameInLog()
{
	FILE* f = fopen(kLogTxt, "rb");
	if (!f)
		return "";
	char head[512];
	const size_t n = fread(head, 1, sizeof(head) - 1, f);
	fclose(f);
	head[n] = 0;
	const char* at = strstr(head, kNameMark);
	if (!at)
		return "";
	at += strlen(kNameMark);
	std::string name;
	while (*at && *at != ' ' && *at != '\n' && *at != '\r' && name.size() < 48)
		name += *at++;
	return plainName(name) ? name : "";
}

static void readCounter(int& build, int& number)
{
	build = 0, number = 0;
	if (FILE* f = fopen(kCounter, "r"))
	{
		if (fscanf(f, "%d %d", &build, &number) != 2)
			build = 0, number = 0;
		fclose(f);
	}
}

void logKeepStart()
{
	mkdir("ux0:data", 0777);
	mkdir("ux0:data/vitawind", 0777);
	mkdir(VITAWIND_LOG_DIR, 0777);
	int build, number;
	readCounter(build, number);
	// the last launch's log, kept under its own name (a crashed one too: nothing wrote over it)
	struct stat st;
	if (stat(kLogTxt, &st) == 0 && st.st_size > 0)
	{
		std::string name = nameInLog();
		if (name.empty())
		{
			// (a log from before #38, or one cut short before its first line: named by when it was last written)
			const LogDate d = logDateOf((u64)st.st_mtime * 1000ULL + 2208988800000ULL);
			char b[48];
			snprintf(b, sizeof(b), "older_%04d-%02d-%02d_%02d-%02d", d.year, d.month, d.day, d.hour, d.minute);
			name = b;
		}
		std::string to = std::string(VITAWIND_LOG_DIR "/") + name + ".txt";
		for (int k = 2; exists(to) && k < 100; k++)
			to = std::string(VITAWIND_LOG_DIR "/") + name + "_" + std::to_string(k) + ".txt";
		if (rename(kLogTxt, to.c_str()) == 0)
			s_movedAs = to.substr(strlen(VITAWIND_LOG_DIR) + 1);
		else
			s_moveFailed = true;          // (log.txt is written over as before #38: nothing worse)
	}
	// this launch's number and name
	s_number = build == kVitaWindBuild ? number + 1 : 1;
	if (FILE* f = fopen(kCounter, "w"))
	{
		fprintf(f, "%d %d\n", kVitaWindBuild, s_number);
		fclose(f);
	}
	const LogDate d = logDateOf(sysTimeMs());
	snprintf(s_name, sizeof(s_name), "b%d-%04d_%04d-%02d-%02d_%02d-%02d", kVitaWindBuild, s_number, d.year, d.month, d.day,
		d.hour, d.minute);
	// the limit: the oldest go first, the newest few always stay
	std::vector<KeptLog> all = logKeptList();
	unsigned long long total = 0;
	for (const KeptLog& k : all)
		total += k.bytes;
	for (size_t i = 0; total > kLimitBytes && i + kAlwaysKept < all.size(); i++)
	{
		if (remove((std::string(VITAWIND_LOG_DIR "/") + all[i].name).c_str()) == 0)
		{
			total -= all[i].bytes;
			s_deleted++;
			s_deletedBytes += all[i].bytes;
		}
	}
	s_keptBytes = total;
	s_kept = (int)all.size() - s_deleted;
}

void logKeepReport()
{
	logf("log: the last launch's log kept as logs/%s; logs/ holds %d (%.1f MB, at most 100)%s", s_movedAs.empty() ?
		(s_moveFailed ? "(it couldn't be moved: written over)" : "(none)") : s_movedAs.c_str(), s_kept, s_keptBytes / 1048576.0,
		s_deleted ? (", the oldest " + std::to_string(s_deleted) + " deleted (" + std::to_string((int)(s_deletedBytes / 1048576)) +
			" MB) for room").c_str() : "");
}

const char* logLaunchName() { return s_name; }
int logLaunchNumber() { return s_number; }

std::vector<KeptLog> logKeptList()
{
	std::set<std::string> packed;
	if (FILE* f = fopen(kPackedList, "r"))
	{
		char line[128];
		while (fgets(line, sizeof(line), f))
		{
			std::string s(line);
			while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
				s.pop_back();
			packed.insert(s);
		}
		fclose(f);
	}
	std::vector<KeptLog> out;
	if (DIR* dir = opendir(VITAWIND_LOG_DIR))
	{
		while (dirent* e = readdir(dir))
		{
			const std::string n = e->d_name;
			if (n.size() < 5 || n.compare(n.size() - 4, 4, ".txt") != 0 || n == "launches.txt" || n == "packed.txt")
				continue;
			struct stat st;
			if (stat((std::string(VITAWIND_LOG_DIR "/") + n).c_str(), &st) != 0)
				continue;
			out.push_back({ n, (u64)st.st_size, (long)st.st_mtime, packed.count(n) > 0 });
		}
		closedir(dir);
	}
	std::sort(out.begin(), out.end(), [](const KeptLog& a, const KeptLog& b) {
		return a.mtime != b.mtime ? a.mtime < b.mtime : a.name < b.name;
	});
	return out;
}

void logMarkPacked(const std::vector<std::string>& names)
{
	if (FILE* f = fopen(kPackedList, "a"))
	{
		for (const std::string& n : names)
			fprintf(f, "%s\n", n.c_str());
		fclose(f);
	}
}
