#include "editor/app/component.hpp"

GType mc2vr_change_get_type(void)
{
    static gsize type = 0;
    if (g_once_init_enter(&type)) {
        static const GFlagsValue values[] = {
            {MC2VR_CHANGE_CONTENT, "MC2VR_CHANGE_CONTENT", "content"},
            {MC2VR_CHANGE_SELECTION, "MC2VR_CHANGE_SELECTION", "selection"},
            {MC2VR_CHANGE_PREVIEW, "MC2VR_CHANGE_PREVIEW", "preview"},
            {0, nullptr, nullptr},
        };
        g_once_init_leave(&type, g_flags_register_static("Mc2vrChange", values));
    }
    return GType(type);
}

G_DEFINE_INTERFACE(Mc2vrComponent, mc2vr_component, GTK_TYPE_WIDGET)

static guint message_signal, open_asset_signal;

static void mc2vr_component_default_init(Mc2vrComponentInterface *iface)
{
    message_signal = g_signal_new("message", G_TYPE_FROM_INTERFACE(iface), G_SIGNAL_RUN_LAST, 0, nullptr, nullptr,
                                  nullptr, G_TYPE_NONE, 1, G_TYPE_STRING);
    open_asset_signal = g_signal_new("open-asset", G_TYPE_FROM_INTERFACE(iface), G_SIGNAL_RUN_LAST, 0, nullptr,
                                     nullptr, nullptr, G_TYPE_NONE, 1, G_TYPE_STRING);
}

void mc2vr_component_refresh(Mc2vrComponent *self, Mc2vrChange change)
{
    g_return_if_fail(MC2VR_IS_COMPONENT(self));
    if (auto refresh = MC2VR_COMPONENT_GET_IFACE(self)->refresh)
        refresh(self, change);
}

void mc2vr_component_commit(Mc2vrComponent *self)
{
    g_return_if_fail(MC2VR_IS_COMPONENT(self));
    if (auto commit = MC2VR_COMPONENT_GET_IFACE(self)->commit)
        commit(self);
}

void mc2vr_component_message(Mc2vrComponent *self, const char *text)
{
    g_signal_emit(self, message_signal, 0, text);
}

void mc2vr_component_open_asset(Mc2vrComponent *self, const char *id)
{
    g_signal_emit(self, open_asset_signal, 0, id);
}
