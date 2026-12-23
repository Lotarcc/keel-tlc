// SPDX-License-Identifier: MIT-0
// Small things most mods need: settings with a type, colours, materials and sounds.
//   static keel::Setting<double> speed{"speed.travel", 600};
//   keel::on_tick([](float dt) { x += speed * dt; });            // follows the settings page at once
//   auto paint = keel::material("/Game/X/M_Paint.M_Paint", {{"ColorTint", keel::hex("#d08020")}, {"Metallic", 0.2}});
//   keel::play(keel::load("/Game/X/Click.Click"), keel::location(button));
#pragma once
#include <keel/keel.hpp>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <utility>

namespace keel {
// "#rrggbb" or "#rrggbbaa", as a colour picker shows it, in the linear form the engine calculates with.
// Empty if the text is something else.
inline std::optional<Color> parse_hex(std::string_view s) {
    if (s.starts_with('#')) s.remove_prefix(1);
    if (s.size() != 6 && s.size() != 8) return {};
    int v[8]{};
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        v[i] = c >= '0' && c <= '9'   ? c - '0'
               : c >= 'a' && c <= 'f' ? c - 'a' + 10
               : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                      : -1;
        if (v[i] < 0) return {};
    }
    auto part = [&](int i) { return (v[i] * 16 + v[i + 1]) / 255.0; };
    auto linear = [](double x) { return (float)(x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4)); };
    return Color{linear(part(0)), linear(part(2)), linear(part(4)), s.size() == 8 ? (float)part(6) : 1.f};
}
inline Color hex(std::string_view s) {
    if (auto c = parse_hex(s)) return *c;
    throw Error("'" + std::string(s) + "' is not a colour like #d08020");
}

// One of the player's settings: reads like a plain value and is always the current one. T: bool, double, float, int,
// std::string or keel::Color. Cheap enough for every frame: the text is only read again when it changed.
// The fallback counts when neither settings.ini nor the player says anything, or the text makes no sense.
template <class T> class Setting {
    static_assert(std::is_same_v<T, bool> || std::is_same_v<T, double> || std::is_same_v<T, float> ||
                      std::is_same_v<T, int> || std::is_same_v<T, std::string> || std::is_same_v<T, Color>,
        "a setting is a bool, double, float, int, std::string or keel::Color");
    std::string key;
    T fallback;
    mutable T now;
    mutable std::string text;
    mutable bool known = false;
    T read() const {
        if constexpr (std::is_same_v<T, bool>)
            return config_bool(key.c_str(), fallback);
        else if constexpr (std::is_arithmetic_v<T>)
            return (T)config_num(key.c_str(), fallback);
        else if constexpr (std::is_same_v<T, Color>) {
            if (text.empty()) return fallback;
            if (auto c = parse_hex(text)) return *c;
            return detail::odd_value(key.c_str(), text, "a colour like #d08020"), fallback;
        } else
            return config(key.c_str(), fallback);
    }

public:
    Setting(std::string key_, T fallback_) : key(std::move(key_)), fallback(fallback_), now(std::move(fallback_)) {}
    const T& get() const {
        char b[128];
        int n = api->config(self, key.c_str(), b, (int)sizeof b);
        if (n >= (int)sizeof b) {
            auto s = config(key.c_str());
            if (!known || s != text) text = std::move(s), known = true, now = read();
        } else if (std::string_view s{b, n < 0 ? 0 : (size_t)n}; !known || s != text)
            text = s, known = true, now = read();
        return now;
    }
    operator const T&() const { return get(); }
    const T* operator->() const { return &get(); }
    // For good, as if the player had changed it on the settings page.
    void set(const T& v) const {
        if constexpr (std::is_same_v<T, bool>)
            set_config(key.c_str(), v ? "true" : "false");
        else if constexpr (std::is_same_v<T, Color>) {
            auto part = [](float x) { // back to what the colour picker shows
                x = x < 0 ? 0 : x > 1 ? 1 : x;
                return (int)std::lround(255 * (x <= 0.0031308f ? x * 12.92 : 1.055 * std::pow(x, 1 / 2.4) - 0.055));
            };
            char b[16];
            snprintf(b, sizeof b, "#%02x%02x%02x", part(v.r), part(v.g), part(v.b));
            std::string s = b;
            if (v.a < 1) snprintf(b, sizeof b, "%02x", (int)std::lround(255 * (v.a < 0 ? 0 : v.a))), s += b;
            set_config(key.c_str(), s);
        } else if constexpr (std::is_arithmetic_v<T>) {
            char b[32];
            snprintf(b, sizeof b, "%.9g", (double)v);
            set_config(key.c_str(), b);
        } else
            set_config(key.c_str(), v);
    }
};

// What a material can be told: a number, a colour or a texture.
class MaterialValue {
public:
    MaterialValue(double v) : kind(Number), number(v) {}
    MaterialValue(Color v) : kind(Tint), tint(v) {}
    MaterialValue(Object v) : kind(Picture), picture(v) {}
    void apply(const Object& m, const char* name) const {
        if (kind == Number)
            m.call("SetScalarParameterValue", name, number);
        else if (kind == Tint)
            m.call("SetVectorParameterValue", name, tint);
        else
            m.call("SetTextureParameterValue", name, picture);
    }

private:
    enum { Number, Tint, Picture } kind;
    double number = 0;
    Color tint;
    Object picture;
};
using MaterialValues = std::initializer_list<std::pair<const char*, MaterialValue>>;
// Changes a material made by material(). A name the material does not have is ignored by the engine without a word.
inline void set_material(const Object& m, MaterialValues values) {
    for (auto& [name, v] : values) v.apply(m, name);
}
// Your own version of one of the game's materials. It stays loaded until the mod ends, so make each one once and share
// it.
inline Object material(const Object& parent, MaterialValues values = {}) {
    if (!parent) throw Error("there is no material to make a version of");
    auto m = Invoke(statics("KismetMaterialLibrary"), "CreateDynamicMaterialInstance")
                 .set("WorldContextObject", world())
                 .set("Parent", parent)
                 .set("CreationFlags", 1) // Transient: belongs to no map, so it survives a map change
                 .run()
                 .get<Object>();
    if (!m) throw Error("cannot make a version of " + parent.path());
    set_material(m, values);
    return keep(m);
}
inline Object material(const std::string& parent, MaterialValues values = {}) {
    auto p = load(parent);
    if (!p) throw Error("there is no material " + parent);
    return material(p, values);
}

// Plays a sound once, at a place in the world or, without one, in the player's ears. Sounds come from keel::load.
// A missing sound is not worth stopping for: nothing happens then.
inline void play(const Object& sound, Vector at, double volume = 1, double pitch = 1) {
    if (!sound) return;
    Invoke(statics("GameplayStatics"), "PlaySoundAtLocation")
        .set("WorldContextObject", world())
        .set("Sound", sound)
        .set("Location", at)
        .set("VolumeMultiplier", volume)
        .set("PitchMultiplier", pitch)
        .run();
}
inline void play(const Object& sound, double volume = 1, double pitch = 1) {
    if (!sound) return;
    Invoke(statics("GameplayStatics"), "PlaySound2D")
        .set("WorldContextObject", world())
        .set("Sound", sound)
        .set("VolumeMultiplier", volume)
        .set("PitchMultiplier", pitch)
        .set("bIsUISound", true)
        .run();
}
// A sound that hangs on something and follows how hard it works: motors, wind, a horn that is held down.
//   keel::SoundLoop motor{keel::load("/Game/X/Motor_Loop.Motor_Loop"), cart};
//   motor.set(speed / top_speed, 0.8 + 0.3 * speed / top_speed);         // every frame; 0 fades it out
class SoundLoop {
    Object c;
    double volume = 0, pitch = 1;

public:
    SoundLoop() = default;
    // on: an actor or a component. A missing sound gives a silent loop.
    SoundLoop(const Object& sound, const Object& on) {
        if (!sound) return;
        c = own(Invoke(statics("GameplayStatics"), "SpawnSoundAttached")
                .set("Sound", sound)
                .set("AttachToComponent", on.is_a("Actor") ? on.get<Object>("RootComponent") : on)
                .set("bStopWhenAttachedToDestroyed", true)
                .set("VolumeMultiplier", 0.0)
                .set("PitchMultiplier", 1.0)
                .run()
                .get<Object>());
        if (c) c.call("Stop");
    }
    void set(double volume_, double pitch_ = 1) {
        if (!c) return;
        if (volume_ < 0.01) {
            if (volume > 0) c.call("FadeOut", 0.25, 0.0, "Linear");
            volume = 0;
            return;
        }
        bool start = volume == 0 || !c.call<bool>("IsPlaying");
        if (start) c.call("Play", 0.0);
        if (start || std::abs(volume_ - volume) > 0.01 || std::abs(pitch_ - pitch) > 0.005) {
            c.call("SetVolumeMultiplier", volume_);
            c.call("SetPitchMultiplier", pitch_);
            volume = volume_;
            pitch = pitch_;
        }
    }
    void stop() { set(0); }
    Object component() const { return c; }
};
} // namespace keel
