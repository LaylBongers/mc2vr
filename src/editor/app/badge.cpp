#include "editor/app/badge.hpp"

#include "editor/app/gobject_util.hpp"
#include "editor/model/outline.hpp"

using namespace mc2vr::editor;

const char *mc2vr_origin_class(Origin o)
{
    switch (o) {
    case Origin::Stock: return "origin-stock";
    case Origin::Parent: return "origin-parent";
    case Origin::Fragment: return "origin-fragment";
    case Origin::ThisLayer: return "origin-this";
    }
    return "origin-stock";
}

GtkWidget *mc2vr_badge_new(void)
{
    GtkWidget *b = mc2vr::editor::gobj::label("");
    gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
    return b;
}

void mc2vr_badge_set(GtkWidget *badge, Origin origin, const std::string &source)
{
    const char *classes[] = {mc2vr_origin_class(origin), nullptr};
    gtk_widget_set_css_classes(badge, classes);
    gtk_label_set_text(GTK_LABEL(badge), badge_text(origin, source).c_str());
    gtk_widget_set_tooltip_text(badge, badge_tooltip(origin, source).c_str());
}
