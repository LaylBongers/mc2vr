# The poser server (docs/poser_server.md): a 64-bit process that runs
# EgoPoser on the CPU and serves body poses to the carrier over shared
# memory. Built only by the 64-bit configure (build/win64).

# The core, shared by the server and its test (tools/test/test_poser.cpp).
add_library(mc2vr_poser_core STATIC
    body.cpp
    cpu.cpp
    features.cpp
    filter.cpp
    files.cpp
    net.cpp
)
target_include_directories(mc2vr_poser_core PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_compile_features(mc2vr_poser_core PUBLIC cxx_std_23)
target_compile_options(mc2vr_poser_core PUBLIC -O3 -Wall -Wextra)
# Only the forward pass uses AVX2 + FMA: everything else (the CPU check
# included) runs on any x86-64, so a CPU without them gets a logged refusal.
set_source_files_properties(net.cpp PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma")

add_executable(mc2vr_poser main.cpp)
target_link_libraries(mc2vr_poser PRIVATE mc2vr_poser_core)
target_compile_definitions(mc2vr_poser PRIVATE UNICODE _UNICODE)
# Static runtimes: nothing to find in the Wine prefix.
target_link_options(mc2vr_poser PRIVATE -static -static-libgcc -static-libstdc++ -municode)
