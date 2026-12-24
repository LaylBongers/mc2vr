# Lua 5.1.5, float numbers (README.mc2vr): the compiler core for tools/luac.
# The parser, code generator and dump only (no standard libraries, no VM entry).
add_library(mc2vr_lua51 STATIC
    src/lapi.c src/lauxlib.c src/lcode.c src/ldebug.c src/ldo.c src/ldump.c
    src/lfunc.c src/lgc.c src/llex.c src/lmem.c src/lobject.c src/lopcodes.c
    src/lparser.c src/lstate.c src/lstring.c src/ltable.c src/ltm.c src/lundump.c
    src/lvm.c src/lzio.c)
target_include_directories(mc2vr_lua51 PUBLIC src)
target_compile_options(mc2vr_lua51 PRIVATE -w)
