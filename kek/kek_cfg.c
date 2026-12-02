#include "kek_cfg.h"

#include <float.h>
#include <stddef.h>
#include <string.h>

static int kek_cfg_is_space_(char c) {
    return c == ' ' || c == '\t';
}

static int kek_cfg_is_digit_(char c) {
    return c >= '0' && c <= '9';
}

static char kek_cfg_lower_(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int kek_cfg_eq_nocase_(const char* a, const char* b) {
    size_t i = 0;

    if (!a || !b) {
        return 0;
    }
    while (a[i] != '\0' && b[i] != '\0') {
        if (kek_cfg_lower_(a[i]) != kek_cfg_lower_(b[i])) {
            return 0;
        }
        ++i;
    }
    return a[i] == '\0' && b[i] == '\0';
}

static size_t kek_cfg_trim_bounds_(const char* s, size_t len, size_t* out_start) {
    size_t start = 0;
    size_t end = len;

    while (start < end && kek_cfg_is_space_(s[start])) {
        ++start;
    }
    while (end > start && kek_cfg_is_space_(s[end - 1])) {
        --end;
    }
    *out_start = start;
    return end - start;
}

static void kek_cfg_process_line_(char* line, size_t raw_len, char* section, size_t section_cap,
                                  KEK_CfgCallback cb, void* ctx) {
    size_t start = 0;
    size_t len = kek_cfg_trim_bounds_(line, raw_len, &start);
    char* s = line + start;

    if (len == 0 || s[0] == '#' || s[0] == ';') {
        return;
    }
    s[len] = '\0';

    if (s[0] == '[') {
        size_t sec_start = 0;
        size_t sec_len;

        if (s[len - 1] != ']') {
            return;
        }
        sec_len = kek_cfg_trim_bounds_(s + 1, len - 2, &sec_start);
        if (sec_len == 0 || sec_len >= section_cap) {
            return;
        }
        for (size_t i = 0; i < sec_len; ++i) {
            if (s[1 + sec_start + i] == '[' || s[1 + sec_start + i] == ']') {
                return;
            }
        }
        memcpy(section, s + 1 + sec_start, sec_len);
        section[sec_len] = '\0';
        return;
    }

    {
        char* eq = strchr(s, '=');
        size_t key_start = 0;
        size_t key_len;
        size_t val_start = 0;
        size_t val_len;
        char* key;
        char* val;

        if (!eq) {
            return;
        }
        key_len = kek_cfg_trim_bounds_(s, (size_t)(eq - s), &key_start);
        if (key_len == 0) {
            return;
        }
        key = s + key_start;
        key[key_len] = '\0';

        val_len = kek_cfg_trim_bounds_(eq + 1, len - (size_t)(eq + 1 - s), &val_start);
        val = eq + 1 + val_start;
        val[val_len] = '\0';

        cb(section, key, val, ctx);
    }
}

int kek_cfg_read_stream(KEK_AssetStream* stream, KEK_CfgCallback cb, void* ctx) {
    char buf[KEK_CFG_LINE_MAX];
    char line[KEK_CFG_LINE_MAX];
    char section[KEK_CFG_LINE_MAX];
    size_t len = 0;
    int overflow = 0;
    int skip_lf = 0;

    if (!stream || !stream->vt || !stream->vt->read || !cb) {
        return 0;
    }
    section[0] = '\0';

    for (;;) {
        size_t n = kek_asset_read(stream, buf, sizeof(buf));
        if (n == 0) {
            break;
        }
        for (size_t i = 0; i < n; ++i) {
            char c = buf[i];

            if (c == '\r') {
                if (!overflow) {
                    line[len] = '\0';
                    kek_cfg_process_line_(line, len, section, sizeof(section), cb, ctx);
                }
                len = 0;
                overflow = 0;
                skip_lf = 1;
                continue;
            }
            if (c == '\n') {
                if (skip_lf) {
                    skip_lf = 0;
                    continue;
                }
                if (!overflow) {
                    line[len] = '\0';
                    kek_cfg_process_line_(line, len, section, sizeof(section), cb, ctx);
                }
                len = 0;
                overflow = 0;
                continue;
            }
            skip_lf = 0;
            if (c == '\0') {
                overflow = 1;
                continue;
            }
            if (len < sizeof(line) - 1u) {
                line[len++] = c;
            } else {
                overflow = 1;
            }
        }
    }

    if (len > 0 && !overflow) {
        line[len] = '\0';
        kek_cfg_process_line_(line, len, section, sizeof(section), cb, ctx);
    }
    return 1;
}

int kek_cfg_read(KEK_AssetProvider* provider, const char* path, KEK_CfgCallback cb, void* ctx) {
    KEK_AssetStream stream;
    int ok;

    if (!provider || !provider->open || !path || !cb) {
        return 0;
    }
    memset(&stream, 0, sizeof(stream));
    if (!provider->open(provider, path, &stream)) {
        return 0;
    }
    ok = kek_cfg_read_stream(&stream, cb, ctx);
    kek_asset_close(&stream);
    return ok;
}

int kek_cfg_parse_int(const char* value, int32_t* out) {
    size_t start = 0;
    size_t len;
    size_t i = 0;
    int neg = 0;
    uint32_t limit;
    uint32_t acc = 0;
    int has_digit = 0;

    if (!value || !out) {
        return 0;
    }
    len = kek_cfg_trim_bounds_(value, strlen(value), &start);
    if (len == 0) {
        return 0;
    }
    value += start;

    if (value[i] == '-') {
        neg = 1;
        ++i;
    } else if (value[i] == '+') {
        ++i;
    }
    limit = neg ? ((uint32_t)INT32_MAX + 1u) : (uint32_t)INT32_MAX;

    for (; i < len; ++i) {
        uint32_t d;

        if (!kek_cfg_is_digit_(value[i])) {
            return 0;
        }
        has_digit = 1;
        d = (uint32_t)(value[i] - '0');
        if (acc > (limit - d) / 10u) {
            return 0;
        }
        acc = acc * 10u + d;
    }
    if (!has_digit) {
        return 0;
    }

    if (neg) {
        *out = (acc == (uint32_t)INT32_MAX + 1u) ? INT32_MIN : -(int32_t)acc;
    } else {
        *out = (int32_t)acc;
    }
    return 1;
}

int kek_cfg_parse_float(const char* value, float* out) {
    size_t start = 0;
    size_t len;
    size_t i = 0;
    int neg = 0;
    uint64_t mant = 0;
    int exp10 = 0;
    int sig_digits = 0;
    int has_digit = 0;
    double val;

    if (!value || !out) {
        return 0;
    }
    len = kek_cfg_trim_bounds_(value, strlen(value), &start);
    if (len == 0) {
        return 0;
    }
    value += start;

    if (value[i] == '-') {
        neg = 1;
        ++i;
    } else if (value[i] == '+') {
        ++i;
    }

    while (i < len && kek_cfg_is_digit_(value[i])) {
        uint64_t d = (uint64_t)(value[i] - '0');
        has_digit = 1;
        if (mant != 0u || d != 0u) {
            if (sig_digits < 18) {
                mant = mant * 10u + d;
                ++sig_digits;
            } else {
                ++exp10;
            }
        }
        ++i;
    }

    if (i < len && value[i] == '.') {
        ++i;
        while (i < len && kek_cfg_is_digit_(value[i])) {
            uint64_t d = (uint64_t)(value[i] - '0');
            has_digit = 1;
            if (mant == 0u && d == 0u) {
                if (exp10 > -1000) {
                    --exp10;
                }
            } else if (sig_digits < 18) {
                mant = mant * 10u + d;
                ++sig_digits;
                --exp10;
            }
            ++i;
        }
    }

    if (!has_digit) {
        return 0;
    }

    if (i < len && (value[i] == 'e' || value[i] == 'E')) {
        int e_neg = 0;
        int e_val = 0;
        int e_digits = 0;

        ++i;
        if (i < len && value[i] == '-') {
            e_neg = 1;
            ++i;
        } else if (i < len && value[i] == '+') {
            ++i;
        }
        while (i < len && kek_cfg_is_digit_(value[i])) {
            e_digits = 1;
            if (e_val < 1000) {
                e_val = e_val * 10 + (int)(value[i] - '0');
            }
            ++i;
        }
        if (!e_digits) {
            return 0;
        }
        exp10 += e_neg ? -e_val : e_val;
    }

    if (i != len) {
        return 0;
    }

    if (mant == 0u) {
        *out = neg ? -0.f : 0.f;
        return 1;
    }

    val = (double)mant;
    if (exp10 > 0) {
        if (exp10 > 45) {
            return 0;
        }
        for (int k = 0; k < exp10; ++k) {
            val *= 10.0;
        }
    } else if (exp10 < 0) {
        int neg_exp = -exp10;
        if (neg_exp > 65) {
            val = 0.0;
        } else {
            double scale = 1.0;
            for (int k = 0; k < neg_exp; ++k) {
                scale *= 10.0;
            }
            val /= scale;
        }
    }

    if (neg) {
        val = -val;
    }
    if (val > (double)FLT_MAX || val < -(double)FLT_MAX) {
        return 0;
    }
    *out = (float)val;
    return 1;
}

int kek_cfg_parse_bool(const char* value, int* out) {
    char buf[16];
    size_t start = 0;
    size_t len;

    if (!value || !out) {
        return 0;
    }
    len = kek_cfg_trim_bounds_(value, strlen(value), &start);
    if (len == 0 || len >= sizeof(buf)) {
        return 0;
    }
    memcpy(buf, value + start, len);
    buf[len] = '\0';

    if (kek_cfg_eq_nocase_(buf, "1") || kek_cfg_eq_nocase_(buf, "true")
        || kek_cfg_eq_nocase_(buf, "on") || kek_cfg_eq_nocase_(buf, "yes")) {
        *out = 1;
        return 1;
    }
    if (kek_cfg_eq_nocase_(buf, "0") || kek_cfg_eq_nocase_(buf, "false")
        || kek_cfg_eq_nocase_(buf, "off") || kek_cfg_eq_nocase_(buf, "no")) {
        *out = 0;
        return 1;
    }
    return 0;
}

static int kek_cfg_write_bytes_(KEK_AssetStream* stream, const char* bytes, size_t len) {
    if (len == 0) {
        return 1;
    }
    return kek_asset_write(stream, bytes, len) == len;
}

static int kek_cfg_has_bad_chars_(const char* s, int reject_eq, int reject_brackets) {
    for (size_t i = 0; s[i] != '\0'; ++i) {
        char c = s[i];
        if (c == '\n' || c == '\r') {
            return 1;
        }
        if (reject_eq && c == '=') {
            return 1;
        }
        if (reject_brackets && (c == '[' || c == ']')) {
            return 1;
        }
    }
    return 0;
}

int kek_cfg_write_section(KEK_AssetStream* stream, const char* section) {
    size_t len;

    if (!stream || !section || section[0] == '\0' || kek_cfg_has_bad_chars_(section, 0, 1)) {
        return 0;
    }
    len = strlen(section);
    return kek_cfg_write_bytes_(stream, "[", 1)
        && kek_cfg_write_bytes_(stream, section, len)
        && kek_cfg_write_bytes_(stream, "]\n", 2);
}

int kek_cfg_write_str(KEK_AssetStream* stream, const char* key, const char* value) {
    if (!stream || !key || key[0] == '\0' || !value
        || kek_cfg_has_bad_chars_(key, 1, 0) || kek_cfg_has_bad_chars_(value, 0, 0)) {
        return 0;
    }
    return kek_cfg_write_bytes_(stream, key, strlen(key))
        && kek_cfg_write_bytes_(stream, " = ", 3)
        && kek_cfg_write_bytes_(stream, value, strlen(value))
        && kek_cfg_write_bytes_(stream, "\n", 1);
}

static size_t kek_cfg_format_uint_(uint32_t v, char* dst) {
    char rev[16];
    size_t n = 0;

    if (v == 0u) {
        dst[0] = '0';
        return 1;
    }
    while (v > 0u) {
        rev[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    for (size_t i = 0; i < n; ++i) {
        dst[i] = rev[n - 1u - i];
    }
    return n;
}

int kek_cfg_write_int(KEK_AssetStream* stream, const char* key, int32_t value) {
    char buf[16];
    size_t pos = 0;
    uint32_t u;

    if (value < 0) {
        buf[pos++] = '-';
        u = (uint32_t)(-(value + 1)) + 1u;
    } else {
        u = (uint32_t)value;
    }
    pos += kek_cfg_format_uint_(u, buf + pos);
    buf[pos] = '\0';
    return kek_cfg_write_str(stream, key, buf);
}

static size_t kek_cfg_format_frac_(uint32_t frac, size_t width, char* dst) {
    char tmp[16];
    size_t len = width;

    if (frac == 0u) {
        return 0;
    }
    for (size_t i = width; i > 0; --i) {
        tmp[i - 1u] = (char)('0' + (frac % 10u));
        frac /= 10u;
    }
    while (len > 0 && tmp[len - 1u] == '0') {
        --len;
    }
    if (len == 0) {
        return 0;
    }
    dst[0] = '.';
    memcpy(dst + 1, tmp, len);
    return len + 1u;
}

int kek_cfg_write_float(KEK_AssetStream* stream, const char* key, float value) {
    char buf[48];
    size_t pos = 0;
    double d;

    if (!(value >= -FLT_MAX && value <= FLT_MAX)) {
        return 0;
    }
    if (value == 0.f) {
        return kek_cfg_write_str(stream, key, "0");
    }
    if (value < 0.f) {
        buf[pos++] = '-';
        d = -(double)value;
    } else {
        d = (double)value;
    }

    if (d >= 1e-4 && d < 1e7) {
        uint32_t ip = (uint32_t)d;
        size_t width = d < 1.0 ? 8u : 6u;
        double scale = d < 1.0 ? 1e8 : 1e6;
        uint32_t scale_u = d < 1.0 ? 100000000u : 1000000u;
        uint32_t frac = (uint32_t)((d - (double)ip) * scale + 0.5);

        if (frac >= scale_u) {
            ++ip;
            frac -= scale_u;
        }
        pos += kek_cfg_format_uint_(ip, buf + pos);
        pos += kek_cfg_format_frac_(frac, width, buf + pos);
    } else {
        int exp10 = 0;
        uint32_t scaled;
        uint32_t lead;
        uint32_t frac;

        while (d >= 10.0) {
            d /= 10.0;
            ++exp10;
        }
        while (d < 1.0) {
            d *= 10.0;
            --exp10;
        }
        scaled = (uint32_t)(d * 1000000.0 + 0.5);
        if (scaled >= 10000000u) {
            scaled /= 10u;
            ++exp10;
        }
        lead = scaled / 1000000u;
        frac = scaled % 1000000u;
        pos += kek_cfg_format_uint_(lead, buf + pos);
        pos += kek_cfg_format_frac_(frac, 6u, buf + pos);
        buf[pos++] = 'e';
        if (exp10 < 0) {
            buf[pos++] = '-';
            pos += kek_cfg_format_uint_((uint32_t)(-exp10), buf + pos);
        } else {
            buf[pos++] = '+';
            pos += kek_cfg_format_uint_((uint32_t)exp10, buf + pos);
        }
    }

    buf[pos] = '\0';
    return kek_cfg_write_str(stream, key, buf);
}

int kek_cfg_write_bool(KEK_AssetStream* stream, const char* key, int value) {
    return kek_cfg_write_str(stream, key, value ? "on" : "off");
}
