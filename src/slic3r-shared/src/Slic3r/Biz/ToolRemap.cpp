#include "Slic3r/Biz/ToolRemap.hpp"

#include "Slic3r/Biz/ProjectInteractor.hpp"
#include "Slic3r/Biz/Preset/PresetInteractor.hpp"
#include "Slic3r/Biz/Scene/SceneInteractor.hpp"
#include "Slic3r/Biz/IUndoProvider.hpp"
#include "Slic3r/Directories.hpp"
#include "Slic3r/Domain/ConfigPack.hpp"
#include "Slic3r/Log.hpp"

#include <boost/filesystem.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <string_view>

namespace Slic3r::Biz {

namespace {

constexpr std::string_view EXTRUDER_KEY = "extruder";

// Per-feature extruders that can be overridden on an object or a volume.
constexpr std::array<std::string_view, 6> FEATURE_EXTRUDER_KEYS{
    "perimeter_extruder",
    "infill_extruder",
    "solid_infill_extruder",
    "support_material_extruder",
    "support_material_interface_extruder",
    "wipe_tower_extruder",
};

bool has_config_container(ProjectInteractor& pi)
{
    return pi.selected_config_container_id() != Domain::INVALID_ID;
}

std::string volume_type_name(const Domain::ModelVolume& volume)
{
    switch (volume.type()) {
    case Domain::ModelVolumeType::MODEL_PART: return "part";
    case Domain::ModelVolumeType::NEGATIVE_VOLUME: return "negative";
    case Domain::ModelVolumeType::PARAMETER_MODIFIER: return "modifier";
    case Domain::ModelVolumeType::SUPPORT_BLOCKER: return "support_blocker";
    case Domain::ModelVolumeType::SUPPORT_ENFORCER: return "support_enforcer";
    default: return "other";
    }
}

int object_extruder(const Domain::ModelObject& object)
{
    const Domain::ConfigItem* item = object.object_settings.items.find(std::string{EXTRUDER_KEY});
    return item ? item->get<int>() : 0;
}

/// Explicit (enabled, > 0) override of `key` on `box`, or 0.
int explicit_override(const Domain::ConfigBox& box, std::string_view key)
{
    const std::string k{key};
    if (box.overrides.find(k) == nullptr) {
        return 0;
    }
    const std::optional<Domain::ConfigItem> item = box.overrides.get(k);
    if (!item.has_value()) {
        return 0;
    }
    const int value = item->get<int>();
    return value > 0 ? value : 0;
}

std::optional<int> mapped(const std::map<int, int>& mapping, int tool)
{
    if (tool <= 0) {
        return std::nullopt;
    }
    const auto it = mapping.find(tool);
    if (it == mapping.end() || it->second == tool) {
        return std::nullopt;
    }
    return it->second;
}

bool is_safe_request_id(std::string_view id)
{
    if (id.empty() || id.size() > 64) {
        return false;
    }
    return std::ranges::all_of(
        id,
        [](char c)
        { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_'; }
    );
}

std::map<std::string, std::string> parse_query(std::string_view query)
{
    std::map<std::string, std::string> out;
    while (!query.empty()) {
        const size_t amp = query.find('&');
        const std::string_view pair = query.substr(0, amp);
        const size_t eq = pair.find('=');
        if (eq == std::string_view::npos) {
            out[std::string{pair}] = "";
        } else {
            out[std::string{pair.substr(0, eq)}] = std::string{pair.substr(eq + 1)};
        }
        if (amp == std::string_view::npos) {
            break;
        }
        query.remove_prefix(amp + 1);
    }
    return out;
}

std::optional<int> parse_int(std::string_view s)
{
    int value = 0;
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (ec != std::errc{} || ptr != s.data() + s.size()) {
        return std::nullopt;
    }
    return value;
}

std::vector<std::string_view> split(std::string_view s, char sep)
{
    std::vector<std::string_view> out;
    while (!s.empty()) {
        const size_t pos = s.find(sep);
        const std::string_view part = s.substr(0, pos);
        if (!part.empty()) {
            out.push_back(part);
        }
        if (pos == std::string_view::npos) {
            break;
        }
        s.remove_prefix(pos + 1);
    }
    return out;
}

void write_answer(const std::string& request_id, const nlohmann::json& answer)
{
    namespace fs = boost::filesystem;
    const fs::path dir{tool_command_answer_dir()};
    boost::system::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path tmp  = dir / (request_id + ".json.tmp");
    const fs::path path = dir / (request_id + ".json");
    {
        boost::nowide::ofstream out(tmp.string());
        if (!out) {
            SPDLOG_ERROR("Cannot write tool command answer to {}", tmp.string());
            return;
        }
        out << answer.dump(2);
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        SPDLOG_ERROR("Cannot move tool command answer to {}: {}", path.string(), ec.message());
    }
}

} // namespace

std::optional<std::map<int, int>> parse_tool_mapping(std::string_view text)
{
    std::map<int, int> mapping;
    std::string normalized;
    normalized.reserve(text.size());
    for (char c : text) {
        // Pairs are separated by ',' or ';', tools within a pair by '>', ':', '->' or '=' .
        if (c == ';') {
            normalized.push_back(',');
        } else if (c == '>' || c == '=' || c == '-') {
            normalized.push_back(':');
        } else if (c != ' ' && c != '\t') {
            normalized.push_back(c);
        }
    }
    for (std::string_view pair : split(normalized, ',')) {
        // "2->5" became "2::5"
        const size_t first = pair.find(':');
        const size_t last  = pair.rfind(':');
        if (first == std::string_view::npos || last - first > 1) {
            return std::nullopt;
        }
        const auto from = parse_int(pair.substr(0, first));
        const auto to   = parse_int(pair.substr(last + 1));
        if (!from || !to || mapping.contains(*from)) {
            return std::nullopt;
        }
        mapping[*from] = *to;
    }
    if (mapping.empty()) {
        return std::nullopt;
    }
    return mapping;
}

std::string tool_command_answer_dir()
{
    return (boost::filesystem::path(Slic3r::data_dir()) / "cache" / "tool_commands").string();
}

int default_object_tool(ProjectInteractor& pi)
{
    if (!has_config_container(pi)) {
        return 0;
    }
    const Domain::ConfigPack config{pi.selected_config_container().selected_preset().config()};
    const auto* fdm = std::get_if<Domain::ConfigPackFDM>(&config);
    if (fdm == nullptr) {
        return 0;
    }
    // An object without its own extruder prints perimeters / infill / solid infill with the
    // print settings' tools; it only has a single effective tool when those agree.
    const int perimeter = fdm->print.items.opt("perimeter_extruder").get<int>();
    const int infill    = fdm->print.items.opt("infill_extruder").get<int>();
    const int solid     = fdm->print.items.opt("solid_infill_extruder").get<int>();
    return (perimeter == infill && infill == solid) ? perimeter : 0;
}

int selected_printer_tool_count(ProjectInteractor& pi)
{
    if (!has_config_container(pi)) {
        return 0;
    }
    return static_cast<int>(pi.selected_config_container().selected_preset().hw_config.tool_count);
}

std::vector<ToolAssignment> list_tool_assignments(ProjectInteractor& pi)
{
    std::vector<ToolAssignment> out;
    const int default_tool = default_object_tool(pi);
    const Domain::Project& project = pi.selected_project();

    for (const Domain::ModelObject* object : project.model().objects) {
        const int obj_ext = object_extruder(*object);
        const int obj_eff = obj_ext > 0 ? obj_ext : default_tool;
        out.push_back(ToolAssignment{
            .object_id   = object->id().id,
            .volume_id   = std::nullopt,
            .object_name = object->name,
            .volume_name = {},
            .volume_type = "object",
            .extruder    = obj_ext,
            .effective   = obj_eff,
        });
        for (const Domain::ModelVolume* volume : object->volumes) {
            const int vol_ext = explicit_override(volume->volume_settings, EXTRUDER_KEY);
            out.push_back(ToolAssignment{
                .object_id   = object->id().id,
                .volume_id   = volume->id().id,
                .object_name = object->name,
                .volume_name = volume->name,
                .volume_type = volume_type_name(*volume),
                .extruder    = vol_ext,
                .effective   = vol_ext > 0 ? vol_ext : obj_eff,
            });
        }
    }
    return out;
}

ToolRemapResult remap_tools(ProjectInteractor& pi, const ToolRemapOptions& options)
{
    ToolRemapResult result;

    const int tool_count = selected_printer_tool_count(pi);
    for (const auto& [from, to] : options.mapping) {
        if (from < 1 || to < 1 || (tool_count > 0 && (from > tool_count || to > tool_count))) {
            result.errors.push_back(
                "Invalid tool mapping " + std::to_string(from) + " -> " + std::to_string(to)
                + " (printer has " + std::to_string(tool_count) + " tools)"
            );
        }
    }
    if (!result.errors.empty() || options.mapping.empty()) {
        return result;
    }

    const int default_tool = default_object_tool(pi);
    Domain::Project& project = pi.selected_project();

    // Remember one item of each kind that changed, to notify the listeners with.
    const Domain::ConfigItem* changed_object_item  = nullptr;
    const Domain::ConfigItem* changed_volume_item  = nullptr;
    std::vector<const Domain::ConfigItem*> changed_feature_items;

    for (Domain::ModelObject* object : project.model().objects) {
        if (options.object_ids.has_value() && !options.object_ids->contains(object->id().id)) {
            continue;
        }

        // 1. The object's own tool. Objects inheriting the print's tool get it set explicitly,
        //    and objects moved onto the print's tool go back to inherit, so swapping there and back
        //    restores the original state.
        int object_effective = 0;
        if (Domain::ConfigItem* item = object->object_settings.items.find(std::string{EXTRUDER_KEY})) {
            const int current = item->get<int>();
            object_effective  = current > 0 ? current : default_tool;
            if (const std::optional<int> to = mapped(options.mapping, object_effective)) {
                item->set(*to == default_tool ? 0 : *to);
                object_effective    = *to;
                changed_object_item = item;
                ++result.objects_changed;
            }
        }

        // 2. Per-feature tool overrides on the object.
        if (options.include_feature_extruders) {
            for (std::string_view key : FEATURE_EXTRUDER_KEYS) {
                if (const std::optional<int> to =
                        mapped(options.mapping, explicit_override(object->object_settings, key)))
                {
                    object->object_settings.overrides.set(std::string{key}, *to);
                    changed_feature_items.push_back(object->object_settings.overrides.find(std::string{key}));
                    ++result.feature_overrides_changed;
                }
            }
        }

        // 3. Volumes with their own tool. Inheriting volumes follow the object.
        for (Domain::ModelVolume* volume : object->volumes) {
            Domain::ConfigBox& settings = volume->volume_settings;
            if (const std::optional<int> to =
                    mapped(options.mapping, explicit_override(settings, EXTRUDER_KEY)))
            {
                const std::string key{EXTRUDER_KEY};
                if (*to == object_effective && object_effective > 0) {
                    // Same tool as its object: inherit again instead of repeating it.
                    settings.overrides.find(key)->set(0);
                    settings.overrides.disable(key);
                } else {
                    settings.overrides.set(key, *to);
                }
                changed_volume_item = settings.overrides.find(key);
                ++result.volumes_changed;
            }
            if (options.include_feature_extruders) {
                for (std::string_view key : FEATURE_EXTRUDER_KEYS) {
                    if (const std::optional<int> to =
                            mapped(options.mapping, explicit_override(settings, key)))
                    {
                        settings.overrides.set(std::string{key}, *to);
                        changed_feature_items.push_back(settings.overrides.find(std::string{key}));
                        ++result.feature_overrides_changed;
                    }
                }
            }
        }
    }

    if (!result.changed()) {
        return result;
    }

    // Same order as a sidebar edit (ObjectSettingsObservableList::set_value followed by
    // PresetInteractor::set_item_value): snapshot of the new state, then the notifications that
    // recolor the scene, refresh the sidebar, invalidate the backup and restart background slicing.
    if (options.take_undo_snapshot) {
        pi.scene_interactor().undo_provider().take_snapshot(UndoSnapshotType::SetPartSettingsValue);
    }

    std::vector<const Domain::ConfigItem*> notify;
    if (changed_object_item) notify.push_back(changed_object_item);
    if (changed_volume_item) notify.push_back(changed_volume_item);
    for (const Domain::ConfigItem* item : changed_feature_items) {
        if (item && std::ranges::none_of(notify, [&](const auto* n) { return n->def().name == item->def().name; })) {
            notify.push_back(item);
        }
    }
    pi.preset_interactor().notify_object_settings_changed(notify);

    SPDLOG_INFO(
        "Tool remap: {} objects, {} volumes, {} feature overrides changed",
        result.objects_changed,
        result.volumes_changed,
        result.feature_overrides_changed
    );
    return result;
}

std::string set_element_tool(
    ProjectInteractor& pi,
    std::size_t object_id,
    std::optional<std::size_t> volume_id,
    int tool,
    bool take_undo_snapshot
)
{
    const int tool_count = selected_printer_tool_count(pi);
    if (tool < 0 || (tool_count > 0 && tool > tool_count)) {
        return "Invalid tool " + std::to_string(tool) + " (printer has " + std::to_string(tool_count) + " tools)";
    }
    Domain::Project& project = pi.selected_project();
    Domain::ModelObject* object = project.find_object_by_id(object_id);
    if (object == nullptr) {
        return "Object " + std::to_string(object_id) + " not found";
    }

    const Domain::ConfigItem* changed = nullptr;
    const std::string key{EXTRUDER_KEY};
    if (volume_id.has_value()) {
        Domain::ModelVolume* volume = project.find_volume_by_id(object_id, *volume_id);
        if (volume == nullptr) {
            return "Volume " + std::to_string(*volume_id) + " not found";
        }
        Domain::ConfigOverrides& overrides = volume->volume_settings.overrides;
        if (overrides.find(key) == nullptr) {
            return "Volume has no extruder setting";
        }
        if (tool > 0) {
            overrides.set(key, tool);
        } else {
            overrides.find(key)->set(0);
            overrides.disable(key);
        }
        changed = overrides.find(key);
    } else {
        Domain::ConfigItem* item = object->object_settings.items.find(key);
        if (item == nullptr) {
            return "Object has no extruder setting";
        }
        item->set(tool);
        changed = item;
    }

    if (take_undo_snapshot) {
        pi.scene_interactor().undo_provider().take_snapshot(UndoSnapshotType::SetPartSettingsValue);
    }
    pi.preset_interactor().notify_object_settings_changed({changed});
    return {};
}

nlohmann::json to_json(const ToolAssignment& a)
{
    nlohmann::json j;
    j["object_id"]   = a.object_id;
    j["object_name"] = a.object_name;
    if (a.volume_id.has_value()) {
        j["volume_id"]   = *a.volume_id;
        j["volume_name"] = a.volume_name;
    }
    j["type"]      = a.volume_type;
    j["extruder"]  = a.extruder;
    j["effective"] = a.effective;
    return j;
}

void handle_tool_command_url(ProjectInteractor& pi, const std::string& url)
{
    constexpr std::string_view prefix = "prusaslicer://tools/";
    std::string_view rest{url};
    if (!rest.starts_with(prefix)) {
        return;
    }
    rest.remove_prefix(prefix.size());
    const size_t q = rest.find('?');
    const std::string_view command = rest.substr(0, q);
    const auto params = parse_query(q == std::string_view::npos ? std::string_view{} : rest.substr(q + 1));

    const auto id_it = params.find("id");
    if (id_it == params.end() || !is_safe_request_id(id_it->second)) {
        SPDLOG_ERROR("Tool command without a valid id ignored");
        return;
    }
    const std::string& request_id = id_it->second;

    nlohmann::json answer;
    answer["id"]      = request_id;
    answer["command"] = std::string{command};
    answer["ok"]      = false;

    if (pi.selected_project_id() == Domain::INVALID_ID) {
        answer["error"] = "No project is open";
        write_answer(request_id, answer);
        return;
    }

    auto add_state = [&]()
    {
        answer["project"]      = pi.get_project_name(pi.selected_project_id());
        answer["tool_count"]   = selected_printer_tool_count(pi);
        answer["default_tool"] = default_object_tool(pi);
        nlohmann::json parts   = nlohmann::json::array();
        for (const ToolAssignment& a : list_tool_assignments(pi)) {
            parts.push_back(to_json(a));
        }
        answer["parts"] = std::move(parts);
    };

    if (command == "list") {
        add_state();
        answer["ok"] = true;
    } else if (command == "remap") {
        ToolRemapOptions options;
        const auto map_it = params.find("map");
        bool parse_ok = false;
        if (map_it != params.end()) {
            if (auto mapping = parse_tool_mapping(map_it->second)) {
                options.mapping = std::move(*mapping);
                parse_ok        = true;
            }
        }
        if (const auto it = params.find("objects"); parse_ok && it != params.end() && !it->second.empty()) {
            std::set<std::size_t> ids;
            for (std::string_view s : split(it->second, ',')) {
                const auto v = parse_int(s);
                if (!v || *v < 0) {
                    parse_ok = false;
                    break;
                }
                ids.insert(static_cast<std::size_t>(*v));
            }
            options.object_ids = std::move(ids);
        }
        if (const auto it = params.find("features"); it != params.end()) {
            options.include_feature_extruders = it->second != "0";
        }

        if (!parse_ok || options.mapping.empty()) {
            answer["error"] = "Expected map=FROM:TO[,FROM:TO...] with 1-based tool numbers";
        } else {
            const ToolRemapResult r = remap_tools(pi, options);
            if (!r.errors.empty()) {
                answer["error"] = r.errors.front();
            } else {
                answer["ok"]                        = true;
                answer["objects_changed"]           = r.objects_changed;
                answer["volumes_changed"]           = r.volumes_changed;
                answer["feature_overrides_changed"] = r.feature_overrides_changed;
            }
            add_state();
        }
    } else {
        answer["error"] = "Unknown tool command";
    }

    write_answer(request_id, answer);
}

} // namespace Slic3r::Biz
