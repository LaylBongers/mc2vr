// Mc2vrEditorWindow (docs/editor.md): the editor's main window, a GtkApplicationWindow subclass.
// Composes an Mc2vrAssetBrowser (left) and a notebook of Mc2vrAssetEditor tabs (right), one per
// open document, the editor type picked by the registry (editors.hpp), and forwards the Project's
// notifications to the affected tabs. All state and logic live in the Project / Browser.
//   actions  win.save, win.undo, win.redo (the shown tab: activate its editor.save / .undo /
//            .redo), win.save-all, win.close-tab (asks about unsaved edits), win.new-asset (the
//            New asset dialog in the browser's folder, as the browser's "new-asset" signal from
//            its context menu; the file opens in a tab); accels Ctrl+S, Ctrl+Z, Ctrl+Shift+Z /
//            Ctrl+Y, Ctrl+Shift+S, Ctrl+W, Ctrl+N
#pragma once

#include <gtk/gtk.h>

#include <string>
#include <vector>

#include "editor/model/project.hpp"

namespace mc2vr::editor {

struct EditorOptions {
    std::vector<std::string> open_files;   // layers to open at start ("rigs/player_gear.toml"); the last is shown
    std::string host;                      // the preview host of the fragments opened at start
    std::optional<double> time;            // the time the animations opened at start show (s)
    std::string seat;                      // the vehicle the animations opened at start are seated in
    std::optional<std::size_t> seat_index; // its seat (default: the driver's)
    std::string screenshot;                // write the shown tab's viewport frame (and the window) as PNG, then quit
};

}  // namespace mc2vr::editor

G_BEGIN_DECLS

#define MC2VR_TYPE_EDITOR_WINDOW (mc2vr_editor_window_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrEditorWindow, mc2vr_editor_window, MC2VR, EDITOR_WINDOW, GtkApplicationWindow)

// The window over `project` (owned by the caller, outliving the window); not yet presented.
GtkWidget *mc2vr_editor_window_new(GtkApplication *app, mc2vr::editor::Project *project,
                                   const mc2vr::editor::EditorOptions &opt);

G_END_DECLS
