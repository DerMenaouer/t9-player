#include "t9-player.h"
#include "vmpromng.h"

#ifndef MRE_SCREEN_START_X
#define MRE_SCREEN_START_X 0
#endif
#ifndef MRE_SCREEN_START_Y
#define MRE_SCREEN_START_Y 0
#endif

#define HDR_IO_BUF_SIZE     4096
#define MAX_SCAN_DIRS       32

#ifndef VM_AUDIO_VOLUME_MEDIA
#define VM_AUDIO_VOLUME_MEDIA 0
#endif

#ifndef VM_DEVICE_SPEAKER2
#define VM_DEVICE_SPEAKER2 1
#endif

#define RGB565(r, g, b) ((VMUINT16)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | (((b) & 0xF8) >> 3)))

/* Theme states: 0 = Light, 1 = Dark, 2 = Night (Warm Dim Amber) */
enum {
    THEME_LIGHT = 0,
    THEME_DARK  = 1,
    THEME_NIGHT = 2
};

/* Warm low-blue amber text for night reading (zero harsh white/blue glare) */
#define NIGHT_BG_COLOR  RGB565(0, 0, 0)
#define NIGHT_FG_COLOR  RGB565(136, 88, 24)

/* ---------------- Global State ---------------- */
VMINT layer_hdl[1];
static VMUINT8 *buffer = NULL;
static int My_screen_width = 0;
static int My_screen_height = 0;

/* Static buffers in BSS (0 bytes on MRE's ~8KB task stack) */
static VMUINT8 g_hdr_buf[HDR_IO_BUF_SIZE];
static VMWCHAR g_scan_dirs[MAX_SCAN_DIRS][MAX_FILENAME_LEN];
static AudBookmarkRecord g_bm_cache[MAX_BOOKMARKS];

/* UI & Theme State */
static int g_ui_mode = UI_MODE_LIST;
static int g_dark_mode = THEME_DARK;
static int g_folder_mode = FOLDER_AUDIO;

/* Playlist State */
static TrackEntry g_tracks[MAX_TRACKS];
static int g_track_count = 0;
static int g_list_sel = 0;
static int g_list_scroll = 0;
static char g_num_buf[6] = {0};
static int g_num_len = 0;

/* Audio & Seek State */
static VMWCHAR g_cur_path[MAX_PATH_LEN];
static VMWCHAR g_cur_title[MAX_FILENAME_LEN];
static int g_playing_idx = -1;
static int g_play_state = PLAY_STATE_STOPPED;
static VMUINT g_cur_ms = 0;
static VMUINT g_dur_ms = 0;
static int g_is_seeking = 0;

static VMINT g_volume = 5;
static VMINT g_interrupt_hdl = 0;
static VMINT g_ui_timer = -1;
static int g_unsaved_ticks = 0;
static int g_dirty_save = 0;

/* Mode 2: HH:MM:SS Direct Time Jump State */
static int g_jump_digits[6] = {0, 0, 0, 0, 0, 0};
static int g_jump_cursor = 0;

/* Forward Declarations */
void handle_sysevt(VMINT message, VMINT param);
void handle_keyevt(VMINT event, VMINT keycode);
static void redraw_ui(void);
static void start_track_at(int index, VMUINT start_ms);
static void save_audio_bookmark(void);

/* ============================================================================
 * Theme, Font & Path Helpers
 * ============================================================================ */

static VMUINT16 get_bg_color(void) {
    if (g_dark_mode == THEME_LIGHT) return VM_COLOR_WHITE;
    if (g_dark_mode == THEME_NIGHT) return NIGHT_BG_COLOR;
    return VM_COLOR_BLACK;
}

static VMUINT16 get_fg_color(void) {
    if (g_dark_mode == THEME_LIGHT) return VM_COLOR_BLACK;
    if (g_dark_mode == THEME_NIGHT) return NIGHT_FG_COLOR;
    return VM_COLOR_WHITE;
}

static VMINT get_line_height(void) {
    VMINT h = vm_graphic_get_character_height();
    return (h > 0 ? h : 14) + LINE_GAP;
}

static void apply_media_audio_profile(void) {
    vm_audio_set_volume_type(VM_AUDIO_VOLUME_MEDIA);
    vm_set_volume(g_volume);
}

static void create_auto_full_path_name(VMWSTR result, VMWSTR fname) {
    VMCHAR drv_a[8];
    VMWCHAR drv_w[8];
    VMINT drv = vm_get_removable_driver();
    if (drv < 0) drv = vm_get_system_driver();
    sprintf(drv_a, "%c:\\", drv);
    vm_ascii_to_ucs2(drv_w, sizeof(drv_w), drv_a);
    vm_wstrcpy(result, drv_w);
    vm_wstrcat(result, fname);
}

static void launch_reader_app(void) {
    VMWCHAR rel_w[48];
    VMWCHAR app_path[MAX_PATH_LEN];
    save_audio_bookmark();
    vm_ascii_to_ucs2(rel_w, sizeof(rel_w), "t9-launcher.vxp");
    create_auto_full_path_name(app_path, rel_w);
    vm_start_app(app_path, 0, 1);
}

static void get_folder_prefix(VMWSTR out_dir) {
    VMWCHAR sub[32];
    if (g_folder_mode != FOLDER_PODCASTS) g_folder_mode = FOLDER_AUDIO;
    vm_ascii_to_ucs2(sub, sizeof(sub), (g_folder_mode == FOLDER_PODCASTS) ? "Podcasts\\" : "Audio\\");
    create_auto_full_path_name(out_dir, sub);
}

static void build_track_full_path(int index, VMWSTR out_path) {
    get_folder_prefix(out_path);
    vm_wstrcat(out_path, g_tracks[index].name);
}

static VMWSTR get_track_display_name(VMWSTR rel_name) {
    VMWSTR p = rel_name, last_slash = NULL;
    for (; *p != 0; p++) {
        if (*p == L'\\' || *p == L'/') last_slash = p + 1;
    }
    return (last_slash && *last_slash != 0) ? last_slash : rel_name;
}

static void format_short_track_title(VMWSTR out_w, int max_chars) {
    int len = vm_wstrlen(g_cur_title);
    int copy_len;
    if (max_chars <= 0) return;
    if (len >= 4 && g_cur_title[len - 4] == L'.' &&
        (g_cur_title[len - 3] == L'm' || g_cur_title[len - 3] == L'M') &&
        (g_cur_title[len - 2] == L'p' || g_cur_title[len - 2] == L'P') &&
        g_cur_title[len - 1] == L'3') {
        len -= 4;
    }
    if (len <= 0) {
        vm_ascii_to_ucs2(out_w, (max_chars + 1) * sizeof(VMWCHAR), "T9 PLAYER");
        return;
    }
    copy_len = (len > max_chars) ? max_chars : len;
    vm_wstrncpy(out_w, g_cur_title, copy_len);
    out_w[copy_len] = 0;
}

static void format_hms(VMUINT ms, char *out_buf) {
    VMUINT s = ms / 1000U;
    VMUINT h = s / 3600U;
    if (h > 99U) h = 99U;
    sprintf(out_buf, "%02u:%02u:%02u", h, (s % 3600U) / 60U, s % 60U);
}

static void format_sys_clock(char *out_buf) {
    vm_time_t now;
    memset(&now, 0, sizeof(now));
    if (vm_get_time(&now) == 0) sprintf(out_buf, "%02d:%02d", now.hour, now.min);
    else strcpy(out_buf, "--:--");
}

/* ============================================================================
 * Instant 4KB MP3 Header Duration Parser (CBR + Xing/Info/VBRI VBR)
 * ============================================================================ */

static VMUINT32 read_be32(const VMUINT8 *p) {
    return ((VMUINT32)p[0] << 24) | ((VMUINT32)p[1] << 16) |
           ((VMUINT32)p[2] << 8)  | (VMUINT32)p[3];
}

static VMUINT calc_mp3_duration_ms(VMWSTR path) {
    static const VMUINT16 br_v1_l3[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static const VMUINT16 br_v2_l3[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    static const VMUINT16 sr_table[4][4] = {
        {11025, 12000, 8000, 0}, {0, 0, 0, 0}, {22050, 24000, 16000, 0}, {44100, 48000, 32000, 0}
    };

    VMFILE f;
    VMUINT fsize = 0, nread = 0, pos = 0;
    VMUINT8 hdr[10];
    int i;

    f = vm_file_open(path, MODE_READ, FALSE);
    if (f < 0) return 0;

    vm_file_getfilesize(f, &fsize);
    if (fsize < 128) { vm_file_close(f); return 0; }

    vm_file_read(f, hdr, 10, &nread);
    if (nread == 10 && hdr[0] == 'I' && hdr[1] == 'D' && hdr[2] == '3') {
        pos = 10U + (((VMUINT)(hdr[6] & 0x7F) << 21) | ((VMUINT)(hdr[7] & 0x7F) << 14) |
                     ((VMUINT)(hdr[8] & 0x7F) << 7)  |  (VMUINT)(hdr[9] & 0x7F));
        if (hdr[5] & 0x10) pos += 10U;
    }
    if (pos >= fsize) pos = 0;

    vm_file_seek(f, (VMINT)pos, BASE_BEGIN);
    vm_file_read(f, g_hdr_buf, HDR_IO_BUF_SIZE, &nread);
    vm_file_close(f);

    for (i = 0; i + 40 < (int)nread; i++) {
        if (g_hdr_buf[i] == 0xFF && (g_hdr_buf[i + 1] & 0xE0) == 0xE0) {
            int ver_id   = (g_hdr_buf[i + 1] >> 3) & 0x03;
            int layer    = (g_hdr_buf[i + 1] >> 1) & 0x03;
            int br_idx   = (g_hdr_buf[i + 2] >> 4) & 0x0F;
            int sr_idx   = (g_hdr_buf[i + 2] >> 2) & 0x03;
            int chan_mod = (g_hdr_buf[i + 3] >> 6) & 0x03;
            VMUINT bitrate, srate, spf, data_off;
            VMUINT32 frames = 0;

            if (ver_id == 1 || layer != 1 || br_idx == 0 || br_idx == 15 || sr_idx == 3) continue;
            bitrate = (ver_id == 3) ? br_v1_l3[br_idx] : br_v2_l3[br_idx];
            srate   = sr_table[ver_id][sr_idx];
            spf     = (ver_id == 3) ? 1152U : 576U;
            if (bitrate == 0 || srate == 0) continue;

            data_off = pos + (VMUINT)i;

            {
                int side = (ver_id == 3) ? ((chan_mod == 3) ? 17 : 32) : ((chan_mod == 3) ? 9 : 17);
                int xoff = i + 4 + side;
                if (xoff + 12 <= (int)nread &&
                    (!memcmp(&g_hdr_buf[xoff], "Xing", 4) || !memcmp(&g_hdr_buf[xoff], "Info", 4)) &&
                    (read_be32(&g_hdr_buf[xoff + 4]) & 0x01U)) {
                    frames = read_be32(&g_hdr_buf[xoff + 8]);
                } else if (i + 54 <= (int)nread && !memcmp(&g_hdr_buf[i + 36], "VBRI", 4)) {
                    frames = read_be32(&g_hdr_buf[i + 50]);
                }
            }

            if (frames > 0) {
                return (VMUINT)(((unsigned long long)frames * spf * 1000ULL) / srate);
            }
            if (fsize > data_off) {
                return (VMUINT)(((unsigned long long)(fsize - data_off) * 8ULL) / bitrate);
            }
        }
    }
    return 0;
}

/* ============================================================================
 * Binary Bookmark Persistence (E:\t9-player_pos.dat)
 * ============================================================================ */

static void get_bookmark_path(VMWSTR out_path) {
    VMWCHAR fname[32];
    vm_ascii_to_ucs2(fname, sizeof(fname), "t9-player_pos.dat");
    create_auto_full_path_name(out_path, fname);
}

static void sync_current_time(void) {
    if (g_play_state == PLAY_STATE_PLAYING && !g_is_seeking) {
        VMINT t = vm_audio_get_time();
        if (t >= 0) {
            g_cur_ms = (VMUINT)t;
        }
        if (g_dur_ms > 0 && g_cur_ms > g_dur_ms) g_cur_ms = g_dur_ms;
    }
}

static void save_audio_bookmark(void) {
    VMWCHAR bm_path[MAX_PATH_LEN], tmp_path[MAX_PATH_LEN], tmp_name[32];
    VMFILE f_in, f_out;
    VMUINT nread = 0, written = 0;
    AudBookmarkHeader hdr;
    AudBookmarkRecord cur, item;
    int existing = 0, kept = 0, i;

    if (g_cur_path[0] == 0) return;
    sync_current_time();

    memset(&cur, 0, sizeof(cur));
    vm_wstrcpy(cur.file_path, g_cur_path);
    cur.position_ms = g_cur_ms;
    cur.duration_ms = g_dur_ms;
    cur.dark_mode = g_dark_mode;
    cur.volume = g_volume;

    get_bookmark_path(bm_path);
    vm_ascii_to_ucs2(tmp_name, sizeof(tmp_name), "t9-player_pos.tmp");
    create_auto_full_path_name(tmp_path, tmp_name);

    f_in = vm_file_open(bm_path, MODE_READ, TRUE);
    if (f_in >= 0) {
        memset(&hdr, 0, sizeof(hdr));
        vm_file_read(f_in, &hdr, sizeof(hdr), &nread);
        if (nread == sizeof(hdr) && hdr.magic == AUD_BOOKMARK_MAGIC && hdr.count > 0) {
            existing = (hdr.count > MAX_BOOKMARKS) ? MAX_BOOKMARKS : hdr.count;
            for (i = 0; i < existing && kept < (MAX_BOOKMARKS - 1); i++) {
                memset(&item, 0, sizeof(item));
                vm_file_read(f_in, &item, sizeof(item), &nread);
                if (nread != sizeof(item)) break;
                if (item.file_path[0] != 0 && vm_wstrcmp(item.file_path, cur.file_path) != 0) {
                    g_bm_cache[kept++] = item;
                }
            }
        }
        vm_file_close(f_in);
    }

    f_out = vm_file_open(tmp_path, MODE_CREATE_ALWAYS_WRITE, TRUE);
    if (f_out < 0) return;

    hdr.magic = AUD_BOOKMARK_MAGIC;
    hdr.count = 1 + kept;
    vm_file_write(f_out, &hdr, sizeof(hdr), &written);
    vm_file_write(f_out, &cur, sizeof(cur), &written);
    for (i = 0; i < kept; i++) {
        vm_file_write(f_out, &g_bm_cache[i], sizeof(AudBookmarkRecord), &written);
    }

    vm_file_close(f_out);
    vm_file_delete(bm_path);
    vm_file_rename(tmp_path, bm_path);
    g_unsaved_ticks = 0;
    g_dirty_save = 0;
}

static VMINT load_bookmark_for_path(VMWSTR target_path, AudBookmarkRecord *out_rec) {
    VMWCHAR bm_path[MAX_PATH_LEN];
    VMFILE f_bm;
    VMUINT nread = 0;
    AudBookmarkHeader hdr;
    AudBookmarkRecord item;
    int count, i;

    get_bookmark_path(bm_path);
    f_bm = vm_file_open(bm_path, MODE_READ, TRUE);
    if (f_bm < 0) return 0;

    memset(&hdr, 0, sizeof(hdr));
    vm_file_read(f_bm, &hdr, sizeof(hdr), &nread);
    if (nread != sizeof(hdr) || hdr.magic != AUD_BOOKMARK_MAGIC || hdr.count <= 0) {
        vm_file_close(f_bm);
        return 0;
    }

    count = (hdr.count > MAX_BOOKMARKS) ? MAX_BOOKMARKS : hdr.count;
    for (i = 0; i < count; i++) {
        memset(&item, 0, sizeof(item));
        vm_file_read(f_bm, &item, sizeof(item), &nread);
        if (nread != sizeof(item)) break;
        if (target_path == NULL || vm_wstrcmp(item.file_path, target_path) == 0) {
            VMFILE f_chk = vm_file_open(item.file_path, MODE_READ, FALSE);
            if (f_chk >= 0) {
                vm_file_close(f_chk);
                *out_rec = item;
                vm_file_close(f_bm);
                return 1;
            }
        }
    }
    vm_file_close(f_bm);
    return 0;
}

/* ============================================================================
 * Recursive Folder Scanning & Alphabetical Sorting
 * ============================================================================ */

static int is_mp3_filename(const VMWCHAR *wname) {
    int len = vm_wstrlen((VMWSTR)wname);
    return (len >= 5 && wname[len - 4] == L'.' &&
            (wname[len - 3] == L'm' || wname[len - 3] == L'M') &&
            (wname[len - 2] == L'p' || wname[len - 2] == L'P') &&
            wname[len - 1] == L'3');
}

static void sort_tracks_alpha(void) {
    int i, j;
    for (i = 1; i < g_track_count; i++) {
        TrackEntry tmp = g_tracks[i];
        for (j = i - 1; j >= 0 && vm_wstrcmp(g_tracks[j].name, tmp.name) > 0; j--) {
            g_tracks[j + 1] = g_tracks[j];
        }
        g_tracks[j + 1] = tmp;
    }
}

static void scan_current_folder(void) {
    VMWCHAR base_dir[MAX_PATH_LEN], pattern[MAX_PATH_LEN], wild[8], slash[4], full[MAX_PATH_LEN];
    struct vm_fileinfo_ext info;
    VMINT hdl;
    int head = 0, tail = 1, i;

    g_track_count = 0;
    g_list_sel = 0;
    g_list_scroll = 0;
    g_num_len = 0;
    g_num_buf[0] = '\0';
    g_scan_dirs[0][0] = 0;

    get_folder_prefix(base_dir);
    vm_ascii_to_ucs2(wild, sizeof(wild), "*.*");
    vm_ascii_to_ucs2(slash, sizeof(slash), "\\");

    while (head < tail && g_track_count < MAX_TRACKS) {
        const VMWCHAR *rel_dir = g_scan_dirs[head++];
        int rel_len = vm_wstrlen((VMWSTR)rel_dir);

        vm_wstrcpy(pattern, base_dir);
        if (rel_len > 0) vm_wstrcat(pattern, (VMWSTR)rel_dir);
        vm_wstrcat(pattern, wild);

        hdl = vm_find_first_ext(pattern, &info);
        if (hdl >= 0) {
            do {
                int name_len = vm_wstrlen(info.filefullname);
                if (info.filefullname[0] == L'.' &&
                    (info.filefullname[1] == 0 || (info.filefullname[1] == L'.' && info.filefullname[2] == 0))) {
                    continue;
                }
                if (info.attributes & VM_FS_ATTR_DIR) {
                    if (tail < MAX_SCAN_DIRS && rel_len + name_len + 2 < MAX_FILENAME_LEN) {
                        vm_wstrcpy(g_scan_dirs[tail], (VMWSTR)rel_dir);
                        vm_wstrcat(g_scan_dirs[tail], info.filefullname);
                        vm_wstrcat(g_scan_dirs[tail], slash);
                        tail++;
                    }
                } else if (is_mp3_filename(info.filefullname) &&
                           rel_len + name_len < MAX_FILENAME_LEN) {
                    vm_wstrcpy(g_tracks[g_track_count].name, (VMWSTR)rel_dir);
                    vm_wstrcat(g_tracks[g_track_count].name, info.filefullname);
                    g_tracks[g_track_count].size = (VMUINT)info.filesize;
                    g_track_count++;
                }
            } while (vm_find_next_ext(hdl, &info) >= 0 && g_track_count < MAX_TRACKS);
            vm_find_close_ext(hdl);
        }
    }

    if (g_track_count > 1) sort_tracks_alpha();

    g_playing_idx = -1;
    if (g_cur_path[0] != 0) {
        for (i = 0; i < g_track_count; i++) {
            build_track_full_path(i, full);
            if (vm_wstrcmp(full, g_cur_path) == 0) {
                g_playing_idx = i;
                g_list_sel = i;
                break;
            }
        }
    }
}

/* ============================================================================
 * Direct Streaming Playback (vm_audio_play_file_ex)
 * ============================================================================ */

static void audio_play_cb(VMINT result);

static VMINT start_dsp_at_target(VMUINT target_ms) {
    VMINT ret;
    g_is_seeking = (target_ms > 0) ? 1 : 0;
    if (g_is_seeking) redraw_ui();

    vm_audio_stop(NULL);
    vm_audio_set_volume_type(VM_AUDIO_VOLUME_MEDIA);

    if (target_ms > 0) {
        ret = vm_audio_play_file_ex(g_cur_path, target_ms, VM_DEVICE_SPEAKER2, audio_play_cb);
    } else {
        ret = vm_audio_play_file(g_cur_path, audio_play_cb);
    }

    g_is_seeking = 0;
    return ret;
}

static void resume_or_restart_current(void) {
    if (g_cur_path[0] == 0) return;
    if (vm_audio_resume(audio_play_cb) == VM_AUDIO_SUCCEED ||
        start_dsp_at_target(g_cur_ms) == VM_AUDIO_SUCCEED) {
        apply_media_audio_profile();
        g_play_state = PLAY_STATE_PLAYING;
    }
}

static void audio_play_cb(VMINT result) {
    if (result == VM_AUDIO_RESULT_END_OF_FILE) {
        g_cur_ms = 0;
        save_audio_bookmark();

        if (g_track_count > 0 && g_playing_idx >= 0) {
            start_track_at((g_playing_idx + 1) % g_track_count, 0);
        } else {
            g_play_state = PLAY_STATE_STOPPED;
        }
        redraw_ui();
    } else if (result == VM_AUDIO_RESULT_INTERRUPT) {
        sync_current_time();
        g_play_state = PLAY_STATE_INTERRUPTED;
        save_audio_bookmark();
        redraw_ui();
    } else if (result == VM_AUDIO_RESULT_INTERRUPT_RESUME && g_play_state == PLAY_STATE_INTERRUPTED) {
        resume_or_restart_current();
        redraw_ui();
    }
}

static void audio_interrupt_cb(VMINT handle, VMINT result) {
    (void)handle;
    audio_play_cb(result);
}

static void start_track_at(int index, VMUINT start_ms) {
    if (index < 0 || index >= g_track_count || vm_audio_is_calling()) return;

    vm_audio_stop(NULL);
    build_track_full_path(index, g_cur_path);
    vm_wstrcpy(g_cur_title, get_track_display_name(g_tracks[index].name));
    g_playing_idx = index;
    g_list_sel = index;

    g_dur_ms = calc_mp3_duration_ms(g_cur_path);
    if (g_dur_ms == 0) {
        VMINT dur_raw = vm_audio_duration(g_cur_path);
        if (dur_raw > 0) {
            g_dur_ms = (dur_raw > 100000) ? (VMUINT)dur_raw : ((VMUINT)dur_raw * 1000U);
        }
    }

    if (g_dur_ms > 2000U && start_ms >= g_dur_ms) start_ms = g_dur_ms - 2000U;
    g_cur_ms = start_ms;

    if (start_dsp_at_target(g_cur_ms) == VM_AUDIO_SUCCEED) {
        apply_media_audio_profile();
        g_play_state = PLAY_STATE_PLAYING;
        g_dirty_save = 1;
    } else {
        g_play_state = PLAY_STATE_STOPPED;
    }
}

static void seek_to_ms(VMUINT target_ms) {
    if (g_cur_path[0] == 0 || vm_audio_is_calling()) return;
    if (g_dur_ms > 1000U && target_ms >= g_dur_ms) target_ms = g_dur_ms - 1000U;
    g_cur_ms = target_ms;

    if (g_play_state == PLAY_STATE_PLAYING || g_play_state == PLAY_STATE_PAUSED) {
        if (start_dsp_at_target(g_cur_ms) == VM_AUDIO_SUCCEED) {
            apply_media_audio_profile();
            g_play_state = PLAY_STATE_PLAYING;
        } else {
            g_play_state = PLAY_STATE_STOPPED;
        }
    }
    g_dirty_save = 1;
}

static void seek_relative_ms(VMINT delta_ms) {
    VMINT next_ms;
    sync_current_time();
    next_ms = (VMINT)g_cur_ms + delta_ms;
    seek_to_ms((VMUINT)(next_ms < 0 ? 0 : next_ms));
}

/* ============================================================================
 * UI Refresh Timer
 * ============================================================================ */

static void ui_timer_cb(VMINT tid) {
    (void)tid;
    if (g_play_state == PLAY_STATE_PLAYING && !g_is_seeking) {
        sync_current_time();
        if (g_dirty_save || ++g_unsaved_ticks >= 15) save_audio_bookmark();
        if (g_ui_mode == UI_MODE_PLAYING && layer_hdl[0] != -1) {
            redraw_ui();
        }
    }
}

static void set_ui_timer(int enable) {
    if (enable && g_ui_timer < 0) {
        g_ui_timer = vm_create_timer(1000, ui_timer_cb);
    } else if (!enable && g_ui_timer >= 0) {
        vm_delete_timer(g_ui_timer);
        g_ui_timer = -1;
    }
}

/* ============================================================================
 * Rendering: Mode 0 (Track List), Mode 1 (Now Playing), Mode 2 (00:00:00 Jump)
 * ============================================================================ */

static void draw_ascii_at(int x, int y, const char *str, VMUINT16 color) {
    VMWCHAR wbuf[64];
    vm_ascii_to_ucs2(wbuf, sizeof(wbuf), (VMSTR)str);
    vm_graphic_textout(buffer, x, y, wbuf, vm_wstrlen(wbuf), color);
}

static void draw_centered_ascii(int y, const char *str, VMUINT16 color) {
    VMWCHAR wbuf[64];
    vm_ascii_to_ucs2(wbuf, sizeof(wbuf), (VMSTR)str);
    vm_graphic_textout(buffer, (My_screen_width - vm_graphic_get_string_width(wbuf)) / 2,
                       y, wbuf, vm_wstrlen(wbuf), color);
}

static void draw_bar_w(int y, int h, int text_y, VMWSTR left_w, const char *right_ascii) {
    VMUINT16 bg = get_bg_color(), fg = get_fg_color();
    vm_graphic_fill_rect(buffer, 0, y, My_screen_width, h, fg, fg);
    if (left_w && left_w[0]) {
        vm_graphic_textout(buffer, MARGIN_LEFT, text_y, left_w, vm_wstrlen(left_w), bg);
    }
    if (right_ascii && right_ascii[0]) {
        VMWCHAR wbuf[64];
        vm_ascii_to_ucs2(wbuf, sizeof(wbuf), (VMSTR)right_ascii);
        vm_graphic_textout(buffer, My_screen_width - MARGIN_RIGHT - vm_graphic_get_string_width(wbuf),
                           text_y, wbuf, vm_wstrlen(wbuf), bg);
    }
}

static void draw_bar(int y, int h, int text_y, const char *left_ascii, const char *right_ascii) {
    VMWCHAR lw[64];
    lw[0] = 0;
    if (left_ascii && left_ascii[0]) {
        vm_ascii_to_ucs2(lw, sizeof(lw), (VMSTR)left_ascii);
    }
    draw_bar_w(y, h, text_y, lw, right_ascii);
}

static void draw_state_icon(int x, int y, VMUINT16 color) {
    int r;
    if (g_is_seeking) {
        /* Hourglass (9x13) */
        vm_graphic_line(buffer, x, y, x + 8, y, color);
        vm_graphic_line(buffer, x, y + 12, x + 8, y + 12, color);
        for (r = 0; r < 6; r++) {
            vm_graphic_line(buffer, x + 1 + r / 2, y + 1 + r, x + 7 - r / 2, y + 1 + r, color);
            vm_graphic_line(buffer, x + 1 + r / 2, y + 11 - r, x + 7 - r / 2, y + 11 - r, color);
        }
    } else if (g_play_state == PLAY_STATE_PLAYING) {
        /* Pause bars || (9x11) shown while playing */
        vm_graphic_fill_rect(buffer, x, y + 1, 3, 11, color, color);
        vm_graphic_fill_rect(buffer, x + 6, y + 1, 3, 11, color, color);
    } else if (g_play_state == PLAY_STATE_PAUSED || g_play_state == PLAY_STATE_INTERRUPTED) {
        /* Play triangle |> (7x13) shown while paused */
        for (r = 0; r < 6; r++) {
            vm_graphic_line(buffer, x, y + r, x + r, y + r, color);
            vm_graphic_line(buffer, x, y + 12 - r, x + r, y + 12 - r, color);
        }
        vm_graphic_line(buffer, x, y + 6, x + 6, y + 6, color);
    } else {
        /* Stop square [] (10x10) */
        vm_graphic_fill_rect(buffer, x, y + 1, 10, 10, color, color);
    }
}

static void draw_track_list(void) {
    VMUINT16 bg = get_bg_color(), fg = get_fg_color();
    VMINT line_h = get_line_height();
    VMINT hdr_h = line_h + 4, list_top = hdr_h + 2;
    int visible_rows = (My_screen_height - 19 - list_top) / line_h;
    char hdr_r[24], ftr_l[40];
    int i;

    if (visible_rows < 1) visible_rows = 1;
    if (g_list_sel < g_list_scroll) g_list_scroll = g_list_sel;
    else if (g_list_sel >= g_list_scroll + visible_rows) g_list_scroll = g_list_sel - visible_rows + 1;

    vm_font_set_font_size(VM_SMALL_FONT);
    vm_graphic_fill_rect(buffer, 0, 0, My_screen_width, My_screen_height, bg, bg);

    sprintf(hdr_r, "%d/%d", (g_track_count > 0) ? (g_list_sel + 1) : 0, g_track_count);
    draw_bar(0, hdr_h, 2, (g_folder_mode == FOLDER_PODCASTS) ? "E:\\Podcasts" : "E:\\Audio", hdr_r);

    if (g_track_count == 0) {
        draw_ascii_at(MARGIN_LEFT, list_top + 12, "No .mp3 files found.", fg);
        draw_ascii_at(MARGIN_LEFT, list_top + 12 + line_h, "Press LSK to switch folder", fg);
    } else {
        for (i = 0; i < visible_rows && (g_list_scroll + i) < g_track_count; i++) {
            int idx = g_list_scroll + i;
            int y = list_top + i * line_h;
            int is_sel = (idx == g_list_sel);
            VMUINT16 row_bg = is_sel ? fg : bg, row_fg = is_sel ? bg : fg;
            char num_prefix[16];
            VMWCHAR wnum[16];

            if (is_sel) vm_graphic_fill_rect(buffer, 0, y - 1, My_screen_width, line_h, row_bg, row_bg);
            sprintf(num_prefix, "%s%d. ", (idx == g_playing_idx) ? ">" : "", idx + 1);
            vm_ascii_to_ucs2(wnum, sizeof(wnum), num_prefix);
            vm_graphic_textout(buffer, MARGIN_LEFT, y, wnum, vm_wstrlen(wnum), row_fg);
            vm_graphic_textout(buffer, MARGIN_LEFT + vm_graphic_get_string_width(wnum), y,
                               g_tracks[idx].name, vm_wstrlen(g_tracks[idx].name), row_fg);
        }
    }

    if (g_num_len > 0) {
        sprintf(ftr_l, "Jump #: %s_", g_num_buf);
        draw_bar(My_screen_height - 17, 17, My_screen_height - 15, ftr_l, "OK:Go");
    } else {
        draw_bar(My_screen_height - 17, 17, My_screen_height - 15,
                 "LSK:Dir  *#:+-10", (g_playing_idx >= 0) ? ">:Play" : "OK:Play");
    }
    vm_graphic_flush_layer(layer_hdl, 1);
}

static void draw_now_playing(void) {
    VMUINT16 bg = get_bg_color(), fg = get_fg_color();
    VMINT line_h = get_line_height();
    int max_w = My_screen_width - MARGIN_LEFT - MARGIN_RIGHT;
    int time_y = (My_screen_height / 2) - 24;
    int bar_y = time_y + 44;
    char hdr_r[16], cur_s[16], dur_s[16], info_s[48];
    VMWCHAR hdr_l_w[20], wcur[32];
    int icon_w = g_is_seeking ? 9 : ((g_play_state == PLAY_STATE_PAUSED || g_play_state == PLAY_STATE_INTERRUPTED) ? 7 : 9);
    int icon_gap = 7, cur_w, block_x;

    sync_current_time();

    vm_font_set_font_size(VM_SMALL_FONT);
    vm_graphic_fill_rect(buffer, 0, 0, My_screen_width, My_screen_height, bg, bg);

    format_short_track_title(hdr_l_w, 15);
    format_sys_clock(hdr_r);
    draw_bar_w(0, line_h + 4, 2, hdr_l_w, hdr_r);

    format_hms(g_cur_ms, cur_s);
    format_hms(g_dur_ms, dur_s);

    vm_font_set_font_size(VM_LARGE_FONT);
    vm_ascii_to_ucs2(wcur, sizeof(wcur), cur_s);
    cur_w = vm_graphic_get_string_width(wcur);
    block_x = (My_screen_width - (icon_w + icon_gap + cur_w)) / 2;
    draw_state_icon(block_x, time_y + 4, fg);
    vm_graphic_textout(buffer, block_x + icon_w + icon_gap, time_y, wcur, vm_wstrlen(wcur), fg);

    vm_font_set_font_size(VM_SMALL_FONT);
    sprintf(info_s, "/ %s", dur_s);
    draw_centered_ascii(time_y + 23, info_s, fg);

    vm_graphic_rect(buffer, MARGIN_LEFT, bar_y, max_w, 8, fg);
    if (g_dur_ms > 0) {
        int fill_w = (int)(((long long)(max_w - 2) * g_cur_ms) / g_dur_ms);
        if (fill_w > max_w - 2) fill_w = max_w - 2;
        if (fill_w > 0) vm_graphic_fill_rect(buffer, MARGIN_LEFT + 1, bar_y + 1, fill_w, 6, fg, fg);
    }

    sprintf(info_s, "Vol:%d/6", g_volume);
    draw_ascii_at(MARGIN_LEFT, My_screen_height - 36, info_s, fg);

    draw_bar(My_screen_height - 17, 17, My_screen_height - 15, "0:Jump 1:Apps", "LSK:List");
    vm_graphic_flush_layer(layer_hdl, 1);
}

static void draw_jump_overlay(void) {
    VMUINT16 bg = get_bg_color(), fg = get_fg_color();
    char dur_s[16], max_info[32], d_str[4];
    VMWCHAR wbuf[16];
    int box_w = 22, box_h = 28, gap = 3;
    int x = (My_screen_width - ((box_w * 6) + (gap * 5) + 16)) / 2;
    int y = (My_screen_height / 2) - 18, i;

    vm_font_set_font_size(VM_SMALL_FONT);
    vm_graphic_fill_rect(buffer, 0, 0, My_screen_width, My_screen_height, bg, bg);
    draw_bar(0, get_line_height() + 4, 2, "JUMP TO TIME", "HH:MM:SS");

    format_hms(g_dur_ms, dur_s);
    sprintf(max_info, "Duration: %s", dur_s);
    draw_centered_ascii(y - 24, max_info, fg);

    vm_font_set_font_size(VM_LARGE_FONT);
    for (i = 0; i < 6; i++) {
        int active = (i == g_jump_cursor);
        VMUINT16 b_bg = active ? fg : bg, b_fg = active ? bg : fg;
        vm_graphic_fill_rect(buffer, x, y, box_w, box_h, b_bg, b_bg);
        vm_graphic_rect(buffer, x, y, box_w, box_h, fg);
        sprintf(d_str, "%d", g_jump_digits[i]);
        vm_ascii_to_ucs2(wbuf, sizeof(wbuf), d_str);
        vm_graphic_textout(buffer, x + (box_w - vm_graphic_get_string_width(wbuf)) / 2, y + 4, wbuf, 1, b_fg);
        x += box_w + gap;
        if (i == 1 || i == 3) {
            draw_ascii_at(x, y + 4, ":", fg);
            x += 8;
        }
    }

    draw_bar(My_screen_height - 17, 17, My_screen_height - 15, "0-9:Set  OK:Jump", "RSK:Back");
    vm_graphic_flush_layer(layer_hdl, 1);
}

static void redraw_ui(void) {
    if (layer_hdl[0] == -1) return;
    if (g_ui_mode == UI_MODE_LIST) draw_track_list();
    else if (g_ui_mode == UI_MODE_PLAYING) draw_now_playing();
    else draw_jump_overlay();
}

/* ============================================================================
 * MRE Entry Point & System Events
 * ============================================================================ */

static void stop_and_exit(void) {
    save_audio_bookmark();
    vm_audio_stop(NULL);
    vm_audio_stop_all();
    vm_exit_app();
}

static int path_is_in_podcasts(const VMWCHAR *path) {
    int i;
    for (i = 0; path[i] != 0; i++) {
        if ((path[i] == L'\\' || path[i] == L'/') &&
            (path[i + 1] == L'P' || path[i + 1] == L'p') &&
            (path[i + 2] == L'o' || path[i + 2] == L'O') &&
            (path[i + 3] == L'd' || path[i + 3] == L'D') &&
            (path[i + 4] == L'c' || path[i + 4] == L'C') &&
            (path[i + 5] == L'a' || path[i + 5] == L'A') &&
            (path[i + 6] == L's' || path[i + 6] == L'S') &&
            (path[i + 7] == L't' || path[i + 7] == L'T') &&
            (path[i + 8] == L's' || path[i + 8] == L'S') &&
            (path[i + 9] == L'\\' || path[i + 9] == L'/')) {
            return 1;
        }
    }
    return 0;
}

void vm_main(void) {
    AudBookmarkRecord last_bm;
    VMWCHAR full[MAX_PATH_LEN];
    int has_bm, i;

    layer_hdl[0] = -1;
    My_screen_width = vm_graphic_get_screen_width();
    My_screen_height = vm_graphic_get_screen_height();

    vm_reg_sysevt_callback(handle_sysevt);
    vm_reg_keyboard_callback(handle_keyevt);
    g_interrupt_hdl = vm_audio_register_interrupt_callback(audio_interrupt_cb);

    vm_audio_terminate_background_play();
    vm_audio_stop_all();
    vm_midi_stop_all();
    apply_media_audio_profile();

    has_bm = load_bookmark_for_path(NULL, &last_bm);
    if (has_bm) {
        g_dark_mode = (last_bm.dark_mode >= THEME_LIGHT && last_bm.dark_mode <= THEME_NIGHT)
                      ? last_bm.dark_mode : THEME_DARK;
        if (last_bm.volume >= 0 && last_bm.volume <= 6) {
            g_volume = last_bm.volume;
            apply_media_audio_profile();
        }
        g_folder_mode = path_is_in_podcasts(last_bm.file_path) ? FOLDER_PODCASTS : FOLDER_AUDIO;
    }

    scan_current_folder();
    if (g_track_count == 0) {
        g_folder_mode = (g_folder_mode == FOLDER_AUDIO) ? FOLDER_PODCASTS : FOLDER_AUDIO;
        scan_current_folder();
    }

    if (has_bm) {
        for (i = 0; i < g_track_count; i++) {
            build_track_full_path(i, full);
            if (vm_wstrcmp(full, last_bm.file_path) == 0) {
                g_playing_idx = i;
                g_list_sel = i;
                vm_wstrcpy(g_cur_path, full);
                vm_wstrcpy(g_cur_title, get_track_display_name(g_tracks[i].name));
                g_cur_ms = last_bm.position_ms;
                g_dur_ms = calc_mp3_duration_ms(g_cur_path);
                if (g_dur_ms == 0) g_dur_ms = last_bm.duration_ms;
                g_play_state = PLAY_STATE_PAUSED;
                g_ui_mode = UI_MODE_PLAYING;
                break;
            }
        }
    }
}

void handle_sysevt(VMINT message, VMINT param) {
    (void)param;
    switch (message) {
        case VM_MSG_CREATE:
        case VM_MSG_ACTIVE:
            if (layer_hdl[0] == -1) {
                layer_hdl[0] = vm_graphic_create_layer(0, 0, My_screen_width, My_screen_height, -1);
                vm_graphic_set_clip(0, 0, My_screen_width, My_screen_height);
                buffer = vm_graphic_get_layer_buffer(layer_hdl[0]);
            }
            set_ui_timer(1);
            redraw_ui();
            break;
        case VM_MSG_PAINT:
            redraw_ui();
            break;
        case VM_MSG_INACTIVE:
            save_audio_bookmark();
            if (g_play_state != PLAY_STATE_PLAYING) {
                set_ui_timer(0);
            }
            if (layer_hdl[0] != -1) { vm_graphic_delete_layer(layer_hdl[0]); layer_hdl[0] = -1; }
            break;
        case VM_MSG_QUIT:
            save_audio_bookmark();
            set_ui_timer(0);
            vm_audio_stop(NULL);
            vm_audio_stop_all();
            if (g_interrupt_hdl != 0) { vm_audio_clear_interrupt_callback(g_interrupt_hdl); g_interrupt_hdl = 0; }
            if (layer_hdl[0] != -1) { vm_graphic_delete_layer(layer_hdl[0]); layer_hdl[0] = -1; }
            break;
    }
}

/* ============================================================================
 * 3-Mode Keypad Handler
 * ============================================================================ */

void handle_keyevt(VMINT event, VMINT keycode) {
    int digit = (keycode >= VM_KEY_NUM0 && keycode <= VM_KEY_NUM9) ? (keycode - VM_KEY_NUM0) : -1;

    if (event != VM_KEY_EVENT_UP || g_is_seeking) return;

    /* ---------------- MODE 2: 00:00:00 Direct Time Jump Overlay ---------------- */
    if (g_ui_mode == UI_MODE_JUMP) {
        if (digit >= 0) {
            g_jump_digits[g_jump_cursor] = digit;
            if (g_jump_cursor < 5) g_jump_cursor++;
            redraw_ui();
        } else if (keycode == VM_KEY_LEFT || keycode == VM_KEY_NUM4) {
            if (g_jump_cursor > 0) g_jump_cursor--;
            redraw_ui();
        } else if (keycode == VM_KEY_RIGHT || keycode == VM_KEY_NUM6) {
            if (g_jump_cursor < 5) g_jump_cursor++;
            redraw_ui();
        } else if (keycode == VM_KEY_RIGHT_SOFTKEY) {
            g_ui_mode = UI_MODE_PLAYING;
            redraw_ui();
        } else if (keycode == VM_KEY_OK) {
            VMUINT hh = (VMUINT)(g_jump_digits[0] * 10 + g_jump_digits[1]);
            VMUINT mm = (VMUINT)(g_jump_digits[2] * 10 + g_jump_digits[3]);
            VMUINT ss = (VMUINT)(g_jump_digits[4] * 10 + g_jump_digits[5]);
            g_ui_mode = UI_MODE_PLAYING;
            seek_to_ms(((hh * 3600U) + (mm * 60U) + ss) * 1000U);
            redraw_ui();
        }
        return;
    }

    /* ---------------- MODE 1: Now Playing ---------------- */
    if (g_ui_mode == UI_MODE_PLAYING) {
        if (keycode == VM_KEY_LEFT_SOFTKEY || keycode == VM_KEY_LEFT) {
            g_ui_mode = UI_MODE_LIST;
            redraw_ui();
        } else if (keycode == VM_KEY_RIGHT_SOFTKEY) {
            stop_and_exit();
        } else if (keycode == VM_KEY_OK || keycode == VM_KEY_NUM5) {
            if (g_play_state == PLAY_STATE_PLAYING) {
                sync_current_time();
                vm_audio_pause(NULL);
                g_play_state = PLAY_STATE_PAUSED;
                save_audio_bookmark();
            } else if (g_play_state == PLAY_STATE_PAUSED && g_cur_path[0] != 0) {
                resume_or_restart_current();
            } else if (g_playing_idx >= 0) {
                start_track_at(g_playing_idx, g_cur_ms);
            }
            redraw_ui();
        } else if (keycode == VM_KEY_NUM1) {
            launch_reader_app();
        } else if (keycode == VM_KEY_POUND) {
            g_dark_mode = (g_dark_mode + 1) % 3;
            g_dirty_save = 1;
            redraw_ui();
        } else if (keycode == VM_KEY_NUM7) {
            seek_relative_ms(-(VMINT)SEEK_STEP_MS);
            redraw_ui();
        } else if (keycode == VM_KEY_NUM9) {
            seek_relative_ms((VMINT)SEEK_STEP_MS);
            redraw_ui();
        } else if (keycode == VM_KEY_NUM0) {
            memset(g_jump_digits, 0, sizeof(g_jump_digits));
            g_jump_cursor = 0;
            g_ui_mode = UI_MODE_JUMP;
            redraw_ui();
        } else if (keycode == VM_KEY_UP && g_volume < 6) {
            g_volume++;
            apply_media_audio_profile();
            g_dirty_save = 1;
            redraw_ui();
        } else if (keycode == VM_KEY_DOWN && g_volume > 0) {
            g_volume--;
            apply_media_audio_profile();
            g_dirty_save = 1;
            redraw_ui();
        } else if ((keycode == VM_KEY_NUM4 || keycode == VM_KEY_NUM6) && g_track_count > 0) {
            int base = (g_playing_idx >= 0) ? g_playing_idx : g_list_sel;
            int step = (keycode == VM_KEY_NUM6) ? 1 : (g_track_count - 1);
            start_track_at((base + step) % g_track_count, 0);
            redraw_ui();
        }
        return;
    }

    /* ---------------- MODE 0: Track List ---------------- */
    if (digit >= 0) {
        if (g_num_len < 4) {
            g_num_buf[g_num_len++] = (char)('0' + digit);
            g_num_buf[g_num_len] = '\0';
            redraw_ui();
        }
    } else if (keycode == VM_KEY_RIGHT_SOFTKEY) {
        if (g_num_len > 0) {
            g_num_buf[--g_num_len] = '\0';
            redraw_ui();
        } else {
            stop_and_exit();
        }
    } else if (keycode == VM_KEY_LEFT_SOFTKEY) {
        g_folder_mode = (g_folder_mode == FOLDER_AUDIO) ? FOLDER_PODCASTS : FOLDER_AUDIO;
        scan_current_folder();
        redraw_ui();
    } else if (keycode == VM_KEY_DOWN && g_track_count > 0) {
        g_list_sel = (g_list_sel + 1) % g_track_count;
        redraw_ui();
    } else if (keycode == VM_KEY_UP && g_track_count > 0) {
        g_list_sel = (g_list_sel - 1 + g_track_count) % g_track_count;
        redraw_ui();
    } else if (keycode == VM_KEY_STAR && g_track_count > 0) {
        g_list_sel = (g_list_sel > LIST_PAGE_STEP) ? (g_list_sel - LIST_PAGE_STEP) : 0;
        redraw_ui();
    } else if (keycode == VM_KEY_POUND && g_track_count > 0) {
        g_list_sel += LIST_PAGE_STEP;
        if (g_list_sel >= g_track_count) g_list_sel = g_track_count - 1;
        redraw_ui();
    } else if (keycode == VM_KEY_RIGHT && g_playing_idx >= 0) {
        g_ui_mode = UI_MODE_PLAYING;
        redraw_ui();
    } else if (keycode == VM_KEY_OK && g_track_count > 0) {
        VMWCHAR full[MAX_PATH_LEN];
        if (g_num_len > 0) {
            int target = atoi(g_num_buf) - 1;
            g_num_len = 0;
            g_num_buf[0] = '\0';
            g_list_sel = (target < 0) ? 0 : (target >= g_track_count ? g_track_count - 1 : target);
        }

        build_track_full_path(g_list_sel, full);
        g_ui_mode = UI_MODE_PLAYING;

        if (vm_wstrcmp(full, g_cur_path) == 0) {
            if (g_play_state == PLAY_STATE_PAUSED) resume_or_restart_current();
        } else {
            AudBookmarkRecord rec;
            VMUINT resume_ms = load_bookmark_for_path(full, &rec) ? rec.position_ms : 0;
            start_track_at(g_list_sel, resume_ms);
        }
        redraw_ui();
    }
}
