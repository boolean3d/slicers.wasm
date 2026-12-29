// The door's emboss geometry (script_door_cores.hpp), run natively against Bambu Studio's own libslic3r: a 20 mm
// cube on the plate, an SVG or text put on its faces as the emboss action puts it, then the made volume measured where
// it lands in plate mm. Build and run: bash test/run-cores-test.sh <a native libslic3r build of 2.09.02.62>.
#include "../script_door_cores.hpp"
#include <cstdio>
#include <iostream>
#include <sstream>

using namespace Slic3r;
using b3d_door::RayHit;

static int failed = 0;
#define CHECK(cond, what) do { if (cond) std::printf("ok   %s\n", what); else { std::printf("FAIL %s  (%s:%d)\n", what, __FILE__, __LINE__); ++failed; } } while (0)
static bool near(double a, double b, double tol = 0.05) { return std::abs(a - b) <= tol; }

// A cube from 0 to 20 mm on every axis of the plate (its copy offset so, as the plater places one).
static ModelObject *cube(Model &m, bool hollow = false)
{
    ModelObject *o = m.add_object();
    o->name = "lid";
    indexed_triangle_set its = its_make_cube(20, 20, 20);
    if (hollow) { // a lid: a 2 mm wall on top, the inside open below as a closed cavity (16 x 16 x 16, its faces turned in)
        indexed_triangle_set in = its_make_cube(16, 16, 16);
        its_translate(in, Vec3f(2, 2, 2));
        its_flip_triangles(in);
        its_merge(its, in);
    }
    o->add_volume(TriangleMesh(its));
    o->add_instance();
    o->instances[0]->set_offset(Vec3d(0, 0, 0));
    return o;
}

static BoundingBoxf3 placed(const ModelObject &o, const b3d_door::Embossed &e)
{
    return e.mesh.transformed_bounding_box(o.instances[0]->get_matrix() * e.volume_tr);
}

static RayHit first_hit(const ModelObject &o, Vec3d from, Vec3d dir)
{
    const auto hits = b3d_door::ray_hits(o, from, dir.normalized());
    for (const RayHit &h : hits) if (h.t > 0) return h;
    throw std::runtime_error("no hit");
}

// A wide bar 20 x 10 (SVG units are mm) with a 2 x 2 dot at its top-left corner, to tell up from down and left from right.
static const char *BAR = "<svg xmlns='http://www.w3.org/2000/svg' width='20mm' height='10mm' viewBox='0 0 20 10'>"
                         "<rect x='0' y='4' width='20' height='6'/><rect x='0' y='0' width='2' height='2'/></svg>";

/** Where the dot (the shape's top-left) lands: the centre of the mesh's vertices in the top 20% of the bar's height. */
static Vec3d dot_of(const ModelObject &o, const b3d_door::Embossed &e, const Vec3d &up_dir)
{
    const Transform3d t = o.instances[0]->get_matrix() * e.volume_tr;
    double hi = -1e9;
    for (const Vec3f &v : e.mesh.its.vertices) hi = std::max(hi, (t * v.cast<double>()).dot(up_dir));
    Vec3d sum = Vec3d::Zero(); int n = 0;
    for (const Vec3f &v : e.mesh.its.vertices) { const Vec3d w = t * v.cast<double>(); if (w.dot(up_dir) > hi - 0.5) { sum += w; ++n; } }
    return sum / std::max(n, 1);
}

// The Cut tool's cut id step before a cut (GLGizmoAdvancedCut.cpp update_object_cut_id, a GUI file the native
// libslic3r build has not): its lines, so the cut here runs as the door runs it.
static void update_cut_id(CutObjectBase &cut_id, ModelObjectCutAttributes attributes, const int dowels_count)
{
    if (!attributes.has(ModelObjectCutAttribute::KeepUpper) || !attributes.has(ModelObjectCutAttribute::KeepLower) || attributes.has(ModelObjectCutAttribute::InvalidateCutInfo))
        return;
    if (cut_id.id().invalid()) cut_id.init();
    int n = -1;
    if (attributes.has(ModelObjectCutAttribute::KeepUpper)) n++;
    if (attributes.has(ModelObjectCutAttribute::KeepLower)) n++;
    if (attributes.has(ModelObjectCutAttribute::CreateDowels)) n += dowels_count;
    if (n > 0) cut_id.increase_check_sum(size_t(n));
}

/** The door's cut, as tool_cut runs it, minus the plater: the pieces' heights and their volumes by kind. */
struct Piece { double height; int parts, negatives, connectors; };
static std::vector<Piece> door_cut(ModelObject &mo, double z, const nlohmann::json &connectors, b3d_door::CutBoxes boxes = {})
{
    const Vec3d center(10, 10, z), normal(0, 0, 1);
    int dowels = 0;
    const CutConnectors cc = b3d_door::cut_connectors(mo, 0, center, normal, connectors, dowels);
    mo.cut_connectors = cc;
    if (!cc.empty()) mo.apply_cut_connectors("Connector");
    const ModelObjectCutAttributes attributes = b3d_door::cut_attributes(boxes, !cc.empty(), dowels, mo.cut_id.id().invalid());
    update_cut_id(mo.cut_id, attributes, dowels);
    std::vector<Piece> out;
    b3d_door::cut_with_plane(mo, 0, center, normal, attributes, [&](const ModelObjectPtrs &made) {
        for (const ModelObject *o : made) {
            Piece p{o->instance_bounding_box(0).size().z(), 0, 0, 0};
            for (const ModelVolume *v : o->volumes) {
                if (v->is_model_part()) ++p.parts;
                if (v->is_negative_volume()) ++p.negatives;
                if (v->is_cut_connector()) ++p.connectors;
            }
            out.push_back(p);
        }
    });
    return out;
}

int main(int argc, char **argv)
{
    const std::string fonts = argc > 1 ? argv[1] : "";
    {
        Model m; ModelObject *o = cube(m);
        const RayHit h = first_hit(*o, Vec3d(10, 10, 25), Vec3d(0, 0, -1));
        CHECK(near(h.point.z(), 20) && near(h.normal.z(), 1), "the ray from above meets the top at z 20, its normal up");
        EmbossShape s = b3d_door::svg_shape(BAR, "/tmp/bar.svg");
        const auto e = b3d_door::emboss_on(s, 1.0, true, h, Vec3d(0, 1, 0), 8.0, std::nullopt, o->instances[0]->get_matrix());
        const BoundingBoxf3 b = placed(*o, e);
        std::printf("     raised on top: x %.3f..%.3f y %.3f..%.3f z %.3f..%.3f; size %.2f x %.2f\n", b.min.x(), b.max.x(), b.min.y(), b.max.y(), b.min.z(), b.max.z(), e.width, e.height);
        CHECK(near(b.size().x(), 8) && near(b.size().y(), 4), "width 8 keeps its proportions: 8 x 4 mm, the bar along x (up is the back of the bed)");
        CHECK(near(b.center().x(), 10) && near(b.center().y(), 10), "its middle on the face's middle");
        CHECK(near(b.min.z(), 20 - 0.015, 0.005) && near(b.max.z(), 21 - 0.015, 0.005), "raised 1 mm: from just under the top to 1 mm above it");
        CHECK(near(e.width, 8) && near(e.height, 4), "the answer's size is what lands");
        const Vec3d dot = dot_of(*o, e, Vec3d(0, 1, 0));
        CHECK(dot.x() < 10 && dot.y() > 10, "read from above, the dot is top-left (not mirrored, not upside down)");
    }
    {
        // its top toward +x (the right of the bed): the turn the up direction asks for, not the tool's own suggestion
        Model m; ModelObject *o = cube(m);
        const RayHit h = first_hit(*o, Vec3d(10, 10, 25), Vec3d(0, 0, -1));
        EmbossShape s = b3d_door::svg_shape(BAR, "/tmp/bar.svg");
        const auto e = b3d_door::emboss_on(s, 1.0, true, h, Vec3d(1, 0, 0), 8.0, std::nullopt, o->instances[0]->get_matrix());
        const BoundingBoxf3 b = placed(*o, e);
        CHECK(near(b.size().x(), 4) && near(b.size().y(), 8), "up [1, 0, 0]: the bar turned to run along y");
        const Vec3d dot = dot_of(*o, e, Vec3d(1, 0, 0));
        CHECK(dot.x() > 10 && dot.y() > 10, "read from above with its top to the right, the dot is at its top-left (+x, +y)");
    }
    {
        Model m; ModelObject *o = cube(m);
        const RayHit h = first_hit(*o, Vec3d(10, -5, 10), Vec3d(0, 1, 0)); // the front face (y 0), from the front of the bed
        EmbossShape s = b3d_door::svg_shape(BAR, "/tmp/bar.svg");
        const auto e = b3d_door::emboss_on(s, 2.0, false, h, Vec3d(0, 0, 1), std::nullopt, Vec2d(12, 12), o->instances[0]->get_matrix());
        const BoundingBoxf3 b = placed(*o, e);
        std::printf("     sunk in the front: x %.3f..%.3f y %.3f..%.3f z %.3f..%.3f\n", b.min.x(), b.max.x(), b.min.y(), b.max.y(), b.min.z(), b.max.z());
        CHECK(near(b.size().x(), 12) && near(b.size().z(), 6), "fit 12 x 12 takes the bar to 12 x 6, upright on the side");
        CHECK(near(b.min.y(), -0.015, 0.005) && near(b.max.y(), 1.985, 0.005), "sunk 2 mm: from just outside the face (EmbossJob's safe offset, a clean cut) 2 mm deep");
        const Vec3d dot = dot_of(*o, e, Vec3d(0, 0, 1));
        CHECK(dot.x() < 10 && dot.z() > 10, "read from the front, the dot is top-left");
    }
    {
        Model m; ModelObject *o = cube(m, true);
        // straight down the middle: across the diagonal both triangles of the top share, met twice at one place
        const auto hits = b3d_door::ray_hits(*o, Vec3d(10, 10, 25), Vec3d(0, 0, -1));
        const RayHit *f = b3d_door::first_on(hits);
        CHECK(f && near(b3d_door::wall_at(hits, *f), 2), "a hollow lid: the ray leaves the top wall 2 mm in (the wall, not the 20 mm box)");
        Model m2; ModelObject *solid = cube(m2);
        const auto through = b3d_door::ray_hits(*solid, Vec3d(10, 10, 25), Vec3d(0, 0, -1));
        CHECK(near(b3d_door::wall_at(through, *b3d_door::first_on(through)), 20), "a solid part: 20 mm through");
    }
    {
        Model m; ModelObject *o = cube(m);
        bool threw = false;
        try { first_hit(*o, Vec3d(30, 30, 25), Vec3d(0, 0, -1)); } catch (...) { threw = true; }
        CHECK(threw, "a ray beside the part meets nothing");
        threw = false;
        try { b3d_door::svg_shape("<svg xmlns='http://www.w3.org/2000/svg'><text>hi</text></svg>", "/tmp/t.svg"); } catch (const std::exception &x) { threw = std::string(x.what()).find("unsupported") != std::string::npos; }
        CHECK(threw, "an SVG with no outlines is refused in the SVG tool's own words");
    }
    if (!fonts.empty()) {
        Model m; ModelObject *o = cube(m);
        const RayHit h = first_hit(*o, Vec3d(10, 10, 25), Vec3d(0, 0, -1));
        const std::string font = b3d_door::font_path("", {fonts});
        CHECK(font.find("NotoSans-Regular") != std::string::npos, "no font named: the system font, Noto Sans Regular");
        CHECK(b3d_door::font_path("noto sans bold", {fonts}).find("NotoSans-Bold.ttf") != std::string::npos, "a font by its name in words");
        EmbossShape s = b3d_door::text_shape("AB", font);
        const auto e = b3d_door::emboss_on(s, 0.6, true, h, Vec3d(0, 1, 0), 15.0, std::nullopt, o->instances[0]->get_matrix());
        const BoundingBoxf3 b = placed(*o, e);
        std::printf("     text AB on top: x %.3f..%.3f y %.3f..%.3f z %.3f..%.3f, %zu triangles\n", b.min.x(), b.max.x(), b.min.y(), b.max.y(), b.min.z(), b.max.z(), e.mesh.its.indices.size());
        CHECK(!e.mesh.its.indices.empty() && near(b.size().x(), 15) && near(b.center().x(), 10, 0.3) && near(b.center().y(), 10, 1.5), "text AB, 15 mm wide, on the middle of the top");
        CHECK(near(b.max.z(), 20.6 - 0.015, 0.005), "raised 0.6 mm");
    }
    {
        // paint, as the painting tools paint a 20 mm cube (12 triangles)
        Model m; ModelObject *o = cube(m);
        b3d_door::PaintAsk a; a.kind = "supports"; a.rule = "overhang"; a.angle = 30;
        auto p = b3d_door::paint_object(*o, 0, a, nullptr);
        CHECK(p.updated && p.faces == 2, "supports on overhangs past 30 degrees: the 2 triangles of the bottom only");
        b3d_door::PaintAsk s; s.kind = "seam"; s.rule = "all";
        CHECK(b3d_door::paint_object(*o, 0, s, nullptr).faces == 12 && o->is_seam_painted(), "seam on every face: all 12");
        b3d_door::PaintAsk c; c.kind = "colour"; c.state = EnforcerBlockerType(2); c.filaments = 4; c.fill = "smart"; c.fill_angle = 30;
        const b3d_door::BrushHit h = b3d_door::brush_hit(*o, 0, Vec3d(10, 10, 20));
        CHECK(h.volume == 0 && h.dist < 1e-3, "the brush at the top's middle touches the part there");
        p = b3d_door::paint_object(*o, 0, c, &h);
        CHECK(p.faces == 2 && o->is_mm_painted(), "smart fill from the top in filament 2: the top's 2 triangles, not the sides past 30 degrees");
        b3d_door::PaintAsk dab = c; dab.fill.clear(); dab.radius = 2; dab.clear = true;
        p = b3d_door::paint_object(*o, 0, dab, &h);
        CHECK(p.faces > 2, "one dab of a 2 mm brush splits the top's triangles under it into smaller ones painted");
        b3d_door::PaintAsk band = c; band.fill.clear(); band.rule = "height"; band.z_from = 5; band.z_to = 10; band.clear = true;
        p = b3d_door::paint_object(*o, 0, band, nullptr);
        CHECK(p.updated && p.faces > 0, "a height band 5 to 10 mm paints the sides there");
        b3d_door::PaintAsk erase = a; erase.rule.clear(); erase.clear = true; erase.state = EnforcerBlockerType::NONE;
        p = b3d_door::paint_object(*o, 0, erase, nullptr);
        CHECK(p.updated && !o->is_fdm_support_painted(), "clear: the support paint is gone");
    }
    {
        // cut, as the Cut tool cuts the cube level at 10 mm
        Model m; ModelObject *o = cube(m);
        CHECK(b3d_door::cut_misses(o->instance_bounding_box(0), Vec3d(10, 10, 25), Vec3d(0, 0, 1)), "a plane above the cube misses it");
        CHECK(b3d_door::cut_misses(o->instance_bounding_box(0), Vec3d(10, 10, 20), Vec3d(0, 0, 1)), "a plane on its top face cuts nothing off");
        auto pieces = door_cut(*o, 10, nlohmann::json::array());
        CHECK(pieces.size() == 2 && near(pieces[0].height, 10) && near(pieces[1].height, 10), "two halves, 10 mm each");
    }
    {
        Model m; ModelObject *o = cube(m);
        auto pieces = door_cut(*o, 10, nlohmann::json::parse(R"([{ "at": [10, 10], "type": "plug", "size": 5, "depth": 4 }])"));
        int connectors = 0, negatives = 0;
        for (const Piece &p : pieces) { connectors += p.connectors; negatives += p.negatives; }
        std::printf("     plug: %zu pieces, %d connector volumes, %d negative\n", pieces.size(), connectors, negatives);
        CHECK(pieces.size() == 2 && connectors >= 2, "a plug in the middle: two halves, the plug on one and its hole in the other");
    }
    {
        Model m; ModelObject *o = cube(m);
        auto pieces = door_cut(*o, 10, nlohmann::json::parse(R"([{ "at": [6, 10], "type": "dowel" }, { "at": [14, 10], "type": "dowel" }])"));
        std::printf("     two dowels: %zu pieces\n", pieces.size());
        CHECK(pieces.size() == 4, "two dowels: two halves and the two pins of their own");
    }
    {
        Model m; ModelObject *o = cube(m);
        auto refused = [&](const char *list, const char *words) {
            int d = 0;
            try { b3d_door::cut_connectors(*o, 0, Vec3d(10, 10, 10), Vec3d(0, 0, 1), nlohmann::json::parse(list), d); }
            catch (const std::exception &e) { return std::string(e.what()).find(words) != std::string::npos; }
            return false;
        };
        CHECK(refused(R"([{ "at": [30, 30] }])", "not inside the cut face"), "a connector off the cut face is refused");
        CHECK(refused(R"([{ "at": [19, 10], "size": 4 }])", "not inside the cut face"), "a connector hanging over the edge is refused");
        CHECK(refused(R"([{ "at": [10, 10], "depth": 15 }])", "does not fit"), "a plug deeper than the half is refused");
        CHECK(refused(R"([{ "at": [10, 10] }, { "at": [11, 10] }])", "overlap"), "two connectors on one another are refused");
        CHECK(refused(R"([{ "at": [10, 10], "type": "dowel", "style": "frustum" }])", "frustum for a plug"), "a frustum dowel is refused, as the tool greys it out");
    }
    std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
