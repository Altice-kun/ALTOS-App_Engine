#ifndef ALTOS_3D_H
#define ALTOS_3D_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
#define ALTOS_3D_VALUE(T) T
#else
#define ALTOS_3D_VALUE(T) (T)
#endif

/* Header-only opaque software 3D, no heap/FPU. Camera points use Q8
 * coordinates, look along positive Z, and Y points up. Colors are XRGB8888.
 * Caller supplies two nonoverlapping width*height uint32_t buffers. */
enum { ALTOS_3D_ONE=256, ALTOS_3D_NEAR=64, ALTOS_3D_LIMIT=262144,
       ALTOS_3D_MAX_VIEW=512, ALTOS_3D_MAX_MESH=4096 };
typedef struct { int32_t x,y,z; } altos_3d_vec3_t;
typedef struct { uint32_t *pixels,*depth; unsigned width,height,focal; } altos_3d_target_t;
typedef struct { uint16_t a,b,c; uint32_t color; } altos_3d_face_t;

static inline int altos_3d_init(altos_3d_target_t *t,uint32_t *pixels,uint32_t *depth,
                                unsigned width,unsigned height,unsigned focal_pixels){
    if(!t||!pixels||!depth||pixels==depth||!width||!height||width>ALTOS_3D_MAX_VIEW||
       height>ALTOS_3D_MAX_VIEW||!focal_pixels||focal_pixels>ALTOS_3D_MAX_VIEW)return -1;
    *t=ALTOS_3D_VALUE(altos_3d_target_t){pixels,depth,width,height,focal_pixels};
    return 0;
}
static inline void altos_3d_clear(altos_3d_target_t *t,uint32_t color){
    if(!t)return;
    color&=UINT32_C(0xFFFFFF);
    for(unsigned i=0;i<t->width*t->height;i++){t->pixels[i]=color;t->depth[i]=0;}
}
static inline int altos_3d_valid_point(altos_3d_vec3_t v){
    return v.x>=-ALTOS_3D_LIMIT&&v.x<=ALTOS_3D_LIMIT&&v.y>=-ALTOS_3D_LIMIT&&
           v.y<=ALTOS_3D_LIMIT&&v.z>=-ALTOS_3D_LIMIT&&v.z<=ALTOS_3D_LIMIT;
}
static inline int32_t altos_3d_lerp(int32_t a,int32_t b,int32_t num,int32_t den){
    return (int32_t)(((int64_t)a*(den-num)+(int64_t)b*num)/den);
}
static inline altos_3d_vec3_t altos_3d_near_point(altos_3d_vec3_t a,altos_3d_vec3_t b){
    int32_t n=ALTOS_3D_NEAR-a.z,d=b.z-a.z;
    return ALTOS_3D_VALUE(altos_3d_vec3_t){altos_3d_lerp(a.x,b.x,n,d),altos_3d_lerp(a.y,b.y,n,d),ALTOS_3D_NEAR};
}

/* Q4 screen positions provide subpixel precision. Larger Q24 reciprocal Z
 * is closer; reciprocal Z (not world Z) interpolates linearly on screen. */
typedef struct { int32_t x,y,invz; } altos_3d_projected_t;
static inline altos_3d_projected_t altos_3d_project(const altos_3d_target_t *t,altos_3d_vec3_t v){
    int64_t scale=(int64_t)t->focal*16;
    return ALTOS_3D_VALUE(altos_3d_projected_t){
        (int32_t)t->width*8+(int32_t)(v.x*scale/v.z),
        (int32_t)t->height*8-(int32_t)(v.y*scale/v.z),
        (INT32_C(1)<<24)/v.z};
}
static inline int32_t altos_3d_axis(altos_3d_projected_t p,unsigned axis){
    return axis?p.y:p.x;
}
static inline unsigned altos_3d_clip_axis(const altos_3d_projected_t *src,unsigned count,
                                           altos_3d_projected_t *dst,unsigned axis,
                                           int32_t edge,int high){
    if(!count)return 0;
    unsigned used=0;
    altos_3d_projected_t a=src[count-1];
    int32_t av=altos_3d_axis(a,axis);
    int a_in=high?av<=edge:av>=edge;
    for(unsigned i=0;i<count;i++){
        altos_3d_projected_t b=src[i];
        int32_t bv=altos_3d_axis(b,axis);
        int b_in=high?bv<=edge:bv>=edge;
        if(a_in!=b_in&&av!=edge&&bv!=edge){
            int32_t n=edge-av,d=bv-av;
            altos_3d_projected_t q={altos_3d_lerp(a.x,b.x,n,d),
                altos_3d_lerp(a.y,b.y,n,d),altos_3d_lerp(a.invz,b.invz,n,d)};
            if(axis)q.y=edge;else q.x=edge;
            dst[used++]=q;
        }
        if(b_in)dst[used++]=b;
        av=bv;a=b;a_in=b_in;
    }
    return used;
}
static inline int64_t altos_3d_edge(altos_3d_projected_t a,altos_3d_projected_t b,
                                    int32_t x,int32_t y){
    return (int64_t)(b.x-a.x)*(y-a.y)-(int64_t)(b.y-a.y)*(x-a.x);
}
static inline int altos_3d_top_left(altos_3d_projected_t a,altos_3d_projected_t b){
    return b.y<a.y||(b.y==a.y&&b.x>a.x);
}
static inline int altos_3d_raster(altos_3d_target_t *t,altos_3d_projected_t a,
                                  altos_3d_projected_t b,altos_3d_projected_t c,uint32_t color){
    int64_t area=altos_3d_edge(a,b,c.x,c.y);
    if(!area)return 0;
    if(area<0){altos_3d_projected_t p=b;b=c;c=p;area=-area;}
    int32_t xmin=a.x,xmax=a.x,ymin=a.y,ymax=a.y;
    if(b.x<xmin)xmin=b.x;if(c.x<xmin)xmin=c.x;
    if(b.x>xmax)xmax=b.x;if(c.x>xmax)xmax=c.x;
    if(b.y<ymin)ymin=b.y;if(c.y<ymin)ymin=c.y;
    if(b.y>ymax)ymax=b.y;if(c.y>ymax)ymax=c.y;
    xmin/=16;xmax/=16;ymin/=16;ymax/=16;
    if(xmax>=(int32_t)t->width)xmax=(int32_t)t->width-1;
    if(ymax>=(int32_t)t->height)ymax=(int32_t)t->height-1;
    if(xmin>xmax||ymin>ymax)return 0;
    const int64_t step_a=-(int64_t)(c.y-b.y)*16,step_b=-(int64_t)(a.y-c.y)*16,
                  step_c=-(int64_t)(b.y-a.y)*16;
    const int64_t row_a=(int64_t)(c.x-b.x)*16,row_b=(int64_t)(a.x-c.x)*16,row_c=(int64_t)(b.x-a.x)*16;
    const int64_t bias_a=altos_3d_top_left(b,c)?0:-1,bias_b=altos_3d_top_left(c,a)?0:-1,
                  bias_c=altos_3d_top_left(a,b)?0:-1;
    int32_t sx=xmin*16+8,sy=ymin*16+8;
    int64_t line_a=altos_3d_edge(b,c,sx,sy),line_b=altos_3d_edge(c,a,sx,sy),
            line_c=altos_3d_edge(a,b,sx,sy);
    int drawn=0;
    color&=UINT32_C(0xFFFFFF);
    for(int32_t y=ymin;y<=ymax;y++,line_a+=row_a,line_b+=row_b,line_c+=row_c){
        unsigned index=(unsigned)y*t->width+(unsigned)xmin;
        int64_t u=line_a,v=line_b,w=line_c;
        for(int32_t x=xmin;x<=xmax;x++,index++,u+=step_a,v+=step_b,w+=step_c){
            if((u+bias_a)<0||(v+bias_b)<0||(w+bias_c)<0)continue;
            uint32_t depth=(uint32_t)((u*a.invz+v*b.invz+w*c.invz)/area);
            if(depth>t->depth[index]){t->depth[index]=depth;t->pixels[index]=color;drawn=1;}
        }
    }
    return drawn;
}
/* Returns the number of resulting triangles that changed at least one pixel,
 * zero for fully clipped/covered geometry, or -1 for invalid inputs. */
static inline int altos_3d_triangle(altos_3d_target_t *t,altos_3d_vec3_t a,altos_3d_vec3_t b,
                                    altos_3d_vec3_t c,uint32_t color){
    if(!t||!altos_3d_valid_point(a)||!altos_3d_valid_point(b)||!altos_3d_valid_point(c))return -1;
    altos_3d_vec3_t input[3]={a,b,c},last=c;
    /* A convex 3-gon grows by at most one vertex per clipping plane. */
    altos_3d_projected_t p[8],q[8];
    unsigned used=0;
    for(unsigned i=0;i<3;i++){
        altos_3d_vec3_t next=input[i];
        if((last.z<ALTOS_3D_NEAR)!=(next.z<ALTOS_3D_NEAR)&&
           last.z!=ALTOS_3D_NEAR&&next.z!=ALTOS_3D_NEAR)
            p[used++]=altos_3d_project(t,altos_3d_near_point(last,next));
        if(next.z>=ALTOS_3D_NEAR)p[used++]=altos_3d_project(t,next);
        last=next;
    }
    used=altos_3d_clip_axis(p,used,q,0,0,0);
    used=altos_3d_clip_axis(q,used,p,0,(int32_t)t->width*16,1);
    used=altos_3d_clip_axis(p,used,q,1,0,0);
    used=altos_3d_clip_axis(q,used,p,1,(int32_t)t->height*16,1);
    int drawn=0;
    for(unsigned i=1;i+1<used;i++)drawn+=altos_3d_raster(t,p[0],p[i],p[i+1],color);
    return drawn;
}
/* Points already in camera coordinates. Untrusted counts and indices are
 * checked before drawing, but points/faces must be actual readable arrays. */
static inline int altos_3d_mesh(altos_3d_target_t *t,const altos_3d_vec3_t *points,unsigned point_count,
                                const altos_3d_face_t *faces,unsigned face_count){
    if(!t||!points||!faces||!point_count||point_count>ALTOS_3D_MAX_MESH||face_count>ALTOS_3D_MAX_MESH)
        return -1;
    for(unsigned i=0;i<face_count;i++){
        const altos_3d_face_t *f=&faces[i];
        if(f->a>=point_count||f->b>=point_count||f->c>=point_count||
           !altos_3d_valid_point(points[f->a])||!altos_3d_valid_point(points[f->b])||
           !altos_3d_valid_point(points[f->c]))return -1;
    }
    int drawn=0;
    for(unsigned i=0;i<face_count;i++){
        const altos_3d_face_t *f=&faces[i];
        drawn+=altos_3d_triangle(t,points[f->a],points[f->b],points[f->c],f->color);
    }
    return drawn;
}
/* One turn = 256. Lookup is Q8. */
static inline int32_t altos_3d_sin(unsigned angle){
    static const uint16_t quarter[65]={0,6,13,19,25,31,38,44,50,56,62,68,74,80,86,92,98,104,109,115,121,126,132,137,142,147,152,157,162,167,172,177,181,185,190,194,198,202,206,209,213,216,220,223,226,229,231,234,237,239,241,243,245,247,248,250,251,252,253,254,255,255,256,256,256};
    unsigned phase=angle&127u;
    int32_t val=quarter[phase<=64?phase:128-phase];
    return angle&128u?-val:val;
}
static inline int altos_3d_transform(altos_3d_vec3_t *out,altos_3d_vec3_t v,
                                     altos_3d_vec3_t position,unsigned yaw,unsigned pitch){
    if(!out||!altos_3d_valid_point(v)||!altos_3d_valid_point(position))return -1;
    int32_t sy=altos_3d_sin(yaw),cy=altos_3d_sin(yaw+64),
            sp=altos_3d_sin(pitch),cp=altos_3d_sin(pitch+64);
    int32_t x=(v.x*cy+v.z*sy)/ALTOS_3D_ONE,z=(v.z*cy-v.x*sy)/ALTOS_3D_ONE;
    altos_3d_vec3_t q={position.x+x,position.y+(v.y*cp-z*sp)/ALTOS_3D_ONE,
                       position.z+(v.y*sp+z*cp)/ALTOS_3D_ONE};
    if(!altos_3d_valid_point(q))return -1;
    *out=q;return 0;
}
static inline int altos_3d_cube(altos_3d_target_t *t,altos_3d_vec3_t center,
                                int32_t half_extent,unsigned yaw,unsigned pitch){
    if(half_extent<=0||half_extent>ALTOS_3D_LIMIT)return -1;
    static const altos_3d_face_t faces[12]={
        {0,1,3,0xC74563},{0,3,2,0xC74563}, {4,7,5,0xDCA34D},{4,6,7,0xDCA34D},
        {0,2,6,0x4F87D7},{0,6,4,0x4F87D7}, {1,5,7,0x845DCD},{1,7,3,0x845DCD},
        {0,4,5,0x47AD8B},{0,5,1,0x47AD8B}, {2,3,7,0xA9D750},{2,7,6,0xA9D750}};
    altos_3d_vec3_t p[8];
    for(unsigned i=0;i<8;i++){
        altos_3d_vec3_t v={i&1?half_extent:-half_extent,i&2?half_extent:-half_extent,
                           i&4?half_extent:-half_extent};
        if(altos_3d_transform(&p[i],v,center,yaw,pitch))return -1;
    }
    return altos_3d_mesh(t,p,8,faces,12);
}
#undef ALTOS_3D_VALUE
#endif
