/*
 * PS3-STUB: SDL2 event/input backend over PSL1GHT libio pad.
 *
 * SDL_Init() initialises the PS3 pad subsystem when gamecontroller/joystick
 * support is requested; SDL_PumpEvents() scans the pad ports, translates
 * ioPadGetData() changes into SDL_GameController axis/button events and pushes
 * hotplug ADDED/REMOVED events. Joystick indices == PS3 pad ports (0..6), and
 * SDL_NumJoysticks() reports the fixed seven PS3 ports so index-based opens
 * stay stable.
 *
 * SDL_Init() also initialises the PSL1GHT keyboard/mouse subsystems when SDL
 * video/events/gamecontroller is requested; SDL_PumpEvents() reads ioKb raw
 * key snapshots and ioMouse movement/button/wheel deltas and pushes the
 * matching SDL events plus modifier/mouse state.
 *
 * When text input is active (SDL_StartTextInput/StopTextInput), newly pressed
 * ioKb raw keys are converted with ioKbCnvRawCode() into SDL_TEXTINPUT
 * characters. Still PS3-STUB: no sensor/gyro events, no trigger rumble.
 */
#include "sdl_ps3_events.h"
#include "sdl_ps3_internal.h"

#include <SDL.h>

#include <io/kb.h>
#include <io/mouse.h>
#include <io/pad.h>
#include <string.h>

struct _SDL_GameController
{
    int open;
    int port;
    SDL_JoystickID instance_id;
    int sensor_enabled;
};

static int g_pad_initialized = 0;
static SDL_JoystickID g_instance_id[PS3_SDL_PAD_SLOTS];
static SDL_JoystickID g_next_instance_id = 0;
static Ps3SdlPadState g_prev_state[PS3_SDL_PAD_SLOTS];
static Ps3SdlPadState g_cur_state[PS3_SDL_PAD_SLOTS];
static struct _SDL_GameController g_controllers[PS3_SDL_PAD_SLOTS];

static int g_kb_initialized = 0;
static int g_kb_configured[PS3_SDL_PAD_SLOTS];
static Ps3SdlKeyboardState g_kb_prev[PS3_SDL_PAD_SLOTS];
static SDL_Keymod g_mod_state = KMOD_NONE;

static int g_kb_mapping[PS3_SDL_PAD_SLOTS];
static int g_text_input_active = 1;

static int g_mouse_initialized = 0;
static Ps3SdlMouseState g_mouse_prev[PS3_SDL_PAD_SLOTS];
static int g_mouse_x = 0;
static int g_mouse_y = 0;
static unsigned int g_mouse_buttons = 0;
static int g_mouse_relative = 0;
static int g_mouse_cursor_visible = 1;

static unsigned char clamp_byte(unsigned int value)
{
    return (unsigned char)(value > 255u ? 255u : value);
}

static int controller_is_valid(const SDL_GameController* controller)
{
    return controller != NULL && controller->open != 0 &&
           controller->port >= 0 && controller->port < PS3_SDL_PAD_SLOTS;
}

static void scan_pads(int emit_device_events)
{
    if (!g_pad_initialized)
        return;

    // Use the newer padInfo2 port_status table (bit 0 = connected): the old
    // padInfo.status snapshot reported a spurious slot at SDL_Init time and a
    // second real slot on the first pump on hardware.
    padInfo2 info;
    memset(&info, 0, sizeof(info));
    if (ioPadGetInfo2(&info) != 0)
        return;

    const Uint32 now = SDL_GetTicks();

    for (int port = 0; port < PS3_SDL_PAD_SLOTS; ++port)
    {
        const int connected = (info.port_status[port] & 1u) != 0;

        if (connected && g_instance_id[port] == 0)
        {
            g_instance_id[port] = ++g_next_instance_id;
            ps3_sdl_pad_state_reset(&g_prev_state[port]);
            ps3_sdl_pad_state_reset(&g_cur_state[port]);
            ioPadClearBuf((u32)port);

            if (emit_device_events)
            {
                SDL_Event event;
                memset(&event, 0, sizeof(event));
                event.type = SDL_CONTROLLERDEVICEADDED;
                event.cdevice.timestamp = now;
                event.cdevice.which = port;
                ps3_sdl_events_push(&event);
            }
        }
        else if (!connected && g_instance_id[port] != 0)
        {
            Ps3SdlPadState neutral;
            ps3_sdl_pad_state_reset(&neutral);
            ps3_sdl_events_emit_pad_change(&g_prev_state[port], &neutral,
                g_instance_id[port], now);

            if (emit_device_events)
            {
                SDL_Event event;
                memset(&event, 0, sizeof(event));
                event.type = SDL_CONTROLLERDEVICEREMOVED;
                event.cdevice.timestamp = now;
                event.cdevice.which = g_instance_id[port];
                ps3_sdl_events_push(&event);
            }

            g_controllers[port].open = 0;
            g_controllers[port].sensor_enabled = 0;
            g_instance_id[port] = 0;
            ps3_sdl_pad_state_reset(&g_prev_state[port]);
            ps3_sdl_pad_state_reset(&g_cur_state[port]);
            continue;
        }

        if (!connected || g_instance_id[port] == 0 || !emit_device_events)
            continue;

        padData fresh;
        memset(&fresh, 0, sizeof(fresh));
        if (ioPadGetData((u32)port, &fresh) != 0 || fresh.len == 0)
            continue;

        Ps3SdlPadState next;
        ps3_sdl_pad_state_reset(&next);

        unsigned int buttons = 0;
        if (fresh.BTN_LEFT)     buttons |= PS3_SDL_PAD_LEFT;
        if (fresh.BTN_DOWN)     buttons |= PS3_SDL_PAD_DOWN;
        if (fresh.BTN_RIGHT)    buttons |= PS3_SDL_PAD_RIGHT;
        if (fresh.BTN_UP)       buttons |= PS3_SDL_PAD_UP;
        if (fresh.BTN_START)    buttons |= PS3_SDL_PAD_START;
        if (fresh.BTN_R3)       buttons |= PS3_SDL_PAD_R3;
        if (fresh.BTN_L3)       buttons |= PS3_SDL_PAD_L3;
        if (fresh.BTN_SELECT)   buttons |= PS3_SDL_PAD_SELECT;
        if (fresh.BTN_SQUARE)   buttons |= PS3_SDL_PAD_SQUARE;
        if (fresh.BTN_CROSS)    buttons |= PS3_SDL_PAD_CROSS;
        if (fresh.BTN_CIRCLE)   buttons |= PS3_SDL_PAD_CIRCLE;
        if (fresh.BTN_TRIANGLE) buttons |= PS3_SDL_PAD_TRIANGLE;
        if (fresh.BTN_R1)       buttons |= PS3_SDL_PAD_R1;
        if (fresh.BTN_L1)       buttons |= PS3_SDL_PAD_L1;
        if (fresh.BTN_R2)       buttons |= PS3_SDL_PAD_R2;
        if (fresh.BTN_L2)       buttons |= PS3_SDL_PAD_L2;
        next.buttons = buttons;

        next.left_x = clamp_byte(fresh.ANA_L_H);
        next.left_y = clamp_byte(fresh.ANA_L_V);
        next.right_x = clamp_byte(fresh.ANA_R_H);
        next.right_y = clamp_byte(fresh.ANA_R_V);

        unsigned int left_trigger = clamp_byte(fresh.PRE_L2);
        unsigned int right_trigger = clamp_byte(fresh.PRE_R2);
        if (fresh.BTN_L2 && left_trigger == 0)
            left_trigger = 255;
        if (fresh.BTN_R2 && right_trigger == 0)
            right_trigger = 255;
        next.left_trigger = (unsigned char)left_trigger;
        next.right_trigger = (unsigned char)right_trigger;

        ps3_sdl_events_emit_pad_change(&g_prev_state[port], &next,
            g_instance_id[port], now);
        g_prev_state[port] = next;
        g_cur_state[port] = next;
    }
}

static Uint16 kb_modifiers(const KbData* data)
{
    const KbMkey* mkey = &data->mkey;
    Uint16 mod = 0;
    if (mkey->_KbMkeyU._KbMkeyS.l_ctrl)  mod |= KMOD_LCTRL;
    if (mkey->_KbMkeyU._KbMkeyS.r_ctrl)  mod |= KMOD_RCTRL;
    if (mkey->_KbMkeyU._KbMkeyS.l_shift) mod |= KMOD_LSHIFT;
    if (mkey->_KbMkeyU._KbMkeyS.r_shift) mod |= KMOD_RSHIFT;
    if (mkey->_KbMkeyU._KbMkeyS.l_alt)   mod |= KMOD_LALT;
    if (mkey->_KbMkeyU._KbMkeyS.r_alt)   mod |= KMOD_RALT;
    if (mkey->_KbMkeyU._KbMkeyS.l_win)   mod |= KMOD_LGUI;
    if (mkey->_KbMkeyU._KbMkeyS.r_win)   mod |= KMOD_RGUI;
    return mod;
}

static void scan_keyboards(Uint32 now)
{
    if (!g_kb_initialized)
        return;

    KbInfo info;
    memset(&info, 0, sizeof(info));
    if (ioKbGetInfo(&info) != 0)
        return;

    for (int port = 0; port < PS3_SDL_PAD_SLOTS; ++port)
    {
        if (info.status[port] != 0)
        {
            if (!g_kb_configured[port])
            {
                ioKbSetCodeType((u32)port, KB_CODETYPE_RAW);
                ioKbSetReadMode((u32)port, KB_RMODE_INPUTCHAR);
                ioKbClearBuf((u32)port);
                KbConfig config;
                memset(&config, 0, sizeof(config));
                g_kb_mapping[port] = ioKbGetConfiguration((u32)port, &config) == 0
                    ? (int)config.mapping : (int)KB_MAPPING_101;
                ps3_sdl_keyboard_state_reset(&g_kb_prev[port]);
                g_kb_configured[port] = 1;
            }

            KbData data;
            memset(&data, 0, sizeof(data));
            if (ioKbRead((u32)port, &data) != 0)
                continue;

            Ps3SdlKeyboardState next;
            ps3_sdl_keyboard_state_reset(&next);
            int count = data.nb_keycode;
            if (count > MAX_KEYCODES)
                count = MAX_KEYCODES;
            char text[32];
            int text_length = 0;
            for (int i = 0; i < count; ++i)
            {
                if (data.keycode[i] == 0)
                    continue;
                const unsigned int raw = data.keycode[i];
                const unsigned int code = raw & 0x00FFu;
                if (code < 256u)
                {
                    next.keys[code] = 1;
                    if (g_text_input_active && code < sizeof(g_kb_prev[port].keys) &&
                        g_kb_prev[port].keys[code] == 0 && text_length < (int)sizeof(text) - 1)
                    {
                        const u16 converted = ioKbCnvRawCode((KbMapping)g_kb_mapping[port],
                            data.mkey, data.led, (u16)raw);
                        const unsigned int ch = converted & 0xFFu;
                        if (ch >= 0x20u && ch < 0x7Fu)
                            text[text_length++] = (char)ch;
                    }
                }
            }
            text[text_length] = 0;
            next.modifiers = kb_modifiers(&data);
            ps3_sdl_events_emit_keyboard_change(&g_kb_prev[port], &next, now);
            if (text_length > 0)
                ps3_sdl_events_push_text(text, now);
            g_kb_prev[port] = next;
            g_mod_state = (SDL_Keymod)next.modifiers;
        }
        else if (g_kb_configured[port])
        {
            Ps3SdlKeyboardState empty;
            ps3_sdl_keyboard_state_reset(&empty);
            ps3_sdl_events_emit_keyboard_change(&g_kb_prev[port], &empty, now);
            g_kb_prev[port] = empty;
            g_kb_configured[port] = 0;
            g_mod_state = KMOD_NONE;
        }
    }
}

static void scan_mice(Uint32 now)
{
    if (!g_mouse_initialized)
        return;

    mouseInfo info;
    memset(&info, 0, sizeof(info));
    if (ioMouseGetInfo(&info) != 0)
        return;

    for (int port = 0; port < PS3_SDL_PAD_SLOTS; ++port)
    {
        if (info.status[port] == 0)
        {
            if (g_mouse_prev[port].buttons != 0)
            {
                Ps3SdlMouseState next;
                ps3_sdl_mouse_state_reset(&next);
                next.x = g_mouse_x;
                next.y = g_mouse_y;
                ps3_sdl_events_emit_mouse_change(&g_mouse_prev[port], &next, 0, 0, 0, 0,
                    (Uint32)port, now);
                g_mouse_prev[port] = next;
            }
            continue;
        }

        mouseDataList list;
        memset(&list, 0, sizeof(list));
        if (ioMouseGetDataList((u32)port, &list) != 0)
            continue;
        if (list.count > MOUSE_MAX_DATA_LIST)
            continue;

        for (u32 i = 0; i < list.count; ++i)
        {
            const mouseData* data = &list.list[i];
            if (data->update == 0 && data->x_axis == 0 && data->y_axis == 0 &&
                data->wheel == 0 && data->tilt == 0 && data->buttons == 0)
                continue;

            Ps3SdlMouseState next;
            ps3_sdl_mouse_state_reset(&next);
            next.buttons = data->buttons & 0x1Fu;
            next.x = g_mouse_x + data->x_axis;
            next.y = g_mouse_y + data->y_axis;
            ps3_sdl_events_emit_mouse_change(&g_mouse_prev[port], &next,
                data->x_axis, data->y_axis, data->tilt, data->wheel, (Uint32)port, now);
            g_mouse_prev[port] = next;
            g_mouse_x = next.x;
            g_mouse_y = next.y;
            g_mouse_buttons = next.buttons;
        }
    }
}

int SDL_Init(Uint32 flags)
{
    if ((flags & (SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK)) && !g_pad_initialized)
    {
        const s32 result = ioPadInit(7);
        if (result != 0)
        {
            ps3_sdl_set_error("ioPadInit failed on the PS3");
            return -1;
        }

        g_pad_initialized = 1;
        memset(g_instance_id, 0, sizeof(g_instance_id));
        memset(g_controllers, 0, sizeof(g_controllers));
        g_next_instance_id = 0;
        scan_pads(0);
    }

    if ((flags & (SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS)) &&
        !g_kb_initialized)
    {
        if (ioKbInit(MAX_KB_PORT_NUM) == 0)
        {
            g_kb_initialized = 1;
            memset(g_kb_configured, 0, sizeof(g_kb_configured));
            for (int port = 0; port < PS3_SDL_PAD_SLOTS; ++port)
            {
                ps3_sdl_keyboard_state_reset(&g_kb_prev[port]);
                g_kb_mapping[port] = KB_MAPPING_101;
            }
            g_mod_state = KMOD_NONE;
            g_text_input_active = 1;
        }
    }
    if ((flags & (SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS)) &&
        !g_mouse_initialized)
    {
        if (ioMouseInit(PS3_SDL_PAD_SLOTS) == 0)
        {
            g_mouse_initialized = 1;
            for (int port = 0; port < PS3_SDL_PAD_SLOTS; ++port)
                ps3_sdl_mouse_state_reset(&g_mouse_prev[port]);
            g_mouse_x = 0;
            g_mouse_y = 0;
            g_mouse_buttons = 0;
        }
    }

    return 0;
}

void SDL_Quit(void)
{
    if (g_pad_initialized)
    {
        ioPadEnd();
        g_pad_initialized = 0;
    }
    if (g_kb_initialized)
    {
        ioKbEnd();
        g_kb_initialized = 0;
    }
    if (g_mouse_initialized)
    {
        ioMouseEnd();
        g_mouse_initialized = 0;
    }
    memset(g_kb_configured, 0, sizeof(g_kb_configured));
    g_mod_state = KMOD_NONE;
    for (int port = 0; port < PS3_SDL_PAD_SLOTS; ++port)
        ps3_sdl_mouse_state_reset(&g_mouse_prev[port]);
    g_mouse_x = 0;
    g_mouse_y = 0;
    g_mouse_buttons = 0;
    g_mouse_relative = 0;
    g_mouse_cursor_visible = 1;

    memset(g_instance_id, 0, sizeof(g_instance_id));
    memset(g_controllers, 0, sizeof(g_controllers));
    ps3_sdl_events_reset();
}

SDL_bool SDL_QuitRequested(void)
{
    SDL_PumpEvents();
    return ps3_sdl_events_has_type(SDL_QUIT) ? SDL_TRUE : SDL_FALSE;
}

void SDL_PumpEvents(void)
{
    const Uint32 now = SDL_GetTicks();
    scan_pads(1);
    scan_keyboards(now);
    scan_mice(now);
}

SDL_Keymod SDL_GetModState(void)
{
    return g_mod_state;
}

void SDL_StartTextInput(void)
{
    g_text_input_active = 1;
}

void SDL_StopTextInput(void)
{
    g_text_input_active = 0;
}

void SDL_SetTextInputRect(const SDL_Rect* rect)
{
    (void)rect;
}

Uint32 SDL_GetMouseState(int* x, int* y)
{
    if (x) *x = g_mouse_x;
    if (y) *y = g_mouse_y;
    return ps3_sdl_mouse_sdl_mask(g_mouse_buttons);
}

Uint32 SDL_GetGlobalMouseState(int* x, int* y)
{
    return SDL_GetMouseState(x, y);
}

void SDL_WarpMouseInWindow(SDL_Window* window, int x, int y)
{
    (void)window;
    g_mouse_x = x;
    g_mouse_y = y;
}

int SDL_WarpMouseGlobal(int x, int y)
{
    g_mouse_x = x;
    g_mouse_y = y;
    return 0;
}

int SDL_SetRelativeMouseMode(SDL_bool enabled)
{
    g_mouse_relative = enabled != SDL_FALSE;
    return 0;
}

int SDL_CaptureMouse(SDL_bool enabled)
{
    (void)enabled;
    return 0;
}

int SDL_ShowCursor(int toggle)
{
    const int previous = g_mouse_cursor_visible ? 1 : 0;
    if (toggle >= 0)
        g_mouse_cursor_visible = toggle ? 1 : 0;
    return previous;
}

int SDL_PeepEvents(SDL_Event* events, int numevents, int action, Uint32 minType, Uint32 maxType)
{
    return ps3_sdl_events_peep(events, numevents, action, minType, maxType);
}

int SDL_PushEvent(SDL_Event* event)
{
    return ps3_sdl_events_push(event);
}

int SDL_FlushEvent(Uint32 type)
{
    ps3_sdl_events_flush_type(type);
    return 0;
}

void SDL_FlushEvents(Uint32 minType, Uint32 maxType)
{
    ps3_sdl_events_flush_range(minType, maxType);
}

int SDL_NumJoysticks(void)
{
    return g_pad_initialized ? PS3_SDL_PAD_SLOTS : 0;
}

SDL_bool SDL_IsGameController(int joystick_index)
{
    if (!g_pad_initialized || joystick_index < 0 || joystick_index >= PS3_SDL_PAD_SLOTS)
        return SDL_FALSE;
    return g_instance_id[joystick_index] != 0 ? SDL_TRUE : SDL_FALSE;
}

SDL_GameController* SDL_GameControllerOpen(int joystick_index)
{
    if (!SDL_IsGameController(joystick_index))
        return NULL;

    struct _SDL_GameController* controller = &g_controllers[joystick_index];
    controller->open = 1;
    controller->port = joystick_index;
    controller->instance_id = g_instance_id[joystick_index];
    controller->sensor_enabled = 0;
    return controller;
}

void SDL_GameControllerClose(SDL_GameController* gamecontroller)
{
    if (!controller_is_valid(gamecontroller))
        return;

    if (gamecontroller->sensor_enabled)
    {
        ioPadSetSensorMode((u32)gamecontroller->port, PAD_SENSOR_MODE_OFF);
        gamecontroller->sensor_enabled = 0;
    }
    gamecontroller->open = 0;
}

SDL_GameController* SDL_GameControllerFromInstanceID(SDL_JoystickID joyid)
{
    for (int port = 0; port < PS3_SDL_PAD_SLOTS; ++port)
    {
        if (g_controllers[port].open && g_controllers[port].instance_id == joyid)
            return &g_controllers[port];
    }
    return NULL;
}

Sint16 SDL_GameControllerGetAxis(SDL_GameController* gamecontroller, SDL_GameControllerAxis axis)
{
    if (!controller_is_valid(gamecontroller))
        return 0;
    return ps3_sdl_pad_get_axis(&g_cur_state[gamecontroller->port], axis);
}

int SDL_GameControllerRumble(SDL_GameController* gamecontroller, Uint16 low_frequency_rumble,
    Uint16 high_frequency_rumble, Uint32 duration_ms)
{
    (void)duration_ms;
    if (!controller_is_valid(gamecontroller))
        return -1;

    padActParam param;
    memset(&param, 0, sizeof(param));
    param.large_motor = (u8)(low_frequency_rumble >> 8);
    param.small_motor = high_frequency_rumble != 0 ? 1 : 0;
    return ioPadSetActDirect((u32)gamecontroller->port, &param) == 0 ? 0 : -1;
}

int SDL_GameControllerRumbleTriggers(SDL_GameController* gamecontroller, Uint16 left_rumble,
    Uint16 right_rumble, Uint32 duration_ms)
{
    (void)gamecontroller;
    (void)left_rumble;
    (void)right_rumble;
    (void)duration_ms;
    return -1;
}

int SDL_GameControllerSetSensorEnabled(SDL_GameController* gamecontroller, SDL_SensorType type,
    SDL_bool enabled)
{
    if (!controller_is_valid(gamecontroller))
        return -1;
    if (type != SDL_SENSOR_GYRO && type != SDL_SENSOR_ACCEL)
        return -1;

    const s32 result = ioPadSetSensorMode((u32)gamecontroller->port,
        enabled ? PAD_SENSOR_MODE_ON : PAD_SENSOR_MODE_OFF);
    if (result == 0)
        gamecontroller->sensor_enabled = enabled ? 1 : 0;
    return result == 0 ? 0 : -1;
}
