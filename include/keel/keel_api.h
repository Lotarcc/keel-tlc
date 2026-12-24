// SPDX-License-Identifier: MIT-0
// Keel mod ABI. Plain C so a mod can be built with any compiler. C++ mods normally use keel.hpp instead.
//
// The promise: within KEEL_API_VERSION 1 the KeelApi table only ever grows at its end, nothing in it changes meaning, and
// the other structs here never change. A mod built with an old SDK keeps working in a newer Keel. A mod that uses a newer
// function checks KEEL_HAS(api, function) first, or says keel = <version> in its mod.ini.
// Everything except log() and post() must be called on the game thread; all callbacks already run there.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define KEEL_API_VERSION 1
#define KEEL_HAS(api, function) ((api)->size >= offsetof(KeelApi, function) + sizeof(void*))

#ifdef __cplusplus
extern "C" {
#endif

typedef struct KeelMod KeelMod;     // your mod
typedef struct KeelProp KeelProp;   // a reflected property (engine FProperty)
typedef struct KeelFrame KeelFrame; // an outgoing call being prepared

// Checked handle to an engine object. Safe to keep: alive() turns false once the object is destroyed.
typedef struct KeelObj {
    void* ptr;
    int32_t index;
    uint32_t name;
    uint32_t name_num;
    uint32_t reserved;
} KeelObj;

typedef struct KeelPropInfo {
    const char* type; // "FloatProperty", "StrProperty", ...
    int32_t offset, size, array_dim;
    uint8_t bool_mask; // bool only: mask inside the byte at the property address
    uint8_t is_param, is_out, is_return;
    uint64_t flags;
} KeelPropInfo;

typedef struct KeelCall { // passed to function hooks
    KeelObj self;
    void* function;
    int32_t post; // 0 before the original, 1 after
    int32_t skip; // set to 1 in a pre callback to not run the original
    void* internal[4];
} KeelCall;

typedef void (*KeelTickFn)(void* user, float dt);
typedef void (*KeelEventFn)(void* user);
typedef void (*KeelWorldFn)(void* user, KeelObj world);
typedef void (*KeelHookFn)(void* user, KeelCall* call);
typedef void (*KeelCommandFn)(void* user, const char* args, void (*print)(void* out, const char* text), void* out);

enum { KEEL_LOG_INFO = 0, KEEL_LOG_WARN = 1, KEEL_LOG_ERROR = 2 };
// never evaluate arguments (for wildcard/custom-thunk functions)
enum { KEEL_HOOK_NO_ARGS = 1 };
enum { KEEL_MOD_CTRL = 1, KEEL_MOD_SHIFT = 2, KEEL_MOD_ALT = 4 };
// on_key takes Windows key codes, and these two
enum { KEEL_KEY_WHEEL_UP = 0x100, KEEL_KEY_WHEEL_DOWN = 0x101 };
// KEEL_SAVE_BEGIN: the game was asked to save. KEEL_SAVE_WRITE: the last moment before it reads where the player is.
// KEEL_SAVE_END: the save is finished.
enum { KEEL_SAVE_BEGIN = 0, KEEL_SAVE_WRITE = 1, KEEL_SAVE_END = 2 };

typedef struct KeelApi {
    uint32_t size, version;
    // --- any thread
    void (*log)(KeelMod*, int level, const char* utf8);
    void (*post)(KeelMod*, KeelEventFn, void* user); // run once on the game thread
    // --- mod services
    void (*error)(KeelMod*, const char* utf8); // logs; too many in a short time suspends the mod
    const char* (*mod_dir)(KeelMod*);
    int (*config)(KeelMod*, const char* key, char* out, int cap);    // length or -1
    void (*state_set)(KeelMod*, const char* key, const char* value); // survives hot reload, not a restart
    int (*state_get)(KeelMod*, const char* key, char* out, int cap);
    // --- events
    uint64_t (*on_tick)(KeelMod*, KeelTickFn, void*);
    uint64_t (*on_world)(KeelMod*, KeelWorldFn, void*);
    uint64_t (*on_config)(KeelMod*, KeelEventFn, void*);
    uint64_t (*on_key)(KeelMod*, int vk, int modifiers, KeelEventFn, void*);
    uint64_t (*after)(KeelMod*, float seconds, KeelEventFn, void*);
    uint64_t (*command)(KeelMod*, const char* name, const char* help, KeelCommandFn, void*);
    // "Class.Function" or a full path. Binds as soon as the class is loaded, and again if it is reloaded.
    uint64_t (*hook)(KeelMod*, const char* function, KeelHookFn pre, KeelHookFn post, void*, int flags);
    void (*remove)(KeelMod*, uint64_t id);
    // --- raw code
    void* (*find_pattern)(const char* bytes); // "48 8B ?? 05"; NULL unless exactly one match
    int (*detour)(KeelMod*, void* address, void* replacement, void** original); // any thread may enter it
    // --- objects
    int (*alive)(KeelObj);
    KeelObj (*find)(const char* path);
    KeelObj (*find_first)(const char* class_name);                  // live instance, not a class default
    int (*find_all)(const char* class_name, KeelObj* out, int cap); // total count, may exceed cap
    KeelObj (*wrap)(void* object);
    KeelObj (*class_of)(KeelObj);
    KeelObj (*outer_of)(KeelObj);
    KeelObj (*class_default)(const char* class_name);
    int (*is_a)(KeelObj, const char* class_name);
    int (*obj_name)(KeelObj, char* out, int cap);
    int (*obj_path)(KeelObj, char* out, int cap);
    KeelObj (*world)(void);
    // --- properties
    KeelProp* (*prop)(KeelObj, const char* name, void** address);
    int (*prop_info)(KeelProp*, KeelPropInfo*);
    int (*prop_name)(KeelProp*, char* out, int cap);
    int (*text_get)(KeelProp*, const void* address, char* out, int cap); // any type, as text
    int (*text_set)(KeelProp*, void* address, const char* utf8);
    int (*array)(KeelProp*, const void* address, void** data, int* num, KeelProp** inner);
    // --- calls
    KeelFrame* (*call_begin)(KeelObj, const char* function);
    KeelProp* (*call_param)(KeelFrame*, int index, void** address); // -1 = return value
    KeelProp* (*call_param_named)(KeelFrame*, const char* name, void** address);
    int (*call_invoke)(KeelFrame*);
    void (*call_end)(KeelFrame*);
    KeelProp* (*hook_arg)(KeelCall*, int index, void** address); // -1 = return value
    KeelProp* (*hook_arg_named)(KeelCall*, const char* name, void** address);
    // --- lifetime
    // the engine will not unload it until release() or mod unload
    int (*keep)(KeelMod*, KeelObj);
    void (*release)(KeelMod*, KeelObj);
    // --- about this Keel
    const char* (*keel_version)(void); // "0.9.0"
    const char* (*game_build)(void);   // as the game shows it, "0.12.0.656598"; "" if unknown
    int (*on_game_thread)(void);
    // --- the player's settings and the mod's own files
    int (*config_set)(KeelMod*, const char* key, const char* value); // kept in keel\config, survives updates of the mod
    const char* (*data_dir)(KeelMod*); // a folder for the mod's own files, kept when it is updated
    void (*notify)(KeelMod*, const char* utf8, float seconds); // a short message on the screen
    // --- more events
    uint64_t (*on_save)(KeelMod*, int stage, KeelEventFn, void*);
    // --- clean-up: an actor, component or widget that goes away together with the mod, even after a crash
    int (*own)(KeelMod*, KeelObj);
    // --- other mods
    int (*mod_version)(const char* id, char* out, int cap); // length, or -1 when it is not running
    int (*provide)(
        KeelMod*, const char* name, int version, const void* table); // table: a struct of functions that stays put
    const void* (*request)(
        const char* name, int min_version); // NULL when nobody provides it. Ask again after a world change
    // --- more about properties
    KeelProp* (*field)(KeelProp* structure, void* address, const char* name, void** out); // a member of a struct value
    int (*member_name)(
        KeelProp* structure, int index, char* out, int cap); // the index-th member of a struct, -1 behind the last
    int (*type_text)(KeelProp*, char* out, int cap);         // "ObjectProperty<Actor>"
    int (*accepts)(KeelProp*, KeelObj);                      // may this object be stored there
    // --- since 0.9.2
    int (*disown)(KeelMod*, KeelObj); // it stays in the world when the mod goes. An empty object: all the mod owns
} KeelApi;

// These sizes are part of the promise.
#if defined(__cplusplus) && (defined(_M_X64) || defined(__x86_64__))
static_assert(sizeof(KeelObj) == 24 && sizeof(KeelPropInfo) == 32 && sizeof(KeelCall) == 72, "the Keel ABI changed");
#endif

// A mod exports:
//   uint32_t keel_mod_api(void);                              // return KEEL_API_VERSION
//   int      keel_mod_load(const KeelApi*, KeelMod*);         // 0 = ok
//   void     keel_mod_unload(void);                           // optional

#ifdef __cplusplus
}
#endif
