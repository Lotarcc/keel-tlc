// Offline tests of what the manager side decides: versions, dependencies, load order, settings.
#include "manifest.h"
#include "settings.h"
#include "util.h"
using namespace manifest;

void test_manager(void (*check)(const char*, bool)) {
    auto cmp = [](const char* a, const char* b) { return compare(*parse_version(a), *parse_version(b)); };
    check("versions compare by number", cmp("1.10", "1.9") == 1 && cmp("1.0", "1.0.0") == 0 && cmp("v2", "10") == -1 &&
                                            cmp("1.2.3+build", "1.2.3") == 0);
    check("pre-releases come before the release",
        cmp("1.0-beta.2", "1.0-beta.11") == -1 && cmp("1.0-beta", "1.0") == -1 && cmp("1.0-alpha", "1.0-beta") == -1 &&
            cmp("1.0-1", "1.0-a") == -1);
    bool none = true;
    for (auto s : {"", "x", "1.", "1.2.3.4", "1..2", "-1", "1.0-", "1 2"}) none &= !parse_version(s);
    check("nonsense versions are refused", none);

    auto n = parse_need(" Other-Mod >= 1.2 <2 ");
    check("a requirement with limits", n && n->id == "Other-Mod" && n->limits.size() == 2 &&
                                           meets(*parse_version("1.9"), *n) && !meets(*parse_version("2.0"), *n) &&
                                           !meets(*parse_version("1.1"), *n));
    check("bad requirements are refused",
        !parse_need(">= 1") && !parse_need("A >=") && !parse_need("A => 1") && !parse_need("A > x") && !parse_need(""));

    auto m = read("[mod]\nname = Big crane\nversion = 1.2\nrequires = Base >= 1.0, Paint\nconflicts = Old\nafter = "
                  "Sky\npriority = 5\nkeel = 0.9\nupdate = github:a/b\n",
        "Crane");
    check("manifest", m.id == "Crane" && m.name == "Big crane" && m.needs.size() == 2 && m.clashes.size() == 1 &&
                          m.after == std::vector<std::string>{"Sky"} && m.priority == 5 && m.keel == "0.9" &&
                          m.problems.empty());
    check("manifest mistakes are named, the rest still counts",
        read("[mod]\nversion = new\npriority = first\nrequires = A => 1, B\n", "X").problems.size() == 3 &&
            read("[mod]\nrequires = A => 1, B\n", "X").needs.size() == 1);
    check("a mod without mod.ini", read("", "Plain").name == "Plain" && read("", "Plain").priority == 100);

    auto plan = [](std::vector<std::pair<const char*, const char*>> mods, const char* off = "") {
        static std::vector<Manifest> all;
        all.clear(), all.reserve(mods.size());
        std::vector<Candidate> c;
        for (auto& [id, ini] : mods)
            all.push_back(read(std::string("[mod]\n") + ini, id)), c.push_back({&all.back(), std::string(id) != off});
        auto p = resolve(c, *parse_version("1.0"));
        std::string s;
        for (auto i : p.order) s += all[i].id;
        for (size_t i = 0; i < c.size(); ++i)
            if (!p.blocked[i].empty()) s += "|" + all[i].id + ": " + p.blocked[i];
        return s;
    };
    check("order: priority, then name", plan({{"C", "priority = 1"}, {"B", ""}, {"A", ""}}) == "CAB");
    check("order: what is needed loads first",
        plan({{"A", "requires = B\npriority = 1"}, {"B", "requires = c"}, {"C", "priority = 900"}}) == "CBA");
    check("order: after is only a wish",
        plan({{"A", "after = B"}, {"B", "after = A"}, {"D", "after = Missing"}}) == "DAB" &&
            plan({{"A", "after = B"}, {"B", ""}}) == "BA");
    check("a mod that cannot run keeps nobody out",
        plan({{"A", "conflicts = B\nrequires = C"}, {"B", ""}}) == "B|A: needs C, which is not installed");
    check("missing requirement",
        plan({{"A", "requires = Z >= 2"}, {"B", ""}}) == "B|A: needs Z >= 2.0.0, which is not installed");
    check("requirement that is off takes the chain along",
        plan({{"A", "requires = B"}, {"B", "requires = C"}, {"C", ""}}, "C") ==
            "|A: needs B, which cannot run|B: needs C, which is off");
    check("requirement that is too old",
        plan({{"A", "requires = B >= 2"}, {"B", "version = 1.5"}}) == "B|A: needs B >= 2.0.0, but 1.5 is installed" &&
            plan({{"A", "requires = B >= 2"}, {"B", ""}}).find("an unknown version") != std::string::npos);
    check("mods that clash",
        plan({{"A", "conflicts = B\npriority = 200"}, {"B", ""}}) == "B|A: does not work together with B" &&
            plan({{"A", "conflicts = B < 2"}, {"B", "version = 2.1"}}) == "AB");
    check("mods that need each other",
        plan({{"A", "requires = B"}, {"B", "requires = A"}, {"C", ""}}).find("C|A: is in a circle") == 0);
    check("a mod for a newer loader", plan({{"A", "keel = 1.1"}}) == "|A: needs Keel 1.1.0 or newer");

    std::vector<std::string> bad;
    auto s = settings::parse("# note\n[speed.travel]\ntype = number\ndefault = 600\nmin = 100\nmax = 2000\nstep = "
                             "50\nname = Speed\n[view]\ntype = choice\nchoices = cab, outside\ndefault = "
                             "CAB\n[lights.on]\ntype=toggle\ndefault = yes\nrestart = true\n[note]\n",
        bad);
    check("settings", bad.empty() && s.size() == 4 && s[0].name == "Speed" && s[0].value == "600" &&
                          s[1].value == "cab" && s[1].choices.size() == 2 && s[2].value == "true" && s[2].restart &&
                          s[3].name == "note");
    settings::parse(
        "x = 1\n[a]\ntype = nummber\n[b]\ntype = choice\n[c]\ntype = number\ndefault = much\n[d]\nwhat = 1\n[]\n", bad);
    check("settings mistakes are reported", bad.size() == 6);
    auto fix = [&](int i, std::string v) { return settings::check(s[i], v) ? v : "refused"; };
    check("numbers keep to limits and steps", fix(0, "615") == "600" && fix(0, "9999") == "2000" &&
                                                  fix(0, "-5") == "100" && fix(0, "1e3") == "1000" &&
                                                  fix(0, "fast") == "refused" && fix(0, "nan") == "refused");
    settings::Setting fine{"f", settings::Type::Number}, color{"c", settings::Type::Color},
        key{"k", settings::Type::Key};
    fine.max = 1, fine.step = 0.1;
    std::string v = "0.30000000000000004", c = "ff8800", bad_c = "#12345", k = "LeftShift", bad_k = "a = b";
    check("steps stay readable", settings::check(fine, v) && v == "0.3");
    check("colours and keys", settings::check(color, c) && c == "#ff8800" && !settings::check(color, bad_c) &&
                                  settings::check(key, k) && !settings::check(key, bad_k));
    settings::Values w{{"speed.travel", "500"}, {"speed.a.b", "1"}, {"top", "x"}, {"view", "cab"}, {"z.q", ""}};
    check("settings are read back as written", util::parse_ini(settings::write(w)) == w);
}
