// Desktop features (added for TuneDeck 97):
//   forge.tray.show(iconPath, tooltip)   - an icon in the notification area (PNG or ICO)
//   forge.tray.menu(items)               - the menu shown when the icon is right-clicked (items as below)
//   forge.tray.hide()                    - remove the icon
//   forge.tray.events()                  - what happened since the last call: "click", "dblclick" or a menu item id
//   forge.window.popupMenu(items [, x, y]) -> id of the chosen item, or nil. Shown at the mouse (or at x, y
//        on the screen). items = { {id="play", text="Play"}, "-", {id="top", text="On top", checked=true},
//        {id="x", text="Greyed", enabled=false}, {text="More", items={...}} }
//   forge.sys.hotkey(name)               - a key that works even when the app isn't focused, e.g.
//        "MediaPlayPause", "MediaNextTrack", "MediaPreviousTrack", "MediaStop", "ctrl+alt+P", "F9".
//        Returns true if Windows gave it to us (another app may own it).
//   forge.sys.hotkeyEvents()             - names of the hot keys pressed since the last call
//   forge.sys.cursor()                   -> x, y, leftDown, rightDown (the mouse anywhere on the screen)
//   forge.window.hide(), forge.window.show([focus]), forge.window.isVisible()
//   forge.window.setToolWindow(bool [, noActivate]) - no taskbar button (and optionally never takes focus)
// Everything is removed when scripts reload or the app quits.
#include "forge.h"
#include <vector>
#include <string>
#include <map>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

namespace {

const UINT WM_TRAY = WM_APP + 41;
HWND gMsgWnd = nullptr;
UINT gTaskbarCreated = 0;
bool gTrayOn = false;
NOTIFYICONDATAW gNid{};
HICON gIcon = nullptr;
std::vector<std::string> gTrayEvents;
std::vector<std::string> gHotkeyEvents;
std::map<int, std::string> gHotkeys;     // id -> name
int gNextHotkey = 1;
int gTrayMenuRef = LUA_NOREF;             // Lua table of the tray menu items
lua_State* gTrayL = nullptr;

HWND MainHwnd() {
    if (!G.window) return nullptr;
    return (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(G.window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
}

std::wstring W(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

// ---------------------------------------------------------------- menus from Lua tables
struct MenuIds { std::vector<std::string> ids; };

HMENU BuildMenu(lua_State* L, int idx, MenuIds& out) {
    HMENU m = CreatePopupMenu();
    idx = lua_absindex(L, idx);
    int n = (int)lua_rawlen(L, idx);
    for (int i = 1; i <= n; i++) {
        lua_rawgeti(L, idx, i);
        if (lua_type(L, -1) == LUA_TSTRING) {
            AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        } else if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "text");
            std::wstring text = W(lua_isstring(L, -1) ? lua_tostring(L, -1) : "");
            lua_pop(L, 1);
            lua_getfield(L, -1, "enabled");
            bool enabled = lua_isnil(L, -1) || lua_toboolean(L, -1);
            lua_pop(L, 1);
            lua_getfield(L, -1, "checked");
            bool checked = lua_toboolean(L, -1) != 0;
            lua_pop(L, 1);
            lua_getfield(L, -1, "items");
            if (lua_istable(L, -1)) {
                HMENU sub = BuildMenu(L, -1, out);
                lua_pop(L, 1);
                AppendMenuW(m, MF_POPUP | (enabled ? 0 : MF_GRAYED), (UINT_PTR)sub, text.c_str());
            } else {
                lua_pop(L, 1);
                lua_getfield(L, -1, "id");
                std::string id = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
                lua_pop(L, 1);
                out.ids.push_back(id);
                UINT cmd = (UINT)out.ids.size();          // 1-based command id
                AppendMenuW(m, MF_STRING | (enabled ? 0 : MF_GRAYED) | (checked ? MF_CHECKED : 0), cmd, text.c_str());
            }
        }
        lua_pop(L, 1);
    }
    return m;
}

// shows a menu; returns the chosen id ("" = nothing)
std::string ShowMenu(lua_State* L, int idx, HWND owner, int x, int y) {
    MenuIds ids;
    HMENU m = BuildMenu(L, idx, ids);
    SetForegroundWindow(owner);
    UINT cmd = (UINT)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, x, y, 0, owner, nullptr);
    PostMessageW(owner, WM_NULL, 0, 0);
    DestroyMenu(m);
    if (cmd >= 1 && cmd <= ids.ids.size()) return ids.ids[cmd - 1];
    return "";
}

void AddTrayIcon() {
    if (!gTrayOn || !gMsgWnd) return;
    Shell_NotifyIconW(NIM_ADD, &gNid);
    gNid.uVersion = NOTIFYICON_VERSION;
    Shell_NotifyIconW(NIM_SETVERSION, &gNid);
}

LRESULT CALLBACK MsgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_TRAY) {
        switch (LOWORD(lp)) {
        case WM_LBUTTONUP: gTrayEvents.push_back("click"); break;
        case WM_LBUTTONDBLCLK: gTrayEvents.push_back("dblclick"); break;
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
            if (gTrayL && gTrayMenuRef != LUA_NOREF) {
                lua_rawgeti(gTrayL, LUA_REGISTRYINDEX, gTrayMenuRef);
                POINT p; GetCursorPos(&p);
                std::string id = ShowMenu(gTrayL, -1, h, p.x, p.y);
                lua_pop(gTrayL, 1);
                if (!id.empty()) gTrayEvents.push_back(id);
            }
            break;
        }
        return 0;
    }
    if (msg == WM_HOTKEY) {
        auto it = gHotkeys.find((int)wp);
        if (it != gHotkeys.end()) gHotkeyEvents.push_back(it->second);
        return 0;
    }
    if (gTaskbarCreated && msg == gTaskbarCreated) { AddTrayIcon(); return 0; }   // Explorer restarted
    return DefWindowProcW(h, msg, wp, lp);
}

bool EnsureMsgWindow() {
    if (gMsgWnd) return true;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc = MsgProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"ForgeDesktopMessages";
    RegisterClassW(&wc);       // fails harmlessly if already registered
    // a normal (never shown) window, so it also hears "TaskbarCreated"
    gMsgWnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"Forge", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    gTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    return gMsgWnd != nullptr;
}

HICON LoadIconFile(const std::string& path) {
    fs::path p = ResolvePath(path);
    std::string ext = PathU8(p.extension());
    for (auto& c : ext) c = (char)tolower((unsigned char)c);
    if (ext == ".ico") {
        return (HICON)LoadImageW(nullptr, p.wstring().c_str(), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON) * 2,
                                 GetSystemMetrics(SM_CYSMICON) * 2, LR_LOADFROMFILE);
    }
    SDL_Surface* raw = IMG_Load(PathU8(p).c_str());
    if (!raw) return nullptr;
    SDL_Surface* s = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_ARGB8888);
    SDL_DestroySurface(raw);
    if (!s) return nullptr;
    const int size = 32;
    SDL_Surface* sc = SDL_ScaleSurface(s, size, size, SDL_SCALEMODE_LINEAR);
    SDL_DestroySurface(s);
    if (!sc) return nullptr;
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof bi;
    bi.bV5Width = size;
    bi.bV5Height = -size;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000; bi.bV5GreenMask = 0x0000FF00; bi.bV5BlueMask = 0x000000FF; bi.bV5AlphaMask = 0xFF000000;
    void* bits = nullptr;
    HDC dc = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(dc, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    if (!color || !bits) { SDL_DestroySurface(sc); return nullptr; }
    for (int y = 0; y < size; y++)
        memcpy((char*)bits + y * size * 4, (char*)sc->pixels + y * sc->pitch, size * 4);
    SDL_DestroySurface(sc);
    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = color;
    ii.hbmMask = mask;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    return icon;
}

// ---------------------------------------------------------------- hot key names
bool ParseHotkey(const std::string& name, UINT& mods, UINT& vk) {
    mods = MOD_NOREPEAT;
    vk = 0;
    std::string s = name, part;
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    static const std::map<std::string, UINT> named = {
        {"mediaplaypause", VK_MEDIA_PLAY_PAUSE}, {"medianexttrack", VK_MEDIA_NEXT_TRACK},
        {"mediaprevioustrack", VK_MEDIA_PREV_TRACK}, {"mediastop", VK_MEDIA_STOP},
        {"volumeup", VK_VOLUME_UP}, {"volumedown", VK_VOLUME_DOWN}, {"volumemute", VK_VOLUME_MUTE},
        {"space", VK_SPACE}, {"enter", VK_RETURN}, {"escape", VK_ESCAPE}, {"tab", VK_TAB},
        {"left", VK_LEFT}, {"right", VK_RIGHT}, {"up", VK_UP}, {"down", VK_DOWN},
        {"home", VK_HOME}, {"end", VK_END}, {"pageup", VK_PRIOR}, {"pagedown", VK_NEXT},
        {"insert", VK_INSERT}, {"delete", VK_DELETE}, {"pause", VK_PAUSE}};
    size_t start = 0;
    while (start <= s.size()) {
        size_t plus = s.find('+', start);
        part = s.substr(start, plus == std::string::npos ? std::string::npos : plus - start);
        start = plus == std::string::npos ? s.size() + 1 : plus + 1;
        if (part == "ctrl" || part == "control") mods |= MOD_CONTROL;
        else if (part == "alt") mods |= MOD_ALT;
        else if (part == "shift") mods |= MOD_SHIFT;
        else if (part == "win" || part == "super") mods |= MOD_WIN;
        else if (named.count(part)) vk = named.at(part);
        else if (part.size() == 1 && ((part[0] >= 'a' && part[0] <= 'z') || (part[0] >= '0' && part[0] <= '9')))
            vk = (UINT)toupper((unsigned char)part[0]);
        else if (part.size() >= 2 && part[0] == 'f') {
            int n = atoi(part.c_str() + 1);
            if (n >= 1 && n <= 24) vk = VK_F1 + n - 1;
        }
    }
    return vk != 0;
}

// ---------------------------------------------------------------- Lua
int tray_show(lua_State* L) {
    std::string icon = luaL_checkstring(L, 1);
    std::string tip = luaL_optstring(L, 2, "");
    if (!EnsureMsgWindow()) { lua_pushboolean(L, 0); return 1; }
    HICON h = LoadIconFile(icon);
    if (!h) { lua_pushboolean(L, 0); lua_pushstring(L, "could not load the icon"); return 2; }
    if (gIcon) DestroyIcon(gIcon);
    gIcon = h;
    bool had = gTrayOn;
    gNid = NOTIFYICONDATAW{};
    gNid.cbSize = sizeof gNid;
    gNid.hWnd = gMsgWnd;
    gNid.uID = 1;
    gNid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    gNid.uCallbackMessage = WM_TRAY;
    gNid.hIcon = gIcon;
    std::wstring wt = W(tip);
    wcsncpy_s(gNid.szTip, wt.c_str(), _TRUNCATE);
    gTrayOn = true;
    if (had) Shell_NotifyIconW(NIM_MODIFY, &gNid); else AddTrayIcon();
    lua_pushboolean(L, 1);
    return 1;
}
int tray_hide(lua_State*) {
    if (gTrayOn) { Shell_NotifyIconW(NIM_DELETE, &gNid); gTrayOn = false; }
    return 0;
}
int tray_menu(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    if (gTrayMenuRef != LUA_NOREF && gTrayL) luaL_unref(gTrayL, LUA_REGISTRYINDEX, gTrayMenuRef);
    lua_pushvalue(L, 1);
    gTrayMenuRef = luaL_ref(L, LUA_REGISTRYINDEX);
    gTrayL = L;
    return 0;
}
int PushList(lua_State* L, std::vector<std::string>& list) {
    lua_createtable(L, (int)list.size(), 0);
    int i = 1;
    for (auto& e : list) { lua_pushstring(L, e.c_str()); lua_rawseti(L, -2, i++); }
    list.clear();
    return 1;
}
int tray_events(lua_State* L) { return PushList(L, gTrayEvents); }

int win_popupMenu(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    POINT p;
    GetCursorPos(&p);
    if (lua_isnumber(L, 2) && lua_isnumber(L, 3)) { p.x = (LONG)lua_tonumber(L, 2); p.y = (LONG)lua_tonumber(L, 3); }
    HWND owner = MainHwnd();
    if (!owner) { EnsureMsgWindow(); owner = gMsgWnd; }
    std::string id = ShowMenu(L, 1, owner, p.x, p.y);
    if (id.empty()) lua_pushnil(L); else lua_pushstring(L, id.c_str());
    return 1;
}

int sys_hotkey(lua_State* L) {
    std::string name = luaL_checkstring(L, 1);
    UINT mods, vk;
    if (!ParseHotkey(name, mods, vk) || !EnsureMsgWindow()) { lua_pushboolean(L, 0); return 1; }
    for (auto& kv : gHotkeys) if (kv.second == name) { lua_pushboolean(L, 1); return 1; }
    int id = gNextHotkey++;
    if (!RegisterHotKey(gMsgWnd, id, mods, vk)) { lua_pushboolean(L, 0); return 1; }
    gHotkeys[id] = name;
    lua_pushboolean(L, 1);
    return 1;
}
int sys_hotkeyEvents(lua_State* L) { return PushList(L, gHotkeyEvents); }

int sys_cursor(lua_State* L) {
    POINT p{};
    GetCursorPos(&p);
    // the primary button even when the mouse buttons are swapped
    bool swapped = GetSystemMetrics(SM_SWAPBUTTON) != 0;
    bool left = (GetAsyncKeyState(swapped ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
    bool right = (GetAsyncKeyState(swapped ? VK_LBUTTON : VK_RBUTTON) & 0x8000) != 0;
    lua_pushinteger(L, p.x);
    lua_pushinteger(L, p.y);
    lua_pushboolean(L, left);
    lua_pushboolean(L, right);
    return 4;
}

int win_hide(lua_State*) { if (G.window) SDL_HideWindow(G.window); return 0; }
int win_show(lua_State* L) {
    if (!G.window) return 0;
    SDL_ShowWindow(G.window);
    if (lua_isnone(L, 1) || lua_toboolean(L, 1)) {
        // only un-minimise: SDL_RestoreWindow would also shrink a maximised window
        if (SDL_GetWindowFlags(G.window) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(G.window);
        SDL_RaiseWindow(G.window);
        HWND h = MainHwnd();
        if (h) SetForegroundWindow(h);
    }
    return 0;
}
// forge.sys.allowForeground(): the app the user is using lets another Forge app bring
// its window to the front next (Windows otherwise only flashes it in the taskbar).
int sys_allowForeground(lua_State* L) {
    lua_pushboolean(L, AllowSetForegroundWindow(ASFW_ANY) != 0);
    return 1;
}
int win_isVisible(lua_State* L) {
    bool v = G.window && !(SDL_GetWindowFlags(G.window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED));
    lua_pushboolean(L, v);
    return 1;
}
int win_setToolWindow(lua_State* L) {
    HWND h = MainHwnd();
    if (!h) return 0;
    bool on = lua_toboolean(L, 1) != 0;
    bool noAct = lua_toboolean(L, 2) != 0;
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    LONG_PTR want = ex;
    if (on) want = (want | WS_EX_TOOLWINDOW) & ~(LONG_PTR)WS_EX_APPWINDOW;
    else want = want & ~(LONG_PTR)WS_EX_TOOLWINDOW;
    if (on && noAct) want |= WS_EX_NOACTIVATE; else want &= ~(LONG_PTR)WS_EX_NOACTIVATE;
    if (want != ex) {
        bool shown = IsWindowVisible(h) != 0;
        if (shown) ShowWindow(h, SW_HIDE);          // the taskbar only notices the change on show
        SetWindowLongPtrW(h, GWL_EXSTYLE, want);
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        if (shown) ShowWindow(h, SW_SHOWNOACTIVATE);
    }
    return 0;
}

void AddTo(lua_State* L, const char* lib, const luaL_Reg* fns) {
    lua_getglobal(L, "forge");
    lua_getfield(L, -1, lib);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_pushvalue(L, -1); lua_setfield(L, -3, lib); }
    luaL_setfuncs(L, fns, 0);
    lua_pop(L, 2);
}

}  // namespace

void Desktop_Reset() {
    if (gTrayOn) { Shell_NotifyIconW(NIM_DELETE, &gNid); gTrayOn = false; }
    if (gIcon) { DestroyIcon(gIcon); gIcon = nullptr; }
    for (auto& kv : gHotkeys) UnregisterHotKey(gMsgWnd, kv.first);
    gHotkeys.clear();
    gTrayEvents.clear();
    gHotkeyEvents.clear();
    gTrayMenuRef = LUA_NOREF;     // the old Lua state is gone (or about to be)
    gTrayL = nullptr;
}

void RegisterLuaDesktop(lua_State* L) {
    Desktop_Reset();
    static const luaL_Reg tray[] = {{"show", tray_show}, {"hide", tray_hide}, {"menu", tray_menu}, {"events", tray_events}, {nullptr, nullptr}};
    static const luaL_Reg win[] = {{"popupMenu", win_popupMenu}, {"hide", win_hide}, {"show", win_show},
                                   {"isVisible", win_isVisible}, {"setToolWindow", win_setToolWindow}, {nullptr, nullptr}};
    static const luaL_Reg sys[] = {{"hotkey", sys_hotkey}, {"hotkeyEvents", sys_hotkeyEvents}, {"cursor", sys_cursor},
                                   {"allowForeground", sys_allowForeground}, {nullptr, nullptr}};
    AddTo(L, "tray", tray);
    AddTo(L, "window", win);
    AddTo(L, "sys", sys);
}

#else  // other systems: harmless stand-ins

static int none(lua_State*) { return 0; }
static int emptyList(lua_State* L) { lua_newtable(L); return 1; }
static int falseFn(lua_State* L) { lua_pushboolean(L, 0); return 1; }
static int cursorFn(lua_State* L) {
    float x = 0, y = 0;
    SDL_MouseButtonFlags b = SDL_GetGlobalMouseState(&x, &y);
    lua_pushinteger(L, (lua_Integer)x); lua_pushinteger(L, (lua_Integer)y);
    lua_pushboolean(L, (b & SDL_BUTTON_LMASK) != 0); lua_pushboolean(L, (b & SDL_BUTTON_RMASK) != 0);
    return 4;
}
static int hideFn(lua_State*) { if (G.window) SDL_HideWindow(G.window); return 0; }
static int showFn(lua_State*) { if (G.window) { SDL_ShowWindow(G.window); SDL_RaiseWindow(G.window); } return 0; }
static int visFn(lua_State* L) { lua_pushboolean(L, G.window && !(SDL_GetWindowFlags(G.window) & SDL_WINDOW_HIDDEN)); return 1; }
static void AddTo(lua_State* L, const char* lib, const luaL_Reg* fns) {
    lua_getglobal(L, "forge");
    lua_getfield(L, -1, lib);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_pushvalue(L, -1); lua_setfield(L, -3, lib); }
    luaL_setfuncs(L, fns, 0);
    lua_pop(L, 2);
}
void Desktop_Reset() {}
void RegisterLuaDesktop(lua_State* L) {
    static const luaL_Reg tray[] = {{"show", falseFn}, {"hide", none}, {"menu", none}, {"events", emptyList}, {nullptr, nullptr}};
    static const luaL_Reg win[] = {{"popupMenu", none}, {"hide", hideFn}, {"show", showFn}, {"isVisible", visFn}, {"setToolWindow", none}, {nullptr, nullptr}};
    static const luaL_Reg sys[] = {{"hotkey", falseFn}, {"hotkeyEvents", emptyList}, {"cursor", cursorFn},
                                   {"allowForeground", falseFn}, {nullptr, nullptr}};
    AddTo(L, "tray", tray);
    AddTo(L, "window", win);
    AddTo(L, "sys", sys);
}
#endif
