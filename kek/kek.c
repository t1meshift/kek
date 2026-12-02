#include <math.h>
#include <memory.h>
#include <stdint.h>
#include <string.h>
#include "kek.h"
#include "kek_palette.h"
#include "kek_config.h"
#include "kek_math.h"
#include "kek_texture.h"
#include "kek_internal.h"

static uint16_t kek_desc_models_(const KEK_desc* desc) {
    return desc->models ? desc->models : (uint16_t)KEK_DEFAULT_MODELS;
}

static uint16_t kek_desc_textures_(const KEK_desc* desc) {
    return desc->textures ? desc->textures : (uint16_t)KEK_DEFAULT_TEXTURES;
}

size_t kek_memory_size(const KEK_desc* desc) {
    return KEK_MEMORY_SIZE_FOR_(desc->width, desc->height, kek_desc_models_(desc), kek_desc_textures_(desc));
}

/* Hands out the block front to back, each piece on a KEK_MEMORY_ALIGN
   boundary. The order and the rounding are KEK_MEMORY_SIZE's, which is what
   makes the size it promises enough. */
static void* kek_memory_take_(uintptr_t* cursor, size_t size) {
    void* result = (void*)*cursor;
    *cursor += KEK_MEMORY_ROUND_(size);
    return result;
}

int kek_init(KEK_engine* e, const KEK_desc* desc, void* memory, size_t size) {
    KEK_engine result;
    uintptr_t cursor;
    size_t pixels;

    if (!e || !desc || !memory || desc->width == 0 || desc->height == 0
        || size < kek_memory_size(desc)) {
        return 0;
    }
    pixels = (size_t)desc->width * desc->height;
    cursor = ((uintptr_t)memory + (KEK_MEMORY_ALIGN - 1u)) & ~(uintptr_t)(KEK_MEMORY_ALIGN - 1u);

    result.scene = 0;
    result.next_scene = 0;
    result.assets = 0;
    result.storage = 0;
    result.fb = (uint8_t*)kek_memory_take_(&cursor, pixels);
    result.db = (uint16_t*)kek_memory_take_(&cursor, pixels * sizeof(uint16_t));
    result.palette = (KEK_palette_item*)kek_memory_take_(&cursor, 256u * sizeof(KEK_palette_item));
    result.shading_palette = (uint8_t*)kek_memory_take_(&cursor, (size_t)256u * KEK_PALETTE_SHADING_LEVELS);
    result.w = desc->width;
    result.h = desc->height;
    memset(&result.view_camera, 0, sizeof(result.view_camera));
    memset(&result.view_rotation, 0, sizeof(result.view_rotation));
    result.view_focal_length = 0.f;
    result.view_aspect_ratio = 0.f;
    result.view_half_w = result.view_half_h = 0.f;
    result.view_depth_scale = 6553.5f;
    result.view_valid = 0;
    result.scissor_x0 = result.scissor_y0 = 0;
    result.scissor_x1 = result.w;
    result.scissor_y1 = result.h;
    result.target_saved_fb = 0;
    result.target_saved_db = 0;
    result.target_saved_w = 0;
    result.target_saved_h = 0;
    result.target_temp_mark = 0;
    result.target_handle = KEK_TEXTURE_HANDLE_INVALID;
    result.target_active = 0;
    result.target_fps = KEK_TARGET_FPS;
    /* Everything after the palettes, to the last alignment boundary in the
       block. The tables and the defaults come first, from kek_pool_init. */
    result.arena.base = (unsigned char*)cursor;
    result.arena.low = 0;
    result.arena.high = ((uintptr_t)memory + size - cursor) & ~(uintptr_t)(KEK_MEMORY_ALIGN - 1u);
    result.arena.floor = 0;
    result.model_pool.slots = 0;
    result.model_pool.capacity = 0;
    result.texture_pool.slots = 0;
    result.texture_pool.capacity = 0;
    result.default_cube_model = KEK_MODEL_HANDLE_INVALID;
    result.default_texture = KEK_TEXTURE_HANDLE_INVALID;
    result.texture_warp_mode = KEK_TEXTURE_WARP_CLAMP;
    /* From above, from the left and from behind the default camera, which
       looks down +z with y up: the faces a viewer sees first are the lit ones,
       and the top and left read differently from the sides. */
    result.light.direction = kek_normalize_fvec3_copy((KEK_FVec3){ 1.f, -2.f, 2.f });
    result.light.ambient = 0.25f;
    result.light.brightness = 1.f;
    result.light.fog_start = 0.f;
    result.light.fog_end = 0.f;
    result.light.fog_color = 0;
    result.light.fog_mode = KEK_FOG_COLOR;
    result.light.fullbright = 0;
    result.graphics = kek_graphics_settings_default();
    memset(&result.keyboard, 0, sizeof(result.keyboard));
    kek_mouse_init_state_(&result.mouse, result.w, result.h);
    result.input = kek_input_settings_default();
    result.input_settings_version = 1u;
    result.quit_requested = 0;
    result.palette_version = 1u;
    result.audio = 0;
    result.audio_settings = kek_audio_settings_default();
    result.audio_settings_version = 1u;
    result.frame_ms = 0.f;
#ifdef KEK_PROFILE
    memset(&result.profile, 0, sizeof(result.profile));
#endif

    memcpy(result.palette, KEK_DEFAULT_PALETTE, 256 * sizeof(KEK_palette_item));
    kek_invalidate_shading_palette(&result);
    /* The block is whatever the application had lying there, not the zeroes a
       static buffer used to start with. */
    kek_flush_buffers(&result);
    /* kek_memory_size left room for exactly this, so it does not fail. */
    if (!kek_pool_init(&result, kek_desc_models_(desc), kek_desc_textures_(desc))) {
        return 0;
    }

    *e = result;
    return 1;
}

void kek_set_palette(KEK_engine *e, const KEK_palette_item *palette) {
    if (!e || !e->palette || !palette) {
        return;
    }
    memcpy(e->palette, palette, 256 * sizeof(KEK_palette_item));
    kek_palette_calculate_shading(e->shading_palette, e->palette);
    ++e->palette_version;
}

void kek_set_display_palette(KEK_engine *e, const KEK_palette_item *palette) {
    if (!e || !e->palette || !palette) {
        return;
    }
    memcpy(e->palette, palette, 256 * sizeof(KEK_palette_item));
    ++e->palette_version;
}

/* A shading palette is a table of palette *indices*, one row of 256 per shading
   level — not a table of colours. */
void kek_set_shading_palette(KEK_engine *e, const uint8_t *shading_palette) {
    memcpy(e->shading_palette, shading_palette, (size_t)256 * KEK_PALETTE_SHADING_LEVELS);
}

void kek_invalidate_shading_palette(KEK_engine *e) {
    kek_palette_calculate_shading(e->shading_palette, e->palette);
}

uint32_t kek_palette_version(const KEK_engine *e) {
    return e ? e->palette_version : 0u;
}

static int kek_keyboard_bit(const uint8_t* set, uint16_t key) {
    return key < KEK_SCANCODE_SIZE && ((set[key >> 3] >> (key & 7u)) & 1u);
}

/* Once the scene's update has seen the edges, and on every switch; kek.h has
   the contract. held is left alone — it is not an edge. */
static void kek_keyboard_consume_edges(KEK_engine* e) {
    memset(e->keyboard.pressed, 0, sizeof(e->keyboard.pressed));
    memset(e->keyboard.released, 0, sizeof(e->keyboard.released));
}

void kek_set_scene(KEK_engine *e, KEK_scene *scene) {
    /* Not only for switches made from outside the frame: a scene that switches
       from its own key_down callback would otherwise hand the triggering press
       straight to the new scene's first update. */
    kek_keyboard_consume_edges(e);
    kek_mouse_consume_edges_(e);

    if (e->scene && e->scene->exit) {
        e->scene->exit(e->scene, e);
    }
    e->scene = scene;
    e->next_scene = 0;

    if (e->scene && e->scene->enter) {
        e->scene->enter(e->scene, e);
    }
}

void kek_request_scene(KEK_engine *e, KEK_scene *scene) {
    e->next_scene = scene;
}

void kek_request_quit(KEK_engine* engine) {
    if (engine) {
        engine->quit_requested = 1u;
    }
}

int kek_quit_requested(const KEK_engine* engine) {
    return engine ? (engine->quit_requested != 0u) : 0;
}

void kek_flush_buffers(KEK_engine* e) {
    memset(e->fb, 0, (size_t)e->w * e->h);
    memset(e->db, 0, (size_t)e->w * e->h * sizeof(uint16_t));
}

void kek_clear_depth(KEK_engine* e) {
    if (!e || !e->db) {
        return;
    }
    memset(e->db, 0, (size_t)e->w * e->h * sizeof(uint16_t));
}

int kek_target_bind(KEK_engine* e, KEK_TextureHandle handle, unsigned flags) {
    KEK_texture* texture;
    size_t pixels, mark;
    uint16_t* depth;

    if (!e || e->target_active || (flags & ~KEK_TARGET_CLEAR_COLOR) != 0u) {
        return 0;
    }
    texture = kek_texture_get(e, handle);
    if (!texture || !texture->data || !texture->width || !texture->height) {
        return 0;
    }
    pixels = (size_t)texture->width * texture->height;
    if (pixels > (SIZE_MAX - (KEK_MEMORY_ALIGN - 1u)) / sizeof(uint16_t)) {
        return 0;
    }
    mark = kek_arena_temp_mark(&e->arena);
    depth = (uint16_t*)kek_arena_temp(&e->arena, pixels * sizeof(uint16_t));
    if (!depth) {
        return 0;
    }

    e->target_saved_fb = e->fb;
    e->target_saved_db = e->db;
    e->target_saved_w = e->w;
    e->target_saved_h = e->h;
    e->target_temp_mark = mark;
    e->target_handle = handle;
    e->target_active = 1;
    e->fb = texture->data;
    e->db = depth;
    e->w = texture->width;
    e->h = texture->height;
    e->view_valid = 0;
    /* A scissor is in the frame it was set for. */
    e->scissor_x0 = e->scissor_y0 = 0;
    e->scissor_x1 = e->w;
    e->scissor_y1 = e->h;
    memset(depth, 0, pixels * sizeof(uint16_t));
    if (flags & KEK_TARGET_CLEAR_COLOR) {
        memset(texture->data, 0, pixels);
    }
    return 1;
}

void kek_target_restore(KEK_engine* e) {
    if (!e || !e->target_active) {
        return;
    }
    e->fb = e->target_saved_fb;
    e->db = e->target_saved_db;
    e->w = e->target_saved_w;
    e->h = e->target_saved_h;
    e->view_valid = 0;
    e->scissor_x0 = e->scissor_y0 = 0;
    e->scissor_x1 = e->w;
    e->scissor_y1 = e->h;
    kek_arena_temp_release(&e->arena, e->target_temp_mark);
    e->target_handle = KEK_TEXTURE_HANDLE_INVALID;
    e->target_active = 0;
}

void kek_key_down(KEK_engine* e, uint16_t key) {
    KEK_KeyboardState* k = &e->keyboard;

    /* Only a transition is an edge: OS key repeat sends key_down again for a
       key that never went up. */
    if (key < KEK_SCANCODE_SIZE && !kek_keyboard_bit(k->held, key)) {
        k->held[key >> 3] |= (uint8_t)(1u << (key & 7u));
        k->pressed[key >> 3] |= (uint8_t)(1u << (key & 7u));
    }

    if (e->scene && e->scene->key_down) {
        e->scene->key_down(e->scene, e, key);
    }
}

void kek_key_up(KEK_engine* e, uint16_t key) {
    KEK_KeyboardState* k = &e->keyboard;

    /* A key_up for a key the engine never saw go down — held since before the
       window had focus, say — ends a press nobody was told about, so it is not
       reported as a release either. */
    if (kek_keyboard_bit(k->held, key)) {
        k->held[key >> 3] &= (uint8_t)~(1u << (key & 7u));
        k->released[key >> 3] |= (uint8_t)(1u << (key & 7u));
    }

    if (e->scene && e->scene->key_up) {
        e->scene->key_up(e->scene, e, key);
    }
}

int kek_key_held(const KEK_engine* e, uint16_t key) {
    return kek_keyboard_bit(e->keyboard.held, key);
}

int kek_key_pressed(const KEK_engine* e, uint16_t key) {
    return kek_keyboard_bit(e->keyboard.pressed, key);
}

int kek_key_released(const KEK_engine* e, uint16_t key) {
    return kek_keyboard_bit(e->keyboard.released, key);
}

static void kek_apply_scene_switch_(KEK_engine* e) {
    if (!e->next_scene || e->next_scene == e->scene) {
        e->next_scene = 0;
        return;
    }

    /* There may be no current scene to leave: kek_init() starts with none, so
       a kek_request_scene() before the first kek_set_scene() lands here with
       e->scene still null. kek_set_scene guards this; this did not. */
    if (e->scene && e->scene->exit) {
        e->scene->exit(e->scene, e);
    }

    e->scene = e->next_scene;
    e->next_scene = 0;

    if (e->scene->enter) {
        e->scene->enter(e->scene, e);
    }
}

float kek_frame_ms(const KEK_engine* e) {
    return e ? e->frame_ms : 0.f;
}

void kek_update(KEK_engine* e, float dt) {
    KEK_scene* s;

    /* Written as a rejection rather than `dt < 0.f` so a NaN — which compares
       false against everything — lands on 0 instead of passing straight through
       into the scene's positions. */
    if (!(dt > 0.f)) {
        dt = 0.f;
    }
    e->frame_ms = dt;
    if (dt > KEK_MAX_FRAME_MS) {
        dt = KEK_MAX_FRAME_MS;
    }

    KEK_PROFILE_NEXT_FRAME_(e);
    KEK_PROFILE_BEGIN_(e, KEK_PROFILE_UPDATE);
    s = e->scene;
    if (s && s->update) {
        s->update(s, e, dt);
    }
    KEK_PROFILE_END_(e, KEK_PROFILE_UPDATE);

    /* Before the switch, so that neither exit() nor the new scene's enter()
       sees edges the old scene's update has already had. Every event from here
       to the next kek_update() belongs to the next update. */
    kek_keyboard_consume_edges(e);
    kek_mouse_consume_edges_(e);
    kek_mouse_consume_motion_(e);

    kek_apply_scene_switch_(e);
}

void kek_render(KEK_engine* e) {
    /* A scene must restore its target before it returns. Recover the main
       frame if it does not, so a platform never presents the target's smaller
       buffer as though it were the screen. */
    KEK_PROFILE_BEGIN_(e, KEK_PROFILE_RENDER);
    kek_target_restore(e);
    kek_flush_buffers(e);

    KEK_scene* s = e->scene;
    if (s && s->render) {
        s->render(s, e);
    }
    kek_target_restore(e);
    KEK_PROFILE_END_(e, KEK_PROFILE_RENDER);
}
