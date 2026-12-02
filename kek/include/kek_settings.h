#ifndef KEK_SETTINGS_H
#define KEK_SETTINGS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "kek_asset.h"

#ifndef KEK_ENGINE_DEFINED
#define KEK_ENGINE_DEFINED
typedef struct KEK_engine KEK_engine;
#endif

typedef enum KEK_LightMode {
    KEK_LIGHT_OFF = 0,
    KEK_LIGHT_STATIC = 1
} KEK_LightMode;

typedef enum KEK_FogSetting {
    KEK_FOG_SETTING_OFF = 0,
    KEK_FOG_SETTING_COLOR = 1,
    KEK_FOG_SETTING_FULL = 2
} KEK_FogSetting;

/*
Runtime graphics settings consumed by the renderer. Initialized to
kek_graphics_settings_default() in kek_init() and updated live via
kek_set_graphics_settings().
*/
typedef struct KEK_GraphicsSettings {
    uint8_t lighting;            /* KEK_LightMode */
    uint8_t fog;                 /* KEK_FogSetting */
    uint8_t sky;                 /* 0 = off, 1 = on */
    uint8_t sprite_translucency; /* 0 = opaque, 1 = dithered */
} KEK_GraphicsSettings;

/* Default settings: static lighting, full fog, sky on, sprite translucency on. */
KEK_GraphicsSettings kek_graphics_settings_default(void);

/* Applies settings to the engine, sanitizing out-of-range enum/bool values.
   Passing NULL restores defaults. */
void kek_set_graphics_settings(KEK_engine* e, const KEK_GraphicsSettings* settings);
KEK_GraphicsSettings kek_get_graphics_settings(const KEK_engine* e);

/* Applies one [video] entry from an INI callback into s.
   Keys: lighting (off|static), fog (off|color|full), sky (bool),
   sprite_translucency (bool). Returns 1 if the entry belonged to [video] and
   had a valid value, 0 otherwise leaving s untouched. */
int kek_graphics_settings_read_entry(KEK_GraphicsSettings* s, const char* section, const char* key, const char* value);

/* Writes [video] and its four keys to stream. Returns 1 on full write, 0 on
   short write or invalid arguments. */
int kek_graphics_settings_write(KEK_AssetStream* stream, const KEK_GraphicsSettings* s);

/*
Runtime input settings, for the game to read: the engine hands out raw mouse
motion (kek_mouse.h) and never scales it, so these exist to be stored,
persisted and shown in a menu, not applied. Initialized to
kek_input_settings_default() in kek_init(); kek_set_input_settings() bumps
kek_input_settings_version() so a game can notice a change.
*/
#define KEK_INPUT_SENSITIVITY_MIN 0.1f
#define KEK_INPUT_SENSITIVITY_MAX 10.f

typedef struct KEK_InputSettings {
    float sensitivity; /* mouse look multiplier, KEK_INPUT_SENSITIVITY_MIN..MAX; 1 is the game's base speed */
    uint8_t invert_y;  /* 0 = moving the mouse up looks up, 1 = down */
} KEK_InputSettings;

/* Sensitivity 1, not inverted. */
KEK_InputSettings kek_input_settings_default(void);

/* Applies settings to the engine: sensitivity clamped to its range (NaN
   becomes the default), invert_y to 0/1, and the version incremented. Passing
   NULL restores defaults. */
void kek_set_input_settings(KEK_engine* e, const KEK_InputSettings* settings);
KEK_InputSettings kek_get_input_settings(const KEK_engine* e);

/* Monotonic counter, 1 after kek_init() and incremented by every
   kek_set_input_settings() (0 if e is NULL). */
uint32_t kek_input_settings_version(const KEK_engine* e);

/* Applies one [input] entry from an INI callback into s.
   Keys: sensitivity (a number within KEK_INPUT_SENSITIVITY_MIN..MAX),
   invert_y (bool). Returns 1 if the entry belonged to [input] and had a valid
   value, 0 otherwise leaving s untouched. */
int kek_input_settings_read_entry(KEK_InputSettings* s, const char* section, const char* key, const char* value);

/* Writes [input] and its two keys to stream. Returns 1 on full write, 0 on
   short write or invalid arguments. */
int kek_input_settings_write(KEK_AssetStream* stream, const KEK_InputSettings* s);

#ifdef __cplusplus
}
#endif

#endif // KEK_SETTINGS_H
