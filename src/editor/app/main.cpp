// mc2vr_editor: the GTK4 asset editor (docs/editor.md).
//   mc2vr_editor [--assets <dir>] [--game-data <GAME_DIR>/data] [--glb-dir <dir>]
//                [--open <file>]... [--host <file>] [--time <s>] [--seat <vehicle>[#<seat>]]
//                [--screenshot <out.png>]
// Each --open opens a tab (the last one shown); --screenshot writes the shown tab's viewport frame
// and <out.png>.window.png, then quits.
// Defaults: the repo's assets/, the game data from $MC2VR_GAME_DATA else launch.conf's GAME_DIR,
// the glb dir build/assets. The repo is found from the executable's location (a directory above
// it holding assets/package.toml), else the source tree it was built from, else the working
// directory.
#include <gtk/gtk.h>

#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <memory>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include "editor/app/window.hpp"

using namespace mc2vr::editor;

namespace {

struct Startup {
    ProjectPaths paths;
    EditorOptions opt;
    std::unique_ptr<Project> project;
};

// The running executable's directory (empty if unknown).
fs::path executable_dir()
{
#ifdef _WIN32
    wchar_t buf[32768];
    DWORD n = GetModuleFileNameW(nullptr, buf, DWORD(std::size(buf)));
    if (n == 0 || n >= std::size(buf))
        return {};
    return fs::path(std::wstring(buf, n)).parent_path();
#else
    std::error_code ec;
    fs::path exe = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::path() : exe.parent_path();
#endif
}

bool is_repo(const fs::path &dir)
{
    std::error_code ec;
    return !dir.empty() && fs::is_regular_file(dir / "assets" / "package.toml", ec);
}

// The repo (or an install laid out like it): above the executable, else the source tree.
fs::path find_repo()
{
    fs::path dir = executable_dir();
    for (int up = 0; up < 5 && !dir.empty(); up++, dir = dir.parent_path()) {
        if (is_repo(dir))
            return dir;
        if (dir == dir.parent_path())
            break;
    }
    if (is_repo(MC2VR_REPO_DIR))
        return MC2VR_REPO_DIR;
    return fs::current_path();
}

int usage()
{
    std::fprintf(stderr,
                 "usage: mc2vr_editor [--assets <dir>] [--game-data <GAME_DIR>/data] [--glb-dir <dir>]\n"
                 "                    [--open <file>]... [--host <file>] [--time <s>] [--seat <vehicle>[#<seat>]]\n"
                 "                    [--screenshot <out.png>]\n");
    return 2;
}

}  // namespace

int main(int argc, char **argv)
{
    Startup s;
    fs::path repo = find_repo();
    std::optional<fs::path> assets, game_data, glb;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (i + 1 >= argc)
            return usage();
        std::string v = argv[++i];
        if (a == "--assets")
            assets = v;
        else if (a == "--game-data")
            game_data = v;
        else if (a == "--glb-dir")
            glb = v;
        else if (a == "--open")
            s.opt.open_files.push_back(v);
        else if (a == "--host")
            s.opt.host = v;
        else if (a == "--time")
            s.opt.time = std::atof(v.c_str());
        else if (a == "--seat") {
            std::size_t hash = v.rfind('#');
            s.opt.seat = v.substr(0, hash);
            if (hash != std::string::npos)
                s.opt.seat_index = std::size_t(std::atoi(v.c_str() + hash + 1));
        } else if (a == "--screenshot")
            s.opt.screenshot = v;
        else
            return usage();
    }
    s.paths.assets = assets ? *assets : repo / "assets";
    if (game_data) {
        s.paths.game_data = game_data;
    } else if (const char *env = std::getenv("MC2VR_GAME_DATA"); env && *env) {
        s.paths.game_data = fs::path(env);
    } else if (auto dir = game_dir_from_launch_conf(repo / "launch.conf")) {
        if (fs::is_directory(*dir / "data"))
            s.paths.game_data = *dir / "data";
    }
    if (glb)
        s.paths.glb_dir = glb;
    else if (fs::is_directory(repo / "build/assets"))
        s.paths.glb_dir = repo / "build/assets";
    // the recovered names (docs/reverse_engineering/asset_names.md "Name table")
    for (const char *t : {"names.txt", "material_names.csv"})
        s.paths.name_tables.push_back(repo / "docs/reverse_engineering/data" / t);
    try {
        s.project = std::make_unique<Project>(s.paths);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "mc2vr_editor: %s\n", e.what());
        return 1;
    }
    std::fprintf(stderr, "mc2vr_editor: assets %s, game data %s\n", s.paths.assets.string().c_str(),
                 s.paths.game_data ? s.paths.game_data->string().c_str() : "(none: stock-based views off)");

    GtkApplication *app = gtk_application_new("org.mc2vr.AssetEditor", G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app, "activate", G_CALLBACK(+[](GtkApplication *app, gpointer d) {
        auto *s = static_cast<Startup *>(d);
        gtk_window_present(GTK_WINDOW(mc2vr_editor_window_new(app, s->project.get(), s->opt)));
    }), &s);
    char *args[] = {argv[0], nullptr};
    int status = g_application_run(G_APPLICATION(app), 1, args);
    g_object_unref(app);
    return status;
}
