#include "eq_common.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void test_flat_response(void) {
    UsbAudioSettings s;
    eq_settings_default(&s);
    UsbEqShm shm;
    eq_settings_to_shm(&s, &shm);

    for (int f = 30; f <= 16000; f *= 2) {
        double db = eq_eval_response_db(&shm, (double)f, 48000.0);
        assert(fabs(db) < 1e-6);
    }
    assert(fabsf(eq_compute_effective_preamp_db(&shm)) < 1e-6f);
    printf("[pass] test_flat_response\n");
}

static void test_peaking_and_shelves(void) {
    UsbAudioSettings s;
    eq_settings_default(&s);
    s.auto_preamp = 0;
    s.preamp_db = 0.0f;
    s.bands[5].freq_hz = 1000.0f;
    s.bands[5].gain_db = 6.0f;
    s.bands[5].q = 2.0f;
    s.bands[5].type = EQ_TYPE_PK;

    UsbEqShm shm;
    eq_settings_to_shm(&s, &shm);

    double at_1k = eq_eval_response_db(&shm, 1000.0, 48000.0);
    double at_20 = eq_eval_response_db(&shm, 20.0, 48000.0);
    assert(fabs(at_1k - 6.0) < 0.05);
    assert(fabs(at_20) < 0.1);

    /* Low shelf +6 dB @ 100 Hz */
    eq_settings_default(&s);
    s.auto_preamp = 0;
    s.bands[0].type = EQ_TYPE_LS;
    s.bands[0].freq_hz = 100.0f;
    s.bands[0].gain_db = 6.0f;
    s.bands[0].q = 0.707f;
    eq_settings_to_shm(&s, &shm);
    assert(eq_eval_response_db(&shm, 20.0, 48000.0) > 5.5);
    assert(fabs(eq_eval_response_db(&shm, 10000.0, 48000.0)) < 0.1);

    /* High shelf -6 dB @ 8000 Hz */
    eq_settings_default(&s);
    s.auto_preamp = 0;
    s.bands[9].type = EQ_TYPE_HS;
    s.bands[9].freq_hz = 8000.0f;
    s.bands[9].gain_db = -6.0f;
    s.bands[9].q = 0.707f;
    eq_settings_to_shm(&s, &shm);
    assert(eq_eval_response_db(&shm, 18000.0, 48000.0) < -5.0);
    assert(fabs(eq_eval_response_db(&shm, 100.0, 48000.0)) < 0.1);

    printf("[pass] test_peaking_and_shelves\n");
}

static void test_auto_preamp_prevents_clipping(void) {
    EqPreset presets[USBEQ_MAX_PRESETS];
    int count = 0;
    eq_init_builtin_presets(presets, &count);
    assert(count == USBEQ_MAX_PRESETS);

    UsbAudioSettings s;
    eq_settings_default(&s);
    eq_apply_preset_to_settings(&presets[2], &s); /* Bass Boost */
    UsbEqShm shm;
    eq_settings_to_shm(&s, &shm);

    float pa = eq_compute_effective_preamp_db(&shm);
    assert(pa < -5.0f && pa >= -15.0f);
    for (int i = 0; i < 60; i++) {
        double f = 20.0 * pow(1000.0, (double)i / 59.0);
        double db = eq_eval_response_db(&shm, f, 48000.0);
        assert(db <= 0.15);
    }
    printf("[pass] test_auto_preamp_prevents_clipping (preamp=%.2f dB)\n", pa);
}

static void test_json_roundtrip(void) {
    const char *spath = "/tmp/test_usbaudio_settings.json";
    const char *ppath = "/tmp/test_usbaudio_presets.json";
    unlink(spath);
    unlink(ppath);

    UsbAudioSettings s, s2;
    eq_settings_default(&s);
    s.vol_curve = VOL_CURVE_FULL_DB;
    s.eq_mode = EQ_MODE_PEQ;
    s.bands[3].type = EQ_TYPE_LS;
    s.bands[3].freq_hz = 180.0f;
    s.bands[3].gain_db = -3.5f;
    s.bands[3].q = 2.2f;
    /* Built-in EQ must remain completely independent from USB EQ */
    s.builtin_eq.eq_enabled = 1;
    s.builtin_eq.eq_mode = EQ_MODE_GEQ;
    snprintf(s.builtin_eq.active_preset_id, sizeof(s.builtin_eq.active_preset_id), "vocal");
    s.builtin_eq.bands[5].gain_db = 4.5f;
    assert(eq_save_settings_json(spath, &s) == 0);
    assert(eq_load_settings_json(spath, &s2) == 0);
    assert(s2.vol_curve == VOL_CURVE_FULL_DB);
    assert(s2.eq_mode == EQ_MODE_PEQ);
    assert(s2.bands[3].type == EQ_TYPE_LS);
    assert(fabsf(s2.bands[3].freq_hz - 180.0f) < 0.01f);
    assert(fabsf(s2.bands[3].gain_db + 3.5f) < 0.01f);
    assert(fabsf(s2.bands[3].q - 2.2f) < 0.01f);
    assert(s2.builtin_eq.eq_enabled == 1);
    assert(strcmp(s2.builtin_eq.active_preset_id, "vocal") == 0);
    assert(fabsf(s2.builtin_eq.bands[5].gain_db - 4.5f) < 0.01f);
    assert(fabsf(s2.builtin_eq.bands[3].gain_db) < 0.01f);

    EqPreset presets[USBEQ_MAX_PRESETS], loaded[USBEQ_MAX_PRESETS];
    int count = 0;
    eq_init_builtin_presets(presets, &count);
    presets[USBEQ_BUILTIN_PRESETS].bands[0].gain_db = 7.5f;
    assert(eq_save_presets_json(ppath, presets, count) == 0);
    int n2 = eq_load_presets_json(ppath, loaded, USBEQ_MAX_PRESETS);
    assert(n2 == USBEQ_MAX_PRESETS);
    assert(fabsf(loaded[USBEQ_BUILTIN_PRESETS].bands[0].gain_db - 7.5f) < 0.01f);

    unlink(spath);
    unlink(ppath);
    printf("[pass] test_json_roundtrip\n");
}

static void test_auto_preamp_sample_rates(void) {
    UsbAudioSettings s;
    eq_settings_default(&s);
    s.auto_preamp = 1;
    s.bands[9].type = EQ_TYPE_HS;
    s.bands[9].freq_hz = 12000.0f;
    s.bands[9].gain_db = 8.0f;
    s.bands[9].q = 0.707f;

    UsbEqShm shm;
    eq_settings_to_shm(&s, &shm);

    static const double srs[] = { 44100.0, 48000.0, 96000.0 };
    for (size_t k = 0; k < 3; k++) {
        double sr = srs[k];
        float pa = eq_compute_effective_preamp_db_sr(&shm, sr);
        assert(pa < -5.0f && pa >= -15.0f);
        for (int i = 0; i < 60; i++) {
            double f = 20.0 * pow(1000.0, (double)i / 59.0);
            if (f > 0.48 * sr) break;
            double db = eq_eval_response_db(&shm, f, sr);
            assert(db <= 0.15);
        }
    }
    printf("[pass] test_auto_preamp_sample_rates\n");
}

int main(void) {
    test_flat_response();
    test_peaking_and_shelves();
    test_auto_preamp_prevents_clipping();
    test_auto_preamp_sample_rates();
    test_json_roundtrip();
    printf("ALL EQ TESTS PASSED\n");
    return 0;
}
