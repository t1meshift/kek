#include <math.h>
#include <kek_3d.h>
#include <kek_keyboard.h>
#include <kek_mouse.h>
#include <kek_settings.h>
#include "player.h"

#define GAME_PLAYER_HALF_WIDTH 0.3f
#define GAME_PLAYER_HEIGHT 1.6f
#define GAME_PLAYER_EYE 1.45f      /* above the feet */
#define GAME_PLAYER_STEP 0.35f     /* climbs stairs and kerbs up to this */
#define GAME_PLAYER_WALK 4.f       /* units a second */
#define GAME_PLAYER_RUN 7.f
#define GAME_PLAYER_GRAVITY 20.f   /* units a second, a second */
#define GAME_PLAYER_JUMP 6.5f      /* takeoff speed: v^2 / 2g = 1.05 high */
#define GAME_PLAYER_TURN 2.f       /* radians a second */
/* Mouse look: radians per device unit at sensitivity 1. SDL's relative motion
   is about one unit per physical count and a count is 1/400 to 1/1600 inch,
   so 0.0025 turns a full circle in about 2500 counts, a few centimetres of
   desk at a high DPI; the DOS layer scales its mickeys to the same units. */
#define GAME_PLAYER_MOUSE 0.0025f
#define GAME_PLAYER_STEP_TIME (1.f / 60.f) /* the longest physics step, seconds */
#define GAME_PLAYER_FALL_LIMIT (-50.f)

void game_player_spawn(GAME_Player* p, KEK_FVec3 feet, float yaw) {
    p->body.min = (KEK_FVec3){feet.x - GAME_PLAYER_HALF_WIDTH, feet.y, feet.z - GAME_PLAYER_HALF_WIDTH};
    p->body.max = (KEK_FVec3){feet.x + GAME_PLAYER_HALF_WIDTH, feet.y + GAME_PLAYER_HEIGHT,
                              feet.z + GAME_PLAYER_HALF_WIDTH};
    p->velocity = (KEK_FVec3){0.f, 0.f, 0.f};
    p->yaw = yaw;
    p->pitch = 0.f;
    p->on_ground = 0;
    p->last_move = 0;
}

static float game_player_axis_(const KEK_engine* e, KEK_scancode positive, KEK_scancode negative) {
    return (float)kek_key_held(e, positive) - (float)kek_key_held(e, negative);
}

void game_player_update(GAME_Player* p, const KEK_engine* e, const KEK_AABB* solids, uint32_t count, float dt) {
    float forward = game_player_axis_(e, KEK_SCANCODE_W, KEK_SCANCODE_S);
    float strafe = game_player_axis_(e, KEK_SCANCODE_D, KEK_SCANCODE_A);
    int run = kek_key_held(e, KEK_SCANCODE_LSHIFT) || kek_key_held(e, KEK_SCANCODE_RSHIFT);
    float speed = run ? GAME_PLAYER_RUN : GAME_PLAYER_WALK;
    float length;
    KEK_FVec3 delta;

    p->yaw += game_player_axis_(e, KEK_SCANCODE_LEFT, KEK_SCANCODE_RIGHT) * GAME_PLAYER_TURN * dt;
    p->pitch += game_player_axis_(e, KEK_SCANCODE_UP, KEK_SCANCODE_DOWN) * GAME_PLAYER_TURN * dt;
    /* The view follows the mouse only while the game holds it captured: with
       the menu open the mouse is a cursor, and its motion is not a turn.
       Left is +yaw (as the arrow key is), so a move right (dx > 0) subtracts;
       up on screen is dy < 0, which looks up unless the player inverted it. */
    if (kek_mouse_captured(e)) {
        KEK_InputSettings in = kek_get_input_settings(e);
        int32_t dx, dy;

        kek_mouse_delta(e, &dx, &dy);
        p->yaw -= (float)dx * GAME_PLAYER_MOUSE * in.sensitivity;
        p->pitch -= (float)dy * GAME_PLAYER_MOUSE * in.sensitivity * (in.invert_y ? -1.f : 1.f);
    }
    if (p->pitch > 1.5f) p->pitch = 1.5f;
    if (p->pitch < -1.5f) p->pitch = -1.5f;

    /* Walking sets the horizontal velocity outright: no acceleration, no
       friction, the same in the air. Forward is +z at yaw 0. */
    length = sqrtf(forward * forward + strafe * strafe);
    if (length > 0.f) {
        forward /= length;
        strafe /= length;
    }
    p->velocity.x = (cosf(p->yaw) * strafe - sinf(p->yaw) * forward) * speed;
    p->velocity.z = (sinf(p->yaw) * strafe + cosf(p->yaw) * forward) * speed;

    if (p->on_ground && kek_key_pressed(e, KEK_SCANCODE_SPACE)) {
        p->velocity.y = GAME_PLAYER_JUMP;
    }

    /* Gravity and the move in steps of at most GAME_PLAYER_STEP_TIME: one step
       a frame made the jump depend on the frame rate. At 10 fps, a step of a
       tenth of a second, it rose 0.75 instead of 1.05 and the platform in the
       second room, 0.9 up, could not be reached on the Pentium. */
    for (int steps = (int)ceilf(dt / GAME_PLAYER_STEP_TIME), i = 0; i < steps; ++i) {
        float t = dt / (float)steps;

        p->velocity.y -= GAME_PLAYER_GRAVITY * t;
        delta = (KEK_FVec3){p->velocity.x * t, p->velocity.y * t, p->velocity.z * t};
        p->last_move = kek_move_aabb(solids, count, &p->body, delta, p->on_ground ? GAME_PLAYER_STEP : 0.f);

        p->on_ground = (p->last_move & KEK_MOVE_GROUND) != 0;
        if (p->on_ground || ((p->last_move & KEK_MOVE_CEILING) && p->velocity.y > 0.f)) {
            p->velocity.y = 0.f;
        }
    }

    /* Fell out of the world: stop falling forever. */
    if (p->body.min.y < GAME_PLAYER_FALL_LIMIT) {
        p->velocity.y = 0.f;
    }
}

KEK_FVec3 game_player_feet(const GAME_Player* p) {
    return (KEK_FVec3){(p->body.min.x + p->body.max.x) * 0.5f, p->body.min.y, (p->body.min.z + p->body.max.z) * 0.5f};
}

KEK_FVec3 game_player_eye(const GAME_Player* p) {
    KEK_FVec3 feet = game_player_feet(p);
    feet.y += GAME_PLAYER_EYE;
    return feet;
}

KEK_FVec3 game_player_forward(const GAME_Player* p) {
    float cp = cosf(p->pitch);
    return (KEK_FVec3){-sinf(p->yaw) * cp, sinf(p->pitch), cosf(p->yaw) * cp};
}

/* The engine applies Euler rotations X, then Y, then Z. A camera that turns
   by yaw and then tilts by pitch around its own sideways axis has to be
   converted, or pitching after a turn rolls the view instead. */
KEK_FVec3 game_player_rotation(float yaw, float pitch) {
    float cy = cosf(yaw), sy = sinf(yaw);
    float cp = cosf(pitch), sp = sinf(pitch);
    float horizontal = sqrtf(cy * cy + sy * sy * sp * sp);
    return (KEK_FVec3){atan2f(sp, cy * cp), atan2f(sy * cp, horizontal), atan2f(sy * sp, cy)};
}

KEK_camera game_player_camera(const GAME_Player* p) {
    KEK_camera camera = KEK_DEFAULT_CAMERA;
    camera.position = game_player_eye(p);
    camera.rotation = game_player_rotation(p->yaw, p->pitch);
    camera.near_plane = 0.05f;
    camera.far_plane = 100.f;
    return camera;
}
