# Spotify service

Plays Spotify through EmulationStation's music. It runs
[go-librespot](https://github.com/devgianlu/go-librespot) as a Spotify Connect
speaker named "Batocera", with its REST API on `127.0.0.1:3678`. ES reads the
track that is playing from it for the now playing bar and the Spotify screen.

A Spotify Premium account is needed.

## Install

1. Copy `spotify` to `/userdata/system/services/spotify` and make it executable
   (`chmod +x`).
2. In ES, open the main menu, then Sound Settings, and pick Spotify as the
   music source. ES enables and starts the service. The first start downloads
   go-librespot `v0.10.8` for the device's architecture, so the device needs
   internet access.
3. ES shows a code. Open the address it gives on a phone or computer, sign in
   to Spotify and enter the code. The account is remembered after that.

To have a playlist start at boot, press up on the system view to reach the
bar, press the confirm button to open the Spotify screen, and pick the
playlist. The pick is saved as the startup playlist.

## Files

| Path | What |
| --- | --- |
| `/userdata/system/spotify/go-librespot` | The daemon, downloaded on the first start |
| `/userdata/system/configs/spotify/config.yml` | Written once, safe to edit |
| `/userdata/system/configs/spotify/state.json` | The stored account |
| `/userdata/system/logs/spotify.log` | The daemon's log |

## Commands

```
batocera-services start spotify
batocera-services stop spotify
/userdata/system/services/spotify unlink   # forget the account, ask for a new code
/userdata/system/services/spotify update   # download go-librespot again
GO_LIBRESPOT_VERSION=v0.10.9 /userdata/system/services/spotify update   # another release
```

If Spotify can't be reached, for example before the network is up at boot,
go-librespot quits. The service starts it again every 10 seconds.
