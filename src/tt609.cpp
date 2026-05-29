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
    PORT_COMP_THRESHOLD_DB = 5,
    PORT_COMP_RATIO_MODE = 6,
    PORT_COMP_ATTACK_MODE = 7,
    PORT_COMP_RELEASE_MODE = 8,
    PORT_COMP_MAKEUP_DB = 9,
    PORT_LIMIT_THRESHOLD_DB = 10,
    PORT_LIMIT_RELEASE_MODE = 11,
    PORT_SC_HPF_HZ = 12,
    PORT_STEREO_LINK = 13,
    PORT_DRIVE = 14,
    PORT_MIX = 15,
    PORT_OUTPUT_TRIM_DB = 16,
    PORT_COMP_ENABLE = 17,
    PORT_LIMIT_ENABLE = 18,
    PORT_COUNT = 19
};

struct TT609 {
    const float* ports[PORT_COUNT];
    float sample_rate;

    float input_trim_db_cur;
    float comp_threshold_db_cur;
    float comp_makeup_db_cur;
    float limit_threshold_db_cur;
    float sc_hpf_hz_cur;
    float stereo_link_cur;
    float drive_cur;
    float mix_cur;
    float output_trim_db_cur;

    float sc_lp_l;
    float sc_lp_r;
    float comp_gr_db_l;
    float comp_gr_db_r;
    float limit_gr_db_l;
    float limit_gr_db_r;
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

static inline float quantize_0p01(const float x) {
    return std::floor(x * 100.0f + 0.5f) * 0.01f;
}

static inline float db_to_gain(const float db) {
    return std::exp(db * 0.1151292546497022842f);
}

static inline float gain_to_db(const float g) {
    const float safe = (g < 1.0e-12f) ? 1.0e-12f : g;
    return 8.685889638065036553f * std::log(safe);
}

static inline float soft_clip(const float x) {
    const float ax = std::fabs(x);
    return x / (1.0f + ax);
}

static inline float zap_denormal(const float x) {
    return (std::fabs(x) < 1.0e-20f) ? 0.0f : x;
}

static inline int int_mode(const float value, const int max_mode) {
    const int v = static_cast<int>(clampf(value + 0.5f, 0.0f, static_cast<float>(max_mode)));
    return (v < 0) ? 0 : ((v > max_mode) ? max_mode : v);
}

static inline float comp_ratio_from_mode(const int mode) {
    static const float ratios[5] = {1.5f, 2.0f, 3.0f, 4.0f, 6.0f};
    return ratios[mode];
}

static inline float comp_attack_seconds(const int mode) {
    return (mode == 0) ? 0.03f : 0.003f;
}

static inline float comp_release_seconds(const int mode, const float current_gr_db) {
    static const float releases[5] = {0.10f, 0.20f, 0.40f, 0.80f, 1.60f};
    if (mode < 4) {
        return releases[mode];
    }
    const float gr_n = clampf(current_gr_db / 18.0f, 0.0f, 1.0f);
    return 0.12f + (1.8f * gr_n * gr_n);
}

static inline float limit_release_seconds(const int mode, const float current_gr_db) {
    static const float releases[5] = {0.05f, 0.10f, 0.20f, 0.80f, 1.60f};
    if (mode < 4) {
        return releases[mode];
    }
    const float gr_n = clampf(current_gr_db / 12.0f, 0.0f, 1.0f);
    return 0.08f + (1.5f * gr_n * gr_n);
}

static inline float coeff_from_seconds(const float seconds, const float sr) {
    const float s = (seconds < 1.0e-5f) ? 1.0e-5f : seconds;
    return std::exp(-1.0f / (s * sr));
}

static LV2_Handle instantiate(const LV2_Descriptor*, double rate, const char*, const LV2_Feature* const*) {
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

static void connect_port(LV2_Handle instance, uint32_t port, void* data_location) {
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
    self->comp_threshold_db_cur = -12.0f;
    self->comp_makeup_db_cur = 0.0f;
    self->limit_threshold_db_cur = -1.0f;
    self->sc_hpf_hz_cur = 60.0f;
    self->stereo_link_cur = 1.0f;
    self->drive_cur = 0.35f;
    self->mix_cur = 1.0f;
    self->output_trim_db_cur = 0.0f;

    self->sc_lp_l = 0.0f;
    self->sc_lp_r = 0.0f;
    self->comp_gr_db_l = 0.0f;
    self->comp_gr_db_r = 0.0f;
    self->limit_gr_db_l = 0.0f;
    self->limit_gr_db_r = 0.0f;
}

static void run(LV2_Handle instance, uint32_t sample_count) {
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

    const float in_trim_target = quantize_0p01(clampf(sanitize(self->ports[PORT_INPUT_TRIM_DB] ? *self->ports[PORT_INPUT_TRIM_DB] : 0.0f, 0.0f), -18.0f, 18.0f));
    const float comp_thresh_target = quantize_0p01(clampf(sanitize(self->ports[PORT_COMP_THRESHOLD_DB] ? *self->ports[PORT_COMP_THRESHOLD_DB] : -12.0f, -12.0f), -40.0f, 0.0f));
    const int ratio_mode = int_mode(sanitize(self->ports[PORT_COMP_RATIO_MODE] ? *self->ports[PORT_COMP_RATIO_MODE] : 1.0f, 1.0f), 4);
    const int attack_mode = int_mode(sanitize(self->ports[PORT_COMP_ATTACK_MODE] ? *self->ports[PORT_COMP_ATTACK_MODE] : 0.0f, 0.0f), 1);
    const int comp_release_mode = int_mode(sanitize(self->ports[PORT_COMP_RELEASE_MODE] ? *self->ports[PORT_COMP_RELEASE_MODE] : 3.0f, 3.0f), 4);
    const float comp_makeup_target = quantize_0p01(clampf(sanitize(self->ports[PORT_COMP_MAKEUP_DB] ? *self->ports[PORT_COMP_MAKEUP_DB] : 0.0f, 0.0f), 0.0f, 24.0f));
    const float limit_thresh_target = quantize_0p01(clampf(sanitize(self->ports[PORT_LIMIT_THRESHOLD_DB] ? *self->ports[PORT_LIMIT_THRESHOLD_DB] : -1.0f, -1.0f), -12.0f, 12.0f));
    const int limit_release_mode = int_mode(sanitize(self->ports[PORT_LIMIT_RELEASE_MODE] ? *self->ports[PORT_LIMIT_RELEASE_MODE] : 2.0f, 2.0f), 4);
    const float sc_hpf_target = quantize_0p01(clampf(sanitize(self->ports[PORT_SC_HPF_HZ] ? *self->ports[PORT_SC_HPF_HZ] : 60.0f, 60.0f), 20.0f, 220.0f));
    const float stereo_link_target = quantize_0p01(clampf(sanitize(self->ports[PORT_STEREO_LINK] ? *self->ports[PORT_STEREO_LINK] : 1.0f, 1.0f), 0.0f, 1.0f));
    const float drive_target = quantize_0p01(clampf(sanitize(self->ports[PORT_DRIVE] ? *self->ports[PORT_DRIVE] : 0.35f, 0.35f), 0.0f, 1.0f));
    const float mix_target = quantize_0p01(clampf(sanitize(self->ports[PORT_MIX] ? *self->ports[PORT_MIX] : 1.0f, 1.0f), 0.0f, 1.0f));
    const float out_trim_target = quantize_0p01(clampf(sanitize(self->ports[PORT_OUTPUT_TRIM_DB] ? *self->ports[PORT_OUTPUT_TRIM_DB] : 0.0f, 0.0f), -18.0f, 18.0f));
    const int comp_enable = int_mode(sanitize(self->ports[PORT_COMP_ENABLE] ? *self->ports[PORT_COMP_ENABLE] : 1.0f, 1.0f), 1);
    const int limit_enable = int_mode(sanitize(self->ports[PORT_LIMIT_ENABLE] ? *self->ports[PORT_LIMIT_ENABLE] : 1.0f, 1.0f), 1);

    const float ratio = comp_ratio_from_mode(ratio_mode);
    const float attack_coeff = coeff_from_seconds(comp_attack_seconds(attack_mode), self->sample_rate);
    const float comp_base_release = 1.0f - attack_coeff;
    const float limit_attack_coeff = coeff_from_seconds(0.0003f, self->sample_rate);

    const float param_smooth = 1.0f - std::exp(-1.0f / (0.02f * self->sample_rate));
    const float sr_inv = 1.0f / self->sample_rate;
    const float two_pi = 6.2831853071795864769f;

    for (uint32_t i = 0; i < sample_count; ++i) {
        self->input_trim_db_cur += (in_trim_target - self->input_trim_db_cur) * param_smooth;
        self->comp_threshold_db_cur += (comp_thresh_target - self->comp_threshold_db_cur) * param_smooth;
        self->comp_makeup_db_cur += (comp_makeup_target - self->comp_makeup_db_cur) * param_smooth;
        self->limit_threshold_db_cur += (limit_thresh_target - self->limit_threshold_db_cur) * param_smooth;
        self->sc_hpf_hz_cur += (sc_hpf_target - self->sc_hpf_hz_cur) * param_smooth;
        self->stereo_link_cur += (stereo_link_target - self->stereo_link_cur) * param_smooth;
        self->drive_cur += (drive_target - self->drive_cur) * param_smooth;
        self->mix_cur += (mix_target - self->mix_cur) * param_smooth;
        self->output_trim_db_cur += (out_trim_target - self->output_trim_db_cur) * param_smooth;

        const float input_gain = db_to_gain(self->input_trim_db_cur);
        const float out_gain = db_to_gain(self->output_trim_db_cur);
        const float makeup_gain = db_to_gain(self->comp_makeup_db_cur);
        const float link = clampf(self->stereo_link_cur, 0.0f, 1.0f);

        const float dry_l = sanitize(in_l[i], 0.0f);
        const float dry_r = sanitize(in_r[i], 0.0f);
        float x_l = zap_denormal(dry_l * input_gain);
        float x_r = zap_denormal(dry_r * input_gain);

        const float hpf_a = std::exp(-two_pi * self->sc_hpf_hz_cur * sr_inv);
        self->sc_lp_l += (1.0f - hpf_a) * (x_l - self->sc_lp_l);
        self->sc_lp_r += (1.0f - hpf_a) * (x_r - self->sc_lp_r);
        const float sc_l = zap_denormal(x_l - self->sc_lp_l);
        const float sc_r = zap_denormal(x_r - self->sc_lp_r);

        const float det_l_abs = std::fabs(sc_l);
        const float det_r_abs = std::fabs(sc_r);
        const float linked_det = (det_l_abs > det_r_abs) ? det_l_abs : det_r_abs;
        const float det_l = det_l_abs + link * (linked_det - det_l_abs);
        const float det_r = det_r_abs + link * (linked_det - det_r_abs);

        float comp_gain_l = 1.0f;
        float comp_gain_r = 1.0f;
        if (comp_enable != 0) {
            const float env_db_l = gain_to_db(det_l);
            const float env_db_r = gain_to_db(det_r);
            const float over_l = env_db_l - self->comp_threshold_db_cur;
            const float over_r = env_db_r - self->comp_threshold_db_cur;
            const float target_gr_l = (over_l > 0.0f) ? over_l * (1.0f - (1.0f / ratio)) : 0.0f;
            const float target_gr_r = (over_r > 0.0f) ? over_r * (1.0f - (1.0f / ratio)) : 0.0f;

            const float comp_rel_l = coeff_from_seconds(comp_release_seconds(comp_release_mode, self->comp_gr_db_l), self->sample_rate);
            const float comp_rel_r = coeff_from_seconds(comp_release_seconds(comp_release_mode, self->comp_gr_db_r), self->sample_rate);
            const float comp_coeff_l = (target_gr_l > self->comp_gr_db_l) ? attack_coeff : comp_rel_l;
            const float comp_coeff_r = (target_gr_r > self->comp_gr_db_r) ? attack_coeff : comp_rel_r;

            self->comp_gr_db_l = target_gr_l + comp_coeff_l * (self->comp_gr_db_l - target_gr_l);
            self->comp_gr_db_r = target_gr_r + comp_coeff_r * (self->comp_gr_db_r - target_gr_r);
            self->comp_gr_db_l = clampf(self->comp_gr_db_l, 0.0f, 36.0f);
            self->comp_gr_db_r = clampf(self->comp_gr_db_r, 0.0f, 36.0f);

            comp_gain_l = db_to_gain(-self->comp_gr_db_l);
            comp_gain_r = db_to_gain(-self->comp_gr_db_r);
        } else {
            self->comp_gr_db_l += (0.0f - self->comp_gr_db_l) * comp_base_release;
            self->comp_gr_db_r += (0.0f - self->comp_gr_db_r) * comp_base_release;
        }

        float wet_l = x_l * comp_gain_l * makeup_gain;
        float wet_r = x_r * comp_gain_r * makeup_gain;

        const float drive = clampf(self->drive_cur, 0.0f, 1.0f);
        const float drive_gain = 1.0f + (6.0f * drive);
        const float drive_norm = 1.0f / (1.0f + 0.65f * drive);
        wet_l = soft_clip(wet_l * drive_gain) * drive_norm;
        wet_r = soft_clip(wet_r * drive_gain) * drive_norm;

        float limit_gain_l = 1.0f;
        float limit_gain_r = 1.0f;
        if (limit_enable != 0) {
            const float lim_env_l = gain_to_db(std::fabs(wet_l));
            const float lim_env_r = gain_to_db(std::fabs(wet_r));
            const float lim_over_l = lim_env_l - self->limit_threshold_db_cur;
            const float lim_over_r = lim_env_r - self->limit_threshold_db_cur;
            const float lim_target_gr_l = (lim_over_l > 0.0f) ? lim_over_l * 0.95f : 0.0f;
            const float lim_target_gr_r = (lim_over_r > 0.0f) ? lim_over_r * 0.95f : 0.0f;

            const float lim_rel_l = coeff_from_seconds(limit_release_seconds(limit_release_mode, self->limit_gr_db_l), self->sample_rate);
            const float lim_rel_r = coeff_from_seconds(limit_release_seconds(limit_release_mode, self->limit_gr_db_r), self->sample_rate);
            const float lim_coeff_l = (lim_target_gr_l > self->limit_gr_db_l) ? limit_attack_coeff : lim_rel_l;
            const float lim_coeff_r = (lim_target_gr_r > self->limit_gr_db_r) ? limit_attack_coeff : lim_rel_r;

            self->limit_gr_db_l = lim_target_gr_l + lim_coeff_l * (self->limit_gr_db_l - lim_target_gr_l);
            self->limit_gr_db_r = lim_target_gr_r + lim_coeff_r * (self->limit_gr_db_r - lim_target_gr_r);
            self->limit_gr_db_l = clampf(self->limit_gr_db_l, 0.0f, 24.0f);
            self->limit_gr_db_r = clampf(self->limit_gr_db_r, 0.0f, 24.0f);

            limit_gain_l = db_to_gain(-self->limit_gr_db_l);
            limit_gain_r = db_to_gain(-self->limit_gr_db_r);
        } else {
            self->limit_gr_db_l += (0.0f - self->limit_gr_db_l) * (1.0f - limit_attack_coeff);
            self->limit_gr_db_r += (0.0f - self->limit_gr_db_r) * (1.0f - limit_attack_coeff);
        }

        wet_l *= limit_gain_l * out_gain;
        wet_r *= limit_gain_r * out_gain;

        const float mix = clampf(self->mix_cur, 0.0f, 1.0f);
        float y_l = dry_l + mix * (wet_l - dry_l);
        float y_r = dry_r + mix * (wet_r - dry_r);

        y_l = soft_clip(y_l * 1.4f);
        y_r = soft_clip(y_r * 1.4f);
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
