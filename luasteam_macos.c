/*
 * BalatroUnsteamed - macOS Port
 * ==============================
 * A replacement luasteam module that stubs all Steam API calls,
 * allowing Balatro to run without Steam on macOS.
 *
 * Original Windows version by sam-k0:
 *   https://github.com/sam-k0/BalatroUnsteamed
 *
 * macOS approach:
 *   Instead of DLL hijacking + Microsoft Detours, we create a standalone
 *   replacement luasteam.so that provides the same Lua API surface as the
 *   real luasteam, but with all Steam calls stubbed to return success.
 *
 *   Two modes:
 *   1. HYBRID (default): Loads Original.so (the real luasteam), calls its
 *      luaopen_luasteam to get the full module table, then overrides
 *      Steam-dependent functions with our stubs. Best compatibility.
 *   2. STANDALONE: If Original.so is not found, creates a minimal stub
 *      module from scratch. Covers Balatro's known API usage.
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <dlfcn.h>
#include <unistd.h>
#include <libgen.h>
#include <pthread.h>

/* =========================================================================
 * ANSI color codes for console output
 * ========================================================================= */
#define RESET   "\033[0m"
#define RED     "\033[31m"
#define GREEN   "\033[32m"
#define YELLOW  "\033[33m"
#define CYAN    "\033[36m"
#define MAGENTA "\033[35m"

/* =========================================================================
 * Minimal Lua 5.1 / LuaJIT C API definitions
 * We resolve all functions at runtime via dlsym so we don't need to
 * link against lua51. This matches what LÖVE exports.
 * ========================================================================= */

typedef struct lua_State lua_State;
typedef int (*lua_CFunction)(lua_State *L);
typedef double lua_Number;
typedef ptrdiff_t lua_Integer;

/* Lua pseudo-indices (Lua 5.1) */
#define LUA_REGISTRYINDEX   (-10000)
#define LUA_ENVIRONINDEX    (-10001)
#define LUA_GLOBALSINDEX    (-10002)

/* =========================================================================
 * Lua function pointer types and storage
 * ========================================================================= */

#define DECLARE_LUA_FN(ret, name, args) \
    typedef ret (*name##_fn) args;      \
    static name##_fn p_##name = NULL;

DECLARE_LUA_FN(void,   lua_createtable,    (lua_State*, int, int))
DECLARE_LUA_FN(void,   lua_setfield,       (lua_State*, int, const char*))
DECLARE_LUA_FN(void,   lua_getfield,       (lua_State*, int, const char*))
DECLARE_LUA_FN(void,   lua_pushcclosure,   (lua_State*, lua_CFunction, int))
DECLARE_LUA_FN(void,   lua_pushboolean,    (lua_State*, int))
DECLARE_LUA_FN(void,   lua_pushnumber,     (lua_State*, lua_Number))
DECLARE_LUA_FN(void,   lua_pushstring,     (lua_State*, const char*))
DECLARE_LUA_FN(void,   lua_pushnil,        (lua_State*))
DECLARE_LUA_FN(void,   lua_pushinteger,    (lua_State*, lua_Integer))
DECLARE_LUA_FN(void,   lua_settop,         (lua_State*, int))
DECLARE_LUA_FN(int,    lua_gettop,         (lua_State*))
DECLARE_LUA_FN(int,    lua_type,           (lua_State*, int))
DECLARE_LUA_FN(int,    lua_isstring,       (lua_State*, int))
DECLARE_LUA_FN(const char*, lua_tolstring,  (lua_State*, int, size_t*))
DECLARE_LUA_FN(lua_Number,  lua_tonumber,   (lua_State*, int))
DECLARE_LUA_FN(int,    lua_toboolean,      (lua_State*, int))
DECLARE_LUA_FN(const char*, luaL_checklstring, (lua_State*, int, size_t*))
DECLARE_LUA_FN(lua_Integer, luaL_checkinteger, (lua_State*, int))
DECLARE_LUA_FN(lua_Number,  luaL_checknumber,  (lua_State*, int))
DECLARE_LUA_FN(int,    luaL_error,         (lua_State*, const char*, ...))
DECLARE_LUA_FN(void,   lua_rawset,         (lua_State*, int))
DECLARE_LUA_FN(void,   lua_rawseti,        (lua_State*, int, int))
DECLARE_LUA_FN(void,   lua_settable,       (lua_State*, int))

/* Convenience macros */
#define lua_pushcfunction(L, f)  p_lua_pushcclosure(L, f, 0)
#define lua_pop(L, n)            p_lua_settop(L, -(n)-1)
#define lua_newtable(L)          p_lua_createtable(L, 0, 0)
#define lua_isnil(L, n)          (p_lua_type(L, n) == 0) /* LUA_TNIL = 0 */

/* =========================================================================
 * Logging
 * ========================================================================= */

static int g_log_level = 1; /* 0=INFO, 1=WARN, 2=ERR */
static int g_console_visible = 1;

static void log_info(const char *msg) {
    if (g_log_level <= 0 && g_console_visible)
        fprintf(stdout, GREEN "[BalatroUnsteamed] " RESET "%s\n", msg);
}

static void log_warn(const char *msg) {
    if (g_log_level <= 1 && g_console_visible)
        fprintf(stdout, YELLOW "[BalatroUnsteamed] " RESET "%s\n", msg);
}

static void log_err(const char *msg) {
    if (g_console_visible)
        fprintf(stderr, RED "[BalatroUnsteamed] " RESET "%s\n", msg);
}

static void log_success(const char *msg) {
    if (g_console_visible)
        fprintf(stdout, CYAN "[BalatroUnsteamed] " RESET "%s\n", msg);
}

static void print_banner(void) {
    const char *colors[] = {RED, YELLOW, GREEN, CYAN, MAGENTA};
    const char *banner = "Balatro Unsteamed macOS by sam-k0 (ported)";
    int i;
    for (i = 0; banner[i]; i++) {
        fprintf(stdout, "%s%c", colors[i % 5], banner[i]);
    }
    fprintf(stdout, RESET "\n");
}

/* =========================================================================
 * Resolve Lua functions from the host process (LÖVE / LuaJIT)
 * ========================================================================= */

static int resolve_lua_functions(void) {
    void *h = RTLD_DEFAULT;

    #define RESOLVE(name) do {                                          \
        p_##name = (name##_fn)dlsym(h, #name);                         \
        if (!p_##name) {                                                \
            fprintf(stderr, "[BalatroUnsteamed] WARN: cannot resolve " #name "\n"); \
        }                                                               \
    } while(0)

    #define RESOLVE_REQUIRED(name) do {                                 \
        p_##name = (name##_fn)dlsym(h, #name);                         \
        if (!p_##name) {                                                \
            fprintf(stderr, "[BalatroUnsteamed] FATAL: cannot resolve " #name "\n"); \
            return 0;                                                   \
        }                                                               \
    } while(0)

    /* Required functions */
    RESOLVE_REQUIRED(lua_createtable);
    RESOLVE_REQUIRED(lua_setfield);
    RESOLVE_REQUIRED(lua_getfield);
    RESOLVE_REQUIRED(lua_pushcclosure);
    RESOLVE_REQUIRED(lua_pushboolean);
    RESOLVE_REQUIRED(lua_pushnumber);
    RESOLVE_REQUIRED(lua_pushstring);
    RESOLVE_REQUIRED(lua_pushnil);
    RESOLVE_REQUIRED(lua_settop);
    RESOLVE_REQUIRED(lua_gettop);
    RESOLVE_REQUIRED(luaL_checklstring);
    RESOLVE_REQUIRED(luaL_checkinteger);

    /* Optional functions */
    RESOLVE(lua_pushinteger);
    RESOLVE(lua_type);
    RESOLVE(lua_isstring);
    RESOLVE(lua_tolstring);
    RESOLVE(lua_tonumber);
    RESOLVE(lua_toboolean);
    RESOLVE(luaL_checknumber);
    RESOLVE(luaL_error);
    RESOLVE(lua_rawset);
    RESOLVE(lua_rawseti);
    RESOLVE(lua_settable);

    #undef RESOLVE
    #undef RESOLVE_REQUIRED
    return 1;
}

/* =========================================================================
 * Helper to register a C function into the table on top of the Lua stack
 * ========================================================================= */

static void register_func(lua_State *L, const char *name, lua_CFunction fn) {
    lua_pushcfunction(L, fn);
    p_lua_setfield(L, -2, name);
}

/* =========================================================================
 * Stub implementations of luasteam functions
 *
 * These match the API that Balatro expects from luasteam.
 * Each returns fake success values so the game runs without Steam.
 * ========================================================================= */

/* --- Core lifecycle --- */

static int stub_init(lua_State *L) {
    log_success("luasteam.init() -> faking Steam initialization");
    p_lua_pushboolean(L, 1);
    return 1;
}

static int stub_shutdown(lua_State *L) {
    log_info("luasteam.shutdown()");
    (void)L;
    return 0;
}

static int stub_runCallbacks(lua_State *L) {
    /* Called every frame — don't log to avoid spam */
    (void)L;
    return 0;
}

/* --- User Stats / Achievements --- */

static int stub_setAchievement(lua_State *L) {
    const char *name = p_luaL_checklstring(L, 1, NULL);
    char buf[256];
    snprintf(buf, sizeof(buf), "setAchievement(\"%s\") -> faked", name ? name : "(null)");
    log_info(buf);
    p_lua_pushboolean(L, 1);
    return 1;
}

static int stub_getAchievement(lua_State *L) {
    const char *name = p_luaL_checklstring(L, 1, NULL);
    char buf[256];
    snprintf(buf, sizeof(buf), "getAchievement(\"%s\") -> true", name ? name : "(null)");
    log_info(buf);
    p_lua_pushboolean(L, 1); /* achieved */
    p_lua_pushboolean(L, 1); /* success */
    return 2;
}

static int stub_storeStats(lua_State *L) {
    log_info("storeStats() -> faked");
    p_lua_pushboolean(L, 1);
    return 1;
}

static int stub_getStatInt(lua_State *L) {
    p_luaL_checklstring(L, 1, NULL);
    log_info("getStatInt() -> 0");
    p_lua_pushboolean(L, 0);
    return 1;
}

static int stub_setStatInt(lua_State *L) {
    p_luaL_checklstring(L, 1, NULL);
    p_luaL_checkinteger(L, 2);
    log_info("setStatInt() -> faked");
    p_lua_pushboolean(L, 1);
    return 1;
}

static int stub_requestCurrentStats(lua_State *L) {
    log_info("requestCurrentStats() -> faked");
    p_lua_pushboolean(L, 1);
    return 1;
}

static int stub_resetAllStats(lua_State *L) {
    log_info("resetAllStats() -> faked");
    p_lua_pushboolean(L, 1);
    return 1;
}

/* --- User --- */

static int stub_getSteamID(lua_State *L) {
    log_info("getSteamID() -> returning fake ID");
    /* Return a plausible-looking Steam ID */
    p_lua_pushstring(L, "76561198000000000");
    return 1;
}

static int stub_getPlayerName(lua_State *L) {
    log_info("getPlayerName() -> \"Player\"");
    p_lua_pushstring(L, "Player");
    return 1;
}

/* --- Friends --- */

static int stub_activateGameOverlay(lua_State *L) {
    log_info("activateGameOverlay() -> no-op");
    (void)L;
    return 0;
}

static int stub_activateGameOverlayToWebPage(lua_State *L) {
    log_info("activateGameOverlayToWebPage() -> no-op");
    (void)L;
    return 0;
}

static int stub_setRichPresence(lua_State *L) {
    (void)L;
    return 0;
}

/* --- Apps / DLC --- */

static int stub_isDlcInstalled(lua_State *L) {
    log_info("isDlcInstalled() -> true");
    p_lua_pushboolean(L, 1);
    return 1;
}

static int stub_currentGameLanguage(lua_State *L) {
    log_info("currentGameLanguage() -> \"english\"");
    p_lua_pushstring(L, "english");
    return 1;
}

/* --- Generic stubs --- */

static int stub_noop(lua_State *L) {
    (void)L;
    return 0;
}

static int stub_return_true(lua_State *L) {
    p_lua_pushboolean(L, 1);
    return 1;
}

static int stub_return_false(lua_State *L) {
    p_lua_pushboolean(L, 0);
    return 1;
}

static int stub_return_nil(lua_State *L) {
    p_lua_pushnil(L);
    return 1;
}

static int stub_return_zero(lua_State *L) {
    p_lua_pushnumber(L, 0);
    return 1;
}

static int stub_return_empty_string(lua_State *L) {
    p_lua_pushstring(L, "");
    return 1;
}

/* =========================================================================
 * Build the standalone stub module (fallback when Original.so is absent)
 *
 * Creates the full Lua table structure that Balatro expects from luasteam.
 * ========================================================================= */

static void build_standalone_module(lua_State *L) {
    /* Main luasteam table */
    lua_newtable(L);

    /* Core lifecycle functions */
    register_func(L, "init",            stub_init);
    register_func(L, "shutdown",        stub_shutdown);
    register_func(L, "runCallbacks",    stub_runCallbacks);

    /* Also register PascalCase variants (newer luasteam uses these) */
    register_func(L, "Init",            stub_init);
    register_func(L, "Shutdown",        stub_shutdown);
    register_func(L, "RunCallbacks",    stub_runCallbacks);

    /* --- userStats sub-table --- */
    lua_newtable(L);
    register_func(L, "setAchievement",      stub_setAchievement);
    register_func(L, "getAchievement",      stub_getAchievement);
    register_func(L, "storeStats",          stub_storeStats);
    register_func(L, "getStatInt",          stub_getStatInt);
    register_func(L, "setStatInt",          stub_setStatInt);
    register_func(L, "requestCurrentStats", stub_requestCurrentStats);
    register_func(L, "resetAllStats",       stub_resetAllStats);
    /* PascalCase variants */
    register_func(L, "SetAchievement",      stub_setAchievement);
    register_func(L, "GetAchievement",      stub_getAchievement);
    register_func(L, "StoreStats",          stub_storeStats);
    register_func(L, "GetStatInt",          stub_getStatInt);
    register_func(L, "GetStatInt32",        stub_getStatInt);
    register_func(L, "SetStatInt",          stub_setStatInt);
    register_func(L, "SetStatInt32",        stub_setStatInt);
    register_func(L, "RequestCurrentStats", stub_requestCurrentStats);
    register_func(L, "ResetAllStats",       stub_resetAllStats);
    register_func(L, "GetAchievementAndUnlockTime", stub_getAchievement);
    p_lua_setfield(L, -2, "userStats");

    /* Also register as UserStats (PascalCase) */
    lua_newtable(L);
    register_func(L, "SetAchievement",      stub_setAchievement);
    register_func(L, "GetAchievement",      stub_getAchievement);
    register_func(L, "StoreStats",          stub_storeStats);
    register_func(L, "GetStatInt32",        stub_getStatInt);
    register_func(L, "SetStatInt32",        stub_setStatInt);
    register_func(L, "RequestCurrentStats", stub_requestCurrentStats);
    register_func(L, "ResetAllStats",       stub_resetAllStats);
    register_func(L, "GetAchievementAndUnlockTime", stub_getAchievement);
    p_lua_setfield(L, -2, "UserStats");

    /* --- user sub-table --- */
    lua_newtable(L);
    register_func(L, "getSteamID",    stub_getSteamID);
    register_func(L, "GetSteamID",    stub_getSteamID);
    register_func(L, "getPlayerName", stub_getPlayerName);
    p_lua_setfield(L, -2, "user");

    /* Also as User */
    lua_newtable(L);
    register_func(L, "GetSteamID",    stub_getSteamID);
    p_lua_setfield(L, -2, "User");

    /* --- friends sub-table --- */
    lua_newtable(L);
    register_func(L, "activateGameOverlay",         stub_activateGameOverlay);
    register_func(L, "activateGameOverlayToWebPage", stub_activateGameOverlayToWebPage);
    register_func(L, "setRichPresence",             stub_setRichPresence);
    register_func(L, "ActivateGameOverlay",         stub_activateGameOverlay);
    register_func(L, "ActivateGameOverlayToWebPage", stub_activateGameOverlayToWebPage);
    register_func(L, "SetRichPresence",             stub_setRichPresence);
    register_func(L, "GetFriendPersonaName",        stub_return_empty_string);
    p_lua_setfield(L, -2, "friends");

    lua_newtable(L);
    register_func(L, "ActivateGameOverlay",         stub_activateGameOverlay);
    register_func(L, "ActivateGameOverlayToWebPage", stub_activateGameOverlayToWebPage);
    register_func(L, "SetRichPresence",             stub_setRichPresence);
    register_func(L, "GetFriendPersonaName",        stub_return_empty_string);
    p_lua_setfield(L, -2, "Friends");

    /* --- apps sub-table --- */
    lua_newtable(L);
    register_func(L, "isDlcInstalled",         stub_isDlcInstalled);
    register_func(L, "IsDlcInstalled",         stub_isDlcInstalled);
    register_func(L, "currentGameLanguage",    stub_currentGameLanguage);
    register_func(L, "GetCurrentGameLanguage", stub_currentGameLanguage);
    p_lua_setfield(L, -2, "apps");

    lua_newtable(L);
    register_func(L, "IsDlcInstalled",         stub_isDlcInstalled);
    register_func(L, "GetCurrentGameLanguage", stub_currentGameLanguage);
    p_lua_setfield(L, -2, "Apps");

    /* --- extra sub-table (utility) --- */
    lua_newtable(L);
    register_func(L, "parseUint64", stub_return_zero);
    register_func(L, "ParseUint64", stub_return_zero);
    p_lua_setfield(L, -2, "extra");

    lua_newtable(L);
    register_func(L, "ParseUint64", stub_return_zero);
    p_lua_setfield(L, -2, "Extra");
}

/* =========================================================================
 * Override functions in the table returned by the original luaopen_luasteam.
 * This is used in hybrid mode: load Original.so for the full table,
 * then patch the Steam-dependent functions with our stubs.
 * ========================================================================= */

static void override_in_subtable(lua_State *L, const char *subtable,
                                  const char *fname, lua_CFunction fn) {
    /* L[-1] is the main luasteam table */
    p_lua_getfield(L, -1, subtable);
    if (!lua_isnil(L, -1)) {
        register_func(L, fname, fn);
    }
    lua_pop(L, 1);
}

static void apply_hook_overrides(lua_State *L) {
    /* L[-1] is the luasteam table */

    /* Core functions */
    register_func(L, "init",         stub_init);
    register_func(L, "Init",         stub_init);
    register_func(L, "shutdown",     stub_shutdown);
    register_func(L, "Shutdown",     stub_shutdown);
    register_func(L, "runCallbacks", stub_runCallbacks);
    register_func(L, "RunCallbacks", stub_runCallbacks);

    /* userStats overrides */
    const char *us_variants[] = {"userStats", "UserStats", NULL};
    for (int i = 0; us_variants[i]; i++) {
        override_in_subtable(L, us_variants[i], "setAchievement",      stub_setAchievement);
        override_in_subtable(L, us_variants[i], "SetAchievement",      stub_setAchievement);
        override_in_subtable(L, us_variants[i], "getAchievement",      stub_getAchievement);
        override_in_subtable(L, us_variants[i], "GetAchievement",      stub_getAchievement);
        override_in_subtable(L, us_variants[i], "storeStats",          stub_storeStats);
        override_in_subtable(L, us_variants[i], "StoreStats",          stub_storeStats);
        override_in_subtable(L, us_variants[i], "getStatInt",          stub_getStatInt);
        override_in_subtable(L, us_variants[i], "GetStatInt32",        stub_getStatInt);
        override_in_subtable(L, us_variants[i], "setStatInt",          stub_setStatInt);
        override_in_subtable(L, us_variants[i], "SetStatInt32",        stub_setStatInt);
        override_in_subtable(L, us_variants[i], "requestCurrentStats", stub_requestCurrentStats);
        override_in_subtable(L, us_variants[i], "RequestCurrentStats", stub_requestCurrentStats);
    }

    /* user / User overrides */
    override_in_subtable(L, "user", "getSteamID", stub_getSteamID);
    override_in_subtable(L, "user", "GetSteamID", stub_getSteamID);
    override_in_subtable(L, "User", "GetSteamID", stub_getSteamID);
}

/* =========================================================================
 * Try to find and load Original.so (the real luasteam, renamed)
 * ========================================================================= */

typedef int (*luaopen_fn)(lua_State *L);

static void *try_load_original(const char *search_dir) {
    char path[4096];
    const char *names[] = {
        "Original.so", "Original.dylib",
        "original.so", "original.dylib",
        "luasteam_original.so", "luasteam_original.dylib",
        NULL
    };

    for (int i = 0; names[i]; i++) {
        snprintf(path, sizeof(path), "%s/%s", search_dir, names[i]);
        void *handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        if (handle) {
            char buf[512];
            snprintf(buf, sizeof(buf), "Loaded original library from: %s", path);
            log_success(buf);
            return handle;
        }
    }
    return NULL;
}

/* =========================================================================
 * Get the directory of the current module (our .so file)
 * ========================================================================= */

static const char *get_module_dir(void) {
    static char dir[4096] = {0};
    if (dir[0]) return dir;

    Dl_info info;
    if (dladdr((void*)get_module_dir, &info) && info.dli_fname) {
        strncpy(dir, info.dli_fname, sizeof(dir) - 1);
        char *slash = strrchr(dir, '/');
        if (slash) *slash = '\0';
    } else {
        /* Fallback to cwd */
        if (!getcwd(dir, sizeof(dir))) {
            strcpy(dir, ".");
        }
    }
    return dir;
}

/* =========================================================================
 * Module entry point — called by Lua's require("luasteam")
 * ========================================================================= */

__attribute__((visibility("default")))
int luaopen_luasteam(lua_State *L) {
    print_banner();
    log_success("Loading BalatroUnsteamed macOS...");

    /* Step 1: Resolve Lua C API functions from the host process */
    if (!resolve_lua_functions()) {
        log_err("FATAL: Could not resolve Lua functions from host process!");
        log_err("Make sure you're running this with Balatro / LÖVE.");
        return 0;
    }
    log_success("Resolved Lua API functions from host process");

    /* Step 2: Try to load Original.so for hybrid mode */
    const char *mod_dir = get_module_dir();
    void *original_handle = try_load_original(mod_dir);

    if (original_handle) {
        /* --- HYBRID MODE --- */
        log_success("Hybrid mode: using Original.so with hook overrides");

        luaopen_fn orig_open = (luaopen_fn)dlsym(original_handle, "luaopen_luasteam");
        if (orig_open) {
            int ret = orig_open(L);
            if (ret > 0) {
                /* Original module table is on top of stack — override functions */
                apply_hook_overrides(L);
                log_success("Applied hook overrides to original module");
                log_success("BalatroUnsteamed loaded successfully (hybrid mode)!");
                return ret;
            }
            log_warn("Original luaopen_luasteam returned 0, falling back to standalone");
        } else {
            log_warn("Could not find luaopen_luasteam in Original.so, falling back to standalone");
        }
        dlclose(original_handle);
    }

    /* --- STANDALONE MODE --- */
    log_warn("Standalone mode: creating stub module (Original.so not found)");
    build_standalone_module(L);
    log_success("BalatroUnsteamed loaded successfully (standalone mode)!");
    return 1;
}
