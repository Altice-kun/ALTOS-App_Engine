#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../include/altos_3d.h"

enum { W=160,H=120,N=W*H };
static uint32_t canvas[N+2], depth[N+2], actual[N], actual_depth[N];
static altos_3d_target_t target;

static unsigned coverage(void) {
    unsigned used=0;
    for(unsigned i=0;i<N;i++)used+=depth[i+1]!=0;
    return used;
}

int main(void) {
    uint32_t *pixels=canvas+1;
    canvas[0]=canvas[N+1]=depth[0]=depth[N+1]=0x51A7;
    assert(altos_3d_init(&target,pixels,depth+1,W,H,100)==0);
    assert(altos_3d_init(&target,pixels,pixels,W,H,100)==-1);
    assert(altos_3d_init(&target,pixels,depth+1,W,0,100)==-1);

    altos_3d_vec3_t a={-256,-256,768}, b={256,-256,768}, c={0,256,768};
    altos_3d_vec3_t A={-512,-512,1536},B={512,-512,1536},C={0,512,1536};
    altos_3d_clear(&target,0);
    assert(altos_3d_triangle(&target,A,C,B,0xFFFF00)>0);
    assert(altos_3d_triangle(&target,a,b,c,0x123456)>0);
    assert(pixels[(H/2)*W+W/2]==0x123456);
    unsigned triangle=coverage();
    assert(triangle>2000&&triangle<2400);
    memcpy(actual,pixels,sizeof actual);
    memcpy(actual_depth,depth+1,sizeof actual_depth);

    altos_3d_clear(&target,0);
    assert(altos_3d_triangle(&target,c,a,b,0x123456)>0);
    assert(altos_3d_triangle(&target,A,B,C,0xFFFF00)==0);
    assert(!memcmp(actual,pixels,sizeof actual));
    assert(!memcmp(actual_depth,depth+1,sizeof actual_depth));
    assert(altos_3d_triangle(&target,a,a,b,0xFFFF00)==0);
    assert(altos_3d_triangle(&target,(altos_3d_vec3_t){INT32_MAX,0,64},a,b,0)==-1);

    altos_3d_clear(&target,0);
    assert(altos_3d_triangle(&target,(altos_3d_vec3_t){0,0,0},
                             (altos_3d_vec3_t){30,0,0},(altos_3d_vec3_t){0,30,-256},0x111111)==0);
    assert(coverage()==0);
    assert(altos_3d_triangle(&target,(altos_3d_vec3_t){0,128,-128},
                             (altos_3d_vec3_t){-128,-96,384},(altos_3d_vec3_t){128,-96,384},0x111111)>0);
    unsigned near_clipped=coverage();
    assert(near_clipped>300&&near_clipped<N);
    assert(altos_3d_triangle(&target,(altos_3d_vec3_t){5000,0,256},
                             (altos_3d_vec3_t){6000,-50,512},(altos_3d_vec3_t){6000,50,512},0)==0);
    assert(coverage()==near_clipped);

    /* Screen-covering quad: adjacent triangles must not leave a seam. */
    altos_3d_clear(&target,0);
    altos_3d_vec3_t quad[]={{-262144,-262144,64},{262144,-262144,64},
                           {262144,262144,64},{-262144,262144,64}};
    altos_3d_face_t faces[]={{0,1,2,0xAABBCC},{0,2,4,0xAABBCC}};
    assert(altos_3d_mesh(&target,quad,4,faces,2)==-1);
    assert(coverage()==0);
    faces[1].c=3;
    assert(altos_3d_mesh(&target,quad,4,faces,2)>0);
    assert(coverage()==N);
    assert(canvas[0]==0x51A7&&canvas[N+1]==0x51A7);
    assert(depth[0]==0x51A7&&depth[N+1]==0x51A7);

    altos_3d_vec3_t point={0,0,0};
    assert(!altos_3d_transform(&point,(altos_3d_vec3_t){0,0,256},
                                (altos_3d_vec3_t){0,0,0},64,0));
    assert(point.x==256&&point.y==0&&point.z==0);
    altos_3d_clear(&target,0x102030);
    assert(altos_3d_cube(&target,(altos_3d_vec3_t){0,0,4*ALTOS_3D_ONE},
                         ALTOS_3D_ONE,32,16)>0);
    unsigned cube=coverage(),faces_visible=0;
    const uint32_t colors[]={0xC74563,0xDCA34D,0x4F87D7,0x845DCD,0x47AD8B,0xA9D750};
    for(unsigned f=0;f<sizeof(colors)/sizeof(colors[0]);f++){
        for(unsigned i=0;i<N;i++)if(pixels[i]==colors[f]){faces_visible++;break;}
    }
    assert(cube>2500&&cube<5000&&faces_visible>=3);
    printf("3D PASS: triangle %u pixels; near-clipped %u pixels; rotated cube %u pixels with %u faces; clipped quad %u pixels\n",
           triangle,near_clipped,cube,faces_visible,N);
    return 0;
}
