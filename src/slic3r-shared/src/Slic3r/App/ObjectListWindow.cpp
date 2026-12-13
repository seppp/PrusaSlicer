#include "Slic3r/App/ObjectListWindow.hpp"

#include "Slic3r/Biz/ProjectInteractor.hpp"
#include "Slic3r/Biz/ProjectSettingsInteractor.hpp"
#include "Slic3r/Biz/ToolRemap.hpp"
#include "Slic3r/Biz/I18N/I18N.hpp"

#include "Slic3r/Domain/Project.hpp"

#include "Slic3r/App/ExtruderIcon.hpp"
#include "Slic3r/App/RemapToolsDialog.hpp"
#include "Slic3r/App/Yoga/LayoutButton.hpp"
#include "Slic3r/App/Yoga/RectangleButton.hpp"
#include "Slic3r/App/Yoga/Text.hpp"

#include <fmt/format.h>

#include <map>

#include "Slic3r/App/ObjectList/BedSlicedInfo.hpp"
#include "Slic3r/App/ObjectListItem.hpp"

#include "Slic3r/App/Plater/BedThumbnailTexture.hpp"

using namespace Slic3r::Biz;

namespace Slic3r::App {

using namespace Yoga;

/**
 * @brief Row above the object list: one chip per tool in use (colour, number, part count) and a
 * "Remap tools" button. Clicking a chip opens the Remap tools dialog on that tool.
 *
 * The counts are refreshed in style_node(), which runs before every layout pass, so the strip
 * follows any change of the project (remaps, undo, added objects, filament colours) without
 * listening to each source separately. Chips are pooled, the tree itself never changes.
 */
class ToolsInUseStrip : public Item
{
public:
    static constexpr size_t max_chips = 16;

    ToolsInUseStrip(Biz::ProjectInteractor& project_interactor, ObjectListWindow& window) :
        m_project_interactor(project_interactor),
        m_window(window)
    {
        set_object_name("ToolsInUseStrip");
        set_orientation(Orientation::Horizontal);
        set_flex_wrap(YGWrapWrap);
        set_align_items(YGAlignCenter);
        set_gap(6_fpx);
        set_padding({20_fpx, 6_fpx});
        set_flex_shrink(0.f);

        Text* label = emplace_back<Text>(_u8L("Tools in use"));
        label->set_text_color(m_theme->color_imgui(Platform::Color::Text, Platform::ColorGroup::Disabled));

        for (size_t i = 0; i < max_chips; ++i) {
            Chip chip;
            chip.button = emplace_back<RectangleButton>();
            chip.button->set_content_orientation(Orientation::Horizontal);
            chip.button->set_content_align_items(YGAlignCenter);
            chip.button->set_content_gap(4_fpx);
            chip.button->set_content_padding({6_fpx, 2_fpx});
            chip.button->set_rounding(10.f);
            chip.button->set_background_color(Platform::Color::ButtonTransparent);
            chip.icon = chip.button->emplace_back<ExtruderIcon>();
            chip.icon->set_width(18_fpx);
            chip.icon->set_extruder_index_visible(true);
            chip.count = chip.button->emplace_back<Text>(std::string{});
            chip.button->set_visible(false);
            const size_t index = i;
            chip.button->callbacks().action = [this, index]()
            {
                const int tool = m_chips[index].tool;
                if (tool > 0) {
                    m_window.open_remap_tools_dialog(tool, false);
                }
            };
            m_chips.push_back(chip);
        }

        Item* spacer = emplace_back<Item>();
        spacer->set_flex_grow(1);

        m_remap_button = emplace_back<LayoutButton>(
            _u8L("Remap tools") + "\xE2\x80\xA6",
            Render::Icon::ExtruderAssignment,
            _u8L("Move everything printed by one tool to another tool")
        );
        m_remap_button->set_object_name("RemapToolsButton");
        m_remap_button->set_content_padding({10_fpx, 3_fpx});
        m_remap_button->set_background_color(Platform::Color::AccentPrimary);
        m_remap_button->set_label_color(ImColor(255, 255, 255));
        m_remap_button->callbacks().action = [this]() { m_window.open_remap_tools_dialog(std::nullopt, true); };

        set_visible(false);
    }

    /// Recomputes the chips; returns whether the strip should be shown.
    bool refresh()
    {
        std::map<int, int> usage; // tool -> parts
        const bool usable = m_window.can_remap_tools();
        if (usable) {
            for (const Biz::ToolAssignment& a : Biz::list_tool_assignments(m_project_interactor)) {
                if (a.volume_id && a.volume_type == "part" && a.effective > 0) {
                    ++usage[a.effective];
                }
            }
        }

        std::vector<Domain::ColorRGB> colors;
        if (usable) {
            colors = m_project_interactor.project_settings_interactor().get_colors(
                m_project_interactor.selected_project_id(),
                m_project_interactor.selected_config_container_id()
            );
        }

        // Signature: tool, count and colour of each chip.
        std::vector<std::tuple<int, int, float, float, float>> signature;
        for (const auto& [tool, parts] : usage) {
            const bool has_color = tool - 1 < static_cast<int>(colors.size());
            signature.emplace_back(
                tool,
                parts,
                has_color ? colors[tool - 1].r() : -1.f,
                has_color ? colors[tool - 1].g() : -1.f,
                has_color ? colors[tool - 1].b() : -1.f
            );
        }
        if (signature == m_signature) {
            return !usage.empty();
        }
        m_signature = signature;

        size_t i = 0;
        for (const auto& [tool, parts] : usage) {
            if (i >= m_chips.size()) {
                break;
            }
            Chip& chip = m_chips[i++];
            chip.tool  = tool;
            if (tool - 1 < static_cast<int>(colors.size())) {
                const Domain::ColorRGB& c = colors[tool - 1];
                chip.icon->set_extruder_color(ImColor(c.r(), c.g(), c.b(), 1.f));
            } else {
                chip.icon->set_invalid();
            }
            chip.icon->set_extruder_index(tool);
            chip.count->set_text(std::to_string(parts));
            chip.button->set_tooltip(fmt::format(
                fmt::runtime(_u8L("Tool {0} prints {1} part(s). Click to remap tool {0}.")),
                tool,
                parts
            ));
            chip.button->set_visible(true);
        }
        for (; i < m_chips.size(); ++i) {
            m_chips[i].tool = 0;
            m_chips[i].button->set_visible(false);
        }
        return !usage.empty();
    }

    void style_node() override
    {
        // Runs before each layout pass, also while hidden (Item::style_node returns early then).
        set_visible(refresh());
        Item::style_node();
    }

private:
    struct Chip
    {
        RectangleButton* button{nullptr};
        ExtruderIcon* icon{nullptr};
        Text* count{nullptr};
        int tool{0};
    };

    Biz::ProjectInteractor& m_project_interactor;
    ObjectListWindow& m_window;
    std::vector<Chip> m_chips;
    LayoutButton* m_remap_button{nullptr};
    std::vector<std::tuple<int, int, float, float, float>> m_signature;
};

ObjectListWindow::ObjectListWindow(
    Biz::ProjectInteractor& project_interactor,
    bool for_plater,
    Navigator* navigator
) :
    CollapsibleWindow(_u8L("Object list"), "ObjectListWindow"),
    m_project_interactor(project_interactor)
{
    set_transparent(true);
    content()->set_padding(0.f);
    const ObjectListItem::Mode mode =
        for_plater ? ObjectListItem::Mode::Plater : ObjectListItem::Mode::Preview;
    if (mode == ObjectListItem::Mode::Plater) {
        m_add_container_button = content()->emplace_back<Yoga::LayoutButton>(
            _u8L("Add printer group"),
            Render::Icon::ConfigContainer
        );
        m_add_container_button->set_object_name("AddPrinterGroupButton");
        m_add_container_button->set_flex_shrink(0.f);
        m_add_container_button->set_padding({20.f, 5.f});
        m_add_container_button->callbacks().action = [this]()
        {
            m_project_interactor.add_config_container();
            if (on_config_container_added != nullptr) {
                on_config_container_added();
                m_project_interactor.undo_provider().take_snapshot(Biz::UndoSnapshotType::AddConfigContainer);
            }
        };
    }

    if (mode == ObjectListItem::Mode::Plater && navigator != nullptr) {
        m_tools_strip        = content()->emplace_back<ToolsInUseStrip>(project_interactor, *this);
        m_remap_tools_dialog = emplace_back<RemapToolsDialog>(project_interactor, *navigator);
        m_remap_tools_dialog->attach_to_item(this, Position::Right, 20_fpx);
    }

    m_object_list = content()->emplace_back<ObjectListItem>(project_interactor, mode);

    if (mode == ObjectListItem::Mode::Preview) {
        m_sliced_info = content()->emplace_back<ObjectList::BedSlicedInfo>(project_interactor);
    }
}

void ObjectListWindow::update_sliced_info()
{
    m_sliced_info->update();
}

void ObjectListWindow::set_bed_instance_icons(const Plater::BedThumbnailTextures& icons)
{
    m_object_list->set_bed_instance_icons(icons);
}

void ObjectListWindow::set_gizmo_controller(Scene::IGizmoController* controller)
{
    // Not yet consumed by ObjectListItem; stored for when gizmo-triggering rows are ported.
    m_gizmo_controller = controller;
}

void ObjectListWindow::add_context_menu_listener(IShowContextMenuListener* listener)
{
    m_object_list->add_context_menu_listener(listener);
}

bool ObjectListWindow::can_remap_tools() const
{
    return m_remap_tools_dialog != nullptr
        && m_project_interactor.selected_config_container_id() != Domain::INVALID_ID
        && Biz::selected_printer_tool_count(m_project_interactor) > 1
        && !m_project_interactor.selected_project().model().objects.empty();
}

void ObjectListWindow::open_remap_tools_dialog(std::optional<int> focus_tool, bool prefer_selection)
{
    if (!can_remap_tools()) {
        return;
    }
    m_remap_tools_dialog->open_for(focus_tool, prefer_selection);
}

void ObjectListWindow::start_renaming_selected()
{
    set_collapsed(false);
    m_object_list->start_renaming_selected();
}

} // namespace Slic3r::App
