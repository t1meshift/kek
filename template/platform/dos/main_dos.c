/* The game's DOS platform layer: VGA mode 13h through DJGPP, on real or
   emulated 486/Pentium hardware. A copy of kek's demo/platform/dos/main_dos.c
   that takes its frame, memory and first scene from game.h, as main_sdl.c
   does; platform_dos_keyboard.* are identical copies of the demo's.

   Mode 13h is exactly the engine's frame: 320x200, one byte a pixel, indexed
   into a 256-colour palette in the VGA DAC's own 0-63 range. Presenting is a
   straight memcpy to 0xA0000 through DJGPP's near-pointer window. The palette
   goes to ports 0x3C8/0x3C9 only when kek_palette_version changes, avoiding
   768 port writes per unchanged frame. */
#include <crt0.h>
#include <dos.h>
#include <dpmi.h>
#include <go32.h>
#include <pc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/nearptr.h>
#include <time.h>

#include "../platform_assets_fs.h"
#include "../profile_report.h"
#include "platform_dos_clock.h"
#include "platform_dos_keyboard.h"
#include <game.h>
#include <kek.h>

/* Every page of the program present from the start: crt0 locks its first
   block, and each one sbrk adds (the stack, the heap), before main.
   Without it 86Box (6.0, 486 and Pentium alike) can return from an INT with
   the stack moved. CWSDPMI's INT 31h gate is ring 3, so the CPU pushes the
   12-byte frame onto our own stack, and CWSDPMI maps a page only when it is
   first touched. When the frame straddles into such a page, the push that
   faults is retried, but 86Box keeps ESP where the pushes before it left
   it, so the call returns with ESP 4 or 8 bytes low and the caller pops
   the wrong words. A real CPU undoes them. Whether an INT lands on such a
   boundary is the binary's layout: libc's first __dpmi_int, before main,
   faulted in every build whose stack top was 0xF0 into a page. Locking
   costs pages that 16 MB has, and interrupt handlers want them locked. */
int _crt0_startup_flags = _CRT0_FLAG_LOCK_MEMORY;

#define APP_FRAME_WIDTH GAME_FRAME_WIDTH
#define APP_FRAME_HEIGHT GAME_FRAME_HEIGHT
#define VGA_MODE_13H 0x13
#define VGA_MODE_TEXT_80X25 0x03

typedef struct App {
    FS_AssetProvider assets;
    FS_AssetProvider storage;
    KEK_engine engine;
    uint32_t palette_version;
    uint8_t* vga_fb; /* 0xA0000, through the near-pointer window */
    int graphics_mode_set;
    int keyboard_installed;
    int nearptr_enabled;
    /* The profiler (kek_profile.h), when kek has it: every frame averaged
       into PROFILE.TXT at exit, for reading after a run on a machine with
       no way to look at the overlay closely. 8.3, for DOS. */
    int profiling;
    DosClock clock;
    ProfileReport profile;
} App;

static App APP;
#define APP_PROFILE_FILE "PROFILE.TXT"
#define APP_ASSET_BUDGET GAME_ASSET_BUDGET
static unsigned char APP_ENGINE_MEMORY[KEK_MEMORY_SIZE(APP_FRAME_WIDTH, APP_FRAME_HEIGHT) + APP_ASSET_BUDGET];

static void app_set_video_mode_(uint8_t mode) {
    __dpmi_regs regs;

    memset(&regs, 0, sizeof(regs));
    regs.h.ah = 0x00;
    regs.h.al = mode;
    __dpmi_int(0x10, &regs);
}

static void app_push_palette_(App* app) {
    uint32_t pv = kek_palette_version(&app->engine);
    int i;

    if (pv == app->palette_version) {
        return;
    }
    app->palette_version = pv;

    outportb(0x3C8, 0);
    for (i = 0; i < 256; ++i) {
        const KEK_palette_item* c = &app->engine.palette[i];
        outportb(0x3C9, c->r);
        outportb(0x3C9, c->g);
        outportb(0x3C9, c->b);
    }
}

static void app_present_(App* app) {
    const KEK_engine* e = &app->engine;
    /* fb is already packed 320x200 bytes, and mode 13h's plane is that
       exact layout: no per-row pitch to account for. */
    memcpy(app->vga_fb, e->fb, (size_t)e->w * e->h);
}

/* Each frame but the first, which kek_update closes before anything ran. */
static void app_profile_frame_(App* app, long frame) {
    if (app->profiling && frame > 0) {
        profile_report_add(&app->profile, kek_profile_frame(&app->engine));
    }
}

static void app_profile_write_(App* app) {
    char note[96];
    FILE* out;

    if (!app->profiling) {
        return;
    }
    out = fopen(APP_PROFILE_FILE, "w");
    if (!out) {
        return;
    }
    dos_clock_describe(&app->clock, note, sizeof note);
    profile_report_print(&app->profile, out, note);
    (void)fclose(out);
}

/* Runs however main() fails or ends: text mode and INT 09h are DOS-wide
   state, not this process's, so leaving either behind is a hung keyboard or
   a garbled screen for whatever runs next. */
static void app_shutdown_(void) {
    if (APP.keyboard_installed) {
        dos_keyboard_remove();
        APP.keyboard_installed = 0;
    }
    if (APP.nearptr_enabled) {
        __djgpp_nearptr_disable();
        APP.nearptr_enabled = 0;
    }
    if (APP.graphics_mode_set) {
        app_set_video_mode_(VGA_MODE_TEXT_80X25);
        APP.graphics_mode_set = 0;
    }
}

int main(void) {
    App* app = &APP;
    uclock_t next_frame_ticks;
    uclock_t last_update_ticks;
    long frame = 0;

    if (!kek_init(&app->engine, &(KEK_desc){ .width = APP_FRAME_WIDTH, .height = APP_FRAME_HEIGHT },
                  APP_ENGINE_MEMORY, sizeof(APP_ENGINE_MEMORY))) {
        return 1;
    }
    fs_asset_provider_init(&app->assets, "./assets/");
    app->engine.assets = &app->assets.base;
    fs_asset_provider_init(&app->storage, "./");
    app->engine.storage = &app->storage.base;
    kek_set_scene(&app->engine, game_init());

    atexit(app_shutdown_);

    if (!__djgpp_nearptr_enable()) {
        return 1;
    }
    app->nearptr_enabled = 1;
    app->vga_fb = (uint8_t*)(0xA0000 + __djgpp_conventional_base);

    app_set_video_mode_(VGA_MODE_13H);
    app->graphics_mode_set = 1;

    if (!dos_keyboard_install()) {
        return 1;
    }
    app->keyboard_installed = 1;

    profile_report_init(&app->profile);
    app->profiling = dos_clock_install(&app->engine, &app->clock);

    next_frame_ticks = uclock();
    last_update_ticks = next_frame_ticks;
    for (;;) {
        uclock_t ticks = uclock();
        float dt;

        if (ticks < next_frame_ticks) {
            continue; /* DOS is single-tasking: spin rather than sleep */
        }
        next_frame_ticks = ticks + UCLOCKS_PER_SEC / app->engine.target_fps;

        dt = (float)(ticks - last_update_ticks) * 1000.f / (float)UCLOCKS_PER_SEC;
        last_update_ticks = ticks;

        dos_keyboard_pump(&app->engine);
        kek_update(&app->engine, dt);
        if (kek_quit_requested(&app->engine)) {
            /* Keep owning IRQ1 until Escape is released, so an Escape repeat
               cannot land in the DOS prompt as the original handler returns. */
            dos_keyboard_wait_for_escape_release();
            break;
        }
        app_profile_frame_(app, frame++);
        kek_render(&app->engine);
        kek_profile_begin(&app->engine, KEK_PROFILE_PRESENT);
        app_push_palette_(app);
        app_present_(app);
        kek_profile_end(&app->engine, KEK_PROFILE_PRESENT);
    }

    app_profile_write_(app);
    return 0;
}
