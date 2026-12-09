#ifndef ALTOS_GAME_H
#define ALTOS_GAME_H
#include "altos_app_runtime.h"
#include "altos_user_widget.h"
enum { ALTOS_GAME_WIDTH=160, ALTOS_GAME_HEIGHT=120,
       ALTOS_GAME_PRESENT=83, ALTOS_GAME_POLL=84 };
/* Complete software frame, tightly packed 0x00RRGGBB. Returns 0 or negative error. */
static inline int64_t altos_game_present(const uint32_t *pixels) {
    return altos_user_call(ALTOS_GAME_PRESENT,(uintptr_t)pixels,0);
}
static inline int64_t altos_game_poll(altos_widget_event_t *event) {
    return altos_user_call(ALTOS_GAME_POLL,(uintptr_t)event,0);
}
static inline uint64_t altos_game_ticks(void) {
    return (uint64_t)altos_user_call(ALTOS_USER_TICKS,0,0);
}
#endif
