#ifndef GAME_H
#define GAME_H

#include <stddef.h>
#include <kek.h>

/* What every platform layer needs to know about the game, and nothing else:
   the frame, how much memory to set aside for assets, and the first scene.
   platform/main_sdl.c and platform/main_headless.c both read these, so the
   window and the screenshots always show the same frame. */
#define GAME_TITLE "kek game"
#define GAME_FRAME_WIDTH 320
#define GAME_FRAME_HEIGHT 200
/* The arena every model and texture comes from, on top of the engine's own
   frame and tables. Raise it when a load starts returning invalid handles;
   kek_arena_available() says how much is left. */
#define GAME_ASSET_BUDGET ((size_t)512u * 1024u)

/* Sets up the game's scenes and returns the first one. Called once, after
   kek_init and after the asset provider is in place. */
KEK_scene* game_init(void);

#endif // GAME_H
