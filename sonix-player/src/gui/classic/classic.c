#include "classic.h"
#include "wheel.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/main_menu.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/topbar.h"
#include "src/gui/settings/settings.h"
#include "src/gui/library/medialist.h"
#include "src/gui/library/playlistpage.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/nowplaying/coverflow.h"
#include "src/gui/wireless/wireless.h"
#include "src/gui/streaming/streaming.h"
#include "src/system/core/config.h"
#include <stdint.h>
#include <string.h>

static lv_obj_t *screen, *wheel, *title, *rows[6], *labels[6], *arrows[6];
static classic_wheel_t gesture;
static int radius, page, selected[3];
static const char *const names[][6] = {
    {"Music","Cover Flow","Music Servers","Wireless","Settings","Now Playing"},
    {"Artists","Albums","Songs","Genres","Playlists","All Music"},
    {"Device Settings","Standard Interface",NULL,NULL,NULL,NULL}
};
static const int counts[]={6,6,2};
static const char *const titles[]={"Sonix Classic","Music","Settings"};

bool classic_enabled(void) {
    return config_get_bool("ui","classic_frontend",false);
}
bool classic_is_screen(lv_obj_t *obj) { return screen && obj==screen; }
lv_obj_t *classic_home(void) { return screen; }

static lv_obj_t *box(lv_obj_t *parent,int x,int y,int w,int h,unsigned color,int rounding) {
    lv_obj_t *o=lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_size(o,w,h);
    lv_obj_set_style_bg_color(o,lv_color_hex(color),0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_radius(o,rounding,0);
    lv_obj_set_scrollable(o,false);
    lv_obj_set_clickable(o,false);
    return o;
}
static lv_obj_t *text(lv_obj_t *parent,const char *s,const lv_font_t *font,unsigned color) {
    lv_obj_t *o=lv_label_create(parent);
    lv_obj_remove_style_all(o);
    lv_label_set_text(o,s);
    lv_obj_set_style_text_font(o,font,0);
    lv_obj_set_style_text_color(o,lv_color_hex(color),0);
    lv_obj_set_clickable(o,false);
    return o;
}
static void render(void) {
    lv_label_set_text(title,titles[page]);
    for(int i=0;i<6;i++) {
        bool visible=i<counts[page], active=i==selected[page];
        lv_obj_set_hidden(rows[i],!visible);
        if(!visible) continue;
        lv_label_set_text(labels[i],names[page][i]);
        lv_obj_set_style_bg_color(rows[i],lv_color_hex(active?0x1769ca:0xffffff),0);
        lv_obj_set_style_bg_grad_color(rows[i],lv_color_hex(active?0x084a9c:0xffffff),0);
        lv_obj_set_style_bg_grad_dir(rows[i],active?LV_GRAD_DIR_VER:LV_GRAD_DIR_NONE,0);
        lv_obj_set_style_text_color(labels[i],lv_color_hex(active?0xffffff:0x171717),0);
        lv_obj_set_style_text_color(arrows[i],lv_color_hex(active?0xffffff:0x444444),0);
    }
}
static void enter_page(int p) { page=p; selected[p]=0; render(); }
static void enable(bool enabled) {
    config_set_bool("ui","classic_frontend",enabled);
    if(!config_save()) {
        config_set_bool("ui","classic_frontend",!enabled);
        return;
    }
    enter_page(0);
    screen_history_reset();
    switch_screen_no_history(enabled?screen:main_menu_screen);
}
void classic_enable_cb(lv_event_t *e) {
    (void)e;
    if(screen && !switcher_back_drag_active()) enable(true);
}
static void select_item(void) {
    int n=selected[page];
    if(page==0) {
        switch(n) {
        case 0: enter_page(1); break;
        case 1: coverflow_open(); break;
        case 2: switch_screen(streaming_screen); break;
        case 3: switch_screen(wireless_screen); break;
        case 4: enter_page(2); break;
        case 5: player_sheet_open(false); break;
        }
    } else if(page==1) {
        switch(n) {
        case 0: medialist_open("Artists",LIBRARY_LIST_ARTISTS,LIBRARY_FILTER_NONE,NULL); break;
        case 1: medialist_open("Albums",LIBRARY_LIST_ALBUMS,LIBRARY_FILTER_NONE,NULL); break;
        case 2: medialist_open("Songs",LIBRARY_LIST_TRACKS,LIBRARY_FILTER_NONE,NULL); break;
        case 3: medialist_open("Genres",LIBRARY_LIST_GENRES,LIBRARY_FILTER_NONE,NULL); break;
        case 4: playlistpage_open(); break;
        case 5: medialist_open("Songs",LIBRARY_LIST_TRACKS,LIBRARY_FILTER_NONE,NULL); break;
        }
    } else {
        if(n==0) switch_screen(settings_screen);
        else enable(false);
    }
}
static void button(classic_button_t b) {
    switch(b) {
    case CLASSIC_MENU: if(page!=0) {page=0;render();} break;
    case CLASSIC_SELECT: select_item(); break;
    case CLASSIC_PREV: player_key_prev(); break;
    case CLASSIC_NEXT: player_key_next(); break;
    case CLASSIC_PLAY_PAUSE: player_key_play_pause(); break;
    default: break;
    }
}
static void wheel_event(lv_event_t *e) {
    lv_event_code_t code=lv_event_get_code(e);
    if(code==LV_EVENT_PRESS_LOST) {classic_wheel_cancel(&gesture);return;}
    lv_indev_t *in=lv_indev_active();
    if(!in) {classic_wheel_cancel(&gesture);return;}
    lv_point_t p;
    lv_area_t a;
    lv_indev_get_point(in,&p);
    lv_obj_get_coords(wheel,&a);
    float x=p.x-a.x1-radius,y=p.y-a.y1-radius;
    if(code==LV_EVENT_PRESSED) classic_wheel_begin(&gesture,x,y,radius,lv_tick_get());
    else if(code==LV_EVENT_PRESSING) {
        int steps=classic_wheel_move(&gesture,x,y,lv_tick_get());
        if(steps) {
            int n=selected[page]+steps;
            if(n<0) n=0;
            if(n>=counts[page]) n=counts[page]-1;
            if(n!=selected[page]) {selected[page]=n;render();}
        }
    } else if(code==LV_EVENT_RELEASED) {
        // Consume the last sample as well, so a quick swipe cannot become a tap.
        int steps=classic_wheel_move(&gesture,x,y,lv_tick_get());
        if(steps) {
            int n=selected[page]+steps;
            if(n<0) n=0;
            if(n>=counts[page]) n=counts[page]-1;
            selected[page]=n;render();
        }
        button(classic_wheel_end(&gesture,x,y));
    }
}
static void shown(lv_event_t *e) {
    (void)e;
    topbar_set_hidden(true);
    back_btn_sync_visibility();
    classic_wheel_cancel(&gesture);
    render();
}
void classic_init(gui_config_t *cfg) {
    int w=cfg->screen_width,h=cfg->screen_height;
    screen=lv_obj_create(NULL);
    lv_obj_remove_style_all(screen);
    lv_obj_set_style_bg_color(screen,lv_color_hex(0xc4c7cb),0);
    lv_obj_set_style_bg_grad_color(screen,lv_color_hex(0x969ba0),0);
    lv_obj_set_style_bg_grad_dir(screen,LV_GRAD_DIR_HOR,0);
    lv_obj_set_style_bg_opa(screen,LV_OPA_COVER,0);
    lv_obj_set_scrollable(screen,false);
    int bezel=18, lcdh=(h*44)/100, lcdw=w-2*bezel;
    lv_obj_t *frame=box(screen,bezel,20,lcdw,lcdh,0x24272b,12);
    lv_obj_t *lcd=box(frame,7,7,lcdw-14,lcdh-14,0xffffff,4);
    int inner=lcdw-14, rowh=(lcdh-14-42)/6;
    lv_obj_t *header=box(lcd,0,0,inner,42,0xe8ecf1,0);
    lv_obj_set_style_bg_grad_color(header,lv_color_hex(0xaeb7c2),0);
    lv_obj_set_style_bg_grad_dir(header,LV_GRAD_DIR_VER,0);
    title=text(header,"Sonix Classic",&font_ui_24_bold,0x171717);
    lv_obj_align(title,LV_ALIGN_LEFT_MID,10,0);
    for(int i=0;i<6;i++) {
        rows[i]=box(lcd,0,42+i*rowh,inner,rowh,0xffffff,0);
        labels[i]=text(rows[i],"",&font_ui_24_bold,0x171717);
        lv_obj_align(labels[i],LV_ALIGN_LEFT_MID,10,0);
        arrows[i]=text(rows[i],">",&font_ui_24_bold,0x444444);
        lv_obj_align(arrows[i],LV_ALIGN_RIGHT_MID,-12,0);
    }
    int d=w*76/100, available=h-(20+lcdh)-28;
    if(d>available) d=available;
    d-=d%2; radius=d/2;
    wheel=box(screen,(w-d)/2,20+lcdh+(h-20-lcdh-d)/2,d,d,0xf6f6f4,LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(wheel,2,0);
    lv_obj_set_style_border_color(wheel,lv_color_hex(0xb2b5b8),0);
    lv_obj_set_style_border_opa(wheel,LV_OPA_COVER,0);
    // Border is drawn internally; coordinates use the outer circle.
    lv_obj_set_style_pad_all(wheel,0,0);
    lv_obj_set_clickable(wheel,true);
    // Keep tracking when the finger briefly moves outside the wheel.
    lv_obj_add_flag(wheel,LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_t *center=box(wheel,d/2-d*32/200-2,d/2-d*32/200-2,d*32/100,d*32/100,0xbfc3c7,LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(center,1,0);
    lv_obj_set_style_border_color(center,lv_color_hex(0xa3a8ad),0);
    lv_obj_t *mark=text(wheel,"MENU",&font_ui_20_bold,0x777777);
    lv_obj_align(mark,LV_ALIGN_TOP_MID,0,d/11);
    mark=text(wheel,"|<<",&font_ui_24_bold,0x777777);
    lv_obj_align(mark,LV_ALIGN_LEFT_MID,d/12,0);
    mark=text(wheel,">>|",&font_ui_24_bold,0x777777);
    lv_obj_align(mark,LV_ALIGN_RIGHT_MID,-d/12,0);
    mark=text(wheel,"> ||",&font_ui_24_bold,0x777777);
    lv_obj_align(mark,LV_ALIGN_BOTTOM_MID,0,-d/11);
    lv_obj_add_event_cb(wheel,wheel_event,LV_EVENT_PRESSED,NULL);
    lv_obj_add_event_cb(wheel,wheel_event,LV_EVENT_PRESSING,NULL);
    lv_obj_add_event_cb(wheel,wheel_event,LV_EVENT_RELEASED,NULL);
    lv_obj_add_event_cb(wheel,wheel_event,LV_EVENT_PRESS_LOST,NULL);
    lv_obj_add_event_cb(screen,shown,LV_EVENT_SCREEN_LOADED,NULL);
    enter_page(0);
}
