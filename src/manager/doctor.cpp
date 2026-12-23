#include "doctor.h"
#include "keel/version.h"
#include "util.h"
#include <windows.h>
#include <algorithm>

namespace manager {
std::vector<Check> doctor(const Game& g) {
    std::vector<Check> r;
    auto ok = [&](std::string name, std::string text) { r.push_back({std::move(name), "ok", std::move(text), ""}); };
    auto warn = [&](std::string name, std::string text, std::string fix) {
        r.push_back({std::move(name), "warning", std::move(text), std::move(fix)});
    };
    auto bad = [&](std::string name, std::string text, std::string fix) {
        r.push_back({std::move(name), "problem", std::move(text), std::move(fix)});
    };
    std::error_code ec;
    auto there = [&](const fs::path& p) { return fs::exists(p, ec); };
    const std::string again = "Unpack Keel's download into the game folder again.";
    const std::string ours = "keel\\keel.dll"; // every file of Keel that starts it names the loader

    ok("Game", "The game is in " + text(g.folder) + ".");
    auto keel = g.keel();
    if (keel.empty())
        bad("Keel", "keel\\keel.dll is missing. Keel is not installed, or a virus scanner removed it.", again);
    else if (auto d = read_dll(g.root / "keel.dll"); !d.x64)
        bad("Keel", "keel\\keel.dll is damaged.", again);
    else
        ok("Keel", "Keel " + keel + " is installed.");
    if (!keel.empty() && keel != "unknown" &&
        manifest::compare(g.keel_version(), *manifest::parse_version(KEEL_VERSION)))
        warn("keelctl", "keelctl is version " KEEL_VERSION ", Keel is " + keel + ".",
            "Download both in the same version.");
    if (auto p = g.win64 / "dsound.dll"; !there(p))
        bad("Starter", "dsound.dll is missing next to the game's exe, so nothing starts Keel.", again);
    else if (!mentions(p, ours))
        bad("Starter",
            "dsound.dll next to the game's exe is not the one from Keel, so Keel does not start. Another tool put it "
            "there.",
            "If you do not need that tool, delete dsound.dll. Then: " + again);
    else
        ok("Starter", "dsound.dll is the one from Keel.");
    if (auto p = g.win64 / "version.dll"; there(p)) {
        if (mentions(p, ours))
            bad("Old Keel files",
                "version.dll is left over from an early version of Keel. With it, Keel starts twice or in its old "
                "version.",
                "Delete version.dll next to the game's exe.");
        else
            ok("Other tools", "version.dll belongs to another tool, for example AssetBridge. Keel does not use that "
                              "file. Running both has not been tested.");
    }
    if (there(g.win64 / "dwmapi.dll") || there(g.win64 / "ue4ss"))
        ok("Other tools", "UE4SS, or another tool that uses dwmapi.dll, is installed as well. Keel does not use its "
                          "files. Running both has not been tested.");
    if (there(tar()))
        ok("Unpacking", "Windows' own tar.exe is there.");
    else
        warn("Unpacking", "Windows' own tar.exe is missing, so archives cannot be installed.",
            "Unpack mods by hand and install the folder.");

    if (there(g.root)) {
        std::vector<std::string> locked;
        for (auto n : {"", "mods", "config", "state"})
            if (auto d = g.root / n; there(d) && !can_write(d))
                locked.push_back(*n ? std::string("keel\\") + n : "keel");
        if (locked.empty())
            ok("Write access", "Keel can write to its folders.");
        else
            bad("Write access",
                "Keel cannot write to " + join(locked) + ". Choices, settings and backups of your saves are lost.",
                "In the folder's Properties, clear Read-only, and under Security allow your account to change it.");
    }

    // how the last start went
    const Status said(g);
    const auto phase = said["keel.phase"], why = said["keel.problem"];
    const bool runs = g.running() != 0;
    if (phase.empty()) {
        if (runs)
            bad("Last start", "The game is running, but Keel never wrote down a start.",
                "Restart the game. If it stays like this, check that -nokeel is not in the game's launch options.");
        else
            warn("Last start", "Keel has not run yet.", "Start the game once.");
    } else if (runs && !said.live)
        bad("Last start", "The game is running without Keel.",
            "Restart the game. If it stays like this, check that -nokeel is not in the game's launch options.");
    else if (phase == "stopped")
        bad("Last start", "Keel stopped at its last start" + (why.empty() ? std::string(".") : ": " + why),
            "After an update of the game, look for a new version of Keel. keel\\keel.log has the details.");
    else if (phase == "starting" && !runs)
        warn("Last start", "The last start was not finished: the game was closed or crashed while it was loading.",
            "Start the game again. Keel leaves the mods off once if it crashed.");
    else if (said["keel.safe_mode"] == "true")
        warn("Last start", "Keel is in safe mode: the start before crashed, so no mod was loaded.",
            "Restart the game. If it crashes again, switch off the mod you added last.");
    else
        ok("Last start", "The last start went well.");

    // links to the paks of mods
    auto links = g.folder / "Voyage" / "Content" / "Paks" / "~keel";
    if (there(links)) {
        std::vector<std::string> left;
        for (auto& l : children(links, true))
            if (is_link(l) && (keel.empty() || !fs::is_directory(g.root / "mods" / l.filename() / "paks", ec)))
                left.push_back(text(l.filename()));
        for (auto& l : children(links, false)) // a link whose target is gone counts as a file
            if (is_link(l)) left.push_back(text(l.filename()));
        if (!left.empty())
            warn("Pak links", "Content\\Paks\\~keel has links to mods that are gone: " + join(left) + ".",
                keel.empty() ? "Delete the folder Voyage\\Content\\Paks\\~keel."
                             : "Start the game once with Keel, it cleans them up. Or delete the folder ~keel.");
    }

    // the mods
    auto all = list(g);
    size_t fine = 0;
    for (auto& m : all) {
        const auto name = "Mod " + m.id;
        bool said_so = false;
        for (auto& f : check(m.folder, m.id)) {
            if (f.level == Finding::Note) continue;
            said_so = true;
            if (f.level == Finding::Useless && m.enabled)
                bad(name, f.text, "Install " + m.info.name + " again, or remove it.");
            else
                warn(name, f.text, "Look for a newer version of " + m.info.name + ", or tell its author.");
        }
        if (!said_so && !m.problem.empty()) {
            said_so = true;
            auto text = m.info.name + (m.enabled ? " does not run: " : " is off: ") + m.problem;
            if (m.enabled)
                bad(name, text,
                    m.problem.find("not installed") != m.problem.npos ? "Install the missing mod."
                    : m.problem.find("needs Keel") != m.problem.npos  ? "Install the newest Keel."
                                                                      : "keel\\keel.log has the details.");
            else
                warn(name, text, "Look for an update of it, then switch it on again.");
        }
        fine += !said_so;
    }
    if (!all.empty() || there(g.root / "mods"))
        ok("Mods", std::to_string(all.size()) + (all.size() == 1 ? " mod" : " mods") + " installed, " +
                       std::to_string(fine) + " without a complaint.");
    for (auto& d : children(g.root / "mods", true)) {
        if (std::any_of(all.begin(), all.end(), [&](auto& m) { return m.folder == d; })) continue;
        auto n = text(d.filename());
        bool deeper = false;
        for (auto& x : children(d, true))
            deeper |= there(x / "mod.ini") || there(x / "main.lua") || there(x / (x.filename().wstring() + L".dll"));
        if (deeper)
            bad("Folder " + n, "keel\\mods\\" + n + " has the mod one folder too deep.",
                "Move the folder inside it to keel\\mods, or install the archive with keelctl install.");
        else
            warn("Folder " + n, "keel\\mods\\" + n + " is not a mod Keel can use.",
                "Remove it if you do not know what it is.");
    }
    for (auto& f : children(g.root / "mods", false))
        if (auto e = f.extension().wstring(); same(e, L".zip") || same(e, L".7z") || same(e, L".rar"))
            warn("File " + text(f.filename()), "There is an archive in keel\\mods. Keel does not look into archives.",
                "keelctl install \"" + text(f) + "\"");
    return r;
}
} // namespace manager
