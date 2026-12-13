#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace Slic3r::Domain {
class Project;
}

namespace Slic3r::Biz {

class ProjectInteractor;

/**
 * @brief Tool (extruder) assignment of one object or one volume of the project.
 *
 * Tool numbers are 1-based. `extruder` is the value stored on the element (0 = inherit),
 * `effective` is the tool that actually prints it after inheritance is resolved
 * (0 when it cannot be resolved to a single tool).
 */
struct ToolAssignment
{
    std::size_t object_id{0};
    std::optional<std::size_t> volume_id; ///< empty for the object row itself
    std::string object_name;
    std::string volume_name;
    std::string volume_type; ///< "object", "part", "negative", "modifier", "support_blocker", ...
    int extruder{0};
    int effective{0};
};

struct ToolRemapOptions
{
    /// Old tool -> new tool, both 1-based. Applied simultaneously, so {2:5, 5:2} swaps tools.
    std::map<int, int> mapping;
    /// When set, only these objects (by object id) are touched.
    std::optional<std::set<std::size_t>> object_ids;
    /// Also remap object / volume overrides of perimeter_extruder, infill_extruder,
    /// solid_infill_extruder and wipe_tower / support extruders when they are set explicitly.
    bool include_feature_extruders{true};
    /// Take an undo snapshot when something changed (disable when the caller takes its own).
    bool take_undo_snapshot{true};
};

struct ToolRemapResult
{
    int objects_changed{0};
    int volumes_changed{0};
    int feature_overrides_changed{0};
    std::vector<std::string> errors;

    bool changed() const { return objects_changed + volumes_changed + feature_overrides_changed > 0; }
};

/**
 * @brief Tool that prints objects which do not set their own extruder (print setting
 * perimeter_extruder of the selected config container), or 0 when it is not an FDM project.
 */
int default_object_tool(ProjectInteractor& project_interactor);

/**
 * @brief Number of tools of the printer of the selected config container (0 if unknown).
 */
int selected_printer_tool_count(ProjectInteractor& project_interactor);

/**
 * @brief Lists tool assignment of all objects and their volumes in the selected project.
 */
std::vector<ToolAssignment> list_tool_assignments(ProjectInteractor& project_interactor);

/**
 * @brief Reassigns tools in the selected project, live.
 *
 * Objects whose effective tool is in the mapping get the new tool set on the object, volumes with
 * an explicit tool in the mapping get the new tool. Volumes that inherit follow their object.
 * Multi-material painting is not touched.
 *
 * The scene, sidebar and slicing are notified the same way as when the tool is changed in the
 * sidebar, and one undo snapshot is taken, so Ctrl+Z reverts the whole remap.
 */
ToolRemapResult remap_tools(ProjectInteractor& project_interactor, const ToolRemapOptions& options);

/**
 * @brief Parses a mapping such as "2>5", "2:5, 5:2" or "2->5; 3->1" (1-based tools).
 * @return empty on a syntax error or when a source tool is listed twice.
 */
std::optional<std::map<int, int>> parse_tool_mapping(std::string_view text);

/**
 * @brief Sets the tool of one object (volume_id empty) or one volume, live.
 * @param tool 1-based tool, or 0 to inherit (object: from print settings, volume: from object).
 * @return error message, empty on success.
 */
std::string set_element_tool(
    ProjectInteractor& project_interactor,
    std::size_t object_id,
    std::optional<std::size_t> volume_id,
    int tool,
    bool take_undo_snapshot = true
);

/**
 * @brief Handles a "prusaslicer://tools/..." request forwarded from another app instance.
 *
 * Supported:
 *  - prusaslicer://tools/list?id=REQ
 *  - prusaslicer://tools/remap?id=REQ&map=2:5,5:2[&objects=12,15][&features=0]
 *
 * The answer is written as JSON to `<data_dir>/cache/tool_commands/REQ.json` (REQ is limited to
 * [A-Za-z0-9_-], at most 64 characters), so an outside tool (e.g. an MCP server) can read it.
 */
void handle_tool_command_url(ProjectInteractor& project_interactor, const std::string& url);

/**
 * @brief Directory where answers to tool command URLs are written.
 */
std::string tool_command_answer_dir();

nlohmann::json to_json(const ToolAssignment& assignment);

} // namespace Slic3r::Biz
