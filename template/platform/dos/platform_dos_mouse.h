#ifndef PLATFORM_DOS_MOUSE_H
#define PLATFORM_DOS_MOUSE_H

#include <kek.h>

/* The mouse through the DOS mouse driver's INT 33h interface, polled: no
   callback handler, nothing in interrupt context, nothing to lock in memory.
   Once a frame dos_mouse_pump() asks the driver what happened and turns it
   into kek_mouse_*() calls, the way SDL_AppEvent does in main_sdl.c.

   dos_mouse_install() resets the driver (function 00h). With no driver it
   tells the engine so (kek_mouse_set_present(e, 0)), returns 0, and every
   other call does nothing: the game runs without a mouse. Otherwise it
   returns 1 and
     - sets the cursor's range to the frame, 0..319 by 0..199 (07h, 08h):
       mode 13h's default horizontal range is 0..639, which the driver
       reports as if the screen were twice as wide, so the position is not
       a frame pixel until it is narrowed. The ratio is two mickeys per
       pixel on both axes (0Fh; the defaults, 8 and 16 per 8 pixels, would
       make the cursor twice as slow downwards), so the menu's cursor crosses
       the screen in 640 mickeys;
     - asks whether the driver has a wheel (CuteMouse's function 11h).
   The driver's own cursor is never shown (function 01h is not called).

   dos_mouse_pump() once a frame before kek_update():
     - position: 03h, passed on as the absolute cursor while the game does not
       hold the mouse captured; when the game lets go, the driver's cursor is
       put back where the engine's is (04h), so the menu's cursor does not
       jump;
     - motion: 0Bh, the mickeys since the last call, times
       DOS_MOUSE_MICKEY_SCALE, as the relative motion while captured; read and
       dropped otherwise, so a look never starts with the menu's travel;
     - buttons: left, right and middle from 03h;
     - wheel: BH of 03h on a driver that said it has one, positive towards the
       user on CuteMouse, so it is negated for the engine.

   dos_mouse_remove() resets the driver once more (00h), which hides and
   centres its cursor and restores its defaults for whatever runs next. Call it
   before returning to DOS. */
int dos_mouse_install(KEK_engine* engine);
void dos_mouse_pump(KEK_engine* engine);
void dos_mouse_remove(void);

#endif // PLATFORM_DOS_MOUSE_H
