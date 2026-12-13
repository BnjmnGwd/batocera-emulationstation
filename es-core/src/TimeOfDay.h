#pragma once
#ifndef ES_CORE_TIME_OF_DAY_H
#define ES_CORE_TIME_OF_DAY_H

#include <string>
#include <vector>

// Picks a time-of-day scene ("sunrise", "day", "dusk", "night") from the clock, so that a theme can
// show the matching background with {global:timeScene}.
// Settings : tod.mode = "auto" (follow the clock) or one scene name to keep it fixed,
//            tod.sunrise / tod.day / tod.dusk / tod.night = the time (HH:MM) each scene starts at.
class TimeOfDay
{
public:
	static const std::vector<std::string>& scenes();

	static std::string current();                               // scene to show now
	static std::string sceneAt(int minutesSinceMidnight);       // scene for a given time, setting tod.mode ignored
	static std::string startOf(const std::string& scene);       // "HH:MM"
	static int          toMinutes(const std::string& hhmm);     // "HH:MM" -> minutes, -1 when not valid
};

#endif
