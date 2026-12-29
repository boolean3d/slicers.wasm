// The slicer door's hand tools: paint, layers, cut and transform, as a person uses them in Bambu Studio, with the
// program's own functions (script_door.cpp holds the rest of the door; its run() hands these four names here).
//
//   paint      the support, seam and colour painting gizmos: by a rule (overhangs past an angle, every face, a height
//              band) or a region (the brush at a point, or smart fill from the face at a point). Written into the model
//              the way the gizmos' own update_model_object() writes it (GLGizmoFdmSupports.cpp:644, GLGizmoSeam.cpp:419,
//              GLGizmoMmuSegmentation.cpp:873), with the gizmos' own TriangleSelector calls (GLGizmoPainterBase.cpp:933,
//              :985-1006).
//   layers     the Preview's layer slider and its right-click menu: Add Pause, Change Filament > Filament N, Add Custom
//              G-code, Add Custom Template, Delete (IMSlider::render_add_menu / render_edit_menu, IMSlider.cpp:1348).
//   cut        the Cut tool (planar) with its connectors, plugs or dowels, and its keep / flip / place-on-cut boxes, then
//              Perform cut (GLGizmoAdvancedCut::perform_cut, GLGizmoAdvancedCut.cpp:1249).
//   transform  the Move / Rotate / Scale boxes (GizmoObjectManipulation::on_change) and Lay on face
//              (GLCanvas3D::do_flatten, what the Lay on face gizmo calls).
// Every change takes the program's own undo step.
#include <cmath>
#include <functional>
#include <nlohmann/json.hpp>
#include <boost/algorithm/string.hpp>
#include <wx/app.h>
#include <wx/glcanvas.h>

#include "libslic3r/Model.hpp"
#include "libslic3r/Geometry.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/CustomGCode.hpp"
#include "libslic3r/CutUtils.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/TriangleSelector.hpp"
#include "libslic3r/AABBTreeIndirect.hpp"
#include "libslic3r/AppConfig.hpp"
#include "libslic3r/TriangleMeshSlicer.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/PartPlate.hpp"
#include "slic3r/GUI/GLCanvas3D.hpp"
#include "slic3r/GUI/GCodeViewer.hpp"
#include "slic3r/GUI/IMSlider.hpp"
#include "slic3r/GUI/Selection.hpp"
#include "slic3r/GUI/GUI_ObjectList.hpp"
#include "slic3r/GUI/Gizmos/GLGizmosManager.hpp"
#include "slic3r/GUI/Gizmos/GizmoObjectManipulation.hpp"

#include "script_door_actions.hpp"

using json = nlohmann::json;
using namespace Slic3r;
using namespace Slic3r::GUI;

namespace Slic3r { namespace GUI {
// The Cut tool's own steps around a cut, free functions of GLGizmoAdvancedCut.cpp (:1193, :1243) not in its header.
void update_object_cut_id(CutObjectBase &cut_id, ModelObjectCutAttributes attributes, const int dowels_count);
void synchronize_model_after_cut(Model &model, const CutObjectBase &cut_id);
}} // namespace Slic3r::GUI

namespace {

struct ActionError : std::runtime_error { using std::runtime_error::runtime_error; };

std::string num(double v) { char b[32]; std::snprintf(b, sizeof b, "%.2f", v); return b; }
json vec(const Vec3d &v) { return json::array({std::round(v.x() * 100) / 100, std::round(v.y() * 100) / 100, std::round(v.z() * 100) / 100}); }

Plater &plater()
{
    Plater *p = wxGetApp().plater();
    if (!p) throw ActionError("the program is still starting (no plate yet)");
    return *p;
}

GLCanvas3D &view3d()
{
    GLCanvas3D *c = plater().get_view3D_canvas3D();
    if (!c) throw ActionError("there is no 3D view yet");
    return *c;
}

Vec3d vec3(const json &a, const char *what)
{
    if (!a.is_array() || a.size() != 3) throw ActionError(std::string(what) + " is three numbers [x, y, z]");
    return Vec3d(a[0].get<double>(), a[1].get<double>(), a[2].get<double>());
}

// The object a person clicks (door "objects" numbers them from 0) and which of its copies (from 0).
struct Picked { ModelObject *mo; int object; int copy; };

Picked picked(const json &args)
{
    if (!args.contains("object")) throw ActionError("which object? object: its number (status lists them, from 0)");
    const int idx = args["object"].get<int>();
    Model &m = plater().model();
    if (idx < 0 || idx >= int(m.objects.size())) throw ActionError("there is no object " + std::to_string(idx));
    ModelObject *mo = m.objects[idx];
    const int copy = args.value("copy", 0);
    if (copy < 0 || copy >= int(mo->instances.size()))
        throw ActionError("object " + std::to_string(idx) + " has " + std::to_string(mo->instances.size()) + " copies (copy counts from 0)");
    return {mo, idx, copy};
}

// The copy selected, as a click on it selects it (door select does the same for a whole object).
void select_copy(const Picked &p)
{
    GLCanvas3D &c = view3d();
    c.get_selection().add_instance(unsigned(p.object), unsigned(p.copy), true);
    wxGetApp().obj_list()->update_selections();
    wxPostEvent(c.get_wxglcanvas(), SimpleEvent(EVT_GLCANVAS_OBJECT_SELECT));
}

// ---- paint ------------------------------------------------------------------------------------------------------

FacetsAnnotation &facets_of(ModelVolume *mv, const std::string &kind)
{
    if (kind == "supports") return mv->supported_facets;
    if (kind == "seam") return mv->seam_facets;
    return mv->mmu_segmentation_facets; // colour
}

size_t filament_count() { return wxGetApp().preset_bundle->filament_presets.size(); }

json paint(const json &args)
{
    const std::string kind = boost::algorithm::to_lower_copy(args.value("kind", std::string()));
    const bool colour = kind == "colour" || kind == "color";
    if (kind != "supports" && kind != "seam" && !colour)
        throw ActionError("kind is supports, seam or colour (the Support painting, Seam painting and Color painting tools)");
    const Picked p = picked(args);

    // What the brush paints: left button (enforce / the picked filament), right button (block), or the eraser.
    const std::string as = args.value("as", colour ? "filament" : "enforce");
    EnforcerBlockerType state = EnforcerBlockerType::NONE;
    if (as == "erase") state = EnforcerBlockerType::NONE;
    else if (colour) {
        const int f = args.value("filament", 0);
        if (f < 1 || f > int(filament_count()))
            throw ActionError("filament is 1 to " + std::to_string(filament_count()) + " (the plate's filaments, as Color painting lists them)");
        state = EnforcerBlockerType(f);
    } else if (as == "enforce") state = EnforcerBlockerType::ENFORCER;
    else if (as == "block") state = EnforcerBlockerType::BLOCKER;
    else throw ActionError("as is enforce, block or erase");

    const std::string rule = args.value("rule", std::string());
    const bool clear = args.value("clear", false); // the tool's "Erase all painting"
    const bool at    = args.contains("at");
    if (rule.empty() && !at && !clear)
        throw ActionError("paint needs a rule (overhang, all, height) or a region (at: [x, y, z] with radius, or fill: smart), or clear: true");
    if (!rule.empty() && rule != "overhang" && rule != "all" && rule != "height") throw ActionError("rule is overhang, all or height");

    // "On overhangs only" with its angle, as the painting tools offer it under the brush.
    const float overhangs_only = args.value("overhangs_only", 0.f);
    const float angle  = args.value("angle", 30.f);           // overhang rule: the support tool's "Highlight overhang areas" angle
    const float radius = args.value("radius", 1.f);           // the brush's Radius box (0.4 to 8 mm)
    if (at && (radius < 0.4f || radius > 8.f)) throw ActionError("radius is 0.4 to 8 mm, as the brush's box allows");
    const std::string fill = args.value("fill", std::string());
    const float fill_angle = args.value("fill_angle", 30.f);  // the smart fill angle (0 to 90)
    double z_from = 0, z_to = 0;
    if (rule == "height") {
        if (!args.contains("from") || !args.contains("to")) throw ActionError("the height rule needs from and to (mm above the plate)");
        z_from = args["from"].get<double>(); z_to = args["to"].get<double>();
        if (!(z_to > z_from)) throw ActionError("to must be above from");
    }

    // A painting tool that is open holds its own copy of the paint and would write it back over this on closing.
    view3d().reset_all_gizmos();

    ModelObject *mo = p.mo;
    const ModelInstance *mi = mo->instances[p.copy];
    const Transform3d inst    = mi->get_matrix();
    const Transform3d inst_nt = mi->get_matrix(true);
    const TriangleSelector::ClippingPlane no_clip;

    // The region's point, in plate mm: the part of the object nearest to it is the one the brush touches.
    struct Hit { int volume = -1; int facet = -1; Vec3f point; double dist = 1e30; };
    Hit hit;
    if (at) {
        const Vec3d where = vec3(args["at"], "at");
        int vi = -1;
        for (ModelVolume *mv : mo->volumes) {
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
        if (hit.volume < 0) throw ActionError("object " + std::to_string(p.object) + " has no part to paint");
        if (hit.dist > std::max<double>(radius, 1.0))
            throw ActionError("at is " + num(hit.dist) + " mm from the object's surface; give a point on it (plate mm)");
    }

    size_t painted = 0;
    bool   updated = false;
    {
        Plater::TakeSnapshot snapshot(&plater(), colour ? "Door: color painting" : kind == "seam" ? "Door: seam painting" : "Door: support painting");
        int vi = -1;
        for (ModelVolume *mv : mo->volumes) {
            ++vi;
            if (!mv->is_model_part()) continue;
            const Transform3d trafo    = inst * mv->get_matrix();
            const Transform3d trafo_nt = inst_nt * mv->get_matrix(true);
            FacetsAnnotation &fa = facets_of(mv, colour ? "colour" : kind);
            TriangleSelector ts(mv->mesh());
            if (colour) ts.deserialize(fa.get_data(), true, EnforcerBlockerType(std::min(filament_count(), size_t(EnforcerBlockerType::ExtruderMax))));
            else ts.deserialize(fa.get_data(), true);
            if (clear) ts.reset();
            const indexed_triangle_set &its = mv->mesh().its;

            if (rule == "overhang") {
                // GLGizmoFdmSupports::select_facets_by_angle (GLGizmoFdmSupports.cpp:605): faces turned down past the angle.
                const float threshold = (float(M_PI) / 180.f) * angle;
                const Vec3f down  = (trafo_nt.inverse() * (-Vec3d::UnitZ())).cast<float>().normalized();
                const Vec3f limit = (trafo_nt.inverse() * Vec3d(std::sin(threshold), 0, -std::cos(threshold))).cast<float>().normalized();
                const float dot_limit = limit.dot(down);
                int idx = 0;
                for (const stl_triangle_vertex_indices &face : its.indices) {
                    if (its_face_normal(its, face).dot(down) > dot_limit) ts.set_facet(idx, state);
                    ++idx;
                }
            } else if (rule == "all") {
                for (int idx = 0; idx < int(its.indices.size()); ++idx) ts.set_facet(idx, state);
            } else if (rule == "height") {
                // The Color painting tool's Height range brush (GLGizmoPainterBase.cpp:933). With this cursor select_patch
                // itself starts from every face in the band (TriangleSelector.cpp:333), so the start face is not used.
                const Vec3f camera = (trafo.inverse() * (trafo * Vec3d::Zero() + Vec3d(0, 0, 1000))).cast<float>();
                auto cursor = TriangleSelector::SinglePointCursor::cursor_factory(float(z_from), camera, float(z_to - z_from), trafo, no_clip);
                ts.select_patch(0, std::move(cursor), state, trafo_nt, true, overhangs_only);
            }

            if (at && vi == hit.volume) {
                if (fill == "smart") {
                    // Smart fill: the faces joined to the one at the point within the angle (GLGizmoPainterBase.cpp:987).
                    ts.seed_fill_select_triangles(hit.point, hit.facet, trafo_nt, no_clip, fill_angle, overhangs_only, true);
                    ts.seed_fill_apply_on_triangles(state);
                } else if (fill.empty()) {
                    // One dab of the sphere brush (GLGizmoPainterBase.cpp:1003).
                    const Vec3f camera = (trafo.inverse() * (trafo * hit.point.cast<double>() + Vec3d(0, 0, 1000))).cast<float>();
                    auto cursor = TriangleSelector::SinglePointCursor::cursor_factory(hit.point, camera, radius, TriangleSelector::SPHERE, trafo, no_clip);
                    ts.select_patch(hit.facet, std::move(cursor), state, trafo_nt, true, overhangs_only);
                } else throw ActionError("fill is smart (left out: the round brush)");
            }

            if (state != EnforcerBlockerType::NONE) painted += size_t(ts.num_facets(state));
            updated |= fa.set(ts);
        }
    }
    if (updated) {
        // The rest of the gizmos' update_model_object: the object list's paint marks, the plate, a new slice.
        wxGetApp().obj_list()->update_info_items(size_t(p.object));
        if (colour) plater().get_partplate_list().notify_instance_update(p.object, 0);
        view3d().post_event(SimpleEvent(EVT_GLCANVAS_SCHEDULE_BACKGROUND_PROCESS));
        view3d().set_as_dirty();
    }
    json out{{"object", p.object}, {"kind", colour ? "colour" : kind}, {"as", as}, {"changed", updated},
                {"faces", painted}, // faces now carrying this paint (split faces count each piece; 0 after erase)
                {"painted", json{{"supports", mo->is_fdm_support_painted()}, {"seam", mo->is_seam_painted()}, {"colour", mo->is_mm_painted()}}}};
    if (kind == "supports") {
        // Painted supports print only with support on (the object's own setting, or the process's): say so.
        const ConfigOption *own = mo->config.option("enable_support");
        const bool on = own ? own->getBool() : wxGetApp().preset_bundle->prints.get_edited_preset().config.opt_bool("enable_support");
        out["support_on"] = on;
        if (!on && state == EnforcerBlockerType::ENFORCER)
            out["note"] = "support is off: painted supports print only with support on, and only the painted ones with a manual type "
                          "(settings { set: { enable_support: 1, support_type: \"tree(manual)\" } }, or normal(manual)); an auto type adds support on every overhang";
    }
    return out;
}

// ---- layers: the Preview's layer slider and its menu -------------------------------------------------------------

// The slider's menu items are protected members of IMSlider: reached through a class derived from it, as C++ allows
// for a protected member named through the derived class. Never made; only its member pointers are used.
struct SliderMenu : IMSlider
{
    static void add(IMSlider &s, CustomGCode::Type t, int filament = -1) { (s.*(&SliderMenu::add_code_as_tick))(t, filament); }
    static void add_custom(IMSlider &s, const std::string &gcode) { (s.*(&SliderMenu::add_custom_gcode))(gcode); }
    static void remove(IMSlider &s, const TickCode &t) { (s.*(&SliderMenu::delete_tick))(t); }
};

const char *mark_name(CustomGCode::Type t)
{
    switch (t) {
    case CustomGCode::PausePrint: return "pause";
    case CustomGCode::ToolChange: return "filament";
    case CustomGCode::ColorChange: return "colour";
    case CustomGCode::Template: return "template";
    case CustomGCode::Custom: return "custom";
    default: return "other";
    }
}

std::vector<double> layer_zs()
{
    GLCanvas3D *pc = plater().get_preview_canvas3D();
    return pc ? pc->get_gcode_layers_zs() : std::vector<double>();
}

json marks()
{
    const std::vector<double> zs = layer_zs();
    json rows = json::array();
    const CustomGCode::Info info = plater().model().get_curr_plate_custom_gcodes();
    for (const CustomGCode::Item &it : info.gcodes) {
        json r{{"mark", mark_name(it.type)}, {"z", std::round(it.print_z * 1000) / 1000}};
        auto at = std::lower_bound(zs.begin(), zs.end(), it.print_z - epsilon());
        if (at != zs.end() && std::abs(*at - it.print_z) < epsilon()) r["layer"] = int(at - zs.begin()) + 1;
        if (it.type == CustomGCode::ToolChange || it.type == CustomGCode::ColorChange) r["filament"] = it.extruder;
        if (it.type == CustomGCode::PausePrint && !it.extra.empty()) r["message"] = it.extra;
        if (it.type == CustomGCode::Custom) r["gcode"] = it.extra;
        rows.push_back(r);
    }
    return rows;
}

// The layer the person drags the slider's thumb to: { layer: N } as the slider counts (1 = first), or { z: mm }.
int layer_index(const json &args, const std::vector<double> &zs)
{
    if (args.contains("layer")) {
        const int n = args["layer"].get<int>();
        if (n < 1 || n > int(zs.size())) throw ActionError("layer is 1 to " + std::to_string(zs.size()) + " on this plate");
        return n - 1;
    }
    if (args.contains("z")) {
        const double z = args["z"].get<double>();
        int best = -1; double d = 1e30;
        for (size_t i = 0; i < zs.size(); ++i) if (std::abs(zs[i] - z) < d) { d = std::abs(zs[i] - z); best = int(i); }
        if (best < 0 || d > 0.5) throw ActionError("no layer is at " + num(z) + " mm");
        return best;
    }
    throw ActionError("which layer? layer: N (1 = first, as the slider counts) or z: mm");
}

// What the slider does after a menu pick, on its next frame (GLCanvas3D::_render_gcode, GLCanvas3D.cpp:9465): the
// Preview hears the change (Preview::on_tick_changed), keeps it with the plate and slices again.
void post_ticks_changed(IMSlider &s)
{
    GLCanvas3D *pc = plater().get_preview_canvas3D();
    if (!pc || !s.is_need_post_tick_event()) return;
    wxCommandEvent evt(EVT_CUSTOMEVT_TICKSCHANGED, pc->get_wxglcanvas()->GetId());
    evt.SetInt(int(s.get_post_tick_event_type()));
    wxPostEvent(pc->get_wxglcanvas(), evt);
    s.reset_post_tick_event();
}

json layers(const json &args)
{
    const std::string add = args.value("add", std::string()), remove = args.value("remove", false) ? "yes" : "";
    if (add.empty() && remove.empty()) return json{{"marks", marks()}, {"layers", layer_zs().size()}};

    // The marks sit on the sliced layers: on a plate changed since its slice the slider still shows the old layers.
    PartPlate *plate = plater().get_partplate_list().get_curr_plate();
    if (!plate || !plate->is_slice_result_valid()) throw ActionError("the plate changed since its slice: slice again, then mark the layer");
    const std::vector<double> zs = layer_zs();
    GLCanvas3D *pc = plater().get_preview_canvas3D();
    IMSlider *s = pc ? pc->get_gcode_viewer().get_layers_slider() : nullptr;
    if (!s || zs.empty() || s->GetMaxValue() + 1 != int(zs.size()))
        throw ActionError("the layer slider is not filled yet: slice, show the Preview (tab { to: \"preview\" }), then ask again");
    const int idx = layer_index(args, zs);
    // The thumb to that layer, as the person drags it (the menu acts at the upper thumb).
    s->SetHigherValue(idx);
    if (std::abs(s->GetHigherValueD() - zs[idx]) > epsilon()) throw ActionError("the slider did not stop at layer " + std::to_string(idx + 1));
    const CustomGCode::Info before = s->GetTicksValues();

    if (!remove.empty()) {
        // Delete Pause / Delete Filament Change / ...: the mark at that layer as the slider holds it (its type decides
        // what the Preview redoes, Plater.cpp:11614), as the edit menu passes it (IMSlider.cpp:1413).
        const CustomGCode::Item *mark = nullptr;
        for (const CustomGCode::Item &it : before.gcodes) if (std::abs(it.print_z - zs[idx]) < epsilon()) mark = &it;
        if (!mark) throw ActionError("layer " + std::to_string(idx + 1) + " has no mark");
        TickCode t;
        t.tick = idx; t.type = mark->type; t.extruder = mark->extruder; t.color = mark->color; t.extra = mark->extra;
        SliderMenu::remove(*s, t);
    } else if (add == "pause") {
        SliderMenu::add(*s, CustomGCode::PausePrint);
    } else if (add == "filament") {
        // Change Filament > Filament N: only on a plate printing with more than one filament, as the menu shows it.
        const int n = args.value("filament", 0), count = int(filament_count());
        if (count < 2) throw ActionError("Change Filament is in the menu only when the printer has more than one filament");
        if (n < 1 || n > count) throw ActionError("filament is 1 to " + std::to_string(count));
        SliderMenu::add(*s, CustomGCode::ToolChange, n);
    } else if (add == "template") {
        SliderMenu::add(*s, CustomGCode::Template);
    } else if (add == "custom") {
        const std::string g = args.value("gcode", std::string());
        if (g.empty()) throw ActionError("custom needs gcode: the lines to run at the start of that layer");
        SliderMenu::add_custom(*s, g);
    } else throw ActionError("add is pause, filament, custom or template");

    if (s->GetTicksValues() == before) {
        s->reset_post_tick_event();
        throw ActionError(remove.empty() ? "the slider took no " + add + " at layer " + std::to_string(idx + 1) + " (it has a mark there: remove it first)"
                                         : "the slider kept the mark at layer " + std::to_string(idx + 1));
    }
    post_ticks_changed(*s);
    json now = json::array();
    for (const CustomGCode::Item &it : s->GetTicksValues().gcodes) {
        auto at = std::lower_bound(zs.begin(), zs.end(), it.print_z - epsilon());
        json r{{"mark", mark_name(it.type)}, {"z", std::round(it.print_z * 1000) / 1000}};
        if (at != zs.end()) r["layer"] = int(at - zs.begin()) + 1;
        if (it.type == CustomGCode::ToolChange) r["filament"] = it.extruder;
        now.push_back(r);
    }
    return json{{"layer", idx + 1}, {"z", std::round(zs[idx] * 1000) / 1000}, {"marks", now},
                {"printer_file", "out of date: slice again (before the next mark too) for the change to be in what prints"}};
}

// ---- cut --------------------------------------------------------------------------------------------------------

json cut(const json &args)
{
    const Picked p = picked(args);
    ModelObject *mo = p.mo;
    const ModelInstance *mi = mo->instances[p.copy];
    const BoundingBoxf3 box = mo->instance_bounding_box(size_t(p.copy));

    // The plane: through the object's middle, level (the tool's start), at height z; or turned to normal, through point.
    Vec3d normal = args.contains("normal") ? vec3(args["normal"], "normal") : Vec3d::UnitZ();
    if (normal.norm() < 1e-9) throw ActionError("normal must not be [0, 0, 0]");
    normal.normalize();
    Vec3d center = box.center();
    if (args.contains("point")) center = vec3(args["point"], "point");
    else if (args.contains("z")) center.z() = args["z"].get<double>();
    else throw ActionError("where to cut? z: the height in mm above the plate (a level cut), or point and normal for a tilted one");
    {
        // Every corner of the box on one side: the plane misses the object.
        int above = 0, below = 0;
        for (int i = 0; i < 8; ++i) {
            const Vec3d c((i & 1) ? box.max.x() : box.min.x(), (i & 2) ? box.max.y() : box.min.y(), (i & 4) ? box.max.z() : box.min.z());
            const double d = normal.dot(c - center);
            if (d > 0.01) ++above; else if (d < -0.01) ++below; // a plane on the object's face cuts nothing off
        }
        if (above == 0 || below == 0)
            throw ActionError("the cut misses the object (it spans z " + num(box.min.z()) + " to " + num(box.max.z()) + " mm)");
    }
    const Transform3d rotate_m(Eigen::Quaterniond::FromTwoVectors(Vec3d::UnitZ(), normal));

    // The tool's boxes for each half (GLGizmoAdvancedCut.hpp: keep both, the upper part placed on its cut).
    const bool keep_upper = args.value("keep_upper", true), keep_lower = args.value("keep_lower", true);
    const bool flip_upper = args.value("flip_upper", false), flip_lower = args.value("flip_lower", false);
    const bool place_upper = args.value("place_on_cut_upper", true), place_lower = args.value("place_on_cut_lower", false);
    const bool to_parts = args.value("to_parts", false);
    if (!keep_upper && !keep_lower) throw ActionError("keep at least one half (keep_upper, keep_lower)");

    // Connectors, as added on the cut face in the tool's Connectors mode: a plug (on one half, a hole in the other) or a
    // dowel (a separate pin, holes in both halves). at: [x, y] in plate mm on the cut (z follows the plane).
    CutConnectors connectors;
    std::vector<Vec3d> on_cut; // each connector's centre on the cut, plate mm
    int dowels = 0;
    for (const json &c : args.value("connectors", json::array())) {
        const std::string type = c.value("type", "plug"), style = c.value("style", "prism"), shape = c.value("shape", "circle");
        CutConnectorAttributes at;
        if (type == "plug") at.type = CutConnectorType::Plug;
        else if (type == "dowel") at.type = CutConnectorType::Dowel;
        else throw ActionError("a connector's type is plug or dowel");
        if (style == "prism") at.style = CutConnectorStyle::Prizm;
        else if (style == "frustum" && at.type == CutConnectorType::Plug) at.style = CutConnectorStyle::Frustum;
        else throw ActionError("a connector's style is prism, or frustum for a plug (the tool greys it out for a dowel)");
        if (shape == "circle") at.shape = CutConnectorShape::Circle;
        else if (shape == "square") at.shape = CutConnectorShape::Square;
        else if (shape == "hexagon") at.shape = CutConnectorShape::Hexagon;
        else if (shape == "triangle") at.shape = CutConnectorShape::Triangle;
        else throw ActionError("a connector's shape is circle, square, hexagon or triangle");
        // The tool's Size and Depth boxes and their tolerances (GLGizmoAdvancedCut.hpp: 2.5, 3, 0.1 and 0.1).
        const float size = c.value("size", 2.5f), depth = c.value("depth", 3.f);
        const float size_tol = c.value("size_tolerance", CUT_TOLERANCE), depth_tol = c.value("depth_tolerance", CUT_TOLERANCE);
        if (size <= 0 || depth <= 0) throw ActionError("a connector's size and depth are above 0");
        if (!c.contains("at") || !c["at"].is_array() || c["at"].size() < 2) throw ActionError("a connector needs at: [x, y] on the cut (plate mm)");
        Vec3d w(c["at"][0].get<double>(), c["at"][1].get<double>(), c["at"].size() > 2 ? c["at"][2].get<double>() : center.z());
        w -= normal * normal.dot(w - center); // onto the cut plane (GLGizmoAdvancedCut::put_connectors_on_cut_plane)
        CutConnector cc(w - mi->get_offset(), rotate_m, size * 0.5f, depth, size_tol, depth_tol, at);
        // GLGizmoAdvancedCut::apply_connectors_in_model (GLGizmoAdvancedCut.cpp:1517)
        if (cc.attribs.type == CutConnectorType::Dowel) {
            if (cc.attribs.style == CutConnectorStyle::Prizm) cc.height *= 2;
            ++dowels;
        } else
            cc.pos += normal * 0.5 * double(cc.height);
        connectors.push_back(cc);
        on_cut.push_back(w);
    }

    if (!connectors.empty()) {
        // The tool takes a connector only inside the cut's own outline and apart from the others
        // (GLGizmoAdvancedCut::is_outside_of_cut_contour / is_conflict_for_connector, GLGizmoAdvancedCut.cpp:2178, :2225):
        // the cut face, sliced in the plane's own frame, and each connector's rim (60 points for a circle) inside it.
        const Transform3d to_plane = (Geometry::translation_transform(center) * rotate_m).inverse();
        ExPolygons face;
        for (const ModelVolume *mv : mo->volumes) {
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
                    throw ActionError("connector " + std::to_string(i + 1) + " is not inside the cut face (part of it would be over air or a hole); "
                                      "the cut face spans " + vec(box.min).dump() + " to " + vec(box.max).dump() + " at most");
            }
            // ... and its whole body, at its full depth, inside the object's box (the tool's outside_bb check, :2236-2243):
            // a plug sits on one side of the cut (its centre moved half its height along the normal), a dowel across it.
            const Vec3d mid  = cc.attribs.type == CutConnectorType::Dowel ? on_cut[i] : on_cut[i] + normal * 0.5 * double(cc.height);
            const Vec3d u    = rotate_m * Vec3d::UnitX(), v = rotate_m * Vec3d::UnitY();
            for (int k = 0; k < 8; ++k) {
                const Vec3d corner = mid + normal * ((k & 1) ? 0.5 : -0.5) * double(cc.height) + u * ((k & 2) ? 1. : -1.) * double(cc.radius) +
                                     v * ((k & 4) ? 1. : -1.) * double(cc.radius);
                if (!box.contains(corner))
                    throw ActionError("connector " + std::to_string(i + 1) + " does not fit in the object at its depth (" + num(cc.height) +
                                      " mm): make it shallower or move it in");
            }
            for (size_t j = 0; j < i; ++j)
                if ((on_cut[j] - on_cut[i]).norm() < double(connectors[j].radius + cc.radius))
                    throw ActionError("connectors " + std::to_string(j + 1) + " and " + std::to_string(i + 1) + " overlap");
        }
    }

    // Cutting through paint: the tool's own question first (a box; the door hands it back to answer).
    if ((mo->is_mm_painted() || mo->is_fuzzy_skin_painted() || mo->is_fdm_support_painted() || mo->is_seam_painted()) &&
        !wxGetApp().confirm_mesh_paint_warning())
        return json{{"cut", false}, {"why", "the paint warning was answered no"}};

    select_copy(p);
    view3d().reset_all_gizmos();
    const size_t before_time = plater().get_active_snapshot_time();
    const bool has_connectors = !connectors.empty();
    bool ok = false;
    std::string failed;
    {
        Plater::TakeSnapshot snapshot(&plater(), "Cut by Plane");
        mo->cut_connectors = connectors;
        if (has_connectors) mo->apply_cut_connectors(Slic3r::GUI::I18N::translate_utf8("Connector")); // _u8L("Connector"), as the tool names them
        const ModelObjectCutAttributes attributes =
            only_if(has_connectors ? true : keep_upper, ModelObjectCutAttribute::KeepUpper) |
            only_if(has_connectors ? true : keep_lower, ModelObjectCutAttribute::KeepLower) |
            only_if(has_connectors ? false : to_parts, ModelObjectCutAttribute::CutToParts) |
            only_if(place_upper, ModelObjectCutAttribute::PlaceOnCutUpper) | only_if(place_lower, ModelObjectCutAttribute::PlaceOnCutLower) |
            only_if(flip_upper, ModelObjectCutAttribute::FlipUpper) | only_if(flip_lower, ModelObjectCutAttribute::FlipLower) |
            only_if(dowels > 0, ModelObjectCutAttribute::CreateDowels) |
            only_if(!has_connectors && mo->cut_id.id().invalid(), ModelObjectCutAttribute::InvalidateCutInfo);
        update_object_cut_id(mo->cut_id, attributes, dowels);
        const CutObjectBase cut_id = mo->cut_id;
        // GLGizmoAdvancedCut::get_cut_matrix (GLGizmoAdvancedCut.cpp:2795)
        Cut c(mo, p.copy, Geometry::translation_transform(center - mi->get_offset()) * rotate_m, attributes);
        c.set_offset_for_two_part = true;
        try {
            const ModelObjectPtrs &made = c.perform_with_plane();
            if (c.was_canceled() || made.empty()) failed = "the program's cut made nothing";
            else {
                plater().apply_cut_object_to_model(size_t(p.object), made);
                synchronize_model_after_cut(plater().model(), cut_id);
                ok = true;
            }
        } catch (const std::exception &e) { failed = e.what(); }
    }
    if (!ok) {
        plater().undo_redo_to(before_time); // as the tool rolls a failed cut back
        throw ActionError("the cut failed: " + failed);
    }
    json objs = json::array();
    Model &m = plater().model();
    for (size_t i = 0; i < m.objects.size(); ++i) {
        const BoundingBoxf3 b = m.objects[i]->instance_bounding_box(0);
        objs.push_back(json{{"index", i}, {"name", m.objects[i]->name}, {"size", vec(b.size())}, {"at", vec(b.center())}});
    }
    return json{{"cut", true}, {"connectors", connectors.size()}, {"objects", objs}};
}

// ---- transform: the Move / Rotate / Scale boxes and Lay on face ----------------------------------------------------

json transform(const json &args)
{
    const Picked p = picked(args);
    if (!args.contains("move") && !args.contains("at") && !args.contains("rotate") && !args.contains("scale") &&
        !args.contains("size") && !args.contains("lay"))
        throw ActionError("transform takes move [dx, dy, dz], at [x, y, z], rotate [x, y, z] degrees, scale (% or [x, y, z] %), size [x, y, z] mm, lay [x, y, z]");
    view3d().reset_all_gizmos();
    select_copy(p);
    GLCanvas3D &c = view3d();
    if (!c.get_selection().is_single_full_instance()) throw ActionError("the copy could not be selected alone");
    GizmoObjectManipulation &om = c.get_gizmos_manager().get_object_manipulation();
    const ECoordinatesType was_type = om.get_coordinates_type();
    const bool was_uniform = om.get_uniform_scaling();
    om.set_coordinates_type(ECoordinatesType::World);
    // The boxes take inches when the program is set to inches; the door speaks mm.
    const double unit = wxGetApp().app_config->get("use_inches") == "1" ? 1.0 / 25.4 : 1.0;
    auto box = [&om](const char *key, int axis, double v) { om.UpdateAndShow(true); om.on_change(key, axis, v); };
    auto each = [](const json &a, const char *what, const std::function<void(int, double)> &f) {
        if (!a.is_array() || a.size() < 2 || a.size() > 3) throw ActionError(std::string(what) + " is [x, y] or [x, y, z] (null leaves one as it is)");
        for (int i = 0; i < int(a.size()); ++i) if (!a[i].is_null()) f(i, a[i].get<double>());
    };
    try {
        if (args.contains("lay")) {
            // Lay on face: the side facing that way (plate directions, as the object sits now) goes down on the plate.
            Vec3d n = vec3(args["lay"], "lay");
            if (n.norm() < 1e-9) throw ActionError("lay must not be [0, 0, 0]");
            const Transform3d m = p.mo->instances[p.copy]->get_matrix(true);
            n = (m.linear().transpose() * n.normalized()).normalized(); // to the object's own directions
            c.do_flatten(n, "Lay on face");
        }
        if (args.contains("rotate")) each(args["rotate"], "rotate", [&](int i, double v) { if (std::abs(v) > 1e-9) box("rotation", i, v); });
        if (args.contains("scale")) {
            if (args["scale"].is_number()) {
                const double v = args["scale"].get<double>();
                if (v <= 0) throw ActionError("scale is above 0 (percent)");
                om.set_uniform_scaling(true);
                box("scale", 0, v);
            } else {
                om.set_uniform_scaling(false);
                each(args["scale"], "scale", [&](int i, double v) { if (v <= 0) throw ActionError("scale is above 0 (percent)"); box("scale", i, v); });
            }
        }
        if (args.contains("size")) {
            om.set_uniform_scaling(args.value("uniform", false));
            each(args["size"], "size", [&](int i, double v) { if (v <= 0) throw ActionError("size is above 0 mm"); box("size", i, v * unit); });
        }
        if (args.contains("move")) {
            each(args["move"], "move", [&](int i, double v) {
                om.UpdateAndShow(true);
                const double now = om.get_cache().position(i);
                om.on_change("position", i, (now + v) * unit);
            });
        }
        if (args.contains("at")) each(args["at"], "at", [&](int i, double v) { box("position", i, v * unit); });
    } catch (...) {
        om.set_uniform_scaling(was_uniform);
        om.set_coordinates_type(was_type);
        throw;
    }
    om.UpdateAndShow(true);
    const auto &cache = om.get_cache();
    json r{{"object", p.object}, {"copy", p.copy},
           {"at", vec(cache.position)}, {"rotation", vec(cache.absolute_rotation)}, {"scale", vec(cache.scale)}, {"size", vec(cache.size)}};
    om.set_uniform_scaling(was_uniform);
    om.set_coordinates_type(was_type);
    return r;
}

} // namespace

// What help says for these four: each with its inputs.
json b3d_door_actions_help()
{
    return json::array({
        json{{"do", "paint"}, {"for", "paint supports, seam or colour on an object, as the painting tools do"},
             {"args", "object, kind (supports | seam | colour), as (enforce | block | erase; colour: filament N), then a rule: "
                      "overhang (angle, default 30), all, height (from, to mm); or a region: at [x, y, z] plate mm with radius "
                      "(0.4 to 8, the brush) or fill: smart (fill_angle); overhangs_only (degrees) limits any of them; clear: true "
                      "erases that kind first"}},
        json{{"do", "layers"}, {"for", "the Preview layer slider's menu: list the marks, add a pause or filament change at a layer, remove one"},
             {"args", "none: the marks; add (pause | filament | custom | template) at layer N (1 = first) or z mm, filament N, gcode; "
                      "remove: true at layer N. Needs a sliced plate with the Preview shown once; each mark makes the slice out of date: slice again before the next mark and before printing"}},
        json{{"do", "cut"}, {"for", "the Cut tool: a level or tilted cut with plug or dowel connectors, then Perform cut"},
             {"args", "object, copy, z mm (level) or point [x, y, z] + normal [x, y, z]; keep_upper, keep_lower, flip_upper, "
                      "flip_lower, place_on_cut_upper (default true), place_on_cut_lower, to_parts; connectors: [{ at [x, y], "
                      "type plug | dowel, shape circle | square | hexagon | triangle, style prism | frustum, size 2.5, depth 3, "
                      "size_tolerance, depth_tolerance }]"}},
        json{{"do", "transform"}, {"for", "the Move, Rotate and Scale boxes, and Lay on face"},
             {"args", "object, copy; lay [x, y, z]: the side of the object now facing that direction goes down on the plate ([1, 0, 0]: its +x side; [0, 0, 1]: its top, upside down); rotate [x, y, z] degrees (relative); "
                      "scale % (all axes) or [x, y, z] %; size [x, y, z] mm (uniform: true keeps proportions); move [dx, dy, dz] "
                      "mm; at [x, y, z] mm as the Move box shows. null leaves an axis as it is. Applied in that order"}},
    });
}

// One of the four, or nullptr-like: handled false when the name is not one of them.
json b3d_door_action(const std::string &what, const json &args, bool &handled)
{
    handled = true;
    try {
        if (what == "paint") return paint(args);
        if (what == "layers") return layers(args);
        if (what == "cut") return cut(args);
        if (what == "transform") return transform(args);
    } catch (const ActionError &e) {
        throw std::runtime_error(e.what());
    } catch (const nlohmann::json::exception &e) {
        throw std::runtime_error(what + ": an input is the wrong kind (a number where a number goes, true/false, [x, y, z])");
    }
    handled = false;
    return json();
}
