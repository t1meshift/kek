/* Baked level light (kek_level.h): the bake, the grid cut it chooses, the
   lit models kek_level_build makes of it, and how they and the models
   standing in a room are drawn.

   The bake is checked on small scenes whose answers are known: a box
   between a light and the floor leaves the floor behind it at the ambient
   exactly, and a point the light reaches gets what the formula in
   kek_level.h says; sides the light does not vary across are not cut; the
   bytes are the same on a second bake and as many as the models' vertices.
   The cut is checked for what it must not do, which is leave a T: no vertex
   of any model may lie inside an edge of any triangle, across models and
   between sides cut and not. That is the property that keeps the
   rasteriser from cracking a seam open; test_level's sweep checks the same
   on the frame itself. */

#include <math.h>
#include <string.h>
#include "unity.h"
#include "kek.h"
#include "kek_3d.h"
#include "kek_arena.h"
#include "kek_entity.h"
#include "kek_level.h"
#include "kek_model.h"
#include "test_support.h"

static KEK_engine e;
static KEK_Level level;

#define AMBIENT 0.1f
#define AMBIENT_BYTE 26u /* 0.1 * 255, rounded */

void setUp(void) {
    kek_test_init(&e);
    kek_test_frame_attach(&e, KEK_TEST_WIDTH, KEK_TEST_HEIGHT);
}

void tearDown(void) {
}

static KEK_Brush brush(float x0, float y0, float z0, float x1, float y1, float z1, uint8_t color, uint8_t sides) {
    KEK_Brush b;
    b.box.min = (KEK_FVec3){x0, y0, z0};
    b.box.max = (KEK_FVec3){x1, y1, z1};
    b.color = color;
    b.sides = sides;
    return b;
}

/* ---- The scene ----

   One room 16 x 4 x 16: a floor, a ceiling, four walls standing on the
   floor's edges, a pillar from floor to ceiling east of the middle and
   south, a small box too small for the grid to cross, and far outside,
   beyond the light, a block it does not reach. One light east of the
   pillar and in line with it along z = -4, low, so that the pillar's
   shadow falls west along that line. */

#define BRUSHES 9
enum { FLOOR, CEILING, WEST, EAST, SOUTH, NORTH, PILLAR, SMALL, FAR };

static KEK_Brush brushes[BRUSHES];
static KEK_LevelRoomDesc room;
static KEK_LevelDesc desc;
static KEK_LevelLight light;
static KEK_LevelLighting lighting;
static uint8_t cuts[BRUSHES];
static uint8_t shades[16384];
static KEK_LevelRoomLight room_lights[1];
static KEK_LevelBaked baked;

static void scene(void) {
    brushes[FLOOR] = brush(-8.f, -0.5f, -8.f, 8.f, 0.f, 8.f, 20, KEK_BRUSH_POS_Y);
    brushes[CEILING] = brush(-8.f, 4.f, -8.f, 8.f, 4.5f, 8.f, 8, KEK_BRUSH_NEG_Y);
    brushes[WEST] = brush(-8.5f, 0.f, -8.f, -8.f, 4.f, 8.f, 7, 0);
    brushes[EAST] = brush(8.f, 0.f, -8.f, 8.5f, 4.f, 8.f, 7, 0);
    brushes[SOUTH] = brush(-8.5f, 0.f, -8.5f, 8.5f, 4.f, -8.f, 7, 0);
    brushes[NORTH] = brush(-8.5f, 0.f, 8.f, 8.5f, 4.f, 8.5f, 7, 0);
    brushes[PILLAR] = brush(1.f, 0.f, -5.f, 2.f, 4.f, -3.f, 12, 0);
    brushes[SMALL] = brush(4.25f, 0.f, 3.25f, 4.75f, 0.5f, 3.75f, 14, 0);
    brushes[FAR] = brush(40.f, 0.f, 40.f, 44.f, 4.f, 44.f, 7, 0);

    memset(&room, 0, sizeof(room));
    room.models[0].brushes = brushes;
    room.models[0].count = BRUSHES;
    room.models[0].texture = KEK_TEXTURE_HANDLE_INVALID;
    room.volume[0] = (KEK_AABB){{-8.f, 0.f, -8.f}, {8.f, 4.f, 8.f}};
    room.volume_count = 1;

    memset(&desc, 0, sizeof(desc));
    desc.rooms = &room;
    desc.rooms_count = 1;
    desc.spawn = (KEK_FVec3){0.f, 0.f, -4.f};

    light.position = (KEK_FVec3){4.f, 2.f, -4.f};
    light.brightness = 2.f;
    light.radius = 20.f;
    memset(&lighting, 0, sizeof(lighting));
    lighting.lights = &light;
    lighting.lights_count = 1;
    lighting.ambient = AMBIENT;
    /* The points the tests look at are on a 2-unit grid, whatever the
       default step is. */
    lighting.grid = 2.f;
}

static void out_buffers(KEK_LevelBaked* out, uint8_t* c, uint8_t* s, uint32_t s_room, KEK_LevelRoomLight* r) {
    memset(out, 0, sizeof(*out));
    out->cuts = c;
    out->cuts_count = BRUSHES;
    out->shades = s;
    out->shades_count = s_room;
    out->rooms = r;
    out->rooms_count = 1;
}

static void bake_ok(void) {
    scene();
    out_buffers(&baked, cuts, shades, sizeof(shades), room_lights);
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_OK, kek_level_bake_light(&desc, &lighting, &baked, 0));
}

static void build_lit(void) {
    bake_ok();
    desc.baked = &baked;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_OK, kek_level_build(&e, &level, &desc));
}

static KEK_model* room_model(void) {
    KEK_model* m = kek_model_get(&e, level.rooms[0].models[0]);
    TEST_ASSERT_NOT_NULL(m);
    return m;
}

static int near_point(KEK_FVec3 a, KEK_FVec3 b) {
    return fabsf(a.x - b.x) < 1e-3f && fabsf(a.y - b.y) < 1e-3f && fabsf(a.z - b.z) < 1e-3f;
}

/* The shade of the floor's vertex at p, which only a face facing up uses:
   the first vertex there that a triangle facing up has. */
static int floor_shade(KEK_FVec3 p) {
    KEK_model* m = room_model();
    for (uint16_t f = 0; f < m->faces_count; ++f) {
        uint16_t v[3] = {m->faces[f].a, m->faces[f].b, m->faces[f].c};
        KEK_FVec3 q[3];
        for (int k = 0; k < 3; ++k) {
            q[k] = kek_model_position(m, v[k]);
        }
        if (fabsf(q[0].y) > 1e-3f || fabsf(q[1].y) > 1e-3f || fabsf(q[2].y) > 1e-3f || m->face_colors[f] != 20) {
            continue;
        }
        for (int k = 0; k < 3; ++k) {
            if (near_point(q[k], p)) {
                return m->shades[v[k]];
            }
        }
    }
    TEST_FAIL_MESSAGE("no floor vertex there");
    return -1;
}

/* ---- The bake ---- */

static void test_a_pillar_casts_a_shadow(void) {
    /* Behind the pillar from the light, and as far from it the other way
       round: the same distance, the same angle. */
    KEK_FVec3 behind = {-2.f, 0.f, -4.f}, open = {4.f, 0.f, 2.f};
    double d = sqrt(36.0 + 4.0);
    double expected = (AMBIENT + 2.0 * (1.0 - d / 20.0) * (2.0 / d)) * 255.0;

    build_lit();
    TEST_ASSERT_TRUE_MESSAGE((cuts[FLOOR] & KEK_BRUSH_POS_Y) != 0, "the floor is lit unevenly and not cut");
    TEST_ASSERT_EQUAL_INT(AMBIENT_BYTE, floor_shade(behind));
    TEST_ASSERT_INT_WITHIN(1, (int)(expected + 0.5), floor_shade(open));
    /* Under the light, as bright as it gets. */
    TEST_ASSERT_EQUAL_INT(255, floor_shade((KEK_FVec3){4.f, 0.f, -4.f}));
}

static void test_the_shadow_is_soft_at_its_edge(void) {
    /* The line from the light's middle to here grazes the pillar's corner,
       so some of the ball shows and some does not. */
    KEK_FVec3 edge = {-4.f, 0.f, 0.f};
    double d = sqrt(64.0 + 4.0 + 16.0);
    int unshadowed = (int)((AMBIENT + 2.0 * (1.0 - d / 20.0) * (2.0 / d)) * 255.0 + 0.5);
    int shade;

    build_lit();
    shade = floor_shade(edge);
    TEST_ASSERT_TRUE(shade > (int)AMBIENT_BYTE + 5);
    TEST_ASSERT_TRUE(shade < unshadowed - 5);
}

static void test_a_side_lit_evenly_is_not_cut(void) {
    bake_ok();
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(0, cuts[FAR], "a block no light reaches is cut");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(0, cuts[SMALL], "a side the grid does not cross is cut");
    /* The walls' tops face up, away from a light below them. */
    TEST_ASSERT_EQUAL_UINT8(0, cuts[WEST] & KEK_BRUSH_POS_Y);
    TEST_ASSERT_EQUAL_UINT8(0, cuts[WEST] & KEK_BRUSH_NEG_X);
    TEST_ASSERT_TRUE((cuts[WEST] & KEK_BRUSH_POS_X) != 0);
    TEST_ASSERT_TRUE((cuts[CEILING] & KEK_BRUSH_NEG_Y) != 0);
    for (int b = 0; b < BRUSHES; ++b) {
        TEST_ASSERT_TRUE(cuts[b] <= KEK_BRUSH_ALL);
    }
}

static void test_the_bake_is_the_same_twice(void) {
    static uint8_t cuts2[BRUSHES], shades2[sizeof(shades)];
    KEK_LevelRoomLight rooms2[1];
    KEK_LevelBaked again;

    bake_ok();
    out_buffers(&again, cuts2, shades2, sizeof(shades2), rooms2);
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_OK, kek_level_bake_light(&desc, &lighting, &again, 0));
    TEST_ASSERT_EQUAL_UINT32(baked.shades_count, again.shades_count);
    TEST_ASSERT_EQUAL_MEMORY(cuts, cuts2, sizeof(cuts));
    TEST_ASSERT_EQUAL_MEMORY(shades, shades2, baked.shades_count);
    TEST_ASSERT_EQUAL_MEMORY(room_lights, rooms2, sizeof(rooms2));
    TEST_ASSERT_EQUAL_FLOAT(2.f, baked.grid);
}

/* With no step of its own, a level is cut on the default grid. */
static void test_a_level_without_a_grid_takes_the_default(void) {
    scene();
    lighting.grid = 0.f;
    out_buffers(&baked, cuts, shades, sizeof(shades), room_lights);
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_OK, kek_level_bake_light(&desc, &lighting, &baked, 0));
    TEST_ASSERT_EQUAL_FLOAT(KEK_LEVEL_GRID, baked.grid);
}

static void test_counts_match_and_the_models_carry_the_bytes(void) {
    KEK_model* m;
    build_lit();
    m = room_model();
    TEST_ASSERT_EQUAL_UINT32(baked.shades_count, m->verts_count);
    TEST_ASSERT_NOT_NULL(m->shades);
    TEST_ASSERT_EQUAL_MEMORY(shades, m->shades, baked.shades_count);
    TEST_ASSERT_EQUAL_UINT8(1, level.rooms[0].lit);
    TEST_ASSERT_EQUAL_MEMORY(&room_lights[0], &level.rooms[0].light, sizeof(KEK_LevelRoomLight));
    TEST_ASSERT_EQUAL_UINT32(BRUSHES, level.solids_count);
}

/* The cut costs triangles where light varies and none elsewhere: the lit
   model has more, the block far off as many as unlit. */
static void test_the_cut_adds_triangles_only_where_it_cuts(void) {
    KEK_model* lit;
    KEK_model* plain;
    KEK_ModelHandle far;
    KEK_BrushCutList list = {&brushes[FAR], 1, &cuts[FAR]};
    uint8_t far_shades[64];

    build_lit();
    lit = room_model();
    plain = kek_model_get(&e, kek_brush_model(&e, brushes, BRUSHES, KEK_TEXTURE_HANDLE_INVALID, 1.f));
    TEST_ASSERT_NOT_NULL(plain);
    TEST_ASSERT_TRUE(lit->faces_count > plain->faces_count);
    /* Uncut and alone: twelve triangles, and four vertices a side of its own. */
    memset(far_shades, 0, sizeof(far_shades));
    far = kek_brush_model_lit(&e, &list, &list, 1, KEK_LEVEL_GRID, far_shades, 24, KEK_TEXTURE_HANDLE_INVALID, 1.f);
    TEST_ASSERT_NOT_NULL(kek_model_get(&e, far));
    TEST_ASSERT_EQUAL_UINT16(12, kek_model_get(&e, far)->faces_count);
    /* A count that is not the model's is refused. */
    TEST_ASSERT_EQUAL_UINT32(KEK_MODEL_HANDLE_INVALID,
                             kek_brush_model_lit(&e, &list, &list, 1, KEK_LEVEL_GRID, far_shades, 23,
                                                 KEK_TEXTURE_HANDLE_INVALID, 1.f));
}

/* Whether p lies inside the segment a-b, off its ends. */
static int inside_edge(KEK_FVec3 a, KEK_FVec3 b, KEK_FVec3 p) {
    KEK_FVec3 d = {b.x - a.x, b.y - a.y, b.z - a.z}, q = {p.x - a.x, p.y - a.y, p.z - a.z};
    float len2 = d.x * d.x + d.y * d.y + d.z * d.z;
    float t, ex, ey, ez;
    if (!(len2 > 0.f)) {
        return 0;
    }
    t = (q.x * d.x + q.y * d.y + q.z * d.z) / len2;
    ex = q.x - t * d.x;
    ey = q.y - t * d.y;
    ez = q.z - t * d.z;
    return t * sqrtf(len2) > 1e-3f && (1.f - t) * sqrtf(len2) > 1e-3f && ex * ex + ey * ey + ez * ez < 1e-6f;
}

/* Whether edge k of face f is open: no other face of the model has the same
   two vertices, so it is where one side ends, not a line inside a side.
   Every side has vertices of its own, so a seam between two sides is two
   open edges. */
static int open_edge(const KEK_model* m, uint16_t f, int k) {
    uint16_t v[3] = {m->faces[f].a, m->faces[f].b, m->faces[f].c};
    uint16_t a = v[k], b = v[(k + 1) % 3];
    for (uint16_t g = 0; g < m->faces_count; ++g) {
        uint16_t w[3] = {m->faces[g].a, m->faces[g].b, m->faces[g].c};
        if (g == f) {
            continue;
        }
        for (int j = 0; j < 3; ++j) {
            if ((w[j] == a && w[(j + 1) % 3] == b) || (w[j] == b && w[(j + 1) % 3] == a)) {
                return 0;
            }
        }
    }
    return 1;
}

/* Every open edge of every face of the models, as positions. */
#define EDGES_MAX 8192
static KEK_FVec3 edge_from[EDGES_MAX], edge_to[EDGES_MAX];

/* No end of an open edge lies inside another open edge, in any of the
   models: where two sides meet along a line, both have the same points on
   it. That is what a crack needs and what the cut must not make: a T where
   one side's edge runs past the other's corner. A line inside a side is
   whole on both sides of it, so what lies on it is no crack. Returns how
   many open edges there were. */
static int assert_no_t_junctions(const KEK_model* const* models, int count) {
    int edges = 0;
    for (int a = 0; a < count; ++a) {
        const KEK_model* m = models[a];
        for (uint16_t f = 0; f < m->faces_count; ++f) {
            uint16_t v[3] = {m->faces[f].a, m->faces[f].b, m->faces[f].c};
            for (int k = 0; k < 3; ++k) {
                if (open_edge(m, f, k)) {
                    TEST_ASSERT_TRUE(edges < EDGES_MAX);
                    edge_from[edges] = kek_model_position(m, v[k]);
                    edge_to[edges++] = kek_model_position(m, v[(k + 1) % 3]);
                }
            }
        }
    }
    for (int i = 0; i < edges; ++i) {
        for (int j = 0; j < edges; ++j) {
            for (int end = 0; end < 2; ++end) {
                KEK_FVec3 r = end ? edge_to[j] : edge_from[j];
                if (inside_edge(edge_from[i], edge_to[i], r)) {
                    char message[160];
                    (void)snprintf(message, sizeof message, "T-junction: %g %g %g inside %g %g %g - %g %g %g",
                                   (double)r.x, (double)r.y, (double)r.z, (double)edge_from[i].x,
                                   (double)edge_from[i].y, (double)edge_from[i].z, (double)edge_to[i].x,
                                   (double)edge_to[i].y, (double)edge_to[i].z);
                    TEST_FAIL_MESSAGE(message);
                }
            }
        }
    }
    return edges;
}

/* The wall's face to the room is cut and its top is not: the top takes the
   face's grid points on the edge they share, as the floor does the wall's
   and the wall the floor's. */
static void test_cut_and_uncut_sides_meet_without_a_t(void) {
    const KEK_model* models[1];
    build_lit();
    TEST_ASSERT_TRUE((cuts[WEST] & KEK_BRUSH_POS_X) != 0);
    TEST_ASSERT_EQUAL_UINT8(0, cuts[WEST] & KEK_BRUSH_POS_Y);
    models[0] = room_model();
    TEST_ASSERT_TRUE(assert_no_t_junctions(models, 1) > 0);
}

/* The same across models: two rooms side by side, one lit and one dark,
   their floors meeting under the doorway. */
static void test_models_meet_without_a_t(void) {
    static KEK_Brush second[3];
    static uint8_t cuts2[BRUSHES + 3];
    static uint8_t shades2[16384];
    KEK_LevelRoomDesc rooms[2];
    KEK_LevelRoomLight lights2[2];
    KEK_LevelBaked out;
    const KEK_model* models[2];

    scene();
    /* Short enough to stop short of x = 8. */
    light.radius = 4.4f;
    /* The floor and walls of a room east of the first, beyond the light,
       its floor's west edge along the first floor's east edge. */
    second[0] = brush(8.f, -0.5f, -8.f, 24.f, 0.f, 8.f, 2, KEK_BRUSH_POS_Y);
    second[1] = brush(8.f, 0.f, 8.f, 24.f, 4.f, 8.5f, 7, 0);
    second[2] = brush(8.f, 0.f, -8.5f, 24.f, 4.f, -8.f, 7, 0);
    brushes[EAST] = brush(8.f, 0.f, -8.f, 8.5f, 4.f, -1.f, 7, 0);
    rooms[0] = room;
    memset(&rooms[1], 0, sizeof(rooms[1]));
    rooms[1].models[0].brushes = second;
    rooms[1].models[0].count = 3;
    rooms[1].models[0].texture = KEK_TEXTURE_HANDLE_INVALID;
    rooms[1].volume[0] = (KEK_AABB){{8.f, 0.f, -8.f}, {24.f, 4.f, 8.f}};
    rooms[1].volume_count = 1;
    desc.rooms = rooms;
    desc.rooms_count = 2;
    memset(&out, 0, sizeof(out));
    out.cuts = cuts2;
    out.cuts_count = sizeof(cuts2);
    out.shades = shades2;
    out.shades_count = sizeof(shades2);
    out.rooms = lights2;
    out.rooms_count = 2;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_OK, kek_level_bake_light(&desc, &lighting, &out, 0));
    /* The near floor is cut, the far one is not: the light does not reach
       it. */
    TEST_ASSERT_TRUE((cuts2[FLOOR] & KEK_BRUSH_POS_Y) != 0);
    TEST_ASSERT_EQUAL_UINT8(0, cuts2[BRUSHES]);
    desc.baked = &out;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_OK, kek_level_build(&e, &level, &desc));
    models[0] = kek_model_get(&e, level.rooms[0].models[0]);
    models[1] = kek_model_get(&e, level.rooms[1].models[0]);
    TEST_ASSERT_NOT_NULL(models[0]);
    TEST_ASSERT_NOT_NULL(models[1]);
    (void)assert_no_t_junctions(models, 2);
}

static void test_room_light_comes_from_the_light(void) {
    bake_ok();
    /* The light is east of the middle and above where models stand: it
       travels west and down to them. */
    TEST_ASSERT_TRUE(room_lights[0].direction.x < -0.5f);
    TEST_ASSERT_TRUE(room_lights[0].direction.y < 0.f);
    TEST_ASSERT_TRUE(room_lights[0].brightness > AMBIENT && room_lights[0].brightness <= 1.f);
    TEST_ASSERT_TRUE(room_lights[0].ambient >= 0.f && room_lights[0].ambient <= 1.f);
}

static void test_a_room_without_lights_is_ambient(void) {
    scene();
    lighting.lights_count = 0;
    out_buffers(&baked, cuts, shades, sizeof(shades), room_lights);
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_OK, kek_level_bake_light(&desc, &lighting, &baked, 0));
    for (int b = 0; b < BRUSHES; ++b) {
        TEST_ASSERT_EQUAL_UINT8(0, cuts[b]);
    }
    for (uint32_t i = 0; i < baked.shades_count; ++i) {
        TEST_ASSERT_EQUAL_UINT8(AMBIENT_BYTE, shades[i]);
    }
    TEST_ASSERT_EQUAL_FLOAT(AMBIENT, room_lights[0].brightness);
}

static void test_the_bake_refuses_what_does_not_fit(void) {
    uint16_t index = 99;
    KEK_LevelLight bad[2];

    scene();
    out_buffers(&baked, cuts, shades, 10, room_lights);
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_TOO_MANY, kek_level_bake_light(&desc, &lighting, &baked, &index));
    TEST_ASSERT_TRUE(baked.shades_count > 10); /* what it needed */
    out_buffers(&baked, cuts, shades, sizeof(shades), room_lights);
    baked.cuts_count = BRUSHES - 1;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_TOO_MANY, kek_level_bake_light(&desc, &lighting, &baked, &index));

    bad[0] = light;
    bad[1] = light;
    bad[1].radius = 0.f;
    lighting.lights = bad;
    lighting.lights_count = 2;
    out_buffers(&baked, cuts, shades, sizeof(shades), room_lights);
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_LIGHT, kek_level_bake_light(&desc, &lighting, &baked, &index));
    TEST_ASSERT_EQUAL_UINT16(1, index);
    bad[1] = light;
    bad[1].brightness = -1.f;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_LIGHT, kek_level_bake_light(&desc, &lighting, &baked, &index));
    bad[1] = light;
    bad[1].position.y = NAN;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_LIGHT, kek_level_bake_light(&desc, &lighting, &baked, &index));
    lighting.lights_count = 1;
    lighting.ambient = 1.5f;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_LIGHT, kek_level_bake_light(&desc, &lighting, &baked, &index));
    lighting.ambient = AMBIENT;
    lighting.grid = -1.f;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_LIGHT, kek_level_bake_light(&desc, &lighting, &baked, &index));
    lighting.grid = 0.f;
    room.volume_count = 0;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_ROOM, kek_level_bake_light(&desc, &lighting, &baked, &index));
}

/* kek_level_build checks the bake against the geometry before it builds
   anything: a count off by one, a cut changed, a cut past the bits. */
static void test_the_build_refuses_a_bake_that_does_not_fit(void) {
    size_t free_bytes;
    bake_ok();
    desc.baked = &baked;
    free_bytes = kek_arena_available(&e);

    --baked.shades_count;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_LIGHT, kek_level_build(&e, &level, &desc));
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
    ++baked.shades_count;
    cuts[FLOOR] = 0;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_LIGHT, kek_level_build(&e, &level, &desc));
    cuts[FLOOR] = 64;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_LIGHT, kek_level_build(&e, &level, &desc));
    TEST_ASSERT_EQUAL_UINT16(0, level.rooms_count);
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
    bake_ok();
    desc.baked = &baked;
    baked.grid = 0.f;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_LIGHT, kek_level_build(&e, &level, &desc));
    baked.grid = KEK_LEVEL_GRID;
    room_lights[0].ambient = NAN;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_LIGHT, kek_level_build(&e, &level, &desc));
    TEST_ASSERT_EQUAL_size_t(free_bytes, kek_arena_available(&e));
}

/* ---- Drawing ---- */

/* A square facing the default camera, a model by hand with a shade per
   corner. */
static KEK_model* shaded_square(uint8_t left, uint8_t right) {
    static const KEK_FVec3 corners[4] = {{-1.f, -1.f, 0.f}, {-1.f, 1.f, 0.f}, {1.f, 1.f, 0.f}, {1.f, -1.f, 0.f}};
    KEK_model* m = kek_model_get(&e, kek_model_create(&e, 4, 2, 0, KEK_MODEL_FACE_COLORS | KEK_MODEL_VERTEX_SHADE));
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_NOT_NULL(m->shades);
    kek_model_quantise(m, corners);
    m->faces[0] = (KEK_model_face){0, 1, 2};
    m->faces[1] = (KEK_model_face){0, 2, 3};
    m->face_colors[0] = m->face_colors[1] = 15;
    m->shades[0] = m->shades[1] = left;
    m->shades[2] = m->shades[3] = right;
    return m;
}

static void draw_square(KEK_model* m, float z) {
    KEK_camera c = KEK_DEFAULT_CAMERA;
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_3d_draw_model(&e, m, (KEK_Transform3D){{0.f, 0.f, z}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}});
    kek_test_frame_assert_guards();
}

static void test_vertex_shades_replace_the_light(void) {
    uint8_t darkest = e.shading_palette[256 * (KEK_PALETTE_SHADING_LEVELS - 1) + 15];
    int painted;

    /* No light at all: the bytes are all there is. */
    kek_3d_set_light(&e, (KEK_FVec3){0.f, 0.f, 0.f}, 0.f);
    draw_square(shaded_square(255, 255), 3.f);
    painted = kek_test_frame_painted(&e);
    TEST_ASSERT_TRUE(painted > 1000);
    TEST_ASSERT_EQUAL_INT(painted, kek_test_frame_count(&e, 15));

    draw_square(shaded_square(0, 0), 3.f);
    TEST_ASSERT_EQUAL_INT(painted, kek_test_frame_count(&e, darkest));
}

/* Fullbright draws a baked square at its full colour whatever its bytes say,
   and a model without them in no light at its full colour too. */
static void test_fullbright_ignores_shade_and_light(void) {
    int painted;

    kek_3d_set_light(&e, (KEK_FVec3){0.f, 0.f, 0.f}, 0.f);
    kek_3d_set_fullbright(&e, 1);
    draw_square(shaded_square(0, 40), 3.f);
    painted = kek_test_frame_painted(&e);
    TEST_ASSERT_TRUE(painted > 1000);
    TEST_ASSERT_EQUAL_INT(painted, kek_test_frame_count(&e, 15));
    kek_3d_set_fullbright(&e, 0);
    draw_square(shaded_square(0, 40), 3.f);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_count(&e, 15));
}

static void test_vertex_shades_are_interpolated(void) {
    uint8_t darkest = e.shading_palette[256 * (KEK_PALETTE_SHADING_LEVELS - 1) + 15];
    int left_bright = 0, right_dark = 0;

    int left = -1, right = -1;

    draw_square(shaded_square(255, 0), 3.f);
    for (int x = 0; x < (int)KEK_TEST_WIDTH; ++x) {
        if (kek_test_frame_pixel(&e, x, 100) != 0) {
            left = left < 0 ? x : left;
            right = x;
        }
    }
    TEST_ASSERT_TRUE(left >= 0 && right - left > 20);
    /* Bright down the left edge, dark down the right, both inks in between. */
    for (int y = 80; y < 120; ++y) {
        left_bright += kek_test_frame_pixel(&e, left, y) == 15;
        right_dark += kek_test_frame_pixel(&e, right, y) == darkest;
    }
    TEST_ASSERT_TRUE(left_bright > 35);
    TEST_ASSERT_TRUE(right_dark > 35);
    TEST_ASSERT_TRUE(kek_test_frame_count(&e, 15) > 0 && kek_test_frame_count(&e, darkest) > 0);
}

/* Through the near plane the shade is cut with the face: what is left of
   the square is still bright on the left and dark on the right. */
static void test_vertex_shades_survive_the_near_clip(void) {
    uint8_t darkest = e.shading_palette[256 * (KEK_PALETTE_SHADING_LEVELS - 1) + 15];
    KEK_model* m = shaded_square(255, 0);
    KEK_camera c = KEK_DEFAULT_CAMERA;

    kek_test_frame_clear(&e);
    c.near_plane = 0.5f;
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    /* Turned so its left edge comes nearer than the near plane. */
    kek_3d_draw_model(&e, m, (KEK_Transform3D){{0.f, 0.f, 1.2f}, {0.f, 1.f, 0.f}, {1.f, 1.f, 1.f}});
    kek_test_frame_assert_guards();
    TEST_ASSERT_TRUE(kek_test_frame_count(&e, 15) > 0);
    TEST_ASSERT_TRUE(kek_test_frame_count(&e, darkest) > 0);
}

static void test_brightness_dims_a_lit_model(void) {
    KEK_model* cube = kek_model_get(&e, kek_default_cube_model_handle(&e));
    KEK_camera c = KEK_DEFAULT_CAMERA;
    uint8_t full[KEK_TEST_WIDTH * 4];

    /* Ambient 1: every face the colour as it is; brightness 0 takes every
       face to the darkest row instead. */
    kek_3d_set_light(&e, (KEK_FVec3){0.f, 0.f, 0.f}, 1.f);
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_3d_draw_model(&e, cube, (KEK_Transform3D){{0.f, 0.f, 2.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}});
    for (int i = 0; i < (int)sizeof(full); ++i) {
        full[i] = kek_test_frame_pixel(&e, i % (int)KEK_TEST_WIDTH, 98 + i / (int)KEK_TEST_WIDTH);
    }
    kek_3d_set_light_brightness(&e, 0.f);
    TEST_ASSERT_EQUAL_FLOAT(0.f, e.light.brightness);
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_3d_draw_model(&e, cube, (KEK_Transform3D){{0.f, 0.f, 2.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}});
    for (int i = 0; i < (int)sizeof(full); ++i) {
        uint8_t p = kek_test_frame_pixel(&e, i % (int)KEK_TEST_WIDTH, 98 + i / (int)KEK_TEST_WIDTH);
        if (full[i] != 0) {
            TEST_ASSERT_EQUAL_UINT8(e.shading_palette[256 * (KEK_PALETTE_SHADING_LEVELS - 1) + full[i]], p);
        }
    }
    kek_3d_set_light_brightness(&e, NAN);
    TEST_ASSERT_EQUAL_FLOAT(1.f, e.light.brightness);
    kek_3d_set_light_brightness(&e, 7.f);
    TEST_ASSERT_EQUAL_FLOAT(1.f, e.light.brightness);
    kek_3d_set_light_brightness(&e, -7.f);
    TEST_ASSERT_EQUAL_FLOAT(0.f, e.light.brightness);
}

/* An entity takes its room's light and the light is put back after; one
   in no room keeps the light that was set. */
static void test_entities_take_their_rooms_light(void) {
    static uint8_t by_hand[KEK_TEST_WIDTH * KEK_TEST_HEIGHT];
    KEK_camera c = KEK_DEFAULT_CAMERA;
    KEK_light before;
    KEK_Entity ent;

    build_lit();
    c.position = (KEK_FVec3){0.f, 1.f, -6.f};
    kek_3d_set_light(&e, (KEK_FVec3){0.3f, -1.f, 0.2f}, 0.6f);
    before = e.light;
    kek_entity_init(&ent, kek_default_cube_model_handle(&e),
                    (KEK_Transform3D){{-3.f, 1.f, -3.f}, {0.f, 0.7f, 0.f}, {1.f, 1.f, 1.f}});
    ent.room = 0;

    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    TEST_ASSERT_EQUAL_INT(1, kek_level_light_room(&e, &level, 0));
    kek_test_frame_clear(&e);
    kek_3d_draw_model(&e, kek_model_get(&e, ent.model), ent.transform);
    for (int y = 0; y < (int)KEK_TEST_HEIGHT; ++y) {
        for (int x = 0; x < (int)KEK_TEST_WIDTH; ++x) {
            by_hand[y * KEK_TEST_WIDTH + x] = kek_test_frame_pixel(&e, x, y);
        }
    }
    e.light = before;

    (void)kek_level_see(&e, &level);
    kek_test_frame_clear(&e);
    kek_entity_draw_level(&e, &ent, 1, &level);
    for (int y = 0; y < (int)KEK_TEST_HEIGHT; ++y) {
        for (int x = 0; x < (int)KEK_TEST_WIDTH; ++x) {
            TEST_ASSERT_EQUAL_UINT8(by_hand[y * KEK_TEST_WIDTH + x], kek_test_frame_pixel(&e, x, y));
        }
    }
    TEST_ASSERT_EQUAL_MEMORY(&before, &e.light, sizeof(before));

    /* No room, no change; a room out of range, none either. */
    TEST_ASSERT_EQUAL_INT(0, kek_level_light_room(&e, &level, KEK_LEVEL_ROOM_NONE));
    TEST_ASSERT_EQUAL_MEMORY(&before, &e.light, sizeof(before));
    ent.room = KEK_ENTITY_NO_ROOM;
    kek_test_frame_clear(&e);
    kek_entity_draw_level(&e, &ent, 1, &level);
    TEST_ASSERT_TRUE(kek_test_frame_painted(&e) > 0);
    TEST_ASSERT_EQUAL_MEMORY(&before, &e.light, sizeof(before));
}

/* A level without a bake has no room light: models keep the engine's. */
static void test_an_unlit_level_has_no_room_light(void) {
    scene();
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_OK, kek_level_build(&e, &level, &desc));
    TEST_ASSERT_EQUAL_UINT8(0, level.rooms[0].lit);
    TEST_ASSERT_NULL(room_model()->shades);
    TEST_ASSERT_EQUAL_INT(0, kek_level_light_room(&e, &level, 0));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_a_pillar_casts_a_shadow);
    RUN_TEST(test_the_shadow_is_soft_at_its_edge);
    RUN_TEST(test_a_side_lit_evenly_is_not_cut);
    RUN_TEST(test_the_bake_is_the_same_twice);
    RUN_TEST(test_a_level_without_a_grid_takes_the_default);
    RUN_TEST(test_counts_match_and_the_models_carry_the_bytes);
    RUN_TEST(test_the_cut_adds_triangles_only_where_it_cuts);
    RUN_TEST(test_cut_and_uncut_sides_meet_without_a_t);
    RUN_TEST(test_models_meet_without_a_t);
    RUN_TEST(test_room_light_comes_from_the_light);
    RUN_TEST(test_a_room_without_lights_is_ambient);
    RUN_TEST(test_the_bake_refuses_what_does_not_fit);
    RUN_TEST(test_the_build_refuses_a_bake_that_does_not_fit);
    RUN_TEST(test_vertex_shades_replace_the_light);
    RUN_TEST(test_fullbright_ignores_shade_and_light);
    RUN_TEST(test_vertex_shades_are_interpolated);
    RUN_TEST(test_vertex_shades_survive_the_near_clip);
    RUN_TEST(test_brightness_dims_a_lit_model);
    RUN_TEST(test_entities_take_their_rooms_light);
    RUN_TEST(test_an_unlit_level_has_no_room_light);
    return UNITY_END();
}
