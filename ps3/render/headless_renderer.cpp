#include "headless_renderer.h"

#include "stdafx.h"

#include "ps3_render_base.h"

namespace
{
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
    ps3render::RenderBase m_render;
    ps3render::RenderFactoryStub m_factory;
};
} // namespace

RendererModule* GetPs3HeadlessRendererModule()
{
    static HeadlessRendererModule module;
    return &module;
}
