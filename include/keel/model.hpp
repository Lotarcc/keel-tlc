// SPDX-License-Identifier: MIT-0
// Models and pictures straight from the mod's own folder: no Unreal project, no pak.
//   auto m = keel::Model::load("model/thing.obj");      // in cm, x forward, y right, z up, as in the game
//   auto m = keel::Model::load("model/thing.obj", keel::Model::Blender);      // as Blender exports it, see parse()
//   auto c = keel::add_model(actor, m.part("lid"), {{"paint", material}});
#pragma once
#include <keel/keel.hpp>
#include <array>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string_view>
namespace keel {
struct Tangent {
    Vector dir;
    bool flip = false;
}; // FProcMeshTangent
struct Model {
    struct Section {
        std::string material;
        std::vector<Vector> points, normals;
        std::vector<Vector2> uv;
        std::vector<Tangent> tangents;
        std::vector<int> triangles;
    };
    struct Part {
        std::string name;
        Vector pivot;
        std::vector<Section> sections;
    };
    std::vector<Part> parts;
    const Part& part(std::string_view n) const {
        for (auto& p : parts)
            if (p.name == n) return p;
        throw Error("the model has no part called '" + std::string(n) + "'");
    }

    // Game: the numbers are the game's own. Centimetres, x forward, y right, z up, v of a texture coordinate points
    // down. cross(second - first, third - first) of a face points into the thing.
    // Blender: exported with forward axis Y and up axis Z. Metres become centimetres, and what looks along +X in
    // Blender looks forward in the game.
    enum Source { Game, Blender };
    // Wavefront .obj with v, vt, vn, o, usemtl and f.
    // "#pivot x y z" after "o name" (an addition) notes where a part belongs in the whole, for part(name).pivot. The
    // points of such a part are counted from there.
    static Model parse(std::string_view text, Source from = Game) {
        Model m;
        std::vector<Vector> v, n;
        std::vector<Vector2> t;
        using Key = std::array<double, 8>;
        std::map<Key, int> seen;
        Section* s = nullptr;
        int line = 0;
        const double cm = from == Blender ? 100 : 1, side = from == Blender ? -1 : 1; // Blender's y points left
        auto bad = [&](const char* why) -> Error { return Error("model line " + std::to_string(line) + ": " + why); };
        while (!text.empty()) {
            ++line;
            auto e = text.find('\n');
            auto l = text.substr(0, e);
            text.remove_prefix(e == text.npos ? text.size() : e + 1);
            while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
            auto word = [&] {
                while (!l.empty() && (l[0] == ' ' || l[0] == '\t')) l.remove_prefix(1);
                auto w = l.substr(0, l.find_first_of(" \t"));
                l.remove_prefix(w.size());
                return w;
            };
            auto num = [&] {
                auto w = word();
                double d = 0;
                if (std::from_chars(w.data(), w.data() + w.size(), d).ec != std::errc{} || !std::isfinite(d))
                    throw bad("a number is missing");
                return d;
            };
            auto k = word();
            if (k == "v") {
                double x = num(), y = num();
                v.push_back({x * cm, y * cm * side, num() * cm});
            } else if (k == "vn") {
                double x = num(), y = num();
                n.push_back({x, y * side, num()});
            } else if (k == "vt") {
                double x = num(), y = num();
                t.push_back({x, from == Blender ? 1 - y : y});
            } else if (k == "o") {
                m.parts.push_back({std::string(word()), {}, {}});
                s = nullptr;
            } else if (k == "#pivot") {
                if (m.parts.empty()) throw bad("#pivot before any part");
                double x = num(), y = num();
                m.parts.back().pivot = {x * cm, y * cm * side, num() * cm};
            } else if (k == "usemtl") {
                if (m.parts.empty()) m.parts.push_back({"model", {}, {}});
                m.parts.back().sections.push_back({std::string(word()), {}, {}, {}, {}, {}});
                s = &m.parts.back().sections.back();
                seen.clear();
            } else if (k == "f") {
                if (m.parts.empty()) m.parts.push_back({"model", {}, {}});
                if (!s) {
                    m.parts.back().sections.push_back({});
                    s = &m.parts.back().sections.back();
                    seen.clear();
                }
                std::vector<int> f;
                for (auto w = word(); !w.empty(); w = word()) {
                    size_t id[3]{};
                    const char *p = w.data(), *z = p + w.size();
                    for (int i = 0; i < 3 && p < z; ++i) {
                        if (*p != '/') {
                            long long q = 0;
                            auto r = std::from_chars(p, z, q);
                            size_t total = i == 0 ? v.size() : i == 1 ? t.size() : n.size();
                            if (r.ec != std::errc{}) throw bad("cannot read a face");
                            if (q < 0) q += (long long)total + 1;
                            if (q < 1 || (size_t)q > total) throw bad("a face uses a point that does not exist");
                            id[i] = (size_t)q;
                            p = r.ptr;
                        }
                        if (p < z && *p == '/') ++p;
                    }
                    if (!id[0]) throw bad("cannot read a face");
                    Vector a = v[id[0] - 1], b = id[2] ? n[id[2] - 1] : Vector{0, 0, 1};
                    Vector2 c = id[1] ? t[id[1] - 1] : Vector2{};
                    auto [it, fresh] =
                        seen.try_emplace(Key{a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y}, (int)s->points.size());
                    if (fresh) {
                        s->points.push_back(a);
                        s->normals.push_back(b);
                        s->uv.push_back(c);
                    }
                    f.push_back(it->second);
                }
                if (f.size() < 3) throw bad("a face needs three corners");
                for (size_t i = 2; i < f.size(); ++i) s->triangles.insert(s->triangles.end(), {f[0], f[i - 1], f[i]});
            }
        }
        for (auto& p : m.parts)
            for (auto& q : p.sections) tangents(q);
        return m;
    }
    static Model load(const std::string& file, Source from = Game) {
        std::ifstream f(std::filesystem::path(std::u8string((const char8_t*)api->mod_dir(self))) /
                            std::u8string((const char8_t*)file.c_str()),
            std::ios::binary);
        if (!f) throw Error("no such file in the mod folder: " + file);
        std::stringstream s;
        s << f.rdbuf();
        return parse(s.str(), from);
    }

private:
    static void tangents(Section& s) { // directions of the texture on the surface, needed by normal maps
        std::vector<Vector> a(s.points.size()), b(s.points.size());
        auto dot = [](Vector p, Vector q) { return p.x * q.x + p.y * q.y + p.z * q.z; };
        for (size_t i = 0; i + 2 < s.triangles.size(); i += 3) {
            int k[3] = {s.triangles[i], s.triangles[i + 1], s.triangles[i + 2]};
            auto &p = s.points[k[0]], &q = s.points[k[1]], &r = s.points[k[2]];
            auto &x = s.uv[k[0]], &y = s.uv[k[1]], &z = s.uv[k[2]];
            // the size does not matter, the sign does
            double u1 = y.x - x.x, v1 = y.y - x.y, u2 = z.x - x.x, v2 = z.y - x.y, d = u1 * v2 - u2 * v1;
            if (std::abs(d) < 1e-14) continue;
            d = d < 0 ? -1 : 1;
            Vector e{q.x - p.x, q.y - p.y, q.z - p.z}, f{r.x - p.x, r.y - p.y, r.z - p.z},
                t{(e.x * v2 - f.x * v1) * d, (e.y * v2 - f.y * v1) * d, (e.z * v2 - f.z * v1) * d},
                w{(f.x * u1 - e.x * u2) * d, (f.y * u1 - e.y * u2) * d, (f.z * u1 - e.z * u2) * d};
            for (int j : k) {
                a[j] = {a[j].x + t.x, a[j].y + t.y, a[j].z + t.z};
                b[j] = {b[j].x + w.x, b[j].y + w.y, b[j].z + w.z};
            }
        }
        s.tangents.resize(s.points.size());
        for (size_t i = 0; i < a.size(); ++i) {
            Vector n = s.normals[i], t = a[i];
            double k = dot(n, t);
            t = {t.x - n.x * k, t.y - n.y * k, t.z - n.z * k};
            double l = std::sqrt(dot(t, t));
            if (l < 1e-12) {
                t = std::abs(n.z) < 0.9 ? Vector{-n.y, n.x, 0} : Vector{0, -n.z, n.y};
                l = (std::max)(1e-9, std::sqrt(dot(t, t)));
            }
            t = {t.x / l, t.y / l, t.z / l};
            Vector c{n.y * t.z - n.z * t.y, n.z * t.x - n.x * t.z, n.x * t.y - n.y * t.x};
            s.tangents[i] = {t, dot(c, b[i]) < 0};
        }
    }
};
// Adds a part of a model to an actor. Materials go by the names used in the file; missing ones stay grey.
inline Object add_model(const Object& actor, const Model::Part& p, const std::map<std::string, Object>& materials = {},
    const Transform& at = {}, bool collision = false) {
    auto c = own(Invoke(actor, "AddComponentByClass")
            .set("Class", class_of("ProceduralMeshComponent"))
            .set("RelativeTransform", at)
            .run()
            .get<Object>());
    if (!c) throw Error("cannot add a model to " + actor.path());
    int i = 0;
    for (auto& s : p.sections) {
        Invoke(c, "CreateMeshSection_LinearColor")
            .set("SectionIndex", i)
            .set("Vertices", s.points)
            .set("Triangles", s.triangles)
            .set("Normals", s.normals)
            .set("UV0", s.uv)
            .set("Tangents", s.tangents)
            .set("bCreateCollision", collision)
            .run();
        if (auto m = materials.find(s.material); m != materials.end() && m->second) c.call("SetMaterial", i, m->second);
        ++i;
    }
    return c;
}
// A picture from the mod folder (png, jpg, tga, bmp, exr, hdr), kept until the mod unloads. The engine reads it as
// sRGB: store normal and mask maps sRGB-encoded.
inline Object picture(const std::string& file) {
    static std::map<std::string, Object> done;
    auto& o = done[file];
    if (o) return o;
    std::string p = std::string(api->mod_dir(self)) + "/" + file;
    o = Invoke(statics("KismetRenderingLibrary"), "ImportFileAsTexture2D")
            .set("WorldContextObject", world())
            .set("Filename", p)
            .run()
            .get<Object>();
    if (!o) throw Error("cannot read the picture " + file);
    return keep(o);
}
} // namespace keel
