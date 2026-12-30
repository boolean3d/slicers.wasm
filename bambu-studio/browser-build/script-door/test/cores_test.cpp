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
    {
        // the door's inputs, read and refused as the tools refuse them
        using nlohmann::json;
        auto refused = [](const json &args, const char *words) {
            try { b3d_door::emboss_ask(args, 4); } catch (const std::exception &e) { return std::string(e.what()).find(words) != std::string::npos; }
            return false;
        };
        const json ray = {{"from", {10, 10, 25}}, {"toward", {0, 0, -2}}};
        json a = ray; a["svg"] = "<svg/>"; a["side"] = "in";
        const b3d_door::EmbossAsk in = b3d_door::emboss_ask(a, 4);
        CHECK(!in.is_outside && in.type == ModelVolumeType::NEGATIVE_VOLUME && near(in.toward->norm(), 1), "side in: a negative part by default, the ray's direction made whole");
        a["volume"] = "modifier"; a["filament"] = 2;
        const b3d_door::EmbossAsk flush = b3d_door::emboss_ask(a, 4);
        CHECK(flush.type == ModelVolumeType::PARAMETER_MODIFIER && flush.filament == 2, "flush: a modifier in filament 2");
        json eng = ray; eng["text"] = "A"; eng["volume"] = "negative";
        const b3d_door::EmbossAsk e1 = b3d_door::emboss_ask(eng, 4);
        CHECK(!e1.is_outside, "volume negative alone: it goes into the face (the tools tie the side to the volume)");
        json fl = ray; fl["text"] = "A"; fl["volume"] = "modifier"; fl["filament"] = 2;
        CHECK(!b3d_door::emboss_ask(fl, 4).is_outside, "a modifier alone goes into the face (flush)");
        json bad = ray; bad["text"] = "A"; bad["volume"] = "negative"; bad["side"] = "out";
        CHECK(refused(bad, "goes into the face"), "a negative part standing out (it would cut nothing) is refused");
        json bad2 = ray; bad2["text"] = "A"; bad2["volume"] = "part"; bad2["side"] = "in";
        CHECK(refused(bad2, "stands out of the face"), "a part going into the face is refused");
        json neg = ray; neg["svg"] = "<svg/>"; neg["side"] = "in"; neg["filament"] = 2;
        CHECK(refused(neg, "prints in no filament"), "a negative part with a filament is refused");
        json five = ray; five["text"] = "A"; five["filament"] = 5;
        CHECK(refused(five, "filament 1 to 4, not 5"), "a filament the plate has not is refused");
        json both = ray; both["text"] = "A"; both["svg"] = "<svg/>";
        CHECK(refused(both, "one of them"), "svg and text together are refused");
        json thin = ray; thin["text"] = "A"; thin["depth"] = 0;
        CHECK(refused(thin, "0.01 mm or more"), "depth 0 is refused, as the Depth box");
        json fit = ray; fit["text"] = "A"; fit["fit"] = {12};
        CHECK(refused(fit, "fit is [u, v]"), "fit of one number is refused");
        json noray; noray["text"] = "A";
        CHECK(refused(noray, "needs from"), "no ray: refused");
        b3d_door::EmbossAsk sunk = in; sunk.depth = 2;
        bool through = false;
        try { b3d_door::check_wall(sunk, 2.0); } catch (const std::exception &e) { through = std::string(e.what()) == "The wall there is 2.00 mm thick: a 2.00 mm deep logo would go through it."; }
        CHECK(through, "a 2 mm deep logo in a 2 mm wall is refused in the person's words");
        sunk.depth = 1.5; bool ok = true;
        try { b3d_door::check_wall(sunk, 2.0); } catch (...) { ok = false; }
        b3d_door::EmbossAsk raised = sunk; raised.is_outside = true; raised.depth = 5;
        try { b3d_door::check_wall(raised, 2.0); } catch (...) { ok = false; }
        CHECK(ok, "1.5 mm into a 2 mm wall goes; a raised one stands out whatever the wall");
        // cut's boxes
        auto boxes = b3d_door::cut_boxes(json{{"keep", "upper"}});
        CHECK(boxes.keep_upper && !boxes.keep_lower && boxes.place_upper && !boxes.flip_upper, "keep upper: the upper half only, placed on its cut, not flipped (the tool's defaults)");
        boxes = b3d_door::cut_boxes(json{{"keep", "lower"}});
        CHECK(!boxes.keep_upper && boxes.keep_lower, "keep lower: the lower half only");
        bool none = false;
        try { b3d_door::cut_boxes(json{{"keep_upper", false}, {"keep_lower", false}}); } catch (...) { none = true; }
        CHECK(none, "keeping neither half is refused");
        // lay on face on a copy turned 90 degrees about z: the plate's +x side is the object's own -y side
        const Transform3d turned = Geometry::rotation_transform(Vec3d(0, 0, M_PI / 2));
        const Vec3d own = b3d_door::lay_normal(turned, Vec3d(2, 0, 0));
        CHECK(near(own.x(), 0, 1e-9) && near(own.y(), -1, 1e-9) && near(own.z(), 0, 1e-9), "lay [1, 0, 0] on a copy turned 90 degrees: its own -y side");
    }
    {
        // a copy moved, turned 90 degrees and scaled 2x: the cube spans x 10..50, y 60..100, z 0..40 on the plate
        Model m; ModelObject *o = cube(m);
        o->instances[0]->set_transformation(Geometry::Transformation(Geometry::assemble_transform(Vec3d(50, 60, 0), Vec3d(0, 0, M_PI / 2), Vec3d(2, 2, 2))));
        const BoundingBoxf3 ob = o->instance_bounding_box(0);
        CHECK(near(ob.min.x(), 10) && near(ob.max.y(), 100) && near(ob.max.z(), 40), "the moved, turned, scaled copy spans x 10..50, y 60..100, z 0..40");
        const RayHit h = first_hit(*o, Vec3d(30, 80, 50), Vec3d(0, 0, -1));
        EmbossShape s = b3d_door::svg_shape(BAR, "/tmp/bar.svg");
        const auto e = b3d_door::emboss_on(s, 1.0, true, h, Vec3d(0, 1, 0), 8.0, std::nullopt, o->instances[0]->get_matrix());
        const BoundingBoxf3 b = placed(*o, e);
        std::printf("     on the moved copy: x %.3f..%.3f y %.3f..%.3f z %.3f..%.3f\n", b.min.x(), b.max.x(), b.min.y(), b.max.y(), b.min.z(), b.max.z());
        CHECK(near(b.size().x(), 8) && near(b.size().y(), 4) && near(b.center().x(), 30) && near(b.center().y(), 80) && near(b.max.z(), 40.985, 0.005),
              "on it, the logo still lands 8 x 4 mm at the top's middle, 1 mm proud (the copy's own turn and scale undone)");
        // fit on a wide bar: the height limits it
        EmbossShape s2 = b3d_door::svg_shape(BAR, "/tmp/bar.svg");
        const auto f = b3d_door::emboss_on(s2, 1.0, true, h, Vec3d(0, 1, 0), std::nullopt, Vec2d(12, 3), o->instances[0]->get_matrix());
        CHECK(near(f.width, 6) && near(f.height, 3), "fit 12 x 3 on a 2:1 bar: 6 x 3 (the height decides)");
    }
    {
        // a cup open on top: a 2 mm floor and four 2 mm walls, 20 mm tall; the ray at its top's middle falls in to the floor
        Model m2; ModelObject *cup = m2.add_object();
        auto slab = [&](float x, float y, float z, float w, float d, float h) { indexed_triangle_set s = its_make_cube(w, d, h); its_translate(s, Vec3f(x, y, z)); cup->add_volume(TriangleMesh(s)); };
        slab(0, 0, 0, 20, 20, 2); slab(0, 0, 2, 2, 20, 18); slab(18, 0, 2, 2, 20, 18); slab(2, 0, 2, 16, 2, 18); slab(2, 18, 2, 16, 2, 18);
        cup->add_instance();
        nlohmann::json ask = {{"text", "A"}, {"from", {10, 10, 25}}, {"toward", {0, 0, -1}}, {"reach", 5.5}};
        const b3d_door::EmbossAsk a = b3d_door::emboss_ask(ask, 1);
        const auto hits = b3d_door::ray_hits(*cup, *a.from, *a.toward);
        const RayHit *f = b3d_door::first_on(hits);
        bool open = false;
        try { b3d_door::check_reach(a, *f); } catch (const std::exception &e) { open = std::string(e.what()).find("open in the middle") != std::string::npos; }
        CHECK(f && near(f->point.z(), 2) && open, "reach 5.5 from 5 mm above a cup's top: the ray meets the floor at 2 mm, 23 mm on, refused as an open face");
        Model m3; ModelObject *solid = cube(m3);
        const auto ok_hits = b3d_door::ray_hits(*solid, *a.from, *a.toward);
        bool fine = true;
        try { b3d_door::check_reach(a, *b3d_door::first_on(ok_hits)); } catch (...) { fine = false; }
        CHECK(fine, "on a closed top the ray meets it 5 mm in: within reach");
    }
    {
        Model m; ModelObject *o = cube(m);
        bool refused = false;
        int d = 0;
        const CutConnectors cc = b3d_door::cut_connectors(*o, 0, Vec3d(10, 10, 10), Vec3d(0, 0, 1), nlohmann::json::parse(R"([{ "at": [10, 10] }])"), d);
        try { b3d_door::check_keep_with_connectors(b3d_door::cut_boxes(nlohmann::json{{"keep", "lower"}}), cc.size()); } catch (const std::exception &e) { refused = std::string(e.what()).find("keeps both halves") != std::string::npos; }
        bool both = true;
        try { b3d_door::check_keep_with_connectors(b3d_door::cut_boxes(nlohmann::json::object()), cc.size()); b3d_door::check_keep_with_connectors(b3d_door::cut_boxes(nlohmann::json{{"keep", "lower"}}), 0); } catch (...) { both = false; }
        CHECK(refused && both, "keep lower with a plug is refused (the tool keeps both); keep both with it, or keep lower without, goes");
    }
    {
        // a second copy 40 mm along x: the brush at its top touches it there
        Model m; ModelObject *o = cube(m);
        o->add_instance()->set_offset(Vec3d(40, 0, 0));
        const b3d_door::BrushHit far = b3d_door::brush_hit(*o, 1, Vec3d(50, 10, 20));
        CHECK(far.volume == 0 && far.dist < 1e-3, "the brush on copy 1 meets copy 1's top where it is");
        const auto on1 = b3d_door::ray_hits(*o, Vec3d(50, 10, 25), Vec3d(0, 0, -1), 1);
        CHECK(!on1.empty() && near(on1.front().point.z(), 20) && b3d_door::ray_hits(*o, Vec3d(50, 10, 25), Vec3d(0, 0, -1), 0).empty(), "emboss aimed at copy 1 meets copy 1's top; copy 0 is not there");
        CHECK(b3d_door::brush_hit(*o, 0, Vec3d(50, 10, 20)).dist > 20, "the same point is 30 mm off copy 0");
    }
    {
        Model m; ModelObject *o = cube(m);
        auto refused = [&](const char *list, const char *words) {
            int d = 0;
            try { b3d_door::cut_connectors(*o, 0, Vec3d(10, 10, 10), Vec3d(0, 0, 1), nlohmann::json::parse(list), d); }
            catch (const std::exception &e) { return std::string(e.what()).find(words) != std::string::npos; }
            return false;
        };
        CHECK(refused(R"([{ "at": [8, 10], "size": 4 }, { "at": [11, 10], "size": 4 }])", "overlap"), "two 4 mm connectors 3 mm apart overlap (each one's radius counts)");
        CHECK(!refused(R"([{ "at": [6, 10], "size": 4 }, { "at": [11, 10], "size": 4 }])", "overlap"), "5 mm apart they do not");
        int d = 0;
        const CutConnectors pins = b3d_door::cut_connectors(*o, 0, Vec3d(10, 10, 10), Vec3d(0, 0, 1), nlohmann::json::parse(R"([{ "at": [10, 10], "type": "dowel", "depth": 3 }])"), d);
        CHECK(d == 1 && near(pins[0].height, 6, 1e-6) && near(pins[0].pos.z(), 10, 1e-6), "a 3 mm dowel is a 6 mm pin across the cut (the tool doubles a prism dowel)");
        const CutConnectors plug = b3d_door::cut_connectors(*o, 0, Vec3d(10, 10, 10), Vec3d(0, 0, 1), nlohmann::json::parse(R"([{ "at": [10, 10], "depth": 3 }])"), d);
        CHECK(near(plug[0].height, 3, 1e-6) && near(plug[0].pos.z(), 11.5, 1e-6), "a 3 mm plug sits on the upper side, its middle 1.5 mm above the cut");
    }
    {
        Model m; ModelObject *o = cube(m);
        auto pieces = door_cut(*o, 10, nlohmann::json::array(), b3d_door::cut_boxes(nlohmann::json{{"keep", "upper"}}));
        CHECK(pieces.size() == 1 && near(pieces[0].height, 10), "keep upper: one piece, the 10 mm upper half");
    }
    {
        Model m; ModelObject *o = cube(m);
        auto pieces = door_cut(*o, 6, nlohmann::json::array(), b3d_door::cut_boxes(nlohmann::json{{"keep", "lower"}}));
        CHECK(pieces.size() == 1 && near(pieces[0].height, 6), "keep lower at 6 mm: one piece, the 6 mm lower half");
    }
    {
        // paint's inputs, read as the tools' boxes allow, and what each one does
        using nlohmann::json;
        std::optional<Vec3d> at;
        const b3d_door::PaintAsk p = b3d_door::paint_ask(json{{"kind", "Color"}, {"filament", 3}, {"at", {10, 10, 20}}, {"fill", "smart"}, {"fill_angle", 95}, {"radius", 3}}, 4, at);
        CHECK(p.kind == "colour" && p.state == EnforcerBlockerType(3) && at && near(at->z(), 20) && p.fill == "smart" && near(p.fill_angle, 95) && near(p.radius, 3),
              "colour in filament 3 at a point, smart fill at 95 degrees, a 3 mm brush: each read as given");
        auto refused = [&](const json &args, const char *words) {
            std::optional<Vec3d> x;
            try { b3d_door::paint_ask(args, 4, x); } catch (const std::exception &e) { return std::string(e.what()).find(words) != std::string::npos; }
            return false;
        };
        CHECK(refused(json{{"kind", "colour"}, {"filament", 5}, {"rule", "all"}}, "filament is 1 to 4"), "a filament the plate has not is refused");
        CHECK(refused(json{{"kind", "supports"}, {"at", {1, 1, 1}}, {"radius", 9}}, "0.4 to 8 mm"), "a 9 mm brush is refused, as the Radius box");
        CHECK(refused(json{{"kind", "seam"}}, "needs a rule"), "nothing to paint: refused");
        CHECK(refused(json{{"kind", "supports"}, {"rule", "height"}, {"from", 5}, {"to", 5}}, "to must be above from"), "an empty height band is refused");
        const b3d_door::PaintAsk blk = b3d_door::paint_ask(json{{"kind", "supports"}, {"as", "block"}, {"rule", "all"}}, 4, at);
        CHECK(blk.state == EnforcerBlockerType::BLOCKER && !at, "as block: the right button (blocker); no at, no brush point");

        Model m; ModelObject *o = cube(m);
        const b3d_door::BrushHit h = b3d_door::brush_hit(*o, 0, Vec3d(10, 10, 20));
        b3d_door::PaintAsk wide = p; wide.state = EnforcerBlockerType(3);
        auto fill = b3d_door::paint_object(*o, 0, wide, &h);
        CHECK(fill.faces == 12, "smart fill at 95 degrees spreads over every 90-degree edge, face to face: the whole cube (12); at 30 it kept to the top (2, above)");
        b3d_door::PaintAsk small = p; small.fill.clear(); small.radius = 1; small.clear = true;
        const size_t one = b3d_door::paint_object(*o, 0, small, &h).faces;
        Model m2; ModelObject *o2 = cube(m2);
        b3d_door::PaintAsk big = small; big.radius = 6;
        const b3d_door::BrushHit h2 = b3d_door::brush_hit(*o2, 0, Vec3d(10, 10, 20));
        b3d_door::paint_object(*o2, 0, big, &h2);
        b3d_door::paint_object(*o, 0, small, &h);
        // the painted area, from what each brush wrote: a 6 mm brush covers far more of the top than a 1 mm one
        auto painted_area = [](ModelObject *x, EnforcerBlockerType st) {
            TriangleSelector ts(x->volumes[0]->mesh());
            ts.deserialize(x->volumes[0]->mmu_segmentation_facets.get_data(), true, EnforcerBlockerType(4));
            const indexed_triangle_set got = ts.get_facets(st);
            double area = 0;
            for (const auto &f : got.indices) area += 0.5 * ((got.vertices[f(1)] - got.vertices[f(0)]).cross(got.vertices[f(2)] - got.vertices[f(0)])).norm();
            return area;
        };
        const double a1 = painted_area(o, EnforcerBlockerType(3)), a6 = painted_area(o2, EnforcerBlockerType(3));
        std::printf("     brush 1 mm: %.1f mm2 (%zu faces), brush 6 mm: %.1f mm2\n", a1, one, a6);
        CHECK(a1 > 1 && a1 < 10 && a6 > 60 && a6 < 140, "the brush paints about its own circle: 1 mm about 3 mm2, 6 mm about 113 mm2");
    }
    {
        // paint on copy 1, turned on its side (90 degrees about x): its own down-facing faces are another side of the mesh
        Model a; ModelObject *oa = cube(a);
        Model b; ModelObject *ob = cube(b);
        ob->add_instance()->set_transformation(Geometry::Transformation(Geometry::assemble_transform(Vec3d(40, 0, 20), Vec3d(M_PI / 2, 0, 0), Vec3d(1, 1, 1))));
        b3d_door::PaintAsk down; down.kind = "supports"; down.rule = "overhang";
        b3d_door::paint_object(*oa, 0, down, nullptr);
        b3d_door::paint_object(*ob, 1, down, nullptr);
        CHECK(oa->volumes[0]->supported_facets.get_data() != ob->volumes[0]->supported_facets.get_data(), "overhangs of copy 1 (turned) are another side than copy 0's: the asked copy decides");
    }
    {
        using nlohmann::json;
        const json ray = {{"text", "A"}, {"from", {0, 0, 9}}, {"toward", {0, 0, -1}}};
        json z = ray; z["fit"] = {12, 0};
        bool zero = false;
        try { b3d_door::emboss_ask(z, 1); } catch (const std::exception &e) { zero = std::string(e.what()).find("both above 0") != std::string::npos; }
        CHECK(zero, "fit [12, 0] is refused");
        b3d_door::EmbossAsk sunk = b3d_door::emboss_ask(json{{"text", "A"}, {"from", {0, 0, 9}}, {"toward", {0, 0, -1}}, {"side", "in"}, {"depth", 3}}, 1);
        bool ok = true;
        try { b3d_door::check_wall(sunk, -1); } catch (...) { ok = false; }
        CHECK(ok, "no way out of the part along the ray (no wall measured): not refused for a wall");
        // lay on a copy stretched unevenly (1, 3, 0.5) and turned: the side facing the plate's +y is the one turned there
        const Transform3d t = Geometry::assemble_transform(Vec3d::Zero(), Vec3d(0, 0, M_PI / 4), Vec3d(1, 3, 0.5));
        const Vec3d n = b3d_door::lay_normal(t, Vec3d(0, 1, 0));
        // a face whose own normal is n faces, on the plate, along the inverse-transpose of t: that must be +y
        const Vec3d on_plate = (t.linear().inverse().transpose() * n).normalized();
        CHECK(near(on_plate.y(), 1, 1e-6), "lay [0, 1, 0] on a stretched, turned copy: the face that really faces +y");
        // cut's boxes become the cut's own attributes
        b3d_door::CutBoxes bx; bx.place_upper = false; bx.flip_lower = true; bx.to_parts = true;
        ModelObjectCutAttributes at = b3d_door::cut_attributes(bx, false, 0, true);
        CHECK(!at.has(ModelObjectCutAttribute::PlaceOnCutUpper) && at.has(ModelObjectCutAttribute::FlipLower) && at.has(ModelObjectCutAttribute::CutToParts) &&
              at.has(ModelObjectCutAttribute::InvalidateCutInfo) && !at.has(ModelObjectCutAttribute::FlipUpper), "the boxes as asked: not placed, lower flipped, to parts");
        ModelObjectCutAttributes withc = b3d_door::cut_attributes(b3d_door::CutBoxes{}, true, 2, true);
        CHECK(withc.has(ModelObjectCutAttribute::CreateDowels) && withc.has(ModelObjectCutAttribute::PlaceOnCutUpper) && !withc.has(ModelObjectCutAttribute::CutToParts) &&
              !withc.has(ModelObjectCutAttribute::InvalidateCutInfo), "with two dowels: dowels made, upper placed on its cut, the cut kept as one");
    }
    {
        // limits and odd cases
        using nlohmann::json;
        Model m; ModelObject *o = cube(m);
        // a ray starting inside the part: what is behind it is not met
        auto in = b3d_door::ray_hits(*o, Vec3d(10, 10, 15), Vec3d(0, 0, 1));
        const RayHit *f = b3d_door::first_on(in);
        CHECK(f && near(f->point.z(), 20) && near(b3d_door::wall_at(in, *f), -1), "from inside, upward: the top 5 mm on, nothing past it, the bottom behind not counted");
        auto just = b3d_door::ray_hits(*o, Vec3d(10, 10, 20.5), Vec3d(0, 0, 1));
        CHECK(b3d_door::first_on(just) == nullptr, "a ray from above pointing away meets nothing (the top 0.5 mm behind it)");
        auto inside_down = b3d_door::ray_hits(*o, Vec3d(10, 10, 19.5), Vec3d(0, 0, -1));
        CHECK(b3d_door::first_on(inside_down) && near(b3d_door::first_on(inside_down)->point.z(), 0), "from just under the top, downward: the bottom, not the top behind");
        // a shared edge met twice a hair apart is one place, not a wall
        std::vector<RayHit> twice{{5.0, Vec3d::Zero(), Vec3d::UnitZ()}, {5.0000004, Vec3d::Zero(), Vec3d::UnitZ()}, {7.0, Vec3d::Zero(), Vec3d::UnitZ()}};
        CHECK(near(b3d_door::wall_at(twice, twice[0]), 2, 1e-6), "two hits 0.4 micron apart (an edge two triangles share) are one: the wall is 2 mm");
        auto ok = [](const json &a, size_t n) { try { b3d_door::emboss_ask(a, n); return true; } catch (...) { return false; } };
        const json ray = {{"text", "A"}, {"from", {0, 0, 9}}, {"toward", {0, 0, -1}}, {"volume", "modifier"}};
        json last = ray; last["filament"] = 4;
        CHECK(ok(last, 4), "the plate's last filament (4 of 4) is taken");
        json four = ray; four["from"] = {0, 0, 9, 1};
        CHECK(!ok(four, 4), "a point of four numbers is refused");
        json r0 = ray; r0["reach"] = 0;
        CHECK(!ok(r0, 4), "reach 0 is refused");
        std::optional<Vec3d> at;
        bool small = false;
        try { b3d_door::paint_ask(json{{"kind", "seam"}, {"at", {1, 1, 1}}, {"radius", 0.3}}, 4, at); } catch (const std::exception &e) { small = std::string(e.what()).find("0.4 to 8") != std::string::npos; }
        CHECK(small, "a 0.3 mm brush is refused, as the Radius box");
        bool side = false;
        try { b3d_door::cut_boxes(json{{"keep", "sideways"}}); } catch (const std::exception &e) { side = std::string(e.what()).find("both, upper or lower") != std::string::npos; }
        CHECK(side, "keep sideways is refused");
        CHECK(!b3d_door::cut_misses(o->instance_bounding_box(0), Vec3d(10, 10, 19), Vec3d(0, 0, 1)), "a cut 1 mm under the top takes the top 1 mm off (it does not miss)");
    }
    {
        // an object of two parts: a cube, and a second cube 30 mm higher on top of a stalk-free gap (z 30..50)
        Model m; ModelObject *o = cube(m);
        indexed_triangle_set up = its_make_cube(20, 20, 20); its_translate(up, Vec3f(0, 0, 30));
        o->add_volume(TriangleMesh(up));
        const b3d_door::BrushHit h = b3d_door::brush_hit(*o, 0, Vec3d(10, 10, 50));
        CHECK(h.volume == 1 && h.dist < 1e-3, "the brush at the upper part's top meets the upper part, the nearer of the two");
        const b3d_door::BrushHit l = b3d_door::brush_hit(*o, 0, Vec3d(10, 10, 20));
        CHECK(l.volume == 0 && l.dist < 1e-3, "at the lower part's top: the lower part");
        // a height band 5 to 10 mm touches only the lower part: still a change
        b3d_door::PaintAsk band; band.kind = "colour"; band.state = EnforcerBlockerType(2); band.filaments = 4; band.rule = "height"; band.z_from = 5; band.z_to = 10;
        const b3d_door::Painted p = b3d_door::paint_object(*o, 0, band, nullptr);
        CHECK(p.updated && !o->volumes[0]->mmu_segmentation_facets.empty() && o->volumes[1]->mmu_segmentation_facets.empty(), "a band on the lower part only: changed, the lower part painted, the upper not");
        // the band's size: the 4 sides of the lower cube between 5 and 10 mm, 4 x 20 x 5 = 400 mm2
        TriangleSelector ts(o->volumes[0]->mesh());
        ts.deserialize(o->volumes[0]->mmu_segmentation_facets.get_data(), true, EnforcerBlockerType(4));
        const indexed_triangle_set got = ts.get_facets(EnforcerBlockerType(2));
        double area = 0;
        for (const auto &fc : got.indices) area += 0.5 * ((got.vertices[fc(1)] - got.vertices[fc(0)]).cross(got.vertices[fc(2)] - got.vertices[fc(0)])).norm();
        std::printf("     height band 5..10 mm: %.0f mm2\n", area);
        CHECK(area > 330 && area < 470, "the band 5 to 10 mm paints about 400 mm2 of the sides (5 mm of each)");
    }
    {
        // a tilted cut: a connector given at [x, y] is put onto the tilted plane
        Model m; ModelObject *o = cube(m);
        const Vec3d n = Vec3d(0, 1, 1).normalized(), c(10, 10, 10);
        int d = 0;
        const CutConnectors cc = b3d_door::cut_connectors(*o, 0, c, n, nlohmann::json::parse(R"([{ "at": [10, 12], "type": "dowel" }])"), d);
        CHECK(cc.size() == 1 && near(n.dot(cc[0].pos - c), 0, 1e-6) && !near(cc[0].pos.z(), 10, 0.5), "a dowel at [10, 12] sits on the tilted plane (its height follows the plane)");
    }
    {
        // a copy lifted 5 mm: the cut at 10 mm on the plate is 5 mm into it
        Model m; ModelObject *o = cube(m);
        o->instances[0]->set_offset(Vec3d(0, 0, 5));
        auto pieces = door_cut(*o, 10, nlohmann::json::array());
        CHECK(pieces.size() == 2 && ((near(pieces[0].height, 15) && near(pieces[1].height, 5)) || (near(pieces[0].height, 5) && near(pieces[1].height, 15))), "a copy standing at 5 to 25 mm cut at 10: 5 and 15 mm halves");
    }
    std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
