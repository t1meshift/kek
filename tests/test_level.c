/* Levels: rooms, portals, and what a camera sees through them.

   Building is checked against every way a desc can be wrong, each one before
   any memory is taken. Locating and tracking are checked on points and moves
   whose answers are known. Visibility is checked two ways: scripted cameras
   for each hard case (a doorway behind the camera, partly behind it, edge-on,
   the camera standing in one, a closed door, two ways into one room, a
   cycle, a long chain), and against the frame itself: each room of the test
   levels is a colour of its own, every room is drawn, and whatever colour
   shows on screen has to belong to a room the walk said it saw. That is the
   property that matters — a room may be drawn for nothing, never left out
   while it shows — and the sweep tries it from hundreds of places. */

#include <math.h>
#include <stdio.h>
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

#define PI_F 3.14159265f

void setUp(void) {
    kek_test_init(&e);
    kek_test_frame_attach(&e, KEK_TEST_WIDTH, KEK_TEST_HEIGHT);
    /* Ambient 1 switches shading off, so a pixel is its brush's colour. */
    kek_3d_set_light(&e, (KEK_FVec3){0.f, 0.f, 0.f}, 1.f);
}

void tearDown(void) {
}

static KEK_AABB box(float x0, float y0, float z0, float x1, float y1, float z1) {
    KEK_AABB b;
    b.min = (KEK_FVec3){x0, y0, z0};
    b.max = (KEK_FVec3){x1, y1, z1};
    return b;
}

/* ---- Test levels ----

   Rooms in a row along z, each a closed box with walls of its own, a
   quarter thick, and holes through the walls at the ends. Two neighbours'
   walls are back to back, and the portal is where they meet: the way
   kek_level.h recommends. Every brush of room r is colour ROOM_COLOR(r). */

#define WALL_T 0.25f
#define ROOM_COLOR(r) (uint8_t)(40 + 8 * (r))
#define ROOMS_TEST 8
#define HOLES_MAX 2
#define BRUSHES_PER_ROOM 16

typedef struct Hole {
    float x0, x1, top;
} Hole;
#define NO_HOLE {0.f, 0.f, 0.f}

typedef struct RoomSpec {
    float x0, x1, z0, z1, height;
    Hole south[HOLES_MAX];
    int south_count;
    Hole north[HOLES_MAX];
    int north_count;
} RoomSpec;

static KEK_Brush brushes[ROOMS_TEST][BRUSHES_PER_ROOM];
static KEK_LevelRoomDesc room_descs[ROOMS_TEST];
static KEK_LevelPortalDesc portal_descs[ROOMS_TEST * HOLES_MAX];

static void add_brush(int r, int* n, KEK_AABB b) {
    TEST_ASSERT_TRUE(*n < BRUSHES_PER_ROOM);
    brushes[r][*n].box = b;
    brushes[r][*n].color = ROOM_COLOR(r);
    brushes[r][*n].sides = 0;
    ++*n;
}

/* The wall across z from z0 to z1 with holes in it, as slabs between the
   holes and a lintel over each. Holes are in order of x. */
static void add_wall_z(int r, int* n, const RoomSpec* s, float z0, float z1, const Hole* holes, int count) {
    float x = s->x0 - WALL_T;
    for (int i = 0; i < count; ++i) {
        add_brush(r, n, box(x, 0.f, z0, holes[i].x0, s->height, z1));
        add_brush(r, n, box(holes[i].x0, holes[i].top, z0, holes[i].x1, s->height, z1));
        x = holes[i].x1;
    }
    add_brush(r, n, box(x, 0.f, z0, s->x1 + WALL_T, s->height, z1));
}

static void make_room(int r, const RoomSpec* s) {
    KEK_LevelRoomDesc* d = &room_descs[r];
    int n = 0;

    memset(d, 0, sizeof(*d));
    add_brush(r, &n, box(s->x0 - WALL_T, -WALL_T, s->z0 - WALL_T, s->x1 + WALL_T, 0.f, s->z1 + WALL_T));
    add_brush(r, &n, box(s->x0 - WALL_T, s->height, s->z0 - WALL_T, s->x1 + WALL_T, s->height + WALL_T,
                         s->z1 + WALL_T));
    add_brush(r, &n, box(s->x0 - WALL_T, 0.f, s->z0, s->x0, s->height, s->z1));
    add_brush(r, &n, box(s->x1, 0.f, s->z0, s->x1 + WALL_T, s->height, s->z1));
    add_wall_z(r, &n, s, s->z0 - WALL_T, s->z0, s->south, s->south_count);
    add_wall_z(r, &n, s, s->z1, s->z1 + WALL_T, s->north, s->north_count);

    d->models[0].brushes = brushes[r];
    d->models[0].count = (uint16_t)n;
    d->models[0].texture = KEK_TEXTURE_HANDLE_INVALID;
    d->volume[0] = box(s->x0, 0.f, s->z0, s->x1, s->height, s->z1);
    d->volume_count = 1;
    /* Its half of each hole, up to the portal in the middle of the two
       walls. The specs here stay inside both south[]/north[] and volume[];
       the bounds on every index say so to the analyser too, which cannot
       see that the counts never exceed HOLES_MAX. */
    TEST_ASSERT_TRUE(s->south_count <= HOLES_MAX && s->north_count <= HOLES_MAX);
    for (int i = 0; i < s->south_count && i < HOLES_MAX && d->volume_count < KEK_LEVEL_ROOM_BOXES; ++i) {
        d->volume[d->volume_count++] = box(s->south[i].x0, 0.f, s->z0 - WALL_T, s->south[i].x1, s->south[i].top, s->z0);
    }
    for (int i = 0; i < s->north_count && i < HOLES_MAX && d->volume_count < KEK_LEVEL_ROOM_BOXES; ++i) {
        d->volume[d->volume_count++] = box(s->north[i].x0, 0.f, s->z1, s->north[i].x1, s->north[i].top, s->z1 + WALL_T);
    }
}

/* A portal through hole h on the north side of room r, into room r + 1. */
static KEK_LevelPortalDesc hole_portal(const RoomSpec* s, int h, uint16_t r) {
    KEK_LevelPortalDesc p;
    float z = s->z1 + WALL_T;
    p.rect = box(s->north[h].x0, 0.f, z, s->north[h].x1, s->north[h].top, z);
    p.rooms[0] = r;
    p.rooms[1] = (uint16_t)(r + 1);
    p.closed = 0;
    return p;
}

static KEK_LevelDesc desc_of(uint16_t rooms, uint16_t portals) {
    KEK_LevelDesc d;
    memset(&d, 0, sizeof(d));
    d.rooms = room_descs;
    d.rooms_count = rooms;
    d.portals = portal_descs;
    d.portals_count = portals;
    d.spawn = (KEK_FVec3){0.f, 0.f, 0.f};
    return d;
}

/* Three rooms in a row, doors in line: a hall (room 0, z -4..4), a corridor
   (room 1, z 4.5..10) and a room behind it (room 2, z 10.5..16). */
static const RoomSpec ROW[3] = {
    {-4.f, 4.f, -4.f, 4.f, 3.f, {NO_HOLE}, 0, {{-1.f, 1.f, 2.f}}, 1},
    {-1.5f, 1.5f, 4.5f, 10.f, 2.5f, {{-1.f, 1.f, 2.f}}, 1, {{-1.f, 1.f, 2.f}}, 1},
    {-3.f, 3.f, 10.5f, 16.f, 3.f, {{-1.f, 1.f, 2.f}}, 1, {NO_HOLE}, 0},
};

static KEK_LevelDesc row_desc(void) {
    for (int r = 0; r < 3; ++r) {
        make_room(r, &ROW[r]);
    }
    portal_descs[0] = hole_portal(&ROW[0], 0, 0);
    portal_descs[1] = hole_portal(&ROW[1], 0, 1);
    return desc_of(3, 2);
}

/* Two rooms joined by two doors, wide apart, and a third behind the second
   whose door is in line with neither: a room reached two ways, and a cycle. */
static const RoomSpec TWO_DOORS[3] = {
    {-6.f, 6.f, -6.f, 0.f, 3.f, {NO_HOLE}, 0, {{-5.f, -3.f, 2.f}, {3.f, 5.f, 2.f}}, 2},
    {-6.f, 6.f, 0.5f, 6.f, 3.f, {{-5.f, -3.f, 2.f}, {3.f, 5.f, 2.f}}, 2, {{-1.f, 1.f, 2.f}}, 1},
    {-3.f, 3.f, 6.5f, 10.f, 3.f, {{-1.f, 1.f, 2.f}}, 1, {NO_HOLE}, 0},
};

static KEK_LevelDesc two_doors_desc(void) {
    for (int r = 0; r < 3; ++r) {
        make_room(r, &TWO_DOORS[r]);
    }
    portal_descs[0] = hole_portal(&TWO_DOORS[0], 0, 0);
    portal_descs[1] = hole_portal(&TWO_DOORS[0], 1, 0);
    portal_descs[2] = hole_portal(&TWO_DOORS[1], 0, 1);
    return desc_of(3, 3);
}

static void build_ok(KEK_LevelDesc d) {
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_OK, kek_level_build(&e, &level, &d));
}

/* A camera at p looking along yaw (0 is +z, pi/2 is -x) and pitch (up). */
static KEK_camera camera_at(KEK_FVec3 p, float yaw, float pitch) {
    KEK_camera c = KEK_DEFAULT_CAMERA;
    c.position = p;
    c.rotation = (KEK_FVec3){pitch, yaw, 0.f};
    c.near_plane = 0.05f;
    c.far_plane = 100.f;
    return c;
}

/* What the walk sees from c, the camera found afresh by the volumes. */
static uint16_t see_from(KEK_camera c) {
    level.camera_room = KEK_LEVEL_ROOM_NONE;
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    return kek_level_see(&e, &level);
}

/* Draws every room from c and returns which showed, a bit a room, by colour.
   Fails on a pixel of a colour no room has. */
static unsigned rooms_on_screen(KEK_camera c) {
    unsigned shown = 0;
    uint8_t see_all = level.see_all;

    kek_test_frame_clear(&e);
    level.see_all = 1;
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_level_draw(&e, &level);
    level.see_all = see_all;
    for (int y = 0; y < (int)KEK_TEST_HEIGHT; ++y) {
        for (int x = 0; x < (int)KEK_TEST_WIDTH; ++x) {
            uint8_t p = kek_test_frame_pixel(&e, x, y);
            int found = p == 0;
            for (uint16_t r = 0; r < level.rooms_count && !found; ++r) {
                if (p == ROOM_COLOR(r)) {
                    shown |= 1u << r;
                    found = 1;
                }
            }
            TEST_ASSERT_TRUE_MESSAGE(found, "a pixel of no room's colour");
        }
    }
    return shown;
}

static unsigned seen_bits(void) {
    unsigned bits = 0;
    for (uint16_t r = 0; r < level.rooms_count; ++r) {
        if (level.seen[r]) {
            bits |= 1u << r;
        }
    }
    return bits;
}

/* The property: nothing on screen belongs to a room the walk left out.
   Returns the rooms seen. */
static unsigned assert_nothing_lost(KEK_camera c) {
    unsigned shown = rooms_on_screen(c);
    unsigned seen;
    (void)see_from(c);
    seen = seen_bits();
    if ((shown & ~seen) != 0u) {
        char message[160];
        (void)snprintf(message, sizeof message, "room on screen but not seen: shown %x seen %x at %g %g %g rot %g %g",
                       shown, seen, (double)c.position.x, (double)c.position.y, (double)c.position.z,
                       (double)c.rotation.x, (double)c.rotation.y);
        TEST_FAIL_MESSAGE(message);
    }
    return seen;
}

/* ---- Building ---- */

static void test_build_row(void) {
    KEK_LevelDesc d = row_desc();
    uint32_t solids = 0;

    build_ok(d);
    TEST_ASSERT_EQUAL_UINT16(3, level.rooms_count);
    TEST_ASSERT_EQUAL_UINT16(2, level.portals_count);
    for (uint16_t r = 0; r < 3; ++r) {
        solids += room_descs[r].models[0].count;
        TEST_ASSERT_NOT_NULL(kek_model_get(&e, level.rooms[r].models[0]));
        TEST_ASSERT_EQUAL_UINT16(KEK_MODEL_HANDLE_INVALID, level.rooms[r].models[1]);
    }
    TEST_ASSERT_EQUAL_UINT32(solids, level.solids_count);
    TEST_ASSERT_EQUAL_UINT8(2, level.portals[0].axis);
    TEST_ASSERT_EQUAL_UINT16(0, level.spawn_room);
    TEST_ASSERT_EQUAL_UINT16(KEK_LEVEL_ROOM_NONE, level.camera_room);
    /* The corridor lists both its portals, the others one each. */
    TEST_ASSERT_EQUAL_UINT16(1, level.rooms[0].portals_count);
    TEST_ASSERT_EQUAL_UINT16(2, level.rooms[1].portals_count);
    TEST_ASSERT_EQUAL_UINT16(1, level.rooms[2].portals_count);
}

static void test_portal_rooms_are_put_in_axis_order(void) {
    KEK_LevelDesc d = row_desc();
    portal_descs[0].rooms[0] = 1;
    portal_descs[0].rooms[1] = 0;
    build_ok(d);
    TEST_ASSERT_EQUAL_UINT16(0, level.portals[0].rooms[0]);
    TEST_ASSERT_EQUAL_UINT16(1, level.portals[0].rooms[1]);
}

static void test_portal_flat_within_epsilon(void) {
    KEK_LevelDesc d = row_desc();
    portal_descs[0].rect.max.z += KEK_LEVEL_EPSILON * 0.5f;
    build_ok(d);
    TEST_ASSERT_EQUAL_FLOAT(level.portals[0].rect.min.z, level.portals[0].rect.max.z);
}

static void expect_portal_error(KEK_LevelDesc d, uint16_t index) {
    size_t free_before = kek_arena_available(&e);
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_PORTAL, kek_level_build(&e, &level, &d));
    TEST_ASSERT_EQUAL_UINT16(index, level.error_index);
    TEST_ASSERT_EQUAL_UINT16(0, level.rooms_count);
    /* Checked before anything was built. */
    TEST_ASSERT_EQUAL_size_t(free_before, kek_arena_available(&e));
}

static void test_portal_off_the_volumes_is_rejected(void) {
    KEK_LevelDesc d = row_desc();
    /* Half a unit into the corridor: on neither room's face. */
    portal_descs[1].rect.min.z += 0.5f;
    portal_descs[1].rect.max.z += 0.5f;
    expect_portal_error(d, 1);
}

static void test_portal_wider_than_the_hole_is_rejected(void) {
    KEK_LevelDesc d = row_desc();
    /* On the plane, but past the boxes of the hole on both sides. */
    portal_descs[0].rect.max.x = 1.5f;
    expect_portal_error(d, 0);
}

static void test_portal_between_rooms_that_do_not_meet_is_rejected(void) {
    KEK_LevelDesc d = row_desc();
    portal_descs[0].rooms[1] = 2;
    expect_portal_error(d, 0);
}

static void test_portal_on_one_side_only_is_rejected(void) {
    KEK_LevelDesc d = row_desc();
    /* Both rooms have a face there, but on the same side: the corridor's
       south hole box and a copy of it given to the room behind. */
    room_descs[2].volume[1] = room_descs[1].volume[1];
    portal_descs[1].rect = portal_descs[0].rect;
    portal_descs[1].rooms[0] = 2;
    portal_descs[1].rooms[1] = 1;
    expect_portal_error(d, 1);
}

static void test_portal_shapes_are_rejected(void) {
    KEK_LevelDesc d = row_desc();
    KEK_LevelPortalDesc good = portal_descs[0];

    portal_descs[0].rect.max.z += 0.5f; /* flat on no axis */
    expect_portal_error(d, 0);
    portal_descs[0] = good;
    portal_descs[0].rect.max.x = portal_descs[0].rect.min.x; /* a line */
    expect_portal_error(d, 0);
    portal_descs[0] = good;
    portal_descs[0].rect.min.y = NAN;
    expect_portal_error(d, 0);
    portal_descs[0] = good;
    portal_descs[0].rooms[1] = 0; /* the same room twice */
    expect_portal_error(d, 0);
    portal_descs[0] = good;
    portal_descs[0].rooms[1] = 3; /* no such room */
    expect_portal_error(d, 0);
}

static void test_bad_rooms_are_rejected(void) {
    KEK_LevelDesc d = row_desc();
    size_t free_before = kek_arena_available(&e);

    room_descs[1].volume_count = 0;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_ROOM, kek_level_build(&e, &level, &d));
    TEST_ASSERT_EQUAL_UINT16(1, level.error_index);

    d = row_desc();
    room_descs[2].volume_count = KEK_LEVEL_ROOM_BOXES + 1;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_ROOM, kek_level_build(&e, &level, &d));
    TEST_ASSERT_EQUAL_UINT16(2, level.error_index);

    d = row_desc();
    room_descs[0].volume[0].min.x = 10.f; /* min above max */
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_ROOM, kek_level_build(&e, &level, &d));

    d = row_desc();
    room_descs[0].models[1].count = 3; /* brushes with no array */
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_ROOM, kek_level_build(&e, &level, &d));

    d = row_desc();
    room_descs[0].models[0].texture = kek_default_texture_handle(&e);
    room_descs[0].models[0].repeat = 0.f;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_BAD_ROOM, kek_level_build(&e, &level, &d));

    TEST_ASSERT_EQUAL_size_t(free_before, kek_arena_available(&e));
}

static void test_limits(void) {
    static KEK_Brush many[KEK_LEVEL_SOLIDS_MAX + 1];
    KEK_LevelDesc d = row_desc();

    d.rooms_count = KEK_LEVEL_ROOMS_MAX + 1;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_TOO_MANY, kek_level_build(&e, &level, &d));
    TEST_ASSERT_EQUAL_UINT16(0, level.rooms_count);

    d = row_desc();
    d.portals_count = KEK_LEVEL_PORTALS_MAX + 1;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_TOO_MANY, kek_level_build(&e, &level, &d));

    d = row_desc();
    d.rooms = 0;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_TOO_MANY, kek_level_build(&e, &level, &d));
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_TOO_MANY, kek_level_build(&e, &level, 0));
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_TOO_MANY, kek_level_build(0, &level, &d));

    /* One brush past the solids, across two groups that fit a model each. */
    for (size_t i = 0; i < KEK_LEVEL_SOLIDS_MAX + 1; ++i) {
        many[i].box = box(0.f, 0.f, 0.f, 1.f, 1.f, 1.f);
        many[i].color = 1;
        many[i].sides = 0;
    }
    d = row_desc();
    room_descs[2].models[1].brushes = many;
    room_descs[2].models[1].count = (uint16_t)(KEK_LEVEL_SOLIDS_MAX + 1 - d.rooms[0].models[0].count
                                               - d.rooms[1].models[0].count - d.rooms[2].models[0].count);
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_TOO_MANY, kek_level_build(&e, &level, &d));
    room_descs[2].models[1].count = (uint16_t)(room_descs[2].models[1].count - 1);
    build_ok(d);
    TEST_ASSERT_EQUAL_UINT32(KEK_LEVEL_SOLIDS_MAX, level.solids_count);
    TEST_ASSERT_FALSE(kek_level_add_solid(&level, box(0.f, 0.f, 0.f, 1.f, 1.f, 1.f)));
}

static void test_add_solid(void) {
    build_ok(row_desc());
    uint32_t n = level.solids_count;
    TEST_ASSERT_TRUE(kek_level_add_solid(&level, box(0.f, 0.f, 0.f, 1.f, 1.f, 1.f)));
    TEST_ASSERT_EQUAL_UINT32(n + 1, level.solids_count);
    TEST_ASSERT_EQUAL_FLOAT(1.f, level.solids[n].max.y);
}

static void test_arena_running_out(void) {
    KEK_LevelDesc d;
    /* Room for the engine's own and hardly anything else. */
    kek_test_init_arena(&e, 2048);
    d = row_desc();
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_NO_MEMORY, kek_level_build(&e, &level, &d));
    TEST_ASSERT_EQUAL_UINT16(0, level.rooms_count);
}

static void test_a_room_needs_no_brushes(void) {
    KEK_LevelDesc d = row_desc();
    room_descs[1].models[0].count = 0;
    build_ok(d);
    TEST_ASSERT_EQUAL_UINT16(KEK_MODEL_HANDLE_INVALID, level.rooms[1].models[0]);
}

/* ---- Where things are ---- */

static void test_locate(void) {
    build_ok(row_desc());
    TEST_ASSERT_EQUAL_UINT16(0, kek_level_locate(&level, (KEK_FVec3){0.f, 1.f, 0.f}, KEK_LEVEL_ROOM_NONE));
    TEST_ASSERT_EQUAL_UINT16(1, kek_level_locate(&level, (KEK_FVec3){0.f, 1.f, 7.f}, KEK_LEVEL_ROOM_NONE));
    TEST_ASSERT_EQUAL_UINT16(2, kek_level_locate(&level, (KEK_FVec3){2.f, 1.f, 15.f}, 0));
    /* In a hole: the half of it that is each room's. */
    TEST_ASSERT_EQUAL_UINT16(0, kek_level_locate(&level, (KEK_FVec3){0.f, 1.f, 4.1f}, KEK_LEVEL_ROOM_NONE));
    TEST_ASSERT_EQUAL_UINT16(1, kek_level_locate(&level, (KEK_FVec3){0.f, 1.f, 4.4f}, KEK_LEVEL_ROOM_NONE));
    /* On the portal both rooms' boxes hold it, and the hint decides. */
    TEST_ASSERT_EQUAL_UINT16(0, kek_level_locate(&level, (KEK_FVec3){0.f, 1.f, 4.25f}, 0));
    TEST_ASSERT_EQUAL_UINT16(1, kek_level_locate(&level, (KEK_FVec3){0.f, 1.f, 4.25f}, 1));
    /* In a wall, outside, nonsense. */
    TEST_ASSERT_EQUAL_UINT16(KEK_LEVEL_ROOM_NONE, kek_level_locate(&level, (KEK_FVec3){3.f, 1.f, 4.25f}, 0));
    TEST_ASSERT_EQUAL_UINT16(KEK_LEVEL_ROOM_NONE, kek_level_locate(&level, (KEK_FVec3){0.f, 1.f, -50.f}, 0));
    TEST_ASSERT_EQUAL_UINT16(KEK_LEVEL_ROOM_NONE, kek_level_locate(&level, (KEK_FVec3){NAN, 1.f, 0.f}, 0));
    TEST_ASSERT_EQUAL_UINT16(KEK_LEVEL_ROOM_NONE, kek_level_locate(0, (KEK_FVec3){0.f, 1.f, 0.f}, 0));
}

static void test_track_through_portals(void) {
    KEK_FVec3 hall = {0.f, 1.f, 3.f}, corridor = {0.f, 1.f, 6.f}, far_room = {0.f, 1.f, 12.f};
    build_ok(row_desc());

    TEST_ASSERT_EQUAL_UINT16(0, kek_level_track(&level, 0, hall, (KEK_FVec3){0.f, 1.f, 3.5f}));
    TEST_ASSERT_EQUAL_UINT16(1, kek_level_track(&level, 0, hall, corridor));
    TEST_ASSERT_EQUAL_UINT16(0, kek_level_track(&level, 1, corridor, hall));
    /* Two portals in one move, and back. */
    TEST_ASSERT_EQUAL_UINT16(2, kek_level_track(&level, 0, hall, far_room));
    TEST_ASSERT_EQUAL_UINT16(0, kek_level_track(&level, 2, far_room, hall));
    /* Onto the portal and no further: still where it came from, though the
       other room's box holds the point too. */
    TEST_ASSERT_EQUAL_UINT16(0, kek_level_track(&level, 0, hall, (KEK_FVec3){0.f, 1.f, 4.25f}));
    TEST_ASSERT_EQUAL_UINT16(1, kek_level_track(&level, 1, corridor, (KEK_FVec3){0.f, 1.f, 4.25f}));
    /* A closed door is still crossed by whoever gets through. */
    level.portals[0].closed = 1;
    TEST_ASSERT_EQUAL_UINT16(1, kek_level_track(&level, 0, hall, corridor));
}

static void test_track_falls_back_on_the_volumes(void) {
    build_ok(row_desc());
    /* Through the wall beside the door: no portal crossed, so the volumes
       say where it ended. */
    TEST_ASSERT_EQUAL_UINT16(1, kek_level_track(&level, 0, (KEK_FVec3){1.2f, 1.f, 3.f}, (KEK_FVec3){1.2f, 1.f, 6.f}));
    /* A teleport. */
    TEST_ASSERT_EQUAL_UINT16(2, kek_level_track(&level, 0, (KEK_FVec3){0.f, 1.f, 0.f}, (KEK_FVec3){2.f, 1.f, 15.f}));
    /* Out of the level. */
    TEST_ASSERT_EQUAL_UINT16(KEK_LEVEL_ROOM_NONE,
                             kek_level_track(&level, 0, (KEK_FVec3){0.f, 1.f, 0.f}, (KEK_FVec3){0.f, 1.f, -9.f}));
    /* From nowhere is locating. */
    TEST_ASSERT_EQUAL_UINT16(1, kek_level_track(&level, KEK_LEVEL_ROOM_NONE, (KEK_FVec3){0.f, 1.f, -9.f},
                                                (KEK_FVec3){0.f, 1.f, 6.f}));
}

static void test_camera_is_tracked_between_frames(void) {
    build_ok(row_desc());
    KEK_camera c = camera_at((KEK_FVec3){0.f, 1.f, 3.f}, 0.f, 0.f);

    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    (void)kek_level_see(&e, &level);
    TEST_ASSERT_EQUAL_UINT16(0, level.camera_room);
    /* Step onto the portal, where both rooms' boxes meet: still the hall. */
    c.position.z = 4.25f;
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    (void)kek_level_see(&e, &level);
    TEST_ASSERT_EQUAL_UINT16(0, level.camera_room);
    c.position.z = 5.f;
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    (void)kek_level_see(&e, &level);
    TEST_ASSERT_EQUAL_UINT16(1, level.camera_room);
    /* Back onto the portal from the corridor: the corridor. */
    c.position.z = 4.25f;
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    (void)kek_level_see(&e, &level);
    TEST_ASSERT_EQUAL_UINT16(1, level.camera_room);
}

/* ---- What the camera sees ---- */

static void test_no_view_sees_nothing(void) {
    build_ok(row_desc());
    e.view_valid = 0;
    TEST_ASSERT_EQUAL_UINT16(0, kek_level_see(&e, &level));
    TEST_ASSERT_EQUAL_UINT16(0, level.seen_count);
}

static void test_looking_down_the_row_sees_it_all(void) {
    build_ok(row_desc());
    TEST_ASSERT_EQUAL_UINT16(3, see_from(camera_at((KEK_FVec3){0.f, 1.f, -3.f}, 0.f, 0.f)));
    TEST_ASSERT_EQUAL_HEX(7u, assert_nothing_lost(camera_at((KEK_FVec3){0.f, 1.f, -3.f}, 0.f, 0.f)));
    /* The rooms behind can only show inside the first doorway. */
    TEST_ASSERT_TRUE(level.rects[1].x0 > 100 && level.rects[1].x1 < 220);
    TEST_ASSERT_TRUE(level.rects[2].x0 >= level.rects[1].x0 && level.rects[2].x1 <= level.rects[1].x1);
}

static void test_facing_a_wall_sees_one_room(void) {
    build_ok(row_desc());
    /* South, east, west: the door is behind or beside. */
    TEST_ASSERT_EQUAL_HEX(1u, assert_nothing_lost(camera_at((KEK_FVec3){0.f, 1.f, 2.f}, PI_F, 0.f)));
    TEST_ASSERT_EQUAL_HEX(1u, assert_nothing_lost(camera_at((KEK_FVec3){0.f, 1.f, 2.f}, -PI_F / 2.f, 0.f)));
    TEST_ASSERT_EQUAL_HEX(1u, assert_nothing_lost(camera_at((KEK_FVec3){0.f, 1.f, 2.f}, PI_F / 2.f, 0.f)));
    /* Looking at the floor in front of the door. */
    TEST_ASSERT_EQUAL_HEX(1u, assert_nothing_lost(camera_at((KEK_FVec3){0.f, 2.5f, 0.f}, 0.f, -1.5f)));
    TEST_ASSERT_EQUAL_UINT16(1, level.seen_count);
}

static void test_portal_behind_the_camera(void) {
    build_ok(row_desc());
    /* In the corridor looking on: the hall's door is behind. */
    TEST_ASSERT_EQUAL_HEX(6u, assert_nothing_lost(camera_at((KEK_FVec3){0.f, 1.f, 6.f}, 0.f, 0.f)));
    /* Looking back: the far room's is. */
    TEST_ASSERT_EQUAL_HEX(3u, assert_nothing_lost(camera_at((KEK_FVec3){0.f, 1.f, 8.f}, PI_F, 0.f)));
}

static void test_portal_partly_behind_the_camera(void) {
    build_ok(row_desc());
    /* Just in front of the door, further than the near plane, turned so the
       door's plane runs through the camera's left: half of the doorway is
       behind, half is at the left edge of the screen. */
    KEK_camera c = camera_at((KEK_FVec3){0.5f, 1.f, 3.5f}, -PI_F / 2.f + 0.6f, 0.f);
    unsigned seen = assert_nothing_lost(c);
    TEST_ASSERT_TRUE((seen & 2u) != 0u);
    TEST_ASSERT_TRUE(level.rects[1].x0 <= 0);
    /* And with the near plane's cut through the doorway itself: a corner
       behind the camera, the rest in front. */
    for (int i = 0; i < 16; ++i) {
        float yaw = -PI_F / 2.f + (float)i * 0.1f;
        (void)assert_nothing_lost(camera_at((KEK_FVec3){0.9f, 1.f, 4.f}, yaw, 0.f));
        (void)assert_nothing_lost(camera_at((KEK_FVec3){-0.9f, 0.3f, 4.f}, -yaw, 0.4f));
    }
}

static void test_standing_in_a_doorway(void) {
    build_ok(row_desc());
    /* On the portal, looking along it: both rooms, the whole screen each. */
    for (int i = 0; i < 8; ++i) {
        KEK_camera c = camera_at((KEK_FVec3){0.f, 1.f, 4.25f}, (float)i * PI_F / 4.f, 0.f);
        unsigned seen = assert_nothing_lost(c);
        TEST_ASSERT_EQUAL_HEX(3u, seen & 3u);
        TEST_ASSERT_EQUAL_INT32(0, level.rects[1].x0);
        TEST_ASSERT_EQUAL_INT32(KEK_TEST_WIDTH, level.rects[1].x1);
    }
    /* Closer than the near plane, on either side, looking away from it: the
       other room is seen though it cannot show. That is the price of not
       losing it when the camera turns. */
    (void)assert_nothing_lost(camera_at((KEK_FVec3){0.f, 1.f, 4.25f - 0.04f}, PI_F, 0.f));
    TEST_ASSERT_EQUAL_HEX(3u, seen_bits());
    (void)assert_nothing_lost(camera_at((KEK_FVec3){0.f, 1.f, 4.25f + 0.04f}, 0.f, 0.f));
    TEST_ASSERT_EQUAL_HEX(7u, seen_bits());
}

static void test_closed_portal_stops_visibility(void) {
    build_ok(row_desc());
    level.portals[1].closed = 1;
    TEST_ASSERT_EQUAL_UINT16(2, see_from(camera_at((KEK_FVec3){0.f, 1.f, -3.f}, 0.f, 0.f)));
    TEST_ASSERT_EQUAL_HEX(3u, seen_bits());
    level.portals[0].closed = 1;
    TEST_ASSERT_EQUAL_UINT16(1, see_from(camera_at((KEK_FVec3){0.f, 1.f, -3.f}, 0.f, 0.f)));
    /* Standing in it changes nothing: shut is shut. */
    TEST_ASSERT_EQUAL_UINT16(1, see_from(camera_at((KEK_FVec3){0.f, 1.f, 4.25f}, PI_F / 2.f, 0.f)));
    level.portals[0].closed = 0;
    level.portals[1].closed = 0;
    TEST_ASSERT_EQUAL_UINT16(3, see_from(camera_at((KEK_FVec3){0.f, 1.f, -3.f}, 0.f, 0.f)));
}

static void test_room_reached_two_ways(void) {
    build_ok(two_doors_desc());
    /* Through the left door only the second room; the third's door is
       across, out of line. */
    TEST_ASSERT_EQUAL_HEX(3u, assert_nothing_lost(camera_at((KEK_FVec3){-4.f, 1.f, -5.f}, 0.f, 0.f)));
    /* From the middle, looking north, both doors: the second room's
       rectangle is the box round both, and the third shows through it. */
    TEST_ASSERT_EQUAL_HEX(7u, assert_nothing_lost(camera_at((KEK_FVec3){0.f, 1.f, -5.5f}, 0.f, 0.f)));
    TEST_ASSERT_TRUE(level.rects[1].x0 < 100 && level.rects[1].x1 > 220);
    /* From the second room, back through both doors and on: the cycle
       hall -> room -> hall ends, and the hall is seen once. */
    TEST_ASSERT_EQUAL_HEX(3u, assert_nothing_lost(camera_at((KEK_FVec3){0.f, 1.f, 5.f}, PI_F, 0.f)));
}

/* Rooms with volumes and no brushes: what the walk does, apart from what is
   drawn. */
static void graph_room(int r, KEK_AABB volume) {
    memset(&room_descs[r], 0, sizeof(room_descs[r]));
    room_descs[r].volume[0] = volume;
    room_descs[r].volume_count = 1;
}

static void test_edge_on_portal(void) {
    KEK_LevelDesc d;
    graph_room(0, box(0.f, 0.f, 0.f, 4.f, 3.f, 4.f));
    graph_room(1, box(0.f, 0.f, 4.f, 4.f, 3.f, 8.f));
    portal_descs[0].rect = box(1.f, 0.f, 4.f, 3.f, 2.f, 4.f);
    portal_descs[0].rooms[0] = 0;
    portal_descs[0].rooms[1] = 1;
    portal_descs[0].closed = 0;
    d = desc_of(2, 1);
    build_ok(d);
    /* In the portal's plane, to one side, looking along it: a line. */
    TEST_ASSERT_EQUAL_UINT16(2, see_from(camera_at((KEK_FVec3){0.2f, 1.f, 4.f}, -PI_F / 2.f, 0.f)));
    TEST_ASSERT_TRUE(level.rects[1].x1 - level.rects[1].x0 <= 8);
    TEST_ASSERT_TRUE(level.rects[1].x0 <= (int32_t)KEK_TEST_WIDTH / 2 && level.rects[1].x1 >= (int32_t)KEK_TEST_WIDTH / 2);
    /* Looking down on it from above, edge-on the other way. */
    TEST_ASSERT_EQUAL_UINT16(2, see_from(camera_at((KEK_FVec3){2.f, 2.9f, 4.f}, 0.f, -PI_F / 2.f + 0.01f)));
}

static void test_cycle_is_finite(void) {
    KEK_LevelDesc d;
    /* A ring of four rooms round a pillar, every door open: the walk goes
       round and stops. */
    graph_room(0, box(0.f, 0.f, 0.f, 4.f, 3.f, 4.f));
    graph_room(1, box(4.f, 0.f, 0.f, 8.f, 3.f, 4.f));
    graph_room(2, box(4.f, 0.f, 4.f, 8.f, 3.f, 8.f));
    graph_room(3, box(0.f, 0.f, 4.f, 4.f, 3.f, 8.f));
    portal_descs[0] = (KEK_LevelPortalDesc){box(4.f, 0.f, 1.f, 4.f, 2.f, 3.f), {0, 1}, 0};
    portal_descs[1] = (KEK_LevelPortalDesc){box(5.f, 0.f, 4.f, 7.f, 2.f, 4.f), {1, 2}, 0};
    portal_descs[2] = (KEK_LevelPortalDesc){box(4.f, 0.f, 5.f, 4.f, 2.f, 7.f), {2, 3}, 0};
    portal_descs[3] = (KEK_LevelPortalDesc){box(1.f, 0.f, 4.f, 3.f, 2.f, 4.f), {3, 0}, 0};
    d = desc_of(4, 4);
    build_ok(d);
    for (int i = 0; i < 16; ++i) {
        (void)see_from(camera_at((KEK_FVec3){2.f, 1.f, 2.f}, (float)i * PI_F / 8.f, 0.f));
        TEST_ASSERT_TRUE(level.seen[0]);
    }
    /* Towards the pillar's corner, both doors in view: round it both ways
       to the room diagonally opposite. */
    TEST_ASSERT_EQUAL_UINT16(4, see_from(camera_at((KEK_FVec3){1.f, 1.f, 1.f}, -PI_F / 4.f, 0.f)));
}

static void test_long_chain_is_walked_to_the_end(void) {
    static KEK_LevelRoomDesc chain_rooms[KEK_LEVEL_ROOMS_MAX];
    static KEK_LevelPortalDesc chain_portals[KEK_LEVEL_ROOMS_MAX - 1];
    KEK_LevelDesc d;

    memset(chain_rooms, 0, sizeof(chain_rooms));
    for (uint16_t r = 0; r < KEK_LEVEL_ROOMS_MAX; ++r) {
        chain_rooms[r].volume[0] = box(0.f, 0.f, (float)r * 4.f, 4.f, 3.f, (float)(r + 1) * 4.f);
        chain_rooms[r].volume_count = 1;
        if (r + 1u < KEK_LEVEL_ROOMS_MAX) {
            chain_portals[r] = (KEK_LevelPortalDesc){box(0.f, 0.f, (float)(r + 1) * 4.f, 4.f, 3.f, (float)(r + 1) * 4.f),
                                                     {r, (uint16_t)(r + 1)}, 0};
        }
    }
    memset(&d, 0, sizeof(d));
    d.rooms = chain_rooms;
    d.rooms_count = KEK_LEVEL_ROOMS_MAX;
    d.portals = chain_portals;
    d.portals_count = KEK_LEVEL_ROOMS_MAX - 1;
    build_ok(d);
    /* Down a straight tunnel of open doors 512 long: every one shows, until
       the far plane, which the walk does not cut at. */
    TEST_ASSERT_EQUAL_UINT16(KEK_LEVEL_ROOMS_MAX, see_from(camera_at((KEK_FVec3){2.f, 1.5f, 1.f}, 0.f, 0.f)));
    /* Turned round: one. */
    TEST_ASSERT_EQUAL_UINT16(1, see_from(camera_at((KEK_FVec3){2.f, 1.5f, 1.f}, PI_F, 0.f)));
}

static void test_lost_camera_sees_everything(void) {
    build_ok(row_desc());
    /* Inside the wall beside the door. */
    TEST_ASSERT_EQUAL_UINT16(3, see_from(camera_at((KEK_FVec3){2.f, 1.f, 4.2f}, PI_F, 0.f)));
    TEST_ASSERT_EQUAL_UINT16(KEK_LEVEL_ROOM_NONE, level.camera_room);
    /* Back in the hall: found again. */
    {
        KEK_camera c = camera_at((KEK_FVec3){0.f, 1.f, 0.f}, PI_F, 0.f);
        TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
        TEST_ASSERT_EQUAL_UINT16(1, kek_level_see(&e, &level));
        TEST_ASSERT_EQUAL_UINT16(0, level.camera_room);
    }
}

static void test_see_all(void) {
    build_ok(row_desc());
    level.see_all = 1;
    TEST_ASSERT_EQUAL_UINT16(3, see_from(camera_at((KEK_FVec3){0.f, 1.f, 0.f}, PI_F, 0.f)));
}

static void test_draw_draws_only_what_was_seen(void) {
    KEK_camera c = camera_at((KEK_FVec3){0.f, 1.f, 2.f}, PI_F, 0.f);
    build_ok(row_desc());
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_level_draw(&e, &level);
    TEST_ASSERT_EQUAL_INT(KEK_TEST_WIDTH * KEK_TEST_HEIGHT, kek_test_frame_count(&e, ROOM_COLOR(0)));
    kek_test_frame_assert_guards();
}

/* A cheap random number in [0, 1), the same on every run and target. */
static uint32_t sweep_state;
static float sweep_random(void) {
    sweep_state = sweep_state * 1664525u + 1013904223u;
    return (float)(sweep_state >> 8) / 16777216.f;
}

static float lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

/* Cameras all over the level: anywhere in a room's volume, kept further
   from its faces than the near plane reaches (or the camera would see
   through the wall, a thing of its own); and in the holes, at every depth,
   right onto the portals. Every direction. */
static void sweep(int cameras) {
    sweep_state = 12345u;
    for (int i = 0; i < cameras; ++i) {
        uint16_t r = (uint16_t)(sweep_random() * (float)level.rooms_count);
        const KEK_LevelRoom* room = &level.rooms[r < level.rooms_count ? r : 0];
        uint8_t b = (uint8_t)(sweep_random() * (float)room->volume_count);
        KEK_AABB v = room->volume[b < room->volume_count ? b : 0];
        float m = 0.15f;
        float mz = b == 0 ? m : 0.f;
        float t = sweep_random();
        KEK_FVec3 p = {lerp(v.min.x + m, v.max.x - m, sweep_random()), lerp(v.min.y + m, v.max.y - m, sweep_random()),
                       lerp(v.min.z + mz, v.max.z - mz, t)};
        float yaw = sweep_random() * 2.f * PI_F;
        float pitch = (sweep_random() - 0.5f) * 2.4f;
        if (b != 0 && sweep_random() < 0.3f) {
            p.z = sweep_random() < 0.5f ? v.min.z : v.max.z; /* on the portal, or at the hole's mouth */
        }
        (void)assert_nothing_lost(camera_at(p, yaw, pitch));
    }
}

static void test_sweep_row(void) {
    build_ok(row_desc());
    sweep(300);
}

/* The case the cut short of the camera is for: a little further from a
   portal than the near plane, looking nearly along it, so the part of the
   doorway the room behind shows through is a sliver right beside the
   camera, at a fraction of the near plane's depth. */
static void test_sweep_beside_a_portal(void) {
    build_ok(row_desc());
    sweep_state = 777u;
    for (int i = 0; i < 400; ++i) {
        const KEK_LevelPortal* p = &level.portals[sweep_random() < 0.5f ? 0 : 1];
        float side = sweep_random() < 0.5f ? -1.f : 1.f;
        float d = 0.05f + 0.3f * sweep_random() * sweep_random();
        KEK_FVec3 at = {lerp(p->rect.min.x + 0.2f, p->rect.max.x - 0.2f, sweep_random()),
                        lerp(p->rect.min.y + 0.2f, p->rect.max.y - 0.2f, sweep_random()), p->rect.min.z + side * d};
        float yaw = (sweep_random() < 0.5f ? PI_F / 2.f : -PI_F / 2.f) + (sweep_random() - 0.5f) * 1.2f;
        (void)assert_nothing_lost(camera_at(at, yaw, (sweep_random() - 0.5f) * 0.8f));
    }
}

static void test_sweep_two_doors(void) {
    build_ok(two_doors_desc());
    sweep(300);
}

/* ---- Baked light: no cracks ----

   The row lit by a light in each room, so that the bake cuts most of its
   sides on the grid and leaves some whole, then drawn from cameras all over
   it with every room drawn: the rooms are closed boxes, so any pixel left
   at the clear colour leaked between triangles. The shading table is made
   the identity first, so that no shade turns a brush's colour into index 0.

   The unlit row is not free of them: low cameras see the odd pixel through
   the concave corners where walls stand on the floor and against each
   other, which the rasteriser's rounding of each triangle's corners on its
   own leaves uncovered whatever the triangulation (found by this sweep;
   BACKLOG, Tier 7). Those are not T-junctions, which test_light checks for
   directly. What is asserted here is that the cut, with three to four times
   the triangles, leaks no more than the row did before it, from the same
   cameras. */

static uint8_t lit_cuts[ROOMS_TEST * BRUSHES_PER_ROOM];
static uint8_t lit_shades[65536];
static KEK_LevelRoomLight lit_rooms[ROOMS_TEST];
static KEK_LevelLight row_lights[3];

static KEK_LevelDesc lit_row_desc(KEK_LevelBaked* baked) {
    KEK_LevelDesc d = row_desc();
    KEK_LevelLighting lighting;

    for (int r = 0; r < 3; ++r) {
        row_lights[r].position = (KEK_FVec3){ROW[r].x0 + 1.f, 2.f, (ROW[r].z0 + ROW[r].z1) * 0.5f};
        row_lights[r].brightness = 1.5f;
        row_lights[r].radius = 7.f;
    }
    memset(&lighting, 0, sizeof(lighting));
    lighting.lights = row_lights;
    lighting.lights_count = 3;
    lighting.ambient = 0.1f;
    lighting.grid = 1.f; /* finer than the default, for more cut sides in rooms this small */
    memset(baked, 0, sizeof(*baked));
    baked->cuts = lit_cuts;
    baked->cuts_count = sizeof(lit_cuts);
    baked->shades = lit_shades;
    baked->shades_count = sizeof(lit_shades);
    baked->rooms = lit_rooms;
    baked->rooms_count = ROOMS_TEST;
    TEST_ASSERT_EQUAL_INT(KEK_LEVEL_OK, kek_level_bake_light(&d, &lighting, baked, 0));
    d.baked = baked;
    return d;
}

/* Pixels left at the clear colour with every room drawn from c. */
static int background_pixels(KEK_camera c) {
    kek_test_frame_clear(&e);
    level.see_all = 1;
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_level_draw(&e, &level);
    return kek_test_frame_count(&e, 0);
}

/* Background pixels from `cameras` cameras all over the level, in all;
   *out_cameras how many cameras saw any. */
static long crack_sweep(int cameras, int* out_cameras) {
    long total = 0;
    *out_cameras = 0;
    sweep_state = 4242u;
    for (int i = 0; i < cameras; ++i) {
        uint16_t r = (uint16_t)(sweep_random() * (float)level.rooms_count);
        const KEK_LevelRoom* room = &level.rooms[r < level.rooms_count ? r : 0];
        KEK_AABB v = room->volume[0];
        float m = 0.15f;
        KEK_FVec3 p = {lerp(v.min.x + m, v.max.x - m, sweep_random()), lerp(v.min.y + m, v.max.y - m, sweep_random()),
                       lerp(v.min.z + m, v.max.z - m, sweep_random())};
        KEK_camera c = camera_at(p, sweep_random() * 2.f * PI_F, (sweep_random() - 0.5f) * 2.4f);
        int cracks = background_pixels(c);
        total += cracks;
        *out_cameras += cracks != 0;
    }
    return total;
}

static void test_lit_sweep_has_no_cracks(void) {
    static uint8_t identity[256 * KEK_PALETTE_SHADING_LEVELS];
    KEK_LevelBaked baked;
    unsigned cut = 0, whole = 0;
    long unlit, lit;
    int unlit_cameras, lit_cameras;
    char message[96];

    for (int i = 0; i < 256 * KEK_PALETTE_SHADING_LEVELS; ++i) {
        identity[i] = (uint8_t)(i % 256);
    }
    kek_set_shading_palette(&e, identity);

    build_ok(row_desc());
    unlit = crack_sweep(300, &unlit_cameras);

    build_ok(lit_row_desc(&baked));
    /* Both kinds of side, or the sweep proves less than it says. */
    for (uint32_t b = 0; b < baked.cuts_count; ++b) {
        for (int s = 0; s < 6; ++s) {
            cut += (lit_cuts[b] >> s) & 1u;
            whole += !((lit_cuts[b] >> s) & 1u);
        }
    }
    TEST_ASSERT_TRUE(cut > 20);
    TEST_ASSERT_TRUE(whole > 20);
    lit = crack_sweep(300, &lit_cameras);
    (void)snprintf(message, sizeof message, "leaked: unlit %ld pixels from %d cameras, lit %ld from %d", unlit,
                   unlit_cameras, lit, lit_cameras);
    TEST_MESSAGE(message);
    TEST_ASSERT_TRUE_MESSAGE(lit <= unlit && lit_cameras <= unlit_cameras, message);
}

/* ---- Entities ---- */

static void test_entity_starts_in_no_room(void) {
    KEK_Entity ent;
    kek_entity_init(&ent, kek_default_cube_model_handle(&e),
                    (KEK_Transform3D){{0.f, 0.f, 4.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}});
    TEST_ASSERT_EQUAL_UINT16(KEK_ENTITY_NO_ROOM, ent.room);
    TEST_ASSERT_EQUAL_UINT16(KEK_LEVEL_ROOM_NONE, ent.room);
}

static int entity_paints(const KEK_Entity* ent, const uint8_t* seen, uint16_t rooms) {
    KEK_camera c = KEK_DEFAULT_CAMERA;
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_entity_draw_seen(&e, ent, 1, seen, rooms);
    return kek_test_frame_painted(&e);
}

static void test_entity_pass_skips_rooms_not_seen(void) {
    const uint8_t seen[3] = {1, 0, 1};
    KEK_Entity ent;
    kek_entity_init(&ent, kek_default_cube_model_handle(&e),
                    (KEK_Transform3D){{0.f, 0.f, 4.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}});

    TEST_ASSERT_TRUE(entity_paints(&ent, seen, 3) > 0); /* no room: drawn */
    ent.room = 0;
    TEST_ASSERT_TRUE(entity_paints(&ent, seen, 3) > 0);
    ent.room = 1;
    TEST_ASSERT_EQUAL_INT(0, entity_paints(&ent, seen, 3));
    TEST_ASSERT_TRUE(entity_paints(&ent, 0, 0) > 0); /* nothing said: drawn */
    ent.room = 7;
    TEST_ASSERT_TRUE(entity_paints(&ent, seen, 3) > 0); /* past the rooms: drawn */
    /* kek_entity_draw is the pass with nothing said. */
    ent.room = 1;
    kek_test_frame_clear(&e);
    kek_entity_draw(&e, &ent, 1);
    TEST_ASSERT_TRUE(kek_test_frame_painted(&e) > 0);
}

static void test_entity_rooms_from_the_level(void) {
    KEK_Entity ents[2];
    KEK_camera c = camera_at((KEK_FVec3){0.f, 1.f, 0.f}, PI_F, 0.f);
    build_ok(row_desc());
    kek_entity_init(&ents[0], kek_default_cube_model_handle(&e),
                    (KEK_Transform3D){{0.f, 0.5f, -2.f}, {0.f, 0.f, 0.f}, {0.5f, 0.5f, 0.5f}});
    kek_entity_init(&ents[1], kek_default_cube_model_handle(&e),
                    (KEK_Transform3D){{0.f, 0.5f, 12.f}, {0.f, 0.f, 0.f}, {0.5f, 0.5f, 0.5f}});
    for (int i = 0; i < 2; ++i) {
        ents[i].room = kek_level_locate(&level, ents[i].transform.position, ents[i].room);
    }
    TEST_ASSERT_EQUAL_UINT16(0, ents[0].room);
    TEST_ASSERT_EQUAL_UINT16(2, ents[1].room);
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    TEST_ASSERT_EQUAL_UINT16(1, kek_level_see(&e, &level));
    kek_entity_draw_seen(&e, &ents[1], 1, level.seen, level.rooms_count);
    TEST_ASSERT_EQUAL_INT(0, kek_test_frame_painted(&e));
    kek_entity_draw_seen(&e, &ents[0], 1, level.seen, level.rooms_count);
    TEST_ASSERT_TRUE(kek_test_frame_painted(&e) > 0);
}

/* ---- Fog and the sky ---- */

/* The row with its last room open to the sky. */
static void build_row_open_at_the_end(void) {
    KEK_LevelDesc d = row_desc();
    room_descs[2].sky = 1;
    build_ok(d);
    TEST_ASSERT_EQUAL_UINT8(0, level.rooms[0].sky);
    TEST_ASSERT_EQUAL_UINT8(0, level.rooms[1].sky);
    TEST_ASSERT_EQUAL_UINT8(1, level.rooms[2].sky);
}

#define FOG_INK 77

static uint8_t fog_frame[KEK_TEST_WIDTH * KEK_TEST_HEIGHT];

/* Down the row from the hall, the far room half way into the fog. */
static void draw_row_fogged(void) {
    KEK_camera c = camera_at((KEK_FVec3){0.f, 1.f, -3.f}, 0.f, 0.f);
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    kek_level_draw(&e, &level);
}

static void test_open_rooms_dissolve_and_closed_rooms_colour(void) {
    int differ = 0, far_room = 0;

    build_row_open_at_the_end();
    kek_3d_set_fog(&e, 6.f, 18.f);
    kek_3d_set_fog_color(&e, FOG_INK);

    /* Every room closed: colour fog throughout. */
    level.rooms[2].sky = 0;
    draw_row_fogged();
    memcpy(fog_frame, e.fb, sizeof(fog_frame));
    TEST_ASSERT_GREATER_THAN_INT(0, kek_test_frame_count(&e, FOG_INK));

    /* The far room open: where it was the fog colour it is empty now, depth
       and all; everything else is as it was, the hall and corridor still
       fading into the fog colour. */
    level.rooms[2].sky = 1;
    draw_row_fogged();
    for (int i = 0; i < (int)(KEK_TEST_WIDTH * KEK_TEST_HEIGHT); ++i) {
        if (fog_frame[i] != e.fb[i]) {
            TEST_ASSERT_EQUAL_UINT8(FOG_INK, fog_frame[i]);
            TEST_ASSERT_EQUAL_UINT8(0, e.fb[i]);
            TEST_ASSERT_EQUAL_UINT16(0, e.db[i]);
            ++differ;
        }
        far_room += e.fb[i] == ROOM_COLOR(2);
    }
    TEST_ASSERT_GREATER_THAN_INT(0, differ);
    TEST_ASSERT_GREATER_THAN_INT(0, far_room);
    TEST_ASSERT_GREATER_THAN_INT(0, kek_test_frame_count(&e, FOG_INK));
    /* The caller's mode comes back, whichever it was. */
    TEST_ASSERT_EQUAL_UINT8(KEK_FOG_COLOR, e.light.fog_mode);
    kek_3d_set_fog_mode(&e, KEK_FOG_DISSOLVE);
    draw_row_fogged();
    TEST_ASSERT_EQUAL_UINT8(KEK_FOG_DISSOLVE, e.light.fog_mode);
    kek_test_frame_assert_guards();
}

static void test_fog_room_sets_the_mode_by_the_flag(void) {
    build_row_open_at_the_end();
    TEST_ASSERT_TRUE(kek_level_fog_room(&e, &level, 2));
    TEST_ASSERT_EQUAL_UINT8(KEK_FOG_DISSOLVE, e.light.fog_mode);
    TEST_ASSERT_TRUE(kek_level_fog_room(&e, &level, 0));
    TEST_ASSERT_EQUAL_UINT8(KEK_FOG_COLOR, e.light.fog_mode);
    kek_3d_set_fog_mode(&e, KEK_FOG_DISSOLVE);
    TEST_ASSERT_FALSE(kek_level_fog_room(&e, &level, KEK_LEVEL_ROOM_NONE));
    TEST_ASSERT_FALSE(kek_level_fog_room(&e, &level, 3));
    TEST_ASSERT_FALSE(kek_level_fog_room(&e, 0, 0));
    TEST_ASSERT_EQUAL_UINT8(KEK_FOG_DISSOLVE, e.light.fog_mode);
}

/* What one entity paints from the hall looking down the row, through the
   level's entity pass, with the caller's fog mode as given. */
static int entity_paints_in_level(const KEK_Entity* ent, KEK_FogMode caller) {
    KEK_camera c = camera_at((KEK_FVec3){0.f, 1.f, -3.f}, 0.f, 0.f);
    kek_test_frame_clear(&e);
    TEST_ASSERT_TRUE(kek_3d_begin_view(&e, &c));
    TEST_ASSERT_EQUAL_UINT16(3, kek_level_see(&e, &level));
    kek_3d_set_fog_mode(&e, caller);
    kek_entity_draw_level(&e, ent, 1, &level);
    TEST_ASSERT_EQUAL_UINT8(caller, e.light.fog_mode);
    return kek_test_frame_painted(&e);
}

/* An entity takes its room's fog: half fogged, a cube in the open room
   loses about half its pixels, one in a closed room keeps them all, in the
   fog colour; one in no room takes the caller's. */
static void test_entities_take_their_rooms_fog(void) {
    KEK_Entity ent;
    int colour, open, none_colour, none_dissolve;

    build_row_open_at_the_end();
    kek_3d_set_fog(&e, 6.f, 18.f);
    kek_3d_set_fog_color(&e, FOG_INK);
    kek_entity_init(&ent, kek_default_cube_model_handle(&e),
                    (KEK_Transform3D){{0.f, 1.f, 12.f}, {0.f, 0.f, 0.f}, {2.f, 2.f, 2.f}});
    ent.room = kek_level_locate(&level, ent.transform.position, KEK_LEVEL_ROOM_NONE);
    TEST_ASSERT_EQUAL_UINT16(2, ent.room);

    open = entity_paints_in_level(&ent, KEK_FOG_COLOR);
    level.rooms[2].sky = 0;
    colour = entity_paints_in_level(&ent, KEK_FOG_DISSOLVE);
    TEST_ASSERT_GREATER_THAN_INT(0, open);
    TEST_ASSERT_TRUE(open < colour * 3 / 4);
    TEST_ASSERT_TRUE(open > colour / 4);

    ent.room = KEK_ENTITY_NO_ROOM;
    none_colour = entity_paints_in_level(&ent, KEK_FOG_COLOR);
    none_dissolve = entity_paints_in_level(&ent, KEK_FOG_DISSOLVE);
    TEST_ASSERT_EQUAL_INT(colour, none_colour);
    TEST_ASSERT_EQUAL_INT(open, none_dissolve);
}

static int sky_seen_from(KEK_camera c) {
    (void)see_from(c);
    return kek_level_sky_seen(&level);
}

static void test_sky_seen_through_portals(void) {
    build_row_open_at_the_end();
    /* Down the row from the hall: the open room shows through two doors. */
    TEST_ASSERT_TRUE(sky_seen_from(camera_at((KEK_FVec3){0.f, 1.f, -3.f}, 0.f, 0.f)));
    /* The hall's back wall: only the hall. */
    TEST_ASSERT_FALSE(sky_seen_from(camera_at((KEK_FVec3){0.f, 1.f, 2.f}, PI_F, 0.f)));
    /* In the corridor, looking on and looking back. */
    TEST_ASSERT_TRUE(sky_seen_from(camera_at((KEK_FVec3){0.f, 1.f, 6.f}, 0.f, 0.f)));
    TEST_ASSERT_FALSE(sky_seen_from(camera_at((KEK_FVec3){0.f, 1.f, 8.f}, PI_F, 0.f)));
    /* In the open room itself, facing its wall. */
    TEST_ASSERT_TRUE(sky_seen_from(camera_at((KEK_FVec3){0.f, 1.f, 14.f}, 0.f, 0.f)));
    /* A shut door: the open room is not seen, so neither is the sky. */
    level.portals[1].closed = 1;
    TEST_ASSERT_FALSE(sky_seen_from(camera_at((KEK_FVec3){0.f, 1.f, -3.f}, 0.f, 0.f)));
    level.portals[1].closed = 0;
    /* Lost in a wall, every room is seen, the open one too. */
    TEST_ASSERT_TRUE(sky_seen_from(camera_at((KEK_FVec3){2.f, 1.f, 4.2f}, PI_F, 0.f)));
    /* No room open, no sky. */
    level.rooms[2].sky = 0;
    TEST_ASSERT_FALSE(sky_seen_from(camera_at((KEK_FVec3){0.f, 1.f, -3.f}, 0.f, 0.f)));
    TEST_ASSERT_FALSE(kek_level_sky_seen(0));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_build_row);
    RUN_TEST(test_portal_rooms_are_put_in_axis_order);
    RUN_TEST(test_portal_flat_within_epsilon);
    RUN_TEST(test_portal_off_the_volumes_is_rejected);
    RUN_TEST(test_portal_wider_than_the_hole_is_rejected);
    RUN_TEST(test_portal_between_rooms_that_do_not_meet_is_rejected);
    RUN_TEST(test_portal_on_one_side_only_is_rejected);
    RUN_TEST(test_portal_shapes_are_rejected);
    RUN_TEST(test_bad_rooms_are_rejected);
    RUN_TEST(test_limits);
    RUN_TEST(test_add_solid);
    RUN_TEST(test_arena_running_out);
    RUN_TEST(test_a_room_needs_no_brushes);
    RUN_TEST(test_locate);
    RUN_TEST(test_track_through_portals);
    RUN_TEST(test_track_falls_back_on_the_volumes);
    RUN_TEST(test_camera_is_tracked_between_frames);
    RUN_TEST(test_no_view_sees_nothing);
    RUN_TEST(test_looking_down_the_row_sees_it_all);
    RUN_TEST(test_facing_a_wall_sees_one_room);
    RUN_TEST(test_portal_behind_the_camera);
    RUN_TEST(test_portal_partly_behind_the_camera);
    RUN_TEST(test_standing_in_a_doorway);
    RUN_TEST(test_closed_portal_stops_visibility);
    RUN_TEST(test_room_reached_two_ways);
    RUN_TEST(test_edge_on_portal);
    RUN_TEST(test_cycle_is_finite);
    RUN_TEST(test_long_chain_is_walked_to_the_end);
    RUN_TEST(test_lost_camera_sees_everything);
    RUN_TEST(test_see_all);
    RUN_TEST(test_draw_draws_only_what_was_seen);
    RUN_TEST(test_sweep_row);
    RUN_TEST(test_sweep_two_doors);
    RUN_TEST(test_sweep_beside_a_portal);
    RUN_TEST(test_lit_sweep_has_no_cracks);
    RUN_TEST(test_entity_starts_in_no_room);
    RUN_TEST(test_entity_pass_skips_rooms_not_seen);
    RUN_TEST(test_entity_rooms_from_the_level);
    RUN_TEST(test_open_rooms_dissolve_and_closed_rooms_colour);
    RUN_TEST(test_fog_room_sets_the_mode_by_the_flag);
    RUN_TEST(test_entities_take_their_rooms_fog);
    RUN_TEST(test_sky_seen_through_portals);
    return UNITY_END();
}
