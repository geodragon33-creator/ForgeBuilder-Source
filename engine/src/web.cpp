// forge.web - embedded web pages (Microsoft Edge WebView2) shown inside the app window.
//
//   local view = forge.web.create{ x = 0, y = 0, w = 800, h = 600, url = "https://example.com" }
//   view:navigate(url)        view:html(text)        view:eval("js code")
//   view:bounds(x, y, w, h)   view:visible(bool)     view:focus()     view:close()
//   view:messages()  -> list of strings the page sent with window.ipc.postMessage(text)
//                      (window.chrome.webview.postMessage works too)
//   view:status()    -> "starting" | "ready" | "failed", error text
//   forge.web.available() -> true, or false + reason
//
// Options for create: x, y, w, h (window coordinates), url or html, background ("#rrggbb" or
// "#rrggbbaa"; "#00000000" = see-through), dataDir (default save:webview), devtools (false),
// contextMenu (false), autoplay (true: videos may start with sound without a click),
// args (extra Chromium switches), hosts = { ["name.local"] = "C:\\folder", ... } (serve a
// folder as https://name.local/...), allow = { "site.com", ... } (the page may only go to https pages on
// these sites and their subdomains), popups ("browser" = open in the normal browser, "block"),
// downloads (true; false cancels them).
// Navigation: view:back(), view:canGoBack(), view:loading() -> busy, finishedCount, error text of the
// last page that failed to load (nil when it loaded).
// A web page is a real child window, so it always sits on top of what forge.gfx draws.
#include "forge.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include "WebView2.h"
#include <functional>
#include <map>
#include <memory>

namespace {

std::wstring W(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
std::string U(const wchar_t* w) {
    if (!w) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return std::string();
    std::string s(n - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

// A tiny COM object that forwards Invoke(...) to a C++ lambda (stands in for WRL's Callback).
template <class I, class... A>
struct Handler : I {
    std::function<HRESULT(A...)> fn;
    ULONG refs = 1;
    explicit Handler(std::function<HRESULT(A...)> f) : fn(std::move(f)) {}
    virtual ~Handler() {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (riid == IID_IUnknown || riid == __uuidof(I)) { *out = static_cast<I*>(this); AddRef(); return S_OK; }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = --refs; if (r == 0) delete this; return r; }
    HRESULT STDMETHODCALLTYPE Invoke(A... a) override { return fn(a...); }
};

using EnvDone = Handler<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, HRESULT, ICoreWebView2Environment*>;
using CtlDone = Handler<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, HRESULT, ICoreWebView2Controller*>;
using MsgHandler = Handler<ICoreWebView2WebMessageReceivedEventHandler, ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*>;
using NewWinHandler = Handler<ICoreWebView2NewWindowRequestedEventHandler, ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs*>;
using ScriptDone = Handler<ICoreWebView2ExecuteScriptCompletedHandler, HRESULT, LPCWSTR>;
using NavStartHandler = Handler<ICoreWebView2NavigationStartingEventHandler, ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs*>;
using NavDoneHandler = Handler<ICoreWebView2NavigationCompletedEventHandler, ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*>;
using DownloadHandler = Handler<ICoreWebView2DownloadStartingEventHandler, ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs*>;

struct View {
    int id = 0;
    bool closed = false;
    std::string state = "starting", error;
    ICoreWebView2Controller* ctl = nullptr;
    ICoreWebView2* web = nullptr;
    float x = 0, y = 0, w = 100, h = 100;
    bool shown = true;
    COREWEBVIEW2_COLOR bg{255, 255, 255, 255};
    bool devtools = false, contextMenu = false;
    std::vector<std::pair<std::string, std::string>> hosts;
    // things asked for before the page was ready
    std::string pendingUrl, pendingHtml;
    std::vector<std::string> pendingEval;
    std::vector<std::string> messages;
    std::string lastUrl;
    std::vector<std::string> allow;     // empty = any page
    bool blockPopups = false, downloads = true;
    bool busy = false;
    int finished = 0;
    std::string navError;
};

std::string Lower(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

// may the page go to this address? (only https pages on the allowed sites)
bool Allowed(const View& v, const std::string& url) {
    if (v.allow.empty()) return true;
    if (url == "about:blank" || url.rfind("about:blank#", 0) == 0 || url.rfind("data:", 0) == 0) return true;
    std::string u = Lower(url);
    if (u.rfind("https://", 0) != 0) {
        // the app's own folders (hosts) are fine too
        return false;
    }
    size_t start = 8, end = u.find_first_of("/?#", start);
    std::string host = u.substr(start, end == std::string::npos ? std::string::npos : end - start);
    if (host.empty() || host.find('@') != std::string::npos || host.find(':') != std::string::npos) return false;
    for (auto& h : v.hosts) if (host == Lower(h.first)) return true;
    for (auto& a : v.allow) {
        if (host == a) return true;
        if (host.size() > a.size() && host.compare(host.size() - a.size(), a.size(), a) == 0 &&
            host[host.size() - a.size() - 1] == '.') return true;
    }
    return false;
}

std::map<int, std::shared_ptr<View>> gViews;
int gNextView = 1;
ICoreWebView2Environment* gEnv = nullptr;
bool gEnvStarting = false;
std::string gEnvError;
std::vector<std::weak_ptr<View>> gWaiting;      // views waiting for the environment
bool gComReady = false;

HWND MainHwnd() {
    if (!G.window) return nullptr;
    return (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(G.window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
}

RECT PixelRect(const View& v) {
    float d = G.window ? SDL_GetWindowPixelDensity(G.window) : 1.0f;
    if (d <= 0) d = 1;
    RECT r;
    r.left = (LONG)(v.x * d);
    r.top = (LONG)(v.y * d);
    r.right = (LONG)((v.x + v.w) * d);
    r.bottom = (LONG)((v.y + v.h) * d);
    return r;
}

void Apply(View& v) {
    if (!v.ctl) return;
    v.ctl->put_Bounds(PixelRect(v));
    v.ctl->put_IsVisible(v.shown ? TRUE : FALSE);
}

void RunScript(View& v, const std::string& js) {
    if (!v.web) { v.pendingEval.push_back(js); return; }
    auto* done = new ScriptDone([](HRESULT, LPCWSTR) -> HRESULT { return S_OK; });
    v.web->ExecuteScript(W(js).c_str(), done);
    done->Release();
}

void Navigate(View& v, const std::string& url) {
    v.lastUrl = url;
    if (!v.web) { v.pendingUrl = url; v.pendingHtml.clear(); return; }
    v.web->Navigate(W(url).c_str());
}

void SetHtml(View& v, const std::string& html) {
    if (!v.web) { v.pendingHtml = html; v.pendingUrl.clear(); return; }
    v.web->NavigateToString(W(html).c_str());
}

void Fail(View& v, const std::string& why, HRESULT hr) {
    char buf[64];
    snprintf(buf, sizeof buf, " (0x%08lx)", (unsigned long)hr);
    v.state = "failed";
    v.error = why + buf;
    Log("web view %d: %s", v.id, v.error.c_str());
}

void MakeController(const std::shared_ptr<View>& sv) {
    HWND parent = MainHwnd();
    if (!parent) { Fail(*sv, "no window", E_FAIL); return; }
    std::weak_ptr<View> weak = sv;
    auto* done = new CtlDone([weak](HRESULT hr, ICoreWebView2Controller* ctl) -> HRESULT {
        auto v = weak.lock();
        if (!v || v->closed) { if (ctl) ctl->Close(); return S_OK; }
        if (FAILED(hr) || !ctl) { Fail(*v, "could not create the web view", hr); return S_OK; }
        v->ctl = ctl;
        ctl->AddRef();
        ctl->get_CoreWebView2(&v->web);
        if (!v->web) { Fail(*v, "web view has no page", E_FAIL); return S_OK; }
        // settings
        ICoreWebView2Settings* s = nullptr;
        if (SUCCEEDED(v->web->get_Settings(&s)) && s) {
            s->put_AreDevToolsEnabled(v->devtools ? TRUE : FALSE);
            s->put_AreDefaultContextMenusEnabled(v->contextMenu ? TRUE : FALSE);
            s->put_IsStatusBarEnabled(FALSE);
            s->put_IsZoomControlEnabled(FALSE);
            s->put_IsWebMessageEnabled(TRUE);
            s->Release();
        }
        ICoreWebView2Controller2* c2 = nullptr;
        if (SUCCEEDED(ctl->QueryInterface(__uuidof(ICoreWebView2Controller2), (void**)&c2)) && c2) {
            c2->put_DefaultBackgroundColor(v->bg);
            c2->Release();
        }
        // folders served as https://<host>/...
        if (!v->hosts.empty()) {
            ICoreWebView2_3* w3 = nullptr;
            if (SUCCEEDED(v->web->QueryInterface(__uuidof(ICoreWebView2_3), (void**)&w3)) && w3) {
                for (auto& h : v->hosts)
                    w3->SetVirtualHostNameToFolderMapping(W(h.first).c_str(), W(h.second).c_str(),
                                                          COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
                w3->Release();
            }
        }
        // window.ipc.postMessage(text) like other web-view toolkits, and chrome.webview.postMessage
        v->web->AddScriptToExecuteOnDocumentCreated(
            L"window.ipc = { postMessage: function (m) { window.chrome.webview.postMessage(String(m)); } };", nullptr);
        EventRegistrationToken tok;
        auto* onMsg = new MsgHandler([weak](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
            auto v = weak.lock();
            if (!v || !a) return S_OK;
            LPWSTR text = nullptr;
            if (SUCCEEDED(a->TryGetWebMessageAsString(&text)) && text) {
                v->messages.push_back(U(text));
                CoTaskMemFree(text);
            } else if (SUCCEEDED(a->get_WebMessageAsJson(&text)) && text) {
                v->messages.push_back(U(text));
                CoTaskMemFree(text);
            }
            return S_OK;
        });
        v->web->add_WebMessageReceived(onMsg, &tok);
        onMsg->Release();
        // links that want a new window open in the normal browser instead (or nowhere)
        auto* onNew = new NewWinHandler([weak](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT {
            if (!a) return S_OK;
            a->put_Handled(TRUE);
            auto v = weak.lock();
            if (!v || v->blockPopups) return S_OK;
            LPWSTR uri = nullptr;
            if (SUCCEEDED(a->get_Uri(&uri)) && uri) {
                std::string u = U(uri);
                CoTaskMemFree(uri);
                if (u.rfind("http", 0) == 0) SDL_OpenURL(u.c_str());
            }
            return S_OK;
        });
        v->web->add_NewWindowRequested(onNew, &tok);
        onNew->Release();
        auto* onStart = new NavStartHandler([weak](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) -> HRESULT {
            auto v = weak.lock();
            if (!v || !a) return S_OK;
            LPWSTR uri = nullptr;
            std::string u;
            if (SUCCEEDED(a->get_Uri(&uri)) && uri) { u = U(uri); CoTaskMemFree(uri); }
            if (!Allowed(*v, u)) { a->put_Cancel(TRUE); return S_OK; }
            v->busy = true;
            return S_OK;
        });
        v->web->add_NavigationStarting(onStart, &tok);
        onStart->Release();
        auto* onDone = new NavDoneHandler([weak](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* a) -> HRESULT {
            auto v = weak.lock();
            if (!v || !a) return S_OK;
            BOOL ok = TRUE;
            a->get_IsSuccess(&ok);
            COREWEBVIEW2_WEB_ERROR_STATUS st = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
            if (!ok) a->get_WebErrorStatus(&st);
            if (!ok && st == COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED) {
                v->busy = false;           // another page replaced it, or it was blocked
                return S_OK;
            }
            v->busy = false;
            v->finished++;
            if (ok) v->navError.clear();
            else {
                static const char* names[] = {"unknown error", "certificate name is wrong", "certificate expired",
                    "certificate error", "certificate revoked", "certificate is not valid", "server unreachable",
                    "timed out", "bad response", "connection aborted", "connection reset", "disconnected",
                    "can't connect", "site not found", "canceled", "redirect failed", "unexpected error",
                    "sign-in needed", "proxy sign-in needed"};
                int i = (int)st;
                v->navError = (i >= 0 && i < (int)(sizeof names / sizeof names[0])) ? names[i] : "error " + std::to_string(i);
            }
            return S_OK;
        });
        v->web->add_NavigationCompleted(onDone, &tok);
        onDone->Release();
        if (!v->downloads) {
            ICoreWebView2_4* w4 = nullptr;
            if (SUCCEEDED(v->web->QueryInterface(__uuidof(ICoreWebView2_4), (void**)&w4)) && w4) {
                auto* onDl = new DownloadHandler([](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* a) -> HRESULT {
                    if (a) { a->put_Cancel(TRUE); a->put_Handled(TRUE); }
                    return S_OK;
                });
                w4->add_DownloadStarting(onDl, &tok);
                onDl->Release();
                w4->Release();
            }
        }
        v->state = "ready";
        Apply(*v);
        if (!v->pendingHtml.empty()) { std::string t; t.swap(v->pendingHtml); SetHtml(*v, t); }
        else if (!v->pendingUrl.empty()) { std::string t; t.swap(v->pendingUrl); Navigate(*v, t); }
        auto evals = std::move(v->pendingEval);
        v->pendingEval.clear();
        for (auto& js : evals) RunScript(*v, js);
        return S_OK;
    });
    HRESULT hr = gEnv->CreateCoreWebView2Controller(parent, done);
    done->Release();
    if (FAILED(hr)) Fail(*sv, "could not start the web view", hr);
}

void StartEnvironment(const std::string& dataDir, const std::string& args) {
    if (gEnv || gEnvStarting) return;
    if (!gComReady) {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        gComReady = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
    }
    if (!args.empty()) SetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", W(args).c_str());
    std::error_code ec;
    fs::create_directories(U8Path(dataDir), ec);
    gEnvStarting = true;
    auto* done = new EnvDone([](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
        gEnvStarting = false;
        if (FAILED(hr) || !env) {
            char buf[160];
            snprintf(buf, sizeof buf, "the WebView2 Runtime (Microsoft Edge) is not available (0x%08lx)", (unsigned long)hr);
            gEnvError = buf;
            Log("web: %s", buf);
            for (auto& w : gWaiting) if (auto v = w.lock()) { v->state = "failed"; v->error = gEnvError; }
            gWaiting.clear();
            return S_OK;
        }
        gEnv = env;
        gEnv->AddRef();
        auto waiting = std::move(gWaiting);
        gWaiting.clear();
        for (auto& w : waiting) if (auto v = w.lock()) if (!v->closed) MakeController(v);
        return S_OK;
    });
    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, U8Path(dataDir).wstring().c_str(), nullptr, done);
    done->Release();
    if (FAILED(hr)) {
        gEnvStarting = false;
        char buf[160];
        snprintf(buf, sizeof buf, "could not start WebView2 (0x%08lx) - is Microsoft Edge WebView2 Runtime installed?", (unsigned long)hr);
        gEnvError = buf;
        Log("web: %s", buf);
    }
}

void CloseView(View& v) {
    if (v.closed) return;
    v.closed = true;
    if (v.web) { v.web->Release(); v.web = nullptr; }
    if (v.ctl) { v.ctl->Close(); v.ctl->Release(); v.ctl = nullptr; }
}

// ---------------------------------------------------------------- Lua
struct Ud { int id; };
const char* MT = "forge.WebView";

std::shared_ptr<View> Check(lua_State* L) {
    Ud* u = (Ud*)luaL_checkudata(L, 1, MT);
    auto it = gViews.find(u->id);
    if (it == gViews.end() || it->second->closed) return nullptr;
    return it->second;
}

COREWEBVIEW2_COLOR ParseColor(lua_State* L, int idx) {
    SDL_FColor c = ReadColor(L, idx, {1, 1, 1, 1});
    COREWEBVIEW2_COLOR o;
    o.A = (BYTE)(c.a * 255 + 0.5f);
    o.R = (BYTE)(c.r * 255 + 0.5f);
    o.G = (BYTE)(c.g * 255 + 0.5f);
    o.B = (BYTE)(c.b * 255 + 0.5f);
    // WebView2 only supports fully opaque or fully transparent backgrounds
    if (o.A != 0) o.A = 255;
    return o;
}

float NumField(lua_State* L, int t, const char* k, float def) {
    lua_getfield(L, t, k);
    float v = lua_isnumber(L, -1) ? (float)lua_tonumber(L, -1) : def;
    lua_pop(L, 1);
    return v;
}
bool BoolField(lua_State* L, int t, const char* k, bool def) {
    lua_getfield(L, t, k);
    bool v = lua_isnil(L, -1) ? def : lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    return v;
}
std::string StrField(lua_State* L, int t, const char* k) {
    lua_getfield(L, t, k);
    std::string v = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
    lua_pop(L, 1);
    return v;
}

int web_create(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    auto v = std::make_shared<View>();
    v->id = gNextView++;
    int ww = 0, wh = 0;
    if (G.window) SDL_GetWindowSize(G.window, &ww, &wh);
    v->x = NumField(L, 1, "x", 0);
    v->y = NumField(L, 1, "y", 0);
    v->w = NumField(L, 1, "w", (float)ww - v->x);
    v->h = NumField(L, 1, "h", (float)wh - v->y);
    v->shown = BoolField(L, 1, "visible", true);
    v->devtools = BoolField(L, 1, "devtools", false);
    v->contextMenu = BoolField(L, 1, "contextMenu", false);
    lua_getfield(L, 1, "background");
    if (!lua_isnil(L, -1)) v->bg = ParseColor(L, lua_gettop(L));
    lua_pop(L, 1);
    lua_getfield(L, 1, "hosts");
    if (lua_istable(L, -1)) {
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            if (lua_type(L, -2) == LUA_TSTRING && lua_isstring(L, -1))
                v->hosts.emplace_back(lua_tostring(L, -2), PathU8(ResolvePath(lua_tostring(L, -1))));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    lua_getfield(L, 1, "allow");
    if (lua_istable(L, -1)) {
        int n = (int)lua_rawlen(L, -1);
        for (int i = 1; i <= n; i++) {
            lua_rawgeti(L, -1, i);
            if (lua_isstring(L, -1)) {
                std::string h = Lower(lua_tostring(L, -1));
                if (h.rfind("www.", 0) == 0) h = h.substr(4);
                if (!h.empty()) v->allow.push_back(h);
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    v->blockPopups = StrField(L, 1, "popups") == "block";
    v->downloads = BoolField(L, 1, "downloads", true);
    v->pendingUrl = StrField(L, 1, "url");
    v->pendingHtml = StrField(L, 1, "html");
    if (!v->pendingHtml.empty()) v->pendingUrl.clear();
    std::string dataDir = StrField(L, 1, "dataDir");
    if (dataDir.empty()) dataDir = "save:webview";
    std::string args = StrField(L, 1, "args");
    if (BoolField(L, 1, "autoplay", true)) args = "--autoplay-policy=no-user-gesture-required " + args;
    gViews[v->id] = v;

    if (gEnv) MakeController(v);
    else if (!gEnvError.empty()) { v->state = "failed"; v->error = gEnvError; }
    else {
        gWaiting.push_back(v);
        StartEnvironment(PathU8(ResolvePath(dataDir)), args);
        if (!gEnvError.empty()) { v->state = "failed"; v->error = gEnvError; }
    }
    Ud* u = (Ud*)lua_newuserdatauv(L, sizeof(Ud), 0);
    u->id = v->id;
    luaL_setmetatable(L, MT);
    return 1;
}

int web_navigate(lua_State* L) { if (auto v = Check(L)) Navigate(*v, luaL_checkstring(L, 2)); return 0; }
int web_html(lua_State* L) { if (auto v = Check(L)) SetHtml(*v, luaL_checkstring(L, 2)); return 0; }
int web_eval(lua_State* L) { if (auto v = Check(L)) RunScript(*v, luaL_checkstring(L, 2)); return 0; }
int web_bounds(lua_State* L) {
    auto v = Check(L);
    if (!v) return 0;
    if (lua_gettop(L) >= 5) {
        v->x = (float)luaL_checknumber(L, 2); v->y = (float)luaL_checknumber(L, 3);
        v->w = (float)luaL_checknumber(L, 4); v->h = (float)luaL_checknumber(L, 5);
        Apply(*v);
    }
    lua_pushnumber(L, v->x); lua_pushnumber(L, v->y); lua_pushnumber(L, v->w); lua_pushnumber(L, v->h);
    return 4;
}
int web_visible(lua_State* L) {
    auto v = Check(L);
    if (!v) return 0;
    if (lua_gettop(L) >= 2) { v->shown = lua_toboolean(L, 2) != 0; Apply(*v); }
    lua_pushboolean(L, v->shown);
    return 1;
}
int web_focus(lua_State* L) {
    auto v = Check(L);
    if (v && v->ctl) v->ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    return 0;
}
int web_messages(lua_State* L) {
    auto v = Check(L);
    lua_newtable(L);
    if (!v) return 1;
    int i = 1;
    for (auto& m : v->messages) { lua_pushlstring(L, m.data(), m.size()); lua_rawseti(L, -2, i++); }
    v->messages.clear();
    return 1;
}
int web_status(lua_State* L) {
    Ud* u = (Ud*)luaL_checkudata(L, 1, MT);
    auto it = gViews.find(u->id);
    if (it == gViews.end() || it->second->closed) { lua_pushstring(L, "closed"); return 1; }
    lua_pushstring(L, it->second->state.c_str());
    lua_pushstring(L, it->second->error.c_str());
    return 2;
}
int web_url(lua_State* L) {
    auto v = Check(L);
    if (!v) { lua_pushnil(L); return 1; }
    if (v->web) {
        LPWSTR s = nullptr;
        if (SUCCEEDED(v->web->get_Source(&s)) && s) { lua_pushstring(L, U(s).c_str()); CoTaskMemFree(s); return 1; }
    }
    lua_pushstring(L, v->lastUrl.c_str());
    return 1;
}
int web_back(lua_State* L) {
    auto v = Check(L);
    BOOL can = FALSE;
    if (v && v->web && SUCCEEDED(v->web->get_CanGoBack(&can)) && can) v->web->GoBack();
    lua_pushboolean(L, can);
    return 1;
}
int web_canGoBack(lua_State* L) {
    auto v = Check(L);
    BOOL can = FALSE;
    if (v && v->web) v->web->get_CanGoBack(&can);
    lua_pushboolean(L, can);
    return 1;
}
int web_loading(lua_State* L) {
    auto v = Check(L);
    if (!v) { lua_pushboolean(L, 0); lua_pushinteger(L, 0); lua_pushnil(L); return 3; }
    lua_pushboolean(L, v->busy || v->state == "starting");
    lua_pushinteger(L, v->finished);
    if (v->navError.empty()) lua_pushnil(L); else lua_pushstring(L, v->navError.c_str());
    return 3;
}
int web_close(lua_State* L) {
    Ud* u = (Ud*)luaL_checkudata(L, 1, MT);
    auto it = gViews.find(u->id);
    if (it != gViews.end()) { CloseView(*it->second); gViews.erase(it); }
    return 0;
}
int web_available(lua_State* L) {
    LPWSTR ver = nullptr;
    HRESULT hr = GetAvailableCoreWebView2BrowserVersionString(nullptr, &ver);
    if (SUCCEEDED(hr) && ver) {
        lua_pushboolean(L, 1);
        lua_pushstring(L, U(ver).c_str());
        CoTaskMemFree(ver);
        return 2;
    }
    lua_pushboolean(L, 0);
    lua_pushstring(L, "Microsoft Edge WebView2 Runtime is not installed");
    return 2;
}

}  // namespace

void RegisterLuaWeb(lua_State* L) {
    static const luaL_Reg methods[] = {
        {"navigate", web_navigate}, {"html", web_html}, {"eval", web_eval}, {"bounds", web_bounds},
        {"visible", web_visible}, {"focus", web_focus}, {"messages", web_messages}, {"status", web_status},
        {"url", web_url}, {"close", web_close}, {"back", web_back}, {"canGoBack", web_canGoBack},
        {"loading", web_loading}, {nullptr, nullptr}};
    if (luaL_newmetatable(L, MT)) {
        lua_newtable(L);
        luaL_setfuncs(L, methods, 0);
        lua_setfield(L, -2, "__index");
    }
    lua_pop(L, 1);
    static const luaL_Reg fns[] = {{"create", web_create}, {"available", web_available}, {nullptr, nullptr}};
    lua_getglobal(L, "forge");
    lua_newtable(L);
    luaL_setfuncs(L, fns, 0);
    lua_setfield(L, -2, "web");
    lua_pop(L, 1);
}

// keeps pages in place when the window is resized or moved between screens
void Web_Update() {
    static float lastDensity = 0;
    float d = G.window ? SDL_GetWindowPixelDensity(G.window) : 1.0f;
    if (d != lastDensity) {
        lastDensity = d;
        for (auto& kv : gViews) Apply(*kv.second);
    }
    // popups such as <select> lists need to know when the window moved
    static int lastX = -99999, lastY = -99999;
    int x = 0, y = 0;
    if (G.window) SDL_GetWindowPosition(G.window, &x, &y);
    if (x != lastX || y != lastY) {
        lastX = x; lastY = y;
        for (auto& kv : gViews)
            if (kv.second->ctl) kv.second->ctl->NotifyParentWindowPositionChanged();
    }
}

// closes every page (scripts reloaded, or the app is quitting)
void Web_CloseAll() {
    for (auto& kv : gViews) CloseView(*kv.second);
    gViews.clear();
    gWaiting.clear();
}

void Web_Shutdown() {
    Web_CloseAll();
    if (gEnv) { gEnv->Release(); gEnv = nullptr; }
}

#else  // not Windows: forge.web reports that it is unavailable

static int web_unavailable(lua_State* L) {
    lua_pushboolean(L, 0);
    lua_pushstring(L, "web views need Windows (WebView2)");
    return 2;
}
static int web_create_none(lua_State* L) { return luaL_error(L, "forge.web needs Windows (WebView2)"); }
void RegisterLuaWeb(lua_State* L) {
    static const luaL_Reg fns[] = {{"create", web_create_none}, {"available", web_unavailable}, {nullptr, nullptr}};
    lua_getglobal(L, "forge");
    lua_newtable(L);
    luaL_setfuncs(L, fns, 0);
    lua_setfield(L, -2, "web");
    lua_pop(L, 1);
}
void Web_Update() {}
void Web_CloseAll() {}
void Web_Shutdown() {}
#endif
