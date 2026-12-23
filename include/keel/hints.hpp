// SPDX-License-Identifier: MIT-0
// Key hints in the game's own look: white key caps with a label, made of the game's own widgets.
//   static keel::KeyHint h{keel::KeyHint::Prompt};  h.show(960, 620, "Open the door", "E");  h.hide();
// Positions are for a screen 1080 high; screen_scale() converts to pixels. Call show() as often as you like, it only
// touches what changed. The hint goes away together with your mod.
#pragma once
#include <keel/keel.hpp>
#include <map>

namespace keel {
inline double screen_scale() {
    return Invoke(statics("WidgetLayoutLibrary"), "GetViewportScale")
        .set("WorldContextObject", world())
        .run()
        .get<double>();
}
inline Object key_picture(const std::string& key) { // the game has pictures for the mouse, Space, Shift and the like
    static std::map<std::string, std::string> all;
    if (all.empty())
        if (auto c = load("/Game/UI/PlatformInputs/DA_Platform_Config_Desktop.DA_Platform_Config_Desktop")) {
            auto t = c.get<std::string>("ButtonImages"); // ((Key, "/Script/Engine.Texture2D'path'"),...)
            for (size_t i = 0; (i = t.find("'/", i)) != t.npos;) {
                auto e = t.find('\'', i + 1), comma = t.rfind(',', i), b = t.rfind('(', comma);
                if (e == t.npos || comma == t.npos || b == t.npos) break;
                all[t.substr(b + 1, comma - b - 1)] = t.substr(i + 1, e - i - 1);
                i = e;
            }
        }
    auto i = all.find(key);
    return i == all.end() ? Object{} : load(i->second);
}
class KeyHint {
public:
    // Row: label on the right, placed by its left end. Prompt: label below, placed by its middle
    enum Style { Row, Prompt };
    explicit KeyHint(Style s) : style(s) {}
    void show(double x, double y, const std::string& label, const std::string& key = {}, const std::string& key2 = {}) {
        if (!w) {
            create();
            now.clear();
            blank.clear();
            on = false;
        }
        if (auto all = label + '\n' + key + '\n' + key2; all != now) {
            now = all;
            text("DescriptionTB", label);
            cap("PrimaryRoot", "PrimaryKeyTB", "ButtonImage", key);
            cap("SecondaryRoot", "SecondaryKeyTB", "ButtonImageSecondary", key2);
        }
        if (x != at.x || y != at.y || !on) {
            at = {x, y};
            Invoke(w, "SetPositionInViewport").set("Position", at).set("bRemoveDPIScale", false).run();
        }
        if (!on) {
            on = true;
            visible(w, true);
        }
    }
    void hide() {
        if (on) {
            on = false;
            if (w) visible(w, false);
        }
    }
    void remove() {
        if (w) w.call("RemoveFromParent");
        w = {};
        on = false;
    }

private:
    Object w;
    Style style;
    std::string now;
    std::map<std::string, std::string> blank;
    Vector2 at{-1, -1};
    bool on = false;
    static void visible(const Object& o, bool v) { o.call("SetVisibility", v ? "SelfHitTestInvisible" : "Collapsed"); }
    Object part(const char* n) const { return w.has(n) ? w.get<Object>(n) : Object{}; }
    void text(const char* n, const std::string& s) const {
        if (auto o = part(n)) o.call("SetText", s);
    }
    void create() {
        auto cls =
            load(style == Row ? "/Game/UI/Game/Inputs/BP_ButtonInfoDetailed.BP_ButtonInfoDetailed_C"
                              : "/Game/UI/Game/Inputs/BP_ButtonInfoDetailed_Vertical.BP_ButtonInfoDetailed_Vertical_C");
        auto action = load("/Game/Game/Input/Character/IAV_Interact.IAV_Interact");
        if (!cls || !action) throw Error("the game's key hints are not where they used to be");
        w = own(Invoke(statics("WidgetBlueprintLibrary"), "Create")
                .set("WorldContextObject", world())
                .set("WidgetType", cls)
                .set("OwningPlayer", player_controller())
                .run()
                .get<Object>());
        if (!w) throw Error("cannot create a key hint");
        w.set("InputAction", action); // read by the game every frame: without one it crashes
        w.call("AddToViewport", 0);
        w.call("SetAlignmentInViewport", Vector2{style == Prompt ? 0.5 : 0, 0});
        if (auto e = part("DescriptionErrorTB")) visible(e, false);
    }
    void cap(const char* root, const char* label, const char* image, const std::string& key) {
        auto r = part(root);
        if (r) visible(r, !key.empty());
        if (key.empty()) return;
        auto i = part(image);
        auto p = i ? key_picture(key) : Object{};
        static const char* const digits[] = {
            "Zero", "One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight", "Nine"};
        std::string s = p ? "" : key.substr(0, 3);
        for (int d = 0; d < 10; ++d)
            if (key == digits[d]) s = std::to_string(d);
        text(label, s);
        if (i) {
            auto& plain = blank[image];
            if (plain.empty()) plain = i.get<std::string>("Brush"); /* the empty white cap */
            if (p)
                i.call("SetBrushFromTexture", p, false);
            else
                Invoke(i, "SetBrush").set("InBrush", plain).run();
        }
    }
};
} // namespace keel
