#include "settings.h"

#include <kek_2d.h>
#include <kek_asset.h>
#include <kek_audio.h>
#include <kek_cfg.h>
#include <kek_keyboard.h>
#include <kek_mouse.h>
#include <kek_settings.h>
#include <stdio.h>
#include <string.h>

enum {
    GAME_MENU_RESUME = 0,
    GAME_MENU_LIGHTING,
    GAME_MENU_FOG,
    GAME_MENU_SKY,
    GAME_MENU_TRANSLUCENCY,
    GAME_MENU_SOUND,
    GAME_MENU_SFX_VOLUME,
    GAME_MENU_MUSIC_VOLUME,
    GAME_MENU_AUDIO_RATE,
    GAME_MENU_AUDIO_MODE,
    GAME_MENU_MOUSE_SPEED,
    GAME_MENU_INVERT_MOUSE,
    GAME_MENU_QUIT,
    GAME_MENU_COUNT
};

/* The box and its rows, shared by drawing and by the mouse's hit test so that
   what is under the cursor is what is drawn there. 13 rows at 10 pixels, and
   the box 172 tall of 200. */
#define GAME_MENU_BOX_W 228
#define GAME_MENU_BOX_H 172
#define GAME_MENU_ROW0 20 /* first row's text, below the box's top */
#define GAME_MENU_ROW_H 10

/* Mouse Speed steps: what left/right and the wheel move between. Eight stops
   from a quarter to four times the base speed, finer around 1. */
static const float GAME_MENU_SPEEDS[] = {0.25f, 0.5f, 0.75f, 1.f, 1.5f, 2.f, 3.f, 4.f};
#define GAME_MENU_SPEEDS_COUNT ((int)(sizeof GAME_MENU_SPEEDS / sizeof GAME_MENU_SPEEDS[0]))

typedef struct GAME_CfgLoad_ {
    KEK_GraphicsSettings graphics;
    KEK_AudioSettings audio;
    KEK_InputSettings input;
} GAME_CfgLoad_;

static void game_settings_cfg_cb_(const char* section, const char* key, const char* value, void* ctx) {
    GAME_CfgLoad_* cfg = (GAME_CfgLoad_*)ctx;
    if (!kek_graphics_settings_read_entry(&cfg->graphics, section, key, value)) {
        if (!kek_audio_settings_read_entry(&cfg->audio, section, key, value)) {
            (void)kek_input_settings_read_entry(&cfg->input, section, key, value);
        }
    }
}

void game_settings_load(KEK_engine* e) {
    GAME_CfgLoad_ cfg;

    if (!e || !e->storage) {
        return;
    }
    cfg.graphics = kek_graphics_settings_default();
    cfg.audio = kek_audio_settings_default();
    cfg.input = kek_input_settings_default();
    if (kek_cfg_read(e->storage, GAME_SETTINGS_FILE, game_settings_cfg_cb_, &cfg)) {
        kek_set_graphics_settings(e, &cfg.graphics);
        kek_set_audio_settings(e, &cfg.audio);
        kek_set_input_settings(e, &cfg.input);
    }
}

void game_settings_save(KEK_engine* e) {
    KEK_GraphicsSettings g;
    KEK_AudioSettings a;
    KEK_InputSettings in;
    KEK_AssetStream stream;

    if (!e || !e->storage) {
        return;
    }
    g = kek_get_graphics_settings(e);
    a = kek_get_audio_settings(e);
    in = kek_get_input_settings(e);
    if (!kek_asset_open_write(e->storage, GAME_SETTINGS_FILE, &stream)) {
        return;
    }
    if (kek_graphics_settings_write(&stream, &g) && kek_audio_settings_write(&stream, &a)
        && kek_input_settings_write(&stream, &in)) {
        (void)kek_asset_flush(&stream);
    }
    kek_asset_close(&stream);
}

void game_menu_init(GAME_Menu* menu) {
    if (!menu) {
        return;
    }
    menu->open = 0;
    menu->selected = 0;
    menu->sounds = NULL;
    menu->mouse_x = -1;
    menu->mouse_y = -1;
}

void game_menu_set_sounds(GAME_Menu* menu, const KEK_SoundBank* sounds) {
    if (menu) {
        menu->sounds = sounds;
    }
}

static void game_menu_play_(const GAME_Menu* menu, KEK_engine* e, const char* name) {
    if (menu && e && menu->sounds) {
        (void)kek_audio_play_bank(e->audio, menu->sounds, name, 1.f, 0.f, 1.f);
    }
}

static void game_menu_apply_item_(GAME_Menu* menu, KEK_engine* e, int dir, int activate) {
    KEK_GraphicsSettings g = kek_get_graphics_settings(e);
    KEK_AudioSettings a = kek_get_audio_settings(e);
    KEK_InputSettings in = kek_get_input_settings(e);
    int graphics_changed = 0;
    int audio_changed = 0;
    int input_changed = 0;

    switch (menu->selected) {
        case GAME_MENU_RESUME:
            if (activate) {
                game_menu_play_(menu, e, "menu_select");
                menu->open = 0;
            }
            break;

        case GAME_MENU_LIGHTING:
            if (dir != 0 || activate) {
                g.lighting = (g.lighting == KEK_LIGHT_STATIC)
                                 ? (uint8_t)KEK_LIGHT_OFF
                                 : (uint8_t)KEK_LIGHT_STATIC;
                graphics_changed = 1;
            }
            break;

        case GAME_MENU_FOG:
            if (dir != 0 || activate) {
                int step = (dir < 0) ? 1 : 2; /* right/activate: Full(2)->Color(1)->Off(0) */
                g.fog = (uint8_t)(((int)g.fog + step) % 3);
                graphics_changed = 1;
            }
            break;

        case GAME_MENU_SKY:
            if (dir != 0 || activate) {
                g.sky = (uint8_t)(g.sky ? 0u : 1u);
                graphics_changed = 1;
            }
            break;

        case GAME_MENU_TRANSLUCENCY:
            if (dir != 0 || activate) {
                g.sprite_translucency = (uint8_t)(g.sprite_translucency ? 0u : 1u);
                graphics_changed = 1;
            }
            break;

        case GAME_MENU_SOUND:
            if (dir != 0 || activate) {
                a.enabled = (uint8_t)(a.enabled ? 0u : 1u);
                audio_changed = 1;
            }
            break;

        case GAME_MENU_SFX_VOLUME:
            if (dir != 0) {
                int v = (int)a.sfx_volume + dir * 10;
                if (v < 0) {
                    v = 0;
                } else if (v > 100) {
                    v = 100;
                }
                if ((uint8_t)v != a.sfx_volume) {
                    a.sfx_volume = (uint8_t)v;
                    audio_changed = 1;
                }
            } else if (activate) {
                int v = (((int)a.sfx_volume / 10) * 10 + 10) % 110;
                a.sfx_volume = (uint8_t)v;
                audio_changed = 1;
            }
            break;

        case GAME_MENU_MUSIC_VOLUME:
            if (dir != 0) {
                int v = (int)a.music_volume + dir * 10;
                if (v < 0) {
                    v = 0;
                } else if (v > 100) {
                    v = 100;
                }
                if ((uint8_t)v != a.music_volume) {
                    a.music_volume = (uint8_t)v;
                    audio_changed = 1;
                }
            } else if (activate) {
                int v = (((int)a.music_volume / 10) * 10 + 10) % 110;
                a.music_volume = (uint8_t)v;
                audio_changed = 1;
            }
            break;

        case GAME_MENU_AUDIO_RATE:
            if (dir != 0 || activate) {
                a.sample_rate = (a.sample_rate == 22050u) ? 11025u : 22050u;
                audio_changed = 1;
            }
            break;

        case GAME_MENU_AUDIO_MODE:
            if (dir != 0 || activate) {
                a.channels = (a.channels == 2u) ? 1u : 2u;
                audio_changed = 1;
            }
            break;

        case GAME_MENU_MOUSE_SPEED:
            if (dir != 0 || activate) {
                /* From the stop nearest the current value, so a hand-edited
                   kek.cfg still steps; activate wraps round, as volumes do. */
                int nearest = 0;
                int next;

                for (int i = 1; i < GAME_MENU_SPEEDS_COUNT; ++i) {
                    float d0 = in.sensitivity - GAME_MENU_SPEEDS[nearest];
                    float d1 = in.sensitivity - GAME_MENU_SPEEDS[i];
                    if ((d1 < 0.f ? -d1 : d1) < (d0 < 0.f ? -d0 : d0)) {
                        nearest = i;
                    }
                }
                if (dir != 0) {
                    next = nearest + dir;
                    if (next < 0) {
                        next = 0;
                    } else if (next >= GAME_MENU_SPEEDS_COUNT) {
                        next = GAME_MENU_SPEEDS_COUNT - 1;
                    }
                } else {
                    next = (nearest + 1) % GAME_MENU_SPEEDS_COUNT;
                }
                if (GAME_MENU_SPEEDS[next] != in.sensitivity) {
                    in.sensitivity = GAME_MENU_SPEEDS[next];
                    input_changed = 1;
                }
            }
            break;

        case GAME_MENU_INVERT_MOUSE:
            if (dir != 0 || activate) {
                in.invert_y = (uint8_t)(in.invert_y ? 0u : 1u);
                input_changed = 1;
            }
            break;

        case GAME_MENU_QUIT:
            if (activate) {
                game_menu_play_(menu, e, "menu_select");
                kek_request_quit(e);
            }
            break;
    }

    if (graphics_changed) {
        kek_set_graphics_settings(e, &g);
    }
    if (audio_changed) {
        kek_set_audio_settings(e, &a);
    }
    if (input_changed) {
        kek_set_input_settings(e, &in);
    }
    if (graphics_changed || audio_changed || input_changed) {
        game_settings_save(e);
        game_menu_play_(menu, e, "menu_select");
    }
}

/* The row under a frame pixel, or -1. */
static int game_menu_row_at_(const KEK_engine* e, int x, int y) {
    const int x0 = ((int)e->w - GAME_MENU_BOX_W) / 2;
    const int y0 = ((int)e->h - GAME_MENU_BOX_H) / 2;
    int row;

    if (x < x0 + 6 || x >= x0 + GAME_MENU_BOX_W - 6 || y < y0 + GAME_MENU_ROW0 - 1) {
        return -1;
    }
    row = (y - (y0 + GAME_MENU_ROW0 - 1)) / GAME_MENU_ROW_H;
    return row < GAME_MENU_COUNT ? row : -1;
}

int game_menu_update(GAME_Menu* menu, KEK_engine* e) {
    int up, down, left, right, activate;
    int was_open;

    if (!menu || !e) {
        return 0;
    }
    was_open = menu->open;
    if (kek_key_pressed(e, KEK_SCANCODE_ESCAPE)) {
        if (!menu->open) {
            menu->open = 1;
            menu->selected = GAME_MENU_RESUME;
        } else {
            menu->open = 0;
        }
        game_menu_play_(menu, e, "menu_select");
        return was_open || menu->open;
    }

    if (!menu->open) {
        return 0;
    }

    up = kek_key_pressed(e, KEK_SCANCODE_UP) || kek_key_pressed(e, KEK_SCANCODE_W);
    down = kek_key_pressed(e, KEK_SCANCODE_DOWN) || kek_key_pressed(e, KEK_SCANCODE_S);
    if (up && !down) {
        menu->selected = (menu->selected + GAME_MENU_COUNT - 1) % GAME_MENU_COUNT;
        game_menu_play_(menu, e, "menu_move");
    } else if (down && !up) {
        menu->selected = (menu->selected + 1) % GAME_MENU_COUNT;
        game_menu_play_(menu, e, "menu_move");
    }

    left = kek_key_pressed(e, KEK_SCANCODE_LEFT);
    right = kek_key_pressed(e, KEK_SCANCODE_RIGHT);
    activate = kek_key_pressed(e, KEK_SCANCODE_RETURN)
            || kek_key_pressed(e, KEK_SCANCODE_KP_ENTER)
            || kek_key_pressed(e, KEK_SCANCODE_SPACE);

    /* The mouse. Hovering selects, but only when the cursor has moved: a
       cursor left where it was must not undo a selection made by keys. Left
       click activates the row under it, as Enter does, and the wheel changes
       its value, wheel up as Right does. A click or a wheel turn needs no
       move first: the row it lands on is selected as it acts. */
    if (kek_mouse_present(e)) {
        int mx = (int)kek_mouse_x(e);
        int my = (int)kek_mouse_y(e);
        int row = game_menu_row_at_(e, mx, my);
        int32_t wheel = kek_mouse_wheel_delta(e);

        if ((mx != menu->mouse_x || my != menu->mouse_y) && row >= 0 && row != menu->selected) {
            menu->selected = row;
            game_menu_play_(menu, e, "menu_move");
        }
        menu->mouse_x = mx;
        menu->mouse_y = my;
        if (row >= 0) {
            if (kek_mouse_pressed(e, KEK_MOUSE_LEFT)) {
                menu->selected = row;
                activate = 1;
            }
            if (wheel != 0) {
                menu->selected = row;
                right = wheel > 0;
                left = wheel < 0;
            }
        }
    }

    if (left || right || activate) {
        int dir = (right ? 1 : 0) - (left ? 1 : 0);
        game_menu_apply_item_(menu, e, dir, activate);
    }

    return was_open || menu->open;
}

/* A small arrow at the mouse, in software: the platforms hide the OS cursor
   (the game is the only thing under it), and DOS has none to show. White
   outline, yellow fill, so it reads over the box, the selection and the
   black. */
static void game_menu_draw_cursor_(KEK_engine* e) {
    static const char* const arrow[] = {
        "X",
        "XX",
        "X.X",
        "X..X",
        "X...X",
        "X....X",
        "X.....X",
        "X......X",
        "X...XXXXX",
        "X..X",
        "X.X",
        "XX"
    };
    const int x = (int)kek_mouse_x(e);
    const int y = (int)kek_mouse_y(e);

    if (!kek_mouse_present(e)) {
        return;
    }
    for (int r = 0; r < (int)(sizeof arrow / sizeof arrow[0]); ++r) {
        for (int c = 0; arrow[r][c] != 0; ++c) {
            uint8_t color = arrow[r][c] == 'X' ? 15 : 14;
            kek_2d_rect(e, (KEK_IVec2){x + c, y + r}, (KEK_IVec2){x + c + 1, y + r + 1}, color);
        }
    }
}

void game_menu_render(const GAME_Menu* menu, KEK_engine* e) {
    static const char* const labels[GAME_MENU_COUNT] = {
        "Resume",
        "Lighting",
        "Fog",
        "Sky",
        "Translucency",
        "Sound",
        "SFX Volume",
        "Music Volume",
        "Audio Rate",
        "Audio Mode",
        "Mouse Speed",
        "Invert Mouse",
        "Quit"
    };
    const int box_w = GAME_MENU_BOX_W;
    const int box_h = GAME_MENU_BOX_H;
    const int x0 = ((int)e->w - box_w) / 2;
    const int y0 = ((int)e->h - box_h) / 2;
    const int x1 = x0 + box_w;
    const int y1 = y0 + box_h;
    const char* title = "PAUSED / SETTINGS";
    const char* hint = "Up/Dn:Move  Ent/LR:Set  Esc:Back";
    KEK_GraphicsSettings g;
    KEK_AudioSettings a;
    KEK_InputSettings in;
    char val_buf[16];

    if (!menu || !e || !menu->open) {
        return;
    }
    g = kek_get_graphics_settings(e);
    a = kek_get_audio_settings(e);
    in = kek_get_input_settings(e);

    kek_2d_rect_border(e, (KEK_IVec2){x0, y0}, (KEK_IVec2){x1, y1}, 0, 15);
    kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8,
                    (KEK_IVec2){x0 + (box_w - (int)strlen(title) * 6) / 2, y0 + 6},
                    title, 14);
    kek_2d_line(e, (KEK_IVec2){x0 + 6, y0 + 16}, (KEK_IVec2){x1 - 6, y0 + 16}, 8);

    for (int i = 0; i < GAME_MENU_COUNT; ++i) {
        int row_y = y0 + GAME_MENU_ROW0 + i * GAME_MENU_ROW_H;
        const char* val = NULL;
        uint8_t fg = 15;

        if (i == menu->selected) {
            kek_2d_rect(e, (KEK_IVec2){x0 + 6, row_y - 1}, (KEK_IVec2){x1 - 6, row_y + GAME_MENU_ROW_H - 2}, 1);
            kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){x0 + 10, row_y}, ">", 14);
            fg = 14;
        }
        kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){x0 + 20, row_y}, labels[i], fg);

        switch (i) {
            case GAME_MENU_LIGHTING:
                val = (g.lighting == KEK_LIGHT_OFF) ? "Off" : "Static";
                break;
            case GAME_MENU_FOG:
                val = (g.fog == KEK_FOG_SETTING_OFF)   ? "Off"
                    : (g.fog == KEK_FOG_SETTING_COLOR) ? "Color"
                                                       : "Full";
                break;
            case GAME_MENU_SKY:
                val = g.sky ? "On" : "Off";
                break;
            case GAME_MENU_TRANSLUCENCY:
                val = g.sprite_translucency ? "On" : "Off";
                break;
            case GAME_MENU_SOUND:
                val = a.enabled ? "On" : "Off";
                break;
            case GAME_MENU_SFX_VOLUME:
                (void)snprintf(val_buf, sizeof(val_buf), "%u%%", (unsigned)a.sfx_volume);
                val = val_buf;
                break;
            case GAME_MENU_MUSIC_VOLUME:
                (void)snprintf(val_buf, sizeof(val_buf), "%u%%", (unsigned)a.music_volume);
                val = val_buf;
                break;
            case GAME_MENU_AUDIO_RATE:
                (void)snprintf(val_buf, sizeof(val_buf), "%u", (unsigned)a.sample_rate);
                val = val_buf;
                break;
            case GAME_MENU_AUDIO_MODE:
                val = (a.channels == 1u) ? "Mono" : "Stereo";
                break;
            case GAME_MENU_MOUSE_SPEED:
                (void)snprintf(val_buf, sizeof(val_buf), "%.2f", (double)in.sensitivity);
                val = val_buf;
                break;
            case GAME_MENU_INVERT_MOUSE:
                val = in.invert_y ? "On" : "Off";
                break;
            default:
                break;
        }
        if (val) {
            int val_x = x1 - 12 - (int)strlen(val) * 6;
            kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){val_x, row_y}, val, fg);
        }
    }

    kek_2d_line(e, (KEK_IVec2){x0 + 6, y1 - 19}, (KEK_IVec2){x1 - 6, y1 - 19}, 8);
    kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8,
                    (KEK_IVec2){x0 + (box_w - (int)strlen(hint) * 6) / 2, y1 - 14},
                    hint, 7);
    game_menu_draw_cursor_(e);
}
