#pragma once
#ifndef ES_APP_GUIS_GUI_MUSIC_PLAYER_H
#define ES_APP_GUIS_GUI_MUSIC_PLAYER_H

#include "guis/GuiSettings.h"
#include "streaming/MusicService.h"

class MusicNowPlayingRow;

// The music screen the now playing bar opens : what plays, the controls and the service's playlists.
// The playlist picked plays now and at every startup.
class GuiMusicPlayer : public GuiSettings
{
public:
	// service : nullptr for the local files only
	static void show(Window* window, MusicService* service);

	void update(int deltaTime) override;
	bool input(InputConfig* config, Input input) override;
	std::vector<HelpPrompt> getHelpPrompts() override;

private:
	struct Content
	{
		bool linked = false;
		bool reachable = false;
		std::vector<MusicPlaylist> playlists;
	};

	GuiMusicPlayer(Window* window, MusicService* service, const Content& content);

	bool isSource();
	void togglePause();
	void next();
	void previous();
	void playPlaylist(const MusicPlaylist& playlist);
	void updateNowPlaying(bool force = false);

	MusicService* mService;
	std::shared_ptr<MusicNowPlayingRow> mNowPlaying;
	std::string mSignature;
	int mCheckTime;
};

#endif
