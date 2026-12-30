/*
 * Host self-test for the portable PS3 SDL event queue and pad->controller
 * event mapper (ps3/sdl/src/sdl_ps3_events.c). No PSL1GHT headers needed.
 *
 * Build:
 *   g++ -std=c++17 -O2 -Wall -Wextra -I ps3/sdl/include/SDL2 \
 *       -I ps3/sdl/src tools/sdl-events-selftest.cpp \
 *       ps3/sdl/src/sdl_ps3_events.c -pthread -o /tmp/sdl-events-selftest
 */
#include <SDL.h>
#include "sdl_ps3_events.h"

#include <cstdio>
#include <cstring>

namespace
{
int g_checks = 0;
int g_failures = 0;

void check(bool condition, const char* name)
{
    ++g_checks;
    if (condition)
    {
        std::printf("ok     %s\n", name);
    }
    else
    {
        ++g_failures;
        std::printf("FAILED %s\n", name);
    }
}

SDL_Event make_event(Uint32 type, int marker = 0)
{
    SDL_Event event;
    std::memset(&event, 0, sizeof(event));
    event.type = type;
    event.cbutton.which = marker;
    return event;
}

int peek_count(Uint32 min_type, Uint32 max_type)
{
    return ps3_sdl_events_peep(nullptr, 0, SDL_PEEKEVENT, min_type, max_type);
}

int push_event(Uint32 type, int marker)
{
    SDL_Event event = make_event(type, marker);
    return ps3_sdl_events_push(&event);
}

void test_queue()
{
    ps3_sdl_events_reset();

    check(push_event(0x100, 1) == 1, "push adds an event");
    check(push_event(0x200, 2) == 1, "push adds a second event");
    check(push_event(0x100, 3) == 1, "push adds a third event");
    check(ps3_sdl_events_push(nullptr) == -1, "push rejects null");
    check(peek_count(SDL_USEREVENT, SDL_LASTEVENT) == 0, "range above events is empty");
    check(ps3_sdl_events_has_type(0x100), "has_type finds queued type");
    check(!ps3_sdl_events_has_type(0x999), "has_type misses absent type");
    check(peek_count(0x100, 0x200) == 3, "peep count matches range");

    SDL_Event out[4];
    check(ps3_sdl_events_peep(out, 1, SDL_PEEKEVENT, 0x200, 0x200) == 1,
        "peek filters by type");
    check(out[0].cbutton.which == 2, "peek returns the matching event");
    check(peek_count(0x100, 0x200) == 3, "peek does not remove");

    check(ps3_sdl_events_peep(out, 4, SDL_GETEVENT, 0x100, 0x100) == 2,
        "get returns matching events");
    check(out[0].cbutton.which == 1 && out[1].cbutton.which == 3,
        "get preserves FIFO order");
    check(peek_count(0x100, 0x200) == 1, "get removes only matching events");
    check(ps3_sdl_events_peep(out, 4, SDL_GETEVENT, 0x100, 0x200) == 1 &&
          out[0].cbutton.which == 2, "remaining event is returned");

    ps3_sdl_events_reset();
    for (int i = 0; i < 5; ++i)
        push_event(0x300, i);
    check(ps3_sdl_events_peep(out, 2, SDL_GETEVENT, 0x300, 0x300) == 2 &&
          out[0].cbutton.which == 0 && out[1].cbutton.which == 1,
        "get honours numevents limit");
    check(peek_count(0x300, 0x300) == 3, "get leaves events beyond the limit");
    check(ps3_sdl_events_peep(nullptr, 0, SDL_PEEKEVENT, 0x300, 0x300) == 3,
        "peep count with numevents=0 works");
    check(ps3_sdl_events_peep(out, 0, SDL_GETEVENT, 0x300, 0x300) == 3,
        "get count with numevents=0 works");
    check(peek_count(0x300, 0x300) == 3, "get with numevents=0 removes nothing");

    SDL_Event bulk[2] = { make_event(0x400, 7), make_event(0x500, 8) };
    check(ps3_sdl_events_peep(bulk, 2, SDL_ADDEVENT, 0, SDL_LASTEVENT) == 2,
        "SDL_ADDEVENT appends events");
    check(ps3_sdl_events_peep(nullptr, 1, SDL_ADDEVENT, 0, SDL_LASTEVENT) == -1,
        "SDL_ADDEVENT rejects null events");

    ps3_sdl_events_flush_type(0x400);
    check(peek_count(0x400, 0x400) == 0, "flush_type removes that type");
    check(peek_count(0x300, 0x300) == 3, "flush_type leaves other types");
    ps3_sdl_events_flush_range(0x300, 0x500);
    check(peek_count(0x300, 0x500) == 0, "flush_range removes the range");

    ps3_sdl_events_reset();
    check(ps3_sdl_events_peep(out, 1, 99, 0, SDL_LASTEVENT) == -1,
        "unknown action is rejected");
    check(ps3_sdl_events_peep(out, -1, SDL_PEEKEVENT, 0, SDL_LASTEVENT) == -1,
        "negative numevents is rejected");
}




void test_text_input_event()
{
    ps3_sdl_events_reset();
    ps3_sdl_events_push_text("Az", 777);
    SDL_Event out[4];
    check(ps3_sdl_events_peep(out, 4, SDL_GETEVENT, SDL_TEXTINPUT, SDL_TEXTINPUT) == 1 &&
              std::strcmp(out[0].text.text, "Az") == 0 &&
              out[0].text.timestamp == 777,
        "text input event carries text and timestamp");
    ps3_sdl_events_push_text("", 778);
    check(peek_count(SDL_TEXTINPUT, SDL_TEXTINPUT) == 0, "empty text input is ignored");
}
void test_mouse_mapping()
{
    ps3_sdl_events_reset();
    Ps3SdlMouseState prev;
    Ps3SdlMouseState next;
    ps3_sdl_mouse_state_reset(&prev);
    ps3_sdl_mouse_state_reset(&next);
    check(ps3_sdl_mouse_sdl_mask(0) == 0, "no mouse buttons -> empty SDL mask");
    check(ps3_sdl_mouse_sdl_mask(1) == (1u << (1 - 1)), "PS3 left -> SDL left mask");
    check(ps3_sdl_mouse_sdl_mask(2) == (1u << (3 - 1)), "PS3 right -> SDL right mask");
    check(ps3_sdl_mouse_sdl_mask(4) == (1u << (2 - 1)), "PS3 middle -> SDL middle mask");
    check(ps3_sdl_mouse_sdl_mask(8) == (1u << (4 - 1)), "PS3 X1 -> SDL X1 mask");
    check(ps3_sdl_mouse_sdl_mask(16) == (1u << (5 - 1)), "PS3 X2 -> SDL X2 mask");

    next.x = 10;
    next.y = -5;
    ps3_sdl_events_emit_mouse_change(&prev, &next, 10, -5, 0, 0, 3, 5555);
    check(peek_count(SDL_MOUSEMOTION, SDL_MOUSEMOTION) == 1,
        "mouse motion emits one SDL_MOUSEMOTION");
    SDL_Event out[8];
    int count = ps3_sdl_events_peep(out, 8, SDL_GETEVENT, SDL_MOUSEMOTION, SDL_MOUSEMOTION);
    check(count == 1 && out[0].motion.x == 10 && out[0].motion.y == -5 &&
              out[0].motion.xrel == 10 && out[0].motion.yrel == -5 &&
              out[0].motion.which == 3 && out[0].motion.timestamp == 5555,
        "motion event carries position/delta/which/timestamp");

    prev = next;
    next.buttons = 1u | 4u; // PS3 left + middle
    ps3_sdl_events_emit_mouse_change(&prev, &next, 0, 0, 0, 0, 3, 5556);
    count = ps3_sdl_events_peep(out, 8, SDL_GETEVENT, SDL_MOUSEBUTTONDOWN, SDL_MOUSEBUTTONDOWN);
    check(count == 2, "left+middle presses emit two down events");
    check(count == 2 &&
              ((out[0].button.button == 1 && out[1].button.button == 2) ||
               (out[0].button.button == 2 && out[1].button.button == 1)),
        "PS3 left maps to SDL button 1 and middle to SDL button 2");
    check(count == 2 && out[0].button.state == 1 && out[1].button.state == 1 &&
              out[0].button.x == 10 && out[0].button.y == -5,
        "mouse button down carries state and position");

    Ps3SdlMouseState wheel = next;
    ps3_sdl_events_emit_mouse_change(&next, &wheel, 0, 0, -1, 2, 3, 5557);
    count = ps3_sdl_events_peep(out, 8, SDL_GETEVENT, SDL_MOUSEWHEEL, SDL_MOUSEWHEEL);
    check(count == 1 && out[0].wheel.x == -1 && out[0].wheel.y == 2 &&
              out[0].wheel.preciseX == -1.0f && out[0].wheel.preciseY == 2.0f,
        "wheel event carries tilt/vertical deltas and precise values");

    Ps3SdlMouseState released = wheel;
    released.buttons = 0;
    ps3_sdl_events_emit_mouse_change(&wheel, &released, 0, 0, 0, 0, 3, 5558);
    count = ps3_sdl_events_peep(out, 8, SDL_GETEVENT, SDL_MOUSEBUTTONUP, SDL_MOUSEBUTTONUP);
    check(count == 2, "releasing left+middle emits two up events");
}
void test_keyboard_mapping()
{
    ps3_sdl_events_reset();
    Ps3SdlKeyboardState prev;
    Ps3SdlKeyboardState next;
    ps3_sdl_keyboard_state_reset(&prev);
    ps3_sdl_keyboard_state_reset(&next);

    next.keys[SDL_SCANCODE_A] = 1;
    next.modifiers = KMOD_LSHIFT;
    ps3_sdl_events_emit_keyboard_change(&prev, &next, 4321);
    check(peek_count(SDL_KEYDOWN, SDL_KEYUP) == 2,
        "shift + A press emits shift-down and A-down");
    SDL_Event out[8];
    int count = ps3_sdl_events_peep(out, 8, SDL_GETEVENT, SDL_KEYDOWN, SDL_KEYUP);
    check(count == 2, "keyboard get returns both events");
    check(out[0].type == SDL_KEYDOWN &&
              out[0].key.keysym.scancode == SDL_SCANCODE_LSHIFT &&
              out[0].key.keysym.mod == KMOD_LSHIFT &&
              out[0].key.timestamp == 4321,
        "modifier event carries LSHIFT scancode/mod/timestamp");
    check(out[1].type == SDL_KEYDOWN &&
              out[1].key.keysym.scancode == SDL_SCANCODE_A &&
              out[1].key.keysym.sym == SDL_SCANCODE_A &&
              out[1].key.state == 1,
        "key event carries A scancode and down state");

    ps3_sdl_events_emit_keyboard_change(&next, &next, 4322);
    check(peek_count(SDL_KEYDOWN, SDL_KEYUP) == 0,
        "unchanged keyboard state emits no events");

    Ps3SdlKeyboardState released;
    ps3_sdl_keyboard_state_reset(&released);
    ps3_sdl_events_emit_keyboard_change(&next, &released, 4323);
    check(peek_count(SDL_KEYUP, SDL_KEYUP) == 2,
        "releasing shift + A emits two key-up events");
    count = ps3_sdl_events_peep(out, 8, SDL_GETEVENT, SDL_KEYDOWN, SDL_KEYUP);
    check(count == 2 && out[0].key.keysym.scancode == SDL_SCANCODE_LSHIFT &&
              out[1].key.keysym.scancode == SDL_SCANCODE_A &&
              out[0].key.state == 0 && out[1].key.state == 0,
        "key-up events name the released modifier and key");
}
void test_pad_mapping()
{
    Ps3SdlPadState prev;
    Ps3SdlPadState next;
    ps3_sdl_pad_state_reset(&prev);
    ps3_sdl_pad_state_reset(&next);

    check(ps3_sdl_pad_get_axis(&prev, SDL_CONTROLLER_AXIS_LEFTX) == 0 &&
          ps3_sdl_pad_get_axis(&prev, SDL_CONTROLLER_AXIS_LEFTY) == 0,
        "centred stick maps to 0");
    check(ps3_sdl_pad_get_axis(&prev, SDL_CONTROLLER_AXIS_TRIGGERLEFT) == 0,
        "released trigger maps to 0");

    Ps3SdlPadState edge;
    ps3_sdl_pad_state_reset(&edge);
    edge.left_x = 255;
    edge.left_y = 0;
    edge.right_x = 0;
    edge.right_y = 255;
    edge.left_trigger = 255;
    edge.right_trigger = 0;
    check(ps3_sdl_pad_get_axis(&edge, SDL_CONTROLLER_AXIS_LEFTX) == SDL_JOYSTICK_AXIS_MAX,
        "stick max maps to JOYSTICK_AXIS_MAX");
    check(ps3_sdl_pad_get_axis(&edge, SDL_CONTROLLER_AXIS_LEFTY) == SDL_JOYSTICK_AXIS_MIN,
        "stick min maps to JOYSTICK_AXIS_MIN");
    check(ps3_sdl_pad_get_axis(&edge, SDL_CONTROLLER_AXIS_RIGHTX) == SDL_JOYSTICK_AXIS_MIN,
        "right stick x min maps to JOYSTICK_AXIS_MIN");
    check(ps3_sdl_pad_get_axis(&edge, SDL_CONTROLLER_AXIS_RIGHTY) == SDL_JOYSTICK_AXIS_MAX,
        "right stick y max maps to JOYSTICK_AXIS_MAX");
    check(ps3_sdl_pad_get_axis(&edge, SDL_CONTROLLER_AXIS_TRIGGERLEFT) == SDL_JOYSTICK_AXIS_MAX,
        "full trigger maps to JOYSTICK_AXIS_MAX");

    ps3_sdl_events_reset();
    next = edge;
    next.buttons = PS3_SDL_PAD_CROSS | PS3_SDL_PAD_UP;
    ps3_sdl_events_emit_pad_change(&prev, &next, 7, 1234);

    check(peek_count(SDL_CONTROLLERAXISMOTION, SDL_CONTROLLERAXISMOTION) == 5,
        "five changed axes emit five axis events");
    check(peek_count(SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLERBUTTONDOWN) == 2,
        "two pressed buttons emit two button-down events");
    check(peek_count(SDL_CONTROLLERBUTTONUP, SDL_CONTROLLERBUTTONUP) == 0,
        "no button-up events on press");

    SDL_Event out[16];
    int count = ps3_sdl_events_peep(out, 16, SDL_GETEVENT, SDL_CONTROLLERAXISMOTION,
        SDL_CONTROLLERSENSORUPDATE);
    check(count == 7, "get returns all pad events");
    bool saw_axis = false;
    bool saw_cross = false;
    bool saw_up = false;
    for (int i = 0; i < count; ++i)
    {
        if (out[i].type == SDL_CONTROLLERAXISMOTION)
        {
            saw_axis = true;
            check(out[i].caxis.timestamp == 1234 && out[i].caxis.which == 7,
                "axis event carries timestamp and instance id");
        }
        else if (out[i].type == SDL_CONTROLLERBUTTONDOWN)
        {
            if (out[i].cbutton.button == SDL_CONTROLLER_BUTTON_A) saw_cross = true;
            if (out[i].cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_UP) saw_up = true;
            check(out[i].cbutton.state == 1 && out[i].cbutton.which == 7,
                "button event carries state and instance id");
        }
    }
    check(saw_axis && saw_cross && saw_up, "button mapping Cross->A and Up->DPAD_UP");

    ps3_sdl_events_emit_pad_change(&next, &next, 7, 1235);
    check(peek_count(SDL_CONTROLLERAXISMOTION, SDL_CONTROLLERSENSORUPDATE) == 0,
        "unchanged pad state emits no events");

    Ps3SdlPadState released;
    ps3_sdl_pad_state_reset(&released);
    ps3_sdl_events_emit_pad_change(&next, &released, 7, 1236);
    check(peek_count(SDL_CONTROLLERAXISMOTION, SDL_CONTROLLERAXISMOTION) == 5,
        "releasing sticks/triggers emits five axis events");
    check(peek_count(SDL_CONTROLLERBUTTONUP, SDL_CONTROLLERBUTTONUP) == 2,
        "releasing buttons emits two button-up events");
}
} // namespace

int main()
{
    std::printf("-- SDL event queue / pad mapping self-test --\n");
    test_queue();
    test_pad_mapping();
    test_keyboard_mapping();
    test_mouse_mapping();
    test_text_input_event();
    if (g_failures == 0)
        std::printf("-- all checks passed --\n");
    else
        std::printf("-- FAILED: %d of %d checks --\n", g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
