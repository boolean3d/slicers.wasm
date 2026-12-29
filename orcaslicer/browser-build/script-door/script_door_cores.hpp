// The slicer door's geometry that needs no window (script_door.cpp includes it; script-door-cores.test builds it
// natively against libslic3r and runs it): where a ray meets an object, and the emboss shape, mesh and placement, all
// with Bambu Studio's own functions. Bambu Studio only (B3D_ORCA builds none of it).
#pragma once
#ifndef B3D_ORCA
#include <algorithm>
#include <cmath>
#include <fstream>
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

namespace b3d_door {
using namespace Slic3r;

/** Where a ray from `from` toward `dir` meets the object's parts, nearest first (the tools' own click: a ray at the mesh). */
struct RayHit { double t; Vec3d point, normal; };
inline std::vector<RayHit> ray_hits(const ModelObject &mo, const Vec3d &from, const Vec3d &dir)
{
    std::vector<RayHit> out;
    const Transform3d inst = mo.instances[0]->get_matrix();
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
    if (outlines.empty()) throw std::runtime_error("the shape has no outline to emboss");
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

} // namespace b3d_door
#endif // B3D_ORCA
