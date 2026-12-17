#include "../src/gui/classic/wheel.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
static int move(classic_wheel_t *w,float deg,unsigned ms) {
    float a=deg*3.14159265358979323846f/180;
    return classic_wheel_move(w,80*cosf(a),80*sinf(a),ms);
}
int main(void) {
    classic_wheel_t w;
    classic_wheel_begin(&w,0,0,100,0);
    assert(classic_wheel_end(&w,0,0)==CLASSIC_SELECT);
    classic_wheel_begin(&w,0,-80,100,0);
    assert(classic_wheel_end(&w,0,-80)==CLASSIC_MENU);
    classic_wheel_begin(&w,80,0,100,0);
    assert(move(&w,4,40)==0);
    assert(move(&w,9,100)==1);
    assert(move(&w,17,200)==1);
    assert(classic_wheel_end(&w,80,0)==CLASSIC_NONE);
    classic_wheel_begin(&w,-80,0,100,0);
    assert(move(&w,200,100)==2);
    classic_wheel_cancel(&w);
    classic_wheel_begin(&w,-80,0,100,0);
    assert(move(&w,160,100)==-2);
    classic_wheel_begin(&w,80,0,100,0);
    assert(move(&w,9,10)==1);
    assert(move(&w,17,20)==1);
    classic_wheel_begin(&w,80,0,100,0);
    int total=0;
    for(int i=1;i<=20;i++) total+=move(&w,i*10,i*10);
    assert(total>=25 && total<=33);
    classic_wheel_begin(&w,80,0,100,0);
    assert(classic_wheel_move(&w,0,0,20)==0);
    assert(move(&w,90,40)==0);
    assert(classic_wheel_end(&w,0,80)==CLASSIC_NONE);
    classic_wheel_begin(&w,0,0,100,0);
    classic_wheel_move(&w,80,0,50);
    assert(classic_wheel_end(&w,0,0)==CLASSIC_NONE);
    puts("Classic wheel tests passed");
}
