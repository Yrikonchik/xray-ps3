/*
 * PS3-STUB: minimal Lua 5.1 C API over a tiny value stack.
 *
 * LuaJIT has no PPC64 backend (lj_arch.h rejects both PPC64 and big-endian
 * PPC64), so the PS3 build cannot use the bundled LuaJIT interpreter. This
 * file provides the public Lua C API symbols that luabind, xrLuaFix and
 * xrScriptEngine link against, with a very small stack that keeps callers from
 * crashing while remaining side-effect free:
 *
 *   - tables/functions/metatables are placeholders (no table contents),
 *   - luaL_load* / lua_load always fail with LUA_ERRSYNTAX,
 *   - lua_pcall / lua_call push nil results and do not invoke anything.
 *
 * This is enough to link xrEngine/xrScriptEngine and to let engine start-up
 * reach its scripting failure paths; no Lua script is actually executed.
 * Replace with a real PPC64 big-endian Lua interpreter when scripting is
 * ported.
 */
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
#include <luajit.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PS3_LUA_STACK_SIZE 256
#define PS3_LUA_UDATA_SLOTS 64

typedef struct ps3_lua_slot
{
    int type;
    lua_Number number;
    lua_Integer integer;
    const char* str;
    size_t str_len;
    void* ptr;
    lua_CFunction cfunc;
    int boolean;
} ps3_lua_slot;

struct lua_State
{
    lua_Alloc alloc;
    void* alloc_ud;
    int top;
    ps3_lua_slot stack[PS3_LUA_STACK_SIZE];
    void* userdata[PS3_LUA_UDATA_SLOTS];
    int userdata_count;
    char format_buffer[512];
};

static const char kNoInterpreter[] =
    "PS3-STUB: Lua interpreter is not ported to PPC64 yet";

static void ps3_lua_clear_slot(ps3_lua_slot* slot)
{
    memset(slot, 0, sizeof(*slot));
    slot->type = LUA_TNIL;
}

static ps3_lua_slot* ps3_lua_push_slot(lua_State* L)
{
    if (!L)
        return NULL;
    if (L->top >= PS3_LUA_STACK_SIZE)
    {
        L->top = PS3_LUA_STACK_SIZE - 1;
        ps3_lua_clear_slot(&L->stack[L->top]);
        return &L->stack[L->top];
    }
    ps3_lua_slot* slot = &L->stack[L->top++];
    ps3_lua_clear_slot(slot);
    return slot;
}

static ps3_lua_slot* ps3_lua_at(lua_State* L, int idx)
{
    if (!L)
        return NULL;
    if (idx > 0)
    {
        if (idx > L->top)
            return NULL;
        return &L->stack[idx - 1];
    }
    if (idx > LUA_REGISTRYINDEX)
    {
        const int pos = L->top + idx;
        if (pos < 0 || pos >= L->top)
            return NULL;
        return &L->stack[pos];
    }
    return NULL;
}

static void ps3_lua_push_error(lua_State* L)
{
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (!slot)
        return;
    slot->type = LUA_TSTRING;
    slot->str = kNoInterpreter;
    slot->str_len = sizeof(kNoInterpreter) - 1;
}

lua_State* lua_newstate(lua_Alloc f, void* ud)
{
    lua_State* L = (lua_State*)calloc(1, sizeof(lua_State));
    if (!L)
        return NULL;
    L->alloc = f;
    L->alloc_ud = ud;
    return L;
}

void lua_close(lua_State* L)
{
    if (!L)
        return;
    for (int i = 0; i < L->userdata_count; ++i)
        free(L->userdata[i]);
    free(L);
}

lua_State* lua_newthread(lua_State* L)
{
    return L;
}

lua_CFunction lua_atpanic(lua_State* L, lua_CFunction panicf)
{
    (void)L;
    (void)panicf;
    return NULL;
}

int lua_gettop(lua_State* L)
{
    return L ? L->top : 0;
}

void lua_settop(lua_State* L, int idx)
{
    if (!L)
        return;
    if (idx >= 0)
    {
        if (idx > PS3_LUA_STACK_SIZE)
            idx = PS3_LUA_STACK_SIZE;
        while (L->top < idx)
            ps3_lua_push_slot(L);
        L->top = idx;
        return;
    }
    int newtop = L->top + idx + 1;
    if (newtop < 0)
        newtop = 0;
    if (newtop > L->top)
        newtop = L->top;
    L->top = newtop;
}

void lua_pushvalue(lua_State* L, int idx)
{
    ps3_lua_slot* src = ps3_lua_at(L, idx);
    ps3_lua_slot* dst = ps3_lua_push_slot(L);
    if (dst && src)
        *dst = *src;
}

void lua_remove(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    if (!L || !slot)
        return;
    const int pos = (int)(slot - L->stack);
    for (int i = pos; i + 1 < L->top; ++i)
        L->stack[i] = L->stack[i + 1];
    --L->top;
}

void lua_insert(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    if (!L || !slot || L->top <= 0)
        return;
    const int pos = (int)(slot - L->stack);
    ps3_lua_slot top = L->stack[L->top - 1];
    for (int i = L->top - 1; i > pos; --i)
        L->stack[i] = L->stack[i - 1];
    L->stack[pos] = top;
}

void lua_replace(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    if (!L || !slot || L->top <= 0)
        return;
    *slot = L->stack[L->top - 1];
    --L->top;
}

int lua_checkstack(lua_State* L, int sz)
{
    (void)L;
    (void)sz;
    return 1;
}

void lua_xmove(lua_State* from, lua_State* to, int n)
{
    (void)from;
    (void)to;
    (void)n;
}

int lua_isnumber(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    return slot && (slot->type == LUA_TNUMBER || slot->type == LUA_TSTRING);
}

int lua_isstring(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    return slot && (slot->type == LUA_TSTRING || slot->type == LUA_TNUMBER);
}

int lua_iscfunction(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    return slot && slot->type == LUA_TFUNCTION && slot->cfunc != NULL;
}

int lua_isuserdata(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    return slot && (slot->type == LUA_TUSERDATA || slot->type == LUA_TLIGHTUSERDATA);
}

int lua_type(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    if (!slot)
        return LUA_TNONE;
    return slot->type;
}

const char* lua_typename(lua_State* L, int tp)
{
    (void)L;
    switch (tp)
    {
    case LUA_TNONE: return "no value";
    case LUA_TNIL: return "nil";
    case LUA_TBOOLEAN: return "boolean";
    case LUA_TLIGHTUSERDATA: return "userdata";
    case LUA_TNUMBER: return "number";
    case LUA_TSTRING: return "string";
    case LUA_TTABLE: return "table";
    case LUA_TFUNCTION: return "function";
    case LUA_TUSERDATA: return "userdata";
    case LUA_TTHREAD: return "thread";
    default: return "?";
    }
}

int lua_equal(lua_State* L, int idx1, int idx2)
{
    ps3_lua_slot* a = ps3_lua_at(L, idx1);
    ps3_lua_slot* b = ps3_lua_at(L, idx2);
    return a && b && a->type == b->type;
}

int lua_rawequal(lua_State* L, int idx1, int idx2)
{
    return lua_equal(L, idx1, idx2);
}

int lua_lessthan(lua_State* L, int idx1, int idx2)
{
    (void)L;
    (void)idx1;
    (void)idx2;
    return 0;
}

lua_Number lua_tonumber(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    return slot ? slot->number : 0;
}

lua_Integer lua_tointeger(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    return slot ? slot->integer : 0;
}

int lua_toboolean(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    return slot ? slot->boolean : 0;
}

const char* lua_tolstring(lua_State* L, int idx, size_t* len)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    if (!slot || slot->type != LUA_TSTRING)
    {
        if (len)
            *len = 0;
        return NULL;
    }
    if (len)
        *len = slot->str_len;
    return slot->str ? slot->str : "";
}

size_t lua_objlen(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    if (!slot)
        return 0;
    if (slot->type == LUA_TSTRING)
        return slot->str_len;
    return 0;
}

lua_CFunction lua_tocfunction(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    return slot ? slot->cfunc : NULL;
}

void* lua_touserdata(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    return slot ? slot->ptr : NULL;
}

lua_State* lua_tothread(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    return slot ? (lua_State*)slot->ptr : NULL;
}

const void* lua_topointer(lua_State* L, int idx)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    return slot ? slot->ptr : NULL;
}

void lua_pushnil(lua_State* L)
{
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (slot)
        slot->type = LUA_TNIL;
}

void lua_pushnumber(lua_State* L, lua_Number n)
{
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (!slot)
        return;
    slot->type = LUA_TNUMBER;
    slot->number = n;
    slot->integer = (lua_Integer)n;
}

void lua_pushinteger(lua_State* L, lua_Integer n)
{
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (!slot)
        return;
    slot->type = LUA_TNUMBER;
    slot->integer = n;
    slot->number = (lua_Number)n;
}

void lua_pushlstring(lua_State* L, const char* s, size_t l)
{
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (!slot)
        return;
    slot->type = LUA_TSTRING;
    slot->str = s ? s : "";
    slot->str_len = l;
}

void lua_pushstring(lua_State* L, const char* s)
{
    if (!s)
        lua_pushnil(L);
    else
        lua_pushlstring(L, s, strlen(s));
}

const char* lua_pushvfstring(lua_State* L, const char* fmt, va_list argp)
{
    if (!L)
        return "";
    if (fmt)
        vsnprintf(L->format_buffer, sizeof(L->format_buffer), fmt, argp);
    else
        L->format_buffer[0] = 0;
    lua_pushstring(L, L->format_buffer);
    return L->format_buffer;
}

const char* lua_pushfstring(lua_State* L, const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    const char* result = lua_pushvfstring(L, fmt, args);
    va_end(args);
    return result;
}

void lua_pushcclosure(lua_State* L, lua_CFunction fn, int n)
{
    if (n > 0)
    {
        int newtop = L ? L->top - n : 0;
        if (L && newtop < 0)
            newtop = 0;
        if (L)
            L->top = newtop;
    }
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (!slot)
        return;
    slot->type = LUA_TFUNCTION;
    slot->cfunc = fn;
    slot->ptr = (void*)fn;
}

void lua_pushboolean(lua_State* L, int b)
{
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (!slot)
        return;
    slot->type = LUA_TBOOLEAN;
    slot->boolean = b != 0;
}

void lua_pushlightuserdata(lua_State* L, void* p)
{
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (!slot)
        return;
    slot->type = LUA_TLIGHTUSERDATA;
    slot->ptr = p;
}

int lua_pushthread(lua_State* L)
{
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (slot)
    {
        slot->type = LUA_TTHREAD;
        slot->ptr = L;
    }
    return 1;
}

void lua_gettable(lua_State* L, int idx)
{
    (void)idx;
    if (!L || L->top <= 0)
        return;
    ps3_lua_clear_slot(&L->stack[L->top - 1]);
}

void lua_getfield(lua_State* L, int idx, const char* k)
{
    (void)idx;
    (void)k;
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (slot)
        slot->type = LUA_TNIL;
}

void lua_rawget(lua_State* L, int idx)
{
    lua_gettable(L, idx);
}

void lua_rawgeti(lua_State* L, int idx, int n)
{
    (void)idx;
    (void)n;
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (slot)
        slot->type = LUA_TNIL;
}

void lua_createtable(lua_State* L, int narr, int nrec)
{
    (void)narr;
    (void)nrec;
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (slot)
        slot->type = LUA_TTABLE;
}

void* lua_newuserdata(lua_State* L, size_t sz)
{
    if (!L)
        return NULL;
    if (sz == 0)
        sz = 1;
    void* mem = calloc(1, sz);
    if (!mem)
        return NULL;
    if (L->userdata_count < PS3_LUA_UDATA_SLOTS)
        L->userdata[L->userdata_count++] = mem;
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (!slot)
        return mem;
    slot->type = LUA_TUSERDATA;
    slot->ptr = mem;
    return mem;
}

int lua_getmetatable(lua_State* L, int objindex)
{
    (void)L;
    (void)objindex;
    return 0;
}

void lua_getfenv(lua_State* L, int idx)
{
    (void)idx;
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (slot)
        slot->type = LUA_TNIL;
}

void lua_settable(lua_State* L, int idx)
{
    (void)idx;
    if (!L)
        return;
    if (L->top >= 2)
        L->top -= 2;
    else
        L->top = 0;
}

void lua_setfield(lua_State* L, int idx, const char* k)
{
    (void)idx;
    (void)k;
    if (L && L->top > 0)
        --L->top;
}

void lua_rawset(lua_State* L, int idx)
{
    lua_settable(L, idx);
}

void lua_rawseti(lua_State* L, int idx, int n)
{
    (void)idx;
    (void)n;
    if (L && L->top > 0)
        --L->top;
}

int lua_setmetatable(lua_State* L, int objindex)
{
    (void)objindex;
    if (L && L->top > 0)
        --L->top;
    return 1;
}

int lua_setfenv(lua_State* L, int idx)
{
    (void)idx;
    if (L && L->top > 0)
        --L->top;
    return 0;
}

void lua_call(lua_State* L, int nargs, int nresults)
{
    if (!L)
        return;
    int newtop = L->top - nargs - 1;
    if (newtop < 0)
        newtop = 0;
    L->top = newtop;
    for (int i = 0; i < nresults; ++i)
        lua_pushnil(L);
}

int lua_pcall(lua_State* L, int nargs, int nresults, int errfunc)
{
    (void)errfunc;
    if (!L)
        return LUA_ERRRUN;
    int newtop = L->top - nargs - 1;
    if (newtop < 0)
        newtop = 0;
    L->top = newtop;
    for (int i = 0; i < nresults; ++i)
        lua_pushnil(L);
    return 0;
}

int lua_cpcall(lua_State* L, lua_CFunction func, void* ud)
{
    (void)L;
    (void)func;
    (void)ud;
    return 0;
}

int lua_load(lua_State* L, lua_Reader reader, void* dt, const char* chunkname)
{
    (void)reader;
    (void)dt;
    (void)chunkname;
    ps3_lua_push_error(L);
    return LUA_ERRSYNTAX;
}

int lua_dump(lua_State* L, lua_Writer writer, void* data)
{
    (void)L;
    (void)writer;
    (void)data;
    return 0;
}

int lua_yield(lua_State* L, int nresults)
{
    (void)L;
    (void)nresults;
    return 0;
}

int lua_resume(lua_State* L, int narg)
{
    (void)L;
    (void)narg;
    return 0;
}

int lua_status(lua_State* L)
{
    (void)L;
    return 0;
}

int lua_gc(lua_State* L, int what, int data)
{
    (void)L;
    (void)what;
    (void)data;
    return 0;
}

int lua_error(lua_State* L)
{
    (void)L;
    return 0;
}

int lua_next(lua_State* L, int idx)
{
    (void)L;
    (void)idx;
    return 0;
}

void lua_concat(lua_State* L, int n)
{
    if (!L)
        return;
    int newtop = L->top - n;
    if (newtop < 0)
        newtop = 0;
    L->top = newtop;
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (slot)
        slot->type = LUA_TNIL;
}

lua_Alloc lua_getallocf(lua_State* L, void** ud)
{
    if (ud)
        *ud = L ? L->alloc_ud : NULL;
    return L ? L->alloc : NULL;
}

void lua_setallocf(lua_State* L, lua_Alloc f, void* ud)
{
    if (!L)
        return;
    L->alloc = f;
    L->alloc_ud = ud;
}

void lua_setlevel(lua_State* from, lua_State* to)
{
    (void)from;
    (void)to;
}

int lua_getstack(lua_State* L, int level, lua_Debug* ar)
{
    (void)L;
    (void)level;
    (void)ar;
    return 0;
}

int lua_getinfo(lua_State* L, const char* what, lua_Debug* ar)
{
    (void)L;
    (void)what;
    (void)ar;
    return 0;
}

const char* lua_getlocal(lua_State* L, const lua_Debug* ar, int n)
{
    (void)L;
    (void)ar;
    (void)n;
    return NULL;
}

const char* lua_setlocal(lua_State* L, const lua_Debug* ar, int n)
{
    (void)L;
    (void)ar;
    (void)n;
    return NULL;
}

const char* lua_getupvalue(lua_State* L, int funcindex, int n)
{
    (void)L;
    (void)funcindex;
    (void)n;
    return NULL;
}

const char* lua_setupvalue(lua_State* L, int funcindex, int n)
{
    (void)L;
    (void)funcindex;
    (void)n;
    return NULL;
}

int lua_sethook(lua_State* L, lua_Hook func, int mask, int count)
{
    (void)L;
    (void)func;
    (void)mask;
    (void)count;
    return 0;
}

lua_Hook lua_gethook(lua_State* L)
{
    (void)L;
    return NULL;
}

int lua_gethookmask(lua_State* L)
{
    (void)L;
    return 0;
}

int lua_gethookcount(lua_State* L)
{
    (void)L;
    return 0;
}

void* lua_upvalueid(lua_State* L, int idx, int n)
{
    (void)L;
    (void)idx;
    (void)n;
    return NULL;
}

void lua_upvaluejoin(lua_State* L, int idx1, int n1, int idx2, int n2)
{
    (void)L;
    (void)idx1;
    (void)n1;
    (void)idx2;
    (void)n2;
}

int lua_loadx(lua_State* L, lua_Reader reader, void* dt, const char* chunkname, const char* mode)
{
    (void)mode;
    return lua_load(L, reader, dt, chunkname);
}

const lua_Number* lua_version(lua_State* L)
{
    (void)L;
    static const lua_Number version = 501;
    return &version;
}

void lua_copy(lua_State* L, int fromidx, int toidx)
{
    ps3_lua_slot* src = ps3_lua_at(L, fromidx);
    ps3_lua_slot* dst = ps3_lua_at(L, toidx);
    if (src && dst)
        *dst = *src;
}

lua_Number lua_tonumberx(lua_State* L, int idx, int* isnum)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    if (isnum)
        *isnum = slot && slot->type == LUA_TNUMBER;
    return slot ? slot->number : 0;
}

lua_Integer lua_tointegerx(lua_State* L, int idx, int* isnum)
{
    ps3_lua_slot* slot = ps3_lua_at(L, idx);
    if (isnum)
        *isnum = slot && slot->type == LUA_TNUMBER;
    return slot ? slot->integer : 0;
}

int lua_isyieldable(lua_State* L)
{
    (void)L;
    return 0;
}

/* --- auxiliary library -------------------------------------------------- */
void luaL_openlib(lua_State* L, const char* libname, const luaL_Reg* l, int nup)
{
    (void)L;
    (void)libname;
    (void)l;
    (void)nup;
}

void luaL_register(lua_State* L, const char* libname, const luaL_Reg* l)
{
    (void)L;
    (void)libname;
    (void)l;
}

int luaL_getmetafield(lua_State* L, int obj, const char* e)
{
    (void)L;
    (void)obj;
    (void)e;
    return 0;
}

int luaL_callmeta(lua_State* L, int obj, const char* e)
{
    (void)L;
    (void)obj;
    (void)e;
    return 0;
}

int luaL_typerror(lua_State* L, int narg, const char* tname)
{
    (void)L;
    (void)narg;
    (void)tname;
    return 0;
}

int luaL_argerror(lua_State* L, int numarg, const char* extramsg)
{
    (void)L;
    (void)numarg;
    (void)extramsg;
    return 0;
}

const char* luaL_checklstring(lua_State* L, int numArg, size_t* l)
{
    (void)L;
    (void)numArg;
    if (l)
        *l = 0;
    return "";
}

const char* luaL_optlstring(lua_State* L, int numArg, const char* def, size_t* l)
{
    (void)L;
    (void)numArg;
    if (l)
        *l = def ? strlen(def) : 0;
    return def ? def : "";
}

lua_Number luaL_checknumber(lua_State* L, int numArg)
{
    (void)L;
    (void)numArg;
    return 0;
}

lua_Number luaL_optnumber(lua_State* L, int nArg, lua_Number def)
{
    (void)L;
    (void)nArg;
    return def;
}

lua_Integer luaL_checkinteger(lua_State* L, int numArg)
{
    (void)L;
    (void)numArg;
    return 0;
}

lua_Integer luaL_optinteger(lua_State* L, int nArg, lua_Integer def)
{
    (void)L;
    (void)nArg;
    return def;
}

void luaL_checkstack(lua_State* L, int sz, const char* msg)
{
    (void)L;
    (void)sz;
    (void)msg;
}

void luaL_checktype(lua_State* L, int narg, int t)
{
    (void)L;
    (void)narg;
    (void)t;
}

void luaL_checkany(lua_State* L, int narg)
{
    (void)L;
    (void)narg;
}

int luaL_newmetatable(lua_State* L, const char* tname)
{
    (void)tname;
    ps3_lua_slot* slot = ps3_lua_push_slot(L);
    if (slot)
        slot->type = LUA_TTABLE;
    return 1;
}

void* luaL_checkudata(lua_State* L, int ud, const char* tname)
{
    (void)L;
    (void)ud;
    (void)tname;
    return NULL;
}

void luaL_where(lua_State* L, int lvl)
{
    (void)L;
    (void)lvl;
}

int luaL_error(lua_State* L, const char* fmt, ...)
{
    (void)L;
    (void)fmt;
    return 0;
}

int luaL_checkoption(lua_State* L, int narg, const char* def, const char* const lst[])
{
    (void)L;
    (void)narg;
    (void)def;
    (void)lst;
    return 0;
}

int luaL_ref(lua_State* L, int t)
{
    (void)L;
    (void)t;
    return LUA_REFNIL;
}

void luaL_unref(lua_State* L, int t, int ref)
{
    (void)L;
    (void)t;
    (void)ref;
}

int luaL_loadfile(lua_State* L, const char* filename)
{
    (void)filename;
    ps3_lua_push_error(L);
    return LUA_ERRSYNTAX;
}

int luaL_loadbuffer(lua_State* L, const char* buff, size_t sz, const char* name)
{
    (void)buff;
    (void)sz;
    (void)name;
    ps3_lua_push_error(L);
    return LUA_ERRSYNTAX;
}

int luaL_loadstring(lua_State* L, const char* s)
{
    (void)s;
    ps3_lua_push_error(L);
    return LUA_ERRSYNTAX;
}

lua_State* luaL_newstate(void)
{
    return lua_newstate(NULL, NULL);
}

const char* luaL_gsub(lua_State* L, const char* s, const char* p, const char* r)
{
    (void)L;
    (void)p;
    (void)r;
    return s;
}

const char* luaL_findtable(lua_State* L, int idx, const char* fname, int szhint)
{
    (void)L;
    (void)idx;
    (void)fname;
    (void)szhint;
    return NULL;
}

int luaL_fileresult(lua_State* L, int stat, const char* fname)
{
    (void)L;
    (void)stat;
    (void)fname;
    return 0;
}

int luaL_execresult(lua_State* L, int stat)
{
    (void)L;
    (void)stat;
    return 0;
}

int luaL_loadfilex(lua_State* L, const char* filename, const char* mode)
{
    (void)mode;
    return luaL_loadfile(L, filename);
}

int luaL_loadbufferx(lua_State* L, const char* buff, size_t sz, const char* name, const char* mode)
{
    (void)mode;
    return luaL_loadbuffer(L, buff, sz, name);
}

void luaL_traceback(lua_State* L, lua_State* L1, const char* msg, int level)
{
    (void)L;
    (void)L1;
    (void)msg;
    (void)level;
}

void luaL_setfuncs(lua_State* L, const luaL_Reg* l, int nup)
{
    (void)L;
    (void)l;
    (void)nup;
}

void luaL_pushmodule(lua_State* L, const char* modname, int sizehint)
{
    (void)L;
    (void)modname;
    (void)sizehint;
}

void* luaL_testudata(lua_State* L, int ud, const char* tname)
{
    (void)L;
    (void)ud;
    (void)tname;
    return NULL;
}

void luaL_setmetatable(lua_State* L, const char* tname)
{
    (void)L;
    (void)tname;
}

void luaL_buffinit(lua_State* L, luaL_Buffer* B)
{
    if (!B)
        return;
    B->p = B->buffer;
    B->lvl = 0;
    B->L = L;
}

char* luaL_prepbuffer(luaL_Buffer* B)
{
    if (!B)
        return NULL;
    B->p = B->buffer;
    return B->buffer;
}

void luaL_addlstring(luaL_Buffer* B, const char* s, size_t l)
{
    (void)B;
    (void)s;
    (void)l;
}

void luaL_addstring(luaL_Buffer* B, const char* s)
{
    luaL_addlstring(B, s, s ? strlen(s) : 0);
}

void luaL_addvalue(luaL_Buffer* B)
{
    (void)B;
}

void luaL_pushresult(luaL_Buffer* B)
{
    if (B)
        ps3_lua_push_slot(B->L);
}

/* --- standard library openers ------------------------------------------ */
void lj_allow_escape_sequences(int allowed)
{
    (void)allowed;
}

int luaopen_base(lua_State* L) { (void)L; return 0; }
int luaopen_math(lua_State* L) { (void)L; return 0; }
int luaopen_string(lua_State* L) { (void)L; return 0; }
int luaopen_table(lua_State* L) { (void)L; return 0; }
int luaopen_io(lua_State* L) { (void)L; return 0; }
int luaopen_os(lua_State* L) { (void)L; return 0; }
int luaopen_package(lua_State* L) { (void)L; return 0; }
int luaopen_debug(lua_State* L) { (void)L; return 0; }
int luaopen_bit(lua_State* L) { (void)L; return 0; }
int luaopen_jit(lua_State* L) { (void)L; return 0; }
int luaopen_ffi(lua_State* L) { (void)L; return 0; }

void luaL_openlibs(lua_State* L)
{
    (void)L;
}

/* --- LuaJIT extensions -------------------------------------------------- */
int luaJIT_setmode(lua_State* L, int idx, int mode)
{
    (void)L;
    (void)idx;
    (void)mode;
    return 0;
}

void luaJIT_profile_start(lua_State* L, const char* mode, luaJIT_profile_callback cb, void* data)
{
    (void)L;
    (void)mode;
    (void)cb;
    (void)data;
}

void luaJIT_profile_stop(lua_State* L)
{
    (void)L;
}

const char* luaJIT_profile_dumpstack(lua_State* L, const char* fmt, int depth, size_t* len)
{
    (void)L;
    (void)fmt;
    (void)depth;
    if (len)
        *len = 0;
    return "";
}

void LUAJIT_VERSION_SYM(void)
{
}
