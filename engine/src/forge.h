// Forge Builder engine - shared declarations
#pragma once
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <SDL3_image/SDL_image.h>
extern "C" {
#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"
}
#include <string>
#include <vector>
#include <unordered_map>
#include <filesystem>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <ctime>

namespace fs = std::filesystem;

#define FORGE_VERSION "0.1.0"

// UTF-8 <-> path helpers (Windows paths may contain non-ASCII characters)
inline fs::path U8Path(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
inline std::string PathU8(const fs::path& p) { auto u = p.u8string(); return std::string(u.begin(), u.end()); }

struct WindowConfig {
    std::string title = "Forge App";
    int width = 960, height = 540;
    int x = -1, y = -1;              // -1 = centered
    int display = 1;                 // 1 = primary display
    bool resizable = true;
    bool borderless = false;
    bool transparent = false;
    bool alwaysOnTop = false;
    bool skipTaskbar = false;
    bool fullscreen = false;
    bool draggable = false;          // whole window can be dragged (handy for widgets)
    float opacity = 1.0f;
    float minWidth = 0, minHeight = 0;
};

struct ProjectConfig {
    std::string name = "Untitled";
    std::string version = "1.0.0";
    std::string main = "main.lua";
    std::string icon = "icon.png";
    std::string font = "";           // default font file; empty = Segoe UI
    int fps = 0;                     // 0 = match monitor (vsync), otherwise frame cap
    std::string renderer = "2d";     // "2d" or "3d" (3D uses Filament)
    std::string backend = "opengl";  // 3D graphics API: "opengl" or "vulkan"
    WindowConfig window;
};

struct HitRect { float x, y, w, h; };

struct Engine {
    fs::path projectDir;
    fs::path logPath;
    ProjectConfig cfg;

    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    TTF_TextEngine* textEngine = nullptr;
    lua_State* L = nullptr;

    bool running = true;
    bool is3D = false;
    bool drew2D = false;              // something was drawn on the 2D layer this frame (3D mode)
    SDL_Surface* overlay = nullptr;   // 2D layer image in 3D mode
    std::string error;                // non-empty -> error screen is shown

    SDL_FColor color{1, 1, 1, 1};
    std::string fontPath;             // current font (empty = default)
    float fontSize = 16;
    std::unordered_map<std::string, TTF_Font*> fonts;
    std::unordered_map<std::string, SDL_Texture*> textures;

    std::vector<HitRect> dragRects;
    std::vector<HitRect> noDragRects;

    std::unordered_map<std::string, fs::file_time_type> watched;
    double watchTimer = 0;

    double time = 0;
    float dt = 0;
    float fps = 0;
    long long frame = 0;

    // input that happened during the current frame (cleared after each frame)
    std::vector<std::string> keysPressed;     // includes key repeats
    bool mousePressed[8] = {};
    bool mouseReleased[8] = {};
    float wheelX = 0, wheelY = 0;
    std::string typed;
    std::string cursor = "arrow";
    std::vector<std::string> args;    // extra arguments after "--" on the command line
    bool logToStderr = false;         // script / MCP mode: stdout is reserved for data

    // automation (used by "forge run --frames N --shot file.png")
    long long quitAfterFrames = -1;
    std::string autoShotPath;
    std::string pendingShot;
};

extern Engine G;

// runtime.cpp
void Log(const char* fmt, ...);
bool LoadProjectConfig(const fs::path& dir, ProjectConfig& out, std::string& err);
int RunProject(const fs::path& dir, long long frames, const std::string& shot);
int RunScript(const fs::path& file, const std::vector<std::string>& args);
fs::path ResolvePath(const std::string& p);
void SetError(const std::string& msg);
void ClearFrameInput();
void EnableHitTest();            // drag areas / borderless windows (runtime.cpp)

// lua_api.cpp
void RegisterLuaApi(lua_State* L);
SDL_FColor ReadColor(lua_State* L, int i, SDL_FColor def);
bool CallLua(const char* name, int nargs, int nresults);
bool HasCallback(const char* name);

// draw.cpp
void DrawRect(bool fill, float x, float y, float w, float h, float radius);
void DrawCircle(bool fill, float cx, float cy, float r);
void DrawLine(float x1, float y1, float x2, float y2, float width);
void DrawPolygon(bool fill, const std::vector<SDL_FPoint>& pts);
TTF_Font* GetFont(const std::string& path, float size);
SDL_Texture* GetTexture(const std::string& path);
void FDrawText(const std::string& s, float x, float y, float size, int wrapWidth, int align);
bool MeasureText(const std::string& s, float size, int wrapWidth, int& w, int& h);
void DrawImage(const std::string& path, float x, float y, float w, float h, float angle, float alpha);
void FreeDrawResources();
std::string DefaultFontPath();

// audio.cpp
void RegisterLuaAudio(lua_State* L);
void Audio_Update();
void Audio_StopAll();
void Audio_Shutdown();

// web.cpp (forge.web) and net.cpp (forge.net)
void RegisterLuaWeb(lua_State* L);
void Web_Update();
void Web_CloseAll();
void Web_Shutdown();
void RegisterLuaNet(lua_State* L);
void RegisterLuaExtras(lua_State* L);   // extras.cpp
void RegisterLuaDesktop(lua_State* L);  // desktop.cpp (tray, menus, hot keys)
void Desktop_Reset();
void Net_Update();
void Net_CloseAll();

// tools.cpp
int CmdNew(const std::string& name, const std::string& templ);
int CmdBuild(const fs::path& projectDir, const fs::path& outDir);
fs::path ForgeRoot();
bool SetExeIcon(const fs::path& exe, const fs::path& png, std::string& err);
