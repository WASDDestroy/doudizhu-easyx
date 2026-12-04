#ifndef DDZ_GUI_SOUND_H
#define DDZ_GUI_SOUND_H

#include <stdint.h>
#include <wchar.h>

/*
 * 客户端音频通道：循环背景音乐 + 牌局音效。
 *
 * 声音数据全部以 WAVE 资源的形式内嵌进 exe（见 src/gui/resource.rc 与
 * src/gui/sounds/），运行时不依赖外部文件。音量来自 AppSettings，由调用方
 * 在设置变化时通过 sound_apply_settings() 推送进来。
 *
 * 音乐与音效均在软件层按独立增益缩放 16-bit PCM 样本后再送入 waveOut，
 * 避免 Windows 下 waveOutSetVolume 修改整个进程会话音量导致双通道互相覆盖。
 */

typedef enum {
    SND_CLICK = 0,
    SND_SELECT,
    SND_PLAY,
    SND_PASS,
    SND_BID,
    SND_TURN,
    SND_WIN,
    SND_LOSE,
    SND_DEAL,
    SND_ERROR,
    SND_BOMB,
    SND_ROCKET,
    SND_LANDLORD,
    SND_PAUSE,
    SND_RESUME,
    SND_COUNT
} SoundId;

/* 打开 BGM 设备并循环播放背景音乐。可重复调用，仅第一次生效。 */
void sound_init(void);

/* 停止 BGM、释放所有播放句柄。 */
void sound_shutdown(void);

/* 音量范围 0..100；muted 非 0 时整体静音（BGM 输出静音帧、音效停止且不再触发）。 */
void sound_apply_settings(int music_volume, int sfx_volume, int muted);

/* 读取当前生效的音乐音量、音效音量与静音状态。 */
int  sound_get_music_volume(void);
int  sound_get_sfx_volume(void);
int  sound_is_muted(void);

/* 0..100 音量百分比映射为 Q15 定点增益 (0..32768)。 */
int  sound_volume_to_gain_q15(int percent);

/* 使用 Q15 增益缩放 16-bit PCM 样本（支持 dst == src 原地缩放）。 */
void sound_scale_pcm16(int16_t* dst, const int16_t* src, int sample_count, int gain_q15);

/* 异步播放一个音效；静音、音量为 0 或音频不可用时静默返回。 */
void sound_play(SoundId id);

/* 回收已经播完的音效句柄，需要在主循环里周期性调用。 */
void sound_update(void);

/* 音频是否初始化成功（资源缺失或设备不可用时为 0）。 */
int sound_is_ready(void);

/* 会话级自定义 WAV（16-bit PCM）覆盖接口。加载失败时保持既有/默认音频不变。 */
int  sound_load_override_bgm_file(const wchar_t* wpath);
int  sound_load_override_sfx_file(SoundId id, const wchar_t* wpath);
void sound_clear_overrides(void);

/* 将资源包 ASCII 音效名映射为 SoundId；匹配成功返回 1，否则返回 0。 */
int  sound_id_from_sfx_name(const char* name, SoundId* out_id);

#endif /* DDZ_GUI_SOUND_H */
