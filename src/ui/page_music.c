// Plays the audio files in /mnt/extsd/Music through the headphone jack.
// Each folder inside Music is a playlist. Playback continues in the background
// and takes priority over video source audio.
//
// At the end of a playlist it either repeats or moves to the next one.
//
// Controls: dial = move, dial click = play/pause (or change a setting row),
// Func click = next track, Func long press = stop, dial long press = leave (music keeps playing).
#include "page_music.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include <log/log.h>
#include <minIni.h>

#include "../conf/ui.h"
#include "common.hh"
#include "core/dvr.h"
#include "core/settings.h"
#include "lang/language.h"
#include "player/music.h"
#include "ui/page_common.h"
#include "ui/ui_style.h"
#include "util/system.h"

#define MUSIC_DIR      "/mnt/extsd/Music"
#define MUSIC_MAX      500
#define FOLDER_MAX     64
#define ROWS           10
#define HEADER_ROWS    2 // volume and end-of-playlist rows above the entries
// Volume steps 0..31 are the headphone amplifier. Steps above that also raise
// the DAC's digital level (1.5 dB per step), which only affects music and can
// distort on loud recordings.
#define VOLUME_LINE_MAX 31
#define VOLUME_MAX      39
#define VOLUME_DEFAULT  31
#define DAC_UNITY       160
#define HUD_TIMEOUT_MS  3000

// Page layout in pixels. The BoxPro screen is 720p, the goggles draw the menu in 1080p.
#if defined HDZBOXPRO
#define PAGE_W     780
#define PAGE_H     620
#define BODY_W     700
#define BODY_H     430
#define LINE_W     640
#define LINE_H     26
#define LINE_FONT  &lv_font_montserrat_18
#define HELP_FONT  &lv_font_montserrat_14
#define VOLUME_Y   30
#define END_Y      58
#define END_H      42
#define END_TEXT_Y 68
#define END_TEXT_W 230
#define END_TEXT_X 25
#define DROP_X     270
#define DROP_W     210
#define DROP_H     38
#define DROP_PAD   9
#define LIST_Y     108
#define HELP_Y     390
#define HELP_TEXT  "Click: open/play/pause   Func: next   Hold Func: stop   Hold Enter: exit (keeps playing)"
#else
#define PAGE_W     1142
#define PAGE_H     900
#define BODY_W     960
#define BODY_H     600
#define LINE_W     900
#define LINE_H     36
#define LINE_FONT  &lv_font_montserrat_26
#define HELP_FONT  &lv_font_montserrat_16
#define VOLUME_Y   44
#define END_Y      82
#define END_H      60
#define END_TEXT_Y 94
#define END_TEXT_W 320
#define END_TEXT_X 30
#define DROP_X     370
#define DROP_W     320
#define DROP_H     52
#define DROP_PAD   12
#define LIST_Y     150
#define HELP_Y     520
#define HELP_TEXT  "Click: open/play/pause   Func: next   Hold Func: stop   Hold dial: exit (keeps playing)"
#endif

typedef struct {
    char *name;
    bool is_dir;
} entry_t;

// What the page is showing
static char folder[FOLDER_MAX]; // "" = the Music folder itself
static entry_t entries[MUSIC_MAX];
static int entry_count;
static int cursor; // 0 = volume, 1 = end of playlist, then the entries
static int top;    // first entry shown

// What is playing; independent of what the page is showing
static char queue_folder[FOLDER_MAX];
static char *queue[MUSIC_MAX];
static int queue_count;
static int playing = -1; // index into queue

static bool is_paused;
static bool next_playlist_at_end; // false = repeat the playlist
static bool editing_volume;
static int volume = VOLUME_DEFAULT;
static int shown_second = -1;

static lv_obj_t *label_status;
static lv_obj_t *label_volume;
static lv_obj_t *label_end;
static lv_obj_t *end_highlight;
static lv_obj_t *end_dropdown; // same look as the rows of the Input page
static bool end_open;
static bool page_open; // entries are only listed while inside the page
static lv_obj_t *label_rows[ROWS];

// on-screen volume bar shown while flying
static lv_obj_t *hud;
static lv_obj_t *hud_label;
static lv_obj_t *hud_bar;
static lv_timer_t *hud_timer;
static int hud_saved_volume;

static void audio_cmd(const char *arg) {
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "%s %s", AUDIO_SEL_SH, arg);
    system_exec(cmd);
}

// Paused music hands the headphones back to the video source.
bool music_player_active(void) {
    return playing >= 0 && !is_paused;
}

static void apply_volume(void) {
    char cmd[64];
    const int line = volume < VOLUME_LINE_MAX ? volume : VOLUME_LINE_MAX;
    // recordings and video source audio are never boosted
    const int boost = (music_player_active() && volume > VOLUME_LINE_MAX) ? (volume - VOLUME_LINE_MAX) * 2 : 0;

    snprintf(cmd, sizeof(cmd), "amixer cset name='lineout volume' %d", line);
    system_exec(cmd);
    snprintf(cmd, sizeof(cmd), "amixer cset name='DAC volume' %d", DAC_UNITY + boost);
    system_exec(cmd);
}

void music_player_apply_volume(void) {
    apply_volume();
}

void music_player_route(void) {
    audio_cmd("out_on"); // also sets full volume, so apply ours afterwards
    apply_volume();
    audio_cmd("out_linein_off"); // music takes priority over source audio
    audio_cmd("out_dac_on");
}

static bool is_audio_file(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot)
        return false;
    return !strcasecmp(dot, ".mp3") || !strcasecmp(dot, ".wav") ||
           !strcasecmp(dot, ".aac") || !strcasecmp(dot, ".m4a");
}

// Full path of a file in a playlist folder ("" = Music itself)
static bool make_path(char *path, size_t size, const char *dir, const char *name) {
    const int len = snprintf(path, size, "%s%s%s%s%s", MUSIC_DIR,
                             dir[0] ? "/" : "", dir, name[0] ? "/" : "", name);
    return len > 0 && (size_t)len < size;
}

static int compare_entries(const void *a, const void *b) {
    const entry_t *x = a, *y = b;
    if (x->is_dir != y->is_dir)
        return x->is_dir ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

static void free_list(entry_t *list, int *count) {
    for (int i = 0; i < *count; i++)
        free(list[i].name);
    *count = 0;
}

static void free_entries(void) {
    free_list(entries, &entry_count);
}

static void add_entry(entry_t *list, int *count, const char *name, bool is_dir) {
    if (*count >= MUSIC_MAX)
        return;
    char *copy = strdup(name);
    if (copy) {
        list[*count].name = copy;
        list[*count].is_dir = is_dir;
        (*count)++;
    }
}

// Appends the folders and songs found in a playlist folder, sorted.
static void list_folder(const char *where, entry_t *list, int *count) {
    char path[MUSIC_MAX_PATH];
    if (!make_path(path, sizeof(path), where, ""))
        return;

    DIR *dir = opendir(path);
    if (!dir)
        return;

    const int first = *count;
    struct dirent *item;
    while ((item = readdir(dir))) {
        char full[MUSIC_MAX_PATH];
        struct stat st;
        if (item->d_name[0] == '.' ||
            !make_path(full, sizeof(full), where, item->d_name) || stat(full, &st) != 0)
            continue;

        if (S_ISDIR(st.st_mode)) {
            // only one level of folders
            if (!where[0] && strlen(item->d_name) < FOLDER_MAX)
                add_entry(list, count, item->d_name, true);
        } else if (is_audio_file(item->d_name)) {
            add_entry(list, count, item->d_name, false);
        }
    }
    closedir(dir);
    qsort(list + first, *count - first, sizeof(list[0]), compare_entries);
}

// Inside a playlist folder the first entry, "..", leads back.
static void scan_folder(void) {
    free_entries();
    if (folder[0])
        add_entry(entries, &entry_count, "..", true);
    list_folder(folder, entries, &entry_count);
}

static void update_status(void) {
    char text[MUSIC_MAX_PATH + 64];

    if (playing < 0) {
        snprintf(text, sizeof(text), "%s",
                 (entry_count || !page_open) ? _lang("Stopped") : _lang("No music found. Put files in the Music folder of the SD card."));
    } else {
        int position, duration;
        music_get_time(&position, &duration);
        snprintf(text, sizeof(text), "%s  %02d:%02d / %02d:%02d  %s%s%s",
                 is_paused ? _lang("Paused") : _lang("Playing"),
                 position / 60000, position / 1000 % 60,
                 duration / 60000, duration / 1000 % 60,
                 queue_folder, queue_folder[0] ? "/" : "", queue[playing]);
    }
    lv_label_set_text(label_status, text);
}

static bool is_playing_entry(const entry_t *entry) {
    if (playing < 0)
        return false;
    if (entry->is_dir)
        return !folder[0] && !strcmp(entry->name, queue_folder);
    return !strcmp(folder, queue_folder) && !strcmp(entry->name, queue[playing]);
}

static void update_list(void) {
    char text[MUSIC_MAX_PATH + 16];

    snprintf(text, sizeof(text), "%s %s: %d/%d%s", cursor == 0 ? ">" : "  ",
             _lang("Volume"), volume, VOLUME_MAX, editing_volume ? "  < >" : "");
    lv_label_set_text(label_volume, text);

    if (cursor == 1) {
        lv_obj_clear_flag(end_highlight, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_style(end_dropdown, &style_dropdown, LV_PART_MAIN);
    } else {
        lv_obj_add_flag(end_highlight, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_style(end_dropdown, &style_dropdown, LV_PART_MAIN);
    }
    if (!end_open)
        lv_dropdown_set_selected(end_dropdown, next_playlist_at_end);

    const int selected = cursor - HEADER_ROWS;
    if (selected >= 0) {
        if (selected < top)
            top = selected;
        if (selected >= top + ROWS)
            top = selected - ROWS + 1;
    }

    for (int i = 0; i < ROWS; i++) {
        const int index = top + i;
        if (index < entry_count) {
            const entry_t *entry = &entries[index];
            const bool back = !strcmp(entry->name, "..");
            snprintf(text, sizeof(text), "%s %s%s%s", cursor == index + HEADER_ROWS ? ">" : "  ",
                     is_playing_entry(entry) ? "* " : "",
                     back ? _lang("< Back") : entry->name,
                     entry->is_dir && !back ? "/" : "");
            lv_label_set_text(label_rows[i], text);
        } else {
            lv_label_set_text(label_rows[i], "");
        }
    }
    update_status();
}

static void free_queue(void) {
    for (int i = 0; i < queue_count; i++)
        free(queue[i]);
    queue_count = 0;
}

void music_player_stop(void) {
    if (playing < 0)
        return;
    music_stop();
    playing = -1;
    is_paused = false;
    free_queue();
    dvr_refresh_line_out(); // give the headphones back to the video source
    update_list();
}

// Plays the given queue position, skipping any file that cannot be opened.
static void play(int index) {
    const bool was_audible = music_player_active();
    const bool was_loaded = playing >= 0;

    music_stop();
    for (int i = 0; i < queue_count; i++) {
        const int candidate = (index + i) % queue_count;
        char path[MUSIC_MAX_PATH];
        if (make_path(path, sizeof(path), queue_folder, queue[candidate]) && music_start(path)) {
            playing = candidate;
            is_paused = false;
            shown_second = -1;
            if (!was_audible)
                dvr_refresh_line_out();
            return;
        }
        LOGE("skipping unplayable file %s", queue[candidate]);
    }
    playing = -1;
    free_queue();
    is_paused = false;
    if (was_loaded)
        dvr_refresh_line_out();
}

// The files of the folder on screen become the playlist.
static void play_from_folder(int selected) {
    int start = 0;

    free_queue();
    for (int i = 0; i < entry_count; i++) {
        if (entries[i].is_dir)
            continue;
        char *copy = strdup(entries[i].name);
        if (!copy)
            continue;
        if (i == selected)
            start = queue_count;
        queue[queue_count++] = copy;
    }
    strcpy(queue_folder, folder);
    play(start);
}

// Replaces the queue with the songs of the playlist after this one. The loose
// songs in Music come first, then the folders by name, then round again.
static bool load_next_playlist(void) {
    static entry_t root[MUSIC_MAX];
    static entry_t songs[MUSIC_MAX];
    int root_count = 0, song_count = 0;
    bool found = false;

    list_folder("", root, &root_count);

    // position of the current playlist: -1 is Music itself, otherwise a folder
    int current = -1;
    for (int i = 0; queue_folder[0] && i < root_count; i++) {
        if (root[i].is_dir && !strcmp(root[i].name, queue_folder))
            current = i;
    }

    for (int step = 1; !found && step <= root_count + 1; step++) {
        const int slot = (current + 1 + step) % (root_count + 1) - 1;
        if (slot >= 0 && !root[slot].is_dir)
            continue;
        const char *name = slot < 0 ? "" : root[slot].name;

        list_folder(name, songs, &song_count);
        for (int i = 0; i < song_count; i++) {
            if (songs[i].is_dir)
                continue;
            if (!found) {
                free_queue();
                strcpy(queue_folder, name);
                found = true;
            }
            char *copy = strdup(songs[i].name);
            if (copy)
                queue[queue_count++] = copy;
        }
        free_list(songs, &song_count);
    }
    free_list(root, &root_count);
    return found && queue_count > 0;
}

// The song after this one, following the end-of-playlist setting.
static void play_next(void) {
    if (next_playlist_at_end && playing == queue_count - 1 && load_next_playlist())
        play(0);
    else if (queue_count)
        play((playing + 1) % queue_count);
    update_list();
}

static void toggle_pause(void) {
    is_paused = !is_paused;
    music_pause(is_paused);
    dvr_refresh_line_out();
    update_list();
}

static void open_end_dropdown(void) {
    end_open = true;
    lv_dropdown_open(end_dropdown);
    lv_obj_t *const list = lv_dropdown_get_list(end_dropdown);
    lv_obj_add_style(list, &style_dropdown, LV_PART_MAIN);
    lv_obj_set_style_text_font(list, UI_PAGE_TEXT_FONT, 0);
    lv_obj_set_style_text_color(list, lv_color_make(0, 0, 0), LV_PART_SELECTED | LV_STATE_CHECKED);
}

static void close_end_dropdown(bool keep) {
    if (keep) {
        next_playlist_at_end = lv_dropdown_get_selected(end_dropdown) == 1;
        ini_putl("music", "next_playlist", next_playlist_at_end, SETTING_INI);
    }
    end_open = false;
    lv_event_send(end_dropdown, LV_EVENT_RELEASED, NULL);
    lv_dropdown_close(end_dropdown);
}

static void open_folder(const char *name) {
    char previous[FOLDER_MAX];
    strcpy(previous, folder);

    if (!strcmp(name, ".."))
        folder[0] = '\0';
    else
        snprintf(folder, sizeof(folder), "%s", name);
    scan_folder();
    top = 0;
    // inside a folder, start on the first song rather than on "< Back"
    cursor = entry_count ? HEADER_ROWS + ((folder[0] && entry_count > 1) ? 1 : 0) : 0;

    // coming back: put the cursor on the folder we just left
    for (int i = 0; previous[0] && i < entry_count; i++) {
        if (entries[i].is_dir && !strcmp(entries[i].name, previous))
            cursor = i + HEADER_ROWS;
    }
}

static lv_obj_t *create_line(lv_obj_t *parent, int y) {
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, LINE_FONT, 0);
    lv_obj_set_style_text_color(label, lv_color_make(255, 255, 255), 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_size(label, LINE_W, LINE_H);
    lv_obj_set_pos(label, 10, y);
    lv_label_set_text(label, "");
    return label;
}

static lv_obj_t *page_music_create(lv_obj_t *parent, panel_arr_t *arr) {
    char buf[64];
    lv_obj_t *page = lv_menu_page_create(parent, NULL);
    lv_obj_clear_flag(page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(page, PAGE_W, PAGE_H);
    lv_obj_add_style(page, &style_subpage, LV_PART_MAIN);
    lv_obj_set_style_pad_top(page, 46, 0);

    lv_obj_t *section = lv_menu_section_create(page);
    lv_obj_add_style(section, &style_submenu, LV_PART_MAIN);
    lv_obj_set_size(section, PAGE_W, PAGE_H - 6);

    snprintf(buf, sizeof(buf), "%s:", _lang("Music"));
    create_text(NULL, section, false, buf, LV_MENU_ITEM_BUILDER_VARIANT_2);

    lv_obj_t *cont = lv_obj_create(section);
    lv_obj_set_size(cont, BODY_W, BODY_H);
    lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_style(cont, &style_context, LV_PART_MAIN);

    label_status = create_line(cont, 0);
    label_volume = create_line(cont, VOLUME_Y);

    end_highlight = lv_obj_create(cont);
    lv_obj_set_size(end_highlight, LINE_W, END_H);
    lv_obj_set_pos(end_highlight, 0, END_Y);
    lv_obj_clear_flag(end_highlight, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_style(end_highlight, &style_select, LV_PART_MAIN);
    lv_obj_add_flag(end_highlight, LV_OBJ_FLAG_HIDDEN);

    label_end = create_line(cont, END_TEXT_Y);
    lv_obj_set_pos(label_end, END_TEXT_X, END_TEXT_Y);
    lv_obj_set_width(label_end, END_TEXT_W);
    snprintf(buf, sizeof(buf), "%s:", _lang("When playlist ends"));
    lv_label_set_text(label_end, buf);

    end_dropdown = lv_dropdown_create(cont);
    snprintf(buf, sizeof(buf), "%s\n%s", _lang("Replay"), _lang("Next"));
    lv_dropdown_set_options(end_dropdown, buf);
    lv_obj_set_style_text_font(end_dropdown, UI_PAGE_TEXT_FONT, 0);
    lv_obj_set_style_shadow_width(end_dropdown, 0, 0);
    lv_obj_set_style_pad_top(end_dropdown, DROP_PAD, 0);
    lv_obj_set_size(end_dropdown, DROP_W, DROP_H);
    lv_obj_set_pos(end_dropdown, DROP_X, END_Y + 4);

    for (int i = 0; i < ROWS; i++)
        label_rows[i] = create_line(cont, LIST_Y + i * LINE_H);

    lv_obj_t *help = create_line(cont, HELP_Y);
    lv_obj_set_style_text_font(help, HELP_FONT, 0);
    lv_label_set_text(help, _lang(HELP_TEXT));
    return page;
}

static void page_music_enter(void) {
    page_open = true;
    // while music is playing, reopen the folder it is playing from
    strcpy(folder, playing >= 0 ? queue_folder : "");
    scan_folder();
    cursor = entry_count ? HEADER_ROWS : 0;
    top = 0;
    for (int i = 0; i < entry_count; i++) {
        if (!entries[i].is_dir && is_playing_entry(&entries[i]))
            cursor = i + HEADER_ROWS;
    }
    editing_volume = false;
    update_list();
}

static void page_music_exit(void) {
    page_open = false;
    if (end_open)
        close_end_dropdown(false);
    if (editing_volume)
        ini_putl("music", "volume", volume, SETTING_INI);
    editing_volume = false;
    free_entries();
    folder[0] = '\0';
    cursor = 0;
    top = 0;
    update_list();
}

static void page_music_on_roller(uint8_t key) {
    const int step = key == DIAL_KEY_UP ? 1 : -1;

    if (end_open) {
        uint32_t evt = (key == DIAL_KEY_DOWN) ? LV_KEY_UP : LV_KEY_DOWN;
        lv_event_send(end_dropdown, LV_EVENT_KEY, &evt);
        return;
    }

    if (editing_volume) {
        const int next = volume + step;
        if (next >= 0 && next <= VOLUME_MAX) {
            volume = next;
            apply_volume();
        }
    } else {
        const int total = entry_count + HEADER_ROWS;
        cursor = (cursor + step + total) % total;
    }
    update_list();
}

static void page_music_on_click(uint8_t key, int sel) {
    if (cursor == 0) {
        editing_volume = !editing_volume;
        if (!editing_volume)
            ini_putl("music", "volume", volume, SETTING_INI);
    } else if (cursor == 1) {
        if (end_open)
            close_end_dropdown(true);
        else
            open_end_dropdown();
    } else if (entries[cursor - HEADER_ROWS].is_dir) {
        open_folder(entries[cursor - HEADER_ROWS].name);
    } else if (is_playing_entry(&entries[cursor - HEADER_ROWS])) {
        toggle_pause();
    } else {
        play_from_folder(cursor - HEADER_ROWS);
    }
    update_list();
}

static void page_music_on_right_button(bool is_short) {
    if (!is_short)
        music_player_stop();
    else if (playing >= 0)
        play_next();
    update_list();
}

// Load the saved volume before the page is ever opened.
static void page_music_on_created(void) {
    volume = ini_getl("music", "volume", VOLUME_DEFAULT, SETTING_INI);
    if (volume < 0 || volume > VOLUME_MAX)
        volume = VOLUME_DEFAULT;
    next_playlist_at_end = ini_getl("music", "next_playlist", 0, SETTING_INI) != 0;
    apply_volume();
}

void music_player_next(void) {
    if (playing >= 0)
        play_next();
}

void music_player_toggle_pause(void) {
    if (playing >= 0)
        toggle_pause();
}

bool music_player_hud_active(void) {
    return hud && !lv_obj_has_flag(hud, LV_OBJ_FLAG_HIDDEN);
}

void music_player_hud_close(void) {
    if (!music_player_hud_active())
        return;
    lv_obj_add_flag(hud, LV_OBJ_FLAG_HIDDEN);
    lv_timer_pause(hud_timer);
    if (volume != hud_saved_volume)
        ini_putl("music", "volume", volume, SETTING_INI);
}

static void hud_timeout(lv_timer_t *timer) {
    (void)timer;
    music_player_hud_close();
}

static void hud_create(void) {
    // the top layer stays above the OSD and follows the video resolution
    hud = lv_obj_create(lv_layer_top());
    lv_obj_set_size(hud, 440, 80);
    lv_obj_clear_flag(hud, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(hud, lv_color_make(0, 0, 0), 0);
    lv_obj_set_style_bg_opa(hud, LV_OPA_70, 0);
    lv_obj_set_style_border_width(hud, 0, 0);
    lv_obj_set_style_pad_all(hud, 0, 0);
    lv_obj_add_flag(hud, LV_OBJ_FLAG_HIDDEN);

    hud_label = lv_label_create(hud);
    lv_obj_set_style_text_font(hud_label, &lv_font_montserrat_26, 0);
    lv_obj_set_style_text_color(hud_label, lv_color_make(255, 255, 255), 0);
    lv_obj_align(hud_label, LV_ALIGN_TOP_MID, 0, 8);

    hud_bar = lv_bar_create(hud);
    lv_obj_set_size(hud_bar, 390, 14);
    lv_obj_align(hud_bar, LV_ALIGN_BOTTOM_MID, 0, -14);

    hud_timer = lv_timer_create(hud_timeout, HUD_TIMEOUT_MS, NULL);
    lv_timer_pause(hud_timer);
}

// Shows the bar with the current volume and restarts its timeout.
static void hud_refresh(void) {
    char text[48];
    const int max = music_player_active() ? VOLUME_MAX : VOLUME_LINE_MAX;
    const int shown = volume < max ? volume : max;

    snprintf(text, sizeof(text), "%s %d/%d%s%s", _lang("Volume"), shown, max,
             shown > VOLUME_LINE_MAX ? " " : "", shown > VOLUME_LINE_MAX ? _lang("boost") : "");
    lv_label_set_text(hud_label, text);
    lv_bar_set_range(hud_bar, 0, max);
    lv_bar_set_value(hud_bar, shown, LV_ANIM_OFF);
    lv_obj_align(hud, LV_ALIGN_BOTTOM_MID, 0, -40);
    lv_obj_clear_flag(hud, LV_OBJ_FLAG_HIDDEN);
    lv_timer_reset(hud_timer);
    lv_timer_resume(hud_timer);
}

void music_player_volume_hud(void) {
    if (!hud)
        hud_create();
    if (!music_player_hud_active())
        hud_saved_volume = volume;
    hud_refresh();
}

void music_player_hud_roll(uint8_t key) {
    const int max = music_player_active() ? VOLUME_MAX : VOLUME_LINE_MAX;
    const int shown = volume < max ? volume : max;
    const int next = shown + (key == DIAL_KEY_UP ? 1 : -1);

    if (next >= 0 && next <= max) {
        volume = next;
        apply_volume();
        update_list();
    }
    hud_refresh();
}

// Runs on the main loop, whether or not the menu is shown.
static void page_music_on_update(uint32_t delta_ms) {
    if (playing < 0)
        return;

    if (music_finished()) {
        play_next();
        return;
    }

    int position, duration;
    music_get_time(&position, &duration);
    if (main_menu_is_shown() && position / 1000 != shown_second) {
        shown_second = position / 1000;
        update_status();
    }
}

page_pack_t pp_music = {
    .name = "Music",
    .create = page_music_create,
    .enter = page_music_enter,
    .exit = page_music_exit,
    .on_created = page_music_on_created,
    .on_update = page_music_on_update,
    .on_roller = page_music_on_roller,
    .on_click = page_music_on_click,
    .on_right_button = page_music_on_right_button,
};
