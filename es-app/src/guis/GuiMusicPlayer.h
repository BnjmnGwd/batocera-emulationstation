#pragma once
#ifndef ES_APP_GUIS_GUI_MUSIC_PLAYER_H
#define ES_APP_GUIS_GUI_MUSIC_PLAYER_H

#include "guis/GuiSettings.h"
#include "components/OptionListComponent.h"
#include "streaming/MusicService.h"
#include "streaming/NowPlaying.h"
#include "components/ImageComponent.h"
#include "components/TextComponent.h"

class MusicNowPlayingRow;
class MusicControlsRow;

// The music screen the now playing bar opens : what plays, the controls and the service's playlists.
// A playlist picked in the list plays now. The startup playlist, set apart, plays when the service starts.
class GuiMusicPlayer : public GuiSettings
{
public:
	// service : nullptr for the local files only
	static void show(Window* window, MusicService* service);

	// The "playlist at startup" option, for this screen and the service settings
	static std::shared_ptr<OptionListComponent<std::string>> addStartupPlaylist(Window* window, GuiSettings* gui, MusicService* service, const std::vector<MusicPlaylist>& playlists);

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
	void showPlaylists(const std::vector<MusicPlaylist>& playlists);
	void showPlaylistList(const std::vector<MusicPlaylist>& playlists);
	void playPlaylist(const MusicPlaylist& playlist);
	void updateNowPlaying(bool force = false);

	MusicService* mService;
	std::shared_ptr<MusicNowPlayingRow> mNowPlaying;
	std::shared_ptr<MusicControlsRow> mControls;
	std::string mSignature;
	int mCheckTime;
};

// Full screen album art, from the album art widget beside the now playing bar : a large cover with the
// title, the artist, the progress and the music buttons under it, over the theme's blurred home background
// ( <image name="albumartBackground"> in its system view ).
class GuiAlbumArt : public GuiComponent
{
public:
	static void show(Window* window);

	void update(int deltaTime) override;
	bool input(InputConfig* config, Input input) override;
	void render(const Transform4x4f& parentTrans) override;
	std::vector<HelpPrompt> getHelpPrompts() override;
	bool showsWindowClock() override { return false; }
	bool allowsScreenSaver() override { return false; }	// the music keeps playing while it's open

private:
	GuiAlbumArt(Window* window);
	void updateClock();
	void updateInfo(bool force = false);

	std::shared_ptr<ImageComponent> mBackground;
	std::shared_ptr<ImageComponent> mCover;
	std::shared_ptr<TextComponent> mNote;
	std::shared_ptr<TextComponent> mTitle;
	std::shared_ptr<TextComponent> mArtist;
	std::shared_ptr<TextComponent> mPosition;
	std::shared_ptr<TextComponent> mDuration;
	std::shared_ptr<TextComponent> mClock;
	int mClockTime;
	std::shared_ptr<MusicControlsRow> mControls;

	Vector4f mCoverBox;		// x, y, width, height
	Vector4f mProgressBox;
	NowPlaying mMusic;
	std::string mSignature;
	std::string mCoverPath;
	int mCheckTime;
	bool mHasBackground;
};

#endif
