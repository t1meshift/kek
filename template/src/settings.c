#include "settings.h"

#include <kek_2d.h>
#include <kek_asset.h>
#include <kek_audio.h>
#include <kek_cfg.h>
#include <kek_keyboard.h>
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
    GAME_MENU_QUIT,
    GAME_MENU_COUNT
};

typedef struct GAME_CfgLoad_ {
    KEK_GraphicsSettings graphics;
    KEK_AudioSettings audio;
} GAME_CfgLoad_;

static void game_settings_cfg_cb_(const char* section, const char* key, const char* value, void* ctx) {
    GAME_CfgLoad_* cfg = (GAME_CfgLoad_*)ctx;
    if (!kek_graphics_settings_read_entry(&cfg->graphics, section, key, value)) {
        (void)kek_audio_settings_read_entry(&cfg->audio, section, key, value);
    }
}

void game_settings_load(KEK_engine* e) {
    GAME_CfgLoad_ cfg;

    if (!e || !e->storage) {
        return;
    }
    cfg.graphics = kek_graphics_settings_default();
    cfg.audio = kek_audio_settings_default();
    if (kek_cfg_read(e->storage, GAME_SETTINGS_FILE, game_settings_cfg_cb_, &cfg)) {
        kek_set_graphics_settings(e, &cfg.graphics);
        kek_set_audio_settings(e, &cfg.audio);
    }
}

void game_settings_save(KEK_engine* e) {
    KEK_GraphicsSettings g;
    KEK_AudioSettings a;
    KEK_AssetStream stream;

    if (!e || !e->storage) {
        return;
    }
    g = kek_get_graphics_settings(e);
    a = kek_get_audio_settings(e);
    if (!kek_asset_open_write(e->storage, GAME_SETTINGS_FILE, &stream)) {
        return;
    }
    if (kek_graphics_settings_write(&stream, &g) && kek_audio_settings_write(&stream, &a)) {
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
    int graphics_changed = 0;
    int audio_changed = 0;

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
    if (graphics_changed || audio_changed) {
        game_settings_save(e);
        game_menu_play_(menu, e, "menu_select");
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
        "Sound",
        "SFX Volume",
        "Music Volume",
        "Audio Rate",
        "Audio Mode",
        "Quit"
    };
    const int box_w = 228;
    const int box_h = 171;
    const int x0 = ((int)e->w - box_w) / 2;
    const int y0 = ((int)e->h - box_h) / 2;
    const int x1 = x0 + box_w;
    const int y1 = y0 + box_h;
    const char* title = "PAUSED / SETTINGS";
    const char* hint = "Up/Dn:Move  Ent/LR:Set  Esc:Back";
    KEK_GraphicsSettings g;
    KEK_AudioSettings a;
    char val_buf[16];

    if (!menu || !e || !menu->open) {
        return;
    }
    g = kek_get_graphics_settings(e);
    a = kek_get_audio_settings(e);

    kek_2d_rect_border(e, (KEK_IVec2){x0, y0}, (KEK_IVec2){x1, y1}, 0, 15);
    kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8,
                    (KEK_IVec2){x0 + (box_w - (int)strlen(title) * 6) / 2, y0 + 6},
                    title, 14);
    kek_2d_line(e, (KEK_IVec2){x0 + 6, y0 + 16}, (KEK_IVec2){x1 - 6, y0 + 16}, 8);

    for (int i = 0; i < GAME_MENU_COUNT; ++i) {
        int row_y = y0 + 22 + i * 11;
        const char* val = NULL;
        uint8_t fg = 15;

        if (i == menu->selected) {
            kek_2d_rect(e, (KEK_IVec2){x0 + 6, row_y - 1}, (KEK_IVec2){x1 - 6, row_y + 9}, 1);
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
            default:
                break;
        }
        if (val) {
            int val_x = x1 - 12 - (int)strlen(val) * 6;
            kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8, (KEK_IVec2){val_x, row_y}, val, fg);
        }
    }

    kek_2d_line(e, (KEK_IVec2){x0 + 6, y1 - 20}, (KEK_IVec2){x1 - 6, y1 - 20}, 8);
    kek_2d_text_5x8(e, &KEK_FONT_DEFAULT_5X8,
                    (KEK_IVec2){x0 + (box_w - (int)strlen(hint) * 6) / 2, y1 - 14},
                    hint, 7);
}
