// Audio-only playback: demux -> hardware audio decoder -> audio out.
#include "music.h"

#include <string.h>

#define LOG_TAG "music"
#include <log/log.h>

#include <mpi_clock.h>
#include <mpi_demux.h>
#include <mpi_sys.h>

#include "adec2ao.h"
#include "awdmx.h"

// music_finished() is polled by the UI loop; give up on a drained stream that
// never reports end-of-file after this many polls without progress.
#define STALL_POLLS 200

static AwdmxContext_t *dmx;
static Adec2AoContext_t *aa;
static bool sys_ready;
static bool paused;
static int last_position;
static int stall_count;

static void on_demux_eof(void *context) {
    (void)context;
    if (aa)
        adec2ao_setAdecEof(aa);
}

bool music_start(const char *path) {
    char file[MUSIC_MAX_PATH];

    music_stop();

    if (strlen(path) >= sizeof(file))
        return false;
    strcpy(file, path);

    MPP_SYS_CONF_S conf;
    memset(&conf, 0, sizeof(conf));
    conf.nAlignWidth = 32;
    AW_MPI_SYS_SetConf(&conf);
    AW_MPI_SYS_Init();
    sys_ready = true;

    aa = adec2ao_initSys();
    if (!aa)
        goto failed;

    dmx = awdmx_open_audio(file, on_demux_eof, NULL);
    if (!dmx || dmx->audioNum <= 0) {
        LOGE("cannot open %s", file);
        goto failed;
    }

    AdecParams_t params;
    memset(&params, 0, sizeof(params));
    params.clkChn = dmx->clkChn;
    params.dmxChn = dmx->dmxChn;
    params.codecType = dmx->aCodecType;
    params.channels = dmx->channels ? dmx->channels : AUDIO_defChannels;
    params.bitsPerSample = dmx->bitsPerSample ? dmx->bitsPerSample : AUDIO_defSampleBits;
    params.sampleRate = dmx->sampleRate;

    if (adec2ao_prepare(aa, &params) != SUCCESS) {
        LOGE("cannot set up audio for %s", file);
        goto failed;
    }

    adec2ao_start(aa);
    awdmx_start(dmx);
    paused = false;
    last_position = 0;
    stall_count = 0;
    return true;

failed:
    music_stop();
    return false;
}

void music_stop(void) {
    if (dmx)
        awdmx_stop(dmx);
    if (aa) {
        adec2ao_stop(aa);
        adec2ao_deinitSys(aa);
        aa = NULL;
    }
    if (dmx) {
        awdmx_close(dmx);
        dmx = NULL;
    }
    if (sys_ready) {
        AW_MPI_SYS_Exit();
        sys_ready = false;
    }
    paused = false;
}

void music_pause(bool pause) {
    if (!dmx || !aa || pause == paused)
        return;

    if (pause) {
        awdmx_pause(dmx);
        adec2ao_pause(aa);
    } else {
        adec2ao_start(aa);
        awdmx_start(dmx);
    }
    paused = pause;
}

void music_get_time(int *position_ms, int *duration_ms) {
    int position = last_position;
    if (dmx && dmx->clkChn >= 0)
        AW_MPI_CLOCK_GetCurrentMediaTime(dmx->clkChn, &position);
    *position_ms = position > 0 ? position : 0;
    *duration_ms = dmx ? (int)dmx->msDuration : 0;
}

bool music_finished(void) {
    if (!dmx || !aa || paused)
        return false;

    int position, duration;
    music_get_time(&position, &duration);

    if (awdmx_isEOF(dmx)) {
        adec2ao_checkEof(aa);
        if (adec2ao_isEOF(aa))
            return true;
        stall_count = (position == last_position) ? stall_count + 1 : 0;
        if (stall_count > STALL_POLLS)
            return true;
    }
    last_position = position;
    return false;
}
