#include "guis/GuiMusicPlayer.h"

#include "guis/GuiLoading.h"
#include "guis/GuiMenu.h"
#include "guis/GuiMusicServicePairing.h"
#include "components/ComponentGrid.h"
#include "components/ImageComponent.h"
#include "components/MultiLineMenuEntry.h"
#include "components/TextComponent.h"
#include "math/Misc.h"
#include "renderers/Renderer.h"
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

// Glass drawing for the music buttons : a round button is a frosted disc with a thin edge lit
// from above, colors fade from top to bottom
static unsigned int mixColor(unsigned int a, unsigned int b, float t)
{
	unsigned int ret = 0;
	for (int shift = 0; shift < 32; shift += 8)
	{
		float ca = (float)((a >> shift) & 0xFF);
		float cb = (float)((b >> shift) & 0xFF);
		ret |= ((unsigned int)Math::clamp(ca + (cb - ca) * t, 0.0f, 255.0f)) << shift;
	}
	return ret;
}

static unsigned int withAlpha(unsigned int color, float alpha)
{
	return (color & 0xFFFFFF00) | (unsigned int)Math::clamp(alpha * (color & 0xFF), 0.0f, 255.0f);
}

static void drawGlassDisc(float cx, float cy, float radius, unsigned int top, unsigned int bottom)
{
	const int segments = 72;
	std::vector<Renderer::Vertex> v(segments + 2);
	v[0] = Renderer::Vertex(Vector2f(cx, cy), Vector2f::Zero(), Renderer::convertColor(mixColor(top, bottom, 0.5f)));
	for (int i = 0; i <= segments; i++)
	{
		float a = (float)(ES_PI * 2.0 * i / segments);
		v[i + 1] = Renderer::Vertex(Vector2f(cx + cosf(a) * radius, cy + sinf(a) * radius), Vector2f::Zero(), Renderer::convertColor(mixColor(top, bottom, (sinf(a) + 1.0f) / 2.0f)));
	}

	Renderer::bindTexture(0);
	Renderer::drawTriangleFan(v.data(), v.size());
}

// A ring between two radii, colors given for its inner and outer edge
static void drawGlassRing(float cx, float cy, float r0, float r1, unsigned int top0, unsigned int bottom0, unsigned int top1, unsigned int bottom1)
{
	const int segments = 72;
	std::vector<Renderer::Vertex> v((segments + 1) * 2);
	for (int i = 0; i <= segments; i++)
	{
		float a = (float)(ES_PI * 2.0 * i / segments);
		float t = (sinf(a) + 1.0f) / 2.0f;
		v[i * 2] = Renderer::Vertex(Vector2f(cx + cosf(a) * r0, cy + sinf(a) * r0), Vector2f::Zero(), Renderer::convertColor(mixColor(top0, bottom0, t)));
		v[i * 2 + 1] = Renderer::Vertex(Vector2f(cx + cosf(a) * r1, cy + sinf(a) * r1), Vector2f::Zero(), Renderer::convertColor(mixColor(top1, bottom1, t)));
	}

	Renderer::bindTexture(0);
	Renderer::drawTriangleStrips(v.data(), v.size());
}

// Previous, play/pause and next as round glass buttons, play/pause the larger one.
// The picked button shows the focus : it gets brighter, grows a little and glows.
// The icons are FontAwesome glyphs, a fallback font ES ships.
class MusicControlsRow : public GuiComponent
{
public:
	MusicControlsRow(Window* window, const std::function<void()>& previous, const std::function<void()>& togglePause, const std::function<void()>& next)
		: GuiComponent(window), mSelected(1), mFocused(false), mPlaying(false)
	{
		auto theme = ThemeData::getMenuTheme();
		mColor = theme->Text.color;

		float textHeight = theme->Text.font->getHeight();
		mMainSize = Math::round(textHeight * 1.9f);
		mSideSize = Math::round(mMainSize * 0.74f);
		mEdge = Math::max(1.0f, Math::round(Renderer::getScreenHeight() / 720.0f * 1.5f));

		auto mainFont = Font::get((int)(mMainSize * 0.34f), theme->Text.font->getPath());
		auto sideFont = Font::get((int)(mSideSize * 0.36f), theme->Text.font->getPath());

		const char* glyphs[] = { ICON_PREVIOUS, ICON_PLAY, ICON_NEXT };
		for (int i = 0; i < 3; i++)
		{
			mIcons[i] = std::make_shared<TextComponent>(window, glyphs[i], i == 1 ? mainFont : sideFont, mColor, ALIGN_CENTER);
			mFocus[i] = 0.0f;
		}

		mActions[0] = previous;
		mActions[1] = togglePause;
		mActions[2] = next;

		setSize(getNeededWidth(), Math::round(mMainSize * 1.34f));
	}

	// the three buttons, the gaps, and room for the glow on both sides
	float getNeededWidth() const { return mSideSize * 2.0f + mMainSize * (1.0f + GAP * 2.0f + 0.5f); }

	void setPlaying(bool playing)
	{
		if (playing == mPlaying)
			return;

		mPlaying = playing;
		mIcons[1]->setText(playing ? ICON_PAUSE : ICON_PLAY);
		layoutIcons();
	}

	void onSizeChanged() override
	{
		float gap = mMainSize * GAP;
		float cy = mSize.y() / 2.0f;

		mCenters[1] = Vector2f(mSize.x() / 2.0f, cy);
		mCenters[0] = Vector2f(mCenters[1].x() - mMainSize / 2.0f - gap - mSideSize / 2.0f, cy);
		mCenters[2] = Vector2f(mCenters[1].x() + mMainSize / 2.0f + gap + mSideSize / 2.0f, cy);

		layoutIcons();
	}

	// The menu sets the text color : the focused row's, or the others'
	void setColor(unsigned int color) override { mColor = color; }

	void onFocusGained() override { mFocused = true; }
	void onFocusLost() override
	{
		mFocused = false;
		for (int i = 0; i < 3; i++)
			mFocus[i] = 0.0f;
	}

	void update(int deltaTime) override
	{
		GuiComponent::update(deltaTime);

		// ease the picked button in and the others out
		float step = Math::min(1.0f, deltaTime / 90.0f);
		for (int i = 0; i < 3; i++)
		{
			float target = (mFocused && i == mSelected) ? 1.0f : 0.0f;
			mFocus[i] += (target - mFocus[i]) * step;
		}
	}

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

		for (int i = 0; i < 3; i++)
		{
			float f = mFocus[i];
			float scale = 1.0f + 0.08f * f;
			float radius = diameter(i) / 2.0f * scale;
			float cx = mCenters[i].x();
			float cy = mCenters[i].y();

			Renderer::setMatrix(trans);

			// soft glow around the picked button
			if (f > 0.01f)
				drawGlassRing(cx, cy, radius, radius + mMainSize * 0.08f,
					withAlpha(mColor, 0.28f * f), withAlpha(mColor, 0.14f * f), withAlpha(mColor, 0.0f), withAlpha(mColor, 0.0f));

			// frosted body
			drawGlassDisc(cx, cy, radius - mEdge,
				withAlpha(mColor, 0.12f + 0.22f * f), withAlpha(mColor, 0.04f + 0.12f * f));

			// edge lit from above, with a one pixel fade outside so it doesn't look jagged
			unsigned int edgeTop = withAlpha(mColor, 0.42f + 0.43f * f);
			unsigned int edgeBottom = withAlpha(mColor, 0.14f + 0.24f * f);
			drawGlassRing(cx, cy, radius - mEdge, radius, edgeTop, edgeBottom, edgeTop, edgeBottom);
			drawGlassRing(cx, cy, radius, radius + 1.0f, edgeTop, edgeBottom, withAlpha(mColor, 0.0f), withAlpha(mColor, 0.0f));

			// icon, scaled with its button
			Transform4x4f iconTrans = trans;
			iconTrans.translate(Vector3f(cx, cy, 0.0f));
			iconTrans.scale(Vector3f(scale, scale, 1.0f));
			iconTrans.translate(Vector3f(-cx, -cy, 0.0f));

			bool faded = mFocused && i != mSelected;
			mIcons[i]->setColor(faded ? withAlpha(mColor, 0.7f) : mColor);
			mIcons[i]->render(iconTrans);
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
	float diameter(int i) const { return i == 1 ? mMainSize : mSideSize; }

	static constexpr float GAP = 0.55f;

	void layoutIcons()
	{
		for (int i = 0; i < 3; i++)
		{
			float size = diameter(i);
			// the play triangle looks centered a little right of its box
			float nudge = (i == 1 && !mPlaying) ? size * 0.04f : 0.0f;
			mIcons[i]->setPosition(mCenters[i].x() - size / 2.0f + nudge, mCenters[i].y() - size / 2.0f);
			mIcons[i]->setSize(size, size);
		}
	}

	static constexpr const char* ICON_PREVIOUS = "";
	static constexpr const char* ICON_PLAY = "";
	static constexpr const char* ICON_PAUSE = "";
	static constexpr const char* ICON_NEXT = "";

	std::shared_ptr<TextComponent> mIcons[3];
	std::function<void()> mActions[3];
	Vector2f mCenters[3];
	float mFocus[3];
	float mMainSize;
	float mSideSize;
	float mEdge;
	int mSelected;
	bool mFocused;
	bool mPlaying;
	unsigned int mColor;
};

// The first row, a small player : cover, title, artist and playlist, and the music buttons on the right.
// Left and right pick a button, A presses it. The buttons show the focus, so the menu's selector
// is not drawn behind this row.
class MusicNowPlayingRow : public ComponentGrid
{
public:
	MusicNowPlayingRow(Window* window, const std::shared_ptr<MusicControlsRow>& controls) : ComponentGrid(window, Vector2i(4, 5)), mControls(controls)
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
		setEntry(mControls, Vector2i(3, 0), false, true, Vector2i(1, 5));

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
		setColWidthPerc(3, mControls->getNeededWidth() / MENU_WIDTH);

		mCover->setMaxSize(COVER_SIZE, COVER_SIZE);
		setSize(0, height);
	}

	// The cover, the gap and the buttons keep their size whatever the menu's width : themes can make the menus narrower
	void onSizeChanged() override
	{
		if (mSize.x() > COVER_SIZE + COVER_SPACER + mControls->getNeededWidth())
		{
			setColWidthPerc(0, COVER_SIZE / mSize.x(), false);
			setColWidthPerc(1, COVER_SPACER / mSize.x(), false);
			setColWidthPerc(3, mControls->getNeededWidth() / mSize.x(), false);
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
		mControls->setColor(color);
	}

	void onFocusGained() override { mControls->onFocusGained(); }
	void onFocusLost() override { mControls->onFocusLost(); }

private:
	std::shared_ptr<MusicControlsRow> mControls;
	std::shared_ptr<ImageComponent> mCover;
	std::shared_ptr<TextComponent> mTitle;
	std::shared_ptr<TextComponent> mArtist;
	std::shared_ptr<TextComponent> mContext;
	std::string mCoverPath;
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
	mControls = std::make_shared<MusicControlsRow>(mWindow, [this] { previous(); }, [this] { togglePause(); }, [this] { next(); });
	mNowPlaying = std::make_shared<MusicNowPlayingRow>(mWindow, mControls);

	ComponentListRow row;
	row.addElement(mNowPlaying, true);
	row.drawSelector = false;
	auto controls = mControls;
	row.input_handler = [controls](InputConfig* config, Input input) { return controls->input(config, input); };
	addRow(row);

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
		mNowPlaying->set(title, artist, context, cover);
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
