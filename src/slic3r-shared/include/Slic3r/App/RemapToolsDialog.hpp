#pragma once

#include "Slic3r/App/Yoga/Dialog.hpp"
#include "Slic3r/App/Yoga/ButtonGroup.hpp"

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace Slic3r::Biz {
class ProjectInteractor;
} // namespace Slic3r::Biz

namespace Slic3r::App {

namespace Yoga {
class Item;
class Text;
class LayoutButton;
class ToggleButton;
} // namespace Yoga

class Navigator;
class ExtruderIdButtonGroup;

/**
 * @brief Dialog that moves everything printed by one tool to another tool in the open project.
 *
 * One row per tool in use shows how many parts it prints, and a row of tool buttons in filament
 * colours picks its new tool. Several rows can change at once, so 3 -> 5 together with 5 -> 3
 * swaps the two tools. Applies Biz::remap_tools with one undo snapshot.
 */
class RemapToolsDialog : public Yoga::Dialog
{
public:
    RemapToolsDialog(Biz::ProjectInteractor& project_interactor, Navigator& navigator);

    /**
     * @brief Opens the dialog.
     * @param focus_tool Tool whose row is shown first and highlighted (1-based), if any.
     * @param prefer_selection Starts scoped to the selected objects when there is a selection.
     */
    void open_for(std::optional<int> focus_tool, bool prefer_selection);

protected:
    void close_action() override;

private:
    struct Row
    {
        int tool{0};
        int part_count{0};
        Yoga::Text* badge{nullptr};
        ExtruderIdButtonGroup* picker{nullptr};
        int target{0};
    };

    void on_about_to_show() override;

    void rebuild();
    void update_preview();
    void apply();
    std::optional<std::set<std::size_t>> scope_object_ids() const;
    std::map<int, int> mapping() const;

    Biz::ProjectInteractor& m_project_interactor;
    Navigator& m_navigator;

    std::optional<int> m_focus_tool;
    bool m_prefer_selection{false};

    std::set<std::size_t> m_selected_object_ids;

    Yoga::Text* m_subtitle{nullptr};
    Yoga::ButtonGroup m_scope_group;
    Yoga::LayoutButton* m_scope_project{nullptr};
    Yoga::LayoutButton* m_scope_selection{nullptr};
    Yoga::ToggleButton* m_features_toggle{nullptr};
    Yoga::Item* m_rows_host{nullptr};
    Yoga::Item* m_rows{nullptr};
    Yoga::Text* m_summary{nullptr};
    Yoga::LayoutButton* m_reset_button{nullptr};
    Yoga::LayoutButton* m_apply_button{nullptr};

    std::vector<Row> m_row_data;
    int m_parts_in_scope{0};
};

} // namespace Slic3r::App
