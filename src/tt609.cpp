#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include <lv2/core/lv2.h>

#define TT609_URI "urn:asier:lv2:tt609"

namespace {

enum PortIndex {
    PORT_IN_L = 0,
    PORT_IN_R = 1,
    PORT_OUT_L = 2,
    PORT_OUT_R = 3,
    PORT_INPUT_TRIM_DB = 4,
    PORT_COMP_THRESHOLD_DBU = 5,
    PORT_COMP_RATIO_MODE = 6,
    PORT_COMP_ATTACK_MODE = 7,
    PORT_COMP_RELEASE_MODE = 8,
    PORT_COMP_MAKEUP_DB = 9,
    PORT_LIMIT_THRESHOLD_DBU = 10,
    PORT_LIMIT_RELEASE_MODE = 11,
    PORT_SC_HPF_HZ = 12,
    PORT_STEREO_LINK = 13,
    PORT_DRIVE = 14,
    PORT_MIX = 15,
    PORT_OUTPUT_TRIM_DB = 16,
    PORT_COMP_ENABLE = 17,
    PORT_LIMIT_ENABLE = 18,
    PORT_LIMIT_ATTACK_MODE = 19,
    PORT_COUNT = 20
};

struct TT609 {
    const float* ports[PORT_COUNT];
    float sample_rate;

    float input_trim_db_cur;
    float comp_threshold_dbu_cur;
    float comp_makeup_db_cur;
    float limit_threshold_dbu_cur;
    float sc_hpf_hz_cur;
    float stereo_link_cur;
    float drive_cur;
    float mix_cur;
    float output_trim_db_cur;

    float sc_lp_user_l;
    float sc_lp_user_r;
    float sc_lp_slow_l;
    float sc_lp_slow_r;

    float comp_env1_l;
    float comp_env1_r;
    float comp_env2_l;
    float comp_env2_r;
    float comp_gr_db_l;
    float comp_gr_db_r;
    float comp_prog_l;
    float comp_prog_r;

    float limit_env1_l;
    float limit_env1_r;
    float limit_env2_l;
    float limit_env2_r;
    float limit_gr_db_l;
    float limit_gr_db_r;
    float limit_prog_l;
    float limit_prog_r;

    float color_mem_l;
    float color_mem_r;
};

static inline float clampf(const float x, const float lo, const float hi) {
    return (x < lo) ? lo : ((x > hi) ? hi : x);
}

static inline float sanitize(const float x, const float fallback) {
    if (x != x) {
        return fallback;
    }
    if (x > 1.0e10f || x < -1.0e10f) {
        return fallback;
    }
    return x;
}

static inline float zap_denormal(const float x) {
    return (std::fabs(x) < 1.0e-20f) ? 0.0f : x;
}

static inline float quantize_step(const float x, const float step) {
    return std::floor((x / step) + 0.5f) * step;
}

static inline float db_to_gain(const float db) {
    return std::exp(db * 0.1151292546497022842f);
}

static inline float gain_to_db(const float g) {
    const float safe = (g < 1.0e-12f) ? 1.0e-12f : g;
    return 8.685889638065036553f * std::log(safe);
}

static inline float dbfs_to_dbu(const float dbfs) {
    return dbfs + 22.0f;
}

static inline int int_mode(const float value, const int max_mode) {
    const int v = static_cast<int>(clampf(value + 0.5f, 0.0f, static_cast<float>(max_mode)));
    return (v < 0) ? 0 : ((v > max_mode) ? max_mode : v);
}

static inline float coeff_from_seconds(const float seconds, const float sr) {
    const float s = (seconds < 1.0e-5f) ? 1.0e-5f : seconds;
    return std::exp(-1.0f / (s * sr));
}

static inline float comp_ratio_from_mode(const int mode) {
    static const float ratios[5] = {1.5f, 2.0f, 3.0f, 4.0f, 6.0f};
    return ratios[mode];
}

static inline float comp_attack_seconds(const int mode) {
    return (mode == 0) ? 0.006f : 0.003f;
}

static inline float limit_attack_seconds(const int mode) {
    return (mode == 0) ? 0.004f : 0.002f;
}

static inline float comp_fixed_release_seconds(const int mode) {
    static const float times[4] = {0.10f, 0.40f, 0.80f, 1.50f};
    return times[mode];
}

static inline float limit_fixed_release_seconds(const int mode) {
    static const float times[4] = {0.05f, 0.10f, 0.20f, 0.80f};
    return times[mode];
}

static inline float auto_release_seconds(const int mode, const float program) {
    const float prog = clampf(program, 0.0f, 1.0f);
    const float shape = prog * prog * (3.0f - (2.0f * prog));
    if (mode == 4) {
        return 0.10f + (2.00f - 0.10f) * shape;
    }
    return 0.05f + (5.00f - 0.05f) * (shape * prog);
}

static inline float soft_knee_gr(const float over_db, const float ratio, const float knee_db) {
    const float slope = 1.0f - (1.0f / ratio);
    const float half = 0.5f * knee_db;
    if (over_db <= -half) {
        return 0.0f;
    }
    if (over_db >= half) {
        return over_db * slope;
    }
    const float x = over_db + half;
    return ((x * x) / (2.0f * knee_db)) * slope;
}

static inline float diode_color(const float x, const float drive, const float asym) {
    const float g = 1.0f + (5.2f * drive);
    const float v = x * g;
    const float u = v + (asym * v * v);
    const float y = u / (1.0f + std::fabs(u));
    return y / (1.0f + (0.42f * drive));
}

static inline float update_program(const float current, const float target_gr_db, const float current_gr_db, const float alpha_up, const float alpha_down) {
    float p = current;
    const float target = clampf(target_gr_db / 20.0f, 0.0f, 1.0f);
    if (target_gr_db > current_gr_db) {
        p += (target - p) * alpha_up;
    } else {
        p += (0.0f - p) * alpha_down;
    }
    p = clampf(p + (0.0015f * target * (1.0f - p)), 0.0f, 1.0f);
    return p;
}

static LV2_Handle instantiate(const LV2_Descriptor*, const double rate, const char*, const LV2_Feature* const*) {
    if (rate <= 0.0) {
        return nullptr;
    }

    TT609* self = static_cast<TT609*>(std::calloc(1, sizeof(TT609)));
    if (!self) {
        return nullptr;
    }

    self->sample_rate = static_cast<float>(rate);
    return self;
}

static void connect_port(LV2_Handle instance, const uint32_t port, void* data_location) {
    TT609* self = static_cast<TT609*>(instance);
    if (!self || port >= PORT_COUNT) {
        return;
    }
    self->ports[port] = static_cast<const float*>(data_location);
}

static void activate(LV2_Handle instance) {
    TT609* self = static_cast<TT609*>(instance);
    if (!self) {
        return;
    }

    self->input_trim_db_cur = 0.0f;
    self->comp_threshold_dbu_cur = -12.0f;
    self->comp_makeup_db_cur = 0.0f;
    self->limit_threshold_dbu_cur = 8.0f;
    self->sc_hpf_hz_cur = 60.0f;
    self->stereo_link_cur = 1.0f;
    self->drive_cur = 0.35f;
    self->mix_cur = 1.0f;
    self->output_trim_db_cur = 0.0f;

    self->sc_lp_user_l = 0.0f;
    self->sc_lp_user_r = 0.0f;
    self->sc_lp_slow_l = 0.0f;
    self->sc_lp_slow_r = 0.0f;

    self->comp_env1_l = 0.0f;
    self->comp_env1_r = 0.0f;
    self->comp_env2_l = 0.0f;
    self->comp_env2_r = 0.0f;
    self->comp_gr_db_l = 0.0f;
    self->comp_gr_db_r = 0.0f;
    self->comp_prog_l = 0.0f;
    self->comp_prog_r = 0.0f;

    self->limit_env1_l = 0.0f;
    self->limit_env1_r = 0.0f;
    self->limit_env2_l = 0.0f;
    self->limit_env2_r = 0.0f;
    self->limit_gr_db_l = 0.0f;
    self->limit_gr_db_r = 0.0f;
    self->limit_prog_l = 0.0f;
    self->limit_prog_r = 0.0f;

    self->color_mem_l = 0.0f;
    self->color_mem_r = 0.0f;
}

static void run(LV2_Handle instance, const uint32_t sample_count) {
    TT609* self = static_cast<TT609*>(instance);
    if (!self) {
        return;
    }

    const float* in_l = self->ports[PORT_IN_L];
    const float* in_r = self->ports[PORT_IN_R];
    float* out_l = const_cast<float*>(self->ports[PORT_OUT_L]);
    float* out_r = const_cast<float*>(self->ports[PORT_OUT_R]);

    if (!out_l || !out_r) {
        return;
    }

    if (!in_l || !in_r) {
        std::memset(out_l, 0, sizeof(float) * sample_count);
        std::memset(out_r, 0, sizeof(float) * sample_count);
        return;
    }

    const float in_trim_target = quantize_step(clampf(sanitize(self->ports[PORT_INPUT_TRIM_DB] ? *self->ports[PORT_INPUT_TRIM_DB] : 0.0f, 0.0f), -18.0f, 18.0f), 0.01f);
    const float comp_threshold_target = quantize_step(clampf(sanitize(self->ports[PORT_COMP_THRESHOLD_DBU] ? *self->ports[PORT_COMP_THRESHOLD_DBU] : -12.0f, -12.0f), -20.0f, 10.0f), 2.0f);
    const int ratio_mode = int_mode(sanitize(self->ports[PORT_COMP_RATIO_MODE] ? *self->ports[PORT_COMP_RATIO_MODE] : 1.0f, 1.0f), 4);
    const int comp_attack_mode = int_mode(sanitize(self->ports[PORT_COMP_ATTACK_MODE] ? *self->ports[PORT_COMP_ATTACK_MODE] : 0.0f, 0.0f), 1);
    const int comp_release_mode = int_mode(sanitize(self->ports[PORT_COMP_RELEASE_MODE] ? *self->ports[PORT_COMP_RELEASE_MODE] : 2.0f, 2.0f), 5);
    const float comp_makeup_target = quantize_step(clampf(sanitize(self->ports[PORT_COMP_MAKEUP_DB] ? *self->ports[PORT_COMP_MAKEUP_DB] : 0.0f, 0.0f), 0.0f, 20.0f), 2.0f);
    const float limit_threshold_target = quantize_step(clampf(sanitize(self->ports[PORT_LIMIT_THRESHOLD_DBU] ? *self->ports[PORT_LIMIT_THRESHOLD_DBU] : 8.0f, 8.0f), 4.0f, 15.0f), 0.5f);
    const int limit_release_mode = int_mode(sanitize(self->ports[PORT_LIMIT_RELEASE_MODE] ? *self->ports[PORT_LIMIT_RELEASE_MODE] : 2.0f, 2.0f), 5);
    const float sc_hpf_target = quantize_step(clampf(sanitize(self->ports[PORT_SC_HPF_HZ] ? *self->ports[PORT_SC_HPF_HZ] : 60.0f, 60.0f), 20.0f, 220.0f), 0.01f);
    const float stereo_link_target = quantize_step(clampf(sanitize(self->ports[PORT_STEREO_LINK] ? *self->ports[PORT_STEREO_LINK] : 1.0f, 1.0f), 0.0f, 1.0f), 0.01f);
    const float drive_target = quantize_step(clampf(sanitize(self->ports[PORT_DRIVE] ? *self->ports[PORT_DRIVE] : 0.35f, 0.35f), 0.0f, 1.0f), 0.01f);
    const float mix_target = quantize_step(clampf(sanitize(self->ports[PORT_MIX] ? *self->ports[PORT_MIX] : 1.0f, 1.0f), 0.0f, 1.0f), 0.01f);
    const float out_trim_target = quantize_step(clampf(sanitize(self->ports[PORT_OUTPUT_TRIM_DB] ? *self->ports[PORT_OUTPUT_TRIM_DB] : 0.0f, 0.0f), -18.0f, 18.0f), 0.01f);
    const int comp_enable = int_mode(sanitize(self->ports[PORT_COMP_ENABLE] ? *self->ports[PORT_COMP_ENABLE] : 1.0f, 1.0f), 1);
    const int limit_enable = int_mode(sanitize(self->ports[PORT_LIMIT_ENABLE] ? *self->ports[PORT_LIMIT_ENABLE] : 1.0f, 1.0f), 1);
    const int limit_attack_mode = int_mode(sanitize(self->ports[PORT_LIMIT_ATTACK_MODE] ? *self->ports[PORT_LIMIT_ATTACK_MODE] : 0.0f, 0.0f), 1);

    const float ratio = comp_ratio_from_mode(ratio_mode);
    const float comp_attack_coeff = coeff_from_seconds(comp_attack_seconds(comp_attack_mode), self->sample_rate);
    const float limit_attack_coeff = coeff_from_seconds(limit_attack_seconds(limit_attack_mode), self->sample_rate);
    const float param_smooth = 1.0f - std::exp(-1.0f / (0.020f * self->sample_rate));
    const float sr_inv = 1.0f / self->sample_rate;
    const float two_pi = 6.2831853071795864769f;

    const float comp_det_att_1 = coeff_from_seconds(0.0006f, self->sample_rate);
    const float comp_det_rel_1 = coeff_from_seconds(0.0200f, self->sample_rate);
    const float comp_det_att_2 = coeff_from_seconds(0.0018f, self->sample_rate);
    const float comp_det_rel_2 = coeff_from_seconds(0.0600f, self->sample_rate);

    const float lim_det_att_1 = coeff_from_seconds(0.0002f, self->sample_rate);
    const float lim_det_rel_1 = coeff_from_seconds(0.0120f, self->sample_rate);
    const float lim_det_att_2 = coeff_from_seconds(0.0008f, self->sample_rate);
    const float lim_det_rel_2 = coeff_from_seconds(0.0300f, self->sample_rate);

    const float prog_up = 1.0f - coeff_from_seconds(0.050f, self->sample_rate);
    const float prog_down = 1.0f - coeff_from_seconds(1.200f, self->sample_rate);

    for (uint32_t i = 0; i < sample_count; ++i) {
        self->input_trim_db_cur += (in_trim_target - self->input_trim_db_cur) * param_smooth;
        self->comp_threshold_dbu_cur += (comp_threshold_target - self->comp_threshold_dbu_cur) * param_smooth;
        self->comp_makeup_db_cur += (comp_makeup_target - self->comp_makeup_db_cur) * param_smooth;
        self->limit_threshold_dbu_cur += (limit_threshold_target - self->limit_threshold_dbu_cur) * param_smooth;
        self->sc_hpf_hz_cur += (sc_hpf_target - self->sc_hpf_hz_cur) * param_smooth;
        self->stereo_link_cur += (stereo_link_target - self->stereo_link_cur) * param_smooth;
        self->drive_cur += (drive_target - self->drive_cur) * param_smooth;
        self->mix_cur += (mix_target - self->mix_cur) * param_smooth;
        self->output_trim_db_cur += (out_trim_target - self->output_trim_db_cur) * param_smooth;

        const float in_gain = db_to_gain(self->input_trim_db_cur);
        const float out_gain = db_to_gain(self->output_trim_db_cur);
        const float makeup_gain = db_to_gain(self->comp_makeup_db_cur);
        const float link = clampf(self->stereo_link_cur, 0.0f, 1.0f);

        const float dry_l = sanitize(in_l[i], 0.0f);
        const float dry_r = sanitize(in_r[i], 0.0f);
        float x_l = zap_denormal(dry_l * in_gain);
        float x_r = zap_denormal(dry_r * in_gain);

        const float hpf_a = std::exp(-two_pi * self->sc_hpf_hz_cur * sr_inv);
        self->sc_lp_user_l += (1.0f - hpf_a) * (x_l - self->sc_lp_user_l);
        self->sc_lp_user_r += (1.0f - hpf_a) * (x_r - self->sc_lp_user_r);
        float sc_l = x_l - self->sc_lp_user_l;
        float sc_r = x_r - self->sc_lp_user_r;

        if (comp_attack_mode == 0) {
            const float slow_a = std::exp(-two_pi * 100.0f * sr_inv);
            self->sc_lp_slow_l += (1.0f - slow_a) * (sc_l - self->sc_lp_slow_l);
            self->sc_lp_slow_r += (1.0f - slow_a) * (sc_r - self->sc_lp_slow_r);
            sc_l -= self->sc_lp_slow_l;
            sc_r -= self->sc_lp_slow_r;
        }

        const float det_raw_l = std::fabs(sc_l);
        const float det_raw_r = std::fabs(sc_r);
        const float det_link = (det_raw_l > det_raw_r) ? det_raw_l : det_raw_r;
        const float det_l = det_raw_l + link * (det_link - det_raw_l);
        const float det_r = det_raw_r + link * (det_link - det_raw_r);

        const float comp_t_pow_l = det_l * det_l;
        const float comp_t_pow_r = det_r * det_r;

        const float c1_coeff_l = (comp_t_pow_l > self->comp_env1_l) ? comp_det_att_1 : comp_det_rel_1;
        const float c1_coeff_r = (comp_t_pow_r > self->comp_env1_r) ? comp_det_att_1 : comp_det_rel_1;
        self->comp_env1_l = comp_t_pow_l + c1_coeff_l * (self->comp_env1_l - comp_t_pow_l);
        self->comp_env1_r = comp_t_pow_r + c1_coeff_r * (self->comp_env1_r - comp_t_pow_r);

        const float c2_coeff_l = (self->comp_env1_l > self->comp_env2_l) ? comp_det_att_2 : comp_det_rel_2;
        const float c2_coeff_r = (self->comp_env1_r > self->comp_env2_r) ? comp_det_att_2 : comp_det_rel_2;
        self->comp_env2_l = self->comp_env1_l + c2_coeff_l * (self->comp_env2_l - self->comp_env1_l);
        self->comp_env2_r = self->comp_env1_r + c2_coeff_r * (self->comp_env2_r - self->comp_env1_r);

        const float comp_det_amp_l = std::sqrt(self->comp_env2_l + 1.0e-15f);
        const float comp_det_amp_r = std::sqrt(self->comp_env2_r + 1.0e-15f);
        const float comp_det_dbu_l = dbfs_to_dbu(gain_to_db(comp_det_amp_l));
        const float comp_det_dbu_r = dbfs_to_dbu(gain_to_db(comp_det_amp_r));

        float comp_target_gr_l = 0.0f;
        float comp_target_gr_r = 0.0f;
        if (comp_enable != 0) {
            const float over_l = comp_det_dbu_l - self->comp_threshold_dbu_cur;
            const float over_r = comp_det_dbu_r - self->comp_threshold_dbu_cur;
            comp_target_gr_l = soft_knee_gr(over_l, ratio, 10.0f);
            comp_target_gr_r = soft_knee_gr(over_r, ratio, 10.0f);

            const float over_warp_l = clampf(over_l / 12.0f, 0.0f, 1.0f);
            const float over_warp_r = clampf(over_r / 12.0f, 0.0f, 1.0f);
            comp_target_gr_l *= 1.0f + (0.09f * over_warp_l);
            comp_target_gr_r *= 1.0f + (0.09f * over_warp_r);
            comp_target_gr_l = clampf(comp_target_gr_l, 0.0f, 36.0f);
            comp_target_gr_r = clampf(comp_target_gr_r, 0.0f, 36.0f);
        }

        self->comp_prog_l = update_program(self->comp_prog_l, comp_target_gr_l, self->comp_gr_db_l, prog_up, prog_down);
        self->comp_prog_r = update_program(self->comp_prog_r, comp_target_gr_r, self->comp_gr_db_r, prog_up, prog_down);

        float comp_release_s_l = 0.20f;
        float comp_release_s_r = 0.20f;
        if (comp_release_mode <= 3) {
            comp_release_s_l = comp_fixed_release_seconds(comp_release_mode);
            comp_release_s_r = comp_release_s_l;
        } else {
            comp_release_s_l = auto_release_seconds(comp_release_mode, self->comp_prog_l);
            comp_release_s_r = auto_release_seconds(comp_release_mode, self->comp_prog_r);
        }

        const float comp_rel_coeff_l = coeff_from_seconds(comp_release_s_l, self->sample_rate);
        const float comp_rel_coeff_r = coeff_from_seconds(comp_release_s_r, self->sample_rate);
        const float comp_coeff_l = (comp_target_gr_l > self->comp_gr_db_l) ? comp_attack_coeff : comp_rel_coeff_l;
        const float comp_coeff_r = (comp_target_gr_r > self->comp_gr_db_r) ? comp_attack_coeff : comp_rel_coeff_r;
        self->comp_gr_db_l = comp_target_gr_l + comp_coeff_l * (self->comp_gr_db_l - comp_target_gr_l);
        self->comp_gr_db_r = comp_target_gr_r + comp_coeff_r * (self->comp_gr_db_r - comp_target_gr_r);
        self->comp_gr_db_l = clampf(self->comp_gr_db_l, 0.0f, 36.0f);
        self->comp_gr_db_r = clampf(self->comp_gr_db_r, 0.0f, 36.0f);

        const float comp_gain_l = db_to_gain(-self->comp_gr_db_l);
        const float comp_gain_r = db_to_gain(-self->comp_gr_db_r);

        float wet_l = x_l * comp_gain_l * makeup_gain;
        float wet_r = x_r * comp_gain_r * makeup_gain;

        const float dyn_drive_l = clampf(self->drive_cur + (0.010f * self->comp_gr_db_l), 0.0f, 1.0f);
        const float dyn_drive_r = clampf(self->drive_cur + (0.010f * self->comp_gr_db_r), 0.0f, 1.0f);
        const float asym_l = 0.03f + (0.02f * self->comp_prog_l);
        const float asym_r = -0.03f - (0.02f * self->comp_prog_r);
        wet_l = diode_color(wet_l, dyn_drive_l, asym_l);
        wet_r = diode_color(wet_r, dyn_drive_r, asym_r);

        const float lim_det_t_l = std::fabs(wet_l);
        const float lim_det_t_r = std::fabs(wet_r);
        const float lim_link = (lim_det_t_l > lim_det_t_r) ? lim_det_t_l : lim_det_t_r;
        const float lim_det_l = lim_det_t_l + link * (lim_link - lim_det_t_l);
        const float lim_det_r = lim_det_t_r + link * (lim_link - lim_det_t_r);

        const float l1_coeff_l = (lim_det_l > self->limit_env1_l) ? lim_det_att_1 : lim_det_rel_1;
        const float l1_coeff_r = (lim_det_r > self->limit_env1_r) ? lim_det_att_1 : lim_det_rel_1;
        self->limit_env1_l = lim_det_l + l1_coeff_l * (self->limit_env1_l - lim_det_l);
        self->limit_env1_r = lim_det_r + l1_coeff_r * (self->limit_env1_r - lim_det_r);

        const float l2_coeff_l = (self->limit_env1_l > self->limit_env2_l) ? lim_det_att_2 : lim_det_rel_2;
        const float l2_coeff_r = (self->limit_env1_r > self->limit_env2_r) ? lim_det_att_2 : lim_det_rel_2;
        self->limit_env2_l = self->limit_env1_l + l2_coeff_l * (self->limit_env2_l - self->limit_env1_l);
        self->limit_env2_r = self->limit_env1_r + l2_coeff_r * (self->limit_env2_r - self->limit_env1_r);

        const float lim_dbu_l = dbfs_to_dbu(gain_to_db(self->limit_env2_l + 1.0e-15f));
        const float lim_dbu_r = dbfs_to_dbu(gain_to_db(self->limit_env2_r + 1.0e-15f));

        float limit_target_gr_l = 0.0f;
        float limit_target_gr_r = 0.0f;
        if (limit_enable != 0) {
            const float over_l = lim_dbu_l - self->limit_threshold_dbu_cur;
            const float over_r = lim_dbu_r - self->limit_threshold_dbu_cur;
            limit_target_gr_l = soft_knee_gr(over_l, 20.0f, 1.0f);
            limit_target_gr_r = soft_knee_gr(over_r, 20.0f, 1.0f);
            limit_target_gr_l = clampf(limit_target_gr_l, 0.0f, 24.0f);
            limit_target_gr_r = clampf(limit_target_gr_r, 0.0f, 24.0f);
        }

        self->limit_prog_l = update_program(self->limit_prog_l, limit_target_gr_l, self->limit_gr_db_l, prog_up, prog_down);
        self->limit_prog_r = update_program(self->limit_prog_r, limit_target_gr_r, self->limit_gr_db_r, prog_up, prog_down);

        float limit_release_s_l = 0.10f;
        float limit_release_s_r = 0.10f;
        if (limit_release_mode <= 3) {
            limit_release_s_l = limit_fixed_release_seconds(limit_release_mode);
            limit_release_s_r = limit_release_s_l;
        } else {
            limit_release_s_l = auto_release_seconds(limit_release_mode, self->limit_prog_l);
            limit_release_s_r = auto_release_seconds(limit_release_mode, self->limit_prog_r);
        }

        const float limit_rel_coeff_l = coeff_from_seconds(limit_release_s_l, self->sample_rate);
        const float limit_rel_coeff_r = coeff_from_seconds(limit_release_s_r, self->sample_rate);
        const float limit_coeff_l = (limit_target_gr_l > self->limit_gr_db_l) ? limit_attack_coeff : limit_rel_coeff_l;
        const float limit_coeff_r = (limit_target_gr_r > self->limit_gr_db_r) ? limit_attack_coeff : limit_rel_coeff_r;
        self->limit_gr_db_l = limit_target_gr_l + limit_coeff_l * (self->limit_gr_db_l - limit_target_gr_l);
        self->limit_gr_db_r = limit_target_gr_r + limit_coeff_r * (self->limit_gr_db_r - limit_target_gr_r);
        self->limit_gr_db_l = clampf(self->limit_gr_db_l, 0.0f, 24.0f);
        self->limit_gr_db_r = clampf(self->limit_gr_db_r, 0.0f, 24.0f);

        wet_l *= db_to_gain(-self->limit_gr_db_l);
        wet_r *= db_to_gain(-self->limit_gr_db_r);

        const float color_alpha = 1.0f - std::exp(-1.0f / (0.0012f * self->sample_rate));
        self->color_mem_l += color_alpha * (wet_l - self->color_mem_l);
        self->color_mem_r += color_alpha * (wet_r - self->color_mem_r);
        wet_l = wet_l - (0.08f * self->color_mem_l);
        wet_r = wet_r - (0.08f * self->color_mem_r);

        wet_l *= out_gain;
        wet_r *= out_gain;

        const float mix = clampf(self->mix_cur, 0.0f, 1.0f);
        float y_l = dry_l + mix * (wet_l - dry_l);
        float y_r = dry_r + mix * (wet_r - dry_r);

        y_l = diode_color(y_l, 0.10f + (0.10f * self->drive_cur), 0.0f);
        y_r = diode_color(y_r, 0.10f + (0.10f * self->drive_cur), 0.0f);
        y_l = clampf(zap_denormal(y_l), -1.0f, 1.0f);
        y_r = clampf(zap_denormal(y_r), -1.0f, 1.0f);

        out_l[i] = y_l;
        out_r[i] = y_r;
    }
}

static void cleanup(LV2_Handle instance) {
    std::free(instance);
}

static const void* extension_data(const char*) {
    return nullptr;
}

static const LV2_Descriptor descriptor = {
    TT609_URI,
    instantiate,
    connect_port,
    activate,
    run,
    nullptr,
    cleanup,
    extension_data
};

}  // namespace

extern "C" LV2_SYMBOL_EXPORT const LV2_Descriptor* lv2_descriptor(const uint32_t index) {
    return (index == 0U) ? &descriptor : nullptr;
}
