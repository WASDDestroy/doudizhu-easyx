#include "sound.h"
#include "resource.h"

#include <windows.h>
#include <mmsystem.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/*
 * 所有声音都编译成 WAVE 资源，exe 单文件即可发声。
 * BGM 走独立流式缓冲线程（每块 512 采样 ≈ 23ms @22050Hz）并在软件层对
 * 16-bit PCM 做平滑增益缩放；音效走独立槽位池，写入前先按 sfx 增益缩放
 * 样本，彻底隔离背景音乐与音效音量，不使用会污染进程音量的 waveOutSetVolume。
 */

#define SFX_SLOTS       6
#define BGM_BUF_COUNT   4
#define BGM_BUF_SAMPLES 512
#define GAIN_Q15_ONE    32768
#define MAX_OVERRIDE_WAV_BYTES (128u * 1024u * 1024u)

typedef struct {
    const BYTE*   data;
    DWORD         size;
    WAVEFORMATEX  fmt;
    int           loaded;
} WaveClip;

typedef struct {
    HWAVEOUT       out;
    WAVEHDR        hdr;
    WAVEFORMATEX   fmt;
    int            fmt_valid;
    unsigned char* pcm_buf;
    DWORD          pcm_cap;
    int            hdr_prepared;
    int            in_use;
    int            sound_id;
    DWORD          started_ms;
} SfxSlot;

static const int k_sound_ids[SND_COUNT] = {
    IDW_SND_CLICK, IDW_SND_SELECT, IDW_SND_PLAY, IDW_SND_PASS,
    IDW_SND_BID, IDW_SND_TURN, IDW_SND_WIN, IDW_SND_LOSE,
    IDW_SND_DEAL, IDW_SND_ERROR, IDW_SND_BOMB, IDW_SND_ROCKET,
    IDW_SND_LANDLORD, IDW_SND_PAUSE, IDW_SND_RESUME
};

static WaveClip g_builtin_clips[SND_COUNT];
static WaveClip g_builtin_bgm;
static WaveClip g_clips[SND_COUNT];
static WaveClip g_bgm;
static unsigned char* g_override_sfx_buf[SND_COUNT];
static unsigned char* g_override_bgm_buf;

static HWAVEOUT g_bgm_out;
static WAVEHDR  g_bgm_hdrs[BGM_BUF_COUNT];
static int      g_bgm_hdr_prepared[BGM_BUF_COUNT];
static int16_t  g_bgm_pcm[BGM_BUF_COUNT][BGM_BUF_SAMPLES];
static DWORD    g_bgm_pos;
static int      g_bgm_cur_gain;
static HANDLE   g_bgm_event;
static HANDLE   g_bgm_stop_event;
static HANDLE   g_bgm_thread;
static int      g_bgm_started;

static SfxSlot  g_slots[SFX_SLOTS];

static CRITICAL_SECTION g_audio_cs;
static int              g_cs_inited;
static int              g_ready;
static int              g_device_failed;
static int              g_music_volume = 70;
static int              g_sfx_volume   = 80;
static int              g_muted;

static void ensure_cs(void)
{
    if (!g_cs_inited) {
        InitializeCriticalSection(&g_audio_cs);
        g_cs_inited = 1;
    }
}

static int clamp_volume(int v)
{
    if (v < 0) return 0;
    if (v > 100) return 100;
    return v;
}

int sound_volume_to_gain_q15(int percent)
{
    int p = clamp_volume(percent);
    int g;
    if (p <= 0) return 0;
    g = (p * p * GAIN_Q15_ONE) / 10000;
    if (g < 1) g = 1;
    if (g > GAIN_Q15_ONE) g = GAIN_Q15_ONE;
    return g;
}

void sound_scale_pcm16(int16_t* dst, const int16_t* src, int sample_count, int gain_q15)
{
    int i;
    if (!dst || !src || sample_count <= 0) return;
    if (gain_q15 <= 0) {
        memset(dst, 0, (size_t)sample_count * sizeof(int16_t));
        return;
    }
    if (gain_q15 >= GAIN_Q15_ONE) {
        if (dst != src) {
            memcpy(dst, src, (size_t)sample_count * sizeof(int16_t));
        }
        return;
    }
    for (i = 0; i < sample_count; ++i) {
        int32_t v = ((int32_t)src[i] * (int32_t)gain_q15) / GAIN_Q15_ONE;
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        dst[i] = (int16_t)v;
    }
}

static int read_music_target_gain(void)
{
    int mv;
    int muted;
    if (g_cs_inited) {
        EnterCriticalSection(&g_audio_cs);
        mv = g_music_volume;
        muted = g_muted;
        LeaveCriticalSection(&g_audio_cs);
    } else {
        mv = g_music_volume;
        muted = g_muted;
    }
    if (muted || mv <= 0) return 0;
    return sound_volume_to_gain_q15(mv);
}

/*
 * 在一个 RIFF/WAVE 内存块里定位 fmt 与 data 块；可选强制校验 16-bit PCM。
 */
static int parse_wave_buffer(const BYTE* p, DWORD total, WaveClip* clip, int require_pcm16)
{
    DWORD off;
    int   have_fmt = 0;

    if (!p || total < 12 || !clip) return 0;
    memset(clip, 0, sizeof(*clip));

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
            memset(&clip->fmt, 0, sizeof(clip->fmt));
            memcpy(&clip->fmt, p + off, copy);
            have_fmt = 1;
        } else if (memcmp(cid, "data", 4) == 0 && csz > 0) {
            clip->data = p + off;
            clip->size = csz;
        }
        off += csz;
        if ((csz & 1u) && off < total) {
            off += 1;
        }
    }

    if (!have_fmt || !clip->data || clip->size == 0) return 0;

    if (require_pcm16) {
        WORD expected_align;
        if (clip->fmt.wFormatTag != WAVE_FORMAT_PCM || clip->fmt.wBitsPerSample != 16) {
            return 0;
        }
        if (clip->fmt.nChannels < 1 || clip->fmt.nChannels > 2) {
            return 0;
        }
        if (clip->fmt.nSamplesPerSec == 0 || clip->fmt.nSamplesPerSec > 384000) {
            return 0;
        }
        clip->fmt.cbSize = 0;
        expected_align = (WORD)(clip->fmt.nChannels * 2);
        if (clip->fmt.nBlockAlign == 0) {
            clip->fmt.nBlockAlign = expected_align;
        }
        if (clip->fmt.nBlockAlign != expected_align) {
            return 0;
        }
        if (clip->fmt.nAvgBytesPerSec == 0) {
            clip->fmt.nAvgBytesPerSec = clip->fmt.nSamplesPerSec * (DWORD)clip->fmt.nBlockAlign;
        }
        clip->size -= (clip->size % (DWORD)clip->fmt.nBlockAlign);
        if (clip->size < (DWORD)clip->fmt.nBlockAlign) {
            return 0;
        }
    }

    clip->loaded = 1;
    return 1;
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

    if (!clip) return 0;
    memset(clip, 0, sizeof(*clip));

    hr = FindResourceA(NULL, MAKEINTRESOURCEA(id), "WAVE");
    if (!hr) return 0;
    total = SizeofResource(NULL, hr);
    hg = LoadResource(NULL, hr);
    if (!hg || total < 12) return 0;
    p = (const BYTE*)LockResource(hg);
    if (!p) return 0;

    return parse_wave_buffer(p, total, clip, 0);
}

static int read_wave_file_pcm16(const wchar_t* wpath, unsigned char** out_buf, WaveClip* out_clip)
{
    HANDLE hfile;
    LARGE_INTEGER fsize_li;
    DWORD fsize;
    DWORD total_read = 0;
    unsigned char* buf;

    if (!wpath || !*wpath || !out_buf || !out_clip) return 0;
    *out_buf = NULL;
    memset(out_clip, 0, sizeof(*out_clip));

    hfile = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ, NULL,
                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hfile == INVALID_HANDLE_VALUE) return 0;

    if (!GetFileSizeEx(hfile, &fsize_li) ||
        fsize_li.QuadPart < 12 ||
        fsize_li.QuadPart > (LONGLONG)MAX_OVERRIDE_WAV_BYTES) {
        CloseHandle(hfile);
        return 0;
    }

    fsize = (DWORD)fsize_li.QuadPart;
    buf = (unsigned char*)malloc((size_t)fsize);
    if (!buf) {
        CloseHandle(hfile);
        return 0;
    }

    while (total_read < fsize) {
        DWORD got = 0;
        if (!ReadFile(hfile, buf + total_read, fsize - total_read, &got, NULL) || got == 0) {
            free(buf);
            CloseHandle(hfile);
            return 0;
        }
        total_read += got;
    }
    CloseHandle(hfile);

    if (!parse_wave_buffer((const BYTE*)buf, fsize, out_clip, 1)) {
        free(buf);
        memset(out_clip, 0, sizeof(*out_clip));
        return 0;
    }

    *out_buf = buf;
    return 1;
}

static void reset_sfx_slot(SfxSlot* s, int close_device)
{
    if (!s) return;
    if (s->out) {
        waveOutReset(s->out);
        if (s->hdr_prepared) {
            waveOutUnprepareHeader(s->out, &s->hdr, sizeof(s->hdr));
            s->hdr_prepared = 0;
        }
        if (close_device) {
            waveOutClose(s->out);
            s->out = NULL;
            s->fmt_valid = 0;
        }
    }
    s->in_use = 0;
    s->sound_id = -1;
}

static void free_all_override_buffers(void)
{
    int i;
    free(g_override_bgm_buf);
    g_override_bgm_buf = NULL;
    for (i = 0; i < SND_COUNT; ++i) {
        free(g_override_sfx_buf[i]);
        g_override_sfx_buf[i] = NULL;
    }
}

static void fill_bgm_buffer(int idx)
{
    int target_gain = read_music_target_gain();
    int start_gain = g_bgm_cur_gain;
    int delta = target_gain - start_gain;
    int i;

    for (i = 0; i < BGM_BUF_SAMPLES; ++i) {
        int16_t sample = 0;
        int gain;

        if (g_bgm_pos + 2 > g_bgm.size) {
            g_bgm_pos = 0;
        }
        if (g_bgm_pos + 2 <= g_bgm.size) {
            memcpy(&sample, g_bgm.data + g_bgm_pos, 2);
            g_bgm_pos += 2;
        }

        gain = start_gain + (delta * (i + 1)) / BGM_BUF_SAMPLES;
        if (gain <= 0) {
            g_bgm_pcm[idx][i] = 0;
        } else if (gain >= GAIN_Q15_ONE) {
            g_bgm_pcm[idx][i] = sample;
        } else {
            int32_t v = ((int32_t)sample * (int32_t)gain) / GAIN_Q15_ONE;
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            g_bgm_pcm[idx][i] = (int16_t)v;
        }
    }
    g_bgm_cur_gain = target_gain;
}

static DWORD WINAPI bgm_thread_proc(LPVOID param)
{
    HANDLE handles[2];
    int i;
    (void)param;

    handles[0] = g_bgm_stop_event;
    handles[1] = g_bgm_event;

    for (;;) {
        DWORD wr = WaitForMultipleObjects(2, handles, 0, 50);
        if (wr == WAIT_OBJECT_0) break;
        if (!g_bgm_out) break;

        for (i = 0; i < BGM_BUF_COUNT; ++i) {
            if (g_bgm_hdr_prepared[i] && (g_bgm_hdrs[i].dwFlags & WHDR_DONE)) {
                fill_bgm_buffer(i);
                g_bgm_hdrs[i].dwFlags &= ~(DWORD)WHDR_DONE;
                waveOutWrite(g_bgm_out, &g_bgm_hdrs[i], sizeof(WAVEHDR));
            }
        }
    }
    return 0;
}

static void cleanup_bgm_handles(void)
{
    int i;

    if (g_bgm_out) {
        waveOutReset(g_bgm_out);
        for (i = 0; i < BGM_BUF_COUNT; ++i) {
            if (g_bgm_hdr_prepared[i]) {
                waveOutUnprepareHeader(g_bgm_out, &g_bgm_hdrs[i], sizeof(WAVEHDR));
                g_bgm_hdr_prepared[i] = 0;
            }
        }
        waveOutClose(g_bgm_out);
        g_bgm_out = NULL;
    }
    if (g_bgm_event) {
        CloseHandle(g_bgm_event);
        g_bgm_event = NULL;
    }
    if (g_bgm_stop_event) {
        CloseHandle(g_bgm_stop_event);
        g_bgm_stop_event = NULL;
    }
    g_bgm_started = 0;
}

static void start_bgm(void)
{
    int i;

    if (!g_bgm.loaded || g_bgm_started) return;
    if (g_bgm.fmt.wFormatTag != WAVE_FORMAT_PCM || g_bgm.fmt.wBitsPerSample != 16) return;
    if (g_bgm.size < 2) return;

    g_bgm_event = CreateEventA(NULL, 0, 0, NULL);
    g_bgm_stop_event = CreateEventA(NULL, 1, 0, NULL);
    if (!g_bgm_event || !g_bgm_stop_event) {
        cleanup_bgm_handles();
        g_device_failed = 1;
        return;
    }

    if (waveOutOpen(&g_bgm_out, WAVE_MAPPER, &g_bgm.fmt,
                    (DWORD_PTR)g_bgm_event, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
        g_bgm_out = NULL;
        cleanup_bgm_handles();
        g_device_failed = 1;
        return;
    }

    g_bgm_pos = 0;
    g_bgm_cur_gain = read_music_target_gain();

    for (i = 0; i < BGM_BUF_COUNT; ++i) {
        fill_bgm_buffer(i);
        memset(&g_bgm_hdrs[i], 0, sizeof(WAVEHDR));
        g_bgm_hdrs[i].lpData = (LPSTR)g_bgm_pcm[i];
        g_bgm_hdrs[i].dwBufferLength = (DWORD)(BGM_BUF_SAMPLES * sizeof(int16_t));
        if (waveOutPrepareHeader(g_bgm_out, &g_bgm_hdrs[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
            cleanup_bgm_handles();
            g_device_failed = 1;
            return;
        }
        g_bgm_hdr_prepared[i] = 1;
        if (waveOutWrite(g_bgm_out, &g_bgm_hdrs[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
            cleanup_bgm_handles();
            g_device_failed = 1;
            return;
        }
    }

    g_bgm_thread = CreateThread(NULL, 0, bgm_thread_proc, NULL, 0, NULL);
    if (!g_bgm_thread) {
        cleanup_bgm_handles();
        g_device_failed = 1;
        return;
    }

    g_bgm_started = 1;
}

static void stop_bgm(void)
{
    if (g_bgm_stop_event) {
        SetEvent(g_bgm_stop_event);
    }
    if (g_bgm_thread) {
        WaitForSingleObject(g_bgm_thread, 2000);
        CloseHandle(g_bgm_thread);
        g_bgm_thread = NULL;
    }
    cleanup_bgm_handles();
}

void sound_init(void)
{
    int i;

    if (g_ready) return;

    ensure_cs();
    g_device_failed = 0;

    for (i = 0; i < SFX_SLOTS; ++i) {
        g_slots[i].sound_id = -1;
    }

    for (i = 0; i < SND_COUNT; ++i) {
        load_wave_clip(k_sound_ids[i], &g_builtin_clips[i]);
        if (!g_override_sfx_buf[i]) {
            g_clips[i] = g_builtin_clips[i];
        }
    }
    load_wave_clip(IDW_SND_BGM, &g_builtin_bgm);
    if (!g_override_bgm_buf) {
        g_bgm = g_builtin_bgm;
    }

    g_ready = 1;
    start_bgm();
}

void sound_shutdown(void)
{
    int i;

    stop_bgm();

    for (i = 0; i < SFX_SLOTS; ++i) {
        SfxSlot* s = &g_slots[i];
        reset_sfx_slot(s, 1);
        free(s->pcm_buf);
        memset(s, 0, sizeof(*s));
        s->sound_id = -1;
    }

    free_all_override_buffers();
    memset(g_clips, 0, sizeof(g_clips));
    memset(g_builtin_clips, 0, sizeof(g_builtin_clips));
    memset(&g_bgm, 0, sizeof(g_bgm));
    memset(&g_builtin_bgm, 0, sizeof(g_builtin_bgm));

    if (g_cs_inited) {
        DeleteCriticalSection(&g_audio_cs);
        g_cs_inited = 0;
    }

    g_ready = 0;
    g_device_failed = 0;
}

void sound_apply_settings(int music_volume, int sfx_volume, int muted)
{
    int mv = clamp_volume(music_volume);
    int sv = clamp_volume(sfx_volume);
    int m = muted ? 1 : 0;
    int i;

    ensure_cs();
    EnterCriticalSection(&g_audio_cs);
    g_music_volume = mv;
    g_sfx_volume   = sv;
    g_muted        = m;
    LeaveCriticalSection(&g_audio_cs);

    if (m || sv == 0) {
        for (i = 0; i < SFX_SLOTS; ++i) {
            SfxSlot* s = &g_slots[i];
            if (s->in_use && s->out) {
                reset_sfx_slot(s, 0);
            }
        }
    }
}

int sound_get_music_volume(void)
{
    int v;
    if (g_cs_inited) {
        EnterCriticalSection(&g_audio_cs);
        v = g_music_volume;
        LeaveCriticalSection(&g_audio_cs);
    } else {
        v = g_music_volume;
    }
    return v;
}

int sound_get_sfx_volume(void)
{
    int v;
    if (g_cs_inited) {
        EnterCriticalSection(&g_audio_cs);
        v = g_sfx_volume;
        LeaveCriticalSection(&g_audio_cs);
    } else {
        v = g_sfx_volume;
    }
    return v;
}

int sound_is_muted(void)
{
    int m;
    if (g_cs_inited) {
        EnterCriticalSection(&g_audio_cs);
        m = g_muted;
        LeaveCriticalSection(&g_audio_cs);
    } else {
        m = g_muted;
    }
    return m;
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
    int       sfx_vol;
    int       muted;

    if (g_cs_inited) {
        EnterCriticalSection(&g_audio_cs);
        sfx_vol = g_sfx_volume;
        muted = g_muted;
        LeaveCriticalSection(&g_audio_cs);
    } else {
        sfx_vol = g_sfx_volume;
        muted = g_muted;
    }

    if (!g_ready || g_device_failed) return;
    if (muted || sfx_vol <= 0) return;
    if ((int)id < 0 || (int)id >= SND_COUNT) return;

    clip = &g_clips[id];
    if (!clip->loaded || !clip->data || clip->size == 0) return;

    s = pick_slot();
    if (s->out) {
        waveOutReset(s->out);
        if (s->hdr_prepared) {
            waveOutUnprepareHeader(s->out, &s->hdr, sizeof(s->hdr));
            s->hdr_prepared = 0;
        }
        if (!s->fmt_valid || memcmp(&s->fmt, &clip->fmt, sizeof(WAVEFORMATEX)) != 0) {
            waveOutClose(s->out);
            s->out = NULL;
            s->fmt_valid = 0;
        }
    }

    if (!s->out) {
        if (waveOutOpen(&s->out, WAVE_MAPPER, &clip->fmt, 0, 0, CALLBACK_NULL)
            != MMSYSERR_NOERROR) {
            s->out = NULL;
            s->fmt_valid = 0;
            g_device_failed = 1;
            return;
        }
        s->fmt = clip->fmt;
        s->fmt_valid = 1;
    }

    if (s->pcm_cap < clip->size) {
        unsigned char* nb = (unsigned char*)realloc(s->pcm_buf, clip->size);
        if (!nb) return;
        s->pcm_buf = nb;
        s->pcm_cap = clip->size;
    }
    memcpy(s->pcm_buf, clip->data, clip->size);
    if (clip->fmt.wFormatTag == WAVE_FORMAT_PCM && clip->fmt.wBitsPerSample == 16) {
        int gain_q15 = sound_volume_to_gain_q15(sfx_vol);
        sound_scale_pcm16((int16_t*)s->pcm_buf, (const int16_t*)s->pcm_buf,
                          (int)(clip->size / 2), gain_q15);
    }

    memset(&s->hdr, 0, sizeof(s->hdr));
    s->hdr.lpData = (LPSTR)s->pcm_buf;
    s->hdr.dwBufferLength = clip->size;

    if (waveOutPrepareHeader(s->out, &s->hdr, sizeof(s->hdr)) != MMSYSERR_NOERROR) {
        return;
    }
    s->hdr_prepared = 1;

    if (waveOutWrite(s->out, &s->hdr, sizeof(s->hdr)) != MMSYSERR_NOERROR) {
        waveOutUnprepareHeader(s->out, &s->hdr, sizeof(s->hdr));
        s->hdr_prepared = 0;
        s->in_use = 0;
        s->sound_id = -1;
        return;
    }

    s->in_use = 1;
    s->sound_id = (int)id;
    s->started_ms = GetTickCount();
}

void sound_update(void)
{
    int i;

    for (i = 0; i < SFX_SLOTS; ++i) {
        SfxSlot* s = &g_slots[i];
        if (!s->in_use || !s->out) continue;
        if (s->hdr.dwFlags & WHDR_DONE) {
            if (s->hdr_prepared) {
                waveOutUnprepareHeader(s->out, &s->hdr, sizeof(s->hdr));
                s->hdr_prepared = 0;
            }
            s->in_use = 0;
            s->sound_id = -1;
        }
    }
}

int sound_is_ready(void)
{
    return g_ready && !g_device_failed;
}

int sound_load_override_bgm_file(const wchar_t* wpath)
{
    unsigned char* buf = NULL;
    WaveClip clip;

    if (!read_wave_file_pcm16(wpath, &buf, &clip)) {
        return 0;
    }

    stop_bgm();
    free(g_override_bgm_buf);
    g_override_bgm_buf = buf;
    g_bgm = clip;

    if (g_ready) {
        g_device_failed = 0;
        start_bgm();
    }
    return 1;
}

int sound_load_override_sfx_file(SoundId id, const wchar_t* wpath)
{
    unsigned char* buf = NULL;
    WaveClip clip;
    int i;

    if ((int)id < 0 || (int)id >= SND_COUNT) return 0;
    if (!read_wave_file_pcm16(wpath, &buf, &clip)) {
        return 0;
    }

    for (i = 0; i < SFX_SLOTS; ++i) {
        if (g_slots[i].sound_id == (int)id) {
            reset_sfx_slot(&g_slots[i], 1);
        }
    }

    free(g_override_sfx_buf[id]);
    g_override_sfx_buf[id] = buf;
    g_clips[id] = clip;
    return 1;
}

void sound_clear_overrides(void)
{
    int i;

    stop_bgm();
    for (i = 0; i < SFX_SLOTS; ++i) {
        reset_sfx_slot(&g_slots[i], 1);
    }

    free_all_override_buffers();
    g_bgm = g_builtin_bgm;
    for (i = 0; i < SND_COUNT; ++i) {
        g_clips[i] = g_builtin_clips[i];
    }

    if (g_ready) {
        g_device_failed = 0;
        start_bgm();
    }
}

int sound_id_from_sfx_name(const char* name, SoundId* out_id)
{
    static const struct {
        const char* name;
        SoundId     id;
    } k_name_map[SND_COUNT] = {
        { "click",    SND_CLICK    },
        { "select",   SND_SELECT   },
        { "play",     SND_PLAY     },
        { "pass",     SND_PASS     },
        { "bid",      SND_BID      },
        { "turn",     SND_TURN     },
        { "win",      SND_WIN      },
        { "lose",     SND_LOSE     },
        { "deal",     SND_DEAL     },
        { "error",    SND_ERROR    },
        { "bomb",     SND_BOMB     },
        { "rocket",   SND_ROCKET   },
        { "landlord", SND_LANDLORD },
        { "pause",    SND_PAUSE    },
        { "resume",   SND_RESUME   }
    };
    int i;

    if (!name || !*name) return 0;
    for (i = 0; i < SND_COUNT; ++i) {
        if (strcmp(name, k_name_map[i].name) == 0) {
            if (out_id) *out_id = k_name_map[i].id;
            return 1;
        }
    }
    return 0;
}
