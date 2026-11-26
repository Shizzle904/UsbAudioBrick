#define _POSIX_C_SOURCE 200809L

#include "audio_ctrl.h"
#include "cJSON.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static char             g_appdir[256] = ".";
static char             g_settings_path[320];
static char             g_presets_path[320];
static UsbAudioSettings g_settings;
static EqPreset         g_presets[USBEQ_MAX_PRESETS];
static int              g_preset_count = USBEQ_MAX_PRESETS;

static int run_daemon_sh(const char *arg) {
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "%s/scripts/daemon.sh %s >/dev/null 2>&1", g_appdir, arg);
    int rc = system(cmd);
    if (rc == -1) return -1;
    return WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
}

static int file_contains(const char *path, const char *needle) {
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    char line[256];
    int ok = 0;
    while (fgets(line, sizeof(line), fp)) {
        if (strstr(line, needle)) { ok = 1; break; }
    }
    fclose(fp);
    return ok;
}

static int read_daemon_pid(void) {
    FILE *fp = fopen(USBEQ_DAEMON_PID, "r");
    if (!fp) return 0;
    int pid = 0;
    if (fscanf(fp, "%d", &pid) != 1) pid = 0;
    fclose(fp);
    if (pid > 1 && kill(pid, 0) == 0) return pid;
    return 0;
}

void audio_ctrl_init(const char *appdir) {
    if (appdir && appdir[0]) {
        snprintf(g_appdir, sizeof(g_appdir), "%s", appdir);
    }
    snprintf(g_settings_path, sizeof(g_settings_path), "%s/settings.json", g_appdir);
    snprintf(g_presets_path, sizeof(g_presets_path), "%s/eq_presets.json", g_appdir);

    g_preset_count = eq_load_presets_json(g_presets_path, g_presets, USBEQ_MAX_PRESETS);
    if (g_preset_count <= 0) {
        eq_init_builtin_presets(g_presets, &g_preset_count);
    }
    if (eq_load_settings_json(g_settings_path, &g_settings) != 0) {
        eq_settings_default(&g_settings);
        eq_save_settings_json(g_settings_path, &g_settings);
    }
    audio_ctrl_push_eq_live();
}

void audio_ctrl_poll(AudioSnapshot *snap) {
    memset(snap, 0, sizeof(*snap));
    snap->card_index = -1;
    snap->daemon_pid = read_daemon_pid();
    snap->daemon_running = (snap->daemon_pid > 0) ? 1 : 0;
    snap->boot_autostart = (access(USBEQ_BOOT_FILE, F_OK) == 0) ? 1 : 0;
    snap->eq_plugin_installed = (access(USBEQ_PLUGIN_DST, F_OK) == 0) ? 1 : 0;
    snap->asound_hooked = file_contains("/etc/asound.conf", "BEGIN USBAUDIO_EQ");
    snap->vol_curve = g_settings.vol_curve;

    FILE *fp = fopen(USBEQ_STATE_PATH, "rb");
    if (!fp) return;
    char buf[2048];
    size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    buf[n] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (!root) return;

    cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(root, "rss_kb");
    if (cJSON_IsNumber(v)) snap->rss_kb = v->valueint;
    v = cJSON_GetObjectItemCaseSensitive(root, "connected");
    if (cJSON_IsBool(v)) snap->connected = cJSON_IsTrue(v) ? 1 : 0;
    else if (cJSON_IsNumber(v)) snap->connected = v->valueint ? 1 : 0;
    v = cJSON_GetObjectItemCaseSensitive(root, "card_index");
    if (cJSON_IsNumber(v)) snap->card_index = v->valueint;
    v = cJSON_GetObjectItemCaseSensitive(root, "card_name");
    if (cJSON_IsString(v) && v->valuestring) snprintf(snap->card_name, sizeof(snap->card_name), "%s", v->valuestring);
    v = cJSON_GetObjectItemCaseSensitive(root, "mixer_name");
    if (cJSON_IsString(v) && v->valuestring) snprintf(snap->mixer_name, sizeof(snap->mixer_name), "%s", v->valuestring);
    v = cJSON_GetObjectItemCaseSensitive(root, "hw_min");
    if (cJSON_IsNumber(v)) snap->hw_min = (long)v->valuedouble;
    v = cJSON_GetObjectItemCaseSensitive(root, "hw_max");
    if (cJSON_IsNumber(v)) snap->hw_max = (long)v->valuedouble;
    v = cJSON_GetObjectItemCaseSensitive(root, "hw_cur");
    if (cJSON_IsNumber(v)) snap->hw_cur = (long)v->valuedouble;
    v = cJSON_GetObjectItemCaseSensitive(root, "db_min");
    if (cJSON_IsNumber(v)) snap->db_min = v->valuedouble;
    v = cJSON_GetObjectItemCaseSensitive(root, "db_max");
    if (cJSON_IsNumber(v)) snap->db_max = v->valuedouble;
    v = cJSON_GetObjectItemCaseSensitive(root, "db_cur");
    if (cJSON_IsNumber(v)) snap->db_cur = v->valuedouble;
    v = cJSON_GetObjectItemCaseSensitive(root, "sys_vol");
    if (cJSON_IsNumber(v)) snap->sys_vol = v->valueint;
    v = cJSON_GetObjectItemCaseSensitive(root, "muted");
    if (cJSON_IsBool(v)) snap->muted = cJSON_IsTrue(v) ? 1 : 0;
    else if (cJSON_IsNumber(v)) snap->muted = v->valueint ? 1 : 0;
    v = cJSON_GetObjectItemCaseSensitive(root, "sw_vol_fallback");
    if (cJSON_IsBool(v)) snap->sw_vol_fallback = cJSON_IsTrue(v) ? 1 : 0;
    else if (cJSON_IsNumber(v)) snap->sw_vol_fallback = v->valueint ? 1 : 0;

    cJSON_Delete(root);
}

int audio_ctrl_daemon_start(void) {
    return run_daemon_sh("start");
}

int audio_ctrl_daemon_stop(void) {
    return run_daemon_sh("stop");
}

int audio_ctrl_install_eq(void) {
    return run_daemon_sh("install_eq");
}

int audio_ctrl_uninstall_eq(void) {
    return run_daemon_sh("uninstall_eq");
}

int audio_ctrl_set_boot_autostart(int enable) {
    if (!enable) {
        if (unlink(USBEQ_BOOT_FILE) != 0 && errno != ENOENT) return -1;
        return 0;
    }
    mkdir(USBEQ_BOOT_DIR, 0755);
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s.tmp", USBEQ_BOOT_FILE);
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return -1;
    fprintf(fp, "#!/bin/sh\n/mnt/SDCARD/Apps/UsbAudio/scripts/daemon.sh boot >/tmp/usbaudio_boot.log 2>&1 &\n");
    if (fflush(fp) != 0 || fclose(fp) != 0) {
        unlink(tmp);
        return -1;
    }
    if (rename(tmp, USBEQ_BOOT_FILE) != 0) {
        unlink(tmp);
        return -1;
    }
    chmod(USBEQ_BOOT_FILE, 0755);
    return 0;
}

UsbAudioSettings *audio_ctrl_settings(void) {
    return &g_settings;
}

EqPreset *audio_ctrl_presets(int *out_count) {
    if (out_count) *out_count = g_preset_count;
    return g_presets;
}

const char *audio_ctrl_active_preset_name(void) {
    for (int i = 0; i < g_preset_count; i++) {
        if (strcmp(g_presets[i].id, g_settings.active_preset_id) == 0) {
            return g_presets[i].name;
        }
    }
    if (strcmp(g_settings.active_preset_id, "modified") == 0) return "已微调 (未保存)";
    return g_settings.active_preset_id[0] ? g_settings.active_preset_id : "平直原声";
}

void audio_ctrl_push_eq_live(void) {
    UsbEqShm shm;
    eq_settings_to_shm(&g_settings, &shm);
    eq_shm_write(&shm, 1);
}

int audio_ctrl_save_settings(void) {
    int rc = eq_save_settings_json(g_settings_path, &g_settings);
    audio_ctrl_push_eq_live();
    FILE *fp = fopen(USBEQ_RELOAD_FLAG, "w");
    if (fp) fclose(fp);
    return rc;
}

int audio_ctrl_apply_preset(int idx) {
    if (idx < 0 || idx >= g_preset_count) return -1;
    eq_apply_preset_to_settings(&g_presets[idx], &g_settings);
    return audio_ctrl_save_settings();
}

int audio_ctrl_save_custom_preset(int custom_slot_idx) {
    if (custom_slot_idx < 0 || custom_slot_idx >= USBEQ_CUSTOM_SLOTS) return -1;
    int idx = USBEQ_BUILTIN_PRESETS + custom_slot_idx;
    if (idx >= g_preset_count) return -1;

    EqPreset *dst = &g_presets[idx];
    dst->eq_mode = g_settings.eq_mode;
    dst->auto_preamp = g_settings.auto_preamp;
    dst->preamp_db = g_settings.preamp_db;
    for (int i = 0; i < USBEQ_MAX_BANDS; i++) {
        dst->bands[i] = g_settings.bands[i];
    }
    snprintf(g_settings.active_preset_id, sizeof(g_settings.active_preset_id), "%s", dst->id);

    int rc = eq_save_presets_json(g_presets_path, g_presets, g_preset_count);
    if (rc == 0) rc = audio_ctrl_save_settings();
    return rc;
}

int audio_ctrl_reset_custom_preset(int custom_slot_idx) {
    if (custom_slot_idx < 0 || custom_slot_idx >= USBEQ_CUSTOM_SLOTS) return -1;
    int idx = USBEQ_BUILTIN_PRESETS + custom_slot_idx;
    if (idx >= g_preset_count) return -1;

    EqPreset *dst = &g_presets[idx];
    dst->eq_mode = EQ_MODE_GEQ;
    dst->auto_preamp = 1;
    dst->preamp_db = 0.0f;
    for (int i = 0; i < USBEQ_MAX_BANDS; i++) {
        dst->bands[i].type = EQ_TYPE_PK;
        dst->bands[i].enabled = 1;
        dst->bands[i].freq_hz = USBEQ_DEFAULT_FREQS[i];
        dst->bands[i].gain_db = 0.0f;
        dst->bands[i].q = 1.414f;
    }
    return eq_save_presets_json(g_presets_path, g_presets, g_preset_count);
}

int audio_ctrl_read_log_lines(char lines[][160], int max_lines) {
    FILE *fp;
    char buf[512];
    int total = 0;
    int cap = max_lines > 0 ? max_lines : 1;
    int write_idx = 0;

    if (!lines || max_lines <= 0) return 0;
    fp = fopen(USBEQ_DAEMON_LOG, "r");
    if (!fp) return 0;

    while (fgets(buf, sizeof(buf), fp) != NULL) {
        size_t len = strlen(buf);
        while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) buf[--len] = '\0';
        snprintf(lines[write_idx], 160, "%.159s", buf);
        write_idx = (write_idx + 1) % cap;
        total++;
    }
    fclose(fp);

    if (total <= cap) return total;

    char (*ordered)[160] = calloc((size_t)cap, 160);
    if (!ordered) return cap;
    for (int i = 0; i < cap; i++) {
        int src = (write_idx + i) % cap;
        memcpy(ordered[i], lines[src], 160);
    }
    memcpy(lines, ordered, (size_t)cap * 160);
    free(ordered);
    return cap;
}

void audio_ctrl_clear_log(void) {
    FILE *fp = fopen(USBEQ_DAEMON_LOG, "w");
    if (fp) fclose(fp);
}
