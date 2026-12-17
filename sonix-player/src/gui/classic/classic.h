#ifndef SONIX_CLASSIC_H
#define SONIX_CLASSIC_H
#include "src/gui/shell/gui.h"
void classic_init(gui_config_t *cfg);
bool classic_enabled(void);
bool classic_is_screen(lv_obj_t *screen);
lv_obj_t *classic_home(void);
void classic_enable_cb(lv_event_t *e);
#endif
