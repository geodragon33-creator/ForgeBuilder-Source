// Forge Builder engine - window, main loop, hot reload, error screen
#include "forge.h"
#include "render3d.h"
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <ctime>

Engine G;
static void Resize3D();
static FILE* gLogFile = nullptr;

// ---------------------------------------------------------------- logging
void Log(const char* fmt, ...) {
    char buf[4096];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (G.logToStderr) { std::fprintf(stderr, "%s\n", buf); std::fflush(stderr); }
    else { std::printf("%s\n", buf); std::fflush(stdout); }
    if (gLogFile) {
        std::fprintf(gLogFile, "[%8.3f] %s\n", G.time, buf);
        std::fflush(gLogFile);
    }
}

static void OpenLog(const fs::path& dir) {
    std::error_code ec;
    fs::path logDir = dir / ".forge";
    fs::create_directories(logDir, ec);
    G.logPath = logDir / "log.txt";
#ifdef _WIN32
    gLogFile = _wfopen(G.logPath.wstring().c_str(), L"w");
#else
    gLogFile = std::fopen(G.logPath.c_str(), "w");
#endif
    if (!gLogFile) {
        // project folder is read-only (e.g. installed app): log to the user's app-data folder
        char* pref = SDL_GetPrefPath("ForgeBuilder", G.cfg.name.c_str());
        if (pref) {
            G.logPath = U8Path(pref) / "log.txt";
            SDL_free(pref);
#ifdef _WIN32
            gLogFile = _wfopen(G.logPath.wstring().c_str(), L"w");
#else
            gLogFile = std::fopen(G.logPath.c_str(), "w");
#endif
        }
    }
    std::time_t now = std::time(nullptr);
    char stamp[64];
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    Log("Forge Builder %s - started %s", FORGE_VERSION, stamp);
}

fs::path ResolvePath(const std::string& p) {
    if (p.rfind("save:", 0) == 0) {
        char* pref = SDL_GetPrefPath("ForgeBuilder", G.cfg.name.c_str());
        fs::path base = pref ? U8Path(pref) : G.projectDir;
        if (pref) SDL_free(pref);
        std::string rest = p.substr(5);
        while (!rest.empty() && (rest[0] == '/' || rest[0] == '\\')) rest.erase(0, 1);
        return base / U8Path(rest);
    }
    fs::path path = U8Path(p);
    if (path.is_absolute()) return path;
    return G.projectDir / path;
}

void SetError(const std::string& msgIn) {
    std::string msg;
    for (char c : msgIn) { if (c == '\t') msg += "    "; else msg += c; }
    if (G.error.empty()) Log("ERROR: %s", msg.c_str());
    G.error = msg;
}

// ---------------------------------------------------------------- project.lua
static bool GetBool(lua_State* L, int idx, const char* k, bool def) {
    lua_getfield(L, idx, k);
    bool v = lua_isnil(L, -1) ? def : lua_toboolean(L, -1);
    lua_pop(L, 1);
    return v;
}
static double GetNum(lua_State* L, int idx, const char* k, double def) {
    lua_getfield(L, idx, k);
    double v = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : def;
    lua_pop(L, 1);
    return v;
}
static std::string GetStr(lua_State* L, int idx, const char* k, const std::string& def) {
    lua_getfield(L, idx, k);
    std::string v = lua_isstring(L, -1) ? lua_tostring(L, -1) : def;
    lua_pop(L, 1);
    return v;
}

// Same rules as Lua's own file loader (used by require): skip a UTF-8 BOM and a first "#" line
// (keeping its newline so line numbers stay right). Notepad and some editors add the BOM.
static std::string LuaSourceText(const void* data, size_t size) {
    std::string code(static_cast<const char*>(data), size);
    if (code.starts_with("\xEF\xBB\xBF")) code.erase(0, 3);
    if (code.starts_with("#")) code.erase(0, code.find('\n') == std::string::npos ? code.size() : code.find('\n'));
    return code;
}

bool LoadProjectConfig(const fs::path& dir, ProjectConfig& c, std::string& err) {
    fs::path file = dir / "project.lua";
    size_t size = 0;
    void* data = SDL_LoadFile(PathU8(file).c_str(), &size);
    if (!data) { err = "No project.lua found in " + PathU8(dir); return false; }
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    const std::string code = LuaSourceText(data, size);
    SDL_free(data);
    bool ok = luaL_loadbuffer(L, code.data(), code.size(), "@project.lua") == LUA_OK &&
              lua_pcall(L, 0, 1, 0) == LUA_OK;
    if (!ok) { err = lua_tostring(L, -1); lua_close(L); return false; }
    if (!lua_istable(L, -1)) { err = "project.lua must 'return { ... }' a table"; lua_close(L); return false; }
    c.name = GetStr(L, -1, "name", c.name);
    c.version = GetStr(L, -1, "version", c.version);
    c.main = GetStr(L, -1, "main", c.main);
    c.icon = GetStr(L, -1, "icon", c.icon);
    c.font = GetStr(L, -1, "font", c.font);
    c.fps = (int)GetNum(L, -1, "fps", c.fps);
    c.renderer = GetStr(L, -1, "renderer", c.renderer);
    c.backend = GetStr(L, -1, "backend", c.backend);
    c.window.title = c.name;
    lua_getfield(L, -1, "window");
    if (lua_istable(L, -1)) {
        WindowConfig& w = c.window;
        w.title = GetStr(L, -1, "title", w.title);
        w.width = (int)GetNum(L, -1, "width", w.width);
        w.height = (int)GetNum(L, -1, "height", w.height);
        w.x = (int)GetNum(L, -1, "x", w.x);
        w.y = (int)GetNum(L, -1, "y", w.y);
        w.display = (int)GetNum(L, -1, "display", w.display);
        w.resizable = GetBool(L, -1, "resizable", w.resizable);
        w.borderless = GetBool(L, -1, "borderless", w.borderless);
        w.transparent = GetBool(L, -1, "transparent", w.transparent);
        w.alwaysOnTop = GetBool(L, -1, "always_on_top", w.alwaysOnTop);
        w.skipTaskbar = GetBool(L, -1, "skip_taskbar", w.skipTaskbar);
        w.fullscreen = GetBool(L, -1, "fullscreen", w.fullscreen);
        w.draggable = GetBool(L, -1, "draggable", w.draggable);
        w.opacity = (float)GetNum(L, -1, "opacity", w.opacity);
        w.minWidth = (float)GetNum(L, -1, "min_width", w.minWidth);
        w.minHeight = (float)GetNum(L, -1, "min_height", w.minHeight);
    }
    lua_close(L);
    return true;
}

// ---------------------------------------------------------------- window hit test (drag / resize for borderless windows)
static bool InRects(const std::vector<HitRect>& rs, float x, float y) {
    for (auto& r : rs)
        if (x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h) return true;
    return false;
}

static SDL_HitTestResult SDLCALL HitTest(SDL_Window* win, const SDL_Point* p, void*);
static bool gHitTestOn = false;
void EnableHitTest() {
    if (gHitTestOn || !G.window) return;
    gHitTestOn = true;
    SDL_SetWindowHitTest(G.window, HitTest, nullptr);
}

static SDL_HitTestResult SDLCALL HitTest(SDL_Window* win, const SDL_Point* p, void*) {
    int w, h;
    SDL_GetWindowSize(win, &w, &h);
    const WindowConfig& wc = G.cfg.window;
    if (wc.borderless && wc.resizable && !wc.fullscreen) {
        const int e = 6;
        bool L = p->x < e, R = p->x >= w - e, T = p->y < e, B = p->y >= h - e;
        if (T && L) return SDL_HITTEST_RESIZE_TOPLEFT;
        if (T && R) return SDL_HITTEST_RESIZE_TOPRIGHT;
        if (B && L) return SDL_HITTEST_RESIZE_BOTTOMLEFT;
        if (B && R) return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
        if (T) return SDL_HITTEST_RESIZE_TOP;
        if (B) return SDL_HITTEST_RESIZE_BOTTOM;
        if (L) return SDL_HITTEST_RESIZE_LEFT;
        if (R) return SDL_HITTEST_RESIZE_RIGHT;
    }
    float x = (float)p->x, y = (float)p->y;
    if (InRects(G.noDragRects, x, y)) return SDL_HITTEST_NORMAL;
    if (InRects(G.dragRects, x, y)) return SDL_HITTEST_DRAGGABLE;
    if (wc.draggable) return SDL_HITTEST_DRAGGABLE;
    return SDL_HITTEST_NORMAL;
}

// ---------------------------------------------------------------- scripts
static void ScanScripts(std::unordered_map<std::string, fs::file_time_type>& out) {
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(G.projectDir, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        const fs::path& p = it->path();
        if (it->is_directory(ec)) {
            auto name = p.filename().u8string();
            if (!name.empty() && name[0] == u8'.') it.disable_recursion_pending();
            continue;
        }
        auto ext = p.extension().u8string();
        if (ext == u8".lua") out[PathU8(p)] = fs::last_write_time(p, ec);
    }
}

static bool LoadScripts() {
    if (G.L) { lua_close(G.L); G.L = nullptr; }
    G.error.clear();
    G.dragRects.clear();
    G.noDragRects.clear();
    G.color = {1, 1, 1, 1};
    G.fontPath.clear();
    G.fontSize = 16;

    G.L = luaL_newstate();
    luaL_openlibs(G.L);
    RegisterLuaApi(G.L);
    RegisterLuaAudio(G.L);
    Audio_StopAll();
    Web_CloseAll();
    Net_CloseAll();
    RegisterLuaWeb(G.L);
    RegisterLuaNet(G.L);
    RegisterLuaExtras(G.L);
    if (G.is3D) {
        R3D_ResetScene();
        RegisterLua3D(G.L);
    }

    // require() looks in the project folder
    std::string base = PathU8(G.projectDir);
    const char* bp = SDL_GetBasePath();
    std::string engineLua = PathU8((bp ? U8Path(bp) : fs::current_path()) / "lua");
    std::string pp = base + "/?.lua;" + base + "/?/init.lua;" + base + "/lib/?.lua;" +
                     engineLua + "/?.lua;" + engineLua + "/?/init.lua";
    lua_getglobal(G.L, "package");
    lua_pushstring(G.L, pp.c_str());
    lua_setfield(G.L, -2, "path");
    lua_pop(G.L, 1);

    fs::path mainFile = G.projectDir / U8Path(G.cfg.main);
    size_t size = 0;
    void* data = SDL_LoadFile(PathU8(mainFile).c_str(), &size);
    if (!data) { SetError("Cannot open " + G.cfg.main); return false; }
    std::string chunk = "@" + G.cfg.main;
    const std::string code = LuaSourceText(data, size);
    SDL_free(data);
    int rc = luaL_loadbuffer(G.L, code.data(), code.size(), chunk.c_str());
    if (rc != LUA_OK) { SetError(lua_tostring(G.L, -1)); lua_pop(G.L, 1); return false; }
    // run main chunk with traceback
    lua_getglobal(G.L, "debug");
    lua_getfield(G.L, -1, "traceback");
    lua_remove(G.L, -2);
    lua_insert(G.L, -2);
    if (lua_pcall(G.L, 0, 0, -2) != LUA_OK) { SetError(lua_tostring(G.L, -1)); lua_pop(G.L, 2); return false; }
    lua_pop(G.L, 1);
    CallLua("load", 0, 0);
    return G.error.empty();
}

static void Reload(const char* why) {
    Log("Reloading scripts (%s)", why);
    for (auto& [k, t] : G.textures) if (t) SDL_DestroyTexture(t);
    G.textures.clear();
    LoadScripts();
}

static void CheckForChanges() {
    std::unordered_map<std::string, fs::file_time_type> now;
    ScanScripts(now);
    if (now != G.watched) {
        G.watched.swap(now);
        Reload("file changed");
    }
}

// ---------------------------------------------------------------- error screen
static void DrawErrorScreen() {
    int w, h;
    SDL_GetCurrentRenderOutputSize(G.renderer, &w, &h);
    SDL_SetRenderDrawColor(G.renderer, 40, 12, 16, 255);
    SDL_RenderClear(G.renderer);
    G.color = {1.0f, 0.45f, 0.45f, 1};
    std::string saved = G.fontPath;
    G.fontPath.clear();
    FDrawText("Script error", 20, 16, 22, 0, 0);
    G.color = {1, 1, 1, 1};
    FDrawText(G.error, 20, 56, 15, w - 40, 0);
    G.color = {0.7f, 0.7f, 0.7f, 1};
    FDrawText("Fix the file and save - it reloads automatically.  F5 = reload   Esc = quit", 20, (float)h - 34, 14, 0, 0);
    G.fontPath = saved;
}

// ---------------------------------------------------------------- events -> Lua
static std::string KeyName(SDL_Keycode key) {
    std::string n = SDL_GetKeyName(key);
    for (auto& ch : n) ch = (char)SDL_tolower((unsigned char)ch);
    return n;
}

void ClearFrameInput() {
    G.keysPressed.clear();
    for (int i = 0; i < 8; i++) G.mousePressed[i] = G.mouseReleased[i] = false;
    G.wheelX = G.wheelY = 0;
    G.typed.clear();
}

static void RecordInput(const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN: G.keysPressed.push_back(KeyName(e.key.key)); break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: if (e.button.button < 8) G.mousePressed[e.button.button] = true; break;
    case SDL_EVENT_MOUSE_BUTTON_UP: if (e.button.button < 8) G.mouseReleased[e.button.button] = true; break;
    case SDL_EVENT_MOUSE_WHEEL: G.wheelX += e.wheel.x; G.wheelY += e.wheel.y; break;
    case SDL_EVENT_TEXT_INPUT: G.typed += e.text.text; break;
    default: break;
    }
}

static void HandleEvent(const SDL_Event& e) {
    RecordInput(e);
    lua_State* L = G.L;
    switch (e.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: {
        bool cancel = false;
        if (G.error.empty() && HasCallback("quit")) {
            if (CallLua("quit", 0, 1)) { cancel = lua_toboolean(L, -1); lua_pop(L, 1); }
        }
        if (!cancel) G.running = false;
        break;
    }
    case SDL_EVENT_KEY_DOWN:
        if (e.key.key == SDLK_F5) { Reload("F5"); break; }
        if (!G.error.empty()) { if (e.key.key == SDLK_ESCAPE) G.running = false; break; }
        if (HasCallback("keypressed")) {
            lua_pushstring(L, KeyName(e.key.key).c_str());
            lua_pushboolean(L, e.key.repeat);
            CallLua("keypressed", 2, 0);
        }
        break;
    case SDL_EVENT_KEY_UP:
        if (G.error.empty() && HasCallback("keyreleased")) {
            lua_pushstring(L, KeyName(e.key.key).c_str());
            CallLua("keyreleased", 1, 0);
        }
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (G.error.empty() && HasCallback("textinput")) {
            lua_pushstring(L, e.text.text);
            CallLua("textinput", 1, 0);
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        const char* cb = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? "mousepressed" : "mousereleased";
        if (G.error.empty() && HasCallback(cb)) {
            lua_pushnumber(L, e.button.x);
            lua_pushnumber(L, e.button.y);
            lua_pushinteger(L, e.button.button);
            lua_pushinteger(L, e.button.clicks);
            CallLua(cb, 4, 0);
        }
        break;
    }
    case SDL_EVENT_MOUSE_MOTION:
        if (G.error.empty() && HasCallback("mousemoved")) {
            lua_pushnumber(L, e.motion.x);
            lua_pushnumber(L, e.motion.y);
            lua_pushnumber(L, e.motion.xrel);
            lua_pushnumber(L, e.motion.yrel);
            CallLua("mousemoved", 4, 0);
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (G.error.empty() && HasCallback("wheel")) {
            lua_pushnumber(L, e.wheel.x);
            lua_pushnumber(L, e.wheel.y);
            CallLua("wheel", 2, 0);
        }
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        if (G.is3D) Resize3D();
        break;
    case SDL_EVENT_WINDOW_RESIZED:
        if (G.error.empty() && HasCallback("resize")) {
            lua_pushinteger(L, e.window.data1);
            lua_pushinteger(L, e.window.data2);
            CallLua("resize", 2, 0);
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        if (G.error.empty() && HasCallback("focus")) {
            lua_pushboolean(L, e.type == SDL_EVENT_WINDOW_FOCUS_GAINED);
            CallLua("focus", 1, 0);
        }
        break;
    case SDL_EVENT_DROP_FILE:
        if (G.error.empty() && HasCallback("filedropped") && e.drop.data) {
            lua_pushstring(L, e.drop.data);
            CallLua("filedropped", 1, 0);
        }
        break;
    default: break;
    }
}

// ---------------------------------------------------------------- screenshot
static void SaveScreenshot(const std::string& path) {
    SDL_Surface* s = SDL_RenderReadPixels(G.renderer, nullptr);
    if (!s) { Log("Screenshot failed: %s", SDL_GetError()); return; }
    std::string full = PathU8(ResolvePath(path));
    std::error_code ec;
    fs::create_directories(U8Path(full).parent_path(), ec);
    if (IMG_SavePNG(s, full.c_str())) Log("Screenshot saved: %s", full.c_str());
    else Log("Screenshot failed: %s", SDL_GetError());
    SDL_DestroySurface(s);
}

// ---------------------------------------------------------------- 3D mode: 2D layer drawn on the CPU
static void DestroyOverlay() {
    FreeDrawResources();
    if (G.textEngine) { TTF_DestroyRendererTextEngine(G.textEngine); G.textEngine = nullptr; }
    if (G.renderer) { SDL_DestroyRenderer(G.renderer); G.renderer = nullptr; }
    if (G.overlay) { SDL_DestroySurface(G.overlay); G.overlay = nullptr; }
}

static bool CreateOverlay(int w, int h) {
    DestroyOverlay();
    G.overlay = SDL_CreateSurface(SDL_max(w, 1), SDL_max(h, 1), SDL_PIXELFORMAT_RGBA32);
    if (!G.overlay) return false;
    G.renderer = SDL_CreateSoftwareRenderer(G.overlay);
    if (!G.renderer) return false;
    SDL_SetRenderDrawBlendMode(G.renderer, SDL_BLENDMODE_BLEND);
    G.textEngine = TTF_CreateRendererTextEngine(G.renderer);
    return true;
}

static void Resize3D() {
    int w, h;
    SDL_GetWindowSizeInPixels(G.window, &w, &h);
    if (w <= 0 || h <= 0) return;
    if (G.overlay && G.overlay->w == w && G.overlay->h == h) return;
    CreateOverlay(w, h);
    R3D_Resize(w, h);
}

// ---------------------------------------------------------------- window creation
static bool MakeWindow() {
    const WindowConfig& wc = G.cfg.window;
    SDL_WindowFlags flags = SDL_WINDOW_HIDDEN;
    if (wc.resizable) flags |= SDL_WINDOW_RESIZABLE;
    if (wc.borderless) flags |= SDL_WINDOW_BORDERLESS;
    if (wc.transparent && !G.is3D) flags |= SDL_WINDOW_TRANSPARENT;
    if (wc.alwaysOnTop) flags |= SDL_WINDOW_ALWAYS_ON_TOP;
    if (wc.skipTaskbar) flags |= SDL_WINDOW_UTILITY;
    if (wc.fullscreen) flags |= SDL_WINDOW_FULLSCREEN;

    G.window = SDL_CreateWindow(wc.title.c_str(), wc.width, wc.height, flags);
    if (!G.window) { Log("Window creation failed: %s", SDL_GetError()); return false; }

    // place on the chosen display
    int count = 0;
    SDL_DisplayID* ids = SDL_GetDisplays(&count);
    SDL_DisplayID disp = SDL_GetPrimaryDisplay();
    if (ids && wc.display >= 1 && wc.display <= count) disp = ids[wc.display - 1];
    SDL_free(ids);
    SDL_Rect b;
    if (SDL_GetDisplayUsableBounds(disp, &b)) {
        int x = wc.x < 0 ? b.x + (b.w - wc.width) / 2 : b.x + wc.x;
        int y = wc.y < 0 ? b.y + (b.h - wc.height) / 2 : b.y + wc.y;
        SDL_SetWindowPosition(G.window, x, y);
    }
    if (wc.minWidth > 0 || wc.minHeight > 0) SDL_SetWindowMinimumSize(G.window, (int)wc.minWidth, (int)wc.minHeight);
    if (wc.opacity < 1.0f) SDL_SetWindowOpacity(G.window, wc.opacity);
    // only windows without a frame (or with drag areas) need our own hit test: on a normal window it
    // would take over the frame's edges and stop the window from being resized
    if (wc.borderless || wc.draggable) EnableHitTest();

    // window / taskbar icon
    fs::path icon = G.projectDir / U8Path(G.cfg.icon);
    std::error_code ec;
    if (fs::exists(icon, ec)) {
        SDL_Surface* s = IMG_Load(PathU8(icon).c_str());
        if (s) { SDL_SetWindowIcon(G.window, s); SDL_DestroySurface(s); }
    }

    if (G.is3D) {
        if (!R3D_Init(G.window, G.cfg.backend)) return false;
        int pw, ph;
        SDL_GetWindowSizeInPixels(G.window, &pw, &ph);
        if (!CreateOverlay(pw, ph)) { Log("Could not create the 2D layer: %s", SDL_GetError()); return false; }
        SDL_StartTextInput(G.window);
        return true;
    }

    // transparent windows need a renderer that keeps the alpha channel on Windows
    if (wc.transparent) G.renderer = SDL_CreateRenderer(G.window, "opengl");
    if (!G.renderer) G.renderer = SDL_CreateRenderer(G.window, nullptr);
    if (!G.renderer) { Log("Renderer creation failed: %s", SDL_GetError()); return false; }
    SDL_SetRenderDrawBlendMode(G.renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderVSync(G.renderer, G.cfg.fps > 0 ? 0 : 1);
    Log("Renderer: %s", SDL_GetRendererName(G.renderer));

    G.textEngine = TTF_CreateRendererTextEngine(G.renderer);
    SDL_StartTextInput(G.window);
    return true;
}

// ---------------------------------------------------------------- headless scripts ("forge script", "forge mcp")
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif
int RunScript(const fs::path& file, const std::vector<std::string>& args) {
    G.logToStderr = true;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);    // exact bytes in and out (no \r\n translation)
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::error_code ec;
    G.projectDir = fs::current_path(ec);
    G.cfg.name = "Forge Script";
    G.L = luaL_newstate();
    luaL_openlibs(G.L);
    RegisterLuaApi(G.L);
    RegisterLuaAudio(G.L);
    RegisterLuaNet(G.L);
    RegisterLuaExtras(G.L);
    const char* bp = SDL_GetBasePath();
    std::string engineLua = PathU8((bp ? U8Path(bp) : fs::current_path()) / "lua");
    std::string dir = PathU8(file.parent_path());
    std::string pp = dir + "/?.lua;" + engineLua + "/?.lua;" + engineLua + "/?/init.lua";
    lua_getglobal(G.L, "package");
    lua_pushstring(G.L, pp.c_str());
    lua_setfield(G.L, -2, "path");
    lua_pop(G.L, 1);
    lua_createtable(G.L, (int)args.size(), 0);           // global "arg" like the standard lua program
    for (size_t i = 0; i < args.size(); i++) { lua_pushstring(G.L, args[i].c_str()); lua_rawseti(G.L, -2, (lua_Integer)i + 1); }
    lua_setglobal(G.L, "arg");
    int rc = 0;
    if (luaL_loadfile(G.L, PathU8(file).c_str()) != LUA_OK || lua_pcall(G.L, 0, 0, 0) != LUA_OK) {
        std::fprintf(stderr, "%s\n", lua_tostring(G.L, -1));
        rc = 1;
    }
    lua_close(G.L);
    G.L = nullptr;
    Net_CloseAll();
    Audio_Shutdown();
    return rc;
}

// ---------------------------------------------------------------- 3D frame
static void Render3DFrame() {
    // 2D layer: start see-through each frame
    SDL_SetRenderDrawColor(G.renderer, 0, 0, 0, 0);
    SDL_RenderClear(G.renderer);
    G.drew2D = false;
    if (G.error.empty() && HasCallback("draw")) CallLua("draw", 0, 0);
    if (!G.error.empty()) DrawErrorScreen();
    SDL_SetRenderClipRect(G.renderer, nullptr);
    SDL_FlushRenderer(G.renderer);

    G.frame++;
    std::string shot;
    if (!G.pendingShot.empty()) { shot = G.pendingShot; G.pendingShot.clear(); }
    static bool quitting = false;
    if (G.quitAfterFrames > 0 && G.frame == G.quitAfterFrames) {
        quitting = true;
        if (!G.autoShotPath.empty()) shot = G.autoShotPath;
    }
    if (!shot.empty()) R3D_RequestScreenshot(PathU8(ResolvePath(shot)));
    R3D_Render(G.drew2D);
    // when quitting, keep going until the screenshot has really been taken (max ~2 s)
    if (quitting && (!R3D_ShotPending() || G.frame > G.quitAfterFrames + 120)) G.running = false;
}

// ---------------------------------------------------------------- main loop
int RunProject(const fs::path& dirIn, long long frames, const std::string& shot) {
    std::error_code ec;
    G.projectDir = fs::absolute(dirIn, ec);
    std::string err;
    if (!LoadProjectConfig(G.projectDir, G.cfg, err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Forge Builder", err.c_str(), nullptr);
        return 1;
    }
    OpenLog(G.projectDir);
    Log("Project: %s (%s)", G.cfg.name.c_str(), PathU8(G.projectDir).c_str());
    G.quitAfterFrames = frames;
    G.is3D = G.cfg.renderer == "3d";
    G.autoShotPath = shot;

    SDL_SetAppMetadata(G.cfg.name.c_str(), G.cfg.version.c_str(), nullptr);
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) { Log("SDL_Init failed: %s", SDL_GetError()); return 1; }
    if (!TTF_Init()) { Log("TTF_Init failed: %s", SDL_GetError()); return 1; }
    if (!MakeWindow()) return 1;

    ScanScripts(G.watched);
    LoadScripts();
    SDL_ShowWindow(G.window);

    Uint64 last = SDL_GetPerformanceCounter();
    const double freq = (double)SDL_GetPerformanceFrequency();
    double fpsTimer = 0; int fpsFrames = 0;

    while (G.running) {
        Uint64 frameStart = SDL_GetPerformanceCounter();
        G.dt = (float)((frameStart - last) / freq);
        if (G.dt > 0.25f) G.dt = 0.25f;
        last = frameStart;
        G.time += G.dt;
        fpsTimer += G.dt; fpsFrames++;
        if (fpsTimer >= 1.0) { G.fps = (float)(fpsFrames / fpsTimer); fpsTimer = 0; fpsFrames = 0; }

        SDL_Event e;
        while (SDL_PollEvent(&e)) HandleEvent(e);
        if (!G.running) break;

        G.watchTimer += G.dt;
        if (G.watchTimer > 0.5) { G.watchTimer = 0; CheckForChanges(); }

        if (G.error.empty() && HasCallback("update")) {
            lua_pushnumber(G.L, G.dt);
            CallLua("update", 1, 0);
        }
        if (G.is3D) {
            R3D_Update(G.dt);
            Render3DFrame();
        } else {

        // default clear: transparent for widget windows, dark grey otherwise
        if (G.cfg.window.transparent) SDL_SetRenderDrawColor(G.renderer, 0, 0, 0, 0);
        else SDL_SetRenderDrawColor(G.renderer, 24, 24, 28, 255);
        SDL_RenderClear(G.renderer);

        if (G.error.empty()) {
            if (HasCallback("draw")) CallLua("draw", 0, 0);
        }
        if (!G.error.empty()) DrawErrorScreen();
        SDL_SetRenderClipRect(G.renderer, nullptr);

        G.frame++;
        if (!G.pendingShot.empty()) { SaveScreenshot(G.pendingShot); G.pendingShot.clear(); }
        if (G.quitAfterFrames > 0 && G.frame >= G.quitAfterFrames) {
            if (!G.autoShotPath.empty()) SaveScreenshot(G.autoShotPath);
            G.running = false;
        }
        SDL_RenderPresent(G.renderer);
        }

        Audio_Update();
        Web_Update();
        Net_Update();
        ClearFrameInput();

        // frame cap: project fps, or (3D) the monitor's refresh rate
        int capFps = G.cfg.fps;
        if (capFps <= 0 && G.is3D) {
            const SDL_DisplayMode* dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(G.window));
            capFps = (dm && dm->refresh_rate > 1) ? (int)(dm->refresh_rate + 0.5f) : 60;
        }
        if (capFps > 0) {
            double target = 1.0 / capFps;
            double spent = (SDL_GetPerformanceCounter() - frameStart) / freq;
            if (spent < target) SDL_DelayPrecise((Uint64)((target - spent) * 1e9));
        }
    }

    Log("Shutting down%s", G.error.empty() ? "" : " (last error still shown)");
    Web_Shutdown();
    Net_CloseAll();
    Desktop_Reset();
    if (G.L) lua_close(G.L);
    Audio_Shutdown();
    if (G.is3D) {
        DestroyOverlay();
        R3D_Shutdown();
    } else {
        FreeDrawResources();
        if (G.textEngine) TTF_DestroyRendererTextEngine(G.textEngine);
        SDL_DestroyRenderer(G.renderer);
    }
    SDL_DestroyWindow(G.window);
    TTF_Quit();
    SDL_Quit();
    if (gLogFile) std::fclose(gLogFile);
    return G.error.empty() ? 0 : 2;
}
