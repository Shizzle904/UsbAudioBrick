#ifndef AUDIO_CTRL_H
#define AUDIO_CTRL_H

#include "eq_common.h"

typedef struct {
    int    daemon_running;
    int    daemon_pid;
    int    rss_kb;
    int    boot_autostart;

    int    connected;
    int    card_index;
    char   card_name[128];
    char   mixer_name[64];
    long   hw_min;
    long   hw_max;
    long   hw_cur;
    double db_min;
    double db_max;
    double db_cur;
    int    sys_vol;
    int    muted;
    int    vol_curve;
    int    sw_vol_fallback;
    int    eq_plugin_installed;
    int    asound_hooked;
} AudioSnapshot;

void audio_ctrl_init(const char *appdir);
void audio_ctrl_poll(AudioSnapshot *snap);

int  audio_ctrl_daemon_start(void);
int  audio_ctrl_daemon_stop(void);
int  audio_ctrl_install_eq(void);
int  audio_ctrl_uninstall_eq(void);
int  audio_ctrl_set_boot_autostart(int enable);

UsbAudioSettings *audio_ctrl_settings(void);
EqPreset         *audio_ctrl_presets(int *out_count);
const char       *audio_ctrl_active_preset_name(void);

void audio_ctrl_push_eq_live(void);
int  audio_ctrl_save_settings(void);
int  audio_ctrl_apply_preset(int idx);
int  audio_ctrl_save_custom_preset(int custom_slot_idx);
int  audio_ctrl_reset_custom_preset(int custom_slot_idx);

int  audio_ctrl_read_log_lines(char lines[][160], int max_lines);
void audio_ctrl_clear_log(void);

#endif /* AUDIO_CTRL_H */
