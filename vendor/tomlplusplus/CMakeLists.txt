# toml++ v3.4.0, header-only (README.mc2vr): the asset library's TOML reader.
add_library(mc2vr_tomlplusplus INTERFACE)
target_include_directories(mc2vr_tomlplusplus SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
# <charconv> floats (GCC >= 11 has them; toml++ assumes it doesn't): locale-independent, correctly
# rounded parsing and shortest round-trip printing, as the Python reference's tomllib / repr.
target_compile_definitions(mc2vr_tomlplusplus INTERFACE TOML_FLOAT_CHARCONV=1 TOML_EXCEPTIONS=1)
