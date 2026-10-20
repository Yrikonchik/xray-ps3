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

#ifdef __cplusplus
}
#endif

#endif /* SDL_h_ */
