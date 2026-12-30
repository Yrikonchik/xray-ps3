/*
 * PS3-STUB: minimal SDL2 stand-in for the OpenXRay PS3 port.
 *
 * There is no SDL2 port for the PS3 in ps3dev ($PS3DEV/portlibs is empty), so
 * this header declares only the subset of the SDL2 API that xrCore compiles
 * against. Prototypes, enums and struct layouts are copied from the real SDL2
 * 2.32.74 headers (sdl2-compat-devel) so that a later swap for a real port or
 * for the host build stays source-compatible - do not invent members here.
 *
 * Definitions live in ps3/sdl/src/sdl_ps3_stub.c. Everything that cannot be
 * emulated on the PS3 returns a failure or a documented fixed value; every
 * such place is marked PS3-STUB there.
 */
#ifndef SDL_h_
#define SDL_h_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* --- SDL_stdinc.h: basic types ------------------------------------------ */
typedef uint8_t  Uint8;
typedef int8_t   Sint8;
typedef uint16_t Uint16;
typedef int16_t  Sint16;
typedef uint32_t Uint32;
typedef int32_t  Sint32;
typedef uint64_t Uint64;
typedef int64_t  Sint64;

/* SDL_bool is an enum in real SDL2, not an int. */
typedef enum
{
    SDL_FALSE = 0,
    SDL_TRUE  = 1
} SDL_bool;

#define SDLCALL
#define SDL_OUT_Z_CAP(x)
#define SDL_arraysize(array) (sizeof(array) / sizeof(array[0]))

/* --- SDL_version.h ------------------------------------------------------ */
#define SDL_MAJOR_VERSION 2
#define SDL_MINOR_VERSION 32
#define SDL_PATCHLEVEL    0

#define SDL_VERSIONNUM(X, Y, Z) ((X) * 1000 + (Y) * 100 + (Z))
#define SDL_COMPILEDVERSION \
    SDL_VERSIONNUM(SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_PATCHLEVEL)
#define SDL_VERSION_ATLEAST(X, Y, Z) (SDL_COMPILEDVERSION >= SDL_VERSIONNUM(X, Y, Z))

typedef struct SDL_version
{
    Uint8 major;
    Uint8 minor;
    Uint8 patch;
} SDL_version;

/* --- SDL_stdinc.h ------------------------------------------------------- */
extern void   SDL_free(void* mem);
extern size_t SDL_strlen(const char* str);
extern size_t SDL_strlcpy(SDL_OUT_Z_CAP(maxlen) char* dst, const char* src, size_t maxlen);

/* --- SDL_error.h -------------------------------------------------------- */
extern const char* SDL_GetError(void);

/* --- SDL_filesystem.h --------------------------------------------------- */
/* Both return a malloc'ed string that the caller must SDL_free(). */
extern char* SDL_GetBasePath(void);
extern char* SDL_GetPrefPath(const char* org, const char* app);

/* --- SDL_timer.h -------------------------------------------------------- */
extern Uint32 SDL_GetTicks(void);
extern Uint64 SDL_GetPerformanceCounter(void);
extern Uint64 SDL_GetPerformanceFrequency(void);

/* --- SDL_platform.h ----------------------------------------------------- */
extern const char* SDL_GetPlatform(void);

/* --- SDL_cpuinfo.h ------------------------------------------------------ */
extern SDL_bool SDL_HasRDTSC(void);
extern SDL_bool SDL_HasMMX(void);
extern SDL_bool SDL_Has3DNow(void);
extern SDL_bool SDL_HasSSE(void);
extern SDL_bool SDL_HasSSE2(void);
extern SDL_bool SDL_HasSSE3(void);
extern SDL_bool SDL_HasSSE41(void);
extern SDL_bool SDL_HasSSE42(void);
extern SDL_bool SDL_HasAVX(void);
extern SDL_bool SDL_HasAVX2(void);
extern SDL_bool SDL_HasAVX512F(void);
extern SDL_bool SDL_HasAltiVec(void);
extern SDL_bool SDL_HasNEON(void);
extern SDL_bool SDL_HasARMSIMD(void);
extern SDL_bool SDL_HasLSX(void);
extern SDL_bool SDL_HasLASX(void);

/* --- SDL_clipboard.h ---------------------------------------------------- */
extern int       SDL_SetClipboardText(const char* text);
extern char*     SDL_GetClipboardText(void);
extern SDL_bool  SDL_HasClipboardText(void);

/* --- SDL_video.h: opaque window, only ever passed back to SDL ----------- */
typedef struct SDL_Window SDL_Window;

/* --- SDL_messagebox.h --------------------------------------------------- */
typedef enum
{
    SDL_MESSAGEBOX_ERROR                 = 0x00000010,
    SDL_MESSAGEBOX_WARNING               = 0x00000020,
    SDL_MESSAGEBOX_INFORMATION           = 0x00000040,
    SDL_MESSAGEBOX_BUTTONS_LEFT_TO_RIGHT = 0x00000080,
    SDL_MESSAGEBOX_BUTTONS_RIGHT_TO_LEFT = 0x00000100
} SDL_MessageBoxFlags;

typedef enum
{
    SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT = 0x00000001,
    SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT = 0x00000002
} SDL_MessageBoxButtonFlags;

typedef struct SDL_MessageBoxButtonData
{
    Uint32      flags;    /* SDL_MessageBoxButtonFlags */
    int         buttonid; /* User defined button id (value returned via SDL_ShowMessageBox) */
    const char* text;     /* The UTF-8 button text */
} SDL_MessageBoxButtonData;

typedef struct SDL_MessageBoxColor
{
    Uint8 r, g, b;
} SDL_MessageBoxColor;

typedef enum
{
    SDL_MESSAGEBOX_COLOR_BACKGROUND,
    SDL_MESSAGEBOX_COLOR_TEXT,
    SDL_MESSAGEBOX_COLOR_BUTTON_BORDER,
    SDL_MESSAGEBOX_COLOR_BUTTON_BACKGROUND,
    SDL_MESSAGEBOX_COLOR_BUTTON_SELECTED,
    SDL_MESSAGEBOX_COLOR_MAX
} SDL_MessageBoxColorType;

typedef struct SDL_MessageBoxColorScheme
{
    SDL_MessageBoxColor colors[SDL_MESSAGEBOX_COLOR_MAX];
} SDL_MessageBoxColorScheme;

typedef struct SDL_MessageBoxData
{
    Uint32                            flags;       /* SDL_MessageBoxFlags */
    SDL_Window*                       window;      /* Parent window, can be NULL */
    const char*                       title;       /* UTF-8 title */
    const char*                       message;     /* UTF-8 message text */

    int                               numbuttons;
    const SDL_MessageBoxButtonData*   buttons;

    const SDL_MessageBoxColorScheme*  colorScheme; /* SDL_MessageBoxColorScheme, can be NULL */
} SDL_MessageBoxData;

extern int SDL_ShowSimpleMessageBox(Uint32 flags, const char* title, const char* message, SDL_Window* window);
extern int SDL_ShowMessageBox(const SDL_MessageBoxData* messageboxdata, int* buttonid);

/* --- SDL_assert.h ------------------------------------------------------- */
typedef enum
{
    SDL_ASSERTION_RETRY,         /* Retry the assert immediately. */
    SDL_ASSERTION_BREAK,         /* Make the debugger trigger a breakpoint. */
    SDL_ASSERTION_ABORT,         /* Terminate the program. */
    SDL_ASSERTION_IGNORE,        /* Ignore the assert. */
    SDL_ASSERTION_ALWAYS_IGNORE  /* Ignore the assert from now on. */
} SDL_AssertState;

typedef struct SDL_AssertData
{
    int                            always_ignore;
    unsigned int                   trigger_count;
    const char*                    condition;
    const char*                    filename;
    int                            linenum;
    const char*                    function;
    const struct SDL_AssertData*   next;
} SDL_AssertData;

typedef SDL_AssertState (SDLCALL * SDL_AssertionHandler)(
    const SDL_AssertData* data, void* userdata);

extern void SDL_SetAssertionHandler(SDL_AssertionHandler handler, void* userdata);

/* --- SDL_log.h ---------------------------------------------------------- */
typedef enum SDL_LogCategory
{
    SDL_LOG_CATEGORY_APPLICATION,
    SDL_LOG_CATEGORY_ERROR,
    SDL_LOG_CATEGORY_ASSERT,
    SDL_LOG_CATEGORY_SYSTEM,
    SDL_LOG_CATEGORY_AUDIO,
    SDL_LOG_CATEGORY_VIDEO,
    SDL_LOG_CATEGORY_RENDER,
    SDL_LOG_CATEGORY_INPUT,
    SDL_LOG_CATEGORY_TEST,

    /* Reserved for future SDL library use */
    SDL_LOG_CATEGORY_RESERVED1,
    SDL_LOG_CATEGORY_RESERVED2,
    SDL_LOG_CATEGORY_RESERVED3,
    SDL_LOG_CATEGORY_RESERVED4,
    SDL_LOG_CATEGORY_RESERVED5,
    SDL_LOG_CATEGORY_RESERVED6,
    SDL_LOG_CATEGORY_RESERVED7,
    SDL_LOG_CATEGORY_RESERVED8,
    SDL_LOG_CATEGORY_RESERVED9,
    SDL_LOG_CATEGORY_RESERVED10,

    SDL_LOG_CATEGORY_CUSTOM
} SDL_LogCategory;

typedef enum SDL_LogPriority
{
    SDL_LOG_PRIORITY_VERBOSE = 1,
    SDL_LOG_PRIORITY_DEBUG,
    SDL_LOG_PRIORITY_INFO,
    SDL_LOG_PRIORITY_WARN,
    SDL_LOG_PRIORITY_ERROR,
    SDL_LOG_PRIORITY_CRITICAL,
    SDL_NUM_LOG_PRIORITIES
} SDL_LogPriority;

typedef void (SDLCALL * SDL_LogOutputFunction)(void* userdata, int category,
                                               SDL_LogPriority priority, const char* message);

extern void SDL_LogSetOutputFunction(SDL_LogOutputFunction callback, void* userdata);
extern void SDL_LogGetOutputFunction(SDL_LogOutputFunction* callback, void** userdata);


/* --- SDL2 types, enums and prototypes needed by xrEngine ----------------- */
/* Values/layouts match SDL2 2.32 headers; only the subset used by xrEngine
 * is provided. The xrCore subset is implemented in ps3/sdl/src/sdl_ps3_stub.c;
 * the rest are PS3-STUB no-op/failure implementations until a real SDL backend. */

#define SDL_PRESSED 1
#define SDL_RELEASED 0
#define SDL_DISABLE 0
#define SDL_ENABLE 1
#define SDL_INIT_TIMER 0x00000001u
#define SDL_INIT_AUDIO 0x00000010u
#define SDL_INIT_VIDEO 0x00000020u
#define SDL_INIT_JOYSTICK 0x00000200u
#define SDL_INIT_GAMECONTROLLER 0x00002000u
#define SDL_INIT_EVENTS 0x00004000u

#define SDL_VERSION(X) do { (X)->major = SDL_MAJOR_VERSION; (X)->minor = SDL_MINOR_VERSION; (X)->patch = SDL_PATCHLEVEL; } while (0)

typedef Sint32 SDL_Keycode;
typedef Sint32 SDL_JoystickID;
typedef Sint32 SDL_SensorID;

typedef enum SDL_Keymod
{
    KMOD_NONE = 0x0000, KMOD_LSHIFT = 0x0001, KMOD_RSHIFT = 0x0002,
    KMOD_LCTRL = 0x0040, KMOD_RCTRL = 0x0080, KMOD_LALT = 0x0100,
    KMOD_RALT = 0x0200, KMOD_LGUI = 0x0400, KMOD_RGUI = 0x0800,
    KMOD_NUM = 0x1000, KMOD_CAPS = 0x2000, KMOD_MODE = 0x4000,
    KMOD_SCROLL = 0x8000,
    KMOD_CTRL = KMOD_LCTRL | KMOD_RCTRL,
    KMOD_SHIFT = KMOD_LSHIFT | KMOD_RSHIFT,
    KMOD_ALT = KMOD_LALT | KMOD_RALT,
    KMOD_GUI = KMOD_LGUI | KMOD_RGUI,
    KMOD_RESERVED = KMOD_SCROLL
} SDL_Keymod;

typedef enum SDL_Scancode
{
    SDL_SCANCODE_UNKNOWN = 0,
    SDL_SCANCODE_A = 4,
    SDL_SCANCODE_B = 5,
    SDL_SCANCODE_C = 6,
    SDL_SCANCODE_D = 7,
    SDL_SCANCODE_E = 8,
    SDL_SCANCODE_F = 9,
    SDL_SCANCODE_G = 10,
    SDL_SCANCODE_H = 11,
    SDL_SCANCODE_I = 12,
    SDL_SCANCODE_J = 13,
    SDL_SCANCODE_K = 14,
    SDL_SCANCODE_L = 15,
    SDL_SCANCODE_M = 16,
    SDL_SCANCODE_N = 17,
    SDL_SCANCODE_O = 18,
    SDL_SCANCODE_P = 19,
    SDL_SCANCODE_Q = 20,
    SDL_SCANCODE_R = 21,
    SDL_SCANCODE_S = 22,
    SDL_SCANCODE_T = 23,
    SDL_SCANCODE_U = 24,
    SDL_SCANCODE_V = 25,
    SDL_SCANCODE_W = 26,
    SDL_SCANCODE_X = 27,
    SDL_SCANCODE_Y = 28,
    SDL_SCANCODE_Z = 29,
    SDL_SCANCODE_1 = 30,
    SDL_SCANCODE_2 = 31,
    SDL_SCANCODE_3 = 32,
    SDL_SCANCODE_4 = 33,
    SDL_SCANCODE_5 = 34,
    SDL_SCANCODE_6 = 35,
    SDL_SCANCODE_7 = 36,
    SDL_SCANCODE_8 = 37,
    SDL_SCANCODE_9 = 38,
    SDL_SCANCODE_0 = 39,
    SDL_SCANCODE_RETURN = 40,
    SDL_SCANCODE_ESCAPE = 41,
    SDL_SCANCODE_BACKSPACE = 42,
    SDL_SCANCODE_TAB = 43,
    SDL_SCANCODE_SPACE = 44,
    SDL_SCANCODE_MINUS = 45,
    SDL_SCANCODE_EQUALS = 46,
    SDL_SCANCODE_LEFTBRACKET = 47,
    SDL_SCANCODE_RIGHTBRACKET = 48,
    SDL_SCANCODE_BACKSLASH = 49,
    SDL_SCANCODE_NONUSHASH = 50,
    SDL_SCANCODE_SEMICOLON = 51,
    SDL_SCANCODE_APOSTROPHE = 52,
    SDL_SCANCODE_GRAVE = 53,
    SDL_SCANCODE_COMMA = 54,
    SDL_SCANCODE_PERIOD = 55,
    SDL_SCANCODE_SLASH = 56,
    SDL_SCANCODE_CAPSLOCK = 57,
    SDL_SCANCODE_F1 = 58,
    SDL_SCANCODE_F2 = 59,
    SDL_SCANCODE_F3 = 60,
    SDL_SCANCODE_F4 = 61,
    SDL_SCANCODE_F5 = 62,
    SDL_SCANCODE_F6 = 63,
    SDL_SCANCODE_F7 = 64,
    SDL_SCANCODE_F8 = 65,
    SDL_SCANCODE_F9 = 66,
    SDL_SCANCODE_F10 = 67,
    SDL_SCANCODE_F11 = 68,
    SDL_SCANCODE_F12 = 69,
    SDL_SCANCODE_PRINTSCREEN = 70,
    SDL_SCANCODE_SCROLLLOCK = 71,
    SDL_SCANCODE_PAUSE = 72,
    SDL_SCANCODE_INSERT = 73,
    SDL_SCANCODE_HOME = 74,
    SDL_SCANCODE_PAGEUP = 75,
    SDL_SCANCODE_DELETE = 76,
    SDL_SCANCODE_END = 77,
    SDL_SCANCODE_PAGEDOWN = 78,
    SDL_SCANCODE_RIGHT = 79,
    SDL_SCANCODE_LEFT = 80,
    SDL_SCANCODE_DOWN = 81,
    SDL_SCANCODE_UP = 82,
    SDL_SCANCODE_NUMLOCKCLEAR = 83,
    SDL_SCANCODE_KP_DIVIDE = 84,
    SDL_SCANCODE_KP_MULTIPLY = 85,
    SDL_SCANCODE_KP_MINUS = 86,
    SDL_SCANCODE_KP_PLUS = 87,
    SDL_SCANCODE_KP_ENTER = 88,
    SDL_SCANCODE_KP_1 = 89,
    SDL_SCANCODE_KP_2 = 90,
    SDL_SCANCODE_KP_3 = 91,
    SDL_SCANCODE_KP_4 = 92,
    SDL_SCANCODE_KP_5 = 93,
    SDL_SCANCODE_KP_6 = 94,
    SDL_SCANCODE_KP_7 = 95,
    SDL_SCANCODE_KP_8 = 96,
    SDL_SCANCODE_KP_9 = 97,
    SDL_SCANCODE_KP_0 = 98,
    SDL_SCANCODE_KP_PERIOD = 99,
    SDL_SCANCODE_NONUSBACKSLASH = 100,
    SDL_SCANCODE_APPLICATION = 101,
    SDL_SCANCODE_POWER = 102,
    SDL_SCANCODE_KP_EQUALS = 103,
    SDL_SCANCODE_F13 = 104,
    SDL_SCANCODE_F14 = 105,
    SDL_SCANCODE_F15 = 106,
    SDL_SCANCODE_F16 = 107,
    SDL_SCANCODE_F17 = 108,
    SDL_SCANCODE_F18 = 109,
    SDL_SCANCODE_F19 = 110,
    SDL_SCANCODE_F20 = 111,
    SDL_SCANCODE_F21 = 112,
    SDL_SCANCODE_F22 = 113,
    SDL_SCANCODE_F23 = 114,
    SDL_SCANCODE_F24 = 115,
    SDL_SCANCODE_EXECUTE = 116,
    SDL_SCANCODE_HELP = 117,
    SDL_SCANCODE_MENU = 118,
    SDL_SCANCODE_SELECT = 119,
    SDL_SCANCODE_STOP = 120,
    SDL_SCANCODE_AGAIN = 121,
    SDL_SCANCODE_UNDO = 122,
    SDL_SCANCODE_CUT = 123,
    SDL_SCANCODE_COPY = 124,
    SDL_SCANCODE_PASTE = 125,
    SDL_SCANCODE_FIND = 126,
    SDL_SCANCODE_MUTE = 127,
    SDL_SCANCODE_VOLUMEUP = 128,
    SDL_SCANCODE_VOLUMEDOWN = 129,
    SDL_SCANCODE_KP_COMMA = 133,
    SDL_SCANCODE_KP_EQUALSAS400 = 134,
    SDL_SCANCODE_INTERNATIONAL1 = 135,
    SDL_SCANCODE_INTERNATIONAL2 = 136,
    SDL_SCANCODE_INTERNATIONAL3 = 137,
    SDL_SCANCODE_INTERNATIONAL4 = 138,
    SDL_SCANCODE_INTERNATIONAL5 = 139,
    SDL_SCANCODE_INTERNATIONAL6 = 140,
    SDL_SCANCODE_INTERNATIONAL7 = 141,
    SDL_SCANCODE_INTERNATIONAL8 = 142,
    SDL_SCANCODE_INTERNATIONAL9 = 143,
    SDL_SCANCODE_LANG1 = 144,
    SDL_SCANCODE_LANG2 = 145,
    SDL_SCANCODE_LANG3 = 146,
    SDL_SCANCODE_LANG4 = 147,
    SDL_SCANCODE_LANG5 = 148,
    SDL_SCANCODE_LANG6 = 149,
    SDL_SCANCODE_LANG7 = 150,
    SDL_SCANCODE_LANG8 = 151,
    SDL_SCANCODE_LANG9 = 152,
    SDL_SCANCODE_ALTERASE = 153,
    SDL_SCANCODE_SYSREQ = 154,
    SDL_SCANCODE_CANCEL = 155,
    SDL_SCANCODE_CLEAR = 156,
    SDL_SCANCODE_PRIOR = 157,
    SDL_SCANCODE_RETURN2 = 158,
    SDL_SCANCODE_SEPARATOR = 159,
    SDL_SCANCODE_OUT = 160,
    SDL_SCANCODE_OPER = 161,
    SDL_SCANCODE_CLEARAGAIN = 162,
    SDL_SCANCODE_CRSEL = 163,
    SDL_SCANCODE_EXSEL = 164,
    SDL_SCANCODE_KP_00 = 176,
    SDL_SCANCODE_KP_000 = 177,
    SDL_SCANCODE_THOUSANDSSEPARATOR = 178,
    SDL_SCANCODE_DECIMALSEPARATOR = 179,
    SDL_SCANCODE_CURRENCYUNIT = 180,
    SDL_SCANCODE_CURRENCYSUBUNIT = 181,
    SDL_SCANCODE_KP_LEFTPAREN = 182,
    SDL_SCANCODE_KP_RIGHTPAREN = 183,
    SDL_SCANCODE_KP_LEFTBRACE = 184,
    SDL_SCANCODE_KP_RIGHTBRACE = 185,
    SDL_SCANCODE_KP_TAB = 186,
    SDL_SCANCODE_KP_BACKSPACE = 187,
    SDL_SCANCODE_KP_A = 188,
    SDL_SCANCODE_KP_B = 189,
    SDL_SCANCODE_KP_C = 190,
    SDL_SCANCODE_KP_D = 191,
    SDL_SCANCODE_KP_E = 192,
    SDL_SCANCODE_KP_F = 193,
    SDL_SCANCODE_KP_XOR = 194,
    SDL_SCANCODE_KP_POWER = 195,
    SDL_SCANCODE_KP_PERCENT = 196,
    SDL_SCANCODE_KP_LESS = 197,
    SDL_SCANCODE_KP_GREATER = 198,
    SDL_SCANCODE_KP_AMPERSAND = 199,
    SDL_SCANCODE_KP_DBLAMPERSAND = 200,
    SDL_SCANCODE_KP_VERTICALBAR = 201,
    SDL_SCANCODE_KP_DBLVERTICALBAR = 202,
    SDL_SCANCODE_KP_COLON = 203,
    SDL_SCANCODE_KP_HASH = 204,
    SDL_SCANCODE_KP_SPACE = 205,
    SDL_SCANCODE_KP_AT = 206,
    SDL_SCANCODE_KP_EXCLAM = 207,
    SDL_SCANCODE_KP_MEMSTORE = 208,
    SDL_SCANCODE_KP_MEMRECALL = 209,
    SDL_SCANCODE_KP_MEMCLEAR = 210,
    SDL_SCANCODE_KP_MEMADD = 211,
    SDL_SCANCODE_KP_MEMSUBTRACT = 212,
    SDL_SCANCODE_KP_MEMMULTIPLY = 213,
    SDL_SCANCODE_KP_MEMDIVIDE = 214,
    SDL_SCANCODE_KP_PLUSMINUS = 215,
    SDL_SCANCODE_KP_CLEAR = 216,
    SDL_SCANCODE_KP_CLEARENTRY = 217,
    SDL_SCANCODE_KP_BINARY = 218,
    SDL_SCANCODE_KP_OCTAL = 219,
    SDL_SCANCODE_KP_DECIMAL = 220,
    SDL_SCANCODE_KP_HEXADECIMAL = 221,
    SDL_SCANCODE_LCTRL = 224,
    SDL_SCANCODE_LSHIFT = 225,
    SDL_SCANCODE_LALT = 226,
    SDL_SCANCODE_LGUI = 227,
    SDL_SCANCODE_RCTRL = 228,
    SDL_SCANCODE_RSHIFT = 229,
    SDL_SCANCODE_RALT = 230,
    SDL_SCANCODE_RGUI = 231,
    SDL_SCANCODE_MODE = 257,
    SDL_SCANCODE_AUDIONEXT = 258,
    SDL_SCANCODE_AUDIOPREV = 259,
    SDL_SCANCODE_AUDIOSTOP = 260,
    SDL_SCANCODE_AUDIOPLAY = 261,
    SDL_SCANCODE_AUDIOMUTE = 262,
    SDL_SCANCODE_MEDIASELECT = 263,
    SDL_SCANCODE_WWW = 264,
    SDL_SCANCODE_MAIL = 265,
    SDL_SCANCODE_CALCULATOR = 266,
    SDL_SCANCODE_COMPUTER = 267,
    SDL_SCANCODE_AC_SEARCH = 268,
    SDL_SCANCODE_AC_HOME = 269,
    SDL_SCANCODE_AC_BACK = 270,
    SDL_SCANCODE_AC_FORWARD = 271,
    SDL_SCANCODE_AC_STOP = 272,
    SDL_SCANCODE_AC_REFRESH = 273,
    SDL_SCANCODE_AC_BOOKMARKS = 274,
    SDL_SCANCODE_BRIGHTNESSDOWN = 275,
    SDL_SCANCODE_BRIGHTNESSUP = 276,
    SDL_SCANCODE_DISPLAYSWITCH = 277,
    SDL_SCANCODE_KBDILLUMTOGGLE = 278,
    SDL_SCANCODE_KBDILLUMDOWN = 279,
    SDL_SCANCODE_KBDILLUMUP = 280,
    SDL_SCANCODE_EJECT = 281,
    SDL_SCANCODE_SLEEP = 282,
    SDL_SCANCODE_APP1 = 283,
    SDL_SCANCODE_APP2 = 284,
    SDL_SCANCODE_AUDIOREWIND = 285,
    SDL_SCANCODE_AUDIOFASTFORWARD = 286,
    SDL_SCANCODE_SOFTLEFT = 287,
    SDL_SCANCODE_SOFTRIGHT = 288,
    SDL_SCANCODE_CALL = 289,
    SDL_SCANCODE_ENDCALL = 290,
    SDL_NUM_SCANCODES = 512
} SDL_Scancode;

typedef struct SDL_Keysym
{
    SDL_Scancode scancode;
    SDL_Keycode sym;
    Uint16 mod;
    Uint32 unused;
} SDL_Keysym;

typedef struct SDL_Rect { int x, y, w, h; } SDL_Rect;
typedef struct SDL_Point { int x, y; } SDL_Point;
typedef struct SDL_Color { Uint8 r, g, b, a; } SDL_Color;

typedef enum SDL_SystemCursor
{
    SDL_SYSTEM_CURSOR_ARROW, SDL_SYSTEM_CURSOR_IBEAM, SDL_SYSTEM_CURSOR_WAIT,
    SDL_SYSTEM_CURSOR_CROSSHAIR, SDL_SYSTEM_CURSOR_WAITARROW,
    SDL_SYSTEM_CURSOR_SIZENWSE, SDL_SYSTEM_CURSOR_SIZENESW,
    SDL_SYSTEM_CURSOR_SIZEWE, SDL_SYSTEM_CURSOR_SIZENS,
    SDL_SYSTEM_CURSOR_SIZEALL, SDL_SYSTEM_CURSOR_NO,
    SDL_SYSTEM_CURSOR_HAND, SDL_NUM_SYSTEM_CURSORS
} SDL_SystemCursor;
typedef struct SDL_Cursor SDL_Cursor;

typedef struct SDL_DisplayMode
{
    Uint32 format;
    int w, h;
    int refresh_rate;
    void* driverdata;
} SDL_DisplayMode;

typedef enum SDL_WindowFlags
{
    SDL_WINDOW_FULLSCREEN = 0x00000001,
    SDL_WINDOW_OPENGL = 0x00000002,
    SDL_WINDOW_SHOWN = 0x00000004,
    SDL_WINDOW_HIDDEN = 0x00000008,
    SDL_WINDOW_BORDERLESS = 0x00000010,
    SDL_WINDOW_RESIZABLE = 0x00000020,
    SDL_WINDOW_MINIMIZED = 0x00000040,
    SDL_WINDOW_MAXIMIZED = 0x00000080,
    SDL_WINDOW_MOUSE_GRABBED = 0x00000100,
    SDL_WINDOW_INPUT_FOCUS = 0x00000200,
    SDL_WINDOW_MOUSE_FOCUS = 0x00000400,
    SDL_WINDOW_FOREIGN = 0x00000800,
    SDL_WINDOW_FULLSCREEN_DESKTOP = (SDL_WINDOW_FULLSCREEN | 0x00001000),
    SDL_WINDOW_ALLOW_HIGHDPI = 0x00002000,
    SDL_WINDOW_MOUSE_CAPTURE = 0x00004000,
    SDL_WINDOW_ALWAYS_ON_TOP = 0x00008000,
    SDL_WINDOW_SKIP_TASKBAR = 0x00010000,
    SDL_WINDOW_UTILITY = 0x00020000,
    SDL_WINDOW_TOOLTIP = 0x00040000,
    SDL_WINDOW_POPUP_MENU = 0x00080000,
    SDL_WINDOW_KEYBOARD_GRABBED = 0x00100000,
    SDL_WINDOW_VULKAN = 0x10000000,
    SDL_WINDOW_METAL = 0x20000000,
    SDL_WINDOW_INPUT_GRABBED = SDL_WINDOW_MOUSE_GRABBED
} SDL_WindowFlags;

#define SDL_WINDOWPOS_UNDEFINED_MASK 0x1FFF0000u
#define SDL_WINDOWPOS_CENTERED_MASK 0x2FFF0000u
#define SDL_WINDOWPOS_CENTERED_DISPLAY(X) (SDL_WINDOWPOS_CENTERED_MASK | (X))
#define SDL_WINDOWPOS_CENTERED SDL_WINDOWPOS_CENTERED_DISPLAY(0)

typedef enum SDL_WindowEventID
{
    SDL_WINDOWEVENT_NONE, SDL_WINDOWEVENT_SHOWN, SDL_WINDOWEVENT_HIDDEN,
    SDL_WINDOWEVENT_EXPOSED, SDL_WINDOWEVENT_MOVED, SDL_WINDOWEVENT_RESIZED,
    SDL_WINDOWEVENT_SIZE_CHANGED, SDL_WINDOWEVENT_MINIMIZED,
    SDL_WINDOWEVENT_MAXIMIZED, SDL_WINDOWEVENT_RESTORED,
    SDL_WINDOWEVENT_ENTER, SDL_WINDOWEVENT_LEAVE,
    SDL_WINDOWEVENT_FOCUS_GAINED, SDL_WINDOWEVENT_FOCUS_LOST,
    SDL_WINDOWEVENT_CLOSE, SDL_WINDOWEVENT_TAKE_FOCUS,
    SDL_WINDOWEVENT_HIT_TEST, SDL_WINDOWEVENT_ICCPROF_CHANGED,
    SDL_WINDOWEVENT_DISPLAY_CHANGED
} SDL_WindowEventID;

typedef enum SDL_DisplayEventID
{
    SDL_DISPLAYEVENT_NONE, SDL_DISPLAYEVENT_ORIENTATION,
    SDL_DISPLAYEVENT_CONNECTED, SDL_DISPLAYEVENT_DISCONNECTED,
    SDL_DISPLAYEVENT_MOVED
} SDL_DisplayEventID;

typedef enum SDL_HitTestResult
{
    SDL_HITTEST_NORMAL, SDL_HITTEST_DRAGGABLE,
    SDL_HITTEST_RESIZE_TOPLEFT, SDL_HITTEST_RESIZE_TOP,
    SDL_HITTEST_RESIZE_TOPRIGHT, SDL_HITTEST_RESIZE_RIGHT,
    SDL_HITTEST_RESIZE_BOTTOMRIGHT, SDL_HITTEST_RESIZE_BOTTOM,
    SDL_HITTEST_RESIZE_BOTTOMLEFT, SDL_HITTEST_RESIZE_LEFT
} SDL_HitTestResult;

typedef SDL_HitTestResult (SDLCALL * SDL_HitTest)(SDL_Window* win,
    const SDL_Point* area, void* data);

typedef enum SDL_GameControllerAxis
{
    SDL_CONTROLLER_AXIS_INVALID = -1,
    SDL_CONTROLLER_AXIS_LEFTX,
    SDL_CONTROLLER_AXIS_LEFTY,
    SDL_CONTROLLER_AXIS_RIGHTX,
    SDL_CONTROLLER_AXIS_RIGHTY,
    SDL_CONTROLLER_AXIS_TRIGGERLEFT,
    SDL_CONTROLLER_AXIS_TRIGGERRIGHT,
    SDL_CONTROLLER_AXIS_MAX
} SDL_GameControllerAxis;

typedef enum SDL_GameControllerButton
{
    SDL_CONTROLLER_BUTTON_INVALID = -1,
    SDL_CONTROLLER_BUTTON_A,
    SDL_CONTROLLER_BUTTON_B,
    SDL_CONTROLLER_BUTTON_X,
    SDL_CONTROLLER_BUTTON_Y,
    SDL_CONTROLLER_BUTTON_BACK,
    SDL_CONTROLLER_BUTTON_GUIDE,
    SDL_CONTROLLER_BUTTON_START,
    SDL_CONTROLLER_BUTTON_LEFTSTICK,
    SDL_CONTROLLER_BUTTON_RIGHTSTICK,
    SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
    SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,
    SDL_CONTROLLER_BUTTON_DPAD_UP,
    SDL_CONTROLLER_BUTTON_DPAD_DOWN,
    SDL_CONTROLLER_BUTTON_DPAD_LEFT,
    SDL_CONTROLLER_BUTTON_DPAD_RIGHT,
    SDL_CONTROLLER_BUTTON_MISC1,
    SDL_CONTROLLER_BUTTON_PADDLE1,
    SDL_CONTROLLER_BUTTON_PADDLE2,
    SDL_CONTROLLER_BUTTON_PADDLE3,
    SDL_CONTROLLER_BUTTON_PADDLE4,
    SDL_CONTROLLER_BUTTON_TOUCHPAD,
    SDL_CONTROLLER_BUTTON_MAX
} SDL_GameControllerButton;

typedef struct _SDL_GameController SDL_GameController;

typedef enum SDL_SensorType
{
    SDL_SENSOR_INVALID = -1,
    SDL_SENSOR_UNKNOWN,
    SDL_SENSOR_ACCEL,
    SDL_SENSOR_GYRO,
    SDL_SENSOR_ACCEL_L,
    SDL_SENSOR_GYRO_L,
    SDL_SENSOR_ACCEL_R,
    SDL_SENSOR_GYRO_R
} SDL_SensorType;

typedef struct SDL_PixelFormat SDL_PixelFormat;
typedef struct SDL_Surface
{
    Uint32 flags;
    SDL_PixelFormat* format;
    int w, h;
    int pitch;
    void* pixels;
    void* userdata;
    int locked;
    void* list_blitmap;
    SDL_Rect clip_rect;
    void* map;
    int refcount;
} SDL_Surface;

typedef struct SDL_Overlay
{
    Uint32 format;
    int w, h;
    int planes;
    Uint16* pitches;
    Uint8** pixels;
    void* hwdata;
    Uint32 hw_overlay;
    void* hw_func;
} SDL_Overlay;

#define SDL_SWSURFACE 0
#define SDL_MUSTLOCK(S) (((S)->flags & 0x00000002) != 0)
#define SDL_YV12_OVERLAY 0x32315659u
#define SDL_IYUV_OVERLAY 0x56555949u
#define SDL_YUY2_OVERLAY 0x32595559u
#define SDL_UYVY_OVERLAY 0x59555955u
#define SDL_YVYU_OVERLAY 0x55595659u

typedef enum SDL_SYSWM_TYPE
{
    SDL_SYSWM_UNKNOWN, SDL_SYSWM_WINDOWS, SDL_SYSWM_X11, SDL_SYSWM_DIRECTFB,
    SDL_SYSWM_COCOA, SDL_SYSWM_UIKIT, SDL_SYSWM_WAYLAND, SDL_SYSWM_MIR,
    SDL_SYSWM_WINRT, SDL_SYSWM_ANDROID, SDL_SYSWM_VIVANTE, SDL_SYSWM_OS2,
    SDL_SYSWM_HAIKU, SDL_SYSWM_KMSDRM, SDL_SYSWM_RISCOS
} SDL_SYSWM_TYPE;

typedef struct SDL_SysWMinfo
{
    SDL_version version;
    SDL_SYSWM_TYPE subsystem;
    union
    {
        struct { void* window; void* hdc; void* hinstance; } win;
        struct { void* window; } cocoa;
        struct { void* display; void* window; void* wmwindow; } x11;
    } info;
} SDL_SysWMinfo;

typedef enum SDL_EventType
{
    SDL_FIRSTEVENT = 0,
    SDL_QUIT = 0x100,
    SDL_DISPLAYEVENT = 0x150,
    SDL_WINDOWEVENT = 0x200,
    SDL_SYSWMEVENT,
    SDL_KEYDOWN = 0x300,
    SDL_KEYUP,
    SDL_TEXTEDITING,
    SDL_TEXTINPUT,
    SDL_KEYMAPCHANGED,
    SDL_TEXTEDITING_EXT,
    SDL_MOUSEMOTION = 0x400,
    SDL_MOUSEBUTTONDOWN,
    SDL_MOUSEBUTTONUP,
    SDL_MOUSEWHEEL,
    SDL_JOYAXISMOTION = 0x600,
    SDL_JOYBALLMOTION,
    SDL_JOYHATMOTION,
    SDL_JOYBUTTONDOWN,
    SDL_JOYBUTTONUP,
    SDL_JOYDEVICEADDED,
    SDL_JOYDEVICEREMOVED,
    SDL_JOYBATTERYUPDATED,
    SDL_CONTROLLERAXISMOTION = 0x650,
    SDL_CONTROLLERBUTTONDOWN,
    SDL_CONTROLLERBUTTONUP,
    SDL_CONTROLLERDEVICEADDED,
    SDL_CONTROLLERDEVICEREMOVED,
    SDL_CONTROLLERDEVICEREMAPPED,
    SDL_CONTROLLERTOUCHPADDOWN,
    SDL_CONTROLLERTOUCHPADMOTION,
    SDL_CONTROLLERTOUCHPADUP,
    SDL_CONTROLLERSENSORUPDATE,
    SDL_CONTROLLERUPDATECOMPLETE_RESERVED_FOR_SDL3,
    SDL_CONTROLLERSTEAMHANDLEUPDATED,
    SDL_FINGERDOWN = 0x700,
    SDL_FINGERUP,
    SDL_FINGERMOTION,
    SDL_DOLLARGESTURE = 0x800,
    SDL_DOLLARRECORD,
    SDL_MULTIGESTURE,
    SDL_CLIPBOARDUPDATE = 0x900,
    SDL_DROPFILE = 0x1000,
    SDL_DROPTEXT,
    SDL_DROPBEGIN,
    SDL_DROPCOMPLETE,
    SDL_AUDIODEVICEADDED = 0x1100,
    SDL_AUDIODEVICEREMOVED,
    SDL_SENSORUPDATE = 0x1200,
    SDL_RENDER_TARGETS_RESET = 0x2000,
    SDL_RENDER_DEVICE_RESET,
    SDL_POLLSENTINEL = 0x7F00,
    SDL_USEREVENT = 0x8000,
    SDL_LASTEVENT = 0xFFFF
} SDL_EventType;

typedef struct SDL_CommonEvent { Uint32 type; Uint32 timestamp; } SDL_CommonEvent;
typedef struct SDL_DisplayEvent
{
    Uint32 type, timestamp, display;
    Uint8 event, padding1, padding2, padding3;
    Sint32 data1;
} SDL_DisplayEvent;
typedef struct SDL_WindowEvent
{
    Uint32 type, timestamp, windowID;
    Uint8 event, padding1, padding2, padding3;
    Sint32 data1, data2;
} SDL_WindowEvent;
typedef struct SDL_KeyboardEvent
{
    Uint32 type, timestamp, windowID;
    Uint8 state, repeat, padding2, padding3;
    SDL_Keysym keysym;
} SDL_KeyboardEvent;
typedef struct SDL_TextInputEvent
{
    Uint32 type, timestamp, windowID;
    char text[32];
} SDL_TextInputEvent;
typedef struct SDL_MouseMotionEvent
{
    Uint32 type, timestamp, windowID, which, state;
    Sint32 x, y, xrel, yrel;
} SDL_MouseMotionEvent;
typedef struct SDL_MouseButtonEvent
{
    Uint32 type, timestamp, windowID, which;
    Uint8 button, state, clicks, padding1;
    Sint32 x, y;
} SDL_MouseButtonEvent;
typedef struct SDL_MouseWheelEvent
{
    Uint32 type, timestamp, windowID, which;
    Sint32 x, y;
    Uint32 direction;
    float preciseX, preciseY;
    Sint32 mouseX, mouseY;
} SDL_MouseWheelEvent;
typedef struct SDL_ControllerAxisEvent
{
    Uint32 type, timestamp;
    SDL_JoystickID which;
    Uint8 axis, padding1, padding2, padding3;
    Sint16 value;
    Uint16 padding4;
} SDL_ControllerAxisEvent;
typedef struct SDL_ControllerButtonEvent
{
    Uint32 type, timestamp;
    SDL_JoystickID which;
    Uint8 button, state, padding1, padding2;
} SDL_ControllerButtonEvent;
typedef struct SDL_ControllerDeviceEvent
{
    Uint32 type, timestamp;
    Sint32 which;
} SDL_ControllerDeviceEvent;
typedef struct SDL_ControllerTouchpadEvent
{
    Uint32 type, timestamp;
    SDL_JoystickID which;
    Sint32 touchpad, finger;
    float x, y, pressure;
} SDL_ControllerTouchpadEvent;
typedef struct SDL_ControllerSensorEvent
{
    Uint32 type, timestamp;
    SDL_JoystickID which;
    Sint32 sensor;
    float data[3];
    Uint64 timestamp_us;
} SDL_ControllerSensorEvent;
typedef struct SDL_QuitEvent { Uint32 type; Uint32 timestamp; } SDL_QuitEvent;
typedef union SDL_Event
{
    Uint32 type;
    SDL_CommonEvent common;
    SDL_DisplayEvent display;
    SDL_WindowEvent window;
    SDL_KeyboardEvent key;
    SDL_TextInputEvent text;
    SDL_MouseMotionEvent motion;
    SDL_MouseButtonEvent button;
    SDL_MouseWheelEvent wheel;
    SDL_ControllerAxisEvent caxis;
    SDL_ControllerButtonEvent cbutton;
    SDL_ControllerDeviceEvent cdevice;
    SDL_ControllerTouchpadEvent ctouchpad;
    SDL_ControllerSensorEvent csensor;
    SDL_QuitEvent quit;
    Uint8 padding[56];
} SDL_Event;

#define SDL_PEEKEVENT 1
#define SDL_GETEVENT 2
#define SDL_ADDEVENT 0
#define SDL_PIXELFORMAT_UNKNOWN 0
#define SDL_JOYSTICK_AXIS_MAX 32767
#define SDL_JOYSTICK_AXIS_MIN -32768

#define SDL_HINT_APP_NAME "SDL_APP_NAME"
#define SDL_HINT_AUDIO_DEVICE_APP_NAME "SDL_AUDIO_DEVICE_APP_NAME"
#define SDL_HINT_GRAB_KEYBOARD "SDL_GRAB_KEYBOARD"
#define SDL_HINT_IME_SHOW_UI "SDL_IME_SHOW_UI"
#define SDL_HINT_MOUSE_AUTO_CAPTURE "SDL_MOUSE_AUTO_CAPTURE"
#define SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH "SDL_MOUSE_FOCUS_CLICKTHROUGH"
#define SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS "SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS"
#define SDL_HINT_WINDOWS_NO_CLOSE_ON_ALT_F4 "SDL_WINDOWS_NO_CLOSE_ON_ALT_F4"

/* --- functions (implemented in sdl_ps3_stub.c) -------------------------- */
extern int SDL_Init(Uint32 flags);
extern void SDL_Quit(void);
extern SDL_bool SDL_QuitRequested(void);
extern const char* SDL_GetCurrentVideoDriver(void);
extern SDL_Window* SDL_CreateWindow(const char* title, int x, int y, int w, int h, Uint32 flags);
extern void SDL_DestroyWindow(SDL_Window* window);
extern Uint32 SDL_GetWindowFlags(SDL_Window* window);
extern SDL_Window* SDL_GetWindowFromID(Uint32 id);
extern SDL_Surface* SDL_GetWindowSurface(SDL_Window* window);
extern int SDL_UpdateWindowSurface(SDL_Window* window);
extern int SDL_SetWindowDisplayMode(SDL_Window* window, const SDL_DisplayMode* mode);
extern int SDL_GetWindowDisplayMode(SDL_Window* window, SDL_DisplayMode* mode);
extern void SDL_SetWindowPosition(SDL_Window* window, int x, int y);
extern void SDL_GetWindowPosition(SDL_Window* window, int* x, int* y);
extern void SDL_SetWindowSize(SDL_Window* window, int w, int h);
extern void SDL_GetWindowSize(SDL_Window* window, int* w, int* h);
extern int SDL_GetWindowBordersSize(SDL_Window* window, int* top, int* left, int* bottom, int* right);
extern int SDL_GetWindowDisplayIndex(SDL_Window* window);
extern void SDL_SetWindowTitle(SDL_Window* window, const char* title);
extern void SDL_SetWindowIcon(SDL_Window* window, SDL_Surface* icon);
extern int SDL_SetWindowOpacity(SDL_Window* window, float opacity);
extern int SDL_SetWindowModalFor(SDL_Window* modal, SDL_Window* parent);
extern void SDL_SetWindowResizable(SDL_Window* window, SDL_bool resizable);
extern void SDL_SetWindowBordered(SDL_Window* window, SDL_bool bordered);
extern void SDL_SetWindowAlwaysOnTop(SDL_Window* window, SDL_bool on_top);
extern void SDL_SetWindowGrab(SDL_Window* window, SDL_bool grabbed);
extern int SDL_SetWindowFullscreen(SDL_Window* window, Uint32 flags);
extern void SDL_SetWindowMinimumSize(SDL_Window* window, int min_w, int min_h);
extern int SDL_SetWindowHitTest(SDL_Window* window, SDL_HitTest callback, void* callback_data);
extern void SDL_ShowWindow(SDL_Window* window);
extern void SDL_HideWindow(SDL_Window* window);
extern void SDL_RaiseWindow(SDL_Window* window);
extern void SDL_MinimizeWindow(SDL_Window* window);
extern SDL_bool SDL_GetWindowWMInfo(SDL_Window* window, SDL_SysWMinfo* info);
extern int SDL_GetNumVideoDisplays(void);
extern const char* SDL_GetDisplayName(int display_index);
extern int SDL_GetNumDisplayModes(int display_index);
extern int SDL_GetDisplayMode(int display_index, int mode_index, SDL_DisplayMode* mode);
extern int SDL_GetCurrentDisplayMode(int display_index, SDL_DisplayMode* mode);
extern SDL_DisplayMode* SDL_GetClosestDisplayMode(int display_index, const SDL_DisplayMode* mode, SDL_DisplayMode* closest);
extern int SDL_GetDisplayBounds(int display_index, SDL_Rect* rect);
extern int SDL_GetDisplayUsableBounds(int display_index, SDL_Rect* rect);
extern int SDL_GetDisplayDPI(int display_index, float* ddpi, float* hdpi, float* vdpi);
extern int SDL_SetHint(const char* name, const char* value);
extern const char* SDL_GetHint(const char* name);
extern void SDL_StartTextInput(void);
extern void SDL_StopTextInput(void);
extern void SDL_SetTextInputRect(const SDL_Rect* rect);
extern SDL_Window* SDL_GetKeyboardFocus(void);
extern SDL_Keymod SDL_GetModState(void);
extern SDL_Keycode SDL_GetKeyFromScancode(SDL_Scancode scancode);
extern const char* SDL_GetKeyName(SDL_Keycode key);
extern void SDL_PumpEvents(void);
extern int SDL_PeepEvents(SDL_Event* events, int numevents, int action, Uint32 minType, Uint32 maxType);
extern int SDL_PushEvent(SDL_Event* event);
extern int SDL_FlushEvent(Uint32 type);
extern void SDL_FlushEvents(Uint32 minType, Uint32 maxType);
extern Uint32 SDL_GetMouseState(int* x, int* y);
extern Uint32 SDL_GetGlobalMouseState(int* x, int* y);
extern void SDL_WarpMouseInWindow(SDL_Window* window, int x, int y);
extern int SDL_WarpMouseGlobal(int x, int y);
extern int SDL_SetRelativeMouseMode(SDL_bool enabled);
extern int SDL_CaptureMouse(SDL_bool enabled);
extern int SDL_ShowCursor(int toggle);
extern SDL_Cursor* SDL_CreateSystemCursor(SDL_SystemCursor id);
extern void SDL_SetCursor(SDL_Cursor* cursor);
extern void SDL_FreeCursor(SDL_Cursor* cursor);
extern int SDL_NumJoysticks(void);
extern SDL_bool SDL_IsGameController(int joystick_index);
extern SDL_GameController* SDL_GameControllerOpen(int joystick_index);
extern void SDL_GameControllerClose(SDL_GameController* gamecontroller);
extern SDL_GameController* SDL_GameControllerFromInstanceID(SDL_JoystickID joyid);
extern Sint16 SDL_GameControllerGetAxis(SDL_GameController* gamecontroller, SDL_GameControllerAxis axis);
extern int SDL_GameControllerRumble(SDL_GameController* gamecontroller, Uint16 low_frequency_rumble,
    Uint16 high_frequency_rumble, Uint32 duration_ms);
extern int SDL_GameControllerRumbleTriggers(SDL_GameController* gamecontroller, Uint16 left_rumble,
    Uint16 right_rumble, Uint32 duration_ms);
extern int SDL_GameControllerSetSensorEnabled(SDL_GameController* gamecontroller, SDL_SensorType type,
    SDL_bool enabled);
extern SDL_Surface* SDL_CreateRGBSurfaceFrom(void* pixels, int width, int height, int depth, int pitch,
    Uint32 Rmask, Uint32 Gmask, Uint32 Bmask, Uint32 Amask);
extern SDL_Surface* SDL_SetVideoMode(int width, int height, int bpp, Uint32 flags);
extern void SDL_FreeSurface(SDL_Surface* surface);
extern SDL_Surface* SDL_LoadBMP(const char* file);
extern int SDL_LockSurface(SDL_Surface* surface);
extern void SDL_UnlockSurface(SDL_Surface* surface);
extern int SDL_BlitSurface(SDL_Surface* src, const SDL_Rect* srcrect, SDL_Surface* dst, SDL_Rect* dstrect);
extern SDL_Overlay* SDL_CreateYUVOverlay(int width, int height, Uint32 format, SDL_Surface* display);
extern int SDL_LockYUVOverlay(SDL_Overlay* overlay);
extern void SDL_UnlockYUVOverlay(SDL_Overlay* overlay);
extern int SDL_DisplayYUVOverlay(SDL_Overlay* overlay, SDL_Rect* dstrect);

#ifdef __cplusplus
}
#endif

#endif /* SDL_h_ */
