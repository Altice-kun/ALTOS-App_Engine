#ifndef ALTOS_USER_WIDGET_H
#define ALTOS_USER_WIDGET_H

#include <stdint.h>

/* Prototype foreground widget ABI. Access is explicitly granted by the
 * ALTOS launcher to one process, not inherited on launch or available to
 * background applications. The surface origin is local to its content. */
enum {
    ALTOS_USER_WIDGET_INFO = 80,  /* (altos_widget_info_t*) -> 0 */
    ALTOS_USER_WIDGET_BLIT = 81,  /* (const altos_widget_rect_t*, pixels) -> 0 */
    ALTOS_USER_WIDGET_POLL = 82   /* (altos_widget_event_t*) -> 1 or EAGAIN */
};
enum { ALTOS_WIDGET_PIXEL_XRGB8888=1, ALTOS_WIDGET_MAX_PIXELS=512 };
enum { ALTOS_WIDGET_KEY=1, ALTOS_WIDGET_POINTER=2, ALTOS_WIDGET_WHEEL=3 };

typedef struct { uint32_t width, height, pixel_format, max_pixels; } altos_widget_info_t;
/* Pixel storage is tightly packed by row, each word 0x00RRGGBB. */
typedef struct { uint32_t x, y, width, height; } altos_widget_rect_t;
typedef struct {
    uint32_t type, buttons;
    int32_t x, y;
    /* ALTOS key code for KEY; signed notch count for WHEEL; zero for POINTER. */
    int32_t value;
} altos_widget_event_t;

#endif
