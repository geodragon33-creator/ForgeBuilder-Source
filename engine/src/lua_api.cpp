// Forge Builder engine - Lua API ("forge" table)
#include "forge.h"
#include "render3d.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <fstream>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <mutex>
#include <sstream>

// ---------------------------------------------------------------- calling Lua callbacks
bool HasCallback(const char* name) {
    lua_State* L = G.L;
    if (!L) return false;
    lua_getglobal(L, "forge");
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return false; }
    lua_getfield(L, -1, name);
    bool f = lua_isfunction(L, -1);
    lua_pop(L, 2);
    return f;
}

// Expects nargs arguments already pushed. On success leaves nresults values on the stack.
bool CallLua(const char* name, int nargs, int nresults) {
    lua_State* L = G.L;
    if (!L) return false;
    int base = lua_gettop(L) - nargs;
    lua_getglobal(L, "debug");
    lua_getfield(L, -1, "traceback");
    lua_remove(L, -2);
    lua_getglobal(L, "forge");
    if (!lua_istable(L, -1)) { lua_settop(L, base); return false; }
    lua_getfield(L, -1, name);
    lua_remove(L, -2);
    if (!lua_isfunction(L, -1)) { lua_settop(L, base); return false; }
    lua_insert(L, base + 1);   // fn
    lua_insert(L, base + 1);   // traceback below fn
    if (lua_pcall(L, nargs, nresults, base + 1) != LUA_OK) {
        SetError(lua_tostring(L, -1) ? lua_tostring(L, -1) : "unknown error");
        lua_settop(L, base);
        return false;
    }
    lua_remove(L, base + 1);
    return true;
}

// ---------------------------------------------------------------- helpers
static float Hex2(const char* s) {
    char b[3] = {s[0], s[1], 0};
    return (float)strtol(b, nullptr, 16) / 255.0f;
}

// Reads a colour starting at stack index i: (r,g,b[,a]) 0-1, "#rrggbb[aa]" or {r,g,b,a}
SDL_FColor ReadColor(lua_State* L, int i, SDL_FColor def) {
    SDL_FColor c = def;
    if (lua_type(L, i) == LUA_TSTRING) {
        const char* s = lua_tostring(L, i);
        if (*s == '#') s++;
        size_t n = strlen(s);
        if (n == 6 || n == 8) {
            c.r = Hex2(s); c.g = Hex2(s + 2); c.b = Hex2(s + 4);
            c.a = n == 8 ? Hex2(s + 6) : 1.0f;
        } else luaL_error(L, "colour string must look like \"#rrggbb\" or \"#rrggbbaa\"");
        if (lua_isnumber(L, i + 1)) c.a = (float)lua_tonumber(L, i + 1);
    } else if (lua_istable(L, i)) {
        lua_rawgeti(L, i, 1); c.r = (float)luaL_optnumber(L, -1, 0);
        lua_rawgeti(L, i, 2); c.g = (float)luaL_optnumber(L, -1, 0);
        lua_rawgeti(L, i, 3); c.b = (float)luaL_optnumber(L, -1, 0);
        lua_rawgeti(L, i, 4); c.a = (float)luaL_optnumber(L, -1, 1);
        lua_pop(L, 4);
    } else if (lua_isnumber(L, i)) {
        c.r = (float)luaL_checknumber(L, i);
        c.g = (float)luaL_checknumber(L, i + 1);
        c.b = (float)luaL_checknumber(L, i + 2);
        c.a = (float)luaL_optnumber(L, i + 3, 1.0);
    }
    return c;
}

static bool IsFill(lua_State* L, int i) {
    const char* m = luaL_optstring(L, i, "fill");
    return strcmp(m, "line") != 0;
}

static int Align(lua_State* L, int i) {
    const char* a = luaL_optstring(L, i, "left");
    if (strcmp(a, "center") == 0) return 1;
    if (strcmp(a, "right") == 0) return 2;
    return 0;
}

// ---------------------------------------------------------------- forge.gfx
static int gfx_clear(lua_State* L) {
    SDL_FColor c = ReadColor(L, 1, {0, 0, 0, 1});
    if (lua_gettop(L) == 0) c = G.cfg.window.transparent ? SDL_FColor{0, 0, 0, 0} : SDL_FColor{0.09f, 0.09f, 0.11f, 1};
    if (G.is3D) {
        // in 3D the background is the sky; the 2D layer stays see-through
        if (lua_gettop(L) > 0) R3D_SetBackground(c.r, c.g, c.b, c.a);
        SDL_SetRenderDrawColor(G.renderer, 0, 0, 0, 0);
        SDL_RenderClear(G.renderer);
        return 0;
    }
    SDL_SetRenderDrawColorFloat(G.renderer, c.r, c.g, c.b, c.a);
    SDL_RenderClear(G.renderer);
    return 0;
}
static int gfx_color(lua_State* L) {
    if (lua_gettop(L) > 0) G.color = ReadColor(L, 1, G.color);
    lua_pushnumber(L, G.color.r); lua_pushnumber(L, G.color.g);
    lua_pushnumber(L, G.color.b); lua_pushnumber(L, G.color.a);
    return 4;
}
static int gfx_rect(lua_State* L) {
    DrawRect(IsFill(L, 1), (float)luaL_checknumber(L, 2), (float)luaL_checknumber(L, 3),
             (float)luaL_checknumber(L, 4), (float)luaL_checknumber(L, 5), (float)luaL_optnumber(L, 6, 0));
    return 0;
}
static int gfx_circle(lua_State* L) {
    DrawCircle(IsFill(L, 1), (float)luaL_checknumber(L, 2), (float)luaL_checknumber(L, 3), (float)luaL_checknumber(L, 4));
    return 0;
}
static int gfx_line(lua_State* L) {
    DrawLine((float)luaL_checknumber(L, 1), (float)luaL_checknumber(L, 2), (float)luaL_checknumber(L, 3),
             (float)luaL_checknumber(L, 4), (float)luaL_optnumber(L, 5, 1));
    return 0;
}
static int gfx_polygon(lua_State* L) {
    bool fill = IsFill(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    std::vector<SDL_FPoint> pts;
    lua_Integer n = luaL_len(L, 2);
    for (lua_Integer i = 1; i + 1 <= n; i += 2) {
        lua_rawgeti(L, 2, i); lua_rawgeti(L, 2, i + 1);
        pts.push_back({(float)lua_tonumber(L, -2), (float)lua_tonumber(L, -1)});
        lua_pop(L, 2);
    }
    DrawPolygon(fill, pts);
    return 0;
}
static int gfx_text(lua_State* L) {
    size_t len;
    const char* s = luaL_tolstring(L, 1, &len);
    std::string str(s, len);
    lua_pop(L, 1);
    FDrawText(str, (float)luaL_checknumber(L, 2), (float)luaL_checknumber(L, 3),
             (float)luaL_optnumber(L, 4, G.fontSize), (int)luaL_optnumber(L, 5, 0), Align(L, 6));
    return 0;
}
static int gfx_measure(lua_State* L) {
    int w, h;
    MeasureText(luaL_checkstring(L, 1), (float)luaL_optnumber(L, 2, G.fontSize), (int)luaL_optnumber(L, 3, 0), w, h);
    lua_pushinteger(L, w); lua_pushinteger(L, h);
    return 2;
}
static int gfx_font(lua_State* L) {
    if (lua_isnoneornil(L, 1)) G.fontPath.clear();
    else G.fontPath = PathU8(ResolvePath(luaL_checkstring(L, 1)));
    if (lua_isnumber(L, 2)) G.fontSize = (float)lua_tonumber(L, 2);
    return 0;
}
static int gfx_fontSize(lua_State* L) {
    G.fontSize = (float)luaL_checknumber(L, 1);
    return 0;
}
static int gfx_image(lua_State* L) {
    DrawImage(luaL_checkstring(L, 1), (float)luaL_checknumber(L, 2), (float)luaL_checknumber(L, 3),
              (float)luaL_optnumber(L, 4, 0), (float)luaL_optnumber(L, 5, 0),
              (float)luaL_optnumber(L, 6, 0), (float)luaL_optnumber(L, 7, 1));
    return 0;
}
static int gfx_imageSize(lua_State* L) {
    SDL_Texture* t = GetTexture(luaL_checkstring(L, 1));
    if (!t) { lua_pushnil(L); return 1; }
    float w, h;
    SDL_GetTextureSize(t, &w, &h);
    lua_pushnumber(L, w); lua_pushnumber(L, h);
    return 2;
}
// forget a cached image so it is loaded again from disk (after the file changed)
static int gfx_forget(lua_State* L) {
    auto it = G.textures.find(luaL_checkstring(L, 1));
    if (it != G.textures.end()) {
        if (it->second) SDL_DestroyTexture(it->second);
        G.textures.erase(it);
    }
    return 0;
}
static int gfx_clip(lua_State* L) {
    if (lua_gettop(L) == 0) { SDL_SetRenderClipRect(G.renderer, nullptr); return 0; }
    SDL_Rect r{(int)luaL_checknumber(L, 1), (int)luaL_checknumber(L, 2), (int)luaL_checknumber(L, 3), (int)luaL_checknumber(L, 4)};
    SDL_SetRenderClipRect(G.renderer, &r);
    return 0;
}
static int gfx_size(lua_State* L) {
    int w, h;
    SDL_GetCurrentRenderOutputSize(G.renderer, &w, &h);
    lua_pushinteger(L, w); lua_pushinteger(L, h);
    return 2;
}
static int gfx_screenshot(lua_State* L) {
    G.pendingShot = luaL_optstring(L, 1, ".forge/screenshot.png");
    return 0;
}

// ---------------------------------------------------------------- forge.window
static int win_getSize(lua_State* L) { int w, h; SDL_GetWindowSize(G.window, &w, &h); lua_pushinteger(L, w); lua_pushinteger(L, h); return 2; }
static int win_setSize(lua_State* L) { SDL_SetWindowSize(G.window, (int)luaL_checknumber(L, 1), (int)luaL_checknumber(L, 2)); return 0; }
static int win_getPosition(lua_State* L) { int x, y; SDL_GetWindowPosition(G.window, &x, &y); lua_pushinteger(L, x); lua_pushinteger(L, y); return 2; }
static int win_setPosition(lua_State* L) { SDL_SetWindowPosition(G.window, (int)luaL_checknumber(L, 1), (int)luaL_checknumber(L, 2)); return 0; }
static int win_setTitle(lua_State* L) { SDL_SetWindowTitle(G.window, luaL_checkstring(L, 1)); return 0; }
static int win_setAlwaysOnTop(lua_State* L) { SDL_SetWindowAlwaysOnTop(G.window, lua_toboolean(L, 1)); return 0; }
static int win_setOpacity(lua_State* L) { SDL_SetWindowOpacity(G.window, (float)luaL_checknumber(L, 1)); return 0; }
static int win_minimize(lua_State*) { SDL_MinimizeWindow(G.window); return 0; }
static int win_maximize(lua_State*) { SDL_MaximizeWindow(G.window); return 0; }
static int win_restore(lua_State*) { SDL_RestoreWindow(G.window); return 0; }
static int win_focus(lua_State*) { SDL_RaiseWindow(G.window); return 0; }
static int win_fullscreen(lua_State* L) { G.cfg.window.fullscreen = lua_toboolean(L, 1); SDL_SetWindowFullscreen(G.window, G.cfg.window.fullscreen); return 0; }
static int win_close(lua_State*) { G.running = false; return 0; }
static int win_setDraggable(lua_State* L) { G.cfg.window.draggable = lua_toboolean(L, 1); EnableHitTest(); return 0; }
static HitRect ReadRect(lua_State* L) {
    return {(float)luaL_checknumber(L, 1), (float)luaL_checknumber(L, 2), (float)luaL_checknumber(L, 3), (float)luaL_checknumber(L, 4)};
}
static int win_addDragArea(lua_State* L) { G.dragRects.push_back(ReadRect(L)); EnableHitTest(); return 0; }
static int win_addNoDragArea(lua_State* L) { G.noDragRects.push_back(ReadRect(L)); return 0; }
static int win_clearDragAreas(lua_State*) { G.dragRects.clear(); G.noDragRects.clear(); return 0; }
static int win_displays(lua_State* L) {
    int count = 0;
    SDL_DisplayID* ids = SDL_GetDisplays(&count);
    lua_createtable(L, count, 0);
    for (int i = 0; i < count; i++) {
        SDL_Rect b{};
        SDL_GetDisplayBounds(ids[i], &b);
        lua_createtable(L, 0, 5);
        lua_pushinteger(L, b.x); lua_setfield(L, -2, "x");
        lua_pushinteger(L, b.y); lua_setfield(L, -2, "y");
        lua_pushinteger(L, b.w); lua_setfield(L, -2, "w");
        lua_pushinteger(L, b.h); lua_setfield(L, -2, "h");
        const char* n = SDL_GetDisplayName(ids[i]);
        lua_pushstring(L, n ? n : "Display"); lua_setfield(L, -2, "name");
        // the part not covered by the taskbar
        SDL_Rect u = b;
        SDL_GetDisplayUsableBounds(ids[i], &u);
        lua_createtable(L, 0, 4);
        lua_pushinteger(L, u.x); lua_setfield(L, -2, "x");
        lua_pushinteger(L, u.y); lua_setfield(L, -2, "y");
        lua_pushinteger(L, u.w); lua_setfield(L, -2, "w");
        lua_pushinteger(L, u.h); lua_setfield(L, -2, "h");
        lua_setfield(L, -2, "usable");
        lua_rawseti(L, -2, i + 1);
    }
    SDL_free(ids);
    return 1;
}
static int win_moveToDisplay(lua_State* L) {
    int index = (int)luaL_checkinteger(L, 1);
    int count = 0;
    SDL_DisplayID* ids = SDL_GetDisplays(&count);
    if (ids && index >= 1 && index <= count) {
        SDL_Rect b{};
        SDL_GetDisplayUsableBounds(ids[index - 1], &b);
        int w, h;
        SDL_GetWindowSize(G.window, &w, &h);
        int x = lua_isnumber(L, 2) ? b.x + (int)lua_tointeger(L, 2) : b.x + (b.w - w) / 2;
        int y = lua_isnumber(L, 3) ? b.y + (int)lua_tointeger(L, 3) : b.y + (b.h - h) / 2;
        SDL_SetWindowPosition(G.window, x, y);
    }
    SDL_free(ids);
    return 0;
}

// ---------------------------------------------------------------- forge.input
static int in_isKeyDown(lua_State* L) {
    SDL_Keycode k = SDL_GetKeyFromName(luaL_checkstring(L, 1));
    SDL_Scancode sc = SDL_GetScancodeFromKey(k, nullptr);
    const bool* state = SDL_GetKeyboardState(nullptr);
    lua_pushboolean(L, sc != SDL_SCANCODE_UNKNOWN && state[sc]);
    return 1;
}
static int in_mouse(lua_State* L) {
    float x, y;
    SDL_GetMouseState(&x, &y);
    lua_pushnumber(L, x); lua_pushnumber(L, y);
    return 2;
}
// mouse position on the whole desktop (for dragging windows by hand)
static int in_globalMouse(lua_State* L) {
    float x, y;
    SDL_GetGlobalMouseState(&x, &y);
    lua_pushnumber(L, x); lua_pushnumber(L, y);
    return 2;
}
static int in_isMouseDown(lua_State* L) {
    int b = (int)luaL_optinteger(L, 1, 1);
    SDL_MouseButtonFlags f = SDL_GetMouseState(nullptr, nullptr);
    lua_pushboolean(L, (f & SDL_BUTTON_MASK(b)) != 0);
    return 1;
}

// per-frame input (what happened since the last frame)
static int in_pressed(lua_State* L) {
    std::string k = luaL_checkstring(L, 1);
    for (auto& c : k) c = (char)SDL_tolower((unsigned char)c);
    bool hit = false;
    for (auto& p : G.keysPressed) if (p == k) { hit = true; break; }
    lua_pushboolean(L, hit);
    return 1;
}
static int in_keysPressed(lua_State* L) {
    lua_createtable(L, (int)G.keysPressed.size(), 0);
    for (size_t i = 0; i < G.keysPressed.size(); i++) { lua_pushstring(L, G.keysPressed[i].c_str()); lua_rawseti(L, -2, (lua_Integer)i + 1); }
    return 1;
}
static int in_mousePressed(lua_State* L) { int b = (int)luaL_optinteger(L, 1, 1); lua_pushboolean(L, b >= 0 && b < 8 && G.mousePressed[b]); return 1; }
static int in_mouseReleased(lua_State* L) { int b = (int)luaL_optinteger(L, 1, 1); lua_pushboolean(L, b >= 0 && b < 8 && G.mouseReleased[b]); return 1; }
static int in_wheel(lua_State* L) { lua_pushnumber(L, G.wheelX); lua_pushnumber(L, G.wheelY); return 2; }
static int in_typed(lua_State* L) { lua_pushstring(L, G.typed.c_str()); return 1; }
static int in_ctrl(lua_State* L) { lua_pushboolean(L, (SDL_GetModState() & SDL_KMOD_CTRL) != 0); return 1; }
static int in_shift(lua_State* L) { lua_pushboolean(L, (SDL_GetModState() & SDL_KMOD_SHIFT) != 0); return 1; }
static int in_alt(lua_State* L) { lua_pushboolean(L, (SDL_GetModState() & SDL_KMOD_ALT) != 0); return 1; }

// forge.window.menu({ "Item", {label = "Pinned", checked = true}, "-", {label = "Off", disabled = true} })
// shows a native right-click menu at the mouse; returns the chosen item number or nil
static int win_menu(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
#ifdef _WIN32
    HMENU menu = CreatePopupMenu();
    lua_Integer n = luaL_len(L, 1);
    for (lua_Integer i = 1; i <= n; i++) {
        lua_rawgeti(L, 1, i);
        std::string label;
        bool checked = false, disabled = false;
        if (lua_isstring(L, -1)) label = lua_tostring(L, -1);
        else if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "label"); if (lua_isstring(L, -1)) label = lua_tostring(L, -1); lua_pop(L, 1);
            lua_getfield(L, -1, "checked"); checked = lua_toboolean(L, -1); lua_pop(L, 1);
            lua_getfield(L, -1, "disabled"); disabled = lua_toboolean(L, -1); lua_pop(L, 1);
        }
        lua_pop(L, 1);
        if (label == "-") { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); continue; }
        int wlen = MultiByteToWideChar(CP_UTF8, 0, label.c_str(), -1, nullptr, 0);
        std::wstring w(wlen, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, label.c_str(), -1, w.data(), wlen);
        UINT flags = MF_STRING | (checked ? MF_CHECKED : 0) | (disabled ? MF_GRAYED : 0);
        AppendMenuW(menu, flags, (UINT_PTR)i, w.c_str());
    }
    POINT pt;
    GetCursorPos(&pt);
    HWND hwnd = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(G.window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
    if (hwnd) SetForegroundWindow(hwnd);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
    ClearFrameInput();   // the menu swallowed the mouse; don't let the click leak into the app
    if (cmd > 0) { lua_pushinteger(L, cmd); return 1; }
#endif
    lua_pushnil(L);
    return 1;
}

// forge.window.cursor("arrow" | "hand" | "text" | "move" | "resize_h" | "resize_v" | "wait" | "crosshair" | "no")
static int win_cursor(lua_State* L) {
    std::string name = luaL_optstring(L, 1, "arrow");
    if (name == G.cursor) return 0;
    static std::unordered_map<std::string, SDL_Cursor*> cache;
    SDL_SystemCursor id = SDL_SYSTEM_CURSOR_DEFAULT;
    if (name == "hand") id = SDL_SYSTEM_CURSOR_POINTER;
    else if (name == "text") id = SDL_SYSTEM_CURSOR_TEXT;
    else if (name == "move") id = SDL_SYSTEM_CURSOR_MOVE;
    else if (name == "resize_h") id = SDL_SYSTEM_CURSOR_EW_RESIZE;
    else if (name == "resize_v") id = SDL_SYSTEM_CURSOR_NS_RESIZE;
    else if (name == "wait") id = SDL_SYSTEM_CURSOR_WAIT;
    else if (name == "crosshair") id = SDL_SYSTEM_CURSOR_CROSSHAIR;
    else if (name == "no") id = SDL_SYSTEM_CURSOR_NOT_ALLOWED;
    auto it = cache.find(name);
    SDL_Cursor* c = it != cache.end() ? it->second : (cache[name] = SDL_CreateSystemCursor(id));
    if (c) SDL_SetCursor(c);
    G.cursor = name;
    return 0;
}

// ---------------------------------------------------------------- forge.time
static int t_now(lua_State* L) { lua_pushnumber(L, G.time); return 1; }
static int t_delta(lua_State* L) { lua_pushnumber(L, G.dt); return 1; }
static int t_fps(lua_State* L) { lua_pushnumber(L, G.fps); return 1; }
static int t_frame(lua_State* L) { lua_pushinteger(L, G.frame); return 1; }
static int t_clock(lua_State* L) {
    const char* fmt = luaL_optstring(L, 1, "%H:%M:%S");
    char buf[256];
    time_t now = time(nullptr);
    strftime(buf, sizeof(buf), fmt, localtime(&now));
    lua_pushstring(L, buf);
    return 1;
}

// ---------------------------------------------------------------- forge.fs
static int fs_read(lua_State* L) {
    std::ifstream f(ResolvePath(luaL_checkstring(L, 1)), std::ios::binary);
    if (!f) { lua_pushnil(L); lua_pushstring(L, "file not found"); return 2; }
    std::stringstream ss; ss << f.rdbuf();
    std::string s = ss.str();
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
static int fs_writeImpl(lua_State* L, bool append) {
    fs::path p = ResolvePath(luaL_checkstring(L, 1));
    size_t len;
    const char* data = luaL_checklstring(L, 2, &len);
    std::error_code ec;
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
    if (!f) { lua_pushboolean(L, 0); return 1; }
    f.write(data, len);
    lua_pushboolean(L, 1);
    return 1;
}
static int fs_write(lua_State* L) { return fs_writeImpl(L, false); }
static int fs_append(lua_State* L) { return fs_writeImpl(L, true); }
static int fs_exists(lua_State* L) { std::error_code ec; lua_pushboolean(L, fs::exists(ResolvePath(luaL_checkstring(L, 1)), ec)); return 1; }
static int fs_mkdir(lua_State* L) { std::error_code ec; fs::create_directories(ResolvePath(luaL_checkstring(L, 1)), ec); lua_pushboolean(L, !ec); return 1; }
static int fs_list(lua_State* L) {
    lua_newtable(L);
    std::error_code ec;
    int i = 1;
    for (auto& e : fs::directory_iterator(ResolvePath(luaL_optstring(L, 1, ".")), ec)) {
        lua_createtable(L, 0, 2);
        lua_pushstring(L, PathU8(e.path().filename()).c_str()); lua_setfield(L, -2, "name");
        lua_pushboolean(L, e.is_directory(ec)); lua_setfield(L, -2, "dir");
        lua_rawseti(L, -2, i++);
    }
    return 1;
}
// forge.fs.info(path) -> { dir = bool, size = bytes, modified = seconds } or nil
static int fs_info(lua_State* L) {
    SDL_PathInfo info;
    std::string p = PathU8(ResolvePath(luaL_checkstring(L, 1)));
    if (!SDL_GetPathInfo(p.c_str(), &info)) { lua_pushnil(L); return 1; }
    lua_createtable(L, 0, 3);
    lua_pushboolean(L, info.type == SDL_PATHTYPE_DIRECTORY); lua_setfield(L, -2, "dir");
    lua_pushinteger(L, (lua_Integer)info.size); lua_setfield(L, -2, "size");
    lua_pushnumber(L, (double)info.modify_time / 1e9); lua_setfield(L, -2, "modified");
    return 1;
}
// forge.fs.readBase64(path) -> base64 text of a (binary) file, e.g. a PNG for an AI
static int fs_readBase64(lua_State* L) {
    size_t n = 0;
    void* data = SDL_LoadFile(PathU8(ResolvePath(luaL_checkstring(L, 1))).c_str(), &n);
    if (!data) { lua_pushnil(L); return 1; }
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const uint8_t* p = (const uint8_t*)data;
    std::string out;
    out.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)p[i] << 16 | (i + 1 < n ? (uint32_t)p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        out += T[(v >> 18) & 63];
        out += T[(v >> 12) & 63];
        out += i + 1 < n ? T[(v >> 6) & 63] : '=';
        out += i + 2 < n ? T[v & 63] : '=';
    }
    SDL_free(data);
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}
static int fs_saveDir(lua_State* L) { lua_pushstring(L, PathU8(ResolvePath("save:")).c_str()); return 1; }
static int fs_projectDir(lua_State* L) { lua_pushstring(L, PathU8(G.projectDir).c_str()); return 1; }

// ---------------------------------------------------------------- forge.sys
static int sys_openURL(lua_State* L) { lua_pushboolean(L, SDL_OpenURL(luaL_checkstring(L, 1))); return 1; }
static int sys_getClipboard(lua_State* L) { char* t = SDL_GetClipboardText(); lua_pushstring(L, t ? t : ""); SDL_free(t); return 1; }
static int sys_setClipboard(lua_State* L) { SDL_SetClipboardText(luaL_checkstring(L, 1)); return 0; }
static int sys_platform(lua_State* L) { lua_pushstring(L, SDL_GetPlatform()); return 1; }
static int sys_quit(lua_State*) { G.running = false; return 0; }

// ---- child processes (used by Forge Hub, widgets and launchers)
// On Windows programs are started directly with CREATE_NO_WINDOW, so console programs (PowerShell,
// cmd, curl...) never show a window - not even with Windows Terminal as the default console.
// Programs with their own windows (games, emulators, other Forge apps) are not affected.
#ifdef _WIN32
struct WinProc { HANDLE process = nullptr; DWORD pid = 0; };
static std::unordered_map<int, WinProc> gProcs;
static int gNextProc = 1;

static std::wstring WideOf(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
// one argument quoted the way Windows programs split their command line
static void AppendArg(std::wstring& cmd, const std::wstring& a) {
    if (!cmd.empty()) cmd += L' ';
    if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) { cmd += a; return; }
    cmd += L'"';
    for (size_t i = 0; ; i++) {
        size_t slashes = 0;
        while (i < a.size() && a[i] == L'\\') { i++; slashes++; }
        if (i == a.size()) { cmd.append(slashes * 2, L'\\'); break; }
        if (a[i] == L'"') { cmd.append(slashes * 2 + 1, L'\\'); cmd += L'"'; }
        else { cmd.append(slashes, L'\\'); cmd += a[i]; }
    }
    cmd += L'"';
}

// forge.sys.spawn({ "program", "arg", ... } [, { output = "file.txt", cwd = "folder" }]) -> id | nil, err
static int sys_spawn(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    std::wstring cmd;
    lua_Integer n = luaL_len(L, 1);
    for (lua_Integer i = 1; i <= n; i++) {
        lua_rawgeti(L, 1, i);
        AppendArg(cmd, WideOf(luaL_tolstring(L, -1, nullptr)));
        lua_pop(L, 2);
    }
    if (n < 1) return luaL_error(L, "spawn needs at least the program path");
    std::wstring cwd;
    HANDLE out = INVALID_HANDLE_VALUE;
    SECURITY_ATTRIBUTES sa{ sizeof sa, nullptr, TRUE };
    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "output");
        if (lua_isstring(L, -1)) {
            fs::path op = ResolvePath(lua_tostring(L, -1));
            std::error_code ec;
            fs::create_directories(op.parent_path(), ec);
            out = CreateFileW(op.wstring().c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        }
        lua_pop(L, 1);
        lua_getfield(L, 2, "cwd");
        if (lua_isstring(L, -1)) cwd = ResolvePath(lua_tostring(L, -1)).wstring();
        lua_pop(L, 1);
    }
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = nul;
    si.StartupInfo.hStdOutput = out != INVALID_HANDLE_VALUE ? out : nul;
    si.StartupInfo.hStdError = si.StartupInfo.hStdOutput;
    // only these handles go to the new program (not our network ports or files)
    HANDLE inherit[2] = { nul, si.StartupInfo.hStdOutput };
    DWORD inheritCount = inherit[0] == inherit[1] ? 1 : 2;
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<char> attrBuf(attrSize);
    si.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)attrBuf.data();
    bool attrs = InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &attrSize) &&
                 UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit,
                                           inheritCount * sizeof(HANDLE), nullptr, nullptr);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(L'\0');
    BOOL ok = CreateProcessW(nullptr, buf.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | (attrs ? EXTENDED_STARTUPINFO_PRESENT : 0),
                             nullptr, cwd.empty() ? nullptr : cwd.c_str(), attrs ? &si.StartupInfo : &si.StartupInfo, &pi);
    DWORD err = GetLastError();
    if (attrs) DeleteProcThreadAttributeList(si.lpAttributeList);
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        char msg[64];
        snprintf(msg, sizeof msg, "could not start the program (error %lu)", (unsigned long)err);
        lua_pushnil(L);
        lua_pushstring(L, msg);
        return 2;
    }
    CloseHandle(pi.hThread);
    int id = gNextProc++;
    gProcs[id] = WinProc{ pi.hProcess, pi.dwProcessId };
    lua_pushinteger(L, id);
    return 1;
}

static bool ProcDone(WinProc& p, int& code) {
    if (WaitForSingleObject(p.process, 0) != WAIT_OBJECT_0) return false;
    DWORD c = 0;
    GetExitCodeProcess(p.process, &c);
    code = (int)c;
    return true;
}

// forge.sys.status(id) -> "running" | "done", exitCode
static int sys_status(lua_State* L) {
    int id = (int)luaL_checkinteger(L, 1);
    auto it = gProcs.find(id);
    if (it == gProcs.end()) { lua_pushstring(L, "done"); lua_pushinteger(L, -1); return 2; }
    int code = 0;
    if (ProcDone(it->second, code)) {
        CloseHandle(it->second.process);
        gProcs.erase(it);
        lua_pushstring(L, "done");
        lua_pushinteger(L, code);
        return 2;
    }
    lua_pushstring(L, "running");
    return 1;
}

// forge.sys.wait(id [, timeoutSeconds]) -> exitCode, or nil, "timeout"
static int sys_wait(lua_State* L) {
    int id = (int)luaL_checkinteger(L, 1);
    double timeout = luaL_optnumber(L, 2, 120);
    auto it = gProcs.find(id);
    if (it == gProcs.end()) { lua_pushinteger(L, -1); return 1; }
    if (WaitForSingleObject(it->second.process, (DWORD)(timeout * 1000)) != WAIT_OBJECT_0) {
        lua_pushnil(L); lua_pushstring(L, "timeout"); return 2;
    }
    int code = 0;
    ProcDone(it->second, code);
    CloseHandle(it->second.process);
    gProcs.erase(it);
    lua_pushinteger(L, code);
    return 1;
}

// forge.sys.processId(id) -> the Windows process id of something started with spawn (or nil)
static int sys_processId(lua_State* L) {
    auto it = gProcs.find((int)luaL_checkinteger(L, 1));
    if (it == gProcs.end()) { lua_pushnil(L); return 1; }
    lua_pushinteger(L, (lua_Integer)it->second.pid);
    return 1;
}
#else
static std::unordered_map<int, SDL_Process*> gProcs;
static int gNextProc = 1;

// forge.sys.spawn({ "program", "arg", ... } [, { output = "file.txt", cwd = "folder" }]) -> id | nil, err
static int sys_spawn(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    std::vector<std::string> args;
    lua_Integer n = luaL_len(L, 1);
    for (lua_Integer i = 1; i <= n; i++) {
        lua_rawgeti(L, 1, i);
        args.push_back(luaL_tolstring(L, -1, nullptr));
        lua_pop(L, 2);
    }
    if (args.empty()) return luaL_error(L, "spawn needs at least the program path");
    std::vector<const char*> argv;
    for (auto& a : args) argv.push_back(a.c_str());
    argv.push_back(nullptr);

    SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void*)argv.data());
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_IOStream* out = nullptr;
    std::string cwd;
    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "output");
        if (lua_isstring(L, -1)) {
            fs::path op = ResolvePath(lua_tostring(L, -1));
            std::error_code ec;
            fs::create_directories(op.parent_path(), ec);
            out = SDL_IOFromFile(PathU8(op).c_str(), "wb");
        }
        lua_pop(L, 1);
        lua_getfield(L, 2, "cwd");
        if (lua_isstring(L, -1)) cwd = PathU8(ResolvePath(lua_tostring(L, -1)));
        lua_pop(L, 1);
    }
    if (out) {
        SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
        SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, out);
        SDL_SetBooleanProperty(p, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    } else {
        SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL);
        SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
    }
    if (!cwd.empty()) SDL_SetStringProperty(p, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, cwd.c_str());
    SDL_Process* proc = SDL_CreateProcessWithProperties(p);
    SDL_DestroyProperties(p);
    if (out) SDL_CloseIO(out);
    if (!proc) { lua_pushnil(L); lua_pushstring(L, SDL_GetError()); return 2; }
    int id = gNextProc++;
    gProcs[id] = proc;
    lua_pushinteger(L, id);
    return 1;
}

// forge.sys.status(id) -> "running" | "done", exitCode
static int sys_status(lua_State* L) {
    int id = (int)luaL_checkinteger(L, 1);
    auto it = gProcs.find(id);
    if (it == gProcs.end()) { lua_pushstring(L, "done"); lua_pushinteger(L, -1); return 2; }
    int code = 0;
    if (SDL_WaitProcess(it->second, false, &code)) {
        SDL_DestroyProcess(it->second);
        gProcs.erase(it);
        lua_pushstring(L, "done");
        lua_pushinteger(L, code);
        return 2;
    }
    lua_pushstring(L, "running");
    return 1;
}

// forge.sys.wait(id [, timeoutSeconds]) -> exitCode, or nil, "timeout"
static int sys_wait(lua_State* L) {
    int id = (int)luaL_checkinteger(L, 1);
    double timeout = luaL_optnumber(L, 2, 120);
    auto it = gProcs.find(id);
    if (it == gProcs.end()) { lua_pushinteger(L, -1); return 1; }
    Uint64 start = SDL_GetTicks();
    int code = 0;
    while (!SDL_WaitProcess(it->second, false, &code)) {
        if ((SDL_GetTicks() - start) / 1000.0 > timeout) { lua_pushnil(L); lua_pushstring(L, "timeout"); return 2; }
        SDL_Delay(20);
    }
    SDL_DestroyProcess(it->second);
    gProcs.erase(it);
    lua_pushinteger(L, code);
    return 1;
}
static int sys_processId(lua_State* L) { lua_pushnil(L); return 1; }
#endif
// forge.sys.memory() -> { total = bytes, free = bytes, used = bytes }
static int sys_memory(lua_State* L) {
    lua_Integer total = 0, avail = 0;
#ifdef _WIN32
    MEMORYSTATUSEX m;
    m.dwLength = sizeof m;
    if (GlobalMemoryStatusEx(&m)) { total = (lua_Integer)m.ullTotalPhys; avail = (lua_Integer)m.ullAvailPhys; }
#else
    total = (lua_Integer)SDL_GetSystemRAM() * 1024 * 1024;
#endif
    lua_createtable(L, 0, 3);
    lua_pushinteger(L, total); lua_setfield(L, -2, "total");
    lua_pushinteger(L, avail); lua_setfield(L, -2, "free");
    lua_pushinteger(L, total - avail); lua_setfield(L, -2, "used");
    return 1;
}

// forge.sys.env(name) -> value or nil;  forge.sys.env(name, value) sets it for this app and programs it starts
static int sys_env(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    if (lua_gettop(L) >= 2) {
        SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, luaL_checkstring(L, 2), true);
#ifdef _WIN32
        SetEnvironmentVariableA(name, lua_tostring(L, 2));
#endif
        return 0;
    }
    const char* v = SDL_getenv(name);
    if (v) lua_pushstring(L, v); else lua_pushnil(L);
    return 1;
}

// forge.sys.pid() -> this app's process id
static int sys_pid(lua_State* L) {
#ifdef _WIN32
    lua_pushinteger(L, (lua_Integer)GetCurrentProcessId());
#else
    lua_pushinteger(L, (lua_Integer)getpid());
#endif
    return 1;
}

static int sys_sleep(lua_State* L) { SDL_Delay((Uint32)(luaL_checknumber(L, 1) * 1000)); return 0; }

static int sys_kill(lua_State* L) {
    auto it = gProcs.find((int)luaL_checkinteger(L, 1));
#ifdef _WIN32
    if (it != gProcs.end()) TerminateProcess(it->second.process, 1);
#else
    if (it != gProcs.end()) SDL_KillProcess(it->second, true);
#endif
    return 0;
}

// ---- file dialogs (results arrive later; poll with forge.sys.dialogResult)
struct DialogJob {
    std::vector<std::string> names, patterns;
    std::vector<SDL_DialogFileFilter> filters;
    std::string defaultPath;
    bool done = false, cancelled = false;
    std::string path;
};
static std::mutex gDialogMutex;
static std::unordered_map<int, DialogJob*> gDialogs;
static int gNextDialog = 1;

static void SDLCALL DialogDone(void* user, const char* const* files, int) {
    std::lock_guard<std::mutex> lock(gDialogMutex);
    auto* job = (DialogJob*)user;
    if (files && files[0]) job->path = files[0];
    else job->cancelled = true;
    job->done = true;
}

static DialogJob* MakeDialogJob(lua_State* L) {
    auto* job = new DialogJob();
    if (lua_istable(L, 1)) {
        lua_Integer n = luaL_len(L, 1);
        for (lua_Integer i = 1; i <= n; i++) {
            lua_rawgeti(L, 1, i);
            if (lua_istable(L, -1)) {
                lua_getfield(L, -1, "name");
                job->names.push_back(lua_isstring(L, -1) ? lua_tostring(L, -1) : "Files");
                lua_pop(L, 1);
                lua_getfield(L, -1, "pattern");
                job->patterns.push_back(lua_isstring(L, -1) ? lua_tostring(L, -1) : "*");
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }
    }
    for (size_t i = 0; i < job->names.size(); i++) job->filters.push_back({job->names[i].c_str(), job->patterns[i].c_str()});
    if (lua_isstring(L, 2)) job->defaultPath = lua_tostring(L, 2);
    return job;
}

// forge.sys.openFile({ {name = "Models", pattern = "glb;gltf"} } [, startFolder]) -> id
static int sys_openFile(lua_State* L) {
    DialogJob* job = MakeDialogJob(L);
    int id = gNextDialog++;
    { std::lock_guard<std::mutex> lock(gDialogMutex); gDialogs[id] = job; }
    SDL_ShowOpenFileDialog(DialogDone, job, G.window, job->filters.empty() ? nullptr : job->filters.data(),
                           (int)job->filters.size(), job->defaultPath.empty() ? nullptr : job->defaultPath.c_str(), false);
    lua_pushinteger(L, id);
    return 1;
}
// forge.sys.saveFile(filters [, defaultPath]) -> id
static int sys_saveFile(lua_State* L) {
    DialogJob* job = MakeDialogJob(L);
    int id = gNextDialog++;
    { std::lock_guard<std::mutex> lock(gDialogMutex); gDialogs[id] = job; }
    SDL_ShowSaveFileDialog(DialogDone, job, G.window, job->filters.empty() ? nullptr : job->filters.data(),
                           (int)job->filters.size(), job->defaultPath.empty() ? nullptr : job->defaultPath.c_str());
    lua_pushinteger(L, id);
    return 1;
}
// forge.sys.dialogResult(id) -> "pending" | path | nil (cancelled)
static int sys_dialogResult(lua_State* L) {
    int id = (int)luaL_checkinteger(L, 1);
    std::lock_guard<std::mutex> lock(gDialogMutex);
    auto it = gDialogs.find(id);
    if (it == gDialogs.end()) { lua_pushnil(L); return 1; }
    DialogJob* job = it->second;
    if (!job->done) { lua_pushstring(L, "pending"); return 1; }
    if (job->cancelled) lua_pushnil(L);
    else lua_pushstring(L, job->path.c_str());
    delete job;
    gDialogs.erase(it);
    return 1;
}

// forge.sys.args() -> list of the arguments given after "--"
static int sys_args(lua_State* L) {
    lua_createtable(L, (int)G.args.size(), 0);
    for (size_t i = 0; i < G.args.size(); i++) { lua_pushstring(L, G.args[i].c_str()); lua_rawseti(L, -2, (lua_Integer)i + 1); }
    return 1;
}

// forge.sys.paths() -> { root, bin, forge, projects, workspace, templates }
static int sys_paths(lua_State* L) {
    fs::path root = ForgeRoot();
    const char* b = SDL_GetBasePath();
    fs::path bin = b ? U8Path(b) : fs::current_path();
    lua_createtable(L, 0, 6);
    lua_pushstring(L, PathU8(root).c_str()); lua_setfield(L, -2, "root");
    lua_pushstring(L, PathU8(bin).c_str()); lua_setfield(L, -2, "bin");
    lua_pushstring(L, PathU8(bin / "forge-app.exe").c_str()); lua_setfield(L, -2, "forge");
    lua_pushstring(L, PathU8(root / "projects").c_str()); lua_setfield(L, -2, "projects");
    lua_pushstring(L, PathU8(root / "templates").c_str()); lua_setfield(L, -2, "templates");
    lua_pushstring(L, PathU8(root.parent_path()).c_str()); lua_setfield(L, -2, "workspace");
    return 1;
}

// ---------------------------------------------------------------- logging
static int l_log(lua_State* L) {
    std::string out;
    int n = lua_gettop(L);
    for (int i = 1; i <= n; i++) {
        size_t len;
        const char* s = luaL_tolstring(L, i, &len);
        if (i > 1) out += "\t";
        out.append(s, len);
        lua_pop(L, 1);
    }
    Log("%s", out.c_str());
    return 0;
}

// ---------------------------------------------------------------- registration
static void AddLib(lua_State* L, const char* name, const luaL_Reg* fns) {
    lua_newtable(L);
    luaL_setfuncs(L, fns, 0);
    lua_setfield(L, -2, name);
}

void RegisterLuaApi(lua_State* L) {
    static const luaL_Reg gfx[] = {
        {"clear", gfx_clear}, {"color", gfx_color}, {"rect", gfx_rect}, {"circle", gfx_circle},
        {"line", gfx_line}, {"polygon", gfx_polygon}, {"text", gfx_text}, {"measure", gfx_measure},
        {"font", gfx_font}, {"fontSize", gfx_fontSize}, {"image", gfx_image}, {"imageSize", gfx_imageSize},
        {"clip", gfx_clip}, {"size", gfx_size}, {"screenshot", gfx_screenshot}, {"forget", gfx_forget}, {nullptr, nullptr}};
    static const luaL_Reg win[] = {
        {"getSize", win_getSize}, {"setSize", win_setSize}, {"getPosition", win_getPosition},
        {"setPosition", win_setPosition}, {"setTitle", win_setTitle}, {"setAlwaysOnTop", win_setAlwaysOnTop},
        {"setOpacity", win_setOpacity}, {"minimize", win_minimize}, {"maximize", win_maximize},
        {"restore", win_restore}, {"focus", win_focus}, {"fullscreen", win_fullscreen}, {"close", win_close},
        {"setDraggable", win_setDraggable}, {"addDragArea", win_addDragArea}, {"addNoDragArea", win_addNoDragArea},
        {"clearDragAreas", win_clearDragAreas}, {"displays", win_displays}, {"moveToDisplay", win_moveToDisplay},
        {"cursor", win_cursor}, {"menu", win_menu},
        {nullptr, nullptr}};
    static const luaL_Reg input[] = {
        {"isKeyDown", in_isKeyDown}, {"mouse", in_mouse}, {"isMouseDown", in_isMouseDown},
        {"pressed", in_pressed}, {"globalMouse", in_globalMouse}, {"keysPressed", in_keysPressed}, {"mousePressed", in_mousePressed},
        {"mouseReleased", in_mouseReleased}, {"wheel", in_wheel}, {"typed", in_typed},
        {"ctrl", in_ctrl}, {"shift", in_shift}, {"alt", in_alt}, {nullptr, nullptr}};
    static const luaL_Reg tm[] = {
        {"now", t_now}, {"delta", t_delta}, {"fps", t_fps}, {"frame", t_frame}, {"clock", t_clock}, {nullptr, nullptr}};
    static const luaL_Reg fsl[] = {
        {"read", fs_read}, {"write", fs_write}, {"append", fs_append}, {"exists", fs_exists},
        {"mkdir", fs_mkdir}, {"list", fs_list}, {"info", fs_info}, {"readBase64", fs_readBase64}, {"saveDir", fs_saveDir}, {"projectDir", fs_projectDir}, {nullptr, nullptr}};
    static const luaL_Reg sys[] = {
        {"openURL", sys_openURL}, {"getClipboard", sys_getClipboard}, {"setClipboard", sys_setClipboard},
        {"platform", sys_platform}, {"quit", sys_quit}, {"open", sys_openURL}, {"spawn", sys_spawn}, {"processId", sys_processId},
        {"status", sys_status}, {"kill", sys_kill}, {"wait", sys_wait}, {"sleep", sys_sleep}, {"paths", sys_paths}, {"args", sys_args},
        {"openFile", sys_openFile}, {"saveFile", sys_saveFile}, {"dialogResult", sys_dialogResult},
        {"memory", sys_memory}, {"env", sys_env}, {"pid", sys_pid}, {nullptr, nullptr}};

    lua_newtable(L);
    AddLib(L, "gfx", gfx);
    AddLib(L, "window", win);
    AddLib(L, "input", input);
    AddLib(L, "time", tm);
    AddLib(L, "fs", fsl);
    AddLib(L, "sys", sys);
    lua_pushcfunction(L, l_log); lua_setfield(L, -2, "log");
    lua_pushstring(L, FORGE_VERSION); lua_setfield(L, -2, "version");
    lua_setglobal(L, "forge");

    // forge.d3 only exists in 3D projects
    if (!G.is3D) {
        luaL_dostring(L, "forge.d3 = setmetatable({}, {__index = function() "
                         "error('3D is off for this project: add renderer = \\\"3d\\\" to project.lua', 2) end})");
    }

    // print() goes to the log too
    lua_pushcfunction(L, l_log);
    lua_setglobal(L, "print");
}
