// SecondSonPC — a draw's resolve: the values its commands are given, computed from its registers and its frontend
// preparation alone - no cache, no command buffer, no executor state but what DynamicStateInputs names. The recording
// thread commits them (Executor::EmitDynamicState ...); docs/superpowers/plans/2026-12-07-parallel-draw-resolve.md.
//
// The arithmetic follows shadPS4's renderer_vulkan/vk_rasterizer.cpp (GPL-2.0-or-later), as vk_executor.cpp did.
#pragma once

#include <array>
#include <bit>

#include <vulkan/vulkan_core.h>

#include "base/abi.h"
#include <vector>

#include "runtime/gpu/cp_registers.h"
#include "runtime/gpu/shader/shader_resources.h"
#include "runtime/gpu/vulkan/vk_formats.h"

namespace SecondSon::Gpu::Shader {
struct GraphicsPipelineState;
}
namespace SecondSon::Gpu::Cp {
struct DrawDescriptor;
}

namespace SecondSon::Gpu::Vk {

namespace GS = Gpu::Shader;

/// Context registers the draw's state is read from (indices verified against the bridge's regs.cpp layout assertions).
namespace DrawRegs {
constexpr u32 kDbRenderControl = 0xA000;
constexpr u32 kDbHtileBase = 0xA005;
constexpr u32 kDbDepthBoundsMin = 0xA008, kDbDepthBoundsMax = 0xA009;
constexpr u32 kDbStencilClear = 0xA00A, kDbDepthClear = 0xA00B;
constexpr u32 kScreenScissorTl = 0xA00C, kScreenScissorBr = 0xA00D;
constexpr u32 kDbZInfo = 0xA010, kDbStencilInfo = 0xA011;
constexpr u32 kTaBcBase = 0xA020;
constexpr u32 kWindowOffset = 0xA080, kWindowScissorTl = 0xA081, kWindowScissorBr = 0xA082;
constexpr u32 kCbTargetMask = 0xA08E;
constexpr u32 kGenericScissorTl = 0xA090, kGenericScissorBr = 0xA091;
constexpr u32 kViewportScissor0 = 0xA094; ///< TL, BR per viewport (stride 2)
constexpr u32 kCbBlendRed = 0xA105;
constexpr u32 kDbStencilControl = 0xA10B, kDbStencilRefMask = 0xA10C, kDbStencilRefMaskBf = 0xA10D;
constexpr u32 kViewport0 = 0xA10F; ///< XSCALE, XOFFSET, YSCALE, YOFFSET, ZSCALE, ZOFFSET per viewport (stride 6)
constexpr u32 kClipUserData = 0xA16F;
constexpr u32 kDbDepthControl = 0xA200;
constexpr u32 kCbColorControl = 0xA202;
constexpr u32 kPaClClipCntl = 0xA204;
constexpr u32 kPaSuScModeCntl = 0xA205;
constexpr u32 kPaClVteCntl = 0xA206;
constexpr u32 kPaScModeCntl0 = 0xA292;
constexpr u32 kVgtMultiPrimIbResetEn = 0xA2A5;
constexpr u32 kVgtInstanceStepRate0 = 0xA2A8, kVgtInstanceStepRate1 = 0xA2A9;
constexpr u32 kPolyOffsetClamp = 0xA2DF; ///< + FRONT_SCALE, FRONT_OFFSET, BACK_SCALE, BACK_OFFSET

inline float F(const Cp::RegisterFile& r, u32 reg) {
    return std::bit_cast<float>(r.Get(reg));
}
inline s32 Lo16(u32 v) {
    return static_cast<s16>(static_cast<u16>(v & 0xFFFF));
}
inline s32 Hi16(u32 v) {
    return static_cast<s16>(static_cast<u16>(v >> 16));
}
} // namespace DrawRegs

/// One stencil face as the commands set it.
struct StencilFaceState {
    VkStencilOp fail = VK_STENCIL_OP_KEEP, pass = VK_STENCIL_OP_KEEP, depth_fail = VK_STENCIL_OP_KEEP;
    VkCompareOp compare = VK_COMPARE_OP_NEVER;
    u32 reference = 0, write_mask = 0, compare_mask = 0;
    bool operator==(const StencilFaceState&) const = default;
};

/// The executor's own state the dynamic state depends on (everything else is the draw's registers).
struct DynamicStateInputs {
    u32 max_viewport_width = 0, max_viewport_height = 0; ///< DeviceCaps
    bool list_restart = false, patch_list_restart = false; ///< DeviceCaps
    bool movie_fit = false;    ///< Executor::movie_fit_: the viewport fitted to the centred 16:9 box
    bool jitter = false;       ///< Executor::jitter_draw_: the upscaler's sub-pixel jitter (render pixels)
    float jitter_x = 0.0f, jitter_y = 0.0f;
    /// Executor::stencil_override_ (Phase 6): a run member's own DB_STENCILREFMASK / _BF in place of the registers'
    bool stencil_override = false;
    u32 stencil_override_ref = 0, stencil_override_bf = 0;
};

/// Exactly what SetDynamicStateWhole's commands are given (Executor::EmitDynamicState sets what differs).
struct DynamicStateValues {
    u32 count = 0; ///< viewports and scissors
    std::array<VkViewport, 16> viewports{};
    std::array<VkRect2D, 16> scissors{};
    VkBool32 depth_test = 0, depth_write = 0, bounds_test = 0, bias_enable = 0, stencil_test = 0, restart = 0,
             discard = 0;
    VkCompareOp depth_op = VK_COMPARE_OP_NEVER;
    std::array<float, 2> bounds{};
    std::array<float, 3> bias{}; ///< constant, clamp, slope (when bias_enable)
    StencilFaceState front, back;
    VkCullModeFlags cull = 0;
    VkFrontFace front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    std::array<float, 4> blend{};
    u32 color_masks_count = 0; ///< the pipeline's colour targets
    std::array<VkColorComponentFlags, 8> color_masks{};
    bool operator==(const DynamicStateValues& o) const;
};

DynamicStateValues ComputeDynamicState(const Cp::RegisterFile& r, const GS::GraphicsPipelineState& st,
                                       bool indexed, const DynamicStateInputs& in);

/// TexMemo's binding flags and key (BindStage; a run member's own textures - DrawRunMembers)
inline u32 TexFlags(const GS::ImageBinding& im) {
    return (im.depth ? 1u : 0u) | (im.array ? 2u : 0u) | (im.storage ? 4u : 0u) | (im.view_type << 3);
}
inline u64 TexMemoKey(const std::array<u32, 8>& raw, u32 flags) {
    u64 key = flags;
    for (const u32 w : raw) {
        key = (key ^ w) * 0x100000001B3ull;
    }
    return key;
}

/// Device limits a resolve reads (constant after startup).
struct ResolveContext {
    u64 min_storage_buffer_alignment = 4;
    u32 max_viewport_width = 0, max_viewport_height = 0;
    bool custom_border_color = false;
};

/// One vertex attribute: its descriptions as the commands take them and its guest range (no VkBuffer: commit's).
struct VertexInputResolve {
    VkVertexInputBindingDescription2EXT bind{};
    VkVertexInputAttributeDescription2EXT attr{};
    u64 address = 0, size = 0; ///< size 0: a null binding
    bool operator==(const VertexInputResolve& o) const;
};

/// One stage's resolve: what BindStage computes from the stage's plan alone.
struct StageResolve {
    struct Buffer {
        u64 address = 0, size = 0;
        bool written = false;
        bool operator==(const Buffer&) const = default;
    };
    std::vector<Buffer> buffers;        ///< the plan's usable guest buffers, in plan order
    std::vector<u32> tex_flags;         ///< TexFlags, in plan.images order
    std::vector<u64> tex_memo_keys;     ///< TexMemoKey(desc.raw, flags), in plan.images order
    std::vector<SamplerParams> samplers; ///< BuildSamplerParams (ImageCache::Sampler's caps), in plan.samplers order
    bool operator==(const StageResolve&) const = default;
};

/// A draw's resolve: the values its commands are given, from its registers and its frontend preparation alone.
struct DrawResolve {
    std::array<float, 4> push_viewport{}; ///< PushData's xscale, xoffset, yscale, yoffset
    std::array<u32, 4> target_versions{}; ///< the colour/depth format and target groups' register versions
    u32 mode = 0, target_mask = 0, depth_control = 0;
    std::vector<VertexInputResolve> vertices;
    u32 vertex_error = 0; ///< 1 + the first attribute whose format has no Vulkan format (0: none)
    u64 index_address = 0, index_size = 0; ///< index_size 0: not indexed / no indices
    DynamicStateValues dynamic;           ///< with DynamicStateInputs at their defaults (commit applies its own)
    StageResolve vs, ps;
    bool operator==(const DrawResolve&) const = default;
};

/// `out`'s vectors keep their capacity. `ps` nullptr: no pixel stage. A reflection nullptr: no depth samplers.
void ResolveDraw(const Cp::RegisterFile& r, const Cp::DrawDescriptor& d, const GS::GraphicsPipelineState& st,
                 const GS::ResourceBindingPlan& vs, const GS::ShaderReflection* vs_refl,
                 const GS::ResourceBindingPlan* ps, const GS::ShaderReflection* ps_refl, const ResolveContext& ctx,
                 DrawResolve& out);

} // namespace SecondSon::Gpu::Vk
