/* Rotary gesture interpreter. Independent of LVGL for host unit tests. */
#ifndef SONIX_CLASSIC_WHEEL_H
#define SONIX_CLASSIC_WHEEL_H
#include <stdbool.h>
#include <stdint.h>
typedef enum {
    CLASSIC_NONE, CLASSIC_SELECT, CLASSIC_MENU, CLASSIC_PREV,
    CLASSIC_NEXT, CLASSIC_PLAY_PAUSE
} classic_button_t;
typedef struct {
    float radius, angle, remainder, travel;
    uint32_t last_ms;
    bool active, center, rotated, valid_angle, cancelled;
    classic_button_t button;
} classic_wheel_t;
void classic_wheel_begin(classic_wheel_t *w, float x, float y, float radius, uint32_t ms);
int classic_wheel_move(classic_wheel_t *w, float x, float y, uint32_t ms);
classic_button_t classic_wheel_end(classic_wheel_t *w, float x, float y);
void classic_wheel_cancel(classic_wheel_t *w);
#endif
