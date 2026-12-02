#include "kek.h"
#include "kek_mouse.h"

/* Motion is summed, not queued, so a platform that fires events faster than
   the game updates cannot overflow anything; the clamp is for a pathological
   one, so that the sum can never wrap. */
#define KEK_MOUSE_SUM_MAX 0x3FFFFFFF

static int32_t kek_mouse_add_(int32_t sum, int32_t delta) {
    if (delta > 0 && sum > KEK_MOUSE_SUM_MAX - delta) {
        return KEK_MOUSE_SUM_MAX;
    }
    if (delta < 0 && sum < -KEK_MOUSE_SUM_MAX - delta) {
        return -KEK_MOUSE_SUM_MAX;
    }
    return sum + delta;
}

static int kek_mouse_valid_(int button) {
    return button >= 0 && button < (int)KEK_MOUSE_BUTTONS;
}

void kek_mouse_init_state_(KEK_MouseState* m, int w, int h) {
    m->dx = m->dy = 0;
    m->x = w / 2;
    m->y = h / 2;
    m->wheel = 0;
    m->held = m->pressed = m->released = 0u;
    m->captured = 0u;
    m->present = 1u;
}

/* Once the scene's update has seen them (and the edges also on every scene
   switch; kek.h has the contract). held, the cursor and the capture flag are
   state, not events. */
void kek_mouse_consume_edges_(KEK_engine* e) {
    e->mouse.pressed = 0u;
    e->mouse.released = 0u;
}

void kek_mouse_consume_motion_(KEK_engine* e) {
    e->mouse.dx = 0;
    e->mouse.dy = 0;
    e->mouse.wheel = 0;
}

void kek_mouse_motion(KEK_engine* e, int32_t dx, int32_t dy) {
    if (!e) {
        return;
    }
    e->mouse.dx = kek_mouse_add_(e->mouse.dx, dx);
    e->mouse.dy = kek_mouse_add_(e->mouse.dy, dy);
}

void kek_mouse_position(KEK_engine* e, int32_t x, int32_t y) {
    if (!e) {
        return;
    }
    if (x < 0) {
        x = 0;
    } else if (x > (int32_t)e->w - 1) {
        x = (int32_t)e->w - 1;
    }
    if (y < 0) {
        y = 0;
    } else if (y > (int32_t)e->h - 1) {
        y = (int32_t)e->h - 1;
    }
    e->mouse.x = x;
    e->mouse.y = y;
}

void kek_mouse_button(KEK_engine* e, int button, int down) {
    uint8_t bit;

    if (!e || !kek_mouse_valid_(button)) {
        return;
    }
    bit = (uint8_t)(1u << button);
    if (down) {
        /* Only a transition is an edge, as with keys. */
        if (!(e->mouse.held & bit)) {
            e->mouse.held |= bit;
            e->mouse.pressed |= bit;
        }
    } else if (e->mouse.held & bit) {
        /* A release of a button the engine never saw go down (pressed before
           the window had focus) ends a press nobody was told about. */
        e->mouse.held &= (uint8_t)~bit;
        e->mouse.released |= bit;
    }
}

void kek_mouse_wheel(KEK_engine* e, int32_t steps) {
    if (e) {
        e->mouse.wheel = kek_mouse_add_(e->mouse.wheel, steps);
    }
}

void kek_mouse_set_present(KEK_engine* e, int present) {
    if (e) {
        e->mouse.present = (uint8_t)(present != 0);
    }
}

void kek_mouse_delta(const KEK_engine* e, int32_t* dx, int32_t* dy) {
    if (dx) {
        *dx = e ? e->mouse.dx : 0;
    }
    if (dy) {
        *dy = e ? e->mouse.dy : 0;
    }
}

int32_t kek_mouse_x(const KEK_engine* e) {
    return e ? e->mouse.x : 0;
}

int32_t kek_mouse_y(const KEK_engine* e) {
    return e ? e->mouse.y : 0;
}

int kek_mouse_held(const KEK_engine* e, int button) {
    return e && kek_mouse_valid_(button) && ((e->mouse.held >> button) & 1u);
}

int kek_mouse_pressed(const KEK_engine* e, int button) {
    return e && kek_mouse_valid_(button) && ((e->mouse.pressed >> button) & 1u);
}

int kek_mouse_released(const KEK_engine* e, int button) {
    return e && kek_mouse_valid_(button) && ((e->mouse.released >> button) & 1u);
}

int32_t kek_mouse_wheel_delta(const KEK_engine* e) {
    return e ? e->mouse.wheel : 0;
}

int kek_mouse_present(const KEK_engine* e) {
    return e ? (e->mouse.present != 0u) : 0;
}

void kek_mouse_set_captured(KEK_engine* e, int captured) {
    if (e) {
        e->mouse.captured = (uint8_t)(captured != 0);
    }
}

int kek_mouse_captured(const KEK_engine* e) {
    return e ? (e->mouse.captured != 0u) : 0;
}
