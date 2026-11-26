#define _POSIX_C_SOURCE 200809L

#include "eq_common.h"

#include <alsa/asoundlib.h>
#include <alsa/pcm_external.h>
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define USBEQ_MAX_CH 8

typedef struct {
    double z1[USBEQ_MAX_CH];
    double z2[USBEQ_MAX_CH];
    BiquadCoeffs c;
    int32_t last_type;
} BandState;

typedef struct {
    snd_pcm_extplug_t ext;
    const UsbEqShm   *shm;
    uint32_t          last_ver;
    time_t            last_map_try;
    unsigned int      rate;
    unsigned int      channels;
    snd_pcm_format_t  format;

    int               eq_enabled;
    int               sw_vol_active;
    double            preamp_lin;
    double            sw_vol_lin;
    int               num_bands;
    BandState         bands[USBEQ_MAX_BANDS];
} UsbEqPriv;

static void try_map_shm(UsbEqPriv *priv) {
    if (priv->shm) return;
    time_t now = time(NULL);
    if (now - priv->last_map_try < 2) return;
    priv->last_map_try = now;

    int fd = open(USBEQ_SHM_PATH, O_RDONLY);
    if (fd < 0) return;
    struct stat st;
    if (fstat(fd, &st) != 0 || (size_t)st.st_size < sizeof(UsbEqShm)) {
        close(fd);
        return;
    }
    void *p = mmap(NULL, sizeof(UsbEqShm), PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (p != MAP_FAILED) {
        priv->shm = (const UsbEqShm *)p;
    }
}

static void update_params_if_needed(UsbEqPriv *priv, int force) {
    try_map_shm(priv);
    if (!priv->shm) {
        priv->eq_enabled = 0;
        priv->sw_vol_active = 0;
        priv->preamp_lin = 1.0;
        priv->sw_vol_lin = 1.0;
        return;
    }
    if (priv->shm->magic != USBEQ_MAGIC || priv->shm->abi_ver != USBEQ_ABI_VER) {
        return;
    }

    uint32_t ver = priv->shm->version;
    __sync_synchronize();
    if (!force && ver == priv->last_ver) return;

    UsbEqShm snap = *priv->shm;
    __sync_synchronize();
    if (snap.version != priv->shm->version) {
        snap = *priv->shm;
    }
    priv->last_ver = snap.version;
    priv->eq_enabled = snap.enabled ? 1 : 0;
    priv->sw_vol_active = snap.sw_vol_active ? 1 : 0;
    priv->sw_vol_lin = snap.sw_vol_active ? (double)snap.sw_vol_gain : 1.0;
    if (priv->sw_vol_lin < 0.0) priv->sw_vol_lin = 0.0;
    if (priv->sw_vol_lin > 1.0) priv->sw_vol_lin = 1.0;

    float preamp_db = eq_compute_effective_preamp_db(&snap);
    priv->preamp_lin = priv->eq_enabled ? pow(10.0, (double)preamp_db / 20.0) : 1.0;

    int nb = snap.num_bands;
    if (nb < 0) nb = 0;
    if (nb > USBEQ_MAX_BANDS) nb = USBEQ_MAX_BANDS;
    priv->num_bands = nb;

    double sr = (priv->rate > 0) ? (double)priv->rate : 48000.0;
    for (int b = 0; b < nb; b++) {
        if (priv->bands[b].last_type != snap.bands[b].type) {
            memset(priv->bands[b].z1, 0, sizeof(priv->bands[b].z1));
            memset(priv->bands[b].z2, 0, sizeof(priv->bands[b].z2));
            priv->bands[b].last_type = snap.bands[b].type;
        }
        eq_calc_biquad(&snap.bands[b], sr, &priv->bands[b].c);
    }
}

static int usbeq_init(snd_pcm_extplug_t *ext) {
    UsbEqPriv *priv = (UsbEqPriv *)ext;
    priv->rate = ext->rate;
    priv->channels = ext->channels;
    priv->format = ext->format;
    for (int b = 0; b < USBEQ_MAX_BANDS; b++) {
        memset(priv->bands[b].z1, 0, sizeof(priv->bands[b].z1));
        memset(priv->bands[b].z2, 0, sizeof(priv->bands[b].z2));
        priv->bands[b].last_type = -1;
    }
    update_params_if_needed(priv, 1);
    return 0;
}

static inline double read_sample(snd_pcm_format_t fmt, const uint8_t *p) {
    switch (fmt) {
    case SND_PCM_FORMAT_S16_LE: {
        int16_t v;
        memcpy(&v, p, 2);
        return (double)v / 32768.0;
    }
    case SND_PCM_FORMAT_S24_3LE: {
        int32_t v = (int32_t)(p[0] | (p[1] << 8) | (p[2] << 16));
        if (v & 0x800000) v |= ~0xffffff;
        return (double)v / 8388608.0;
    }
    case SND_PCM_FORMAT_S24_LE: {
        int32_t v;
        memcpy(&v, p, 4);
        v = (v << 8) >> 8;
        return (double)v / 8388608.0;
    }
    case SND_PCM_FORMAT_S32_LE: {
        int32_t v;
        memcpy(&v, p, 4);
        return (double)v / 2147483648.0;
    }
    case SND_PCM_FORMAT_FLOAT_LE: {
        float v;
        memcpy(&v, p, 4);
        return (double)v;
    }
    default:
        return 0.0;
    }
}

static inline void write_sample(snd_pcm_format_t fmt, uint8_t *p, double x) {
    if (x > 1.0) x = 1.0;
    else if (x < -1.0) x = -1.0;

    switch (fmt) {
    case SND_PCM_FORMAT_S16_LE: {
        long v = lrint(x * 32767.0);
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        int16_t s = (int16_t)v;
        memcpy(p, &s, 2);
        break;
    }
    case SND_PCM_FORMAT_S24_3LE: {
        long v = lrint(x * 8388607.0);
        if (v > 8388607) v = 8388607;
        if (v < -8388608) v = -8388608;
        p[0] = (uint8_t)(v & 0xff);
        p[1] = (uint8_t)((v >> 8) & 0xff);
        p[2] = (uint8_t)((v >> 16) & 0xff);
        break;
    }
    case SND_PCM_FORMAT_S24_LE: {
        long v = lrint(x * 8388607.0);
        if (v > 8388607) v = 8388607;
        if (v < -8388608) v = -8388608;
        int32_t s = (int32_t)(v & 0x00ffffff);
        memcpy(p, &s, 4);
        break;
    }
    case SND_PCM_FORMAT_S32_LE: {
        double scaled = x * 2147483647.0;
        if (scaled > 2147483647.0) scaled = 2147483647.0;
        if (scaled < -2147483648.0) scaled = -2147483648.0;
        int32_t s = (int32_t)llrint(scaled);
        memcpy(p, &s, 4);
        break;
    }
    case SND_PCM_FORMAT_FLOAT_LE: {
        float s = (float)x;
        memcpy(p, &s, 4);
        break;
    }
    default:
        break;
    }
}

static snd_pcm_sframes_t usbeq_transfer(snd_pcm_extplug_t *ext,
                                        const snd_pcm_channel_area_t *dst_areas,
                                        snd_pcm_uframes_t dst_offset,
                                        const snd_pcm_channel_area_t *src_areas,
                                        snd_pcm_uframes_t src_offset,
                                        snd_pcm_uframes_t size) {
    UsbEqPriv *priv = (UsbEqPriv *)ext;
    update_params_if_needed(priv, 0);

    if (size == 0) return 0;

    if (!priv->eq_enabled && !priv->sw_vol_active && ext->format == ext->slave_format) {
        snd_pcm_areas_copy(dst_areas, dst_offset, src_areas, src_offset,
                           ext->channels, size, ext->format);
        return (snd_pcm_sframes_t)size;
    }

    unsigned int nch = ext->channels;
    if (nch > USBEQ_MAX_CH) nch = USBEQ_MAX_CH;

    const double gain_total = (priv->eq_enabled ? priv->preamp_lin : 1.0) *
                              (priv->sw_vol_active ? priv->sw_vol_lin : 1.0);
    const int do_eq = priv->eq_enabled;
    const int nb = priv->num_bands;
    const snd_pcm_format_t sfmt = ext->format;
    const snd_pcm_format_t dfmt = ext->slave_format;

    for (unsigned int ch = 0; ch < nch; ch++) {
        const uint8_t *sp = (const uint8_t *)src_areas[ch].addr +
                            (src_areas[ch].first + src_offset * src_areas[ch].step) / 8;
        uint8_t *dp = (uint8_t *)dst_areas[ch].addr +
                      (dst_areas[ch].first + dst_offset * dst_areas[ch].step) / 8;
        const size_t sstep = src_areas[ch].step / 8;
        const size_t dstep = dst_areas[ch].step / 8;

        for (snd_pcm_uframes_t f = 0; f < size; f++) {
            double x = read_sample(sfmt, sp) * gain_total;
            if (do_eq) {
                for (int b = 0; b < nb; b++) {
                    const BiquadCoeffs *c = &priv->bands[b].c;
                    if (c->b0 == 1.0 && c->b1 == 0.0 && c->b2 == 0.0 &&
                        c->a1 == 0.0 && c->a2 == 0.0) {
                        continue;
                    }
                    double y = c->b0 * x + priv->bands[b].z1[ch];
                    priv->bands[b].z1[ch] = c->b1 * x - c->a1 * y + priv->bands[b].z2[ch];
                    priv->bands[b].z2[ch] = c->b2 * x - c->a2 * y;
                    x = y;
                }
            }
            write_sample(dfmt, dp, x);
            sp += sstep;
            dp += dstep;
        }
    }

    if (ext->channels > USBEQ_MAX_CH) {
        if (sfmt == dfmt) {
            snd_pcm_areas_copy(dst_areas + USBEQ_MAX_CH, dst_offset,
                               src_areas + USBEQ_MAX_CH, src_offset,
                               ext->channels - USBEQ_MAX_CH, size, sfmt);
        } else {
            for (unsigned int ch = USBEQ_MAX_CH; ch < ext->channels; ch++) {
                const uint8_t *sp = (const uint8_t *)src_areas[ch].addr +
                                    (src_areas[ch].first + src_offset * src_areas[ch].step) / 8;
                uint8_t *dp = (uint8_t *)dst_areas[ch].addr +
                              (dst_areas[ch].first + dst_offset * dst_areas[ch].step) / 8;
                const size_t sstep = src_areas[ch].step / 8;
                const size_t dstep = dst_areas[ch].step / 8;
                for (snd_pcm_uframes_t f = 0; f < size; f++) {
                    write_sample(dfmt, dp, read_sample(sfmt, sp));
                    sp += sstep;
                    dp += dstep;
                }
            }
        }
    }

    return (snd_pcm_sframes_t)size;
}

static int usbeq_close(snd_pcm_extplug_t *ext) {
    UsbEqPriv *priv = (UsbEqPriv *)ext;
    if (priv->shm) {
        munmap((void *)priv->shm, sizeof(UsbEqShm));
        priv->shm = NULL;
    }
    free(priv);
    return 0;
}

static const snd_pcm_extplug_callback_t usbeq_callback = {
    .transfer = usbeq_transfer,
    .close    = usbeq_close,
    .init     = usbeq_init,
};

static int resolve_card_index(snd_config_t *n) {
    long card_num = -1;
    const char *card_str = NULL;
    if (snd_config_get_integer(n, &card_num) == 0) {
        return (int)card_num;
    }
    if (snd_config_get_string(n, &card_str) == 0 && card_str && card_str[0]) {
        char *endp = NULL;
        long v = strtol(card_str, &endp, 10);
        if (endp && *endp == '\0') return (int)v;
        return snd_card_get_index(card_str);
    }
    return -1;
}

extern int _snd_pcm_hw_open(snd_pcm_t **pcmp, const char *name,
                            snd_config_t *root, snd_config_t *conf,
                            snd_pcm_stream_t stream, int mode);

SND_PCM_PLUGIN_DEFINE_FUNC(usbeq) {
    snd_config_iterator_t i, next;
    snd_config_t *sconf = NULL;
    snd_config_t *pcm_conf = NULL;
    int card_idx = -1;
    int err;

    snd_config_for_each(i, next, conf) {
        snd_config_t *n = snd_config_iterator_entry(i);
        const char *id = NULL;
        if (snd_config_get_id(n, &id) < 0 || !id) continue;
        if (strcmp(id, "comment") == 0 || strcmp(id, "type") == 0 || strcmp(id, "hint") == 0)
            continue;
        if (strcmp(id, "slave") == 0) {
            sconf = n;
            continue;
        }
        if (strcmp(id, "card") == 0) {
            card_idx = resolve_card_index(n);
            continue;
        }
        if (strcmp(id, "device") == 0 || strcmp(id, "subdevice") == 0) {
            continue;
        }
    }

    if (!sconf) {
        SNDERR("usbeq: slave is not defined");
        return -EINVAL;
    }

    /* Passthrough directly to hw for capture streams or card 0 (built-in codec) */
    if (stream != SND_PCM_STREAM_PLAYBACK || card_idx <= 0) {
        err = snd_config_search(sconf, "pcm", &pcm_conf);
        if (err < 0 || !pcm_conf) {
            SNDERR("usbeq: slave.pcm is not defined");
            return -EINVAL;
        }
        return _snd_pcm_hw_open(pcmp, name, root, pcm_conf, stream, mode);
    }

    UsbEqPriv *priv = calloc(1, sizeof(*priv));
    if (!priv) return -ENOMEM;

    priv->ext.version  = SND_PCM_EXTPLUG_VERSION;
    priv->ext.name     = "USB Audio Global EQ";
    priv->ext.callback = &usbeq_callback;
    priv->ext.private_data = priv;

    err = snd_pcm_extplug_create(&priv->ext, name, root, sconf, stream, mode);
    if (err < 0) {
        free(priv);
        return err;
    }

    static const unsigned int fmts[] = {
        SND_PCM_FORMAT_S16_LE,
        SND_PCM_FORMAT_S24_3LE,
        SND_PCM_FORMAT_S24_LE,
        SND_PCM_FORMAT_S32_LE,
        SND_PCM_FORMAT_FLOAT_LE
    };
    snd_pcm_extplug_set_param_list(&priv->ext, SND_PCM_EXTPLUG_HW_FORMAT,
                                   (unsigned int)(sizeof(fmts) / sizeof(fmts[0])), fmts);
    snd_pcm_extplug_set_slave_param_list(&priv->ext, SND_PCM_EXTPLUG_HW_FORMAT,
                                         (unsigned int)(sizeof(fmts) / sizeof(fmts[0])), fmts);
    snd_pcm_extplug_set_param_minmax(&priv->ext, SND_PCM_EXTPLUG_HW_CHANNELS, 1, USBEQ_MAX_CH);
    snd_pcm_extplug_set_slave_param_minmax(&priv->ext, SND_PCM_EXTPLUG_HW_CHANNELS, 1, USBEQ_MAX_CH);

    try_map_shm(priv);
    *pcmp = priv->ext.pcm;
    return 0;
}

SND_PCM_PLUGIN_SYMBOL(usbeq);
