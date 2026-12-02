/*
The game's SDL3 platform layer, copied from kek's demo and the game's own now.
Built as a native executable and, under Emscripten, as a browser page; SDL's
main callbacks are what make both work from one loop — a browser cannot be
blocked in a while(1), so SDL_AppIterate hands control back after every frame
and Emscripten drives it from requestAnimationFrame.

The frame, the memory and the first scene come from src/game.h, the same as
for main_headless.c.
*/
#define SDL_MAIN_USE_CALLBACKS 1

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __EMSCRIPTEN__
#include <emscripten/html5.h>
#endif
#include "platform_assets_fs.h"
#include <kek.h>
#include <kek_audio.h>
#include <kek_mouse.h>
#include "game.h"

/* 256 colours, one byte per pixel, which is what the engine's frame is. The
   window is an exact 4x of it. */
#define APP_FRAME_WIDTH GAME_FRAME_WIDTH
#define APP_FRAME_HEIGHT GAME_FRAME_HEIGHT
#define APP_WINDOW_WIDTH (APP_FRAME_WIDTH * 4)
#define APP_WINDOW_HEIGHT (APP_FRAME_HEIGHT * 4)

/* Scenes keep the KEK_engine* they are handed, so the engine has to outlive the
   callback that created it — hence the app state instead of locals in main().
   It is static for the same reason the engine's memory is: no allocations. */
typedef struct App {
    SDL_Window* window;
    SDL_Renderer* renderer;
    SDL_Texture* texture;
    FS_AssetProvider assets;
    FS_AssetProvider storage;
    KEK_engine engine;
    KEK_Audio audio;
    SDL_AudioStream* audio_stream;
    KEK_AudioSettings audio_spec;
    uint32_t audio_settings_version;
    int audio_ready;
    int audio_unlocked;
    uint8_t audio_mix_buf[4096 * 4];
    uint32_t palette[256]; /* the engine's 18-bit palette, widened to RGBX8888 */
    uint32_t palette_version;
    uint64_t next_frame_ticks;
    uint64_t last_update_ticks;
    /* What the game last asked of the mouse (kek_mouse_captured), to act only
       when it changes, and the fractions of motion and wheel that did not
       make a whole unit yet: SDL reports floats, the engine counts integers. */
    int mouse_wanted;
    float mouse_rem_x, mouse_rem_y, wheel_rem;
} App;

static App APP;
/* The engine's frame and tables, and on top of them the arena every model and
   texture comes from. */
#define APP_ASSET_BUDGET GAME_ASSET_BUDGET
static unsigned char APP_ENGINE_MEMORY[KEK_MEMORY_SIZE(APP_FRAME_WIDTH, APP_FRAME_HEIGHT) + APP_ASSET_BUDGET];

/* The profiler's clock: the performance counter, of which only differences
   are taken, so its low 32 bits will do. */
static uint32_t app_profile_clock(void* context) {
    (void)context;
    return (uint32_t)SDL_GetPerformanceCounter();
}

static void app_build_palette(App* app) {
    for (int i = 0; i < 256; ++i) {
        KEK_palette_item c = app->engine.palette[i];
        uint8_t r = c.r << 2 | c.r >> 4;
        uint8_t g = c.g << 2 | c.g >> 4;
        uint8_t b = c.b << 2 | c.b >> 4;
        app->palette[i] = (uint32_t)r << 24 | (uint32_t)g << 16 | (uint32_t)b << 8 | 0xFF;
    }
}

static void app_audio_sync(App* app) {
    KEK_AudioSettings s = kek_get_audio_settings(&app->engine);
    uint32_t ver = kek_audio_settings_version(&app->engine);
    int format_changed;

    if (ver == app->audio_settings_version) {
        return;
    }
    format_changed = !app->audio_stream
        || s.enabled != app->audio_spec.enabled
        || s.sample_rate != app->audio_spec.sample_rate
        || s.channels != app->audio_spec.channels
        || s.bits != app->audio_spec.bits;

    app->audio_settings_version = ver;
    app->audio_spec = s;

    if (!format_changed) {
        return;
    }
    if (app->audio_stream) {
        SDL_DestroyAudioStream(app->audio_stream);
        app->audio_stream = NULL;
    }
    if (app->audio_ready && s.enabled) {
        SDL_AudioSpec spec;
        SDL_zero(spec);
        spec.format = (s.bits == 8u) ? SDL_AUDIO_U8 : SDL_AUDIO_S16;
        spec.channels = (int)s.channels;
        spec.freq = (int)s.sample_rate;
        app->audio_stream = SDL_OpenAudioDeviceStream(
            SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        if (app->audio_stream) {
            app->audio_unlocked = 0;
            (void)SDL_ResumeAudioStreamDevice(app->audio_stream);
        }
    }
}

static void app_audio_pump(App* app) {
    int frame_bytes;
    int target_bytes;
    int queued;

    app_audio_sync(app);
    if (!app->audio_stream || !app->audio_spec.enabled) {
        kek_audio_stop_all(&app->audio);
        return;
    }
    frame_bytes = (int)app->audio_spec.channels * (app->audio_spec.bits == 8u ? 1 : 2);
    if (frame_bytes <= 0) {
        return;
    }
    /* Keep ~100 ms (~3 frames at 30 fps) queued ahead of the playback device. */
    target_bytes = ((int)app->audio_spec.sample_rate / 10) * frame_bytes;
    if (target_bytes > (int)sizeof(app->audio_mix_buf)) {
        target_bytes = (int)sizeof(app->audio_mix_buf);
    }
    queued = SDL_GetAudioStreamQueued(app->audio_stream);
    if (queued >= 0 && queued < target_bytes) {
        int needed = target_bytes - queued;
        uint32_t frames = (uint32_t)(needed / frame_bytes);
        if (frames > 0u) {
            kek_audio_mix(&app->audio, app->audio_mix_buf, frames);
            (void)SDL_PutAudioStreamData(app->audio_stream, app->audio_mix_buf,
                                         (int)(frames * (uint32_t)frame_bytes));
        }
    }
}

static void app_present(App* app) {
    const KEK_engine* e = &app->engine;
    uint32_t pv = kek_palette_version(e);
    void* pixels;
    int pitch;

    /* Rebuild the 256-entry RGBX8888 lookup only when the engine's palette
       version changes. Expanding it straight into the locked texture keeps the
       copy row-wise, which is what the pitch is for. */
    if (pv != app->palette_version) {
        app_build_palette(app);
        app->palette_version = pv;
    }
    if (SDL_LockTexture(app->texture, NULL, &pixels, &pitch)) {
        for (uint16_t y = 0; y < e->h; ++y) {
            const uint8_t* src = e->fb + (size_t)y * e->w;
            uint32_t* dst = (uint32_t*)((uint8_t*)pixels + (size_t)y * (size_t)pitch);
            for (uint16_t x = 0; x < e->w; ++x) {
                dst[x] = app->palette[src[x]];
            }
        }
        SDL_UnlockTexture(app->texture);
    }

    SDL_RenderClear(app->renderer);
    SDL_RenderTexture(app->renderer, app->texture, NULL, NULL);
    SDL_RenderPresent(app->renderer);
}

/* A window position as a frame pixel, through the logical presentation that
   scales and letterboxes the frame. The engine clamps what falls outside it. */
static void app_mouse_position_(App* app, float window_x, float window_y) {
    float x = 0.f, y = 0.f;

    SDL_RenderCoordinatesFromWindow(app->renderer, window_x, window_y, &x, &y);
    kek_mouse_position(&app->engine, (int32_t)floorf(x), (int32_t)floorf(y));
}

/* Relative mode is how a desktop captures the mouse and, under Emscripten,
   pointer lock: motion without limit, cursor confined and still. */
static void app_mouse_capture_(App* app, int on) {
    (void)SDL_SetWindowRelativeMouseMode(app->window, on != 0);
    if (!on) {
        /* Where the cursor came back to, so the menu's own starts there. */
        float x = 0.f, y = 0.f;

        (void)SDL_GetMouseState(&x, &y);
        app_mouse_position_(app, x, y);
    }
    app->mouse_rem_x = app->mouse_rem_y = 0.f;
}

/* After each update the platform obeys what the game asked: capture while it
   plays, a free cursor in its menu. A browser grants pointer lock only to a
   user gesture, so a request made here, with no click behind it, may be
   refused; app_mouse_click_ asks again on the next one. */
static void app_mouse_sync_(App* app) {
    int want = kek_mouse_captured(&app->engine);

    if (want != app->mouse_wanted) {
        app->mouse_wanted = want;
        app_mouse_capture_(app, want);
    }
}

/* A click while the game wants the mouse and the platform does not have it:
   focus was lost, or the browser dropped the lock (Escape), or it never
   granted it. Returns 1 when the click was spent getting it back, so that it
   does not also strike. The browser may leave SDL's flag on after the lock
   went, hence the toggle there. */
static int app_mouse_click_(App* app) {
    if (!app->mouse_wanted) {
        return 0;
    }
#ifdef __EMSCRIPTEN__
    {
        /* The browser's own word on the lock, not SDL's flag: toggling on
           every click would drop and retake the lock on each strike. */
        EmscriptenPointerlockChangeEvent st;

        if (emscripten_get_pointerlock_status(&st) == EMSCRIPTEN_RESULT_SUCCESS && st.isActive) {
            return 0;
        }
    }
    app_mouse_capture_(app, 0);
    app_mouse_capture_(app, 1);
    return 1;
#else
    if (SDL_GetWindowRelativeMouseMode(app->window)) {
        return 0;
    }
    app_mouse_capture_(app, 1);
    return 1;
#endif
}

/* SDL reports mouse buttons by its own numbers. */
static int app_mouse_button_(uint8_t sdl_button) {
    switch (sdl_button) {
        case SDL_BUTTON_LEFT: return KEK_MOUSE_LEFT;
        case SDL_BUTTON_RIGHT: return KEK_MOUSE_RIGHT;
        case SDL_BUTTON_MIDDLE: return KEK_MOUSE_MIDDLE;
        default: return -1;
    }
}

SDL_AppResult SDL_AppInit(void** appstate, int argc, char* argv[]) {
    App* app = &APP;
#ifdef __EMSCRIPTEN__
    /* The canvas is sized by the page's CSS, and SDL only follows it — picking
       up the layout and device pixel ratio — for a resizable window. */
    SDL_WindowFlags window_flags = SDL_WINDOW_RESIZABLE;
#else
    SDL_WindowFlags window_flags = 0;
#endif

    (void)argc;
    (void)argv;
    *appstate = app;

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    /* Audio is optional: headless/CI environments without an output device
       must still start cleanly. */
    app->audio_ready = SDL_InitSubSystem(SDL_INIT_AUDIO) ? 1 : 0;

    if (!kek_init(&app->engine, &(KEK_desc){ .width = APP_FRAME_WIDTH, .height = APP_FRAME_HEIGHT },
                  APP_ENGINE_MEMORY, sizeof(APP_ENGINE_MEMORY))) {
        SDL_Log("kek_init failed");
        return SDL_APP_FAILURE;
    }
    kek_audio_init(&app->audio, NULL);
    kek_audio_attach(&app->engine, &app->audio);
    app->audio_settings_version = 0u;

    fs_asset_provider_init(&app->assets, "./assets/");
    app->engine.assets = &app->assets.base;
    fs_asset_provider_init(&app->storage, "./");
    app->engine.storage = &app->storage.base;
    kek_set_scene(&app->engine, game_init());
    app_audio_sync(app);

    if (!SDL_CreateWindowAndRenderer(GAME_TITLE, APP_WINDOW_WIDTH, APP_WINDOW_HEIGHT, window_flags,
                                     &app->window, &app->renderer)) {
        SDL_Log("SDL_CreateWindowAndRenderer failed: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }

    app->texture = SDL_CreateTexture(app->renderer, SDL_PIXELFORMAT_RGBX8888,
                                     SDL_TEXTUREACCESS_STREAMING,
                                     app->engine.w, app->engine.h);
    if (!app->texture) {
        SDL_Log("SDL_CreateTexture failed: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    SDL_SetTextureScaleMode(app->texture, SDL_SCALEMODE_NEAREST);
    /* Presenting at framebuffer resolution lets SDL pick the integer upscale and
       letterbox the remainder, whatever the window or canvas ends up being. At
       the default 1280x800 that is an exact 4x, as before. */
    SDL_SetRenderLogicalPresentation(app->renderer, app->engine.w, app->engine.h,
                                     SDL_LOGICAL_PRESENTATION_INTEGER_SCALE);

    /* The game draws its own cursor where it wants one (its menu). */
    (void)SDL_HideCursor();
    app->mouse_wanted = 0;

    app->next_frame_ticks = SDL_GetTicks();
    app->last_update_ticks = app->next_frame_ticks;
    /* Does nothing unless kek was built with KEK_PROFILE (kek_profile.h). */
    kek_profile_set_clock(&app->engine, app_profile_clock, NULL, (float)SDL_GetPerformanceFrequency());
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void* appstate) {
    App* app = (App*)appstate;
    uint64_t ticks = SDL_GetTicks();
    float dt;

    /* The gate is pacing, not the clock. It aims at target_fps; how long the
       frame took is measured below and handed to kek_update(), so overshooting
       the gate slows the frame rate rather than the simulation. */
    if (ticks < app->next_frame_ticks) {
#ifndef __EMSCRIPTEN__
        /* Sleep out the whole remainder instead of waking every millisecond to
           re-read the clock; the browser paces the callback for us. */
        SDL_Delay((uint32_t)(app->next_frame_ticks - ticks));
#endif
        return SDL_APP_CONTINUE;
    }
    app->next_frame_ticks = ticks + 1000 / app->engine.target_fps;

    dt = (float)(ticks - app->last_update_ticks);
    app->last_update_ticks = ticks;

    kek_update(&app->engine, dt);
    if (kek_quit_requested(&app->engine)) {
        return SDL_APP_SUCCESS;
    }
    app_mouse_sync_(app);
    app_audio_pump(app);
    kek_render(&app->engine);
    kek_profile_begin(&app->engine, KEK_PROFILE_PRESENT);
    app_present(app);
    kek_profile_end(&app->engine, KEK_PROFILE_PRESENT);

    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event) {
    App* app = (App*)appstate;

    switch (event->type) {
        case SDL_EVENT_QUIT:
        return SDL_APP_SUCCESS;

        case SDL_EVENT_KEY_DOWN:
        if (app->audio_stream && !app->audio_unlocked) {
            (void)SDL_ResumeAudioStreamDevice(app->audio_stream);
            app->audio_unlocked = 1;
        }
        kek_key_down(&app->engine, event->key.scancode);
        break;

        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (app->audio_stream && !app->audio_unlocked) {
            (void)SDL_ResumeAudioStreamDevice(app->audio_stream);
            app->audio_unlocked = 1;
        }
        if (!app_mouse_click_(app)) {
            kek_mouse_button(&app->engine, app_mouse_button_(event->button.button), 1);
        }
        break;

        case SDL_EVENT_MOUSE_BUTTON_UP:
        kek_mouse_button(&app->engine, app_mouse_button_(event->button.button), 0);
        break;

        case SDL_EVENT_MOUSE_MOTION:
        if (SDL_GetWindowRelativeMouseMode(app->window)) {
            /* Captured: motion only, as the engine's own cursor stays put.
               Motion made while free is not fed, or the first frame after a
               menu would turn the view by wherever the cursor wandered. */
            float sx = app->mouse_rem_x + event->motion.xrel;
            float sy = app->mouse_rem_y + event->motion.yrel;
            int32_t wx = (int32_t)sx;
            int32_t wy = (int32_t)sy;

            app->mouse_rem_x = sx - (float)wx;
            app->mouse_rem_y = sy - (float)wy;
            kek_mouse_motion(&app->engine, wx, wy);
        } else {
            app_mouse_position_(app, event->motion.x, event->motion.y);
        }
        break;

        case SDL_EVENT_MOUSE_WHEEL: {
            float sum = app->wheel_rem + event->wheel.y;
            int32_t steps = (int32_t)sum;

            app->wheel_rem = sum - (float)steps;
            kek_mouse_wheel(&app->engine, steps);
            break;
        }

        case SDL_EVENT_KEY_UP:
        kek_key_up(&app->engine, event->key.scancode);
        break;
    }

    return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void* appstate, SDL_AppResult result) {
    App* app = (App*)appstate;

    (void)result;
    if (app) {
        if (app->audio_stream) {
            SDL_DestroyAudioStream(app->audio_stream);
            app->audio_stream = NULL;
        }
        kek_audio_attach(&app->engine, NULL);
        if (app->texture) {
            SDL_DestroyTexture(app->texture);
            app->texture = NULL;
        }
    }
    SDL_Quit();
}
