#include "guis/GuiMusicPlayer.h"

#include "guis/GuiLoading.h"
#include "guis/GuiMenu.h"
#include "guis/GuiMusicServicePairing.h"
#include "components/ComponentGrid.h"
#include "components/ImageComponent.h"
#include "components/MultiLineMenuEntry.h"
#include "components/TextComponent.h"
#include "utils/FileSystemUtil.h"
#include "HttpReq.h"
#include "streaming/NowPlaying.h"
#include "AudioManager.h"
#include "InputConfig.h"
#include "LocaleES.h"
#include "Settings.h"
#include "Window.h"
#include "utils/StringUtil.h"
#include "ThemeData.h"

#define MENU_WIDTH (float)Math::min((int)Renderer::getScreenHeight(), (int)(Renderer::getScreenWidth() * 0.90f))
#define COVER_SIZE (Renderer::getScreenHeight() * (96.0f / 720.0f))
#define COVER_SPACER (Renderer::getScreenHeight() * (24.0f / 720.0f))

// The first row : cover, title, artist and playlist. A plays or pauses.
class MusicNowPlayingRow : public ComponentGrid
{
public:
	MusicNowPlayingRow(Window* window) : ComponentGrid(window, Vector2i(3, 5))
	{
		auto theme = ThemeData::getMenuTheme();

		mCover = std::make_shared<ImageComponent>(window);
		mTitle = std::make_shared<TextComponent>(window, "", theme->Text.font, theme->Text.color);
		mArtist = std::make_shared<TextComponent>(window, "", theme->TextSmall.font, theme->Text.color);
		mContext = std::make_shared<TextComponent>(window, "", theme->TextSmall.font, theme->Text.color);
		mContext->setOpacity(160);

		setEntry(mCover, Vector2i(0, 0), false, false, Vector2i(1, 5));
		setEntry(mTitle, Vector2i(2, 1), false, true);
		setEntry(mArtist, Vector2i(2, 2), false, true);
		setEntry(mContext, Vector2i(2, 3), false, true);

		float height = COVER_SIZE + COVER_SPACER;
		float textHeight = mTitle->getFont()->getHeight() + 2.0f * mArtist->getFont()->getHeight();
		float padding = Math::max(0.0f, (height - textHeight) / height / 2.0f);

		setRowHeightPerc(0, padding);
		setRowHeightPerc(1, mTitle->getFont()->getHeight() / height);
		setRowHeightPerc(2, mArtist->getFont()->getHeight() / height);
		setRowHeightPerc(3, mArtist->getFont()->getHeight() / height);
		setRowHeightPerc(4, padding);

		setColWidthPerc(0, COVER_SIZE / MENU_WIDTH);
		setColWidthPerc(1, COVER_SPACER / MENU_WIDTH);

		mCover->setMaxSize(COVER_SIZE, COVER_SIZE);
		setSize(0, height);
	}

	// The cover and the gap keep their size whatever the menu's width : themes can make the menus narrower
	void onSizeChanged() override
	{
		if (mSize.x() > COVER_SIZE + COVER_SPACER)
		{
			setColWidthPerc(0, COVER_SIZE / mSize.x(), false);
			setColWidthPerc(1, COVER_SPACER / mSize.x(), false);
		}

		ComponentGrid::onSizeChanged();
	}

	void set(const std::string& title, const std::string& artist, const std::string& context, const std::string& cover)
	{
		mTitle->setText(title);
		mArtist->setText(artist);
		mContext->setText(context);

		if (cover != mCoverPath)
		{
			mCoverPath = cover;
			mCover->setImage(cover);
			mCover->setMaxSize(COVER_SIZE, COVER_SIZE);
		}
	}

	void setColor(unsigned int color) override
	{
		mTitle->setColor(color);
		mArtist->setColor(color);
		mContext->setColor(color);
	}

private:
	std::shared_ptr<ImageComponent> mCover;
	std::shared_ptr<TextComponent> mTitle;
	std::shared_ptr<TextComponent> mArtist;
	std::shared_ptr<TextComponent> mContext;
	std::string mCoverPath;
};

// Previous, play/pause and next as icons on one row : left and right pick one, the confirm button presses it.
// The icons are FontAwesome glyphs, a fallback font ES ships.
class MusicControlsRow : public GuiComponent
{
public:
	MusicControlsRow(Window* window, const std::function<void()>& previous, const std::function<void()>& togglePause, const std::function<void()>& next)
		: GuiComponent(window), mSelected(1), mFocused(false), mPlaying(false)
	{
		auto theme = ThemeData::getMenuTheme();
		mColor = theme->Text.color;

		auto font = Font::get((int)(theme->Text.font->getSize() * 1.4f), theme->Text.font->getPath());
		const char* glyphs[] = { ICON_PREVIOUS, ICON_PLAY, ICON_NEXT };
		for (int i = 0; i < 3; i++)
		{
			mIcons[i] = std::make_shared<TextComponent>(window, glyphs[i], font, mColor, ALIGN_CENTER);
			addChild(mIcons[i].get());
		}

		mActions[0] = previous;
		mActions[1] = togglePause;
		mActions[2] = next;

		setSize(0, font->getHeight() * 1.6f);
	}

	void setPlaying(bool playing)
	{
		if (playing == mPlaying)
			return;

		mPlaying = playing;
		mIcons[1]->setText(playing ? ICON_PAUSE : ICON_PLAY);
	}

	void onSizeChanged() override
	{
		float width = mSize.y() * 1.5f;
		float gap = mSize.y() * 0.4f;
		float left = (mSize.x() - 3.0f * width - 2.0f * gap) / 2.0f;

		for (int i = 0; i < 3; i++)
		{
			mIcons[i]->setPosition(left + i * (width + gap), mSize.y() * 0.1f);
			mIcons[i]->setSize(width, mSize.y() * 0.8f);
		}
	}

	// The menu sets the text color : the focused row's, or the others'
	void setColor(unsigned int color) override { mColor = color; }
	void onFocusGained() override { mFocused = true; }
	void onFocusLost() override { mFocused = false; }

	bool input(InputConfig* config, Input input) override
	{
		if (input.value == 0)
			return false;

		if (config->isMappedLike("left", input))
		{
			mSelected = Math::max(0, mSelected - 1);
			return true;
		}

		if (config->isMappedLike("right", input))
		{
			mSelected = Math::min(2, mSelected + 1);
			return true;
		}

		if (config->isMappedTo(BUTTON_OK, input))
		{
			mActions[mSelected]();
			return true;
		}

		return false;
	}

	void render(const Transform4x4f& parentTrans) override
	{
		Transform4x4f trans = parentTrans * getTransform();

		// Glass : the picked button is a see-through pill in the text color over the row's selector,
		// its icon stays in the text color, the other icons fade a little
		if (mFocused)
		{
			auto icon = mIcons[mSelected];
			Renderer::setMatrix(trans);
			Renderer::drawRoundRect(icon->getPosition().x(), icon->getPosition().y(), icon->getSize().x(), icon->getSize().y(), icon->getSize().y() / 2.0f, (mColor & 0xFFFFFF00) | 0x48);
		}

		unsigned char alpha = mColor & 0xFF;
		for (int i = 0; i < 3; i++)
		{
			bool faded = mFocused && i != mSelected;
			mIcons[i]->setColor(faded ? (mColor & 0xFFFFFF00) | (unsigned char)(alpha * 0.55f) : mColor);
			mIcons[i]->render(trans);
		}
	}

	std::vector<HelpPrompt> getHelpPrompts() override
	{
		std::vector<HelpPrompt> prompts;
		prompts.push_back(HelpPrompt("left/right", _("CHOOSE")));
		prompts.push_back(HelpPrompt(BUTTON_OK, _("SELECT")));
		return prompts;
	}

private:
	static constexpr const char* ICON_PREVIOUS = "\uf048";
	static constexpr const char* ICON_PLAY = "\uf04b";
	static constexpr const char* ICON_PAUSE = "\uf04c";
	static constexpr const char* ICON_NEXT = "\uf051";

	std::shared_ptr<TextComponent> mIcons[3];
	std::function<void()> mActions[3];
	int mSelected;
	bool mFocused;
	bool mPlaying;
	unsigned int mColor;
};

void GuiMusicPlayer::show(Window* window, MusicService* service)
{
	if (service == nullptr)
	{
		window->pushGui(new GuiMusicPlayer(window, nullptr, Content()));
		return;
	}

	// The daemon may be off when the service isn't the music source : start it for this session
	window->pushGui(new GuiLoading<Content>(window, _("PLEASE WAIT"),
		[service](auto gui)
		{
			Content content;

			service->refresh();
			if (!service->isReachable())
				service->startService(8000);
			else
				service->start();

			content.reachable = service->isReachable();
			content.linked = service->isLinked();

			if (content.linked)
				content.playlists = service->getPlaylists();

			return content;
		},
		[window, service](Content content)
		{
			window->pushGui(new GuiMusicPlayer(window, service, content));
		}));
}

GuiMusicPlayer::GuiMusicPlayer(Window* window, MusicService* service, const Content& content)
	: GuiSettings(window, service != nullptr ? Utils::String::toUpper(service->getName()) : _("MUSIC")),
	mService(service), mCheckTime(0)
{
	addGroup(_("NOW PLAYING"));

	mNowPlaying = std::make_shared<MusicNowPlayingRow>(mWindow);
	ComponentListRow row;
	row.addElement(mNowPlaying, true);
	row.makeAcceptInputHandler([this] { togglePause(); });
	addRow(row);

	mControls = std::make_shared<MusicControlsRow>(mWindow, [this] { previous(); }, [this] { togglePause(); }, [this] { next(); });
	ComponentListRow controls;
	controls.addElement(mControls, true);
	auto controlsRow = mControls;
	controls.input_handler = [controlsRow](InputConfig* config, Input input) { return controlsRow->input(config, input); };
	addRow(controls);

	if (mService != nullptr)
	{
		if (content.linked && mService->getLoginType() != MusicService::LoginType::NONE)
			setSubTitle(Utils::String::format(_("LINKED AS %s").c_str(), mService->getAccount().c_str()));

		if (!content.linked)
		{
			addGroup(_("ACCOUNT"));

			if (mService->getLoginType() == MusicService::LoginType::CODE)
			{
				addEntry(_("LINK ACCOUNT"), true, [this]
				{
					// The row goes with this window : nothing it holds is used after the delete
					Window* win = mWindow;
					MusicService* svc = mService;
					delete this;
					win->pushGui(new GuiMusicServicePairing(win, svc, [win, svc](bool linked)
					{
						if (linked)
							GuiMusicPlayer::show(win, svc);
					}));
				});
			}
			else if (!content.reachable)
				addWithDescription(_("THE SERVICE DID NOT ANSWER"), "", nullptr, nullptr);
		}
		else
		{
			addGroup(_("PLAYLISTS"));

			if (content.playlists.empty())
				addWithDescription(_("NO PLAYLIST FOUND"), "", nullptr, nullptr);
			else
			{
				char count[64];
				snprintf(count, sizeof(count), ngettext("%i PLAYLIST", "%i PLAYLISTS", (int)content.playlists.size()), (int)content.playlists.size());
				auto playlists = content.playlists;
				addWithDescription(_("ALL PLAYLISTS"), count, nullptr, [this, playlists] { showPlaylists(playlists); });
			}

			addStartupPlaylist(mWindow, this, mService, content.playlists);
		}

		addGroup(_("SETTINGS"));

		if (MusicService::getSelected() != mService)
		{
			addEntry(Utils::String::format(_("USE %s FOR THE FRONTEND MUSIC").c_str(), Utils::String::toUpper(mService->getName()).c_str()), false, [this]
			{
				Window* win = mWindow;
				MusicService* svc = mService;

				Settings::getInstance()->setString("audio.source", svc->getId());
				Settings::getInstance()->saveFile();
				AudioManager::getInstance()->changeSource();

				delete this;
				GuiMusicPlayer::show(win, svc);
			});
		}

		addEntry(Utils::String::format(_("%s SETTINGS").c_str(), Utils::String::toUpper(mService->getName()).c_str()), true, [this] { GuiMenu::openMusicServiceSettings(mWindow, mService); });
	}

	updateNowPlaying(true);
}

// The service is the frontend music : ES keeps track of its pauses, go through the audio manager
bool GuiMusicPlayer::isSource()
{
	return mService == nullptr || MusicService::getSelected() == mService;
}

void GuiMusicPlayer::togglePause()
{
	if (isSource())
		NowPlaying::togglePause();
	else if (mService->isPlaying())
		mService->pause();
	else if (mService->getTrackTitle().empty())
		mService->play(Settings::getInstance()->getString("audio." + mService->getId() + ".playlist"));
	else
		mService->resume();
}

void GuiMusicPlayer::next()
{
	if (isSource())
		NowPlaying::next();
	else
		mService->next();
}

void GuiMusicPlayer::previous()
{
	if (isSource())
		NowPlaying::previous();
	else
		mService->previous();
}

static std::string playlistDescription(const MusicPlaylist& playlist)
{
	std::string description = playlist.owner;
	if (playlist.length > 0)
	{
		char buf[64];
		snprintf(buf, sizeof(buf), ngettext("%i TRACK", "%i TRACKS", playlist.length), playlist.length);
		description = description.empty() ? buf : description + " - " + buf;
	}

	return description;
}

// The playlist covers have a folder of their own : the service empties its covers folder at each track
static std::string playlistCoverPath(const std::string& url)
{
	if (url.empty())
		return "";

	std::string ext = Utils::String::toLower(Utils::FileSystem::getExtension(url.substr(0, url.find('?'))));
	if (ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".gif")
		ext = ".jpg";

	return Utils::FileSystem::getTempPath() + "/musicservice-playlists/" + std::to_string(std::hash<std::string>()(url)) + ext;
}

// The covers not downloaded yet, all at once : they stay until the next reboot, so only the first opening waits
static void downloadPlaylistCovers(const std::vector<MusicPlaylist>& playlists)
{
	Utils::FileSystem::createDirectory(Utils::FileSystem::getTempPath() + "/musicservice-playlists");

	std::vector<std::unique_ptr<HttpReq>> requests;
	for (const auto& playlist : playlists)
	{
		std::string path = playlistCoverPath(playlist.imageUrl);
		if (!path.empty() && !Utils::FileSystem::exists(path, false))
			requests.push_back(std::unique_ptr<HttpReq>(new HttpReq(playlist.imageUrl, path)));
	}

	for (auto& request : requests)
		request->wait();
}

void GuiMusicPlayer::showPlaylists(const std::vector<MusicPlaylist>& playlists)
{
	GuiMusicPlayer* player = this;
	mWindow->pushGui(new GuiLoading<bool>(mWindow, _("PLEASE WAIT"),
		[playlists](auto gui) { downloadPlaylistCovers(playlists); return true; },
		[player, playlists](bool) { player->showPlaylistList(playlists); }));
}

// The playlists in a list of their own, with their covers : the one picked plays now, the startup one stays as it is
void GuiMusicPlayer::showPlaylistList(const std::vector<MusicPlaylist>& playlists)
{
	auto theme = ThemeData::getMenuTheme();
	auto list = new GuiSettings(mWindow, _("PLAYLISTS"));
	float coverSize = (theme->Text.font->getHeight() + theme->TextSmall.font->getHeight()) * 1.6f;

	std::string startup = Settings::getInstance()->getString("audio." + mService->getId() + ".playlist");
	auto status = mService->getStatus();
	std::string playing = status.trackId.empty() ? "" : status.contextUri;
	std::string cursor = playing.empty() ? startup : playing;

	for (auto playlist : playlists)
	{
		std::string description = playlistDescription(playlist);
		if (playlist.id == startup)
			description = _("PLAYS AT STARTUP") + (description.empty() ? "" : " - " + description);
		if (playlist.id == playing)
			description = _("NOW PLAYING") + (description.empty() ? "" : " - " + description);

		ComponentListRow row;

		// The cover, or its room when there's none : the names stay aligned
		std::string cover = playlistCoverPath(playlist.imageUrl);
		if (!cover.empty() && Utils::FileSystem::exists(cover, false))
		{
			// Spotify's covers are square : a fixed size, known before the image loads
			auto image = std::make_shared<ImageComponent>(mWindow);
			image->setImage(cover);
			image->setResize(coverSize, coverSize);
			row.addElement(image, false);
		}
		else
		{
			auto room = std::make_shared<GuiComponent>(mWindow);
			room->setSize(coverSize, coverSize);
			row.addElement(room, false);
		}

		auto spacer = std::make_shared<GuiComponent>(mWindow);
		spacer->setSize(coverSize / 4.0f, 0);
		row.addElement(spacer, false);

		row.addElement(std::make_shared<MultiLineMenuEntry>(mWindow, Utils::String::toUpper(playlist.name), description), true);

		GuiMusicPlayer* player = this;
		row.makeAcceptInputHandler([player, list, playlist]
		{
			// The row goes with the list : copy what's needed before deleting it
			GuiMusicPlayer* p = player;
			GuiSettings* l = list;
			MusicPlaylist picked = playlist;
			delete l;
			p->playPlaylist(picked);
		});

		list->getMenu().addRow(row, playlist.id == cursor);
	}

	mWindow->pushGui(list);
}

// The startup playlist : what plays when the service starts (at boot), whatever was picked since
std::shared_ptr<OptionListComponent<std::string>> GuiMusicPlayer::addStartupPlaylist(Window* window, GuiSettings* gui, MusicService* service, const std::vector<MusicPlaylist>& playlists)
{
	std::string setting = "audio." + service->getId() + ".playlist";
	std::string startup = Settings::getInstance()->getString(setting);

	std::vector<std::pair<std::string, std::string>> values = { { _("NONE"), "" } };
	bool found = startup.empty();
	for (auto playlist : playlists)
	{
		values.push_back(std::make_pair(playlist.name, playlist.id));
		found = found || playlist.id == startup;
	}

	// Not in the list (it didn't load, or the playlist went) : keep it as it is
	if (!found)
		values.push_back(std::make_pair(_("SAVED PLAYLIST"), startup));

	// Saved as soon as it changes, and never played from here
	auto list = std::make_shared<OptionListComponent<std::string>>(window, _("PLAYLIST AT STARTUP"), false);
	list->addRange(values, startup);
	gui->addWithDescription(_("PLAYLIST AT STARTUP"), _("PLAYS WHEN BATOCERA STARTS"), list);
	list->setSelectedChangedCallback([setting](const std::string& id)
	{
		if (Settings::getInstance()->getString(setting) == id)
			return;

		Settings::getInstance()->setString(setting, id);
		Settings::getInstance()->saveFile();
	});

	return list;
}

// Plays now only : the audio manager plays the startup playlist (audio.<service>.playlist) when the service starts
void GuiMusicPlayer::playPlaylist(const MusicPlaylist& playlist)
{
	if (MusicService::getSelected() != mService && Settings::BackgroundMusic())
	{
		Settings::getInstance()->setString("audio.source", mService->getId());
		Settings::getInstance()->saveFile();
		AudioManager::getInstance()->changeSource();

		// After the startup playlist the source change may queue
		mService->play(playlist.id);
	}
	else
	{
		// The playlist already on carries on instead of starting over
		auto status = mService->getStatus();
		if (status.contextUri != playlist.id || status.trackId.empty())
			mService->play(playlist.id);
		else if (!status.playing)
			mService->resume();
	}

	Window* window = mWindow;
	std::string name = playlist.name;
	delete this;

	window->displayNotificationMessage(_("PLAYING") + " " + Utils::String::toUpper(name));
}

void GuiMusicPlayer::updateNowPlaying(bool force)
{
	std::string title, artist, context, cover;
	bool playing = false, paused = false;

	if (mService != nullptr && !isSource())
	{
		auto status = mService->getStatus();
		title = status.trackName;
		artist = status.trackArtist;
		context = status.context;
		playing = status.playing;
		paused = status.paused;
		cover = mService->getCoverPath();
	}
	else
	{
		auto music = NowPlaying::get();
		title = music.title;
		artist = music.artist;
		context = music.context;
		playing = music.playing;
		paused = music.paused;
		cover = music.cover;
	}

	std::string signature = title + "|" + artist + "|" + context + "|" + cover + "|" + (playing ? "1" : "0") + (paused ? "1" : "0");
	if (!force && signature == mSignature)
		return;

	mSignature = signature;
	mControls->setPlaying(playing);

	if (title.empty())
	{
		std::string hint = mService == nullptr ? "" : mService->isLinked() ? _("PICK A PLAYLIST BELOW") : _("LINK YOUR ACCOUNT BELOW");
		mNowPlaying->set(_("NOTHING IS PLAYING"), hint, "", cover);
	}
	else
		mNowPlaying->set((paused ? _("PAUSED") + " : " : "") + title, artist, context, cover);
}

void GuiMusicPlayer::update(int deltaTime)
{
	GuiSettings::update(deltaTime);

	mCheckTime += deltaTime;
	if (mCheckTime >= 500)
	{
		mCheckTime = 0;
		updateNowPlaying();
	}
}

bool GuiMusicPlayer::input(InputConfig* config, Input input)
{
	// Either top or left face button : their names follow the SNES layout, not the pad's labels
	if (input.value != 0 && (config->isMappedTo("y", input) || config->isMappedTo("x", input)))
	{
		togglePause();
		return true;
	}

	if (input.value != 0 && config->isMappedTo("pageup", input))
	{
		previous();
		return true;
	}

	if (input.value != 0 && config->isMappedTo("pagedown", input))
	{
		next();
		return true;
	}

	return GuiSettings::input(config, input);
}

std::vector<HelpPrompt> GuiMusicPlayer::getHelpPrompts()
{
	auto prompts = GuiSettings::getHelpPrompts();
	prompts.push_back(HelpPrompt("y", _("PLAY") + std::string("/") + _("PAUSE")));
	prompts.push_back(HelpPrompt("lr", _("PREVIOUS") + std::string("/") + _("NEXT")));
	return prompts;
}
