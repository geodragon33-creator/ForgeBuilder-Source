// Forge Builder engine - entry point and command line
#include "forge.h"
#include <SDL3/SDL_main.h>
#include <cstdio>

static void Help() {
    std::printf(
        "Forge Builder %s\n\n"
        "  forge run <project folder> [--frames N] [--shot file.png]\n"
        "      Run a project. Scripts reload automatically when saved.\n"
        "      --frames N   quit after N frames (for automated tests)\n"
        "      --shot F     save a screenshot to F when quitting\n"
        "  forge shot <project folder> <file.png> [--frames N]\n"
        "      Run N frames (default 30), save a screenshot, quit.\n"
        "  forge new <name> [--template app|widget]\n"
        "      Create a new project in ForgeBuilder\\projects\\<name>.\n"
        "  forge build <project folder> [--out folder]\n"
        "      Make a standalone .exe with the project's icon in ForgeBuilder\\dist.\n"
        "  forge script <file.lua> [args]\n"
        "      Run a Lua script without a window (files, processes, no drawing).\n"
        "  forge mcp\n"
        "      Start the MCP server so AI apps (Claude, etc.) can use Forge Builder.\n"
        "  forge icon <file.exe> <image.png>\n"
        "      Put an icon on an .exe file.\n"
        "  forge version\n\n"
        "Log of the last run: <project>\\.forge\\log.txt\n",
        FORGE_VERSION);
}

static const char* Opt(int argc, char** argv, const char* name, const char* def) {
    for (int i = 0; i + 1 < argc; i++) if (SDL_strcmp(argv[i], name) == 0) return argv[i + 1];
    return def;
}

int main(int argc, char** argv) {
    // No arguments: a built app runs the "app" folder next to the .exe
    if (argc < 2) {
        const char* b = SDL_GetBasePath();
        fs::path app = (b ? U8Path(b) : fs::current_path()) / "app";
        std::error_code ec;
        if (fs::exists(app / "project.lua", ec)) return RunProject(app, -1, "");
        // "<exe name>.project" next to the exe holds the path of the project to run (e.g. ForgeHub.project)
        fs::path redirect = app.parent_path() / U8Path(PathU8(U8Path(argv[0]).stem()) + ".project");
        if (fs::exists(redirect, ec)) {
            size_t n = 0;
            char* txt = (char*)SDL_LoadFile(PathU8(redirect).c_str(), &n);
            std::string rel = txt ? std::string(txt, n) : "";
            SDL_free(txt);
            while (!rel.empty() && (rel.back() == '\n' || rel.back() == '\r' || rel.back() == ' ')) rel.pop_back();
            fs::path target = U8Path(rel);
            if (target.is_relative()) target = app.parent_path() / target;
            return RunProject(target, -1, "");
        }
        Help();
#ifdef FORGE_WINDOWED
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Forge Builder",
            "No 'app' folder found next to this program.", nullptr);
#endif
        return 0;
    }
    std::string cmd = argv[1];
    std::error_code ec;

    for (int i = 0; i < argc; i++)
        if (SDL_strcmp(argv[i], "--") == 0) {
            for (int j = i + 1; j < argc; j++) G.args.push_back(argv[j]);
            argc = i;   // options after "--" belong to the project
            break;
        }
    if (cmd == "run" && argc >= 3) {
        long long frames = SDL_atoi(Opt(argc, argv, "--frames", "-1"));
        return RunProject(U8Path(argv[2]), frames, Opt(argc, argv, "--shot", ""));
    }
    if (cmd == "shot" && argc >= 4) {
        long long frames = SDL_atoi(Opt(argc, argv, "--frames", "30"));
        return RunProject(U8Path(argv[2]), frames, PathU8(fs::absolute(U8Path(argv[3]), ec)));
    }
    if (cmd == "new" && argc >= 3) return CmdNew(argv[2], Opt(argc, argv, "--template", "app"));
    if (cmd == "build" && argc >= 3) {
        const char* out = Opt(argc, argv, "--out", "");
        return CmdBuild(U8Path(argv[2]), *out ? U8Path(out) : fs::path());
    }
    if (cmd == "script" && argc >= 3) {
        std::vector<std::string> rest;
        for (int i = 3; i < argc; i++) rest.push_back(argv[i]);
        for (auto& a : G.args) rest.push_back(a);
        return RunScript(fs::absolute(U8Path(argv[2]), ec), rest);
    }
    if (cmd == "mcp") {
        const char* b = SDL_GetBasePath();
        fs::path mcp = (b ? U8Path(b) : fs::current_path()) / "lua" / "forge" / "mcp.lua";
        return RunScript(mcp, {});
    }
    if (cmd == "icon" && argc >= 4) {
        std::string err;
        if (!SetExeIcon(U8Path(argv[2]), U8Path(argv[3]), err)) { std::fprintf(stderr, "Icon failed: %s\n", err.c_str()); return 1; }
        std::printf("Icon applied to %s\n", argv[2]);
        return 0;
    }
    if (cmd == "version") { std::printf("Forge Builder %s\n", FORGE_VERSION); return 0; }

    // dragging a project folder onto forge.exe runs it
    if (fs::exists(U8Path(cmd) / "project.lua", ec)) return RunProject(U8Path(cmd), -1, "");

    Help();
    return cmd == "help" || cmd == "--help" ? 0 : 1;
}
