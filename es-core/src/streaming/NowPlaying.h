#pragma once
#ifndef ES_CORE_STREAMING_NOW_PLAYING_H
#define ES_CORE_STREAMING_NOW_PLAYING_H

#include <algorithm>
#include <string>

class MusicService;

// What the music plays right now, from the selected streaming service or the local files.
// Read on the main thread : it backs the {music:...} theme bindings and the now playing bar.
struct NowPlaying
{
	bool active = false;		// a track is loaded, playing or paused
	bool playing = false;
	bool paused = false;
	bool live = false;			// a radio stream : no position, no end
	bool linked = false;		// the streaming service has an account, or needs none
	std::string service;		// the service id, empty for local files
	std::string serviceName;
	std::string title;
	std::string artist;
	std::string album;
	std::string context;		// playlist, album or radio genre
	std::string cover;			// a local file, may be empty
	int position = 0;			// seconds
	int duration = 0;

	float progress() const { return duration > 0 ? std::min(1.0f, std::max(0.0f, (float)position / (float)duration)) : 0.0f; }

	// Changes when anything a theme can show changes, the position included (once a second)
	std::string signature() const;

	static NowPlaying get();

	// The service the bar and the music screen drive : the selected one, or else Spotify, or else
	// the first one installed. nullptr when no streaming service is installed.
	static MusicService* getMusicScreenService();

	// Controls for what plays, the stream ES doesn't hand music to included (e.g. started from a phone)
	static void togglePause();
	static void next();
	static void previous();

	// The system view's bar has the focus : {music:focused}
	static bool focused;

	// A now playing bar is on screen : the song title popups would only repeat it
	static bool barShown;

	// The theme has a now playing bar at all (even when it is not on screen right now)
	static bool barInTheme;
};

#endif
