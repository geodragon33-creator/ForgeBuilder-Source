// forge.net - plain TCP connections (non-blocking; check them every frame).
//
//   local server = forge.net.listen(47351)            -- or listen(port, "0.0.0.0") for the network
//   local conn = server:accept()                      -- a new client, or nil
//   local c = forge.net.connect("127.0.0.1", 47360)  -- connecting starts in the background
//   c:status()  -> "connecting" | "connected" | "closed" | "error", reason
//   c:send(text)                -- queued; sent in the background
//   c:sendFile(path [, offset [, length]])   -- streams a file (for big videos)
//   c:receive() -> text received so far ("" if none yet), or nil + "closed"
//   c:pending() -> bytes still waiting to be sent
//   c:finish()  -> close once everything queued has been sent;  c:close() closes at once
//   c:address() -> "ip:port" of the other side;  server:port(), server:close()
// All connections close when scripts reload.
#include "forge.h"
#include <deque>
#include <map>
#include <memory>
#include <cstdio>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET Sock;
#define BAD_SOCK INVALID_SOCKET
static int LastErr() { return WSAGetLastError(); }
static bool WouldBlock(int e) { return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEALREADY; }
static void CloseSock(Sock s) { closesocket(s); }
static void NonBlocking(Sock s) { u_long on = 1; ioctlsocket(s, FIONBIO, &on); }
#define MSG_NOSIGNAL 0
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
typedef int Sock;
#define BAD_SOCK (-1)
static int LastErr() { return errno; }
static bool WouldBlock(int e) { return e == EWOULDBLOCK || e == EAGAIN || e == EINPROGRESS || e == EALREADY; }
static void CloseSock(Sock s) { close(s); }
static void NonBlocking(Sock s) { fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK); }
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#endif

namespace {

struct Chunk {
    std::string data;          // bytes to send (when file is empty)
    std::string file;          // or: stream this file
    long long offset = 0, left = 0;
    size_t done = 0;           // bytes of data already sent
    FILE* fp = nullptr;
};

struct Conn {
    Sock s = BAD_SOCK;
    std::string state = "connecting", error, address;
    std::deque<Chunk> out;
    long long pendingBytes = 0;
    bool finishing = false;
};

struct Server {
    Sock s = BAD_SOCK;
    int port = 0;
};

std::map<int, std::shared_ptr<Conn>> gConns;
std::map<int, std::shared_ptr<Server>> gServers;
int gNextId = 1;
bool gNetReady = false;

void Startup() {
    if (gNetReady) return;
#ifdef _WIN32
    WSADATA d;
    WSAStartup(MAKEWORD(2, 2), &d);
#endif
    gNetReady = true;
}

std::string ErrText(int e) {
    char buf[64];
    snprintf(buf, sizeof buf, "socket error %d", e);
    return buf;
}

void Shut(Conn& c, const char* state) {
    if (c.s != BAD_SOCK) { CloseSock(c.s); c.s = BAD_SOCK; }
    for (auto& ch : c.out) if (ch.fp) fclose(ch.fp);
    c.out.clear();
    c.pendingBytes = 0;
    if (c.state != "error") c.state = state;
}

std::string AddrText(const sockaddr_storage& a) {
    char host[INET6_ADDRSTRLEN] = "?";
    int port = 0;
    if (a.ss_family == AF_INET) {
        auto* in = (const sockaddr_in*)&a;
        inet_ntop(AF_INET, (void*)&in->sin_addr, host, sizeof host);
        port = ntohs(in->sin_port);
    } else if (a.ss_family == AF_INET6) {
        auto* in = (const sockaddr_in6*)&a;
        inet_ntop(AF_INET6, (void*)&in->sin6_addr, host, sizeof host);
        port = ntohs(in->sin6_port);
    }
    return std::string(host) + ":" + std::to_string(port);
}

// sends as much as the socket takes right now (at most ~8 MB a frame per connection)
void Flush(Conn& c) {
    if (c.state != "connected") return;
    long long budget = 8 * 1024 * 1024;
    static char buf[256 * 1024];
    while (!c.out.empty() && budget > 0) {
        Chunk& ch = c.out.front();
        const char* p;
        size_t n;
        if (ch.file.empty()) {
            p = ch.data.data() + ch.done;
            n = ch.data.size() - ch.done;
        } else {
            if (!ch.fp) {
                ch.fp = fopen(ch.file.c_str(), "rb");
#ifdef _WIN32
                if (!ch.fp) ch.fp = _wfopen(U8Path(ch.file).wstring().c_str(), L"rb");
#endif
                if (!ch.fp) { c.pendingBytes -= ch.left; c.out.pop_front(); continue; }
#ifdef _WIN32
                _fseeki64(ch.fp, ch.offset, SEEK_SET);
#else
                fseeko(ch.fp, (off_t)ch.offset, SEEK_SET);
#endif
            }
            if (ch.left <= 0) { fclose(ch.fp); c.out.pop_front(); continue; }
            size_t want = (size_t)std::min<long long>(ch.left, (long long)sizeof buf);
            size_t got = fread(buf, 1, want, ch.fp);
            if (got == 0) { c.pendingBytes -= ch.left; fclose(ch.fp); c.out.pop_front(); continue; }
            p = buf;
            n = got;
        }
        if (n == 0) { c.out.pop_front(); continue; }
        int sent = (int)::send(c.s, p, (int)std::min<size_t>(n, 1 << 20), MSG_NOSIGNAL);
        if (sent < 0) {
            int e = LastErr();
            if (!ch.file.empty()) {   // put back what was read but not sent
#ifdef _WIN32
                _fseeki64(ch.fp, -(long long)n, SEEK_CUR);
#else
                fseeko(ch.fp, -(off_t)n, SEEK_CUR);
#endif
            }
            if (WouldBlock(e)) return;
            c.error = ErrText(e);
            Shut(c, "closed");
            return;
        }
        budget -= sent;
        c.pendingBytes -= sent;
        if (ch.file.empty()) {
            ch.done += sent;
            if (ch.done >= ch.data.size()) c.out.pop_front();
        } else {
            ch.left -= sent;
            ch.offset += sent;
            if ((size_t)sent < n) {
#ifdef _WIN32
                _fseeki64(ch.fp, -(long long)(n - sent), SEEK_CUR);
#else
                fseeko(ch.fp, -(off_t)(n - sent), SEEK_CUR);
#endif
                return;   // the socket is full
            }
        }
    }
}

void CheckConnecting(Conn& c) {
    if (c.state != "connecting") return;
    fd_set w, e;
    FD_ZERO(&w); FD_ZERO(&e);
    FD_SET(c.s, &w); FD_SET(c.s, &e);
    timeval tv{0, 0};
    int r = select((int)c.s + 1, nullptr, &w, &e, &tv);
    if (r <= 0) return;
    int err = 0;
    socklen_t len = sizeof err;
    getsockopt(c.s, SOL_SOCKET, SO_ERROR, (char*)&err, &len);
    if (err != 0 || FD_ISSET(c.s, &e)) {
        c.error = err ? ErrText(err) : "could not connect";
        Shut(c, "error");
        c.state = "error";
        return;
    }
    c.state = "connected";
}

// ---------------------------------------------------------------- Lua
struct Ud { int id; };
const char* CONN_MT = "forge.NetConnection";
const char* SERVER_MT = "forge.NetServer";

std::shared_ptr<Conn> GetConn(lua_State* L) {
    Ud* u = (Ud*)luaL_checkudata(L, 1, CONN_MT);
    auto it = gConns.find(u->id);
    return it == gConns.end() ? nullptr : it->second;
}

void PushConn(lua_State* L, std::shared_ptr<Conn> c) {
    int id = gNextId++;
    gConns[id] = std::move(c);
    Ud* u = (Ud*)lua_newuserdatauv(L, sizeof(Ud), 0);
    u->id = id;
    luaL_setmetatable(L, CONN_MT);
}

int net_listen(lua_State* L) {
    Startup();
    int port = (int)luaL_checkinteger(L, 1);
    const char* host = luaL_optstring(L, 2, "127.0.0.1");
    Sock s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == BAD_SOCK) { lua_pushnil(L); lua_pushstring(L, ErrText(LastErr()).c_str()); return 2; }
#ifdef _WIN32
    BOOL excl = TRUE;   // don't share the port with another program
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&excl, sizeof excl);
#else
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&one, sizeof one);
#endif
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    inet_pton(AF_INET, host, &a.sin_addr);
    if (bind(s, (sockaddr*)&a, sizeof a) != 0 || listen(s, 32) != 0) {
        int e = LastErr();
        CloseSock(s);
        lua_pushnil(L);
        lua_pushstring(L, ("port " + std::to_string(port) + " is busy (" + ErrText(e) + ")").c_str());
        return 2;
    }
    NonBlocking(s);
    sockaddr_in bound{};
    socklen_t bl = sizeof bound;
    getsockname(s, (sockaddr*)&bound, &bl);
    auto srv = std::make_shared<Server>();
    srv->s = s;
    srv->port = ntohs(bound.sin_port);
    int id = gNextId++;
    gServers[id] = srv;
    Ud* u = (Ud*)lua_newuserdatauv(L, sizeof(Ud), 0);
    u->id = id;
    luaL_setmetatable(L, SERVER_MT);
    return 1;
}

int net_connect(lua_State* L) {
    Startup();
    const char* host = luaL_checkstring(L, 1);
    std::string port = std::to_string(luaL_checkinteger(L, 2));
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port.c_str(), &hints, &res) != 0 || !res) {
        lua_pushnil(L);
        lua_pushstring(L, (std::string("unknown host ") + host).c_str());
        return 2;
    }
    Sock s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s == BAD_SOCK) { freeaddrinfo(res); lua_pushnil(L); lua_pushstring(L, ErrText(LastErr()).c_str()); return 2; }
    NonBlocking(s);
    auto c = std::make_shared<Conn>();
    c->s = s;
    c->address = std::string(host) + ":" + port;
    int r = ::connect(s, res->ai_addr, (int)res->ai_addrlen);
    freeaddrinfo(res);
    if (r == 0) c->state = "connected";
    else if (!WouldBlock(LastErr())) { c->error = ErrText(LastErr()); Shut(*c, "error"); c->state = "error"; }
    int one = 1;
    if (c->s != BAD_SOCK) setsockopt(c->s, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof one);
    PushConn(L, c);
    return 1;
}

int srv_accept(lua_State* L) {
    Ud* u = (Ud*)luaL_checkudata(L, 1, SERVER_MT);
    auto it = gServers.find(u->id);
    if (it == gServers.end() || it->second->s == BAD_SOCK) { lua_pushnil(L); return 1; }
    sockaddr_storage a{};
    socklen_t al = sizeof a;
    Sock s = accept(it->second->s, (sockaddr*)&a, &al);
    if (s == BAD_SOCK) { lua_pushnil(L); return 1; }
    NonBlocking(s);
    int one = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof one);
    auto c = std::make_shared<Conn>();
    c->s = s;
    c->state = "connected";
    c->address = AddrText(a);
    PushConn(L, c);
    return 1;
}
int srv_port(lua_State* L) {
    Ud* u = (Ud*)luaL_checkudata(L, 1, SERVER_MT);
    auto it = gServers.find(u->id);
    lua_pushinteger(L, it == gServers.end() ? 0 : it->second->port);
    return 1;
}
int srv_close(lua_State* L) {
    Ud* u = (Ud*)luaL_checkudata(L, 1, SERVER_MT);
    auto it = gServers.find(u->id);
    if (it != gServers.end()) {
        if (it->second->s != BAD_SOCK) CloseSock(it->second->s);
        gServers.erase(it);
    }
    return 0;
}

int conn_status(lua_State* L) {
    auto c = GetConn(L);
    if (!c) { lua_pushstring(L, "closed"); return 1; }
    CheckConnecting(*c);
    lua_pushstring(L, c->state.c_str());
    lua_pushstring(L, c->error.c_str());
    return 2;
}
int conn_send(lua_State* L) {
    auto c = GetConn(L);
    size_t n;
    const char* p = luaL_checklstring(L, 2, &n);
    if (!c || c->state == "closed" || c->state == "error" || c->finishing) { lua_pushnil(L); lua_pushstring(L, "closed"); return 2; }
    if (n) {
        Chunk ch;
        ch.data.assign(p, n);
        c->out.push_back(std::move(ch));
        c->pendingBytes += (long long)n;
        CheckConnecting(*c);
        Flush(*c);
    }
    lua_pushboolean(L, 1);
    return 1;
}
int conn_sendFile(lua_State* L) {
    auto c = GetConn(L);
    std::string path = PathU8(ResolvePath(luaL_checkstring(L, 2)));
    long long offset = (long long)luaL_optinteger(L, 3, 0);
    std::error_code ec;
    long long size = (long long)fs::file_size(U8Path(path), ec);
    if (ec) { lua_pushnil(L); lua_pushstring(L, "file not found"); return 2; }
    long long length = (long long)luaL_optinteger(L, 4, size - offset);
    if (offset < 0 || offset > size) offset = size;
    if (length > size - offset) length = size - offset;
    if (!c || c->state == "closed" || c->state == "error" || c->finishing) { lua_pushnil(L); lua_pushstring(L, "closed"); return 2; }
    Chunk ch;
    ch.file = path;
    ch.offset = offset;
    ch.left = length;
    c->out.push_back(std::move(ch));
    c->pendingBytes += length;
    Flush(*c);
    lua_pushboolean(L, 1);
    return 1;
}
int conn_receive(lua_State* L) {
    auto c = GetConn(L);
    if (!c) { lua_pushnil(L); lua_pushstring(L, "closed"); return 2; }
    CheckConnecting(*c);
    if (c->state == "connecting") { lua_pushstring(L, ""); return 1; }
    if (c->s == BAD_SOCK) { lua_pushnil(L); lua_pushstring(L, c->state == "error" ? c->error.c_str() : "closed"); return 2; }
    lua_Integer max = luaL_optinteger(L, 2, 1 << 20);
    std::string got;
    char buf[65536];
    while ((lua_Integer)got.size() < max) {
        int r = (int)recv(c->s, buf, (int)std::min<lua_Integer>(sizeof buf, max - (lua_Integer)got.size()), 0);
        if (r > 0) { got.append(buf, r); continue; }
        if (r == 0) {   // the other side closed
            if (got.empty()) { Shut(*c, "closed"); lua_pushnil(L); lua_pushstring(L, "closed"); return 2; }
            break;
        }
        int e = LastErr();
        if (!WouldBlock(e)) {
            if (got.empty()) { c->error = ErrText(e); Shut(*c, "closed"); lua_pushnil(L); lua_pushstring(L, "closed"); return 2; }
        }
        break;
    }
    lua_pushlstring(L, got.data(), got.size());
    return 1;
}
int conn_pending(lua_State* L) {
    auto c = GetConn(L);
    lua_pushinteger(L, c ? c->pendingBytes : 0);
    return 1;
}
int conn_finish(lua_State* L) {
    auto c = GetConn(L);
    if (c) { c->finishing = true; Flush(*c); }
    return 0;
}
int conn_close(lua_State* L) {
    Ud* u = (Ud*)luaL_checkudata(L, 1, CONN_MT);
    auto it = gConns.find(u->id);
    if (it != gConns.end()) { Shut(*it->second, "closed"); gConns.erase(it); }
    return 0;
}
int conn_address(lua_State* L) {
    auto c = GetConn(L);
    lua_pushstring(L, c ? c->address.c_str() : "");
    return 1;
}

}  // namespace

void RegisterLuaNet(lua_State* L) {
    static const luaL_Reg conn[] = {
        {"status", conn_status}, {"send", conn_send}, {"sendFile", conn_sendFile}, {"receive", conn_receive},
        {"pending", conn_pending}, {"finish", conn_finish}, {"close", conn_close}, {"address", conn_address},
        {nullptr, nullptr}};
    static const luaL_Reg srv[] = {{"accept", srv_accept}, {"port", srv_port}, {"close", srv_close}, {nullptr, nullptr}};
    if (luaL_newmetatable(L, CONN_MT)) { lua_newtable(L); luaL_setfuncs(L, conn, 0); lua_setfield(L, -2, "__index"); }
    lua_pop(L, 1);
    if (luaL_newmetatable(L, SERVER_MT)) { lua_newtable(L); luaL_setfuncs(L, srv, 0); lua_setfield(L, -2, "__index"); }
    lua_pop(L, 1);
    static const luaL_Reg fns[] = {{"listen", net_listen}, {"connect", net_connect}, {nullptr, nullptr}};
    lua_getglobal(L, "forge");
    lua_newtable(L);
    luaL_setfuncs(L, fns, 0);
    lua_setfield(L, -2, "net");
    lua_pop(L, 1);
}

// sends queued data and closes finished connections; called once a frame
void Net_Update() {
    for (auto it = gConns.begin(); it != gConns.end();) {
        Conn& c = *it->second;
        CheckConnecting(c);
        Flush(c);
        if (c.finishing && c.out.empty() && c.s != BAD_SOCK) Shut(c, "closed");
        // forget connections that are closed and finished (the script dropped them)
        if (c.s == BAD_SOCK && c.finishing) it = gConns.erase(it);
        else ++it;
    }
}

void Net_CloseAll() {
    for (auto& kv : gConns) Shut(*kv.second, "closed");
    gConns.clear();
    for (auto& kv : gServers) if (kv.second->s != BAD_SOCK) CloseSock(kv.second->s);
    gServers.clear();
}
