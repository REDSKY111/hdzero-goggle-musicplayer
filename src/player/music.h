#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>

// Longest path (including terminator) the demuxer wrapper can hold
#define MUSIC_MAX_PATH 128

// All functions must be called with lvgl_mutex held (i.e. from the UI).
bool music_start(const char *path);
void music_stop(void);
void music_pause(bool pause);
// true once the current track has played to its end
bool music_finished(void);
void music_get_time(int *position_ms, int *duration_ms);

#ifdef __cplusplus
}
#endif
