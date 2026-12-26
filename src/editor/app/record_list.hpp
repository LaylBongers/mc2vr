// Mc2vrRecordList (docs/editor.md "Widgets"): a component (Mc2vrComponent) listing the layer's
// records (new HIER nodes), selecting one (Document::select_record) and editing its offset /
// rotation in spin buttons. A change of a spin button previews (Document::preview_record: the
// view only); the value is committed (Document::set_record: one layer edit, one undo step) when
// the pointer is released, focus leaves, the selection changes, the list is hidden, the editor
// asks (Mc2vrComponent commit: before a save, undo, close), or 400 ms after the last change
// (wheel, keys).
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_RECORD_LIST (mc2vr_record_list_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrRecordList, mc2vr_record_list, MC2VR, RECORD_LIST, GtkWidget)

GtkWidget *mc2vr_record_list_new(mc2vr::editor::Document *doc);

G_END_DECLS
