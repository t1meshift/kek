#include "platform_dos_mouse.h"

#include <dpmi.h>
#include <stdint.h>
#include <string.h>

/* Mickeys to the engine's raw units. A mickey is nominally 1/200 inch and
   the desktop's raw counts are 1/400 to 1/800 inch, so two mickeys is about
   one desktop unit's worth of desk, and the template's mouse look (a base
   0.0025 radians a unit) turns about as far for the same hand movement as on
   SDL at Mouse Speed 1. A guess to tune on real hardware: the menu's Mouse
   Speed is the player's way of correcting it. */
#define DOS_MOUSE_MICKEY_SCALE 2

#define DOS_MOUSE_INT 0x33
/* CuteMouse's wheel API answers function 11h with 'WM' in AX. */
#define DOS_MOUSE_WHEEL_SIGNATURE 0x574D

typedef struct DosMouse {
    int present;
    int wheel;
    int was_captured;
} DosMouse;

static DosMouse DOS_MOUSE;

static void dos_mouse_call_(__dpmi_regs* regs, unsigned ax) {
    memset(regs, 0, sizeof(*regs));
    regs->x.ax = (unsigned short)ax;
}

int dos_mouse_install(KEK_engine* engine) {
    __dpmi_regs regs;

    DOS_MOUSE.present = 0;
    DOS_MOUSE.wheel = 0;
    DOS_MOUSE.was_captured = 0;

    dos_mouse_call_(&regs, 0x0000);
    __dpmi_int(DOS_MOUSE_INT, &regs);
    /* AX is 0xFFFF with a driver; 0, or an unchanged 0, without. */
    if (regs.x.ax != 0xFFFFu) {
        kek_mouse_set_present(engine, 0);
        return 0;
    }
    DOS_MOUSE.present = 1;

    dos_mouse_call_(&regs, 0x0007); /* horizontal range */
    regs.x.cx = 0;
    regs.x.dx = (unsigned short)(engine->w - 1);
    __dpmi_int(DOS_MOUSE_INT, &regs);
    dos_mouse_call_(&regs, 0x0008); /* vertical range */
    regs.x.cx = 0;
    regs.x.dx = (unsigned short)(engine->h - 1);
    __dpmi_int(DOS_MOUSE_INT, &regs);
    dos_mouse_call_(&regs, 0x000F); /* mickeys to 8 pixels: 2 to the pixel */
    regs.x.cx = 16;
    regs.x.dx = 16;
    __dpmi_int(DOS_MOUSE_INT, &regs);

    dos_mouse_call_(&regs, 0x0011);
    __dpmi_int(DOS_MOUSE_INT, &regs);
    DOS_MOUSE.wheel = regs.x.ax == DOS_MOUSE_WHEEL_SIGNATURE && (regs.x.bx & 1u);

    /* The counters hold whatever moved before the game started. */
    dos_mouse_call_(&regs, 0x000B);
    __dpmi_int(DOS_MOUSE_INT, &regs);
    return 1;
}

void dos_mouse_pump(KEK_engine* engine) {
    __dpmi_regs regs;
    int captured;
    int buttons;
    int x, y;

    if (!DOS_MOUSE.present) {
        return;
    }
    captured = kek_mouse_captured(engine);

    dos_mouse_call_(&regs, 0x0003);
    __dpmi_int(DOS_MOUSE_INT, &regs);
    buttons = (int)regs.x.bx;
    x = (int)(int16_t)regs.x.cx;
    y = (int)(int16_t)regs.x.dx;
    kek_mouse_button(engine, KEK_MOUSE_LEFT, (buttons & 1) != 0);
    kek_mouse_button(engine, KEK_MOUSE_RIGHT, (buttons & 2) != 0);
    kek_mouse_button(engine, KEK_MOUSE_MIDDLE, (buttons & 4) != 0);
    if (DOS_MOUSE.wheel) {
        kek_mouse_wheel(engine, -(int32_t)(int8_t)regs.h.bh);
    }

    dos_mouse_call_(&regs, 0x000B); /* always read, so the counters start over */
    __dpmi_int(DOS_MOUSE_INT, &regs);
    if (captured) {
        /* Motion is what counts now; the driver's cursor wanders unseen. The
           first poll after the game took the mouse holds what moved while it
           was a menu cursor, and is dropped. */
        if (DOS_MOUSE.was_captured) {
            kek_mouse_motion(engine, (int32_t)(int16_t)regs.x.cx * DOS_MOUSE_MICKEY_SCALE,
                             (int32_t)(int16_t)regs.x.dx * DOS_MOUSE_MICKEY_SCALE);
        }
    } else if (DOS_MOUSE.was_captured) {
        /* The cursor the player sees is the engine's, where it was left. */
        dos_mouse_call_(&regs, 0x0004);
        regs.x.cx = (unsigned short)kek_mouse_x(engine);
        regs.x.dx = (unsigned short)kek_mouse_y(engine);
        __dpmi_int(DOS_MOUSE_INT, &regs);
    } else {
        kek_mouse_position(engine, x, y);
    }
    DOS_MOUSE.was_captured = captured;
}

void dos_mouse_remove(void) {
    __dpmi_regs regs;

    if (!DOS_MOUSE.present) {
        return;
    }
    dos_mouse_call_(&regs, 0x0000);
    __dpmi_int(DOS_MOUSE_INT, &regs);
    DOS_MOUSE.present = 0;
}
