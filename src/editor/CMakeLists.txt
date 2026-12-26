# The GTK4 asset editor (docs/editor.md). Added by src/assets' standalone project.
#   model/   the app model: browser roots, documents (layers, properties with provenance, records,
#            the view), change notifications, the editor registry. GTK-free, always built.
#   render/  the viewport's OpenGL 3.3 core renderer (libepoxy, no GTK).
#   app/     the GTK4 front end: GObject widget classes (asset browser, editors, components)
#            composed by the window.
# GTK4 and libepoxy are system dependencies (pkg-config), never vendored: without them the editor
# (and the renderer) are skipped and everything else still builds. win64: a MinGW GTK4 from the
# system / MSYS2 (docs/editor.md "Build").

add_library(mc2vr_editor_model STATIC model/project.cpp model/browser.cpp model/camera.cpp model/pick.cpp
            model/gizmo.cpp)
target_include_directories(mc2vr_editor_model PUBLIC ${MC2VR_ASSETS_ROOT}/src)
target_link_libraries(mc2vr_editor_model PUBLIC mc2vr_assets)
target_compile_options(mc2vr_editor_model PRIVATE -Wall -Wextra)

find_package(PkgConfig QUIET)
if(PKG_CONFIG_FOUND)
    pkg_check_modules(MC2VR_GTK4 QUIET IMPORTED_TARGET gtk4>=4.10)
    pkg_check_modules(MC2VR_EPOXY QUIET IMPORTED_TARGET epoxy)
endif()

if(NOT MC2VR_EPOXY_FOUND)
    message(STATUS "mc2vr_editor: skipped (needs GTK4 >= 4.10 and libepoxy via pkg-config: libepoxy not found; docs/editor.md)")
    return()
endif()

add_library(mc2vr_editor_render STATIC render/renderer.cpp)
target_link_libraries(mc2vr_editor_render PUBLIC mc2vr_editor_model PkgConfig::MC2VR_EPOXY)
target_compile_options(mc2vr_editor_render PRIVATE -Wall -Wextra)

if(NOT MC2VR_GTK4_FOUND)
    message(STATUS "mc2vr_editor: skipped (needs GTK4 >= 4.10 and libepoxy via pkg-config: GTK4 not found; docs/editor.md)")
    return()
endif()

add_executable(mc2vr_editor app/main.cpp app/window.cpp app/asset_browser.cpp app/browser_item.cpp app/asset_editor.cpp
               app/editors.cpp app/new_asset_dialog.cpp app/component.cpp app/viewport.cpp app/properties_panel.cpp
               app/property_item.cpp app/record_list.cpp app/host_picker.cpp)
target_link_libraries(mc2vr_editor PRIVATE mc2vr_editor_render PkgConfig::MC2VR_GTK4)
target_compile_definitions(mc2vr_editor PRIVATE MC2VR_REPO_DIR="${MC2VR_ASSETS_ROOT}")
target_compile_options(mc2vr_editor PRIVATE -Wall -Wextra)
if(WIN32)
    set_target_properties(mc2vr_editor PROPERTIES WIN32_EXECUTABLE ON)
endif()
message(STATUS "mc2vr_editor: GTK4 ${MC2VR_GTK4_VERSION}, libepoxy ${MC2VR_EPOXY_VERSION}")
