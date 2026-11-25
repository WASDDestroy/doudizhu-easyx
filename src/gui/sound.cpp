#include "sound.h"
#include "resource.h"

#include <windows.h>
#include <mmsystem.h>
#include <string.h>

/*
 * 所有声音都编译成 WAVE 资源，exe 单文件即可发声。
 * BGM 走一个常驻的 waveOut 循环播放；音效走一个小句柄池，
 * 这样每路声音都能有自己的音量，互不打断。
 */

#define SFX_SLOTS 6

typedef struct {
    const BYTE*   data;
    DWORD         size;
    WAVEFORMATEX  fmt;
    int           loaded;
} WaveClip;

typedef struct {
    HWAVEOUT  out;
    WAVEHDR   hdr;
    int       in_use;
    DWORD     started_ms;
} SfxSlot;

static const int k_sound_ids[SND_COUNT] = {
    IDW_SND_CLICK, IDW_SND_SELECT, IDW_SND_PLAY, IDW_SND_PASS,
    IDW_SND_BID, IDW_SND_TURN, IDW_SND_WIN, IDW_SND_LOSE,
    IDW_SND_DEAL, IDW_SND_ERROR, IDW_SND_BOMB, IDW_SND_ROCKET,
    IDW_SND_LANDLORD
};

static WaveClip g_clips[SND_COUNT];
static WaveClip g_bgm;

static HWAVEOUT g_bgm_out;
static WAVEHDR  g_bgm_hdr;
static int      g_bgm_started;

static SfxSlot  g_slots[SFX_SLOTS];

static int      g_ready;
static int      g_device_failed;
static int      g_music_volume = 70;
static int      g_sfx_volume   = 80;
static int      g_muted;

static int clamp_volume(int v)
{
    if (v < 0) return 0;
    if (v > 100) return 100;
    return v;
}

/* 0..100 -> waveOut 的 16 位左右声道音量 */
static DWORD volume_amp(int percent)
{
    DWORD v = (DWORD)(clamp_volume(percent) * 0xFFFF / 100);
    return (v << 16) | v;
}

/*
 * 在一个 RIFF/WAVE 资源里定位 fmt 与 data 块。资源内存常驻，指针不需要释放。
 */
static int load_wave_clip(int id, WaveClip* clip)
{
    HRSRC   hr;
    DWORD   total;
    HGLOBAL hg;
    const BYTE* p;
    DWORD   off;
    int     have_fmt = 0;

    if (!clip) return 0;
    memset(clip, 0, sizeof(*clip));

    hr = FindResourceA(NULL, MAKEINTRESOURCEA(id), "WAVE");
    if (!hr) return 0;
    total = SizeofResource(NULL, hr);
    hg = LoadResource(NULL, hr);
    if (!hg || total < 12) return 0;
    p = (const BYTE*)LockResource(hg);
    if (!p) return 0;
    if (memcmp(p, "RIFF", 4) != 0 || memcmp(p + 8, "WAVE", 4) != 0) return 0;

    off = 12;
    while (off + 8 <= total) {
        DWORD csz;
        const BYTE* cid = p + off;
        memcpy(&csz, p + off + 4, 4);
        off += 8;
        if (csz > total - off) break;
        if (memcmp(cid, "fmt ", 4) == 0 && csz >= 16) {
            DWORD copy = (csz < sizeof(WAVEFORMATEX)) ? csz : (DWORD)sizeof(WAVEFORMATEX);
            memcpy(&clip->fmt, p + off, copy);
            have_fmt = 1;
        } else if (memcmp(cid, "data", 4) == 0 && csz > 0) {
            clip->data = p + off;
            clip->size = csz;
        }
        off += csz + (csz & 1);
    }

    if (!have_fmt || !clip->data) return 0;
    clip->loaded = 1;
    return 1;
}

static void start_bgm(void)
{
    if (!g_bgm.loaded || g_bgm_started) return;

    if (waveOutOpen(&g_bgm_out, WAVE_MAPPER, &g_bgm.fmt, 0, 0, CALLBACK_NULL)
        != MMSYSERR_NOERROR) {
        g_bgm_out = NULL;
        g_device_failed = 1;
        return;
    }

    memset(&g_bgm_hdr, 0, sizeof(g_bgm_hdr));
    g_bgm_hdr.lpData = (LPSTR)g_bgm.data;
    g_bgm_hdr.dwBufferLength = g_bgm.size;
    g_bgm_hdr.dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP;
    g_bgm_hdr.dwLoops = 0xFFFFFFFFu;

    if (waveOutPrepareHeader(g_bgm_out, &g_bgm_hdr, sizeof(g_bgm_hdr)) != MMSYSERR_NOERROR
        || waveOutWrite(g_bgm_out, &g_bgm_hdr, sizeof(g_bgm_hdr)) != MMSYSERR_NOERROR) {
        waveOutClose(g_bgm_out);
        g_bgm_out = NULL;
        g_device_failed = 1;
        return;
    }

    g_bgm_started = 1;
    waveOutSetVolume(g_bgm_out, volume_amp(g_music_volume));
    if (g_muted || g_music_volume == 0) waveOutPause(g_bgm_out);
}

static void stop_bgm(void)
{
    if (!g_bgm_out) return;
    waveOutReset(g_bgm_out);
    waveOutUnprepareHeader(g_bgm_out, &g_bgm_hdr, sizeof(g_bgm_hdr));
    waveOutClose(g_bgm_out);
    g_bgm_out = NULL;
    g_bgm_started = 0;
}

void sound_init(void)
{
    int i;

    if (g_ready) return;

    for (i = 0; i < SND_COUNT; ++i) {
        load_wave_clip(k_sound_ids[i], &g_clips[i]);
    }
    load_wave_clip(IDW_SND_BGM, &g_bgm);

    g_ready = 1;
    start_bgm();
}

void sound_shutdown(void)
{
    int i;

    stop_bgm();

    for (i = 0; i < SFX_SLOTS; ++i) {
        SfxSlot* s = &g_slots[i];
        if (s->out) {
            waveOutReset(s->out);
            waveOutUnprepareHeader(s->out, &s->hdr, sizeof(s->hdr));
            waveOutClose(s->out);
        }
        memset(s, 0, sizeof(*s));
    }

    g_ready = 0;
}

void sound_apply_settings(int music_volume, int sfx_volume, int muted)
{
    int i;

    g_music_volume = clamp_volume(music_volume);
    g_sfx_volume   = clamp_volume(sfx_volume);
    g_muted        = muted ? 1 : 0;

    if (g_bgm_out) {
        waveOutSetVolume(g_bgm_out, volume_amp(g_music_volume));
        if (g_muted || g_music_volume == 0) waveOutPause(g_bgm_out);
        else waveOutRestart(g_bgm_out);
    }

    for (i = 0; i < SFX_SLOTS; ++i) {
        SfxSlot* s = &g_slots[i];
        if (s->in_use && s->out) {
            waveOutSetVolume(s->out, g_muted ? 0 : volume_amp(g_sfx_volume));
        }
    }
}

static SfxSlot* pick_slot(void)
{
    int i;
    SfxSlot* oldest = &g_slots[0];

    for (i = 0; i < SFX_SLOTS; ++i) {
        SfxSlot* s = &g_slots[i];
        if (!s->in_use) return s;
    }
    /* 全忙：优先回收已经播完的 */
    for (i = 0; i < SFX_SLOTS; ++i) {
        SfxSlot* s = &g_slots[i];
        if (s->out && (s->hdr.dwFlags & WHDR_DONE)) return s;
    }
    /* 都在播：打断最早那一路 */
    for (i = 1; i < SFX_SLOTS; ++i) {
        if (g_slots[i].started_ms < oldest->started_ms) oldest = &g_slots[i];
    }
    return oldest;
}

void sound_play(SoundId id)
{
    WaveClip* clip;
    SfxSlot*  s;

    if (!g_ready || g_device_failed) return;
    if (g_muted || g_sfx_volume == 0) return;
    if ((int)id < 0 || (int)id >= SND_COUNT) return;

    clip = &g_clips[id];
    if (!clip->loaded || !clip->data) return;

    s = pick_slot();
    if (s->out) {
        waveOutReset(s->out);
        waveOutUnprepareHeader(s->out, &s->hdr, sizeof(s->hdr));
    } else if (waveOutOpen(&s->out, WAVE_MAPPER, &clip->fmt, 0, 0, CALLBACK_NULL)
               != MMSYSERR_NOERROR) {
        s->out = NULL;
        g_device_failed = 1;
        return;
    }

    memset(&s->hdr, 0, sizeof(s->hdr));
    s->hdr.lpData = (LPSTR)clip->data;
    s->hdr.dwBufferLength = clip->size;

    if (waveOutPrepareHeader(s->out, &s->hdr, sizeof(s->hdr)) != MMSYSERR_NOERROR
        || waveOutWrite(s->out, &s->hdr, sizeof(s->hdr)) != MMSYSERR_NOERROR) {
        return;
    }

    waveOutSetVolume(s->out, volume_amp(g_sfx_volume));
    s->in_use = 1;
    s->started_ms = GetTickCount();
}

void sound_update(void)
{
    int i;

    for (i = 0; i < SFX_SLOTS; ++i) {
        SfxSlot* s = &g_slots[i];
        if (!s->in_use || !s->out) continue;
        if (s->hdr.dwFlags & WHDR_DONE) {
            s->in_use = 0;
        }
    }
}

int sound_is_ready(void)
{
    return g_ready && !g_device_failed;
}
