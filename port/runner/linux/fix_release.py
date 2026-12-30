"""Apply shared Linux compatibility edits to a disposable runner tree."""

import os
import re
import sys

path = sys.argv[1]
imgui = sys.argv[2].replace("\\", "/")
src = sys.argv[3]
text = open(path, encoding="utf-8", newline="").read()
changed = 0

# 0. Release zips up to v0.4.29 carry the build machine's absolute Windows
#    ImGui path in the hooked CMakeLists (v0.4.30 on use LB_IMGUI_DIR, passed
#    below). Re-root every such path at this machine's IMGUI checkout.
#    Without this CMake fails at generate time on a missing imgui_tables.cpp.
imgui_esc = imgui.replace(" ", "\\ ")
# Match the DIRECTORY prefix only, so a suffix such as
# /backends/imgui_impl_sdlrenderer2.cpp survives the rewrite.
pat = r'(?:[A-Za-z]:)?[\\/](?:[^\\/"\s]*[\\/])*imgui(?=[\\/"\s]|$)'
text, n = re.subn(pat, imgui_esc, text)
changed += n

# 1. The Windows build compiles the application icon from lb_app.rc with
#    windres. Linux CMake has no RC language and no windres; drop both.
if "LANGUAGES C CXX RC" in text:
    text = text.replace("LANGUAGES C CXX RC", "LANGUAGES C CXX")
    changed += 1
new, n = re.subn(r'^\s*"?src/lb_app\.rc"?,?\s*\n', '', text, flags=re.M)
if n:
    text, changed = new, changed + n

# 2. Upstream discovers SDL2 through its CMake config. Debian/Ubuntu ship a
#    pkg-config file but no config in some releases; make an imported target
#    from pkg-config so the same CMakeLists works on both.
anchor = "find_package(SDL2 CONFIG QUIET)"
if anchor in text and "LB_LINUX_SDL2_FALLBACK" not in text:
    text = text.replace(anchor, anchor + """
# LB_LINUX_SDL2_FALLBACK: the hooks and the frontend need SDL2::SDL2 even when
# the distro only provides sdl2.pc (not sdl2-config.cmake).
if(NOT TARGET SDL2::SDL2)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LB_SDL2 REQUIRED sdl2)
    add_library(SDL2::SDL2 INTERFACE IMPORTED)
    set_target_properties(SDL2::SDL2 PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${LB_SDL2_INCLUDE_DIRS}"
        INTERFACE_LINK_DIRECTORIES "${LB_SDL2_LIBRARY_DIRS}"
        INTERFACE_LINK_LIBRARIES "${LB_SDL2_LIBRARIES}")
endif()""")
    changed += 1

# 3. std::thread needs -pthread on older glibc; crc32() needs zlib on Linux
#    (the Windows build links -l:libz.a inside a WIN32 guard).
if "find_package(Threads REQUIRED)" not in text and "add_executable(nds_runner" in text:
    text = text.replace("add_executable(nds_runner",
                        "find_package(Threads REQUIRED)\nadd_executable(nds_runner", 1)
    text = text.replace("target_link_libraries(nds_runner PRIVATE nds_banks",
                        "target_link_libraries(nds_runner PRIVATE Threads::Threads z nds_banks", 1)
    changed += 1

open(path, "w", encoding="utf-8", newline="").write(text)


def patch(rel, old, new):
    """Exact replacement in a runner source; 0 when already fixed/absent."""
    p = os.path.join(src, rel)
    if not os.path.isfile(p):
        return 0
    with open(p, encoding="utf-8", newline="") as fh:
        s = fh.read()
    if old not in s:
        return 0
    with open(p, "w", encoding="utf-8", newline="") as fh:
        fh.write(s.replace(old, new, 1))
    return 1


# The Windows-only branches are guarded, but a few of the guards were written
# with MSVC/GCC's transitive includes and relaxed conversions in mind. Clang on
# Linux is stricter, so make the non-Windows paths self-contained.
patch("lb_https.cpp", "#include <cstdlib>\n#include <string>\n",
      "#include <cstdlib>\n#include <memory>\n#include <mutex>\n#include <string>\n"
      "#include <vector>\n#include \"lb_wss.h\"   /* LB_LINUX_FIX: non-Windows stubs */\n")

patch("lb_leveledit.cpp",
      "struct JVal {\n"
      "    enum Kind { kNull, kBool, kNum, kStr, kArr, kObj } kind = kNull;\n"
      "    bool b = false;\n    double n = 0;\n    std::string s;\n"
      "    std::vector<JVal> a;\n    std::vector<std::pair<std::string, JVal>> o;\n"
      "    const JVal* get(const char* k) const {\n"
      "        for (const auto& kv : o)\n"
      "            if (kv.first == k) return &kv.second;\n"
      "        return nullptr;\n    }\n",
      "struct JVal;\nstruct JValEntry;   /* LB_LINUX_FIX: pair<...,JVal> needs JVal complete */\n"
      "struct JVal {\n"
      "    enum Kind { kNull, kBool, kNum, kStr, kArr, kObj } kind = kNull;\n"
      "    bool b = false;\n    double n = 0;\n    std::string s;\n"
      "    std::vector<JVal> a;\n    std::vector<JValEntry> o;\n"
      "    const JVal* get(const char* k) const;\n")
patch("lb_leveledit.cpp", "};\nstruct JParse {",
      "};\nstruct JValEntry { std::string first; JVal second; };\n"
      "inline const JVal* JVal::get(const char* k) const {\n"
      "    for (const auto& kv : o)\n"
      "        if (kv.first == k) return &kv.second;\n"
      "    return nullptr;\n}\nstruct JParse {")

patch("io.cpp", "        cpu == 1 ? nds_wifi_debug_if() : 0u,\n"
                "        cpu == 1 ? nds_wifi_debug_ie() : 0u,\n",
      "        cpu == 1 ? nds_wifi_debug_if() : (uint16_t)0,   /* LB_LINUX_FIX */\n"
      "        cpu == 1 ? nds_wifi_debug_ie() : (uint16_t)0,\n")

# Aggregate-assigning the 8 MB dispatch cache gives Clang an 8 MB stack
# temporary, which is the entire Linux stack. Zero it in place instead.
patch("runtime_arm.cpp", "    g_dispatch_cache = {};\n",
      "    std::memset(&g_dispatch_cache, 0, sizeof g_dispatch_cache);  /* LB_LINUX_FIX */\n")

# lb_filedlg.cpp's non-Windows branch forgot this one picker stub.
patch("lb_filedlg.cpp", 'extern "C" void lb_open_session_log(void) {}\n',
      'extern "C" int lb_pick_art_file(char* buf, int cap, int saving, int kind) {\n'
      '    (void)buf; (void)cap; (void)saving; (void)kind;\n'
      '    return 0;   /* LB_LINUX_FIX: no native picker off Windows */\n}\n'
      'extern "C" void lb_open_session_log(void) {}\n')

print("  %d CMake fix(es) applied" % changed)
