// SPDX-License-Identifier: MIT-0
// Keys the player can choose, the mouse, and taking the controls for a while.
//   static keel::Key use{"keys.use", "E"};      // the setting, and what it is when there is none
//   keel::on_tick([](float) { if (use.pressed()) keel::log("used with " + use.name()); });
// Unlike keel::on_key, which takes a Windows key code, a Key follows the player's setting and knows the mouse, its
// wheel and controllers. Names are Unreal's: E, One, SpaceBar, LeftShift, LeftMouseButton, MouseScrollUp, F5.
#pragma once
#include <keel/keel.hpp>
#include <cstdlib>
#include <optional>

namespace keel {
class Key {
    std::string setting, fallback;
    bool ask(const char* fn) const {
        auto c = player_controller();
        return c && c.call<bool>(fn, name());
    }

public:
    Key(std::string setting_, std::string fallback_) : setting(std::move(setting_)), fallback(std::move(fallback_)) {}
    // The key in use now, for KeyHint and texts.
    std::string name() const {
        auto s = config(setting.c_str());
        return s.empty() ? fallback : s;
    }
    bool down() const { return ask("IsInputKeyDown"); }
    // In exactly this frame, so ask in on_tick. The wheel, MouseScrollUp and MouseScrollDown, only has pressed().
    bool pressed() const { return ask("WasInputKeyJustPressed"); }
    bool released() const { return ask("WasInputKeyJustReleased"); }
};

// How far the mouse moved in this frame: x to the right, y upwards. Works while an InputLock holds the view.
inline Vector2 mouse_delta() {
    auto c = player_controller();
    if (!c) return {};
    Invoke m(c, "GetInputMouseDelta");
    m.run();
    return {m.get<double>("DeltaX"), m.get<double>("DeltaY")};
}

// Takes the player's controls until it is destroyed, or the mod ends. Keys and mouse_delta() keep working for your mod.
//   static std::optional<keel::InputLock> lock;
//   lock.emplace();                                  // or lock.emplace(keel::InputLock::Move) to leave the view free
//   lock.reset();                                    // everything back
// It belongs to the player of the moment: after a map change it holds nothing any more, so take a new one.
class InputLock {
public:
    enum What {
        Move = 1, // walking
        Look = 2, // turning the view
        Act = 4,  // everything else the character listens to: interact, use, crouch
        All = 7
    };
    explicit InputLock(int what_ = All) : what(what_), controller(player_controller()), pawn(player_pawn()) {
        if (!controller) throw Error("there is no player whose controls could be taken");
        static bool registered;
        if (!registered) {
            registered = true;
            on_unload([] {
                for (auto l : all()) l->release();
            });
        }
        if (what & Move) controller.call("SetIgnoreMoveInput", true);
        if (what & Look) controller.call("SetIgnoreLookInput", true);
        if (what & Act && pawn) pawn.call("DisableInput", controller);
        all().push_back(this);
        // When the game closes, a lock in a static variable is destroyed after the engine. What is registered last runs
        // first, so this is registered once the lock is made.
        next_frame([] { std::atexit([] { closing = true; }); });
    }
    InputLock(const InputLock&) = delete;
    InputLock& operator=(const InputLock&) = delete;
    ~InputLock() {
        if (closing) return;
        attempt([&] { release(); });
        std::erase(all(), this);
    }

private:
    int what;
    Object controller, pawn;
    static inline bool closing = false;
    static std::vector<InputLock*>& all() {
        static auto& v = *new std::vector<InputLock*>; // never destroyed, see closing
        return v;
    }
    void release() {
        int w = what;
        what = 0;
        if (w & Act && pawn && controller) pawn.call("EnableInput", controller);
        if (w & Move && controller) controller.call("SetIgnoreMoveInput", false);
        if (w & Look && controller) controller.call("SetIgnoreLookInput", false);
    }
};
} // namespace keel
