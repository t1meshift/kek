#include "kek_brush.h"

#include <float.h>
#include <math.h>
#include "kek.h"
#include "kek_internal.h"

/* A brush's corners, numbered as the default cube's: bit pattern by position
   rather than by index, see kek_brush_corner_. */
static const uint8_t KEK_BRUSH_CORNER_X_[8] = {0, 0, 1, 1, 0, 0, 1, 1};
static const uint8_t KEK_BRUSH_CORNER_Y_[8] = {0, 1, 1, 0, 0, 1, 1, 0};
static const uint8_t KEK_BRUSH_CORNER_Z_[8] = {0, 0, 0, 0, 1, 1, 1, 1};

/* Each side's corners in order round it, in the order of the KEK_BRUSH_*
   bits, wound as the default cube's faces are: clockwise from outside. A side
   with nothing on its edges is the two triangles fanned from the first. */
static const uint8_t KEK_BRUSH_SIDE_QUAD_[6][4] = {
    {2, 6, 7, 3}, /* +x */
    {0, 4, 5, 1}, /* -x */
    {6, 2, 1, 5}, /* +y */
    {3, 7, 4, 0}, /* -y */
    {7, 6, 5, 4}, /* +z */
    {2, 3, 0, 1}, /* -z */
};

/* How far a corner may be off a side's edge and still be on it, and how far
   inside the edge's ends it has to be to count as between them: brush
   coordinates are meant to be on a grid far coarser than this, and float
   keeps a level's coordinates finer than it. */
#define KEK_BRUSH_EPSILON_ (1.f / 1024.f)

/* A side's points: its corners and what lies on its edges. */
#define KEK_BRUSH_POLYGON_MAX_ (4 + KEK_BRUSH_SIDE_JOINS)
/* Cuts across one side, each a line of the 32 a point's mask has after the
   four edges. */
#define KEK_BRUSH_CUTS_MAX_ 28
/* Triangles of one side: n - 2 or n for each of its strips, whose points
   come to n and two a cut. */
#define KEK_BRUSH_TRIANGLES_MAX_ (KEK_BRUSH_POLYGON_MAX_ + 2 * KEK_BRUSH_CUTS_MAX_)
#define KEK_BRUSH_MIDDLES_MAX_ (KEK_BRUSH_CUTS_MAX_ + 1)

static int kek_brush_valid_(const KEK_Brush* b) {
    const KEK_AABB* box = &b->box;
    /* Written so that NaN fails: a finite min strictly below a finite max. */
    return box->min.x >= -FLT_MAX && box->max.x <= FLT_MAX && box->min.x < box->max.x
        && box->min.y >= -FLT_MAX && box->max.y <= FLT_MAX && box->min.y < box->max.y
        && box->min.z >= -FLT_MAX && box->max.z <= FLT_MAX && box->min.z < box->max.z;
}

static unsigned kek_brush_sides_(const KEK_Brush* b) {
    return b->sides ? (b->sides & KEK_BRUSH_ALL) : KEK_BRUSH_ALL;
}

static KEK_FVec3 kek_brush_corner_(const KEK_AABB* box, int corner) {
    return (KEK_FVec3){
        KEK_BRUSH_CORNER_X_[corner] ? box->max.x : box->min.x,
        KEK_BRUSH_CORNER_Y_[corner] ? box->max.y : box->min.y,
        KEK_BRUSH_CORNER_Z_[corner] ? box->max.z : box->min.z
    };
}

/* Whether a corner is drawn, as a corner of a side that is built: the three
   sides through it are the ones its bits pick on each axis. */
static int kek_brush_corner_built_(unsigned sides, int corner) {
    unsigned x = KEK_BRUSH_CORNER_X_[corner] ? KEK_BRUSH_POS_X : KEK_BRUSH_NEG_X;
    unsigned y = KEK_BRUSH_CORNER_Y_[corner] ? KEK_BRUSH_POS_Y : KEK_BRUSH_NEG_Y;
    unsigned z = KEK_BRUSH_CORNER_Z_[corner] ? KEK_BRUSH_POS_Z : KEK_BRUSH_NEG_Z;
    return (sides & (x | y | z)) != 0;
}

static float kek_brush_axis_(KEK_FVec3 p, int axis) {
    return axis == 0 ? p.x : axis == 1 ? p.y : p.z;
}

static void kek_brush_set_axis_(KEK_FVec3* p, int axis, float value) {
    if (axis == 0) {
        p->x = value;
    } else if (axis == 1) {
        p->y = value;
    } else {
        p->z = value;
    }
}

/* World-space planar mapping: the two axes in the side's plane, v running
   down so a texture stands upright on a wall. */
static KEK_FVec2 kek_brush_uv_(KEK_FVec3 p, int side, float repeat) {
    switch (side) {
        case 0: case 1: return (KEK_FVec2){p.z / repeat, -p.y / repeat};
        case 2: case 3: return (KEK_FVec2){p.x / repeat, p.z / repeat};
        default: return (KEK_FVec2){p.x / repeat, -p.y / repeat};
    }
}

/* ---- Joining sides at the corners of others ----

   Where a corner of one brush lies on the edge of another's side, in the
   middle of it rather than at its end, the two meet at a T: the side's edge
   is one long edge on screen, the other's two short ones end at the corner,
   and the rasteriser rounds the corner and the long edge's ends to pixels on
   their own, so a line of pixels between them belongs to neither and the
   background shows through. The template's hall floor did that where the
   doorway's floor met its long north edge, and its walls where they met the
   ceiling. So each side takes the corners that lie on its edges as corners
   of its own, as Quake's qbsp did, and both sides of the seam are then made
   of the same pairs of points, rounded the same way.

   A wall whose top and bottom edges both take the corners of a wall standing
   against it, at the same place along, is cut across between them: then the
   line where the two walls meet is an edge of both, where without the cut
   one wall's edge ran across the other's face and, seen edge-on, rounding put
   the face's own edge half a pixel on the wrong side of it. */

/* A side as a polygon, in order round it from its first corner. lines says
   what each point is on: bit e for edge e, from corner e to the next, and
   bit 4 + k for cut k. corner is 1 + which of the side's own four it is, or 0
   for a point another brush put there. */
typedef struct KEK_BrushPolygon_ {
    KEK_FVec3 points[KEK_BRUSH_POLYGON_MAX_];
    uint32_t lines[KEK_BRUSH_POLYGON_MAX_];
    uint8_t corner[KEK_BRUSH_POLYGON_MAX_];
    int count;
} KEK_BrushPolygon_;

/* The edge points of a side while they are gathered, each edge's a run
   sorted by how far along it they are. */
typedef struct KEK_BrushJoins_ {
    KEK_FVec3 points[KEK_BRUSH_SIDE_JOINS];
    float along[KEK_BRUSH_SIDE_JOINS];
    uint8_t edge[KEK_BRUSH_SIDE_JOINS];
    int count;
} KEK_BrushJoins_;

/* A side's triangles: three points of the polygon each, where count + i is
   middle i, a point added inside a strip no point of its own can fan. */
typedef struct KEK_BrushFan_ {
    uint8_t triangles[KEK_BRUSH_TRIANGLES_MAX_][3];
    KEK_FVec3 middles[KEK_BRUSH_MIDDLES_MAX_];
    int triangles_count, middles_count;
} KEK_BrushFan_;

/* Where corners come from: the model's own brushes, then the others. grid is
   the light grid's step for a lit model, whose cut sides' grid points go on
   edges too, and 0 for one that is not lit. */
typedef struct KEK_BrushSources_ {
    KEK_BrushCutList own;
    /* One of the two, the second for a lit model. */
    const KEK_BrushList* others;
    const KEK_BrushCutList* cut_others;
    uint16_t others_count;
    float grid;
} KEK_BrushSources_;

/* List l of the sources: the model's own, then the others. */
static KEK_BrushCutList kek_brush_source_(const KEK_BrushSources_* from, uint32_t l) {
    KEK_BrushCutList out;
    if (l == 0) {
        return from->own;
    }
    if (from->cut_others) {
        return from->cut_others[l - 1u];
    }
    out.brushes = from->others[l - 1u].brushes;
    out.count = from->others[l - 1u].count;
    out.cuts = 0;
    return out;
}

/* Puts the point at `at` along edge e, which starts at `from` and runs along
   `axis` in direction `sign`, into its place in the run; once, since corners
   two brushes share come twice. 0 when the side has no room left. */
static int kek_brush_insert_(KEK_BrushJoins_* j, KEK_FVec3 from, int axis, float sign, int e, float at) {
    float d = (at - kek_brush_axis_(from, axis)) * sign;
    int i = 0;

    while (i < j->count && j->edge[i] < e) {
        ++i;
    }
    for (; i < j->count && j->edge[i] == e; ++i) {
        if (fabsf(j->along[i] - d) <= KEK_BRUSH_EPSILON_) {
            return 1;
        }
        if (j->along[i] > d) {
            break;
        }
    }
    if (j->count == KEK_BRUSH_SIDE_JOINS) {
        return 0;
    }
    for (int k = j->count; k > i; --k) {
        j->points[k] = j->points[k - 1];
        j->along[k] = j->along[k - 1];
        j->edge[k] = j->edge[k - 1];
    }
    j->points[i] = from;
    kek_brush_set_axis_(&j->points[i], axis, at);
    j->along[i] = d;
    j->edge[i] = (uint8_t)e;
    ++j->count;
    return 1;
}

/* A side's corners in order round it, and each edge's axis and direction:
   edge e runs from c[e] to c[e + 1] along axis[e], sign[e] the way it goes. */
typedef struct KEK_BrushSide_ {
    KEK_FVec3 c[4];
    int axis[4];
    float sign[4];
    /* The side as a flat box, for a quick no to brushes nowhere near it. */
    KEK_AABB rect;
} KEK_BrushSide_;

static void kek_brush_side_(const KEK_Brush* b, int s, KEK_BrushSide_* side) {
    const uint8_t* quad = KEK_BRUSH_SIDE_QUAD_[s];

    for (int e = 0; e < 4; ++e) {
        side->c[e] = kek_brush_corner_(&b->box, quad[e]);
    }
    for (int e = 0; e < 4; ++e) {
        KEK_FVec3 from = side->c[e], to = side->c[(e + 1) & 3];
        side->axis[e] = from.x != to.x ? 0 : from.y != to.y ? 1 : 2;
        side->sign[e] = kek_brush_axis_(to, side->axis[e]) > kek_brush_axis_(from, side->axis[e]) ? 1.f : -1.f;
    }
    side->rect.min = side->rect.max = side->c[0];
    for (int e = 1; e < 4; ++e) {
        side->rect.min.x = KEK_MIN(side->rect.min.x, side->c[e].x);
        side->rect.min.y = KEK_MIN(side->rect.min.y, side->c[e].y);
        side->rect.min.z = KEK_MIN(side->rect.min.z, side->c[e].z);
        side->rect.max.x = KEK_MAX(side->rect.max.x, side->c[e].x);
        side->rect.max.y = KEK_MAX(side->rect.max.y, side->c[e].y);
        side->rect.max.z = KEK_MAX(side->rect.max.z, side->c[e].z);
    }
}

static int kek_brush_near_(const KEK_Brush* o, const KEK_AABB* rect) {
    return !(o->box.min.x > rect->max.x + KEK_BRUSH_EPSILON_ || o->box.max.x < rect->min.x - KEK_BRUSH_EPSILON_
             || o->box.min.y > rect->max.y + KEK_BRUSH_EPSILON_ || o->box.max.y < rect->min.y - KEK_BRUSH_EPSILON_
             || o->box.min.z > rect->max.z + KEK_BRUSH_EPSILON_ || o->box.max.z < rect->min.z - KEK_BRUSH_EPSILON_);
}

/* Grid line k: the same float for every side that has it, which is what
   lets two sides' points meet exactly. */
static float kek_brush_grid_line_(int32_t k, float grid) {
    return (float)k * grid;
}

/* The grid points of every cut side among the sources whose edges lie along
   one of this side's, onto this side's edges: the points a cut neighbour
   has on the edge the two share, which this side has to have too or they
   meet at a T. Its own brush's other sides count: a wall's top meets its
   cut face. 0 when the side has no room left. */
static int kek_brush_grid_joins_(const KEK_BrushSide_* side, const KEK_BrushSources_* from, KEK_BrushJoins_* joins) {
    const float grid = from->grid;

    for (uint32_t l = 0; l <= from->others_count; ++l) {
        const KEK_BrushCutList list = kek_brush_source_(from, l);
        if (!list.cuts) {
            continue;
        }
        for (uint16_t k = 0; list.brushes && k < list.count; ++k) {
            const KEK_Brush* o = &list.brushes[k];
            unsigned cut = list.cuts[k] & kek_brush_sides_(o);

            if (!cut || !kek_brush_valid_(o) || !kek_brush_near_(o, &side->rect)) {
                continue;
            }
            for (int s = 0; s < 6; ++s) {
                KEK_BrushSide_ other;
                if (!((cut >> s) & 1u)) {
                    continue;
                }
                kek_brush_side_(o, s, &other);
                for (int f = 0; f < 4; ++f) {
                    int a = other.axis[f], u = (a + 1) % 3, v = (a + 2) % 3;
                    float lo2 = KEK_MIN(kek_brush_axis_(other.c[f], a), kek_brush_axis_(other.c[(f + 1) & 3], a));
                    float hi2 = KEK_MAX(kek_brush_axis_(other.c[f], a), kek_brush_axis_(other.c[(f + 1) & 3], a));
                    for (int e = 0; e < 4; ++e) {
                        const KEK_FVec3 c = side->c[e];
                        float elo, ehi, lo, hi;
                        int32_t first, last;
                        if (side->axis[e] != a
                            || fabsf(kek_brush_axis_(other.c[f], u) - kek_brush_axis_(c, u)) > KEK_BRUSH_EPSILON_
                            || fabsf(kek_brush_axis_(other.c[f], v) - kek_brush_axis_(c, v)) > KEK_BRUSH_EPSILON_) {
                            continue;
                        }
                        elo = KEK_MIN(kek_brush_axis_(c, a), kek_brush_axis_(side->c[(e + 1) & 3], a));
                        ehi = KEK_MAX(kek_brush_axis_(c, a), kek_brush_axis_(side->c[(e + 1) & 3], a));
                        /* Where the two edges overlap: only there is a point of the other's on this. */
                        lo = KEK_MAX(elo, lo2 - KEK_BRUSH_EPSILON_);
                        hi = KEK_MIN(ehi, hi2 + KEK_BRUSH_EPSILON_);
                        if (!(hi >= lo)) {
                            continue;
                        }
                        if ((hi - lo) / grid > (float)KEK_BRUSH_SIDE_JOINS) {
                            return 0; /* more points than a side takes, before counting them */
                        }
                        first = (int32_t)floorf(lo / grid);
                        last = (int32_t)ceilf(hi / grid);
                        for (int32_t g = first; g <= last; ++g) {
                            float at = kek_brush_grid_line_(g, grid);
                            if (at >= lo && at <= hi && at > elo + KEK_BRUSH_EPSILON_ && at < ehi - KEK_BRUSH_EPSILON_
                                && !kek_brush_insert_(joins, c, a, side->sign[e], e, at)) {
                                return 0;
                            }
                        }
                    }
                }
            }
        }
    }
    return 1;
}

/* Side s of b as a polygon: its corners and every drawn corner of the
   sources' brushes that lies strictly inside one of its edges, put onto the
   edge exactly; on a lit model's side that is not cut itself, the grid
   points of the cut sides along its edges too. 0 when there are more than
   KEK_BRUSH_SIDE_JOINS. */
static int kek_brush_polygon_(const KEK_Brush* b, int s, const KEK_BrushSources_* from, int cut,
                              KEK_BrushPolygon_* poly) {
    KEK_BrushJoins_ joins;
    KEK_BrushSide_ side;
    const KEK_FVec3* c = side.c;
    const int* axis = side.axis;
    const float* sign = side.sign;
    int n = 0, i = 0;

    joins.count = 0;
    kek_brush_side_(b, s, &side);

    for (uint32_t l = 0; l <= from->others_count; ++l) {
        const KEK_BrushCutList list = kek_brush_source_(from, l);
        for (uint16_t k = 0; list.brushes && k < list.count; ++k) {
            const KEK_Brush* o = &list.brushes[k];
            unsigned sides;

            if (o == b || !kek_brush_valid_(o) || !kek_brush_near_(o, &side.rect)) {
                continue;
            }
            sides = kek_brush_sides_(o);
            for (int corner = 0; corner < 8; ++corner) {
                KEK_FVec3 p;
                if (!kek_brush_corner_built_(sides, corner)) {
                    continue;
                }
                p = kek_brush_corner_(&o->box, corner);
                for (int e = 0; e < 4; ++e) {
                    int a = axis[e], u = (a + 1) % 3, v = (a + 2) % 3;
                    float at = kek_brush_axis_(p, a);
                    float lo = KEK_MIN(kek_brush_axis_(c[e], a), kek_brush_axis_(c[(e + 1) & 3], a));
                    float hi = KEK_MAX(kek_brush_axis_(c[e], a), kek_brush_axis_(c[(e + 1) & 3], a));
                    if (fabsf(kek_brush_axis_(p, u) - kek_brush_axis_(c[e], u)) <= KEK_BRUSH_EPSILON_
                        && fabsf(kek_brush_axis_(p, v) - kek_brush_axis_(c[e], v)) <= KEK_BRUSH_EPSILON_
                        && at > lo + KEK_BRUSH_EPSILON_ && at < hi - KEK_BRUSH_EPSILON_) {
                        if (!kek_brush_insert_(&joins, c[e], a, sign[e], e, at)) {
                            return 0;
                        }
                        break;
                    }
                }
            }
        }
    }
    /* A cut side has every grid line across it already. */
    if (from->grid > 0.f && !cut && !kek_brush_grid_joins_(&side, from, &joins)) {
        return 0;
    }

    /* Each corner, then the run of its edge. */
    for (int e = 0; e < 4; ++e) {
        poly->points[n] = c[e];
        poly->lines[n] = (1u << e) | (1u << ((e + 3) & 3));
        poly->corner[n++] = (uint8_t)(e + 1);
        for (; i < joins.count && joins.edge[i] == e; ++i) {
            poly->points[n] = joins.points[i];
            poly->lines[n] = 1u << e;
            poly->corner[n++] = 0;
        }
    }
    poly->count = n;
    return 1;
}

/* Triangles over the ring of polygon points `ring`, n of them, convex and in
   order, onto fan. They fan from a point none of whose triangles would be
   flat, which is one whose lines hold no point of the ring but it and its two
   neighbours; with none such, from a middle point added inside. */
static void kek_brush_fan_(const KEK_BrushPolygon_* poly, const uint8_t* ring, int n, KEK_BrushFan_* fan) {
    int apex = -1;

    for (int i = 0; i < n && apex < 0; ++i) {
        uint32_t lines = poly->lines[ring[i]];
        int crowded = 0;
        for (int bit = 0; bit < 32 && !crowded; ++bit) {
            int on = 0;
            if (!((lines >> bit) & 1u)) {
                continue;
            }
            for (int k = 0; k < n; ++k) {
                on += (poly->lines[ring[k]] >> bit) & 1u;
            }
            crowded = on > 2;
        }
        if (!crowded) {
            apex = i;
        }
    }

    if (apex >= 0) {
        for (int k = 1; k + 1 < n; ++k) {
            uint8_t* t = fan->triangles[fan->triangles_count++];
            t[0] = ring[apex];
            t[1] = ring[(apex + k) % n];
            t[2] = ring[(apex + k + 1) % n];
        }
    } else {
        /* The points' average: inside, and on none of the ring's lines. */
        KEK_FVec3 middle = {0.f, 0.f, 0.f};
        uint8_t index = (uint8_t)(poly->count + fan->middles_count);
        for (int k = 0; k < n; ++k) {
            middle.x += poly->points[ring[k]].x;
            middle.y += poly->points[ring[k]].y;
            middle.z += poly->points[ring[k]].z;
        }
        fan->middles[fan->middles_count++] =
            (KEK_FVec3){middle.x / (float)n, middle.y / (float)n, middle.z / (float)n};
        for (int k = 0; k < n; ++k) {
            uint8_t* t = fan->triangles[fan->triangles_count++];
            t[0] = index;
            t[1] = ring[k];
            t[2] = ring[(k + 1) % n];
        }
    }
}

/* Pairs of points on opposite edges d and d + 2 at the same place along, at
   most KEK_BRUSH_CUTS_MAX_: their places in the polygon, the first ones in
   order along edge d, which is the reverse of the order along d + 2. */
static int kek_brush_cuts_(const KEK_BrushPolygon_* poly, int d, uint8_t* at_d, uint8_t* at_opposite) {
    int axis, cuts = 0;
    KEK_FVec3 from = poly->points[0], to = poly->points[0];

    for (int i = 0; i < poly->count; ++i) {
        if (poly->corner[i] == d + 1) {
            from = poly->points[i];
        } else if (poly->corner[i] == ((d + 1) & 3) + 1) {
            to = poly->points[i];
        }
    }
    axis = from.x != to.x ? 0 : from.y != to.y ? 1 : 2;
    for (int i = 0; i < poly->count && cuts < KEK_BRUSH_CUTS_MAX_; ++i) {
        if (poly->corner[i] || poly->lines[i] != 1u << d) {
            continue;
        }
        for (int k = 0; k < poly->count; ++k) {
            if (!poly->corner[k] && poly->lines[k] == 1u << (d + 2)
                && fabsf(kek_brush_axis_(poly->points[k], axis) - kek_brush_axis_(poly->points[i], axis))
                   <= KEK_BRUSH_EPSILON_) {
                at_d[cuts] = (uint8_t)i;
                at_opposite[cuts++] = (uint8_t)k;
                break;
            }
        }
    }
    return cuts;
}

/* A side's triangles. Cut across along whichever pair of opposite edges has
   more points facing each other, into strips that are fanned one by one;
   a side with nothing on its edges is one strip, its two triangles fanned
   from its first corner as they always were. */
static void kek_brush_triangulate_(KEK_BrushPolygon_* poly, KEK_BrushFan_* fan) {
    uint8_t cut_d[2][KEK_BRUSH_CUTS_MAX_], cut_o[2][KEK_BRUSH_CUTS_MAX_];
    uint8_t ring[KEK_BRUSH_POLYGON_MAX_];
    int cuts[2], d, n = poly->count, start = 0, from_a = 0, to_b;

    fan->triangles_count = 0;
    fan->middles_count = 0;
    cuts[0] = kek_brush_cuts_(poly, 0, cut_d[0], cut_o[0]);
    cuts[1] = kek_brush_cuts_(poly, 1, cut_d[1], cut_o[1]);
    d = cuts[1] > cuts[0];
    if (cuts[d] == 0) {
        for (int i = 0; i < n; ++i) {
            ring[i] = (uint8_t)i;
        }
        kek_brush_fan_(poly, ring, n, fan);
        return;
    }

    /* Counted from corner d, so that r is (start + r) % n in the polygon:
       edge d's points come first, in order, then corner d + 1, edge d + 1,
       corner d + 2, edge d + 2 in reverse order of the cuts, and corner d + 3
       and its edge to the end. Strip k is the run on edge d from cut k - 1 to
       cut k, across, and the run on the far edge back from cut k to cut
       k - 1; the first starts at 0 and comes back round the end, the last
       runs from its cut on edge d round the far side to its cut there. */
    for (int i = 0; i < n; ++i) {
        if (poly->corner[i] == d + 1) {
            start = i;
        }
    }
    for (int k = 0; k < cuts[d]; ++k) {
        poly->lines[cut_d[d][k]] |= 1u << (4 + k);
        poly->lines[cut_o[d][k]] |= 1u << (4 + k);
    }
    to_b = n;
    for (int k = 0; k <= cuts[d]; ++k) {
        int m = 0;
        if (k < cuts[d]) {
            int a = (cut_d[d][k] - start + n) % n, b = (cut_o[d][k] - start + n) % n;
            for (int r = from_a; r <= a; ++r) {
                ring[m++] = (uint8_t)((start + r) % n);
            }
            for (int r = b; r < to_b; ++r) {
                ring[m++] = (uint8_t)((start + r) % n);
            }
            from_a = a;
            to_b = b + 1;
        } else {
            for (int r = from_a; r < to_b; ++r) {
                ring[m++] = (uint8_t)((start + r) % n);
            }
        }
        kek_brush_fan_(poly, ring, m, fan);
    }
}

/* ---- Quantising ----

   The same world point in two models, a doorway's corner in its room's walls
   and in the next room's, has to come out of both at the same place on
   screen. kek_model_quantise fits 65,536 steps to each model's own box, so
   two models put one point up to half a step apart, a ten-thousandth of a
   unit across a room, and close to the camera that was enough to round the
   two to different pixels: a crack between rooms. So a brush model's step is
   a power of two, the smallest that spans it, and its box starts on a
   multiple of it: a point on a grid at least that coarse, which brush
   coordinates are, lands exactly in every model. The box can be up to twice
   the brushes', which kek_3d_draw_model's frustum test then uses. */
static void kek_brush_quantise_(KEK_model* m, const KEK_FVec3* positions) {
    float offset[3], step[3];

    for (int a = 0; a < 3; ++a) {
        float least = kek_brush_axis_(positions[0], a), greatest = least;
        for (uint16_t i = 1; i < m->verts_count; ++i) {
            float v = kek_brush_axis_(positions[i], a);
            least = KEK_MIN(least, v);
            greatest = KEK_MAX(greatest, v);
        }
        step[a] = 1.f / 65536.f;
        for (;;) {
            offset[a] = floorf(least / step[a]) * step[a];
            if ((double)greatest - (double)offset[a] <= 65535. * (double)step[a] || step[a] > FLT_MAX / 4.f) {
                break;
            }
            step[a] *= 2.f;
        }
    }
    for (uint16_t i = 0; i < m->verts_count; ++i) {
        uint16_t q[3];
        for (int a = 0; a < 3; ++a) {
            double t = ((double)kek_brush_axis_(positions[i], a) - (double)offset[a]) / (double)step[a] + 0.5;
            q[a] = t >= 65535. ? 65535u : t > 0. ? (uint16_t)t : 0u;
        }
        m->verts_wide[i] = (KEK_model_vertex_wide){q[0], q[1], q[2]};
    }
    m->scale = (KEK_FVec3){step[0], step[1], step[2]};
    m->offset = (KEK_FVec3){offset[0], offset[1], offset[2]};
}

KEK_ModelHandle kek_brush_model(KEK_engine* e, const KEK_Brush* brushes, uint16_t count,
                                KEK_TextureHandle texture, float repeat) {
    return kek_brush_model_joined(e, brushes, count, 0, 0, texture, repeat);
}

KEK_ModelHandle kek_brush_model_joined(KEK_engine* e, const KEK_Brush* brushes, uint16_t count,
                                       const KEK_BrushList* others, uint16_t others_count,
                                       KEK_TextureHandle texture, float repeat) {
    int textured;
    unsigned valid = 0, faces = 0, extra = 0, flags;
    uint16_t vert = 0, face = 0, added;
    size_t mark;
    KEK_FVec3* positions;
    KEK_ModelHandle handle;
    KEK_model* m;
    KEK_BrushPolygon_ poly;
    KEK_BrushFan_ fan;
    KEK_BrushSources_ from;

    if (!e || !brushes || count == 0 || count > KEK_BRUSH_MODEL_MAX || (others_count && !others)) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    textured = kek_texture_get(e, texture) != 0;
    if (textured && !(repeat > 0.f && repeat <= FLT_MAX)) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    from.own.brushes = brushes;
    from.own.count = count;
    from.own.cuts = 0;
    from.others = others;
    from.cut_others = 0;
    from.others_count = others_count;
    from.grid = 0.f;

    /* Counted first, since a model's storage is one block sized up front;
       the same walk again below fills it. */
    for (uint16_t i = 0; i < count; ++i) {
        unsigned sides;
        if (!kek_brush_valid_(&brushes[i])) {
            continue;
        }
        sides = kek_brush_sides_(&brushes[i]);
        ++valid;
        for (int s = 0; s < 6; ++s) {
            if ((sides >> s) & 1u) {
                if (!kek_brush_polygon_(&brushes[i], s, &from, 0, &poly)) {
                    return KEK_MODEL_HANDLE_INVALID;
                }
                kek_brush_triangulate_(&poly, &fan);
                faces += (unsigned)fan.triangles_count;
                extra += (unsigned)(poly.count - 4 + fan.middles_count);
            }
        }
    }
    /* Three UVs a face, in 16-bit counts. */
    if (!valid || !faces || faces > 65535u / 3u || valid * 8u + extra > 65535u) {
        return KEK_MODEL_HANDLE_INVALID;
    }

    flags = KEK_MODEL_WIDE_VERTS | KEK_MODEL_FACE_COLORS | (textured ? KEK_MODEL_FACE_UVS : 0u);
    handle = kek_model_create(e, (uint16_t)(valid * 8u + extra), (uint16_t)faces,
                              (uint16_t)(textured ? faces * 3u : 0u), flags);
    m = kek_model_get(e, handle);
    if (!m) {
        return KEK_MODEL_HANDLE_INVALID;
    }

    /* The float corners only live long enough to be quantised. */
    mark = kek_arena_temp_mark(&e->arena);
    positions = (KEK_FVec3*)kek_arena_temp(&e->arena, (size_t)m->verts_count * sizeof(KEK_FVec3));
    if (!positions) {
        kek_model_destroy(e, handle);
        return KEK_MODEL_HANDLE_INVALID;
    }

    /* Every brush's eight corners first, then the points its sides add. */
    added = (uint16_t)(valid * 8u);
    for (uint16_t i = 0; i < count; ++i) {
        const KEK_Brush* b = &brushes[i];
        unsigned sides;
        if (!kek_brush_valid_(b)) {
            continue;
        }
        sides = kek_brush_sides_(b);
        for (int c = 0; c < 8; ++c) {
            positions[vert + c] = kek_brush_corner_(&b->box, c);
        }
        for (int s = 0; s < 6; ++s) {
            uint16_t index[KEK_BRUSH_POLYGON_MAX_ + KEK_BRUSH_MIDDLES_MAX_];
            if (!((sides >> s) & 1u)) {
                continue;
            }
            (void)kek_brush_polygon_(b, s, &from, 0, &poly);
            kek_brush_triangulate_(&poly, &fan);
            for (int k = 0; k < poly.count; ++k) {
                if (poly.corner[k]) {
                    index[k] = (uint16_t)(vert + KEK_BRUSH_SIDE_QUAD_[s][poly.corner[k] - 1]);
                } else {
                    positions[added] = poly.points[k];
                    index[k] = added++;
                }
            }
            for (int k = 0; k < fan.middles_count; ++k) {
                positions[added] = fan.middles[k];
                index[poly.count + k] = added++;
            }
            for (int t = 0; t < fan.triangles_count; ++t) {
                const uint8_t* tri = fan.triangles[t];
                m->faces[face] = (KEK_model_face){index[tri[0]], index[tri[1]], index[tri[2]]};
                m->face_colors[face] = b->color;
                if (textured) {
                    uint16_t uv = (uint16_t)(face * 3u);
                    for (int k = 0; k < 3; ++k) {
                        m->uvs[uv + k] = kek_brush_uv_(positions[index[tri[k]]], s, repeat);
                    }
                    m->face_uvs[face] = (KEK_model_face_uv){uv, (uint16_t)(uv + 1u), (uint16_t)(uv + 2u)};
                }
                ++face;
            }
        }
        vert = (uint16_t)(vert + 8u);
    }

    kek_brush_quantise_(m, positions);
    kek_arena_temp_release(&e->arena, mark);
    m->texture = textured ? texture : KEK_TEXTURE_HANDLE_INVALID;
    m->owns_texture = 0;
    return handle;
}

/* ---- Lit models: sides cut on the light grid ----

   A cut side is a lattice: the lines across it along each of its two axes
   (kek_brush_breaks_), every crossing a vertex, and a cell between each two
   neighbouring lines of each. A cell is a rectangle whose only extra points
   are those of the side's own edges that fall inside its outer edges, the
   corners of others and nothing else: the grid points of cut neighbours on
   a shared edge are on its own grid lines already. So each cell is a polygon
   of the kind kek_brush_triangulate_ fans, and the cell next to it shares
   its whole edge, two lattice points, with nothing in between: no T inside
   the side. */

/* Lines across one cut side along one axis, its two ends included. */
#define KEK_BRUSH_BREAKS_MAX_ (KEK_BRUSH_GRID_LINES + 2)

typedef struct KEK_BrushWalk_ {
    const KEK_BrushSink* sink;
    uint32_t next;
} KEK_BrushWalk_;

static uint32_t kek_brush_emit_(KEK_BrushWalk_* w, KEK_FVec3 p) {
    if (w->sink->vertex) {
        w->sink->vertex(w->sink->context, p);
    }
    return w->next++;
}

static void kek_brush_face_(const KEK_BrushWalk_* w, uint32_t a, uint32_t b, uint32_t c) {
    if (w->sink->face) {
        w->sink->face(w->sink->context, a, b, c);
    }
}

/* The edge a point of the polygon that is not a corner lies on. */
static int kek_brush_edge_of_(uint32_t lines) {
    return (lines & 1u) ? 0 : (lines & 2u) ? 1 : (lines & 4u) ? 2 : 3;
}

/* The lines across a cut side at places along edge d, 0 or 1, as
   coordinates on that edge's axis, in order from corner d to corner d + 1:
   the edge's two ends, every grid line strictly between them, and wherever
   points on edges d and d + 2 face each other, the cut kek_brush_triangulate_
   makes across an uncut side, carried through the cells. 0 when there are
   more than KEK_BRUSH_BREAKS_MAX_. */
static int kek_brush_breaks_(const KEK_BrushPolygon_* poly, const KEK_BrushSide_* side, int d, float grid,
                             float* out) {
    int a = side->axis[d];
    float start = kek_brush_axis_(side->c[d], a), end = kek_brush_axis_(side->c[d + 1], a), sign = side->sign[d];
    float lo = KEK_MIN(start, end), hi = KEK_MAX(start, end);
    float v[KEK_BRUSH_BREAKS_MAX_ + 8 + KEK_BRUSH_SIDE_JOINS];
    int n = 0, m = 0;
    int32_t first, last;

    if ((hi - lo) / grid > (float)(KEK_BRUSH_GRID_LINES + 1)) {
        return 0;
    }
    v[n++] = start;
    v[n++] = end;
    first = (int32_t)floorf(lo / grid);
    last = (int32_t)ceilf(hi / grid);
    for (int32_t g = first; g <= last; ++g) {
        float at = kek_brush_grid_line_(g, grid);
        if (at > lo + KEK_BRUSH_EPSILON_ && at < hi - KEK_BRUSH_EPSILON_) {
            v[n++] = at;
        }
    }
    for (int i = 0; i < poly->count; ++i) {
        if (poly->corner[i] || poly->lines[i] != 1u << d) {
            continue;
        }
        for (int k = 0; k < poly->count; ++k) {
            if (!poly->corner[k] && poly->lines[k] == 1u << (d + 2)
                && fabsf(kek_brush_axis_(poly->points[k], a) - kek_brush_axis_(poly->points[i], a))
                   <= KEK_BRUSH_EPSILON_) {
                v[n++] = kek_brush_axis_(poly->points[i], a);
                break;
            }
        }
    }
    /* In order along the edge, a handful of values: insertion. */
    for (int i = 1; i < n; ++i) {
        float x = v[i];
        int k = i;
        while (k > 0 && (v[k - 1] - start) * sign > (x - start) * sign) {
            v[k] = v[k - 1];
            --k;
        }
        v[k] = x;
    }
    for (int i = 0; i < n; ++i) {
        if (m > 0 && (v[i] - out[m - 1]) * sign <= KEK_BRUSH_EPSILON_) {
            continue;
        }
        if (m == KEK_BRUSH_BREAKS_MAX_) {
            return 0;
        }
        out[m++] = v[i];
    }
    return m;
}

/* Which cell along the lines a point at `at` falls in, i with
   breaks[i] < at < breaks[i + 1] along the edge, or -1 when it is on a line:
   then it is a lattice point already. */
static int kek_brush_column_(const float* breaks, int count, float sign, float at) {
    for (int i = 0; i < count; ++i) {
        if (fabsf(at - breaks[i]) <= KEK_BRUSH_EPSILON_) {
            return -1;
        }
    }
    for (int i = 0; i + 1 < count; ++i) {
        if ((at - breaks[i]) * sign > 0.f && (breaks[i + 1] - at) * sign > 0.f) {
            return i;
        }
    }
    return -1;
}

/* A cut side: the lattice, row by row, then cell by cell the points of the
   side's edges inside the cell's, the middles its fan adds and its
   triangles. */
static int kek_brush_walk_cut_(const KEK_BrushPolygon_* poly, const KEK_BrushSide_* side, float grid,
                               KEK_BrushWalk_* w) {
    float xs[KEK_BRUSH_BREAKS_MAX_], ys[KEK_BRUSH_BREAKS_MAX_];
    int column[KEK_BRUSH_POLYGON_MAX_];
    int nx = kek_brush_breaks_(poly, side, 0, grid, xs), ny = kek_brush_breaks_(poly, side, 1, grid, ys);
    int a0 = side->axis[0], a1 = side->axis[1];
    uint32_t first = w->next;

    if (!nx || !ny) {
        return 0;
    }
    for (int i = 0; i < nx; ++i) {
        for (int j = 0; j < ny; ++j) {
            KEK_FVec3 p = side->c[0];
            kek_brush_set_axis_(&p, a0, xs[i]);
            kek_brush_set_axis_(&p, a1, ys[j]);
            (void)kek_brush_emit_(w, p);
        }
    }
    for (int k = 0; k < poly->count; ++k) {
        int e = kek_brush_edge_of_(poly->lines[k]);
        column[k] = poly->corner[k] ? -1
            : (e & 1) ? kek_brush_column_(ys, ny, side->sign[1], kek_brush_axis_(poly->points[k], a1))
                      : kek_brush_column_(xs, nx, side->sign[0], kek_brush_axis_(poly->points[k], a0));
    }

    for (int i = 0; i + 1 < nx; ++i) {
        for (int j = 0; j + 1 < ny; ++j) {
            const int at[4][2] = {{i, j}, {i + 1, j}, {i + 1, j + 1}, {i, j + 1}};
            /* Whether each of the cell's edges is on the side's edge of the
               same number, and where along it the cell is. */
            const int outer[4] = {j == 0, i + 2 == nx, j + 2 == ny, i == 0};
            const int place[4] = {i, j, i, j};
            KEK_BrushPolygon_ cell;
            KEK_BrushFan_ fan;
            uint32_t index[KEK_BRUSH_POLYGON_MAX_ + KEK_BRUSH_MIDDLES_MAX_];

            cell.count = 0;
            for (int e = 0; e < 4; ++e) {
                KEK_FVec3 p = side->c[0];
                kek_brush_set_axis_(&p, a0, xs[at[e][0]]);
                kek_brush_set_axis_(&p, a1, ys[at[e][1]]);
                cell.points[cell.count] = p;
                cell.lines[cell.count] = (1u << e) | (1u << ((e + 3) & 3));
                cell.corner[cell.count] = (uint8_t)(e + 1);
                index[cell.count++] = first + (uint32_t)(at[e][0] * ny + at[e][1]);
                if (!outer[e]) {
                    continue;
                }
                for (int k = 0; k < poly->count; ++k) {
                    if (!poly->corner[k] && poly->lines[k] == 1u << e && column[k] == place[e]) {
                        cell.points[cell.count] = poly->points[k];
                        cell.lines[cell.count] = 1u << e;
                        cell.corner[cell.count] = 0;
                        index[cell.count++] = kek_brush_emit_(w, poly->points[k]);
                    }
                }
            }
            kek_brush_triangulate_(&cell, &fan);
            for (int k = 0; k < fan.middles_count; ++k) {
                index[cell.count + k] = kek_brush_emit_(w, fan.middles[k]);
            }
            for (int t = 0; t < fan.triangles_count; ++t) {
                const uint8_t* tri = fan.triangles[t];
                kek_brush_face_(w, index[tri[0]], index[tri[1]], index[tri[2]]);
            }
        }
    }
    return 1;
}

/* A side left whole: its polygon, then its middles, then its triangles. */
static void kek_brush_walk_whole_(KEK_BrushPolygon_* poly, KEK_BrushWalk_* w) {
    KEK_BrushFan_ fan;
    uint32_t index[KEK_BRUSH_POLYGON_MAX_ + KEK_BRUSH_MIDDLES_MAX_];

    kek_brush_triangulate_(poly, &fan);
    for (int k = 0; k < poly->count; ++k) {
        index[k] = kek_brush_emit_(w, poly->points[k]);
    }
    for (int k = 0; k < fan.middles_count; ++k) {
        index[poly->count + k] = kek_brush_emit_(w, fan.middles[k]);
    }
    for (int t = 0; t < fan.triangles_count; ++t) {
        const uint8_t* tri = fan.triangles[t];
        kek_brush_face_(w, index[tri[0]], index[tri[1]], index[tri[2]]);
    }
}

static int kek_brush_walk_side_(const KEK_Brush* b, int s, int cut, const KEK_BrushSources_* from,
                                KEK_BrushWalk_* w) {
    KEK_BrushPolygon_ poly;
    KEK_BrushSide_ side;

    if (!kek_brush_polygon_(b, s, from, cut, &poly)) {
        return 0;
    }
    if (!cut) {
        kek_brush_walk_whole_(&poly, w);
        return 1;
    }
    kek_brush_side_(b, s, &side);
    return kek_brush_walk_cut_(&poly, &side, from->grid, w);
}

static int kek_brush_grid_ok_(float grid) {
    return grid > 0.f && grid <= FLT_MAX;
}

int kek_brush_walk_lit(const KEK_BrushCutList* brushes, const KEK_BrushCutList* others, uint16_t others_count,
                       float grid, const KEK_BrushSink* sink) {
    KEK_BrushSources_ from;
    KEK_BrushWalk_ w;

    if (!brushes || !sink || (brushes->count && !brushes->brushes) || (others_count && !others)
        || !kek_brush_grid_ok_(grid)) {
        return 0;
    }
    from.own = *brushes;
    from.others = 0;
    from.cut_others = others;
    from.others_count = others_count;
    from.grid = grid;
    w.sink = sink;
    w.next = 0;
    for (uint16_t i = 0; i < brushes->count; ++i) {
        const KEK_Brush* b = &brushes->brushes[i];
        unsigned sides, cuts;
        if (!kek_brush_valid_(b)) {
            continue;
        }
        sides = kek_brush_sides_(b);
        cuts = brushes->cuts ? brushes->cuts[i] : 0u;
        for (int s = 0; s < 6; ++s) {
            if (!((sides >> s) & 1u)) {
                continue;
            }
            if (sink->side) {
                sink->side(sink->context, i, s);
            }
            if (!kek_brush_walk_side_(b, s, (int)((cuts >> s) & 1u), &from, &w)) {
                return 0;
            }
        }
    }
    return 1;
}

int kek_brush_walk_lit_side(const KEK_Brush* brush, int side, int cut, float grid, const KEK_BrushSink* sink) {
    KEK_BrushSources_ from;
    KEK_BrushWalk_ w;

    if (!brush || !sink || side < 0 || side > 5 || !kek_brush_valid_(brush) || !kek_brush_grid_ok_(grid)) {
        return 0;
    }
    from.own.brushes = brush;
    from.own.count = 1;
    from.own.cuts = 0;
    from.others = 0;
    from.cut_others = 0;
    from.others_count = 0;
    from.grid = grid;
    w.sink = sink;
    w.next = 0;
    if (sink->side) {
        sink->side(sink->context, 0, side);
    }
    return kek_brush_walk_side_(brush, side, cut, &from, &w);
}

/* The lit model as the walk goes: counted with m null, then filled. */
typedef struct KEK_BrushBuild_ {
    KEK_model* m;
    KEK_FVec3* positions;
    const KEK_Brush* brushes;
    uint32_t verts, faces;
    int side;
    uint8_t color;
    int textured;
    float repeat;
} KEK_BrushBuild_;

static void kek_brush_build_side_(void* context, uint16_t brush, int side) {
    KEK_BrushBuild_* b = (KEK_BrushBuild_*)context;
    b->side = side;
    b->color = b->brushes[brush].color;
}

static void kek_brush_build_vertex_(void* context, KEK_FVec3 p) {
    KEK_BrushBuild_* b = (KEK_BrushBuild_*)context;
    if (b->positions && b->verts < b->m->verts_count) {
        b->positions[b->verts] = p;
    }
    ++b->verts;
}

static void kek_brush_build_face_(void* context, uint32_t a, uint32_t c, uint32_t d) {
    KEK_BrushBuild_* b = (KEK_BrushBuild_*)context;
    if (b->m && b->faces < b->m->faces_count) {
        KEK_model* m = b->m;
        uint16_t f = (uint16_t)b->faces;
        m->faces[f] = (KEK_model_face){(uint16_t)a, (uint16_t)c, (uint16_t)d};
        m->face_colors[f] = b->color;
        if (b->textured) {
            uint16_t uv = (uint16_t)(f * 3u);
            m->uvs[uv] = kek_brush_uv_(b->positions[a], b->side, b->repeat);
            m->uvs[uv + 1] = kek_brush_uv_(b->positions[c], b->side, b->repeat);
            m->uvs[uv + 2] = kek_brush_uv_(b->positions[d], b->side, b->repeat);
            m->face_uvs[f] = (KEK_model_face_uv){uv, (uint16_t)(uv + 1u), (uint16_t)(uv + 2u)};
        }
    }
    ++b->faces;
}

KEK_ModelHandle kek_brush_model_lit(KEK_engine* e, const KEK_BrushCutList* brushes, const KEK_BrushCutList* others,
                                    uint16_t others_count, float grid, const uint8_t* shades,
                                    uint32_t shades_count, KEK_TextureHandle texture, float repeat) {
    KEK_BrushBuild_ build;
    KEK_BrushSink sink;
    KEK_ModelHandle handle;
    unsigned flags;
    size_t mark;

    if (!e || !brushes || !brushes->brushes || brushes->count == 0 || brushes->count > KEK_BRUSH_MODEL_MAX
        || !shades) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    memset(&build, 0, sizeof(build));
    build.brushes = brushes->brushes;
    build.textured = kek_texture_get(e, texture) != 0;
    build.repeat = repeat;
    if (build.textured && !(repeat > 0.f && repeat <= FLT_MAX)) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    sink.context = &build;
    sink.side = kek_brush_build_side_;
    sink.vertex = kek_brush_build_vertex_;
    sink.face = kek_brush_build_face_;

    /* Counted first, as kek_brush_model_joined counts. */
    if (!kek_brush_walk_lit(brushes, others, others_count, grid, &sink) || build.verts == 0
        || build.verts > 65535u || build.faces == 0 || build.faces > 65535u / 3u || build.verts != shades_count) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    flags = KEK_MODEL_WIDE_VERTS | KEK_MODEL_FACE_COLORS | KEK_MODEL_VERTEX_SHADE
          | (build.textured ? KEK_MODEL_FACE_UVS : 0u);
    handle = kek_model_create(e, (uint16_t)build.verts, (uint16_t)build.faces,
                              (uint16_t)(build.textured ? build.faces * 3u : 0u), flags);
    build.m = kek_model_get(e, handle);
    if (!build.m) {
        return KEK_MODEL_HANDLE_INVALID;
    }
    mark = kek_arena_temp_mark(&e->arena);
    build.positions = (KEK_FVec3*)kek_arena_temp(&e->arena, (size_t)build.verts * sizeof(KEK_FVec3));
    if (!build.positions) {
        kek_model_destroy(e, handle);
        return KEK_MODEL_HANDLE_INVALID;
    }
    build.verts = 0;
    build.faces = 0;
    (void)kek_brush_walk_lit(brushes, others, others_count, grid, &sink);
    kek_brush_quantise_(build.m, build.positions);
    kek_arena_temp_release(&e->arena, mark);
    memcpy(build.m->shades, shades, shades_count);
    build.m->texture = build.textured ? texture : KEK_TEXTURE_HANDLE_INVALID;
    build.m->owns_texture = 0;
    return handle;
}
