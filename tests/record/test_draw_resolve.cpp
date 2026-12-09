// Tests of the draw resolve (runtime/gpu/vulkan/vk_draw_resolve.h): the values a draw's commands are given, computed
// from its registers alone. build\bin\sspc_record_tests.exe, exit code = failed checks.
#include <bit>
#include <cstdio>
#include <cstring>

#include "runtime/gpu/command_processor.h"
#include "runtime/gpu/cp_registers.h"
#include "runtime/gpu/shader/shader_resources.h"
#include "runtime/gpu/vulkan/vk_formats.h"
#include "runtime/gpu/shader/pipeline_state.h"
#include "runtime/gpu/vulkan/vk_draw_resolve.h"

namespace {

int g_failed = 0;
int g_checks = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        ++g_checks;                                                                                                    \
        if (!(cond)) {                                                                                                 \
            ++g_failed;                                                                                                \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                \
        }                                                                                                              \
    } while (0)

using namespace SecondSon;
using namespace SecondSon::Gpu::Vk;
using namespace SecondSon::Gpu::Vk::DrawRegs;

void SetF(Gpu::Cp::RegisterFile& r, u32 reg, float v) {
    r.WriteReg(reg, std::bit_cast<u32>(v));
}

/// viewport `i`: x/y scale and offset, z scale and offset
void SetViewport(Gpu::Cp::RegisterFile& r, u32 i, float xs, float xo, float ys, float yo, float zs, float zo) {
    const u32 b = kViewport0 + i * 6;
    SetF(r, b + 0, xs);
    SetF(r, b + 1, xo);
    SetF(r, b + 2, ys);
    SetF(r, b + 3, yo);
    SetF(r, b + 4, zs);
    SetF(r, b + 5, zo);
}

u32 Xy(u32 x, u32 y) {
    return x | (y << 16);
}

DynamicStateInputs Inputs() {
    DynamicStateInputs in{};
    in.max_viewport_width = 16384;
    in.max_viewport_height = 16384;
    return in;
}

/// a full-screen 1920x1080 frame: every scissor wide open, viewport scale/offset on
Gpu::Cp::RegisterFile Screen() {
    Gpu::Cp::RegisterFile r;
    r.WriteReg(kPaClVteCntl, 0x3F);
    r.WriteReg(kPaClClipCntl, 0); // (the context default is not 0)
    r.WriteReg(kScreenScissorTl, Xy(0, 0));
    r.WriteReg(kScreenScissorBr, Xy(1920, 1080));
    r.WriteReg(kWindowScissorTl, Xy(0, 0));
    r.WriteReg(kWindowScissorBr, Xy(8192, 8192));
    r.WriteReg(kGenericScissorTl, Xy(0, 0));
    r.WriteReg(kGenericScissorBr, Xy(8192, 8192));
    return r;
}

void DynamicViewportMinusWToW() {
    Gpu::Cp::RegisterFile r = Screen();
    SetViewport(r, 0, 960, 960, -540, 540, 0.5f, 0.5f);
    const Gpu::Shader::GraphicsPipelineState st{};
    const DynamicStateValues v = ComputeDynamicState(r, st, false, Inputs());
    CHECK(v.count == 1);
    CHECK(v.viewports[0].minDepth == 0.0f);
    CHECK(v.viewports[0].maxDepth == 1.0f);
    CHECK(v.viewports[0].x == 0.0f);
    CHECK(v.viewports[0].width == 1920.0f);
}

void DynamicScissorIntersection() {
    Gpu::Cp::RegisterFile r = Screen();
    r.WriteReg(kWindowScissorBr, Xy(1280, 720));
    r.WriteReg(kGenericScissorTl, Xy(100, 100));
    r.WriteReg(kGenericScissorBr, Xy(4000, 4000));
    SetViewport(r, 0, 960, 960, -540, 540, 0.5f, 0.5f);
    const DynamicStateValues v = ComputeDynamicState(r, {}, false, Inputs());
    CHECK(v.scissors[0].offset.x == 100);
    CHECK(v.scissors[0].offset.y == 100);
    CHECK(v.scissors[0].extent.width == 1180);
    CHECK(v.scissors[0].extent.height == 620);
}

void DynamicMovieFitChangesOnlyViewport() {
    Gpu::Cp::RegisterFile r = Screen();
    r.WriteReg(kScreenScissorBr, Xy(2560, 1080));
    SetViewport(r, 0, 1280, 1280, 540, 540, 0.5f, 0.5f);
    DynamicStateInputs in = Inputs();
    const DynamicStateValues plain = ComputeDynamicState(r, {}, false, in);
    in.movie_fit = true;
    const DynamicStateValues fit = ComputeDynamicState(r, {}, false, in);
    CHECK(plain.viewports[0].width == 2560.0f);
    CHECK(fit.viewports[0].x == 320.0f);
    CHECK(fit.viewports[0].width == 1920.0f);
    CHECK(std::memcmp(fit.scissors.data(), plain.scissors.data(), sizeof(fit.scissors)) == 0);
}

void DynamicJitterMovesViewport() {
    Gpu::Cp::RegisterFile r = Screen();
    SetViewport(r, 0, 960, 960, -540, 540, 0.5f, 0.5f);
    DynamicStateInputs in = Inputs();
    in.jitter = true;
    in.jitter_x = 0.25f;
    in.jitter_y = -0.5f;
    const DynamicStateValues v = ComputeDynamicState(r, {}, false, in);
    CHECK(v.viewports[0].x == 0.25f);
    CHECK(v.viewports[0].y == 1080.0f - 0.5f);
}

void DynamicStencilOverrideIsInput() {
    Gpu::Cp::RegisterFile r = Screen();
    SetViewport(r, 0, 960, 960, -540, 540, 0.5f, 0.5f);
    r.WriteReg(kDbDepthControl, 1);  // stencil enable
    r.WriteReg(kDbStencilInfo, 1);   // a stencil buffer
    r.WriteReg(kDbStencilRefMask, 0x00FF0011);
    DynamicStateInputs in = Inputs();
    CHECK(ComputeDynamicState(r, {}, false, in).front.reference == 0x11);
    in.stencil_override = true;
    in.stencil_override_ref = 0x00FF0022;
    CHECK(ComputeDynamicState(r, {}, false, in).front.reference == 0x22);
}

void DynamicValuesEqualIsFieldwise() {
    Gpu::Cp::RegisterFile r = Screen();
    SetViewport(r, 0, 960, 960, -540, 540, 0.5f, 0.5f);
    const DynamicStateValues a = ComputeDynamicState(r, {}, false, Inputs());
    DynamicStateValues b = a;
    CHECK(a == b);
    b.back.reference ^= 1;
    CHECK(!(a == b));
}

/// a stage plan: `buffers` guest buffers (and one flattened user data buffer), one image, one sampler, two vertices
GS::ResourceBindingPlan Plan(u32 buffers) {
    GS::ResourceBindingPlan p;
    for (u32 i = 0; i < buffers; ++i) {
        GS::BufferBinding b;
        b.binding = i;
        b.address = 0x10000 + i * 0x100;
        b.size = 64;
        b.written = i == 1;
        p.buffers.push_back(b);
    }
    GS::BufferBinding flat;
    flat.kind = GS::BufferKind::Flatbuf;
    p.buffers.push_back(flat);
    GS::ImageBinding im;
    im.desc.raw = {1, 2, 3, 4, 5, 6, 7, 8};
    im.depth = true;
    p.images.push_back(im);
    GS::SamplerBinding sm;
    sm.desc.raw = {0x00000AAA, 0, 0x00500000, 0};
    p.samplers.push_back(sm);
    for (u32 i = 0; i < 2; ++i) {
        GS::VertexBinding v;
        v.attribute = i;
        v.fetch.data_format = 13; // 32_32_32
        v.fetch.num_format = 7;   // float
        v.fetch.instance_data = i;
        v.address = 0x20000 + i * 0x1000;
        v.size = 0x400;
        p.vertices.push_back(v);
    }
    return p;
}

ResolveContext Ctx() {
    ResolveContext c{};
    c.min_storage_buffer_alignment = 16;
    c.max_viewport_width = 16384;
    c.max_viewport_height = 16384;
    return c;
}

void ResolveIsDeterministic() {
    Gpu::Cp::RegisterFile r = Screen();
    const GS::ResourceBindingPlan vs = Plan(2), ps = Plan(3);
    Gpu::Cp::DrawDescriptor d{};
    DrawResolve a, b;
    ResolveDraw(r, d, {}, vs, nullptr, &ps, nullptr, Ctx(), a);
    ResolveDraw(r, d, {}, vs, nullptr, &ps, nullptr, Ctx(), b);
    CHECK(a == b);
    CHECK(a.vs.buffers.size() == 2); // (the flattened user data is not a guest range)
    CHECK(a.ps.buffers.size() == 3);
    CHECK(a.vs.buffers[1].written);
}

void ResolveReusesCapacity() {
    Gpu::Cp::RegisterFile r = Screen();
    Gpu::Cp::DrawDescriptor d{};
    DrawResolve out;
    ResolveDraw(r, d, {}, Plan(8), nullptr, nullptr, nullptr, Ctx(), out);
    ResolveDraw(r, d, {}, Plan(2), nullptr, nullptr, nullptr, Ctx(), out);
    CHECK(out.vs.buffers.size() == 2);
    CHECK(out.vs.buffers.capacity() >= 8);
    CHECK(out.ps.buffers.empty());
}

void ResolveVertexDescriptions() {
    Gpu::Cp::RegisterFile r = Screen();
    r.WriteReg(kVgtInstanceStepRate0, 3);
    Gpu::Cp::DrawDescriptor d{};
    DrawResolve out;
    ResolveDraw(r, d, {}, Plan(1), nullptr, nullptr, nullptr, Ctx(), out);
    CHECK(out.vertex_error == 0);
    CHECK(out.vertices.size() == 2);
    CHECK(out.vertices[0].attr.format == SurfaceFormat(13, 7));
    CHECK(out.vertices[0].attr.format != VK_FORMAT_UNDEFINED);
    CHECK(out.vertices[0].attr.location == 0 && out.vertices[1].attr.location == 1);
    CHECK(out.vertices[0].bind.inputRate == VK_VERTEX_INPUT_RATE_VERTEX && out.vertices[0].bind.divisor == 1);
    CHECK(out.vertices[1].bind.inputRate == VK_VERTEX_INPUT_RATE_INSTANCE && out.vertices[1].bind.divisor == 3);
    CHECK(out.vertices[1].address == 0x21000 && out.vertices[1].size == 0x400);
}

void ResolveIndexRange() {
    Gpu::Cp::RegisterFile r = Screen();
    Gpu::Cp::DrawDescriptor d{};
    d.indexed = true;
    d.index_type = 1; // 32-bit
    d.index_base = 0x40000;
    d.index_offset = 4;
    d.index_count = 300;
    d.max_index_size = 200;
    DrawResolve out;
    ResolveDraw(r, d, {}, Plan(1), nullptr, nullptr, nullptr, Ctx(), out);
    CHECK(out.index_address == 0x40010);
    CHECK(out.index_size == 800); // min(count, max size) indices of 4 bytes
}

void ResolveSamplerAndTexture() {
    Gpu::Cp::RegisterFile r = Screen();
    Gpu::Cp::DrawDescriptor d{};
    const GS::ResourceBindingPlan vs = Plan(1);
    DrawResolve out;
    ResolveDraw(r, d, {}, vs, nullptr, nullptr, nullptr, Ctx(), out);
    SamplerCaps caps;
    caps.anisotropy = true;
    caps.max_anisotropy = 16.0f;
    caps.max_lod_bias = 15.0f;
    CHECK(out.vs.samplers.size() == 1);
    CHECK(out.vs.samplers[0] == BuildSamplerParams(vs.samplers[0].desc, false, caps));
    CHECK(out.vs.tex_flags.size() == 1 && out.vs.tex_flags[0] == 1); // depth
    CHECK(out.vs.tex_memo_keys.size() == 1 && out.vs.tex_memo_keys[0] == TexMemoKey(vs.images[0].desc.raw, 1));
}

} // namespace

int main() {
    ResolveIsDeterministic();
    ResolveReusesCapacity();
    ResolveVertexDescriptions();
    ResolveIndexRange();
    ResolveSamplerAndTexture();
    DynamicViewportMinusWToW();
    DynamicScissorIntersection();
    DynamicMovieFitChangesOnlyViewport();
    DynamicJitterMovesViewport();
    DynamicStencilOverrideIsInput();
    DynamicValuesEqualIsFieldwise();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed;
}
