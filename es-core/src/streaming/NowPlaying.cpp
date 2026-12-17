#include "streaming/NowPlaying.h"
#include "streaming/MusicService.h"

#include "AudioManager.h"
#include "Settings.h"

bool NowPlaying::focused = false;
bool NowPlaying::barShown = false;
bool NowPlaying::barInTheme = false;

NowPlaying NowPlaying::get()
{
	NowPlaying ret;

	auto selected = MusicService::getSelected();
	ret.linked = selected == nullptr || selected->getLoginType() == MusicService::LoginType::NONE || selected->isLinked();

	auto info = AudioManager::getInstance()->getMusicInfo();
	ret.service = info.source;
	ret.serviceName = info.sourceName;
	ret.title = info.title;
	ret.artist = info.artist;
	ret.album = info.album;
	ret.context = info.context;
	ret.playing = info.playing;
	ret.paused = info.paused;
	ret.live = info.live;
	ret.position = info.position;
	ret.duration = info.duration;
	ret.active = !info.title.empty();

	// The services give a url : the image components need the copy the worker downloaded
	if (info.source.empty())
		ret.cover = info.cover;
	else if (auto service = MusicService::get(info.source))
		ret.cover = service->getCoverPath();

	return ret;
}

std::string NowPlaying::signature() const
{
	return service + "|" + title + "|" + artist + "|" + album + "|" + context + "|" + cover + "|" +
		(playing ? "1" : "0") + (paused ? "1" : "0") + (linked ? "1" : "0") + (focused ? "1" : "0") + "|" +
		std::to_string(position) + "|" + std::to_string(duration);
}

MusicService* NowPlaying::getMusicScreenService()
{
	auto selected = MusicService::getSelected();
	if (selected != nullptr && selected->isInstalled())
		return selected;

	auto available = MusicService::getAvailable();
	for (auto service : available)
		if (service->getId() == "spotify")
			return service;

	return available.empty() ? nullptr : available[0];
}

// The service the bar shows, when ES itself doesn't stream it (the music is off in ES, or it plays from a phone)
static MusicService* shownService()
{
	auto info = AudioManager::getInstance()->getMusicInfo();
	if (info.source.empty() || AudioManager::getInstance()->isStreaming())
		return nullptr;

	return MusicService::get(info.source);
}

void NowPlaying::togglePause()
{
	auto service = shownService();
	if (service == nullptr)
	{
		AudioManager::getInstance()->togglePause();
		return;
	}

	if (service->isPlaying())
		service->pause();
	else if (service->getTrackTitle().empty())
		service->play(Settings::getInstance()->getString("audio." + service->getId() + ".playlist"));
	else
		service->resume();
}

void NowPlaying::next()
{
	if (auto service = shownService())
		service->next();
	else
		AudioManager::getInstance()->nextSong();
}

void NowPlaying::previous()
{
	if (auto service = shownService())
		service->previous();
	else
		AudioManager::getInstance()->previousSong();
}
