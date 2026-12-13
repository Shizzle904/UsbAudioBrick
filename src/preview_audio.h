#ifndef PREVIEW_AUDIO_H
#define PREVIEW_AUDIO_H

enum {
    PREVIEW_OFF = 0,
    PREVIEW_CHORD = 1,
    PREVIEW_PINK_NOISE = 2,
    PREVIEW_COUNT = 3
};

void        preview_audio_shutdown(void);
void        preview_audio_set_device(const char *alsa_dev);
void        preview_audio_set_mode(int mode);
int         preview_audio_get_mode(void);
const char *preview_audio_mode_label(int mode);

#endif /* PREVIEW_AUDIO_H */
