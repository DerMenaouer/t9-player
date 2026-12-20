# t9-player

A lightweight, offline MP3 audio & podcast player with synchronized `.srt` subtitle/lyrics display and instant time-jump seeking, built in native C for MediaTek MRE Devices including Series 30+ feature phones (tested on the **Nokia 210** and **Nokia 6300 (Clone)** Series 30+, MRE SDK V3.0.00).

## Credits
* Built upon the MediaTek MRE application boilerplate from **[RDZDX/textvp_v2](https://github.com/RDZDX/textvp_v2)** by RDZDX.
* The audio player engine, playlist navigation, playback state persistence, UI, and themes in `t9-player` were written by [DerMenaouer](https://github.com/DerMenaouer).

## Download
- **Download [`t9-player.vxp`](https://github.com/DerMenaouer/t9-player/raw/refs/heads/main/t9-player.vxp)** — Before running it on a Series 30+ phone, get your SIM card's IMSI number (from SIM Card Info Android App) then sign the `.vxp` with it in [vxpatch](https://vxpatch.luxferre.top/), then copy the patched file directly to your microSD card (`E:\Apps\t9-player.vxp`) and launch from your phone's file manager or Apps menu.

## Top Features
- **Dual Library Folders (`Audio` & `Podcasts`):** Recursively scans `E:\Audio\` and `E:\Podcasts\` (including subfolders), sorts tracks alphabetically, and switches between libraries with one keypress.
- **Synchronized `.srt` Lyrics & Transcripts:** Automatically loads matching `.srt` files (`track.srt` alongside `track.mp3`) with full UTF-8 support (accented characters, umlauts `ä, ö, ü, ß`), binary-search timestamp seeking, and live 2-line word-wrapped display.
- **Fast Byte-Sliced Seeking & Exact `HH:MM:SS` Jump:** Instant 4KB MP3 header duration parser (CBR & Xing/Info/VBRI VBR) paired with progressive segment slicing (`2 min` fast jump $\rightarrow$ `15 min` continuous playback) so long audiobooks and podcasts seek in under a second.
- **Multi-Track Bookmarking:** Automatically saves your exact playback timestamp (`ms`), volume level, and theme across tracks in `E:\t9-player_pos.dat` and resumes where you left off on launch.
- **Dark, Night & Light Themes**: High-contrast Dark Mode (default), warm low-blue **Night Mode** (dim amber on pure black for eye comfort in the dark), and Light Mode cycled on the fly.
- **Fast T9 / Keypad Navigation:** Type any track number directly in the playlist to jump straight to it, or enter an exact `HH:MM:SS` timestamp in Now Playing.

## Screenshots

| Track List (`E:\Audio` / `E:\Podcasts`), Now Playing & Synced `.srt` Lyrics |
| :---: | 
| ![Track List](listen.png) |

## Screen Size & Target Platform
- **Tested Devices:** Nokia 210, Nokia 6300 (MediaTek Series 30+ MRE devices)
- **Display Resolution:** `240 × 320` pixels (QVGA portrait)
- **Runtime:** MRE SDK V3.0.00 (`t9-player.vxp`)

## SD Card Folder Structure

Place the compiled `.vxp` app and your `.mp3` / `.srt` files on your microSD card (`E:\`) as follows:

```text
E:\
├── Apps\                      # Application files
│   └── t9-player.vxp          # Compiled MRE application
├── t9-player_pos.dat          # Auto-generated playback bookmark database
├── t9-player_seg.mp3          # Auto-generated temporary seek slice (do not delete while playing)
├── Audio\                     # Music & audio tracks (supports subfolders)
│   ├── song.mp3
│   └── song.srt               # Optional synchronized lyrics/subtitles
└── Podcasts\                  # Podcasts & audiobooks (supports subfolders)
    ├── episode_01.mp3
    └── episode_01.srt         # Optional synchronized transcript
```
## Keybinds

### 1. Track List Mode
| Key | Action |
| :--- | :--- |
| **Up** / **Down** | Previous / Next track |
| **`*` (Star)** / **`#` (Pound)** | Jump up / down by **10 tracks** |
| **0 – 9** | Type track number for direct jump |
| **OK** | Play selected (or typed) track |
| **Left Softkey** | Switch folder (**`E:\Audio`** $\leftrightarrow$ **`E:\Podcasts`**) |
| **Right** | Return to **Now Playing** screen (when a track is active) |
| **Right Softkey** | Backspace typed track number, or save bookmark and exit |

### 2. Now Playing Mode
| Key | Action |
| :--- | :--- |
| **1** | **Go to Apps while listening** ( **If you have t9-launcher.vxp on SD card (`E:\`)** ) |
| **OK** or **5** | **Play** / **Pause** |
| **Up** / **Down** | Volume **Up** / **Down** (`0` – `6`) |
| **4** / **6** | Previous / Next track |
| **7** / **9** | Seek backward / forward |
| **0** | Open **`HH:MM:SS` Direct Time Jump** overlay |
| **`*` (Star)** | Toggle `.srt` lyrics/subtitles (**On** / **Off**) |
| **`#` (Pound)** | Cycle theme (**Dark** $\rightarrow$ **Night** $\rightarrow$ **Light**) |
| **Left Softkey** or **Left** | Return to **Track List** |
| **Right Softkey** | Save bookmark and exit |

### 3. `HH:MM:SS` Time Jump Mode
| Key | Action |
| :--- | :--- |
| **0 – 9** | Enter digit at cursor and advance |
| **Left** or **4** | Move cursor left |
| **Right** or **6** | Move cursor right |
| **OK** | Jump to entered timestamp |
| **Right Softkey** | Cancel and return to **Now Playing** |
