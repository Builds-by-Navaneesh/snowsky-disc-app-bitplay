# BitPlay for FiiO SNOWSKY DISC

**BitPlay** is a standalone native music player app for the **FiiO SNOWSKY DISC** running **stock firmware (V2.73+ native microSD app support, no custom firmware flashing required)**. Built in C11 with LVGL 8.4 for the 360×360 round LCD, BitPlay fills the key features missing from the default Snowsky Disc player: automatic folder playlists and custom-order playlists that strictly preserve your saved order, a fast Play Next / Up Next queue, Spotify/Exportify `.csv` and `.m3u`/`.m3u8` playlist import, `.m3u8` playlist export, whole-SD-card scanning built for massive libraries, FLAC/MP3/WAV playback up to 384 kHz, same-rate gapless playback, synced `.lrc` lyrics with tap-to-seek, a spinning full-round vinyl view, a 10-band double-precision EQ with custom presets, dual CS43131 DAC filter and DRE controls, and remappable physical hardware buttons — all wrapped in an **easy-to-use, industrial monochrome minimalist UI** with pure-black surfaces and dot-matrix typography.

Because BitPlay runs as a native self-managed app (`audio_mode: "self"`) directly from your microSD card, it never modifies firmware or system files and hands audio and display control cleanly back to the stock player on exit.

| ![BitPlay Home screen showing custom playlists on FiiO SNOWSKY DISC](assets/screen-home.png) | ![BitPlay Playlist track list with circular cover art](assets/screen-playlist.png) | ![BitPlay Now Playing screen with outer-ring seek arc and dot-matrix readout](assets/screen-nowplaying.png) |
| :---: | :---: | :---: |
| Home & custom playlists | Playlist track list | Now Playing & arc seek |

| ![BitPlay 2-stage pull-down Quick Settings with brightness and volume sliders](assets/screen-quicksettings.png) | ![BitPlay Up Next queue showing queued songs and drag handles](assets/screen-queue.png) | ![BitPlay 10-band EQ editor with rock curve](assets/screen-eq.png) |
| :---: | :---: | :---: |
| Quick Settings (brightness & volume) | Up Next queue | 10-band EQ editor |

**[Download Latest Release](https://github.com/Builds-by-Navaneesh/snowsky-disc-app-bitplay/releases/latest)**

---

## What's New in v1.1.0

- **Whole-SD-card scanning + auto folder playlists:** No more mandatory `Music/` folder — BitPlay scans audio folders anywhere on the microSD card (up to 12 levels deep) and automatically creates one playlist per immediate parent folder containing music during **Scan**. Loose files at the SD card root stay in `All songs`.
- **Unified import/export folders (auto-created on launch):** BitPlay automatically creates **`playlists import/`** and **`playlists export/`** at the microSD root the first time you open the app.
- **Large-library engine (60,000+ tracks tested):** Compact `sp_track` records (`48 B` on MIPS) backed by a 64 KB chunked string pool, O(1) ID/path hash tables, streaming `library.idx` load/save (no `16 MiB` index cap), and in-place rescan merge — raising the scan cap from `10,000` to **`500,000` tracks**.
- **Smooth virtualized Home scrolling:** Rebuilt Home with the same 7-slot virtualized pool, direct row positioning (no nested flex reflow), dirty-value caching, and `160 ms` ease-out snap animation as track lists so scrolling stays smooth even with dozens of folder playlists.
- **Fresh-install save & cover-art fix:** Automatically creates `apps/BitPlay/data/` and parent directories on launch and before atomic writes, index saves, and cover baking — fixing `"Save failed (state)"` and missing cover art on brand-new installs.

---

## Quick Setup (2 Minutes — No Flashing)

### 1. Download & Extract
Download `BitPlay-v1.1.0.zip` (or the latest release) from [Releases](https://github.com/Builds-by-Navaneesh/snowsky-disc-app-bitplay/releases/latest) and extract the **`BitPlay`** folder into **`apps/BitPlay/`** on your microSD card.

### 2. microSD Folder Layout

Keep your music in any folders you like — BitPlay scans the entire microSD card automatically and creates **`playlists import/`** and **`playlists export/`** at the root on first launch:

```text
<microSD root>/
├── apps/
│   └── BitPlay/                  # App folder (DO NOT delete after installing)
│       ├── app.json
│       ├── BitPlay
│       ├── icon.png
│       ├── libdisc_hw.so.1
│       ├── Doto-LICENSE.txt
│       └── THIRD_PARTY_LICENSES.txt
├── playlists import/             # Auto-created on launch — put .csv, .m3u, .m3u8 DIRECTLY here
│   ├── gym_mix.csv               # NO subfolders inside playlists import/
│   └── gym_mix-missing.txt       # CSV unmatched-track reports save here too
├── playlists export/             # Auto-created on launch — exported .m3u8 playlists save here
│   └── Road Trip.m3u8
├── Rock/                         # Any music folder anywhere on the SD card!
│   └── song.flac                 # Becomes playlist "Rock" after Scan
└── Chill/
    └── Album/
        └── track.mp3             # Becomes playlist "Album" after Scan
```

Follow these folder rules:
- **Songs (`.flac`, `.mp3`, `.wav`):** Place them in **any folder anywhere on the microSD card** (no `Music/` wrapper required). BitPlay scans up to **12 levels deep** (max **500,000 tracks**) and automatically skips dot-folders, `System Volume Information`, and root-level `apps`, `playlists import`, `playlists export`, `$RECYCLE.BIN`, and `LOST.DIR`.
- **Automatic folder playlists:** Running **Scan** creates one playlist named after each track's immediate parent folder (loose audio files at the SD card root stay in `All songs` only). Existing playlists with a matching folder name (case-insensitive) keep their custom order and only append newly added tracks.
- **Playlist files to import (`.csv`, `.m3u`, `.m3u8`):** Place them **directly** inside **`playlists import/`** at the microSD root (exact lowercase name, **no subfolders**). CSV `<name>-missing.txt` reports are written to this same folder.
- **Exported playlists (`.m3u8`):** Created via **Share** and saved to **`playlists export/`** at the microSD root.
- **Auto-creation on first launch:** Because the FiiO Disc installer only registers `app.json` (no post-install hook), `playlists import/` and `playlists export/` appear automatically the first time you launch BitPlay.

### 3. Install on the Disc
1. Insert the microSD card into your FiiO SNOWSKY DISC.
2. Open **File Browser → `apps` → `BitPlay` → `app.json`** and confirm **Install**.
3. Launch **BitPlay** from the device app menu.

- **Do not delete `apps/BitPlay/` after installing** — installation only registers the launcher shortcut, and the Disc executes the binary directly from `apps/BitPlay/` while storing your database in `apps/BitPlay/data/` (created automatically on first launch).
- **Safe updates:** Future release ZIPs exclude `apps/BitPlay/data/`. Copying updated app files over `apps/BitPlay/` keeps all playlists, liked songs, custom EQ presets, playback position, and settings intact. (If upgrading from an early pre-rename build, delete any leftover old executable binary inside `apps/BitPlay/` so the launcher runs `BitPlay`.)

### 4. First Scan & Adding New Songs Later
On first launch, BitPlay scans the microSD card automatically (when `apps/BitPlay/data/library.idx` is absent). Whenever you add new songs or folders later, either:
- Swipe down **twice** from the top edge for **Quick Settings (Page 2) → `Scan`**, or
- Open **Settings → Library → `Rescan now`** (or enable **`Rescan on launch`**).

Running **Scan** finds new songs, probes tags, bakes missing cover art, and syncs folder playlists without overwriting your existing custom playlist order.

---

## Features vs. Stock FiiO Player

| Feature | Stock Firmware Player | BitPlay v1.1.0 |
| --- | --- | --- |
| Whole-SD-card scan + auto folder playlists | Folder browsing only | Yes — scans all folders, builds/syncs playlists on Scan (max `500,000` tracks) |
| Custom playlist track order (drag-to-reorder, never auto-alphabetized) | Not customizable | Yes — saved order is strictly play order |
| Play Next / Up Next queue | Basic / limited | Yes — swipe-to-queue, tap to play, drag-to-reorder, swipe left to remove |
| Spotify / Exportify `.csv` import + missing-tracks report | No | Yes — 2-pass matching + `<name>-missing.txt` in `playlists import/` |
| `.m3u` / `.m3u8` import & `.m3u8` export | Limited / no export | Yes — atomic import (`playlists import/`) & export (`playlists export/`) |
| FLAC / MP3 / WAV playback up to 384 kHz | Yes | Yes — native `libfiio_decoder.so` + dual CS43131 (`hw:0,3`) |
| Same-rate gapless playback | Not supported | Yes — zero-reopen handoff (default `On`) |
| Synced `.lrc` lyrics with tap-to-seek | Basic display | Yes — `[offset:]`, multi-timestamp lines, tap any line to seek |
| Full-round ~30 fps spinning Vinyl view | No | Yes — `360×360` fixed-point rotation (`45°/s`) |
| 10-band double-precision EQ (16 built-in + 16 custom presets) | Limited presets | Yes — live curve editor, auto pre-gain, CPU-stutter bypass guard |
| 6 CS43131 DAC filters + DRE toggle | System menu | Yes — direct in Quick Settings & Settings (PCM closed on switch) |
| Remappable hardware keys | Fixed | Single press works; multi-press (`2×`/`3×`) is a known issue being worked on |
| Pocket-safe Power-button screen-off | Standard | Yes — touch sleeps first; music continues; only Power wakes |

---

## Complete Controls, Gestures & Hardware Buttons Guide

### Touchscreen Gestures

| Screen | Gesture | Action |
| --- | --- | --- |
| Every screen | Swipe down from top edge (`y < 60 px`) | Opens **Quick Settings Stage 1**; swipe down again for **Stage 2** |
| Quick Settings | Swipe up | Steps Stage 2 → Stage 1 → closed |
| List screens (Home, Track List, Browse, Queue, Settings) | Drag along **right** outer rim (`x > 180`, `y >= 72`, `r >= 136 px`) | **Rim fast-scroll** with floating position indicator |
| Sub-screens (Track List, Browse, Now Playing, Vinyl, Queue, Lyrics, Settings, EQ) | Swipe right | Go back to previous screen |
| Home | Tap row | Open `Liked`, `All songs`, playlist, `Artists`, `Albums`, `New playlist`, `Import`, or `Exit BitPlay` |
| Home | Long-press user playlist | Opens 5-pill sheet: `Open`, `Share` (exports `.m3u8`), `Rename`, `Delete`, `Close` |
| Track List / Playlist | Tap row | Play track |
| Track List / Playlist | Swipe row left (`>= 48 px`) | Add track directly to **Up Next queue** |
| Track List / Playlist | Long-press row | Opens menu: `Play next`, `Add to queue`, `Add to playlist`, `Remove` (or `Unlike`) |
| Track List / Playlist (Edit mode) | Drag row | Reorder playlist (saved order is strictly play order; no up/down arrows) |
| Now Playing | Drag outer arc ring | **Seek** (commits once on release; avoids top `y < 64` and bottom `y >= 260` swipe zones) |
| Now Playing | Swipe up from bottom (`y >= 260 px`) | Open **Up Next Queue** |
| Now Playing | Tap buttons | `<` Back, Vinyl, `Prev`, `Play/Pause`, `Next`, Heart (like), Lyrics, More (`Shuffle`, `Repeat`, `Add to playlist`, `Queue`, `Close`) |
| Now Playing | Swipe left/right or swipe down | **Disabled** (intentionally removed so gestures do not conflict with outer-ring arc seek) |
| Up Next Queue | Tap row | Play queued song |
| Up Next Queue | Swipe row left | Remove from queue |
| Up Next Queue | Long-press row | Add to playlist |
| Up Next Queue | Drag handle | Reorder queue |
| Synced Lyrics | Tap any lyric line | Seek directly to that timestamp |
| Volume Popup | Drag outer ring (`r >= 55 px`) | Adjust volume along the 270° dotted arc |
| Timeout screen-off | First tap anywhere | Wakes screen and swallows that tap until release |

### Hardware Buttons

> **Known Issue (v1.1.0):** On the real device, all physical buttons (`Play`, `Vol+`, `Vol−`) currently work for **single press only**. Multi-press actions (`2×` / `3×` click) are not working yet and are **actively being worked on** for a future update. On-screen controls work normally.

| Button | Default Action | Remappable? | Notes |
| --- | --- | --- | --- |
| **Play** (1×) | `Play/Pause` | Yes | Works with screen off |
| **Play** (2×) | `Next track` | Yes | **Not working yet** (single press only in v1.1.0; being worked on) |
| **Play** (3×) | `Prev track` | Yes | **Not working yet** (single press only in v1.1.0; being worked on) |
| **Vol+** (1×) | `Vol +1` | Yes | Smooth attenuation curve (`1.0 dB/step` for 1–28, `0.5 dB/step` for 29–100) |
| **Vol+** (2×) | `None` | Yes | Unassigned by default; multi-press currently being worked on |
| **Vol−** (1×) | `Vol -1` | Yes | `0` mutes (`att = 255`); `20%` default (`att = 88`) |
| **Vol−** (2×) | `None` | Yes | Unassigned by default; multi-press currently being worked on |
| **Power** (short press) | Pocket-safe screen off / wake | No | Disables touch **first**, then turns LCD off so pocket touches cannot wake it; **music keeps playing** and **only Power wakes it** |
| **Power** (hold ~3 s) | Exit to stock FiiO UI | No | Handled by firmware via `"long_press_exit": "y"` in `app.json` |

**Pocket-safe Power sleep vs. Screen-off timeout:**
- **Short-pressing Power** puts touch asleep *before* turning off the LCD — touch stays asleep until you press Power again.
- **Screen-off timeout** turns off the LCD while keeping touch awake — the first tap wakes the screen and is swallowed until release (it will not accidentally tap a button underneath).

**All assignable button actions (verbatim from `src/core/settings.c`):**
`None`, `Play/Pause`, `Next track`, `Prev track`, `Vol +1`, `Vol -1`, `Vol +5`, `Vol -5`, `Like/Unlike`, `Shuffle`, `Screen off`, `Mute`.

---

## Complete Quick Settings & Settings Reference

### Quick Settings (2-Stage Pull-Down)
Swipe down from the top edge (`y < 60 px`) on **any screen** (right-side 2-dot indicator shows Page 1 vs. Page 2):

- **Stage 1 (Page 1):** Battery percentage/charging indicator, **`Home`** button, **`Settings`** button, **Brightness** slider (`10–100%`), **Volume** slider (`0–100%`, capped by Volume limit), and embedded **Now Playing bar** with Play/Pause button.
- **Stage 2 (Page 2 — 2×4 Tile Grid):**
  - **Working tiles:** **`EQ`** (cycles/opens EQ), **`Filter`** (switches DAC filter), **`Sleep`** (sleep timer), **`DRE`** (Dynamic Range Enhancement on/off), **`Scan`** (rescans all SD card folders, bakes missing cover art, and syncs folder playlists).
  - **Placeholder tiles (not implemented yet, dimmed, show `"coming soon"` toasts):** **`WiFi`**, **`BT`** (`Bluetooth`), **`XFR`** (`Transfer`).

### Settings Menu (`apps/BitPlay/data/settings.dat`)

| Category | Setting | Options / Range | Notes & Default |
| --- | --- | --- | --- |
| **Display** | Brightness | `10–100%` | Default `unset` (uses system brightness); restores original system brightness on exit |
| **Display** | Screen-off | `30s`, `1m`, `2m`, `5m`, `10m`, `30m`, `Never` | Default **`1m`**; timeout sleep keeps touch awake |
| **Display** | Rotation | `0° (Default)`, `90°`, `180°`, `270°` | Default **`0°`** (`LV_DISP_ROT_180` on Disc); shows **10-second auto-revert confirmation** |
| **Power** | Sleep timer | `Off`, `10m`, `15m`, `20m`, `30m`, `45m`, `60m`, `90m`, `120m`, `End of track` | Default **`Off`** |
| **Power** | Sleep action | `Pause`, `Power off` | Default **`Pause`** |
| **Power** | Auto power-off | `Off`, `5m`, `10m`, `15m`, `30m`, `60m`, `120m` | Default **`Off`** (idle timeout while not playing) |
| **Power** | Power off | Action (confirmation dialog) | Flushes saves, fades out, closes PCM then DAC, runs `/sbin/poweroff` (requires root) |
| **Playback** | Play mode | `In order`, `Shuffle`, `Repeat one`, `Repeat all`, `Play once` | Default **`In order`** |
| **Playback** | Resume | `Exact`, `Start` | Default **`Exact`**; always launches paused |
| **Playback** | Gapless | `On`, `Off` | Default **`On`**; same sample rate only |
| **Audio** | Volume limit | `20–100%` | Default **`100%`**; applied on resume; **preserved on Reset settings** |
| **Audio** | Balance | `-10` to `+10` (`C` = `0`) | Default **`0`**; adds `0.5 dB/step` attenuation to opposite channel only |
| **Audio** | EQ preset | `Off` + 15 built-ins + up to 16 custom | Default **`Off`**; built-ins: `Bass`, `Vocal`, `Warm`, `Bright`, `Acoustic`, `Rock`, `Pop`, `Jazz`, `R&B`, `Hip-hop`, `Dance`, `Classical`, `Vintage`, `Sibilance 1`, `Sibilance 2` |
| **Audio** | Edit EQ | Opens 2-page EQ Editor | Low (`31–500 Hz`) / High (`1k–16k Hz`), live curve, create/rename/delete custom presets (`data/eq.dat`) |
| **Audio** | DAC filter | `LL Fast`, `LL Slow`, `Slow`, `Fast`, `S-Slow`, `S-Fast` | Default **`LL Fast`**; switched only while PCM is closed (`disc_hw_dac_filter` 0–5) |
| **Audio** | DRE | `Off`, `On` | Default **`Off`** (`disc_hw_audio_set_dre`) |
| **Buttons** | Play `1×`/`2×`/`3×`, Vol+ `1×`/`2×`, Vol− `1×`/`2×` | 12 actions (see list above) | Defaults: Play `Play/Pause`/`Next`/`Prev`; Vol+ `Vol +1`/`None`; Vol− `Vol -1`/`None`. **Note:** Only `1×` single press works on-device in v1.1.0; `2×`/`3×` multi-press is being worked on |
| **Library** | Rescan now | Action | Merges new songs, probes metadata, bakes missing covers, syncs folder playlists; keeps playlists/likes/settings |
| **Library** | Rescan on launch | `Off`, `On` | Default **`Off`** |
| **About** | Info rows | Read-only | App version (`1.1.0`), firmware version (`MAIN_OS_VER`), track count, SD free space, battery |
| **About** | Reset settings | Action | Restores `settings.dat` defaults while **preserving volume limit, playlists, likes, and custom EQ presets** |

---

## Playlists, Spotify/Exportify CSV Import & M3U8 Export

- **Exact folder rules (auto-created on launch):**
  - Place `.csv`, `.m3u`, and `.m3u8` files to import **directly inside `playlists import/`** at the microSD root (exact lowercase name, **no subfolders**). Open **Home → Import** to select a file.
  - Exported `.m3u8` playlists are written to **`playlists export/`** at the microSD root.
- **Audio files required locally:** CSV import only recreates track order using audio files **already stored on your microSD card**. It does not download or transfer audio files.

### Accepted CSV Headers & Format
Columns are matched **by header name** (trimmed, case-insensitive, in any column order):
- **Track (required):** `Track Name` (alias: `Title`)
- **Artist (required):** `Artist Name(s)` (aliases: `Artist Name`, `Artists`, `Artist`)
- **Duration (required):** `Duration (ms)` (aliases: `Duration_ms`, `Duration (s)`, `Duration (sec)`, `Duration_s`, `Duration` supporting `mm:ss` / `h:mm:ss` or auto-detected ms/sec)
- **Extra Exportify columns** (`Track URI`, `ISRC`, `Album Name`, `Genres`, `Tempo`, etc.) are safely ignored. Missing any required header shows `"Missing CSV columns"`.
- Supports **UTF-8 BOM**, **LF / CRLF / stray CR**, **quoted fields**, **commas inside quotes**, **doubled quotes (`""`)**, and **multiline quoted cells** (max `4 MiB`).

### 2-Pass Matching Rules (CSV)
1. **Pass 1 (strict):** Case-insensitive title + artist match with duration within **`±3 s`** (unknown local durations `duration_ms == 0` are permitted in Pass 1). Checks full artist strings first (so `"Tyler, The Creator"` stays intact), then splits **both** CSV and local artist tags on `;`, `,`, and word-boundary `feat.` / `ft.` / `featuring` — **never on `/` or `&`** (`AC/DC` and `Simon & Garfunkel` stay intact).
2. **Pass 2 (suffix-stripped retry):** Runs only if Pass 1 finds no match. Strips trailing remaster suffixes (`- Remastered 2011`, `(2009 Digital Remaster)`), featured credits (`(feat. X)`, `(ft. X)`, `(featuring X)`, `(with X)`), and `(Bonus Track)` / `- Bonus Track` (keeps `Explicit` and `Clean` untouched).
   - Requires **both** CSV and local durations to be **known (`> 0`) and within `±3 s`**.
   - Enforces a **whole-word variant keyword guard** (`remix`, `remixed`, `rmx`, `live`, `acoustic`, `demo`, `instrumental`, `karaoke`, `unplugged`, `dub`, `bootleg`, `rework`, `mashup`, `edit`, `extended`, `mix`, `slowed`, `sped up`, `reverb`, `a cappella`, `acapella`, `cover`). Both titles must share the exact same variant set — `"Alive"` is never mistaken for `"live"`, `"Roses - Imanbek Remix"` never matches `"Roses"`, and `"Live at Wembley - Remastered 2011"` still matches `"Live at Wembley"`.
3. **Deduplication, ambiguity & naming:** Ambiguous hits pick the closest duration, then the lexicographically first relative path. Duplicates count under `skipped` (not `-missing.txt`). Duplicate playlist names append ` (2)`, ` (3)`, etc. If `0` songs match, no playlist is created.
4. **Missing-tracks report:** Unmatched CSV rows are written atomically to **`playlists import/<csv_stem>-missing.txt`** (overwritten on re-import; **automatically deleted** if a re-import has `0` unmatched songs).

### Example Valid `.csv` (Also in [`examples/sample_playlist.csv`](examples/sample_playlist.csv))
```csv
Track Name,Artist Name(s),Duration (ms)
"São Paulo (feat. Anitta)","The Weeknd;Anitta",301623
"Overtaken - Epic Version (from ""One Piece"")","Samuel Kim",141146
```

### M3U / M3U8 Import & Export
- **Import:** Reads `.m3u` and `.m3u8` from `playlists import/` (BOM, CRLF, backslashes, `../`, with or without `#EXTINF`). Matches in order: normalized relative path (±3 s) → title + artist (±3 s, handles empty artist and `" - "` in titles) → filename/stem (±3 s).
- **Export:** Long-press any user playlist on **Home** and tap **`Share`** to write **`playlists export/<sanitized_name>.m3u8`** atomically (`#EXTM3U` + `#EXTINF` + paths relative to the microSD root). Never overwrites existing files (collisions become `My Mix (2).m3u8`).

---

## Audio Engine, Cover Art, Synced Lyrics & Optional PC Prep

### Audio Engine
- **Formats & hardware path:** `.flac`, `.mp3`, and `.wav` decoded dynamically via firmware `/usr/lib/libfiio_decoder.so` (`MAKE_NEW_FIIO_DECODER`), output through dual `CS43131` DACs (`libdisc_hw.so.1`) and TinyALSA (`hw:0,3`, 2ch `S32_LE`, `period_count = 6`, ~120 ms buffer) on a dedicated worker thread.
- **Sample rates:** `44.1`, `48`, `88.2`, `96`, `176.4`, `192`, `352.8`, and `384 kHz`. PCM is closed before changing sample rate or DAC filter.
- **Anti-pop & error handling:** Short linear fade-in/fade-out and cached mute state eliminate pops on pause/stop/seek/exit and keep volume clicks uninterrupted. Missing/corrupt tracks skip automatically and stop after **5 consecutive failures**.
- **10-band EQ:** `31.25, 62.5, 125, 250, 500, 1k, 2k, 4k, 8k, 16k Hz`, `-12.0` to `+12.0 dB` (`0.5 dB` steps), double-precision biquad cascade with automatic pre-gain + `0.5 dB` headroom. Bit-exact no-op when `Off` or flat. Benchmarks each sample rate and automatically bypasses EQ if processing exceeds **50%** of block time to prevent stutter.

### Cover Art
- **Source priority:** (1) Embedded **FLAC `PICTURE`** (prefers front cover type `3`) → (2) Embedded **MP3 ID3v2 `APIC`/`PIC`** (prefers type `3`) → (3) Sibling folder image: `cover.jpg`, `cover.jpeg`, `cover.png`, `folder.jpg`, `folder.png`.
- **Decoding & cache:** JPEG (`tjpgd`) and PNG (`lodepng`), up to `4 MiB` raw / `2048 px` max decoded on-device. Baked into `apps/BitPlay/data/art/<16-hex-hash>/`: `c56.spim` (`56×56` circle), `c120.spim` (`120×120` circle fallback), `c360.spim` (`360×360` round Vinyl), `bg360.spim` (`360×360` dimmed scrim background), and `accent.txt`.
- **Where cover art displays:** **Track lists** (`56 px`), **Artists/Albums** (`56 px`), **Now Playing** (`bg360`), **Lyrics** (`bg360`), and **Vinyl** (`c360`). The **Home** screen displays monochrome shape markers for playlists rather than playlist cover cards.

### Synced Lyrics (`.lrc`)
- Place a `.lrc` file with the matching track filename stem alongside the audio file (max `512 KB`, up to `4,000` parsed lines / `400` shown in UI). Supports `[offset:+/-N]` and multi-timestamp lines (up to 16 stamps per line). Tap any lyric line to seek.

### Optional PC Library Prep (`tools/prepare.py`)
On-device **Scan** extracts tags, bakes covers, and creates folder playlists automatically without a PC. For huge libraries, pre-generate `library.idx` and cover art faster on a computer (never modifies music files):

```bash
pip install mutagen pillow
python3 tools/prepare.py --music /path/to/sdcard --out /path/to/sdcard/apps/BitPlay/data
```

*(You can also point `--music` at a single subfolder if you prefer.)*

---

## Troubleshooting & FAQ

### Why aren't my songs showing up in BitPlay?
BitPlay scans the entire microSD card for `.flac`, `.mp3`, and `.wav` files (up to **12 levels deep**, max **500,000 tracks**), skipping dot-folders, `System Volume Information`, `$RECYCLE.BIN`, `LOST.DIR`, `apps`, `playlists import`, and `playlists export`. After copying new music, trigger **Quick Settings (swipe down twice) → `Scan`** or **Settings → Library → `Rescan now`**.

### Why isn't my `.csv`, `.m3u`, or `.m3u8` playlist showing up under Import?
Place playlist files **directly inside `playlists import/`** at the root of the microSD card (exact lowercase name, **no subfolders**). Note that `playlists import/` and `playlists export/` are auto-created on first launch. If a `.csv` file appears but fails with `"Missing CSV columns"`, confirm the header row includes track name (`Track Name` / `Title`), artist (`Artist Name(s)` / `Artist Name` / `Artists` / `Artist`), and duration (`Duration (ms)` / `Duration (s)` / `Duration`).

### Why did some songs not match when importing a Spotify/Exportify CSV?
Open **`playlists import/<name>-missing.txt`** to see every unmatched song and its expected duration. Common causes: the audio file is not on the microSD card, its duration differs by more than **`±3 s`**, its artist tag does not match any artist token (remember `/` and `&` are never split), or the **variant guard** intentionally blocked a mismatch (for example, preventing a `Remix`, `Live`, `Acoustic`, `Instrumental`, or `Sped Up` version from matching a studio original). Note that CSV import cannot transfer audio files.

### Will updating BitPlay wipe my playlists, likes, or settings?
No. Release ZIPs intentionally exclude `apps/BitPlay/data/`. Your `playlists.dat`, `liked.dat`, `eq.dat`, `settings.dat`, `state.dat`, `library.idx`, and `art/` cache stay untouched. After updating from `v1.0.0`, tap **Quick Settings (swipe down twice) → `Scan`** once to populate folder playlists for any folders outside `Music/`. (If upgrading from an early pre-rename build, delete any leftover `apps/BitPlay/` binary so the Disc launcher runs `BitPlay`.)

### How do I lock the screen in my pocket without pausing music?
**Short-press the Power button.** BitPlay disables touch first and then turns off the LCD while playback keeps running. Pocket touches cannot wake it — only pressing **Power** wakes it again. Single-pressing the **Play** button continues working while the screen is off (multi-press `2×`/`3×` is a known issue currently being worked on).

### Why did my 10-band EQ automatically bypass on a high-res track?
BitPlay benchmarks its double-precision 10-band EQ for each sample rate and automatically bypasses EQ if processing takes more than **50% of the real-time block budget** (for example at `192 kHz` or `384 kHz` on the Disc's dual cores). This prevents audio stutter while leaving playback bit-clean.

### How do I exit BitPlay back to the stock FiiO UI?
Scroll to the bottom of **Home** and tap **`Exit BitPlay`**, or **hold the Power button for ~3 seconds**. BitPlay restores the system's original screen brightness and closes PCM before releasing the DAC.

### Does BitPlay support Bluetooth, Wi-Fi, or headphone-unplug auto-pause?
Not in v1.1.0. BitPlay supports **wired analog output only** (`hw:0,3`). The `WiFi`, `BT`, and `XFR` tiles on Quick Settings page 2 are dimmed placeholders that show `"coming soon"` toasts, and unplugging IEMs does not automatically pause playback.

---

## Known Limitations (v1.1.0), Building from Source & License

### Known Limitations
- **Physical button multi-press (`2×`/`3×`) not working yet:** On-device, all physical buttons (`Play`, `Vol+`, `Vol−`) currently respond to **single press only**; multi-press detection is actively being worked on for an upcoming update.
- Wired analog output only (no Bluetooth, Wi-Fi streaming, or USB file transfer; `WiFi`/`BT`/`XFR` tiles are placeholders).
- `.flac`, `.mp3`, and `.wav` only; no headphone-unplug auto-pause, ReplayGain, or recently played list.
- Gapless playback applies only between consecutive tracks sharing the **same sample rate**; rate switches close and reopen PCM/DAC.
- Cover art displays on Track lists, Artists/Albums, Now Playing, Lyrics, and Vinyl. The Home screen shows monochrome geometric markers for playlists rather than playlist cover cards.
- **Cache hash difference:** `tools/prepare.py` hashes art with **SHA-1** (16 hex), while on-device **Scan** uses **FNV-1a** (16 hex). Already-indexed tracks keep their existing `library.idx` hash; newly scanned tracks write under FNV-1a (re-running `prepare.py` later can leave duplicate cached folders).
- Hardcoded limits: `500,000` tracks (depth `12`), `16` custom EQ presets, `4,000` parsed `.lrc` lines (`400` shown), `48` Settings rows, `512 KB` `.lrc` / `2 MiB` M3U / `4 MiB` CSV / `4 MiB` cover image (`2048 px` max decoded).
- Top toast pills briefly overlap floating header buttons while visible. `Power off` requires running as `root` with `/sbin/poweroff`.

### Building from Source
Requires the **FiiO SNOWSKY DISC Third-Party Application SDK** (not redistributed in this repository) on Linux x86_64 or WSL2. Place this repo at `<sdk>/examples/BitPlay/`:

```bash
cd examples/BitPlay
make test                  # Host unit tests (core logic, 60k scale test, EQ, M3U, CSV, settings, playlists, queue, lyrics)
make -f sim.mk -j4         # Desktop SDL2 simulator (./build/sim/BitPlay_sim)
make -j4                   # Cross-compile MIPS binary (build/BitPlay)
make package               # Stage TF-card release folder (build/tfcard/apps/BitPlay/, excludes data/)
```

Override SDK paths via `CROSS_COMPILE=`, `LVGL=`, `FREETYPE=`, `TINYALSA=`, etc. if building outside the default SDK tree.

### License & Disclaimer
- **BitPlay source code:** Licensed under the **MIT License** — see [`LICENSE`](LICENSE).
- **Third-party libraries, fonts & hardware binary:** Retain their own licenses per [`THIRD_PARTY_LICENSES.txt`](THIRD_PARTY_LICENSES.txt) and [`Doto-LICENSE.txt`](Doto-LICENSE.txt) (FreeType 2.10.2 FTL, LVGL 8.4.0 & `lv_drivers` MIT, Doto Font SIL OFL 1.1, TinyALSA BSD-3-Clause, and proprietary `libdisc_hw.so.1`).
- **Disclaimer:** BitPlay is an unofficial community app for the FiiO SNOWSKY DISC and is **not affiliated with, sponsored by, or endorsed by FiiO**.
