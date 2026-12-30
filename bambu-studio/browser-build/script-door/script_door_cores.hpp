// The slicer door's geometry that needs no window (script_door.cpp includes it; script-door-cores.test builds it
// natively against libslic3r and runs it): where a ray meets an object, and the emboss shape, mesh and placement, all
// with Bambu Studio's own functions. Bambu Studio only (B3D_ORCA builds none of it).
#pragma once
#ifndef B3D_ORCA
#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>
#include <boost/algorithm/string.hpp>
#include <boost/filesystem.hpp>
#include <boost/nowide/convert.hpp>

#include "libslic3r/AABBTreeIndirect.hpp"
#include "libslic3r/Emboss.hpp"
#include "libslic3r/EmbossShape.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/NSVGUtils.hpp"
#include "libslic3r/TextConfiguration.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/TriangleSelector.hpp"
#include "libslic3r/CutUtils.hpp"
#include "libslic3r/TriangleMeshSlicer.hpp"
#include <nlohmann/json.hpp>

namespace b3d_door {
using namespace Slic3r;

/** Where a ray from `from` toward `dir` meets the object's parts, nearest first (the tools' own click: a ray at the mesh). */
struct RayHit { double t; Vec3d point, normal; };
inline std::vector<RayHit> ray_hits(const ModelObject &mo, const Vec3d &from, const Vec3d &dir, size_t copy = 0)
{
    std::vector<RayHit> out;
    const Transform3d inst = mo.instances[copy]->get_matrix();
    for (const ModelVolume *mv : mo.volumes) {
        if (!mv->is_model_part()) continue;
        const Transform3d trafo = inst * mv->get_matrix();
        const Transform3d back = trafo.inverse();
        const indexed_triangle_set &its = mv->mesh().its;
        const auto tree = AABBTreeIndirect::build_aabb_tree_over_indexed_triangle_set(its.vertices, its.indices);
        const Vec3d o = back * from, d = (back.linear() * dir).normalized();
        std::vector<igl::Hit> hits;
        AABBTreeIndirect::intersect_ray_all_hits(its.vertices, its.indices, tree, o, d, hits);
        for (const igl::Hit &h : hits) {
            const Vec3d world = trafo * (o + d * double(h.t));
            Vec3d n = (trafo.linear().inverse().transpose() * its_face_normal(its, its.indices[h.id]).cast<double>()).normalized();
            if (n.dot(dir) > 0) n = -n; // the side the ray comes from
            out.push_back(RayHit{(world - from).dot(dir), world, n});
        }
    }
    std::sort(out.begin(), out.end(), [](const RayHit &a, const RayHit &b) { return a.t < b.t; });
    return out;
}

/**
 * Where the ray first meets the part (hits[i]: the face), and how thick the part is there: how far on the ray leaves
 * it again (-1: it does not). A ray across an edge shared by two triangles meets both at once: one place, not a wall.
 */
inline const RayHit *first_on(const std::vector<RayHit> &hits)
{
    for (const RayHit &h : hits) if (h.t > 0) return &h;
    return nullptr;
}
inline double wall_at(const std::vector<RayHit> &hits, const RayHit &first)
{
    for (const RayHit &h : hits) if (h.t > first.t + 1e-3) return h.t - first.t;
    return -1;
}


/** emboss's inputs, read and refused as the tools' boxes refuse them (depth: GLGizmoSVG limits.depth). */
struct EmbossAsk {
    bool svg = false;
    double depth = 1.0;
    bool is_outside = true;                   // side out: it stands out of the face; in: it goes into it
    ModelVolumeType type = ModelVolumeType::MODEL_PART;
    int filament = 0;                         // 0: the volume's default (1)
    std::optional<Vec3d> from, toward, up;
    std::optional<double> reach;              // the ray must meet the part within this many mm of from (an open face: refused)
    std::optional<double> width;
    std::optional<Vec2d> fit;
};
inline Vec3d three(const nlohmann::json &a, const char *what)
{
    if (!a.is_array() || a.size() != 3) throw std::runtime_error(std::string(what) + " is three numbers [x, y, z]");
    return Vec3d(a[0].get<double>(), a[1].get<double>(), a[2].get<double>());
}
inline EmbossAsk emboss_ask(const nlohmann::json &args, size_t filaments)
{
    EmbossAsk a;
    const bool has_svg = args.contains("svg") && args["svg"].is_string(), has_text = args.contains("text") && args["text"].is_string();
    if (has_svg == has_text) throw std::runtime_error("emboss takes svg (the SVG file's text) or text (the words), one of them");
    a.svg = has_svg;
    a.depth = args.value("depth", 1.0);
    if (!(a.depth >= 0.01 && a.depth <= 1e4)) throw std::runtime_error("depth is 0.01 mm or more, as the tool's Depth box allows");
    // The side follows the volume as in the tools (GLGizmoSVG create_emboss_data_base: is_outside = MODEL_PART): a part
    // stands out of the face; a negative part (a recess) or a modifier (flush colour) goes into it.
    const bool has_side = args.contains("side") && !args["side"].is_null(), has_vol = args.contains("volume") && !args["volume"].is_null();
    const std::string side = has_side ? args["side"].get<std::string>() : "";
    if (has_side && side != "out" && side != "in") throw std::runtime_error("side is out (it stands out of the face) or in (it goes into it)");
    const std::string vol = has_vol ? args["volume"].get<std::string>() : side == "in" ? "negative" : "part";
    if (vol == "part") a.type = ModelVolumeType::MODEL_PART;
    else if (vol == "negative") a.type = ModelVolumeType::NEGATIVE_VOLUME;
    else if (vol == "modifier") a.type = ModelVolumeType::PARAMETER_MODIFIER;
    else throw std::runtime_error("volume is part, negative or modifier (the tool's Add part, Negative part, Modifier)");
    a.is_outside = a.type == ModelVolumeType::MODEL_PART;
    if (has_side && (side == "out") != a.is_outside)
        throw std::runtime_error(a.is_outside ? "a part stands out of the face (side out); into it is a negative part (a recess) or a modifier (flush colour)"
                                              : "a " + vol + " goes into the face (side in): out of it, it would change nothing");
    if (args.contains("filament") && !args["filament"].is_null()) {
        a.filament = args["filament"].get<int>();
        if (a.filament < 1 || a.filament > int(filaments))
            throw std::runtime_error("this plate has filament 1 to " + std::to_string(filaments) + ", not " + std::to_string(a.filament));
        if (a.type == ModelVolumeType::NEGATIVE_VOLUME) throw std::runtime_error("a negative part is a hole: it prints in no filament");
    }
    if (!args.contains("from") || !args.contains("toward")) throw std::runtime_error("emboss needs from [x, y, z] and toward [dx, dy, dz] (plate mm): a ray at the face");
    a.from = three(args["from"], "from");
    a.toward = three(args["toward"], "toward");
    if (a.toward->norm() < 1e-9) throw std::runtime_error("toward must not be [0, 0, 0]");
    a.toward->normalize();
    if (args.contains("up") && !args["up"].is_null()) a.up = three(args["up"], "up");
    if (args.contains("reach") && !args["reach"].is_null()) {
        a.reach = args["reach"].get<double>();
        if (!(*a.reach > 0)) throw std::runtime_error("reach is above 0 mm");
    }
    if (args.contains("width") && !args["width"].is_null()) {
        a.width = args["width"].get<double>();
        if (*a.width <= 0) throw std::runtime_error("width is above 0 mm");
    } else if (args.contains("fit") && !args["fit"].is_null()) {
        const nlohmann::json &f = args["fit"];
        if (!f.is_array() || f.size() != 2 || !(f[0].get<double>() > 0) || !(f[1].get<double>() > 0)) throw std::runtime_error("fit is [u, v] in mm, both above 0");
        a.fit = Vec2d(f[0].get<double>(), f[1].get<double>());
    }
    return a;
}

/** With reach: a ray that meets the part only past it went through an opening (a cup's open top meets its floor). */
inline void check_reach(const EmbossAsk &a, const RayHit &first)
{
    auto mm = [](double v) { char b[32]; std::snprintf(b, sizeof b, "%.2f", v); return std::string(b); };
    if (a.reach && first.t > *a.reach + 1e-6)
        throw std::runtime_error("That face is open in the middle: the ray went " + mm(first.t) + " mm before meeting the part (" + mm(*a.reach) + " mm at most).");
}

/** A sunk logo as deep as the wall under it would go through it: refused, in the person's words. */
inline void check_wall(const EmbossAsk &a, double wall)
{
    auto mm = [](double v) { char b[32]; std::snprintf(b, sizeof b, "%.2f", v); return std::string(b); };
    if (!a.is_outside && wall > 0 && a.depth >= wall - 1e-6)
        throw std::runtime_error("The wall there is " + mm(wall) + " mm thick: a " + mm(a.depth) + " mm deep logo would go through it.");
}

/** Lay on face: the side of the copy facing `plate_dir` on the plate, in the object's own directions (what do_flatten takes). */
inline Vec3d lay_normal(const Transform3d &instance_no_offset, const Vec3d &plate_dir)
{
    if (plate_dir.norm() < 1e-9) throw std::runtime_error("lay must not be [0, 0, 0]");
    return (instance_no_offset.linear().transpose() * plate_dir.normalized()).normalized();
}

/** The Cut tool's keep / flip / place boxes from cut's inputs (keep: both | upper | lower says the two keep boxes at once). */
struct CutBoxes;
inline CutBoxes cut_boxes(const nlohmann::json &args);

/** The SVG tool's shape from an SVG file's text (GLGizmoSVG select_shape), kept at path (the 3MF stores it with the volume). */
inline EmbossShape svg_shape(const std::string &text, const std::string &path)
{
    EmbossShape shape;
    EmbossShape::SvgFile svg;
    svg.path = path;
    svg.file_data = std::make_shared<std::string>(text);
    if (init_image(svg) == nullptr) throw std::runtime_error("Nano SVG parser can't load the SVG");
    const double tolerance_mm = .1; // GLGizmoSVG get_tesselation_tolerance(1.)
    NSVGLineParams params{(tolerance_mm * tolerance_mm) / SCALING_FACTOR / SCALING_FACTOR};
    shape.shapes_with_ids = create_shape_with_ids(*svg.image, params);
    if (shape.shapes_with_ids.empty())
        throw std::runtime_error("The SVG contains some unsupported data. Please use third-party software to convert the SVG to path data before reimporting.");
    shape.svg_file = std::move(svg);
    return shape;
}

/** A font file of the program: the system font the browser port draws with (/wx-fonts, Noto Sans) or its resources/fonts. */
inline std::string font_path(const std::string &want, const std::vector<boost::filesystem::path> &dirs)
{
    auto plain = [](std::string s) { s = boost::to_lower_copy(s); s.erase(std::remove_if(s.begin(), s.end(), [](char c) { return c == ' ' || c == '-' || c == '_'; }), s.end()); return s; };
    const std::string w = plain(want.empty() ? std::string("NotoSans-Regular") : want);
    std::vector<std::string> names;
    std::string hit, near;
    for (const auto &d : dirs) {
        boost::system::error_code ec;
        for (boost::filesystem::directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec)) {
            const boost::filesystem::path p = it->path();
            const std::string ext = boost::to_lower_copy(p.extension().string());
            if (ext != ".ttf" && ext != ".otf" && ext != ".ttc") continue;
            const std::string stem = p.stem().string();
            names.push_back(stem);
            if (plain(stem) == w || plain(stem) == w + "regular") hit = p.string();
            else if (near.empty() && plain(stem).find(w) != std::string::npos) near = p.string();
        }
    }
    if (!hit.empty()) return hit;
    if (!near.empty()) return near;
    std::string list;
    for (const std::string &n : names) list += (list.empty() ? "" : ", ") + n;
    throw std::runtime_error("the program has no font \"" + want + "\"; its fonts: " + list);
}

/** The Text tool's shape from words and a font file (TextDataBase::create_shape), its middle on the point as an SVG's. */
inline EmbossShape text_shape(const std::string &words, const std::string &font_file)
{
    Emboss::FontFileWithCache font(Emboss::create_font_file(font_file.c_str()));
    if (!font.has_value()) throw std::runtime_error("the font could not be read");
    EmbossShape shape;
    const FontProp prop; // the Text tool's own size (10 mm line height); width or fit sizes it as its Size box does
    shape.scale = Emboss::get_text_shape_scale(prop, *font.font_file);
    Emboss::text2vshapes(shape, font, boost::nowide::widen(words), prop, shape.scale);
    center(shape.shapes_with_ids); // create_shape_with_ids centres an SVG the same way
    return shape;
}

/** What emboss puts on: the volume's mesh, its matrix in the object, and its size on the face. */
struct Embossed { TriangleMesh mesh; Transform3d volume_tr; double width, height; };

/**
 * The mesh as EmbossJob's try_create_mesh makes it (the outlines united, pushed `depth` along their Z: a raised one
 * starting just under the face, a sunk one ending just above it), placed as the tools place a shape where the person
 * clicks (start_create_volume_on_surface_job: create_transformation_onto_surface at the hit), turned about the face's
 * normal so its top points along `up` read from outside (the tool's rotation handle), and sized by the Size box with
 * the lock on (the volume scaled in its own x and y): `width` mm, else the most that fits in `fit`.
 */
inline Embossed emboss_on(EmbossShape &shape, double depth, bool is_outside, const RayHit &hit, const std::optional<Vec3d> &up,
                          const std::optional<double> &width, const std::optional<Vec2d> &fit, const Transform3d &instance)
{
    shape.projection.depth = depth;
    shape.projection.use_surface = false;
    const ExPolygons outlines = union_with_delta(shape, Emboss::UNION_DELTA, Emboss::UNION_MAX_ITERATIN);
    if (outlines.empty()) throw std::runtime_error("the shape has no outline to emboss (text: the font has no letters for it; font names another)");
    const float safe = 0.015f; // EmbossJob.cpp SAFE_SURFACE_OFFSET [mm]
    const double scale = shape.scale;
    const float offset = is_outside ? -safe : (safe - float(depth));
    Emboss::ProjectTransform project(std::make_unique<Emboss::ProjectZ>(depth / scale),
                                     Eigen::Translation<double, 3>(0., 0., double(offset)) * Eigen::Scaling(scale));
    TriangleMesh mesh(polygons2model(outlines, project));
    if (mesh.its.empty()) throw std::runtime_error("Can't create empty volume.");

    const BoundingBox ob = get_extents(outlines);
    const double w = ob.size().x() * scale, h = ob.size().y() * scale;
    double k = 1;
    if (width) k = *width / w;
    else if (fit) k = std::min(fit->x() / w, fit->y() / h);
    if (!(k > 0) || !std::isfinite(k)) throw std::runtime_error("the logo's size could not be worked out");

    const Vec3d n = hit.normal;
    Transform3d tr = Emboss::create_transformation_onto_surface(hit.point, n, 0.9 /* SurfaceDrag.hpp UP_LIMIT */);
    if (up) {
        Vec3d want = *up - n * n.dot(*up);
        if (want.norm() > 1e-6) {
            want.normalize();
            const Vec3d y = tr.linear().col(1).normalized();
            tr = tr * Eigen::AngleAxisd(std::atan2(n.dot(y.cross(want)), y.dot(want)), Vec3d::UnitZ());
        }
    }
    tr = tr * Eigen::Scaling(k, k, 1.);
    return Embossed{std::move(mesh), instance.inverse() * tr, w * k, h * k};
}


// ---- paint: the painting tools' own TriangleSelector calls on an object's parts ----------------------------------

/** What the brush is asked to do (door paint with kind). */
struct PaintAsk {
    std::string kind;                         // supports, seam, colour
    EnforcerBlockerType state = EnforcerBlockerType::ENFORCER;
    std::string rule;                         // overhang, all, height, or none
    float angle = 30.f, overhangs_only = 0.f, radius = 1.f, fill_angle = 30.f;
    double z_from = 0, z_to = 0;
    bool clear = false;
    std::string fill;                         // smart, or none: the round brush
    size_t filaments = 1;                     // the plate's filaments (colour painting reads its states with them)
};

/**
 * paint's inputs (kind, as, filament, rule, angle, from / to, at, radius, fill, fill_angle, overhangs_only, clear), read
 * and refused as the painting tools' own boxes allow them. at: the point the brush is put down, plate mm.
 */
inline PaintAsk paint_ask(const nlohmann::json &args, size_t filaments, std::optional<Vec3d> &at)
{
    PaintAsk a;
    const std::string kind = boost::algorithm::to_lower_copy(args.value("kind", std::string()));
    const bool colour = kind == "colour" || kind == "color";
    if (kind != "supports" && kind != "seam" && !colour)
        throw std::runtime_error("kind is supports, seam or colour (the Support painting, Seam painting and Color painting tools)");
    a.kind = colour ? "colour" : kind;
    a.filaments = filaments;
    // What the brush paints: left button (enforce / the picked filament), right button (block), or the eraser.
    const std::string as = args.value("as", colour ? "filament" : "enforce");
    if (as == "erase") a.state = EnforcerBlockerType::NONE;
    else if (colour) {
        const int f = args.value("filament", 0);
        if (f < 1 || f > int(filaments))
            throw std::runtime_error("filament is 1 to " + std::to_string(filaments) + " (the plate's filaments, as Color painting lists them)");
        a.state = EnforcerBlockerType(f);
    } else if (as == "enforce") a.state = EnforcerBlockerType::ENFORCER;
    else if (as == "block") a.state = EnforcerBlockerType::BLOCKER;
    else throw std::runtime_error("as is enforce, block or erase");
    a.rule = args.value("rule", std::string());
    a.clear = args.value("clear", false); // the tool's "Erase all painting"
    if (args.contains("at")) at = three(args["at"], "at"); else at.reset();
    if (a.rule.empty() && !at && !a.clear)
        throw std::runtime_error("paint needs a rule (overhang, all, height) or a region (at: [x, y, z] with radius, or fill: smart), or clear: true");
    if (!a.rule.empty() && a.rule != "overhang" && a.rule != "all" && a.rule != "height") throw std::runtime_error("rule is overhang, all or height");
    a.overhangs_only = args.value("overhangs_only", 0.f);   // "On overhangs only" with its angle, under the brush
    a.angle = args.value("angle", 30.f);                    // the support tool's "Highlight overhang areas" angle
    a.radius = args.value("radius", 1.f);                   // the brush's Radius box
    if (at && (a.radius < 0.4f || a.radius > 8.f)) throw std::runtime_error("radius is 0.4 to 8 mm, as the brush's box allows");
    a.fill = args.value("fill", std::string());
    if (!a.fill.empty() && a.fill != "smart") throw std::runtime_error("fill is smart (left out: the round brush)");
    a.fill_angle = args.value("fill_angle", 30.f);          // the smart fill angle
    if (a.rule == "height") {
        if (!args.contains("from") || !args.contains("to")) throw std::runtime_error("the height rule needs from and to (mm above the plate)");
        a.z_from = args["from"].get<double>(); a.z_to = args["to"].get<double>();
        if (!(a.z_to > a.z_from)) throw std::runtime_error("to must be above from");
    }
    return a;
}

/** The place on a part nearest to `where` (plate mm): what the brush touches there. volume -1: no part. */
struct BrushHit { int volume = -1; int facet = -1; Vec3f point = Vec3f::Zero(); double dist = 1e30; };
inline BrushHit brush_hit(const ModelObject &mo, int copy, const Vec3d &where)
{
    BrushHit hit;
    const Transform3d inst = mo.instances[copy]->get_matrix();
    int vi = -1;
    for (const ModelVolume *mv : mo.volumes) {
        ++vi;
        if (!mv->is_model_part()) continue;
        const Transform3d trafo = inst * mv->get_matrix();
        const indexed_triangle_set &its = mv->mesh().its;
        const auto tree = AABBTreeIndirect::build_aabb_tree_over_indexed_triangle_set(its.vertices, its.indices);
        const Vec3f local = (trafo.inverse() * where).cast<float>();
        size_t facet = 0; Vec3f on;
        const float d2 = AABBTreeIndirect::squared_distance_to_indexed_triangle_set(its.vertices, its.indices, tree, local, facet, on);
        if (d2 < 0) continue;
        const double d = ((trafo * on.cast<double>()) - where).norm();
        if (d < hit.dist) { hit.volume = vi; hit.facet = int(facet); hit.point = on; hit.dist = d; }
    }
    return hit;
}

inline FacetsAnnotation &facets_of(ModelVolume &mv, const std::string &kind)
{
    return kind == "supports" ? mv.supported_facets : kind == "seam" ? mv.seam_facets : mv.mmu_segmentation_facets;
}

/**
 * Paints the object's parts as the tools do: a rule (GLGizmoFdmSupports::select_facets_by_angle for overhangs, every
 * face, the Color painting tool's Height range brush) and/or the region at `hit` (smart fill, or one dab of the
 * sphere brush, GLGizmoPainterBase), written back as the tools' update_model_object() writes it.
 * -> the faces now carrying that paint, and whether anything changed.
 */
struct Painted { size_t faces = 0; bool updated = false; };
inline Painted paint_object(ModelObject &mo, int copy, const PaintAsk &a, const BrushHit *hit)
{
    Painted out;
    const ModelInstance *mi = mo.instances[copy];
    const Transform3d inst = mi->get_matrix(), inst_nt = mi->get_matrix(true);
    const TriangleSelector::ClippingPlane no_clip;
    const bool colour = a.kind == "colour";
    int vi = -1;
    for (ModelVolume *mv : mo.volumes) {
        ++vi;
        if (!mv->is_model_part()) continue;
        const Transform3d trafo = inst * mv->get_matrix(), trafo_nt = inst_nt * mv->get_matrix(true);
        FacetsAnnotation &fa = facets_of(*mv, a.kind);
        TriangleSelector ts(mv->mesh());
        if (colour) ts.deserialize(fa.get_data(), true, EnforcerBlockerType(std::min(a.filaments, size_t(EnforcerBlockerType::ExtruderMax))));
        else ts.deserialize(fa.get_data(), true);
        if (a.clear) ts.reset();
        const indexed_triangle_set &its = mv->mesh().its;
        if (a.rule == "overhang") {
            const float threshold = (float(M_PI) / 180.f) * a.angle;
            const Vec3f down  = (trafo_nt.inverse() * (-Vec3d::UnitZ())).cast<float>().normalized();
            const Vec3f limit = (trafo_nt.inverse() * Vec3d(std::sin(threshold), 0, -std::cos(threshold))).cast<float>().normalized();
            const float dot_limit = limit.dot(down);
            int i = 0;
            for (const stl_triangle_vertex_indices &face : its.indices) {
                if (its_face_normal(its, face).dot(down) > dot_limit) ts.set_facet(i, a.state);
                ++i;
            }
        } else if (a.rule == "all") {
            for (int i = 0; i < int(its.indices.size()); ++i) ts.set_facet(i, a.state);
        } else if (a.rule == "height") {
            // With this cursor select_patch itself starts from every face in the band, so the start face is not used.
            const Vec3f camera = (trafo.inverse() * (trafo * Vec3d::Zero() + Vec3d(0, 0, 1000))).cast<float>();
            auto cursor = TriangleSelector::SinglePointCursor::cursor_factory(float(a.z_from), camera, float(a.z_to - a.z_from), trafo, no_clip);
            ts.select_patch(0, std::move(cursor), a.state, trafo_nt, true, a.overhangs_only);
        }
        if (hit && vi == hit->volume) {
            if (a.fill == "smart") {
                ts.seed_fill_select_triangles(hit->point, hit->facet, trafo_nt, no_clip, a.fill_angle, a.overhangs_only, true);
                ts.seed_fill_apply_on_triangles(a.state);
            } else {
                const Vec3f camera = (trafo.inverse() * (trafo * hit->point.cast<double>() + Vec3d(0, 0, 1000))).cast<float>();
                auto cursor = TriangleSelector::SinglePointCursor::cursor_factory(hit->point, camera, a.radius, TriangleSelector::SPHERE, trafo, no_clip);
                ts.select_patch(hit->facet, std::move(cursor), a.state, trafo_nt, true, a.overhangs_only);
            }
        }
        if (a.state != EnforcerBlockerType::NONE) out.faces += size_t(ts.num_facets(a.state));
        out.updated |= fa.set(ts);
    }
    return out;
}

// ---- cut: the Cut tool's plane, connectors and Perform cut ------------------------------------------------------

/** The plane's turn: the tool's level plane (normal +z) turned to `normal`. */
inline Transform3d cut_rotation(const Vec3d &normal) { return Transform3d(Eigen::Quaterniond::FromTwoVectors(Vec3d::UnitZ(), normal)); }

/** True when every corner of the copy's box is on one side of the plane (or on it): the cut takes nothing off. */
inline bool cut_misses(const BoundingBoxf3 &box, const Vec3d &center, const Vec3d &normal)
{
    int above = 0, below = 0;
    for (int i = 0; i < 8; ++i) {
        const Vec3d c((i & 1) ? box.max.x() : box.min.x(), (i & 2) ? box.max.y() : box.min.y(), (i & 4) ? box.max.z() : box.min.z());
        const double d = normal.dot(c - center);
        if (d > 0.01) ++above; else if (d < -0.01) ++below;
    }
    return above == 0 || below == 0;
}

/**
 * The connectors as the tool's Connectors mode adds them on the cut ({ at [x, y] plate mm, type, shape, style, size,
 * depth, size_tolerance, depth_tolerance }), set as GLGizmoAdvancedCut::apply_connectors_in_model sets them, and
 * refused where the tool refuses them (is_outside_of_cut_contour, its outside-the-box check, is_conflict_for_connector).
 */
inline CutConnectors cut_connectors(const ModelObject &mo, int copy, const Vec3d &center, const Vec3d &normal, const nlohmann::json &list, int &dowels)
{
    auto mm = [](double v) { char b[32]; std::snprintf(b, sizeof b, "%.2f", v); return std::string(b); };
    const ModelInstance *mi = mo.instances[copy];
    const BoundingBoxf3 box = mo.instance_bounding_box(size_t(copy));
    const Transform3d rotate_m = cut_rotation(normal);
    CutConnectors connectors;
    std::vector<Vec3d> on_cut; // each connector's centre on the cut, plate mm
    dowels = 0;
    for (const nlohmann::json &c : list) {
        const std::string type = c.value("type", "plug"), style = c.value("style", "prism"), shape = c.value("shape", "circle");
        CutConnectorAttributes attribs;
        if (type == "plug") attribs.type = CutConnectorType::Plug;
        else if (type == "dowel") attribs.type = CutConnectorType::Dowel;
        else throw std::runtime_error("a connector's type is plug or dowel");
        if (style == "prism") attribs.style = CutConnectorStyle::Prizm;
        else if (style == "frustum" && attribs.type == CutConnectorType::Plug) attribs.style = CutConnectorStyle::Frustum;
        else throw std::runtime_error("a connector's style is prism, or frustum for a plug (the tool greys it out for a dowel)");
        if (shape == "circle") attribs.shape = CutConnectorShape::Circle;
        else if (shape == "square") attribs.shape = CutConnectorShape::Square;
        else if (shape == "hexagon") attribs.shape = CutConnectorShape::Hexagon;
        else if (shape == "triangle") attribs.shape = CutConnectorShape::Triangle;
        else throw std::runtime_error("a connector's shape is circle, square, hexagon or triangle");
        // The tool's Size and Depth boxes and their tolerances (GLGizmoAdvancedCut.hpp: 2.5, 3, 0.1 and 0.1).
        const float size = c.value("size", 2.5f), depth = c.value("depth", 3.f);
        const float size_tol = c.value("size_tolerance", CUT_TOLERANCE), depth_tol = c.value("depth_tolerance", CUT_TOLERANCE);
        if (size <= 0 || depth <= 0) throw std::runtime_error("a connector's size and depth are above 0");
        if (!c.contains("at") || !c["at"].is_array() || c["at"].size() < 2) throw std::runtime_error("a connector needs at: [x, y] on the cut (plate mm)");
        Vec3d w(c["at"][0].get<double>(), c["at"][1].get<double>(), c["at"].size() > 2 ? c["at"][2].get<double>() : center.z());
        w -= normal * normal.dot(w - center); // onto the cut plane (GLGizmoAdvancedCut::put_connectors_on_cut_plane)
        CutConnector cc(w - mi->get_offset(), rotate_m, size * 0.5f, depth, size_tol, depth_tol, attribs);
        if (cc.attribs.type == CutConnectorType::Dowel) {
            if (cc.attribs.style == CutConnectorStyle::Prizm) cc.height *= 2;
            ++dowels;
        } else
            cc.pos += normal * 0.5 * double(cc.height);
        connectors.push_back(cc);
        on_cut.push_back(w);
    }
    if (connectors.empty()) return connectors;
    // The cut face, sliced in the plane's own frame, and each connector's rim (60 points for a circle) inside it.
    const Transform3d to_plane = (Geometry::translation_transform(center) * rotate_m).inverse();
    ExPolygons face;
    for (const ModelVolume *mv : mo.volumes) {
        if (!mv->is_model_part()) continue;
        MeshSlicingParamsEx sp;
        sp.trafo = to_plane * mi->get_matrix() * mv->get_matrix();
        const std::vector<ExPolygons> cut_face = slice_mesh_ex(mv->mesh().its, std::vector<float>{0.f}, sp);
        if (!cut_face.empty()) append(face, cut_face.front());
    }
    for (size_t i = 0; i < connectors.size(); ++i) {
        const CutConnector &cc = connectors[i];
        const Vec3d c2 = to_plane * on_cut[i];
        const int sectors = cc.attribs.shape == CutConnectorShape::Triangle ? 3 : cc.attribs.shape == CutConnectorShape::Square ? 4 :
                            cc.attribs.shape == CutConnectorShape::Hexagon ? 6 : 60;
        std::vector<Vec2d> rim{Vec2d(c2.x(), c2.y())};
        for (int k = 0; k < sectors; ++k) {
            const double a = 2 * M_PI * k / sectors;
            rim.emplace_back(c2.x() - std::sin(a) * cc.radius, c2.y() + std::cos(a) * cc.radius);
        }
        for (const Vec2d &q : rim) {
            const Point pt = Point::new_scale(q);
            if (std::none_of(face.begin(), face.end(), [&pt](const ExPolygon &e) { return e.contains(pt); }))
                throw std::runtime_error("connector " + std::to_string(i + 1) + " is not inside the cut face (part of it would be over air or a hole)");
        }
        // ... and its whole body, at its full depth, inside the object's box: a plug on one side of the cut, a dowel across it.
        const Vec3d mid = cc.attribs.type == CutConnectorType::Dowel ? on_cut[i] : on_cut[i] + normal * 0.5 * double(cc.height);
        const Vec3d u = rotate_m * Vec3d::UnitX(), v = rotate_m * Vec3d::UnitY();
        for (int k = 0; k < 8; ++k) {
            const Vec3d corner = mid + normal * ((k & 1) ? 0.5 : -0.5) * double(cc.height) + u * ((k & 2) ? 1. : -1.) * double(cc.radius) +
                                 v * ((k & 4) ? 1. : -1.) * double(cc.radius);
            if (!box.contains(corner))
                throw std::runtime_error("connector " + std::to_string(i + 1) + " does not fit in the object at its depth (" + mm(cc.height) + " mm): make it shallower or move it in");
        }
        for (size_t j = 0; j < i; ++j)
            if ((on_cut[j] - on_cut[i]).norm() < double(connectors[j].radius + cc.radius))
                throw std::runtime_error("connectors " + std::to_string(j + 1) + " and " + std::to_string(i + 1) + " overlap");
    }
    return connectors;
}

/** The tool's keep / flip / place boxes as the cut's attributes (GLGizmoAdvancedCut::perform_cut). */
struct CutBoxes { bool keep_upper = true, keep_lower = true, flip_upper = false, flip_lower = false, place_upper = true, place_lower = false, to_parts = false; };

inline CutBoxes cut_boxes(const nlohmann::json &args)
{
    CutBoxes b;
    b.keep_upper = args.value("keep_upper", true); b.keep_lower = args.value("keep_lower", true);
    if (args.contains("keep")) {
        const std::string keep = args["keep"].get<std::string>();
        if (keep != "both" && keep != "upper" && keep != "lower") throw std::runtime_error("keep is both, upper or lower");
        b.keep_upper = keep != "lower"; b.keep_lower = keep != "upper";
    }
    b.flip_upper = args.value("flip_upper", false); b.flip_lower = args.value("flip_lower", false);
    b.place_upper = args.value("place_on_cut_upper", true); b.place_lower = args.value("place_on_cut_lower", false);
    b.to_parts = args.value("to_parts", false);
    if (!b.keep_upper && !b.keep_lower) throw std::runtime_error("keep at least one half (keep_upper, keep_lower)");
    return b;
}
/** With connectors the Cut tool keeps both halves (its keep boxes are greyed): keeping one is refused, not ignored. */
inline void check_keep_with_connectors(const CutBoxes &b, size_t connectors)
{
    if (connectors && !(b.keep_upper && b.keep_lower))
        throw std::runtime_error("with connectors the Cut tool keeps both halves (a plug or dowel joins them): leave out keep, or cut without connectors");
}

inline ModelObjectCutAttributes cut_attributes(const CutBoxes &b, bool has_connectors, int dowels, bool cut_id_invalid)
{
    return only_if(has_connectors ? true : b.keep_upper, ModelObjectCutAttribute::KeepUpper) |
           only_if(has_connectors ? true : b.keep_lower, ModelObjectCutAttribute::KeepLower) |
           only_if(has_connectors ? false : b.to_parts, ModelObjectCutAttribute::CutToParts) |
           only_if(b.place_upper, ModelObjectCutAttribute::PlaceOnCutUpper) | only_if(b.place_lower, ModelObjectCutAttribute::PlaceOnCutLower) |
           only_if(b.flip_upper, ModelObjectCutAttribute::FlipUpper) | only_if(b.flip_lower, ModelObjectCutAttribute::FlipLower) |
           only_if(dowels > 0, ModelObjectCutAttribute::CreateDowels) |
           only_if(!has_connectors && cut_id_invalid, ModelObjectCutAttribute::InvalidateCutInfo);
}

/**
 * The Cut tool's Perform cut on a plane through center facing normal (its get_cut_matrix). The objects it makes are
 * the Cut's until it ends (~Cut clears them): `use` takes them while they are alive (the plater's
 * apply_cut_object_to_model clones them). -> false when the cut made nothing.
 */
inline bool cut_with_plane(ModelObject &mo, int copy, const Vec3d &center, const Vec3d &normal, ModelObjectCutAttributes attributes,
                           const std::function<void(const ModelObjectPtrs &)> &use)
{
    Cut c(&mo, copy, Geometry::translation_transform(center - mo.instances[copy]->get_offset()) * cut_rotation(normal), attributes);
    c.set_offset_for_two_part = true;
    const ModelObjectPtrs &made = c.perform_with_plane();
    if (c.was_canceled() || made.empty()) return false;
    use(made);
    return true;
}

} // namespace b3d_door
#endif // B3D_ORCA
