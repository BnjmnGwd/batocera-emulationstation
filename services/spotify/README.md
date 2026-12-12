# Spotify service

Plays Spotify through EmulationStation's music with
[Spotify Soloist](https://developer.spotify.com/documentation/soloist), Spotify's own
headless Spotify Connect player for Linux. The device shows up in the Spotify app
as a speaker named "Batocera". ES reads the track that is playing for the now
playing bar and the Spotify screen.

`spotify-bridge.py` runs Soloist and gives ES the small REST API of its "spotify"
music service on `127.0.0.1:3678`. It downloads Soloist from Spotify on the first
start, starts it again if it stops, and gets a new build when Spotify expires the
old one (builds last 90 days). Only the Python standard library is used.

A Spotify Premium account is needed. Soloist has builds for x86_64, arm64 and
arm32 Linux.

> Open-source Spotify players such as go-librespot no longer work for many
> accounts: Spotify refuses to unlock their tracks ("failed retrieving aes key
> with code 1"). Soloist is Spotify's own player, so it isn't affected.

## Install

1. Copy `spotify` to `/userdata/system/services/spotify` and make it executable
   (`chmod +x`).
2. Copy `spotify-bridge.py` to `/userdata/system/spotify/spotify-bridge.py`.
3. Create a Soloist API key at
   [developer.spotify.com/dashboard/soloist](https://developer.spotify.com/dashboard/soloist).
   Keep it private. Put it in `/userdata/system/configs/spotify/spotify.conf`:
   ```
   SOLOIST_API_KEY=<your key>
   ```
   You can also type it in ES when it asks for it.
4. In ES, open the main menu, then Sound settings, then Music source, and pick
   Spotify. ES starts the service. The first start downloads Soloist, so the
   device needs internet access.
5. ES asks you to open Spotify on your phone, tap the speaker icon and pick
   Batocera. Do that once: Soloist remembers the account.

## Volume

Set the volume in the Spotify app, or with the system volume. ES's music volume
setting doesn't change it. ES only lowers it to a fifth while a video with sound
plays (if "Lower music when playing video" is on), and to the in-game volume
share during games when the music keeps playing in games. Then it puts it back.

## Playlists

Soloist can't list your playlists. Without the next step, the Spotify screen
lists the playlists this device has played, for example ones you started from
the Spotify app.

To list all your playlists, sign in once with Spotify's Web API:

1. At [developer.spotify.com/dashboard](https://developer.spotify.com/dashboard),
   create an app with **Web API** ticked and the redirect URI
   `http://127.0.0.1:8898/callback`. Note its Client ID.
2. From a computer, connect to the device with the sign-in port forwarded:
   ```
   ssh -L 8898:127.0.0.1:8898 root@batocera.local
   ```
3. Run:
   ```
   /userdata/system/services/spotify link --client-id <Client ID>
   ```
4. Open the address it prints in a browser on that computer, and allow access.

The service keeps the sign-in and only asks for read access to your playlists.

To play a playlist, press up on the system view to reach the bar, press the
confirm button to open the Spotify screen, then open All playlists and pick one.
It plays straight away but doesn't change what plays at boot.

To choose what plays at boot, set Playlist at startup on the same screen (or in
the Spotify settings). After a reboot, that playlist plays again whatever you
picked since.

## Files

| Path | What |
| --- | --- |
| `/userdata/system/spotify/soloist` | Spotify's player, downloaded from Spotify |
| `/userdata/system/configs/spotify/spotify.conf` | `SOLOIST_API_KEY`, `DEVICE_NAME` (default Batocera), `WEBAPI_CLIENT_ID` |
| `/userdata/system/configs/spotify/soloist/` | The Spotify Connect session |
| `/userdata/system/configs/spotify/webapi.json` | The playlists sign-in |
| `/userdata/system/cache/spotify/` | Playback cache, 300 MB at most |
| `/userdata/system/logs/spotify.log` | The service's log |

## Commands

```
batocera-services start spotify
batocera-services stop spotify
/userdata/system/services/spotify info     # what the service sees
/userdata/system/services/spotify unlink   # forget the account and the playlists sign-in
/userdata/system/services/spotify update   # download Soloist again
```

The API key goes on Soloist's command line, so other programs on the device can
read it in the process list.
