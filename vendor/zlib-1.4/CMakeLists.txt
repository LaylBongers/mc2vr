# zlib 1.4, deflate / inflate / crc32 core (README.mc2vr): the asset library's wad streams.
add_library(mc2vr_zlib STATIC
    adler32.c crc32.c deflate.c inflate.c inftrees.c inffast.c trees.c zutil.c)
target_include_directories(mc2vr_zlib SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(mc2vr_zlib PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_options(mc2vr_zlib PRIVATE -w)
