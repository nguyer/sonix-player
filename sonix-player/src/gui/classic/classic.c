#include "classic.h"
#include "wheel.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/main_menu.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/topbar.h"
#include "src/gui/shell/theme.h"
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

static lv_obj_t *screen, *wheel, *viewport, *center, *marks[4];
typedef struct {
    lv_obj_t *panel, *rows[6], *labels[6], *arrows[6];
} menu_view_t;
static menu_view_t views[2];
static int active_view, menu_width, menu_height;
static bool sliding;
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
    menu_view_t *v=&views[active_view];
    bool dark=theme_is_dark();
    unsigned bg=dark?0x000000:0xffffff;
    topbar_set_page_title(screen,titles[page]);
    for(int i=0;i<6;i++) {
        bool visible=i<counts[page], active=i==selected[page];
        lv_obj_set_hidden(v->rows[i],!visible);
        if(!visible) continue;
        lv_label_set_text(v->labels[i],names[page][i]);
        lv_obj_set_style_bg_color(v->rows[i],lv_color_hex(active?0x1769ca:bg),0);
        lv_obj_set_style_bg_grad_color(v->rows[i],lv_color_hex(active?0x084a9c:bg),0);
        lv_obj_set_style_bg_grad_dir(v->rows[i],active?LV_GRAD_DIR_VER:LV_GRAD_DIR_NONE,0);
        lv_obj_set_style_text_color(v->labels[i],lv_color_hex(active?0xffffff:(dark?0xececec:0x171717)),0);
        lv_obj_set_style_text_color(v->arrows[i],lv_color_hex(active?0xffffff:(dark?0xaaaaaa:0x444444)),0);
    }
}
static void refresh_theme(void) {
    bool dark=theme_is_dark();
    lv_color_t bg=lv_color_hex(dark?0x000000:0xffffff);
    lv_obj_set_style_bg_color(screen,lv_color_hex(dark?0x000000:0xc4c7cb),0);
    lv_obj_set_style_bg_grad_color(screen,lv_color_hex(dark?0x000000:0x969ba0),0);
    lv_obj_set_style_bg_grad_dir(screen,dark?LV_GRAD_DIR_NONE:LV_GRAD_DIR_HOR,0);
    lv_obj_set_style_bg_color(viewport,bg,0);
    for(int j=0;j<2;j++) lv_obj_set_style_bg_color(views[j].panel,bg,0);
    lv_obj_set_style_bg_opa(wheel,dark?LV_OPA_TRANSP:LV_OPA_COVER,0);
    lv_obj_set_style_border_color(wheel,lv_color_hex(dark?0x777777:0xb2b5b8),0);
    lv_obj_set_style_bg_opa(center,dark?LV_OPA_TRANSP:LV_OPA_COVER,0);
    lv_obj_set_style_border_color(center,lv_color_hex(dark?0x777777:0xa3a8ad),0);
    lv_obj_set_style_border_width(center,dark?2:1,0);
    lv_obj_set_style_border_opa(center,LV_OPA_COVER,0);
    for(int i=0;i<4;i++) lv_obj_set_style_text_color(marks[i],lv_color_hex(dark?0xd0d0d0:0x777777),0);
    render();
}
static void slide_x(void *obj,int32_t x) { lv_obj_set_x(obj,x); }
static void finish_slide(lv_anim_t *a) {
    (void)a;
    lv_obj_set_hidden(views[1-active_view].panel,true);
    lv_obj_set_x(views[active_view].panel,0);
    sliding=false;
}
static void stop_slide(void) {
    for(int i=0;i<2;i++) lv_anim_delete(views[i].panel,slide_x);
    lv_obj_set_hidden(views[1-active_view].panel,true);
    lv_obj_set_x(views[active_view].panel,0);
    sliding=false;
}
static void animate_panel(lv_obj_t *obj,int from,int to,bool finish) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a,obj);
    lv_anim_set_exec_cb(&a,slide_x);
    lv_anim_set_values(&a,from,to);
    lv_anim_set_duration(&a,200);
    lv_anim_set_path_cb(&a,lv_anim_path_ease_in_out);
    if(finish) lv_anim_set_completed_cb(&a,finish_slide);
    lv_anim_start(&a);
}
static void navigate(int p,bool forward) {
    if(sliding || p==page) return;
    int old=active_view;
    active_view=1-active_view;
    page=p;
    if(forward) selected[p]=0;
    render();
    int dir=forward?1:-1;
    lv_obj_set_x(views[active_view].panel,dir*menu_width);
    lv_obj_set_hidden(views[active_view].panel,false);
    sliding=true;
    animate_panel(views[old].panel,0,-dir*menu_width,false);
    animate_panel(views[active_view].panel,dir*menu_width,0,true);
}
static void enter_page(int p) { stop_slide(); page=p; selected[p]=0; render(); }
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
        case 0: navigate(1,true); break;
        case 1: coverflow_open(); break;
        case 2: switch_screen(streaming_screen); break;
        case 3: switch_screen(wireless_screen); break;
        case 4: navigate(2,true); break;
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
    if(sliding && (b==CLASSIC_MENU || b==CLASSIC_SELECT)) return;
    switch(b) {
    case CLASSIC_MENU: if(page!=0) navigate(0,false); break;
    case CLASSIC_SELECT: select_item(); break;
    case CLASSIC_PREV: player_key_prev(); break;
    case CLASSIC_NEXT: player_key_next(); break;
    case CLASSIC_PLAY_PAUSE: player_key_play_pause(); break;
    default: break;
    }
}
static void wheel_event(lv_event_t *e) {
    lv_event_code_t code=lv_event_get_code(e);
    if(sliding) {classic_wheel_cancel(&gesture);return;}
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
    topbar_set_hidden(false);
    back_btn_sync_visibility();
    classic_wheel_cancel(&gesture);
    stop_slide();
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
    // Reserve the actual Sonix status bar, not a simulated bezel.
    int top=cfg->top_bar_height;
    int d=w*90/100;
    int max_d=h-top-260-16;
    if(d>max_d) d=max_d;
    d-=d%2;
    menu_width=w;
    menu_height=h-top-d-16;
    viewport=box(screen,0,top,w,menu_height,0xffffff,0);
    int rowh=menu_height/6;
    for(int j=0;j<2;j++) {
        menu_view_t *v=&views[j];
        v->panel=box(viewport,0,0,w,menu_height,0xffffff,0);
        for(int i=0;i<6;i++) {
            v->rows[i]=box(v->panel,0,i*rowh,w,rowh,0xffffff,0);
            v->labels[i]=text(v->rows[i],"",&font_ui_24_bold,0x171717);
            lv_obj_align(v->labels[i],LV_ALIGN_LEFT_MID,15,0);
            v->arrows[i]=text(v->rows[i],">",&font_ui_24_bold,0x444444);
            lv_obj_align(v->arrows[i],LV_ALIGN_RIGHT_MID,-15,0);
        }
    }
    lv_obj_set_hidden(views[1].panel,true);
    radius=d/2;
    wheel=box(screen,(w-d)/2,top+menu_height+8,d,d,0xf6f6f4,LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(wheel,2,0);
    lv_obj_set_style_border_color(wheel,lv_color_hex(0xb2b5b8),0);
    lv_obj_set_style_border_opa(wheel,LV_OPA_COVER,0);
    // Border is drawn internally; coordinates use the outer circle.
    lv_obj_set_style_pad_all(wheel,0,0);
    lv_obj_set_clickable(wheel,true);
    // Keep tracking when the finger briefly moves outside the wheel.
    lv_obj_add_flag(wheel,LV_OBJ_FLAG_PRESS_LOCK);
    center=box(wheel,d/2-d*32/200-2,d/2-d*32/200-2,d*32/100,d*32/100,0xbfc3c7,LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(center,1,0);
    lv_obj_set_style_border_color(center,lv_color_hex(0xa3a8ad),0);
    lv_obj_t *mark=marks[0]=text(wheel,"MENU",&font_ui_20_bold,0x777777);
    lv_obj_align(mark,LV_ALIGN_TOP_MID,0,d/11);
    mark=marks[1]=text(wheel,"|<<",&font_ui_24_bold,0x777777);
    lv_obj_align(mark,LV_ALIGN_LEFT_MID,d/12,0);
    mark=marks[2]=text(wheel,">>|",&font_ui_24_bold,0x777777);
    lv_obj_align(mark,LV_ALIGN_RIGHT_MID,-d/12,0);
    mark=marks[3]=text(wheel,"> ||",&font_ui_24_bold,0x777777);
    lv_obj_align(mark,LV_ALIGN_BOTTOM_MID,0,-d/11);
    lv_obj_add_event_cb(wheel,wheel_event,LV_EVENT_PRESSED,NULL);
    lv_obj_add_event_cb(wheel,wheel_event,LV_EVENT_PRESSING,NULL);
    lv_obj_add_event_cb(wheel,wheel_event,LV_EVENT_RELEASED,NULL);
    lv_obj_add_event_cb(wheel,wheel_event,LV_EVENT_PRESS_LOST,NULL);
    lv_obj_add_event_cb(screen,shown,LV_EVENT_SCREEN_LOADED,NULL);
    enter_page(0);
    refresh_theme();
    theme_register_refresh(refresh_theme);
}
