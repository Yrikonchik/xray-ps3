#include "headless_renderer.h"

#include "stdafx.h"

#include "EngineAPI.h"
#include "Render.h"
#include "Include/xrAPI/xrAPI.h"
#include "Include/xrRender/ImGuiRender.h"
#include "Include/xrRender/RenderFactory.h"

#include <utility>

namespace
{
class HeadlessImGuiRender final : public IImGuiRender
{
public:
    void Copy(IImGuiRender&) override {}
    void Frame() override {}
    void Render(ImDrawData*) override {}
    void OnDeviceCreate(ImGuiContext*) override {}
    void OnDeviceDestroy() override {}
    void OnDeviceResetBegin() override {}
    void OnDeviceResetEnd() override {}
};

class HeadlessRender final : public IRender
{
public:
    HeadlessRender()
    {
        m_hq_skinning = false;
        m_skinning = 0;
        m_MSAASample = 0;
        m_SMAPSize = 0;
    }

    GenerationLevel GetGeneration() const override { return GENERATION_R1; }
    BackendAPI GetBackendAPI() const override { return BackendAPI::D3D9; }
    bool is_sun_static() override { return true; }
    u32 get_dx_level() override { return 0; }

    void create() override {}
    void destroy() override {}
    void reset_begin() override {}
    void reset_end() override {}
    void level_Load(IReader*) override {}
    void level_Unload() override {}
    HRESULT shader_compile(pcstr, IReader*, pcstr, pcstr, u32, void*& result) override
    {
        result = nullptr;
        return 0;
    }

    void DumpStatistics(IGameFont&, IPerformanceAlert*) override {}
    pcstr getShaderPath() override { return "gamedata/shaders/r1"; }
    IRenderVisual* getVisual(int) override { return nullptr; }
    xrImTextureData GetImGuiTextureId(pcstr) override { return {}; }

    void add_Visual(u32, IRenderable*, IRenderVisual*, Fmatrix&) override {}
    void add_StaticWallmark(const wm_shader&, const Fvector&, float, CDB::TRI*, Fvector*) override {}
    void add_StaticWallmark(IWallMarkArray*, const Fvector&, float, CDB::TRI*, Fvector*) override {}
    void clear_static_wallmarks() override {}
    void add_SkeletonWallmark(const Fmatrix*, IKinematics*, IWallMarkArray*, const Fvector&, const Fvector&,
        float) override {}

    IRender_ObjectSpecific* ros_create(IRenderable*) override { return nullptr; }
    void ros_destroy(IRender_ObjectSpecific*& p) override { p = nullptr; }
    IRender_Light* light_create() override { return nullptr; }
    IRender_Glow* glow_create() override { return nullptr; }

    IRenderVisual* model_CreateParticles(pcstr) override { return nullptr; }
    IRenderVisual* model_Create(pcstr, IReader*) override { return nullptr; }
    IRenderVisual* model_CreateChild(pcstr, IReader*) override { return nullptr; }
    IRenderVisual* model_Duplicate(IRenderVisual*) override { return nullptr; }
    void model_Delete(IRenderVisual*& V, bool) override { V = nullptr; }
    void model_Logging(bool) override {}
    void models_Prefetch() override {}
    void models_Clear(bool) override {}

    bool occ_visible(vis_data&) override { return true; }
    bool occ_visible(Fbox&) override { return true; }
    bool occ_visible(sPoly&) override { return true; }

    void Calculate() override {}
    void Render() override {}
    void RenderMenu() override {}
    void BeforeWorldRender() override {}
    void AfterWorldRender() override {}
    void Screenshot(ScreenshotMode, pcstr) override {}
    void SetPostProcessParams(const SPPInfo&) override {}

    void setGamma(float) override {}
    void setBrightness(float) override {}
    void setContrast(float) override {}
    void updateGamma() override {}

    void OnDeviceDestroy(bool) override {}
    void Destroy() override {}
    void Reset(SDL_Window*, u32& dwWidth, u32& dwHeight, float& fWidth_2, float& fHeight_2) override
    {
        if (dwWidth == 0) dwWidth = 1280;
        if (dwHeight == 0) dwHeight = 720;
        fWidth_2 = float(dwWidth) / 2.0f;
        fHeight_2 = float(dwHeight) / 2.0f;
    }
    void ObtainRequiredWindowFlags(u32&) override {}
    void SetupStates() override {}
    void OnDeviceCreate(pcstr) override {}
    void Create(SDL_Window* window, u32& dwWidth, u32& dwHeight, float& fWidth_2, float& fHeight_2) override
    {
        if (window != nullptr)
        {
            int width = 0;
            int height = 0;
            SDL_GetWindowSize(window, &width, &height);
            if (width > 0) dwWidth = static_cast<u32>(width);
            if (height > 0) dwHeight = static_cast<u32>(height);
        }
        Reset(window, dwWidth, dwHeight, fWidth_2, fHeight_2);
    }

    void overdrawBegin() override {}
    void overdrawEnd() override {}
    void DeferredLoad(bool) override {}
    void ResourcesDeferredUpload() override {}
    void ResourcesDeferredUnload() override {}
    void ResourcesGetMemoryUsage(u32& m_base, u32& c_base, u32& m_lmaps, u32& c_lmaps) override
    {
        m_base = c_base = m_lmaps = c_lmaps = 0;
    }
    void ResourcesDestroyNecessaryTextures() override {}
    void ResourcesStoreNecessaryTextures() override {}
    void ResourcesDumpMemoryUsage() override {}
    bool HWSupportsShaderYUV2RGB() override { return false; }

    DeviceState GetDeviceState() override { return DeviceState::Normal; }
    bool GetForceGPU_REF() override { return false; }
    u32 GetCacheStatPolys() override { return 0; }
    void OnCameraUpdated() override {}
    void Begin() override {}
    void Clear() override {}
    void End() override {}
    void ClearTarget() override {}
    void SetCacheXform(Fmatrix&, Fmatrix&) override {}
    void OnAssetsChanged() override {}
    RenderContext GetCurrentContext() const override { return PrimaryContext; }
    void MakeContextCurrent(RenderContext) override {}
};

class HeadlessRenderFactory final : public IRenderFactory
{
public:
    HeadlessRenderFactory() = default;

    IUISequenceVideoItem* CreateUISequenceVideoItem() override { return nullptr; }
    void DestroyUISequenceVideoItem(IUISequenceVideoItem*) override {}
    IUIShader* CreateUIShader() override { return nullptr; }
    void DestroyUIShader(IUIShader*) override {}
    IStatGraphRender* CreateStatGraphRender() override { return nullptr; }
    void DestroyStatGraphRender(IStatGraphRender*) override {}
    IWallMarkArray* CreateWallMarkArray() override { return nullptr; }
    void DestroyWallMarkArray(IWallMarkArray*) override {}
    IEnvironmentRender* CreateEnvironmentRender() override { return nullptr; }
    void DestroyEnvironmentRender(IEnvironmentRender*) override {}
    IEnvDescriptorRender* CreateEnvDescriptorRender() override { return nullptr; }
    void DestroyEnvDescriptorRender(IEnvDescriptorRender*) override {}
    IRainRender* CreateRainRender() override { return nullptr; }
    void DestroyRainRender(IRainRender*) override {}
    ILensFlareRender* CreateLensFlareRender() override { return nullptr; }
    void DestroyLensFlareRender(ILensFlareRender*) override {}
    IImGuiRender* CreateImGuiRender() override { return &m_imgui; }
    void DestroyImGuiRender(IImGuiRender*) override {}
    IThunderboltRender* CreateThunderboltRender() override { return nullptr; }
    void DestroyThunderboltRender(IThunderboltRender*) override {}
    IThunderboltDescRender* CreateThunderboltDescRender() override { return nullptr; }
    void DestroyThunderboltDescRender(IThunderboltDescRender*) override {}
    IFlareRender* CreateFlareRender() override { return nullptr; }
    void DestroyFlareRender(IFlareRender*) override {}
    IFontRender* CreateFontRender() override { return nullptr; }
    void DestroyFontRender(IFontRender*) override {}

private:
    HeadlessImGuiRender m_imgui;
};

class HeadlessRendererModule final : public RendererModule
{
public:
    const xr_vector<std::pair<pcstr, int>>& ObtainSupportedModes() override
    {
        static xr_vector<std::pair<pcstr, int>> modes = { { "renderer_ps3_headless", 0 } };
        return modes;
    }
    bool CheckGameRequirements() override { return true; }
    void SetupEnv(pcstr) override
    {
        GEnv.Render = &m_render;
        GEnv.RenderFactory = &m_factory;
    }
    void ClearEnv() override
    {
        GEnv.Render = nullptr;
        GEnv.RenderFactory = nullptr;
    }

private:
    HeadlessRender m_render;
    HeadlessRenderFactory m_factory;
};
} // namespace

RendererModule* GetPs3HeadlessRendererModule()
{
    static HeadlessRendererModule module;
    return &module;
}
