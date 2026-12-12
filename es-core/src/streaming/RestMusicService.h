#pragma once
#ifndef ES_CORE_STREAMING_REST_MUSIC_SERVICE_H
#define ES_CORE_STREAMING_REST_MUSIC_SERVICE_H

#include "streaming/MusicService.h"

// A batocera service serving a local REST API on 127.0.0.1, the subset of go-librespot's that ES needs :
// /status, /auth/code, /library/playlists and /player/{play,pause,resume,next,prev,volume},
// plus /player/queue and /player/skipto for the control center.
// batocera-musicd (radio, plex) serves it, and services/spotify's bridge to Spotify Soloist (spotify),
// which answers like go-librespot : its queue lists next_tracks instead of items and it skips with
// /player/next {uri} instead of /player/skipto.
class RestMusicService : public MusicService
{
public:
	RestMusicService(const std::string& id, const std::string& name, int port, LoginType loginType = LoginType::CODE, bool ownVolume = false);

	std::string getId() const override { return mId; }
	std::string getName() const override { return mName; }
	LoginType getLoginType() const override { return mLoginType; }
	bool hasOwnVolume() const override { return mOwnVolume; }

	bool getPairing(Pairing& pairing) override;
	bool setPairingFields(const std::vector<std::pair<std::string, std::string>>& values) override;
	std::vector<MusicPlaylist> getPlaylists() override;
	std::vector<MusicTrack> getQueue(int count) override;
	void logout() override;

protected:
	bool pollStatus(Status& status) override;
	bool runCommand(const Command& command) override;

private:
	bool request(const std::string& path, const std::string& body, std::string& content);

	// The uris of the last getQueue(), when the daemon gives them : skipTo() goes by uri then
	std::mutex mQueueMutex;
	std::vector<std::string> mQueueUris;

	std::string mId;
	std::string mName;
	std::string mUrl;
	LoginType mLoginType;
	bool mOwnVolume;
};

#endif
