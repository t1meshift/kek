#ifndef KEK_FILE_MODEL_H
#define KEK_FILE_MODEL_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>
#include "kek.h"
#include "kek_macro.h"
#include "kek_math.h"
#include "kek_model.h"

#define KEK_FILEMODEL_INDEX_NONE (0xFFFFu)
/* The loader copies UV indices straight into KEK_model_face_uv. */
KEK_STATIC_ASSERT_DECL(kmf_index_none_is_model_uv_none, KEK_FILEMODEL_INDEX_NONE == KEK_MODEL_UV_NONE);

typedef enum KEK_FileModel_Flags {
    KEK_FILEMODEL_HAS_FACE_COLORS = 1 << 0,
    KEK_FILEMODEL_HAS_TEXTURE     = 1 << 1
} KEK_FileModel_Flags;

typedef struct KEK_FileModel_Header {
    char magic[4];             // "KMDL"
    uint16_t version;          // 1, or 2 followed by KEK_FileModel_AnimHeader
    uint16_t flags;
    uint16_t vertices_count;
    uint16_t faces_count;
    uint16_t normals_count;
    uint16_t uv_count;
    uint16_t reserved;
    uint8_t texture_name_size; // including \0
} KEK_FileModel_Header;

typedef KEK_FVec3 KEK_FileModel_Vertex;
typedef KEK_FVec3 KEK_FileModel_Normal;
typedef KEK_FVec2 KEK_FileModel_UV;
typedef struct KEK_FileModel_FaceVertex {
    uint16_t vertex;
    uint16_t normal;
    uint16_t uv;
} KEK_FileModel_FaceVertex;
typedef struct KEK_FileModel_Face {
    KEK_FileModel_FaceVertex v[3];
} KEK_FileModel_Face;

/* KMF is read straight into these structs — the header with a single
   read(sizeof(hdr)), the arrays with one read each — so their in-memory layout
   *is* the on-disk layout, and the padding a compiler is free to insert is what
   would break it. The numbers below are the format, and they have to keep
   matching KMDL_HEADER_STRUCT = "<4sHHHHHHHBx" and its neighbours in
   scripts/obj_to_kmf.py, where they are written. See docs/formats.md.

   Nothing here checks byte order or float representation; the format is
   little-endian IEEE-754 binary32 and a big-endian target will need a
   conversion pass rather than a wider assert. */
KEK_STATIC_ASSERT_DECL(kmf_header_size, sizeof(KEK_FileModel_Header) == 20);
KEK_STATIC_ASSERT_DECL(kmf_header_magic, offsetof(KEK_FileModel_Header, magic) == 0);
KEK_STATIC_ASSERT_DECL(kmf_header_version, offsetof(KEK_FileModel_Header, version) == 4);
KEK_STATIC_ASSERT_DECL(kmf_header_flags, offsetof(KEK_FileModel_Header, flags) == 6);
KEK_STATIC_ASSERT_DECL(kmf_header_verts, offsetof(KEK_FileModel_Header, vertices_count) == 8);
KEK_STATIC_ASSERT_DECL(kmf_header_faces, offsetof(KEK_FileModel_Header, faces_count) == 10);
KEK_STATIC_ASSERT_DECL(kmf_header_normals, offsetof(KEK_FileModel_Header, normals_count) == 12);
KEK_STATIC_ASSERT_DECL(kmf_header_uvs, offsetof(KEK_FileModel_Header, uv_count) == 14);
KEK_STATIC_ASSERT_DECL(kmf_header_reserved, offsetof(KEK_FileModel_Header, reserved) == 16);
KEK_STATIC_ASSERT_DECL(kmf_header_texname, offsetof(KEK_FileModel_Header, texture_name_size) == 18);

KEK_STATIC_ASSERT_DECL(kmf_vertex_size, sizeof(KEK_FileModel_Vertex) == 12);
KEK_STATIC_ASSERT_DECL(kmf_normal_size, sizeof(KEK_FileModel_Normal) == 12);
KEK_STATIC_ASSERT_DECL(kmf_uv_size, sizeof(KEK_FileModel_UV) == 8);

KEK_STATIC_ASSERT_DECL(kmf_facevertex_size, sizeof(KEK_FileModel_FaceVertex) == 6);
KEK_STATIC_ASSERT_DECL(kmf_facevertex_vertex, offsetof(KEK_FileModel_FaceVertex, vertex) == 0);
KEK_STATIC_ASSERT_DECL(kmf_facevertex_normal, offsetof(KEK_FileModel_FaceVertex, normal) == 2);
KEK_STATIC_ASSERT_DECL(kmf_facevertex_uv, offsetof(KEK_FileModel_FaceVertex, uv) == 4);
KEK_STATIC_ASSERT_DECL(kmf_face_size, sizeof(KEK_FileModel_Face) == 18);

/* Version 2 adds animation: this header right after the version 1 header,
   then the version 1 body (frame 0), then frames 1 onward (vertices_count
   KEK_FileModel_Vertex each), clips_count clips, events_count events,
   tags_count tags and frames_count * tags_count tag frames, frame by frame.
   Written by scripts/blender_to_kmf.py; see docs/formats.md. */
typedef struct KEK_FileModel_AnimHeader {
    uint16_t frames_count;   /* at least 1 */
    uint16_t clips_count;
    uint16_t events_count;
    uint16_t tags_count;     /* at most KEK_MODEL_TAGS_MAX; 0 in files from before tags */
} KEK_FileModel_AnimHeader;

#define KEK_FILEMODEL_CLIP_LOOP 1u

typedef struct KEK_FileModel_Clip {
    char name[16];           /* NUL-terminated, NUL-padded */
    uint16_t first_frame;
    uint16_t frames_count;
    float fps;
    uint8_t flags;           /* KEK_FILEMODEL_CLIP_* */
    uint8_t reserved0;
    uint16_t first_event;
    uint16_t events_count;
    uint16_t reserved1;
} KEK_FileModel_Clip;

typedef struct KEK_FileModel_Event {
    char name[16];           /* NUL-terminated, NUL-padded */
    uint16_t frame;          /* within the clip whose range holds this event */
    uint16_t reserved;
} KEK_FileModel_Event;

typedef struct KEK_FileModel_Tag {
    char name[16];           /* NUL-terminated, NUL-padded, not empty, unique in the model */
} KEK_FileModel_Tag;

/* A tag on one frame, in kek's space: a point p in the tag's space is at
   position + rotation * p in the model's. rotation is row-major, as
   KEK_Mat3, and a rotation: rows of length 1 and at right angles to each
   other within 1/100, determinant positive. */
typedef struct KEK_FileModel_TagFrame {
    float position[3];
    float rotation[9];
} KEK_FileModel_TagFrame;

KEK_STATIC_ASSERT_DECL(kmf_anim_header_size, sizeof(KEK_FileModel_AnimHeader) == 8);
KEK_STATIC_ASSERT_DECL(kmf_anim_header_tags, offsetof(KEK_FileModel_AnimHeader, tags_count) == 6);
KEK_STATIC_ASSERT_DECL(kmf_tag_size, sizeof(KEK_FileModel_Tag) == 16);
KEK_STATIC_ASSERT_DECL(kmf_tag_frame_size, sizeof(KEK_FileModel_TagFrame) == 48);
KEK_STATIC_ASSERT_DECL(kmf_tag_frame_rotation, offsetof(KEK_FileModel_TagFrame, rotation) == 12);
KEK_STATIC_ASSERT_DECL(kmf_tag_name_fits, sizeof(((KEK_FileModel_Tag*)0)->name) == KEK_MODEL_CLIP_NAME);
KEK_STATIC_ASSERT_DECL(kmf_clip_size, sizeof(KEK_FileModel_Clip) == 32);
KEK_STATIC_ASSERT_DECL(kmf_clip_first_frame, offsetof(KEK_FileModel_Clip, first_frame) == 16);
KEK_STATIC_ASSERT_DECL(kmf_clip_frames, offsetof(KEK_FileModel_Clip, frames_count) == 18);
KEK_STATIC_ASSERT_DECL(kmf_clip_fps, offsetof(KEK_FileModel_Clip, fps) == 20);
KEK_STATIC_ASSERT_DECL(kmf_clip_flags, offsetof(KEK_FileModel_Clip, flags) == 24);
KEK_STATIC_ASSERT_DECL(kmf_clip_first_event, offsetof(KEK_FileModel_Clip, first_event) == 26);
KEK_STATIC_ASSERT_DECL(kmf_clip_events, offsetof(KEK_FileModel_Clip, events_count) == 28);
KEK_STATIC_ASSERT_DECL(kmf_event_size, sizeof(KEK_FileModel_Event) == 20);
KEK_STATIC_ASSERT_DECL(kmf_event_frame, offsetof(KEK_FileModel_Event, frame) == 16);
KEK_STATIC_ASSERT_DECL(kmf_clip_name_fits, sizeof(((KEK_FileModel_Clip*)0)->name) == KEK_MODEL_CLIP_NAME);

/*
Loads a model into the engine model pool and returns a handle. KMF version 1
is one pose; version 2 adds frames, clips, events and tags. A textured
model's KIF goes through kek_file_image_load, so it is shared with whatever
else loaded that path and outlives kek_model_destroy, until a release.
*/
KEK_ModelHandle kek_file_model_load(KEK_engine* e, const char* path);

#ifdef __cplusplus
}
#endif

#endif // KEK_FILE_MODEL_H
