#include "Slic3r/App/RemapToolsDialog.hpp"

#include "Slic3r/App/AppServices.hpp"
#include "Slic3r/App/Yoga/RectangleButton.hpp"
#include "Slic3r/App/ExtruderIcon.hpp"
#include "Slic3r/App/IDialogManager.hpp"
#include "Slic3r/App/Navigator.hpp"
#include "Slic3r/App/Yoga/LayoutButton.hpp"
#include "Slic3r/App/Yoga/Namespace.hpp"
#include "Slic3r/App/Yoga/Separator.hpp"
#include "Slic3r/App/Yoga/Text.hpp"
#include "Slic3r/App/Yoga/ToggleButton.hpp"

#include "Slic3r/Biz/I18N/I18N.hpp"
#include "Slic3r/Biz/ProjectInteractor.hpp"
#include "Slic3r/Biz/ProjectSettingsInteractor.hpp"
#include "Slic3r/Biz/Scene/SceneInteractor.hpp"
#include "Slic3r/Biz/Scene/Selection.hpp"
#include "Slic3r/Biz/ToolRemap.hpp"

#include "Slic3r/Domain/Project.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <string>

namespace Slic3r::App {

using namespace Yoga;
using Biz::_u8L;
using Platform::Color;

namespace {

const Paddings footer_button_padding{15_fpx, 5_fpx};

std::string count_label(int parts, int others)
{
    std::string text;
    if (parts > 0) {
        text = parts == 1 ? _u8L("1 part")
                          : fmt::format(fmt::runtime(_u8L("{} parts")), parts);
    }
    if (others > 0) {
        if (!text.empty()) {
            text += ", ";
        }
        text += others == 1 ? _u8L("1 modifier")
                            : fmt::format(fmt::runtime(_u8L("{} modifiers")), others);
    }
    return text;
}

} // namespace

/**
 * @brief Row of always visible tool buttons (colour circle with the tool number); the picked
 * one gets an accent background. Exactly one is always picked.
 */
class RemapToolPicker : public Item
{
public:
    RemapToolPicker(int tool_count, const std::vector<Domain::ColorRGB>& colors)
    {
        set_object_name("RemapToolPicker");
        set_orientation(Orientation::Horizontal);
        set_align_items(YGAlignCenter);
        set_gap(4_fpx);
        m_group.set_always_checked(true);

        for (int tool = 1; tool <= tool_count; ++tool) {
            RectangleButton* button = emplace_back<RectangleButton>(
                fmt::format(fmt::runtime(_u8L("Tool {}")), tool)
            );
            button->set_checkable(true);
            button->set_content_padding({3_fpx, 3_fpx});
            button->set_rounding(14.f);
            button->set_background_color(Color::ButtonTransparent);
            button->set_background_color_checked(Color::AccentPrimary);

            ExtruderIcon* icon = button->emplace_back<ExtruderIcon>();
            icon->set_width(22_fpx);
            if (tool - 1 < static_cast<int>(colors.size())) {
                const Domain::ColorRGB& c = colors[tool - 1];
                icon->set_extruder_color(ImColor(c.r(), c.g(), c.b(), 1.f));
            } else {
                icon->set_invalid();
            }
            icon->set_extruder_index(tool);
            icon->set_extruder_index_visible(true);

            m_group.insert_button(button);
            m_buttons.push_back(button);
        }

        m_group.callbacks().action = [this](AbstractButton* button)
        {
            const auto it = std::ranges::find(m_buttons, button);
            if (it != m_buttons.end() && on_pick) {
                on_pick(static_cast<int>(it - m_buttons.begin()) + 1);
            }
        };
    }

    void set_selected(int tool)
    {
        if (tool >= 1 && tool <= static_cast<int>(m_buttons.size())) {
            m_buttons[tool - 1]->set_checked(true);
        }
    }

    std::function<void(int tool)> on_pick{nullptr};

private:
    ButtonGroup m_group;
    std::vector<RectangleButton*> m_buttons;
};

RemapToolsDialog::RemapToolsDialog(Biz::ProjectInteractor& project_interactor, Navigator& navigator) :
    Dialog({_u8L("Remap tools")}, "RemapToolsDialog"),
    m_project_interactor(project_interactor),
    m_navigator(navigator)
{
    set_movable(true);

    content()->set_min_width(560_fpx);
    content()->set_padding(0.f);
    content()->set_orientation(Orientation::Vertical);

    Item* body = content()->emplace_back<Item>();
    body->set_orientation(Orientation::Vertical);
    body->set_padding(20_fpx);
    body->set_gap(12_fpx);

    m_subtitle = body->emplace_back<Text>(std::string{});
    m_subtitle->set_text_color(m_theme->color_imgui(Color::Text, Platform::ColorGroup::Disabled));

    // Scope: whole project or the selected objects.
    Item* scope_row = body->emplace_back<Item>();
    scope_row->set_orientation(Orientation::Horizontal);
    scope_row->set_align_items(YGAlignCenter);
    scope_row->set_gap(8_fpx);
    Text* scope_label = scope_row->emplace_back<Text>(_u8L("Apply to"));
    scope_label->set_min_width(80_fpx);
    m_scope_project   = scope_row->emplace_back<LayoutButton>(_u8L("Whole project"));
    m_scope_selection = scope_row->emplace_back<LayoutButton>(_u8L("Selection"));
    for (LayoutButton* button : {m_scope_project, m_scope_selection}) {
        button->set_checkable(true);
        button->set_content_padding({12_fpx, 4_fpx});
        button->set_background_color(Color::ButtonTransparent);
        button->set_background_color_checked(Color::AccentPrimary);
    }
    m_scope_group.set_buttons({m_scope_project, m_scope_selection});
    m_scope_group.set_always_checked(true);
    m_scope_group.callbacks().action = [this](AbstractButton*) { rebuild(); };

    m_features_toggle = body->emplace_back<ToggleButton>(
        _u8L("Also remap per-feature tools (perimeters, infill, supports)"),
        _u8L("Tools set for single features on objects and parts follow the same mapping.")
    );
    m_features_toggle->set_direction(YGDirectionLTR);
    m_features_toggle->set_checked(true);

    body->emplace_back<Separator>(Orientation::Horizontal);

    Item* header = body->emplace_back<Item>();
    header->set_orientation(Orientation::Horizontal);
    header->set_gap(8_fpx);
    Text* from_header = header->emplace_back<Text>(_u8L("Tool in use"));
    from_header->set_min_width(190_fpx);
    from_header->set_text_color(m_theme->color_imgui(Color::Text, Platform::ColorGroup::Disabled));
    Text* to_header = header->emplace_back<Text>(_u8L("Prints with"));
    to_header->set_text_color(m_theme->color_imgui(Color::Text, Platform::ColorGroup::Disabled));

    m_rows_host = body->emplace_back<Item>();
    m_rows_host->set_orientation(Orientation::Vertical);

    body->emplace_back<Separator>(Orientation::Horizontal);

    m_summary = body->emplace_back<Text>(std::string{});
    m_summary->set_wrap_mode(Text::WrapMode::Wrap);

    Text* note = body->emplace_back<Text>(
        _u8L("Painted multi-material areas are not changed. Ctrl+Z undoes the whole remap.")
    );
    note->set_wrap_mode(Text::WrapMode::Wrap);
    note->set_text_color(m_theme->color_imgui(Color::Text, Platform::ColorGroup::Disabled));

    // Footer
    content()->emplace_back<Separator>(Orientation::Horizontal);
    Item* footer = content()->emplace_back<Item>();
    footer->set_orientation(Orientation::Horizontal);
    footer->set_gap(10_fpx);
    footer->set_padding({16_fpx, 12_fpx});
    footer->set_flex_shrink(0);

    m_reset_button = footer->emplace_back<LayoutButton>(_u8L("Reset"));
    m_reset_button->set_content_padding(footer_button_padding);
    m_reset_button->set_background_color(Color::ButtonTransparent);
    m_reset_button->callbacks().action = [this]()
    {
        for (Row& row : m_row_data) {
            row.target = row.tool;
            row.picker->set_selected(row.tool);
        }
        update_preview();
    };

    Item* spacer = footer->emplace_back<Item>();
    spacer->set_flex_grow(1);

    LayoutButton* cancel_button = footer->emplace_back<LayoutButton>(_u8L("Cancel"));
    cancel_button->set_content_padding(footer_button_padding);
    cancel_button->set_background_color(Color::ButtonTransparent);
    cancel_button->callbacks().action = [this]() { close_action(); };

    m_apply_button = footer->emplace_back<LayoutButton>(_u8L("Remap"));
    m_apply_button->set_content_padding(footer_button_padding);
    m_apply_button->set_background_color(Color::AccentPrimary);
    m_apply_button->set_label_color(ImColor(255, 255, 255));
    m_apply_button->callbacks().action = [this]() { apply(); };
}

void RemapToolsDialog::open_for(std::optional<int> focus_tool, bool prefer_selection)
{
    m_focus_tool       = focus_tool;
    m_prefer_selection = prefer_selection;
    if (opened()) {
        // Already open: just refresh for the new focus / scope.
        on_about_to_show();
        return;
    }
    m_navigator.set_opened_dialog(this);
}

void RemapToolsDialog::close_action()
{
    m_navigator.set_opened_dialog(nullptr);
}

void RemapToolsDialog::on_about_to_show()
{
    m_selected_object_ids.clear();
    const Biz::Scene::ObjectSelection& selection =
        m_project_interactor.scene_interactor().object_selection();
    for (const Domain::ElementRef& element : selection.elements) {
        m_selected_object_ids.insert(element.object_id);
    }

    const bool has_selection = !m_selected_object_ids.empty();
    m_scope_selection->set_enabled(has_selection);
    m_scope_selection->set_label(
        has_selection
            ? (m_selected_object_ids.size() == 1
                   ? _u8L("Selection (1 object)")
                   : fmt::format(fmt::runtime(_u8L("Selection ({} objects)")), m_selected_object_ids.size()))
            : _u8L("Selection")
    );
    if (has_selection && m_prefer_selection) {
        m_scope_selection->set_checked(true);
    } else {
        m_scope_project->set_checked(true);
    }

    rebuild();
}

std::optional<std::set<std::size_t>> RemapToolsDialog::scope_object_ids() const
{
    if (m_scope_selection->checked() && !m_selected_object_ids.empty()) {
        return m_selected_object_ids;
    }
    return std::nullopt;
}

void RemapToolsDialog::rebuild()
{
    const int tool_count = Biz::selected_printer_tool_count(m_project_interactor);
    const std::optional<std::set<std::size_t>> scope = scope_object_ids();

    // Parts (and modifiers) per effective tool, in scope.
    std::map<int, std::pair<int, int>> usage;
    m_parts_in_scope = 0;
    for (const Biz::ToolAssignment& a : Biz::list_tool_assignments(m_project_interactor)) {
        if (!a.volume_id || (scope && !scope->contains(a.object_id))) {
            continue;
        }
        const bool is_part = a.volume_type == "part";
        if (is_part) {
            ++m_parts_in_scope;
        }
        // Modifiers only count when they set a tool themselves.
        if (a.effective <= 0 || (!is_part && a.extruder <= 0)) {
            continue;
        }
        auto& [parts, others] = usage[a.effective];
        (is_part ? parts : others) += 1;
    }

    m_subtitle->set_text(fmt::format(
        fmt::runtime(_u8L("The printer has {} tools. Pick the tool that should print each row.")),
        tool_count
    ));

    const std::vector<Domain::ColorRGB> colors =
        m_project_interactor.project_settings_interactor().get_colors(
            m_project_interactor.selected_project_id(),
            m_project_interactor.selected_config_container_id()
        );

    if (m_rows != nullptr) {
        m_rows_host->remove_later(m_rows);
    }
    m_rows = m_rows_host->emplace_back<Item>();
    m_rows->set_orientation(Orientation::Vertical);
    m_rows->set_gap(10_fpx);

    std::vector<int> tools;
    for (const auto& [tool, counts] : usage) {
        tools.push_back(tool);
    }
    if (m_focus_tool) {
        auto it = std::ranges::find(tools, *m_focus_tool);
        if (it != tools.end()) {
            std::rotate(tools.begin(), it, it + 1);
        }
    }

    m_row_data.clear();
    m_row_data.reserve(tools.size());

    if (tools.empty()) {
        Text* empty = m_rows->emplace_back<Text>(_u8L("No part in this scope prints with a tool."));
        empty->set_text_color(m_theme->color_imgui(Color::Text, Platform::ColorGroup::Disabled));
    }

    for (int tool : tools) {
        const auto [parts, others] = usage[tool];
        const size_t index         = m_row_data.size();
        Row& row                   = m_row_data.emplace_back();
        row.tool                   = tool;
        row.part_count             = parts;
        row.target                 = tool;

        Item* line = m_rows->emplace_back<Item>();
        line->set_orientation(Orientation::Horizontal);
        line->set_align_items(YGAlignCenter);
        line->set_gap(8_fpx);

        Item* from = line->emplace_back<Item>();
        from->set_orientation(Orientation::Horizontal);
        from->set_align_items(YGAlignCenter);
        from->set_gap(8_fpx);
        from->set_min_width(190_fpx);

        ExtruderIcon* icon = from->emplace_back<ExtruderIcon>();
        icon->set_width(22_fpx);
        if (tool - 1 < static_cast<int>(colors.size())) {
            const Domain::ColorRGB& c = colors[tool - 1];
            icon->set_extruder_color(ImColor(c.r(), c.g(), c.b(), 1.f));
        } else {
            icon->set_invalid();
        }
        icon->set_extruder_index(tool);
        icon->set_extruder_index_visible(true);

        Item* labels = from->emplace_back<Item>();
        labels->set_orientation(Orientation::Vertical);
        Text* name = labels->emplace_back<Text>(fmt::format(fmt::runtime(_u8L("Tool {}")), tool));
        name->set_font_type(Render::ImguiFontType::Bold);
        if (m_focus_tool && *m_focus_tool == tool) {
            name->set_text_color(m_theme->color_imgui(Color::AccentPrimary));
        }
        Text* count = labels->emplace_back<Text>(count_label(parts, others));
        count->set_text_color(m_theme->color_imgui(Color::Text, Platform::ColorGroup::Disabled));

        row.picker = line->emplace_back<RemapToolPicker>(std::max(tool_count, tool), colors);
        row.picker->set_selected(tool);
        row.picker->on_pick = [this, index](int picked)
        {
            m_row_data[index].target = picked;
            update_preview();
        };

        row.badge = line->emplace_back<Text>(std::string{});
        row.badge->set_min_width(60_fpx);
        row.badge->set_text_color(m_theme->color_imgui(Color::AccentPrimary));

        if (tool > tool_count && tool_count > 0) {
            count->set_text(count->text() + "  " + _u8L("(not on this printer)"));
            count->set_text_color(m_theme->color_imgui(Color::Error));
        }
    }

    update_preview();
}

std::map<int, int> RemapToolsDialog::mapping() const
{
    std::map<int, int> out;
    for (const Row& row : m_row_data) {
        if (row.target != row.tool && row.target > 0) {
            out[row.tool] = row.target;
        }
    }
    return out;
}

void RemapToolsDialog::update_preview()
{
    const std::map<int, int> map = mapping();

    int changed_parts = 0;
    std::vector<std::string> moves;
    for (Row& row : m_row_data) {
        if (row.target == row.tool) {
            row.badge->set_text(std::string{});
            continue;
        }
        changed_parts += row.part_count;
        const auto back = map.find(row.target);
        const bool swap = back != map.end() && back->second == row.tool;
        row.badge->set_text(swap ? _u8L("swap") : _u8L("moves"));
        moves.push_back(fmt::format("T{} > T{}", row.tool, row.target));
    }

    if (map.empty()) {
        m_summary->set_text(_u8L("Pick a new tool on any row. Rows can trade tools, e.g. 3 > 5 and 5 > 3 swaps them."));
    } else {
        std::string joined;
        for (const std::string& m : moves) {
            joined += (joined.empty() ? "" : ",  ") + m;
        }
        m_summary->set_text(fmt::format(
            fmt::runtime(_u8L("{} of {} parts change:  {}")),
            changed_parts,
            m_parts_in_scope,
            joined
        ));
    }

    // Stays enabled (a disabled accent button is hard to read); styled neutral until there is
    // something to apply, and apply() does nothing then.
    if (map.empty()) {
        m_apply_button->set_background_color(Color::Button);
        m_apply_button->set_label_color(m_theme->color_imgui(Color::Text));
        m_apply_button->set_tooltip(_u8L("Pick a new tool on a row first."));
    } else {
        m_apply_button->set_background_color(Color::AccentPrimary);
        m_apply_button->set_label_color(ImColor(255, 255, 255));
        m_apply_button->set_tooltip(std::string{});
    }
    m_apply_button->set_label(
        changed_parts == 1 ? _u8L("Remap 1 part")
        : changed_parts > 1 ? fmt::format(fmt::runtime(_u8L("Remap {} parts")), changed_parts)
                            : _u8L("Remap")
    );
}

void RemapToolsDialog::apply()
{
    const std::map<int, int> map = mapping();
    if (map.empty()) {
        return;
    }

    Biz::ToolRemapOptions options;
    options.mapping                   = map;
    options.object_ids                = scope_object_ids();
    options.include_feature_extruders = m_features_toggle->checked();

    const Biz::ToolRemapResult result = Biz::remap_tools(m_project_interactor, options);
    if (!result.errors.empty()) {
        AppServices::instance().dialog_manager().show_warning_dialog(
            result.errors.front(),
            _u8L("Remap tools")
        );
        return;
    }
    close_action();
}

} // namespace Slic3r::App
