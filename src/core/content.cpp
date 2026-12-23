#include "content.h"
#include "engine.h"
#include "host.h"
#include "util.h"
#include "keel/keel.hpp"
#include <windows.h>
#include <winioctl.h>
#include <algorithm>
#include <filesystem>
#include <map>

namespace fs = std::filesystem;
using keel::Invoke;
using keel::Object;
namespace content {
// virtual functions of Object and AssetManager
enum { VT_PostLoad = 19, VT_Rename = 44, VT_GetPrimaryAssetId = 55, VT_RegisterPrimaryAsset = 154 };

// ---------------------------------------------------------------- text
std::vector<Section> parse(std::string_view t, std::vector<std::string>& errors) {
    std::vector<Section> r;
    int n = 0;
    if (t.starts_with("\xEF\xBB\xBF")) t.remove_prefix(3);
    auto bad = [&](const std::string& s) { errors.push_back("line " + std::to_string(n) + ": " + s); };
    while (!t.empty()) {
        size_t e = t.find('\n');
        auto raw = t.substr(0, e);
        t = e == t.npos ? std::string_view{} : t.substr(e + 1);
        ++n;
        auto l = util::trim(raw);
        if (l.empty() || l[0] == '#' || l[0] == ';') continue;
        if ((raw[0] == ' ' || raw[0] == '\t') && !r.empty() && !r.back().entries.empty()) {
            auto& v = r.back().entries.back().value;
            v += v.empty() ? "" : " ";
            v += l;
            continue;
        }
        if (l[0] == '[') {
            if (l.back() != ']') {
                bad("missing ]");
                continue;
            }
            auto h = util::trim(l.substr(1, l.size() - 2));
            size_t sp = h.find_first_of(" \t");
            Section s;
            s.kind = h.substr(0, sp);
            s.name = sp == h.npos ? "" : std::string(util::trim(h.substr(sp)));
            s.line = n;
            if (s.kind != "item" && s.kind != "skill" && s.kind != "object" && s.kind != "edit")
                bad("unknown section [" + s.kind + "], expected item, skill, object or edit");
            else if (s.name.empty())
                bad("[" + s.kind + "] needs a name");
            r.push_back(std::move(s));
            continue;
        }
        size_t q = l.find('=');
        if (q == l.npos || !q) {
            bad("expected key = value");
            continue;
        }
        if (r.empty()) {
            bad("a value outside any section");
            continue;
        }
        Entry x;
        x.add = l[q - 1] == '+';
        x.key = util::trim(l.substr(0, q - x.add));
        x.value = util::trim(l.substr(q + 1));
        x.line = n;
        if (x.key.empty())
            bad("expected key = value");
        else
            r.back().entries.push_back(std::move(x));
    }
    std::erase_if(r, [](auto& s) {
        return s.name.empty() || (s.kind != "item" && s.kind != "skill" && s.kind != "object" && s.kind != "edit");
    });
    return r;
}
std::string expand(std::string_view v, const std::function<std::string(const std::string&)>& resolve) {
    std::string r;
    for (size_t i = 0; i < v.size();) {
        if (v[i] != '@') {
            r += v[i++];
            continue;
        }
        if (++i < v.size() && v[i] == '@') {
            r += '@';
            ++i;
            continue;
        }
        std::string name;
        if (i < v.size() && v[i] == '"') {
            size_t e = v.find('"', i + 1);
            if (e == v.npos) throw keel::Error("missing closing quote after @");
            name = v.substr(i + 1, e - i - 1);
            i = e + 1;
        } else
            while (i < v.size() && (isalnum((unsigned char)v[i]) || strchr("_-./:", v[i]))) name += v[i++];
        if (name.empty()) throw keel::Error("@ needs a name after it");
        r += '"' + resolve(name) + '"';
    }
    return r;
}

// ---------------------------------------------------------------- objects
struct Wait : keel::Error {
    using Error::Error;
}; // may still work out once more of the game is loaded
struct Item {
    std::string mod, file;
    std::wstring dir;
    Section s;
    Object obj;
    enum { New, Made, Done, Failed } state = New;
    std::string error;
};
static std::vector<Item> items;
static std::map<std::string, std::string> problems;
static double deadline;
static bool pending;
static std::map<std::string, Object> made;
static std::map<std::wstring, Object> textures;
static ue::UObject* raw(const Object& o) { return o ? (ue::UObject*)o.raw().ptr : nullptr; }
static Object transient() {
    static Object t;
    if (!t) t = keel::find("/Engine/Transient");
    return t;
}

// a handle includes the name, so the old one is no longer valid
static Object rename(const Object& o, const std::string& name) {
    if (keel::find(("/Engine/Transient." + name).c_str()))
        throw keel::Error("an object called " + name + " already exists");
    // no redirector, not a user edit
    auto u = raw(o);
    auto w = util::widen(name);
    ((bool (*)(ue::UObject*, const wchar_t*, ue::UObject*, uint32_t))u->vt[VT_Rename])(u, w.c_str(), nullptr, 0x34);
    if (ue::str(u->name) != name) throw keel::Error("the game did not accept the name " + name);
    return keel::keep(Object(ue::handle(u)));
}
static Object find_asset(const std::string& name) {
    if (auto i = made.find(name); i != made.end()) return i->second;
    if (name.starts_with("/")) {
        auto o = keel::statics("KismetSystemLibrary").call<Object>("LoadAsset_Blocking", name);
        if (!o) o = keel::find(name.c_str());
        return o ? keel::keep(o) : o;
    }
    // top-level objects only: their outer is a package
    ue::FName n;
    if (!ue::find_name(name, n)) return {};
    ue::UObject* r = nullptr;
    ue::each_object([&](ue::UObject* o) {
        if (!(o->name == n) || !o->outer || o->outer->outer || (o->flags & ue::RF_NotReady) || !o->cls ||
            ue::str(o->cls->name) == "ObjectRedirector")
            return true;
        r = o;
        return false;
    });
    return Object(ue::handle(r));
}
static Object texture(const Item& it, const std::string& rel) {
    if (rel.find("..") != rel.npos || rel.find(':') != rel.npos || fs::path(util::widen(rel)).has_root_path())
        throw keel::Error("texture paths must stay inside the mod folder: " + rel);
    fs::path p = fs::path(it.dir) / util::widen(rel);
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) throw keel::Error("no such file: " + rel);
    auto& t = textures[p.wstring()];
    if (t) return t;
    Object o = Invoke(keel::statics("KismetRenderingLibrary"), "ImportFileAsTexture2D")
                   .set("WorldContextObject", keel::world())
                   .set("Filename", util::narrow(p.wstring()))
                   .run()
                   .get<Object>();
    if (!o) throw keel::Error("cannot read the image " + rel);
    std::string n = "T_" + it.mod + "_" + rel;
    for (char& c : n)
        if (!isalnum((unsigned char)c)) c = '_';
    return t = rename(o, n);
}
static std::string resolve(const Item& it, const std::string& name) {
    auto ext = util::narrow(fs::path(util::widen(name)).extension().wstring());
    for (char& c : ext) c = (char)tolower(c);
    if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" || ext == ".bmp" || ext == ".exr" ||
        ext == ".hdr")
        return texture(it, name).path();
    auto o = find_asset(name);
    if (!o)
        throw Wait("nothing called " + name + " is loaded" +
                   (name[0] == '/' ? "" : "; if it exists, use its full path: @/Game/..."));
    return o.path();
}
static Entry* entry(Item& it, const char* key) {
    for (auto& e : it.s.entries)
        if (e.key == key) return &e;
    return nullptr;
}

static void make(Item& it) {
    if (it.s.kind == "edit") {
        it.obj = find_asset(it.s.name);
        if (!it.obj) throw Wait("nothing called " + it.s.name + " is loaded");
        keel::keep(it.obj);
        return;
    }
    for (char c : it.s.name)
        if (!isalnum((unsigned char)c) && c != '_') throw keel::Error("names may only have letters, digits and _");
    auto base = entry(it, "based_on"), cls = entry(it, "class");
    if (!base && !cls) throw keel::Error("needs based_on = <existing asset> or class = <class name>");
    auto clean = [](std::string s) { return s.starts_with('@') ? s.substr(1) : s; };
    Object from, type;
    if (base) {
        from = find_asset(clean(base->value));
        if (!from) throw Wait("nothing called " + base->value + " is loaded");
        type = from.cls();
        base->done = true;
    }
    if (cls) {
        auto want = clean(cls->value);
        auto d = keel::statics(want.c_str());
        auto c = d ? d.cls() : find_asset(want);
        if (!c || !c.is_a("Class")) throw Wait("no class called " + want + " is loaded");
        if (type && !(c == type)) throw keel::Error("class does not match based_on");
        type = c;
        cls->done = true;
    }
    if (find_asset(it.s.name))
        throw keel::Error(
            "the game already has something called " + it.s.name + "; use [edit " + it.s.name + "] to change it");
    auto o = keel::statics("GameplayStatics").call<Object>("SpawnObject", type, transient());
    if (!o) throw keel::Error("the game cannot create a " + type.name());
    o = rename(o, it.s.name);
    if (from)
        for (auto p = raw(type) ? ((ue::UClass*)raw(type))->prop_link : nullptr; p; p = p->link_next) {
            if (p->pflags & 0x202000) continue; // transient
            if (ue::prop_type(p) == "BoolProperty") {
                auto d = (uint8_t*)raw(o) + p->offset + p->b.byte_offset;
                auto s = (uint8_t*)raw(from) + p->offset + p->b.byte_offset;
                *d = (*d & ~p->b.field_mask) | (*s & p->b.field_mask);
            } else
                ue::prop_copy(p, (uint8_t*)raw(o) + p->offset, (uint8_t*)raw(from) + p->offset);
        }
    // or it would claim the original's identity
    if (o.has("PrimaryAssetNameOverride")) o.set("PrimaryAssetNameOverride", "None");
    it.obj = o;
    made[it.s.name] = o;
}
// Who set which property last, to tell people when two mods change the same thing. The later one wins, += adds up.
static std::map<std::pair<std::string, std::string>, std::string> setters;
static std::vector<std::string> clashes;
static void note_setter(const Item& it, const Entry& e) {
    if (e.add) return;
    auto& who = setters[{it.s.name, e.key}];
    if (!who.empty() && who != it.mod)
        clashes.push_back(it.s.name + ": " + e.key + " is set by " + who + " and then by " + it.mod + ", which wins");
    who = it.mod;
}
static void fill(Item& it, Entry& e) {
    void* a;
    auto p = keel::api->prop(it.obj.raw(), e.key.c_str(), &a);
    if (!p) throw keel::Error(it.obj.cls().name() + " has no property " + e.key);
    KeelPropInfo i;
    keel::api->prop_info(p, &i);
    std::string t = i.type, v = t == "TextProperty" || t == "StrProperty" || t == "NameProperty"
                                    ? e.value
                                    : expand(e.value, [&](auto& n) { return resolve(it, n); });
    if (e.add) {
        // a number: add to it
        if (t == "FloatProperty" || t == "DoubleProperty" || t == "IntProperty")
            v = std::to_string(atof(it.obj.get<std::string>(e.key.c_str()).c_str()) + atof(v.c_str()));
        else if (t == "ArrayProperty" || t == "MapProperty" || t == "SetProperty") {
            auto s = it.obj.get<std::string>(e.key.c_str());
            v = s.size() < 3 ? "(" + v + ")" : s.substr(0, s.size() - 1) + "," + v + ")";
        } else
            throw keel::Error("+= works on numbers and lists only");
    }
    if (!keel::api->text_set(p, a, v.c_str())) throw keel::Error("the value was not accepted");
    note_setter(it, e);
}
struct Id {
    uint64_t type, name;
    bool operator==(const Id&) const = default;
};
static Id own_id(ue::UObject* o) {
    Id id{};
    ((Id * (*)(ue::UObject*, Id*)) o->vt[VT_GetPrimaryAssetId])(o, &id);
    return id;
}
static bool id_slot_ok() { // compare with what the game itself says about assets it already lists
    static int ok = -1;
    if (ok >= 0) return ok;
    auto lib = keel::statics("KismetSystemLibrary");
    int tried = 0, same = 0;
    ue::FName base;
    if (!ue::find_name("PrimaryDataAsset", base)) return false;
    ue::each_object([&](ue::UObject* o) {
        if (!o->cls || (o->flags & (ue::RF_CDO | ue::RF_Archetype | ue::RF_NotReady)) || !ue::is_a(o->cls, base))
            return true;
        auto id = Invoke(lib, "GetPrimaryAssetIdFromObject").set("Object", Object(ue::handle(o))).run().get<Id>();
        if (!(uint32_t)id.type) return true;
        same += own_id(o) == id;
        return ++tried < 8;
    });
    if (!tried) return false;
    return ok = same == tried;
}
static void finish(Item& it) {
    if (it.s.kind == "edit") return;
    auto u = raw(it.obj);
    ((void (*)(ue::UObject*))u->vt[VT_PostLoad])(u);
    if (!it.obj.is_a("PrimaryDataAsset")) return;
    if (!id_slot_ok()) throw keel::Error("this game version lists assets differently, so it was not added");
    auto lib = keel::statics("KismetSystemLibrary");
    auto id = own_id(u);
    if (!(uint32_t)id.type || !(uint32_t)id.name) throw keel::Error("it has no asset type, so the game cannot list it");
    auto known = [&] {
        return Invoke(lib, "GetObjectFromPrimaryAssetId").set("PrimaryAssetId", id).run().get<Object>();
    };
    if (known()) throw keel::Error("the game already has an asset with this type and name");
    auto mgr = raw(keel::find_first("AssetManager"));
    if (!mgr) throw keel::Error("no asset manager");
    // borrowed for a well-formed empty record
    keel::detail::Frame f{keel::api->call_begin(keel::statics("AssetRegistryHelpers").raw(), "CreateAssetData")};
    void* data = nullptr;
    auto rp = f.f ? (ue::FProperty*)keel::api->call_param(f.f, -1, &data) : nullptr;
    if (!rp) throw keel::Error("this game version has no asset records");
    auto st = (ue::UStruct*)rp->sub0;
    auto put = [&](ue::UStruct* s, uint8_t* at, const char* n, const std::string& v) {
        auto p = ue::find_prop(s, n);
        if (!p) throw keel::Error(std::string("asset records have no ") + n);
        ue::find_name(v, *(ue::FName*)(at + p->offset));
    };
    put(st, (uint8_t*)data, "PackageName", "/Engine/Transient");
    put(st, (uint8_t*)data, "PackagePath", "/Engine");
    put(st, (uint8_t*)data, "AssetName", it.s.name);
    auto cp = ue::find_prop(st, "AssetClassPath");
    if (!cp) throw keel::Error("asset records have no class path");
    auto cls = it.obj.cls();
    put((ue::UStruct*)cp->sub0, (uint8_t*)data + cp->offset, "PackageName", cls.outer().path());
    put((ue::UStruct*)cp->sub0, (uint8_t*)data + cp->offset, "AssetName", cls.name());
    ((bool (*)(ue::UObject*, const Id&, const void*))mgr->vt[VT_RegisterPrimaryAsset])(mgr, id, data);
    if (!(known() == it.obj)) throw keel::Error("the game did not register it");
}

// ---------------------------------------------------------------- driving it
static void report(Item& it, int line, const std::string& what) {
    auto s = it.file + ":" + std::to_string(line) + " [" + it.s.kind + " " + it.s.name + "] " + what;
    it.error += (it.error.empty() ? "" : "; ") + what;
    auto& p = problems[it.mod];
    if (p.empty()) p = s;
    util::log(it.mod, KEEL_LOG_ERROR, s);
}
void add(const std::string& mod, const std::wstring& dir) {
    std::error_code ec;
    std::vector<fs::path> files;
    for (auto& f : fs::directory_iterator(fs::path(dir) / "content", ec))
        if (f.path().extension() == ".ini") files.push_back(f.path());
    std::sort(files.begin(), files.end());
    for (auto& f : files) {
        std::vector<std::string> errors;
        auto name = util::narrow(f.filename().wstring());
        for (auto& s : parse(util::read_file(f.wstring()), errors)) {
            Item it;
            it.mod = mod;
            it.file = name;
            it.dir = dir;
            it.s = std::move(s);
            items.push_back(std::move(it));
            pending = true;
        }
        for (auto& e : errors) {
            util::log(mod, KEEL_LOG_ERROR, name + " " + e);
            auto& p = problems[mod];
            if (p.empty()) p = name + " " + e;
        }
    }
    deadline = 0;
}
void tick(double now) {
    static double next;
    if (!pending || now < next) return;
    next = now + 0.25;
    if (!keel::world()) return;
    if (!keel::find_first("AssetManager") || !transient()) return;
    if (!deadline) deadline = now + 15;
    // true: finished with it, one way or the other
    bool last = now >= deadline;
    auto attempt = [&](Item& it, int line, auto&& f) {
        bool done = true;
        host::Blame b(it.mod);
        if (!host::guard(nullptr, "content", [&] {
                try {
                    f();
                } catch (const Wait& e) {
                    if (last)
                        report(it, line, e.what());
                    else
                        done = false;
                } catch (const std::exception& e) { report(it, line, e.what()); }
            })) {
            it.state = Item::Failed;
            report(it, line, "crashed; see the log");
        }
        return done;
    };
    for (auto& it : items)
        if (it.state == Item::New && attempt(it, it.s.line, [&] { make(it); }) && it.state == Item::New)
            it.state = it.obj ? Item::Made : Item::Failed;
    int n = 0;
    pending = false;
    for (auto& it : items) {
        if (it.state == Item::New) pending = true;
        if (it.state != Item::Made) continue;
        bool all = true;
        for (auto& e : it.s.entries) {
            if (!e.done) e.done = attempt(it, e.line, [&] { fill(it, e); });
            all &= e.done;
            if (it.state == Item::Failed) break;
        }
        if (it.state == Item::Failed) continue;
        if (!all) {
            pending = true;
            continue;
        }
        bool ok = false;
        attempt(it, it.s.line, [&] {
            finish(it);
            ok = true;
        });
        it.state = ok && it.state != Item::Failed ? Item::Done : Item::Failed;
        n += ok;
    }
    if (n) util::log("content", KEEL_LOG_INFO, std::to_string(n) + " piece(s) of mod content are in the game");
}
std::string problem(const std::string& mod) {
    auto i = problems.find(mod);
    return i == problems.end() ? "" : i->second;
}
std::string conflicts() {
    std::string r;
    for (auto& c : clashes) r += c + "\n";
    return r;
}
std::string describe() {
    std::string r;
    for (auto& it : items)
        r += it.mod + "  " + it.s.kind + " " + it.s.name + "  " +
             (it.state == Item::Done        ? "ready"
                 : it.state == Item::Failed ? "failed"
                                            : "waiting") +
             (it.error.empty() ? "" : "  (" + it.error + ")") + (it.obj ? "  " + it.obj.path() : "") + "\n";
    return r.empty() ? "no content mods\n" : r;
}

// ---------------------------------------------------------------- cooked paks
static bool junction(const std::wstring& link, const std::wstring& target) {
    if (!CreateDirectoryW(link.c_str(), nullptr)) return false;
    HANDLE h = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        RemoveDirectoryW(link.c_str());
        return false;
    }
    std::wstring sub = L"\\??\\" + target;
    struct Data {
        DWORD tag;
        WORD len, pad, sub_at, sub_len, name_at, name_len;
        wchar_t text[1];
    };
    std::vector<uint8_t> b(sizeof(Data) + (sub.size() + target.size() + 2) * 2);
    auto d = (Data*)b.data();
    d->tag = IO_REPARSE_TAG_MOUNT_POINT;
    d->sub_len = (WORD)(sub.size() * 2);
    d->name_at = d->sub_len + 2;
    d->name_len = (WORD)(target.size() * 2);
    memcpy(d->text, sub.c_str(), d->sub_len + 2);
    memcpy((char*)d->text + d->name_at, target.c_str(), d->name_len + 2);
    d->len = 8 + d->name_at + d->name_len + 2;
    DWORD n;
    bool ok = DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, d, 8 + d->len, nullptr, 0, &n, nullptr);
    CloseHandle(h);
    if (!ok) RemoveDirectoryW(link.c_str());
    return ok;
}
void link_paks(const std::wstring& root, const std::set<std::wstring>& mods) {
    std::error_code ec;
    fs::path paks = fs::path(root).parent_path().parent_path().parent_path() / "Content" / "Paks";
    if (!fs::is_directory(paks, ec)) return;
    fs::path ours = paks / "~keel";
    // last session's links; RemoveDirectory takes away the link, never what it points to
    if (fs::is_directory(ours, ec)) {
        std::vector<fs::path> old;
        for (auto& d : fs::directory_iterator(ours, ec))
            if (GetFileAttributesW(d.path().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) old.push_back(d.path());
        for (auto& d : old) { // one that is right stays: the engine may be looking at this moment
            auto name = d.filename().wstring();
            if (!mods.count(name) || !fs::equivalent(d, fs::path(root) / "mods" / name / "paks", ec))
                RemoveDirectoryW(d.c_str());
        }
    }
    for (auto& m : mods) {
        fs::path from = fs::path(root) / "mods" / m / "paks";
        if (!fs::is_directory(from, ec)) continue;
        fs::create_directory(ours, ec);
        bool ok = fs::equivalent(ours / m, from, ec) || junction((ours / m).wstring(), from.make_preferred().wstring());
        util::log(util::narrow(m), ok ? KEEL_LOG_INFO : KEEL_LOG_ERROR,
            ok ? "paks linked" : "its paks folder could not be linked");
        if (!ok) problems[util::narrow(m)] = "its paks folder could not be linked";
        // the game skips such a pak without a word
        for (auto& f : fs::recursive_directory_iterator(from, ec))
            if (f.path().extension() == ".pak" && !(fs::exists(fs::path(f.path()).replace_extension(".utoc"), ec) &&
                                                      fs::exists(fs::path(f.path()).replace_extension(".ucas"), ec))) {
                auto why = util::narrow(f.path().filename().wstring()) +
                           " needs its .utoc and .ucas files next to it, the game ignores it";
                util::log(util::narrow(m), KEEL_LOG_ERROR, why);
                problems[util::narrow(m)] = why;
            }
    }
    RemoveDirectoryW(ours.c_str()); // only succeeds when empty
}
} // namespace content
