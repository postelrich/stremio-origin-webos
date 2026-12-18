# XMLTV Live TV on LG webOS

Origin XMLTV shows channels from an XMLTV guide in **Home → Live TV → All channels → XMLTV Guide**. When you tune in, the TV asks AIOStreams for the scheduled programme, starts at the elapsed position and switches sources as the guide advances. The guide server supplies metadata. The TV connects directly to the chosen video source.

## Install and configure

1. In [Device Manager for webOS](https://github.com/webosbrew/dev-manager-desktop), connect to your rooted TV and use **Apps → Install** to install `dist/tv.stremioorigin.xmltv_1.2.3_arm.ipk`. Its separate app ID leaves your other Origin installations available.
2. Open **Origin XMLTV**, sign in to Stremio, and enable AIOStreams in that profile. Prefer cached sources for faster channel changes.
3. Open **Settings → Playback → XMLTV guide URL**. Enter the full HTTP or HTTPS guide address using the LG keyboard, then select **Done**. The dialog also has a **Done** button if the LG keyboard closes by itself. To remove it, clear the field and select **Done**.
4. Open **Home → Live TV → All channels → XMLTV Guide**. Select a channel to tune in.

## Browse the schedule

From **All channels**, press **Blue** or select **Programme guide**. The timeline starts around the current time. Use **Up/Down** to select a channel and **Left/Right** to browse its programmes. Use **CH +/−** to move between available days and **Green** to jump to now. **OK** tunes into the channel at its current live position. **Back** returns to the channel list.

The timeline sorts numbered channels in ascending order and marks programmes by category. Press **Red** or move up from the first row and select **All categories** to open the filter. A category shows channels with a matching programme in the displayed time window. The selected listing shows its description, airtime, episode number and rating when available, with show artwork as a fallback for missing episode art.

With the Tunarr XMLTV proxy, the guide uses the proxy's Movies and Kids groups. With other feeds, it reads the standard XMLTV programme categories.

Origin keeps up to one day of recent listings and two days of upcoming listings. Scheduled entries can appear in the guide before an IMDb match is available.

The guide can be plain XML or gzip-compressed XML. Programme entries need start and stop times, and a movie or series IMDb ID. Series entries also need season and episode numbers. A guide can provide, for example:

```xml
<url system="imdb">https://www.imdb.com/title/tt0096697/</url>
<episode-num system="onscreen">S05E01</episode-num>
```

Episodes need the **series** IMDb ID. Programmes without a usable ID show a waiting screen. Origin looks up sources for the next consecutive programme up to 45 seconds before the cutover and opens the chosen stream when its slot starts. Slow lookups or video startup can still cause a pause. Releases with a different edit can land at a slightly different scene.

## Rebuild

Use [the webOS Homebrew ARM SDK](https://www.webosbrew.org/develop/guides/env-setup/), Zig and `ares-package`. Point `SDK` at the ARM sysroot and `ZIG` at the compiler executable.

```sh
APPID=tv.stremioorigin.xmltv TITLE="Origin XMLTV" tools/package.sh
```

The guide URL is saved on the TV. Run `tests/xmltv/run.sh` with either desktop SDL2 headers installed or `SDK` set. The tests cover gzip, timezone offsets, IMDb programme identity and changing programmes at the scheduled boundary.
