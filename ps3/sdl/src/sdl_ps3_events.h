/*
 * PS3-STUB: internal SDL event queue and neutral PS3 pad state mapping.
 *
 * The queue and pad-diff mapper are free of lv2/PSL1GHT includes so
 * tools/sdl-events-selftest.cpp can exercise them on the host. The PS3 pad
 * backend (sdl_ps3_input.c) feeds Ps3SdlPadState snapshots into
 * ps3_sdl_events_emit_pad_change().
 */
#ifndef PS3_SDL_EVENTS_H
#define PS3_SDL_EVENTS_H

#include <SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PS3_SDL_PAD_SLOTS 7

/* PS3 pad buttons, one bit each (matching PSL1GHT padData fields). */
enum
{
    PS3_SDL_PAD_LEFT     = 1u << 0,
    PS3_SDL_PAD_DOWN     = 1u << 1,
    PS3_SDL_PAD_RIGHT    = 1u << 2,
    PS3_SDL_PAD_UP       = 1u << 3,
    PS3_SDL_PAD_START    = 1u << 4,
    PS3_SDL_PAD_R3       = 1u << 5,
    PS3_SDL_PAD_L3       = 1u << 6,
    PS3_SDL_PAD_SELECT   = 1u << 7,
    PS3_SDL_PAD_SQUARE   = 1u << 8,
    PS3_SDL_PAD_CROSS    = 1u << 9,
    PS3_SDL_PAD_CIRCLE   = 1u << 10,
    PS3_SDL_PAD_TRIANGLE = 1u << 11,
    PS3_SDL_PAD_R1       = 1u << 12,
    PS3_SDL_PAD_L1       = 1u << 13,
    PS3_SDL_PAD_R2       = 1u << 14,
    PS3_SDL_PAD_L2       = 1u << 15
};

/* Neutral snapshot of one pad: raw PS3 stick values 0..255 (128 centre) and
 * trigger pressure 0..255. */
typedef struct Ps3SdlPadState
{
    unsigned int buttons;
    unsigned char left_x;
    unsigned char left_y;
    unsigned char right_x;
    unsigned char right_y;
    unsigned char left_trigger;
    unsigned char right_trigger;
} Ps3SdlPadState;

void ps3_sdl_pad_state_reset(Ps3SdlPadState* state);
Sint16 ps3_sdl_pad_get_axis(const Ps3SdlPadState* state, int axis);

/* Event queue; same action/minType/maxType contract as SDL_PeepEvents. */
void ps3_sdl_events_reset(void);
int ps3_sdl_events_push(const SDL_Event* event);
int ps3_sdl_events_peep(SDL_Event* events, int numevents, int action,
    Uint32 minType, Uint32 maxType);
void ps3_sdl_events_flush_type(Uint32 type);
void ps3_sdl_events_flush_range(Uint32 minType, Uint32 maxType);
int ps3_sdl_events_has_type(Uint32 type);

/* Push controller axis/button events for every field that differs between
 * prev and next. */
void ps3_sdl_events_emit_pad_change(const Ps3SdlPadState* prev,
    const Ps3SdlPadState* next, SDL_JoystickID instance_id, Uint32 timestamp);

/* Keyboard snapshot: keys indexed by raw HID scancode (SDL scancodes are the
 * same USB HID usage codes), modifiers as SDL_Keymod bits. */
typedef struct Ps3SdlKeyboardState
{
    unsigned char keys[256];
    Uint16 modifiers;
} Ps3SdlKeyboardState;

void ps3_sdl_keyboard_state_reset(Ps3SdlKeyboardState* state);

/* Push SDL_KEYDOWN/SDL_KEYUP events for modifier and regular key changes
 * between prev and next. */
void ps3_sdl_events_emit_keyboard_change(const Ps3SdlKeyboardState* prev,
    const Ps3SdlKeyboardState* next, Uint32 timestamp);
void ps3_sdl_events_push_text(const char* text, Uint32 timestamp);

/* Mouse snapshot: PS3 button bits (bit0 left, bit1 right, bit2 middle,
 * bit3 X1, bit4 X2) and cursor position. */
typedef struct Ps3SdlMouseState
{
    unsigned int buttons;
    int x;
    int y;
} Ps3SdlMouseState;

void ps3_sdl_mouse_state_reset(Ps3SdlMouseState* state);
Uint32 ps3_sdl_mouse_sdl_mask(unsigned int ps3_buttons);
void ps3_sdl_events_emit_mouse_change(const Ps3SdlMouseState* prev,
    const Ps3SdlMouseState* next, int rel_x, int rel_y, int wheel_x, int wheel_y,
    Uint32 which, Uint32 timestamp);

#ifdef __cplusplus
}
#endif

#endif /* PS3_SDL_EVENTS_H */
