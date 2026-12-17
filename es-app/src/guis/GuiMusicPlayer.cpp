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
#include "utils/TimeUtil.h"
#include "ThemeData.h"
#include "views/ViewController.h"
#include "ImageIO.h"
#include "BindingManager.h"
#include "SystemData.h"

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
	const int segments = 180;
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
	const int segments = 180;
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
	// mainSize : the play button's diameter, 0 to size the buttons from the menu text
	MusicControlsRow(Window* window, const std::function<void()>& previous, const std::function<void()>& togglePause, const std::function<void()>& next, float mainSize = 0)
		: GuiComponent(window), mSelected(1), mFocused(false), mPlaying(false)
	{
		auto theme = ThemeData::getMenuTheme();
		mColor = theme->Text.color;

		float textHeight = theme->Text.font->getHeight();
		mMainSize = Math::round(mainSize > 0 ? mainSize : textHeight * 1.9f);
		mSideSize = Math::round(mMainSize * 0.74f);
		mEdge = Math::max(1.0f, Math::round(Renderer::getScreenHeight() / 720.0f * 1.5f));

		auto mainFont = Font::get((int)(mMainSize * 0.38f), theme->Text.font->getPath());
		auto sideFont = Font::get((int)(mSideSize * 0.40f), theme->Text.font->getPath());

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
			image->setKeepColors(true);	// the list tints its icons with the row's text colour : a cover keeps its own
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

/////////////////////////////////////////////////////////////////////////////////////////////
// GuiAlbumArt

#define ART_TOP 0.10f			// the cover's top, a share of the screen height
#define ART_SIZE 0.50f			// the cover's side, a share of the screen height
#define ICON_NOTE "\xEF\x80\x81"	// FontAwesome music note, U+F001

void GuiAlbumArt::show(Window* window)
{
	window->pushGui(new GuiAlbumArt(window));
}

GuiAlbumArt::GuiAlbumArt(Window* window) : GuiComponent(window), mCheckTime(0), mClockTime(0), mHasBackground(false)
{
	float sw = Renderer::getScreenWidth();
	float sh = Renderer::getScreenHeight();
	setSize(sw, sh);

	auto menuTheme = ThemeData::getMenuTheme();
	std::string fontPath = menuTheme->Text.font->getPath();

	// The theme's own backdrop : a blurred, tinted copy of its home screen background.
	// <image name="albumartBackground"> in the system view, not an extra so the system view doesn't draw it
	mBackground = std::make_shared<ImageComponent>(window, true);
	auto system = ViewController::get()->getState().getSystem();
	if (system == nullptr && SystemData::sSystemVector.size() > 0)
		system = SystemData::sSystemVector[0];

	if (system != nullptr && system->getTheme() != nullptr)
	{
		auto theme = system->getTheme();
		if (theme->getElement("system", "albumartBackground", "image") != nullptr)
		{
			mBackground->setOrigin(0, 0);
			mBackground->setPosition(0, 0);
			mBackground->setResize(sw, sh);
			mBackground->applyTheme(theme, "system", "albumartBackground", ThemeFlags::ALL);
			// e.g. a path that follows the time of day : bindings are only resolved on theme extras
			mBackground->setExtraType(ExtraType::EXTRA);
			BindingManager::updateBindings(mBackground.get(), system);
			mHasBackground = !mBackground->getImagePath().empty();
		}
	}

	float coverSize = Math::round(sh * ART_SIZE);
	mCoverBox = Vector4f(Math::round((sw - coverSize) / 2.0f), Math::round(sh * ART_TOP), coverSize, coverSize);

	mCover = std::make_shared<ImageComponent>(window, true);
	mCover->setOrigin(0.5f, 0.5f);
	mCover->setPosition(mCoverBox.x() + coverSize / 2.0f, mCoverBox.y() + coverSize / 2.0f);
	mCover->setRoundCorners(0.035f);

	mNote = std::make_shared<TextComponent>(window, ICON_NOTE, Font::get((int)(coverSize * 0.28f), fontPath), 0xFFFFFFA0, ALIGN_CENTER);
	mNote->setVerticalAlignment(ALIGN_CENTER);
	mNote->setPosition(mCoverBox.x(), mCoverBox.y());
	mNote->setSize(coverSize, coverSize);

	float textWidth = Math::min(sw * 0.8f, coverSize * 1.6f);
	float y = mCoverBox.y() + coverSize + sh * 0.035f;

	auto titleFont = Font::get((int)(sh * 0.040f), fontPath);
	auto artistFont = Font::get((int)(sh * 0.027f), fontPath);
	auto timeFont = Font::get((int)(sh * 0.019f), fontPath);

	mTitle = std::make_shared<TextComponent>(window, "", titleFont, 0xFFFFFFFF, ALIGN_CENTER);
	mTitle->setPosition((sw - textWidth) / 2.0f, y);
	mTitle->setSize(textWidth, titleFont->getHeight());
	mTitle->setAutoScroll(true);
	y += titleFont->getHeight();

	mArtist = std::make_shared<TextComponent>(window, "", artistFont, 0xFFFFFFB8, ALIGN_CENTER);
	mArtist->setPosition((sw - textWidth) / 2.0f, y);
	mArtist->setSize(textWidth, artistFont->getHeight());
	mArtist->setAutoScroll(true);
	y += artistFont->getHeight() + sh * 0.02f;

	// progress : a thin track as wide as the cover, the times under its ends
	mProgressBox = Vector4f(mCoverBox.x(), Math::round(y), coverSize, Math::max(2.0f, Math::round(sh * 0.004f)));
	y += mProgressBox.w() + sh * 0.008f;

	mPosition = std::make_shared<TextComponent>(window, "", timeFont, 0xFFFFFF90, ALIGN_LEFT);
	mPosition->setPosition(mCoverBox.x(), y);
	mPosition->setSize(coverSize / 2.0f, timeFont->getHeight());

	mDuration = std::make_shared<TextComponent>(window, "", timeFont, 0xFFFFFF90, ALIGN_RIGHT);
	mDuration->setPosition(mCoverBox.x() + coverSize / 2.0f, y);
	mDuration->setSize(coverSize / 2.0f, timeFont->getHeight());
	y += timeFont->getHeight() * 0.8f;

	mControls = std::make_shared<MusicControlsRow>(window, [] { NowPlaying::previous(); }, [] { NowPlaying::togglePause(); }, [] { NowPlaying::next(); }, sh * 0.105f);
	mControls->setColor(0xFFFFFFFF);
	mControls->setPosition(Math::round((sw - mControls->getSize().x()) / 2.0f), Math::round(y));
	mControls->onFocusGained();

	// the time, centred at the top : it replaces the window's corner clock on this screen
	auto clockFont = Font::get((int)(sh * 0.030f), fontPath);
	mClock = std::make_shared<TextComponent>(window, "", clockFont, 0xFFFFFFD0, ALIGN_CENTER);
	mClock->setPosition(0, Math::round(sh * 0.028f));
	mClock->setSize(sw, clockFont->getHeight());

	// centre the whole stack vertically : as much room above the clock's digits as below the play button
	float top = mClock->getPosition().y() + clockFont->getHeight() * 0.18f;
	float bottom = mControls->getPosition().y() + mControls->getSize().y() / 2.0f + sh * 0.105f / 2.0f;
	float shift = Math::round((sh - (bottom - top)) / 2.0f - top - sh * 0.005f);	// the last term: measured, the glow under the buttons counts as room

	for (auto comp : std::vector<GuiComponent*> { mClock.get(), mCover.get(), mNote.get(), mTitle.get(), mArtist.get(), mPosition.get(), mDuration.get(), mControls.get() })
		comp->setPosition(comp->getPosition().x(), comp->getPosition().y() + shift);

	mCoverBox = Vector4f(mCoverBox.x(), mCoverBox.y() + shift, mCoverBox.z(), mCoverBox.w());
	mProgressBox = Vector4f(mProgressBox.x(), mProgressBox.y() + shift, mProgressBox.z(), mProgressBox.w());

	updateInfo(true);
	updateClock();
}

void GuiAlbumArt::updateClock()
{
	if (!Settings::DrawClock())
	{
		mClock->setText("");
		return;
	}

	time_t now = time(0);
	mClock->setText(Utils::Time::timeToString(now, Settings::ClockMode12() ? "%I:%M %p" : "%H:%M"));
}

static std::string formatTime(int seconds)
{
	if (seconds < 0)
		seconds = 0;

	char buf[32];
	snprintf(buf, sizeof(buf), "%d:%02d", seconds / 60, seconds % 60);
	return buf;
}

void GuiAlbumArt::updateInfo(bool force)
{
	NowPlaying music = NowPlaying::get();

	std::string signature = music.signature();
	if (!force && signature == mSignature)
		return;

	mSignature = signature;
	mMusic = music;

	mControls->setPlaying(music.active && music.playing);

	if (music.active)
	{
		mTitle->setText(music.title);
		mArtist->setText(music.album.empty() || music.album == music.title ? music.artist : music.artist.empty() ? music.album : music.artist + "  ·  " + music.album);
	}
	else
	{
		// sentence case, like the glass menus
		std::string idle = Utils::String::toLower(_("NOTHING IS PLAYING"));
		if (!idle.empty())
			idle[0] = toupper(idle[0]);
		mTitle->setText(idle);
		mArtist->setText("");
	}

	bool timed = music.active && !music.live && music.duration > 0;
	mPosition->setText(timed ? formatTime(music.position) : "");
	mDuration->setText(timed ? formatTime(music.duration) : "");

	if (music.cover != mCoverPath)
	{
		mCoverPath = music.cover;
		if (mCoverPath.empty() || !Utils::FileSystem::exists(mCoverPath))
			mCover->setImage("");
		else
		{
			mCover->setImage(mCoverPath, false, MaxSizeInfo(mCoverBox.z(), mCoverBox.w()));
			mCover->setMaxSize(mCoverBox.z(), mCoverBox.w());
		}
	}
}

void GuiAlbumArt::update(int deltaTime)
{
	GuiComponent::update(deltaTime);

	mControls->update(deltaTime);
	mTitle->update(deltaTime);
	mArtist->update(deltaTime);

	mCheckTime += deltaTime;
	if (mCheckTime >= 250)
	{
		mCheckTime = 0;
		updateInfo();
	}

	mClockTime += deltaTime;
	if (mClockTime >= 1000)
	{
		mClockTime = 0;
		updateClock();
	}
}

bool GuiAlbumArt::input(InputConfig* config, Input input)
{
	if (input.value != 0 && (config->isMappedTo(BUTTON_BACK, input) || config->isMappedTo("start", input)))
	{
		delete this;
		return true;
	}

	// Either top or left face button : their names follow the SNES layout, not the pad's labels
	if (input.value != 0 && (config->isMappedTo("y", input) || config->isMappedTo("x", input)))
	{
		NowPlaying::togglePause();
		return true;
	}

	if (input.value != 0 && config->isMappedTo("pageup", input))
	{
		NowPlaying::previous();
		return true;
	}

	if (input.value != 0 && config->isMappedTo("pagedown", input))
	{
		NowPlaying::next();
		return true;
	}

	if (mControls->input(config, input))
		return true;

	// nothing below this screen takes the input
	return true;
}

void GuiAlbumArt::render(const Transform4x4f& parentTrans)
{
	Transform4x4f trans = parentTrans * getTransform();
	Renderer::setMatrix(trans);

	if (mHasBackground)
		mBackground->render(trans);
	else
	{
		// no backdrop in the theme : darken what's below
		Renderer::setMatrix(trans);
		Renderer::drawRect(0.0f, 0.0f, mSize.x(), mSize.y(), 0x0A0E1CE8, 0x05070FF4);
	}

	Renderer::setMatrix(trans);

	float x = mCoverBox.x(), y = mCoverBox.y(), w = mCoverBox.z(), h = mCoverBox.w();
	float radius = w * 0.035f;

	if (mCover->hasImage())
	{
		mCover->setMaxSize(w, h);
		mCover->render(trans);
	}
	else
	{
		// a glass square with a note
		Renderer::drawRoundRect(x, y, w, h, radius, 0xFFFFFF1C);
		mNote->render(trans);
	}

	mClock->render(trans);
	mTitle->render(trans);
	mArtist->render(trans);

	Renderer::setMatrix(trans);
	Vector4f& p = mProgressBox;
	if (mMusic.active && !mMusic.live && mMusic.duration > 0)
	{
		Renderer::drawRoundRect(p.x(), p.y(), p.z(), p.w(), p.w() / 2.0f, 0xFFFFFF38);
		float done = Math::round(p.z() * mMusic.progress());
		if (done >= p.w())
			Renderer::drawRoundRect(p.x(), p.y(), done, p.w(), p.w() / 2.0f, 0xFFFFFFFF);

		mPosition->render(trans);
		mDuration->render(trans);
	}

	mControls->render(trans);
}

// No footer on this screen : the controls are on screen, back closes it
std::vector<HelpPrompt> GuiAlbumArt::getHelpPrompts()
{
	return std::vector<HelpPrompt>();
}
