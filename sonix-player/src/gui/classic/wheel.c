#include "wheel.h"
#include <math.h>
#define PI 3.14159265358979323846f
#define STEP (PI / 12.0f)
static float distance(float x, float y) { return sqrtf(x*x+y*y); }
static classic_button_t sector(float x, float y) {
    if (fabsf(x)>fabsf(y)) return x>0?CLASSIC_NEXT:CLASSIC_PREV;
    return y>0?CLASSIC_PLAY_PAUSE:CLASSIC_MENU;
}
void classic_wheel_begin(classic_wheel_t *w,float x,float y,float r,uint32_t ms) {
    *w=(classic_wheel_t){0};
    if (!(r>0) || distance(x,y)>r) return;
    w->radius=r; w->active=true; w->last_ms=ms;
    w->center=distance(x,y)<r*.32f;
    w->button=w->center?CLASSIC_SELECT:sector(x,y);
    w->angle=atan2f(y,x); w->valid_angle=!w->center;
}
int classic_wheel_move(classic_wheel_t *w,float x,float y,uint32_t ms) {
    if (!w->active || w->cancelled) return 0;
    float d=distance(x,y);
    if (w->center) {
        if(d>w->radius*.32f) w->cancelled=true;
        return 0;
    }
    if(d<w->radius*.32f || d>w->radius*1.15f) {
        w->valid_angle=false; w->rotated=true; w->remainder=0;
        return 0;
    }
    float a=atan2f(y,x);
    if(!w->valid_angle) {w->angle=a;w->last_ms=ms;w->valid_angle=true;return 0;}
    float delta=a-w->angle;
    if(delta>PI) delta-=2*PI;
    if(delta<-PI) delta+=2*PI;
    uint32_t dt=ms-w->last_ms;
    if (!dt) dt=1;
    w->angle=a; w->last_ms=ms;
    w->travel+=fabsf(delta);
    if(w->travel>STEP*.5f) w->rotated=true;
    w->remainder+=delta;
    int steps=(int)(w->remainder/STEP);
    w->remainder-=steps*STEP;
    if(steps) {
        w->rotated=true;
        float speed=fabsf(delta)*1000.0f/dt;
        if(speed>12) steps*=3;
        else if(speed>6) steps*=2;
    }
    return steps;
}
classic_button_t classic_wheel_end(classic_wheel_t *w,float x,float y) {
    classic_button_t b=CLASSIC_NONE;
    float d=distance(x,y);
    if(w->active && !w->cancelled && !w->rotated && d<=w->radius) {
        if(w->center && d<w->radius*.32f) b=CLASSIC_SELECT;
        else if(!w->center && d>=w->radius*.32f && sector(x,y)==w->button) b=w->button;
    }
    classic_wheel_cancel(w);
    return b;
}
void classic_wheel_cancel(classic_wheel_t *w) { *w=(classic_wheel_t){0}; }
