# Bit-UI

**Bit-UI** is a standalone native music player app for the **FiiO SNOWSKY DISC** running **stock firmware (V2.73+ native microSD app support, no custom firmware flashing required)**. Built in C11 with LVGL 8.4 for the 360×360 round OLED screen, it fills the key features missing from the default player: custom-order playlists that stay in the exact order you save them, a quick Play Next and Up Next queue, Spotify/Exportify CSV and M3U8 playlist import, FLAC/MP3/WAV playback up to 384 kHz, same-rate gapless playback, synced `.lrc` lyrics with tap-to-seek, a spinning full-round vinyl view, a 10-band double-precision parametric/graphic EQ, direct dual CS43131 DAC filter and DRE controls, and remappable physical hardware buttons — all wrapped in an **easy-to-use, industrial monochrome minimalist UI** with pure OLED-black surfaces, high-contrast pills, and dot-matrix typography.

Because Bit-UI installs straight from the microSD card as an official third-party app (`audio_mode: "self"`), it never modifies firmware or system files and hands hardware cleanly back to the stock player on exit.

## Download

Get the latest prebuilt release package for your microSD card:

**[Download Latest Release (`Bit-UI-v1.0.0.zip`)](https://github.com/navaneesh1713/snowsky-disc-bit-ui/releases/latest)**

---

## Feature Comparison: Stock Player vs. Bit-UI

| Feature | Stock Player | Bit-UI |
| --- | --- | --- |
| Custom playlist track order (drag-to-reorder) | Not customizable | Yes — saved order is strictly play order |
| Play Next / Up Next queue | Basic / limited | Full queue with swipe-to-queue, reorder & remove |
| Spotify / Exportify `.csv` playlist import | No | Yes — 2-pass matching + missing-tracks report |
| `.m3u` / `.m3u8` playlist import | Limited | Yes — path, metadata & filename matching |
| Playlist export (`.m3u8`) | No | Yes — atomic export to `Music/Playlists/` |
| Gapless playback | Not supported | Yes — same sample rate zero-reopen handoff |
| 10-band software EQ + custom presets | Preset-only / limited | 16 built-in + 16 custom presets, live curve, auto pre-gain |
| Synced `.lrc` lyrics with tap-to-seek | Basic display | Scrolling `.lrc` with `[offset]` & tap-to-seek |
| Spinning 360×360 full-round vinyl view | No | Yes — ~30 fps fixed-point rotation |
| CS43131 DAC filters & DRE controls | System menu | Direct 6-filter + DRE toggle in Quick Settings & Settings |
| Remappable hardware button clicks | Fixed | Play 1×/2×/3×, Vol+ 1×/2×, Vol− 1×/2× assignable |
| Pocket-safe screen-off playback | Standard | Touch sleeps first on Power press; only Power wakes |

---

## 1-Minute Installation (No Flashing)

1. Download `Bit-UI-vX.X.X.zip` from [Releases](https://github.com/navaneesh1713/snowsky-disc-bit-ui/releases/latest).
2. Extract the **`Bit-UI`** folder onto your microSD card at:
   ```text
   apps/Bit-UI/
   ```
   Inside `apps/Bit-UI/` you should see `app.json`, `Bit-UI`, `libdisc_hw.so.1`, `icon.png`, `Doto-LICENSE.txt`, and `THIRD_PARTY_LICENSES.txt`.
3. Insert the microSD card into your FiiO SNOWSKY DISC.
4. Open **File Browser → `apps` → `Bit-UI` → `app.json` → Install**.
5. Launch **Bit-UI** from the app menu.

> **Important:**
> - **Do not delete `apps/Bit-UI/`** after installing — the launcher executes the app directly from that folder and stores its runtime database in `apps/Bit-UI/data/`.
> - **Safe updates:** Future releases exclude `data/`. Copy the new files over `apps/Bit-UI/` to keep all playlists, liked songs, custom EQ presets, playback position, and settings intact. (If upgrading from an older pre-rename build, delete any leftover `apps/Bit-UI/Spotiplay` binary so the launcher runs `Bit-UI`.)

---

## Playlist Import & Export (Exportify / Spotify CSV & M3U8)

Place playlist files in this folder on your microSD card:

```text
Music/Playlists/
```

Open **Home → Import** to pick any `.csv`, `.m3u`, or `.m3u8` file in `Music/Playlists/`.

> **Note:** Importing a Spotify / Exportify `.csv` **recreates track order using audio files already stored on your microSD card**. It does not download or transfer audio files.

### Exportify CSV Matching (2-Pass)

Columns are detected **by header name** (any column order, case-insensitive): `Track Name` (or `Title`), `Artist Name(s)` (or `Artist Name` / `Artists` / `Artist`), and `Duration (ms)` (or `Duration (s)` / `Duration`). Supports UTF-8 BOM, LF/CRLF, quoted fields, commas inside quotes, doubled quotes (`""`), and multiline quoted cells. See [`examples/sample_playlist.csv`](examples/sample_playlist.csv) for a valid 3-line example.

1. **Pass 1 (strict):** Matches title (case-insensitive) + artist + duration within ±3 s (unknown local durations are allowed in Pass 1). Checks full artist strings first (preserving names like `"Tyler, The Creator"`), then splits **both** CSV and local artist tags on `;`, `,`, and word-boundary `feat.`/`ft.`/`featuring` — never on `/` or `&` (`AC/DC` and `Simon & Garfunkel` stay intact).
2. **Pass 2 (suffix-stripped retry):** Strips trailing remaster suffixes (e.g., `- Remastered 2011`), featured credits (`(feat. X)` / `(with X)`), and `(Bonus Track)` / `- Bonus Track` (keeps `Explicit`/`Clean` intact). Requires **both durations known and within ±3 s**, and enforces a **whole-word variant keyword guard** (`remix`, `remixed`, `rmx`, `live`, `acoustic`, `demo`, `instrumental`, `karaoke`, `unplugged`, `dub`, `bootleg`, `rework`, `mashup`, `edit`, `extended`, `mix`, `slowed`, `sped up`, `reverb`, `a cappella`, `cover`) so `"Alive"` is never mistaken for `"live"`, and remixes or live versions never match studio originals.

Duplicates are deduplicated and counted under `skipped`. Ambiguous matches pick the closest duration, then the first relative path. Duplicate playlist names receive ` (2)`, ` (3)`, etc. If zero tracks match, no playlist is created.

- **Missing-tracks report:** Unmatched CSV songs are written to `Music/Playlists/<name>-missing.txt` (overwritten on re-import; automatically deleted if a re-import has zero missing tracks).
- **M3U / M3U8 import:** Matches by normalized relative path → title + artist (±3 s) → filename/stem (±3 s).
- **Export:** Long-press a user playlist on Home and tap **Share** to export atomically as **`Music/Playlists/<name>.m3u8`** (never overwrites existing files; appends ` (2)` on collision). Bit-UI exports `.m3u8`, not `.csv`.

---

## Controls, Gestures & Hardware Keys

### Touchscreen Gestures
- **2-Stage Quick Settings (every screen):** Swipe down from the top edge (`y < 60 px`) for Stage 1 (battery, `Home`, `Settings`, brightness slider, volume slider, embedded Now Playing bar). Swipe down again for Stage 2 (2×4 grid: `EQ`, `Filter`, `Sleep`, `DRE`, `Scan`, plus placeholder `WiFi` / `BT` / `XFR` tiles). Swipe up to step back or close.
- **Swipe right:** Go back on Track List, Browse, Now Playing, Vinyl, Queue, Lyrics, Settings, and EQ Editor.
- **Perimeter rim fast-scroll:** Drag along the outer ring (`r >= 136 px`) on Home, Track List, Browse, Queue, and Settings.
- **Track List:** Tap to play; **swipe left** to add directly to queue; **long-press** for `Play next`, `Add to queue`, `Add to playlist`, or `Remove`/`Unlike`. Drag rows in Edit mode to reorder.
- **Home:** Long-press a user playlist for `Open`, `Share`, `Rename`, `Delete`, `Close`.
- **Now Playing:** Drag the **outer progress arc** to seek (commits on release). **Swipe up** (from `y >= 260 px`) to open Queue. Tap `<`, Vinyl, Heart, Lyrics, or More (`Shuffle`, `Repeat`, `Add to playlist`, `Queue`).
- **Queue:** Tap a row to play; swipe left to remove; long-press to add to playlist; drag handle to reorder.
- **Lyrics:** Tap any timestamped `.lrc` line to seek.
- **Volume popup:** Drag around the outer ring to scrub volume along the 270° dotted arc.

### Hardware Buttons (Defaults — Remappable in Settings → Buttons)
- **Play key** (`500 ms` click window, works with screen off): `1×` Play/Pause, `2×` Next track, `3×` Previous track (restarts track if past 3 s).
- **Vol+ / Vol− keys:** `1×` Vol +1 / Vol −1 (`2×` unassigned by default).
- **Power key:** Short press enters **pocket-safe screen-off** (sleeps touch before turning off the LCD; only Power wakes it). Hold ~3 s exits to the stock interface. Timeout screen-off keeps touch awake so the first tap only wakes the screen.

**Assignable button actions in Settings:** `None`, `Play/Pause`, `Next track`, `Prev track`, `Vol +1`, `Vol -1`, `Vol +5`, `Vol -5`, `Like/Unlike`, `Shuffle`, `Screen off`, `Mute`.

---

## Audio Engine & Hardware Controls

- **Playback pipeline:** Dynamically loads firmware `/usr/lib/libfiio_decoder.so` (`MAKE_NEW_FIIO_DECODER`), drives dual `CS43131` DACs via `libdisc_hw.so.1`, and outputs 2-channel `S32_LE` PCM to `hw:0,3` via TinyALSA (`period_count = 6`, ~120 ms buffer) on a dedicated worker thread.
- **Formats & rates:** `.flac`, `.mp3`, `.wav` across `44.1 / 48 / 88.2 / 96 / 176.4 / 192 / 352.8 / 384 kHz`. Closes PCM before changing sample rate or DAC filter.
- **Anti-pop & error handling:** Short fade-in/fade-out and cached mute state prevent clicks on pause, stop, seek, exit, and volume adjustments. Skips missing or corrupt files and stops after 5 consecutive failures.
- **10-band double-precision EQ:** `31.25 Hz` to `16 kHz` (`-12.0` to `+12.0 dB`, `0.5 dB` steps) with automatic pre-gain + `0.5 dB` headroom, 16 built-in presets, up to 16 custom presets, and a 2-page live-curve editor. Bit-exact bypass when `Off`. Automatically benchmarks each sample rate and bypasses EQ if CPU usage exceeds 50% of block time to prevent audio stutter.
- **DAC controls & safety:** 6 DAC filters (`LL Fast`, `LL Slow`, `Slow`, `Fast`, `S-Slow`, `S-Fast`), DRE toggle, channel balance (`-10..+10`, attenuates the opposite channel only), and saved max volume limit (`20–100%`, preserved on Settings reset). Always restores the system's original screen brightness on exit or power-off.

---

## Optional PC Library Prep

You can let Bit-UI index tracks and bake cover art on-device using **Quick Settings → Scan** (or **Settings → Rescan now**), or pre-generate the index and cover art cache faster on a PC without modifying any music files:

```bash
pip install mutagen pillow
python3 tools/prepare.py --music /path/to/Music --out /path/to/apps/Bit-UI/data
```

This writes `library.idx` and `art/<hash>/{c56,c120,c360,bg360}.spim` atomically and never touches `playlists.dat`, `state.dat`, `liked.dat`, `eq.dat`, or `settings.dat`.

---

## Building from Source

Bit-UI builds inside the **FiiO SNOWSKY DISC Third-Party Application SDK** directory layout (`<sdk>/examples/Bit-UI/`). **SDK files, toolchain binaries, `third_party/` libraries, and `libdisc_hw.so.1` are intentionally not redistributed in this repository.**

Place this repository at `<sdk>/examples/Bit-UI/`, then on Linux x86_64 or WSL2:

```bash
cd examples/Bit-UI

# Run host unit tests (core logic, EQ, M3U, CSV, settings, playlists, queue, lyrics)
make test

# Build and run the desktop SDL2 simulator (requires libsdl2-dev)
make -f sim.mk -j4
./build/sim/Bit-UI_sim

# Cross-compile MIPS binary for the SNOWSKY DISC
make -j4

# Assemble release package at build/tfcard/apps/Bit-UI/
make package
```

Override SDK paths on the `make` command line via `CROSS_COMPILE=`, `LVGL=`, `FREETYPE=`, `TINYALSA=`, etc. if your layout differs.

---

## Known Limitations & v1.0.0 Caveats

- **Wired analog output only:** Bluetooth, Wi-Fi streaming/casting, and file transfer are not implemented yet. The `WiFi`, `BT`, and `XFR` tiles on Quick Settings page 2 are dimmed placeholders that display `"coming soon"` toasts.
- **Audio formats:** `.flac`, `.mp3`, and `.wav` only.
- **No headphone-unplug auto-pause:** Removing wired IEMs does not automatically pause playback.
- **Gapless scope:** Zero-reopen gapless handoff applies between consecutive tracks with the same sample rate; rate changes close and reopen PCM/DAC.
- **Cover art placement:** Pre-baked art displays on track lists (`56 px`), Artists/Albums (`56 px`), Now Playing (`bg360`), Lyrics (`bg360`), and Vinyl (`c360`). The Home screen uses monochrome geometric markers for playlists rather than playlist cover cards.
- **Cover cache hash difference:** `tools/prepare.py` hashes art with **SHA-1** (16 hex), while on-device **Scan** uses **FNV-1a** (16 hex). Pre-baked tracks keep their existing `library.idx` hash, whereas newly scanned tracks on-device cache under FNV-1a (re-running `prepare.py` later can create duplicate art folders).
- **Other limits:** Max `10,000` scanned tracks (depth `12`), `16` custom EQ presets, `4,000` parsed `.lrc` lines (`400` shown in UI), and perimeter rim fast-scroll triggers around the full outer ring (`r >= 136 px`). Top toast pills briefly overlap floating top buttons while shown. `Power off` requires running as `root` with `/sbin/poweroff`.

---

## License & Disclaimer

- **Bit-UI source code:** Licensed under the **MIT License** — see [`LICENSE`](LICENSE).
- **Third-party libraries, fonts, and hardware binary:** Retain their respective licenses and attribution notices — see [`THIRD_PARTY_LICENSES.txt`](THIRD_PARTY_LICENSES.txt) and [`Doto-LICENSE.txt`](Doto-LICENSE.txt) (FreeType 2.10.2 FTL, LVGL 8.4.0 & `lv_drivers` MIT, Doto Font SIL OFL 1.1, TinyALSA BSD-3-Clause, and proprietary `libdisc_hw.so.1`).
- **Disclaimer:** Bit-UI is an unofficial community application for the FiiO SNOWSKY DISC and is **not affiliated with, sponsored by, or endorsed by FiiO**.
