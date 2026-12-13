#pragma once

#include "Slic3r/App/Yoga/CollapsibleWindow.hpp"
#include <functional>
#include <optional>
#include <vector>

namespace Slic3r::Biz {
class ProjectInteractor;
} // namespace Slic3r::Biz

namespace Slic3r::App::Scene {
class IGizmoController;
} // namespace Slic3r::App::Scene

namespace Slic3r::App::Plater {
struct BedThumbnailTexture;
using BedThumbnailTextures = std::vector<BedThumbnailTexture>;
} // namespace Slic3r::App::Plater

namespace Slic3r::App {

namespace Yoga {
class LayoutButton;
} // namespace Yoga

namespace ObjectList {
class BedSlicedInfo;
} // namespace ObjectList

class ObjectListItem;
class IShowContextMenuListener;
class Navigator;
class RemapToolsDialog;
class ToolsInUseStrip;

class ObjectListWindow : public Yoga::CollapsibleWindow
{
public:
    /**
     * @param navigator When given (Plater), the window shows the "Tools in use" strip and owns the
     * Remap tools dialog.
     */
    explicit ObjectListWindow(
        Biz::ProjectInteractor& project_interactor,
        bool for_plater,
        Navigator* navigator = nullptr
    );
    void update_sliced_info();

    void set_bed_instance_icons(const Plater::BedThumbnailTextures& icons);
    void set_gizmo_controller(Scene::IGizmoController* controller);

    /**
     * @brief Adds a listener showing the context menus requested by right-clicks on the object
     * list rows.
     */
    void add_context_menu_listener(IShowContextMenuListener* listener);

    /**
     * @brief Shows the name editor on the row of the single selected object or volume. The window
     * and the collapsed parents of the row are expanded, so the editor is visible.
     */
    void start_renaming_selected();

    /**
     * @brief Opens the Remap tools dialog next to the object list (Plater only).
     * @param focus_tool Tool row to show first and highlight (1-based).
     * @param prefer_selection Start with the scope set to the selected objects, if any.
     */
    void open_remap_tools_dialog(std::optional<int> focus_tool = std::nullopt, bool prefer_selection = true);

    /**
     * @brief True when the Remap tools dialog can be used (Plater, multi-tool printer, objects).
     */
    bool can_remap_tools() const;

    /**
     * @brief The Remap tools dialog (Plater only, else nullptr). It has to be registered in the
     * render module's DialogNavigation before it is opened.
     */
    RemapToolsDialog* remap_tools_dialog() const { return m_remap_tools_dialog; }

    std::function<void()> on_config_container_added{nullptr};

private:
    Yoga::LayoutButton* m_add_container_button{nullptr};
    ObjectListItem* m_object_list{nullptr};
    ToolsInUseStrip* m_tools_strip{nullptr};
    RemapToolsDialog* m_remap_tools_dialog{nullptr};

    // Preview only.
    ObjectList::BedSlicedInfo* m_sliced_info{nullptr};

    Biz::ProjectInteractor& m_project_interactor;

    // Not yet consumed by ObjectListItem; stored for when gizmo-triggering rows are ported.
    Scene::IGizmoController* m_gizmo_controller{nullptr};
};

} // namespace Slic3r::App
