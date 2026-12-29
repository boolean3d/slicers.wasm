// The slicer door: a script (or Claude, through the Claude connector's slicer tool) works Bambu Studio or OrcaSlicer in
// the tab the way a person does, with the program's own functions: the same combo pick, the same field change, the same
// Slice button, the same Arrange / Fill bed / Clone / Cut jobs, the same per-object settings and modifiers. Nothing here
// slices, arranges or estimates by itself; it presses, sets and reads back.
// There is NO send-to-printer and NO print here, on purpose: the person presses Print.
//
// What the door can do is ONE table (ACTIONS, at the end): each action's name, what it is for, its inputs and how
// long it may run, beside the code that runs it. "help" answers from that table, so the list a driver reads is the list
// that runs. Settings are never listed by hand either: "options" reads the program's own option definitions
// (PrintConfig.cpp's print_config_def: key, type, label, range, values) and the program's own lists of which settings
// a process / filament / printer preset, one object and one part or modifier may hold.
//
// The same file builds into Bambu Studio and OrcaSlicer (B3D_ORCA, set by OrcaSlicer's browser-build/CMakeLists.txt;
// the copy in orcaslicer/browser-build/script-door must stay byte-equal, package/script-door-copies.test.mjs).
//
// The page (door/script-door.js) calls b3d_door_call(json) with { id, do, args }. The action runs on the program's own
// main loop (CallAfter), and the answer goes back as B3DDoor.answer(id, json). Actions that start something long
// (slice, arrange, fill_bed) answer at once with started: true; the page then asks "status" until the program is idle.
// b3d_door_now(json) answers at once, even while a box is open (JSPI keeps the page alive under ShowModal): it lists
// the open boxes and presses their buttons, as a person answers a box.
#include <emscripten.h>
#include <nlohmann/json.hpp>
#include <boost/algorithm/string.hpp>
#include <boost/filesystem.hpp>
#include <wx/app.h>
#include <wx/button.h>
#include <wx/dialog.h>
#include <wx/stattext.h>
#include <wx/utils.h>
#include <wx/glcanvas.h>

#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/Utils.hpp"
#include "libslic3r/GCode/ThumbnailData.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Slicing.hpp"
#include "libslic3r/CutUtils.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/TriangleSelector.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/GCode/GCodeProcessor.hpp"
#include "libslic3r/Geometry.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/Notebook.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/InstanceCheck.hpp"
#include "slic3r/GUI/PartPlate.hpp"
#include "slic3r/GUI/GLCanvas3D.hpp"
#include "slic3r/GUI/Selection.hpp"
#include "slic3r/GUI/GUI_ObjectList.hpp"
#include "slic3r/GUI/Tab.hpp"
#include "slic3r/GUI/PresetComboBoxes.hpp"
#include "slic3r/GUI/OptionsGroup.hpp"
#include "slic3r/GUI/Field.hpp"
#include "slic3r/GUI/Widgets/SideButton.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#ifdef B3D_ORCA
#include "slic3r/GUI/Jobs/Worker.hpp"
#else
// Bambu Studio's own hand tools: the painting brushes, the Preview layer slider's menu, the Cut tool's connectors, Lay
// on face, and the SVG / Text emboss (script-door: paint, layers, cut, transform, emboss).
#include "libslic3r/AABBTreeIndirect.hpp"
#include "libslic3r/AppConfig.hpp"
#include "libslic3r/CustomGCode.hpp"
#include "libslic3r/Emboss.hpp"
#include "libslic3r/EmbossShape.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/NSVGUtils.hpp"
#include "libslic3r/TextConfiguration.hpp"
#include "libslic3r/TriangleMeshSlicer.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/GCodeViewer.hpp"
#include "slic3r/GUI/IMSlider.hpp"
#include "slic3r/GUI/Gizmos/GLGizmosManager.hpp"
#include "slic3r/GUI/Gizmos/GizmoObjectManipulation.hpp"
#include <boost/nowide/convert.hpp>
#include "script_door_cores.hpp"
#endif
#include <cfloat>
#include <cmath>
#include <fstream>
#include <functional>
#include <map>
#include <regex>
#include <set>

using json = nlohmann::json;
using namespace Slic3r;
using namespace Slic3r::GUI;

#ifndef B3D_ORCA
namespace Slic3r { namespace GUI {
// The Cut tool's own steps around a cut, free functions of GLGizmoAdvancedCut.cpp (:1193, :1243) not in its header.
void update_object_cut_id(CutObjectBase &cut_id, ModelObjectCutAttributes attributes, const int dowels_count);
void synchronize_model_after_cut(Model &model, const CutObjectBase &cut_id);
}} // namespace Slic3r::GUI
#endif

namespace {

struct DoorError : std::runtime_error { using std::runtime_error::runtime_error; };

std::string utf8(const wxString &s) { return std::string(s.utf8_str()); }

void answer(const std::string &id, const json &a)
{
    MAIN_THREAD_EM_ASM({ B3DDoor.answer(UTF8ToString($0), UTF8ToString($1)); }, id.c_str(), a.dump().c_str());
}

// The tab asked for before start-up ended (door "tab"), shown when it ends.
bool started = false;
std::string wanted_tab, wanted_printer;

void show_tab(const std::string &to, const std::string &printer)
{
    MainFrame *f = wxGetApp().mainframe;
    if (!f) throw DoorError("there is no window yet");
    if (to == "device") f->jump_to_monitor(printer); // printer: its serial; none = the last one
    else if (to == "prepare") f->select_tab(size_t(MainFrame::tp3DEditor));
    else f->select_tab(size_t(MainFrame::tpPreview));
}

Plater &plater()
{
    Plater *p = wxGetApp().plater();
    if (!p) throw DoorError("the program is still starting (no plate yet)");
    return *p;
}

// Where the two programs differ, the one line each needs.
#ifdef B3D_ORCA
bool jobs_running() { return !plater().get_ui_job_worker().is_idle(); }
#else
bool jobs_running() { return plater().is_any_job_running(); }
#endif

// ---- presets: the very lists a person picks from ----------------------------------------------------------------

::ComboBox *combo_of(const std::string &type, int filament)
{
    if (type == "printer") return plater().sidebar().printer_combox();
    if (type == "filament") {
        auto &c = plater().sidebar().combos_filament();
        if (filament < 0 || filament >= int(c.size()))
            throw DoorError("there is no filament " + std::to_string(filament + 1) + " (this plate has " + std::to_string(c.size()) + ")");
        return c[filament];
    }
    if (type == "process") {
        Tab *t = wxGetApp().get_tab(Preset::TYPE_PRINT);
        if (!t || !t->get_combo_box()) throw DoorError("the process settings are not built yet");
        return t->get_combo_box();
    }
    throw DoorError("type is printer, filament or process, not \"" + type + "\"");
}

// A row a person can pick: not a heading, separator or "add printer" row.
bool pickable(::ComboBox *c, unsigned i)
{
    const size_t marker = reinterpret_cast<size_t>(c->GetClientData(i));
    return !(marker >= PresetComboBox::LABEL_ITEM_DISABLED && marker < PresetComboBox::LABEL_ITEM_MAX);
}

std::string clean(const wxString &label) { return Preset::remove_suffix_modified(utf8(label)); }

json list_combo(::ComboBox *c)
{
    json rows = json::array();
    const int sel = c->GetSelection();
    for (unsigned i = 0; i < c->GetCount(); ++i)
        if (pickable(c, i)) rows.push_back(json{{"name", clean(c->GetString(i))}, {"selected", int(i) == sel}});
    return rows;
}

json presets(const json &args)
{
    const std::string type = args.value("type", "");
    json out;
    for (std::string t : {"printer", "filament", "process"}) {
        if (!type.empty() && t != type) continue;
        out[t] = list_combo(combo_of(t, args.value("filament", 1) - 1));
    }
    return out;
}

json pick_preset(const json &args)
{
    const std::string type = args.value("type", ""), name = args.value("name", "");
    ::ComboBox *c = combo_of(type, args.value("filament", 1) - 1);
    int hit = -1;
    for (unsigned i = 0; i < c->GetCount() && hit < 0; ++i)
        if (pickable(c, i) && clean(c->GetString(i)) == name) hit = int(i);
    if (hit < 0) { // a unique part of a name is fine ("X1 Carbon 0.4"), as the list's own search finds it
        std::vector<int> part;
        for (unsigned i = 0; i < c->GetCount(); ++i)
            if (pickable(c, i) && boost::icontains(clean(c->GetString(i)), name)) part.push_back(int(i));
        if (part.size() == 1) hit = part[0];
        else {
            json near = json::array();
            for (int i : part) near.push_back(clean(c->GetString(i)));
            throw DoorError(part.empty() ? "the " + type + " list has no \"" + name + "\"; ask presets for the list"
                                         : "\"" + name + "\" matches " + std::to_string(part.size()) + " " + type + " rows: " + near.dump());
        }
    }
    c->SelectAndNotify(hit); // the list's own pick: the program's handlers run as for a click
    return json{{"type", type}, {"picked", clean(c->GetString(hit))}};
}

// ---- the program's own option definitions: what may be set, and where --------------------------------------------

Tab *tab_of(const std::string &tab)
{
    const Preset::Type t = tab == "filament" ? Preset::TYPE_FILAMENT : tab == "printer" ? Preset::TYPE_PRINTER : Preset::TYPE_PRINT;
    Tab *x = wxGetApp().get_tab(t);
    if (!x) throw DoorError("the " + tab + " settings are not built yet");
    return x;
}

const std::set<std::string> &keys_of(const std::string &scope)
{
    // The program's own lists: the keys each preset kind holds (Preset.cpp), and the keys one object (TabPrintObject:
    // PrintObjectConfig + PrintRegionConfig) and one part or modifier (TabPrintPart: PrintRegionConfig) may hold.
    static const std::map<std::string, std::set<std::string>> lists = [] {
        std::map<std::string, std::set<std::string>> m;
        for (const auto &k : Preset::print_options()) m["process"].insert(k);
        for (const auto &k : Preset::filament_options()) m["filament"].insert(k);
        for (const auto &k : Preset::printer_options()) m["printer"].insert(k);
        for (const auto &k : PrintObjectConfig().keys()) m["object"].insert(k);
        for (const auto &k : PrintRegionConfig().keys()) { m["object"].insert(k); m["modifier"].insert(k); }
        return m;
    }();
    static const std::set<std::string> none;
    auto it = lists.find(scope);
    return it == lists.end() ? none : it->second;
}

const char *const SCOPES[] = {"process", "filament", "printer", "object", "modifier"};

json scopes_of(const std::string &key)
{
    json s = json::array();
    for (const char *sc : SCOPES)
        if (keys_of(sc).count(key)) s.push_back(sc);
    return s;
}

std::string kind_of(const ConfigOptionDef &d)
{
    switch (d.type) {
    case coFloat: case coFloats: return "number";
    case coInt: case coInts: return "whole number";
    case coPercent: case coPercents: return "percent";
    case coFloatOrPercent: case coFloatsOrPercents: return "mm or percent";
    case coBool: case coBools: return "on/off (1 or 0)";
    case coEnum: case coEnums: return "one of values";
    case coString: case coStrings: return "text";
    case coPoint: case coPoints: return "x,y";
    default: return "value";
    }
}

/** The tab (process, filament, printer) whose config holds a key; "" when none does. */
std::string tab_holding(const std::string &key)
{
    for (const char *t : {"process", "filament", "printer"}) {
        Tab *x = wxGetApp().get_tab(std::string(t) == "filament" ? Preset::TYPE_FILAMENT : std::string(t) == "printer" ? Preset::TYPE_PRINTER : Preset::TYPE_PRINT);
        if (x && x->get_config() && x->get_config()->has(key)) return t;
    }
    return "";
}

/** One setting, whole: what the program's definition says of it, where it may be set, its value now. */
json option_card(const std::string &key, bool whole)
{
    const ConfigOptionDef *d = print_config_def.get(key);
    if (!d) throw DoorError("the program has no setting \"" + key + "\"; options { query } finds one by a word");
    json o{{"key", key}, {"label", d->full_label.empty() ? d->label : d->full_label}, {"kind", kind_of(*d)}, {"where", scopes_of(key)}};
    if (!d->sidetext.empty()) o["unit"] = d->sidetext;
    // Unset limits are the lowest and highest numbers the definition's type holds (Bambu Studio: double, OrcaSlicer: float).
    if (d->min > -FLT_MAX) o["min"] = d->min;
    if (d->max < FLT_MAX) o["max"] = d->max;
    if (!d->enum_values.empty()) o["values"] = d->enum_values;
    const std::string t = tab_holding(key);
    if (!t.empty()) o["now"] = tab_of(t)->get_config()->opt_serialize(key);
    if (whole) {
        if (!d->category.empty()) o["group"] = d->category;
        if (!d->tooltip.empty()) o["about"] = d->tooltip;
        if (!d->enum_labels.empty() && d->enum_labels.size() == d->enum_values.size()) o["value_labels"] = d->enum_labels;
        if (d->default_value) o["default"] = d->default_value->serialize();
        o["mode"] = d->mode == comSimple ? "simple" : d->mode == comAdvanced ? "advanced" : "develop";
    }
    return o;
}

json options(const json &args)
{
    if (args.contains("key")) return option_card(args["key"].get<std::string>(), true);
    std::set<std::string> known;
    for (const char *sc : SCOPES) known.insert(keys_of(sc).begin(), keys_of(sc).end());
    const std::string scope = args.value("where", "");
    if (!scope.empty() && keys_of(scope).empty()) throw DoorError("where is process, filament, printer, object or modifier");
    const std::string query = args.value("query", "");
    if (query.empty()) {
        json counts;
        for (const char *sc : SCOPES) counts[sc] = keys_of(sc).size();
        return json{{"settings", known.size()}, {"by_where", counts},
                    {"say", "options { query: \"<words>\" } finds settings by key, label or meaning; options { key } gives one whole. "
                            "settings sets them: on the plate's presets, on one object, or on one part or modifier."}};
    }
    // Every word of the query, in the key, the label, the group or the explanation; the key and the label weigh most.
    std::vector<std::string> words;
    const std::string lower = boost::to_lower_copy(query);
    boost::split(words, lower, boost::is_any_of(" _,"), boost::token_compress_on);
    std::vector<std::pair<int, std::string>> hits;
    for (const std::string &k : known) {
        if (!scope.empty() && !keys_of(scope).count(k)) continue;
        const ConfigOptionDef *d = print_config_def.get(k);
        if (!d) continue;
        const std::string key = boost::to_lower_copy(k), label = boost::to_lower_copy(d->label + " " + d->full_label),
                          rest = boost::to_lower_copy(d->category + " " + d->tooltip);
        int score = 0;
        bool all = true;
        for (const std::string &w : words) {
            if (w.empty()) continue;
            const int s = (key.find(w) != std::string::npos ? 4 : 0) + (label.find(w) != std::string::npos ? 3 : 0) + (rest.find(w) != std::string::npos ? 1 : 0);
            if (!s) { all = false; break; }
            score += s;
        }
        if (all && score) hits.emplace_back(-score, k);
    }
    std::sort(hits.begin(), hits.end());
    const size_t most = std::min<size_t>(args.value("most", 12), 40);
    json rows = json::array();
    for (size_t i = 0; i < hits.size() && i < most; ++i) rows.push_back(option_card(hits[i].second, false));
    return json{{"found", hits.size()}, {"settings", rows}};
}

// ---- the plate's objects, and the parts and modifiers inside them --------------------------------------------------

const char *volume_kind(const ModelVolume &v)
{
    switch (v.type()) {
    case ModelVolumeType::MODEL_PART: return "part";
    case ModelVolumeType::NEGATIVE_VOLUME: return "negative";
    case ModelVolumeType::PARAMETER_MODIFIER: return "modifier";
    case ModelVolumeType::SUPPORT_BLOCKER: return "support blocker";
    case ModelVolumeType::SUPPORT_ENFORCER: return "support enforcer";
    default: return "volume";
    }
}

json xyz(const Vec3d &v) { return json::array({std::round(v.x() * 100) / 100, std::round(v.y() * 100) / 100, std::round(v.z() * 100) / 100}); }
json box_of(const BoundingBoxf3 &b) { return json{{"min", xyz(b.min)}, {"max", xyz(b.max)}, {"size", xyz(b.size())}}; }

json own_settings(const ModelConfig &c)
{
    json o = json::object();
    for (const auto &k : c.keys()) if (k != "extruder") o[k] = c.opt_serialize(k);
    return o;
}

json object_row(size_t i, bool whole)
{
    ModelObject *o = plater().model().objects[i];
    json row{{"index", i}, {"name", o->name}, {"copies", o->instances.size()}};
    if (!whole) return row;
    if (!o->instances.empty()) {
        const ModelInstance *inst = o->instances[0];
        row["box"] = box_of(o->instance_bounding_box(0));
        const Vec3d r = inst->get_rotation(), s = inst->get_scaling_factor();
        row["rotation"] = xyz(Vec3d(Geometry::rad2deg(r.x()), Geometry::rad2deg(r.y()), Geometry::rad2deg(r.z())));
        row["scale"] = xyz(s);
        json parts = json::array();
        for (size_t v = 0; v < o->volumes.size(); ++v) {
            const ModelVolume *mv = o->volumes[v];
            json p{{"index", v}, {"name", mv->name}, {"kind", volume_kind(*mv)},
                   {"box", box_of(mv->mesh().transformed_bounding_box(inst->get_matrix() * mv->get_matrix()))}};
            json own = own_settings(mv->config);
            if (!own.empty()) p["settings"] = own;
            json painted = json::array();
            if (!mv->supported_facets.empty()) painted.push_back("supports");
            if (!mv->seam_facets.empty()) painted.push_back("seam");
            if (!mv->mmu_segmentation_facets.empty()) painted.push_back("colour");
            if (!mv->fuzzy_skin_facets.empty()) painted.push_back("fuzzy skin");
            if (!painted.empty()) p["painted"] = painted;
            parts.push_back(p);
        }
        row["parts"] = parts;
    }
    json own = own_settings(o->config);
    if (!own.empty()) row["settings"] = own;
    if (!o->layer_height_profile.empty()) row["layer_heights"] = "variable";
    return row;
}

json objects()
{
    json rows = json::array();
    Model &m = plater().model();
    for (size_t i = 0; i < m.objects.size(); ++i) rows.push_back(object_row(i, false));
    return rows;
}

/** The object an action names: { object: its index (status lists them) or its name }; the only one when left out. */
ModelObject &object_at(const json &args, int &idx)
{
    Model &m = plater().model();
    if (!args.contains("object") || args["object"].is_null()) {
        if (m.objects.size() == 1) { idx = 0; return *m.objects[0]; }
        throw DoorError(m.objects.empty() ? std::string("there is nothing on the plate") : "which object? give object: its index or name (" + objects().dump() + ")");
    }
    const json &o = args["object"];
    idx = -1;
    if (o.is_number_integer()) idx = o.get<int>();
    else if (o.is_string()) {
        const std::string want = o.get<std::string>();
        std::vector<int> near;
        for (size_t i = 0; i < m.objects.size(); ++i) {
            if (m.objects[i]->name == want) { idx = int(i); break; }
            if (boost::icontains(m.objects[i]->name, want)) near.push_back(int(i));
        }
        if (idx < 0 && near.size() == 1) idx = near[0];
        if (idx < 0) throw DoorError("\"" + want + "\" names " + std::to_string(near.size()) + " objects: " + objects().dump());
    }
    if (idx < 0 || idx >= int(m.objects.size())) throw DoorError("there is no object " + o.dump() + " (" + objects().dump() + ")");
    return *m.objects[idx];
}

/** A part or modifier of an object: { modifier (or part): its index in the object's parts, or its name }. */
ModelVolume *volume_at(ModelObject &mo, const json &which)
{
    if (which.is_number_integer()) {
        const int v = which.get<int>();
        if (v < 0 || v >= int(mo.volumes.size())) throw DoorError("object \"" + mo.name + "\" has no part " + std::to_string(v) + "; objects { object } lists its parts");
        return mo.volumes[v];
    }
    const std::string want = which.get<std::string>();
    ModelVolume *hit = nullptr;
    int n = 0;
    for (ModelVolume *v : mo.volumes) if (v->name == want) return v;
    for (ModelVolume *v : mo.volumes) if (boost::icontains(v->name, want)) { hit = v; ++n; }
    if (n != 1) throw DoorError("\"" + want + "\" names " + std::to_string(n) + " parts of \"" + mo.name + "\"; objects { object } lists them");
    return hit;
}

// ---- settings: the field a person types in, then Enter; or an object's / a modifier's own --------------------------

json set_setting(Tab *tab, const std::string &key, const std::string &value)
{
    DynamicPrintConfig &cfg = *tab->get_config();
    if (!cfg.has(key)) throw DoorError("\"" + key + "\" is not a " + utf8(tab->title()) + " setting");
    const ConfigOption *opt = cfg.option(key);
    const bool vec = opt->is_vector();
    const std::string id = vec ? key + "#0" : key;
    Page *page = nullptr;
    Field *field = tab->get_field(key, &page, vec ? 0 : -1);
    if (!field) {
        // A page's boxes are made when the page is shown: open the page holding the setting, as the settings search
        // does when a person picks a found setting (Tab::activate_option; the page switch runs at once).
        tab->activate_option(key, wxEmptyString);
        field = tab->get_field(key, &page, vec ? 0 : -1);
    }
    if (!field || !page) {
        // No box shown for it (Bambu Studio 2.09 builds some only in Advanced mode, or on a page not made yet): the
        // value goes in as the program loads a whole config into a tab (Tab::load_config: set, marked changed, boxes
        // reloaded) and on to the plater as a box change goes (Plater::on_config_change). Seen live 12-16: support on
        // for the X1C answered "enable_support has no box".
        DynamicPrintConfig typed = cfg;
        try { typed.set_deserialize_strict(key, value); }
        catch (const std::exception &e) { throw DoorError("\"" + value + "\" is not a value for " + key + ": " + e.what()); }
        tab->load_config(typed);
        plater().on_config_change(*tab->get_config());
        return json{{"key", key}, {"now", tab->get_config()->opt_serialize(key)}, {"boxless", true}};
    }
    Slic3r::GUI::ConfigOptionsGroup *group = nullptr;
    for (auto &g : page->m_optgroups)
        if (g->get_field(id) == field) { group = g.get(); break; }
    if (!group) throw DoorError("\"" + key + "\": its box was found but not its group");
    // The typed text, read by the program's own option parser (so "15%", "gyroid", "tree(auto)", "1" all mean what
    // they mean in the box); then shown in the box and handed on as the box hands on a change.
    DynamicPrintConfig typed = cfg;
    try { typed.set_deserialize_strict(key, value); }
    catch (const std::exception &e) { throw DoorError("\"" + value + "\" is not a value for " + key + ": " + e.what()); }
    group->set_value(id, group->get_config_value(typed, key, vec ? 0 : -1), false);
    group->on_change_OG(id, field->get_value());
    return json{{"key", key}, {"now", tab->get_config()->opt_serialize(key)}};
}

/** A value as text, as the box takes it: "15%", "gyroid", 6 -> "6", true -> "1". */
std::string as_text(const json &v)
{
    if (v.is_string()) return v.get<std::string>();
    if (v.is_boolean()) return v.get<bool>() ? "1" : "0";
    return v.dump();
}

/**
 * One object's or one part's / modifier's own value for a setting, as the program's Objects panel keeps it
 * (TabPrintModel::on_value_change: the key set on that object's or volume's ModelConfig, the list told it changed).
 */
json set_own(ModelObject &mo, ModelVolume *mv, const std::string &key, const json &value)
{
    if (!keys_of(mv ? "modifier" : "object").count(key))
        throw DoorError("\"" + key + "\" cannot be set " + std::string(mv ? "on one part or modifier" : "on one object") +
                        " (it is a whole-plate setting: leave out object and modifier); options { key: \"" + key + "\" } says where it can be set");
    ModelConfig &mc = mv ? static_cast<ModelConfig &>(mv->config) : static_cast<ModelConfig &>(mo.config);
    if (value.is_null()) { mc.erase(key); return json{{"key", key}, {"now", "as the plate"}}; }
    // The plate's own values first, so a list setting has the plate's length; then the typed text through the program's parser.
    DynamicPrintConfig typed = *tab_of("process")->get_config();
    const std::string text = as_text(value);
    try { typed.set_deserialize_strict(key, text); }
    catch (const std::exception &e) { throw DoorError("\"" + text + "\" is not a value for " + key + ": " + e.what()); }
    mc.set_key_value(key, typed.option(key)->clone());
    return json{{"key", key}, {"now", mc.opt_serialize(key)}};
}

json settings(const json &args)
{
    json done = json::array(), now = json::object();
    if (args.contains("object") || args.contains("modifier") || args.contains("part")) {
        int idx = -1;
        ModelObject &mo = object_at(args, idx);
        ModelVolume *mv = args.contains("modifier") ? volume_at(mo, args["modifier"]) : args.contains("part") ? volume_at(mo, args["part"]) : nullptr;
        if (args.contains("set") && !args["set"].empty()) {
            Plater::TakeSnapshot snapshot(&plater(), "Change Option");
            for (auto &[k, v] : args["set"].items()) done.push_back(set_own(mo, mv, k, v));
            wxGetApp().obj_list()->object_config_options_changed({&mo, mv});
            plater().schedule_background_process();
        }
        const ModelConfig &mc = mv ? static_cast<const ModelConfig &>(mv->config) : static_cast<const ModelConfig &>(mo.config);
        if (args.contains("get"))
            for (auto &k : args["get"]) {
                const std::string key = k.get<std::string>();
                const std::string t = tab_holding(key);
                now[key] = mc.has(key) ? json(mc.opt_serialize(key)) : t.empty() ? json(nullptr) : json(tab_of(t)->get_config()->opt_serialize(key) + " (as the plate)");
            }
        return json{{"object", mo.name}, {"of", mv ? mv->name : mo.name}, {"changed", done}, {"values", now}, {"own", own_settings(mc)}};
    }
    // The plate's presets: each key to the tab that holds it, unless a tab is named.
    const std::string named = args.value("tab", "");
    if (args.contains("set"))
        for (auto &[k, v] : args["set"].items()) {
            const std::string t = named.empty() ? tab_holding(k) : named;
            if (t.empty()) throw DoorError("\"" + k + "\" is no setting of the process, filament or printer; options { query } finds one");
            done.push_back(set_setting(tab_of(t), k, as_text(v)));
        }
    if (args.contains("get"))
        for (auto &k : args["get"]) {
            const std::string key = k.get<std::string>();
            const std::string t = named.empty() ? tab_holding(key) : named;
            // a setting the tab does not hold may be the project's own (wipe_tower_x / _y: where the prime tower stands
            // on each plate, written when the tower is dragged), read where the program keeps it
            const DynamicPrintConfig &project = wxGetApp().preset_bundle->project_config;
            now[key] = !t.empty() && tab_of(t)->get_config()->has(key) ? json(tab_of(t)->get_config()->opt_serialize(key))
                     : project.has(key)                                ? json(project.opt_serialize(key)) : json(nullptr);
        }
    return json{{"changed", done}, {"values", now}};
}

// ---- modifiers: a shape inside a part with settings of its own --------------------------------------------------

/** The shape, centred on 0, its size in mm along the plate's x, y, z. */
TriangleMesh shape_mesh(const std::string &shape, const Vec3d &size, const std::string &path)
{
    TriangleMesh m;
    if (shape == "box") m = TriangleMesh(its_make_cube(1, 1, 1)), m.translate(Vec3f(-0.5f, -0.5f, -0.5f));
    else if (shape == "cylinder") m = TriangleMesh(its_make_cylinder(0.5, 1, 2 * PI / 120)), m.translate(Vec3f(0, 0, -0.5f));
    else if (shape == "sphere") m = TriangleMesh(its_make_sphere(0.5, PI / 60));
    else if (shape == "cone") m = TriangleMesh(its_make_cone(0.5, 1, 2 * PI / 120)), m.translate(Vec3f(0, 0, -0.5f));
    else if (shape == "mesh") {
        if (path.empty() || !m.ReadSTLFile(path.c_str(), true)) throw DoorError("a mesh modifier needs an STL: url, base64 with name, or path");
        const BoundingBoxf3 b = m.bounding_box();
        m.translate(-b.center().cast<float>());
        if (size.x() <= 0) return m; // its own size
        const Vec3d s = b.size();
        m.scale(Vec3f(float(size.x() / s.x()), float(size.y() / s.y()), float(size.z() / s.z())));
        return m;
    } else throw DoorError("shape is box, cylinder, sphere, cone or mesh");
    m.scale(size.cast<float>());
    return m;
}

ModelVolumeType volume_type(const std::string &type)
{
    if (type.empty() || type == "modifier") return ModelVolumeType::PARAMETER_MODIFIER;
    if (type == "negative") return ModelVolumeType::NEGATIVE_VOLUME;
    if (type == "support blocker" || type == "blocker") return ModelVolumeType::SUPPORT_BLOCKER;
    if (type == "support enforcer" || type == "enforcer") return ModelVolumeType::SUPPORT_ENFORCER;
    if (type == "part") return ModelVolumeType::MODEL_PART;
    throw DoorError("type is modifier, negative, support blocker, support enforcer or part");
}

Vec3d vec3(const json &v, const char *what)
{
    if (v.is_number()) return Vec3d(v.get<double>(), v.get<double>(), v.get<double>());
    if (!v.is_array() || v.size() < 2 || v.size() > 3) throw DoorError(std::string(what) + " is [x, y, z] in mm");
    return Vec3d(v[0].get<double>(), v[1].get<double>(), v.size() > 2 && !v[2].is_null() ? v[2].get<double>() : NAN);
}

json add_modifier(const json &args)
{
    int idx = -1;
    ModelObject &mo = object_at(args, idx);
    if (mo.instances.empty()) throw DoorError("the object has no copy on the plate");
    const std::string shape = args.value("shape", "box");
    const BoundingBoxf3 ob = mo.instance_bounding_box(0);
    // Size: [x, y, z] in mm; a cylinder or cone also by diameter and height. Left out: the object's own box.
    Vec3d size = ob.size();
    if (args.contains("size")) {
        const Vec3d s = vec3(args["size"], "size");
        size = Vec3d(s.x(), s.y(), std::isnan(s.z()) ? ob.size().z() : s.z());
    }
    if (args.contains("diameter")) size.x() = size.y() = args["diameter"].get<double>();
    if (args.contains("height")) size.z() = args["height"].get<double>();
    if (shape == "mesh" && !args.contains("size") && !args.contains("diameter") && !args.contains("height")) size = Vec3d::Zero();
    else if (size.minCoeff() <= 0) throw DoorError("size must be above 0 mm on each axis");
    // Where: its centre on the plate, [x, y, z] in mm (z: the height of its centre above the bed). Left out: the
    // object's centre; a left-out z: the object's middle height.
    Vec3d at = ob.center();
    if (args.contains("at")) {
        const Vec3d a = vec3(args["at"], "at");
        at = Vec3d(a.x(), a.y(), std::isnan(a.z()) ? ob.center().z() : a.z());
    }
    const ModelVolumeType type = volume_type(args.value("type", ""));
    TriangleMesh mesh = shape_mesh(shape, size, args.value("path", ""));

    Plater::TakeSnapshot snapshot(&plater(), "Add modifier");
    ModelVolume *v = mo.add_volume(std::move(mesh), type, false);
    // Placed on the plate's axes whatever the object's own turn and scale: the volume's matrix undoes the instance's.
    const ModelInstance *inst = mo.instances[0];
    const Transform3d lin = inst->get_transformation().get_matrix_no_offset();
    v->set_transformation(Geometry::Transformation(Transform3d(lin.inverse() * Geometry::translation_transform(at - inst->get_offset()))));
    const std::string name = args.value("name", "");
    v->name = !name.empty() ? name : std::string(shape == "box" ? "Box" : shape == "cylinder" ? "Cylinder" : shape == "sphere" ? "Sphere" : shape == "cone" ? "Cone" : "Mesh") + " " + volume_kind(*v);
    // As the program's own Add modifier does (ObjectList::load_generic_subobject): a default extruder, a built-in shape.
    int extruder = 0;
    if (type == ModelVolumeType::MODEL_PART && mo.config.has("extruder")) extruder = mo.config.opt_int("extruder");
    v->config.set_key_value("extruder", new ConfigOptionInt(extruder));
    v->source.is_from_builtin_objects = shape != "mesh";
    json done = json::array();
    if (args.contains("settings"))
        for (auto &[k, val] : args["settings"].items()) done.push_back(set_own(mo, v, k, val));
    ObjectList *list = wxGetApp().obj_list();
    list->select_item([list, idx, v]() {
        wxDataViewItemArray items = list->reorder_volumes_and_get_selection(idx, [v](const ModelVolume *x) { return x == v; });
        return items.IsEmpty() ? wxDataViewItem() : items.front();
    });
    list->object_config_options_changed({&mo, v});
    plater().changed_object(idx);
    size_t vi = 0;
    while (vi < mo.volumes.size() && mo.volumes[vi] != v) ++vi;
    return json{{"object", mo.name}, {"added", json{{"index", vi}, {"name", v->name}, {"kind", volume_kind(*v)},
                {"box", box_of(v->mesh().transformed_bounding_box(inst->get_matrix() * v->get_matrix()))}}}, {"settings", done}};
}

json remove_part(const json &args)
{
    int idx = -1;
    ModelObject &mo = object_at(args, idx);
    ModelVolume *v = volume_at(mo, args.contains("modifier") ? args["modifier"] : args.value("part", json(nullptr)));
    if (v->is_model_part() && std::count_if(mo.volumes.begin(), mo.volumes.end(), [](const ModelVolume *x) { return x->is_model_part(); }) == 1)
        throw DoorError("that is the object's only part; remove the object instead");
    Plater::TakeSnapshot snapshot(&plater(), "Delete part");
    const std::string name = v->name;
    size_t vi = 0;
    while (vi < mo.volumes.size() && mo.volumes[vi] != v) ++vi;
    wxGetApp().obj_list()->del_subobject_from_object(idx, int(vi), int(itVolume));
    plater().changed_object(idx);
    return json{{"object", mo.name}, {"removed", name}};
}

#ifndef B3D_ORCA
// ---- Bambu Studio's hand tools, as a person uses them, with the program's own functions -------------------------
//   paint (kind)   the support, seam and colour painting tools: by a rule (overhangs past an angle, every face, a
//                  height band) or a region (the round brush at a point, or smart fill from the face at a point),
//                  written into the model as the tools' own update_model_object() writes it (GLGizmoFdmSupports.cpp,
//                  GLGizmoSeam.cpp, GLGizmoMmuSegmentation.cpp), with their own TriangleSelector calls
//                  (GLGizmoPainterBase.cpp: the height range brush, smart fill, the sphere brush).
//   layers (add, remove)  the Preview layer slider's menu: Add Pause, Change Filament > Filament N, Add Custom G-code,
//                  Add Custom Template, Delete (IMSlider::render_add_menu / render_edit_menu).
//   cut            the Cut tool's planar cut with its plug or dowel connectors and its keep / flip / place-on-cut boxes,
//                  then Perform cut (GLGizmoAdvancedCut::perform_cut).
//   transform lay  Lay on face (GLCanvas3D::do_flatten, what the Lay on face tool calls).
//   emboss         the SVG tool's and the Text tool's shape on a face (GLGizmoSVG select_shape, EmbossJob
//                  try_create_mesh / create_volume), raised, sunk or flush in another filament.
// Every change takes the program's own undo step.

Vec3d vec3_whole(const json &a, const char *what)
{
    if (!a.is_array() || a.size() != 3) throw DoorError(std::string(what) + " is three numbers [x, y, z]");
    return Vec3d(a[0].get<double>(), a[1].get<double>(), a[2].get<double>());
}

double round2(double v) { return std::round(v * 100) / 100; }
std::string mm(double v) { char b[32]; std::snprintf(b, sizeof b, "%.2f", v); return b; }

GLCanvas3D &view3d()
{
    GLCanvas3D *c = plater().get_view3D_canvas3D();
    if (!c) throw DoorError("there is no 3D view yet");
    return *c;
}

/** Which copy of the object (copy: from 0), as the door's objects count them. */
int copy_of(const ModelObject &mo, const json &args)
{
    const int copy = args.value("copy", 0);
    if (copy < 0 || copy >= int(mo.instances.size()))
        throw DoorError("\"" + mo.name + "\" has " + std::to_string(mo.instances.size()) + " copies (copy counts from 0)");
    return copy;
}

// The copy selected, as a click on it selects it (door select does the same for a whole object).
void select_copy(int object, int copy)
{
    GLCanvas3D &c = view3d();
    c.get_selection().add_instance(unsigned(object), unsigned(copy), true);
    wxGetApp().obj_list()->update_selections();
    wxPostEvent(c.get_wxglcanvas(), SimpleEvent(EVT_GLCANVAS_OBJECT_SELECT));
}

size_t filament_count() { return wxGetApp().preset_bundle->filament_presets.size(); }

// ---- paint, as the painting tools paint ---------------------------------------------------------------------------

json tool_paint(const json &args)
{
    const std::string kind = boost::algorithm::to_lower_copy(args.value("kind", std::string()));
    const bool colour = kind == "colour" || kind == "color";
    if (kind != "supports" && kind != "seam" && !colour)
        throw DoorError("kind is supports, seam or colour (the Support painting, Seam painting and Color painting tools)");
    int object = -1;
    ModelObject *mo = &object_at(args, object);
    const int copy = copy_of(*mo, args);

    // What the brush paints: left button (enforce / the picked filament), right button (block), or the eraser.
    const std::string as = args.value("as", colour ? "filament" : "enforce");
    EnforcerBlockerType state = EnforcerBlockerType::NONE;
    if (as == "erase") state = EnforcerBlockerType::NONE;
    else if (colour) {
        const int f = args.value("filament", 0);
        if (f < 1 || f > int(filament_count()))
            throw DoorError("filament is 1 to " + std::to_string(filament_count()) + " (the plate's filaments, as Color painting lists them)");
        state = EnforcerBlockerType(f);
    } else if (as == "enforce") state = EnforcerBlockerType::ENFORCER;
    else if (as == "block") state = EnforcerBlockerType::BLOCKER;
    else throw DoorError("as is enforce, block or erase");

    const std::string rule = args.value("rule", std::string());
    const bool clear = args.value("clear", false); // the tool's "Erase all painting"
    const bool at    = args.contains("at");
    if (rule.empty() && !at && !clear)
        throw DoorError("paint needs a rule (overhang, all, height) or a region (at: [x, y, z] with radius, or fill: smart), or clear: true");
    if (!rule.empty() && rule != "overhang" && rule != "all" && rule != "height") throw DoorError("rule is overhang, all or height");

    // "On overhangs only" with its angle, as the painting tools offer it under the brush.
    const float overhangs_only = args.value("overhangs_only", 0.f);
    const float angle  = args.value("angle", 30.f);           // overhang rule: the support tool's "Highlight overhang areas" angle
    const float radius = args.value("radius", 1.f);           // the brush's Radius box (0.4 to 8 mm)
    if (at && (radius < 0.4f || radius > 8.f)) throw DoorError("radius is 0.4 to 8 mm, as the brush's box allows");
    const std::string fill = args.value("fill", std::string());
    if (!fill.empty() && fill != "smart") throw DoorError("fill is smart (left out: the round brush)");
    const float fill_angle = args.value("fill_angle", 30.f);  // the smart fill angle (0 to 90)
    double z_from = 0, z_to = 0;
    if (rule == "height") {
        if (!args.contains("from") || !args.contains("to")) throw DoorError("the height rule needs from and to (mm above the plate)");
        z_from = args["from"].get<double>(); z_to = args["to"].get<double>();
        if (!(z_to > z_from)) throw DoorError("to must be above from");
    }

    // A painting tool that is open holds its own copy of the paint and would write it back over this on closing.
    view3d().reset_all_gizmos();

    // The region's point, in plate mm: the part of the object nearest to it is the one the brush touches.
    b3d_door::BrushHit hit;
    if (at) {
        hit = b3d_door::brush_hit(*mo, copy, vec3_whole(args["at"], "at"));
        if (hit.volume < 0) throw DoorError("\"" + mo->name + "\" has no part to paint");
        if (hit.dist > std::max<double>(radius, 1.0))
            throw DoorError("at is " + mm(hit.dist) + " mm from the object's surface; give a point on it (plate mm)");
    }
    b3d_door::PaintAsk ask;
    ask.kind = colour ? "colour" : kind;
    ask.state = state; ask.rule = rule; ask.angle = angle; ask.overhangs_only = overhangs_only; ask.radius = radius;
    ask.fill_angle = fill_angle; ask.z_from = z_from; ask.z_to = z_to; ask.clear = clear; ask.fill = fill; ask.filaments = filament_count();
    b3d_door::Painted done;
    {
        Plater::TakeSnapshot snapshot(&plater(), colour ? "Door: color painting" : kind == "seam" ? "Door: seam painting" : "Door: support painting");
        done = b3d_door::paint_object(*mo, copy, ask, at ? &hit : nullptr);
    }
    const size_t painted = done.faces;
    const bool updated = done.updated;
    if (updated) {
        // The rest of the tools' update_model_object: the object list's paint marks, the plate, a new slice.
        wxGetApp().obj_list()->update_info_items(size_t(object));
        if (colour) plater().get_partplate_list().notify_instance_update(object, 0);
        view3d().post_event(SimpleEvent(EVT_GLCANVAS_SCHEDULE_BACKGROUND_PROCESS));
        view3d().set_as_dirty();
    }
    json out{{"object", object}, {"kind", colour ? "colour" : kind}, {"as", as}, {"changed", updated},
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

// ---- layer marks: the Preview's layer slider and its menu -------------------------------------------------------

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

json mark_rows(const CustomGCode::Info &info, const std::vector<double> &zs)
{
    json rows = json::array();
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
        if (n < 1 || n > int(zs.size())) throw DoorError("layer is 1 to " + std::to_string(zs.size()) + " on this plate");
        return n - 1;
    }
    if (args.contains("z")) {
        const double z = args["z"].get<double>();
        int best = -1; double d = 1e30;
        for (size_t i = 0; i < zs.size(); ++i) if (std::abs(zs[i] - z) < d) { d = std::abs(zs[i] - z); best = int(i); }
        if (best < 0 || d > 0.5) throw DoorError("no layer is at " + mm(z) + " mm");
        return best;
    }
    throw DoorError("which layer? layer: N (1 = first, as the slider counts) or z: mm");
}

// What the slider does after a menu pick, on its next frame (GLCanvas3D::_render_gcode): the Preview hears the change
// (Preview::on_tick_changed), keeps it with the plate and slices again.
void post_ticks_changed(IMSlider &s)
{
    GLCanvas3D *pc = plater().get_preview_canvas3D();
    if (!pc || !s.is_need_post_tick_event()) return;
    wxCommandEvent evt(EVT_CUSTOMEVT_TICKSCHANGED, pc->get_wxglcanvas()->GetId());
    evt.SetInt(int(s.get_post_tick_event_type()));
    wxPostEvent(pc->get_wxglcanvas(), evt);
    s.reset_post_tick_event();
}

json layer_marks(const json &args)
{
    const std::string add = args.value("add", std::string());
    const bool remove = args.value("remove", false);
    if (add.empty() && !remove)
        return json{{"marks", mark_rows(plater().model().get_curr_plate_custom_gcodes(), layer_zs())}, {"layers", layer_zs().size()}};

    // The marks sit on the sliced layers: on a plate changed since its slice the slider still shows the old layers.
    PartPlate *plate = plater().get_partplate_list().get_curr_plate();
    if (!plate || !plate->is_slice_result_valid()) throw DoorError("the plate changed since its slice: slice again, then mark the layer");
    const std::vector<double> zs = layer_zs();
    GLCanvas3D *pc = plater().get_preview_canvas3D();
    IMSlider *s = pc ? pc->get_gcode_viewer().get_layers_slider() : nullptr;
    if (!s || zs.empty() || s->GetMaxValue() + 1 != int(zs.size()))
        throw DoorError("the layer slider is not filled yet: slice, show the Preview (tab { to: \"preview\" }), then ask again");
    const int idx = layer_index(args, zs);
    // The thumb to that layer, as the person drags it (the menu acts at the upper thumb).
    s->SetHigherValue(idx);
    if (std::abs(s->GetHigherValueD() - zs[idx]) > epsilon()) throw DoorError("the slider did not stop at layer " + std::to_string(idx + 1));
    const CustomGCode::Info before = s->GetTicksValues();

    if (remove) {
        // Delete Pause / Delete Filament Change / ...: the mark at that layer as the slider holds it (its type decides
        // what the Preview redoes), as the edit menu passes it.
        const CustomGCode::Item *mark = nullptr;
        for (const CustomGCode::Item &it : before.gcodes) if (std::abs(it.print_z - zs[idx]) < epsilon()) mark = &it;
        if (!mark) throw DoorError("layer " + std::to_string(idx + 1) + " has no mark");
        TickCode t;
        t.tick = idx; t.type = mark->type; t.extruder = mark->extruder; t.color = mark->color; t.extra = mark->extra;
        SliderMenu::remove(*s, t);
    } else if (add == "pause") {
        SliderMenu::add(*s, CustomGCode::PausePrint);
    } else if (add == "filament") {
        // Change Filament > Filament N: only on a plate printing with more than one filament, as the menu shows it.
        const int n = args.value("filament", 0), count = int(filament_count());
        if (count < 2) throw DoorError("Change Filament is in the menu only when the printer has more than one filament");
        if (n < 1 || n > count) throw DoorError("filament is 1 to " + std::to_string(count));
        SliderMenu::add(*s, CustomGCode::ToolChange, n);
    } else if (add == "template") {
        SliderMenu::add(*s, CustomGCode::Template);
    } else if (add == "custom") {
        const std::string g = args.value("gcode", std::string());
        if (g.empty()) throw DoorError("custom needs gcode: the lines to run at the start of that layer");
        SliderMenu::add_custom(*s, g);
    } else throw DoorError("add is pause, filament, custom or template");

    if (s->GetTicksValues() == before) {
        s->reset_post_tick_event();
        throw DoorError(!remove ? "the slider took no " + add + " at layer " + std::to_string(idx + 1) + " (it has a mark there: remove it first)"
                                : "the slider kept the mark at layer " + std::to_string(idx + 1));
    }
    post_ticks_changed(*s);
    return json{{"layer", idx + 1}, {"z", std::round(zs[idx] * 1000) / 1000}, {"marks", mark_rows(s->GetTicksValues(), zs)},
                {"printer_file", "out of date: slice again (before the next mark too) for the change to be in what prints"}};
}

// ---- cut, as the Cut tool cuts: a level or tilted plane, connectors, its keep / flip / place boxes -----------------

json tool_cut(const json &args)
{
    int object = -1;
    ModelObject *mo = &object_at(args, object);
    const int copy = copy_of(*mo, args);
    const BoundingBoxf3 box = mo->instance_bounding_box(size_t(copy));

    // The plane: through the object's middle, level (the tool's start), at height z; or turned to normal, through point.
    Vec3d normal = args.contains("normal") ? vec3_whole(args["normal"], "normal") : Vec3d::UnitZ();
    if (normal.norm() < 1e-9) throw DoorError("normal must not be [0, 0, 0]");
    normal.normalize();
    Vec3d center = box.center();
    if (args.contains("point")) center = vec3_whole(args["point"], "point");
    else if (args.contains("z")) center.z() = args["z"].get<double>();
    else throw DoorError("where to cut? z: the height in mm above the plate (a level cut), or point and normal for a tilted one");
    if (b3d_door::cut_misses(box, center, normal))
        throw DoorError("the cut misses the object (it spans z " + mm(box.min.z()) + " to " + mm(box.max.z()) + " mm)");

    // The tool's boxes for each half (GLGizmoAdvancedCut.hpp: keep both, the upper part placed on its cut, none
    // flipped); keep: both | upper | lower says the two keep boxes at once.
    bool keep_upper = args.value("keep_upper", true), keep_lower = args.value("keep_lower", true);
    if (args.contains("keep")) {
        const std::string keep = args["keep"].get<std::string>();
        if (keep != "both" && keep != "upper" && keep != "lower") throw DoorError("keep is both, upper or lower");
        keep_upper = keep != "lower"; keep_lower = keep != "upper";
    }
    const bool flip_upper = args.value("flip_upper", false), flip_lower = args.value("flip_lower", false);
    const bool place_upper = args.value("place_on_cut_upper", true), place_lower = args.value("place_on_cut_lower", false);
    const bool to_parts = args.value("to_parts", false);
    if (!keep_upper && !keep_lower) throw DoorError("keep at least one half (keep_upper, keep_lower)");

    // Connectors, as added on the cut face in the tool's Connectors mode: a plug (on one half, a hole in the other) or a
    // dowel (a separate pin, holes in both halves), refused where the tool refuses them.
    int dowels = 0;
    const CutConnectors connectors = b3d_door::cut_connectors(*mo, copy, center, normal, args.value("connectors", json::array()), dowels);

    // Cutting through paint: the tool's own question first (a box; the door hands it back to answer).
    if ((mo->is_mm_painted() || mo->is_fuzzy_skin_painted() || mo->is_fdm_support_painted() || mo->is_seam_painted()) &&
        !wxGetApp().confirm_mesh_paint_warning())
        return json{{"cut", false}, {"why", "the paint warning was answered no"}};

    select_copy(object, copy);
    view3d().reset_all_gizmos();
    const size_t before_time = plater().get_active_snapshot_time();
    const bool has_connectors = !connectors.empty();
    bool ok = false;
    std::string failed;
    {
        Plater::TakeSnapshot snapshot(&plater(), "Cut by Plane");
        mo->cut_connectors = connectors;
        if (has_connectors) mo->apply_cut_connectors(_u8L("Connector")); // as the tool names them
        b3d_door::CutBoxes boxes;
        boxes.keep_upper = keep_upper; boxes.keep_lower = keep_lower; boxes.flip_upper = flip_upper; boxes.flip_lower = flip_lower;
        boxes.place_upper = place_upper; boxes.place_lower = place_lower; boxes.to_parts = to_parts;
        const ModelObjectCutAttributes attributes = b3d_door::cut_attributes(boxes, has_connectors, dowels, mo->cut_id.id().invalid());
        update_object_cut_id(mo->cut_id, attributes, dowels);
        const CutObjectBase cut_id = mo->cut_id;
        try {
            ok = b3d_door::cut_with_plane(*mo, copy, center, normal, attributes, [&](const ModelObjectPtrs &made) {
                plater().apply_cut_object_to_model(size_t(object), made);
                synchronize_model_after_cut(plater().model(), cut_id);
            });
            if (!ok) failed = "the program's cut made nothing";
        } catch (const std::exception &e) { failed = e.what(); }
    }
    if (!ok) {
        plater().undo_redo_to(before_time); // as the tool rolls a failed cut back
        throw DoorError("the cut failed: " + failed);
    }
    json objs = json::array();
    Model &m = plater().model();
    for (size_t i = 0; i < m.objects.size(); ++i) {
        const BoundingBoxf3 b = m.objects[i]->instance_bounding_box(0);
        objs.push_back(json{{"index", i}, {"name", m.objects[i]->name}, {"size", xyz(b.size())}, {"at", xyz(b.center())}});
    }
    return json{{"cut", true}, {"connectors", connectors.size()}, {"objects", objs}};
}

// ---- Lay on face: the side facing that way (plate directions, as the object sits now) goes down on the plate -----

void lay_on_face(ModelObject &mo, int object, int copy, const json &lay)
{
    Vec3d n = vec3_whole(lay, "lay");
    if (n.norm() < 1e-9) throw DoorError("lay must not be [0, 0, 0]");
    view3d().reset_all_gizmos();
    select_copy(object, copy);
    if (!view3d().get_selection().is_single_full_instance()) throw DoorError("the copy could not be selected alone");
    const Transform3d m = mo.instances[copy]->get_matrix(true);
    n = (m.linear().transpose() * n.normalized()).normalized(); // to the object's own directions
    view3d().do_flatten(n, "Lay on face");
}

// ---- emboss: an SVG's outlines or text on a face, as the SVG and Text tools put them on -------------------------

json emboss(const json &args)
{
    int object = -1;
    ModelObject &mo = object_at(args, object);
    if (mo.instances.empty()) throw DoorError("the object has no copy on the plate");
    const bool has_svg = args.contains("svg") && args["svg"].is_string(), has_text = args.contains("text") && args["text"].is_string();
    if (has_svg == has_text) throw DoorError("emboss takes svg (the SVG file's text) or text (the words), one of them");
    const double depth = args.value("depth", 1.0);
    if (!(depth >= 0.01 && depth <= 1e4)) throw DoorError("depth is 0.01 mm or more, as the tool's Depth box allows"); // GLGizmoSVG limits.depth
    const std::string side = args.value("side", "out");
    if (side != "out" && side != "in") throw DoorError("side is out (it stands out of the face) or in (it goes into it)");
    const std::string vol = args.value("volume", side == "out" ? "part" : "negative");
    ModelVolumeType type = ModelVolumeType::MODEL_PART;
    if (vol == "part") type = ModelVolumeType::MODEL_PART;
    else if (vol == "negative") type = ModelVolumeType::NEGATIVE_VOLUME;
    else if (vol == "modifier") type = ModelVolumeType::PARAMETER_MODIFIER;
    else throw DoorError("volume is part, negative or modifier (the tool's Add part, Negative part, Modifier)");
    int filament = 0;
    if (args.contains("filament") && !args["filament"].is_null()) {
        filament = args["filament"].get<int>();
        if (filament < 1 || filament > int(filament_count()))
            throw DoorError("this plate has filament 1 to " + std::to_string(filament_count()) + ", not " + std::to_string(filament));
        if (type == ModelVolumeType::NEGATIVE_VOLUME) throw DoorError("a negative part is a hole: it prints in no filament");
    }

    // The face: the first place a ray from `from` toward `toward` meets the object, as a click on it.
    if (!args.contains("from") || !args.contains("toward")) throw DoorError("emboss needs from [x, y, z] and toward [dx, dy, dz] (plate mm): a ray at the face");
    const Vec3d from = vec3_whole(args["from"], "from");
    Vec3d toward = vec3_whole(args["toward"], "toward");
    if (toward.norm() < 1e-9) throw DoorError("toward must not be [0, 0, 0]");
    toward.normalize();
    const std::vector<b3d_door::RayHit> hits = b3d_door::ray_hits(mo, from, toward);
    const b3d_door::RayHit *first = b3d_door::first_on(hits);
    if (!first) throw DoorError("The middle of that face is not on the part (a hole or a gap there).");
    // Into the part: the next place the ray leaves it is how thick the wall is there.
    const double wall = b3d_door::wall_at(hits, *first);
    if (side == "in" && wall > 0 && depth >= wall - 1e-6)
        throw DoorError("The wall there is " + mm(wall) + " mm thick: a " + mm(depth) + " mm deep logo would go through it.");

    std::string name = args.value("name", std::string());
    EmbossShape shape;
    if (has_svg) {
        if (name.empty()) name = "logo";
        boost::system::error_code ec;
        boost::filesystem::create_directories("/tmp/door", ec);
        const std::string path = "/tmp/door/" + std::regex_replace(name, std::regex("[^A-Za-z0-9_.-]"), "_") + ".svg";
        const std::string text = args["svg"].get<std::string>();
        { std::ofstream f(path, std::ios::binary); f << text; }
        shape = b3d_door::svg_shape(text, path);
    } else {
        const std::string words = boost::trim_copy(args["text"].get<std::string>());
        if (words.empty()) throw DoorError("text is empty");
        if (name.empty()) name = words;
        shape = b3d_door::text_shape(words, b3d_door::font_path(args.value("font", std::string()),
                                                                 {"/wx-fonts", boost::filesystem::path(resources_dir()) / "fonts"}));
    }
    std::optional<Vec3d> up;
    if (args.contains("up") && !args["up"].is_null()) up = vec3_whole(args["up"], "up");
    std::optional<double> width;
    std::optional<Vec2d> fit;
    if (args.contains("width") && !args["width"].is_null()) {
        width = args["width"].get<double>();
        if (*width <= 0) throw DoorError("width is above 0 mm");
    } else if (args.contains("fit") && !args["fit"].is_null()) {
        const json &f = args["fit"];
        if (!f.is_array() || f.size() != 2) throw DoorError("fit is [u, v] in mm");
        fit = Vec2d(f[0].get<double>(), f[1].get<double>());
    }
    b3d_door::Embossed made = b3d_door::emboss_on(shape, depth, side == "out", *first, up, width, fit, mo.instances[0]->get_matrix());

    // As EmbossJob's create_volume adds it: the undo step, the volume (a cube first so the mesh is not centred), its
    // filament, its name and shape, on the bed, chosen in the object list.
    view3d().reset_all_gizmos();
    plater().take_snapshot(_u8L("Add Emboss text Volume"));
    ModelVolume *volume = mo.add_volume(make_cube(1., 1., 1.), type);
    volume->set_mesh(std::move(made.mesh));
    volume->calculate_convex_hull();
    volume->config.set_key_value("extruder", new ConfigOptionInt(filament > 0 ? filament : 1));
    volume->source.is_from_builtin_objects = true;
    volume->name = name;
    volume->set_transformation(Geometry::Transformation(made.volume_tr));
    if (has_svg) { // DataBase::write: an SVG volume keeps its shape (the SVG tool opens on it again); text is a plain part
        volume->emboss_shape = shape;
        volume->emboss_shape->fix_3mf_tr.reset();
    }
    if (type == ModelVolumeType::MODEL_PART) {
        volume->get_object()->ensure_on_bed();
        view3d().update_instance_printable_state_for_object(size_t(object));
    }
    ObjectList *list = wxGetApp().obj_list();
    wxDataViewItemArray sel = list->reorder_volumes_and_get_selection(object, [volume](const ModelVolume *v) { return v == volume; });
    if (!sel.IsEmpty()) list->select_item(sel.front());
    list->selection_changed();
    plater().update();

    size_t vi = 0;
    while (vi < mo.volumes.size() && mo.volumes[vi] != volume) ++vi;
    const BoundingBoxf3 b = volume->mesh().transformed_bounding_box(mo.instances[0]->get_matrix() * volume->get_matrix());
    json out{{"volume", vi}, {"name", volume->name}, {"kind", volume_kind(*volume)}, {"size", json::array({round2(made.width), round2(made.height)})},
             {"depth", depth},
             {"box", json::array({round2(b.min.x()), round2(b.min.y()), round2(b.min.z()), round2(b.max.x()), round2(b.max.y()), round2(b.max.z())})}};
    if (wall > 0) out["wall"] = round2(wall);
    if (filament > 0) out["filament"] = filament;
    return out;
}
#endif // B3D_ORCA

// ---- one object: turned, scaled, moved; cut; its layer heights ---------------------------------------------------

json transform(const json &args)
{
    int idx = -1;
    ModelObject &mo = object_at(args, idx);
    if (mo.instances.empty()) throw DoorError("the object has no copy on the plate");
#ifndef B3D_ORCA
    // Lay on face first (its own undo step, as the tool takes one), then any turn, scale or move on the laid object.
    if (args.contains("lay")) {
        lay_on_face(mo, idx, copy_of(mo, args), args["lay"]);
        if (!args.contains("rotate") && !args.contains("scale") && !args.contains("size") && !args.contains("move")) {
            plater().changed_object(idx);
            return object_row(size_t(idx), true);
        }
    }
#endif
    Plater::TakeSnapshot snapshot(&plater(), "Transform");
    // Turn: degrees about the plate's own x, then y, then z, through the object's centre (as the rotate handles turn it).
    Transform3d turn = Transform3d::Identity();
    if (args.contains("rotate")) {
        const Vec3d r = vec3(args["rotate"], "rotate");
        turn = Eigen::AngleAxisd(Geometry::deg2rad(std::isnan(r.z()) ? 0.0 : r.z()), Vec3d::UnitZ()) *
               Eigen::AngleAxisd(Geometry::deg2rad(r.y()), Vec3d::UnitY()) * Eigen::AngleAxisd(Geometry::deg2rad(r.x()), Vec3d::UnitX());
    }
    // Scale: a factor (1.5, "150%") or per axis [x, y, z]; or size: the mm the object should measure ([x, y, z], null = keep the ratio).
    Vec3d factor = Vec3d::Ones();
    if (args.contains("scale")) {
        const json &s = args["scale"];
        if (s.is_string()) { std::string t = s.get<std::string>(); const bool pct = !t.empty() && t.back() == '%'; if (pct) t.pop_back(); factor = Vec3d::Ones() * (std::stod(t) / (pct ? 100.0 : 1.0)); }
        else factor = vec3(s, "scale");
        if (std::isnan(factor.z())) factor.z() = 1.0;
    }
    if (args.contains("size")) {
        const json &s = args["size"];
        if (!s.is_array() || s.size() != 3) throw DoorError("size is [x, y, z] in mm (null for an axis that follows the others)");
        const Vec3d now = mo.instance_bounding_box(0).size();
        double k = NAN;
        for (int a = 0; a < 3; ++a) if (!s[a].is_null()) { factor[a] = s[a].get<double>() / now[a]; if (std::isnan(k)) k = factor[a]; }
        for (int a = 0; a < 3; ++a) if (s[a].is_null()) factor[a] = std::isnan(k) ? 1.0 : k;
    }
    if (factor.minCoeff() <= 0) throw DoorError("a scale must be above 0");
    for (size_t i = 0; i < mo.instances.size(); ++i) {
        ModelInstance *inst = mo.instances[i];
        const Transform3d m = inst->get_matrix();
        const Vec3d c = mo.instance_bounding_box(i).center();
        const Transform3d around = Geometry::translation_transform(c) * turn * Geometry::scale_transform(factor) * Geometry::translation_transform(-c);
        inst->set_transformation(Geometry::Transformation(Transform3d(around * m)));
    }
    mo.invalidate_bounding_box();
    // Move: the first copy's centre to [x, y] on the plate.
    if (args.contains("move")) {
        const Vec3d to = vec3(args["move"], "move");
        const Vec3d c = mo.instance_bounding_box(0).center();
        mo.instances[0]->set_offset(mo.instances[0]->get_offset() + Vec3d(to.x() - c.x(), to.y() - c.y(), 0));
        mo.invalidate_bounding_box();
    }
    plater().changed_object(idx);
    wxGetApp().obj_list()->update_info_items(idx);
    return object_row(size_t(idx), true);
}

json cut(const json &args)
{
#ifndef B3D_ORCA
    return tool_cut(args); // the Cut tool with its connectors and boxes (above)
#endif
    int idx = -1;
    ModelObject &mo = object_at(args, idx);
    if (!args.contains("z")) throw DoorError("cut needs z: the height above the bed to cut at, in mm");
    const double z = args["z"].get<double>();
    const BoundingBoxf3 bb = mo.instance_bounding_box(0);
    if (z <= bb.min.z() || z >= bb.max.z()) throw DoorError("z must be inside the object: between " + std::to_string(bb.min.z()) + " and " + std::to_string(bb.max.z()) + " mm");
    const std::string keep = args.value("keep", "both");
    if (keep != "both" && keep != "upper" && keep != "lower") throw DoorError("keep is both, upper or lower");
    // As the Cut tool's plane cut does (GLGizmoAdvancedCut::perform_cut: Cut::perform_with_plane, then
    // Plater::apply_cut_object_to_model): the plane flat at z through the object's centre, the halves as objects.
    ModelObjectCutAttributes attributes = only_if(keep != "lower", ModelObjectCutAttribute::KeepUpper) |
                                          only_if(keep != "upper", ModelObjectCutAttribute::KeepLower) |
                                          only_if(args.value("flip_upper", true), ModelObjectCutAttribute::FlipUpper) |
                                          only_if(mo.cut_id.id().invalid(), ModelObjectCutAttribute::InvalidateCutInfo);
    const Vec3d centre(bb.center().x(), bb.center().y(), z);
    Plater::TakeSnapshot snapshot(&plater(), "Cut by Plane");
    Cut c(&mo, 0, Geometry::translation_transform(centre - mo.instances[0]->get_offset()), attributes);
    const ModelObjectPtrs &made = c.perform_with_plane();
    if (made.empty()) throw DoorError("the cut made nothing");
    plater().apply_cut_object_to_model(size_t(idx), made);
    return json{{"objects", objects()}};
}

json layers(const json &args)
{
#ifndef B3D_ORCA
    // The Preview layer slider's marks (pause, filament change, custom G-code): listed when nothing else is asked.
    if (!args.contains("adaptive") && !args.contains("heights") && !args.value("reset", false)) return layer_marks(args);
#endif
    int idx = -1;
    ModelObject &mo = object_at(args, idx);
    Plater::TakeSnapshot snapshot(&plater(), "Variable layer height");
    std::vector<double> profile;
    if (!args.value("reset", false)) {
        const DynamicPrintConfig full = wxGetApp().preset_bundle->full_config();
#ifdef B3D_ORCA
        const SlicingParameters sp = PrintObject::slicing_parameters(full, mo, 0.f, plater().get_partplate_list().get_current_fff_print().shrinkage_compensation());
#else
        const SlicingParameters sp = PrintObject::slicing_parameters(full, mo, 0.f);
#endif
        if (args.contains("adaptive")) {
            // The Variable layer height tool's Adaptive (quality 0 = fastest .. 1 = finest), then its Smooth.
            const double q = args["adaptive"].is_number() ? args["adaptive"].get<double>() : 0.5;
            if (q < 0 || q > 1) throw DoorError("adaptive is a quality from 0 (fastest) to 1 (finest)");
            profile = layer_height_profile_adaptive(sp, mo, float(q));
            if (args.value("smooth", true)) profile = smooth_height_profile(profile, sp, HeightProfileSmoothingParams(5, false));
        } else if (args.contains("heights")) {
            // Bands of height: [{ from, to, layer_height }] in mm above the bed; the rest at the process's own layer height.
            std::vector<std::tuple<double, double, double>> bands;
            for (const json &b : args["heights"]) bands.emplace_back(b.at("from").get<double>(), b.at("to").get<double>(), b.at("layer_height").get<double>());
            std::sort(bands.begin(), bands.end());
            const double base = sp.layer_height, top = sp.object_print_z_height();
            double z = 0;
            auto add = [&](double at, double h) { profile.push_back(at); profile.push_back(h); };
            for (auto &[from, to, h] : bands) {
                if (h < sp.min_layer_height - 1e-6 || h > sp.max_layer_height + 1e-6)
                    throw DoorError("layer_height " + std::to_string(h) + " is outside this nozzle's " + std::to_string(sp.min_layer_height) + " to " + std::to_string(sp.max_layer_height) + " mm");
                if (from > z) { add(z, base); add(from - 1e-3, base); }
                add(std::max(from, z), h); add(std::min(to, top), h);
                z = std::min(to, top) + 1e-3;
            }
            if (z < top) { add(z, base); add(top, base); }
        } else throw DoorError("layers takes adaptive (a quality 0..1), heights ([{ from, to, layer_height }]) or reset: true");
    }
    if (profile.empty()) mo.layer_height_profile.clear(); else mo.layer_height_profile.set(profile);
    plater().changed_object(idx);
    wxGetApp().obj_list()->update_info_items(size_t(idx));
    double lo = 1e9, hi = 0;
    for (size_t i = 1; i < profile.size(); i += 2) { lo = std::min(lo, profile[i]); hi = std::max(hi, profile[i]); }
    return profile.empty() ? json{{"object", mo.name}, {"layer_heights", "as the process"}}
                           : json{{"object", mo.name}, {"layer_heights", "variable"}, {"thinnest", lo}, {"thickest", hi}};
}

// ---- painting: supports, seam, colour, by the faces a description picks -------------------------------------------

json paint(const json &args)
{
#ifndef B3D_ORCA
    if (args.contains("kind")) return tool_paint(args); // the painting tools' own brush, smart fill and rules (above)
#endif
    int idx = -1;
    ModelObject &mo = object_at(args, idx);
    const std::string what = args.value("what", "");
    FacetsAnnotation ModelVolume::*field = nullptr;
    EnforcerBlockerType state = EnforcerBlockerType::ENFORCER;
    if (what == "supports") field = &ModelVolume::supported_facets;
    else if (what == "no supports") field = &ModelVolume::supported_facets, state = EnforcerBlockerType::BLOCKER;
    else if (what == "seam") field = &ModelVolume::seam_facets;
    else if (what == "no seam") field = &ModelVolume::seam_facets, state = EnforcerBlockerType::BLOCKER;
    else if (what == "fuzzy skin") field = &ModelVolume::fuzzy_skin_facets, state = EnforcerBlockerType::FUZZY_SKIN;
    else if (what == "colour" || what == "color") {
        field = &ModelVolume::mmu_segmentation_facets;
        const int f = args.value("filament", 0);
        if (f < 1 || f > 16) throw DoorError("colour painting needs filament: its number on the plate, 1 to 16");
        state = EnforcerBlockerType(f);
    } else throw DoorError("what is supports, no supports, seam, no seam, colour (with filament) or fuzzy skin");
    if (args.value("clear", false)) state = EnforcerBlockerType::NONE;
    // Which faces: where { facing: "down"|"up"|"side"|[x,y,z], within: degrees (30), box: { min, max } on the plate in
    // mm, below / above: a height in mm, all: true }; every condition given must hold, by the face's centre and normal.
    const json where = args.value("where", json::object());
    if (where.empty()) throw DoorError("paint needs where: which faces (facing, within, box, below, above, or all: true)");
    Vec3d facing = Vec3d::Zero();
    bool side = false;
    if (where.contains("facing")) {
        const json &f = where["facing"];
        if (f.is_string()) {
            const std::string s = f.get<std::string>();
            if (s == "down") facing = -Vec3d::UnitZ(); else if (s == "up") facing = Vec3d::UnitZ(); else if (s == "side") side = true;
            else throw DoorError("facing is down, up, side or [x, y, z]");
        } else facing = vec3(f, "facing").normalized();
    }
    const double within = Geometry::deg2rad(where.value("within", 30.0));
    const bool boxed = where.contains("box");
    const Vec3d bmin = boxed ? vec3(where["box"].at("min"), "box min") : Vec3d::Zero(), bmax = boxed ? vec3(where["box"].at("max"), "box max") : Vec3d::Zero();
    const double below = where.value("below", 1e9), above = where.value("above", -1e9);

    Plater::TakeSnapshot snapshot(&plater(), "Paint");
    const Transform3d inst = mo.instances[0]->get_matrix();
    size_t faces = 0, hit = 0;
    for (ModelVolume *mv : mo.volumes) {
        if (!mv->is_model_part()) continue;
        const Transform3d m = inst * mv->get_matrix();
        const indexed_triangle_set &its = mv->mesh().its;
        TriangleSelector sel(mv->mesh());
        sel.deserialize((mv->*field).get_data(), true); // what was painted before stays
        for (size_t i = 0; i < its.indices.size(); ++i) {
            ++faces;
            const Vec3d a = m * its.vertices[its.indices[i](0)].cast<double>(), b = m * its.vertices[its.indices[i](1)].cast<double>(),
                        c = m * its.vertices[its.indices[i](2)].cast<double>();
            Vec3d n = (b - a).cross(c - a);
            if (n.norm() <= 0) continue;
            n.normalize();
            const Vec3d mid = (a + b + c) / 3.0;
            if (facing.norm() > 0 && std::acos(std::clamp(n.dot(facing), -1.0, 1.0)) > within) continue;
            if (side && std::abs(n.z()) > std::sin(within)) continue;
            if (boxed && ((mid - bmin).minCoeff() < 0 || (bmax - mid).minCoeff() < 0)) continue;
            if (mid.z() > below || mid.z() < above) continue;
            sel.set_facet(int(i), state);
            ++hit;
        }
        (mv->*field).set(sel);
    }
    wxGetApp().obj_list()->update_info_items(size_t(idx));
    plater().schedule_background_process();
    return json{{"object", mo.name}, {"painted", what}, {"faces", hit}, {"of", faces}, {"cleared", state == EnforcerBlockerType::NONE}};
}

// ---- the plate --------------------------------------------------------------------------------------------------

json add_part(const json &args)
{
    const std::string path = args.value("path", "");
    if (path.empty()) throw DoorError("add_part needs the file (url, file or path)");
    const size_t before = plater().model().objects.size();
    // What Add (Ctrl+I) does with one model file: the geometry only, never a 3MF's settings.
    Plater::TakeSnapshot snapshot(&plater(), "Import Objects: " + boost::filesystem::path(path).filename().string());
    std::vector<boost::filesystem::path> paths{boost::filesystem::path(path)};
    plater().load_files(paths, LoadStrategy::LoadModel, false);
    if (plater().model().objects.size() == before) throw DoorError("the program took nothing from " + path);
    return json{{"objects", objects()}};
}

void select(const json &args)
{
    const json o = args.contains("object") ? args["object"] : json("all");
    if (o.is_string() && o.get<std::string>() == "all") { plater().select_all(); return; }
    int idx = -1;
    object_at(args, idx);
    GLCanvas3D *canvas = plater().get_view3D_canvas3D();
    canvas->get_selection().add_object(unsigned(idx), true);
    wxGetApp().obj_list()->update_selections();
    wxPostEvent(canvas->get_wxglcanvas(), SimpleEvent(EVT_GLCANVAS_OBJECT_SELECT));
}

bool busy() { return jobs_running() || plater().is_background_process_slicing(); }

json status()
{
    Plater &p = plater();
    PartPlate *plate = p.get_partplate_list().get_curr_plate();
    // the tab on screen, by the door's own names ("tab" takes the last three)
    static const char *const tabs[] = {"home", "prepare", "preview", "device"};
    MainFrame *f = wxGetApp().mainframe;
    const int sel = f && f->m_tabpanel ? f->m_tabpanel->GetSelection() : -1;
    return json{{"busy", busy()},
                {"tab", sel >= 0 && sel < 4 ? std::string(tabs[sel]) : std::to_string(sel)},
                {"jobs", jobs_running()},
                {"slicing", p.is_background_process_slicing()},
                {"sliced", plate && plate->is_slice_result_valid()},
                {"plate", p.get_partplate_list().get_curr_plate_index() + 1},
                {"plates", p.get_partplate_list().get_plate_count()},
                {"objects", objects()}};
}

// What the slicer itself warned of on this plate's objects, as its notifications say them: { object, says, support }
// (support: true for its own "It seems object X has large overhangs ... enable support generation", Bambu's
// PrintObject::generate_support_material, SlicingNeedSupportOn).
json slice_warnings()
{
    json rows = json::array();
    Print &print = plater().get_partplate_list().get_current_fff_print();
    for (const PrintObject *po : print.objects())
        for (int s = 0; s < int(posCount); ++s)
            for (const PrintStateBase::Warning &w : po->step_state_with_warnings(PrintObjectStep(s)).warnings)
                if (w.current && !w.message.empty())
                    rows.push_back(json{{"object", po->model_object() ? po->model_object()->name : std::string()}, {"says", w.message},
                                        {"support", w.message_id == PrintStateBase::SlicingNeedSupportOn}});
    for (int s = 0; s < int(psCount); ++s)
        for (const PrintStateBase::Warning &w : print.step_state_with_warnings(PrintStep(s)).warnings)
            if (w.current && !w.message.empty()) rows.push_back(json{{"object", nullptr}, {"says", w.message}, {"support", false}});
    return rows;
}

double r2(double v) { return std::round(v * 100) / 100; }
double r1(double v) { return std::round(v * 10) / 10; }

/**
 * The sliced plate, part by part and region by region: grams and seconds of each, from the program's own G-code
 * estimate (GCodeProcessorResult::moves: each move's filament, its time). Each extrusion is put in the object, and the
 * region of that object (the part's own settings, or a modifier's), whose sliced outline at that layer holds it
 * (PrintObject layers, LayerRegion slices); support, brim and skirt, prime tower and travel are their own rows.
 * A region is named by the settings that make it differ from the object's main region ("wall_loops 6, ...").
 */
json breakdown(PartPlate *plate, bool every_layer)
{
    GCodeProcessorResult *r = plate->get_slice_result();
    if (!r || r->moves.empty()) return json{{"note", "the sliced moves are not kept in this tab, so no part-by-part numbers"}};
    const Print &print = plater().get_partplate_list().get_current_fff_print();
    const Vec3d origin = print.get_plate_origin();
    const PrintConfig &pc = print.config();

    struct Bucket { double g = 0, s = 0; };
    struct Part {
        const PrintObject *po;
        std::vector<const Layer *> layers;
        std::map<const PrintRegion *, Bucket> regions;
        Bucket all, support;
    };
    std::vector<Part> parts;
    for (const PrintObject *po : print.objects()) {
        Part pt{po, {}, {}, {}, {}};
        for (const Layer *l : po->layers()) pt.layers.push_back(l);
        parts.push_back(std::move(pt));
    }
    auto layer_at = [](const Part &pt, double z) -> const Layer * {
        auto it = std::lower_bound(pt.layers.begin(), pt.layers.end(), z - 1e-4, [](const Layer *l, double zz) { return l->print_z < zz; });
        const Layer *best = nullptr;
        for (auto j : {it, it == pt.layers.begin() ? it : it - 1})
            if (j != pt.layers.end() && std::abs((*j)->print_z - z) < (*j)->height * 0.5 + 0.02 && (!best || std::abs((*j)->print_z - z) < std::abs(best->print_z - z))) best = *j;
        return best;
    };
    // A move belongs where its line runs: its middle, else either end (the middle of a chord round a hole's curve
    // lies in the hole), inside one region's outline; else inside the layer's islands, or within a millimetre of
    // one (a wall's chord), the object's region nearest to it.
    auto nearest_region = [&](const Layer *l, const Point &q, Part &pt, Part *&part, const PrintRegion *&reg) {
        double best = 1e30;
        for (const LayerRegion *lr : l->regions())
            for (const Surface &s : lr->slices.surfaces) {
                double d = (s.expolygon.contour.point_projection(q) - q).cast<double>().norm();
                for (const Polygon &h : s.expolygon.holes) d = std::min(d, (h.point_projection(q) - q).cast<double>().norm());
                if (d < best) { best = d; part = &pt; reg = &lr->region(); }
            }
        return best;
    };
    auto find = [&](const std::vector<Vec3d> &worlds, double z, Part *&part, const PrintRegion *&reg) {
        for (const Vec3d &world : worlds)
            for (Part &pt : parts) {
                const Layer *l = layer_at(pt, z);
                if (!l) continue;
                for (const PrintInstance &pi : pt.po->instances()) {
                    const Point q = Point(scale_(world.x()), scale_(world.y())) - pi.shift;
                    for (const LayerRegion *lr : l->regions())
                        for (const Surface &s : lr->slices.surfaces)
                            if (s.expolygon.contains(q)) { part = &pt; reg = &lr->region(); return true; }
                }
            }
        for (const Vec3d &world : worlds)
            for (Part &pt : parts) {
                const Layer *l = layer_at(pt, z);
                if (!l) continue;
                for (const PrintInstance &pi : pt.po->instances()) {
                    const Point q = Point(scale_(world.x()), scale_(world.y())) - pi.shift;
                    for (const ExPolygon &isl : l->lslices)
                        if (isl.contains(q)) { nearest_region(l, q, pt, part, reg); if (part) return true; }
                }
            }
        Part *bp = nullptr; const PrintRegion *br = nullptr; double best = scale_(1.0);
        for (const Vec3d &world : worlds)
            for (Part &pt : parts) {
                const Layer *l = layer_at(pt, z);
                if (!l) continue;
                for (const PrintInstance &pi : pt.po->instances()) {
                    Part *p = nullptr; const PrintRegion *rg = nullptr;
                    const double d = nearest_region(l, Point(scale_(world.x()), scale_(world.y())) - pi.shift, pt, p, rg);
                    if (p && d < best) { best = d; bp = p; br = rg; }
                }
            }
        if (bp) { part = bp; reg = br; return true; }
        return false;
    };

    Bucket total, travel, other, support, brim, tower, printer, unmatched;
    std::map<std::string, Bucket> unmatched_roles;
    std::map<std::string, Bucket> roles;
    std::map<long, double> layer_s;
    double cum = 0, last_z = 0;
    for (size_t i = 0; i < r->moves.size(); ++i) {
        const auto &m = r->moves[i];
#ifdef B3D_ORCA
        const double dt = std::max(0.0f, m.time[0]);                 // each move's own seconds
#else
        const double t = m.time[0], dt = std::max(0.0, t - cum);      // a running total of seconds
        cum = std::max(cum, t);
#endif
        total.s += dt;
        if (m.type == EMoveType::Extrude) last_z = m.position.z();
        layer_s[std::lround(last_z * 1000)] += dt;
        if (m.type == EMoveType::Travel) { travel.s += dt; continue; }
        if (m.type != EMoveType::Extrude) { other.s += dt; continue; }
        const int e = m.extruder_id;
        const double rho = pc.filament_density.get_at(e);
#ifdef B3D_ORCA
        // Grams from the line itself (its volume per millimetre over its length): OrcaSlicer splits a move into its
        // speeding up, cruise and slowing down, each piece keeping the whole move's delta_extruder.
        const double len = i ? double((m.position - r->moves[i - 1].position).norm()) : 0.0;
        const double g = std::max(0.0, double(m.mm3_per_mm) * len) * rho / 1000.0;
#else
        const double d = pc.filament_diameter.get_at(e);
        const double g = std::max(0.0f, m.delta_extruder) * PI * d * d / 4.0 * rho / 1000.0;
#endif
        total.g += g;
        const std::string role = ExtrusionEntity::role_to_string(m.extrusion_role);
        roles[role].g += g; roles[role].s += dt;
        Bucket *to = nullptr;
        if (boost::icontains(role, "support")) to = &support;
        else if (m.extrusion_role == erSkirt || m.extrusion_role == erBrim) to = &brim;
        else if (m.extrusion_role == erWipeTower) to = &tower;
        else if (m.extrusion_role == erCustom) to = &printer;       // the printer's own start and end G-code (its purge line)
        else {
            const Vec3d o(origin.x(), origin.y(), 0);
            const Vec3d a = (i ? r->moves[i - 1].position : m.position).cast<double>() + o, b = m.position.cast<double>() + o;
            Part *part = nullptr;
            const PrintRegion *reg = nullptr;
            if (find({0.5 * (a + b), b, a}, m.position.z(), part, reg)) { part->all.g += g; part->all.s += dt; to = &part->regions[reg]; }
            else { to = &unmatched; unmatched_roles[role].g += g; unmatched_roles[role].s += dt; }
        }
        to->g += g; to->s += dt;
    }

    json out_parts = json::array();
    for (Part &pt : parts) {
        if (pt.regions.empty()) continue;
        const PrintRegion *base = nullptr;
        for (auto &[reg, b] : pt.regions) if (!base || b.g > pt.regions[base].g) base = reg;
        json regs = json::array();
        for (auto &[reg, b] : pt.regions) {
            std::string label = "main";
            if (reg != base) {
                std::vector<std::string> d;
                for (const std::string &k : reg->config().diff(base->config())) {
                    if (d.size() == 6) { d.push_back("..."); break; }
                    d.push_back(k + " " + reg->config().opt_serialize(k));
                }
                label = d.empty() ? "same settings as main" : boost::algorithm::join(d, ", ");
            }
            regs.push_back(json{{"region", label}, {"grams", r2(b.g)}, {"time_s", std::lround(b.s)}});
        }
        out_parts.push_back(json{{"object", pt.po->model_object() ? pt.po->model_object()->name : std::string()}, {"grams", r2(pt.all.g)},
                                 {"time_s", std::lround(pt.all.s)}, {"regions", regs}});
    }
    json rows = json::array();
    for (auto &[name, b] : roles) rows.push_back(json{{"role", name}, {"grams", r2(b.g)}, {"time_s", std::lround(b.s)}});
    // Layers: by their height; the slowest five, and every layer's seconds when asked.
    std::vector<std::pair<double, double>> by_layer;
    for (auto &[z, s] : layer_s) if (z > 0) by_layer.emplace_back(z / 1000.0, s);
    std::vector<std::pair<double, double>> slow = by_layer;
    std::sort(slow.begin(), slow.end(), [](auto &a, auto &b) { return a.second > b.second; });
    json slowest = json::array();
    for (size_t i = 0; i < slow.size() && i < 5; ++i) slowest.push_back(json{{"z", r2(slow[i].first)}, {"time_s", r1(slow[i].second)}});
    json lay{{"count", by_layer.size()}, {"slowest", slowest}};
    if (every_layer) {
        json all = json::array();
        for (auto &[z, s] : by_layer) all.push_back(json::array({r2(z), r1(s)}));
        lay["every"] = all;
    }
    json res{{"parts", out_parts}, {"roles", rows}, {"layers", lay},
             {"travel_s", std::lround(travel.s)}, {"other_s", std::lround(other.s)},
             {"moves_total", json{{"grams", r2(total.g)}, {"time_s", std::lround(total.s)}}}};
    if (support.g > 0) res["support"] = json{{"grams", r2(support.g)}, {"time_s", std::lround(support.s)}};
    if (brim.g > 0) res["brim_skirt"] = json{{"grams", r2(brim.g)}, {"time_s", std::lround(brim.s)}};
    if (tower.g > 0) res["prime_tower"] = json{{"grams", r2(tower.g)}, {"time_s", std::lround(tower.s)}};
    if (printer.g > 0) res["printer_start_end"] = json{{"grams", r2(printer.g)}, {"time_s", std::lround(printer.s)}};
    if (unmatched.g > 0) {
        json ur = json::object();
        for (auto &[name, b] : unmatched_roles) ur[name] = r2(b.g);
        res["unplaced"] = json{{"grams", r2(unmatched.g)}, {"time_s", std::lround(unmatched.s)}, {"roles", ur}};
    }
    return res;
}

// What the Preview's summary shows: total time, filament weight and length, cost; and its layer count. With
// by: "part" (or "layer": also every layer's seconds), the plate part by part and region by region (breakdown).
json results(const json &args)
{
    Plater &p = plater();
    PartPlate *plate = p.get_partplate_list().get_curr_plate();
    if (!plate || !plate->is_slice_result_valid()) throw DoorError("this plate is not sliced (or changed since): slice first");
    GCodeProcessorResult *r = plate->get_slice_result();
    const PrintStatistics &ps = p.get_partplate_list().get_current_fff_print().print_statistics();
    const float t = r ? r->print_statistics.modes[size_t(PrintEstimatedStatistics::ETimeMode::Normal)].time : 0.f;
    const size_t layers = p.get_preview_canvas3D() ? p.get_preview_canvas3D()->get_gcode_layers_zs().size() : 0;
    char g[32], m[32], c[32];
    std::snprintf(g, sizeof g, "%.2f", ps.total_weight);
    std::snprintf(m, sizeof m, "%.2f", ps.total_used_filament / 1000.0);
    std::snprintf(c, sizeof c, "%.2f", ps.total_cost);
    int copies = 0;
    for (ModelObject *o : plate->get_objects_on_this_plate()) copies += int(o->instances.size());
    json out{{"plate", p.get_partplate_list().get_curr_plate_index() + 1},
             {"time_s", std::lround(t)},
             {"time", short_time(get_time_dhms(t))},
             {"grams", std::stod(g)},
             {"meters", std::stod(m)},
             {"cost", std::stod(c)},
             {"layers", layers},
             {"copies", copies},
             {"printer", wxGetApp().preset_bundle->printers.get_edited_preset().name},
             {"filaments", wxGetApp().preset_bundle->filament_presets},
             {"process", wxGetApp().preset_bundle->prints.get_edited_preset().name},
             {"warnings", slice_warnings()}};
    const std::string by = args.value("by", "");
    if (!by.empty()) {
        if (by != "part" && by != "layer") throw DoorError("by is part (each part and region) or layer (that, and every layer's seconds)");
        out["by_part"] = breakdown(plate, by == "layer");
    }
    return out;
}

// The plate's own picture, as the program draws it for the 3MF and the printer screen (top-down, no bed).
void picture(const std::string &id)
{
    Plater &p = plater();
    PartPlate *plate = p.get_partplate_list().get_curr_plate();
    ThumbnailData data;
    ThumbnailsParams params = {{}, false, true, true, true, p.get_partplate_list().get_curr_plate_index()};
#ifndef B3D_ORCA
    params.background_color = Vec4f(0.0f, 0.0f, 0.0f, 0.0f);
#endif
    p.get_view3D_canvas3D()->render_thumbnail(data, plate->plate_thumbnail_width, plate->plate_thumbnail_height, params, Camera::EType::Ortho);
    if (!data.is_valid()) throw DoorError("the program drew no plate picture");
    MAIN_THREAD_EM_ASM({ B3DDoor.picture(UTF8ToString($0), $1, $2, $3 >>> 0); }, id.c_str(), data.width, data.height, data.pixels.data());
}

// ---- the sliced plate's printer file: written (export), and handed to the page in parts (file_bytes) -------------

const char *const PLATE_FILE = "/tmp/door/plate.gcode.3mf";

/** The sliced plate as the printer file, as the program writes it for a printer (a .gcode.3mf: the plate's G-code, picture, settings). */
json export_plate(const std::string &to)
{
    Plater &p = plater();
    PartPlate *plate = p.get_partplate_list().get_curr_plate();
    if (!plate || !plate->is_slice_result_valid()) throw DoorError("this plate is not sliced (or changed since): slice first");
    const int idx = p.get_partplate_list().get_curr_plate_index();
    const boost::filesystem::path path(to);
    boost::system::error_code ec;
    boost::filesystem::create_directories(path.parent_path(), ec);
    boost::filesystem::remove(path, ec);
    const SaveStrategy strategy = SaveStrategy::Silence | SaveStrategy::SkipModel | SaveStrategy::WithGcode | SaveStrategy::SkipAuxiliary;
    if (p.export_3mf(path, strategy, idx) < 0 || !boost::filesystem::exists(path)) throw DoorError("the program could not write the sliced file");
    return json{{"path", path.string()}, {"bytes", boost::filesystem::file_size(path)}, {"plate", idx + 1}};
}

std::string base64(const unsigned char *p, size_t n)
{
    static const char *const abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        const unsigned v = unsigned(p[i]) << 16 | (i + 1 < n ? unsigned(p[i + 1]) << 8 : 0u) | (i + 2 < n ? unsigned(p[i + 2]) : 0u);
        out += abc[v >> 18 & 63];
        out += abc[v >> 12 & 63];
        out += i + 1 < n ? abc[v >> 6 & 63] : '=';
        out += i + 2 < n ? abc[v & 63] : '=';
    }
    return out;
}

/** size bytes of a file from byte from (fewer at its end); length: the whole file's, -1 when it cannot be read. */
std::vector<unsigned char> read_part(const std::string &file, long long from, long long size, long long &length)
{
    std::ifstream f(file, std::ios::binary);
    if (!f) { length = -1; return {}; }
    f.seekg(0, std::ios::end);
    length = (long long) f.tellg();
    std::vector<unsigned char> part(size_t(std::max<long long>(0, std::min(size, length - from))));
    if (!part.empty()) {
        f.seekg(from);
        f.read(reinterpret_cast<char *>(part.data()), std::streamsize(part.size()));
        part.resize(size_t(f.gcount()));
    }
    return part;
}

/**
 * A part of a printer file, as the Boolean3d plate card reads it (cadterminal server/claude-connector/plates.js
 * readTabFile: { file, from, size } -> { from, bytes: base64, length }, the same answer as claude-line.js file_bytes).
 * Only a printer file the door or the page kept under /tmp/door, never another file of the program.
 */
json file_bytes(const json &args)
{
    std::string file = args.value("file", std::string());
    const long long from = std::max<long long>(0, args.value("from", 0LL));
    long long size = args.value("size", 0LL);
    size = size <= 0 ? 600000 : std::min<long long>(size, 600000);
    if (file.empty()) {
        file = PLATE_FILE;
        if (from == 0 || !boost::filesystem::exists(file)) export_plate(file); // a read of the plate starts from its slice as it is now
    } else if (!std::regex_match(file, std::regex("/tmp/door/[A-Za-z0-9_.-]+\\.gcode\\.3mf")))
        throw DoorError("Only a plate file this tab kept can be read.");
    long long length = 0;
    const std::vector<unsigned char> part = read_part(file, from, size, length);
    if (length < 0) throw DoorError("The sliced file of that plate is no longer in the slicer tab.");
    return json{{"file", file}, {"from", from}, {"bytes", base64(part.data(), part.size())}, {"length", length}};
}

std::vector<wxDialog *> open_boxes();
json boxes();
json press(const json &args);
json close_box(const json &args);

// ---- THE table: every action of the door, what it is for, its inputs, how long it may run ------------------------
// "help" reads this table and nothing else, so what a driver is told is what runs. idle: the program must not be busy
// (slicing or a job) for it; wait: seconds the page waits for the program to be idle after it (long jobs).

struct Action {
    const char *name, *about, *inputs;
    bool idle;
    int wait;
    std::function<json(const std::string &id, const json &args)> run;
};

const std::vector<Action> &actions();

json help(const json &args)
{
    const std::string one = args.value("action", "");
    json rows = json::array();
    for (const Action &a : actions()) {
        if (!one.empty() && one != a.name) continue;
        json row{{"do", a.name}, {"for", a.about}};
        if (*a.inputs) row["args"] = a.inputs;
        rows.push_back(row);
    }
    if (!one.empty() && rows.empty()) throw DoorError("the door has no \"" + one + "\"; help {} lists every action");
    #ifdef B3D_ORCA
    json out{{"program", "OrcaSlicer"}, {"actions", rows}};
#else
    json out{{"program", "Bambu Studio"}, {"actions", rows}};
#endif
    if (one.empty()) {
        json waits = json::object();
        for (const Action &a : actions()) if (a.wait) waits[a.name] = a.wait;
        out["waits"] = waits;
        out["say"] = "Every setting by key: options { query }. Objects and their parts by index from objects {}. Nothing here prints: the person presses Print.";
    }
    return out;
}

const std::vector<Action> &actions()
{
    static const std::vector<Action> table = {
        {"help", "what the door can do: every action, or { action } one", "action?", false, 0, [](auto &, auto &a) { return help(a); }},
        {"status", "what is on the plate, whether the program is busy, which tab shows", "", false, 0, [](auto &, auto &) { return status(); }},
        {"options", "the program's own settings: find by words, or one whole (label, kind, unit, range, values, default, now, where it may be set)",
         "query? (words) | key? | where? (process, filament, printer, object, modifier) | most? (12)", false, 0, [](auto &, auto &a) { return options(a); }},
        {"settings", "read or set settings: the plate's (each key to its process, filament or printer tab), one object's own, or one part's or modifier's own",
         "set? { key: value } (null on an object or modifier: back to the plate's) | get? [keys] | object? | modifier? or part? (its index or name) | tab?",
         true, 0, [](auto &, auto &a) { return settings(a); }},
        {"presets", "the printer, filament and process lists, as the person picks from", "type? (printer, filament, process) | filament? (its number)", false, 0, [](auto &, auto &a) { return presets(a); }},
        {"pick_preset", "pick a printer, filament or process preset by its name (or a unique part of it)", "type | name | filament? (its number)", false, 0, [](auto &, auto &a) { return pick_preset(a); }},
        {"objects", "the objects on the plate; with object, one whole: its box on the plate (mm), turn, scale, parts and modifiers (index, kind, box, own settings, painting), own settings, layer heights",
         "object?", false, 0, [](auto &, auto &a) {
             if (!a.contains("object")) { json rows = json::array(); for (size_t i = 0; i < plater().model().objects.size(); ++i) rows.push_back(object_row(i, true)); return rows; }
             int idx = -1; object_at(a, idx); return object_row(size_t(idx), true); }},
        {"add_part", "a model file onto the plate, as Add does (geometry only)", "url | name and base64 | path", true, 0, [](auto &, auto &a) { return add_part(a); }},
        {"add_modifier", "a shape inside an object with settings of its own (a modifier), or a negative part, support blocker or enforcer; placed on the plate's axes",
         "object | shape (box, cylinder, sphere, cone, mesh: an STL by url, name+base64 or path) | size? [x,y,z] mm, or diameter? and height? (left out: the object's box) | at? [x,y,z] its centre on the plate in mm (left out: the object's centre) | settings? { key: value } | type? (modifier, negative, support blocker, support enforcer, part) | name?",
         true, 0, [](auto &, auto &a) { return add_modifier(a); }},
        {"remove_part", "take a part or modifier out of an object", "object | modifier or part (its index or name)", true, 0, [](auto &, auto &a) { return remove_part(a); }},
#ifndef B3D_ORCA
        {"transform", "turn, scale or move one object (every copy), about its centre and the plate's axes; it stays on the bed; lay: Lay on face",
         "object | lay? [x,y,z]: the side now facing that way goes down on the plate, as Lay on face ([0,0,1]: its top; first, its own undo step) | copy? (lay: which, from 0) | rotate? [x,y,z] degrees | scale? (1.5, \"150%\", [x,y,z]) | size? [x,y,z] mm (null: follows the others) | move? [x,y] its centre on the plate", true, 0,
         [](auto &, auto &a) { return transform(a); }},
        {"cut", "cut one object as the Cut tool does: level at a height or tilted, with plug or dowel connectors, its keep / flip / place-on-cut boxes, then Perform cut",
         "object | copy? | z (mm above the bed: level) or point [x,y,z] and normal [x,y,z] (tilted) | keep? (both, upper, lower) | keep_upper? | keep_lower? | flip_upper? | flip_lower? | place_on_cut_upper? (true) | place_on_cut_lower? | to_parts? | "
         "connectors? [{ at [x,y] plate mm on the cut | type (plug, dowel) | shape (circle, square, hexagon, triangle) | style (prism, frustum) | size (2.5) | depth (3) | size_tolerance | depth_tolerance }]",
         true, 0, [](auto &, auto &a) { return cut(a); }},
        {"layers", "the Preview layer slider's marks (pause, filament change, custom G-code: list, add at a layer, remove one); or one object's layer heights as the Variable layer height tool",
         "nothing: the marks | add (pause, filament, custom, template) with layer N (1 = first) or z mm, filament? N, gcode? (a sliced plate, the Preview shown once; slice again after each mark) | remove: true with layer or z | "
         "or object with adaptive? (quality 0 fastest .. 1 finest) | smooth? | heights? [{ from, to, layer_height }] | reset?",
         true, 0, [](auto &, auto &a) { return layers(a); }},
        {"paint", "paint faces of an object as the painting tools do: supports, seam or colour with the round brush, smart fill or a rule; or faces by where they face",
         "object | kind (supports, seam, colour) | as? (enforce, block, erase; colour: filament N) | rule? (overhang with angle? 30, all, height with from and to mm) | at? [x,y,z] plate mm with radius? (0.4..8: the brush) or fill: smart (fill_angle?) | overhangs_only? degrees | clear? | copy? -- "
         "or: object | what (supports, no supports, seam, no seam, colour with filament, fuzzy skin) | where { facing? (down, up, side, [x,y,z]) | within? degrees (30) | box? { min, max } plate mm | below? | above? (mm) | all? } | clear?",
         true, 0, [](auto &, auto &a) { return paint(a); }},
        {"emboss", "an SVG's outlines or text on a face of an object, as the SVG and Text tools put them on: raised, sunk, or flush in another filament",
         "object | svg (the file's text) or text (+ font?: a font of the program, Noto Sans) | from [x,y,z] and toward [dx,dy,dz] plate mm: a ray, its first hit is the face | up? [x,y,z] where its top points | "
         "width? mm or fit? [u,v] mm (keeps proportions) | depth (mm, 1) | side (out: stands out, in: goes in) | volume? (part, negative, modifier) | filament? N | name?",
         true, 0, [](auto &, auto &a) { return emboss(a); }},
#else
        {"transform", "turn, scale or move one object (every copy), about its centre and the plate's axes; it stays on the bed",
         "object | rotate? [x,y,z] degrees | scale? (1.5, \"150%\", [x,y,z]) | size? [x,y,z] mm (null: follows the others) | move? [x,y] its centre on the plate", true, 0,
         [](auto &, auto &a) { return transform(a); }},
        {"cut", "cut one object flat at a height, as the Cut tool's plane cut; the halves become objects", "object | z (mm above the bed) | keep? (both, upper, lower) | flip_upper? (true: the upper half turned onto its cut face)",
         true, 0, [](auto &, auto &a) { return cut(a); }},
        {"layers", "one object's layer heights, as the Variable layer height tool: adaptive, bands of height, or back to the process's", "object | adaptive? (quality 0 fastest .. 1 finest) | smooth? | heights? [{ from, to, layer_height }] | reset?",
         true, 0, [](auto &, auto &a) { return layers(a); }},
        {"paint", "paint faces of an object, as the painting tools do: supports, no supports, seam, no seam, colour (a filament), fuzzy skin; clear takes it off",
         "object | what | where { facing? (down, up, side, [x,y,z]) | within? degrees (30) | box? { min, max } plate mm | below? | above? (mm) | all? } | filament? | clear?",
         true, 0, [](auto &, auto &a) { return paint(a); }},
#endif
        {"select", "select an object (or all), as a click does", "object? (index, name or \"all\")", true, 0, [](auto &, auto &a) { select(a); return status(); }},
        {"clone", "copies of an object, as Clone with that number", "object | copies", true, 120, [](auto &, auto &a) {
             select(a);
             const int n = a.value("copies", 1);
             if (n < 1 || n > 1000) throw DoorError("copies is 1 to 1000, as in the Clone box");
             plater().get_view3D_canvas3D()->get_selection().clone(n);
             return json{{"started", true}}; }},
        {"fill_bed", "fill the plate with copies of an object, as its right-click Fill bed with copies", "object", true, 300, [](auto &, auto &a) {
             select(a); plater().fill_bed_with_instances(); return json{{"started", true}}; }},
        {"arrange", "arrange the plate, as the Arrange button", "", true, 300, [](auto &, auto &) { plater().arrange(); return json{{"started", true}}; }},
        {"orient", "turn each object (or one) to its best side down, as Auto orient", "object?", true, 300, [](auto &, auto &a) {
             select(a); plater().orient(); return json{{"started", true}}; }},
        {"new_project", "an empty plate (a new project, nothing asked)", "", false, 0, [](auto &, auto &) { plater().new_project(true, true); return status(); }},
        {"open_files", "open files as the desktop's second copy hands them over: one 3MF as the project, anything else onto the plate", "paths", false, 0, [](auto &, auto &a) {
             std::vector<boost::filesystem::path> paths;
             for (const auto &s : a.value("paths", json::array())) paths.emplace_back(s.template get<std::string>());
             if (paths.empty()) throw DoorError("open_files needs paths");
             for (const auto &p : paths) if (!boost::filesystem::exists(p)) throw DoorError("there is no file " + p.string());
             wxPostEvent(&plater(), LoadFromOtherInstanceEvent(EVT_LOAD_MODEL_OTHER_INSTANCE, std::move(paths)));
             return json{{"posted", true}}; }},
        {"tab", "the tab the window shows: prepare, preview or device", "to | printer? (device: its serial)", false, 0, [](auto &, auto &a) {
             const std::string to = a.value("to", "");
             if (to != "device" && to != "prepare" && to != "preview") throw DoorError("tab is prepare, preview or device");
             // Asked before the program's start-up is done (GUI_App::post_init, which ends on its Home tab): kept, and
             // shown the moment start-up ends (b3d_door_started).
             if (!started) { wanted_tab = to; wanted_printer = a.value("printer", ""); return json{{"tab", to}, {"when_started", true}}; }
             show_tab(to, a.value("printer", ""));
             return json{{"tab", to}}; }},
        {"slice", "slice the plate, as the Slice button; answers its numbers (results)", "", true, 900, [](auto &, auto &) {
             MainFrame *f = wxGetApp().mainframe;
             if (!f || !f->m_slice_btn) throw DoorError("there is no Slice button yet");
             if (!f->m_slice_btn->IsEnabled()) {
                 // Grey after a slice with nothing changed since (as a person sees it): the Preview's numbers stand.
                 PartPlate *plate = plater().get_partplate_list().get_curr_plate();
                 if (plate && plate->is_slice_result_valid()) return json{{"already", true}};
                 // A box on screen greys the whole window (a modal box): say the box, as the person sees it.
                 if (!open_boxes().empty()) throw DoorError("a box is open: " + boxes().dump());
                 throw DoorError("the Slice button is grey (nothing on the plate, or a part off the plate)");
             }
             wxCommandEvent e(wxEVT_BUTTON, f->m_slice_btn->GetId());
             e.SetEventObject(f->m_slice_btn);
             wxPostEvent(f->m_slice_btn, e);
             return json{{"started", true}}; }},
        {"results", "the sliced plate's numbers: time, grams, metres, cost, layers, warnings; by \"part\": each object and region (its own settings or a modifier's) in grams and seconds, roles, slowest layers; by \"layer\": also every layer's seconds",
         "by? (part, layer)", false, 0, [](auto &, auto &a) { return results(a); }},
        {"picture", "the plate's picture, as the program draws it for the printer screen", "", false, 0, [](auto &id, auto &) { picture(id); return json{{"later", true}}; }},
        {"export", "the sliced plate as the printer file, into the program's files (for the page's own send step)", "path?", false, 0, [](auto &, auto &a) {
             return export_plate(a.value("path", std::string(PLATE_FILE))); }},
        {"file_bytes", "a part of the sliced plate's printer file (.gcode.3mf), as base64, for the page to draw its toolpaths; left out, file is this plate's, written fresh when a read starts at 0",
         "file? (a /tmp/door/<name>.gcode.3mf kept by export) | from? (byte, 0) | size? (bytes, at most 600000)", false, 0, [](auto &, auto &a) { return file_bytes(a); }},
        {"boxes", "the boxes (dialogs) open on screen: title, words, buttons", "", false, 0, [](auto &, auto &) { return boxes(); }},
        {"press", "press a button of an open box, as the person would", "button", false, 0, [](auto &, auto &a) { return press(a); }},
        {"close", "close an open box by its X", "title?", false, 0, [](auto &, auto &a) { return close_box(a); }},
    };
    return table;
}

json run(const std::string &id, const std::string &what, const json &args)
{
    for (const Action &a : actions())
        if (what == a.name) {
            if (a.idle && busy()) throw DoorError("the program is busy (slicing or a job); ask status until busy is false");
            return a.run(id, args);
        }
    throw DoorError("the door has no \"" + what + "\"; help {} lists every action");
}

// ---- boxes: what is open on screen, and its buttons ---------------------------------------------------------------

void collect(wxWindow *w, std::vector<wxButton *> &buttons, std::vector<std::string> &text)
{
    for (wxWindow *c : w->GetChildren()) {
        if (!c->IsShown()) continue;
        if (auto *b = dynamic_cast<wxButton *>(c)) buttons.push_back(b);
        else if (auto *s = dynamic_cast<wxStaticText *>(c)) { if (!s->GetLabel().empty()) text.push_back(utf8(s->GetLabel())); }
        collect(c, buttons, text);
    }
}

std::vector<wxDialog *> open_boxes()
{
    std::vector<wxDialog *> out;
    for (wxWindow *w : wxTopLevelWindows)
        if (auto *d = dynamic_cast<wxDialog *>(w); d && d->IsShown()) out.push_back(d);
    return out;
}

// Bambu's own buttons (Widgets/Button) are not wxButtons; they answer a click by their label.
void collect_bambu(wxWindow *w, std::vector<::Button *> &out)
{
    for (wxWindow *c : w->GetChildren()) {
        if (!c->IsShown()) continue;
        if (auto *b = dynamic_cast<::Button *>(c)) out.push_back(b);
        collect_bambu(c, out);
    }
}

json boxes()
{
    json rows = json::array();
    for (wxDialog *w : open_boxes()) {
        std::vector<wxButton *> b; std::vector<std::string> t; std::vector<::Button *> bb;
        collect(w, b, t); collect_bambu(w, bb);
        json names = json::array();
        for (auto *x : b) names.push_back(utf8(x->GetLabel()));
        for (auto *x : bb) names.push_back(utf8(x->GetLabel()));
        rows.push_back(json{{"title", utf8(w->GetTitle())}, {"says", t}, {"buttons", names}});
    }
    return rows;
}

json press(const json &args)
{
    const std::string want = args.value("button", "");
    for (wxDialog *w : open_boxes()) {
        std::vector<wxButton *> b; std::vector<std::string> t; std::vector<::Button *> bb;
        collect(w, b, t); collect_bambu(w, bb);
        for (auto *x : b)
            if (boost::iequals(utf8(wxStripMenuCodes(x->GetLabel())), want)) {
                wxCommandEvent e(wxEVT_BUTTON, x->GetId()); e.SetEventObject(x); wxPostEvent(x, e);
                return json{{"pressed", want}, {"box", utf8(w->GetTitle())}};
            }
        for (auto *x : bb)
            if (boost::iequals(utf8(wxStripMenuCodes(x->GetLabel())), want)) {
                wxCommandEvent e(wxEVT_BUTTON, x->GetId()); e.SetEventObject(x); wxPostEvent(x, e);
                return json{{"pressed", want}, {"box", utf8(w->GetTitle())}};
            }
    }
    throw DoorError("no open box has a button \"" + want + "\"; open boxes: " + boxes().dump());
}

// Closes a box by its X (a box with no button to press, like a tip): { title } picks one by its title, without it the
// newest open box. The close is posted, as the X posts it; the box's own handler decides what closing means.
json close_box(const json &args)
{
    const std::string want = args.value("title", "");
    std::vector<wxDialog *> open = open_boxes();
    for (auto it = open.rbegin(); it != open.rend(); ++it) {
        wxDialog *w = *it;
        if (!want.empty() && !boost::iequals(utf8(w->GetTitle()), want)) continue;
        wxCloseEvent e(wxEVT_CLOSE_WINDOW, w->GetId()); e.SetEventObject(w); e.SetCanVeto(true); wxPostEvent(w, e);
        return json{{"closed", utf8(w->GetTitle())}};
    }
    throw DoorError(want.empty() ? "no box is open" : "no open box is titled \"" + want + "\"; open boxes: " + boxes().dump());
}

} // namespace

// The program's start-up is done (GUI_App::post_init's last line, bambu-studio.patch): a tab asked for before is shown now.
void b3d_door_started()
{
    started = true;
    if (wanted_tab.empty()) return;
    try { show_tab(wanted_tab, wanted_printer); } catch (const std::exception &) { /* no window: nothing to show */ }
    wanted_tab.clear();
}

extern "C" {

EMSCRIPTEN_KEEPALIVE void b3d_door_call(const char *text)
{
    json m = json::parse(text, nullptr, false);
    if (m.is_discarded() || !m.contains("id")) return;
    const std::string id = m["id"].get<std::string>();
    const std::string what = m.value("do", "");
    const json args = m.contains("args") ? m["args"] : json::object();
    if (!wxTheApp) { answer(id, json{{"ok", false}, {"error", "the program is still starting"}}); return; }
    wxTheApp->CallAfter([id, what, args]() {
        try {
            json r = run(id, what, args);
            if (r.is_object() && r.value("later", false)) return; // picture answers by itself
            answer(id, json{{"ok", true}, {"result", r}});
        } catch (const std::exception &e) {
            answer(id, json{{"ok", false}, {"error", e.what()}});
        }
    });
}

// Answers at once, also under an open box: { do: "boxes" }, { do: "press", args: { button } } or { do: "close", args: { title } }. Returns a JSON
// string the page frees.
EMSCRIPTEN_KEEPALIVE char *b3d_door_now(const char *text)
{
    json m = json::parse(text, nullptr, false);
    json a;
    try {
        const std::string what = m.value("do", "");
        const json args = m.contains("args") ? m["args"] : json::object();
        if (what == "boxes") a = json{{"ok", true}, {"result", boxes()}};
        else if (what == "press") a = json{{"ok", true}, {"result", press(args)}};
        else if (what == "close") a = json{{"ok", true}, {"result", close_box(args)}};
        else a = json{{"ok", false}, {"error", "now answers boxes, press and close"}};
    } catch (const std::exception &e) {
        a = json{{"ok", false}, {"error", e.what()}};
    }
    return strdup(a.dump().c_str());
}

} // extern "C"
