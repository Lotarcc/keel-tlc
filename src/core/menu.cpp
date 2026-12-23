// A Mods button in the main menu, and behind it pages made of the game's own widgets, so that they look and behave like
// the rest of the menu, with a gamepad too. The game's own buttons and screens are left alone.
#include "menu.h"
#include "host.h"
#include "keel/keel.hpp"
#include "keel/version.h"
#include "util.h"
#include <windows.h>
#include <algorithm>
#include <deque>

using keel::Invoke;
using keel::Object;
namespace menu {
#define WIDGET(n) "/Game/UI/Focusable/BP_Focusable" n ".BP_Focusable" n "_C"
enum Look { Button, Switch, Slider, List, Looks };
static const char* const WIDGETS[Looks] = {WIDGET("Button"), WIDGET("CheckBox"), WIDGET("Slider"), WIDGET("ListBox")};

// One line of a page. It has every kind of widget, of which one is visible: the menu asks only once, while it is being
// made, what can be focused, so everything has to exist by then.
struct Line {
    Object w[Looks];
    int look = -1;                                // the visible one
    std::string value;                            // what it showed last, to notice changes
    std::vector<std::string> choices;             // of a list
    std::function<void()> click;                  // buttons
    std::function<void(const std::string&)> pick; // the others
};
enum { Lines = 8 };
static Object screen, box, entry, back, more, note;
static std::vector<Line> lines;
static std::vector<std::pair<Object, std::string>> hidden; // the game's own entries, and how visible they were
static size_t page;
static std::vector<std::function<void()>> path; // the pages opened on the way here, the last one is on the screen
static struct {
    std::string mod, key;
    double from = 0;
} capture; // waiting for a key to be pressed

// ---------------------------------------------------------------- widgets
static void text(const Object& w, const std::string& s) { Invoke(w, "SetText").set("InText", s).run(); }
static void tip(const Object& w, const std::string& s) { Invoke(w, "SetToolTipText").set("InToolTipText", s).run(); }
static void show(const Object& w, bool on) { w.call("SetVisibility", on ? "SelfHitTestInvisible" : "Collapsed"); }
static Object create(const char* cls, const char* label, float width) {
    auto like = screen.get<Object>("OptionsBtn");
    auto w = Invoke(keel::statics("WidgetBlueprintLibrary"), "Create")
                 .set("WorldContextObject", keel::world())
                 .set("WidgetType", keel::load(cls))
                 .set("OwningPlayer", keel::player_controller())
                 .run()
                 .get<Object>();
    if (!w) throw keel::Error(std::string("cannot create ") + cls);
    for (auto p : {"bOverrideRootSize", "MinDesiredHeight", "bOverrideMainFontTransformPolicy",
             "MainFontTextTransformPolicy", "bOverrideMainFont", "MainFontOverrideSize", "VisualStyle",
             "FocusableSoundData", "bOverrideAlignment", "RootPanelHorizontalAlingment", "MainTextHorizontalAlingment"})
        w.set(p, like.get<std::string>(p));
    w.set("MinDesiredWidth", width);
    text(w, label);
    return w;
}
static void place(const Object& w, const Object& like) {
    auto from = like.get<Object>("Slot");
    auto pad = from.get<std::string>("Padding"), h = from.get<std::string>("HorizontalAlignment"),
         v = from.get<std::string>("VerticalAlignment");
    auto s = box.call<Object>("AddChildToVerticalBox", w);
    Invoke(s, "SetPadding").set("InPadding", pad).run();
    s.call("SetHorizontalAlignment", h);
    s.call("SetVerticalAlignment", v);
}
// The handler must have this signature. Our hook below skips it for our buttons, so the game never sees them.
static Object button(const char* label, float width) {
    auto w = create(WIDGETS[Button], label, width);
    w.set("OnActivation", "(" + screen.path() + ".OnMenuButtonActivation)");
    return w;
}
static std::vector<Object> children() {
    std::vector<Object> r;
    for (auto& s : box.get<std::vector<Object>>("Slots"))
        if (auto w = s ? s.get<Object>("Content") : Object()) r.push_back(w);
    return r;
}

// ---------------------------------------------------------------- lines
static std::string shown(const Line& l) { // what the player has set it to
    auto& w = l.w[l.look];
    if (l.look == Switch) return w.call<bool>("IsChecked") ? "true" : "false";
    if (l.look == Slider) return w.call<bool>("IsDragging") ? l.value : std::to_string(w.call<float>("GetValue"));
    if (l.look == List) {
        int i = w.call<int>("GetSelectedIndex");
        return i >= 0 && i < (int)l.choices.size() ? l.choices[i] : l.value;
    }
    return l.value;
}
static Object use(Line& l, Look look, const std::string& label, const std::string& about) {
    l.look = look;
    for (int i = 0; i < Looks; ++i) show(l.w[i], i == look);
    text(l.w[look], label);
    tip(l.w[look], about);
    l.w[look].call("SetIsEnabled", true);
    return l.w[look];
}
static void clear(Line& l) {
    for (auto& w : l.w) show(w, false);
    l.look = -1, l.click = {}, l.pick = {}, l.choices.clear();
}
static void finish(size_t used, size_t total, const std::string& message) { // the lines below the page's own
    for (size_t i = used; i < lines.size(); ++i) clear(lines[i]);
    size_t pages = (std::max<size_t>)(1, (total + Lines - 1) / Lines);
    text(note, message), show(note, !message.empty());
    text(more, "More " + std::to_string(page + 1) + "/" + std::to_string(pages)), show(more, pages > 1);
    show(back, true);
    for (auto& l : lines)
        if (l.look >= 0) l.value = shown(l);
}
static void focus() {
    for (auto& l : lines)
        if (l.look >= 0) return screen.call("FocusNavigation", l.w[l.look]);
    screen.call("FocusNavigation", back);
}

// ---------------------------------------------------------------- pages
static void refresh() {
    if (!path.empty()) path.back()();
}
static void open(std::function<void()> p) {
    page = 0;
    path.push_back(std::move(p));
    refresh(), focus();
}
static void close() {
    capture = {}, page = 0;
    if (!path.empty()) path.pop_back();
    if (!path.empty()) return refresh(), focus();
    for (auto& l : lines) clear(l);
    for (auto& o : {note, more, back}) show(o, false);
    for (auto& [w, v] : hidden)
        if (w) w.call("SetVisibility", v);
    hidden.clear();
    screen.call("FocusNavigation", entry);
}
static KeelMod* find(const std::string& name) {
    for (auto& m : host::all_mods())
        if (m->name == name) return m.get();
    return nullptr;
}
static std::string title(const KeelMod& m) {
    return m.info.version.empty() ? m.info.name : m.info.name + " " + m.info.version;
}

static std::string readable(const std::string& key) { // LeftMouseButton -> Left Mouse Button
    std::string r;
    for (size_t i = 0; i < key.size(); ++i) {
        if (i && isupper((unsigned char)key[i]) && islower((unsigned char)key[i - 1])) r += ' ';
        r += key[i];
    }
    return r;
}
static void show_setting(Line& l, KeelMod& m, const settings::Setting& s) {
    using settings::Type;
    auto value = m.cfg[s.key];
    auto id = m.name, key = s.key;
    auto store = [id, key](const std::string& v) {
        auto m = find(id);
        if (auto why = m ? host::set_setting(*m, key, v) : ""; !why.empty())
            util::log(id, KEEL_LOG_ERROR, key + ": " + why);
    };
    auto about =
        s.about + (s.restart ? (s.about.empty() ? "" : " ") + std::string("Takes effect after a restart.") : "");
    l.pick = store, l.click = {};
    if (s.type == Type::Toggle)
        use(l, Switch, s.name, about).call("SetIsChecked", value == "true", false);
    else if (s.type == Type::Choice || (s.type == Type::Number && s.min >= s.max)) {
        auto w = use(l, List, s.name, about);
        l.choices = s.choices;
        if (s.type == Type::Number) { // without limits there is no slider: the value, and a step to either side
            auto step = s.step > 0 ? s.step : 1;
            for (int i = -20; i <= 20; ++i) {
                auto v = std::to_string(atof(value.c_str()) + i * step);
                if (settings::check(s, v)) l.choices.push_back(v);
            }
        }
        w.call("ClearOptionsK2");
        int at = 0;
        for (size_t i = 0; i < l.choices.size(); ++i) {
            Invoke(w, "AddOptionK2").set("InText", l.choices[i]).set("Value", (int)i).run();
            if (l.choices[i] == value) at = (int)i;
        }
        w.call("SetSelectedIndexK2", at);
    } else if (s.type == Type::Number) {
        auto w = use(l, Slider, s.name, about);
        double step = s.step > 0 ? s.step : (s.max - s.min) / 100;
        int digits = step >= 1 ? 0 : step >= 0.1 ? 1 : 2;
        w.set("MinFractionDecimals", digits), w.set("MaxFractionDecimals", digits);
        Invoke(w, "SetUnit")
            .set("InUnitText", "")
            .set("InUnitMultiplier", 1.f)
            .set("IsFloatingValue", digits > 0)
            .run();
        w.call("SetStepValue", (float)step); // first: the value is rounded to it
        w.call("SetValueAndMinMax", (float)atof(value.c_str()), (float)s.min, (float)s.max);
    } else if (s.type == Type::Key) {
        bool waiting = capture.mod == id && capture.key == key;
        use(l, Button, s.name + ": " + (waiting ? "press a key" : readable(value)), about);
        l.click = [id, key] { capture = {id, key, 0}, refresh(); };
    } else { // text and colours need a keyboard and a mouse: the manager has them
        use(l, Button, s.name + ": " + value, about.empty() ? "Change it in Keel Manager or in keel\\config." : about);
        l.w[Button].call("SetIsEnabled", false);
    }
}
static void settings_page(const std::string& id) {
    auto m = find(id);
    if (!m || m->settings.empty()) return close();
    size_t used = 0;
    for (size_t i = page * Lines; i < m->settings.size() && used < Lines; ++i)
        show_setting(lines[used++], *m, m->settings[i]);
    finish(used, m->settings.size(), m->info.name);
}
static void choose_settings_page() {
    std::vector<KeelMod*> with;
    for (auto& m : host::all_mods())
        if (!m->settings.empty()) with.push_back(m.get());
    size_t used = 0;
    for (size_t i = page * Lines; i < with.size() && used < Lines; ++i) {
        auto& l = lines[used++];
        use(l, Button, with[i]->info.name, with[i]->info.about);
        l.click = [id = with[i]->name] { open([id] { settings_page(id); }); };
    }
    finish(used, with.size(), "Whose settings?");
}
static void mods_page() {
    auto& mods = host::all_mods();
    bool any_settings = false, restart = false;
    for (auto& m : mods) any_settings |= !m->settings.empty(), restart |= host::needs_restart(*m);
    size_t total = mods.size() + any_settings, used = 0;
    for (size_t i = page * Lines; i < total && used < Lines; ++i) {
        auto& l = lines[used++];
        l.click = {}, l.pick = {};
        if (any_settings && i == 0) {
            use(l, Button, "Settings", "Settings of your mods");
            l.click = [] {
                std::vector<std::string> with;
                for (auto& m : host::all_mods())
                    if (!m->settings.empty()) with.push_back(m->name);
                if (with.size() == 1)
                    open([id = with[0]] { settings_page(id); });
                else
                    open(choose_settings_page);
            };
            continue;
        }
        auto& m = *mods[i - any_settings];
        auto state = host::status(m);
        auto why = state.find('(');
        use(l, Switch, title(m) + (why == state.npos ? "" : " (problem)"),
            why == state.npos ? m.info.about : state.substr(why + 1, state.size() - why - 2))
            .call("SetIsChecked", host::enabled(m), false);
        l.pick = [id = m.name](const std::string& v) {
            auto m = find(id);
            if (!m) return;
            auto e = host::set_enabled(*m, v == "true");
            util::log("menu", e.empty() ? KEEL_LOG_INFO : KEEL_LOG_ERROR,
                id + (v == "true" ? " switched on" : " switched off") + (e.empty() ? "" : ": " + e));
            keel::after(0, refresh); // others may have changed with it
        };
    }
    finish(used, total, restart ? "Restart to finish" : mods.empty() ? "No mods in keel\\mods" : "Keel " KEEL_VERSION);
}

// ---------------------------------------------------------------- in the game's menu
static void inject(const Object& m) {
    if (screen == m && entry) return;
    lines.clear(), hidden.clear(), path.clear(), capture = {};
    screen = m;
    auto like = m.get<Object>("OptionsBtn");
    box = like.get<Object>("Slot").get<Object>("Parent");
    if (!box.is_a("VerticalBox")) throw keel::Error("the main menu is laid out differently in this game version");
    std::vector<Object> after;
    bool past = false;
    for (auto& w : children()) {
        if (past) after.push_back(w);
        past |= w == like;
    }
    const float width = like.get<float>("MinDesiredWidth");
    const float wide = width * 2; // a name and a slider need more room than the game's own entries
    entry = button("Mods", width);
    place(entry, like);
    for (auto& w : after) place(w, w); // re-adding moves a widget to the end
    for (int i = 0; i < Lines; ++i) {
        lines.push_back({});
        for (int k = 0; k < Looks; ++k) {
            auto& w = lines.back().w[k];
            w = k == Button ? button("", wide) : create(WIDGETS[k], "", wide);
            place(w, like), show(w, false);
        }
    }
    note = create(WIDGETS[Button], "", wide), more = button("", wide), back = button("Back", wide);
    for (auto& w : {note, more, back}) place(w, like), show(w, false);
    note.call("SetIsEnabled", false);
}
static bool clicked(const Object& w) { // is it one of ours, then what happens next
    std::function<void()> f;
    if (w == entry)
        f = [] {
            for (auto& w : children())
                if (auto v = w.call<std::string>("GetVisibility"); v != "Collapsed")
                    hidden.push_back({w, v}), show(w, false);
            open(mods_page);
        };
    else if (w == back)
        f = close;
    else if (w == more)
        f = [] { ++page, refresh(), focus(); };
    else
        for (auto& l : lines)
            if (l.look == Button && w == l.w[Button]) f = l.click ? l.click : [] {};
    if (!f) return false;
    keel::after(0, std::move(f)); // not while the game is still handling the click
    return true;
}
void start() {
    keel::hook("VoyageBaseMenuUserWidget.OnMenuButtonActivation", [](keel::Call& c) {
        if (auto w = c.get<Object>("Widget"); w && clicked(w)) c.skip();
    });
    keel::hook_after("BP_VoyageMainMenu_C.Construct", [](keel::Call& c) { inject(c.self()); });
}
static const std::vector<const char*>& key_names() {
    static const std::vector<const char*> all = [] {
        static std::deque<std::string> made;
        std::vector<const char*> r{"SpaceBar", "LeftShift", "RightShift", "LeftControl", "RightControl", "LeftAlt",
            "RightAlt", "Tab", "Enter", "BackSpace", "CapsLock", "Insert", "Delete", "Home", "End", "PageUp",
            "PageDown", "Up", "Down", "Left", "Right", "Zero", "One", "Two", "Three", "Four", "Five", "Six", "Seven",
            "Eight", "Nine", "NumPadZero", "NumPadOne", "NumPadTwo", "NumPadThree", "NumPadFour", "NumPadFive",
            "NumPadSix", "NumPadSeven", "NumPadEight", "NumPadNine", "Multiply", "Add", "Subtract", "Decimal", "Divide",
            "Semicolon", "Equals", "Comma", "Hyphen", "Period", "Slash", "Tilde", "LeftBracket", "Backslash",
            "RightBracket", "Apostrophe", "LeftMouseButton", "RightMouseButton", "MiddleMouseButton",
            "ThumbMouseButton", "ThumbMouseButton2", "MouseScrollUp", "MouseScrollDown"};
        for (char c = 'A'; c <= 'Z'; ++c) made.push_back(std::string(1, c)), r.push_back(made.back().c_str());
        for (int i = 1; i <= 12; ++i) made.push_back("F" + std::to_string(i)), r.push_back(made.back().c_str());
        return r;
    }();
    return all;
}
static void watch_capture(double now) {
    if (capture.key.empty()) return;
    if (!capture.from) capture.from = now + 0.3; // the press that opened it is not the answer
    if (now < capture.from) return;
    auto player = keel::player_controller();
    if (!player) return;
    if (now > capture.from + 8 || player.call<bool>("WasInputKeyJustPressed", "Escape")) return capture = {}, refresh();
    for (auto k : key_names()) {
        if (!player.call<bool>("WasInputKeyJustPressed", k)) continue;
        if (auto m = find(capture.mod)) host::set_setting(*m, capture.key, k);
        capture = {};
        return refresh();
    }
}
void tick(double now) {
    static double next;
    static bool found;
    // the first menu can appear before the hook is in place
    if (!found && now >= next) {
        next = now + 0.25;
        for (auto& m : keel::find_all("BP_VoyageMainMenu_C"))
            if (m.call<bool>("IsInViewport")) found = true, inject(m);
    }
    if (path.empty()) return;
    if (!screen) return lines.clear(), hidden.clear(), path.clear(), void(capture = {});
    watch_capture(now);
    for (auto& l : lines) {
        if (l.look <= Button || !l.pick || !l.w[l.look]) continue;
        auto v = shown(l);
        if (v == l.value) continue;
        l.value = v;
        auto pick = l.pick; // it may rebuild the page
        return pick(v);
    }
}

// ---------------------------------------------------------------- messages while playing
struct Message {
    std::string who, text;
    double until;
};
static std::deque<Message> messages;
static double seconds_now() { return GetTickCount64() / 1000.0; }
void notify(const std::string& who, const std::string& text, float seconds) {
    util::log(who, KEEL_LOG_INFO, "on screen: " + text);
    messages.push_back({who, text, seconds_now() + (std::clamp)(seconds, 1.f, 60.f)});
    if (messages.size() > 4) messages.pop_front();
    static bool drawing; // nothing is drawn, and nothing costs time, before the first message
    if (drawing) return;
    drawing = true;
    keel::on_draw([](const keel::Canvas& c) {
        while (!messages.empty() && messages.front().until < seconds_now()) messages.pop_front();
        float u = c.height / 1080.f, y = 90 * u;
        for (auto& m : messages) {
            Invoke size(c.hud, "GetTextSize");
            size.set("Text", m.who + ":  " + m.text).set("Scale", 1.2f * u).run();
            float w = size.get<float>("OutWidth"), h = size.get<float>("OutHeight"), x = (c.width - w) / 2;
            c.rect(x - 18 * u, y - 10 * u, w + 36 * u, h + 20 * u, {0.02f, 0.02f, 0.025f, 0.82f});
            c.rect(x - 18 * u, y - 10 * u, 4 * u, h + 20 * u, {0.8f, 0.36f, 0.05f, 1});
            c.text(m.who + ":  " + m.text, x, y, {0.92f, 0.92f, 0.9f, 1}, 1.2f * u);
            y += h + 30 * u;
        }
    });
}
} // namespace menu
