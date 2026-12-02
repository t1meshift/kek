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

#ifdef __cplusplus
}
#endif

#endif // KEK_SETTINGS_H
