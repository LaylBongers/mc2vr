// Mc2vrComponent (docs/editor.md "Widgets"): the GInterface every editor component implements (a
// GtkWidget over one Document: viewport, properties panel, record list, host picker). The editor
// registers its components (mc2vr_asset_editor_add_component) and its default refresh hands each
// the change, coalesced: a component skips what doesn't concern it (the properties panel ignores
// a selection or a transform preview).
//   vfuncs  refresh (Mc2vrChange: what changed since the last refresh, flags), commit (optional:
//           finish an edit in progress into the document, e.g. a previewed value; the editor
//           calls it before saving, undo / redo and closing)
//   signals "message" (string: a status text, e.g. a refused edit), "open-asset" (string: a
//           document id to open in a tab, e.g. a referenced asset); both relayed by the editor
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

// What changed in a document since a component last refreshed.
typedef enum {
    MC2VR_CHANGE_CONTENT = 1 << 0,     // the layer or what it resolves from (an edit here or in another
                                       // tab, undo, save, revert, the preview host): the resolved view
    MC2VR_CHANGE_SELECTION = 1 << 1,   // the selected record (no rebuild)
    MC2VR_CHANGE_PREVIEW = 1 << 2,     // a transform preview moved a record in the view (the layer unchanged)
} Mc2vrChange;
#define MC2VR_CHANGE_ALL (Mc2vrChange(MC2VR_CHANGE_CONTENT | MC2VR_CHANGE_SELECTION | MC2VR_CHANGE_PREVIEW))

GType mc2vr_change_get_type(void);
#define MC2VR_TYPE_CHANGE (mc2vr_change_get_type())

#define MC2VR_TYPE_COMPONENT (mc2vr_component_get_type())
G_DECLARE_INTERFACE(Mc2vrComponent, mc2vr_component, MC2VR, COMPONENT, GtkWidget)

struct _Mc2vrComponentInterface {
    GTypeInterface parent_iface;
    void (*refresh)(Mc2vrComponent *self, Mc2vrChange change);
    void (*commit)(Mc2vrComponent *self);
};

void mc2vr_component_refresh(Mc2vrComponent *self, Mc2vrChange change);
void mc2vr_component_commit(Mc2vrComponent *self);
// Emits "message".
void mc2vr_component_message(Mc2vrComponent *self, const char *text);
// Emits "open-asset".
void mc2vr_component_open_asset(Mc2vrComponent *self, const char *id);

G_END_DECLS
