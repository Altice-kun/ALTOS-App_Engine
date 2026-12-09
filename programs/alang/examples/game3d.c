#include "altos_game.h"
#include "altos_3d.h"
#include "altos_physics.h"
static uint32_t pixels[ALTOS_GAME_WIDTH*ALTOS_GAME_HEIGHT];
static uint32_t depth[ALTOS_GAME_WIDTH*ALTOS_GAME_HEIGHT];
ALTOS_APP_MAIN {
    const int32_t u=ALTOS_PHYSICS_ONE;
    altos_physics_world_t world={{-3*u,-2*u,5*u},{3*u,3*u,9*u},{0,-u/180,0},u*3/4};
    altos_physics_body_t body={{0,2*u,7*u},{u/40,0,u/180},{u/2,u/2,u/2}};
    altos_3d_target_t target;
    if(altos_3d_init(&target,pixels,depth,ALTOS_GAME_WIDTH,ALTOS_GAME_HEIGHT,100))return 1;
    uint64_t prev=altos_game_ticks();
    unsigned accumulator=0,angle=0;
    for(;;){
        altos_widget_event_t ev;
        while(altos_game_poll(&ev)==1){
            if(ev.type==ALTOS_WIDGET_KEY){
                if(ev.value=='q')return 0;
                if(ev.value=='a'||ev.value==0x103)body.velocity[0]=-u/15;
                if(ev.value=='d'||ev.value==0x104)body.velocity[0]=u/15;
                if(ev.value==' '||ev.value=='w')body.velocity[1]=u/8;
            }else if(ev.type==ALTOS_WIDGET_POINTER&&(ev.buttons&1))body.velocity[1]=u/8;
        }
        uint64_t now=altos_game_ticks(),elapsed=now-prev;
        prev=now;
        if(elapsed>10)elapsed=10;
        accumulator+=(unsigned)elapsed*ALTOS_PHYSICS_HZ;
        while(accumulator>=ALTOS_USER_TIMER_HZ){
            if(altos_physics_step(&body,&world)<0)return 2;
            angle=(angle+2)&255;accumulator-=ALTOS_USER_TIMER_HZ;
        }
        altos_3d_clear(&target,0x102030);
        /* Ground plane and solid meshes share a depth buffer. */
        altos_3d_vec3_t a={-4*ALTOS_3D_ONE,-2*ALTOS_3D_ONE,4*ALTOS_3D_ONE};
        altos_3d_vec3_t b={4*ALTOS_3D_ONE,-2*ALTOS_3D_ONE,4*ALTOS_3D_ONE};
        altos_3d_vec3_t c={4*ALTOS_3D_ONE,-2*ALTOS_3D_ONE,10*ALTOS_3D_ONE};
        altos_3d_vec3_t d={-4*ALTOS_3D_ONE,-2*ALTOS_3D_ONE,10*ALTOS_3D_ONE};
        altos_3d_triangle(&target,a,b,c,0x3A5360);
        altos_3d_triangle(&target,a,c,d,0x344B55);
        altos_3d_vec3_t center={body.position[0]/256,body.position[1]/256,body.position[2]/256};
        if(altos_3d_cube(&target,center,ALTOS_3D_ONE/2,angle,angle/2)<0)return 3;
        if(altos_3d_cube(&target,(altos_3d_vec3_t){-2*ALTOS_3D_ONE,-ALTOS_3D_ONE,8*ALTOS_3D_ONE},
                         ALTOS_3D_ONE/2,32,0)<0)return 4;
        int64_t result=altos_game_present(pixels);
        if(result<0&&result!=ALTOS_USER_EAGAIN)return 5;
        if(altos_app_wait(3)<0)return 6;
    }
}
