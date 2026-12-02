#ifndef KEK_TEXTURE_H
#define KEK_TEXTURE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#ifndef KEK_ENGINE_DEFINED
#define KEK_ENGINE_DEFINED
typedef struct KEK_engine KEK_engine;
#endif
#ifndef KEK_TEXTURE_HANDLE_DEFINED
#define KEK_TEXTURE_HANDLE_DEFINED
typedef uint32_t KEK_TextureHandle;
#endif
#define KEK_TEXTURE_HANDLE_INVALID ((KEK_TextureHandle)0u)

typedef enum KEK_TextureWarpMode {
    KEK_TEXTURE_WARP_CLAMP = 0,
    KEK_TEXTURE_WARP_REPEAT = 1
} KEK_TextureWarpMode;

typedef struct KEK_texture {
    uint8_t* data;
    uint16_t width;
    uint16_t height;
} KEK_texture;

uint8_t kek_texture_sample(const KEK_engine* e, const KEK_texture* texture, float u, float v);
void kek_texture_set_warp_mode(KEK_engine* e, KEK_TextureWarpMode mode);
KEK_TextureWarpMode kek_texture_get_warp_mode(const KEK_engine* e);
/* A zeroed width x height texture from the engine's arena, sized for good.
   KEK_TEXTURE_HANDLE_INVALID when the arena or the handle table is full.
   Unnamed, like a clone: nothing else finds it, and kek_texture_destroy
   takes it. */
KEK_TextureHandle kek_texture_create(KEK_engine* e, uint16_t width, uint16_t height);
KEK_TextureHandle kek_texture_clone(KEK_engine* e, const KEK_texture* source);
/* The pixels are writable, a named texture's too: whoever else loaded its
   path sees what is written. */
KEK_texture* kek_texture_get(KEK_engine* e, KEK_TextureHandle handle);
/* Gives an unnamed texture's memory back (kek_arena.h says when). Does
   nothing for a texture loaded by name (kek_file_image_load): every model,
   level or game that loaded the same path holds this handle too, and its
   lifetime is the arena mark it was loaded after. Nor for the default
   texture, the bound render target or a stale handle. */
void kek_texture_destroy(KEK_engine* e, KEK_TextureHandle handle);
KEK_TextureHandle kek_default_texture_handle(KEK_engine* e);

extern KEK_texture KEK_DEFAULT_TEXTURE;

#ifdef __cplusplus
}
#endif

#endif // KEK_TEXTURE_H
