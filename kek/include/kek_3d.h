#ifndef KEK_3D_H
#define KEK_3D_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "kek.h"
#include "kek_math.h"
#include "kek_texture.h"

#ifndef KEK_MODEL_DEFINED
#define KEK_MODEL_DEFINED
typedef struct KEK_model KEK_model;
#endif

extern KEK_camera KEK_DEFAULT_CAMERA;

/* Default-camera depth scale. begin_view uses 65535 * camera.near_plane;
   direct triangle calls use the current view's scale, or this before one. */
#define KEK_3D_DEPTH_SCALE 6553.5f

typedef struct KEK_Transform3D {
    KEK_FVec3 position;
    KEK_FVec3 rotation;
    KEK_FVec3 scale;
} KEK_Transform3D;

typedef struct KEK_3D_ProjectedVertex {
    KEK_IVec2 screen;
    float depth;
    float inv_z;
    float u_over_z;
    float v_over_z;
    /* How far down the shading palette this vertex sits, in levels: 0 is the
       colour as it is, KEK_PALETTE_SHADING_LEVELS - 1 the darkest row. The
       rasterisers interpolate it, dither between neighbouring rows and clamp
       it to that range. kek_3d_draw_model fills it from the engine's light;
       anyone building vertices by hand sets 0 to draw unshaded. */
    float shade;
    /* Fog coverage, independent of shade: 0 keeps the lit pixel, 1 uses the
       engine's fog colour. It is interpolated with perspective correction
       and clamped per pixel. Direct triangle callers set this explicitly. */
    float fog;
} KEK_3D_ProjectedVertex;

KEK_FVec3 kek_3d_rotate(KEK_FVec3 p, KEK_FVec3 rotate);
KEK_FVec3 kek_3d_translate(KEK_FVec3 p, KEK_FVec3 delta);
KEK_FVec3 kek_3d_world_to_view(KEK_FVec3 p, KEK_camera* camera);
char kek_3d_is_in_front(KEK_FVec3 p, KEK_camera camera);
char kek_3d_is_in_depth_range(KEK_FVec3 p, KEK_camera* camera);
KEK_FVec2 kek_3d_project(KEK_FVec3 p);
KEK_FVec2 kek_3d_project_camera(KEK_FVec3 p, KEK_camera* camera, float aspect_ratio);
/* Returns 0 without modifying out_vertex for an invalid camera, a point
   outside the depth range, or a non-finite/out-of-range projection.
   The safe screen range is [-1048576, 1048576] on each axis. A successful
   projection sets shade and fog to zero; direct callers may then set them. */
char kek_3d_project_vertex(KEK_engine* engine, KEK_camera* camera, KEK_FVec3 p, KEK_3D_ProjectedVertex *out_vertex);
/* Direct triangle calls (including textured and border) reject screen
   coordinates outside [-1048576, 1048576] before integer edge arithmetic.
   Model drawing instead clips extreme projections to preserve visible faces. */
void kek_3d_triangle(KEK_engine* engine, KEK_3D_ProjectedVertex vertices[3], uint8_t color_fill);
void kek_3d_triangle_textured(KEK_engine* engine, KEK_3D_ProjectedVertex vertices[3], const KEK_texture* texture);
void kek_3d_triangle_border(KEK_engine* engine, KEK_3D_ProjectedVertex vertices[3], uint8_t color_fill, uint8_t color_border);
void kek_3d_blit_vertex(KEK_engine* engine, KEK_3D_ProjectedVertex vertex, uint8_t pixel);
/* The light kek_3d_draw_model shades with — see KEK_light. direction is
   where the light travels, in world space, and is normalised here; a zero
   direction leaves only ambient. ambient is clamped to [0, 1], NaN to 0.
   Fog replaces lit pixels with the palette index set by
   kek_3d_set_fog_color, starting at view depth start and fully covering them
   at end. Model fog is off unless end > start; direct triangle callers supply
   coverage in each vertex. The default fog colour is palette index 0. */
void kek_3d_set_light(KEK_engine* engine, KEK_FVec3 direction, float ambient);
/* How bright a face turned straight at the light is, 0..1 (NaN to 1), 1 at
   init: below 1 every face of a model is that much darker, for a model in a
   dim room. kek_3d_set_light leaves it alone. A face of brightness b is
   drawn at shade (1 - b) * (KEK_PALETTE_SHADING_LEVELS - 1), so 0 is the
   darkest row of the table, not black. */
void kek_3d_set_light_brightness(KEK_engine* engine, float brightness);
void kek_3d_set_fog(KEK_engine* engine, float start, float end);
void kek_3d_set_fog_color(KEK_engine* engine, uint8_t color);
/* Prepare a view after binding its render target, before drawing models.
   Returns 0 and invalidates the view for invalid camera parameters. Rebind a
   view after restoring a target, even if its camera is unchanged. */
int kek_3d_begin_view(KEK_engine* e, const KEK_camera* camera);
/* Transform.scale is component-wise in model space, before rotation. A
   negative component mirrors the model. Invalid transforms and non-finite
   transformed vertices draw nothing. Far-plane rejection drops only faces
   wholly beyond far.

   A model with shades (KEK_MODEL_VERTEX_SHADE) takes each vertex's shade
   from them instead of a face's from the light: shade (255 - byte) / 255 *
   (KEK_PALETTE_SHADING_LEVELS - 1) at each corner, interpolated across the
   triangle as fog is, clipped faces included. The light is not looked at,
   so baked level light costs nothing per light; a triangle whose corners
   differ takes the rasteriser's stepped-shade spans, a little dearer a pixel
   than a uniform shade. */
void kek_3d_draw_model(KEK_engine* e, KEK_model* model, KEK_Transform3D transform);
/* One frame of an animated model, 0 to frames_count - 1; kek_3d_draw_model
   is frame 0. A frame the model does not have draws nothing.
   kek_anim_frame (kek_anim.h) says which frame a playing clip is on. */
void kek_3d_draw_model_frame(KEK_engine* e, KEK_model* model, uint16_t frame, KEK_Transform3D transform);

#ifdef __cplusplus
}
#endif

#endif // KEK_3D_H
