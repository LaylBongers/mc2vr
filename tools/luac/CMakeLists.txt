# mc2vr_luac: the build-time Lua script compiler (luac.c; docs/mod_scripts.md).
# A Win32 tool run under Wine, like tools/hlslc; never deployed.
add_executable(mc2vr_luac luac.c)
target_link_libraries(mc2vr_luac PRIVATE mc2vr_lua51)
target_link_options(mc2vr_luac PRIVATE -static -static-libgcc)
