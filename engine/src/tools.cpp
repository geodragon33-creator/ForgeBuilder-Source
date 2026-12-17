// Forge Builder engine - command tools: new project, build to .exe, exe icon
#include "forge.h"
#include <fstream>
#include <sstream>
#include <cstdio>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

fs::path ForgeRoot() {
    const char* b = SDL_GetBasePath();             // folder of forge.exe (ForgeBuilder\bin\)
    fs::path exeDir = b ? U8Path(b) : fs::current_path();
    std::error_code ec;
    fs::path root = exeDir.parent_path();
    if (exeDir.filename().empty()) root = exeDir.parent_path().parent_path(); // trailing slash
    if (fs::exists(root / "templates", ec)) return root;
    return exeDir;
}

static std::string ReadAll(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss; ss << f.rdbuf();
    return ss.str();
}
static void WriteAll(const fs::path& p, const std::string& s) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << s;
}
static void ReplaceAll(std::string& s, const std::string& from, const std::string& to) {
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) { s.replace(pos, from.size(), to); pos += to.size(); }
}

// copy a folder, skipping hidden folders (.forge, .git) and "dist"
static bool CopyTree(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    fs::create_directories(to, ec);
    for (auto& e : fs::directory_iterator(from, ec)) {
        auto name = PathU8(e.path().filename());
        if (!name.empty() && name[0] == '.') continue;
        if (name == "dist") continue;
        if (e.is_directory()) { if (!CopyTree(e.path(), to / e.path().filename())) return false; }
        else {
            fs::copy_file(e.path(), to / e.path().filename(), fs::copy_options::overwrite_existing, ec);
            if (ec) { std::fprintf(stderr, "Copy failed: %s (%s)\n", name.c_str(), ec.message().c_str()); return false; }
        }
    }
    return true;
}

// ---------------------------------------------------------------- forge new
int CmdNew(const std::string& name, const std::string& templ) {
    fs::path root = ForgeRoot();
    fs::path src = root / "templates" / U8Path(templ);
    std::error_code ec;
    if (!fs::exists(src / "project.lua", ec)) {
        std::fprintf(stderr, "Template '%s' not found in %s\n", templ.c_str(), PathU8(root / "templates").c_str());
        return 1;
    }
    fs::path dest = U8Path(name);
    std::string display = PathU8(dest.filename());
    if (!dest.is_absolute() && name.find_first_of("/\\") == std::string::npos) dest = root / "projects" / dest;
    if (fs::exists(dest, ec) && !fs::is_empty(dest, ec)) {
        std::fprintf(stderr, "Folder already exists and is not empty: %s\n", PathU8(dest).c_str());
        return 1;
    }
    if (!CopyTree(src, dest)) return 1;
    for (const char* f : {"project.lua", "main.lua"}) {
        fs::path p = dest / f;
        if (!fs::exists(p, ec)) continue;
        std::string s = ReadAll(p);
        ReplaceAll(s, "{{NAME}}", display);
        WriteAll(p, s);
    }
    fs::path guide = root / "docs" / "AI_GUIDE.md";
    if (fs::exists(guide, ec)) fs::copy_file(guide, dest / "AI_GUIDE.md", fs::copy_options::overwrite_existing, ec);
    std::printf("Created project: %s\n", PathU8(dest).c_str());
    std::printf("Run it with:     forge run \"%s\"\n", PathU8(dest).c_str());
    return 0;
}

// ---------------------------------------------------------------- forge build
static std::string SafeName(const std::string& n) {
    std::string out;
    for (char c : n) {
        if (std::isalnum((unsigned char)c) || c == ' ' || c == '-' || c == '_' || (unsigned char)c >= 0x80) out += c;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? "App" : out;
}

// Preflight the scripts that will ship without running their code.
static bool CheckBuildScripts(const fs::path& project, const ProjectConfig& cfg) {
    fs::path entry = U8Path(cfg.main).lexically_normal();
    std::error_code ec;
    if (entry.empty() || entry.has_root_path() || *entry.begin() == ".." ||
        !fs::is_regular_file(project / entry, ec)) {
        std::fprintf(stderr, "ERROR: project.lua:1: Main script must be an existing file inside the project: %s\n",
                     cfg.main.c_str());
        return false;
    }

    lua_State* L = luaL_newstate(); // no libraries: only compile, never invoke the chunk
    if (!L) { std::fprintf(stderr, "Could not start Lua syntax checks.\n"); return false; }
    int errors = 0;
    auto check = [&](const fs::path& relative, bool isEntry) {
        size_t size = 0;
        void* raw = SDL_LoadFile(PathU8(project / relative).c_str(), &size);
        const std::string label = PathU8(relative);
        if (!raw) {
            std::fprintf(stderr, "ERROR: %s:1: Could not read this Lua file.\n", label.c_str());
            ++errors;
            return;
        }
        std::string code(static_cast<const char*>(raw), size);
        SDL_free(raw);
        // Same rules as the runtime and Lua's file loader: skip a UTF-8 BOM and a first "#" line.
        (void)isEntry;
        if (code.starts_with("\xEF\xBB\xBF")) code.erase(0, 3);
        if (code.starts_with("#")) code.replace(0, code.find('\n'), "");
        if (luaL_loadbuffer(L, code.data(), code.size(), "@source") != LUA_OK) {
            const char* what = lua_tostring(L, -1);
            std::string detail = what ? what : "Lua syntax check failed";
            if (detail.starts_with("source:")) detail.erase(0, 7);
            else detail = "1: " + detail;
            std::fprintf(stderr, "ERROR: %s:%s\n", label.c_str(), detail.c_str());
            ++errors;
        }
        lua_pop(L, 1);
    };
    check(entry, true);
    fs::recursive_directory_iterator it(project, ec), end;
    while (!ec && it != end && errors < 40) {
        const auto path = it->path();
        const auto name = PathU8(path.filename());
        if ((!name.empty() && name[0] == '.') || name == "dist" || it->is_symlink(ec)) {
            it.disable_recursion_pending();
        } else if (it->is_regular_file(ec)) {
            const auto rel = path.lexically_relative(project);
            auto ext = PathU8(path.extension());
            for (auto& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (ext == ".lua" && rel != entry && rel != "project.lua") check(rel, false);
        }
        if (!ec) it.increment(ec);
    }
    if (ec) {
        std::fprintf(stderr, "ERROR: project.lua:1: Could not finish checking the project files: %s\n", ec.message().c_str());
        ++errors;
    }
    lua_close(L);
    return errors == 0;
}

int CmdBuild(const fs::path& projectIn, const fs::path& outIn) {
    std::error_code ec;
    fs::path project = fs::absolute(projectIn, ec);
    ProjectConfig cfg;
    std::string err;
    if (!LoadProjectConfig(project, cfg, err)) {
        if (err.starts_with("project.lua:")) std::fprintf(stderr, "ERROR: %s\n", err.c_str());
        else std::fprintf(stderr, "ERROR: project.lua:1: %s\n", err.c_str());
        return 1;
    }
    if (!CheckBuildScripts(project, cfg)) {
        std::fprintf(stderr, "Build stopped. Fix the errors above and build again; no output was changed.\n");
        return 1;
    }
    const char* b = SDL_GetBasePath();
    fs::path bin = b ? U8Path(b) : fs::current_path();
    std::string name = SafeName(cfg.name);
    fs::path out = outIn.empty() ? ForgeRoot() / "dist" / U8Path(name) : fs::absolute(outIn, ec);
    fs::create_directories(out, ec);

    fs::path runtime = bin / "forge-app.exe";
    if (!fs::exists(runtime, ec)) { std::fprintf(stderr, "Missing %s - rebuild the engine.\n", PathU8(runtime).c_str()); return 1; }
    fs::path exe = out / U8Path(name + ".exe");
    fs::copy_file(runtime, exe, fs::copy_options::overwrite_existing, ec);
    if (ec) { std::fprintf(stderr, "Could not write %s (%s). Is the app still running?\n", PathU8(exe).c_str(), ec.message().c_str()); return 1; }
    for (auto& e : fs::directory_iterator(bin, ec)) {      // all engine DLLs (SDL3, ttf, image, mixer, codecs)
        auto ext = e.path().extension().u8string();
        if (ext == u8".dll" || ext == u8".DLL")
            fs::copy_file(e.path(), out / e.path().filename(), fs::copy_options::overwrite_existing, ec);
    }

    // engine Lua libraries (forge.ui etc.)
    if (fs::exists(bin / "lua", ec)) {
        fs::create_directories(out / "lua", ec);
        fs::copy(bin / "lua", out / "lua", fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    }
    if (cfg.renderer == "3d") {   // 3D apps need the default lighting files
        fs::create_directories(out / "assets", ec);
        fs::copy(bin / "assets", out / "assets", fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    }

    fs::remove_all(out / "app", ec);
    if (!CopyTree(project, out / "app")) return 1;

    fs::path icon = project / U8Path(cfg.icon);
    if (fs::exists(icon, ec)) {
        if (!SetExeIcon(exe, icon, err)) std::fprintf(stderr, "Warning: icon not applied: %s\n", err.c_str());
        else std::printf("Icon applied from %s\n", PathU8(icon).c_str());
    } else {
        std::printf("No %s in project - the default Forge Builder icon is used.\n", cfg.icon.c_str());
    }
    std::printf("Built: %s\n", PathU8(exe).c_str());
    std::printf("Share the whole folder: %s\n", PathU8(out).c_str());
    return 0;
}

// ---------------------------------------------------------------- exe icon
#ifdef _WIN32
#pragma pack(push, 2)
struct GrpIconEntry { BYTE w, h, colors, reserved; WORD planes, bits; DWORD bytes; WORD id; };
#pragma pack(pop)

bool SetExeIcon(const fs::path& exe, const fs::path& png, std::string& err) {
    SDL_Surface* src = IMG_Load(PathU8(png).c_str());
    if (!src) { err = SDL_GetError(); return false; }
    SDL_Surface* rgba = SDL_ConvertSurface(src, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(src);
    if (!rgba) { err = SDL_GetError(); return false; }

    const int sizes[] = {16, 32, 48, 256};   // must match engine/res/forge.ico (icon ids 1..4)
    std::vector<std::vector<Uint8>> images;
    for (int s : sizes) {
        SDL_Surface* scaled = SDL_ScaleSurface(rgba, s, s, SDL_SCALEMODE_LINEAR);
        SDL_IOStream* io = SDL_IOFromDynamicMem();
        IMG_SavePNG_IO(scaled, io, false);
        Sint64 len = SDL_GetIOSize(io);
        std::vector<Uint8> data((size_t)len);
        SDL_SeekIO(io, 0, SDL_IO_SEEK_SET);
        SDL_ReadIO(io, data.data(), (size_t)len);
        SDL_CloseIO(io);
        SDL_DestroySurface(scaled);
        images.push_back(std::move(data));
    }
    SDL_DestroySurface(rgba);

    HANDLE h = BeginUpdateResourceW(exe.wstring().c_str(), FALSE);
    if (!h) { err = "BeginUpdateResource failed"; return false; }
    WORD lang = MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL);
    std::vector<Uint8> group(6 + sizeof(GrpIconEntry) * images.size());
    WORD* hdr = (WORD*)group.data();
    hdr[0] = 0; hdr[1] = 1; hdr[2] = (WORD)images.size();
    for (size_t i = 0; i < images.size(); i++) {
        WORD id = (WORD)(i + 1);
        UpdateResourceW(h, MAKEINTRESOURCEW(3) /* RT_ICON */, MAKEINTRESOURCEW(id), lang, images[i].data(), (DWORD)images[i].size());
        GrpIconEntry e{};
        e.w = sizes[i] >= 256 ? 0 : (BYTE)sizes[i];
        e.h = e.w;
        e.planes = 1; e.bits = 32;
        e.bytes = (DWORD)images[i].size();
        e.id = id;
        memcpy(group.data() + 6 + i * sizeof(GrpIconEntry), &e, sizeof(e));
    }
    UpdateResourceW(h, MAKEINTRESOURCEW(14) /* RT_GROUP_ICON */, MAKEINTRESOURCEW(1), lang, group.data(), (DWORD)group.size());
    if (!EndUpdateResourceW(h, FALSE)) { err = "EndUpdateResource failed"; return false; }
    return true;
}
#else
bool SetExeIcon(const fs::path&, const fs::path&, std::string& err) { err = "only supported on Windows"; return false; }
#endif
