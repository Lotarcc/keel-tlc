// Unreal Engine 5.8 (Shipping) object model and lookups. Offsets come from the engine's own headers compiled
// with Shipping flags; bind()/verify() check them against the running game before anything is modified.
#pragma once
#include "keel/keel_api.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace ue {
struct FName {
    uint32_t id = 0, num = 0;
    bool operator==(const FName&) const = default;
};
template <class T> struct TArray {
    T* data;
    int32_t num, max;
};
using FString = TArray<wchar_t>;

struct UClass;
struct UFunction;
struct FProperty;
struct FFrame;
struct UObject {
    void** vt;
    uint32_t flags;
    int32_t index;
    UClass* cls;
    FName name;
    UObject* outer;
};
struct UField : UObject {
    UField* next;
};
struct FFieldClass {
    void** vt;
    FName name;
};
struct FField {
    void** vt;
    FFieldClass* cls;
    void* owner;
    FField* next;
    FName name;
    uint32_t flags, pad;
};
struct FProperty : FField {
    int32_t array_dim, elem_size;
    uint64_t pflags;
    uint16_t rep_index;
    uint8_t rep_cond, pad1;
    int32_t offset;
    FProperty *link_next, *next_ref, *dtor_next, *ctor_next;
    FName rep_notify;
    // sub0: class/struct/enum
    union {
        struct {
            uint8_t field_size, byte_offset, byte_mask, field_mask;
        } b;
        void* sub0;
    };
    void* sub1; // array inner, enum
};
struct UStruct : UField {
    void* chain;
    int32_t chain_n, pad0;
    UStruct* super;
    UField* children;
    FProperty* props;
    int32_t size;
    int16_t align;
    uint16_t state;
    TArray<uint8_t> script;
    FProperty *prop_link, *ref_link, *dtor_link, *ctor_link;
    uint8_t pad1[0x20];
};
using ExecFn = void(__fastcall*)(void* ctx, FFrame& stack, void* result);
struct UFunction : UStruct {
    uint32_t fflags;
    uint8_t nparms, pad2;
    uint16_t parms_size, ret_offset, rpc, rpc_resp, pad3;
    FProperty* first_init;
    UFunction* graph;
    int32_t graph_off, pad4;
    ExecFn func;
};
struct UClass : UStruct {
    uint8_t pad2[0x28];
    uint32_t cflags, pad3;
    uint64_t cast;
    uint8_t pad4[0x30];
    UObject* cdo;
};
struct FOutParmRec {
    FProperty* prop;
    uint8_t* addr;
    FOutParmRec* next;
};
struct FFrame {
    void* vt;
    uint64_t out_flags;
    UFunction* node;
    UObject* object;
    uint8_t* code;
    uint8_t* locals;
    FProperty* recent;
    uint8_t *recent_addr, *recent_container;
    uint8_t flow[0x30];
    FFrame* prev;
    FOutParmRec* outs;
    FField* chain;
    UFunction* native;
    FFrame* tracking;
    bool array_failed, aborting;
    uint8_t pad[6];
};
static_assert(sizeof(UObject) == 0x28 && sizeof(FField) == 0x30 && sizeof(FProperty) == 0x80 && sizeof(FFrame) == 0xA8);
static_assert(offsetof(FProperty, offset) == 0x44 && offsetof(FProperty, sub0) == 0x70);
static_assert(offsetof(UStruct, super) == 0x40 && offsetof(UStruct, props) == 0x50 &&
              offsetof(UStruct, script) == 0x60 && sizeof(UStruct) == 0xB0);
static_assert(
    offsetof(UFunction, fflags) == 0xB0 && offsetof(UFunction, graph) == 0xC8 && offsetof(UFunction, func) == 0xD8);
static_assert(offsetof(UClass, cflags) == 0xD8 && offsetof(UClass, cdo) == 0x118);
static_assert(offsetof(FFrame, node) == 0x10 && offsetof(FFrame, prev) == 0x78 && offsetof(FFrame, native) == 0x90 &&
              offsetof(FFrame, aborting) == 0xA1);

struct ObjItem {
    int64_t flags_ref;
    UObject* obj;
    int32_t serial, cluster;
};
struct ObjArray {
    ObjItem** chunks;
    int32_t num, max, nchunks, maxchunks;
};

enum : uint64_t {
    CPF_Parm = 0x80,
    CPF_Out = 0x100,
    CPF_ZeroCtor = 0x200,
    CPF_Return = 0x400,
    CPF_Pod = 0x40000000,
    CPF_NoDtor = 0x1000000000
};
enum : uint32_t { FUNC_Native = 0x400, FUNC_HasOut = 0x400000 };
enum : uint32_t { RF_CDO = 0x10, RF_Archetype = 0x20, RF_NotReady = 0x400 | 0x1000 | 0x8000 | 0x10000 };
enum : uint32_t { IF_Dead = (1u << 21) | (1u << 28) | (1u << 31) };
enum : uint8_t { EX_Return = 0x04, EX_Nothing = 0x0B, EX_EndParms = 0x16 };
enum { VT_ProcessEvent = 74, VT_Callspace = 75, VT_EngineTick = 92 };
enum { PV_Export = 28, PV_Import = 29, PV_Copy = 30, PV_Destroy = 39, PV_Init = 42 };

struct Globals {
    uint8_t** names = nullptr;
    ObjArray* objects = nullptr;
    ExecFn* natives = nullptr;
};
extern Globals g;
extern uint32_t game_thread; // 0 until the first tick

// Finds the engine's globals by their structure (no byte patterns). False while the engine is still starting.
bool discover(uint8_t* module, std::string& why);
// Static checks that this build matches the expected layout. Must pass before anything is patched.
bool verify(std::string& why);
bool in_code(const void*); // inside the game executable's code
// First tick: proves ProcessEvent and name conversion work.
bool self_test(std::string& why);
UObject* game_engine();

std::string str(FName);
bool find_name(std::string_view, FName&); // game thread; creates the name if new
std::string path(const UObject*);
bool is_a(const UStruct* cls, FName name);
KeelObj handle(UObject*);
bool alive(const KeelObj&);
void each_object(const std::function<bool(UObject*)>& visit); // return false to stop
UObject* find_object(std::string_view path);
UClass* find_class(std::string_view name);
// "Class.Function", "Class:Function" or "/Script/Pkg.Class:Function"
struct FuncSpec {
    std::string text, cls, func;
    bool full = false;
    FName id{}, cls_id{};
    bool parse(std::string_view);
    bool match(const UFunction*) const;
};
UFunction* find_function(const FuncSpec&);
UFunction* find_function(UObject*, std::string_view name);
FProperty* find_prop(const UStruct*, std::string_view name);
std::string prop_type(const FProperty*);

void prop_init(FProperty*, void* value);
void prop_destroy(FProperty*, void* value);
void prop_copy(FProperty*, void* dst, const void* src);
std::string text_get(FProperty*, const void* value);
bool text_set(FProperty*, void* value, std::string_view utf8);
void process_event(UObject*, UFunction*, void* params);
} // namespace ue
