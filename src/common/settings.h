// The settings a mod offers, described in its settings.ini so that the game menu, the manager and keelctl can show them properly.
#pragma once
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace settings {
enum class Type { Toggle, Number, Choice, Key, Color, Text };
struct Setting {
    std::string key; // the section name, and what the mod asks for: keel::config("speed.travel")
    Type type = Type::Text;
    std::string value; // default
    std::string name, about, group;
    double min = 0, max = 0, step = 0; // numbers; min == max: no limits
    std::vector<std::string> choices;
    bool restart = false; // takes effect at the next start
};
std::vector<Setting> parse(std::string_view ini, std::vector<std::string>& errors);
// Brings a value into its proper form: true/false, a number inside the limits, one of the choices. False if it makes no sense.
bool check(const Setting&, std::string& value);
const char* type_name(Type);

using Values = std::map<std::string, std::string>;
std::string write(const Values&); // back to ini text, by section
} // namespace settings
