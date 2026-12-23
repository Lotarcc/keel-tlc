// Offline tests of the parts that need no engine: the model reader mods can use.
#include <keel/model.hpp>
static bool near_(double a, double b, double e = 1e-6) { return std::abs(a - b) < e; }
void test_model(void (*check)(const char*, bool)) {
    auto m = keel::Model::parse(
        "o lid\n#pivot 1 2 3\nv 0 0 0\nv 10 0 0\r\nv 10 10 0\nv 0 10 0\nvn 0 0 1\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 "
        "1\nusemtl a\nf 1/1/1 2/2/1 3/3/1 4/4/1\nusemtl b\nf -4 -3 -2\no box\nusemtl a\nf 1//1 2//1 3//1\n");
    auto& l = m.part("lid");
    check("model parts", m.parts.size() == 2 && l.sections.size() == 2 && l.sections[1].material == "b" &&
                             near_(l.pivot.z, 3) && m.part("box").sections[0].points.size() == 3);
    auto& s = l.sections[0];
    check("shared corners are kept once", s.points.size() == 4 && s.triangles == std::vector<int>{0, 1, 2, 0, 2, 3});
    check("texture directions", near_(s.tangents[0].dir.x, 1) && !s.tangents[0].flip);
    int threw = 0;
    for (auto t : {"v 1 2", "v 1 x 3", "#pivot 1 2 3", "f 1 2 3", "v 0 0 0\nf 1 1", "v 0 0 0\nf 1 1 2",
             "v 0 0 0\nf a b c", "v 0 0 0\nf /1 /1 /1", "v 0 0 nan"})
        try {
            keel::Model::parse(t);
        } catch (const keel::Error& e) { threw += std::string(e.what()).find("model line") == 0; }
    check("broken models are refused", threw == 9);
}
