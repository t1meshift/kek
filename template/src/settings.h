#ifndef GAME_SETTINGS_H
#define GAME_SETTINGS_H

#include <kek.h>
#include <kek_audio.h>

/* Persistent configuration filename (8.3 for DOS). */
#define GAME_SETTINGS_FILE "kek.cfg"

/* Pause and settings menu overlay state. */
typedef struct GAME_Menu {
    int open;
    int selected;
    const KEK_SoundBank* sounds;
    /* Where the mouse was at the last update: hovering selects a row only
       when it has moved. */
    int mouse_x;
    int mouse_y;
} GAME_Menu;

/* Loads graphics and audio settings from GAME_SETTINGS_FILE via e->storage.
   Missing file or NULL storage leaves defaults untouched. */
void game_settings_load(KEK_engine* e);

/* Writes current graphics and audio settings to GAME_SETTINGS_FILE via
   e->storage. No-op if e->storage is NULL. */
void game_settings_save(KEK_engine* e);

void game_menu_init(GAME_Menu* menu);
void game_menu_set_sounds(GAME_Menu* menu, const KEK_SoundBank* sounds);

/* Handles Escape toggle, menu navigation and setting changes.
   Returns nonzero while the menu is open or on the frame it closes
   (simulation should pause so unpause inputs like Space do not leak to the player). */
int game_menu_update(GAME_Menu* menu, KEK_engine* e);

/* Draws the 2D pause/settings overlay when open. */
void game_menu_render(const GAME_Menu* menu, KEK_engine* e);

#endif // GAME_SETTINGS_H
