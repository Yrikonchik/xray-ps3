/*
 * PS3-STUB: SDL2 event queue and PS3 pad -> SDL_GameController event mapping.
 *
 * Portable C (no PSL1GHT headers) so the host self-test can cover it. The
 * queue is a small fixed-capacity FIFO protected by a pthread mutex; SDL
 * semantics for SDL_PeepEvents (SDL_ADDEVENT / SDL_PEEKEVENT / SDL_GETEVENT)
 * and type-range filtering match the real library closely enough for
 * xrEngine's input/event code.
 */
#include "sdl_ps3_events.h"

#include <pthread.h>
#include <string.h>

#define PS3_SDL_EVENT_QUEUE_CAPACITY 256

static SDL_Event g_events[PS3_SDL_EVENT_QUEUE_CAPACITY];
static int g_event_count = 0;
static pthread_mutex_t g_events_mutex = PTHREAD_MUTEX_INITIALIZER;

typedef struct ps3_sdl_button_map
{
    unsigned int pad_bit;
    int sdl_button;
} ps3_sdl_button_map;

static const ps3_sdl_button_map kButtonMap[] =
{
    { PS3_SDL_PAD_CROSS,    SDL_CONTROLLER_BUTTON_A },
    { PS3_SDL_PAD_CIRCLE,   SDL_CONTROLLER_BUTTON_B },
    { PS3_SDL_PAD_SQUARE,   SDL_CONTROLLER_BUTTON_X },
    { PS3_SDL_PAD_TRIANGLE, SDL_CONTROLLER_BUTTON_Y },
    { PS3_SDL_PAD_SELECT,   SDL_CONTROLLER_BUTTON_BACK },
    { PS3_SDL_PAD_START,    SDL_CONTROLLER_BUTTON_START },
    { PS3_SDL_PAD_L3,       SDL_CONTROLLER_BUTTON_LEFTSTICK },
    { PS3_SDL_PAD_R3,       SDL_CONTROLLER_BUTTON_RIGHTSTICK },
    { PS3_SDL_PAD_L1,       SDL_CONTROLLER_BUTTON_LEFTSHOULDER },
    { PS3_SDL_PAD_R1,       SDL_CONTROLLER_BUTTON_RIGHTSHOULDER },
    { PS3_SDL_PAD_UP,       SDL_CONTROLLER_BUTTON_DPAD_UP },
    { PS3_SDL_PAD_DOWN,     SDL_CONTROLLER_BUTTON_DPAD_DOWN },
    { PS3_SDL_PAD_LEFT,     SDL_CONTROLLER_BUTTON_DPAD_LEFT },
    { PS3_SDL_PAD_RIGHT,    SDL_CONTROLLER_BUTTON_DPAD_RIGHT }
};

void ps3_sdl_events_reset(void)
{
    pthread_mutex_lock(&g_events_mutex);
    g_event_count = 0;
    pthread_mutex_unlock(&g_events_mutex);
}

int ps3_sdl_events_push(const SDL_Event* event)
{
    int result = 0;

    if (event == NULL)
        return -1;

    pthread_mutex_lock(&g_events_mutex);
    if (g_event_count < PS3_SDL_EVENT_QUEUE_CAPACITY)
    {
        g_events[g_event_count++] = *event;
        result = 1;
    }
    pthread_mutex_unlock(&g_events_mutex);
    return result;
}

static int type_in_range(Uint32 type, Uint32 minType, Uint32 maxType)
{
    if (minType > maxType)
        return 0;
    return type >= minType && type <= maxType;
}

int ps3_sdl_events_peep(SDL_Event* events, int numevents, int action,
    Uint32 minType, Uint32 maxType)
{
    if (numevents < 0)
        return -1;
    if (action != SDL_ADDEVENT && action != SDL_PEEKEVENT && action != SDL_GETEVENT)
        return -1;

    if (action == SDL_ADDEVENT)
    {
        if (events == NULL)
            return -1;

        int added = 0;
        pthread_mutex_lock(&g_events_mutex);
        while (added < numevents && g_event_count < PS3_SDL_EVENT_QUEUE_CAPACITY)
            g_events[g_event_count++] = events[added++];
        pthread_mutex_unlock(&g_events_mutex);
        return added;
    }

    if (numevents > 0 && events == NULL)
        return -1;

    int matched = 0;
    pthread_mutex_lock(&g_events_mutex);
    if (numevents == 0)
    {
        for (int i = 0; i < g_event_count; ++i)
        {
            if (type_in_range(g_events[i].type, minType, maxType))
                ++matched;
        }
        pthread_mutex_unlock(&g_events_mutex);
        return matched;
    }

    if (action == SDL_PEEKEVENT)
    {
        for (int i = 0; i < g_event_count && matched < numevents; ++i)
        {
            if (type_in_range(g_events[i].type, minType, maxType))
            {
                events[matched++] = g_events[i];
            }
        }
    }
    else /* SDL_GETEVENT */
    {
        int i = 0;
        while (i < g_event_count && matched < numevents)
        {
            if (type_in_range(g_events[i].type, minType, maxType))
            {
                events[matched++] = g_events[i];
                const int remaining = g_event_count - i - 1;
                if (remaining > 0)
                    memmove(&g_events[i], &g_events[i + 1], (size_t)remaining * sizeof(SDL_Event));
                --g_event_count;
            }
            else
            {
                ++i;
            }
        }
    }
    pthread_mutex_unlock(&g_events_mutex);
    return matched;
}

void ps3_sdl_events_flush_type(Uint32 type)
{
    ps3_sdl_events_flush_range(type, type);
}

void ps3_sdl_events_flush_range(Uint32 minType, Uint32 maxType)
{
    pthread_mutex_lock(&g_events_mutex);
    int kept = 0;
    for (int i = 0; i < g_event_count; ++i)
    {
        if (!type_in_range(g_events[i].type, minType, maxType))
            g_events[kept++] = g_events[i];
    }
    g_event_count = kept;
    pthread_mutex_unlock(&g_events_mutex);
}

int ps3_sdl_events_has_type(Uint32 type)
{
    return ps3_sdl_events_peep(NULL, 0, SDL_PEEKEVENT, type, type) > 0;
}

void ps3_sdl_pad_state_reset(Ps3SdlPadState* state)
{
    if (state == NULL)
        return;
    memset(state, 0, sizeof(*state));
    state->left_x = 128;
    state->left_y = 128;
    state->right_x = 128;
    state->right_y = 128;
}

static Sint16 scale_stick(unsigned char raw)
{
    int value = ((int)raw - 128) * 32767;
    if (value >= 0)
        value = (value + 63) / 127;
    else
        value = (value - 63) / 127;
    if (value < SDL_JOYSTICK_AXIS_MIN)
        value = SDL_JOYSTICK_AXIS_MIN;
    if (value > SDL_JOYSTICK_AXIS_MAX)
        value = SDL_JOYSTICK_AXIS_MAX;
    return (Sint16)value;
}

static Sint16 scale_trigger(unsigned char raw)
{
    const int value = ((int)raw * SDL_JOYSTICK_AXIS_MAX + 127) / 255;
    return (Sint16)value;
}

Sint16 ps3_sdl_pad_get_axis(const Ps3SdlPadState* state, int axis)
{
    if (state == NULL)
        return 0;
    switch (axis)
    {
    case SDL_CONTROLLER_AXIS_LEFTX:        return scale_stick(state->left_x);
    case SDL_CONTROLLER_AXIS_LEFTY:        return scale_stick(state->left_y);
    case SDL_CONTROLLER_AXIS_RIGHTX:       return scale_stick(state->right_x);
    case SDL_CONTROLLER_AXIS_RIGHTY:       return scale_stick(state->right_y);
    case SDL_CONTROLLER_AXIS_TRIGGERLEFT:  return scale_trigger(state->left_trigger);
    case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: return scale_trigger(state->right_trigger);
    default: return 0;
    }
}

static void push_axis_event(int axis, Sint16 value, SDL_JoystickID instance_id, Uint32 timestamp)
{
    SDL_Event event;
    memset(&event, 0, sizeof(event));
    event.type = SDL_CONTROLLERAXISMOTION;
    event.caxis.timestamp = timestamp;
    event.caxis.which = instance_id;
    event.caxis.axis = (Uint8)axis;
    event.caxis.value = value;
    ps3_sdl_events_push(&event);
}

static void push_button_event(int sdl_button, int pressed, SDL_JoystickID instance_id, Uint32 timestamp)
{
    SDL_Event event;
    memset(&event, 0, sizeof(event));
    event.type = pressed ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
    event.cbutton.timestamp = timestamp;
    event.cbutton.which = instance_id;
    event.cbutton.button = (Uint8)sdl_button;
    event.cbutton.state = pressed ? 1 : 0;
    ps3_sdl_events_push(&event);
}

void ps3_sdl_events_emit_pad_change(const Ps3SdlPadState* prev,
    const Ps3SdlPadState* next, SDL_JoystickID instance_id, Uint32 timestamp)
{
    if (prev == NULL || next == NULL)
        return;

    for (int axis = 0; axis < SDL_CONTROLLER_AXIS_MAX; ++axis)
    {
        const Sint16 before = ps3_sdl_pad_get_axis(prev, axis);
        const Sint16 after = ps3_sdl_pad_get_axis(next, axis);
        if (before != after)
            push_axis_event(axis, after, instance_id, timestamp);
    }

    const unsigned int changed = prev->buttons ^ next->buttons;
    if (changed == 0)
        return;

    for (size_t i = 0; i < sizeof(kButtonMap) / sizeof(kButtonMap[0]); ++i)
    {
        if (changed & kButtonMap[i].pad_bit)
        {
            const int pressed = (next->buttons & kButtonMap[i].pad_bit) != 0;
            push_button_event(kButtonMap[i].sdl_button, pressed, instance_id, timestamp);
        }
    }
}

void ps3_sdl_keyboard_state_reset(Ps3SdlKeyboardState* state)
{
    if (state == NULL)
        return;
    memset(state, 0, sizeof(*state));
}

static void push_key_event(Uint32 type, SDL_Scancode scancode, Uint16 modifiers, Uint32 timestamp)
{
    SDL_Event event;
    memset(&event, 0, sizeof(event));
    event.type = type;
    event.key.timestamp = timestamp;
    event.key.state = type == SDL_KEYDOWN ? 1 : 0;
    event.key.repeat = 0;
    event.key.keysym.scancode = scancode;
    event.key.keysym.sym = (SDL_Keycode)scancode;
    event.key.keysym.mod = modifiers;
    ps3_sdl_events_push(&event);
}

void ps3_sdl_events_emit_keyboard_change(const Ps3SdlKeyboardState* prev,
    const Ps3SdlKeyboardState* next, Uint32 timestamp)
{
    if (prev == NULL || next == NULL)
        return;

    typedef struct ps3_sdl_modifier_map
    {
        Uint16 flag;
        SDL_Scancode scancode;
    } ps3_sdl_modifier_map;

    static const ps3_sdl_modifier_map kModifiers[] =
    {
        { KMOD_LCTRL,  SDL_SCANCODE_LCTRL },
        { KMOD_RSHIFT, SDL_SCANCODE_RSHIFT },
        { KMOD_LSHIFT, SDL_SCANCODE_LSHIFT },
        { KMOD_RCTRL,  SDL_SCANCODE_RCTRL },
        { KMOD_LALT,   SDL_SCANCODE_LALT },
        { KMOD_RALT,   SDL_SCANCODE_RALT },
        { KMOD_LGUI,   SDL_SCANCODE_LGUI },
        { KMOD_RGUI,   SDL_SCANCODE_RGUI },
    };

    const Uint16 changed_modifiers = (Uint16)(prev->modifiers ^ next->modifiers);
    if (changed_modifiers != 0)
    {
        for (size_t i = 0; i < sizeof(kModifiers) / sizeof(kModifiers[0]); ++i)
        {
            if (changed_modifiers & kModifiers[i].flag)
            {
                const int pressed = (next->modifiers & kModifiers[i].flag) != 0;
                push_key_event(pressed ? SDL_KEYDOWN : SDL_KEYUP, kModifiers[i].scancode,
                    next->modifiers, timestamp);
            }
        }
    }

    for (int code = 0; code < 256; ++code)
    {
        if (prev->keys[code] == next->keys[code])
            continue;
        const int pressed = next->keys[code] != 0;
        push_key_event(pressed ? SDL_KEYDOWN : SDL_KEYUP, (SDL_Scancode)code,
            next->modifiers, timestamp);
    }
}
