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
#include "runtime/gpu/cp_registers.h"

namespace SecondSon::Gpu::Shader {
struct GraphicsPipelineState;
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

/// The buffer cache's residency generation at the last 64 draw starts (SSPC_DIAG_SPEC): would a classification made
/// `k` draws ahead of its use still hold (no residency change since)?
class SpecWindow {
public:
    static constexpr u32 kMaxBack = 64;
    void Push(u64 gen) {
        gens_[pushed_ % kRing] = gen;
        ++pushed_;
    }
    /// the generation `draws_back` draws before the newest push equals `now` (false past the history kept)
    bool HeldFor(u32 draws_back, u64 now) const {
        if (draws_back > kMaxBack || draws_back >= pushed_) {
            return false;
        }
        return gens_[(pushed_ - 1 - draws_back) % kRing] == now;
    }

private:
    static constexpr u64 kRing = 128; // > kMaxBack
    std::array<u64, kRing> gens_{};
    u64 pushed_ = 0;
};

} // namespace SecondSon::Gpu::Vk
