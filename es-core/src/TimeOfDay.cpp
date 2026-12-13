#include "TimeOfDay.h"
#include "Settings.h"
#include <ctime>
#include <cstdio>

const std::vector<std::string>& TimeOfDay::scenes()
{
	static const std::vector<std::string> list = { "sunrise", "day", "dusk", "night" };
	return list;
}

static const char* defaultStart(const std::string& scene)
{
	if (scene == "sunrise") return "06:00";
	if (scene == "day")     return "09:00";
	if (scene == "dusk")    return "18:00";
	return "21:00";
}

int TimeOfDay::toMinutes(const std::string& hhmm)
{
	int h = 0, m = 0;
	if (sscanf(hhmm.c_str(), "%d:%d", &h, &m) != 2)
		return -1;

	if (h < 0 || h > 23 || m < 0 || m > 59)
		return -1;

	return h * 60 + m;
}

std::string TimeOfDay::startOf(const std::string& scene)
{
	std::string value = Settings::getInstance()->getString("tod." + scene);
	if (toMinutes(value) < 0)
		return defaultStart(scene);

	return value;
}

std::string TimeOfDay::sceneAt(int minutes)
{
	// The scene that started last before this time wins; before the first start of the day,
	// the scene that started last yesterday is still on.
	std::string best;
	int bestStart = -1;

	std::string latest;
	int latestStart = -1;

	for (auto& scene : scenes())
	{
		int start = toMinutes(startOf(scene));

		if (start <= minutes && start >= bestStart)
		{
			best = scene;
			bestStart = start;
		}

		if (start >= latestStart)
		{
			latest = scene;
			latestStart = start;
		}
	}

	return best.empty() ? latest : best;
}

std::string TimeOfDay::current()
{
	std::string mode = Settings::getInstance()->getString("tod.mode");
	for (auto& scene : scenes())
		if (mode == scene)
			return scene;

	time_t now = time(nullptr);
	struct tm local;
#ifdef WIN32
	localtime_s(&local, &now);
#else
	localtime_r(&now, &local);
#endif

	return sceneAt(local.tm_hour * 60 + local.tm_min);
}
