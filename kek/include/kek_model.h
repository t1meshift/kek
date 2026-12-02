#ifndef KEK_MODEL_H
#define KEK_MODEL_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "kek_math.h"
#include "kek_texture.h"

#ifndef KEK_ENGINE_DEFINED
#define KEK_ENGINE_DEFINED
typedef struct KEK_engine KEK_engine;
#endif
#ifndef KEK_MODEL_HANDLE_DEFINED
#define KEK_MODEL_HANDLE_DEFINED
typedef uint32_t KEK_ModelHandle;
#endif
#define KEK_MODEL_HANDLE_INVALID ((KEK_ModelHandle)0u)
#ifndef KEK_MODEL_DEFINED
#define KEK_MODEL_DEFINED
typedef struct KEK_model KEK_model;
#endif

/* A position as a model keeps it: a byte an axis, which the model's scale and
   offset take back to float. Quake's MDL did the same, four times smaller than
   float, and like Quake's models these move by up to half a step as they turn:
   0.2% of the model's size along its longest axis. */
typedef struct KEK_model_vertex {
    uint8_t x, y, z;
} KEK_model_vertex;

/* Two bytes an axis, for what a byte is too coarse for: level geometry,
   where a room 64 units across would step in quarter units and open seams
   between pieces. 65,536 steps put the same room's within a thousandth. */
typedef struct KEK_model_vertex_wide {
    uint16_t x, y, z;
} KEK_model_vertex_wide;

/* Three indices into verts. */
typedef struct KEK_model_face {
    uint16_t a, b, c;
} KEK_model_face;

/* Three indices into uvs, one per corner, in the face's order. */
typedef struct KEK_model_face_uv {
    uint16_t a, b, c;
} KEK_model_face_uv;

/* A corner without a UV. A face with one is drawn untextured, in its colour. */
#define KEK_MODEL_UV_NONE 0xFFFFu

/* A frame's box: vertex i of frame f is at offset + scale * its stored steps.
   Every frame has its own (MD2 did the same), so a crouch or a fall does not
   spend the 256 steps of a box sized for every pose at once. */
typedef struct KEK_model_frame {
    KEK_FVec3 scale;
    KEK_FVec3 offset;
} KEK_model_frame;

/* A named run of frames. What follows a clip that does not loop — idle,
   walk — is the game's business: the clip only says it has finished. */
#define KEK_MODEL_CLIP_NAME 16
#define KEK_MODEL_CLIP_LOOP 1u
typedef struct KEK_model_clip {
    char name[KEK_MODEL_CLIP_NAME];   /* NUL-terminated */
    uint16_t first_frame;              /* into the model's frames */
    uint16_t frames_count;             /* at least 1 */
    float fps;                         /* above 0 */
    uint8_t flags;                     /* KEK_MODEL_CLIP_* */
    uint16_t first_event;              /* into the model's events */
    uint16_t events_count;
} KEK_model_clip;

/* A marked frame of a clip: a foot down, a blow landing, a shot. */
typedef struct KEK_model_event {
    char name[KEK_MODEL_CLIP_NAME];   /* NUL-terminated */
    uint16_t frame;                    /* within its clip, from 0 */
} KEK_model_event;

/* A tag: a named point that moves with the model, for what it holds — a
   weapon in a hand, a flash at a muzzle. Up to KEK_MODEL_TAGS_MAX a model. */
#define KEK_MODEL_TAGS_MAX 8
typedef struct KEK_model_tag {
    char name[KEK_MODEL_CLIP_NAME];   /* NUL-terminated */
} KEK_model_tag;

/* Where a tag is on one frame, in the model's space: a point in the tag's
   own space goes to position + rotation * point.

   The orientation is a matrix rather than Euler angles because a tag is only
   ever used composed with an instance's transform, and the draw path turns
   that transform's Euler angles into a matrix anyway: with the tag already a
   matrix, combining the two is one 3x3 multiply, then one angle extraction
   for the KEK_Transform3D handed back — once per held thing per frame. Euler
   in the file would add six sines and cosines to that and a convention for
   the exporter to get right; three axes are the same matrix by another name.
   36 bytes against 12, a few hundred bytes for a whole character. */
typedef struct KEK_model_tag_frame {
    KEK_FVec3 position;
    KEK_Mat3 rotation;   /* a rotation: orthonormal, determinant 1 */
} KEK_model_tag_frame;

/* No normals: flat shading derives a face's normal from its vertices at draw
   time, so a stored one would be 36 bytes per face that nothing reads.

   Every count is 16 bits, as in KMF, since a face addresses its vertices and
   UVs with 16-bit indices. The per-face arrays — face_colors and face_uvs —
   are either absent or faces_count long; colors_count and face_uvs_count say
   how many of their entries a model built by hand has filled. */
struct KEK_model {
    /* Exactly one of the two is set: verts for a byte an axis, verts_wide for
       two (KEK_MODEL_WIDE_VERTS). */
    KEK_model_vertex* verts;
    KEK_model_vertex_wide* verts_wide;
    /* Vertex i is at offset + scale * verts[i], axis by axis; the same with
       verts_wide[i]. The step is the box divided by 255 or by 65535. */
    KEK_FVec3 scale;
    KEK_FVec3 offset;
    KEK_model_face* faces;
    uint8_t* face_colors;
    /* The distinct UVs, shared between faces as the file shares them. */
    KEK_FVec2* uvs;
    KEK_model_face_uv* face_uvs;
    /* A handle rather than a KEK_texture*: the pool slot behind a raw pointer
       can never be released, and a stale handle is a detectable error where a
       dangling pointer is a corrupted triangle.

       The model does not own it: kek_model_destroy leaves it be. One that
       kek_file_model_load loaded is found by its path and may be shared
       with every other model naming the same KIF, so it lives by arena
       marks (kek_file_image.h); one set by hand is the setter's to destroy.
       kek_model_clone copies the handle. */
    KEK_TextureHandle texture;
    uint16_t verts_count;
    uint16_t faces_count;
    uint16_t colors_count;
    uint16_t uvs_count;
    uint16_t face_uvs_count;
    /* Animation. A model has frames_count poses of its vertices, 1 when it
       is not animated (0 in a model built by hand means the same). verts or
       verts_wide holds them all, frame f from index f * verts_count; frame
       0's box is scale and offset, and with more than one frame, frames has
       every frame's box, frame 0's included. Faces, UVs and colours are
       shared by every frame. */
    uint16_t frames_count;
    KEK_model_frame* frames;
    KEK_model_clip* clips;
    uint16_t clips_count;
    KEK_model_event* events;
    uint16_t events_count;
    /* tags_count tags (at most KEK_MODEL_TAGS_MAX), and where each is on
       every frame: tag t on frame f is tag_frames[f * tags_count + t]. */
    KEK_model_tag* tags;
    KEK_model_tag_frame* tag_frames;
    uint16_t tags_count;
    /* Under KEK_MODEL_VERTEX_SHADE, a brightness per vertex, verts_count of
       them, shared by every frame: 255 is the colour as it is and 0 the
       darkest row of the shading table, the scale kek_3d_set_light's ambient
       is on. The model is then drawn with these instead of the engine's
       light: no Lambert, nothing per face, the shade interpolated across each
       triangle and dithered as fog is. Null without the flag. Baked level
       light is what fills it (kek_level.h). */
    uint8_t* shades;
};

/* Which per-face arrays a model has beyond vertices and faces. */
#define KEK_MODEL_FACE_COLORS 1u
#define KEK_MODEL_FACE_UVS 2u
/* verts_wide instead of verts: two bytes an axis. Not a per-face array, but
   it is chosen at creation like them. */
#define KEK_MODEL_WIDE_VERTS 4u
/* shades: a brightness per vertex, which the draw takes instead of the
   engine's light. */
#define KEK_MODEL_VERTEX_SHADE 8u

/* A model with room for exactly this many vertices, faces and, under
   KEK_MODEL_FACE_UVS, UVs, zeroed, its counts set to the sizes asked for:
   colors_count and face_uvs_count are faces_count when the flag is there and
   0, with a null array, when it is not; uvs_count is 0 without the flag.
   Under KEK_MODEL_WIDE_VERTS verts is null and verts_wide is set; under
   KEK_MODEL_VERTEX_SHADE shades has verts_count bytes, zeroed. The
   storage comes from the engine's arena, all of it in one block, so the sizes
   have to be known up front — there is no growing a model later.
   KEK_MODEL_HANDLE_INVALID when the arena or the handle table is full. */
KEK_ModelHandle kek_model_create(KEK_engine* e, uint16_t verts_count, uint16_t faces_count, uint16_t uvs_count,
                                 unsigned flags);
/* The same with room for frames_count poses (at least 1), clips_count clips,
   events_count events and tags_count tags (at most KEK_MODEL_TAGS_MAX, each
   with a place on every frame), zeroed, and those counts set; frames is null
   for a single frame. The vertex array holds frames_count * verts_count
   vertices, which may pass 65,535: indices are 16 bits within one frame, not
   across them. kek_model_create is this with one frame, no clips and no
   tags. Tag frames start zeroed, not as the identity: a model built by hand
   sets their rotations. */
KEK_ModelHandle kek_model_create_animated(KEK_engine* e, uint16_t verts_count, uint16_t faces_count,
                                          uint16_t uvs_count, unsigned flags, uint16_t frames_count,
                                          uint16_t clips_count, uint16_t events_count, uint16_t tags_count);
/* A model of the source's size with the source's contents. Counts past
   faces_count for colours or face UVs are refused. */
KEK_ModelHandle kek_model_clone(KEK_engine* e, const KEK_model* source);
/* Sets the model's scale and offset to the box around positions, and its
   verts_count vertices to the nearest step inside it, 256 or 65,536 of them
   an axis. A position at either end of the box is stored exactly. positions has
   verts_count entries. A box with no depth along an axis gets a scale of 0
   there, and a position that is not a number comes out at the box's corner. */
void kek_model_quantise(KEK_model* model, const KEK_FVec3* positions);
/* The same for one frame: its box from positions, its vertices quantised into
   it. Frame 0 also sets scale and offset. Does nothing for a frame the model
   does not have. */
void kek_model_quantise_frame(KEK_model* model, uint16_t frame, const KEK_FVec3* positions);
/* The box of frame f; frame 0's for a model with one frame. */
KEK_model_frame kek_model_frame_box(const KEK_model* model, uint16_t frame);
/* Vertex index where the model puts it, back in float. */
KEK_FVec3 kek_model_position(const KEK_model* model, uint16_t index);
KEK_model* kek_model_get(KEK_engine* e, KEK_ModelHandle handle);
/* The model's storage goes back to the arena (kek_arena.h says when); its
   texture stays. Does nothing for the default cube or a stale handle. */
void kek_model_destroy(KEK_engine* e, KEK_ModelHandle handle);
KEK_ModelHandle kek_default_cube_model_handle(KEK_engine* e);

extern KEK_model KEK_CUBE_MODEL;

#ifdef __cplusplus
}
#endif

#endif // KEK_MODEL_H
