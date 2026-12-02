#include "settings.h"

#include <kek_2d.h>
#include <kek_asset.h>
#include <kek_cfg.h>
#include <kek_keyboard.h>
#include <kek_settings.h>
#include <string.h>

enum {
    GAME_MENU_RESUME = 0,
    GAME_MENU_LIGHTING,
    GAME_MENU_FOG,
    GAME_MENU_SKY,
    GAME_MENU_TRANSLUCENCY,
    GAME_MENU_QUIT,
    GAME_MENU_COUNT
};

static void game_settings_cfg_cb_(const char* section, const char* key, const char* value, void* ctx) {
    KEK_GraphicsSettings* s = (KEK_GraphicsSettings*)ctx;
    (void)kek_graphics_settings_read_entry(s, section, key, value);
}

void game_settings_load(KEK_engine* e) {
    KEK_GraphicsSettings s;

    if (!e || !e->storage) {
        return;
    }
    s = kek_graphics_settings_default();
    if (kek_cfg_read(e->storage, GAME_SETTINGS_FILE, game_settings_cfg_cb_, &s)) {
        kek_set_graphics_settings(e, &s);
    }
}

void game_settings_save(KEK_engine* e) {
    KEK_GraphicsSettings s;
    KEK_AssetStream stream;

    if (!e || !e->storage) {
        return;
    }
    s = kek_get_graphics_settings(e);
    if (!kek_asset_open_write(e->storage, GAME_SETTINGS_FILE, &stream)) {
        return;
    }
    if (kek_graphics_settings_write(&stream, &s)) {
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
}

static void game_menu_apply_item_(GAME_Menu* menu, KEK_engine* e, int dir, int activate) {
    KEK_GraphicsSettings g = kek_get_graphics_settings(e);
    int changed = 0;

    switch (menu->selected) {
        case GAME_MENU_RESUME:
            if (activate) {
                menu->open = 0;
            }
            break;

        case GAME_MENU_LIGHTING:
            if (dir != 0 || activate) {
                g.lighting = (g.lighting == KEK_LIGHT_STATIC)
                                 ? (uint8_t)KEK_LIGHT_OFF
                                 : (uint8_t)KEK_LIGHT_STATIC;
                changed = 1;
            }
            break;

        case GAME_MENU_FOG:
            if (dir != 0 || activate) {
                int step = (dir < 0) ? 1 : 2; /* right/activate: Full(2)->Color(1)->Off(0) */
                g.fog = (uint8_t)(((int)g.fog + step) % 3);
                changed = 1;
            }
            break;

        case GAME_MENU_SKY:
            if (dir != 0 || activate) {
                g.sky = (uint8_t)(g.sky ? 0u : 1u);
                changed = 1;
            }
            break;

        case GAME_MENU_TRANSLUCENCY:
            if (dir != 0 || activate) {
                g.sprite_translucency = (uint8_t)(g.sprite_translucency ? 0u : 1u);
                changed = 1;
            }
            break;

        case GAME_MENU_QUIT:
            if (activate) {
                kek_request_quit(e);
            }
            break;
    }

    if (changed) {
        kek_set_graphics_settings(e, &g);
        game_settings_save(e);
    }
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
        return was_open || menu->open;
    }

    if (!menu->open) {
        return 0;
    }

    up = kek_key_pressed(e, KEK_SCANCODE_UP) || kek_key_pressed(e, KEK_SCANCODE_W);
    down = kek_key_pressed(e, KEK_SCANCODE_DOWN) || kek_key_pressed(e, KEK_SCANCODE_S);
    if (up && !down) {
        menu->selected = (menu->selected + GAME_MENU_COUNT - 1) % GAME_MENU_COUNT;
    } else if (down && !up) {
        menu->selected = (menu->selected + 1) % GAME_MENU_COUNT;
    }

    left = kek_key_pressed(e, KEK_SCANCODE_LEFT);
    right = kek_key_pressed(e, KEK_SCANCODE_RIGHT);
    activate = kek_key_pressed(e, KEK_SCANCODE_RETURN)
            || kek_key_pressed(e, KEK_SCANCODE_KP_ENTER)
            || kek_key_pressed(e, KEK_SCANCODE_SPACE);
    if (left || right || activate) {
        int dir = (right ? 1 : 0) - (left ? 1 : 0);
        game_menu_apply_item_(menu, e, dir, activate);
    }

    return was_open || menu->open;
}

void game_menu_render(const GAME_Menu* menu, KEK_engine* e) {
    static const char* const labels[GAME_MENU_COUNT] = {
        "Resume",
        "Lighting",
        "Fog",
        "Sky",
        "Translucency",
        "Quit"
    };
    const int box_w = 216;
    const int box_h = 124;
    const int x0 = ((int)e->w - box_w) / 2;
    const int y0 = ((int)e->h - box_h) / 2;
    const int x1 = x0 + box_w;
    const int y1 = y0 + box_h;
    const char* title = "PAUSED / SETTINGS";
    const char* hint = "Up/Dn:Move  Ent/LR:Set  Esc:Back";
    KEK_GraphicsSettings g;

    if (!menu || !e || !menu->open) {
        return;
    }
    g = kek_get_graphics_settings(e);

    kek_2d_rect_border(e, (KEK_IVec2){x0, y0}, (KEK_IVec2){x1, y1}, 0, 15);
    kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8,
                    (KEK_IVec2){x0 + (box_w - (int)strlen(title) * 6) / 2, y0 + 7},
                    title, 14);
    kek_2d_line(e, (KEK_IVec2){x0 + 6, y0 + 18}, (KEK_IVec2){x1 - 6, y0 + 18}, 8);

    for (int i = 0; i < GAME_MENU_COUNT; ++i) {
        int row_y = y0 + 26 + i * 12;
        const char* val = NULL;
        uint8_t fg = 15;

        if (i == menu->selected) {
            kek_2d_rect(e, (KEK_IVec2){x0 + 6, row_y - 2}, (KEK_IVec2){x1 - 6, row_y + 10}, 1);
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
            default:
                break;
        }
        if (val) {
            int val_x = x1 - 12 - (int)strlen(val) * 6;
            kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){val_x, row_y}, val, fg);
        }
    }

    kek_2d_line(e, (KEK_IVec2){x0 + 6, y1 - 22}, (KEK_IVec2){x1 - 6, y1 - 22}, 8);
    kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8,
                    (KEK_IVec2){x0 + (box_w - (int)strlen(hint) * 6) / 2, y1 - 15},
                    hint, 7);
}
