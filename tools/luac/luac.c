/* mc2vr_luac: the build-time Lua script compiler (docs/mod_scripts.md).
 *
 *   mc2vr_luac <source.lua> <out.luac> <chunk name>
 *
 * Compiles with the vendored Lua 5.1.5 configured like Mercenaries 2's
 * scripts (float lua_Number; this is an i686 build, so int and size_t are 4
 * bytes) and names the chunk as the game does: the bare module name (stock
 * luac would write "@<file>"). Debug info is kept, as in the stock chunks.
 * A Win32 tool, run under Wine; never deployed. */
#include <stdio.h>
#include <stdlib.h>

#include "lauxlib.h"
#include "lua.h"

static int writer(lua_State *L, const void *p, size_t n, void *ud)
{
    (void)L;
    return fwrite(p, 1, n, (FILE *)ud) != n;
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: mc2vr_luac <source.lua> <out.luac> <chunk name>\n");
        return 2;
    }
    FILE *in = fopen(argv[1], "rb");
    if (in == NULL) {
        fprintf(stderr, "mc2vr_luac: can't open %s\n", argv[1]);
        return 1;
    }
    fseek(in, 0, SEEK_END);
    const long size = ftell(in);
    fseek(in, 0, SEEK_SET);
    char *src = malloc(size > 0 ? (size_t)size : 1);
    if (src == NULL || fread(src, 1, (size_t)size, in) != (size_t)size) {
        fprintf(stderr, "mc2vr_luac: can't read %s\n", argv[1]);
        return 1;
    }
    fclose(in);

    lua_State *L = luaL_newstate();
    if (luaL_loadbuffer(L, src, (size_t)size, argv[3]) != 0) {
        /* The message names the chunk and line: "<chunk name>:<line>: ..." */
        fprintf(stderr, "%s: %s\n", argv[1], lua_tostring(L, -1));
        return 1;
    }
    FILE *out = fopen(argv[2], "wb");
    if (out == NULL) {
        fprintf(stderr, "mc2vr_luac: can't write %s\n", argv[2]);
        return 1;
    }
    const int failed = lua_dump(L, writer, out) != 0;
    if (fclose(out) != 0 || failed) {
        fprintf(stderr, "mc2vr_luac: write failed: %s\n", argv[2]);
        remove(argv[2]);
        return 1;
    }
    lua_close(L);
    free(src);
    return 0;
}
