# Launcher: starts the game, waits for the main loop to come alive, then
# injects the carrier DLL. See docs/launcher.md.
add_executable(mc2vr_launcher
    main.c
    inject.c
    xr_runtime.c
    vr_registry.c
)


target_compile_definitions(mc2vr_launcher PRIVATE UNICODE _UNICODE)
target_include_directories(mc2vr_launcher PRIVATE ${PROJECT_SOURCE_DIR}/src)  # common/poser_names.h

# Fully static so nothing depends on runtime DLLs inside the Wine prefix.
target_link_options(mc2vr_launcher PRIVATE -static -static-libgcc)
