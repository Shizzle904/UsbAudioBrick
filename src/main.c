#define _POSIX_C_SOURCE 200809L
#include "platform.h"
#include "ui_gfx.h"
#include "audio_ctrl.h"
#include "preview_audio.h"

#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define WIN_W 1024
#define WIN_H 768

typedef enum {
    TAB_CTRL = 0,
    TAB_DAC,
    TAB_EQ,
    TAB_PRESETS,
    TAB_COUNT
} UiTab;

static const char *TAB_NAMES[TAB_COUNT] = {
    "状态控制", "DAC 详情", "多段 EQ", "预设与日志"
};

static const SDL_Color COL_BG       = { 14, 16, 24, 255 };
static const SDL_Color COL_BAR      = { 22, 26, 38, 255 };
static const SDL_Color COL_CARD     = { 26, 30, 44, 255 };
static const SDL_Color COL_CARD_SEL = { 38, 48, 70, 255 };
static const SDL_Color COL_PANEL    = { 20, 24, 35, 255 };
static const SDL_Color COL_WHITE    = { 242, 245, 252, 255 };
static const SDL_Color COL_GRAY     = { 170, 176, 192, 255 };
static const SDL_Color COL_DIM      = { 108, 114, 132, 255 };
static const SDL_Color COL_ACCENT   = { 100, 210, 150, 255 };
static const SDL_Color COL_BADGE    = { 38, 86, 68, 255 };
static const SDL_Color COL_BLUE     = { 110, 180, 250, 255 };
static const SDL_Color COL_BLUE_BG  = { 34, 58, 92, 255 };
static const SDL_Color COL_ERR      = { 235, 100, 100, 255 };
static const SDL_Color COL_ERR_BG   = { 92, 34, 42, 255 };
static const SDL_Color COL_WARN     = { 240, 185, 90, 255 };
static const SDL_Color COL_WARN_BG  = { 86, 66, 30, 255 };

/* ---------------- Toast ---------------- */
static char   g_toast[160];
static Uint32 g_toast_until = 0;

static void show_toast(const char *msg) {
    if (!msg || !msg[0]) return;
    snprintf(g_toast, sizeof(g_toast), "%s", msg);
    g_toast_until = SDL_GetTicks() + 2400;
}

/* ---------------- App State ---------------- */
static UiTab         g_tab = TAB_CTRL;
static int           g_want_quit = 0;
static AudioSnapshot g_snap;
static UsbDacDetail  g_dac_detail;
static int           g_dac_scroll = 0;

#define CTRL_ITEMS 9
static int g_ctrl_sel = 0;
static int g_ctrl_scroll = 0;

/* EQ Tab state */
enum {
    EQ_PARAM_GAIN = 0,
    EQ_PARAM_FREQ,
    EQ_PARAM_Q,
    EQ_PARAM_TYPE,
    EQ_PARAM_PREAMP,
    EQ_PARAM_COUNT
};
static int    g_eq_band = 0;
static int    g_eq_param = EQ_PARAM_GAIN;
static int    g_eq_dirty = 0;
static Uint32 g_eq_save_at = 0;

/* Presets & Logs Tab */
static int g_preset_sel = 0;
#define LOG_BUF_LINES 80
#define LOG_VIS_LINES 8
static char g_log_lines[LOG_BUF_LINES][160];
static int  g_log_count = 0;
static int  g_log_scroll = 0;

/* Save Preset Modal */
static int g_save_modal_open = 0;
static int g_save_slot_sel = 0; /* 0..3 -> custom1..4 */

/* Confirm modal */
typedef enum {
    CONF_NONE = 0,
    CONF_UNINSTALL_EQ,
    CONF_STOP_AND_QUIT
} ConfirmKind;
static int         g_confirm_open = 0;
static ConfirmKind g_confirm_kind = CONF_NONE;
static char        g_confirm_title[96];
static char        g_confirm_sub[256];
static int         g_confirm_sel = 0;

/* Quick Menu */
#define MENU_ITEMS 5
static int g_menu_open = 0;
static int g_menu_sel = 0;

/* ---------------- Helpers ---------------- */
static void flush_eq_if_dirty(int force) {
    if (!g_eq_dirty) return;
    if (force || SDL_GetTicks() >= g_eq_save_at) {
        audio_ctrl_save_settings();
        g_eq_dirty = 0;
    }
}

static void sync_preview_device(void) {
    int tgt = audio_ctrl_get_eq_target();
    if (tgt == EQ_TARGET_USB && g_snap.connected && g_snap.card_index >= 0) {
        char dev[32];
        snprintf(dev, sizeof(dev), "plughw:%d,0", g_snap.card_index);
        preview_audio_set_device(dev);
    } else {
        preview_audio_set_device("");
    }
}

static void toggle_eq_target(void) {
    flush_eq_if_dirty(1);
    int next = (audio_ctrl_get_eq_target() == EQ_TARGET_USB) ? EQ_TARGET_BUILTIN : EQ_TARGET_USB;
    audio_ctrl_set_eq_target(next);
    sync_preview_device();
    char msg[96];
    snprintf(msg, sizeof(msg), "EQ 编辑对象已切换为: %s (独立配置)", audio_ctrl_eq_target_label(next));
    show_toast(msg);
}

static void mark_eq_dirty(void) {
    int tgt = audio_ctrl_get_eq_target();
    EqProfile prof;
    audio_ctrl_get_target_profile(tgt, &prof);
    if (strncmp(prof.active_preset_id, "custom", 6) != 0) {
        snprintf(prof.active_preset_id, sizeof(prof.active_preset_id), "modified");
        audio_ctrl_set_target_profile(tgt, &prof);
    }
    audio_ctrl_push_eq_live();
    g_eq_dirty = 1;
    g_eq_save_at = SDL_GetTicks() + 600;
}

static void refresh_logs(int stick_bottom) {
    g_log_count = audio_ctrl_read_log_lines(g_log_lines, LOG_BUF_LINES);
    int max_sc = (g_log_count > LOG_VIS_LINES) ? (g_log_count - LOG_VIS_LINES) : 0;
    if (stick_bottom || g_log_scroll > max_sc) g_log_scroll = max_sc;
    if (g_log_scroll < 0) g_log_scroll = 0;
}

static void ensure_ctrl_visible(void) {
    const int vis = 6;
    if (g_ctrl_sel < g_ctrl_scroll) g_ctrl_scroll = g_ctrl_sel;
    if (g_ctrl_sel >= g_ctrl_scroll + vis) g_ctrl_scroll = g_ctrl_sel - (vis - 1);
    if (g_ctrl_scroll < 0) g_ctrl_scroll = 0;
}

static void open_confirm(ConfirmKind kind, const char *title, const char *sub) {
    g_confirm_open = 1;
    g_confirm_kind = kind;
    g_confirm_sel = 0;
    snprintf(g_confirm_title, sizeof(g_confirm_title), "%s", title ? title : "确认操作");
    snprintf(g_confirm_sub, sizeof(g_confirm_sub), "%s", sub ? sub : "");
}

static int altset_is_dsd(const UsbDacAltset *a, int *out_bpw) {
    if (!a) return 0;
    int is_dsd = (strstr(a->format, "DSD") != NULL || a->bit_depth == 1);
    if (!is_dsd) return 0;
    int bpw = 32;
    if (strstr(a->format, "16")) bpw = 16;
    else if (strstr(a->format, "U8")) bpw = 8;
    if (out_bpw) *out_bpw = bpw;
    return 1;
}

static int collect_altset_dsd_osrs(const UsbDacAltset *a, int *osrs, int max_n) {
    int bpw = 32;
    if (!altset_is_dsd(a, &bpw) || max_n <= 0) return 0;
    static const int std_osrs[] = { 64, 128, 256, 512, 1024 };
    int cnt = 0;
    for (size_t s = 0; s < sizeof(std_osrs) / sizeof(std_osrs[0]) && cnt < max_n; s++) {
        int need_rate = (44100 * std_osrs[s]) / bpw;
        int matched = 0;
        if (a->continuous && a->rate_min > 0 && a->rate_max > 0) {
            if (need_rate >= a->rate_min && need_rate <= a->rate_max) matched = 1;
        }
        for (int i = 0; i < a->num_rates && !matched; i++) {
            if (a->rates[i] == need_rate) matched = 1;
        }
        if (matched) osrs[cnt++] = std_osrs[s];
    }
    return cnt;
}

static void fmt_dac_dsd_summary(const UsbDacDetail *d, char *out, size_t n) {
    int nat_osrs[8];
    int nat_n = 0;
    int dop_max = 0;
    for (int i = 0; i < d->num_altsets; i++) {
        const UsbDacAltset *a = &d->altsets[i];
        int bpw = 0;
        if (altset_is_dsd(a, &bpw)) {
            int tmp[8];
            int tn = collect_altset_dsd_osrs(a, tmp, 8);
            for (int k = 0; k < tn; k++) {
                int dup = 0;
                for (int j = 0; j < nat_n; j++) if (nat_osrs[j] == tmp[k]) dup = 1;
                if (!dup && nat_n < 8) nat_osrs[nat_n++] = tmp[k];
            }
        } else if (a->bit_depth >= 24) {
            for (int r = 0; r < a->num_rates; r++) {
                if (a->rates[r] >= 705600 && dop_max < 256) dop_max = 256;
                else if (a->rates[r] >= 352800 && dop_max < 128) dop_max = 128;
                else if (a->rates[r] >= 176400 && dop_max < 64) dop_max = 64;
            }
        }
    }
    for (int i = 0; i < nat_n; i++) {
        for (int j = i + 1; j < nat_n; j++) {
            if (nat_osrs[j] < nat_osrs[i]) { int t = nat_osrs[i]; nat_osrs[i] = nat_osrs[j]; nat_osrs[j] = t; }
        }
    }
    if (nat_n > 0) {
        char nbuf[96] = "";
        for (int i = 0; i < nat_n; i++) {
            char tk[16];
            snprintf(tk, sizeof(tk), "%sDSD%d", i > 0 ? "/" : "", nat_osrs[i]);
            strncat(nbuf, tk, sizeof(nbuf) - strlen(nbuf) - 1);
        }
        if (dop_max >= 64) snprintf(out, n, "原生 %s · DoP 最高 DSD%d", nbuf, dop_max);
        else snprintf(out, n, "原生 %s", nbuf);
    } else if (dop_max >= 64) {
        snprintf(out, n, "DoP 最高 DSD%d (无原生 DSD Altset)", dop_max);
    } else {
        snprintf(out, n, "不支持 DSD");
    }
}

static void fmt_freq_short(float hz, char *buf, size_t sz) {
    if (hz >= 1000.0f) {
        float khz = hz / 1000.0f;
        if (fabsf(khz - roundf(khz)) < 0.05f) snprintf(buf, sz, "%.0fk", khz);
        else snprintf(buf, sz, "%.1fk", khz);
    } else {
        snprintf(buf, sz, "%.0f", hz);
    }
}

/* ---------------- Actions ---------------- */
static void run_ctrl_item(int idx) {
    UsbAudioSettings *cfg = audio_ctrl_settings();

    switch (idx) {
    case 0:
        if (g_snap.daemon_running) {
            if (audio_ctrl_daemon_stop() == 0) show_toast("已停止后台音量同步守护");
            else show_toast("停止守护失败");
        } else {
            if (audio_ctrl_daemon_start() == 0) show_toast("已启动后台音量同步守护");
            else show_toast("启动守护失败");
        }
        audio_ctrl_poll(&g_snap);
        break;
    case 1: {
        int next = !g_snap.boot_autostart;
        if (audio_ctrl_set_boot_autostart(next) == 0) {
            g_snap.boot_autostart = next;
            cfg->eq_install_on_boot = next;
            audio_ctrl_save_settings();
            show_toast(next ? "已注册开机自启 (插入耳机即同步)" : "已取消开机自启");
        } else {
            show_toast("写入开机脚本失败");
        }
        break;
    }
    case 2:
        toggle_eq_target();
        break;
    case 3:
        cfg->eq_enabled = !cfg->eq_enabled;
        audio_ctrl_save_settings();
        show_toast(cfg->eq_enabled ? "USB DAC 全局 EQ 已开启" : "USB DAC 全局 EQ 已直通关闭");
        break;
    case 4:
        cfg->builtin_eq.eq_enabled = !cfg->builtin_eq.eq_enabled;
        audio_ctrl_save_settings();
        show_toast(cfg->builtin_eq.eq_enabled ? "内置声卡全局 EQ 已开启 (3.5mm/扬声器/游戏)"
                                              : "内置声卡全局 EQ 已直通关闭");
        break;
    case 5:
        cfg->vol_curve = (cfg->vol_curve + 1) % VOL_CURVE_COUNT;
        audio_ctrl_save_settings();
        show_toast(vol_curve_label(cfg->vol_curve));
        break;
    case 6:
        if (g_snap.eq_plugin_installed && g_snap.asound_hooked && g_snap.builtin_dmix_eq_hooked) {
            open_confirm(CONF_UNINSTALL_EQ, "卸载全局 EQ 插件?",
                         "将恢复原始 /etc/asound.conf 并移除 ALSA EQ 插件，之后仅保留音量同步功能。");
        } else {
            if (audio_ctrl_install_eq() == 0) {
                audio_ctrl_poll(&g_snap);
                show_toast("ALSA 全局 EQ 插件安装成功（USB + 内置直通/混音均已挂载）");
            } else {
                show_toast("安装 ALSA EQ 插件失败");
            }
        }
        break;
    case 7: {
        sync_preview_device();
        int next_mode = (preview_audio_get_mode() + 1) % PREVIEW_COUNT;
        preview_audio_set_mode(next_mode);
        char msg[80];
        snprintf(msg, sizeof(msg), "试听音源 (%s): %s",
                 audio_ctrl_eq_target_label(audio_ctrl_get_eq_target()),
                 preview_audio_mode_label(next_mode));
        show_toast(msg);
        break;
    }
    case 8:
        flush_eq_if_dirty(1);
        g_want_quit = 1;
        break;
    }
}

static void adjust_eq_param(int delta) {
    int tgt = audio_ctrl_get_eq_target();
    EqProfile prof;
    audio_ctrl_get_target_profile(tgt, &prof);
    UsbEqBand *b = &prof.bands[g_eq_band];
    int param = (prof.eq_mode == EQ_MODE_GEQ && g_eq_param != EQ_PARAM_PREAMP)
                ? EQ_PARAM_GAIN : g_eq_param;

    switch (param) {
    case EQ_PARAM_GAIN: {
        float g = b->gain_db + (float)delta * 0.5f;
        if (g > 12.0f) g = 12.0f;
        if (g < -12.0f) g = -12.0f;
        b->gain_db = roundf(g * 2.0f) / 2.0f;
        break;
    }
    case EQ_PARAM_FREQ: {
        float factor = (delta > 0) ? 1.059463f : (1.0f / 1.059463f); /* 1/12 octave */
        float f = b->freq_hz * factor;
        if (f < 20.0f) f = 20.0f;
        if (f > 20000.0f) f = 20000.0f;
        b->freq_hz = roundf(f);
        break;
    }
    case EQ_PARAM_Q: {
        float q = b->q + (float)delta * 0.1f;
        if (q < 0.3f) q = 0.3f;
        if (q > 10.0f) q = 10.0f;
        b->q = roundf(q * 10.0f) / 10.0f;
        break;
    }
    case EQ_PARAM_TYPE: {
        b->type = (b->type + (delta > 0 ? 1 : 2)) % 3;
        break;
    }
    case EQ_PARAM_PREAMP: {
        if (prof.auto_preamp && delta != 0) {
            prof.auto_preamp = 0;
            show_toast("已切换为手动 Preamp");
        } else {
            float p = prof.preamp_db + (float)delta * 0.5f;
            if (p > 6.0f) p = 6.0f;
            if (p < -15.0f) p = -15.0f;
            prof.preamp_db = roundf(p * 2.0f) / 2.0f;
        }
        break;
    }
    }
    audio_ctrl_set_target_profile(tgt, &prof);
    mark_eq_dirty();
}

static void handle_dir(int bt) {
    if (g_confirm_open) return;

    if (g_save_modal_open) {
        if (bt == BT_UP) g_save_slot_sel = (g_save_slot_sel + USBEQ_CUSTOM_SLOTS - 1) % USBEQ_CUSTOM_SLOTS;
        else if (bt == BT_DOWN) g_save_slot_sel = (g_save_slot_sel + 1) % USBEQ_CUSTOM_SLOTS;
        return;
    }

    if (g_menu_open) {
        if (bt == BT_UP) g_menu_sel = (g_menu_sel + MENU_ITEMS - 1) % MENU_ITEMS;
        else if (bt == BT_DOWN) g_menu_sel = (g_menu_sel + 1) % MENU_ITEMS;
        return;
    }

    if (g_tab == TAB_CTRL) {
        if (bt == BT_UP) {
            g_ctrl_sel = (g_ctrl_sel + CTRL_ITEMS - 1) % CTRL_ITEMS;
            ensure_ctrl_visible();
        } else if (bt == BT_DOWN) {
            g_ctrl_sel = (g_ctrl_sel + 1) % CTRL_ITEMS;
            ensure_ctrl_visible();
        }
    } else if (g_tab == TAB_DAC) {
        int max_sc = g_dac_detail.num_altsets > 4 ? g_dac_detail.num_altsets - 4 : 0;
        if (bt == BT_UP && g_dac_scroll > 0) g_dac_scroll--;
        else if (bt == BT_DOWN && g_dac_scroll < max_sc) g_dac_scroll++;
    } else if (g_tab == TAB_EQ) {
        if (bt == BT_LEFT) {
            g_eq_band = (g_eq_band + USBEQ_MAX_BANDS - 1) % USBEQ_MAX_BANDS;
        } else if (bt == BT_RIGHT) {
            g_eq_band = (g_eq_band + 1) % USBEQ_MAX_BANDS;
        } else if (bt == BT_UP) {
            adjust_eq_param(+1);
        } else if (bt == BT_DOWN) {
            adjust_eq_param(-1);
        }
    } else if (g_tab == TAB_PRESETS) {
        int pcount = 0;
        audio_ctrl_presets(&pcount);
        if (bt == BT_LEFT || bt == BT_RIGHT) {
            int col = g_preset_sel % 2;
            int row = g_preset_sel / 2;
            int cand = row * 2 + (1 - col);
            if (cand < pcount) g_preset_sel = cand;
        } else if (bt == BT_UP) {
            g_preset_sel = (g_preset_sel - 2 + pcount) % pcount;
            if (g_preset_sel >= pcount) g_preset_sel = pcount - 1;
        } else if (bt == BT_DOWN) {
            g_preset_sel = (g_preset_sel + 2);
            if (g_preset_sel >= pcount) g_preset_sel %= 2;
        }
    }
}

static void handle_press(int bt) {
    if (bt == BT_SELECT) {
        if (platform_is_screen_off()) platform_screen_wake();
        else platform_screen_off(ui_renderer());
        return;
    }
    if (platform_is_screen_off()) return;

    if (g_save_modal_open) {
        if (bt == BT_B || bt == BT_MENU) {
            g_save_modal_open = 0;
        } else if (bt == BT_A) {
            flush_eq_if_dirty(1);
            if (audio_ctrl_save_custom_preset(g_save_slot_sel) == 0) {
                char msg[64];
                snprintf(msg, sizeof(msg), "已保存到 自定义 %d", g_save_slot_sel + 1);
                show_toast(msg);
            } else {
                show_toast("保存自定义预设失败");
            }
            g_save_modal_open = 0;
        }
        return;
    }

    if (g_confirm_open) {
        if (bt == BT_UP || bt == BT_DOWN || bt == BT_LEFT || bt == BT_RIGHT) {
            g_confirm_sel = !g_confirm_sel;
        } else if (bt == BT_B || bt == BT_MENU) {
            g_confirm_open = 0;
        } else if (bt == BT_A) {
            ConfirmKind k = g_confirm_kind;
            int sel = g_confirm_sel;
            g_confirm_open = 0;
            if (sel == 1) {
                if (k == CONF_UNINSTALL_EQ) {
                    if (audio_ctrl_uninstall_eq() == 0) show_toast("已卸载全局 EQ 插件并恢复原配置");
                    else show_toast("卸载 EQ 插件失败");
                    audio_ctrl_poll(&g_snap);
                } else if (k == CONF_STOP_AND_QUIT) {
                    flush_eq_if_dirty(1);
                    audio_ctrl_daemon_stop();
                    g_want_quit = 1;
                }
            }
        }
        return;
    }

    if (bt == BT_MENU) {
        g_menu_open = !g_menu_open;
        g_menu_sel = 0;
        return;
    }

    if (g_menu_open) {
        if (bt == BT_B) {
            g_menu_open = 0;
        } else if (bt == BT_A) {
            g_menu_open = 0;
            if (g_menu_sel == 0) {
                toggle_eq_target();
            } else if (g_menu_sel == 1) {
                audio_ctrl_poll(&g_snap);
                if (g_tab == TAB_PRESETS) refresh_logs(1);
                show_toast("状态已刷新");
            } else if (g_menu_sel == 2) {
                flush_eq_if_dirty(1);
                g_want_quit = 1;
            } else if (g_menu_sel == 3) {
                open_confirm(CONF_STOP_AND_QUIT, "停止后台并退出?",
                             "将停止音量同步守护进程并退出 UI；若需插耳机继续自动同步，请选「返回桌面」。");
            }
        }
        return;
    }

    if (bt == BT_L1 || bt == BT_R1) {
        flush_eq_if_dirty(1);
        int d = (bt == BT_R1) ? 1 : -1;
        g_tab = (UiTab)(((int)g_tab + d + TAB_COUNT) % TAB_COUNT);
        if (g_tab == TAB_PRESETS) refresh_logs(1);
        else if (g_tab == TAB_DAC) {
            audio_ctrl_poll(&g_snap);
            audio_ctrl_get_dac_detail(&g_snap, &g_dac_detail);
            g_dac_scroll = 0;
        }
        return;
    }

    if (bt == BT_B) {
        flush_eq_if_dirty(1);
        g_want_quit = 1;
        return;
    }

    if (g_tab == TAB_CTRL) {
        if (bt == BT_A) run_ctrl_item(g_ctrl_sel);
        else if (bt == BT_X) {
            audio_ctrl_poll(&g_snap);
            show_toast("已刷新设备状态");
        }
    } else if (g_tab == TAB_DAC) {
        if (bt == BT_A || bt == BT_X) {
            audio_ctrl_poll(&g_snap);
            if (audio_ctrl_get_dac_detail(&g_snap, &g_dac_detail) == 0) {
                show_toast("已刷新 USB DAC 硬件详情");
            } else {
                show_toast("当前未接入外部 USB DAC");
            }
        }
    } else if (g_tab == TAB_EQ) {
        int tgt = audio_ctrl_get_eq_target();
        EqProfile prof;
        audio_ctrl_get_target_profile(tgt, &prof);
        if (bt == BT_A) {
            prof.eq_enabled = !prof.eq_enabled;
            audio_ctrl_set_target_profile(tgt, &prof);
            audio_ctrl_save_settings();
            char msg[96];
            snprintf(msg, sizeof(msg), "%s EQ %s",
                     audio_ctrl_eq_target_label(tgt),
                     prof.eq_enabled ? "已开启" : "已直通关闭 (Bypass)");
            show_toast(msg);
        } else if (bt == BT_X) {
            prof.eq_mode = (prof.eq_mode == EQ_MODE_GEQ) ? EQ_MODE_PEQ : EQ_MODE_GEQ;
            if (prof.eq_mode == EQ_MODE_GEQ) {
                if (g_eq_param != EQ_PARAM_GAIN && g_eq_param != EQ_PARAM_PREAMP) {
                    g_eq_param = EQ_PARAM_GAIN;
                }
            }
            audio_ctrl_set_target_profile(tgt, &prof);
            audio_ctrl_save_settings();
            show_toast(prof.eq_mode == EQ_MODE_PEQ ? "切换至 PEQ 参数模式 (可用 L2/R2 切参数)" : "切换至 GEQ 图示模式");
        } else if (bt == BT_Y) {
            sync_preview_device();
            int next_mode = (preview_audio_get_mode() + 1) % PREVIEW_COUNT;
            preview_audio_set_mode(next_mode);
            char msg[80];
            snprintf(msg, sizeof(msg), "试听音源 (%s): %s",
                     audio_ctrl_eq_target_label(tgt),
                     preview_audio_mode_label(next_mode));
            show_toast(msg);
        } else if (bt == BT_L2 || bt == BT_R2) {
            int d = (bt == BT_R2) ? 1 : -1;
            if (prof.eq_mode == EQ_MODE_GEQ) {
                g_eq_param = (g_eq_param == EQ_PARAM_GAIN) ? EQ_PARAM_PREAMP : EQ_PARAM_GAIN;
            } else {
                g_eq_param = (g_eq_param + d + EQ_PARAM_COUNT) % EQ_PARAM_COUNT;
            }
        } else if (bt == BT_START) {
            if (g_eq_param == EQ_PARAM_PREAMP && !prof.auto_preamp) {
                prof.auto_preamp = 1;
                audio_ctrl_set_target_profile(tgt, &prof);
                audio_ctrl_save_settings();
                show_toast("已开启自动防削波 Preamp");
            } else {
                g_save_modal_open = 1;
                g_save_slot_sel = 0;
            }
        }
    } else if (g_tab == TAB_PRESETS) {
        int pcount = 0;
        EqPreset *presets = audio_ctrl_presets(&pcount);
        if (bt == BT_A) {
            if (audio_ctrl_apply_preset(g_preset_sel) == 0) {
                char msg[112];
                snprintf(msg, sizeof(msg), "已应用预设至 %s: %s",
                         audio_ctrl_eq_target_label(audio_ctrl_get_eq_target()),
                         presets[g_preset_sel].name);
                show_toast(msg);
            }
        } else if (bt == BT_R2) {
            toggle_eq_target();
        } else if (bt == BT_START) {
            if (g_preset_sel >= USBEQ_BUILTIN_PRESETS) {
                int slot = g_preset_sel - USBEQ_BUILTIN_PRESETS;
                if (audio_ctrl_save_custom_preset(slot) == 0) {
                    char msg[96];
                    snprintf(msg, sizeof(msg), "当前 EQ 已保存至 %s", presets[g_preset_sel].name);
                    show_toast(msg);
                }
            } else {
                g_save_modal_open = 1;
                g_save_slot_sel = 0;
            }
        } else if (bt == BT_Y) {
            if (g_preset_sel >= USBEQ_BUILTIN_PRESETS) {
                int slot = g_preset_sel - USBEQ_BUILTIN_PRESETS;
                audio_ctrl_reset_custom_preset(slot);
                show_toast("已重置该自定义槽位为平直");
            } else {
                show_toast("内置预设不可修改，请按 Start 存到自定义槽位");
            }
        } else if (bt == BT_X) {
            refresh_logs(1);
            show_toast("日志已刷新");
        } else if (bt == BT_L2) {
            audio_ctrl_clear_log();
            refresh_logs(1);
            show_toast("日志已清空");
        }
    }
}

/* ---------------- Rendering ---------------- */
static int draw_badge(int x, int y, const char *txt, SDL_Color bg, SDL_Color fg) {
    int w = ui_text_width(F_XS, txt) + 18;
    if (w < 54) w = 54;
    ui_fill_round(x, y, w, 26, 6, bg);
    ui_draw_text(F_XS, txt, x + w / 2, y + 1, w - 6, ALIGN_CENTER, fg);
    return w;
}

static void draw_scrollbar(int x, int y, int w, int h, int scroll, int visible, int total, SDL_Color accent) {
    if (total <= visible || visible <= 0 || h <= 0) return;
    ui_fill_round(x, y, w, h, w / 2, (SDL_Color){ 32, 36, 52, 255 });
    int thumb_h = h * visible / total;
    if (thumb_h < 28) thumb_h = 28;
    if (thumb_h > h) thumb_h = h;
    int max_scroll = total - visible;
    int travel = h - thumb_h;
    int thumb_y = y + (max_scroll > 0 ? (travel * scroll / max_scroll) : 0);
    ui_fill_round(x, thumb_y, w, thumb_h, w / 2, accent);
}

static void draw_header(const PlatformStatus *st) {
    ui_fill(0, 0, WIN_W, 64, COL_BAR);
    int tx = 24;
    for (int i = 0; i < TAB_COUNT; i++) {
        int active = ((int)g_tab == i);
        int w = ui_text_width(F_S, TAB_NAMES[i]);
        ui_draw_text(F_S, TAB_NAMES[i], tx, 17, 160, ALIGN_LEFT, active ? COL_WHITE : COL_DIM);
        if (active) ui_fill_round(tx, 54, w, 4, 2, COL_ACCENT);
        tx += w + 24;
    }

    int tgt = audio_ctrl_get_eq_target();
    EqProfile cur_prof;
    audio_ctrl_get_target_profile(tgt, &cur_prof);
    char right[160];
    snprintf(right, sizeof(right), "%s EQ %s  ·  %d%%%s  %s",
             tgt == EQ_TARGET_BUILTIN ? "内置" : "USB",
             cur_prof.eq_enabled ? "开" : "关",
             st->bat_pct >= 0 ? st->bat_pct : 0,
             st->charging ? "+" : "",
             st->clock_str);
    int rw = ui_draw_text(F_XS, right, WIN_W - 24, 19, 380, ALIGN_RIGHT, COL_GRAY);
    if (g_snap.connected) {
        int dw = ui_text_width(F_XS, "DAC") + 16;
        if (dw < 46) dw = 46;
        int dx = WIN_W - 24 - rw - 14 - dw;
        ui_fill_round(dx, 18, dw, 28, 6, COL_BADGE);
        ui_rect_outline(dx, 18, dw, 28, 1, COL_ACCENT);
        ui_draw_text(F_XS, "DAC", dx + dw / 2, 19, dw - 4, ALIGN_CENTER, COL_ACCENT);
    } else if (g_snap.hp_plugged) {
        int dw = ui_text_width(F_XS, "3.5mm") + 16;
        if (dw < 62) dw = 62;
        int dx = WIN_W - 24 - rw - 14 - dw;
        ui_fill_round(dx, 18, dw, 28, 6, COL_BLUE_BG);
        ui_rect_outline(dx, 18, dw, 28, 1, COL_BLUE);
        ui_draw_text(F_XS, "3.5mm", dx + dw / 2, 19, dw - 4, ALIGN_CENTER, COL_BLUE);
    }
}

static void draw_footer(const char *hint);

static void fmt_rate_khz(int rate, char *buf, size_t sz) {
    if (rate <= 0) snprintf(buf, sz, "--");
    else if ((rate % 1000) == 0) snprintf(buf, sz, "%d kHz", rate / 1000);
    else snprintf(buf, sz, "%.1f kHz", (double)rate / 1000.0);
}

static void draw_dac_tab(void) {
    if (!g_snap.connected || !g_dac_detail.valid) {
        /* Show built-in audiocodec hardware capabilities & live hw_params */
        int bi_card = g_snap.builtin_card_index >= 0 ? g_snap.builtin_card_index : 0;
        char hw_fmt[32] = "", path[96];
        int hw_active = 0, hw_rate = 0, hw_ch = 0;
        snprintf(path, sizeof(path), "/proc/asound/card%d/pcm0p/sub0/hw_params", bi_card);
        FILE *fp = fopen(path, "r");
        if (fp) {
            char line[128];
            while (fgets(line, sizeof(line), fp)) {
                size_t l = strlen(line);
                while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
                if (strcmp(line, "closed") == 0) { hw_active = 0; break; }
                if (strncmp(line, "format:", 7) == 0) {
                    const char *p = line + 7;
                    while (*p == ' ' || *p == '\t') p++;
                    snprintf(hw_fmt, sizeof(hw_fmt), "%s", p);
                    hw_active = 1;
                } else if (strncmp(line, "channels:", 9) == 0) hw_ch = atoi(line + 9);
                else if (strncmp(line, "rate:", 5) == 0) hw_rate = atoi(line + 5);
            }
            fclose(fp);
        }

        ui_fill_round(24, 76, WIN_W - 48, 176, 14, COL_PANEL);
        ui_rect_outline(24, 76, WIN_W - 48, 176, 1, COL_BLUE);
        char b1[128], b2[180], b3[180];
        snprintf(b1, sizeof(b1), "内置声卡: Allwinner A133P audiocodec (sun50iw10codec · card %d)", bi_card);
        snprintf(b2, sizeof(b2), "输出端口: %s   ·   硬件格式: S16_LE / S24_LE (无 DSD)",
                 g_snap.hp_plugged ? "3.5mm 耳机已接入" : "机身内置扬声器");
        if (hw_active) {
            char sr[24];
            fmt_rate_khz(hw_rate, sr, sizeof(sr));
            snprintf(b3, sizeof(b3), "当前实时硬件链路 (hw_params): %s · %s · %d 声道",
                     hw_fmt[0] ? hw_fmt : "--", sr, hw_ch);
        } else {
            snprintf(b3, sizeof(b3), "当前实时硬件链路 (hw_params): 空闲 (前台播放器可独占直通 S24_LE)");
        }
        ui_draw_text(F_S,  b1, 44, 90,  WIN_W - 88, ALIGN_LEFT, COL_WHITE);
        ui_draw_text(F_XS, b2, 44, 128, WIN_W - 88, ALIGN_LEFT, COL_ACCENT);
        ui_draw_text(F_XS, b3, 44, 158, WIN_W - 88, ALIGN_LEFT, hw_active ? COL_BLUE : COL_GRAY);
        ui_draw_text(F_XS, "双独立 PLL 时钟: 44.1 kHz (22.5792M 0ppm) · 48 / 96 / 192 kHz (24.576M 0ppm)",
                     44, 188, WIN_W - 88, ALIGN_LEFT, COL_GRAY);
        ui_draw_text(F_XS, g_snap.builtin_dmix_eq_hooked
                           ? "全局 EQ 挂载: 独占直通 (plughw) + 全系统混音 (pcm.!Playback) 双链路就绪"
                           : "全局 EQ 挂载: 尚未挂载 pcm.!Playback (请在状态控制页重装 ALSA EQ 插件)",
                     44, 216, WIN_W - 88, ALIGN_LEFT,
                     g_snap.builtin_dmix_eq_hooked ? COL_ACCENT : COL_WARN);

        ui_fill_round(24, 272, WIN_W - 48, 124, 12, COL_CARD);
        ui_draw_text(F_S, "内置声卡支持档位 (硬件实测)", 44, 286, WIN_W - 88, ALIGN_LEFT, COL_WHITE);
        ui_draw_text(F_XS, "S24_LE (24-bit 独占直通): 44.1 kHz, 48 kHz, 96 kHz, 192 kHz (最高 9216 kbps)",
                     44, 322, WIN_W - 88, ALIGN_LEFT, COL_BLUE);
        ui_draw_text(F_XS, "S16_LE (16-bit / 全局混音): 44.1 kHz, 48 kHz, 96 kHz, 192 kHz · 插入 Type-C DAC 自动切换展示外部硬件详情",
                     44, 352, WIN_W - 88, ALIGN_LEFT, COL_GRAY);
        draw_footer("L1/R1 切换分页   A/X 刷新硬件状态   B 退出 (保持后台运行)");
        return;
    }

    /* Hardware summary card (y = 76..244) */
    ui_fill_round(24, 76, WIN_W - 48, 168, 14, COL_PANEL);
    ui_rect_outline(24, 76, WIN_W - 48, 168, 1, COL_ACCENT);

    char h1[160], h1r[64], h2[180], h3[180];
    snprintf(h1, sizeof(h1), "设备: %s", g_dac_detail.card_name[0] ? g_dac_detail.card_name : "USB Audio DAC");
    if (g_dac_detail.usbid[0]) {
        snprintf(h1r, sizeof(h1r), "card %d · USB %s", g_dac_detail.card_index, g_dac_detail.usbid);
    } else {
        snprintf(h1r, sizeof(h1r), "card %d", g_dac_detail.card_index);
    }
    if (g_dac_detail.sw_vol_fallback) {
        snprintf(h2, sizeof(h2), "音量控制: 软件音量降级 (无硬件混音器) · 当前 %.1f dB", g_dac_detail.db_cur);
    } else {
        snprintf(h2, sizeof(h2), "硬件混音器: %s · 当前 %.1f dB (量程 %.1f ~ %.1f dB)",
                 g_dac_detail.mixer_name[0] ? g_dac_detail.mixer_name : "PCM",
                 g_dac_detail.db_cur, g_dac_detail.db_min, g_dac_detail.db_max);
    }
    if (g_dac_detail.hw_active) {
        char hw_sr[24];
        fmt_rate_khz(g_dac_detail.hw_rate, hw_sr, sizeof(hw_sr));
        snprintf(h3, sizeof(h3), "当前实时硬件链路 (hw_params): %s · %s · %d 声道",
                 g_dac_detail.hw_format[0] ? g_dac_detail.hw_format : "--",
                 hw_sr, g_dac_detail.hw_channels);
    } else {
        snprintf(h3, sizeof(h3), "当前实时硬件链路 (hw_params): 空闲 (未在播放)");
    }

    ui_draw_text(F_S,  h1,  44, 88,  660, ALIGN_LEFT, COL_WHITE);
    ui_draw_text(F_XS, h1r, WIN_W - 44, 92, 240, ALIGN_RIGHT, COL_ACCENT);
    ui_draw_text(F_XS, h2,  44, 126, WIN_W - 88, ALIGN_LEFT, COL_GRAY);
    ui_draw_text(F_XS, h3,  44, 156, WIN_W - 88, ALIGN_LEFT, g_dac_detail.hw_active ? COL_BLUE : COL_DIM);

    char all_sr[280], dsd_sum[96];
    fmt_dac_dsd_summary(&g_dac_detail, dsd_sum, sizeof(dsd_sum));
    if (g_snap.num_supported_rates > 0) {
        char rlo[24], rhi[24];
        fmt_rate_khz(g_snap.supported_rates[0], rlo, sizeof(rlo));
        fmt_rate_khz(g_snap.supported_rates[g_snap.num_supported_rates - 1], rhi, sizeof(rhi));
        snprintf(all_sr, sizeof(all_sr), "PCM: %s ~ %s (%d档)  ·  DSD: %s",
                 rlo, rhi, g_snap.num_supported_rates, dsd_sum);
    } else {
        snprintf(all_sr, sizeof(all_sr), "DSD: %s", dsd_sum);
    }
    ui_draw_text(F_XS, all_sr, 44, 184, WIN_W - 88, ALIGN_LEFT, COL_ACCENT);

    char hid_line[320];
    if (g_snap.hid_connected) {
        if (g_snap.hid_last_key[0]) {
            snprintf(hid_line, sizeof(hid_line), "HID 实体按键捕获: 已连接 (%s · %s) · 最近: %s",
                     g_snap.hid_name[0] ? g_snap.hid_name : "USB HID",
                     g_snap.hid_dev[0] ? g_snap.hid_dev : "event",
                     g_snap.hid_last_key);
        } else {
            snprintf(hid_line, sizeof(hid_line), "HID 实体按键: 已连接 (%s · %s) · 音量 / 1x暂停 2x下一曲 3x上一曲",
                     g_snap.hid_name[0] ? g_snap.hid_name : "USB HID",
                     g_snap.hid_dev[0] ? g_snap.hid_dev : "event");
        }
    } else {
        snprintf(hid_line, sizeof(hid_line), "HID 实体按键捕获: 未检测到 USB HID 按键接口");
    }
    ui_draw_text(F_XS, hid_line, 44, 212, WIN_W - 88, ALIGN_LEFT,
                 g_snap.hid_connected ? COL_BLUE : COL_DIM);

    char sec[96];
    snprintf(sec, sizeof(sec), "支持的全部播放格式、采样率与 PCM 比特率 (共 %d 组 Altset)", g_dac_detail.num_altsets);
    ui_draw_text(F_XS, sec, 28, 252, WIN_W - 56, ALIGN_LEFT, COL_GRAY);

    const int vis = 4;
    if (g_dac_detail.num_altsets == 0) {
        ui_fill_round(24, 282, WIN_W - 48, 80, 12, COL_CARD);
        ui_draw_text(F_S, "未能从 /proc/asound/cardN/stream0 解析到 Altset 信息",
                     WIN_W / 2, 308, WIN_W - 96, ALIGN_CENTER, COL_DIM);
    } else {
        for (int r = 0; r < vis; r++) {
            int idx = g_dac_scroll + r;
            if (idx >= g_dac_detail.num_altsets) break;
            const UsbDacAltset *a = &g_dac_detail.altsets[idx];
            int cy = 282 + r * 106;
            ui_fill_round(24, cy, WIN_W - 64, 98, 12, COL_CARD);
            ui_rect_outline(24, cy, WIN_W - 64, 98, 1, (SDL_Color){ 48, 58, 82, 255 });

            char title[160], br_range[96] = "", rates_line[256], br_detail[256];
            int ch = (a->channels > 0) ? a->channels : 2;
            int dsd_bpw = 0;
            if (altset_is_dsd(a, &dsd_bpw)) {
                int osrs[8];
                int nosr = collect_altset_dsd_osrs(a, osrs, 8);
                if (nosr > 0) {
                    int lo_osr = osrs[0], hi_osr = osrs[nosr - 1];
                    double hi_mhz = (44.1 * (double)hi_osr) / 1000.0;
                    if (lo_osr == hi_osr) {
                        snprintf(title, sizeof(title), "Altset #%d  ·  Native DSD%d · %s",
                                 a->altset_id, hi_osr, a->format);
                    } else {
                        snprintf(title, sizeof(title), "Altset #%d  ·  Native DSD%d~%d · %s",
                                 a->altset_id, lo_osr, hi_osr, a->format);
                    }
                    snprintf(br_range, sizeof(br_range), "1-bit · 最高 DSD%d (%.2f MHz)", hi_osr, hi_mhz);
                    snprintf(rates_line, sizeof(rates_line), "精准匹配 DSD: ");
                    snprintf(br_detail, sizeof(br_detail), "立体声码率: ");
                    for (int k = 0; k < nosr; k++) {
                        double mhz = (44.1 * (double)osrs[k]) / 1000.0;
                        double mbps = mhz * (double)ch;
                        char tk[36], bk[40];
                        snprintf(tk, sizeof(tk), "%sDSD%d (%.2fM)", k > 0 ? " / " : "", osrs[k], mhz);
                        snprintf(bk, sizeof(bk), "%sDSD%d=%.1fMbps", k > 0 ? " · " : "", osrs[k], mbps);
                        strncat(rates_line, tk, sizeof(rates_line) - strlen(rates_line) - 1);
                        strncat(br_detail, bk, sizeof(br_detail) - strlen(br_detail) - 1);
                    }
                    char tail[32];
                    snprintf(tail, sizeof(tail), " (%d-bit 容器)", dsd_bpw);
                    strncat(br_detail, tail, sizeof(br_detail) - strlen(br_detail) - 1);
                } else {
                    snprintf(title, sizeof(title), "Altset #%d  ·  %s (1-bit DSD)  ·  %d 声道",
                             a->altset_id, a->format, ch);
                    snprintf(br_range, sizeof(br_range), "1-bit DSD (%d-bit 容器)", dsd_bpw);
                    snprintf(rates_line, sizeof(rates_line), "容器时钟: ");
                    for (int i = 0; i < a->num_rates; i++) {
                        char tk[24];
                        fmt_rate_khz(a->rates[i], tk, sizeof(tk));
                        if (i > 0) strncat(rates_line, ", ", sizeof(rates_line) - strlen(rates_line) - 1);
                        strncat(rates_line, tk, sizeof(rates_line) - strlen(rates_line) - 1);
                    }
                    snprintf(br_detail, sizeof(br_detail), "各档比特率: 原生 1-bit DSD 封装格式");
                }
            } else {
                if (a->bit_depth > 0) {
                    snprintf(title, sizeof(title), "Altset #%d  ·  %s (%d-bit)  ·  %d 声道",
                             a->altset_id, a->format[0] ? a->format : "PCM", a->bit_depth, ch);
                } else {
                    snprintf(title, sizeof(title), "Altset #%d  ·  %s  ·  %d 声道",
                             a->altset_id, a->format[0] ? a->format : "PCM", ch);
                }
                if (a->bit_depth > 0 && a->num_rates > 0) {
                    long lo_kbps = (long)a->rates[0] * a->bit_depth * ch / 1000;
                    long hi_kbps = (long)a->rates[a->num_rates - 1] * a->bit_depth * ch / 1000;
                    if (lo_kbps == hi_kbps) snprintf(br_range, sizeof(br_range), "PCM 比特率: %ld kbps", hi_kbps);
                    else snprintf(br_range, sizeof(br_range), "PCM 比特率: %ld ~ %ld kbps", lo_kbps, hi_kbps);
                }

                snprintf(rates_line, sizeof(rates_line), "采样率: ");
                if (a->continuous && a->rate_min > 0 && a->rate_max > 0) {
                    char rlo[24], rhi[24], rng[64];
                    fmt_rate_khz(a->rate_min, rlo, sizeof(rlo));
                    fmt_rate_khz(a->rate_max, rhi, sizeof(rhi));
                    snprintf(rng, sizeof(rng), "%s - %s (连续) · ", rlo, rhi);
                    strncat(rates_line, rng, sizeof(rates_line) - strlen(rates_line) - 1);
                }
                for (int i = 0; i < a->num_rates; i++) {
                    char tk[24];
                    fmt_rate_khz(a->rates[i], tk, sizeof(tk));
                    if (i > 0) strncat(rates_line, ", ", sizeof(rates_line) - strlen(rates_line) - 1);
                    strncat(rates_line, tk, sizeof(rates_line) - strlen(rates_line) - 1);
                }

                snprintf(br_detail, sizeof(br_detail), "各档比特率: ");
                if (a->bit_depth > 0 && a->num_rates > 0) {
                    for (int i = 0; i < a->num_rates; i++) {
                        long kbps = (long)a->rates[i] * a->bit_depth * ch / 1000;
                        char tk[36];
                        if ((a->rates[i] % 1000) == 0) snprintf(tk, sizeof(tk), "%dk=%ldk", a->rates[i] / 1000, kbps);
                        else snprintf(tk, sizeof(tk), "%.1fk=%ldk", (double)a->rates[i] / 1000.0, kbps);
                        if (i > 0) strncat(br_detail, " · ", sizeof(br_detail) - strlen(br_detail) - 1);
                        strncat(br_detail, tk, sizeof(br_detail) - strlen(br_detail) - 1);
                    }
                    strncat(br_detail, " bps", sizeof(br_detail) - strlen(br_detail) - 1);
                } else {
                    snprintf(br_detail, sizeof(br_detail), "各档比特率: 非标准线性 PCM 格式");
                }
            }

            ui_draw_text(F_S,  title,      42, cy + 10, 600, ALIGN_LEFT, COL_WHITE);
            ui_draw_text(F_XS, br_range,   WIN_W - 48, cy + 14, 340, ALIGN_RIGHT, COL_ACCENT);
            ui_draw_text(F_XS, rates_line, 42, cy + 44, WIN_W - 100, ALIGN_LEFT, COL_BLUE);
            ui_draw_text(F_XS, br_detail,  42, cy + 70, WIN_W - 100, ALIGN_LEFT, COL_GRAY);
        }
        if (g_dac_detail.num_altsets > vis) {
            draw_scrollbar(WIN_W - 26, 282, 8, vis * 106 - 8,
                           g_dac_scroll, vis, g_dac_detail.num_altsets, COL_ACCENT);
        }
    }
    draw_footer("L1/R1 切换分页   上下 滚动   A/X 刷新硬件状态   B 退出 (保持后台运行)");
}

static void draw_footer(const char *hint) {
    ui_fill(0, WIN_H - 46, WIN_W, 46, COL_BAR);
    ui_draw_text(F_XS, hint, 24, WIN_H - 35, WIN_W - 48, ALIGN_LEFT, COL_GRAY);
}

static void draw_ctrl_tab(void) {
    const UsbAudioSettings *cfg = audio_ctrl_settings();

    /* Hero card */
    ui_fill_round(24, 76, WIN_W - 48, 172, 14, COL_PANEL);
    ui_rect_outline(24, 76, WIN_W - 48, 172, 1,
                    g_snap.connected ? COL_ACCENT : (SDL_Color){ 48, 56, 76, 255 });

    int bx = 42;
    if (g_snap.connected) {
        bx += draw_badge(bx, 90, "已连接 Type-C", COL_BADGE, COL_ACCENT) + 12;
    } else if (g_snap.hp_plugged) {
        bx += draw_badge(bx, 90, "内置 3.5mm 耳机", COL_BLUE_BG, COL_BLUE) + 12;
    } else {
        bx += draw_badge(bx, 90, "内置扬声器", (SDL_Color){ 42, 46, 58, 255 }, COL_GRAY) + 12;
    }

    char dev_s[160];
    if (g_snap.connected) {
        snprintf(dev_s, sizeof(dev_s), "声卡 %d: %s", g_snap.card_index,
                 g_snap.card_name[0] ? g_snap.card_name : "USB Audio");
    } else {
        snprintf(dev_s, sizeof(dev_s), "内置 audiocodec (card %d · 24-bit 44.1~192k) · 插 Type-C 自动优先",
                 g_snap.builtin_card_index >= 0 ? g_snap.builtin_card_index : 0);
    }
    ui_draw_text(F_XS, dev_s, bx, 93, 520, ALIGN_LEFT, COL_GRAY);

    char proc_s[96];
    if (g_snap.daemon_running) {
        snprintf(proc_s, sizeof(proc_s), "PID %d  ·  %.1f MB", g_snap.daemon_pid, (double)g_snap.rss_kb / 1024.0);
    } else {
        snprintf(proc_s, sizeof(proc_s), "同步守护未启动");
    }
    ui_draw_text(F_XS, proc_s, WIN_W - 42, 93, 240, ALIGN_RIGHT,
                 g_snap.daemon_running ? COL_GRAY : COL_ERR);

    char big_line[160];
    if (g_snap.connected) {
        if (g_snap.muted || g_snap.sys_vol <= 0) {
            snprintf(big_line, sizeof(big_line), "系统 %d/20  →  静音 (Switch Off)", g_snap.sys_vol);
        } else {
            snprintf(big_line, sizeof(big_line), "系统 %d/20  →  耳机 %ld/%ld (%.1f dB)",
                     g_snap.sys_vol, g_snap.hw_cur, g_snap.hw_max, g_snap.db_cur);
        }
    } else {
        snprintf(big_line, sizeof(big_line), "系统音量 %d/20  ·  %s",
                 g_snap.sys_vol, g_snap.hp_plugged ? "内置 3.5mm 耳机模式" : "机身扬声器模式");
    }
    ui_draw_text(F_L, big_line, 42, 128, WIN_W - 84, ALIGN_LEFT,
                 g_snap.connected ? COL_ACCENT : COL_WHITE);

    char line3[240];
    snprintf(line3, sizeof(line3),
             "USB EQ: %s (%s)   ·   内置 EQ: %s (%s)",
             cfg->eq_enabled ? "开" : "关",
             audio_ctrl_preset_name_for_target(EQ_TARGET_USB),
             cfg->builtin_eq.eq_enabled ? "开" : "关",
             audio_ctrl_preset_name_for_target(EQ_TARGET_BUILTIN));
    ui_draw_text(F_XS, line3, 42, 180, WIN_W - 84, ALIGN_LEFT, COL_GRAY);

    char line4[240];
    snprintf(line4, sizeof(line4),
             "编辑对象: %s   ·   ALSA 插件: %s   ·   曲线: %s   ·   开机自启: %s",
             audio_ctrl_eq_target_label(audio_ctrl_get_eq_target()),
             (g_snap.eq_plugin_installed && g_snap.asound_hooked && g_snap.builtin_dmix_eq_hooked)
                 ? "全双链路已挂载" : ((g_snap.eq_plugin_installed && g_snap.asound_hooked) ? "仅USB(需重装)" : "未挂载"),
             vol_curve_label(cfg->vol_curve),
             g_snap.boot_autostart ? "开" : "关");
    ui_draw_text(F_XS, line4, 42, 210, WIN_W - 84, ALIGN_LEFT, COL_DIM);

    /* Action list */
    int eq_tgt = audio_ctrl_get_eq_target();
    char lbl2[96], sub2[144], sub5[128], sub7[128];
    snprintf(lbl2, sizeof(lbl2), "当前 EQ 编辑对象: %s (按 A 切换)", audio_ctrl_eq_target_label(eq_tgt));
    snprintf(sub2, sizeof(sub2), "USB DAC 与内置声卡的 EQ 开关、频段与预设完全独立保存，互不影响");
    snprintf(sub5, sizeof(sub5), "当前: %s（支持 匹配扬声器 / 耳机全量程 dB / 线性）", vol_curve_label(cfg->vol_curve));
    snprintf(sub7, sizeof(sub7), "当前: %s（路由至 %s，可即时试听当前编辑对象的 EQ 变化）",
             preview_audio_mode_label(preview_audio_get_mode()),
             audio_ctrl_eq_target_label(eq_tgt));

    const char *labels[CTRL_ITEMS] = {
        g_snap.daemon_running ? "停止后台音量同步守护" : "启动后台音量同步守护",
        g_snap.boot_autostart ? "开机自动启动与挂载 EQ: 开" : "开机自动启动与挂载 EQ: 关",
        lbl2,
        cfg->eq_enabled ? "USB DAC 全局 EQ: 开启" : "USB DAC 全局 EQ: 直通 (Bypass)",
        cfg->builtin_eq.eq_enabled ? "内置声卡全局 EQ: 开启" : "内置声卡全局 EQ: 直通 (Bypass)",
        "切换 USB 音量映射曲线",
        (g_snap.eq_plugin_installed && g_snap.asound_hooked && g_snap.builtin_dmix_eq_hooked)
            ? "ALSA 全局 EQ 插件: 已安装 (按 A 管理)" : "安装 / 更新 ALSA 全局 EQ 插件",
        "机内实时试听音源",
        "返回桌面（保持后台同步与 EQ 生效）"
    };

    const char *subs[CTRL_ITEMS] = {
        g_snap.daemon_running ? "事件驱动监听实体音量键、3.5mm 插拔与 Type-C 热插拔" : "立即启动后台服务（USB 音量同步 + 3.5mm 监测 + 双独立 EQ）",
        "写入 /mnt/SDCARD/System/starts/usbaudio_boot.sh",
        sub2,
        "独立作用于 Type-C 小尾巴 / USB DAC (/tmp/usbeq_params.bin)",
        "独立作用于内置 3.5mm/扬声器，覆盖 SonataBrick 独占直通与全系统游戏/模拟器",
        sub5,
        "挂载 pcm.!hw / pcm.!plughw 与 pcm.!Playback -> libasound_module_pcm_usbeq.so (保留原备份)",
        sub7,
        "退出本界面回到 MainUI，后台守护与双设备独立 EQ 持续生效"
    };

    const int vis = 6;
    const int row_w = WIN_W - 60;
    for (int r = 0; r < vis; r++) {
        int i = g_ctrl_scroll + r;
        if (i >= CTRL_ITEMS) break;
        int sel = (i == g_ctrl_sel);
        int y = 260 + r * 74;
        ui_fill_round(24, y, row_w, 64, 10, sel ? COL_CARD_SEL : COL_CARD);
        if (sel) ui_rect_outline(24, y, row_w, 64, 2, COL_ACCENT);
        ui_draw_text(F_S, labels[i], 42, y + 7, row_w - 36, ALIGN_LEFT, sel ? COL_WHITE : COL_GRAY);
        ui_draw_text(F_XS, subs[i], 42, y + 36, row_w - 36, ALIGN_LEFT, COL_DIM);
    }
    draw_scrollbar(WIN_W - 22, 260, 8, 434, g_ctrl_scroll, vis, CTRL_ITEMS, COL_ACCENT);
    draw_footer("A 执行  X 刷新  L1/R1 切到多段EQ/预设  B 返回桌面(后台生效)  Select 息屏  Menu 菜单");
}

static void draw_eq_graph(int gx, int gy, int gw, int gh, const UsbEqShm *shm) {
    ui_fill_round(gx, gy, gw, gh, 12, COL_PANEL);
    ui_rect_outline(gx, gy, gw, gh, 1, (SDL_Color){ 44, 52, 72, 255 });

    SDL_Renderer *ren = ui_renderer();
    int pad_l = 48, pad_r = 18, pad_t = 16, pad_b = 26;
    int px = gx + pad_l, py = gy + pad_t;
    int pw = gw - pad_l - pad_r, ph = gh - pad_t - pad_b;
    double mid_y = py + ph * 0.5;

    /* Horizontal dB grid (+12, +6, 0, -6, -12) */
    static const int db_ticks[5] = { 12, 6, 0, -6, -12 };
    for (int i = 0; i < 5; i++) {
        int yy = py + (int)((12.0 - (double)db_ticks[i]) / 24.0 * ph);
        SDL_SetRenderDrawColor(ren, db_ticks[i] == 0 ? 78 : 38, db_ticks[i] == 0 ? 90 : 44, db_ticks[i] == 0 ? 115 : 62, 255);
        SDL_RenderDrawLine(ren, px, yy, px + pw, yy);
        char lbl[12];
        snprintf(lbl, sizeof(lbl), "%+d", db_ticks[i]);
        ui_draw_text(F_XS, db_ticks[i] == 0 ? "0dB" : lbl, px - 6, yy - 11, 44, ALIGN_RIGHT, COL_DIM);
    }

    /* Vertical log-freq lines */
    double log_min = log10(20.0);
    double log_max = log10(20000.0);
    for (int i = 0; i < USBEQ_MAX_BANDS; i++) {
        double f = USBEQ_DEFAULT_FREQS[i];
        int xx = px + (int)((log10(f) - log_min) / (log_max - log_min) * pw);
        SDL_SetRenderDrawColor(ren, 34, 40, 56, 255);
        SDL_RenderDrawLine(ren, xx, py, xx, py + ph);
        char fl[12];
        fmt_freq_short((float)f, fl, sizeof(fl));
        ui_draw_text(F_XS, fl, xx, py + ph + 2, 46, ALIGN_CENTER, COL_DIM);
    }

    /* Frequency response curve */
    const int samples = 160;
    int prev_x = 0, prev_y = 0;
    SDL_Color line_col = shm->enabled ? COL_ACCENT : COL_DIM;
    for (int s = 0; s <= samples; s++) {
        double frac = (double)s / (double)samples;
        double f = pow(10.0, log_min + frac * (log_max - log_min));
        double db = eq_eval_response_db(shm, f, 48000.0);
        if (db > 12.0) db = 12.0;
        if (db < -12.0) db = -12.0;
        int cx = px + (int)(frac * pw);
        int cy = py + (int)((12.0 - db) / 24.0 * ph);

        /* Subtle fill to 0dB line */
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(ren, line_col.r, line_col.g, line_col.b, 35);
        SDL_RenderDrawLine(ren, cx, (int)mid_y, cx, cy);

        if (s > 0) {
            SDL_SetRenderDrawColor(ren, line_col.r, line_col.g, line_col.b, 255);
            SDL_RenderDrawLine(ren, prev_x, prev_y, cx, cy);
            SDL_RenderDrawLine(ren, prev_x, prev_y + 1, cx, cy + 1);
        }
        prev_x = cx;
        prev_y = cy;
    }
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);

    /* Selected band marker dot */
    const UsbEqBand *selb = &shm->bands[g_eq_band];
    double bf = selb->freq_hz;
    if (bf < 20.0) bf = 20.0;
    if (bf > 20000.0) bf = 20000.0;
    double bfrac = (log10(bf) - log_min) / (log_max - log_min);
    double bdb = selb->gain_db;
    if (bdb > 12.0) bdb = 12.0;
    if (bdb < -12.0) bdb = -12.0;
    int bx = px + (int)(bfrac * pw);
    int by = py + (int)((12.0 - bdb) / 24.0 * ph);
    ui_fill_round(bx - 6, by - 6, 12, 12, 6, COL_BLUE);
    ui_rect_outline(bx - 6, by - 6, 12, 12, 2, COL_WHITE);
}

static void draw_eq_tab(void) {
    int tgt = audio_ctrl_get_eq_target();
    EqProfile prof;
    audio_ctrl_get_target_profile(tgt, &prof);
    UsbEqShm shm;
    eq_profile_to_shm(&prof, &shm);
    float eff_preamp = eq_compute_effective_preamp_db(&shm);

    /* Top strip */
    ui_fill(0, 64, WIN_W, 44, COL_PANEL);
    int x = 24;
    x += draw_badge(x, 73, tgt == EQ_TARGET_BUILTIN ? "内置声卡" : "USB DAC",
                    tgt == EQ_TARGET_BUILTIN ? COL_BADGE : COL_BLUE_BG,
                    tgt == EQ_TARGET_BUILTIN ? COL_ACCENT : COL_BLUE) + 8;
    x += draw_badge(x, 73, prof.eq_mode == EQ_MODE_PEQ ? "PEQ" : "GEQ", COL_BLUE_BG, COL_BLUE) + 8;
    x += draw_badge(x, 73, prof.eq_enabled ? "开启" : "直通",
                    prof.eq_enabled ? COL_BADGE : COL_WARN_BG,
                    prof.eq_enabled ? COL_ACCENT : COL_WARN) + 10;
    char info[128];
    snprintf(info, sizeof(info), "预设: %s  ·  Preamp %+.1f dB (%s)",
             audio_ctrl_active_preset_name(), eff_preamp, prof.auto_preamp ? "自动" : "手动");
    ui_draw_text(F_XS, info, x, 75, 500, ALIGN_LEFT, COL_GRAY);

    char pview[48];
    snprintf(pview, sizeof(pview), "试听: %s", preview_audio_mode_label(preview_audio_get_mode()));
    ui_draw_text(F_XS, pview, WIN_W - 24, 75, 190, ALIGN_RIGHT,
                 preview_audio_get_mode() ? COL_ACCENT : COL_DIM);

    /* Frequency response graph */
    draw_eq_graph(24, 116, WIN_W - 48, 200, &shm);

    /* 10-band vertical sliders */
    const int bank_x = 24, bank_y = 326, bank_w = WIN_W - 48, bank_h = 312;
    const int gap = 6;
    const int col_w = (bank_w - gap * (USBEQ_MAX_BANDS - 1)) / USBEQ_MAX_BANDS;

    for (int i = 0; i < USBEQ_MAX_BANDS; i++) {
        const UsbEqBand *b = &prof.bands[i];
        int cx = bank_x + i * (col_w + gap);
        int sel = (i == g_eq_band);

        ui_fill_round(cx, bank_y, col_w, bank_h, 10, sel ? COL_CARD_SEL : COL_CARD);
        if (sel) ui_rect_outline(cx, bank_y, col_w, bank_h, 2, COL_ACCENT);

        char gtxt[16];
        snprintf(gtxt, sizeof(gtxt), "%+.1f", b->gain_db);
        SDL_Color gc = (sel && g_eq_param == EQ_PARAM_GAIN) ? COL_ACCENT :
                       (fabsf(b->gain_db) > 0.05f ? COL_WHITE : COL_DIM);
        ui_draw_text(F_XS, gtxt, cx + col_w / 2, bank_y + 8, col_w - 6, ALIGN_CENTER, gc);

        /* Vertical track */
        int tr_x = cx + col_w / 2 - 7;
        int tr_y = bank_y + 42;
        int tr_w = 14;
        int tr_h = 186;
        int zero_y = tr_y + tr_h / 2;
        ui_fill_round(tr_x, tr_y, tr_w, tr_h, 7, (SDL_Color){ 16, 20, 30, 255 });

        float cl = b->gain_db;
        if (cl > 12.0f) cl = 12.0f;
        if (cl < -12.0f) cl = -12.0f;
        int knob_y = tr_y + (int)((12.0f - cl) / 24.0f * tr_h);
        SDL_Color fill_col = prof.eq_enabled ? (b->gain_db >= 0.0f ? COL_ACCENT : COL_BLUE) : COL_DIM;
        if (knob_y < zero_y) {
            ui_fill_round(tr_x + 2, knob_y, tr_w - 4, zero_y - knob_y, 4, fill_col);
        } else if (knob_y > zero_y) {
            ui_fill_round(tr_x + 2, zero_y, tr_w - 4, knob_y - zero_y, 4, fill_col);
        }
        /* Zero tick + knob */
        ui_fill(tr_x - 4, zero_y - 1, tr_w + 8, 2, (SDL_Color){ 80, 90, 114, 255 });
        ui_fill_round(cx + col_w / 2 - 12, knob_y - 6, 24, 12, 6, sel ? COL_WHITE : fill_col);

        /* Bottom band labels */
        char fl[16], ql[16];
        fmt_freq_short(b->freq_hz, fl, sizeof(fl));
        ui_draw_text(F_XS, fl, cx + col_w / 2, bank_y + 236, col_w - 4, ALIGN_CENTER,
                     (sel && g_eq_param == EQ_PARAM_FREQ) ? COL_ACCENT : COL_WHITE);

        if (prof.eq_mode == EQ_MODE_PEQ) {
            snprintf(ql, sizeof(ql), "%s %.1f", eq_type_short_name(b->type), b->q);
            ui_draw_text(F_XS, ql, cx + col_w / 2, bank_y + 266, col_w - 4, ALIGN_CENTER,
                         (sel && (g_eq_param == EQ_PARAM_Q || g_eq_param == EQ_PARAM_TYPE)) ? COL_BLUE : COL_GRAY);
        } else {
            ui_draw_text(F_XS, "Hz", cx + col_w / 2, bank_y + 266, col_w - 4, ALIGN_CENTER, COL_DIM);
        }
    }

    /* Parameter focus bar */
    ui_fill_round(24, 646, WIN_W - 48, 66, 10, COL_PANEL);
    const UsbEqBand *sb = &prof.bands[g_eq_band];
    char pitems[EQ_PARAM_COUNT][40];
    snprintf(pitems[0], 40, "增益 %+.1fdB", sb->gain_db);
    snprintf(pitems[1], 40, "频率 %.0fHz", sb->freq_hz);
    snprintf(pitems[2], 40, "Q值 %.1f", sb->q);
    snprintf(pitems[3], 40, "类型 %s", eq_type_short_name(sb->type));
    snprintf(pitems[4], 40, "Preamp %+.1f", eff_preamp);

    int px = 38;
    int max_p = (prof.eq_mode == EQ_MODE_PEQ) ? EQ_PARAM_COUNT : 2;
    int p_indices[5] = { 0, 1, 2, 3, 4 };
    if (prof.eq_mode == EQ_MODE_GEQ) {
        p_indices[0] = EQ_PARAM_GAIN;
        p_indices[1] = EQ_PARAM_PREAMP;
    }
    for (int k = 0; k < max_p; k++) {
        int pidx = p_indices[k];
        int active = (g_eq_param == pidx);
        int bw = ui_text_width(F_XS, pitems[pidx]) + 24;
        ui_fill_round(px, 660, bw, 38, 8, active ? COL_CARD_SEL : COL_CARD);
        if (active) ui_rect_outline(px, 660, bw, 38, 2, COL_ACCENT);
        ui_draw_text(F_XS, pitems[pidx], px + bw / 2, 668, bw - 8, ALIGN_CENTER, active ? COL_WHITE : COL_GRAY);
        px += bw + 12;
    }
    ui_draw_text(F_XS, "Menu 切USB/内置  L2/R2 切参数", WIN_W - 40, 668, 300, ALIGN_RIGHT, COL_DIM);

    draw_footer("左右选频段  上下调数值  A 开关EQ  X 切GEQ/PEQ  Y 试听  Start 保存  Menu 切设备");
}

static void draw_presets_tab(void) {
    int pcount = 0;
    EqPreset *presets = audio_ctrl_presets(&pcount);
    int tgt = audio_ctrl_get_eq_target();
    EqProfile prof;
    audio_ctrl_get_target_profile(tgt, &prof);

    /* 2-column preset grid (6 rows) */
    const int gx = 24, gy = 74;
    const int col_w = (WIN_W - 48 - 14) / 2;
    const int row_h = 54;
    for (int i = 0; i < pcount; i++) {
        int col = i % 2;
        int row = i / 2;
        int x = gx + col * (col_w + 14);
        int y = gy + row * (row_h + 6);
        int sel = (i == g_preset_sel);
        int active = (strcmp(presets[i].id, prof.active_preset_id) == 0);

        ui_fill_round(x, y, col_w, row_h, 10, sel ? COL_CARD_SEL : COL_CARD);
        if (sel) ui_rect_outline(x, y, col_w, row_h, 2, COL_ACCENT);

        ui_draw_text(F_S, presets[i].name, x + 16, y + 12, col_w - 130, ALIGN_LEFT,
                     sel ? COL_WHITE : (active ? COL_ACCENT : COL_GRAY));
        if (active) {
            draw_badge(x + col_w - 86, y + 14, "使用中", COL_BADGE, COL_ACCENT);
        } else if (presets[i].is_custom) {
            draw_badge(x + col_w - 86, y + 14, "自定义", COL_BLUE_BG, COL_BLUE);
        }
    }

    /* Bottom daemon log viewer */
    ui_fill_round(24, 444, WIN_W - 60, 268, 12, COL_PANEL);
    char lhdr[128];
    snprintf(lhdr, sizeof(lhdr), "守护日志 (/tmp/usbaudio_daemon.log)  ·  当前预设作用于: %s (R2切换)",
             audio_ctrl_eq_target_label(tgt));
    ui_draw_text(F_XS, lhdr, 40, 454, WIN_W - 100, ALIGN_LEFT, COL_ACCENT);

    if (g_log_count == 0) {
        ui_draw_text(F_S, "暂无日志记录", WIN_W / 2, 560, 400, ALIGN_CENTER, COL_DIM);
    } else {
        for (int r = 0; r < LOG_VIS_LINES; r++) {
            int i = g_log_scroll + r;
            if (i >= g_log_count) break;
            ui_draw_text(F_XS, g_log_lines[i], 40, 486 + r * 26, WIN_W - 100, ALIGN_LEFT, COL_GRAY);
        }
        draw_scrollbar(WIN_W - 22, 444, 8, 268, g_log_scroll, LOG_VIS_LINES, g_log_count, COL_ACCENT);
    }

    draw_footer("A 应用预设  R2 切USB/内置  Start 存自定义槽  Y 重置槽  X 刷新日志  L2 清空日志");
}

static void draw_save_modal(void) {
    ui_fill(0, 0, WIN_W, WIN_H, (SDL_Color){ 0, 0, 0, 175 });
    int mw = 520, mh = 360;
    int mx = (WIN_W - mw) / 2, my = (WIN_H - mh) / 2;
    ui_fill_round(mx, my, mw, mh, 16, COL_BAR);
    ui_rect_outline(mx, my, mw, mh, 2, COL_ACCENT);

    ui_draw_text(F_M, "保存当前 EQ 到自定义槽位", WIN_W / 2, my + 22, mw - 40, ALIGN_CENTER, COL_WHITE);
    int pcount = 0;
    EqPreset *presets = audio_ctrl_presets(&pcount);
    for (int i = 0; i < USBEQ_CUSTOM_SLOTS; i++) {
        int idx = USBEQ_BUILTIN_PRESETS + i;
        int iy = my + 82 + i * 58;
        int sel = (i == g_save_slot_sel);
        ui_fill_round(mx + 28, iy, mw - 56, 48, 10, sel ? COL_CARD_SEL : COL_CARD);
        if (sel) ui_rect_outline(mx + 28, iy, mw - 56, 48, 2, COL_ACCENT);
        const char *nm = (idx < pcount) ? presets[idx].name : "自定义槽位";
        ui_draw_text(F_S, nm, WIN_W / 2, iy + 10, mw - 80, ALIGN_CENTER, sel ? COL_WHITE : COL_GRAY);
    }
    ui_draw_text(F_XS, "A 确认覆盖保存  ·  B 取消", WIN_W / 2, my + mh - 36, mw - 40, ALIGN_CENTER, COL_GRAY);
}

static void draw_confirm_modal(void) {
    ui_fill(0, 0, WIN_W, WIN_H, (SDL_Color){ 0, 0, 0, 170 });
    int mw = 600, mh = 276;
    int mx = (WIN_W - mw) / 2, my = (WIN_H - mh) / 2;
    ui_fill_round(mx, my, mw, mh, 16, COL_BAR);
    ui_rect_outline(mx, my, mw, mh, 2, COL_ERR);
    ui_draw_text(F_M, g_confirm_title, WIN_W / 2, my + 24, mw - 48, ALIGN_CENTER, COL_WHITE);
    ui_draw_text_wrap_align(F_XS, g_confirm_sub, mx + 30, my + 74, mw - 60, 68, ALIGN_CENTER, COL_GRAY);

    const char *btns[2] = { "取消", "确认执行" };
    for (int i = 0; i < 2; i++) {
        int bw = 236, bh = 50;
        int bx = mx + 44 + i * (bw + 40);
        int by = my + mh - 82;
        int sel = (i == g_confirm_sel);
        SDL_Color bg = sel ? (i == 1 ? COL_ERR_BG : COL_CARD_SEL) : COL_CARD;
        SDL_Color bd = (i == 1) ? COL_ERR : COL_ACCENT;
        SDL_Color fg = (i == 1) ? (sel ? COL_WHITE : COL_ERR) : (sel ? COL_WHITE : COL_GRAY);
        ui_fill_round(bx, by, bw, bh, 10, bg);
        if (sel) ui_rect_outline(bx, by, bw, bh, 2, bd);
        ui_draw_text(F_S, btns[i], bx + bw / 2, by + 11, bw - 20, ALIGN_CENTER, fg);
    }
}

static void draw_menu_overlay(void) {
    ui_fill(0, 0, WIN_W, WIN_H, (SDL_Color){ 0, 0, 0, 150 });
    int mw = 500, mh = 398;
    int mx = (WIN_W - mw) / 2, my = (WIN_H - mh) / 2;
    ui_fill_round(mx, my, mw, mh, 16, COL_BAR);
    ui_rect_outline(mx, my, mw, mh, 2, COL_ACCENT);
    ui_draw_text(F_M, "功能菜单", WIN_W / 2, my + 22, 300, ALIGN_CENTER, COL_WHITE);

    char item0[64];
    snprintf(item0, sizeof(item0), "切换 EQ 编辑对象 (当前: %s)",
             audio_ctrl_eq_target_label(audio_ctrl_get_eq_target()));
    const char *items[MENU_ITEMS] = {
        item0,
        "刷新设备与音量状态",
        "返回桌面 (保持后台同步)",
        "停止后台同步并退出",
        "关闭菜单"
    };
    for (int i = 0; i < MENU_ITEMS; i++) {
        int iy = my + 78 + i * 58;
        int sel = (i == g_menu_sel);
        ui_fill_round(mx + 24, iy, mw - 48, 48, 10, sel ? COL_CARD_SEL : COL_CARD);
        if (sel) ui_rect_outline(mx + 24, iy, mw - 48, 48, 2, (i == 3) ? COL_ERR : COL_ACCENT);
        SDL_Color tc = (i == 3) ? (sel ? COL_WHITE : COL_ERR) : (sel ? COL_WHITE : COL_GRAY);
        ui_draw_text(F_S, items[i], WIN_W / 2, iy + 10, mw - 72, ALIGN_CENTER, tc);
    }
}

static void draw_toast_overlay(void) {
    if (!g_toast[0] || SDL_GetTicks() >= g_toast_until) return;
    int tw = ui_text_width(F_S, g_toast) + 56;
    if (tw < 240) tw = 240;
    if (tw > WIN_W - 80) tw = WIN_W - 80;
    int tx = (WIN_W - tw) / 2;
    ui_fill_round(tx, WIN_H - 110, tw, 46, 12, (SDL_Color){ 20, 24, 34, 235 });
    ui_rect_outline(tx, WIN_H - 110, tw, 46, 1, COL_ACCENT);
    ui_draw_text(F_S, g_toast, WIN_W / 2, WIN_H - 99, tw - 24, ALIGN_CENTER, COL_WHITE);
}

static void crash_handler(int sig) {
    char buf[32] = "FATAL: caught signal ";
    size_t pos = 21;
    int s = sig < 0 ? 0 : sig;
    if (s >= 10) buf[pos++] = (char)('0' + (s / 10) % 10);
    buf[pos++] = (char)('0' + (s % 10));
    buf[pos++] = '\n';
    ssize_t w = write(STDERR_FILENO, buf, pos);
    (void)w;
    _exit(128 + s);
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    signal(SIGPIPE, SIG_IGN);
    signal(SIGSEGV, crash_handler);
    signal(SIGABRT, crash_handler);
    signal(SIGBUS, crash_handler);
    signal(SIGFPE, crash_handler);

    platform_load_buttons("buttons.ini");

    if (ui_init(WIN_W, WIN_H, "USB Audio EQ") != 0) {
        fprintf(stderr, "ui_init failed\n");
        return 1;
    }
    platform_cpu_init();

    char cwd[256] = ".";
    if (getcwd(cwd, sizeof(cwd)) == NULL) snprintf(cwd, sizeof(cwd), ".");
    audio_ctrl_init(cwd);
    audio_ctrl_poll(&g_snap);

    /* Auto-install / upgrade ALSA plugin (including pcm.!Playback) & start daemon */
    if (!g_snap.eq_plugin_installed || !g_snap.asound_hooked || !g_snap.builtin_dmix_eq_hooked) {
        audio_ctrl_install_eq();
    }
    if (!g_snap.daemon_running) {
        audio_ctrl_daemon_start();
    }
    audio_ctrl_poll(&g_snap);
    audio_ctrl_set_eq_target(g_snap.connected ? EQ_TARGET_USB : EQ_TARGET_BUILTIN);
    sync_preview_device();

    PlatformStatus pst = {0};
    int held_dir = -1;
    Uint32 next_repeat = 0;
    Uint32 next_poll = 0;
    Uint32 next_log_poll = 0;

    while (!g_want_quit) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            InputEvent ie;
            platform_translate_event(&ev, &ie);
            if (ie.kind == INPUT_QUIT) {
                g_want_quit = 1;
            } else if (ie.kind == INPUT_PRESS) {
                handle_press(ie.btn);
            } else if (ie.kind == INPUT_DIR_PRESS) {
                handle_dir(ie.btn);
                held_dir = ie.btn;
                next_repeat = SDL_GetTicks() + 300;
            } else if (ie.kind == INPUT_DIR_RELEASE) {
                if (held_dir == ie.btn) held_dir = -1;
            }
        }

        Uint32 now = SDL_GetTicks();
        if (held_dir >= 0 && !platform_is_screen_off() && now >= next_repeat) {
            handle_dir(held_dir);
            next_repeat = now + 75;
        }

        flush_eq_if_dirty(0);

        if (now >= next_poll) {
            next_poll = now + 250;
            audio_ctrl_poll(&g_snap);
            if (g_tab == TAB_DAC) {
                audio_ctrl_get_dac_detail(&g_snap, &g_dac_detail);
            }
        }
        if (g_tab == TAB_PRESETS && now >= next_log_poll) {
            next_log_poll = now + 1500;
            refresh_logs(0);
        }

        platform_poll_status(&pst);

        if (platform_is_screen_off()) {
            SDL_Delay(40);
            continue;
        }

        SDL_Renderer *ren = ui_renderer();
        SDL_SetRenderDrawColor(ren, COL_BG.r, COL_BG.g, COL_BG.b, 255);
        SDL_RenderClear(ren);

        draw_header(&pst);
        if (g_tab == TAB_CTRL)         draw_ctrl_tab();
        else if (g_tab == TAB_DAC)     draw_dac_tab();
        else if (g_tab == TAB_EQ)      draw_eq_tab();
        else                           draw_presets_tab();

        if (g_menu_open) draw_menu_overlay();
        if (g_save_modal_open) draw_save_modal();
        if (g_confirm_open) draw_confirm_modal();
        draw_toast_overlay();

        SDL_RenderPresent(ren);
        SDL_Delay(16);
    }

    flush_eq_if_dirty(1);
    preview_audio_shutdown();
    platform_restore_brightness();
    platform_cpu_shutdown();
    ui_shutdown();
    return 0;
}
