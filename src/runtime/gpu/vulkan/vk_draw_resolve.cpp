// SecondSonPC — a draw's resolve (see vk_draw_resolve.h).
#include "runtime/gpu/vulkan/vk_draw_resolve.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "runtime/gpu/shader/pipeline_state.h"
#include "runtime/gpu/vulkan/vk_formats.h"

namespace SecondSon::Gpu::Vk {

using namespace DrawRegs;

bool DynamicStateValues::operator==(const DynamicStateValues& o) const {
    return count == o.count && std::memcmp(viewports.data(), o.viewports.data(), sizeof(viewports)) == 0 &&
           std::memcmp(scissors.data(), o.scissors.data(), sizeof(scissors)) == 0 && depth_test == o.depth_test &&
           depth_write == o.depth_write && bounds_test == o.bounds_test && bias_enable == o.bias_enable &&
           stencil_test == o.stencil_test && restart == o.restart && discard == o.discard && depth_op == o.depth_op &&
           bounds == o.bounds && bias == o.bias && front == o.front && back == o.back && cull == o.cull &&
           front_face == o.front_face && blend == o.blend && color_masks_count == o.color_masks_count &&
           color_masks == o.color_masks;
}

DynamicStateValues ComputeDynamicState(const Cp::RegisterFile& r, const GS::GraphicsPipelineState& st,
                                       bool indexed, const DynamicStateInputs& in) {
    DynamicStateValues out;
    const u32 clip = r.Get(kPaClClipCntl);
    const u32 vte = r.Get(kPaClVteCntl);
    // scissor: screen ∩ window ∩ generic (+ window offset)
    const u32 woff = r.Get(kWindowOffset);
    const bool enable_offset = (r.Get(kWindowScissorTl) >> 31) == 0;
    const s32 ox = enable_offset ? Lo16(woff) : 0, oy = enable_offset ? Hi16(woff) : 0;
    const u32 wtl = r.Get(kWindowScissorTl), wbr = r.Get(kWindowScissorBr);
    const u32 gtl = r.Get(kGenericScissorTl), gbr = r.Get(kGenericScissorBr);
    const u32 stl = r.Get(kScreenScissorTl), sbr = r.Get(kScreenScissorBr);
    const s32 tlx = std::max({Lo16(stl), static_cast<s32>(static_cast<s16>((wtl & 0x7FFF) + ox)),
                              static_cast<s32>(static_cast<s16>((gtl & 0x7FFF) + ox))});
    const s32 tly = std::max({Hi16(stl), static_cast<s32>(static_cast<s16>(((wtl >> 16) & 0x7FFF) + oy)),
                              static_cast<s32>(static_cast<s16>(((gtl >> 16) & 0x7FFF) + oy))});
    const s32 brx = std::min({Lo16(sbr), static_cast<s32>(static_cast<s16>((wbr & 0x7FFF) + ox)),
                              static_cast<s32>(static_cast<s16>((gbr & 0x7FFF) + ox))});
    const s32 bry = std::min({Hi16(sbr), static_cast<s32>(static_cast<s16>(((wbr >> 16) & 0x7FFF) + oy)),
                              static_cast<s32>(static_cast<s16>(((gbr >> 16) & 0x7FFF) + oy))});
    const bool vport_scissor = (r.Get(kPaScModeCntl0) >> 1) & 1;
    std::array<VkViewport, 16>& vps = out.viewports;
    std::array<VkRect2D, 16>& scs = out.scissors;
    u32 n = 0;
    for (u32 i = 0; i < 16; ++i) {
        const u32 base = kViewport0 + i * 6;
        const float xscale_raw = F(r, base + 0);
        if (xscale_raw == 0.0f) {
            continue;
        }
        const float zscale = (vte >> 4) & 1 ? F(r, base + 4) : 1.0f;
        const float zoffset = (vte >> 5) & 1 ? F(r, base + 5) : 0.0f;
        VkViewport v{};
        if (((clip >> 19) & 1) == 0) { // [-W, W]
            v.minDepth = zoffset - zscale;
            v.maxDepth = zoffset + zscale;
        } else {
            v.minDepth = zoffset;
            v.maxDepth = zoffset + zscale;
        }
        v.minDepth = std::clamp(v.minDepth, 0.0f, 1.0f);
        v.maxDepth = std::clamp(v.maxDepth, 0.0f, 1.0f);
        if ((clip >> 16) & 1) { // clipping disabled: the shader maps screen space into a 16K window
            v.x = 0.0f;
            v.y = 0.0f;
            v.width = static_cast<float>(std::min<u32>(in.max_viewport_width, 16384));
            v.height = static_cast<float>(std::min<u32>(in.max_viewport_height, 16384));
        } else {
            const float xscale = (vte & 1) ? xscale_raw : 1.0f;
            const float xoffset = (vte >> 1) & 1 ? F(r, base + 1) : 0.0f;
            const float yscale = (vte >> 2) & 1 ? F(r, base + 2) : 1.0f;
            const float yoffset = (vte >> 3) & 1 ? F(r, base + 3) : 0.0f;
            v.x = xoffset - xscale;
            v.y = yoffset - yscale;
            v.width = xscale * 2.0f;
            v.height = yscale * 2.0f;
            if (in.jitter) { // upscaling: the scene's sub-pixel jitter (render pixels)
                v.x += in.jitter_x;
                v.y += in.jitter_y;
            }
        }
        s32 ax = tlx, ay = tly, bx = brx, by = bry;
        if (vport_scissor) {
            const u32 vtl = r.Get(kViewportScissor0 + i * 2), vbr = r.Get(kViewportScissor0 + i * 2 + 1);
            ax = std::max(ax, static_cast<s32>(vtl & 0x7FFF));
            ay = std::max(ay, static_cast<s32>((vtl >> 16) & 0x7FFF));
            bx = std::min(std::clamp(bx, 0, 16384), static_cast<s32>(vbr & 0x7FFF));
            by = std::min(std::clamp(by, 0, 16384), static_cast<s32>((vbr >> 16) & 0x7FFF));
        }
        ax = std::max(ax, 0);
        ay = std::max(ay, 0);
        vps[n] = v;
        scs[n] = {{ax, ay}, {static_cast<u32>(std::max(bx - ax, 0)), static_cast<u32>(std::max(by - ay, 0))}};
        ++n;
    }
    if (n == 0) {
        vps[0] = {-1.0f, -1.0f, 1.0f, 1.0f, 0.0f, 1.0f};
        scs[0] = {{0, 0}, {1, 1}};
        n = 1;
    }
    if (in.movie_fit) { // (the movie draw, see Executor::movie_fit_) the viewport: the 16:9 box centred in the target
        VkViewport& v = vps[0];
        const float cx = v.x + v.width / 2, cy = v.y + v.height / 2;
        if (std::abs(v.width) / std::abs(v.height) > 16.0f / 9.0f) {
            v.width = std::copysign(std::abs(v.height) * 16.0f / 9.0f, v.width);
        } else {
            v.height = std::copysign(std::abs(v.width) * 9.0f / 16.0f, v.height);
        }
        v.x = cx - v.width / 2;
        v.y = cy - v.height / 2;
    }
    out.count = n;

    // depth / stencil
    const u32 dc = r.Get(kDbDepthControl);
    const u32 rc = r.Get(kDbRenderControl);
    const bool depth_valid = (r.Get(kDbZInfo) & 3) != 0, stencil_valid = (r.Get(kDbStencilInfo) & 1) != 0;
    out.depth_test = ((dc >> 1) & 1) && depth_valid;
    out.depth_write = out.depth_test && ((dc >> 2) & 1) && (rc & 1) == 0;
    out.depth_op = CompareOp((dc >> 4) & 7).value;
    out.bounds_test = (dc >> 3) & 1;
    out.bounds = {std::clamp(F(r, kDbDepthBoundsMin), 0.0f, 1.0f), std::clamp(F(r, kDbDepthBoundsMax), 0.0f, 1.0f)};
    const u32 pc = r.Get(kPaSuScModeCntl);
    out.bias_enable = ((pc >> 11) & 7) != 0;
    if (out.bias_enable) {
        const bool front = (pc >> 11) & 1;
        const float offset = F(r, kPolyOffsetClamp + (front ? 2 : 4));
        const float scale = F(r, kPolyOffsetClamp + (front ? 1 : 3));
        out.bias = {offset, F(r, kPolyOffsetClamp), scale / 16.0f};
    }
    out.stencil_test = (dc & 1) && stencil_valid;
    if (out.stencil_test) {
        const u32 sc = r.Get(kDbStencilControl);
        const bool backface = (dc >> 7) & 1;
        const auto ops = [&](u32 shift) {
            return std::array<VkStencilOp, 3>{StencilOp((sc >> shift) & 0xF).value, StencilOp((sc >> (shift + 4)) & 0xF).value,
                                              StencilOp((sc >> (shift + 8)) & 0xF).value};
        };
        const auto fo = ops(0);
        const auto bo = backface ? ops(12) : fo;
        const VkCompareOp ffunc = CompareOp((dc >> 8) & 7).value;
        const VkCompareOp bfunc = backface ? CompareOp((dc >> 20) & 7).value : ffunc;
        out.front = {fo[0], fo[1], fo[2], ffunc};
        out.back = {bo[0], bo[1], bo[2], bfunc};
        // (Phase 6: a G-buffer run member recorded in full has its own reference on the run's registers)
        const u32 fr = in.stencil_override ? in.stencil_override_ref : r.Get(kDbStencilRefMask);
        const u32 br = in.stencil_override ? in.stencil_override_bf : r.Get(kDbStencilRefMaskBf);
        const u32 front_ref = fr, back_ref = backface ? br : front_ref;
        const auto uses_op_val = [&](u32 shift) {
            for (u32 k = 0; k < 3; ++k) {
                if (((sc >> (shift + 4 * k)) & 0xF) == 4) { // ReplaceOp: the op value
                    return true;
                }
            }
            return false;
        };
        const bool fop = uses_op_val(0), bop = backface ? uses_op_val(12) : fop;
        const bool clear = (rc >> 1) & 1;
        out.front.reference = fop ? (front_ref >> 24) : (front_ref & 0xFF);
        out.back.reference = bop ? (back_ref >> 24) : (back_ref & 0xFF);
        out.front.write_mask = clear ? 0 : (front_ref >> 16) & 0xFF;
        out.back.write_mask = clear ? 0 : (back_ref >> 16) & 0xFF;
        out.front.compare_mask = (front_ref >> 8) & 0xFF;
        out.back.compare_mask = (back_ref >> 8) & 0xFF;
    } else {
        out.front = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0, 0, 0};
        out.back = out.front;
    }
    // primitive state
    const bool rect_quad = st.prim_type == 17 || st.prim_type == 19;
    const auto topo = PrimitiveType(st.prim_type).value;
    const bool list = topo == VK_PRIMITIVE_TOPOLOGY_POINT_LIST || topo == VK_PRIMITIVE_TOPOLOGY_LINE_LIST ||
                      topo == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST ||
                      topo == VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY ||
                      topo == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY;
    out.restart = (r.Get(kVgtMultiPrimIbResetEn) & 1) && indexed && (in.list_restart || !list) &&
                  (in.patch_list_restart || !rect_quad);
    out.discard = (clip >> 22) & 1;
    const auto culled = IsPrimitiveCulled(st.prim_type);
    out.cull = culled.value ? CullMode(pc & 3).value : VK_CULL_MODE_NONE;
    out.front_face = FrontFace((pc >> 2) & 1).value;
    out.blend = {F(r, kCbBlendRed), F(r, kCbBlendRed + 1), F(r, kCbBlendRed + 2), F(r, kCbBlendRed + 3)};
    out.color_masks_count = static_cast<u32>(std::bit_width(st.mrt_mask & 0xFFu));
    for (u32 i = 0; i < out.color_masks_count; ++i) {
        out.color_masks[i] = st.targets[i].write_mask & 0xF;
    }
    return out;
}

} // namespace SecondSon::Gpu::Vk
