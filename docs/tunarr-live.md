# Tunarr channels on LG webOS

This fork adds a **Tunarr** group to Origin's **Home → Live TV → All channels**. Pick a channel to join its current movie or episode at the scheduled position. When that slot ends, Origin reads the next slot and opens its source. The TV contacts Tunarr for the channel list and schedule, AIOStreams for a source, and the source's HTTPS server for video.

## Install on a rooted TV

1. Connect your computer and TV to the same network. Open [Device Manager for webOS](https://github.com/webosbrew/dev-manager-desktop) and use the TV's existing root/SSH connection.
2. In **Apps**, click **Install** and select `dist/tv.stremioorigin.tunarr_1.2.1_arm.ipk`. The app appears as **Origin Tunarr**. Its separate app ID lets you keep your existing Origin installation.
3. Open **Origin Tunarr** and sign in to your Stremio account. Check that AIOStreams is installed and enabled in that profile. For reliable tune-in, configure it to return cached TorBox results and disable any home-hosted media proxy.
4. Open **Home → Live TV → All channels → Tunarr**. Select **Simpsons 24/7** to check mid-episode tune-in, then let it play across a scheduled boundary.

If the TV is already registered with the webOS CLI, you can also install from this checkout:

```sh
ares-install --device <tv-device-name> dist/tv.stremioorigin.tunarr_1.2.1_arm.ipk
```

The supplied build uses `https://tunarr.postelnik.us` for schedule requests. The TV must be able to reach it. A Tunarr slot with filler, an unresolved IMDb ID, or no usable HTTP source shows a waiting screen until the next slot. A slow source lookup may leave a short gap at a program change. Playback position is approximate if the sourced release has a different cut from Tunarr's copy.

## Rebuild

Use the [webOS Homebrew ARM SDK setup](https://www.webosbrew.org/develop/guides/env-setup/), Zig, and LG's `ares-package`. Point `SDK` to the SDK's ARM sysroot and `ZIG` to the compiler executable. Origin's upstream build targets ARMv7 with a glibc 2.12 link baseline.

```sh
APPID=tv.stremioorigin.tunarr TITLE="Origin Tunarr" \
  TUNARR_URL=https://tunarr.postelnik.us tools/package.sh
```

For the optional torrent and DTS libraries, use the matching builds from Origin's build scripts or place the two corresponding libraries from the upstream 1.2.1 package in `build/webos` before packaging. A custom build uses its own account data and Origin's upstream private profile sync material is absent.

Run `tests/tunarr/run.sh` with either desktop SDL2 headers installed or `SDK` set. The tests cover channel loading, episode and movie ID resolution, ranked HTTP source fallback, filler, schedule changes, and cancellation.
