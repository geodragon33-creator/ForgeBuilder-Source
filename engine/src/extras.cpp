// Extra drawing, window and system functions (added for Desktop Seasons):
//   forge.gfx.sprite(path, cx, cy, w, h [, angle [, alpha]])  - image centred on (cx, cy), turned by
//        angle (radians); a negative w or h mirrors it. Tinted by forge.gfx.color like image().
//   forge.gfx.pixelated(bool)                - images drawn after this are scaled without smoothing
//   forge.gfx.triangles(points [, colors])   - filled triangles: points = {x1,y1, x2,y2, x3,y3, ...};
//        colors = {r,g,b,a, ...} per point (0-1); without colors the current colour is used.
//   forge.window.setClickThrough(bool [, keepTaskbar]) - clicks go to whatever is under the window; it never takes
//                                         focus and has no taskbar button (keepTaskbar = true keeps it)
//   forge.window.sendToBack()           - puts the window behind every other window (just above the desktop)
//   forge.window.handle()               - the native window handle as a number (Windows)
//   forge.sys.windows()                 - the visible top-level windows: { {x,y,w,h,class,title,mine}, ... }
//   forge.sys.processAlive(pid)         - is that program still running
#include "forge.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwmapi.h>
#else
#include <signal.h>
#endif

SDL_Texture* GetTexture(const std::string& path);
static bool gPixelated = false;

static int gfx_sprite(lua_State* L) {
    G.drew2D = true;
    SDL_Texture* tex = GetTexture(luaL_checkstring(L, 1));
    if (!tex) return 0;
    float cx = (float)luaL_checknumber(L, 2), cy = (float)luaL_checknumber(L, 3);
    float w = (float)luaL_checknumber(L, 4), h = (float)luaL_checknumber(L, 5);
    double angle = luaL_optnumber(L, 6, 0) * 57.29577951308232;
    float alpha = (float)luaL_optnumber(L, 7, 1);
    int flip = SDL_FLIP_NONE;
    if (w < 0) { w = -w; flip |= SDL_FLIP_HORIZONTAL; }
    if (h < 0) { h = -h; flip |= SDL_FLIP_VERTICAL; }
    if (w < 0.01f || h < 0.01f) return 0;
    SDL_SetTextureScaleMode(tex, gPixelated ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
    SDL_SetTextureColorModFloat(tex, G.color.r, G.color.g, G.color.b);
    SDL_SetTextureAlphaModFloat(tex, G.color.a * alpha);
    SDL_FRect dst{cx - w * 0.5f, cy - h * 0.5f, w, h};
    if (angle != 0 || flip != SDL_FLIP_NONE)
        SDL_RenderTextureRotated(G.renderer, tex, nullptr, &dst, angle, nullptr, (SDL_FlipMode)flip);
    else
        SDL_RenderTexture(G.renderer, tex, nullptr, &dst);
    return 0;
}

static int gfx_pixelated(lua_State* L) { gPixelated = lua_toboolean(L, 1) != 0; return 0; }

static int gfx_triangles(lua_State* L) {
    G.drew2D = true;
    luaL_checktype(L, 1, LUA_TTABLE);
    bool hasColors = lua_istable(L, 2);
    lua_Integer n = luaL_len(L, 1) / 2;
    n -= n % 3;
    if (n < 3) return 0;
    std::vector<SDL_Vertex> v((size_t)n);
    for (lua_Integer i = 0; i < n; i++) {
        lua_rawgeti(L, 1, i * 2 + 1); lua_rawgeti(L, 1, i * 2 + 2);
        v[i].position = {(float)lua_tonumber(L, -2), (float)lua_tonumber(L, -1)};
        lua_pop(L, 2);
        if (hasColors) {
            float c[4];
            for (int k = 0; k < 4; k++) {
                lua_rawgeti(L, 2, i * 4 + k + 1);
                c[k] = lua_isnumber(L, -1) ? (float)lua_tonumber(L, -1) : 1.0f;
                lua_pop(L, 1);
            }
            v[i].color = {c[0], c[1], c[2], c[3] * G.color.a};
        } else {
            v[i].color = G.color;
        }
        v[i].tex_coord = {0, 0};
    }
    SDL_SetRenderDrawBlendMode(G.renderer, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(G.renderer, nullptr, v.data(), (int)v.size(), nullptr, 0);
    return 0;
}

#ifdef _WIN32
static HWND Hwnd() {
    if (!G.window) return nullptr;
    return (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(G.window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
}
#endif

static int win_setClickThrough(lua_State* L) {
#ifdef _WIN32
    HWND h = Hwnd();
    if (!h) return 0;
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    LONG_PTR want;
    if (lua_toboolean(L, 1)) {
        // second argument true = keep the taskbar button (a window that can still be minimised)
        if (lua_toboolean(L, 2)) want = ex | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_NOACTIVATE;
        else want = (ex | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_NOACTIVATE) & ~(LONG_PTR)WS_EX_APPWINDOW;
    } else {
        want = ex & ~(LONG_PTR)(WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    }
    if (want != ex) {
        SetWindowLongPtrW(h, GWL_EXSTYLE, want);
        if ((want & WS_EX_LAYERED) && !(ex & WS_EX_LAYERED)) SetLayeredWindowAttributes(h, 0, 255, LWA_ALPHA);
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
#else
    (void)L;
#endif
    return 0;
}

static int win_sendToBack(lua_State*) {
#ifdef _WIN32
    HWND h = Hwnd();
    if (h) SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
#endif
    return 0;
}

static int win_handle(lua_State* L) {
#ifdef _WIN32
    lua_pushinteger(L, (lua_Integer)(intptr_t)Hwnd());
#else
    lua_pushinteger(L, 0);
#endif
    return 1;
}

#ifdef _WIN32
struct EnumCtx { lua_State* L; int n; DWORD pid; };
static BOOL CALLBACK EnumTop(HWND h, LPARAM lp) {
    EnumCtx* c = (EnumCtx*)lp;
    if (!IsWindowVisible(h) || IsIconic(h)) return TRUE;
    int cloaked = 0;
    DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    if (cloaked) return TRUE;
    RECT r;
    if (!GetWindowRect(h, &r)) return TRUE;
    wchar_t cls[256] = L"", title[256] = L"";
    GetClassNameW(h, cls, 256);
    GetWindowTextW(h, title, 256);
    char u8c[512], u8t[512];
    WideCharToMultiByte(CP_UTF8, 0, cls, -1, u8c, sizeof u8c, nullptr, nullptr);
    WideCharToMultiByte(CP_UTF8, 0, title, -1, u8t, sizeof u8t, nullptr, nullptr);
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    lua_State* L = c->L;
    lua_createtable(L, 0, 7);
    lua_pushinteger(L, r.left); lua_setfield(L, -2, "x");
    lua_pushinteger(L, r.top); lua_setfield(L, -2, "y");
    lua_pushinteger(L, r.right - r.left); lua_setfield(L, -2, "w");
    lua_pushinteger(L, r.bottom - r.top); lua_setfield(L, -2, "h");
    lua_pushstring(L, u8c); lua_setfield(L, -2, "class");
    lua_pushstring(L, u8t); lua_setfield(L, -2, "title");
    lua_pushinteger(L, (lua_Integer)pid); lua_setfield(L, -2, "pid");
    lua_pushboolean(L, pid == c->pid); lua_setfield(L, -2, "mine");
    lua_rawseti(L, -2, ++c->n);
    return TRUE;
}
#endif

static int sys_windows(lua_State* L) {
    lua_newtable(L);
#ifdef _WIN32
    EnumCtx c{L, 0, GetCurrentProcessId()};
    EnumWindows(EnumTop, (LPARAM)&c);
#endif
    return 1;
}

static int sys_processAlive(lua_State* L) {
    lua_Integer pid = luaL_checkinteger(L, 1);
#ifdef _WIN32
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
    if (!p) { lua_pushboolean(L, 0); return 1; }
    DWORD code = 0;
    BOOL ok = GetExitCodeProcess(p, &code);
    CloseHandle(p);
    lua_pushboolean(L, ok && code == STILL_ACTIVE);
#else
    lua_pushboolean(L, kill((pid_t)pid, 0) == 0);
#endif
    return 1;
}

static void AddTo(lua_State* L, const char* lib, const luaL_Reg* fns) {
    lua_getglobal(L, "forge");
    lua_getfield(L, -1, lib);
    luaL_setfuncs(L, fns, 0);
    lua_pop(L, 2);
}

void RegisterLuaExtras(lua_State* L) {
    static const luaL_Reg gfx[] = {{"sprite", gfx_sprite}, {"pixelated", gfx_pixelated}, {"triangles", gfx_triangles}, {nullptr, nullptr}};
    static const luaL_Reg win[] = {{"setClickThrough", win_setClickThrough}, {"sendToBack", win_sendToBack}, {"handle", win_handle}, {nullptr, nullptr}};
    static const luaL_Reg sys[] = {{"windows", sys_windows}, {"processAlive", sys_processAlive}, {nullptr, nullptr}};
    AddTo(L, "gfx", gfx);
    AddTo(L, "window", win);
    AddTo(L, "sys", sys);
    gPixelated = false;
    RegisterLuaDesktop(L);
}
