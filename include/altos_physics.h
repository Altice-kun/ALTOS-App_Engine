#ifndef ALTOS_PHYSICS_H
#define ALTOS_PHYSICS_H

#include <stdint.h>

/* Three independent axes in Q16.16. One call is exactly 1/60 second:
 * velocity is units/tick, gravity is units/tick^2. The caller schedules
 * ticks; no wall clock, floating point, or allocations are used here. */
#define ALTOS_PHYSICS_ONE INT32_C(65536)
#define ALTOS_PHYSICS_HZ 60

typedef struct {
    int32_t position[3];
    int32_t velocity[3];
    int32_t half_extent[3];
} altos_physics_body_t;

typedef struct {
    int32_t min[3];
    int32_t max[3];
    int32_t gravity[3];
    uint32_t restitution; /* Q16.16 reflected speed multiplier, 0..1. */
} altos_physics_world_t;

enum {
    ALTOS_PHYSICS_INVALID = -1,
    ALTOS_PHYSICS_HIT_X = 1,
    ALTOS_PHYSICS_HIT_Y = 2,
    ALTOS_PHYSICS_HIT_Z = 4
};

static inline int32_t altos_physics_clamp_i32(int64_t value) {
    if (value < INT32_MIN) return INT32_MIN;
    if (value > INT32_MAX) return INT32_MAX;
    return (int32_t)value;
}

/* Semi-implicit fixed step: apply gravity, then move. Resolve a collision
 * against each enclosing plane by discarding that axis's leftover travel
 * for this tick and reflecting velocity. This is an enclosure collision
 * primitive, not a general body-vs-body solver. A degenerate interval pins
 * its axis. Invalid parameters (including initially outside bodies) are
 * rejected before mutation. */
static inline int altos_physics_step(altos_physics_body_t* body,
                                    const altos_physics_world_t* world) {
    if (!body || !world || world->restitution > (uint32_t)ALTOS_PHYSICS_ONE)
        return ALTOS_PHYSICS_INVALID;

    int64_t lower[3], upper[3];
    for (unsigned axis = 0; axis < 3; ++axis) {
        if (body->half_extent[axis] < 0 || world->min[axis] > world->max[axis])
            return ALTOS_PHYSICS_INVALID;
        lower[axis] = (int64_t)world->min[axis] + body->half_extent[axis];
        upper[axis] = (int64_t)world->max[axis] - body->half_extent[axis];
        if (lower[axis] > upper[axis] || body->position[axis] < lower[axis] ||
            body->position[axis] > upper[axis])
            return ALTOS_PHYSICS_INVALID;
    }

    int hits = 0;
    for (unsigned axis = 0; axis < 3; ++axis) {
        int32_t velocity = altos_physics_clamp_i32((int64_t)body->velocity[axis] +
                                                   world->gravity[axis]);
        int64_t position = (int64_t)body->position[axis] + velocity;
        if (lower[axis] == upper[axis]) {
            if (velocity) hits |= (int)(1u << axis);
            velocity = 0;
            position = lower[axis];
        } else if ((velocity < 0 && position <= lower[axis]) ||
                   (velocity > 0 && position >= upper[axis])) {
            hits |= (int)(1u << axis);
            position = velocity < 0 ? lower[axis] : upper[axis];
            /* Widen before negation: INT32_MIN is a valid input velocity. */
            velocity = altos_physics_clamp_i32(-(int64_t)velocity *
                           (int64_t)world->restitution / ALTOS_PHYSICS_ONE);
        }
        body->position[axis] = (int32_t)position;
        body->velocity[axis] = velocity;
    }
    return hits;
}

#endif
