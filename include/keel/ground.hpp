// SPDX-License-Identifier: MIT-0
// Ground that exists only with your mod: a cab, a deck, a room the player can be in when the game saves.
// While a save opens your mod has not built it yet, and in a game without your mod it never comes. So for the moment of
// saving the player stands somewhere the game knows, and a note next to their position in the save says where they
// really were. After loading they are back there as soon as your ground is.
//   keel::keep_on({.name = "my-deck",
//       .frame = [] { return deck ? std::optional(keel::frame_of(deck)) : std::nullopt; },
//       .spot = [](auto&, keel::Vector at) { return at.z > 0 && at.z < 300 ? std::optional(at) : std::nullopt; },
//       .leave = [](auto& body) { return keel::teleport(body, safe_place()); }});
#pragma once
#include <cstdio>
#include <keel/math.hpp>
#include <keel/world.hpp>
#include <list>
#include <locale>
#include <optional>
#include <sstream>

namespace keel {
struct Frame { // where something is and how it is turned
    Vector origin;
    Rotator turn;
    Vector in(Vector world) const { return math::unrotate(math::operator-(world, origin), turn); }
    Vector out(Vector local) const { return math::operator+(origin, math::rotate(local, turn)); }
};
inline Frame frame_of(const Object& o) { return {location(o), rotation(o)}; }

struct Ground {
    // Goes into saved games, so never change it. Without spaces and quotes, and not one that another mod may use.
    std::string name;
    // What the ground moves with. Empty as long as nobody can stand on it.
    std::function<std::optional<Frame>()> frame;
    // The middle of the player's body, in the space of the frame. Returns where they should be after loading: mostly
    // the same place. Empty: they are not on this ground.
    std::function<std::optional<Vector>(const Object& body, Vector at)> spot;
    // Puts them where the game has a floor without your mod. False if there was no room.
    std::function<bool(const Object& body)> leave;
    // They are back after loading. May be left out.
    std::function<void(const Object& body)> back = {};
};

namespace detail {
struct Note { // the tag on the player that is saved with their position
    static constexpr const char* Mark = "KeelGround";
    std::string name;
    Vector spot, left; // where they should be, and where they were put instead
    double yaw = 0, pitch = 0;
    bool stayed = false; // there was no room anywhere else
    std::string text() const {
        char b[200];
        snprintf(b, sizeof b, " %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %d", spot.x, spot.y, spot.z, left.x, left.y,
            left.z, yaw, pitch, stayed);
        return std::string(Mark) + " " + name + b;
    }
    static std::optional<Note> parse(const std::string& s) {
        std::istringstream in(s);
        in.imbue(std::locale::classic());
        std::string mark;
        Note n;
        in >> mark >> n.name >> n.spot.x >> n.spot.y >> n.spot.z >> n.left.x >> n.left.y >> n.left.z >> n.yaw >>
            n.pitch;
        if (!in || mark != Mark) return {};
        in >> n.stayed; // later versions may add more
        return n;
    }
};
class Grounds {
    static constexpr const char* Character = "BP_FirstPersonCharacter_New_C";
    std::list<Ground> all;
    const Ground* from = nullptr; // for the moment of saving: what the player was taken from, and where on it
    Object moved;
    Vector moved_at;
    Object known; // the body whose note was looked for
    std::optional<Note> waiting;
    float looking = 0, since = 0, searched = 1, patience = 0; // seconds
    bool hooked = false;

    static Object body() { // also while the player drives something or flies a drone
        auto p = player_pawn();
        return !p || p.is_a("VoyageCharacter") ? p : find_first(Character);
    }
    const Ground* find(const std::string& name) const {
        for (auto& g : all)
            if (g.name == name) return &g;
        return nullptr;
    }
    std::optional<Note> read(const Object& b) const {
        for (auto& t : b.get<std::vector<std::string>>("Tags"))
            if (auto n = Note::parse(t); n && find(n->name)) return n;
        return {};
    }
    void write(const Object& b, const Note* note) const { // instead of an older one
        std::vector<std::string> list;
        std::string mark, name;
        bool old = false;
        for (auto& t : b.get<std::vector<std::string>>("Tags"))
            if (std::istringstream in(t); in >> mark >> name && mark == Note::Mark && find(name))
                old = true; // also one that cannot be read
            else
                list.push_back(t);
        if (note) list.push_back(note->text());
        if (note || old) b.set("Tags", list);
    }
    static void put(const Object& b, Vector to) {
        if (!teleport(b, to)) move_to(b, to);
    }

public:
    void add(Ground g) {
        if (g.name.empty() || g.name.find_first_of(" \t\"\\,()") != std::string::npos)
            throw Error("a ground needs a name without spaces and quotes, not '" + g.name + "'");
        if (!g.frame || !g.spot || !g.leave) throw Error("the ground " + g.name + " needs frame, spot and leave");
        if (find(g.name)) throw Error("there are two grounds called " + g.name);
        all.push_back(std::move(g));
    }
    bool step_aside() { // true if the player stood on one of them
        auto b = body();
        if (!b || moved) return false;
        for (auto& g : all) {
            auto f = g.frame();
            if (!f) continue;
            auto at = f->in(location(b));
            auto spot = g.spot(b, at);
            if (!spot) continue;
            Rotator look = rotation(b);
            if (auto c = player_controller(); c && player_pawn() == b) look = c.call<Rotator>("GetControlRotation");
            moved = b;
            bool went = g.leave(b);
            if (went)
                from = &g, moved_at = at;
            else // the note helps all the same: whoever falls is picked up once the ground is there
                warn("there is no room to put the player for the moment of saving");
            Note n{g.name, *spot, f->in(location(b)), math::wrap_angle(look.yaw - f->turn.yaw),
                math::wrap_angle(look.pitch), !went};
            write(b, &n);
            return went;
        }
        if (!waiting) write(b, nullptr);
        return false;
    }
    void step_back() { // the note stays until the save is done: the game may not have read it yet
        if (moved && from)
            if (auto f = from->frame()) move_to(moved, f->out(moved_at));
        from = nullptr;
    }
    void saved() {
        step_back();
        if (moved) write(moved, nullptr);
        moved = {};
    }
    void forget() {
        moved = known = {};
        from = nullptr;
        waiting = {};
    }
    void tick(float dt) {
        if (!hooked && world()) {
            hooked = true;
            // the game has just read the place, and the next picture is not drawn yet
            if (load("/Game/Blueprints/BP_Base_Character.BP_Base_Character_C"))
                hook("BP_Base_Character_C.PersistTranform", [this](Call& c) {
                    if (from && c.self() == moved) step_back();
                });
        }
        if (!waiting) { // the game gives the player their tags back a little after it made them
            if (looking <= 0 && known) return;
            if ((since += dt) < .1f) return;
            looking -= since;
            searched += since;
            since = 0;
            auto b = player_pawn();
            if (b && !b.is_a("VoyageCharacter")) { // driving. To search the whole game takes a while
                if (known || searched < 1) return;
                searched = 0;
                b = find_first(Character);
            }
            if (!b) return;
            if (b != known) known = b, looking = 30;
            if (!(waiting = read(b))) return;
            patience = 120;
        }
        if (!known) return forget();
        auto g = find(waiting->name);
        auto f = g->frame();
        if (!f && (patience -= dt) > 0) return;
        auto b = known;
        if (!f) return waiting = {}, looking = 0, write(b, nullptr); // it is not here any more
        auto n = *waiting;
        waiting = {};
        looking = 0;
        write(b, nullptr);
        // they went somewhere else meanwhile. Who had to stay may have fallen into the sea
        if (math::distance(f->out(n.left), location(b)) > (n.stayed ? 5000 : 300)) return;
        put(b, f->out(n.spot));
        if (auto c = player_controller(); c && player_pawn() == b)
            c.call("SetControlRotation", Rotator{n.pitch, f->turn.yaw + n.yaw, 0});
        log("the player is back on " + n.name);
        if (g->back) g->back(b);
    }
};
} // namespace detail

// Say so once for every ground, in KEEL_MOD and after your own on_unload, whose floors must not go first.
inline void keep_on(Ground g) {
    static detail::Grounds* all;
    if (!all) {
        static detail::Grounds grounds;
        all = &grounds;
        on_world([](Object) { all->forget(); });
        on_save_write([] { all->step_aside(); });
        after_save([] { all->saved(); });
        on_tick([](float dt) { all->tick(dt); });
        on_unload([] { all->step_aside(); }); // the note waits on the player until the mod is back
    }
    all->add(std::move(g));
}
} // namespace keel
