#include "kek_settings.h"

#include "kek.h"
#include "kek_cfg.h"

static char kek_settings_lower_(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int kek_settings_eq_nocase_(const char* a, const char* b) {
    size_t i = 0;

    if (!a || !b) {
        return 0;
    }
    while (a[i] != '\0' && b[i] != '\0') {
        if (kek_settings_lower_(a[i]) != kek_settings_lower_(b[i])) {
            return 0;
        }
        ++i;
    }
    return a[i] == '\0' && b[i] == '\0';
}

static KEK_GraphicsSettings kek_settings_sanitize_(const KEK_GraphicsSettings* in) {
    KEK_GraphicsSettings out = kek_graphics_settings_default();

    if (!in) {
        return out;
    }
    out.lighting = (in->lighting == KEK_LIGHT_OFF) ? (uint8_t)KEK_LIGHT_OFF : (uint8_t)KEK_LIGHT_STATIC;
    out.fog = (in->fog <= KEK_FOG_SETTING_FULL) ? in->fog : (uint8_t)KEK_FOG_SETTING_FULL;
    out.sky = (uint8_t)(in->sky != 0u);
    out.sprite_translucency = (uint8_t)(in->sprite_translucency != 0u);
    return out;
}

KEK_GraphicsSettings kek_graphics_settings_default(void) {
    KEK_GraphicsSettings s = {
        (uint8_t)KEK_LIGHT_STATIC,
        (uint8_t)KEK_FOG_SETTING_FULL,
        1u,
        1u
    };
    return s;
}

void kek_set_graphics_settings(KEK_engine* e, const KEK_GraphicsSettings* settings) {
    if (!e) {
        return;
    }
    e->graphics = kek_settings_sanitize_(settings);
}

KEK_GraphicsSettings kek_get_graphics_settings(const KEK_engine* e) {
    if (!e) {
        return kek_graphics_settings_default();
    }
    return e->graphics;
}

int kek_graphics_settings_read_entry(KEK_GraphicsSettings* s, const char* section, const char* key, const char* value) {
    if (!s || !section || !key || !value) {
        return 0;
    }
    if (!kek_settings_eq_nocase_(section, "video")) {
        return 0;
    }

    if (kek_settings_eq_nocase_(key, "lighting")) {
        if (kek_settings_eq_nocase_(value, "off")) {
            s->lighting = (uint8_t)KEK_LIGHT_OFF;
            return 1;
        }
        if (kek_settings_eq_nocase_(value, "static")) {
            s->lighting = (uint8_t)KEK_LIGHT_STATIC;
            return 1;
        }
        return 0;
    }

    if (kek_settings_eq_nocase_(key, "fog")) {
        if (kek_settings_eq_nocase_(value, "off")) {
            s->fog = (uint8_t)KEK_FOG_SETTING_OFF;
            return 1;
        }
        if (kek_settings_eq_nocase_(value, "color")) {
            s->fog = (uint8_t)KEK_FOG_SETTING_COLOR;
            return 1;
        }
        if (kek_settings_eq_nocase_(value, "full")) {
            s->fog = (uint8_t)KEK_FOG_SETTING_FULL;
            return 1;
        }
        return 0;
    }

    if (kek_settings_eq_nocase_(key, "sky")) {
        int b = 0;
        if (!kek_cfg_parse_bool(value, &b)) {
            return 0;
        }
        s->sky = (uint8_t)(b != 0);
        return 1;
    }

    if (kek_settings_eq_nocase_(key, "sprite_translucency")) {
        int b = 0;
        if (!kek_cfg_parse_bool(value, &b)) {
            return 0;
        }
        s->sprite_translucency = (uint8_t)(b != 0);
        return 1;
    }

    return 0;
}

int kek_graphics_settings_write(KEK_AssetStream* stream, const KEK_GraphicsSettings* s) {
    KEK_GraphicsSettings sanitized;
    const char* lighting_str;
    const char* fog_str;

    if (!stream || !s) {
        return 0;
    }
    sanitized = kek_settings_sanitize_(s);
    lighting_str = (sanitized.lighting == KEK_LIGHT_OFF) ? "off" : "static";
    if (sanitized.fog == KEK_FOG_SETTING_OFF) {
        fog_str = "off";
    } else if (sanitized.fog == KEK_FOG_SETTING_COLOR) {
        fog_str = "color";
    } else {
        fog_str = "full";
    }

    return kek_cfg_write_section(stream, "video")
        && kek_cfg_write_str(stream, "lighting", lighting_str)
        && kek_cfg_write_str(stream, "fog", fog_str)
        && kek_cfg_write_bool(stream, "sky", sanitized.sky)
        && kek_cfg_write_bool(stream, "sprite_translucency", sanitized.sprite_translucency);
}

static KEK_InputSettings kek_input_sanitize_(const KEK_InputSettings* in) {
    KEK_InputSettings out = kek_input_settings_default();

    if (!in) {
        return out;
    }
    /* Written so that a NaN, which compares false with everything, keeps the
       default. */
    if (in->sensitivity >= KEK_INPUT_SENSITIVITY_MIN && in->sensitivity <= KEK_INPUT_SENSITIVITY_MAX) {
        out.sensitivity = in->sensitivity;
    } else if (in->sensitivity > KEK_INPUT_SENSITIVITY_MAX) {
        out.sensitivity = KEK_INPUT_SENSITIVITY_MAX;
    } else if (in->sensitivity < KEK_INPUT_SENSITIVITY_MIN) {
        out.sensitivity = KEK_INPUT_SENSITIVITY_MIN;
    }
    out.invert_y = (uint8_t)(in->invert_y != 0u);
    return out;
}

KEK_InputSettings kek_input_settings_default(void) {
    KEK_InputSettings s = { 1.f, 0u };
    return s;
}

void kek_set_input_settings(KEK_engine* e, const KEK_InputSettings* settings) {
    if (!e) {
        return;
    }
    e->input = kek_input_sanitize_(settings);
    ++e->input_settings_version;
}

KEK_InputSettings kek_get_input_settings(const KEK_engine* e) {
    if (!e) {
        return kek_input_settings_default();
    }
    return e->input;
}

uint32_t kek_input_settings_version(const KEK_engine* e) {
    return e ? e->input_settings_version : 0u;
}

int kek_input_settings_read_entry(KEK_InputSettings* s, const char* section, const char* key, const char* value) {
    if (!s || !section || !key || !value) {
        return 0;
    }
    if (!kek_settings_eq_nocase_(section, "input")) {
        return 0;
    }

    if (kek_settings_eq_nocase_(key, "sensitivity")) {
        float f = 0.f;
        if (!kek_cfg_parse_float(value, &f)
            || !(f >= KEK_INPUT_SENSITIVITY_MIN && f <= KEK_INPUT_SENSITIVITY_MAX)) {
            return 0;
        }
        s->sensitivity = f;
        return 1;
    }

    if (kek_settings_eq_nocase_(key, "invert_y")) {
        int b = 0;
        if (!kek_cfg_parse_bool(value, &b)) {
            return 0;
        }
        s->invert_y = (uint8_t)(b != 0);
        return 1;
    }

    return 0;
}

int kek_input_settings_write(KEK_AssetStream* stream, const KEK_InputSettings* s) {
    KEK_InputSettings sanitized;

    if (!stream || !s) {
        return 0;
    }
    sanitized = kek_input_sanitize_(s);
    return kek_cfg_write_section(stream, "input")
        && kek_cfg_write_float(stream, "sensitivity", sanitized.sensitivity)
        && kek_cfg_write_bool(stream, "invert_y", sanitized.invert_y);
}
