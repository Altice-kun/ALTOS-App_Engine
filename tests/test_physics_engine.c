#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../include/altos_physics.h"

#define U ALTOS_PHYSICS_ONE
#define CHECK_EQ(actual, expected) assert((actual) == (expected))

static altos_physics_world_t world(uint32_t restitution) {
    const altos_physics_world_t result = {
        {-10*U,-10*U,-10*U},{10*U,10*U,10*U},{0,0,0},restitution
    };
    return result;
}

static void gravity_bounce_and_corner(void) {
    altos_physics_world_t w = world(U/2);
    w.gravity[1] = -U/4;
    altos_physics_body_t b = {{2*U,0,0},{U,0,0},{U,U,U}};
    CHECK_EQ(altos_physics_step(&b,&w),0);
    CHECK_EQ(b.position[0],3*U);
    CHECK_EQ(b.position[1],-U/4);
    CHECK_EQ(b.velocity[1],-U/4);
    CHECK_EQ(altos_physics_step(&b,&w),0);
    CHECK_EQ(b.position[1],-3*U/4);
    CHECK_EQ(b.velocity[1],-U/2);

    b=(altos_physics_body_t){{8*U,-8*U,0},{U,-3*U,10*U},{U,U,0}};
    CHECK_EQ(altos_physics_step(&b,&w),7);
    CHECK_EQ(b.position[0],9*U);
    CHECK_EQ(b.position[1],-9*U);
    CHECK_EQ(b.position[2],10*U);
    CHECK_EQ(b.velocity[0],-U/2);
    CHECK_EQ(b.velocity[1],13*U/8);
    CHECK_EQ(b.velocity[2],-5*U);
    CHECK_EQ(altos_physics_step(&b,&w),0);
    CHECK_EQ(b.position[0],17*U/2);
    CHECK_EQ(b.position[1],-61*U/8);

    w.restitution=0;
    b=(altos_physics_body_t){{0,-9*U,0},{0,0,0},{U,U,U}};
    for (unsigned n=0;n<60;++n) {
        CHECK_EQ(altos_physics_step(&b,&w),ALTOS_PHYSICS_HIT_Y);
        CHECK_EQ(b.position[1],-9*U);
        CHECK_EQ(b.velocity[1],0);
    }
}

static void bounds_and_overflow(void) {
    altos_physics_world_t w = {
        {INT32_MIN,INT32_MIN,INT32_MIN},{INT32_MAX,INT32_MAX,INT32_MAX},
        {-1,INT32_MAX,0},U
    };
    altos_physics_body_t b = {
        {INT32_MIN,INT32_MAX,0},{INT32_MIN,INT32_MAX,INT32_MIN},{0,0,0}
    };
    CHECK_EQ(altos_physics_step(&b,&w),7);
    CHECK_EQ(b.position[0],INT32_MIN);
    CHECK_EQ(b.position[1],INT32_MAX);
    CHECK_EQ(b.position[2],INT32_MIN);
    CHECK_EQ(b.velocity[0],INT32_MAX);
    CHECK_EQ(b.velocity[1],-INT32_MAX);
    CHECK_EQ(b.velocity[2],INT32_MAX);

    w=world(U);
    w.min[2]=18*U; w.max[2]=20*U;
    b=(altos_physics_body_t){{0,0,19*U},{0,0,INT32_MIN},{0,0,U}};
    CHECK_EQ(altos_physics_step(&b,&w),ALTOS_PHYSICS_HIT_Z);
    CHECK_EQ(b.position[2],19*U);
    CHECK_EQ(b.velocity[2],0);
    CHECK_EQ(altos_physics_step(&b,&w),0);
}

static void rejects_without_mutation(void) {
    altos_physics_world_t w = world(U);
    altos_physics_body_t b = {{0,0,0},{U,0,-U},{U,U,U}}, saved = b;
    CHECK_EQ(altos_physics_step(0,&w),ALTOS_PHYSICS_INVALID);
    CHECK_EQ(altos_physics_step(&b,0),ALTOS_PHYSICS_INVALID);
    w.restitution=UINT32_MAX;
    CHECK_EQ(altos_physics_step(&b,&w),ALTOS_PHYSICS_INVALID);
    assert(memcmp(&b,&saved,sizeof b)==0);
    w.restitution=U;
    w.min[2]=INT32_MAX; w.max[2]=INT32_MIN;
    CHECK_EQ(altos_physics_step(&b,&w),ALTOS_PHYSICS_INVALID);
    assert(memcmp(&b,&saved,sizeof b)==0);
    w=world(U);
    w.min[2]=INT32_MAX-1; w.max[2]=INT32_MAX;
    CHECK_EQ(altos_physics_step(&b,&w),ALTOS_PHYSICS_INVALID);
    assert(memcmp(&b,&saved,sizeof b)==0);
    w=world(U);
    b.half_extent[2]=INT32_MIN; saved=b;
    CHECK_EQ(altos_physics_step(&b,&w),ALTOS_PHYSICS_INVALID);
    assert(memcmp(&b,&saved,sizeof b)==0);
    b.half_extent[2]=U; b.position[2]=10*U; saved=b;
    CHECK_EQ(altos_physics_step(&b,&w),ALTOS_PHYSICS_INVALID);
    assert(memcmp(&b,&saved,sizeof b)==0);
}

static uint32_t random_bits(uint32_t* state) {
    *state = *state*UINT32_C(1664525)+UINT32_C(1013904223);
    return *state;
}

static void repeatable_and_contained(void) {
    uint32_t seed=0x17406021;
    altos_physics_world_t w=world(U-1728);
    altos_physics_body_t b={{0,0,0},{0,0,0},{U,2*U,3*U}}, copy=b;
    for (unsigned n=0;n<10000;++n) {
        for (unsigned a=0;a<3;++a) {
            w.gravity[a]=(int32_t)(random_bits(&seed) & UINT32_C(0x7fffffff)) - INT32_MAX/2;
        }
        const int hits=altos_physics_step(&b,&w);
        CHECK_EQ(hits,altos_physics_step(&copy,&w));
        assert(hits>=0 && hits<=7);
        for (unsigned a=0;a<3;++a) {
            CHECK_EQ(b.position[a],copy.position[a]);
            CHECK_EQ(b.velocity[a],copy.velocity[a]);
            assert(b.position[a]>=w.min[a]+b.half_extent[a]);
            assert(b.position[a]<=w.max[a]-b.half_extent[a]);
        }
    }
}

int main(void) {
    gravity_bounce_and_corner();
    bounds_and_overflow();
    rejects_without_mutation();
    repeatable_and_contained();
    puts("ALTOS_PHYSICS_PASS (fixed-step integration, AABB bounce, invalid and extreme bounds)");
    return 0;
}
