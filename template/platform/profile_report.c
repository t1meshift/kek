#include "profile_report.h"

#include <string.h>

void profile_report_init(ProfileReport* r) {
    memset(r, 0, sizeof *r);
}

void profile_report_add(ProfileReport* r, const KEK_ProfileFrame* frame) {
    kek_profile_frame_add(&r->total, frame);
    ++r->frames;
    kek_profile_frame_add(&r->window, frame);
    if (++r->window_frames == PROFILE_REPORT_WINDOW) {
        if (r->windows_count < PROFILE_REPORT_WINDOWS) {
            r->windows[r->windows_count++] = r->window;
        }
        memset(&r->window, 0, sizeof r->window);
        r->window_frames = 0;
    }
}

/* Render's own stages, which leave the rest of it to the game. */
static float profile_report_render_parts_(const KEK_ProfileFrame* f) {
    return f->ms[KEK_PROFILE_LEVEL_WALK] + f->ms[KEK_PROFILE_LEVEL_DRAW] + f->ms[KEK_PROFILE_ENTITIES]
           + f->ms[KEK_PROFILE_SPRITES] + f->ms[KEK_PROFILE_SKY] + f->ms[KEK_PROFILE_HUD];
}

static void profile_report_average_(const KEK_ProfileFrame* f, double n, FILE* out) {
    const KEK_ProfileCounters* c = &f->counters;
    double drawn = ((double)c->faces - c->faces_out_of_depth - c->faces_off_screen - c->faces_back
                    - c->faces_clipped) / n;

    (void)fprintf(out, "frame %.2f ms: update %.2f, render %.2f, present %.2f\n", f->frame_ms / n,
                  f->ms[KEK_PROFILE_UPDATE] / n, f->ms[KEK_PROFILE_RENDER] / n, f->ms[KEK_PROFILE_PRESENT] / n);
    (void)fprintf(out, "render: level walk %.2f, level draw %.2f, entities %.2f, sprites %.2f, sky %.2f, hud %.2f, "
                  "rest %.2f\n",
                  f->ms[KEK_PROFILE_LEVEL_WALK] / n, f->ms[KEK_PROFILE_LEVEL_DRAW] / n,
                  f->ms[KEK_PROFILE_ENTITIES] / n, f->ms[KEK_PROFILE_SPRITES] / n, f->ms[KEK_PROFILE_SKY] / n,
                  f->ms[KEK_PROFILE_HUD] / n, (f->ms[KEK_PROFILE_RENDER] - profile_report_render_parts_(f)) / n);
    /* The fine stages nest, so the parts are differences (kek_profile.h). */
    (void)fprintf(out, "in the draws: models %.2f, transform %.2f, faces %.2f%s\n",
                  (f->ms[KEK_PROFILE_LEVEL_DRAW] + f->ms[KEK_PROFILE_ENTITIES] - f->ms[KEK_PROFILE_TRANSFORM]
                   - f->ms[KEK_PROFILE_FACES]) / n,
                  f->ms[KEK_PROFILE_TRANSFORM] / n, f->ms[KEK_PROFILE_FACES] / n,
                  f->ms[KEK_PROFILE_FACES] > 0.f ? "" : " (fine timing off)");
    (void)fprintf(out, "in the faces: culling %.2f, clip %.2f, triangles %.2f\n",
                  (f->ms[KEK_PROFILE_FACES] - f->ms[KEK_PROFILE_CLIP] - f->ms[KEK_PROFILE_TRIANGLES]) / n,
                  f->ms[KEK_PROFILE_CLIP] / n, f->ms[KEK_PROFILE_TRIANGLES] / n);
    (void)fprintf(out, "in the triangles: setup %.2f, edges %.2f, spans %.2f\n",
                  (f->ms[KEK_PROFILE_TRIANGLES] - f->ms[KEK_PROFILE_RASTER]) / n,
                  (f->ms[KEK_PROFILE_RASTER] - f->ms[KEK_PROFILE_SPANS]) / n, f->ms[KEK_PROFILE_SPANS] / n);
    (void)fprintf(out, "models %.1f (%.1f culled whole), vertices %.0f, sprites drawn %.1f\n", c->models / n,
                  c->models_culled / n, c->vertices / n, c->sprites / n);
    (void)fprintf(out, "faces %.0f: out of depth %.0f, off screen or backwards %.0f, back %.0f, clipped %.0f, "
                  "drawn whole %.0f\n", c->faces / n, c->faces_out_of_depth / n, c->faces_off_screen / n,
                  c->faces_back / n, c->faces_clipped / n, drawn);
    (void)fprintf(out, "triangles %.0f: dissolved %.0f, empty %.0f, flat %.0f, affine %.0f, perspective %.0f\n",
                  c->triangles / n, c->triangles_dissolved / n, c->triangles_empty / n, c->triangles_flat / n,
                  c->triangles_affine / n, c->triangles_perspective / n);
    (void)fprintf(out, "rows %.0f, divides %.0f\n", c->rows / n, c->divides / n);
    (void)fprintf(out, "%-16s %9s %9s %9s %9s\n", "loop", "spans", "tested", "written", "rejected");
    for (int i = 0; i < KEK_PROFILE_LOOPS; ++i) {
        if (c->spans[i] == 0) {
            continue;
        }
        (void)fprintf(out, "%-16s %9.0f %9.0f %9.0f %9.0f\n", kek_profile_loop_name(i), c->spans[i] / n,
                      c->pixels_tested[i] / n, c->pixels_written[i] / n,
                      ((double)c->pixels_tested[i] - c->pixels_written[i]) / n);
    }
    (void)fprintf(out, "level: rooms walked %.1f, seen %.1f, portals tested %.1f, passed %.1f, room models %.1f\n",
                  c->rooms_walked / n, c->rooms_seen / n, c->portals_tested / n, c->portals_passed / n,
                  c->room_models / n);
    (void)fprintf(out, "sky: rows %.0f, segments %.0f; clock reads %.0f\n", c->sky_rows / n, c->sky_segments / n,
                  c->clock_reads / n);
}

static uint32_t profile_report_sum_(const uint32_t counts[KEK_PROFILE_LOOPS]) {
    uint32_t n = 0;
    for (int i = 0; i < KEK_PROFILE_LOOPS; ++i) {
        n += counts[i];
    }
    return n;
}

void profile_report_print(const ProfileReport* r, FILE* out, const char* note) {
    const double w = (double)PROFILE_REPORT_WINDOW;

    if (note) {
        (void)fprintf(out, "%s\n", note);
    }
    if (r->frames == 0) {
        (void)fprintf(out, "no frames\n");
        return;
    }
    (void)fprintf(out, "%lu frames; a frame on average, ms and counts:\n", r->frames);
    profile_report_average_(&r->total, (double)r->frames, out);
    if (r->windows_count == 0) {
        return;
    }
    (void)fprintf(out, "\nwindows of %u frames, a frame on average:\n", PROFILE_REPORT_WINDOW);
    /* setup, edges and spans are the triangles' parts, zero with fine
       timing off. */
    (void)fprintf(out, "%4s %7s %6s %7s %5s %7s %6s %5s %5s %5s %6s %6s %6s %6s %6s %7s %7s\n", "", "frame",
                  "update", "render", "walk", "draw", "ents", "sprs", "sky", "hud", "pres", "setup", "edges",
                  "spans", "tris", "tested", "written");
    for (unsigned i = 0; i < r->windows_count; ++i) {
        const KEK_ProfileFrame* f = &r->windows[i];
        (void)fprintf(out, "%4u %7.2f %6.2f %7.2f %5.2f %7.2f %6.2f %5.2f %5.2f %5.2f %6.2f %6.2f %6.2f %6.2f %6.0f "
                      "%7.0f %7.0f\n", i + 1,
                      f->frame_ms / w, f->ms[KEK_PROFILE_UPDATE] / w, f->ms[KEK_PROFILE_RENDER] / w,
                      f->ms[KEK_PROFILE_LEVEL_WALK] / w, f->ms[KEK_PROFILE_LEVEL_DRAW] / w,
                      f->ms[KEK_PROFILE_ENTITIES] / w, f->ms[KEK_PROFILE_SPRITES] / w, f->ms[KEK_PROFILE_SKY] / w,
                      f->ms[KEK_PROFILE_HUD] / w,
                      f->ms[KEK_PROFILE_PRESENT] / w,
                      (f->ms[KEK_PROFILE_TRIANGLES] - f->ms[KEK_PROFILE_RASTER]) / w,
                      (f->ms[KEK_PROFILE_RASTER] - f->ms[KEK_PROFILE_SPANS]) / w, f->ms[KEK_PROFILE_SPANS] / w,
                      f->counters.triangles / w,
                      profile_report_sum_(f->counters.pixels_tested) / w,
                      profile_report_sum_(f->counters.pixels_written) / w);
    }
}
