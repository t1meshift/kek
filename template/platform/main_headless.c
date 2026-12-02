/*
The game without a window. It runs the game for a fixed number of frames at a
fixed step, feeds it scripted key presses and writes chosen frames as PNG, so
whoever cannot look at a window, an agent or a CI job, can still see what the
game draws. The same arguments give the same pictures every time.

The frame, the memory and the first scene come from src/game.h, the same as
for main_sdl.c, so a frame here is a frame there.

    game_headless [--assets DIR] [--storage DIR] [--frames N] [--dt MS] [--scale N]
                      [--hold KEY[:FROM[-TO]]]... [--shot [FRAME:]PATH]...
                      [--mouse DX,DY[:FROM[-TO]]]... [--cursor X,Y[:FRAME]]...
                      [--click BUTTON[:FROM[-TO]]]... [--wheel STEPS:FRAME]...
                      [--profile PATH]

  --assets DIR   where assets are looked up, default ./assets/
  --storage DIR  writable directory for config/saves, default none (e->storage = NULL)
  --frames N     frames to run, default 1
  --dt MS        the step handed to kek_update, default 1000 / KEK_TARGET_FPS
  --scale N      every pixel as an N x N square in the PNGs, 1..16, default 1
  --hold KEY:A-B KEY is held through updates A..B, both counted from 0.
                 KEY:A holds it for update A only, a tap; KEY alone, for all of
                 them. KEY is a letter, a digit, space, enter, escape, tab,
                 backspace, up, down, left, right, lshift, rshift, lctrl, rctrl,
                 lalt, ralt, f1..f12, or a scancode number (kek_keyboard.h)
  --mouse DX,DY:A-B  relative mouse motion of DX,DY device units (kek_mouse_motion,
                 signed; right and down are positive) fed on every update A..B;
                 :N once, on update N; without a range, on every update. The game
                 only looks with it while it holds the mouse captured, as it
                 does outside its menu
  --cursor X,Y:N the absolute cursor, in frame pixels (kek_mouse_position),
                 from update N on; without :N, from the start. Repeat it to
                 move the cursor later
  --click BUTTON:A-B  a mouse button, left, right or middle, held through
                 updates A..B; BUTTON:A taps it on update A; BUTTON alone,
                 for the whole run. Like --hold
  --wheel S:N    S wheel steps (kek_mouse_wheel; positive is away from the
                 user) on update N
  --shot N:PATH  writes frame N, counted from 0, to PATH. Without N, the last
                 frame. Without any --shot, the last frame goes to shot.png
  --profile PATH writes the profiler's frames, averaged, to PATH, - for
                 stdout (profile_report.h). Counters only in a kek built with
                 KEK_PROFILE; times from clock(), which is CPU time and, on
                 some systems, coarse

Every frame shot, and the last one either way, is reported on stdout with a
CRC-32 of its palette indices: two runs that print the same CRC drew the same
picture, which is quicker to compare than two PNGs.

    game_headless --frames 60 --hold w:0-59 --shot 0:start.png --shot end.png
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <kek.h>
#include "game.h"
#include "platform_assets_fs.h"
#include "profile_report.h"
#include "png_write.h"

#define APP_FRAME_WIDTH GAME_FRAME_WIDTH
#define APP_FRAME_HEIGHT GAME_FRAME_HEIGHT
#define APP_ASSET_BUDGET GAME_ASSET_BUDGET
#define APP_INIT_SCENE() game_init()

#define HL_MAX_HOLDS 64
#define HL_MAX_SHOTS 64
#define HL_MAX_MOUSE 64
#define HL_PATH_MAX 1024

typedef struct HL_Hold {
    uint16_t key;
    long from;
    long to; /* inclusive */
} HL_Hold;

typedef struct HL_Move {
    long dx, dy;
    long from;
    long to; /* inclusive */
} HL_Move;

typedef struct HL_Cursor {
    long x, y;
    long from;
} HL_Cursor;

typedef struct HL_Click {
    int button;
    long from;
    long to; /* inclusive */
} HL_Click;

typedef struct HL_Wheel {
    long steps;
    long frame;
} HL_Wheel;

typedef struct HL_Shot {
    long frame; /* -1: the last one */
    int is_last;
    const char* path;
} HL_Shot;

static unsigned char APP_ENGINE_MEMORY[KEK_MEMORY_SIZE(APP_FRAME_WIDTH, APP_FRAME_HEIGHT) + APP_ASSET_BUDGET];
static KEK_engine APP_ENGINE;
static FS_AssetProvider APP_ASSETS;
static FS_AssetProvider APP_STORAGE;
static HL_Hold HL_HOLDS[HL_MAX_HOLDS];
static HL_Shot HL_SHOTS[HL_MAX_SHOTS];
static HL_Move HL_MOVES[HL_MAX_MOUSE];
static HL_Cursor HL_CURSORS[HL_MAX_MOUSE];
static HL_Click HL_CLICKS[HL_MAX_MOUSE];
static HL_Wheel HL_WHEELS[HL_MAX_MOUSE];
static ProfileReport HL_PROFILE;
static char HL_ASSET_ROOT[HL_PATH_MAX];
static char HL_STORAGE_ROOT[HL_PATH_MAX];

typedef struct HL_KeyName {
    const char* name;
    uint16_t code;
} HL_KeyName;

static const HL_KeyName HL_KEY_NAMES[] = {
    {"space", KEK_SCANCODE_SPACE}, {"enter", KEK_SCANCODE_RETURN}, {"return", KEK_SCANCODE_RETURN},
    {"escape", KEK_SCANCODE_ESCAPE}, {"esc", KEK_SCANCODE_ESCAPE}, {"tab", KEK_SCANCODE_TAB},
    {"backspace", KEK_SCANCODE_BACKSPACE},
    {"up", KEK_SCANCODE_UP}, {"down", KEK_SCANCODE_DOWN},
    {"left", KEK_SCANCODE_LEFT}, {"right", KEK_SCANCODE_RIGHT},
    {"lshift", KEK_SCANCODE_LSHIFT}, {"shift", KEK_SCANCODE_LSHIFT}, {"rshift", KEK_SCANCODE_RSHIFT},
    {"lctrl", KEK_SCANCODE_LCTRL}, {"ctrl", KEK_SCANCODE_LCTRL}, {"rctrl", KEK_SCANCODE_RCTRL},
    {"lalt", KEK_SCANCODE_LALT}, {"alt", KEK_SCANCODE_LALT}, {"ralt", KEK_SCANCODE_RALT},
};

/* ASCII, without <ctype.h>: key names are ASCII, and its table lookups
   indexed by bytes from argv are what the static analyser objects to. */
static int hl_is_digit_(char c) {
    return c >= '0' && c <= '9';
}

static char hl_lower_(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int hl_equal_nocase_(const char* a, const char* b, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (hl_lower_(a[i]) != hl_lower_(b[i])) {
            return 0;
        }
    }
    return b[n] == '\0';
}

/* 0 for a name that is not a key. */
static uint16_t hl_parse_key_(const char* s, size_t n) {
    char* end;
    long v;
    char c = hl_lower_(s[0]);

    if (n == 1 && c >= 'a' && c <= 'z') {
        return (uint16_t)(KEK_SCANCODE_A + (c - 'a'));
    }
    if (n == 1 && c == '0') {
        return KEK_SCANCODE_0;
    }
    if (n == 1 && c >= '1' && c <= '9') {
        return (uint16_t)(KEK_SCANCODE_1 + (c - '1'));
    }
    if ((n == 2 || n == 3) && c == 'f' && hl_is_digit_(s[1])) {
        v = strtol(s + 1, &end, 10);
        if (end == s + n && v >= 1 && v <= 12) {
            return (uint16_t)(KEK_SCANCODE_F1 + (v - 1));
        }
    }
    for (size_t i = 0; i < sizeof HL_KEY_NAMES / sizeof HL_KEY_NAMES[0]; ++i) {
        if (hl_equal_nocase_(s, HL_KEY_NAMES[i].name, n)) {
            return HL_KEY_NAMES[i].code;
        }
    }
    if (hl_is_digit_(s[0])) {
        v = strtol(s, &end, 10);
        if (end == s + n && v > 0 && v < KEK_SCANCODE_SIZE) {
            return (uint16_t)v;
        }
    }
    return 0;
}

/* A whole non-negative number, or -1. */
static long hl_parse_count_(const char* s, const char** end_out) {
    char* end;
    long v;

    if (!hl_is_digit_(s[0])) {
        return -1;
    }
    v = strtol(s, &end, 10);
    if (v < 0) {
        return -1;
    }
    *end_out = end;
    return v;
}

static int hl_parse_hold_(const char* spec, HL_Hold* out) {
    const char* colon = strchr(spec, ':');
    size_t name_len = colon ? (size_t)(colon - spec) : strlen(spec);
    const char* p;

    out->key = hl_parse_key_(spec, name_len);
    if (!out->key) {
        return 0;
    }
    if (!colon) {
        out->from = 0;
        out->to = -1; /* to the end; fixed up once --frames is known */
        return 1;
    }
    out->from = hl_parse_count_(colon + 1, &p);
    if (out->from < 0) {
        return 0;
    }
    if (*p == '\0') {
        out->to = out->from;
        return 1;
    }
    if (*p != '-') {
        return 0;
    }
    out->to = hl_parse_count_(p + 1, &p);
    return out->to >= out->from && *p == '\0';
}

static int hl_parse_shot_(const char* spec, HL_Shot* out) {
    const char* p;
    long frame = hl_parse_count_(spec, &p);

    if (frame >= 0 && *p == ':' && p[1] != '\0') {
        out->frame = frame;
        out->is_last = 0;
        out->path = p + 1;
    } else {
        out->frame = -1;
        out->is_last = 1;
        out->path = spec;
    }
    return out->path[0] != '\0';
}

/* A whole number with an optional sign, or 0 with *end untouched. */
static int hl_parse_signed_(const char* s, long* out, const char** end_out) {
    char* end;
    const char* digits = (s[0] == '-' || s[0] == '+') ? s + 1 : s;

    if (!hl_is_digit_(digits[0])) {
        return 0;
    }
    *out = strtol(s, &end, 10);
    *end_out = end;
    return 1;
}

/* The ":A-B", ":N" or nothing after a mouse spec, as for --hold. */
static int hl_parse_range_(const char* p, long* from, long* to) {
    if (*p == '\0') {
        *from = 0;
        *to = -1; /* to the end; fixed up once --frames is known */
        return 1;
    }
    if (*p != ':') {
        return 0;
    }
    *from = hl_parse_count_(p + 1, &p);
    if (*from < 0) {
        return 0;
    }
    if (*p == '\0') {
        *to = *from;
        return 1;
    }
    if (*p != '-') {
        return 0;
    }
    *to = hl_parse_count_(p + 1, &p);
    return *to >= *from && *p == '\0';
}

/* "DX,DY" and what follows it; 0 when it is not two numbers. */
static const char* hl_parse_pair_(const char* s, long* a, long* b) {
    const char* p;

    if (!hl_parse_signed_(s, a, &p) || *p != ',') {
        return NULL;
    }
    if (!hl_parse_signed_(p + 1, b, &p)) {
        return NULL;
    }
    return p;
}

static int hl_parse_move_(const char* spec, HL_Move* out) {
    const char* p = hl_parse_pair_(spec, &out->dx, &out->dy);

    return p && hl_parse_range_(p, &out->from, &out->to);
}

static int hl_parse_cursor_(const char* spec, HL_Cursor* out) {
    const char* p = hl_parse_pair_(spec, &out->x, &out->y);
    long to;

    return p && hl_parse_range_(p, &out->from, &to) && (*p == '\0' || to == out->from);
}

static int hl_parse_click_(const char* spec, HL_Click* out) {
    static const char* const names[] = {"left", "right", "middle"};
    const char* colon = strchr(spec, ':');
    size_t n = colon ? (size_t)(colon - spec) : strlen(spec);

    out->button = -1;
    for (int i = 0; i < 3; ++i) {
        if (hl_equal_nocase_(spec, names[i], n)) {
            out->button = i;
        }
    }
    return out->button >= 0 && hl_parse_range_(colon ? colon : spec + n, &out->from, &out->to);
}

static int hl_parse_wheel_(const char* spec, HL_Wheel* out) {
    const char* p;
    long to;

    if (!hl_parse_signed_(spec, &out->steps, &p)) {
        return 0;
    }
    return *p == ':' && hl_parse_range_(p, &out->frame, &to) && to == out->frame;
}

static void hl_usage_(const char* argv0) {
    (void)fprintf(stderr,
            "usage: %s [--assets DIR] [--storage DIR] [--frames N] [--dt MS] [--scale N]\n"
            "          [--hold KEY[:FROM[-TO]]]... [--shot [FRAME:]PATH]... [--profile PATH]\n"
            "          [--mouse DX,DY[:FROM[-TO]]]... [--cursor X,Y[:FRAME]]...\n"
            "          [--click BUTTON[:FROM[-TO]]]... [--wheel STEPS:FRAME]...\n"
            "See the comment at the top of main_headless.c.\n",
            argv0);
}

/* The profiler's clock: clock(), the one C99 has. CPU time, which for a
   runner that never waits is close enough to the wall's. */
static uint32_t hl_clock_(void* context) {
    (void)context;
    return (uint32_t)clock();
}

/* --profile: 0 if written. */
static int hl_write_profile_(const char* path) {
    FILE* out = strcmp(path, "-") == 0 ? stdout : fopen(path, "w");
    int failed;

    if (!out) {
        (void)fprintf(stderr, "could not write %s\n", path);
        return 1;
    }
    profile_report_print(&HL_PROFILE, out,
                         kek_profile_enabled() ? "kek profile, timed by clock()"
                                               : "kek built without KEK_PROFILE: nothing counted");
    failed = out == stdout ? fflush(out) != 0 : fclose(out) != 0;
    if (failed) {
        (void)fprintf(stderr, "could not write %s\n", path);
    }
    return failed;
}

static void hl_palette_rgb_(const KEK_engine* e, uint8_t rgb[768]) {
    for (int i = 0; i < 256; ++i) {
        KEK_palette_item c = e->palette[i];
        /* 0..63 to 0..255, the top bits repeated into the bottom. */
        rgb[i * 3 + 0] = (uint8_t)((unsigned)c.r << 2 | (unsigned)c.r >> 4);
        rgb[i * 3 + 1] = (uint8_t)((unsigned)c.g << 2 | (unsigned)c.g >> 4);
        rgb[i * 3 + 2] = (uint8_t)((unsigned)c.b << 2 | (unsigned)c.b >> 4);
    }
}

static int hl_prepare_dir_(const char* dir, char* out, size_t cap) {
    size_t len = strlen(dir);

    if (len + 2 > cap) {
        return 0;
    }
    memcpy(out, dir, len + 1);
    if (len && out[len - 1] != '/' && out[len - 1] != '\\') {
        out[len] = '/';
        out[len + 1] = '\0';
    }
    return 1;
}

int main(int argc, char** argv) {
    KEK_engine* e = &APP_ENGINE;
    const char* assets = "./assets/";
    const char* storage = NULL;
    long frames = 1;
    float dt = 0.f;
    long scale = 1;
    int holds = 0;
    int shots = 0;
    int moves = 0;
    int cursors = 0;
    int clicks = 0;
    int wheels = 0;
    int failed = 0;
    const char* profile = NULL;
    uint8_t rgb[768];

    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        const char* value = i + 1 < argc ? argv[i + 1] : NULL;
        const char* end;

        if (!strcmp(arg, "--help") || !strcmp(arg, "-h")) {
            hl_usage_(argv[0]);
            return 0;
        }
        if (!value) {
            hl_usage_(argv[0]);
            return 2;
        }
        ++i;
        if (!strcmp(arg, "--assets")) {
            assets = value;
        } else if (!strcmp(arg, "--storage")) {
            storage = value;
        } else if (!strcmp(arg, "--frames")) {
            frames = hl_parse_count_(value, &end);
            if (frames < 1 || *end != '\0') {
                (void)fprintf(stderr, "--frames wants a number from 1: %s\n", value);
                return 2;
            }
        } else if (!strcmp(arg, "--dt")) {
            dt = strtof(value, NULL);
            if (!(dt > 0.f)) {
                (void)fprintf(stderr, "--dt wants milliseconds above 0: %s\n", value);
                return 2;
            }
        } else if (!strcmp(arg, "--scale")) {
            scale = hl_parse_count_(value, &end);
            if (scale < 1 || scale > 16 || *end != '\0') {
                (void)fprintf(stderr, "--scale wants 1..16: %s\n", value);
                return 2;
            }
        } else if (!strcmp(arg, "--hold")) {
            if (holds == HL_MAX_HOLDS || !hl_parse_hold_(value, &HL_HOLDS[holds])) {
                (void)fprintf(stderr, "bad --hold, or more than %d: %s\n", HL_MAX_HOLDS, value);
                return 2;
            }
            ++holds;
        } else if (!strcmp(arg, "--mouse")) {
            if (moves == HL_MAX_MOUSE || !hl_parse_move_(value, &HL_MOVES[moves])) {
                (void)fprintf(stderr, "bad --mouse, or more than %d: %s\n", HL_MAX_MOUSE, value);
                return 2;
            }
            ++moves;
        } else if (!strcmp(arg, "--cursor")) {
            if (cursors == HL_MAX_MOUSE || !hl_parse_cursor_(value, &HL_CURSORS[cursors])) {
                (void)fprintf(stderr, "bad --cursor, or more than %d: %s\n", HL_MAX_MOUSE, value);
                return 2;
            }
            ++cursors;
        } else if (!strcmp(arg, "--click")) {
            if (clicks == HL_MAX_MOUSE || !hl_parse_click_(value, &HL_CLICKS[clicks])) {
                (void)fprintf(stderr, "bad --click, or more than %d: %s\n", HL_MAX_MOUSE, value);
                return 2;
            }
            ++clicks;
        } else if (!strcmp(arg, "--wheel")) {
            if (wheels == HL_MAX_MOUSE || !hl_parse_wheel_(value, &HL_WHEELS[wheels])) {
                (void)fprintf(stderr, "bad --wheel, or more than %d: %s\n", HL_MAX_MOUSE, value);
                return 2;
            }
            ++wheels;
        } else if (!strcmp(arg, "--profile")) {
            profile = value;
        } else if (!strcmp(arg, "--shot")) {
            if (shots == HL_MAX_SHOTS || !hl_parse_shot_(value, &HL_SHOTS[shots])) {
                (void)fprintf(stderr, "bad --shot, or more than %d: %s\n", HL_MAX_SHOTS, value);
                return 2;
            }
            ++shots;
        } else {
            hl_usage_(argv[0]);
            return 2;
        }
    }

    if (!shots) {
        HL_SHOTS[0].frame = -1;
        HL_SHOTS[0].is_last = 1;
        HL_SHOTS[0].path = "shot.png";
        shots = 1;
    }
    for (int s = 0; s < shots; ++s) {
        if (HL_SHOTS[s].frame < 0) {
            HL_SHOTS[s].frame = frames - 1;
        } else if (HL_SHOTS[s].frame >= frames) {
            (void)fprintf(stderr, "--shot %ld is past the last frame, %ld\n", HL_SHOTS[s].frame, frames - 1);
            return 2;
        }
    }
    for (int h = 0; h < holds; ++h) {
        if (HL_HOLDS[h].to < 0) {
            HL_HOLDS[h].to = frames - 1;
        }
    }

    for (int m = 0; m < moves; ++m) {
        if (HL_MOVES[m].to < 0) {
            HL_MOVES[m].to = frames - 1;
        }
    }
    for (int c = 0; c < clicks; ++c) {
        if (HL_CLICKS[c].to < 0) {
            HL_CLICKS[c].to = frames - 1;
        }
    }

    /* The file provider glues root and path together as they are. */
    if (!hl_prepare_dir_(assets, HL_ASSET_ROOT, sizeof HL_ASSET_ROOT)) {
        (void)fprintf(stderr, "--assets is too long\n");
        return 2;
    }
    if (storage && !hl_prepare_dir_(storage, HL_STORAGE_ROOT, sizeof HL_STORAGE_ROOT)) {
        (void)fprintf(stderr, "--storage is too long\n");
        return 2;
    }

    if (!kek_init(e, &(KEK_desc){ .width = APP_FRAME_WIDTH, .height = APP_FRAME_HEIGHT },
                  APP_ENGINE_MEMORY, sizeof APP_ENGINE_MEMORY)) {
        (void)fprintf(stderr, "kek_init failed\n");
        return 1;
    }
    if (!(dt > 0.f)) {
        dt = 1000.f / (float)e->target_fps;
    }
    fs_asset_provider_init(&APP_ASSETS, HL_ASSET_ROOT);
    e->assets = &APP_ASSETS.base;
    if (storage) {
        fs_asset_provider_init(&APP_STORAGE, HL_STORAGE_ROOT);
        e->storage = &APP_STORAGE.base;
    }
    kek_set_scene(e, APP_INIT_SCENE());
    kek_profile_set_clock(e, hl_clock_, NULL, (float)CLOCKS_PER_SEC);
    profile_report_init(&HL_PROFILE);

    for (long f = 0; f < frames; ++f) {
        uint32_t crc;
        int reported = 0;

        /* Releases first, so a key held to frame f - 1 and pressed again at
           f is a fresh press. */
        for (int h = 0; h < holds; ++h) {
            if (HL_HOLDS[h].to + 1 == f) {
                kek_key_up(e, HL_HOLDS[h].key);
            }
        }
        for (int h = 0; h < holds; ++h) {
            if (HL_HOLDS[h].from == f) {
                kek_key_down(e, HL_HOLDS[h].key);
            }
        }

        /* Releases before presses here too, and the cursor before the buttons,
           so a click lands where the cursor was put on the same update. */
        for (int c = 0; c < clicks; ++c) {
            if (HL_CLICKS[c].to + 1 == f) {
                kek_mouse_button(e, HL_CLICKS[c].button, 0);
            }
        }
        for (int c = 0; c < cursors; ++c) {
            if (HL_CURSORS[c].from == f) {
                kek_mouse_position(e, (int32_t)HL_CURSORS[c].x, (int32_t)HL_CURSORS[c].y);
            }
        }
        for (int c = 0; c < clicks; ++c) {
            if (HL_CLICKS[c].from == f) {
                kek_mouse_button(e, HL_CLICKS[c].button, 1);
            }
        }
        for (int m = 0; m < moves; ++m) {
            if (HL_MOVES[m].from <= f && f <= HL_MOVES[m].to) {
                kek_mouse_motion(e, (int32_t)HL_MOVES[m].dx, (int32_t)HL_MOVES[m].dy);
            }
        }
        for (int w = 0; w < wheels; ++w) {
            if (HL_WHEELS[w].frame == f) {
                kek_mouse_wheel(e, (int32_t)HL_WHEELS[w].steps);
            }
        }

        kek_update(e, dt);
        /* That closed the frame before; the first closed nothing. */
        if (f > 0) {
            profile_report_add(&HL_PROFILE, kek_profile_frame(e));
        }
        kek_render(e);

        {
            int quit = kek_quit_requested(e);
            int last_frame = (f == frames - 1) || quit;

            crc = png_crc32(e->fb, (uint32_t)e->w * e->h);
            for (int s = 0; s < shots; ++s) {
                if (HL_SHOTS[s].frame != f && !(quit && HL_SHOTS[s].is_last)) {
                    continue;
                }
                /* The palette is read per shot: a scene may change it. */
                hl_palette_rgb_(e, rgb);
                if (png_write_indexed(HL_SHOTS[s].path, e->fb, e->w, e->h, (uint32_t)scale, rgb)) {
                    (void)printf("frame %ld crc %08lx %s\n", f, (unsigned long)crc, HL_SHOTS[s].path);
                } else {
                    (void)fprintf(stderr, "frame %ld: could not write %s\n", f, HL_SHOTS[s].path);
                    failed = 1;
                }
                reported = 1;
            }
            if (last_frame && !reported) {
                (void)printf("frame %ld crc %08lx\n", f, (unsigned long)crc);
            }
            if (quit) {
                break;
            }
        }
    }
    kek_profile_next_frame(e);
    profile_report_add(&HL_PROFILE, kek_profile_frame(e));

    if (profile && hl_write_profile_(profile)) {
        failed = 1;
    }
    kek_set_scene(e, NULL);
    return failed;
}
