#ifndef DDZ_GUI_SOUND_H
#define DDZ_GUI_SOUND_H

/*
 * 客户端音频通道：循环背景音乐 + 牌局音效。
 *
 * 声音数据全部以 WAVE 资源的形式内嵌进 exe（见 src/gui/resource.rc 与
 * src/gui/sounds/），运行时不依赖外部文件。音量来自 AppSettings，由调用方
 * 在设置变化时通过 sound_apply_settings() 推送进来。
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
    SND_COUNT
} SoundId;

/* 打开 BGM 设备并循环播放背景音乐。可重复调用，仅第一次生效。 */
void sound_init(void);

/* 停止 BGM、释放所有播放句柄。 */
void sound_shutdown(void);

/* 音量范围 0..100；muted 非 0 时整体静音（BGM 暂停、音效不再触发）。 */
void sound_apply_settings(int music_volume, int sfx_volume, int muted);

/* 异步播放一个音效；静音、音量为 0 或音频不可用时静默返回。 */
void sound_play(SoundId id);

/* 回收已经播完的音效句柄，需要在主循环里周期性调用。 */
void sound_update(void);

/* 音频是否初始化成功（资源缺失或设备不可用时为 0）。 */
int sound_is_ready(void);

#endif /* DDZ_GUI_SOUND_H */
