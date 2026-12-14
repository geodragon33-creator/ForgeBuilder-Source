// Forge Builder engine - 2D drawing (shapes, text, images)
#include "forge.h"
#include <cmath>

static const float PI = 3.14159265358979f;

static SDL_Vertex V(float x, float y) {
    SDL_Vertex v;
    v.position = {x, y};
    v.color = G.color;
    v.tex_coord = {0, 0};
    return v;
}

// Fill a convex polygon as a triangle fan
static void FillConvex(const std::vector<SDL_FPoint>& pts) {
    if (pts.size() < 3) return;
    std::vector<SDL_Vertex> verts;
    verts.reserve((pts.size() - 2) * 3);
    for (size_t i = 1; i + 1 < pts.size(); i++) {
        verts.push_back(V(pts[0].x, pts[0].y));
        verts.push_back(V(pts[i].x, pts[i].y));
        verts.push_back(V(pts[i + 1].x, pts[i + 1].y));
    }
    SDL_RenderGeometry(G.renderer, nullptr, verts.data(), (int)verts.size(), nullptr, 0);
}

static void Outline(const std::vector<SDL_FPoint>& pts, bool closed) {
    std::vector<SDL_FPoint> p = pts;
    if (closed && !p.empty()) p.push_back(p[0]);
    SDL_RenderLines(G.renderer, p.data(), (int)p.size());
}

static void SetDrawColor() {
    SDL_SetRenderDrawColorFloat(G.renderer, G.color.r, G.color.g, G.color.b, G.color.a);
}

static std::vector<SDL_FPoint> RoundedRectPoints(float x, float y, float w, float h, float r) {
    std::vector<SDL_FPoint> pts;
    r = SDL_min(r, SDL_min(w, h) * 0.5f);
    int seg = SDL_max(3, (int)(r / 2));
    struct C { float cx, cy, a0; } corners[4] = {
        {x + w - r, y + r, -PI / 2}, {x + w - r, y + h - r, 0},
        {x + r, y + h - r, PI / 2}, {x + r, y + r, PI}};
    for (auto& c : corners)
        for (int i = 0; i <= seg; i++) {
            float a = c.a0 + (PI / 2) * i / seg;
            pts.push_back({c.cx + std::cos(a) * r, c.cy + std::sin(a) * r});
        }
    return pts;
}

void DrawRect(bool fill, float x, float y, float w, float h, float radius) {
    G.drew2D = true;
    SetDrawColor();
    if (radius <= 0.5f) {
        SDL_FRect r{x, y, w, h};
        if (fill) SDL_RenderFillRect(G.renderer, &r);
        else SDL_RenderRect(G.renderer, &r);
        return;
    }
    auto pts = RoundedRectPoints(x, y, w, h, radius);
    if (fill) FillConvex(pts);
    else Outline(pts, true);
}

void DrawCircle(bool fill, float cx, float cy, float r) {
    G.drew2D = true;
    SetDrawColor();
    int seg = SDL_clamp((int)(r * 1.5f), 16, 128);
    std::vector<SDL_FPoint> pts;
    for (int i = 0; i < seg; i++) {
        float a = 2 * PI * i / seg;
        pts.push_back({cx + std::cos(a) * r, cy + std::sin(a) * r});
    }
    if (fill) FillConvex(pts);
    else Outline(pts, true);
}

void DrawLine(float x1, float y1, float x2, float y2, float width) {
    G.drew2D = true;
    SetDrawColor();
    if (width <= 1.0f) {
        SDL_RenderLine(G.renderer, x1, y1, x2, y2);
        return;
    }
    float dx = x2 - x1, dy = y2 - y1;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len <= 0) return;
    float nx = -dy / len * width * 0.5f, ny = dx / len * width * 0.5f;
    FillConvex({{x1 + nx, y1 + ny}, {x2 + nx, y2 + ny}, {x2 - nx, y2 - ny}, {x1 - nx, y1 - ny}});
}

void DrawPolygon(bool fill, const std::vector<SDL_FPoint>& pts) {
    G.drew2D = true;
    SetDrawColor();
    if (fill) FillConvex(pts);
    else Outline(pts, true);
}

std::string DefaultFontPath() {
    if (!G.cfg.font.empty()) return PathU8(ResolvePath(G.cfg.font));
#ifdef _WIN32
    const char* windir = SDL_getenv("WINDIR");
    std::string base = windir ? windir : "C:\\Windows";
    return base + "\\Fonts\\segoeui.ttf";
#else
    return "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
#endif
}

TTF_Font* GetFont(const std::string& pathIn, float size) {
    std::string path = pathIn.empty() ? DefaultFontPath() : pathIn;
    std::string key = path + "@" + std::to_string((int)(size * 10));
    auto it = G.fonts.find(key);
    if (it != G.fonts.end()) return it->second;
    TTF_Font* f = TTF_OpenFont(path.c_str(), size);
    if (!f) {
        Log("Could not open font '%s': %s", path.c_str(), SDL_GetError());
        if (path != DefaultFontPath()) return GetFont("", size);
        return nullptr;
    }
    G.fonts[key] = f;
    return f;
}

// align: 0 = left, 1 = center, 2 = right (relative to x; uses wrapWidth if given)
void FDrawText(const std::string& s, float x, float y, float size, int wrapWidth, int align) {
    G.drew2D = true;
    if (s.empty()) return;
    TTF_Font* font = GetFont(G.fontPath, size);
    if (!font) {
        SetDrawColor();
        SDL_RenderDebugText(G.renderer, x, y, s.c_str());
        return;
    }
    TTF_Text* t = TTF_CreateText(G.textEngine, font, s.c_str(), s.size());
    if (!t) return;
    if (wrapWidth > 0) TTF_SetTextWrapWidth(t, wrapWidth);
    TTF_SetTextColorFloat(t, G.color.r, G.color.g, G.color.b, G.color.a);
    if (align != 0) {
        int w = 0, h = 0;
        TTF_GetTextSize(t, &w, &h);
        float box = wrapWidth > 0 ? (float)wrapWidth : 0.0f;
        if (align == 1) x = wrapWidth > 0 ? x + (box - w) / 2 : x - w / 2.0f;
        else if (align == 2) x = wrapWidth > 0 ? x + box - w : x - w;
    }
    // whole pixels: glyphs drawn between pixels look blurry and can lose a row at the bottom
    TTF_DrawRendererText(t, SDL_roundf(x), SDL_roundf(y));
    TTF_DestroyText(t);
}

bool MeasureText(const std::string& s, float size, int wrapWidth, int& w, int& h) {
    w = h = 0;
    TTF_Font* font = GetFont(G.fontPath, size);
    if (!font) return false;
    if (s.empty()) { h = TTF_GetFontHeight(font); return true; }
    if (wrapWidth > 0) return TTF_GetStringSizeWrapped(font, s.c_str(), s.size(), wrapWidth, &w, &h);
    return TTF_GetStringSize(font, s.c_str(), s.size(), &w, &h);
}

SDL_Texture* GetTexture(const std::string& path) {
    auto it = G.textures.find(path);
    if (it != G.textures.end()) return it->second;
    std::string full = PathU8(ResolvePath(path));
    SDL_Texture* tex = IMG_LoadTexture(G.renderer, full.c_str());
    if (!tex) Log("Could not load image '%s': %s", full.c_str(), SDL_GetError());
    G.textures[path] = tex; // cache failures too, so we don't retry every frame
    return tex;
}

void DrawImage(const std::string& path, float x, float y, float w, float h, float angle, float alpha) {
    G.drew2D = true;
    SDL_Texture* tex = GetTexture(path);
    if (!tex) return;
    float tw, th;
    SDL_GetTextureSize(tex, &tw, &th);
    if (w <= 0) w = tw;
    if (h <= 0) h = th;
    SDL_SetTextureColorModFloat(tex, G.color.r, G.color.g, G.color.b);
    SDL_SetTextureAlphaModFloat(tex, G.color.a * alpha);
    SDL_FRect dst{x, y, w, h};
    if (angle != 0) SDL_RenderTextureRotated(G.renderer, tex, nullptr, &dst, angle, nullptr, SDL_FLIP_NONE);
    else SDL_RenderTexture(G.renderer, tex, nullptr, &dst);
}

void FreeDrawResources() {
    for (auto& [k, t] : G.textures) if (t) SDL_DestroyTexture(t);
    G.textures.clear();
    for (auto& [k, f] : G.fonts) if (f) TTF_CloseFont(f);
    G.fonts.clear();
}
