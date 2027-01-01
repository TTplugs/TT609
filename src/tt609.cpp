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

struct Detector {
    float peak, fast, slow;
    uint32_t hold;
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

    Detector comp[2], limiter[2];
    bool fresh;
    float comp_active, limit_active;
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
    // Alignment convention: a -18 dBFS peak sine represents +4 dBu.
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

struct Ballistics {
    float attack, release, memory_in, memory_out;
    uint32_t hold;
    bool automatic;
};

static Ballistics timing(float rate, float attack, int mode, bool limiter) {
    const bool automatic = mode >= 4;
    const float fast = automatic ? (mode == 4 ? .100f : .050f) :
        (limiter ? limit_fixed_release_seconds(mode) : comp_fixed_release_seconds(mode));
    // The slow branch charges over sustained passages rather than following
    // isolated drum peaks. Charge times are voicing choices, not hardware data.
    return {coeff_from_seconds(attack,rate), coeff_from_seconds(fast,rate),
            coeff_from_seconds(mode == 4 ? .18f : .32f,rate),
            coeff_from_seconds(mode == 4 ? 2.f : 5.f,rate),
            static_cast<uint32_t>(rate*.010f + .5f), automatic};
}

// One half-cycle at 50 Hz bridges successive rectified peaks. The attack
// coefficient is applied only once, to reduction expressed in dB.
static inline float reduction(Detector& d, float amount, const Ballistics& b) {
    if (amount >= d.peak) {
        d.peak = amount;
        d.hold = b.hold;
    } else if (d.hold) {
        --d.hold;
    } else {
        d.peak = amount;
    }
    const float k = d.peak > d.fast ? b.attack : b.release;
    d.fast = zap_denormal(d.peak + k*(d.fast-d.peak));
    if (!b.automatic) {
        d.slow = 0.f;
        return d.fast;
    }
    const float m = d.peak > d.slow ? b.memory_in : b.memory_out;
    d.slow = zap_denormal(d.peak + m*(d.slow-d.peak));
    return d.fast > d.slow ? d.fast : d.slow;
}

static inline float approach(float current,float target,float step) {
    return current + clampf(target-current,-step,step);
}

static inline void couple(float& a, float& b, float link) {
    const float larger = a > b ? a : b;
    if (link >= 1.f) a = b = larger;
    else {
        a += (larger-a)*link;
        b += (larger-b)*link;
    }
}

// Symmetric bridge approximation. Unit slope at zero, no input gain boost.
// Evaluate directly so no unmeasured hardware response is baked into a table.
static inline float bridge(float x, float drive, float gr) {
    if (drive <= 0.f) return x;
    const float shape = drive * drive * (.75f + 2.f*drive) * (1.f + gr/(12.f+gr));
    const float v = shape*x;
    return x / std::sqrt(1.f+v*v);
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
    self->fresh = true;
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

    std::memset(self->comp, 0, sizeof self->comp);
    std::memset(self->limiter, 0, sizeof self->limiter);
    self->fresh = true;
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
    const Ballistics comp = timing(self->sample_rate,comp_attack_seconds(comp_attack_mode),comp_release_mode,false);
    const Ballistics limit = timing(self->sample_rate,limit_attack_seconds(limit_attack_mode),limit_release_mode,true);
    const float param_smooth = 1.0f - std::exp(-1.0f / (0.020f * self->sample_rate));
    const float sr_inv = 1.0f / self->sample_rate;
    const float two_pi = 6.2831853071795864769f;

    const float slow_a = std::exp(-two_pi * 100.f * sr_inv);
    const float crossfade = sr_inv / .005f;
    if (self->fresh && sample_count) {
        self->fresh = false;
        self->input_trim_db_cur = in_trim_target;
        self->comp_threshold_dbu_cur = comp_threshold_target;
        self->comp_makeup_db_cur = comp_makeup_target;
        self->limit_threshold_dbu_cur = limit_threshold_target;
        self->sc_hpf_hz_cur = sc_hpf_target;
        self->stereo_link_cur = stereo_link_target;
        self->drive_cur = drive_target;
        self->mix_cur = mix_target;
        self->output_trim_db_cur = out_trim_target;
        self->comp_active = static_cast<float>(comp_enable);
        self->limit_active = static_cast<float>(limit_enable);
    }

    // Each cache key is the exact argument used by the original curve.
    float last_in=0, last_out=0, last_makeup=0, last_hp=0;
    float in_gain=1, out_gain=1, makeup_gain=1, hpf_a=0;
    for (uint32_t i = 0; i < sample_count; ++i) {
        self->input_trim_db_cur += (in_trim_target - self->input_trim_db_cur) * param_smooth;
        self->comp_threshold_dbu_cur += (comp_threshold_target - self->comp_threshold_dbu_cur) * param_smooth;
        self->comp_makeup_db_cur += (comp_makeup_target - self->comp_makeup_db_cur) * param_smooth;
        self->limit_threshold_dbu_cur += (limit_threshold_target - self->limit_threshold_dbu_cur) * param_smooth;
        self->sc_hpf_hz_cur += (sc_hpf_target - self->sc_hpf_hz_cur) * param_smooth;
        self->stereo_link_cur = approach(self->stereo_link_cur, stereo_link_target, crossfade);
        self->drive_cur += (drive_target - self->drive_cur) * param_smooth;
        self->mix_cur = approach(self->mix_cur, mix_target, crossfade);
        self->comp_active = approach(self->comp_active, comp_enable, crossfade);
        self->limit_active = approach(self->limit_active, limit_enable, crossfade);
        self->output_trim_db_cur += (out_trim_target - self->output_trim_db_cur) * param_smooth;

        if (!i || self->input_trim_db_cur != last_in)
            in_gain = db_to_gain(last_in = self->input_trim_db_cur);
        if (!i || self->output_trim_db_cur != last_out)
            out_gain = db_to_gain(last_out = self->output_trim_db_cur);
        const float makeup = self->comp_makeup_db_cur * self->comp_active;
        if (!i || makeup != last_makeup) makeup_gain = db_to_gain(last_makeup = makeup);
        const float link = clampf(self->stereo_link_cur, 0.0f, 1.0f);

        const float dry_l = sanitize(in_l[i], 0.0f);
        const float dry_r = sanitize(in_r[i], 0.0f);
        float x_l = zap_denormal(dry_l * in_gain);
        float x_r = zap_denormal(dry_r * in_gain);

        if (!i || self->sc_hpf_hz_cur != last_hp) {
            last_hp = self->sc_hpf_hz_cur;
            hpf_a = std::exp(-two_pi * last_hp * sr_inv);
        }
        self->sc_lp_user_l += (1.0f - hpf_a) * (x_l - self->sc_lp_user_l);
        self->sc_lp_user_r += (1.0f - hpf_a) * (x_r - self->sc_lp_user_r);
        float sc_l = x_l - self->sc_lp_user_l;
        float sc_r = x_r - self->sc_lp_user_r;

        // Keep the 100 Hz sidechain warm when switching attack modes.
        self->sc_lp_slow_l += (1.f-slow_a)*(sc_l-self->sc_lp_slow_l);
        self->sc_lp_slow_r += (1.f-slow_a)*(sc_r-self->sc_lp_slow_r);
        if (comp_attack_mode == 0) {
            sc_l -= self->sc_lp_slow_l;
            sc_r -= self->sc_lp_slow_r;
        }
        const auto compress = [&](Detector& d, float sc) {
            const float over = dbfs_to_dbu(gain_to_db(std::fabs(sc))) - self->comp_threshold_dbu_cur;
            return reduction(d, soft_knee_gr(over,ratio,10.f),comp)*self->comp_active;
        };
        float gr_l = compress(self->comp[0],sc_l);
        float gr_r = compress(self->comp[1],sc_r);
        couple(gr_l,gr_r,link);
        const float drive = self->drive_cur;
        float wet_l = bridge(x_l*db_to_gain(-gr_l)*makeup_gain,drive,gr_l);
        float wet_r = bridge(x_r*db_to_gain(-gr_r)*makeup_gain,drive,gr_r);

        const auto limiting = [&](Detector& d, float signal) {
            const float over = dbfs_to_dbu(gain_to_db(std::fabs(signal))) - self->limit_threshold_dbu_cur;
            // Infinite ratio above the 1 dB knee. No lookahead.
            const float knee = clampf(over+.5f,0.f,1.f);
            const float target = over >= .5f ? over : .5f*knee*knee;
            return reduction(d,target,limit)*self->limit_active;
        };
        float lim_l = limiting(self->limiter[0],wet_l);
        float lim_r = limiting(self->limiter[1],wet_r);
        couple(lim_l,lim_r,link);
        wet_l *= db_to_gain(-lim_l)*out_gain;
        wet_r *= db_to_gain(-lim_r)*out_gain;
        const float mix = self->mix_cur;
        const auto blend = [mix](float dry, float wet) {
            if (mix <= 0.f) return dry;
            wet = clampf(zap_denormal(wet), -1.f, 1.f);
            return mix >= 1.f ? wet : (1.f-mix)*dry + mix*wet;
        };
        out_l[i] = blend(dry_l,wet_l);
        out_r[i] = blend(dry_r,wet_r);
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
