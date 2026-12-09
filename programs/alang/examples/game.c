#include "altos_game.h"
/* Move the paddle with A/D or left/right arrows, or click the canvas. */
static uint32_t pixels[ALTOS_GAME_WIDTH*ALTOS_GAME_HEIGHT];
static void box(int x,int y,int w,int h,uint32_t color){
    for(int j=y;j<y+h;j++)for(int i=x;i<x+w;i++)
        if(i>=0&&i<ALTOS_GAME_WIDTH&&j>=0&&j<ALTOS_GAME_HEIGHT)
            pixels[j*ALTOS_GAME_WIDTH+i]=color;
}
ALTOS_APP_MAIN {
    int x=50,bx=20,by=20,dx=1,dy=1;
    for(;;){
        for(unsigned i=0;i<sizeof(pixels)/sizeof(pixels[0]);i++)pixels[i]=0x14243a;
        box(x,110,30,5,0x62d6ff);box(bx,by,5,5,0xffce54);
        int64_t result=altos_game_present(pixels);
        if(result<0&&result!=ALTOS_USER_EAGAIN)return 1;
        altos_widget_event_t event;
        while(altos_game_poll(&event)==1){
            if(event.type==ALTOS_WIDGET_KEY){
                if(event.value=='q')return 0;
                if(event.value=='a'||event.value==0x103)x-=8;
                if(event.value=='d'||event.value==0x104)x+=8;
            }else if(event.type==ALTOS_WIDGET_POINTER&&(event.buttons&1))x=event.x-15;
        }
        if(x<0)x=0;if(x>130)x=130;
        bx+=dx;by+=dy;
        if(bx<=0||bx>=155)dx=-dx;
        if(by<=0)dy=1;
        if(dy>0&&by>=105&&by<=110&&bx+5>=x&&bx<x+30)dy=-1;
        if(by>=115){bx=20;by=20;dy=1;}
        if(altos_app_wait(3)<0)return 1;
    }
}
