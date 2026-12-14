// Forge Builder engine - 3D renderer built on Google Filament
// The 3D scene is drawn by Filament. The normal 2D drawing (forge.gfx) is drawn into an
// overlay image on the CPU and composited on top, so text/UI work the same in 2D and 3D.
#include "forge.h"
#include "render3d.h"

#include <filament/Engine.h>
#include <filament/Renderer.h>
#include <filament/SwapChain.h>
#include <filament/View.h>
#include <filament/Scene.h>
#include <filament/Camera.h>
#include <filament/Viewport.h>
#include <filament/Skybox.h>
#include <filament/IndirectLight.h>
#include <filament/LightManager.h>
#include <filament/TransformManager.h>
#include <filament/RenderableManager.h>
#include <filament/VertexBuffer.h>
#include <filament/IndexBuffer.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <filament/ColorGrading.h>
#include <filament/ToneMapper.h>
#include <filament/Options.h>
#include <filament/Box.h>
#include <utils/EntityManager.h>
#include <math/mat4.h>
#include <math/vec3.h>
#include <math/vec4.h>
#include <gltfio/AssetLoader.h>
#include <gltfio/ResourceLoader.h>
#include <gltfio/FilamentAsset.h>
#include <gltfio/FilamentInstance.h>
#include <gltfio/Animator.h>
#include <gltfio/MaterialProvider.h>
#include <gltfio/TextureProvider.h>
#include <gltfio/materials/uberarchive.h>
#include <ktxreader/Ktx1Reader.h>
#include <image/Ktx1Bundle.h>
#include <geometry/SurfaceOrientation.h>

#include <cmath>
#include <vector>
#include <unordered_map>

using namespace filament;
using namespace filament::math;
using utils::Entity;
using utils::EntityManager;
namespace gltf = filament::gltfio;

SDL_FColor ReadColor(lua_State* L, int i, SDL_FColor def);   // lua_api.cpp

static const float D2R = 3.14159265358979f / 180.0f;

// ---------------------------------------------------------------- state
struct Obj3D {
    enum Kind { MODEL, MESH, LIGHT } kind = MESH;
    Entity root;
    gltf::FilamentAsset* asset = nullptr;
    VertexBuffer* vb = nullptr;
    IndexBuffer* ib = nullptr;
    MaterialInstance* mi = nullptr;
    Box box;
    bool visible = true;
    bool pickable = true;
    int anim = -1;
    float animTime = 0, animSpeed = 1;
    bool animLoop = true;
};

static struct R3D {
    filament::Engine* engine = nullptr;
    SwapChain* swap = nullptr;
    Renderer* renderer = nullptr;
    Scene* scene = nullptr;
    View* view = nullptr;
    Camera* camera = nullptr;
    Entity cameraEnt;

    Scene* uiScene = nullptr;
    View* uiView = nullptr;
    Camera* uiCamera = nullptr;
    Entity uiCamEnt, uiQuad;
    VertexBuffer* uiVB = nullptr;
    IndexBuffer* uiIB = nullptr;
    MaterialInstance* uiMI = nullptr;
    Texture* uiTex = nullptr;
    Texture* white = nullptr;          // 1x1 white texture for unused material texture slots

    gltf::MaterialProvider* materials = nullptr;
    gltf::AssetLoader* loader = nullptr;
    gltf::ResourceLoader* resLoader = nullptr;
    gltf::TextureProvider* stb = nullptr;
    gltf::TextureProvider* ktx2 = nullptr;

    IndirectLight* ibl = nullptr;
    Texture* iblTex = nullptr;
    Skybox* skybox = nullptr;
    Texture* skyTex = nullptr;
    Entity sun;
    ColorGrading* grading = nullptr;

    std::unordered_map<int, Obj3D> objs;
    int nextId = 1;
    int w = 1, h = 1;
    std::string pendingShot;

    double3 eye{0, 2, 6}, target{0, 0.5, 0};
    int vpX = 0, vpY = 0, vpW = 1, vpH = 1;   // 3D viewport inside the window (top-left origin)
    bool customVp = false;
    float fov = 50, nearP = 0.05f, farP = 2000;
} R;

// ---------------------------------------------------------------- helpers
static float SrgbToLinear(float c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}
static float3 LinColor(SDL_FColor c) { return {SrgbToLinear(c.r), SrgbToLinear(c.g), SrgbToLinear(c.b)}; }

static void SetParam(MaterialInstance* mi, const char* name, float v) {
    if (mi && mi->getMaterial()->hasParameter(name)) mi->setParameter(name, v);
}
static void SetParam(MaterialInstance* mi, const char* name, float3 v) {
    if (mi && mi->getMaterial()->hasParameter(name)) mi->setParameter(name, v);
}
static void SetParam(MaterialInstance* mi, const char* name, float4 v) {
    if (mi && mi->getMaterial()->hasParameter(name)) mi->setParameter(name, v);
}

static fs::path ExeDir() {
    const char* b = SDL_GetBasePath();
    return b ? U8Path(b) : fs::current_path();
}

static std::vector<uint8_t> ReadFileBytes(const fs::path& p) {
    std::vector<uint8_t> out;
    size_t n = 0;
    void* d = SDL_LoadFile(PathU8(p).c_str(), &n);
    if (d) { out.assign((uint8_t*)d, (uint8_t*)d + n); SDL_free(d); }
    return out;
}

static void FreeBuffer(void* buffer, size_t, void*) { free(buffer); }

template <typename T>
static void* CopyToHeap(const std::vector<T>& v) {
    void* p = malloc(v.size() * sizeof(T));
    memcpy(p, v.data(), v.size() * sizeof(T));
    return p;
}

// The glTF "ubershader" materials require every texture slot to be filled, even unused ones.
static void BindDummySamplers(MaterialInstance* mi, bool onlyClearCoat = false) {
    if (!mi) return;
    if (!R.white) {
        R.white = Texture::Builder().width(1).height(1).levels(1)
            .sampler(Texture::Sampler::SAMPLER_2D).format(Texture::InternalFormat::RGBA8).build(*R.engine);
        uint8_t* px = (uint8_t*)malloc(4);
        px[0] = px[1] = px[2] = px[3] = 255;
        R.white->setImage(*R.engine, 0,
            Texture::PixelBufferDescriptor(px, 4, Texture::Format::RGBA, Texture::Type::UBYTE, nullptr, FreeBuffer));
    }
    const Material* m = mi->getMaterial();
    size_t n = m->getParameterCount();
    std::vector<Material::ParameterInfo> infos(n);
    m->getParameters(infos.data(), n);
    TextureSampler s(TextureSampler::MinFilter::LINEAR, TextureSampler::MagFilter::LINEAR);
    for (auto& p : infos)
        if (p.isSampler && p.samplerType == Material::SamplerType::SAMPLER_2D)
            if (!onlyClearCoat || strncmp(p.name, "clearCoat", 9) == 0)
                mi->setParameter(p.name, R.white, s);
}

// Vertex buffer with everything the glTF materials expect: position, tangents, uv0, color, uv1
static VertexBuffer* MakeVertexBuffer(const std::vector<float3>& pos, const std::vector<short4>& tan,
                                      const std::vector<float2>& uv, const std::vector<uint32_t>* vcolors = nullptr) {
    size_t n = pos.size();
    std::vector<uint32_t> colors = vcolors ? *vcolors : std::vector<uint32_t>(n, 0xFFFFFFFFu);
    VertexBuffer* vb = VertexBuffer::Builder()
        .vertexCount((uint32_t)n).bufferCount(5)
        .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3)
        .attribute(VertexAttribute::TANGENTS, 1, VertexBuffer::AttributeType::SHORT4)
        .normalized(VertexAttribute::TANGENTS)
        .attribute(VertexAttribute::UV0, 2, VertexBuffer::AttributeType::FLOAT2)
        .attribute(VertexAttribute::COLOR, 3, VertexBuffer::AttributeType::UBYTE4)
        .normalized(VertexAttribute::COLOR)
        .attribute(VertexAttribute::UV1, 4, VertexBuffer::AttributeType::FLOAT2)
        .build(*R.engine);
    vb->setBufferAt(*R.engine, 0, VertexBuffer::BufferDescriptor(CopyToHeap(pos), n * sizeof(float3), FreeBuffer));
    vb->setBufferAt(*R.engine, 1, VertexBuffer::BufferDescriptor(CopyToHeap(tan), n * sizeof(short4), FreeBuffer));
    vb->setBufferAt(*R.engine, 2, VertexBuffer::BufferDescriptor(CopyToHeap(uv), n * sizeof(float2), FreeBuffer));
    vb->setBufferAt(*R.engine, 3, VertexBuffer::BufferDescriptor(CopyToHeap(colors), n * sizeof(uint32_t), FreeBuffer));
    vb->setBufferAt(*R.engine, 4, VertexBuffer::BufferDescriptor(CopyToHeap(uv), n * sizeof(float2), FreeBuffer));
    return vb;
}

// ---------------------------------------------------------------- environment (image based lighting)
static bool LoadEnvironment(const fs::path& iblPath, const fs::path& skyPath, float intensity) {
    auto iblBytes = ReadFileBytes(iblPath);
    if (iblBytes.empty()) { Log("3D: environment file not found: %s", PathU8(iblPath).c_str()); return false; }
    auto* bundle = new image::Ktx1Bundle(iblBytes.data(), (uint32_t)iblBytes.size());
    float3 sh[9];
    bool hasSH = bundle->getSphericalHarmonics(sh);
    Texture* tex = ktxreader::Ktx1Reader::createTexture(R.engine, bundle, false);   // takes ownership
    IndirectLight::Builder b;
    b.reflections(tex).intensity(intensity);
    if (hasSH) b.irradiance(3, sh);
    IndirectLight* ibl = b.build(*R.engine);
    R.scene->setIndirectLight(ibl);
    if (R.ibl) R.engine->destroy(R.ibl);
    if (R.iblTex) R.engine->destroy(R.iblTex);
    R.ibl = ibl;
    R.iblTex = tex;

    if (!skyPath.empty()) {
        auto skyBytes = ReadFileBytes(skyPath);
        if (!skyBytes.empty()) {
            auto* sb = new image::Ktx1Bundle(skyBytes.data(), (uint32_t)skyBytes.size());
            Texture* st = ktxreader::Ktx1Reader::createTexture(R.engine, sb, false);
            Skybox* sky = Skybox::Builder().environment(st).showSun(true).build(*R.engine);
            R.scene->setSkybox(sky);
            if (R.skybox) R.engine->destroy(R.skybox);
            if (R.skyTex) R.engine->destroy(R.skyTex);
            R.skybox = sky;
            R.skyTex = st;
        }
    }
    return true;
}

static void SetSkyColor(float r, float g, float b) {
    Skybox* sky = Skybox::Builder().color({SrgbToLinear(r), SrgbToLinear(g), SrgbToLinear(b), 1.0f}).build(*R.engine);
    R.scene->setSkybox(sky);
    if (R.skybox) R.engine->destroy(R.skybox);
    if (R.skyTex) R.engine->destroy(R.skyTex);
    R.skybox = sky;
    R.skyTex = nullptr;
}

static void LoadDefaultEnvironment() {
    fs::path dir = ExeDir() / "assets" / "ibl";
    LoadEnvironment(dir / "default_ibl.ktx", dir / "default_skybox.ktx", 30000.0f);
}

// ---------------------------------------------------------------- sun
static void MakeSun(float3 dir, float lux, float3 color, bool shadows) {
    auto& lm = R.engine->getLightManager();
    if (!R.sun.isNull()) {
        R.scene->remove(R.sun);
        lm.destroy(R.sun);
        EntityManager::get().destroy(R.sun);
    }
    R.sun = EntityManager::get().create();
    LightManager::Builder(LightManager::Type::SUN)
        .color(color)
        .intensity(lux)
        .direction(normalize(dir))
        .castShadows(shadows)
        .sunAngularRadius(1.9f)
        .sunHaloSize(10.0f)
        .sunHaloFalloff(80.0f)
        .build(*R.engine, R.sun);
    R.scene->addEntity(R.sun);
}

// ---------------------------------------------------------------- camera
static void ApplyViewport() {
    if (!R.customVp) { R.vpX = 0; R.vpY = 0; R.vpW = R.w; R.vpH = R.h; }
    R.vpW = SDL_max(1, SDL_min(R.vpW, R.w - R.vpX));
    R.vpH = SDL_max(1, SDL_min(R.vpH, R.h - R.vpY));
    R.view->setViewport({R.vpX, R.h - R.vpY - R.vpH, (uint32_t)R.vpW, (uint32_t)R.vpH});
}

static void ApplyCamera() {
    double aspect = R.vpH > 0 ? (double)R.vpW / R.vpH : 1.0;
    R.camera->setProjection(R.fov, aspect, R.nearP, R.farP, Camera::Fov::VERTICAL);
    R.camera->lookAt(R.eye, R.target, double3{0, 1, 0});
}

// ---------------------------------------------------------------- view settings
static ToneMapper* gToneMapper = nullptr;

static void SetToneMapping(const std::string& name, float exposure, float contrast, float saturation) {
    ToneMapper* tm;
    if (name == "aces") tm = new ACESToneMapper();
    else if (name == "aceslegacy") tm = new ACESLegacyToneMapper();
    else if (name == "filmic") tm = new FilmicToneMapper();
    else if (name == "neutral") tm = new PBRNeutralToneMapper();
    else if (name == "linear") tm = new LinearToneMapper();
    else tm = new AgxToneMapper();
    ColorGrading* cg = ColorGrading::Builder()
        .toneMapper(tm)
        .exposure(exposure)
        .contrast(contrast)
        .saturation(saturation)
        .build(*R.engine);
    R.view->setColorGrading(cg);
    if (R.grading) R.engine->destroy(R.grading);
    delete gToneMapper;
    gToneMapper = tm;
    R.grading = cg;
}

static void DefaultViewSettings() {
    R.view->setAntiAliasing(View::AntiAliasing::FXAA);
    R.view->setMultiSampleAntiAliasingOptions({.enabled = false});
    R.view->setTemporalAntiAliasingOptions({.enabled = false});
    AmbientOcclusionOptions ao;
    ao.enabled = true;
    ao.quality = QualityLevel::MEDIUM;
    R.view->setAmbientOcclusionOptions(ao);
    BloomOptions bloom;
    bloom.enabled = true;
    bloom.strength = 0.05f;
    R.view->setBloomOptions(bloom);
    R.view->setScreenSpaceReflectionsOptions({.enabled = false});
    FogOptions fog;
    fog.enabled = false;
    R.view->setFogOptions(fog);
    R.view->setShadowingEnabled(true);
    R.view->setShadowType(ShadowType::PCF);
    SetToneMapping("agx", 0.0f, 1.0f, 1.0f);
}

// ---------------------------------------------------------------- 2D overlay quad
static void BuildOverlay(int w, int h) {
    auto& rm = R.engine->getRenderableManager();
    if (!R.uiQuad.isNull()) {
        R.uiScene->remove(R.uiQuad);
        rm.destroy(R.uiQuad);
    } else {
        R.uiQuad = EntityManager::get().create();
    }
    if (R.uiVB) R.engine->destroy(R.uiVB);
    if (R.uiIB) R.engine->destroy(R.uiIB);
    if (R.uiTex) R.engine->destroy(R.uiTex);

    R.uiTex = Texture::Builder()
        .width((uint32_t)w).height((uint32_t)h).levels(1)
        .sampler(Texture::Sampler::SAMPLER_2D)
        .format(Texture::InternalFormat::RGBA8)
        .build(*R.engine);

    // quad in pixel space, y up (camera is orthographic 0..w, 0..h)
    float fw = (float)w, fh = (float)h;
    std::vector<float3> pos = {{0, fh, 0}, {0, 0, 0}, {fw, 0, 0}, {fw, fh, 0}};
    std::vector<float2> uv = {{0, 0}, {0, 1}, {1, 1}, {1, 0}};
    std::vector<short4> tan(4, short4{0, 0, 0, 32767});
    std::vector<uint16_t> idx = {0, 1, 2, 0, 2, 3};

    R.uiVB = MakeVertexBuffer(pos, tan, uv);
    R.uiIB = IndexBuffer::Builder().indexCount(6).bufferType(IndexBuffer::IndexType::USHORT).build(*R.engine);
    R.uiIB->setBuffer(*R.engine, IndexBuffer::BufferDescriptor(CopyToHeap(idx), idx.size() * sizeof(uint16_t), FreeBuffer));

    if (!R.uiMI) {
        gltf::MaterialKey key;
        memset(&key, 0, sizeof(key));
        key.unlit = true;
        key.doubleSided = true;
        key.alphaMode = gltf::AlphaMode::BLEND;
        key.hasBaseColorTexture = true;
        key.baseColorUV = 0;
        gltf::UvMap uvmap{};
        R.uiMI = R.materials->createMaterialInstance(&key, &uvmap, "forge_overlay");
        BindDummySamplers(R.uiMI);
        SetParam(R.uiMI, "baseColorFactor", float4{1, 1, 1, 1});
    }
    TextureSampler sampler(TextureSampler::MinFilter::NEAREST, TextureSampler::MagFilter::NEAREST);
    R.uiMI->setParameter("baseColorMap", R.uiTex, sampler);

    RenderableManager::Builder(1)
        .boundingBox({{fw / 2, fh / 2, 0}, {fw / 2, fh / 2, 1}})
        .material(0, R.uiMI)
        .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, R.uiVB, R.uiIB, 0, 6)
        .culling(false)
        .castShadows(false)
        .receiveShadows(false)
        .build(*R.engine, R.uiQuad);
    R.uiScene->addEntity(R.uiQuad);

    R.uiCamera->setProjection(Camera::Projection::ORTHO, 0.0, (double)w, 0.0, (double)h, -10.0, 10.0);
    R.uiView->setViewport({0, 0, (uint32_t)w, (uint32_t)h});
}

static void UploadOverlay() {
    SDL_Surface* src = G.overlay;
    if (!src || !R.uiTex) return;
    int w = src->w, h = src->h;
    if ((uint32_t)w != R.uiTex->getWidth() || (uint32_t)h != R.uiTex->getHeight()) return;
    size_t size = (size_t)w * h * 4;
    uint8_t* copy = (uint8_t*)malloc(size);
    for (int y = 0; y < h; y++) {
        const uint8_t* row = (const uint8_t*)src->pixels + (size_t)y * src->pitch;
        uint8_t* out = copy + (size_t)y * w * 4;
        memcpy(out, row, (size_t)w * 4);
        // the 2D layer is drawn premultiplied onto a transparent image; convert back to straight alpha
        for (int x = 0; x < w; x++) {
            uint8_t a = out[x * 4 + 3];
            if (a != 0 && a != 255) {
                for (int c = 0; c < 3; c++) {
                    int v = out[x * 4 + c] * 255 / a;
                    out[x * 4 + c] = (uint8_t)(v > 255 ? 255 : v);
                }
            }
        }
    }
    R.uiTex->setImage(*R.engine, 0,
        Texture::PixelBufferDescriptor(copy, size, Texture::Format::RGBA, Texture::Type::UBYTE, nullptr, FreeBuffer));
}

// ---------------------------------------------------------------- init / shutdown
bool R3D_Init(SDL_Window* window, const std::string& backend) {
    void* native = nullptr;
#ifdef _WIN32
    native = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#endif
    if (!native) { Log("3D: no native window handle (3D is supported on Windows)"); return false; }

    filament::Engine::Backend be = backend == "vulkan" ? filament::Engine::Backend::VULKAN : filament::Engine::Backend::OPENGL;
    R.engine = filament::Engine::create(be);
    if (!R.engine) { Log("3D: could not start Filament (%s)", backend.c_str()); return false; }
    Log("3D: Filament started (%s)", be == filament::Engine::Backend::VULKAN ? "vulkan" : "opengl");

    R.swap = R.engine->createSwapChain(native);
    R.renderer = R.engine->createRenderer();
    Renderer::ClearOptions co;
    co.clearColor = {0.0, 0.0, 0.0, 1.0};
    co.clear = true;
    co.discard = true;
    R.renderer->setClearOptions(co);

    R.scene = R.engine->createScene();
    R.view = R.engine->createView();
    R.cameraEnt = EntityManager::get().create();
    R.camera = R.engine->createCamera(R.cameraEnt);
    R.view->setScene(R.scene);
    R.view->setCamera(R.camera);

    R.uiScene = R.engine->createScene();
    R.uiView = R.engine->createView();
    R.uiCamEnt = EntityManager::get().create();
    R.uiCamera = R.engine->createCamera(R.uiCamEnt);
    R.uiView->setScene(R.uiScene);
    R.uiView->setCamera(R.uiCamera);
    R.uiView->setPostProcessingEnabled(false);
    R.uiView->setBlendMode(View::BlendMode::TRANSLUCENT);
    R.uiView->setShadowingEnabled(false);

    R.materials = gltf::createUbershaderProvider(R.engine, UBERARCHIVE_DEFAULT_DATA, UBERARCHIVE_DEFAULT_SIZE);
    gltf::AssetConfiguration ac{};
    ac.engine = R.engine;
    ac.materials = R.materials;
    R.loader = gltf::AssetLoader::create(ac);
    gltf::ResourceConfiguration rc{};
    rc.engine = R.engine;
    rc.normalizeSkinningWeights = true;
    R.resLoader = new gltf::ResourceLoader(rc);
    R.stb = gltf::createStbProvider(R.engine);
    R.ktx2 = gltf::createKtx2Provider(R.engine);
    R.resLoader->addTextureProvider("image/png", R.stb);
    R.resLoader->addTextureProvider("image/jpeg", R.stb);
    R.resLoader->addTextureProvider("image/ktx2", R.ktx2);

    int w, h;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    R3D_Resize(w, h);
    R3D_ResetScene();
    return true;
}

static void DestroyObj(Obj3D& o) {
    auto& rm = R.engine->getRenderableManager();
    auto& lm = R.engine->getLightManager();
    if (o.kind == Obj3D::MODEL && o.asset) {
        R.scene->removeEntities(o.asset->getEntities(), o.asset->getEntityCount());
        R.loader->destroyAsset(o.asset);
    } else if (o.kind == Obj3D::MESH) {
        R.scene->remove(o.root);
        rm.destroy(o.root);
        if (o.vb) R.engine->destroy(o.vb);
        if (o.ib) R.engine->destroy(o.ib);
        if (o.mi) R.engine->destroy(o.mi);
        R.engine->getTransformManager().destroy(o.root);
        EntityManager::get().destroy(o.root);
    } else if (o.kind == Obj3D::LIGHT) {
        R.scene->remove(o.root);
        lm.destroy(o.root);
        R.engine->getTransformManager().destroy(o.root);
        EntityManager::get().destroy(o.root);
    }
}

void R3D_ResetScene() {
    if (!R.engine) return;
    for (auto& [id, o] : R.objs) DestroyObj(o);
    R.objs.clear();
    R.eye = {0, 2, 6};
    R.target = {0, 0.5, 0};
    R.fov = 50; R.nearP = 0.05f; R.farP = 2000;
    ApplyCamera();
    R.camera->setExposure(16.0f, 1.0f / 125.0f, 100.0f);
    LoadDefaultEnvironment();
    MakeSun({0.4f, -1.0f, -0.6f}, 100000.0f, {1.0f, 0.97f, 0.92f}, true);
    DefaultViewSettings();
}

void R3D_Shutdown() {
    if (!R.engine) return;
    R.engine->flushAndWait();
    for (auto& [id, o] : R.objs) DestroyObj(o);
    R.objs.clear();
    auto& rm = R.engine->getRenderableManager();
    if (!R.uiQuad.isNull()) { rm.destroy(R.uiQuad); EntityManager::get().destroy(R.uiQuad); }
    if (R.uiMI) R.engine->destroy(R.uiMI);
    if (R.uiVB) R.engine->destroy(R.uiVB);
    if (R.uiIB) R.engine->destroy(R.uiIB);
    if (R.uiTex) R.engine->destroy(R.uiTex);
    if (R.white) R.engine->destroy(R.white);
    if (!R.sun.isNull()) { R.engine->getLightManager().destroy(R.sun); EntityManager::get().destroy(R.sun); }
    if (R.ibl) R.engine->destroy(R.ibl);
    if (R.iblTex) R.engine->destroy(R.iblTex);
    if (R.skybox) R.engine->destroy(R.skybox);
    if (R.skyTex) R.engine->destroy(R.skyTex);
    if (R.grading) R.engine->destroy(R.grading);
    delete gToneMapper; gToneMapper = nullptr;

    R.resLoader->asyncCancelLoad();
    delete R.resLoader;
    delete R.stb;
    delete R.ktx2;
    gltf::AssetLoader::destroy(&R.loader);
    R.materials->destroyMaterials();
    delete R.materials;

    R.engine->destroyCameraComponent(R.cameraEnt);
    R.engine->destroyCameraComponent(R.uiCamEnt);
    EntityManager::get().destroy(R.cameraEnt);
    EntityManager::get().destroy(R.uiCamEnt);
    R.engine->destroy(R.view);
    R.engine->destroy(R.uiView);
    R.engine->destroy(R.scene);
    R.engine->destroy(R.uiScene);
    R.engine->destroy(R.renderer);
    R.engine->destroy(R.swap);
    filament::Engine::destroy(&R.engine);
}

void R3D_Resize(int w, int h) {
    if (!R.engine || w <= 0 || h <= 0) return;
    R.w = w; R.h = h;
    ApplyViewport();
    ApplyCamera();
    BuildOverlay(w, h);
}

static float gBg[3] = {-1, -1, -1};
void R3D_SetBackground(float r, float g, float b, float) {
    if (!R.engine) return;
    if (gBg[0] == r && gBg[1] == g && gBg[2] == b && R.skyTex == nullptr && R.skybox) return;  // unchanged
    gBg[0] = r; gBg[1] = g; gBg[2] = b;
    SetSkyColor(r, g, b);
}

// ---------------------------------------------------------------- per frame
void R3D_Update(float dt) {
    if (!R.engine) return;
    for (auto& [id, o] : R.objs) {
        if (o.kind != Obj3D::MODEL || o.anim < 0 || !o.asset) continue;
        gltf::FilamentInstance* inst = o.asset->getInstance();
        if (!inst) continue;
        gltf::Animator* an = inst->getAnimator();
        if (!an || (size_t)o.anim >= an->getAnimationCount()) continue;
        float dur = an->getAnimationDuration(o.anim);
        o.animTime += dt * o.animSpeed;
        if (dur > 0) {
            if (o.animLoop) o.animTime = std::fmod(o.animTime, dur);
            else if (o.animTime > dur) o.animTime = dur;
        }
        an->applyAnimation(o.anim, o.animTime);
        an->updateBoneMatrices();
    }
}

struct ShotRequest { std::string path; int w, h; };

static void ShotDone(void* buffer, size_t, void* user) {
    auto* req = (ShotRequest*)user;
    uint8_t* px = (uint8_t*)buffer;
    for (size_t i = 0; i < (size_t)req->w * req->h; i++) px[i * 4 + 3] = 255;
    SDL_Surface* s = SDL_CreateSurfaceFrom(req->w, req->h, SDL_PIXELFORMAT_RGBA32, buffer, req->w * 4);
    if (s) {
        std::error_code ec;
        fs::create_directories(U8Path(req->path).parent_path(), ec);
        if (IMG_SavePNG(s, req->path.c_str())) Log("Screenshot saved: %s", req->path.c_str());
        else Log("Screenshot failed: %s", SDL_GetError());
        SDL_DestroySurface(s);
    }
    free(buffer);
    delete req;
}

void R3D_RequestScreenshot(const std::string& fullPath) { R.pendingShot = fullPath; }
bool R3D_ShotPending() { return !R.pendingShot.empty(); }

void R3D_Render(bool overlayUsed) {
    if (!R.engine || R.w <= 0 || R.h <= 0) return;
    if (overlayUsed) UploadOverlay();
    if (!R.renderer->beginFrame(R.swap)) return;   // frame skipped (GPU busy); try next frame
    R.renderer->render(R.view);
    if (overlayUsed) R.renderer->render(R.uiView);
    bool shot = false;
    if (!R.pendingShot.empty()) {
        auto* req = new ShotRequest{R.pendingShot, R.w, R.h};
        size_t size = (size_t)R.w * R.h * 4;
        void* buf = malloc(size);
        R.renderer->readPixels(0, 0, (uint32_t)R.w, (uint32_t)R.h,
            backend::PixelBufferDescriptor(buf, size, backend::PixelDataFormat::RGBA, backend::PixelDataType::UBYTE,
                                           nullptr, ShotDone, req));
        R.pendingShot.clear();
        shot = true;
    }
    R.renderer->endFrame();
    if (shot) {
        R.engine->flushAndWait();
        R.engine->pumpMessageQueues();
    }
}

// ---------------------------------------------------------------- meshes
static int AddMesh(const std::vector<float3>& pos, const std::vector<float3>& nrm,
                   const std::vector<float2>& uv, const std::vector<uint32_t>& idx,
                   const std::vector<uint32_t>* colors = nullptr, bool unlit = false) {
    size_t n = pos.size();
    std::vector<short4> quats(n);
    geometry::SurfaceOrientation* so = geometry::SurfaceOrientation::Builder()
        .vertexCount(n).normals(nrm.data()).build();
    so->getQuats(quats.data(), n);
    delete so;

    Obj3D o;
    o.kind = Obj3D::MESH;
    o.vb = MakeVertexBuffer(pos, quats, uv, colors);
    o.ib = IndexBuffer::Builder().indexCount((uint32_t)idx.size()).bufferType(IndexBuffer::IndexType::UINT).build(*R.engine);
    o.ib->setBuffer(*R.engine, IndexBuffer::BufferDescriptor(CopyToHeap(idx), idx.size() * sizeof(uint32_t), FreeBuffer));

    gltf::MaterialKey key;
    memset(&key, 0, sizeof(key));
    key.alphaMode = gltf::AlphaMode::OPAQUE;
    key.unlit = unlit;
    key.hasVertexColors = colors != nullptr;
    gltf::UvMap uvmap{};
    o.mi = R.materials->createMaterialInstance(&key, &uvmap, unlit ? "forge_unlit" : "forge_lit");
    BindDummySamplers(o.mi);
    SetParam(o.mi, "baseColorFactor", float4{0.8f, 0.8f, 0.8f, 1.0f});
    SetParam(o.mi, "metallicFactor", 0.0f);
    SetParam(o.mi, "roughnessFactor", 0.5f);
    SetParam(o.mi, "emissiveFactor", float3{0, 0, 0});

    float3 mn = pos[0], mx = pos[0];
    for (auto& p : pos) { mn = min(mn, p); mx = max(mx, p); }
    o.box = Box().set(mn, mx);

    o.root = EntityManager::get().create();
    RenderableManager::Builder(1)
        .boundingBox(o.box)
        .material(0, o.mi)
        .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, o.vb, o.ib, 0, idx.size())
        .castShadows(!unlit)
        .receiveShadows(!unlit)
        .build(*R.engine, o.root);
    R.engine->getTransformManager().create(o.root);
    R.scene->addEntity(o.root);
    int id = R.nextId++;
    R.objs[id] = o;
    return id;
}

// editor grid: thin coloured lines on the ground (unlit, no shadows, not pickable)
static uint32_t RGBA8(int r, int g, int b) { return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | 0xFF000000u; }
static int MakeGrid(float extent, float step) {
    std::vector<float3> pos, nrm;
    std::vector<float2> uv;
    std::vector<uint32_t> idx, col;
    const float y = 0.003f;
    auto quad = [&](float3 a, float3 b, float3 c, float3 d, uint32_t color) {
        uint32_t base = (uint32_t)pos.size();
        for (auto p : {a, b, c, d}) { pos.push_back(p); nrm.push_back({0, 1, 0}); uv.push_back({0, 0}); col.push_back(color); }
        idx.insert(idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    };
    int n = (int)(extent / step);
    for (int i = -n; i <= n; i++) {
        float v = i * step;
        bool axis = i == 0;
        bool major = (i % 5) == 0;
        float w = axis ? 0.025f : (major ? 0.014f : 0.008f);
        uint32_t cz = axis ? RGBA8(60, 110, 220) : (major ? RGBA8(105, 110, 122) : RGBA8(78, 82, 92));   // lines along Z
        uint32_t cx = axis ? RGBA8(210, 70, 70) : (major ? RGBA8(105, 110, 122) : RGBA8(78, 82, 92));    // lines along X
        quad({v - w, y, extent}, {v + w, y, extent}, {v + w, y, -extent}, {v - w, y, -extent}, cz);
        quad({-extent, y + 0.0005f, v + w}, {extent, y + 0.0005f, v + w}, {extent, y + 0.0005f, v - w}, {-extent, y + 0.0005f, v - w}, cx);
    }
    int id = AddMesh(pos, nrm, uv, idx, &col, true);
    R.objs[id].pickable = false;
    return id;
}

static int MakeBox(float w, float h, float d) {
    float x = w / 2, y = h / 2, z = d / 2;
    std::vector<float3> pos, nrm;
    std::vector<float2> uv;
    std::vector<uint32_t> idx;
    auto face = [&](float3 n, float3 u, float3 v, float3 c) {
        uint32_t base = (uint32_t)pos.size();
        float3 corners[4] = {c - u - v, c + u - v, c + u + v, c - u + v};
        float2 uvs[4] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
        for (int i = 0; i < 4; i++) { pos.push_back(corners[i]); nrm.push_back(n); uv.push_back(uvs[i]); }
        idx.insert(idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    };
    face({0, 0, 1}, {x, 0, 0}, {0, y, 0}, {0, 0, z});
    face({0, 0, -1}, {-x, 0, 0}, {0, y, 0}, {0, 0, -z});
    face({1, 0, 0}, {0, 0, -z}, {0, y, 0}, {x, 0, 0});
    face({-1, 0, 0}, {0, 0, z}, {0, y, 0}, {-x, 0, 0});
    face({0, 1, 0}, {x, 0, 0}, {0, 0, -z}, {0, y, 0});
    face({0, -1, 0}, {x, 0, 0}, {0, 0, z}, {0, -y, 0});
    return AddMesh(pos, nrm, uv, idx);
}

static int MakeSphere(float r, int seg) {
    seg = SDL_clamp(seg, 8, 256);
    int rings = seg / 2;
    std::vector<float3> pos, nrm;
    std::vector<float2> uv;
    std::vector<uint32_t> idx;
    for (int i = 0; i <= rings; i++) {
        float v = (float)i / rings;
        float phi = v * 3.14159265f;
        for (int j = 0; j <= seg; j++) {
            float u = (float)j / seg;
            float th = u * 2 * 3.14159265f;
            float3 n{std::sin(phi) * std::cos(th), std::cos(phi), std::sin(phi) * std::sin(th)};
            pos.push_back(n * r);
            nrm.push_back(n);
            uv.push_back({u, v});
        }
    }
    for (int i = 0; i < rings; i++)
        for (int j = 0; j < seg; j++) {
            uint32_t a = i * (seg + 1) + j, b = a + seg + 1;
            idx.insert(idx.end(), {a, a + 1, b, b, a + 1, b + 1});
        }
    return AddMesh(pos, nrm, uv, idx);
}

static int MakePlane(float w, float d) {
    float x = w / 2, z = d / 2;
    std::vector<float3> pos = {{-x, 0, z}, {x, 0, z}, {x, 0, -z}, {-x, 0, -z}};
    std::vector<float3> nrm(4, float3{0, 1, 0});
    std::vector<float2> uv = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    std::vector<uint32_t> idx = {0, 1, 2, 0, 2, 3};
    return AddMesh(pos, nrm, uv, idx);
}

static int MakeCylinder(float r, float h, int seg) {
    seg = SDL_clamp(seg, 6, 256);
    std::vector<float3> pos, nrm;
    std::vector<float2> uv;
    std::vector<uint32_t> idx;
    float y = h / 2;
    for (int j = 0; j <= seg; j++) {           // side
        float u = (float)j / seg, th = u * 2 * 3.14159265f;
        float3 n{std::cos(th), 0, std::sin(th)};
        pos.push_back({n.x * r, y, n.z * r}); nrm.push_back(n); uv.push_back({u, 0});
        pos.push_back({n.x * r, -y, n.z * r}); nrm.push_back(n); uv.push_back({u, 1});
    }
    for (int j = 0; j < seg; j++) {
        uint32_t a = j * 2;
        idx.insert(idx.end(), {a, a + 2, a + 1, a + 1, a + 2, a + 3});
    }
    for (int cap = 0; cap < 2; cap++) {        // caps
        float cy = cap == 0 ? y : -y;
        float3 n{0, cap == 0 ? 1.0f : -1.0f, 0};
        uint32_t center = (uint32_t)pos.size();
        pos.push_back({0, cy, 0}); nrm.push_back(n); uv.push_back({0.5f, 0.5f});
        for (int j = 0; j <= seg; j++) {
            float th = (float)j / seg * 2 * 3.14159265f;
            pos.push_back({std::cos(th) * r, cy, std::sin(th) * r}); nrm.push_back(n);
            uv.push_back({0.5f + std::cos(th) * 0.5f, 0.5f + std::sin(th) * 0.5f});
        }
        for (int j = 0; j < seg; j++) {
            uint32_t a = center + 1 + j;
            if (cap == 0) idx.insert(idx.end(), {center, a + 1, a});
            else idx.insert(idx.end(), {center, a, a + 1});
        }
    }
    return AddMesh(pos, nrm, uv, idx);
}

// ---------------------------------------------------------------- models
static int LoadModel(const std::string& path, std::string& err) {
    fs::path full = ResolvePath(path);
    auto bytes = ReadFileBytes(full);
    if (bytes.empty()) { err = "model not found: " + PathU8(full); return 0; }
    gltf::FilamentAsset* asset = R.loader->createAsset(bytes.data(), (uint32_t)bytes.size());
    if (!asset) { err = "not a valid glTF/GLB file: " + PathU8(full); return 0; }
    // external buffers/textures for .gltf files
    fs::path dir = full.parent_path();
    std::vector<std::string> added;
    const char* const* uris = asset->getResourceUris();
    for (size_t i = 0; i < asset->getResourceUriCount(); i++) {
        auto data = ReadFileBytes(dir / U8Path(uris[i]));
        if (data.empty()) { Log("3D: missing file for model: %s", uris[i]); continue; }
        size_t n = data.size();
        void* heap = malloc(n);
        memcpy(heap, data.data(), n);
        R.resLoader->addResourceData(uris[i], gltf::ResourceLoader::BufferDescriptor(heap, n, FreeBuffer));
    }
    if (!R.resLoader->loadResources(asset)) {
        R.loader->destroyAsset(asset);
        R.resLoader->evictResourceData();
        err = "could not load the model's buffers/textures: " + PathU8(full);
        return 0;
    }
    R.resLoader->evictResourceData();
    asset->releaseSourceData();

    auto& rm = R.engine->getRenderableManager();
    const Entity* rents = asset->getRenderableEntities();
    for (size_t i = 0; i < asset->getRenderableEntityCount(); i++) {
        auto ri = rm.getInstance(rents[i]);
        if (!ri) continue;
        rm.setCastShadows(ri, true);
        rm.setReceiveShadows(ri, true);
        for (size_t p = 0; p < rm.getPrimitiveCount(ri); p++)
            BindDummySamplers(rm.getMaterialInstanceAt(ri, p), true);
    }
    R.scene->addEntities(asset->getEntities(), asset->getEntityCount());

    Obj3D o;
    o.kind = Obj3D::MODEL;
    o.asset = asset;
    o.root = asset->getRoot();
    Aabb bb = asset->getBoundingBox();
    o.box = Box().set(bb.min, bb.max);
    int id = R.nextId++;
    R.objs[id] = o;
    Log("3D: loaded model %s (%zu parts)", path.c_str(), asset->getRenderableEntityCount());
    return id;
}

// ---------------------------------------------------------------- Lua: table helpers
static float GetF(lua_State* L, int t, const char* k, float def) {
    lua_getfield(L, t, k);
    float v = lua_isnumber(L, -1) ? (float)lua_tonumber(L, -1) : def;
    lua_pop(L, 1);
    return v;
}
static bool GetB(lua_State* L, int t, const char* k, bool def) {
    lua_getfield(L, t, k);
    bool v = lua_isnil(L, -1) ? def : lua_toboolean(L, -1);
    lua_pop(L, 1);
    return v;
}
static std::string GetS(lua_State* L, int t, const char* k, const std::string& def) {
    lua_getfield(L, t, k);
    std::string v = lua_isstring(L, -1) ? lua_tostring(L, -1) : def;
    lua_pop(L, 1);
    return v;
}
static float3 GetV3(lua_State* L, int t, const char* k, float3 def) {
    lua_getfield(L, t, k);
    float3 v = def;
    if (lua_istable(L, -1)) {
        for (int i = 0; i < 3; i++) {
            lua_rawgeti(L, -1, i + 1);
            if (lua_isnumber(L, -1)) v[i] = (float)lua_tonumber(L, -1);
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    return v;
}
static bool HasKey(lua_State* L, int t, const char* k) {
    lua_getfield(L, t, k);
    bool has = !lua_isnil(L, -1);
    lua_pop(L, 1);
    return has;
}
static SDL_FColor GetC(lua_State* L, int t, const char* k, SDL_FColor def) {
    lua_getfield(L, t, k);
    SDL_FColor c = lua_isnil(L, -1) ? def : ReadColor(L, lua_gettop(L), def);
    lua_pop(L, 1);
    return c;
}

static Obj3D* GetObj(lua_State* L, int i) {
    int id = (int)luaL_checkinteger(L, i);
    auto it = R.objs.find(id);
    if (it == R.objs.end()) luaL_error(L, "3D object %d no longer exists", id);
    return &it->second;
}

static void ApplyMaterial(lua_State* L, MaterialInstance* mi, int t) {
    if (HasKey(L, t, "color")) {
        SDL_FColor c = GetC(L, t, "color", {1, 1, 1, 1});
        float3 lc = LinColor(c);
        SetParam(mi, "baseColorFactor", float4{lc.x, lc.y, lc.z, c.a});
    }
    if (HasKey(L, t, "metallic")) SetParam(mi, "metallicFactor", GetF(L, t, "metallic", 0));
    if (HasKey(L, t, "roughness")) SetParam(mi, "roughnessFactor", GetF(L, t, "roughness", 0.5f));
    if (HasKey(L, t, "emissive")) {
        float3 e = LinColor(GetC(L, t, "emissive", {0, 0, 0, 1}));
        float strength = GetF(L, t, "glow", 1.0f);
        SetParam(mi, "emissiveFactor", e);
        SetParam(mi, "emissiveStrength", strength);
    }
}

// ---------------------------------------------------------------- Lua: functions
static int l_model(lua_State* L) {
    std::string err;
    int id = LoadModel(luaL_checkstring(L, 1), err);
    if (!id) { lua_pushnil(L); lua_pushstring(L, err.c_str()); return 2; }
    lua_pushinteger(L, id);
    return 1;
}
static int l_box(lua_State* L) {
    lua_pushinteger(L, MakeBox((float)luaL_optnumber(L, 1, 1), (float)luaL_optnumber(L, 2, 1), (float)luaL_optnumber(L, 3, 1)));
    return 1;
}
static int l_sphere(lua_State* L) {
    lua_pushinteger(L, MakeSphere((float)luaL_optnumber(L, 1, 0.5), (int)luaL_optinteger(L, 2, 48)));
    return 1;
}
static int l_plane(lua_State* L) {
    lua_pushinteger(L, MakePlane((float)luaL_optnumber(L, 1, 10), (float)luaL_optnumber(L, 2, 10)));
    return 1;
}
static int l_cylinder(lua_State* L) {
    lua_pushinteger(L, MakeCylinder((float)luaL_optnumber(L, 1, 0.5), (float)luaL_optnumber(L, 2, 1), (int)luaL_optinteger(L, 3, 40)));
    return 1;
}

static int l_transform(lua_State* L) {
    Obj3D* o = GetObj(L, 1);
    float v[9];
    for (int i = 0; i < 9; i++) v[i] = (float)luaL_checknumber(L, i + 2);
    mat4f m = mat4f::translation(float3{v[0], v[1], v[2]}) *
              mat4f::rotation(v[4] * D2R, float3{0, 1, 0}) *
              mat4f::rotation(v[3] * D2R, float3{1, 0, 0}) *
              mat4f::rotation(v[5] * D2R, float3{0, 0, 1}) *
              mat4f::scaling(float3{v[6], v[7], v[8]});
    auto& tm = R.engine->getTransformManager();
    auto ti = tm.getInstance(o->root);
    if (ti) tm.setTransform(ti, m);
    return 0;
}

static int l_material(lua_State* L) {
    Obj3D* o = GetObj(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    if (o->kind == Obj3D::MESH) ApplyMaterial(L, o->mi, 2);
    else if (o->kind == Obj3D::MODEL && o->asset) {
        auto& rm = R.engine->getRenderableManager();
        const Entity* rents = o->asset->getRenderableEntities();
        for (size_t i = 0; i < o->asset->getRenderableEntityCount(); i++) {
            auto ri = rm.getInstance(rents[i]);
            if (!ri) continue;
            for (size_t p = 0; p < rm.getPrimitiveCount(ri); p++) ApplyMaterial(L, rm.getMaterialInstanceAt(ri, p), 2);
        }
    }
    return 0;
}

static int l_visible(lua_State* L) {
    Obj3D* o = GetObj(L, 1);
    bool vis = lua_toboolean(L, 2);
    if (vis == o->visible) return 0;
    o->visible = vis;
    if (o->kind == Obj3D::MODEL && o->asset) {
        if (vis) R.scene->addEntities(o->asset->getEntities(), o->asset->getEntityCount());
        else R.scene->removeEntities(o->asset->getEntities(), o->asset->getEntityCount());
    } else {
        if (vis) R.scene->addEntity(o->root); else R.scene->remove(o->root);
    }
    return 0;
}

static int l_remove(lua_State* L) {
    int id = (int)luaL_checkinteger(L, 1);
    auto it = R.objs.find(id);
    if (it != R.objs.end()) { DestroyObj(it->second); R.objs.erase(it); }
    return 0;
}

static int l_bounds(lua_State* L) {
    Obj3D* o = GetObj(L, 1);
    float3 mn = o->box.getMin(), mx = o->box.getMax();
    lua_pushnumber(L, mn.x); lua_pushnumber(L, mn.y); lua_pushnumber(L, mn.z);
    lua_pushnumber(L, mx.x); lua_pushnumber(L, mx.y); lua_pushnumber(L, mx.z);
    return 6;
}

static int l_animations(lua_State* L) {
    Obj3D* o = GetObj(L, 1);
    lua_newtable(L);
    if (o->kind != Obj3D::MODEL || !o->asset || !o->asset->getInstance()) return 1;
    gltf::Animator* an = o->asset->getInstance()->getAnimator();
    if (!an) return 1;
    for (size_t i = 0; i < an->getAnimationCount(); i++) {
        lua_createtable(L, 0, 2);
        const char* n = an->getAnimationName(i);
        lua_pushstring(L, n && *n ? n : ("animation " + std::to_string(i + 1)).c_str());
        lua_setfield(L, -2, "name");
        lua_pushnumber(L, an->getAnimationDuration(i));
        lua_setfield(L, -2, "duration");
        lua_rawseti(L, -2, (lua_Integer)i + 1);
    }
    return 1;
}

static int l_play(lua_State* L) {
    Obj3D* o = GetObj(L, 1);
    if (o->kind != Obj3D::MODEL || !o->asset || !o->asset->getInstance()) return 0;
    gltf::Animator* an = o->asset->getInstance()->getAnimator();
    if (!an) return 0;
    int index = -1;
    if (lua_type(L, 2) == LUA_TSTRING) {
        const char* want = lua_tostring(L, 2);
        for (size_t i = 0; i < an->getAnimationCount(); i++) {
            const char* n = an->getAnimationName(i);
            if (n && strcmp(n, want) == 0) index = (int)i;
        }
        if (index < 0) return luaL_error(L, "model has no animation named '%s'", want);
    } else {
        index = (int)luaL_optinteger(L, 2, 1) - 1;
    }
    if (index < 0 || (size_t)index >= an->getAnimationCount()) return luaL_error(L, "model has %d animation(s)", (int)an->getAnimationCount());
    o->anim = index;
    o->animTime = 0;
    o->animLoop = lua_isnoneornil(L, 3) ? true : lua_toboolean(L, 3);
    o->animSpeed = (float)luaL_optnumber(L, 4, 1.0);
    return 0;
}

static int l_stop(lua_State* L) {
    GetObj(L, 1)->anim = -1;
    return 0;
}

static int l_light(lua_State* L) {
    std::string kind = luaL_optstring(L, 1, "point");
    int t = 2;
    if (!lua_istable(L, t)) { lua_newtable(L); t = lua_gettop(L); }
    bool spot = kind == "spot";
    Obj3D o;
    o.kind = Obj3D::LIGHT;
    o.root = EntityManager::get().create();
    float outer = GetF(L, t, "cone", 30.0f) * D2R;
    LightManager::Builder(spot ? LightManager::Type::FOCUSED_SPOT : LightManager::Type::POINT)
        .color(LinColor(GetC(L, t, "color", {1, 1, 1, 1})))
        .intensity(GetF(L, t, "intensity", 50000.0f))
        .falloff(GetF(L, t, "range", 10.0f))
        .direction({0, -1, 0})
        .spotLightCone(outer * 0.8f, outer)
        .castShadows(GetB(L, t, "shadows", false))
        .build(*R.engine, o.root);
    R.engine->getTransformManager().create(o.root);
    R.scene->addEntity(o.root);
    o.box = Box().set(float3{-0.25f, -0.25f, -0.25f}, float3{0.25f, 0.25f, 0.25f});   // for picking
    int id = R.nextId++;
    R.objs[id] = o;
    lua_pushinteger(L, id);
    return 1;
}

static int l_lightprops(lua_State* L) {
    Obj3D* o = GetObj(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    auto& lm = R.engine->getLightManager();
    Entity e = o->kind == Obj3D::LIGHT ? o->root : Entity();
    auto li = lm.getInstance(e);
    if (!li) return 0;
    if (HasKey(L, 2, "color")) lm.setColor(li, LinColor(GetC(L, 2, "color", {1, 1, 1, 1})));
    if (HasKey(L, 2, "intensity")) lm.setIntensity(li, GetF(L, 2, "intensity", 50000));
    if (HasKey(L, 2, "range")) lm.setFalloff(li, GetF(L, 2, "range", 10));
    return 0;
}

static int l_sun(lua_State* L) {
    if (lua_isboolean(L, 1) && !lua_toboolean(L, 1)) {   // forge.d3.sun(false) removes it
        if (!R.sun.isNull()) {
            R.scene->remove(R.sun);
            R.engine->getLightManager().destroy(R.sun);
            EntityManager::get().destroy(R.sun);
            R.sun = Entity();
        }
        return 0;
    }
    luaL_checktype(L, 1, LUA_TTABLE);
    MakeSun(GetV3(L, 1, "direction", {0.4f, -1.0f, -0.6f}),
            GetF(L, 1, "intensity", 100000.0f),
            LinColor(GetC(L, 1, "color", {1.0f, 0.98f, 0.95f, 1})),
            GetB(L, 1, "shadows", true));
    return 0;
}

static int l_camera(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    float3 e = GetV3(L, 1, "position", float3(R.eye));
    float3 t = GetV3(L, 1, "target", float3(R.target));
    R.eye = double3(e);
    R.target = double3(t);
    R.fov = GetF(L, 1, "fov", R.fov);
    R.nearP = GetF(L, 1, "near", R.nearP);
    R.farP = GetF(L, 1, "far", R.farP);
    ApplyCamera();
    return 0;
}

static int l_environment(lua_State* L) {
    const char* ibl = luaL_checkstring(L, 1);
    const char* sky = luaL_optstring(L, 2, "");
    float intensity = (float)luaL_optnumber(L, 3, 30000);
    bool ok = LoadEnvironment(ResolvePath(ibl), *sky ? ResolvePath(sky) : fs::path(), intensity);
    lua_pushboolean(L, ok);
    return 1;
}

static int l_sky(lua_State* L) {
    if (lua_type(L, 1) == LUA_TSTRING && strcmp(lua_tostring(L, 1), "environment") == 0) {
        LoadDefaultEnvironment();
        return 0;
    }
    SDL_FColor c = ReadColor(L, 1, {0.5f, 0.7f, 1.0f, 1});
    SetSkyColor(c.r, c.g, c.b);
    return 0;
}

static int l_settings(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    if (HasKey(L, 1, "antialias")) {
        std::string aa = GetS(L, 1, "antialias", "fxaa");
        R.view->setAntiAliasing(aa == "fxaa" ? View::AntiAliasing::FXAA : View::AntiAliasing::NONE);
        R.view->setMultiSampleAntiAliasingOptions({.enabled = aa == "msaa", .sampleCount = 4});
        TemporalAntiAliasingOptions taa;
        taa.enabled = aa == "taa";
        R.view->setTemporalAntiAliasingOptions(taa);
    }
    if (HasKey(L, 1, "shadows")) {
        std::string s = GetS(L, 1, "shadows", "pcf");
        R.view->setShadowingEnabled(s != "off");
        if (s == "soft") R.view->setShadowType(ShadowType::PCSS);
        else if (s == "vsm") R.view->setShadowType(ShadowType::VSM);
        else R.view->setShadowType(ShadowType::PCF);
    }
    if (HasKey(L, 1, "ssao")) {
        AmbientOcclusionOptions ao;
        ao.enabled = GetB(L, 1, "ssao", true);
        ao.quality = QualityLevel::HIGH;
        R.view->setAmbientOcclusionOptions(ao);
    }
    if (HasKey(L, 1, "bloom")) {
        BloomOptions b;
        lua_getfield(L, 1, "bloom");
        b.enabled = lua_isnumber(L, -1) ? lua_tonumber(L, -1) > 0 : lua_toboolean(L, -1);
        b.strength = lua_isnumber(L, -1) ? (float)lua_tonumber(L, -1) : 0.05f;
        lua_pop(L, 1);
        R.view->setBloomOptions(b);
    }
    if (HasKey(L, 1, "reflections")) {
        ScreenSpaceReflectionsOptions ssr;
        ssr.enabled = GetB(L, 1, "reflections", false);
        R.view->setScreenSpaceReflectionsOptions(ssr);
    }
    if (HasKey(L, 1, "fog")) {
        FogOptions fog;
        lua_getfield(L, 1, "fog");
        if (lua_istable(L, -1)) {
            int t = lua_gettop(L);
            fog.enabled = true;
            fog.density = GetF(L, t, "density", 0.05f);
            fog.distance = GetF(L, t, "start", 0.0f);
            fog.height = GetF(L, t, "height", 0.0f);
            fog.heightFalloff = GetF(L, t, "falloff", 1.0f);
            fog.color = LinColor(GetC(L, t, "color", {0.8f, 0.85f, 0.9f, 1}));
        } else {
            fog.enabled = false;
        }
        lua_pop(L, 1);
        R.view->setFogOptions(fog);
    }
    if (HasKey(L, 1, "tonemap") || HasKey(L, 1, "exposure") || HasKey(L, 1, "contrast") || HasKey(L, 1, "saturation")) {
        SetToneMapping(GetS(L, 1, "tonemap", "agx"), GetF(L, 1, "exposure", 0.0f),
                       GetF(L, 1, "contrast", 1.0f), GetF(L, 1, "saturation", 1.0f));
    }
    return 0;
}

// ---------------------------------------------------------------- viewport, projection, picking
struct Basis { double3 f, r, u; double tanY, aspect; };
static Basis CamBasis() {
    Basis b;
    b.f = normalize(R.target - R.eye);
    double3 up{0, 1, 0};
    if (std::abs(dot(b.f, up)) > 0.999) up = {0, 0, 1};
    b.r = normalize(cross(b.f, up));
    b.u = cross(b.r, b.f);
    b.tanY = std::tan(R.fov * D2R * 0.5);
    b.aspect = R.vpH > 0 ? (double)R.vpW / R.vpH : 1.0;
    return b;
}

static void ScreenRay(double px, double py, double3& origin, double3& dir) {
    Basis b = CamBasis();
    double nx = 2.0 * (px - R.vpX) / R.vpW - 1.0;
    double ny = 1.0 - 2.0 * (py - R.vpY) / R.vpH;
    origin = R.eye;
    dir = normalize(b.f + b.r * (nx * b.tanY * b.aspect) + b.u * (ny * b.tanY));
}

void R3D_WorldToListener(const float world[3], float out[3]) {
    if (!R.engine) { out[0] = world[0]; out[1] = world[1]; out[2] = world[2]; return; }
    Basis b = CamBasis();
    double3 v = double3{world[0], world[1], world[2]} - R.eye;
    out[0] = (float)dot(v, b.r);       // right
    out[1] = (float)dot(v, b.u);       // up
    out[2] = (float)-dot(v, b.f);      // negative = in front
}

// forge.d3.viewport(x, y, w, h) - 3D drawn only inside this part of the window; viewport() = whole window
static int l_viewport(lua_State* L) {
    if (lua_gettop(L) == 0 || lua_isnil(L, 1)) R.customVp = false;
    else {
        R.customVp = true;
        R.vpX = (int)luaL_checknumber(L, 1); R.vpY = (int)luaL_checknumber(L, 2);
        R.vpW = (int)luaL_checknumber(L, 3); R.vpH = (int)luaL_checknumber(L, 4);
    }
    ApplyViewport();
    ApplyCamera();
    return 0;
}

// forge.d3.project(x, y, z) -> screenX, screenY, inFront
static int l_project(lua_State* L) {
    double3 p{luaL_checknumber(L, 1), luaL_checknumber(L, 2), luaL_checknumber(L, 3)};
    Basis b = CamBasis();
    double3 v = p - R.eye;
    double z = dot(v, b.f);
    bool front = z > R.nearP;
    if (std::abs(z) < 1e-6) z = 1e-6;
    double nx = dot(v, b.r) / (z * b.tanY * b.aspect);
    double ny = dot(v, b.u) / (z * b.tanY);
    lua_pushnumber(L, R.vpX + (nx + 1) * 0.5 * R.vpW);
    lua_pushnumber(L, R.vpY + (1 - ny) * 0.5 * R.vpH);
    lua_pushboolean(L, front);
    return 3;
}

// forge.d3.ray(screenX, screenY) -> ox, oy, oz, dx, dy, dz
static int l_ray(lua_State* L) {
    double3 o, d;
    ScreenRay(luaL_checknumber(L, 1), luaL_checknumber(L, 2), o, d);
    lua_pushnumber(L, o.x); lua_pushnumber(L, o.y); lua_pushnumber(L, o.z);
    lua_pushnumber(L, d.x); lua_pushnumber(L, d.y); lua_pushnumber(L, d.z);
    return 6;
}

// ray against an object's box (in the object's own space); returns distance or -1
static double HitObject(const Obj3D& o, const double3& ro, const double3& rd) {
    auto& tm = R.engine->getTransformManager();
    auto ti = tm.getInstance(o.root);
    mat4 m = ti ? mat4(tm.getWorldTransform(ti)) : mat4();
    mat4 inv = inverse(m);
    double4 lo = inv * double4(ro, 1.0);
    double4 ld = inv * double4(rd, 0.0);
    double3 mn = double3(o.box.getMin()), mx = double3(o.box.getMax());
    double tmin = -1e30, tmax = 1e30;
    for (int i = 0; i < 3; i++) {
        if (std::abs(ld[i]) < 1e-12) {
            if (lo[i] < mn[i] || lo[i] > mx[i]) return -1;
        } else {
            double t1 = (mn[i] - lo[i]) / ld[i], t2 = (mx[i] - lo[i]) / ld[i];
            if (t1 > t2) std::swap(t1, t2);
            tmin = std::max(tmin, t1);
            tmax = std::min(tmax, t2);
            if (tmin > tmax) return -1;
        }
    }
    if (tmax < 0) return -1;
    return tmin >= 0 ? tmin : tmax;
}

// forge.d3.pick(screenX, screenY [, includeHidden]) -> id, distance   (nil if nothing)
static int l_pick(lua_State* L) {
    double3 o, d;
    ScreenRay(luaL_checknumber(L, 1), luaL_checknumber(L, 2), o, d);
    bool hidden = lua_toboolean(L, 3);
    int best = 0;
    double bestT = 1e30;
    for (auto& [id, obj] : R.objs) {
        if ((!obj.visible && !hidden) || !obj.pickable) continue;
        double t = HitObject(obj, o, d);
        if (t >= 0 && t < bestT) { bestT = t; best = id; }
    }
    if (!best) { lua_pushnil(L); return 1; }
    lua_pushinteger(L, best);
    lua_pushnumber(L, bestT);
    return 2;
}

static int l_grid(lua_State* L) {
    lua_pushinteger(L, MakeGrid((float)luaL_optnumber(L, 1, 50), (float)luaL_optnumber(L, 2, 1)));
    return 1;
}
// forge.d3._shadows(id, cast, receive)
static int l_shadows(lua_State* L) {
    Obj3D* o = GetObj(L, 1);
    bool cast = lua_toboolean(L, 2), receive = lua_isnoneornil(L, 3) ? cast : lua_toboolean(L, 3);
    auto& rm = R.engine->getRenderableManager();
    auto set = [&](Entity e) {
        auto ri = rm.getInstance(e);
        if (ri) { rm.setCastShadows(ri, cast); rm.setReceiveShadows(ri, receive); }
    };
    if (o->kind == Obj3D::MODEL && o->asset) {
        const Entity* r = o->asset->getRenderableEntities();
        for (size_t i = 0; i < o->asset->getRenderableEntityCount(); i++) set(r[i]);
    } else if (o->kind == Obj3D::MESH) set(o->root);
    else if (o->kind == Obj3D::LIGHT) {
        auto& lm = R.engine->getLightManager();
        auto li = lm.getInstance(o->root);
        if (li) lm.setShadowCaster(li, cast);
    }
    return 0;
}
static int l_pickable(lua_State* L) {
    GetObj(L, 1)->pickable = lua_toboolean(L, 2);
    return 0;
}

// Lua wrapper that turns object ids into objects with methods
static const char* kPrelude = R"LUA(
local d3 = forge.d3
local Obj = {}
Obj.__index = Obj

local registry = setmetatable({}, { __mode = "v" })
local function wrap(id, kind)
  local o = setmetatable({ id = id, kind = kind, _p = {0, 0, 0}, _r = {0, 0, 0}, _s = {1, 1, 1} }, Obj)
  registry[id] = o
  return o
end
-- forge.d3.pick(screenX, screenY) -> object, distance (or nil)
function d3.pick(x, y)
  local id, dist = d3._pick(x, y)
  if id then return registry[id], dist end
end
local function apply(o)
  d3._transform(o.id, o._p[1], o._p[2], o._p[3], o._r[1], o._r[2], o._r[3], o._s[1], o._s[2], o._s[3])
end

function Obj:position(x, y, z)
  if x == nil then return self._p[1], self._p[2], self._p[3] end
  self._p = {x, y or 0, z or 0}; apply(self); return self
end
function Obj:rotation(x, y, z)
  if x == nil then return self._r[1], self._r[2], self._r[3] end
  self._r = {x, y or 0, z or 0}; apply(self); return self
end
function Obj:scale(x, y, z)
  if x == nil then return self._s[1], self._s[2], self._s[3] end
  self._s = {x, y or x, z or x}; apply(self); return self
end
function Obj:move(dx, dy, dz)
  return self:position(self._p[1] + (dx or 0), self._p[2] + (dy or 0), self._p[3] + (dz or 0))
end
function Obj:rotate(dx, dy, dz)
  return self:rotation(self._r[1] + (dx or 0), self._r[2] + (dy or 0), self._r[3] + (dz or 0))
end
function Obj:material(t) d3._material(self.id, t); return self end
function Obj:visible(v) d3._visible(self.id, v ~= false); return self end
function Obj:remove() d3._remove(self.id) end
function Obj:bounds() return d3._bounds(self.id) end
function Obj:animations() return d3._animations(self.id) end
function Obj:play(which, opts)
  opts = opts or {}
  d3._play(self.id, which or 1, opts.loop ~= false, opts.speed or 1); return self
end
function Obj:stop() d3._stop(self.id); return self end
function Obj:light(t) d3._lightprops(self.id, t); return self end
function Obj:shadows(cast, receive) d3._shadows(self.id, cast ~= false, receive); return self end
function Obj:pickable(b) d3._pickable(self.id, b ~= false); return self end

function d3.model(path)
  local id, err = d3._model(path)
  if not id then error(err, 2) end
  return wrap(id, "model")
end
function d3.box(w, h, d) w = w or 1; return wrap(d3._box(w, h or w, d or w), "mesh") end
function d3.sphere(r, seg) return wrap(d3._sphere(r or 0.5, seg or 48), "mesh") end
function d3.plane(w, d) w = w or 10; return wrap(d3._plane(w, d or w), "mesh") end
function d3.cylinder(r, h, seg) return wrap(d3._cylinder(r or 0.5, h or 1, seg or 40), "mesh") end
function d3.light(kind, t) return wrap(d3._light(kind or "point", t or {}), "light") end
function d3.grid(extent, step) return wrap(d3._grid(extent or 50, step or 1), "grid") end
d3.sun = d3._sun
d3.camera = d3._camera
d3.settings = d3._settings
d3.environment = d3._environment
d3.sky = d3._sky
)LUA";

void RegisterLua3D(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"_model", l_model}, {"_box", l_box}, {"_sphere", l_sphere}, {"_plane", l_plane}, {"_cylinder", l_cylinder},
        {"_transform", l_transform}, {"_material", l_material}, {"_visible", l_visible}, {"_remove", l_remove},
        {"_bounds", l_bounds}, {"_animations", l_animations}, {"_play", l_play}, {"_stop", l_stop},
        {"_light", l_light}, {"_lightprops", l_lightprops}, {"_sun", l_sun}, {"_camera", l_camera},
        {"_environment", l_environment}, {"_sky", l_sky}, {"_settings", l_settings},
        {"viewport", l_viewport}, {"project", l_project}, {"ray", l_ray}, {"_pick", l_pick},
        {"_grid", l_grid}, {"_shadows", l_shadows}, {"_pickable", l_pickable}, {nullptr, nullptr}};
    lua_getglobal(L, "forge");
    lua_newtable(L);
    luaL_setfuncs(L, fns, 0);
    lua_setfield(L, -2, "d3");
    lua_pop(L, 1);
    if (luaL_dostring(L, kPrelude) != LUA_OK) {
        Log("3D prelude error: %s", lua_tostring(L, -1));
        lua_pop(L, 1);
    }
}
