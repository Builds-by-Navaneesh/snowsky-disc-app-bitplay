#!/usr/bin/env python3
"""Prepare Spotiplay library index and pre-baked LVGL 8.4 cover images.

Reads FLAC, MP3, and WAV metadata without modifying any original music files.
Writes atomically to:
  <out>/library.idx
  <out>/art/<sha1>/c56.spim
  <out>/art/<sha1>/c120.spim
  <out>/art/<sha1>/c360.spim
  <out>/art/<sha1>/bg360.spim

Never creates, modifies, or deletes playlists.dat or state.dat.
"""

from __future__ import annotations

import argparse
import colorsys
import hashlib
import io
import os
import struct
import sys
from pathlib import Path
from typing import Optional

try:
    import mutagen
    from mutagen.flac import FLAC
    from mutagen.id3 import ID3
    from mutagen.mp3 import MP3
    from mutagen.wave import WAVE
except ImportError:
    sys.exit("Missing dependency: mutagen (install python3-mutagen)")

try:
    from PIL import Image, ImageDraw, ImageFilter, ImageEnhance, ImageOps
except ImportError:
    sys.exit("Missing dependency: Pillow (install python3-pil)")

AUDIO_EXTS = {".flac", ".mp3", ".wav"}
COVER_CANDIDATES = ("cover.jpg", "cover.jpeg", "cover.png", "folder.jpg", "folder.png")
SKIP_DIRS = {
    "system volume information",
    "apps",
    "playlists import",
    "playlists export",
    "$recycle.bin",
    "lost.dir",
}

SPIM_MAGIC = b"SPIM"
SPIM_BG_STYLE_VER = 2           # Crisp dimmed full-round bg (v2 replaces heavy blur v1)
LV_IMG_CF_TRUE_COLOR = 4        # BGRX8888 (opaque 32-bit, alpha=0xff)
LV_IMG_CF_TRUE_COLOR_ALPHA = 5  # BGRA8888 (straight alpha 32-bit)
FALLBACK_ACCENT = "E88D5A"


def fnv1a_64(text: str) -> str:
    h = 0xCBF29CE484222325
    for b in text.encode("utf-8"):
        h ^= b
        h = (h * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return f"{h:016x}"


def escape_field(value: str) -> str:
    return (
        value.replace("\\", "\\\\")
        .replace("\t", "\\t")
        .replace("\r", "")
        .replace("\n", "\\n")
    )


def first_text(tags, keys: tuple[str, ...]) -> str:
    if not tags:
        return ""
    for key in keys:
        if key in tags:
            val = tags[key]
            if isinstance(val, list):
                if val:
                    s = str(val[0]).strip()
                    if s:
                        return s
            else:
                text_attr = getattr(val, "text", None)
                if text_attr:
                    s = str(text_attr[0]).strip()
                    if s:
                        return s
                s = str(val).strip()
                if s:
                    return s
    return ""


def read_track_info(path: Path) -> tuple[str, str, str, int, int, Optional[bytes]]:
    title = ""
    artist = ""
    album = ""
    duration_ms = 0
    sample_rate = 0
    art_bytes: Optional[bytes] = None
    ext = path.suffix.lower()

    try:
        if ext == ".flac":
            audio = FLAC(path)
            duration_ms = int(round((audio.info.length or 0.0) * 1000))
            sample_rate = int(audio.info.sample_rate or 0)
            title = first_text(audio.tags, ("title", "TITLE"))
            artist = first_text(audio.tags, ("artist", "ARTIST", "albumartist", "ALBUMARTIST"))
            album = first_text(audio.tags, ("album", "ALBUM"))
            if audio.pictures:
                # Prefer front cover (type 3), else first picture.
                pic = next((p for p in audio.pictures if p.type == 3), audio.pictures[0])
                art_bytes = pic.data
        elif ext == ".mp3":
            audio = MP3(path)
            duration_ms = int(round((audio.info.length or 0.0) * 1000))
            sample_rate = int(audio.info.sample_rate or 0)
            if audio.tags:
                title = first_text(audio.tags, ("TIT2",))
                artist = first_text(audio.tags, ("TPE1", "TPE2"))
                album = first_text(audio.tags, ("TALB",))
                apics = [v for k, v in audio.tags.items() if k.startswith("APIC")]
                if apics:
                    pic = next((p for p in apics if p.type == 3), apics[0])
                    art_bytes = pic.data
        elif ext == ".wav":
            audio = WAVE(path)
            duration_ms = int(round((audio.info.length or 0.0) * 1000))
            sample_rate = int(audio.info.sample_rate or 0)
            tags = audio.tags
            if isinstance(tags, ID3):
                title = first_text(tags, ("TIT2",))
                artist = first_text(tags, ("TPE1", "TPE2"))
                album = first_text(tags, ("TALB",))
                apics = [v for k, v in tags.items() if k.startswith("APIC")]
                if apics:
                    pic = next((p for p in apics if p.type == 3), apics[0])
                    art_bytes = pic.data
    except Exception as exc:
        print(f"WARN: metadata read failed for {path}: {exc}", file=sys.stderr)

    if not art_bytes:
        try:
            folder_entries = {e.name.lower(): e for e in os.scandir(path.parent) if e.is_file()}
            for cand in COVER_CANDIDATES:
                if cand in folder_entries:
                    art_bytes = Path(folder_entries[cand].path).read_bytes()
                    break
        except OSError:
            pass

    if not title:
        title = path.stem

    return title, artist, album, duration_ms, sample_rate, art_bytes


def find_lrc(path: Path) -> Optional[Path]:
    target = (path.stem + ".lrc").lower()
    try:
        for entry in os.scandir(path.parent):
            if entry.is_file() and entry.name.lower() == target:
                return Path(entry.path)
    except OSError:
        return None
    return None


def extract_accent(img: Image.Image) -> str:
    sample = img.convert("RGB").resize((48, 48), Image.Resampling.BILINEAR)
    pixels = sample.getdata()
    buckets = [0.0] * 24  # 15-degree hue buckets
    bucket_rgb = [[0.0, 0.0, 0.0, 0.0] for _ in range(24)]

    for r, g, b in pixels:
        rf, gf, bf = r / 255.0, g / 255.0, b / 255.0
        h, s, v = colorsys.rgb_to_hsv(rf, gf, bf)
        if v < 0.16 or v > 0.96 or s < 0.22:
            continue
        idx = int(h * 24) % 24
        weight = s * (0.4 + 0.6 * v)
        buckets[idx] += weight
        bucket_rgb[idx][0] += rf * weight
        bucket_rgb[idx][1] += gf * weight
        bucket_rgb[idx][2] += bf * weight
        bucket_rgb[idx][3] += weight

    best_idx = max(range(24), key=lambda i: buckets[i])
    if buckets[best_idx] <= 0.0:
        return FALLBACK_ACCENT

    w = bucket_rgb[best_idx][3]
    r_avg = bucket_rgb[best_idx][0] / w
    g_avg = bucket_rgb[best_idx][1] / w
    b_avg = bucket_rgb[best_idx][2] / w
    h, s, v = colorsys.rgb_to_hsv(r_avg, g_avg, b_avg)
    s = max(0.45, min(0.85, s))
    v = max(0.68, min(0.92, v))
    ro, go, bo = colorsys.hsv_to_rgb(h, s, v)
    return f"{int(round(ro * 255)):02X}{int(round(go * 255)):02X}{int(round(bo * 255)):02X}"


def write_spim_atomic(path: Path, width: int, height: int, cf: int, bgra_bytes: bytes,
                      flags: int = 0) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    header = struct.pack("<4sHHHH", SPIM_MAGIC, width, height, cf, flags)
    tmp = path.with_suffix(path.suffix + ".tmp")
    with open(tmp, "wb") as fh:
        fh.write(header)
        fh.write(bgra_bytes)
        fh.flush()
        os.fsync(fh.fileno())
    os.replace(tmp, path)


def spim_has_flags(path: Path, want_flags: int) -> bool:
    try:
        with open(path, "rb") as fh:
            hdr = fh.read(12)
        if len(hdr) != 12:
            return False
        magic, _w, _h, _cf, flags = struct.unpack("<4sHHHH", hdr)
        return magic == SPIM_MAGIC and flags == want_flags
    except OSError:
        return False


def rgba_to_lvgl_bgra(img: Image.Image) -> bytes:
    rgba = img.convert("RGBA")
    r, g, b, a = rgba.split()
    return Image.merge("RGBA", (b, g, r, a)).tobytes()


def make_circle_cover(square: Image.Image, size: int) -> bytes:
    resized = square.resize((size, size), Image.Resampling.LANCZOS).convert("RGBA")
    # 4x supersampled antialiased circular alpha mask
    mask_hi = Image.new("L", (size * 4, size * 4), 0)
    draw = ImageDraw.Draw(mask_hi)
    draw.ellipse((0, 0, size * 4 - 1, size * 4 - 1), fill=255)
    mask = mask_hi.resize((size, size), Image.Resampling.LANCZOS)
    resized.putalpha(mask)
    return rgba_to_lvgl_bgra(resized)


def make_full_circle_cover(square: Image.Image, size: int = 360) -> bytes:
    """Full-brightness crisp circular cover art on pure black corners (for full-screen spin)."""
    resized = square.resize((size, size), Image.Resampling.LANCZOS).convert("RGB")
    mask_hi = Image.new("L", (size * 2, size * 2), 0)
    draw = ImageDraw.Draw(mask_hi)
    draw.ellipse((0, 0, size * 2 - 1, size * 2 - 1), fill=255)
    mask = mask_hi.resize((size, size), Image.Resampling.LANCZOS)
    black = Image.new("RGB", (size, size), (0, 0, 0))
    composited = Image.composite(resized, black, mask)
    return rgba_to_lvgl_bgra(composited.convert("RGBA"))


def make_dimmed_bg(square: Image.Image, size: int = 360) -> bytes:
    """Crisp full-round cover backdrop, lightly softened and dimmed for white-text contrast
    even on very bright album covers (no heavy blur)."""
    bg = square.resize((size, size), Image.Resampling.LANCZOS).convert("RGB")
    bg = bg.filter(ImageFilter.GaussianBlur(radius=1.2))
    bg = ImageEnhance.Contrast(bg).enhance(0.92)
    bg = ImageEnhance.Brightness(bg).enhance(0.38)

    # Smooth dark scrim strongest behind title/artist/controls (center/lower-middle) and rim.
    scrim = Image.new("L", (size, size), 255)
    cx = cy = (size - 1) / 2.0
    max_r = size * 0.50
    px = scrim.load()
    for y in range(size):
        yf = y / float(size - 1)
        # Extra darkening across the middle-lower text & button zone (0.30..0.85).
        band = 0.0
        if 0.22 <= yf <= 0.90:
            t = (yf - 0.56) / 0.34
            band = max(0.0, 1.0 - t * t) * 0.26
        dy = y - cy
        dy2 = dy * dy
        for x in range(size):
            dx = x - cx
            dist = (dx * dx + dy2) ** 0.5
            edge_t = max(0.0, min(1.0, (dist / max_r - 0.62) / 0.38))
            keep = 1.0 - band - 0.42 * edge_t * edge_t
            px[x, y] = int(max(0.28, min(1.0, keep)) * 255)

    dark = Image.new("RGB", (size, size), (8, 9, 12))
    composited = Image.composite(bg, dark, scrim)
    return rgba_to_lvgl_bgra(composited.convert("RGBA"))


def bake_cover_assets(art_root: Path, art_bytes: bytes) -> tuple[str, str, int]:
    cover_hash = hashlib.sha1(art_bytes).hexdigest()[:16]
    cover_dir = art_root / cover_hash
    accent_file = cover_dir / "accent.txt"

    c56 = cover_dir / "c56.spim"
    c120 = cover_dir / "c120.spim"
    c360 = cover_dir / "c360.spim"
    bg360 = cover_dir / "bg360.spim"

    have_circles = c56.is_file() and c120.is_file() and accent_file.is_file()
    have_c360 = c360.is_file()
    have_bg = bg360.is_file() and spim_has_flags(bg360, SPIM_BG_STYLE_VER)
    if have_circles and have_c360 and have_bg:
        accent = accent_file.read_text("ascii").strip()
        if len(accent) == 6:
            return cover_hash, accent, 0

    img = Image.open(io.BytesIO(art_bytes))
    img = ImageOps.exif_transpose(img).convert("RGB")
    square = ImageOps.fit(img, (360, 360), method=Image.Resampling.LANCZOS, centering=(0.5, 0.5))

    accent = extract_accent(square)
    written = 0

    if not have_circles:
        for size in (56, 120):
            out_path = cover_dir / f"c{size}.spim"
            data = make_circle_cover(square, size)
            write_spim_atomic(out_path, size, size, LV_IMG_CF_TRUE_COLOR_ALPHA, data, flags=0)
            written += 12 + len(data)
        tmp_accent = accent_file.with_suffix(".tmp")
        tmp_accent.write_text(accent + "\n", encoding="ascii")
        os.replace(tmp_accent, accent_file)
    else:
        saved = accent_file.read_text("ascii").strip()
        if len(saved) == 6:
            accent = saved

    if not have_c360:
        c360_data = make_full_circle_cover(square, 360)
        write_spim_atomic(c360, 360, 360, LV_IMG_CF_TRUE_COLOR, c360_data, flags=0)
        written += 12 + len(c360_data)

    if not have_bg:
        bg_data = make_dimmed_bg(square, 360)
        write_spim_atomic(bg360, 360, 360, LV_IMG_CF_TRUE_COLOR, bg_data, flags=SPIM_BG_STYLE_VER)
        written += 12 + len(bg_data)

    return cover_hash, accent, written


def scan_audio_files(music_root: Path) -> list[Path]:
    found: list[Path] = []
    for root, dirs, files in os.walk(music_root):
        dirs[:] = sorted(
            d for d in dirs if not d.startswith(".") and d.lower() not in SKIP_DIRS
        )
        for name in sorted(files):
            if name.startswith("."):
                continue
            p = Path(root) / name
            if p.suffix.lower() in AUDIO_EXTS:
                found.append(p)
    return found


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Build Spotiplay library.idx and pre-baked cover assets (read-only on music)."
    )
    parser.add_argument("--music", required=True, type=Path, help="Path to Music folder")
    parser.add_argument("--out", required=True, type=Path, help="Path to Spotiplay data folder")
    args = parser.parse_args()

    music_root = args.music.resolve()
    out_dir = args.out.resolve()
    if not music_root.is_dir():
        print(f"Music directory not found: {music_root}", file=sys.stderr)
        return 1

    art_root = out_dir / "art"
    out_dir.mkdir(parents=True, exist_ok=True)
    art_root.mkdir(parents=True, exist_ok=True)

    files = scan_audio_files(music_root)
    print(f"Scanning {len(files)} audio files in {music_root} ...")

    cover_cache: dict[str, tuple[str, str]] = {}
    lines = ["SPOTIPLAY_IDX 1"]
    total_art_bytes = 0
    unique_covers = set()

    for path in files:
        rel_path = path.relative_to(music_root).as_posix()
        track_id = fnv1a_64(rel_path)
        title, artist, album, duration_ms, sample_rate, art_bytes = read_track_info(path)

        cover_hash = ""
        accent = FALLBACK_ACCENT
        if art_bytes:
            raw_key = hashlib.sha1(art_bytes).hexdigest()
            if raw_key in cover_cache:
                cover_hash, accent = cover_cache[raw_key]
            else:
                try:
                    cover_hash, accent, bytes_written = bake_cover_assets(art_root, art_bytes)
                    cover_cache[raw_key] = (cover_hash, accent)
                    total_art_bytes += bytes_written
                    unique_covers.add(cover_hash)
                except Exception as exc:
                    print(f"WARN: cover bake failed for {rel_path}: {exc}", file=sys.stderr)

        lrc_path = find_lrc(path)
        lrc_rel = lrc_path.relative_to(music_root).as_posix() if lrc_path else ""

        fields = [
            "TRACK",
            track_id,
            escape_field(rel_path),
            escape_field(title),
            escape_field(artist),
            escape_field(album),
            str(duration_ms),
            str(sample_rate),
            cover_hash,
            accent,
            escape_field(lrc_rel),
        ]
        lines.append("\t".join(fields))

    idx_path = out_dir / "library.idx"
    tmp_path = idx_path.with_suffix(".idx.tmp")
    payload = ("\n".join(lines) + "\n").encode("utf-8")
    with open(tmp_path, "wb") as fh:
        fh.write(payload)
        fh.flush()
        os.fsync(fh.fileno())
    os.replace(tmp_path, idx_path)

    print(
        f"Done: {len(files)} tracks, {len(unique_covers)} new unique covers, "
        f"{total_art_bytes / (1024 * 1024):.1f} MiB written -> {idx_path}"
    )
    print("Note: playlists.dat and state.dat were not modified.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
