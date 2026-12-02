#ifndef KEK_MOUSE_H
#define KEK_MOUSE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#ifndef KEK_ENGINE_DEFINED
#define KEK_ENGINE_DEFINED
typedef struct KEK_engine KEK_engine;
#endif

typedef enum KEK_MouseButton {
    KEK_MOUSE_LEFT = 0,
    KEK_MOUSE_RIGHT = 1,
    KEK_MOUSE_MIDDLE = 2,
    KEK_MOUSE_BUTTONS = 3
} KEK_MouseButton;

/* Lives inside KEK_engine by value, beside the keyboard: a few bytes, and two
   engines do not share a mouse. Read it through the functions below; the
   contract for when motion and edges appear and disappear is written there.
   Buttons are one bit each in the three masks. */
typedef struct KEK_MouseState {
    int32_t dx, dy;  /* motion since the last update, raw device units */
    int32_t x, y;    /* cursor, in frame pixels */
    int32_t wheel;   /* steps since the last update, positive away from the user */
    uint8_t held;
    uint8_t pressed;
    uint8_t released;
    uint8_t captured; /* what the game asked for; the platform obeys */
    uint8_t present;  /* 0 when the platform knows there is no mouse at all */
} KEK_MouseState;

/* ---- Platform side ---- */

/* Relative motion in raw device units (SDL's xrel/yrel, DOS mickeys), added to
   what is pending until the next kek_update(). x grows to the right and y
   downward, as on the screen. */
void kek_mouse_motion(KEK_engine* e, int32_t dx, int32_t dy);

/* The absolute cursor, already mapped into frame pixels (0..w-1, 0..h-1) by
   the platform, which owns the window and any letterbox. Clamped here too.
   A platform does not call this while the mouse is captured: the position
   then stays where it was. */
void kek_mouse_position(KEK_engine* e, int32_t x, int32_t y);

/* A button going down or up. Only a transition is an edge, as with keys.
   Unknown buttons are ignored. */
void kek_mouse_button(KEK_engine* e, int button, int down);

/* Wheel steps, positive away from the user; summed until the next update. */
void kek_mouse_wheel(KEK_engine* e, int32_t steps);

/* 0 when there is no mouse to be had (DOS without a driver). Mice are present
   by default, so a platform only has to say so when it knows better. */
void kek_mouse_set_present(KEK_engine* e, int present);

/* ---- Game side ---- */

/* Motion accumulated for this update, raw device units, then reset by
   kek_update() right after the scene's update, like the edges: each unit of
   motion is seen by exactly one update. Either pointer may be NULL. */
void kek_mouse_delta(const KEK_engine* e, int32_t* dx, int32_t* dy);

/* The cursor in frame pixels, as last reported. */
int32_t kek_mouse_x(const KEK_engine* e);
int32_t kek_mouse_y(const KEK_engine* e);

/* Buttons follow the keyboard's rules exactly (kek.h, "Keyboard state"):
   held is the state as of the last event; pressed and released are edges
   from every event since the previous kek_update(), cleared right after the
   scene's update; a tap inside one frame is pressed and released in the same
   update without ever being held; a scene switch leaves the new scene with no
   pending edges. */
int kek_mouse_held(const KEK_engine* e, int button);
int kek_mouse_pressed(const KEK_engine* e, int button);
int kek_mouse_released(const KEK_engine* e, int button);

/* Wheel steps for this update, reset like the delta. */
int32_t kek_mouse_wheel_delta(const KEK_engine* e);

int kek_mouse_present(const KEK_engine* e);

/* Capture: the game asks for the mouse to drive the view (relative motion,
   cursor hidden and confined) or to be a cursor again, and the platform
   obeys by polling kek_mouse_captured() once a frame (SDL relative mode,
   browser pointer lock). The engine only keeps the flag; it does not know
   whether the platform managed. */
void kek_mouse_set_captured(KEK_engine* e, int captured);
int kek_mouse_captured(const KEK_engine* e);

#ifdef __cplusplus
}
#endif

#endif // KEK_MOUSE_H
