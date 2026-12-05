// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/board_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <map>
#include <stdexcept>
#include <unordered_map>

#include "render/board_glow.hpp"
#include "render/panel_alive.hpp"
#include "shaders.hpp"
#include "view/adjacent.hpp"
#ifdef CB_HAVE_IMGUI
#include "render/play_surface.hpp"  // the board as its shape (M17)
#include "render/slab_skin.hpp"     // the flexible skin (M25.4)
#include "view/piece_tint.hpp"
#endif

namespace cb::render {
namespace {

/// Mirrors never change; without a hover the colour is untouched, bit for bit.
view::Rgba hoveredSeam(view::Rgba c, std::uint8_t axis, view::SeamKind kind,
                       int highlight) {
  if (highlight < 0 || kind == view::SeamKind::Mirror) return c;
  const float k = axis == highlight ? kSeamHoverGain : kSeamHoverDim;
  return view::Rgba{c.r * k, c.g * k, c.b * k, c.a};
}

/// M27 item 4: a bright rail's colour multiplier saturates in the tone curve (a
/// cylinder's only axis hardly changed), so the hovered axis's flat rails are also wider.
float hoveredRailWidth(std::uint8_t axis, view::SeamKind kind, int highlight) {
  return highlight >= 0 && kind != view::SeamKind::Mirror && axis == highlight
             ? kSeamHoverWidth
             : 1.0f;
}

struct PushConstants {
  view::Mat4 viewProj{};
  float lightDir[4]{-0.42f, -0.55f, -0.72f, 0.0f};
  /// The camera position, so a fragment can turn its normal toward the eye. A
  /// non-orientable shape (a Klein bottle) cannot have a globally consistent outward
  /// normal, so shading by its sign would show the unavoidable flip as a seam; facing
  /// the normal at the viewer makes the flip invisible.
  float eyePos[4]{0.0f, 0.0f, 0.0f, 1.0f};
  /// Theme-controlled cool rim and glow strength; unused by matte, metal and wood.
  float material[4]{0.21f, 0.88f, 1.0f, 1.35f};
  float visual[4]{};
};
static_assert(sizeof(PushConstants) == 128);
static_assert(offsetof(PushConstants, visual) == 112);

struct BackdropPush {
  float inner[4]{};                           // rgb: board emission; w: legacy dither
  float outer[4]{};                           // the room's colour
  float params[4]{0.5f, 0.45f, 0.0f, 0.45f};  // board centre uv, stars on, vignette
  float board[4]{0.3f, 0.3f, 0.35f, 1.0f};    // half-size uv, floor spill, intensity
  float right[4]{};                           // camera right, tan(fovY/2)
  float up[4]{};                              // camera up, aspect
  float fwd[4]{};                             // camera forward, seconds
  float map[4]{};                             // uv -> board ndc scale/bias
};
static_assert(sizeof(BackdropPush) == 128);

struct BlurPush {
  float direction[2]{};
  float strength{0};
  float dim{0};
  float ground[4]{};
};
static_assert(sizeof(BlurPush) == 32);

struct DofPush {
  float direction[2]{};
  float focus{1}, cocScale{0}, maxPx{0}, nearZ{0.1f}, farZ{1000.f}, floorPx{0};
  float spot[2]{}, spotRadius{0}, spotFeather{1}, spotFraction{1}, pad[3]{};
};
static_assert(sizeof(DofPush) == 64);

// The contact shadow (M18.2). The disc mesh's radius is half its extent, so an instance
// scale of 0.68 wants a world radius of 0.34: a touch wider than a piece's own foot
// (about 0.27) so the contact shows around the base, and still inside the cell (half
// extent 0.46). Lifted a hair above the board so it never z-fights the square it grounds.
constexpr float kShadowScale = 0.68f;
// Hover aids (M20). The hints are deliberately faint: under the 0.22 last-move tint.
constexpr float kPeekTint = 0.55f;
constexpr float kHintAttackerTint = 0.32f;
constexpr float kHintPathTint = 0.18f;
// The square under the pointer is always a little brighter.
constexpr float kHoverBrighten = 0.14f;
// The tiled view (M22.2): how far the centre's glued rails fade once the copies have
// arrived, so the edge that now visibly leads somewhere reads as joined, not walled. The
// copies' dim and opacity are shared with the flat tokens in view/adjacent.hpp.
constexpr float kAdjacentRailFade = 0.55f;
// The last move's tint, shared by the centre and its copies.
constexpr float kLastMoveTint = 0.22f;
// Intermediate cells of a selected move's route (M26.7b): lighter than a target's 0.72.
constexpr float kMovePathTint = 0.30f;

/// The `Instance::fxCell` of a cell, or of the piece standing on it. A copy cell passes
/// its own record (`InstanceSet::adjacentFx`) in the same numbering as a cell id.
float fxIndex(CellId cell, bool piece) {
  return 2.0f * (static_cast<float>(cell) + 1.0f) + (piece ? 1.0f : 0.0f);
}

bool cellIn(std::span<const CellId> s, CellId c) {
  return std::find(s.begin(), s.end(), c) != s.end();
}
constexpr float kShadowLift = 0.004f;

void toFloat4(const view::Rgba& c, float out[4]) {
  out[0] = c.r;
  out[1] = c.g;
  out[2] = c.b;
  out[3] = c.a;
}

}  // namespace

const MeshRange& opaqueBoardRange(const MeshLibrary& meshes, std::size_t shape,
                                  const BoardOptions& options,
                                  const InstanceSet& set) noexcept {
  if (options.vrLight && set.surfaceIndices.empty() &&
      shape == static_cast<std::size_t>(Archetype::Cell))
    return meshes.lightCellRange;
  return meshes.ranges[shape];
}

view::Rgba vrLightColor(const view::Rgba& fill, const view::Theme& theme) {
  const view::Rgba led = theme.ember;
  return {std::min(1.0f, fill.r * 2.0f + led.r * 0.10f),
          std::min(1.0f, fill.g * 2.0f + led.g * 0.10f),
          std::min(1.0f, fill.b * 2.0f + led.b * 0.10f), kVrLightOpacity};
}

float shaderMaterial(view::Material m, Cut cut, float variation) {
  if (m == view::Material::Wood)
    return (cut == Cut::Plank ? 2.0f : 6.0f) + std::clamp(variation, 0.0f, 0.99f);
  if (m == view::Material::Metal) return 1.0f;
  if (m == view::Material::Glass) return 3.0f;
  if (m == view::Material::Hologram) return 4.0f;
  if (m == view::Material::Glow) return 5.0f;
  if (m == view::Material::Led) return 7.0f;
  if (m == view::Material::Sky) return 8.0f;
  if (m == view::Material::Projected) return 9.0f;
  return 0.0f;
}

namespace {
std::uint32_t materialHash(std::uint32_t key) {
  std::uint32_t x = key * 0x9E3779B1u;
  x ^= x >> 16;
  x *= 0x7FEB352Du;
  x ^= x >> 15;
  x *= 0x846CA68Bu;
  x ^= x >> 16;
  return x;
}

float hash01(std::uint32_t key) {
  return static_cast<float>(materialHash(key) >> 8) * (1.0f / 16777216.0f);
}

float panelSeed(CellId cell) {
  // Exactly represented 16-bit phase; zero is reserved for synthetic steady panels.
  return static_cast<float>(1u + materialHash(cell) % 65535u) / 65536.0f;
}

float pieceMaterial(const view::Theme& t, Piece piece, bool vrLight) {
  const std::uint32_t key = 2u * static_cast<std::uint32_t>(piece.type) +
                            (piece.colorOf() == Color::White ? 0u : 1u);
  return shaderMaterial(vrLight ? view::Material::Hologram : t.materials.pieces,
                        Cut::Turned, 0.99f * hash01(key));
}

float surfaceOpacity(const view::Theme& theme, const BoardOptions& options) {
  // The glass alternative reveals the far sheet of a folded board by default.
  // An explicit ghost below one still takes precedence for either theme.
  return theme.materials.cells == view::Material::Glass && options.surfaceGhost >= 0.99f
             ? 0.58f
             : options.surfaceGhost;
}

view::Rgba mix(const view::Rgba& a, const view::Rgba& b, float t) {
  return view::Rgba{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t,
                    a.a + (b.a - a.a) * t};
}

/// The slab a board stands on: `halfSpanX/Y` are measured to the slab's edge, its top
/// face `depth` under `cellBottomZ`. One construction for the ordinary board and for the
/// surface's flat sheet, so the two draw the same table (M21).
Instance plinthInstance(const view::Vec3& centre, float halfSpanX, float halfSpanY,
                        float cellBottomZ, float depth, bool present,
                        const view::Vec3& cellHalf, const view::Theme& t) {
  Instance plinth{};
  plinth.center[0] = centre.x;
  plinth.center[1] = centre.y;
  plinth.center[2] = cellBottomZ - depth;
  plinth.scale[0] = halfSpanX / cellHalf.x;
  plinth.scale[1] = halfSpanY / cellHalf.y;
  plinth.scale[2] = depth / cellHalf.z;
  // A board in the present - one a move is expected on - stands on a lit plinth, so the
  // boards to answer on are visible at a glance.
  toFloat4(present ? mix(t.boardRim, t.emberDeep, 0.55f) : t.boardRim, plinth.color);
  // A warm rim around the edge of the table, which is what makes it read as an object
  // rather than as a darker rectangle.
  toFloat4(present ? t.ember : mix(t.boardRim, t.emberDeep, 0.35f), plinth.edge);
  // A lit bezel (M23.9 B): on an emitting board the rim is the board's own light, a
  // stronger version of the plinth rim - never the seam ramp's hues.
  if (t.materials.cells == view::Material::Led)
    toFloat4(present ? t.ember : mix(t.boardRim, t.ember, 0.62f), plinth.edge);
  plinth.edgeMask = 15.0f;
  plinth.material = shaderMaterial(t.materials.plinth, Cut::Plank, 0.25f);
  return plinth;
}

view::Rgba withHover(view::Rgba fill, const view::PositionView& p, CellId c) {
  if (c == kInvalidCell || c != p.hover()) return fill;
  return mix(fill, view::Rgba{1.0f, 1.0f, 1.0f, fill.a}, kHoverBrighten);
}

/// Layer the hover hint over `fill`: attackers in blood, defenders in the peek colour.
view::Rgba withHint(view::Rgba fill, const view::PositionView& p, CellId c,
                    const view::Theme& t) {
  if (cellIn(p.hintAttackers(), c)) return mix(fill, t.blood, kHintAttackerTint);
  if (cellIn(p.hintPath(), c)) return mix(fill, t.blood, kHintPathTint);
  if (cellIn(p.hintDefenders(), c)) return mix(fill, t.peek, kHintAttackerTint);
  if (cellIn(p.hintDefendPath(), c)) return mix(fill, t.peek, kHintPathTint);
  return fill;
}

Result<void> makeBuffer(const VulkanContext& ctx, VkDeviceSize size,
                        VkBufferUsageFlags usage, VkMemoryPropertyFlags props,
                        VkBuffer& buffer, VkDeviceMemory& memory) {
  VkBufferCreateInfo bci{};
  bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bci.size = size;
  bci.usage = usage;
  if (const VkResult r = vkCreateBuffer(ctx.device(), &bci, nullptr, &buffer);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal, "cannot create buffer: " + describe(r));
  }
  VkMemoryRequirements req{};
  vkGetBufferMemoryRequirements(ctx.device(), buffer, &req);
  const auto type = ctx.findMemoryType(req.memoryTypeBits, props);
  if (!type.has_value()) return fail(type.error().code, type.error().message);
  VkMemoryAllocateInfo mai{};
  mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  mai.allocationSize = req.size;
  mai.memoryTypeIndex = *type;
  if (const VkResult r = vkAllocateMemory(ctx.device(), &mai, nullptr, &memory);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal, "cannot allocate buffer memory: " + describe(r));
  }
  vkBindBufferMemory(ctx.device(), buffer, memory, 0);
  return {};
}

Result<VkShaderModule> makeShader(const VulkanContext& ctx,
                                  std::span<const std::uint8_t> spv) {
  VkShaderModuleCreateInfo sci{};
  sci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  sci.codeSize = spv.size();
  sci.pCode = reinterpret_cast<const std::uint32_t*>(spv.data());
  VkShaderModule m = VK_NULL_HANDLE;
  if (const VkResult r = vkCreateShaderModule(ctx.device(), &sci, nullptr, &m);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal, "cannot create shader module: " + describe(r));
  }
  return m;
}

}  // namespace

view::Vec3 BoardRenderer::cellHalfExtent() {
  return view::Vec3{0.46f, 0.46f, 0.055f};
}

void BoardRenderer::setVisualTime(double seconds) noexcept {
  visualTime_ = std::isfinite(seconds) && seconds >= 0 ? seconds : 0;
}

Result<BoardRenderer> BoardRenderer::create(const VulkanContext& ctx,
                                            VkFormat colorFormat) {
  BoardRenderer r;
  r.ctx_ = &ctx;
  r.colorFormat_ = colorFormat;
  r.deviceLod_ = lodProfileFor(ctx.deviceType());
  r.meshes_ = MeshLibrary::build();
  auto implant = ImplantLayer::create(ctx, colorFormat);
  if (!implant) return fail(implant.error().code, implant.error().message);
  r.implant_ = std::move(*implant);
  if (PostProcess::supported(ctx)) {
    auto post = PostProcess::create(ctx, colorFormat);
    if (!post.has_value()) return fail(post.error().code, post.error().message);
    r.post_ = std::move(*post);
  } else {
    r.postUnavailable_ =
        "post-processing unavailable: the device cannot filter, blend and multisample "
        "16-bit float colour";
  }
  if (auto ok = r.buildPipeline(); !ok.has_value())
    return fail(ok.error().code, ok.error().message);
  if (auto ok = r.buildBlurPipeline(); !ok.has_value())
    return fail(ok.error().code, ok.error().message);
  if (ctx.depthSampleable()) {
    if (auto ok = r.buildDofPipeline(); !ok.has_value())
      return fail(ok.error().code, ok.error().message);
  }
  if (auto ok = r.buildBackdropPipeline(); !ok.has_value())
    return fail(ok.error().code, ok.error().message);
  if (auto ok = r.uploadGeometry(); !ok.has_value())
    return fail(ok.error().code, ok.error().message);
  return r;
}

Result<void> BoardRenderer::buildPipeline() {
  const auto vs = makeShader(*ctx_, spv::board_vert_spv_span());
  if (!vs.has_value()) return fail(vs.error().code, vs.error().message);
  vert_ = *vs;
  const auto fs = makeShader(*ctx_, spv::board_frag_spv_span());
  if (!fs.has_value()) return fail(fs.error().code, fs.error().message);
  frag_ = *fs;

  if (auto ok = buildFxDescriptors(); !ok.has_value()) return ok;
  VkPushConstantRange push{};
  push.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
  push.size = sizeof(PushConstants);
  VkPipelineLayoutCreateInfo plci{};
  plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  plci.setLayoutCount = 1;
  plci.pSetLayouts = &fxSetLayout_;
  plci.pushConstantRangeCount = 1;
  plci.pPushConstantRanges = &push;
  if (const VkResult r = vkCreatePipelineLayout(ctx_->device(), &plci, nullptr, &layout_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal, "cannot create pipeline layout: " + describe(r));
  }

  const VkVertexInputBindingDescription bindings[2]{
      {0, sizeof(MeshVertex), VK_VERTEX_INPUT_RATE_VERTEX},
      {1, sizeof(Instance), VK_VERTEX_INPUT_RATE_INSTANCE}};
  // Sixteen locations, the Vulkan-guaranteed minimum: the edge mask, roll and fx cell are
  // adjacent floats in `Instance` and share one vec3 attribute.
  static_assert(offsetof(Instance, roll) == offsetof(Instance, edgeMask) + sizeof(float));
  static_assert(offsetof(Instance, fxCell) == offsetof(Instance, roll) + sizeof(float));
  const VkVertexInputAttributeDescription attrs[16]{
      {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(MeshVertex, pos)},
      {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(MeshVertex, normal)},
      {2, 0, VK_FORMAT_R32_SFLOAT, offsetof(MeshVertex, height)},
      {11, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(MeshVertex, color)},
      {12, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(MeshVertex, panelCoord)},
      {13, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(MeshVertex, panelSignal)},
      {15, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(MeshVertex, panelPrev)},
      {3, 1, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Instance, center)},
      {4, 1, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Instance, scale)},
      {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Instance, color)},
      {6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Instance, edge)},
      {7, 1, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Instance, edgeMask)},
      {8, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Instance, panelPrev)},
      {9, 1, VK_FORMAT_R32_SFLOAT, offsetof(Instance, material)},
      {10, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Instance, quat)},
      {14, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Instance, panelSignal)},
  };

  VkPipelineVertexInputStateCreateInfo vi{};
  vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  vi.vertexBindingDescriptionCount = 2;
  vi.pVertexBindingDescriptions = bindings;
  vi.vertexAttributeDescriptionCount = 16;
  vi.pVertexAttributeDescriptions = attrs;

  VkPipelineInputAssemblyStateCreateInfo ia{};
  ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

  VkPipelineViewportStateCreateInfo vp{};
  vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  vp.viewportCount = 1;
  vp.scissorCount = 1;

  VkPipelineRasterizationStateCreateInfo rs{};
  rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  // The generated meshes are not consistently wound, and a piece with a missing face is
  // a far worse bug than the handful of triangles culling would have saved.
  rs.cullMode = VK_CULL_MODE_NONE;
  rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  rs.lineWidth = 1.0f;

  VkPipelineMultisampleStateCreateInfo ms{};
  ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  // Matches the target's multisampled attachment (M4.8, MSAA); the blur stays single.
  ms.rasterizationSamples = OffscreenTarget::kSampleCount;

  VkPipelineDepthStencilStateCreateInfo ds{};
  ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
  ds.depthTestEnable = VK_TRUE;
  ds.depthWriteEnable = VK_TRUE;
  ds.depthCompareOp = VK_COMPARE_OP_LESS;

  VkPipelineColorBlendAttachmentState blend{};
  blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendStateCreateInfo cb{};
  cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  cb.attachmentCount = 1;
  cb.pAttachments = &blend;

  const VkDynamicState dynamics[2]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dy{};
  dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dy.dynamicStateCount = 2;
  dy.pDynamicStates = dynamics;

  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = vert_;
  stages[0].pName = "main";
  stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = frag_;
  stages[1].pName = "main";

  const VkFormat colorFormat = colorFormat_;
  VkPipelineRenderingCreateInfo rendering{};
  rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachmentFormats = &colorFormat;
  rendering.depthAttachmentFormat = OffscreenTarget::kDepthFormat;

  VkGraphicsPipelineCreateInfo gpi{};
  gpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  gpi.pNext = &rendering;
  gpi.stageCount = 2;
  gpi.pStages = stages;
  gpi.pVertexInputState = &vi;
  gpi.pInputAssemblyState = &ia;
  gpi.pViewportState = &vp;
  gpi.pRasterizationState = &rs;
  gpi.pMultisampleState = &ms;
  gpi.pDepthStencilState = &ds;
  gpi.pColorBlendState = &cb;
  gpi.pDynamicState = &dy;
  gpi.layout = layout_;
  if (const VkResult r = vkCreateGraphicsPipelines(ctx_->device(), VK_NULL_HANDLE, 1,
                                                   &gpi, nullptr, &pipeline_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal,
                "cannot create the graphics pipeline: " + describe(r));
  }

  // The geometry view's ghost board (M17.10): the same shaders and vertex input, with
  // alpha blending on and depth writes off. Drawn after the opaque pieces, it lets the
  // far side of the shape show through the near side; the pieces stay solid, which is
  // the point of seeing through.
  VkPipelineColorBlendAttachmentState blendOn{};
  blendOn.blendEnable = VK_TRUE;
  blendOn.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
  blendOn.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  blendOn.colorBlendOp = VK_BLEND_OP_ADD;
  blendOn.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
  blendOn.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  blendOn.alphaBlendOp = VK_BLEND_OP_ADD;
  blendOn.colorWriteMask = blend.colorWriteMask;
  VkPipelineColorBlendStateCreateInfo cbOn = cb;
  cbOn.pAttachments = &blendOn;
  VkPipelineDepthStencilStateCreateInfo dsNoWrite = ds;
  dsNoWrite.depthWriteEnable = VK_FALSE;
  VkGraphicsPipelineCreateInfo gpiOn = gpi;
  gpiOn.pColorBlendState = &cbOn;
  gpiOn.pDepthStencilState = &dsNoWrite;
  if (const VkResult r = vkCreateGraphicsPipelines(
          ctx_->device(), VK_NULL_HANDLE, 1, &gpiOn, nullptr, &surfaceBlendPipeline_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal,
                "cannot create the ghost board pipeline: " + describe(r));
  }
  VkPipelineColorBlendAttachmentState adjacentBlend = blendOn;
  adjacentBlend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
  VkPipelineColorBlendStateCreateInfo cbAdjacent = cbOn;
  cbAdjacent.pAttachments = &adjacentBlend;
  VkGraphicsPipelineCreateInfo gpiAdjacent = gpiOn;
  gpiAdjacent.pColorBlendState = &cbAdjacent;
  if (const VkResult r = vkCreateGraphicsPipelines(
          ctx_->device(), VK_NULL_HANDLE, 1, &gpiAdjacent, nullptr, &adjacentPipeline_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal,
                "cannot create the adjacent-light pipeline: " + describe(r));
  }
  if (!post_.valid()) return {};
  // The float scene attachment's variants (ADR-0025): identical state, other format.
  const VkFormat hdrFormat = PostProcess::kSceneFormat;
  rendering.pColorAttachmentFormats = &hdrFormat;
  if (const VkResult r = vkCreateGraphicsPipelines(ctx_->device(), VK_NULL_HANDLE, 1,
                                                   &gpi, nullptr, &hdrPipeline_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal,
                "cannot create the HDR graphics pipeline: " + describe(r));
  }
  if (const VkResult r = vkCreateGraphicsPipelines(ctx_->device(), VK_NULL_HANDLE, 1,
                                                   &gpiOn, nullptr, &hdrBlendPipeline_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal,
                "cannot create the HDR ghost board pipeline: " + describe(r));
  }
  if (const VkResult r =
          vkCreateGraphicsPipelines(ctx_->device(), VK_NULL_HANDLE, 1, &gpiAdjacent,
                                    nullptr, &hdrAdjacentPipeline_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal,
                "cannot create the HDR adjacent-light pipeline: " + describe(r));
  }
  return {};
}

Result<void> BoardRenderer::buildBlurPipeline() {
  const auto vs = makeShader(*ctx_, spv::blur_vert_spv_span());
  if (!vs.has_value()) return fail(vs.error().code, vs.error().message);
  blurVert_ = *vs;
  const auto fs = makeShader(*ctx_, spv::blur_frag_spv_span());
  if (!fs.has_value()) return fail(fs.error().code, fs.error().message);
  blurFrag_ = *fs;

  VkSamplerCreateInfo sci{};
  sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  sci.magFilter = VK_FILTER_LINEAR;
  sci.minFilter = VK_FILTER_LINEAR;
  // Clamped, not wrapped: a blur that samples past the edge must not fetch the far side
  // of the frame and smear it back in.
  sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
  if (const VkResult r = vkCreateSampler(ctx_->device(), &sci, nullptr, &blurSampler_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal, "cannot create the blur sampler: " + describe(r));
  }

  VkDescriptorSetLayoutBinding binding{};
  binding.binding = 0;
  binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  binding.descriptorCount = 1;
  binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  VkDescriptorSetLayoutCreateInfo dlci{};
  dlci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  dlci.bindingCount = 1;
  dlci.pBindings = &binding;
  if (const VkResult r =
          vkCreateDescriptorSetLayout(ctx_->device(), &dlci, nullptr, &blurSetLayout_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal, "cannot create the blur set layout: " + describe(r));
  }

  VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                            2 * kFramesInFlight};
  VkDescriptorPoolCreateInfo dpci{};
  dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  dpci.maxSets = 2 * kFramesInFlight;
  dpci.poolSizeCount = 1;
  dpci.pPoolSizes = &size;
  if (const VkResult r =
          vkCreateDescriptorPool(ctx_->device(), &dpci, nullptr, &blurPool_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal, "cannot create the blur pool: " + describe(r));
  }

  // Two sets per frame in flight: a frame that samples the colour image and one that
  // samples the scratch, each rewritten only by its own slot.
  std::array<VkDescriptorSetLayout, 2 * kFramesInFlight> layouts{};
  layouts.fill(blurSetLayout_);
  VkDescriptorSetAllocateInfo dsai{};
  dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  dsai.descriptorPool = blurPool_;
  dsai.descriptorSetCount = static_cast<std::uint32_t>(layouts.size());
  dsai.pSetLayouts = layouts.data();
  std::array<VkDescriptorSet, 2 * kFramesInFlight> sets{};
  if (const VkResult r = vkAllocateDescriptorSets(ctx_->device(), &dsai, sets.data());
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal, "cannot allocate the blur sets: " + describe(r));
  }
  for (std::uint32_t f = 0; f < kFramesInFlight; ++f) {
    blurFromColor_[f] = sets[2 * f];
    blurFromScratch_[f] = sets[2 * f + 1];
  }

  VkPushConstantRange push{};
  push.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  push.size = sizeof(BlurPush);
  VkPipelineLayoutCreateInfo plci{};
  plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  plci.setLayoutCount = 1;
  plci.pSetLayouts = &blurSetLayout_;
  plci.pushConstantRangeCount = 1;
  plci.pPushConstantRanges = &push;
  if (const VkResult r =
          vkCreatePipelineLayout(ctx_->device(), &plci, nullptr, &blurLayout_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal, "cannot create the blur layout: " + describe(r));
  }

  // No vertex input at all: the shader builds a full-screen triangle from its index.
  VkPipelineVertexInputStateCreateInfo vi{};
  vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  VkPipelineInputAssemblyStateCreateInfo ia{};
  ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo vp{};
  vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  vp.viewportCount = 1;
  vp.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo rs{};
  rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.cullMode = VK_CULL_MODE_NONE;
  rs.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo ms{};
  ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineDepthStencilStateCreateInfo ds{};
  ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
  VkPipelineColorBlendAttachmentState blend{};
  blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendStateCreateInfo cb{};
  cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  cb.attachmentCount = 1;
  cb.pAttachments = &blend;
  const VkDynamicState dynamics[2]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dy{};
  dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dy.dynamicStateCount = 2;
  dy.pDynamicStates = dynamics;

  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = blurVert_;
  stages[0].pName = "main";
  stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = blurFrag_;
  stages[1].pName = "main";

  const VkFormat colorFormat = colorFormat_;
  VkPipelineRenderingCreateInfo rendering{};
  rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachmentFormats = &colorFormat;

  VkGraphicsPipelineCreateInfo gpi{};
  gpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  gpi.pNext = &rendering;
  gpi.stageCount = 2;
  gpi.pStages = stages;
  gpi.pVertexInputState = &vi;
  gpi.pInputAssemblyState = &ia;
  gpi.pViewportState = &vp;
  gpi.pRasterizationState = &rs;
  gpi.pMultisampleState = &ms;
  gpi.pDepthStencilState = &ds;
  gpi.pColorBlendState = &cb;
  gpi.pDynamicState = &dy;
  gpi.layout = blurLayout_;
  if (const VkResult r = vkCreateGraphicsPipelines(ctx_->device(), VK_NULL_HANDLE, 1,
                                                   &gpi, nullptr, &blurPipeline_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal, "cannot create the blur pipeline: " + describe(r));
  }
  return {};
}

Result<void> BoardRenderer::buildDofPipeline() {
  const auto fs = makeShader(*ctx_, spv::dof_frag_spv_span());
  if (!fs.has_value()) return fail(fs.error().code, fs.error().message);
  dofFrag_ = *fs;
  VkDescriptorSetLayoutBinding bindings[2]{};
  for (std::uint32_t i = 0; i < 2; ++i) {
    bindings[i].binding = i;
    bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[i].descriptorCount = 1;
    bindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  }
  VkDescriptorSetLayoutCreateInfo dlci{};
  dlci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  dlci.bindingCount = 2;
  dlci.pBindings = bindings;
  if (const VkResult r =
          vkCreateDescriptorSetLayout(ctx_->device(), &dlci, nullptr, &dofSetLayout_);
      r != VK_SUCCESS)
    return fail(ErrorCode::Internal,
                "cannot create the depth-of-field set layout: " + describe(r));
  VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                            4 * kFramesInFlight};
  VkDescriptorPoolCreateInfo dpci{};
  dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  dpci.maxSets = 2 * kFramesInFlight;
  dpci.poolSizeCount = 1;
  dpci.pPoolSizes = &size;
  if (const VkResult r =
          vkCreateDescriptorPool(ctx_->device(), &dpci, nullptr, &dofPool_);
      r != VK_SUCCESS)
    return fail(ErrorCode::Internal,
                "cannot create the depth-of-field pool: " + describe(r));
  std::array<VkDescriptorSetLayout, 2 * kFramesInFlight> layouts{};
  layouts.fill(dofSetLayout_);
  VkDescriptorSetAllocateInfo dsai{};
  dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  dsai.descriptorPool = dofPool_;
  dsai.descriptorSetCount = static_cast<std::uint32_t>(layouts.size());
  dsai.pSetLayouts = layouts.data();
  std::array<VkDescriptorSet, 2 * kFramesInFlight> sets{};
  if (const VkResult r = vkAllocateDescriptorSets(ctx_->device(), &dsai, sets.data());
      r != VK_SUCCESS)
    return fail(ErrorCode::Internal,
                "cannot allocate the depth-of-field sets: " + describe(r));
  for (std::uint32_t f = 0; f < kFramesInFlight; ++f) {
    dofFromColor_[f] = sets[2 * f];
    dofFromScratch_[f] = sets[2 * f + 1];
  }
  VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(DofPush)};
  VkPipelineLayoutCreateInfo plci{};
  plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  plci.setLayoutCount = 1;
  plci.pSetLayouts = &dofSetLayout_;
  plci.pushConstantRangeCount = 1;
  plci.pPushConstantRanges = &push;
  if (const VkResult r =
          vkCreatePipelineLayout(ctx_->device(), &plci, nullptr, &dofLayout_);
      r != VK_SUCCESS)
    return fail(ErrorCode::Internal,
                "cannot create the depth-of-field layout: " + describe(r));

  VkPipelineVertexInputStateCreateInfo vi{};
  vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  VkPipelineInputAssemblyStateCreateInfo ia{};
  ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo vp{};
  vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  vp.viewportCount = 1;
  vp.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo rs{};
  rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.cullMode = VK_CULL_MODE_NONE;
  rs.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo ms{};
  ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineDepthStencilStateCreateInfo ds{};
  ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
  VkPipelineColorBlendAttachmentState blend{};
  blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendStateCreateInfo cb{};
  cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  cb.attachmentCount = 1;
  cb.pAttachments = &blend;
  const VkDynamicState dynamics[2]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dy{};
  dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dy.dynamicStateCount = 2;
  dy.pDynamicStates = dynamics;
  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = blurVert_;
  stages[0].pName = "main";
  stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = dofFrag_;
  stages[1].pName = "main";
  const VkFormat colorFormat = colorFormat_;
  VkPipelineRenderingCreateInfo rendering{};
  rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachmentFormats = &colorFormat;
  VkGraphicsPipelineCreateInfo gpi{};
  gpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  gpi.pNext = &rendering;
  gpi.stageCount = 2;
  gpi.pStages = stages;
  gpi.pVertexInputState = &vi;
  gpi.pInputAssemblyState = &ia;
  gpi.pViewportState = &vp;
  gpi.pRasterizationState = &rs;
  gpi.pMultisampleState = &ms;
  gpi.pDepthStencilState = &ds;
  gpi.pColorBlendState = &cb;
  gpi.pDynamicState = &dy;
  gpi.layout = dofLayout_;
  if (const VkResult r = vkCreateGraphicsPipelines(ctx_->device(), VK_NULL_HANDLE, 1,
                                                   &gpi, nullptr, &dofPipeline_);
      r != VK_SUCCESS)
    return fail(ErrorCode::Internal,
                "cannot create the depth-of-field pipeline: " + describe(r));
  return {};
}

Result<void> BoardRenderer::bindDofTarget(const OffscreenTarget& target,
                                          std::uint32_t frame) {
  if (dofBoundColor_[frame] == target.colorView() &&
      dofBoundDepth_[frame] == target.depthView())
    return {};
  VkDescriptorImageInfo images[3]{
      {blurSampler_, target.colorView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
      {blurSampler_, target.scratchView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
      {blurSampler_, target.depthView(),
       VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL}};
  VkWriteDescriptorSet writes[4]{};
  for (std::uint32_t i = 0; i < 4; ++i) {
    writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[i].dstSet = i < 2 ? dofFromColor_[frame] : dofFromScratch_[frame];
    writes[i].dstBinding = i % 2;
    writes[i].descriptorCount = 1;
    writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[i].pImageInfo = i % 2 == 1 ? &images[2] : &images[i / 2];
  }
  vkUpdateDescriptorSets(ctx_->device(), 4, writes, 0, nullptr);
  dofBoundColor_[frame] = target.colorView();
  dofBoundDepth_[frame] = target.depthView();
  return {};
}

Result<void> BoardRenderer::bindBlurTarget(const OffscreenTarget& target,
                                           std::uint32_t frame) {
  if (blurBoundColor_[frame] == target.colorView()) return {};

  VkDescriptorImageInfo fromColor{blurSampler_, target.colorView(),
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkDescriptorImageInfo fromScratch{blurSampler_, target.scratchView(),
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet writes[2]{};
  for (int i = 0; i < 2; ++i) {
    writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[i].dstSet = i == 0 ? blurFromColor_[frame] : blurFromScratch_[frame];
    writes[i].descriptorCount = 1;
    writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[i].pImageInfo = i == 0 ? &fromColor : &fromScratch;
  }
  // No device wait: the caller only records a frame after the slot's fence has signalled
  // (or, on the synchronous path, after its own submit finished), so nothing can still be
  // reading these sets.
  vkUpdateDescriptorSets(ctx_->device(), 2, writes, 0, nullptr);
  blurBoundColor_[frame] = target.colorView();
  return {};
}

Result<void> BoardRenderer::buildBackdropPipeline() {
  const auto vs = makeShader(*ctx_, spv::backdrop_vert_spv_span());
  if (!vs.has_value()) return fail(vs.error().code, vs.error().message);
  backdropVert_ = *vs;
  const auto fs = makeShader(*ctx_, spv::backdrop_frag_spv_span());
  if (!fs.has_value()) return fail(fs.error().code, fs.error().message);
  backdropFrag_ = *fs;

  VkPushConstantRange push{};
  push.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  push.size = sizeof(BackdropPush);
  VkPipelineLayoutCreateInfo plci{};
  plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  plci.pushConstantRangeCount = 1;
  plci.pPushConstantRanges = &push;
  if (const VkResult r =
          vkCreatePipelineLayout(ctx_->device(), &plci, nullptr, &backdropLayout_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal, "cannot create the backdrop layout: " + describe(r));
  }

  // No vertex input at all: the shader derives a full-screen triangle from the index.
  VkPipelineVertexInputStateCreateInfo vi{};
  vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  VkPipelineInputAssemblyStateCreateInfo ia{};
  ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo vp{};
  vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  vp.viewportCount = 1;
  vp.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo rs{};
  rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.cullMode = VK_CULL_MODE_NONE;
  rs.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo ms{};
  ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  // The backdrop fills the same multisampled attachment the board does.
  ms.rasterizationSamples = OffscreenTarget::kSampleCount;
  // It is behind everything, so it neither tests nor writes depth.
  VkPipelineDepthStencilStateCreateInfo ds{};
  ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
  VkPipelineColorBlendAttachmentState blend{};
  blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendStateCreateInfo cb{};
  cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  cb.attachmentCount = 1;
  cb.pAttachments = &blend;
  const VkDynamicState dynamics[2]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dy{};
  dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dy.dynamicStateCount = 2;
  dy.pDynamicStates = dynamics;

  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = backdropVert_;
  stages[0].pName = "main";
  stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = backdropFrag_;
  stages[1].pName = "main";

  const VkFormat colorFormat = colorFormat_;
  VkPipelineRenderingCreateInfo rendering{};
  rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachmentFormats = &colorFormat;
  rendering.depthAttachmentFormat = OffscreenTarget::kDepthFormat;

  VkGraphicsPipelineCreateInfo gpi{};
  gpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  gpi.pNext = &rendering;
  gpi.stageCount = 2;
  gpi.pStages = stages;
  gpi.pVertexInputState = &vi;
  gpi.pInputAssemblyState = &ia;
  gpi.pViewportState = &vp;
  gpi.pRasterizationState = &rs;
  gpi.pMultisampleState = &ms;
  gpi.pDepthStencilState = &ds;
  gpi.pColorBlendState = &cb;
  gpi.pDynamicState = &dy;
  gpi.layout = backdropLayout_;
  if (const VkResult r = vkCreateGraphicsPipelines(ctx_->device(), VK_NULL_HANDLE, 1,
                                                   &gpi, nullptr, &backdropPipeline_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal,
                "cannot create the backdrop pipeline: " + describe(r));
  }
  if (!post_.valid()) return {};
  const VkFormat hdrFormat = PostProcess::kSceneFormat;
  rendering.pColorAttachmentFormats = &hdrFormat;
  if (const VkResult r = vkCreateGraphicsPipelines(ctx_->device(), VK_NULL_HANDLE, 1,
                                                   &gpi, nullptr, &hdrBackdropPipeline_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal,
                "cannot create the HDR backdrop pipeline: " + describe(r));
  }
  return {};
}

Result<void> BoardRenderer::uploadGeometry() {
  vkDeviceWaitIdle(ctx_->device());
  if (vertexBuffer_ != VK_NULL_HANDLE)
    vkDestroyBuffer(ctx_->device(), vertexBuffer_, nullptr);
  if (vertexMem_ != VK_NULL_HANDLE) vkFreeMemory(ctx_->device(), vertexMem_, nullptr);
  if (indexBuffer_ != VK_NULL_HANDLE)
    vkDestroyBuffer(ctx_->device(), indexBuffer_, nullptr);
  if (indexMem_ != VK_NULL_HANDLE) vkFreeMemory(ctx_->device(), indexMem_, nullptr);
  vertexBuffer_ = indexBuffer_ = VK_NULL_HANDLE;
  vertexMem_ = indexMem_ = VK_NULL_HANDLE;

  const VkDeviceSize vbytes = meshes_.vertices.size() * sizeof(MeshVertex);
  const VkDeviceSize ibytes = meshes_.indices.size() * sizeof(std::uint16_t);
  const auto hostProps =
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

  if (auto r = makeBuffer(*ctx_, vbytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, hostProps,
                          vertexBuffer_, vertexMem_);
      !r.has_value()) {
    return r;
  }
  if (auto r = makeBuffer(*ctx_, ibytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, hostProps,
                          indexBuffer_, indexMem_);
      !r.has_value()) {
    return r;
  }

  void* mapped = nullptr;
  vkMapMemory(ctx_->device(), vertexMem_, 0, vbytes, 0, &mapped);
  std::memcpy(mapped, meshes_.vertices.data(), vbytes);
  vkUnmapMemory(ctx_->device(), vertexMem_);
  vkMapMemory(ctx_->device(), indexMem_, 0, ibytes, 0, &mapped);
  std::memcpy(mapped, meshes_.indices.data(), ibytes);
  vkUnmapMemory(ctx_->device(), indexMem_);
  return {};
}

Result<void> BoardRenderer::ensureInstanceCapacity(std::uint32_t frame,
                                                   std::size_t count) {
  if (count <= instanceCapacity_[frame]) return {};
  if (instanceBuffer_[frame] != VK_NULL_HANDLE) {
    vkDeviceWaitIdle(ctx_->device());
    vkDestroyBuffer(ctx_->device(), instanceBuffer_[frame], nullptr);
    vkFreeMemory(ctx_->device(), instanceMem_[frame], nullptr);
    instanceBuffer_[frame] = VK_NULL_HANDLE;
    instanceMem_[frame] = VK_NULL_HANDLE;
  }
  const std::size_t capacity = std::max<std::size_t>(count * 2, 4096);
  if (auto r = makeBuffer(
          *ctx_, capacity * sizeof(Instance), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
          instanceBuffer_[frame], instanceMem_[frame]);
      !r.has_value()) {
    return r;
  }
  instanceCapacity_[frame] = capacity;
  return {};
}

Result<void> BoardRenderer::buildFxDescriptors() {
  VkDescriptorSetLayoutBinding binding{};
  binding.binding = 0;
  binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
  binding.descriptorCount = 1;
  binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  VkDescriptorSetLayoutCreateInfo lci{};
  lci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  const std::array<VkDescriptorSetLayoutBinding, 2> bindings{
      binding, VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1,
                                            VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
  lci.bindingCount = static_cast<std::uint32_t>(bindings.size());
  lci.pBindings = bindings.data();
  if (const VkResult r =
          vkCreateDescriptorSetLayout(ctx_->device(), &lci, nullptr, &fxSetLayout_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal,
                "cannot create the effect set layout: " + describe(r));
  }
  const VkDescriptorPoolSize sizes[]{
      {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kFramesInFlight},
      {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight}};
  VkDescriptorPoolCreateInfo pci{};
  pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  pci.maxSets = kFramesInFlight;
  pci.poolSizeCount = 2;
  pci.pPoolSizes = sizes;
  if (const VkResult r = vkCreateDescriptorPool(ctx_->device(), &pci, nullptr, &fxPool_);
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal, "cannot create the effect pool: " + describe(r));
  }
  std::array<VkDescriptorSetLayout, kFramesInFlight> layouts;
  layouts.fill(fxSetLayout_);
  VkDescriptorSetAllocateInfo ai{};
  ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  ai.descriptorPool = fxPool_;
  ai.descriptorSetCount = kFramesInFlight;
  ai.pSetLayouts = layouts.data();
  if (const VkResult r = vkAllocateDescriptorSets(ctx_->device(), &ai, fxSets_.data());
      r != VK_SUCCESS) {
    return fail(ErrorCode::Internal, "cannot allocate the effect sets: " + describe(r));
  }
  return {};
}

Result<void> BoardRenderer::uploadLights(std::uint32_t frame) {
  if (lightBuffer_[frame] == VK_NULL_HANDLE) {
    if (auto r = makeBuffer(
            *ctx_, sizeof(GpuLightBlock), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            lightBuffer_[frame], lightMem_[frame]);
        !r)
      return r;
    const VkDescriptorBufferInfo info{lightBuffer_[frame], 0, sizeof(GpuLightBlock)};
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = fxSets_[frame];
    write.dstBinding = 1;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    write.pBufferInfo = &info;
    vkUpdateDescriptorSets(ctx_->device(), 1, &write, 0, nullptr);
  }
  void* mapped = nullptr;
  const auto result =
      vkMapMemory(ctx_->device(), lightMem_[frame], 0, sizeof(GpuLightBlock), 0, &mapped);
  if (result != VK_SUCCESS)
    return fail(ErrorCode::Internal, "cannot map lights: " + describe(result));
  std::memcpy(mapped, &lights_, sizeof(lights_));
  vkUnmapMemory(ctx_->device(), lightMem_[frame]);
  return {};
}

Result<void> BoardRenderer::uploadFx(std::uint32_t frame, const InstanceSet& set) {
  // The header is two vec4s (view::FxGlobals, with the record count in the last lane -
  // the buffer is larger than what a frame writes), then one 48-byte record per cell + 1.
  constexpr std::size_t kHeader = 32;
  static const view::CellFx kNeutral{};
  const std::size_t records = std::max<std::size_t>(set.cellFx.size(), 1);
  if (records > fxCapacity_[frame]) {
    if (fxBuffer_[frame] != VK_NULL_HANDLE) {
      vkDeviceWaitIdle(ctx_->device());
      vkDestroyBuffer(ctx_->device(), fxBuffer_[frame], nullptr);
      vkFreeMemory(ctx_->device(), fxMem_[frame], nullptr);
      fxBuffer_[frame] = VK_NULL_HANDLE;
      fxMem_[frame] = VK_NULL_HANDLE;
    }
    const std::size_t capacity = std::max<std::size_t>(records * 2, 1024);
    if (auto r = makeBuffer(
            *ctx_, kHeader + capacity * sizeof(view::CellFx),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            fxBuffer_[frame], fxMem_[frame]);
        !r.has_value()) {
      return r;
    }
    fxCapacity_[frame] = capacity;
    VkDescriptorBufferInfo info{fxBuffer_[frame], 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = fxSets_[frame];
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo = &info;
    vkUpdateDescriptorSets(ctx_->device(), 1, &write, 0, nullptr);
  }
  void* mapped = nullptr;
  vkMapMemory(ctx_->device(), fxMem_[frame], 0, kHeader + records * sizeof(view::CellFx),
              0, &mapped);
  const view::FxGlobals& g = set.fxGlobals;
  const float header[8] = {g.bezel,   g.backdrop, g.hudDraw, g.hudLevel,
                           g.tint[0], g.tint[1],  g.tint[2], static_cast<float>(records)};
  std::memcpy(mapped, header, kHeader);
  char* out = static_cast<char*>(mapped) + kHeader;
  if (set.cellFx.empty()) {
    std::memcpy(out, &kNeutral, sizeof(view::CellFx));
  } else {
    std::memcpy(out, set.cellFx.data(), set.cellFx.size() * sizeof(view::CellFx));
  }
  vkUnmapMemory(ctx_->device(), fxMem_[frame]);
  return {};
}

Result<void> BoardRenderer::ensureSurfaceCapacity(std::uint32_t frame,
                                                  std::size_t vertices,
                                                  std::size_t indices) {
  const auto grow = [&](std::size_t want, std::size_t unit, VkBufferUsageFlags usage,
                        VkBuffer& buf, VkDeviceMemory& mem,
                        std::size_t& cap) -> Result<void> {
    if (want <= cap) return Result<void>{};
    if (buf != VK_NULL_HANDLE) {
      vkDeviceWaitIdle(ctx_->device());
      vkDestroyBuffer(ctx_->device(), buf, nullptr);
      vkFreeMemory(ctx_->device(), mem, nullptr);
      buf = VK_NULL_HANDLE;
      mem = VK_NULL_HANDLE;
    }
    const std::size_t capacity = std::max<std::size_t>(want * 2, 4096);
    if (auto r = makeBuffer(
            *ctx_, capacity * unit, usage,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            buf, mem);
        !r.has_value()) {
      return r;
    }
    cap = capacity;
    return Result<void>{};
  };
  if (auto r = grow(vertices, sizeof(MeshVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                    surfaceVertexBuffer_[frame], surfaceVertexMem_[frame],
                    surfaceVertexCapacity_[frame]);
      !r.has_value()) {
    return r;
  }
  return grow(indices, sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
              surfaceIndexBuffer_[frame], surfaceIndexMem_[frame],
              surfaceIndexCapacity_[frame]);
}

namespace {

/// A fingerprint of the bodies and icons a variant's pieces carry; zero for none. Not a
/// security hash - a change detector, so a body edited in the designer reaches the
/// screen.
std::uint64_t bodiesSignature(const VariantSpec& v) {
  std::uint64_t h = 1469598103934665603ull;
  bool any = false;
  const auto mix = [&](std::uint64_t x) {
    h ^= x + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    h *= 1099511628211ull;
  };
  const auto outline = [&](const assets::Outline& o) {
    mix(o.points.size());
    for (const assets::ModelPoint& p : o.points) {
      mix(static_cast<std::uint64_t>(static_cast<std::uint16_t>(p.x)) << 16 |
          static_cast<std::uint16_t>(p.y));
    }
  };
  for (std::size_t i = 1; i < v.pieces.size(); ++i) {
    const PieceTypeDef& p = v.pieces[i];
    if (!p.body.has_value() && !p.icon.has_value()) continue;
    any = true;
    mix(i);
    if (p.body.has_value()) {
      mix(1);
      mix(p.body->segments);
      mix(static_cast<std::uint64_t>(p.body->symmetry.kind));
      mix(p.body->symmetry.k);
      outline(p.body->profile);
      for (const assets::Element& e : p.body->elements) {
        outline(e.outline);
        mix(static_cast<std::uint64_t>(static_cast<std::uint16_t>(e.radius)) << 32 |
            static_cast<std::uint64_t>(static_cast<std::uint16_t>(e.height)) << 16 |
            static_cast<std::uint16_t>(e.lateral));
        mix(static_cast<std::uint64_t>(e.thickness) << 1 | (e.tangent ? 1u : 0u));
        mix(static_cast<std::uint64_t>(static_cast<std::uint16_t>(e.round)));
      }
      mix(static_cast<std::uint64_t>(static_cast<std::uint16_t>(p.body->scale)) << 1 |
          (p.body->smooth ? 1u : 0u));
    }
    if (p.icon.has_value()) {
      mix(2);
      for (const assets::Outline& o : p.icon->fills) outline(o);
      mix(3);
      for (const assets::Outline& o : p.icon->cuts) outline(o);
    }
  }
  return any ? (h | 1ull) : 0ull;
}

}  // namespace

namespace {
void appendLabFile(MeshLibrary& library, const io::ObjMesh& mesh) {
  MeshRange range;
  range.firstIndex = static_cast<std::uint32_t>(library.indices.size());
  range.vertexOffset = static_cast<std::int32_t>(library.vertices.size());
  range.indexCount = static_cast<std::uint32_t>(mesh.indices.size());
  float minZ = mesh.positions.front()[2], maxZ = minZ;
  for (const auto& p : mesh.positions) {
    minZ = std::min(minZ, p[2]);
    maxZ = std::max(maxZ, p[2]);
  }
  for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
    MeshVertex v{};
    std::copy(mesh.positions[i].begin(), mesh.positions[i].end(), v.pos);
    std::copy(mesh.normals[i].begin(), mesh.normals[i].end(), v.normal);
    v.height = maxZ > minZ ? (v.pos[2] - minZ) / (maxZ - minZ) : 0;
    library.vertices.push_back(v);
  }
  for (auto index : mesh.indices)
    library.indices.push_back(static_cast<std::uint16_t>(index));
  library.fileRanges.push_back(range);
}
}  // namespace
std::vector<std::uint32_t> BoardRenderer::addLabMeshes(
    const std::vector<io::ObjMesh>& meshes) {
  std::vector<std::uint32_t> ranges;
  for (const auto& mesh : meshes) {
    ranges.push_back(static_cast<std::uint32_t>(meshes_.fileRanges.size()));
    appendLabFile(meshes_, mesh);
    labMeshes_.push_back(mesh);
  }
  if (!meshes.empty()) {
    if (auto r = uploadGeometry(); !r) throw std::runtime_error(r.error().format());
  }
  return ranges;
}

Result<void> BoardRenderer::rebuildMeshes(const std::vector<CustomBody>& custom) {
  meshes_ = MeshLibrary::build(custom, useFigurines_ ? &figurines_ : nullptr);
  for (const auto& mesh : labMeshes_) appendLabFile(meshes_, mesh);
  return uploadGeometry();
}

Result<void> BoardRenderer::setFigurines(Figurines figurines) {
  figurines_ = std::move(figurines);
  // The next `syncBodies` rebuilds with the variant's own bodies; until then the
  // archetypes alone are what a frame without a session draws.
  bodiesSig_ = 0;
  customSlot_.clear();
  return rebuildMeshes({});
}

LodProfile lodProfileFor(VkPhysicalDeviceType type) noexcept {
  switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
      return LodProfile::Gpu;
    case VK_PHYSICAL_DEVICE_TYPE_CPU:
    case VK_PHYSICAL_DEVICE_TYPE_OTHER:
    default:
      // A CPU implementation pays per triangle (M28's measurements); a type the driver
      // does not name is treated the same, which is the choice that cannot cost a frame.
      return LodProfile::Software;
  }
}

Result<void> BoardRenderer::setFigurinesEnabled(bool enabled) {
  if (enabled == useFigurines_) return {};
  useFigurines_ = enabled;
  bodiesSig_ = 0;
  customSlot_.clear();
  return rebuildMeshes({});
}

Result<void> BoardRenderer::syncBodies(const VariantSpec& v) {
  const std::uint64_t sig = bodiesSignature(v);
  if (sig == bodiesSig_) return {};
  std::vector<CustomBody> custom;
  customSlot_.assign(v.pieces.size(), -1);
  std::size_t slot = 0;
  for (std::size_t i = 1; i < v.pieces.size() && slot < kCustomShapes; ++i) {
    // A piece with an icon but no body keeps its sculpted archetype; one with a body
    // takes a slot, and its icon (if any) rides along.
    if (!v.pieces[i].body.has_value()) continue;
    custom.push_back(
        CustomBody{slot, archetypeFor(v.pieces[i]), *v.pieces[i].body, v.pieces[i].icon});
    customSlot_[i] = static_cast<int>(slot);
    ++slot;
  }
  if (auto r = rebuildMeshes(custom); !r.has_value()) return r;
  bodiesSig_ = sig;
  return {};
}

InstanceSet BoardRenderer::buildInstances(const view::PositionView& p,
                                          const view::ViewConfig& cfg,
                                          const view::SeamMap* seams,
                                          const view::MoveAnimation* anim,
                                          const std::function<bool(CellId)>& visible,
                                          const std::function<bool(CellId)>& present,
                                          const std::vector<view::TimelineLink>& links,
                                          std::vector<PanelTarget>* panelTargets) const {
  if (panelTargets) panelTargets->clear();
  const bool collectPanels =
      panelTargets && theme_.materials.cells == view::Material::Led;
  const VariantSpec& v = p.variant();
  const bool ledCells = theme_.materials.cells == view::Material::Led;
  const float intensity = std::clamp(options_.presentationIntensity, 0.0f, 1.0f);
  // Projector handoff (M23.9 D): the leading copies and the warming bases, pure in the
  // animation's progress. Heat is the projector base's own channel, never the colour
  // response: standing pieces keep a faint footprint, a hop warms the cells just ahead of
  // the leading copy and cools behind it.
  const bool moving = anim != nullptr && anim->active();
  view::HandoffState handoff;
  std::unordered_map<CellId, float> handoffHeat;
  if (moving) {
    handoff = view::handoffState(anim->path(), anim->progress(), intensity);
    for (const auto& h : handoff.heat) {
      float& slot = handoffHeat[h.cell];
      slot = std::max(slot, h.heat);
    }
  }
  const auto heatFor = [&](CellId cell) {
    if (!ledCells) return 0.0f;
    float heat = 0.0f;
    if (!p.at(cell).empty() && !(moving && cell == anim->travellingTo()))
      heat = view::kFootprintHeat;
    const auto it = handoffHeat.find(cell);
    return it == handoffHeat.end() ? heat : std::max(heat, it->second);
  };
  // A cell that shows a gameplay cue never takes an ambient glitch.
  const auto highlightedCells = p.highlighted();
  const auto isCue = [&](CellId cell) {
    if (cell == p.selected() || cell == checkCell_) return true;
    if (options_.showLegalMoves &&
        std::find(highlightedCells.begin(), highlightedCells.end(), cell) !=
            highlightedCells.end())
      return true;
    if (cellIn(p.peekMoves(), cell)) return true;
    if (options_.showLastMove && (cell == lastFrom_ || cell == lastTo_)) return true;
    return cellIn(p.hintAttackers(), cell) || cellIn(p.hintPath(), cell) ||
           cellIn(p.hintDefenders(), cell) || cellIn(p.hintDefendPath(), cell);
  };
  // Custom bodies are used only while they are the ones synced for *this* variant.
  const bool useCustom = bodiesSig_ != 0 && bodiesSignature(v) == bodiesSig_;
#ifdef CB_HAVE_IMGUI
  // The geometry view: the board *is* the surface. Each square is built as a patch of
  // that surface - a curved quad with a little thickness, its corners the surface's own
  // points - and the whole board goes down as one mesh with its colours in its vertices.
  // Not instances: an instance is one shape repeated, and no two squares on a curved
  // board are the same shape. The pieces stay instanced, because a piece *is* an object
  // standing on the surface. `PlaySurface` owns every placement and the picker reads the
  // same one, which is what makes a click land on the square under the cursor (M17).
  // `!options_.flat` is the M18.6 resolution of the two view modes: a shape has no 2D
  // rendering, so if a script or settings file sets both, the flat board wins.
  if (options_.surface && !options_.flat && hasPlaySurface(v)) {
    InstanceSet out;
    SurfacePose pose;
    pose.slideU = options_.surfaceSlideU;
    pose.slideV = options_.surfaceSlideV;
    pose.hyperSpinU = options_.surfaceHyperSpinU;
    pose.hyperSpinV = options_.surfaceHyperSpinV;
    pose.evert = options_.surfaceEvert;
    pose.twist = options_.surfaceTwist;
    pose.openness = options_.surfaceOpenness;
    pose.thickness = options_.surfaceThickness;
    const float nx = static_cast<float>(v.dims.extent(0));
    pose.collapsePhase = nx > 0.0f ? options_.surfaceCollapseSquares / nx : 0.0f;
    pose.formed = options_.surfaceFormed;
    pose.shellSpread = options_.surfaceShellSpread;
    // M25.4: the slab skin is the flat state; once the shape starts to form, the tiles
    // lift off the slab into the flexible skin.
    pose.flex = options_.slabSkin ? flexBlend(options_.surfaceFormed) : 0.0f;
    pose.skin = options_.slabSkin && pose.flex <= 0.0f;
    pose.onSlab = options_.surfaceOnSlab;
    const PlaySurface surf = PlaySurface::build(v, pose);
    out.panelCells = ledCells ? static_cast<std::uint32_t>(surf.patches().size()) : 0;

    std::vector<Archetype> shape(v.pieces.size(), Archetype::Tower);
    std::vector<float> height(v.pieces.size(), 1.0f);
    for (std::size_t i = 1; i < v.pieces.size(); ++i) {
      shape[i] = useCustom && i < customSlot_.size() && customSlot_[i] >= 0
                     ? customShape(static_cast<std::size_t>(customSlot_[i]))
                     : archetypeFor(v.pieces[i]);
      height[i] = heightFor(v.pieces[i]);
    }
    const auto highlighted = p.highlighted();
    const auto isHighlighted = [&](CellId c) {
      return std::find(highlighted.begin(), highlighted.end(), c) != highlighted.end();
    };

    // The square's colour comes from its lattice parity, exactly as on the flat board.
    const auto fillFor = [&](CellId cell) {
      const Coord co = v.dims.toCoord(cell);
      constexpr std::uint8_t kPlane[2] = {0, 1};
      view::Rgba fill = (squareParity(co, kPlane, 2, options_.swapLayerColors) % 2 == 0)
                            ? theme_.boardDark
                            : theme_.boardLight;
      if (cell == p.selected()) return withHover(theme_.ember, p, cell);
      if (options_.showLegalMoves && isHighlighted(cell)) {
        return withHover(p.at(cell).empty() ? mix(fill, theme_.moss, 0.72f)
                                            : mix(fill, theme_.blood, 0.62f),
                         p, cell);
      }
      if (cellIn(p.peekMoves(), cell)) {
        return withHover(
            mix(fill, theme_.peek, p.at(cell).empty() ? kPeekTint : kPeekTint + 0.15f), p,
            cell);
      }
      if (options_.showLastMove && (cell == lastFrom_ || cell == lastTo_)) {
        fill = mix(fill, theme_.ember, 0.22f);
      }
      return withHover(withHint(fill, p, cell, theme_), p, cell);
    };

    constexpr int kSide = PlaySurface::kSubdiv + 1;
    constexpr float kHalf = PlaySurface::kThickness * 0.5f;
    std::array<float, 4> prevNow{0.0f, 0.0f, 0.0f,
                                 -1.0f};  // per patch, see the capture pulse
    std::uint32_t fxCellPlus = 0;         // the patch being pushed, for its fx record
    // The slab skin's light band (M24.5b): its patches take the projector's opacity flag.
    bool lightPass = false;
    const auto push = [&](const view::Vec3& at, const view::Vec3& n, float h,
                          const float rgba[4], float u, float panelV, float tag,
                          float seed = 0, float effectWeight = 0, float heat = 0) {
      MeshVertex mv{};
      mv.pos[0] = at.x;
      mv.pos[1] = at.y;
      mv.pos[2] = at.z;
      mv.normal[0] = n.x;
      mv.normal[1] = n.y;
      mv.normal[2] = n.z;
      mv.height = h;
      mv.panelCoord[0] = u;
      mv.panelCoord[1] = panelV;
      // The cell's fx record rides in the tag's magnitude (+-1 plus two per cell + 1), so
      // the board mesh needs no vertex input of its own.
      mv.panelCoord[2] = tag == 0.0f ? 0.0f
                                     : (tag > 0.0f ? 1.0f : -1.0f) *
                                           (1.0f + 2.0f * static_cast<float>(fxCellPlus));
      mv.panelSignal[0] = seed;
      mv.panelSignal[2] = lightPass ? -1.0f : effectWeight;
      mv.panelSignal[3] = heat;
      std::copy(prevNow.begin(), prevNow.end(), mv.panelPrev);
      for (int c = 0; c < 4; ++c) mv.color[c] = rgba[c];
      out.surfaceVertices.push_back(mv);
      return static_cast<std::uint32_t>(out.surfaceVertices.size() - 1);
    };
    const auto quad = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c,
                          std::uint32_t d) {
      for (const std::uint32_t i : {a, b, c, a, c, d}) out.surfaceIndices.push_back(i);
    };

    // The slab skin (M24.5b): a Klein bottle's pass-through cells are drawn as light, in
    // their own index range after the LED tiles; with the skin off the set is empty and
    // the one loop below is the whole board, exactly as before.
    const std::vector<CellId>& lit = surf.passThrough();
    const bool latching = options_.slabSkin && options_.latchBoost != 1.0f &&
                          (options_.latchAxis == 0 || options_.latchAxis == 1);
    std::vector<std::uint32_t> latchIndices;
    // A stacked shape in the lab is light throughout (M24.6).
    const bool allLight =
        options_.vrLight || (options_.stackedLight > 0.0f && surf.stacked());
    const float lightOpacity = options_.vrLight ? kVrLightOpacity : options_.stackedLight;
    const auto isLit = [&](CellId c) {
      return allLight || std::binary_search(lit.begin(), lit.end(), c);
    };
    const auto emitPatch = [&](const SurfacePatch& patch) {
      fxCellPlus = patch.cell + 1;
      view::Rgba fill = fillFor(patch.cell);
      // Light completes what the skin cannot: the cell's own colour as a hologram cell.
      // The implant lifts it as it does the flat layout's tiles (M25.6).
      if (lightPass) fill.a = allLight ? lightOpacity : 0.7f;
      if (lightPass && (options_.vrLight || options_.stackedLight > 0.0f)) {
        // M27 item 3: a stacked shape's light is lifted as VR's is (the cells' own dark
        // checker colours read dim through the hologram), keeping its own opacity.
        const float a = fill.a;
        fill = vrLightColor(fill, theme_);
        if (!options_.vrLight) fill.a = a;
      }
      // An LED capture: the captured cell's own emitters switch to the capture colour and
      // settle back through the per-emitter transition (no slab drawn over the board).
      view::Rgba shown = fill;
      prevNow = {0.0f, 0.0f, 0.0f, -1.0f};
      bool pulseCell = false;
      if (!lightPass && ledCells && moving && anim->captures() &&
          patch.cell == anim->captureCell()) {
        const view::CapturePulse pulse =
            view::capturePulse(anim->progress(), anim->duration());
        if (pulse.active) {
          pulseCell = true;
          const view::Rgba from = pulse.held ? fill : theme_.blood;
          if (pulse.held) shown = theme_.blood;
          prevNow = {from.r, from.g, from.b, pulse.age};
        }
      }
      const float seed = !lightPass && theme_.materials.cells == view::Material::Led
                             ? panelSeed(patch.cell)
                             : 0;
      const bool cue = ledCells && isCue(patch.cell);
      const float heat = heatFor(patch.cell);
      // The seam rails (M17.21): a closed shape has no edge to draw a rim on the way the
      // flat board does, so the wrap ring is tinted into the patch's own vertices
      // instead. The colour is the flat view's own seam colour at the same cell, so the
      // two views cannot disagree about where the seam is or what it looks like. This is
      // colour, not shape: it never touches the picker or `blocked`, and it rides the
      // same vertex colour array the ghost's alpha does. A stacked D >= 3 shape has no
      // continuous ring to key off, so it gets none (M17.22).
      const bool rails = seams != nullptr && options_.showSeams && !surf.stacked();
      // With the levels collapsed onto one ring (`shellSpread` 0) the stacked shape's
      // levels are coincident and their transparencies multiply: four ghosts at `a` read
      // as `1 - (1-a)^4`, much darker than the plain torus the shape has just been. Give
      // each level the alpha that composites to `a` when they coincide, and ease back to
      // `a` each as they spread into their own nested shells.
      float ghostAlpha = surfaceOpacity(theme_, options_);
      if (surf.stacked() && v.dims.dims() >= 3 && ghostAlpha < 0.99f) {
        const float levels = static_cast<float>(std::max<int>(1, v.dims.extent(2)));
        const float single = 1.0f - std::pow(1.0f - ghostAlpha, 1.0f / levels);
        const float spread = std::clamp(options_.surfaceShellSpread, 0.0f, 1.0f);
        ghostAlpha = single + (ghostAlpha - single) * spread;
      }
      // A rail colours in while its own axis's gluing closes, not at the cut (M21).
      const app::SurfaceKind railKind = app::overtureSignature(v).surface;
      // The ribbon's stage table is written for its ring on the files; on Monteiro's
      // board the ring is the ranks, so the two axes swap their weights (M26.7a).
      const bool ringOnRanks =
          railKind == app::SurfaceKind::Band && app::bandRingAxis(v) == 1;
      const float railW0 =
          seamRailWeight(railKind, ringOnRanks ? 1 : 0, options_.surfaceFormed);
      const float railW1 =
          seamRailWeight(railKind, ringOnRanks ? 0 : 1, options_.surfaceFormed);
      const auto tinted = [&](view::Rgba base, int i, int j,
                              float* effectWeight = nullptr) {
        if (effectWeight) *effectWeight = seed > 0 ? (cue ? -1.0f : 1.0f) : 0.0f;
        if (rails) {
          SurfaceRail ru = surfaceRail(*seams, patch.cell, 0, i, j);
          SurfaceRail rv = surfaceRail(*seams, patch.cell, 1, i, j);
          ru.color =
              hoveredSeam(ru.color, 0, view::SeamKind::Glued, options_.seamHighlightAxis);
          rv.color =
              hoveredSeam(rv.color, 1, view::SeamKind::Glued, options_.seamHighlightAxis);
          ru.weight *= railW0;
          rv.weight *= railW1;
          if (effectWeight)
            *effectWeight *= 1 - std::clamp(std::max(ru.weight, rv.weight), 0.0f, 1.0f);
          if (ru.weight > 0.0f && rv.weight > 0.0f) {
            // The one corner where both rings cross: average them so neither wins.
            const float sum = ru.weight + rv.weight;
            base = mix(base, mix(ru.color, rv.color, rv.weight / sum),
                       std::max(ru.weight, rv.weight));
          } else if (ru.weight > 0.0f) {
            base = mix(base, ru.color, ru.weight);
          } else if (rv.weight > 0.0f) {
            base = mix(base, rv.color, rv.weight);
          }
        }
        // The ghost alpha rides in the vertex colour (M17.10); the pieces are separate
        // instances and stay opaque.
        base.a *= ghostAlpha;
        return base;
      };
      // The square's *sides* take the board's rim colour: that is what keeps the gap
      // between two squares a line rather than a seamless smear of chequerboard. The
      // underside is the square's own colour, the same as its face, so a board turned
      // over - or a shape seen from inside, as on a Klein bottle - still reads as the
      // same board rather than a uniform grey shell.
      view::Rgba grooveBase = mix(fill, theme_.boardRim, 0.62f);
      grooveBase.a = fill.a;
      const std::uint32_t base = static_cast<std::uint32_t>(out.surfaceVertices.size());
      // The face a player looks at, then the same grid pushed in along its own normals.
      // A square has thickness for the same reason the flat board's cells do: an edge you
      // can see from a low angle is what makes the board an object rather than a stain.
      for (int i = 0; i < kSide; ++i) {
        for (int j = 0; j < kSide; ++j) {
          const std::size_t k = static_cast<std::size_t>(i * kSide + j);
          float rgba[4]{};
          float effectWeight{};
          toFloat4(tinted(shown, i, j, &effectWeight), rgba);
          push(patch.pos[k] + patch.normal[k] * kHalf, patch.normal[k], 1.0f, rgba,
               static_cast<float>(j) / PlaySurface::kSubdiv,
               static_cast<float>(i) / PlaySurface::kSubdiv, 1, seed, effectWeight, heat);
        }
      }
      for (int i = 0; i < kSide; ++i) {
        for (int j = 0; j < kSide; ++j) {
          const std::size_t k = static_cast<std::size_t>(i * kSide + j);
          float rgba[4]{};
          float effectWeight{};
          toFloat4(tinted(shown, i, j, &effectWeight), rgba);
          push(patch.pos[k] - patch.normal[k] * kHalf,
               view::Vec3{-patch.normal[k].x, -patch.normal[k].y, -patch.normal[k].z},
               0.80f, rgba, static_cast<float>(j) / PlaySurface::kSubdiv,
               static_cast<float>(i) / PlaySurface::kSubdiv, 1, seed, effectWeight, heat);
        }
      }
      const std::uint32_t backBase = base + kSide * kSide;
      const auto top = [&](int i, int j) {
        return base + static_cast<std::uint32_t>(i * kSide + j);
      };
      const auto bot = [&](int i, int j) {
        return backBase + static_cast<std::uint32_t>(i * kSide + j);
      };
      for (int i = 0; i + 1 < kSide; ++i) {
        for (int j = 0; j + 1 < kSide; ++j) {
          quad(top(i, j), top(i + 1, j), top(i + 1, j + 1), top(i, j + 1));
          quad(bot(i, j), bot(i, j + 1), bot(i + 1, j + 1), bot(i + 1, j));
        }
      }
      // A seam latch (M24.5b): the closing axis's rail flashes in its own colour, as a
      // blended glow strip just over the face. The LED emitters normalise their own
      // brightness, so the flash cannot ride the face colour; a separate strip also
      // leaves every frame without a latch exactly as it was.
      if (latching && rails && !lightPass) {
        const int axis = options_.latchAxis;
        const float stage = axis == 0 ? railW0 : railW1;
        const auto railAt = [&](int i, int j) {
          SurfaceRail r = surfaceRail(*seams, patch.cell, axis, i, j);
          r.color = hoveredSeam(r.color, static_cast<std::uint8_t>(axis),
                                view::SeamKind::Glued, options_.seamHighlightAxis);
          r.weight *= stage;
          return r;
        };
        for (int i = 0; i + 1 < kSide; ++i) {
          for (int j = 0; j + 1 < kSide; ++j) {
            const int ci[4]{i, i + 1, i + 1, i};
            const int cj[4]{j, j, j + 1, j + 1};
            SurfaceRail r[4];
            float any = 0.0f;
            for (int c = 0; c < 4; ++c) {
              r[c] = railAt(ci[c], cj[c]);
              any = std::max(any, r[c].weight);
            }
            if (any <= 0.0f) continue;
            std::uint32_t ids[4]{};
            for (int c = 0; c < 4; ++c) {
              const std::size_t k = static_cast<std::size_t>(ci[c] * kSide + cj[c]);
              // A corner off the rail fades out (alpha 0) in the rail's colour.
              view::Rgba glow = r[c].color;
              if (r[c].weight <= 0.0f)
                for (const SurfaceRail& o : r)
                  if (o.weight > 0.0f) glow = o.color;
              glow.r *= options_.latchBoost;
              glow.g *= options_.latchBoost;
              glow.b *= options_.latchBoost;
              glow.a = std::clamp(r[c].weight, 0.0f, 1.0f);
              float rgba[4]{};
              toFloat4(glow, rgba);
              ids[c] = push(patch.pos[k] + patch.normal[k] * (kHalf + 0.004f),
                            patch.normal[k], 1.0f, rgba, 0, 0, 0);
            }
            for (const std::uint32_t id :
                 {ids[0], ids[1], ids[2], ids[0], ids[2], ids[3]})
              latchIndices.push_back(id);
          }
        }
      }
      // The rim, one band of quads round the patch's border. Its own vertices, so the
      // edge stays a crease instead of smearing the face's shading round the corner. On a
      // wrap edge the rim carries the rail colour end to end, which is the line a player
      // reads as the seam.
      const auto rim = [&](int i0, int j0, int i1, int j1) {
        const std::size_t k0 = static_cast<std::size_t>(i0 * kSide + j0);
        const std::size_t k1 = static_cast<std::size_t>(i1 * kSide + j1);
        const view::Vec3 edge = patch.pos[k1] - patch.pos[k0];
        const view::Vec3 side = view::cross(edge, patch.normal[k0]);
        const view::Vec3 n =
            view::length(side) > 1e-6f ? view::normalize(side) : patch.normal[k0];
        float c0[4]{};
        float c1[4]{};
        toFloat4(tinted(grooveBase, i0, j0), c0);
        toFloat4(tinted(grooveBase, i1, j1), c1);
        const std::uint32_t a = push(patch.pos[k0] + patch.normal[k0] * kHalf, n, 1.0f,
                                     c0, static_cast<float>(j0) / PlaySurface::kSubdiv,
                                     static_cast<float>(i0) / PlaySurface::kSubdiv, -1);
        const std::uint32_t b = push(patch.pos[k1] + patch.normal[k1] * kHalf, n, 1.0f,
                                     c1, static_cast<float>(j1) / PlaySurface::kSubdiv,
                                     static_cast<float>(i1) / PlaySurface::kSubdiv, -1);
        const std::uint32_t c = push(patch.pos[k1] - patch.normal[k1] * kHalf, n, 0.80f,
                                     c1, static_cast<float>(j1) / PlaySurface::kSubdiv,
                                     static_cast<float>(i1) / PlaySurface::kSubdiv, -1);
        const std::uint32_t d = push(patch.pos[k0] - patch.normal[k0] * kHalf, n, 0.80f,
                                     c0, static_cast<float>(j0) / PlaySurface::kSubdiv,
                                     static_cast<float>(i0) / PlaySurface::kSubdiv, -1);
        quad(a, b, c, d);
      };
      for (int i = 0; i + 1 < kSide; ++i) {
        rim(i, 0, i + 1, 0);
        rim(i + 1, kSide - 1, i, kSide - 1);
      }
      for (int j = 0; j + 1 < kSide; ++j) {
        rim(0, j + 1, 0, j);
        rim(kSide - 1, j, kSide - 1, j + 1);
      }
      if (collectPanels && !pulseCell && !lightPass) {
        panelTargets->push_back(
            {patch.cell, fill, PanelDestination::Surface, base,
             static_cast<std::uint32_t>(out.surfaceVertices.size()) - base});
      }
    };
    // The flexible skin (M25.4): the same square, cut finely from the one sheet. Its
    // border is a seam line in the material - the rim colour on the border, dark to the
    // LED emitters, the fill from `kFlexSeam` in - and its normals are the sheet's own,
    // so two tiles meet with neither a gap nor a crease. The rails fade over a quarter
    // cell from their edge, as on the coarse patch.
    const auto& fracs = flexFractions();
    const auto frac = [&](int k) { return fracs[static_cast<std::size_t>(k)]; };
    const auto railAt = [&](CellId cell, int axis, float s) {
      SurfaceRail r;
      if (s <= 0.25f) {
        r = surfaceRail(*seams, cell, axis, 0, 0);
        r.weight *= 1.0f - 4.0f * s;
      } else if (s >= 0.75f) {
        r = surfaceRail(*seams, cell, axis, PlaySurface::kSubdiv, PlaySurface::kSubdiv);
        r.weight *= 1.0f - 4.0f * (1.0f - s);
      }
      r.color = hoveredSeam(r.color, static_cast<std::uint8_t>(axis),
                            view::SeamKind::Glued, options_.seamHighlightAxis);
      return r;
    };
    const auto emitFlex = [&](const FlexTile& tile) {
      constexpr int kLast = kFlexSide - 1;
      fxCellPlus = tile.cell + 1;
      view::Rgba fill = fillFor(tile.cell);
      if (lightPass) fill.a = allLight ? lightOpacity : 0.7f;
      if (lightPass && (options_.vrLight || options_.stackedLight > 0.0f)) {
        // M27 item 3: a stacked shape's light is lifted as VR's is (the cells' own dark
        // checker colours read dim through the hologram), keeping its own opacity.
        const float a = fill.a;
        fill = vrLightColor(fill, theme_);
        if (!options_.vrLight) fill.a = a;
      }
      view::Rgba shown = fill;
      prevNow = {0.0f, 0.0f, 0.0f, -1.0f};
      bool pulseCell = false;
      if (!lightPass && ledCells && moving && anim->captures() &&
          tile.cell == anim->captureCell()) {
        const view::CapturePulse pulse =
            view::capturePulse(anim->progress(), anim->duration());
        if (pulse.active) {
          pulseCell = true;
          const view::Rgba from = pulse.held ? fill : theme_.blood;
          if (pulse.held) shown = theme_.blood;
          prevNow = {from.r, from.g, from.b, pulse.age};
        }
      }
      const float seed = !lightPass && theme_.materials.cells == view::Material::Led
                             ? panelSeed(tile.cell)
                             : 0;
      const bool cue = ledCells && isCue(tile.cell);
      const float heat = heatFor(tile.cell);
      const bool rails = seams != nullptr && options_.showSeams;
      const float ghostAlpha = surfaceOpacity(theme_, options_);
      const app::SurfaceKind railKind = app::overtureSignature(v).surface;
      // The ribbon's stage table is written for its ring on the files; on Monteiro's
      // board the ring is the ranks, so the two axes swap their weights (M26.7a).
      const bool ringOnRanks =
          railKind == app::SurfaceKind::Band && app::bandRingAxis(v) == 1;
      const float railW0 =
          seamRailWeight(railKind, ringOnRanks ? 1 : 0, options_.surfaceFormed);
      const float railW1 =
          seamRailWeight(railKind, ringOnRanks ? 0 : 1, options_.surfaceFormed);
      const auto onBorder = [](int i, int j) {
        return i == 0 || j == 0 || i == kLast || j == kLast;
      };
      view::Rgba grooveBase = mix(fill, theme_.boardRim, 0.62f);
      grooveBase.a = fill.a;
      const auto tinted = [&](view::Rgba colour, int i, int j,
                              float* effectWeight = nullptr) {
        if (effectWeight)
          *effectWeight = seed > 0 && !onBorder(i, j) ? (cue ? -1.0f : 1.0f) : 0.0f;
        if (rails) {
          SurfaceRail ru = railAt(tile.cell, 0, frac(i));
          SurfaceRail rv = railAt(tile.cell, 1, frac(j));
          ru.weight *= railW0;
          rv.weight *= railW1;
          if (effectWeight)
            *effectWeight *= 1 - std::clamp(std::max(ru.weight, rv.weight), 0.0f, 1.0f);
          if (ru.weight > 0.0f && rv.weight > 0.0f) {
            const float sum = ru.weight + rv.weight;
            colour = mix(colour, mix(ru.color, rv.color, rv.weight / sum),
                         std::max(ru.weight, rv.weight));
          } else if (ru.weight > 0.0f) {
            colour = mix(colour, ru.color, ru.weight);
          } else if (rv.weight > 0.0f) {
            colour = mix(colour, rv.color, rv.weight);
          }
        }
        colour.a *= ghostAlpha;
        return colour;
      };
      const auto k = [](int i, int j) {
        return static_cast<std::size_t>(i * kFlexSide + j);
      };
      const std::uint32_t base = static_cast<std::uint32_t>(out.surfaceVertices.size());
      for (const float side : {1.0f, -1.0f}) {
        for (int i = 0; i < kFlexSide; ++i) {
          for (int j = 0; j < kFlexSide; ++j) {
            float rgba[4]{};
            float effectWeight{};
            toFloat4(tinted(onBorder(i, j) ? grooveBase : shown, i, j, &effectWeight),
                     rgba);
            const view::Vec3& n = tile.normal[k(i, j)];
            push(tile.pos[k(i, j)] + n * (kHalf * side), n * side,
                 side > 0.0f ? 1.0f : 0.80f, rgba, frac(j), frac(i), 1, seed,
                 effectWeight, heat);
          }
        }
      }
      const std::uint32_t backBase = base + kFlexCorners;
      const auto top = [&](int i, int j) {
        return base + static_cast<std::uint32_t>(k(i, j));
      };
      const auto bot = [&](int i, int j) {
        return backBase + static_cast<std::uint32_t>(k(i, j));
      };
      for (int i = 0; i < kLast; ++i) {
        for (int j = 0; j < kLast; ++j) {
          quad(top(i, j), top(i + 1, j), top(i + 1, j + 1), top(i, j + 1));
          quad(bot(i, j), bot(i, j + 1), bot(i + 1, j + 1), bot(i + 1, j));
        }
      }
      // A seam latch (M24.5b), as on the coarse patch: a blended glow strip just over
      // the face along the closing rail.
      if (latching && rails && !lightPass) {
        const int axis = options_.latchAxis;
        const float stage = axis == 0 ? railW0 : railW1;
        for (int i = 0; i < kLast; ++i) {
          for (int j = 0; j < kLast; ++j) {
            const int ci[4]{i, i + 1, i + 1, i};
            const int cj[4]{j, j, j + 1, j + 1};
            SurfaceRail r[4];
            float any = 0.0f;
            for (int c = 0; c < 4; ++c) {
              r[c] = railAt(tile.cell, axis, frac(axis == 0 ? ci[c] : cj[c]));
              r[c].weight *= stage;
              any = std::max(any, r[c].weight);
            }
            if (any <= 0.0f) continue;
            std::uint32_t ids[4]{};
            for (int c = 0; c < 4; ++c) {
              view::Rgba glow = r[c].color;
              if (r[c].weight <= 0.0f)
                for (const SurfaceRail& o : r)
                  if (o.weight > 0.0f) glow = o.color;
              glow.r *= options_.latchBoost;
              glow.g *= options_.latchBoost;
              glow.b *= options_.latchBoost;
              glow.a = std::clamp(r[c].weight, 0.0f, 1.0f);
              float rgba[4]{};
              toFloat4(glow, rgba);
              const view::Vec3& n = tile.normal[k(ci[c], cj[c])];
              ids[c] = push(tile.pos[k(ci[c], cj[c])] + n * (kHalf + 0.004f), n, 1.0f,
                            rgba, 0, 0, 0);
            }
            for (const std::uint32_t id :
                 {ids[0], ids[1], ids[2], ids[0], ids[2], ids[3]})
              latchIndices.push_back(id);
          }
        }
      }
      // The rim: the sheet's edge where it is open, and - hidden inside the sheet once
      // the gaps have closed - between the tiles while they are still lifting into it.
      const auto rim = [&](int i0, int j0, int i1, int j1) {
        const view::Vec3& p0 = tile.pos[k(i0, j0)];
        const view::Vec3& p1 = tile.pos[k(i1, j1)];
        const view::Vec3& n0 = tile.normal[k(i0, j0)];
        const view::Vec3& n1 = tile.normal[k(i1, j1)];
        const view::Vec3 sideways = view::cross(p1 - p0, n0);
        const view::Vec3 n =
            view::length(sideways) > 1e-6f ? view::normalize(sideways) : n0;
        float c0[4]{};
        float c1[4]{};
        toFloat4(tinted(grooveBase, i0, j0), c0);
        toFloat4(tinted(grooveBase, i1, j1), c1);
        const std::uint32_t a =
            push(p0 + n0 * kHalf, n, 1.0f, c0, frac(j0), frac(i0), -1);
        const std::uint32_t b =
            push(p1 + n1 * kHalf, n, 1.0f, c1, frac(j1), frac(i1), -1);
        const std::uint32_t c =
            push(p1 - n1 * kHalf, n, 0.80f, c1, frac(j1), frac(i1), -1);
        const std::uint32_t d =
            push(p0 - n0 * kHalf, n, 0.80f, c0, frac(j0), frac(i0), -1);
        quad(a, b, c, d);
      };
      for (int i = 0; i < kLast; ++i) {
        rim(i, 0, i + 1, 0);
        rim(i + 1, kLast, i, kLast);
      }
      for (int j = 0; j < kLast; ++j) {
        rim(0, j + 1, 0, j);
        rim(kLast, j, kLast, j + 1);
      }
      if (collectPanels && !pulseCell && !lightPass) {
        panelTargets->push_back(
            {tile.cell, fill, PanelDestination::Surface, base,
             static_cast<std::uint32_t>(out.surfaceVertices.size()) - base});
      }
    };
    const bool flexing = !surf.flexTiles().empty();
    if (flexing) {
      for (const FlexTile& tile : surf.flexTiles())
        if (!isLit(tile.cell)) emitFlex(tile);
    } else {
      for (const SurfacePatch& patch : surf.patches())
        if (!isLit(patch.cell)) emitPatch(patch);
    }
    const auto ledIndices = static_cast<std::uint32_t>(out.surfaceIndices.size());
    lightPass = true;
    if (flexing) {
      for (const FlexTile& tile : surf.flexTiles())
        if (isLit(tile.cell)) emitFlex(tile);
    } else {
      for (const SurfacePatch& patch : surf.patches())
        if (isLit(patch.cell)) emitPatch(patch);
    }
    lightPass = false;
    const auto lightIndices = static_cast<std::uint32_t>(out.surfaceIndices.size());
    // The membrane (M24.5b): the unshrunk sheet behind the tiles, matte #0B0F14, with
    // its stretched bridges glowing faintly. One sheet (the pipeline draws both sides);
    // the cell's fx record rides along so it powers down with the board. The glow is
    // carried in the heat channel and added in board.frag (material 0.5), where the
    // serpentine modulates it.
    if (!surf.membranePatches().empty()) {
      std::vector<float> glowOf(v.dims.cellCount() + 1, 0.0f);
      for (const CellStretch& st : surf.stretch()) {
        const float t =
            std::clamp((std::max(st.u, st.v) - 1.02f) / (1.35f - 1.02f), 0.0f, 1.0f);
        glowOf[st.cell] = 0.12f * t * t * (3.0f - 2.0f * t);
      }
      view::Rgba sheet = view::Rgba::hex(0x0B0F14);
      sheet.a *= surfaceOpacity(theme_, options_);
      float rgba[4]{};
      toFloat4(sheet, rgba);
      for (const SurfacePatch& patch : surf.membranePatches()) {
        fxCellPlus = patch.cell + 1;
        prevNow = {0.0f, 0.0f, 0.0f, -1.0f};
        const auto first = static_cast<std::uint32_t>(out.surfaceVertices.size());
        for (int i = 0; i < kSide; ++i) {
          for (int j = 0; j < kSide; ++j) {
            const std::size_t k = static_cast<std::size_t>(i * kSide + j);
            push(patch.pos[k], patch.normal[k], 1.0f, rgba,
                 static_cast<float>(j) / PlaySurface::kSubdiv,
                 static_cast<float>(i) / PlaySurface::kSubdiv, -1, 0, 0,
                 glowOf[patch.cell]);
          }
        }
        const auto at = [&](int i, int j) {
          return first + static_cast<std::uint32_t>(i * kSide + j);
        };
        for (int i = 0; i + 1 < kSide; ++i)
          for (int j = 0; j + 1 < kSide; ++j)
            quad(at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1));
      }
    }
    const auto membraneIndices = static_cast<std::uint32_t>(out.surfaceIndices.size());
    out.surfaceIndices.insert(out.surfaceIndices.end(), latchIndices.begin(),
                              latchIndices.end());
    const auto latchEnd = static_cast<std::uint32_t>(out.surfaceIndices.size());

    std::vector<std::vector<Instance>> byShape(kShapeSlots);
    // The token discs (M17.26) live in their own groups and are concatenated ahead of the
    // icons in each archetype's batch, so `record` draws the first `discCounts[s]` from
    // the disc mesh and the rest from the icon mesh.
    std::vector<std::vector<Instance>> byShapeDisc(kShapeSlots);
    const auto emitSurfacePiece =
        [&](std::vector<std::vector<Instance>>& into,
            std::vector<std::vector<Instance>>& discInto, const Piece& piece,
            const view::Vec3& centre, const view::Vec3& normal,
            const std::array<float, 4>& quat, float fit, bool inCheck, float alpha = 1.0f,
            float scaleMul = 1.0f, CellId tintCell = kInvalidCell,
            bool travelling = false) {
          view::Rgba pc =
              piece.colorOf() == Color::White ? theme_.whitePiece : theme_.blackPiece;
          if (options_.showCheck && inCheck) pc = mix(pc, theme_.blood, 0.65f);
          pc = view::tintedPiece(pc, p, tintCell, travelling, theme_);
          Instance body{};
          const CellId fxCell =
              travelling && anim != nullptr ? anim->travellingTo() : tintCell;
          if (fxCell != kInvalidCell) body.fxCell = fxIndex(fxCell, true);
          // Standing on the square, not in it: the piece's foot is its own local z = 0.
          // The icon-faced puck (M17.25) is the exception - it is centred *on* the
          // surface so it protrudes on both sides, which is what lets a flipped seat show
          // the same icon.
          const float lift = options_.shapePieceCylinders ? 0.0f : kHalf;
          body.center[0] = centre.x + normal.x * lift;
          body.center[1] = centre.y + normal.y * lift;
          body.center[2] = centre.z + normal.z * lift;
          const float hgt =
              1.0f + (height[piece.type] - 1.0f) * options_.pieceHeightScale;
          // Never bigger than the flat board's piece, and smaller where the square is.
          // The measure is the square's mean side rather than its shorter one: an
          // embedding squeezes one axis and stretches the other - a Moebius square is
          // four times longer than it is wide - and a piece sized to the short side there
          // is a speck.
          body.scale[0] = 0.8f * fit * scaleMul;
          body.scale[1] = 0.8f * fit * scaleMul;
          body.scale[2] = 0.8f * fit * hgt * scaleMul;
          body.quat[0] = quat[0];
          body.quat[1] = quat[1];
          body.quat[2] = quat[2];
          body.quat[3] = quat[3];
          toFloat4(pc, body.color);
          body.color[3] = alpha;
          body.material = pieceMaterial(theme_, piece, options_.vrLight);
          const std::size_t sh = static_cast<std::size_t>(shape[piece.type]);
          // The disc is the token, in the theme's one shared furniture colour, read live
          // so a palette switch repaints it the same frame it repaints everything else.
          // It carries no check tint - only the figure does, exactly as in the flat view
          // - but it does carry GHOST/fade alpha, so a ghosted or captured piece fades as
          // one object, disc and figure together.
          if (options_.shapePieceCylinders) {
            Instance disc =
                body;  // same centre/scale/quat, so it sits exactly under the icon
            toFloat4(theme_.pieceToken, disc.color);
            disc.color[3] = alpha;
            discInto[sh].push_back(disc);
            body.material = 0.0f;  // the icon decal is ink, not a second wooden surface
          }
          into[sh].push_back(body);
        };
    // M18.2: a soft decal under each occupied seat, lying on the surface and turned to
    // the seat's own frame, exactly where the piece stands. The travelling piece's shadow
    // is pinned to the surface under it - `ground`, never the hovered `position` - so the
    // contact stays true while the piece rides above the board.
    std::vector<std::vector<Instance>> byShapeShadow(kShapeSlots);
    const auto emitSurfaceShadow = [&](const view::Vec3& centre, const view::Vec3& normal,
                                       const std::array<float, 4>& quat, float fit) {
      Instance sh{};
      sh.center[0] = centre.x + normal.x * (kHalf + kShadowLift);
      sh.center[1] = centre.y + normal.y * (kHalf + kShadowLift);
      sh.center[2] = centre.z + normal.z * (kHalf + kShadowLift);
      const float s = kShadowScale * fit;
      sh.scale[0] = s;
      sh.scale[1] = s;
      sh.scale[2] = 1.0f;
      sh.quat[0] = quat[0];
      sh.quat[1] = quat[1];
      sh.quat[2] = quat[2];
      sh.quat[3] = quat[3];
      toFloat4(theme_.shadow, sh.color);
      byShapeShadow[static_cast<std::size_t>(Archetype::Disc)].push_back(sh);
    };
    for (const SurfaceSeat& seat : surf.seats()) {
      const Piece piece = p.at(seat.cell);
      if (piece.empty()) continue;
      // The travelling piece is drawn where it currently is, not where it arrived; skip
      // it here so it is not drawn twice (M17.15).
      if (anim != nullptr && anim->active() && seat.cell == anim->travellingTo())
        continue;
      const float fit = std::min(std::sqrt(seat.stepU * seat.stepV), 1.0f);
      emitSurfacePiece(byShape, byShapeDisc, piece, seat.centre, seat.normal, seat.quat,
                       fit, seat.cell == checkCell_, 1.0f, 1.0f, seat.cell, false);
      emitSurfaceShadow(seat.centre, seat.normal, seat.quat, fit);
    }
    // The mover (M23.9 D): handed from seat to seat as crossfaded projector copies rather
    // than ridden along the surface. Copies are blended (partial projections) until the
    // destination resolves solid; each leaves a soft contact shadow that fades with it,
    // and the lit bases (patch heat) take the place of the old shadow pinned to the ride.
    std::vector<std::vector<Instance>> byShapeFlourish(kShapeSlots);
    std::vector<std::vector<Instance>> byShapeFlourishDisc(kShapeSlots);
    if (moving) {
      const Piece mover = p.at(anim->travellingTo());
      if (!mover.empty()) {
        const std::size_t sh = static_cast<std::size_t>(shape[mover.type]);
        for (const view::HandoffCopy& copy : handoff.copies) {
          const SurfaceSeat* seat = nullptr;
          for (const SurfaceSeat& candidate : surf.seats())
            if (candidate.cell == copy.cell) {
              seat = &candidate;
              break;
            }
          if (seat == nullptr) continue;
          const float fit = std::min(std::sqrt(seat->stepU * seat->stepV), 1.0f);
          const bool solid = copy.opacity >= 0.999f && copy.scan <= 0.001f;
          auto& into = solid ? byShape : byShapeFlourish;
          auto& discInto = solid ? byShapeDisc : byShapeFlourishDisc;
          emitSurfacePiece(into, discInto, mover, seat->centre, seat->normal, seat->quat,
                           fit, copy.destination && anim->travellingTo() == checkCell_,
                           solid ? 1.0f : copy.opacity, 1.0f, kInvalidCell, true);
          if (!solid) {
            into[sh].back().panelSignal[3] = copy.scan;
            if (!discInto[sh].empty()) discInto[sh].back().panelSignal[3] = 0.0f;
          }
          const std::size_t before =
              byShapeShadow[static_cast<std::size_t>(Archetype::Disc)].size();
          emitSurfaceShadow(seat->centre, seat->normal, seat->quat, fit);
          auto& shadows = byShapeShadow[static_cast<std::size_t>(Archetype::Disc)];
          if (shadows.size() > before) shadows.back().color[3] *= copy.opacity;
        }
      }
    }

    // M18.1: the same capture flourish as the flat board, on its own square of the
    // surface - the captured piece shrinking and fading, and a blood flash at its foot.
    // The slab the board stands on fades out while the flat sheet starts to curl, instead
    // of vanishing at the cut from the ordinary board (M21). It is the ordinary board's
    // own plinth, laid under the sheet as it lies flat; a table, not part of the board,
    // so it does not follow the curl.
    if (!surf.stacked()) {
      const float wp =
          plinthOpacity(app::overtureSignature(v).surface, options_.surfaceFormed);
      if (wp > 0.0f && !surf.seats().empty()) {
        SurfacePose flatPose = pose;
        flatPose.formed = 0.0f;
        flatPose.skin = false;
        const PlaySurface flat = PlaySurface::build(v, flatPose);
        float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f;
        float sumU = 0.0f, sumV = 0.0f;
        view::Vec3 mean{0.0f, 0.0f, 0.0f};
        for (const SurfaceSeat& s : flat.seats()) {
          minX = std::min(minX, s.centre.x);
          maxX = std::max(maxX, s.centre.x);
          minY = std::min(minY, s.centre.y);
          maxY = std::max(maxY, s.centre.y);
          sumU += s.stepU;
          sumV += s.stepV;
          mean = mean + s.centre;
        }
        const float n = static_cast<float>(flat.seats().size());
        const float pitchU = sumU / n;
        const float pitchV = sumV / n;
        mean = mean * (1.0f / n);
        Instance plinth = plinthInstance(mean, (maxX - minX) * 0.5f + 0.78f * pitchU,
                                         (maxY - minY) * 0.5f + 0.78f * pitchV,
                                         mean.z - PlaySurface::kThickness * 0.5f,
                                         0.13f * wp, false, cellHalfExtent(), theme_);
        if (wp >= 1.0f) {
          byShape[static_cast<std::size_t>(Archetype::Cell)].push_back(plinth);
        } else {
          plinth.color[3] = wp;
          byShapeFlourish[static_cast<std::size_t>(Archetype::Cell)].push_back(plinth);
        }
      }
    }
    if (anim != nullptr && anim->active() && anim->captures()) {
      const float t = anim->progress();
      const float fade = view::captureFade(t);
      const float flash = view::captureFlash(t);
      for (const SurfaceSeat& seat : surf.seats()) {
        if (seat.cell != anim->captureCell()) continue;
        if (fade > 0.0f) {
          const float fit = std::min(std::sqrt(seat.stepU * seat.stepV), 1.0f);
          emitSurfacePiece(byShapeFlourish, byShapeFlourishDisc, anim->capturedPiece(),
                           seat.centre, seat.normal, seat.quat, fit, false, fade,
                           0.35f + 0.65f * fade);
        }
        if (flash > 0.0f && !ledCells) {  // LED: a per-emitter colour pulse instead
          Instance ring{};
          ring.center[0] = seat.centre.x + seat.normal.x * kHalf;
          ring.center[1] = seat.centre.y + seat.normal.y * kHalf;
          ring.center[2] = seat.centre.z + seat.normal.z * kHalf;
          const float grow = 0.45f + 0.75f * (1.0f - flash);
          ring.scale[0] = grow;
          ring.scale[1] = grow;
          ring.scale[2] = 0.14f;
          ring.quat[0] = seat.quat[0];
          ring.quat[1] = seat.quat[1];
          ring.quat[2] = seat.quat[2];
          ring.quat[3] = seat.quat[3];
          toFloat4(theme_.blood, ring.color);
          ring.color[3] = flash * 0.85f;
          byShapeFlourish[static_cast<std::size_t>(Archetype::Cell)].push_back(ring);
        }
        break;
      }
    }

    // M17.12 part D: the tesseract's own 16-corner, 32-edge wireframe scaffold, so the
    // eye has a small number of long, stable lines to read the fourth-dimension rotation
    // against. The corners are the board's *own* `playShapeAt` projection at the lattice
    // extremes - not a second rotation formula - so the scaffold turns in exact lockstep
    // with the cells. Gated on `showSeams`, the existing toggle for structural (non-
    // gameplay) markings, and specific to `hyper4`: the nested shells are legible
    // already. The bars are blended (a wire, not a strut), and they never enter picking -
    // the ray still tests the patches alone, exactly as before.
    if (v.name == "hyper4" && options_.showSeams) {
      constexpr float kScaffoldHalf = 0.03f;
      constexpr float kScaffoldAlpha = 0.5f;
      const view::Vec3 cellHalf = cellHalfExtent();
      const std::size_t cellGroup = static_cast<std::size_t>(Archetype::Cell);
      out.scaffoldBatches[cellGroup].first =
          static_cast<std::uint32_t>(out.scaffold.size());
      for (const ScaffoldEdge& e : hypercubeScaffoldEdges(v, pose)) {
        const view::Vec3 delta = e.b - e.a;
        const float len = view::length(delta);
        if (len < 1e-6f) continue;
        const view::Vec3 mid = (e.a + e.b) * 0.5f;
        Instance bar{};
        bar.center[0] = mid.x;
        bar.center[1] = mid.y;
        bar.center[2] = mid.z;
        // A bar mesh's long axis is its local +X, turned onto the edge by `quat`; the
        // other two axes set the wire's cross-section.
        bar.scale[0] = (0.5f * len) / cellHalf.x;
        bar.scale[1] = kScaffoldHalf / cellHalf.y;
        bar.scale[2] = kScaffoldHalf / cellHalf.z;
        for (std::size_t q = 0; q < 4; ++q) bar.quat[q] = e.quat[q];
        toFloat4(theme_.boardRim, bar.color);
        bar.color[3] = kScaffoldAlpha;
        out.scaffold.push_back(bar);
      }
      out.scaffoldBatches[cellGroup].count =
          static_cast<std::uint32_t>(out.scaffold.size()) -
          out.scaffoldBatches[cellGroup].first;
    }

    std::size_t total = 0;
    for (const auto& group : byShape) total += group.size();
    for (const auto& group : byShapeDisc) total += group.size();
    out.instances.reserve(total + 1);
    for (std::size_t sh = 0; sh < byShape.size(); ++sh) {
      out.batches[sh].first = static_cast<std::uint32_t>(out.instances.size());
      // The disc goes down first, so the batch's first `discCounts[s]` entries are discs
      // and the icons follow: two ranges, one contiguous span, one buffer (M17.26).
      out.discCounts[sh] = static_cast<std::uint32_t>(byShapeDisc[sh].size());
      out.instances.insert(out.instances.end(), byShapeDisc[sh].begin(),
                           byShapeDisc[sh].end());
      out.instances.insert(out.instances.end(), byShape[sh].begin(), byShape[sh].end());
      out.batches[sh].count =
          static_cast<std::uint32_t>(byShapeDisc[sh].size() + byShape[sh].size());
    }
    for (std::size_t sh = 0; sh < byShapeFlourish.size(); ++sh) {
      out.flourishBatches[sh].first = static_cast<std::uint32_t>(out.flourish.size());
      out.flourishDiscCounts[sh] =
          static_cast<std::uint32_t>(byShapeFlourishDisc[sh].size());
      out.flourish.insert(out.flourish.end(), byShapeFlourishDisc[sh].begin(),
                          byShapeFlourishDisc[sh].end());
      out.flourish.insert(out.flourish.end(), byShapeFlourish[sh].begin(),
                          byShapeFlourish[sh].end());
      out.flourishBatches[sh].count = static_cast<std::uint32_t>(
          byShapeFlourishDisc[sh].size() + byShapeFlourish[sh].size());
    }
    for (std::size_t sh = 0; sh < byShapeShadow.size(); ++sh) {
      out.shadowBatches[sh].first = static_cast<std::uint32_t>(out.shadows.size());
      out.shadowBatches[sh].count = static_cast<std::uint32_t>(byShapeShadow[sh].size());
      out.shadows.insert(out.shadows.end(), byShapeShadow[sh].begin(),
                         byShapeShadow[sh].end());
    }
    // The board mesh is already in world space and already coloured, so its instance is
    // the identity: no offset, unit scale, white, and no seam band.
    Instance identity{};
    identity.scale[0] = 1.0f;
    identity.scale[1] = 1.0f;
    identity.scale[2] = 1.0f;
    identity.color[0] = 1.0f;
    identity.color[1] = 1.0f;
    identity.color[2] = 1.0f;
    identity.color[3] = 1.0f;
    identity.material = shaderMaterial(theme_.materials.cells, Cut::Plank, 0.25f);
    out.surfaceInstance = static_cast<std::uint32_t>(out.instances.size());
    out.instances.push_back(identity);
    // The skin's other two materials: the light band is hologram (4) with the
    // projector's opacity path, the membrane matte with the 0.5 sub-flag (M24.5b).
    if (lightIndices > ledIndices || membraneIndices > lightIndices ||
        latchEnd > membraneIndices) {
      out.surfaceDraws.push_back({0, ledIndices, out.surfaceInstance});
      const auto addDraw = [&](std::uint32_t from, std::uint32_t to, float material) {
        if (to <= from) return;
        Instance skin = identity;
        skin.material = material;
        out.surfaceDraws.push_back(
            {from, to - from, static_cast<std::uint32_t>(out.instances.size())});
        out.instances.push_back(skin);
      };
      addDraw(ledIndices, lightIndices, 4.0f);
      addDraw(lightIndices, membraneIndices, 0.5f);
      // The latch strip is glow (5), blended over the opaque faces.
      if (latchEnd > membraneIndices) {
        addDraw(membraneIndices, latchEnd, 5.0f);
        out.surfaceDraws.back().blend = true;
      }
    }
    return out;
  }
#endif
  auto placements = view::layout(v.dims, cfg);
  // A temporal variant's lattice is mostly boards that do not exist yet; `visible` says
  // which are real, so the opening board is one board rather than a grid of empty ones.
  if (visible) {
    placements.erase(
        std::remove_if(placements.begin(), placements.end(),
                       [&](const view::Placement& pl) { return !visible(pl.cell); }),
        placements.end());
  }

  // Appearance per piece type, resolved once: a variant may declare a shape and a
  // height, and anything it leaves out is derived from how the piece moves.
  std::vector<Archetype> shape(v.pieces.size(), Archetype::Tower);
  std::vector<float> height(v.pieces.size(), 1.0f);
  for (std::size_t i = 1; i < v.pieces.size(); ++i) {
    shape[i] = useCustom && i < customSlot_.size() && customSlot_[i] >= 0
                   ? customShape(static_cast<std::size_t>(customSlot_[i]))
                   : archetypeFor(v.pieces[i]);
    height[i] = heightFor(v.pieces[i]);
  }

  const auto highlighted = p.highlighted();
  const auto isHighlighted = [&](CellId c) {
    return std::find(highlighted.begin(), highlighted.end(), c) != highlighted.end();
  };

  // Two passes so instances of the same shape are contiguous: one draw call per shape.
  std::vector<std::vector<Instance>> byShape(kShapeSlots);
  // M18.2: the contact shadows, kept apart from the opaque batches because they blend.
  // The flat (`options_.flat`) board draws its pieces in the interface, so the renderer
  // has no shadow to ground and emits none - the same cut the M18.1 flourish takes.
  std::vector<std::vector<Instance>> byShapeShadow(kShapeSlots);
  const view::Vec3 half = cellHalfExtent();
  // M26.3 a move that lands on a copy hands over to that copy's own piece over the last
  // stretch: the flight ends on the copy's cell, so the two are in the same place and the
  // change is a cross-fade, never a jump. The board's own piece fades in with it, because
  // the centre and the copy already show the same position. A move that stays on the
  // board has no hand-over at all.
  const view::Bounds boardBox = view::boundsOf(placements);
  const auto outsideBoard = [&](float x, float y) {
    return x < boardBox.minX - 0.5f || x > boardBox.maxX + 0.5f ||
           y < boardBox.minY - 0.5f || y > boardBox.maxY + 0.5f;
  };
  const view::Placement* tiledEnd =
      anim != nullptr && moving && !anim->routePlacements().empty()
          ? &anim->routePlacements().back()
          : nullptr;
  const float handover = tiledEnd != nullptr && outsideBoard(tiledEnd->x, tiledEnd->y)
                             ? view::tiledHandover(anim->progress(), true)
                             : 0.0f;
  // The board's own piece arriving under a hand-over: blended, so it fades in with the
  // copy's. Kept apart until the flourish batches exist (the travel block is later).
  std::vector<std::vector<Instance>> byShapeHandover(kShapeSlots);

  // One soft decal on the cell under a piece, at the cell's own surface point.
  const auto emitShadow = [&](float x, float y, float z) {
    Instance sh{};
    sh.center[0] = x;
    sh.center[1] = y;
    sh.center[2] = z + half.z + kShadowLift;
    sh.scale[0] = kShadowScale;
    sh.scale[1] = kShadowScale;
    sh.scale[2] = 1.0f;
    toFloat4(theme_.shadow, sh.color);
    byShapeShadow[static_cast<std::size_t>(Archetype::Disc)].push_back(sh);
  };

  // One piece, wherever it happens to be this frame. A travelling piece is the same
  // call with a different position, which is what keeps the animation from being a
  // second, subtly different way of drawing a piece.
  const auto emitPiece = [&](Piece piece, float x, float y, float z, bool inCheck,
                             CellId tintCell, bool travelling) {
    view::Rgba pieceColor =
        piece.colorOf() == Color::White ? theme_.whitePiece : theme_.blackPiece;
    if (options_.showCheck && inCheck) pieceColor = mix(pieceColor, theme_.blood, 0.65f);
    pieceColor = view::tintedPiece(pieceColor, p, tintCell, travelling, theme_);

    if (options_.flat) {
      // Seen from straight above, a model is a blob, so the flat board's pieces are
      // drawn entirely by the interface: a circle token with the piece's own icon, in
      // screen space, which is also the only layer that can draw a circle and follow the
      // move animation with it. The renderer contributes the board, not the pieces.
      return;
    }

    Instance body{};
    const CellId fxCell = travelling && anim != nullptr ? anim->travellingTo() : tintCell;
    if (fxCell != kInvalidCell) body.fxCell = fxIndex(fxCell, true);
    body.center[0] = x;
    body.center[1] = y;
    body.center[2] = z + half.z;
    // The archetype already gives the piece its own height; this blends in the extra
    // scaling that encodes value. At 0 every piece stands at its natural size - which is
    // still different per shape - and nothing ever ends up shorter than its own model.
    const float h = 1.0f + (height[piece.type] - 1.0f) * options_.pieceHeightScale;
    body.scale[0] = 0.8f;
    body.scale[1] = 0.8f;
    body.scale[2] = 0.8f * h;
    toFloat4(pieceColor, body.color);
    body.material = pieceMaterial(theme_, piece, options_.vrLight);
    byShape[static_cast<std::size_t>(shape[piece.type])].push_back(body);
  };

  // M22.2 the tiled view: the copies to draw, if any. With the switch off or the reveal
  // at zero there are none and every list below is exactly what it always was.
  const float adjacentReveal =
      options_.showAdjacent ? shapeEase(std::clamp(options_.adjacentAmount, 0.0f, 1.0f))
                            : 0.0f;
  std::vector<view::AdjacentCopy> copies;
  if (adjacentReveal > 0.0f)
    copies = view::fitAdjacent(view::adjacentCopies(v, cfg, view::kAdjacentRings),
                               2 * placements.size());
  // Which drawn axes now lead somewhere: their glued rails fade under the copies.
  std::array<bool, 3> copiedAxis{};
  for (const view::AdjacentCopy& copy : copies) {
    if (copy.stepU != 0) copiedAxis[0] = true;
    if (copy.stepV != 0) copiedAxis[1] = true;
  }
  std::vector<Instance> fadedRails;

  // One cue resolver for the real board and every projection of it (M26.7b). The copy
  // adds only route-specific information: its source cell, precedence and colours are
  // exactly the centre's, before hologram shading and the projector's intensity.
  const auto fillFor = [&](CellId cell, int parity, bool routeTarget, bool routePath,
                           bool* cueOut = nullptr) {
    view::Rgba fill = (parity % 2 == 0) ? theme_.boardDark : theme_.boardLight;
    bool cue = false;
    if (cell == p.selected()) {
      fill = theme_.ember;
      cue = true;
    } else if (options_.showLegalMoves && (isHighlighted(cell) || routeTarget)) {
      fill = p.at(cell).empty() ? mix(fill, theme_.moss, 0.72f)
                                : mix(fill, theme_.blood, 0.62f);
      cue = true;
    } else if (options_.showLegalMoves && (cellIn(p.pathCells(), cell) || routePath)) {
      fill = mix(fill, theme_.moss, kMovePathTint);
      cue = true;
    } else if (cellIn(p.peekMoves(), cell)) {
      fill = mix(fill, theme_.peek, p.at(cell).empty() ? kPeekTint : kPeekTint + 0.15f);
      cue = true;
    } else {
      if (options_.showLastMove && (cell == lastFrom_ || cell == lastTo_)) {
        fill = mix(fill, theme_.ember, kLastMoveTint);
        cue = true;
      }
      const view::Rgba before = fill;
      fill = withHint(fill, p, cell, theme_);
      cue = cue || fill.r != before.r || fill.g != before.g || fill.b != before.b;
    }
    const view::Rgba before = fill;
    fill = withHover(fill, p, cell);
    cue = cue || fill.r != before.r || fill.g != before.g || fill.b != before.b;
    if (cueOut != nullptr) *cueOut = cue;
    return fill;
  };

  std::uint32_t panelCellCount = 0;
  for (const view::Placement& pl : placements) {
    const Coord c = v.dims.toCoord(pl.cell);
    // Square colour comes from the drawn spatial axes only: a sub-board on another turn
    // or timeline is still a chessboard, and its light and dark squares must not swap as
    // the turn axis advances.
    std::uint8_t drawn[3] = {};
    std::size_t drawnCount = 0;
    for (std::uint8_t a : cfg.screenAxes) drawn[drawnCount++] = a;
    const int parity = squareParity(c, drawn, drawnCount, options_.swapLayerColors);

    Instance cell{};
    cell.fxCell = fxIndex(pl.cell, false);
    cell.center[0] = pl.x;
    cell.center[1] = pl.y;
    cell.center[2] = pl.z;
    cell.scale[0] = 1.0f;
    cell.scale[1] = 1.0f;
    cell.scale[2] = 1.0f;

    const view::Rgba fill = fillFor(pl.cell, parity, false, false);
    toFloat4(fill, cell.color);
    bool pulseCell = false;
    if (ledCells && moving && anim->captures() && pl.cell == anim->captureCell()) {
      const view::CapturePulse pulse =
          view::capturePulse(anim->progress(), anim->duration());
      if (pulse.active) {
        pulseCell = true;
        const view::Rgba from = pulse.held ? fill : theme_.blood;
        if (pulse.held) toFloat4(theme_.blood, cell.color);
        cell.panelPrev[0] = from.r;
        cell.panelPrev[1] = from.g;
        cell.panelPrev[2] = from.b;
        cell.panelPrev[3] = pulse.age;
      }
    }
    cell.material =
        shaderMaterial(theme_.materials.cells, Cut::Plank,
                       0.5f * static_cast<float>(parity & 1) + 0.49f * hash01(pl.cell));
    if (options_.vrLight) {
      // M25.5: in the implant's space a cell is light, not an LED on a slab.
      cell.material = shaderMaterial(view::Material::Hologram, Cut::Plank, 0.0f);
      cell.panelSignal[0] = cell.panelSignal[1] = cell.panelSignal[3] = 0.0f;
      cell.panelSignal[2] = -1.0f;
      // The checker (and every cue mixed into it) lifted into light.
      toFloat4(vrLightColor(fill, theme_), cell.color);
    } else if (theme_.materials.cells == view::Material::Led) {
      cell.panelSignal[0] = panelSeed(pl.cell);
      cell.panelSignal[2] = isCue(pl.cell) ? -1.0f : 1.0f;
      cell.panelSignal[3] = heatFor(pl.cell);
      ++panelCellCount;
    }

    if (collectPanels && !pulseCell && !options_.vrLight) {
      panelTargets->push_back(
          {pl.cell, fill, PanelDestination::Instance,
           static_cast<std::uint32_t>(
               byShape[static_cast<std::size_t>(Archetype::Cell)].size()),
           1});
    }
    byShape[static_cast<std::size_t>(Archetype::Cell)].push_back(cell);

    // A seam is drawn as a coloured rail along the face, one instance per face, so the
    // two ends of one identification can carry the same colour. A single tint per cell
    // could not: a corner cell is on two different portals at once.
    if (options_.showSeams && seams != nullptr) {
      for (const view::SeamFace& f : seams->at(pl.cell)) {
        const float dir = f.side == Side::Min ? -1.0f : 1.0f;
        Instance rail{};
        rail.center[0] = pl.x + (f.screenAxis == 0 ? dir * 0.5f : 0.0f);
        rail.center[1] = pl.y + (f.screenAxis == 1 ? dir * 0.5f : 0.0f);
        rail.center[2] = pl.z + half.z * 0.6f;
        const float railWidth =
            0.07f * hoveredRailWidth(f.screenAxis, f.kind, options_.seamHighlightAxis);
        rail.scale[0] = (f.screenAxis == 0 ? railWidth : 0.5f) / half.x;
        rail.scale[1] = (f.screenAxis == 1 ? railWidth : 0.5f) / half.y;
        rail.scale[2] = 0.055f / half.z;
        toFloat4(hoveredSeam(f.color, f.screenAxis, f.kind, options_.seamHighlightAxis),
                 rail.color);
        // A mirror is drawn as metal; a glued portal keeps the matte seam colour.
        rail.material =
            shaderMaterial(f.kind == view::SeamKind::Mirror ? view::Material::Metal
                           : (theme_.materials.cells == view::Material::Glass ||
                              theme_.materials.cells == view::Material::Led)
                               ? view::Material::Glow
                               : view::Material::Matte,
                           Cut::Plank, 0.0f);
        if (f.kind == view::SeamKind::Glued && f.screenAxis < copiedAxis.size() &&
            copiedAxis[f.screenAxis]) {
          rail.color[3] = 1.0f - kAdjacentRailFade * adjacentReveal;
          fadedRails.push_back(rail);
          continue;
        }
        byShape[static_cast<std::size_t>(Archetype::Cell)].push_back(rail);
      }
    }

    const Piece piece = p.at(pl.cell);
    if (piece.empty()) continue;
    // The travelling piece is drawn where it currently is, not where it has already
    // arrived; skipping it here is what stops it being drawn twice. On a tiled landing
    // the board's own piece fades in over the same hand-over as the copy's (M26.3).
    if (anim != nullptr && anim->active() && pl.cell == anim->travellingTo()) {
      if (handover <= 0.0f) continue;
      const auto sh = static_cast<std::size_t>(shape[piece.type]);
      const std::size_t before = byShape[sh].size();
      emitPiece(piece, pl.x, pl.y, pl.z, pl.cell == checkCell_, pl.cell, false);
      if (byShape[sh].size() > before) {
        Instance inst = byShape[sh].back();
        byShape[sh].pop_back();
        inst.color[3] = handover;
        byShapeHandover[sh].push_back(inst);
      }
      if (!options_.flat) emitShadow(pl.x, pl.y, pl.z);
      continue;
    }

    emitPiece(piece, pl.x, pl.y, pl.z, pl.cell == checkCell_, pl.cell, false);
    if (!options_.flat) emitShadow(pl.x, pl.y, pl.z);
  }

  // M22.2/M26.7b the copies: the same position and every cell/piece cue, thrown beside
  // the main board through its glued edges. Only the treatment differs: translucent
  // hologram light, with the projector's per-cell intensity after the exact cue colour.
  // Pieces keep their own orientation (a mirrored knight would read as another piece).
  // No plinth and no shadows: the copies stand on the page as light, not more hardware.
  std::vector<std::vector<Instance>> byShapeAdjacent(kShapeSlots);
  std::vector<std::vector<InstanceSet::AdjacentMeta>> byShapeAdjacentMeta(kShapeSlots);
  // M26.4 the arrival: every copy grows out of the main board's edge as the projector
  // warms up, its strength rising from nothing to the cell's own share. At amount 1 every
  // number below is exactly the settled projector's.
  const float adjacentAmount = std::clamp(options_.adjacentAmount, 0.0f, 1.0f);
  const view::BoardEdge boardEdge = view::boardEdge(placements);
  const std::uint32_t fxCount = p.cellCount();
  std::uint32_t copySlot = 0;
  std::vector<InstanceSet::AdjacentFx> copyFx;
  for (const view::AdjacentCopy& copy : copies) {
    if (copy.order == 0) continue;
    const std::uint32_t slot = copySlot++;
    const float reveal = view::adjacentReveal(adjacentAmount, copy.order);
    if (reveal <= 0.0f) continue;
    const auto lit = [&](view::Rgba c, Instance& inst, float strength) {
      c = view::projectedLight(c);
      // M26.7b applies I(d) to the emitted colour and to alpha, after cue resolution.
      c.r *= strength;
      c.g *= strength;
      c.b *= strength;
      c.a = strength;
      toFloat4(c, inst.color);
    };
    for (const view::Placement& central : placements) {
      const view::Placement pl =
          view::copyPlacement(copy, central, v, cfg, adjacentAmount);
      const CellId src = pl.cell;
      // The projector's strength at the cell's own place: the near squares of a side copy
      // are the brightest, a diagonal copy's far corner the faintest. The aperture caps
      // it to the light that lands past the board's edge: while a copy is still over the
      // main board (the start of the arrival) neither its cell nor its piece is drawn at
      // all, so the copies grow out of the board's edge instead of painting over it
      // (M26.4 r1).
      const view::Placement home = view::copyPlacement(copy, central, v, cfg);
      const float baseStrength = view::copyStrength(boardEdge, home.x, home.y);
      const float aperture = reveal * view::projectionMask(boardEdge, pl.x, pl.y);
      if (aperture <= 0.0f) continue;
      const auto strengthFor = [&](bool cue) {
        return aperture *
               (cue ? std::max(baseStrength, view::kProjectionCueFloor) : baseStrength);
      };
      const Coord c = v.dims.toCoord(src);
      std::uint8_t drawn[3] = {};
      std::size_t drawnCount = 0;
      for (std::uint8_t a : cfg.screenAxes) drawn[drawnCount++] = a;
      const int parity = squareParity(c, drawn, drawnCount, options_.swapLayerColors);
      bool routeTarget = false;
      bool routePath = false;
      for (const view::CopyHighlight& hit : options_.adjacentHighlights) {
        if (hit.stepU != copy.stepU || hit.stepV != copy.stepV || hit.source != src)
          continue;
        routeTarget = routeTarget || hit.target;
        routePath = routePath || !hit.target;
      }
      bool cue = false;
      const view::Rgba fill = fillFor(src, parity, routeTarget, routePath, &cue);
      const float strength = strengthFor(cue);

      Instance cell{};
      // The copy's own effect record: the board's cell effects, with the check wave laid
      // out on the tiled plane (`applyBoardFx`).
      const std::uint32_t record = fxCount + slot * fxCount + src;
      copyFx.push_back({record, src, home.x, home.y});
      cell.fxCell = fxIndex(record, false);
      cell.center[0] = pl.x;
      cell.center[1] = pl.y;
      cell.center[2] = pl.z;
      cell.scale[0] = 1.0f;
      cell.scale[1] = 1.0f;
      cell.scale[2] = 1.0f;
      // A copy is light, not hardware: the LED panel (with its dot grid) and every wood,
      // metal or glass material stay on the real board. In the implant's space it is the
      // same light material the rest of VR uses.
      cell.material = options_.vrLight
                          ? shaderMaterial(view::Material::Hologram, Cut::Plank, 0.0f)
                          : shaderMaterial(view::Material::Projected, Cut::Plank, 0.0f);
      if (options_.vrLight) {
        cell.panelSignal[2] = -1.0f;
        lit(vrLightColor(fill, theme_), cell, kVrLightOpacity * strength);
      } else {
        lit(fill, cell, strength);
      }
      byShapeAdjacent[static_cast<std::size_t>(Archetype::Cell)].push_back(cell);
      byShapeAdjacentMeta[static_cast<std::size_t>(Archetype::Cell)].push_back(
          {src, copy.order});

      // M26.7b the seam colour cue, mirrored: the copy's edges carry the same coloured
      // rails as the main board's (the copy is laid out like the board, so its local
      // cell's faces are the faces on that edge), as light at the cell's own intensity.
      if (options_.showSeams && seams != nullptr && !options_.vrLight) {
        for (const view::SeamFace& f : seams->at(central.cell)) {
          const float dir = f.side == Side::Min ? -1.0f : 1.0f;
          Instance rail{};
          rail.center[0] = pl.x + (f.screenAxis == 0 ? dir * 0.5f : 0.0f);
          rail.center[1] = pl.y + (f.screenAxis == 1 ? dir * 0.5f : 0.0f);
          rail.center[2] = pl.z + half.z * 0.6f;
          const float railWidth =
              0.07f * hoveredRailWidth(f.screenAxis, f.kind, options_.seamHighlightAxis);
          rail.scale[0] = (f.screenAxis == 0 ? railWidth : 0.5f) / half.x;
          rail.scale[1] = (f.screenAxis == 1 ? railWidth : 0.5f) / half.y;
          rail.scale[2] = 0.055f / half.z;
          lit(hoveredSeam(f.color, f.screenAxis, f.kind, options_.seamHighlightAxis),
              rail, strengthFor(true));
          rail.material = shaderMaterial(view::Material::Projected, Cut::Plank, 0.0f);
          byShapeAdjacent[static_cast<std::size_t>(Archetype::Cell)].push_back(rail);
          byShapeAdjacentMeta[static_cast<std::size_t>(Archetype::Cell)].push_back(
              {src, copy.order});
        }
      }

      // The flat board's pieces are the interface's tokens (`view::adjacentTokens`).
      if (options_.flat) continue;
      const Piece piece = p.at(src);
      if (piece.empty()) continue;
      // The piece in flight is drawn once, on the centre; its copies wait for it - except
      // the copy it lands on, whose own piece fades in as the flight fades out (M26.3).
      const bool landing = moving && src == anim->travellingTo() && handover > 0.0f &&
                           tiledEnd != nullptr && src == tiledEnd->cell &&
                           pl.x == tiledEnd->x && pl.y == tiledEnd->y;
      if (moving && src == anim->travellingTo() && !landing) continue;
      Instance body{};
      body.fxCell = fxIndex(record, true);
      body.center[0] = pl.x;
      body.center[1] = pl.y;
      body.center[2] = pl.z + half.z;
      const float h = 1.0f + (height[piece.type] - 1.0f) * options_.pieceHeightScale;
      body.scale[0] = 0.8f;
      body.scale[1] = 0.8f;
      body.scale[2] = 0.8f * h;
      view::Rgba pieceColor =
          piece.colorOf() == Color::White ? theme_.whitePiece : theme_.blackPiece;
      const bool inCheck = options_.showCheck && src == checkCell_;
      if (inCheck) pieceColor = mix(pieceColor, theme_.blood, 0.65f);
      pieceColor = view::tintedPiece(pieceColor, p, src, false, theme_);
      const bool pieceCue = inCheck || src == p.selected() || src == p.hover() ||
                            cellIn(p.hintAttackers(), src) ||
                            cellIn(p.hintDefenders(), src);
      lit(pieceColor, body, strengthFor(pieceCue) * (landing ? handover : 1.0f));
      // The same light treatment as the squares: a ghost of the piece, with no specular
      // hardware and no material of its own.
      body.material = options_.vrLight
                          ? shaderMaterial(view::Material::Hologram, Cut::Plank, 0.0f)
                          : shaderMaterial(view::Material::Projected, Cut::Plank, 0.0f);
      const auto sh = static_cast<std::size_t>(shape[piece.type]);
      byShapeAdjacent[sh].push_back(body);
      byShapeAdjacentMeta[sh].push_back({src, copy.order});
    }
  }
  // The centre's faded rails, last in the cell batch: over the copies they border.
  for (Instance rail : fadedRails) {
    // The adjacent pipeline takes premultiplied emission; these centre rails are the only
    // instances that did not already pass through `lit` above.
    rail.color[0] *= rail.color[3];
    rail.color[1] *= rail.color[3];
    rail.color[2] *= rail.color[3];
    byShapeAdjacent[static_cast<std::size_t>(Archetype::Cell)].push_back(rail);
    byShapeAdjacentMeta[static_cast<std::size_t>(Archetype::Cell)].push_back(
        {kInvalidCell, 0});
  }

  // Where each sub-board ended up. Measured once and used twice: by the plinths, and by
  // the rails that run under a timeline.
  struct Extent {
    float minX{0}, maxX{0}, minY{0}, maxY{0}, z{0};
    bool seen{false};
    bool present{false};
  };
  std::vector<Extent> extentsBySlice(view::enumerateSlices(v.dims, cfg).size());

  // A plinth under each sub-board, so the cells sit on something instead of floating in
  // the dark. One per slice, because a grid of sub-boards should read as separate boards.
  {
    std::vector<Extent>& extents = extentsBySlice;
    for (const view::Placement& pl : placements) {
      Extent& e = extents[pl.slice];
      if (present && present(pl.cell)) e.present = true;
      if (!e.seen) {
        e = Extent{pl.x, pl.x, pl.y, pl.y, pl.z, true, e.present};
        continue;
      }
      e.minX = std::min(e.minX, pl.x);
      e.maxX = std::max(e.maxX, pl.x);
      e.minY = std::min(e.minY, pl.y);
      e.maxY = std::max(e.maxY, pl.y);
      e.z = std::min(e.z, pl.z);
    }
    // The board is an object standing on the page, not a pattern printed on it, and the
    // rim under the cells is what says so. It comes from the palette rather than from a
    // blend of the ground, because on a light theme a blend of the ground is the ground.
    for (const Extent& e : extents) {
      if (!e.seen || options_.vrLight) continue;
      byShape[static_cast<std::size_t>(Archetype::Cell)].push_back(plinthInstance(
          view::Vec3{(e.minX + e.maxX) * 0.5f, (e.minY + e.maxY) * 0.5f, 0.0f},
          (e.maxX - e.minX) * 0.5f + kPlinthOutset,
          (e.maxY - e.minY) * 0.5f + kPlinthOutset, e.z - half.z, kPlinthDepth, e.present,
          half, theme_));
    }
  }

  // Time's arrow, drawn under each timeline.
  //
  // A grid of boards says nothing about *which way* the game runs through it. On a board
  // with a temporal axis that is the first thing a player needs: these boards are a
  // sequence, those ones beside them are a different history of the same game. So each
  // row of boards gets a rail beneath it with a head on the end, and the timeline the
  // game started on is drawn in the accent while the branches are dimmer.
  {
    int temporalGrid = -1;
    for (std::size_t i = 0; i < cfg.gridAxes.size(); ++i) {
      if (v.dims.kind(cfg.gridAxes[i]) == AxisKind::Temporal)
        temporalGrid = static_cast<int>(i);
    }
    if (temporalGrid >= 0) {
      const auto slices = view::enumerateSlices(v.dims, cfg);
      const bool alongX = (temporalGrid % 2 == 0) != cfg.gridVertical;

      // One rail per timeline: every slice that differs only in its turn coordinate.
      std::map<std::vector<std::int16_t>, std::pair<float, float>> rails;
      std::map<std::vector<std::int16_t>, bool> origin;
      // Where each timeline's rail sits, so a branch can be joined to its parent. Only
      // meaningful with a single multiverse axis; anything more and the links are
      // skipped.
      std::map<std::int16_t, float> acrossOf;
      std::map<std::int16_t, float> spanOf;
      std::map<std::int16_t, float> zOf;
      std::map<std::int16_t, float> zBoardOf;
      std::map<std::pair<std::int16_t, std::int16_t>, float> boardHi;
      for (std::uint32_t si = 0; si < slices.size(); ++si) {
        if (si >= extentsBySlice.size() || !extentsBySlice[si].seen) continue;
        std::vector<std::int16_t> key;
        for (std::size_t i = 0; i < slices[si].at.size(); ++i) {
          if (static_cast<int>(i) == temporalGrid) continue;
          key.push_back(slices[si].at[i]);
        }
        const auto turn = slices[si].at[static_cast<std::size_t>(temporalGrid)];
        const Extent& e = extentsBySlice[si];
        const float lo = alongX ? e.minX : e.minY;
        const float hi = alongX ? e.maxX : e.maxY;
        if (key.size() == 1) boardHi[{key[0], turn}] = hi;
        const auto it = rails.find(key);
        if (it == rails.end()) {
          rails.emplace(key, std::pair{lo, hi});
        } else {
          it->second.first = std::min(it->second.first, lo);
          it->second.second = std::max(it->second.second, hi);
        }
        // The timeline the game began on is the one with a board at turn 0 - not the one
        // at line 0, since the origin sits in the middle of the axis so both players have
        // room to branch.
        if (origin.find(key) == origin.end()) {
          origin[key] = turn == 0;
        } else {
          origin[key] = origin[key] || (turn == 0);
        }
      }

      // Where a branch's rail begins: exactly where its connector meets it, so the two
      // read as one path rather than leaving a gap. The origin timeline is unaffected.
      std::map<std::int16_t, float> branchStartOf;
      if (!links.empty()) {
        for (const view::TimelineLink& link : links) {
          const auto hi = boardHi.find({link.fromLine, link.atTurn});
          if (hi == boardHi.end()) continue;
          branchStartOf[link.toLine] = hi->second + cfg.gridGap * 0.5f + 0.5f;
        }
      }

      // One height for every rail, from the lowest board on the board, so the origin
      // timeline's rail and a branch's share a centreline instead of sitting at two
      // slightly different depths.
      float railFloorZ = 0.0f;
      {
        bool any = false;
        for (const Extent& e : extentsBySlice) {
          if (!e.seen) continue;
          railFloorZ = any ? std::min(railFloorZ, e.z) : e.z;
          any = true;
        }
      }

      for (const auto& [key, span] : rails) {
        float acrossMin = 0;
        float acrossMax = 0;
        float floorZ = 0;
        float boardSpan = 1.0f;
        bool seen = false;
        for (std::uint32_t si = 0; si < slices.size(); ++si) {
          if (si >= extentsBySlice.size() || !extentsBySlice[si].seen) continue;
          std::vector<std::int16_t> k;
          for (std::size_t i = 0; i < slices[si].at.size(); ++i) {
            if (static_cast<int>(i) == temporalGrid) continue;
            k.push_back(slices[si].at[i]);
          }
          if (k != key) continue;
          const Extent& e = extentsBySlice[si];
          boardSpan = alongX ? (e.maxX - e.minX) : (e.maxY - e.minY);
          const float edgeMin = alongX ? e.minY : e.minX;
          const float edgeMax = alongX ? e.maxY : e.maxX;
          if (!seen) {
            acrossMin = edgeMin;
            acrossMax = edgeMax;
          } else {
            acrossMin = std::min(acrossMin, edgeMin);
            acrossMax = std::max(acrossMax, edgeMax);
          }
          floorZ = seen ? std::min(floorZ, e.z) : e.z;
          seen = true;
        }
        if (!seen) continue;

        const bool isOrigin = origin[key];
        // The starting timeline is the accent at full strength; a branch is a clear tint
        // of it, not a fade toward the rule colour, so both read as the same kind of
        // thing while staying distinguishable.
        const view::Rgba tint =
            isOrigin ? theme_.ember : mix(theme_.ember, theme_.panel, 0.35f);
        // Centred under the row and dropped in z, so the rail runs beneath its boards
        // rather than beside them.
        const float across = (acrossMin + acrossMax) * 0.5f;
        const float z = railFloorZ - half.z - 0.34f;
        if (key.size() == 1) {
          acrossOf[key[0]] = across;
          spanOf[key[0]] = boardSpan;
          zOf[key[0]] = z;
          zBoardOf[key[0]] = floorZ;
        }
        const float head = 1.1f;
        // The origin timeline starts a little before its first board; a branch starts
        // exactly where its connector ends, so the connector and the rail are one line.
        float lo = span.first - 0.9f;
        if (!isOrigin && key.size() == 1) {
          const auto bs = branchStartOf.find(key[0]);
          if (bs != branchStartOf.end()) lo = bs->second;
        }
        // Run a board's width past the last board, so the rail reads as a direction
        // rather than as an underline that happens to stop.
        const float hi = span.second + 0.9f + boardSpan;

        // The starting timeline's rail carries the accent at full width; a branch is a
        // touch slimmer, so the two read as the same kind of thing, ranked. The origin
        // rail is also twice as thick in Z, so it reads as the spine.
        const float railHalf = isOrigin ? 0.26f : 0.20f;
        const float railThick = isOrigin ? 0.05f : 0.025f;
        Instance rail{};
        rail.center[0] = alongX ? (lo + hi - head) * 0.5f : across;
        rail.center[1] = alongX ? across : (lo + hi - head) * 0.5f;
        rail.center[2] = z;
        rail.scale[0] = (alongX ? (hi - lo - head) * 0.5f : railHalf) / half.x;
        rail.scale[1] = (alongX ? railHalf : (hi - lo - head) * 0.5f) / half.y;
        rail.scale[2] = railThick / half.z;
        toFloat4(tint, rail.color);
        byShape[static_cast<std::size_t>(Archetype::Cell)].push_back(rail);

        // The head: a solid triangular prism, twice as wide as the rail and a little
        // thicker, pointing the way the game runs.
        Instance point{};
        point.center[0] = alongX ? hi - head * 0.5f : across;
        point.center[1] = alongX ? across : hi - head * 0.5f;
        point.center[2] = z;
        point.scale[0] = (alongX ? head * 0.5f : 0.68f) / half.x;
        point.scale[1] = (alongX ? 0.68f : head * 0.5f) / half.y;
        // As thick as the rail it caps, not prouder: a head is a point in the plane, and
        // the plane is the board's.
        point.scale[2] = railThick / half.z;
        toFloat4(tint, point.color);
        byShape[static_cast<std::size_t>(Archetype::Arrow)].push_back(point);
      }

      // Join each branch to the board it came from: a bar running from the parent
      // timeline's rail to the child's, half a board past the turn it branched at.
      if (!links.empty()) {
        const view::Rgba tint = mix(theme_.ember, theme_.panel, 0.35f);
        for (const view::TimelineLink& link : links) {
          const auto ap = acrossOf.find(link.fromLine);
          const auto ac = acrossOf.find(link.toLine);
          const auto hi = boardHi.find({link.fromLine, link.atTurn});
          if (ap == acrossOf.end() || ac == acrossOf.end() || hi == boardHi.end()) {
            continue;
          }
          // Join the two rails in the gap just past the board the piece came from - two
          // board-squares, not two whole turn-columns, which land on an earlier board.
          const float along = hi->second + cfg.gridGap * 0.5f + 0.5f;
          const float y1 = ap->second;
          const float y2 = ac->second;
          const float run = std::max(0.08f, std::abs(y2 - y1) * 0.5f);
          // One bar, as thin as a branch rail and at the same height, so the run from a
          // branch into its parent's rail reads as a single bent body, not a stack of
          // bars.
          Instance conn{};
          if (alongX) {
            conn.center[0] = along;
            conn.center[1] = (y1 + y2) * 0.5f;
            conn.scale[0] = 0.20f / half.x;
            conn.scale[1] = run / half.y;
          } else {
            conn.center[1] = along;
            conn.center[0] = (y1 + y2) * 0.5f;
            conn.scale[1] = 0.20f / half.y;
            conn.scale[0] = run / half.x;
          }
          // Same height as the rails, so it joins them rather than floating over a board.
          conn.center[2] = zOf[link.fromLine];
          conn.scale[2] = 0.025f / half.z;
          toFloat4(tint, conn.color);
          byShape[static_cast<std::size_t>(Archetype::Cell)].push_back(conn);

          // The corner where the branch rail turns out of the connector is an elbow : the
          // two bars leave one quadrant empty. Sit a quarter round on that corner and
          // turn the mesh into the empty quadrant, so the notch fills to a smooth outer
          // bend instead of two rectangles meeting at a right angle.
          const float r = 0.20f;
          const float halfPi = 1.5707963f;
          Instance fil{};
          if (alongX) {
            // Rail runs +X, so the empty quadrant is -X and the way the connector does
            // not go.
            fil.center[0] = along;
            fil.center[1] = y2;
            fil.roll = y1 > y2 ? 2.0f * halfPi : halfPi;
          } else {
            // Rail runs +Y; the same reasoning with the axes swapped.
            fil.center[0] = y2;
            fil.center[1] = along;
            fil.roll = y1 > y2 ? 2.0f * halfPi : 3.0f * halfPi;
          }
          fil.center[2] = zOf[link.fromLine];
          fil.scale[0] = r / half.x;
          fil.scale[1] = r / half.y;
          fil.scale[2] = 0.025f / half.z;
          toFloat4(tint, fil.color);
          byShape[static_cast<std::size_t>(Archetype::Fillet)].push_back(fil);
        }
      }
    }
  }

  // Capture flourish groups are declared ahead of the mover: the projector handoff's
  // partial copies are blended with them (M23.9 D).
  std::vector<std::vector<Instance>> byShapeFlourish(kShapeSlots);
  // The travelling piece and any portal it is passing through. Drawn last so they sit
  // above the board they are crossing.
  if (anim != nullptr && anim->active()) {
    // The piece is handed from panel to panel: one crossfaded copy per cell on the route,
    // dim and scan-dominated in between, solid only at the destination. The continuous
    // glide (`anim->sample()`) is still what the camera follows.
    const Piece mover = p.at(anim->travellingTo());
    if (!mover.empty() && !options_.flat) {
      // M26.3: through the tiled plane the route's cells are drawn in the copies the
      // move travels into, so the handoff copies stand there rather than on the board.
      const std::vector<view::Placement>& routeAt = anim->routePlacements();
      const std::vector<view::Placement>& inPlane =
          routeAt.empty() ? placements : routeAt;
      std::unordered_map<CellId, const view::Placement*> at;
      for (const view::HandoffCopy& copy : handoff.copies) {
        if (at.count(copy.cell) != 0) continue;
        for (const view::Placement& pl : inPlane)
          if (pl.cell == copy.cell) {
            at[copy.cell] = &pl;
            break;
          }
      }
      const std::size_t sh = static_cast<std::size_t>(shape[mover.type]);
      for (const view::HandoffCopy& copy : handoff.copies) {
        const auto found = at.find(copy.cell);
        if (found == at.end()) continue;
        const view::Placement& pl = *found->second;
        auto& group = byShape[sh];
        const std::size_t before = group.size();
        emitPiece(mover, pl.x, pl.y, pl.z, false, kInvalidCell, true);
        if (group.size() > before) {
          Instance inst = group.back();
          group.pop_back();
          inst.panelSignal[3] = copy.scan;
          // M26.3 the flight fades out over the last stretch as the copy's own piece
          // fades in: the hand-over at the landing cell is a cross-fade.
          const float opacity =
              copy.destination ? copy.opacity * (1.0f - handover) : copy.opacity;
          if (opacity >= 0.999f && copy.scan <= 0.001f) {
            group.push_back(inst);
          } else {
            inst.color[3] = opacity;
            byShapeFlourish[sh].push_back(inst);
          }
        }
        // The contact shadow follows each copy and fades with it (M18.2).
        auto& shadows = byShapeShadow[static_cast<std::size_t>(Archetype::Disc)];
        const std::size_t shadowsBefore = shadows.size();
        emitShadow(pl.x, pl.y, pl.z);
        if (shadows.size() > shadowsBefore)
          shadows.back().color[3] *=
              copy.destination ? copy.opacity * (1.0f - handover) : copy.opacity;
      }
    }
    // A piece on a light bridge (M24.6) travels as a hologram: scan lines only,
    // stretched 1.3x along the curve.
    if (!mover.empty() && !options_.flat && anim->onBridge()) {
      const auto s = anim->sample();
      const float t = anim->progress();
      const auto tangent = view::bridgeRide(anim->bridge(), std::min(1.0f, t + 0.01f)) -
                           view::bridgeRide(anim->bridge(), std::max(0.0f, t - 0.01f));
      const std::size_t sh = static_cast<std::size_t>(shape[mover.type]);
      auto& group = byShape[sh];
      const std::size_t before = group.size();
      emitPiece(mover, s.x, s.y, s.z, false, kInvalidCell, true);
      if (group.size() > before) {
        Instance inst = group.back();
        group.pop_back();
        inst.panelSignal[3] = 1.0f;
        const float flat = std::hypot(tangent.x, tangent.y);
        if (std::abs(tangent.z) > flat) {
          inst.scale[2] *= 1.3f;
        } else if (flat > 1e-6f) {
          // Turn the piece's own x onto the travel, then stretch it there.
          const float yaw = std::atan2(tangent.y, tangent.x);
          const std::array<float, 4> a{0, 0, std::sin(yaw / 2), std::cos(yaw / 2)};
          const std::array<float, 4> b{inst.quat[0], inst.quat[1], inst.quat[2],
                                       inst.quat[3]};
          inst.quat[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
          inst.quat[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
          inst.quat[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
          inst.quat[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
          inst.scale[0] *= 1.3f;
        }
        byShapeFlourish[sh].push_back(inst);
      }
    }
    for (const view::MoveAnimation::Portal& portal : anim->openPortals()) {
      // A doorway standing across the seam the piece crossed: thin on the axis the
      // portal faces, wide along the seam, and growing as it opens. It uses the cube
      // archetype, not the flat cell slab - a slab lies on the board however it is
      // scaled, which is why a portal on a vertical file seam used to come out flat.
      const float open = portal.intensity;
      const float ax = std::abs(portal.nx);
      const float ay = std::abs(portal.ny);
      const float az = std::abs(portal.nz);
      const float wide = 0.46f;
      float ex = wide;
      float ey = wide;
      float ez = 0.06f + 0.55f * open;
      if (ax >= ay && ax >= az) {
        ex = 0.05f;
      } else if (ay >= az) {
        ey = 0.05f;
      } else {
        ez = 0.05f;
      }
      Instance iris{};
      iris.center[0] = portal.x;
      iris.center[1] = portal.y;
      iris.center[2] = portal.z + ez;  // stand it on the cell rather than through it
      // The cube's own half-extent is 0.5, so the scale is the wanted half-extent
      // doubled.
      iris.scale[0] = ex * 2.0f;
      iris.scale[1] = ey * 2.0f;
      iris.scale[2] = ez * 2.0f;
      toFloat4(portal.color, iris.color);
      byShape[static_cast<std::size_t>(Archetype::Portal)].push_back(iris);
    }
  }

  // M18.1: the capture flourish. The position has already moved on, so the captured piece
  // is no longer in `placements` - the animation kept its own copy and the square it
  // stood on (`captureCell`, which for en passant is not the landing square). It shrinks
  // and fades out as a pure function of `t`, so a clip stays reproducible, and a blood
  // flash marks the square at the moment the pieces meet. Both are drawn blended further
  // down, which is why their alpha is the fade rather than a number nothing reads.
  if (anim != nullptr && anim->active() && anim->captures() && !options_.flat) {
    const float t = anim->progress();
    const float fade = view::captureFade(t);
    const float flash = view::captureFlash(t);
    const view::Placement* at = nullptr;
    for (const view::Placement& pl : placements) {
      if (pl.cell == anim->captureCell()) {
        at = &pl;
        break;
      }
    }
    if (at != nullptr) {
      if (fade > 0.0f) {
        const Piece taken = anim->capturedPiece();
        Instance body{};
        body.center[0] = at->x;
        body.center[1] = at->y;
        body.center[2] = at->z + half.z;
        const float h = 1.0f + (height[taken.type] - 1.0f) * options_.pieceHeightScale;
        const float s = 0.8f * fade;
        body.scale[0] = s;
        body.scale[1] = s;
        body.scale[2] = s * h;
        view::Rgba pc =
            taken.colorOf() == Color::White ? theme_.whitePiece : theme_.blackPiece;
        toFloat4(pc, body.color);
        body.color[3] = fade;
        body.material = pieceMaterial(theme_, taken, options_.vrLight);
        byShapeFlourish[static_cast<std::size_t>(shape[taken.type])].push_back(body);
      }
      if (flash > 0.0f && !ledCells) {  // LED: a per-emitter colour pulse instead
        // The flash is the flat cell slab, scaled larger as it fades so it reads as a
        // pulse rather than a square that blinks out. It sits just above the cell so it
        // never z-fights the board underneath it.
        Instance ring{};
        ring.center[0] = at->x;
        ring.center[1] = at->y;
        ring.center[2] = at->z + half.z + 0.012f;
        const float grow = 0.45f + 0.75f * (1.0f - flash);
        ring.scale[0] = grow;
        ring.scale[1] = grow;
        ring.scale[2] = 0.14f;
        toFloat4(theme_.blood, ring.color);
        ring.color[3] = flash * 0.85f;
        byShapeFlourish[static_cast<std::size_t>(Archetype::Cell)].push_back(ring);
      }
    }
  }

  InstanceSet out;
  out.panelCells = panelCellCount;
  std::size_t total = 0;
  for (const auto& group : byShape) total += group.size();
  out.instances.reserve(total);
  for (std::size_t s = 0; s < byShape.size(); ++s) {
    out.batches[s].first = static_cast<std::uint32_t>(out.instances.size());
    out.batches[s].count = static_cast<std::uint32_t>(byShape[s].size());
    out.instances.insert(out.instances.end(), byShape[s].begin(), byShape[s].end());
  }
  if (collectPanels) {
    const auto offset = out.batches[static_cast<std::size_t>(Archetype::Cell)].first;
    for (auto& target : *panelTargets) target.first += offset;
  }
  for (std::size_t s = 0; s < byShapeFlourish.size(); ++s) {
    // M26.3 the board's own piece arriving under a hand-over, blended with the flourish.
    byShapeFlourish[s].insert(byShapeFlourish[s].end(), byShapeHandover[s].begin(),
                              byShapeHandover[s].end());
    out.flourishBatches[s].first = static_cast<std::uint32_t>(out.flourish.size());
    out.flourishBatches[s].count = static_cast<std::uint32_t>(byShapeFlourish[s].size());
    out.flourish.insert(out.flourish.end(), byShapeFlourish[s].begin(),
                        byShapeFlourish[s].end());
  }
  for (std::size_t s = 0; s < byShapeShadow.size(); ++s) {
    out.shadowBatches[s].first = static_cast<std::uint32_t>(out.shadows.size());
    out.shadowBatches[s].count = static_cast<std::uint32_t>(byShapeShadow[s].size());
    out.shadows.insert(out.shadows.end(), byShapeShadow[s].begin(),
                       byShapeShadow[s].end());
  }
  out.adjacentFx = std::move(copyFx);
  for (std::size_t s = 0; s < byShapeAdjacent.size(); ++s) {
    out.adjacentBatches[s].first = static_cast<std::uint32_t>(out.adjacent.size());
    out.adjacentBatches[s].count = static_cast<std::uint32_t>(byShapeAdjacent[s].size());
    out.adjacent.insert(out.adjacent.end(), byShapeAdjacent[s].begin(),
                        byShapeAdjacent[s].end());
    out.adjacentCells.insert(out.adjacentCells.end(), byShapeAdjacentMeta[s].begin(),
                             byShapeAdjacentMeta[s].end());
  }
  return out;
}

std::optional<Instance> BoardRenderer::buildStandbyLed(
    const InstanceSet& set, std::span<const view::Placement> placements) {
  const auto& g = set.fxGlobals;
  if (g.standbyCell == kInvalidCell || !set.surfaceIndices.empty()) return std::nullopt;
  const auto anchor =
      std::find_if(placements.begin(), placements.end(),
                   [&](const auto& p) { return p.cell == g.standbyCell; });
  if (anchor == placements.end()) return std::nullopt;
  float minX = anchor->x, maxX = anchor->x, minY = anchor->y, maxY = anchor->y,
        z = anchor->z;
  for (const auto& p : placements) {
    if (p.slice != anchor->slice) continue;
    minX = std::min(minX, p.x);
    maxX = std::max(maxX, p.x);
    minY = std::min(minY, p.y);
    maxY = std::max(maxY, p.y);
    z = std::min(z, p.z);
  }
  const auto half = cellHalfExtent();
  Instance led;
  led.center[0] = anchor->x - minX < maxX - anchor->x ? minX - 0.5f : maxX + 0.5f;
  led.center[1] = anchor->y - minY < maxY - anchor->y ? minY - 0.5f : maxY + 0.5f;
  led.center[2] = z - half.z + 0.02f;
  led.scale[0] = 0.05f / half.x;
  led.scale[1] = 0.05f / half.y;
  led.scale[2] = 0.02f / half.z;
  const float gain = 0.6f + 2.4f * g.standby;
  for (int i = 0; i < 3; ++i) led.color[i] = g.standbyColor[i] * gain;
  led.color[3] = 1;
  led.material = shaderMaterial(view::Material::Glow, Cut::Plank, 0.0f);
  return led;
}

Result<void> BoardRenderer::render(const OffscreenTarget& target, const InstanceSet& set,
                                   const view::OrbitCamera& camera,
                                   const std::function<void(VkCommandBuffer)>& overlay,
                                   const std::function<void(VkCommandBuffer)>& background,
                                   BoardRect boardRect) {
  // The synchronous path runs on frame slot 0: it submits and waits, so there is never a
  // second frame overlapping it.
  Result<void> outcome{};
  const auto submitted = ctx_->submitAndWait([&](VkCommandBuffer cmd) {
    if (auto r = record(cmd, target, set, camera, overlay, background, boardRect, 0);
        !r.has_value()) {
      outcome = fail(r.error().code, r.error().message);
      return;
    }
    // Leave the colour image where readPixels and the window's blit expect it.
    const auto barrier = [&](VkImage image, VkImageLayout from, VkImageLayout to,
                             VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                             VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
      VkImageMemoryBarrier2 b{};
      b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
      b.srcStageMask = srcStage;
      b.srcAccessMask = srcAccess;
      b.dstStageMask = dstStage;
      b.dstAccessMask = dstAccess;
      b.oldLayout = from;
      b.newLayout = to;
      b.image = image;
      b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      VkDependencyInfo dep{};
      dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
      dep.imageMemoryBarrierCount = 1;
      dep.pImageMemoryBarriers = &b;
      vkCmdPipelineBarrier2(cmd, &dep);
    };
    barrier(target.colorImage(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_READ_BIT);
  });
  if (!submitted.has_value()) return submitted;
  return outcome;
}

Result<void> BoardRenderer::record(VkCommandBuffer cmd, const OffscreenTarget& target,
                                   const InstanceSet& set,
                                   const view::OrbitCamera& camera,
                                   const std::function<void(VkCommandBuffer)>& overlay,
                                   const std::function<void(VkCommandBuffer)>& background,
                                   BoardRect boardRect, std::uint32_t frame) {
  // The scaffold, the contact shadows and the flourish all ride the same buffer,
  // immediately after the opaque ones, so each blended pass is one more draw group rather
  // than a second buffer. Their order is the order they are drawn in: the scaffold first,
  // then the shadows it grounds, then the capture flourish on top.
  const std::size_t flourishBase = set.instances.size();
  const std::size_t scaffoldBase = flourishBase + set.flourish.size();
  const std::size_t shadowBase = scaffoldBase + set.scaffold.size();
  const std::size_t standbyBase = shadowBase + set.shadows.size();
  const std::size_t labBase = standbyBase + (set.standbyLed ? 1 : 0);
  const std::size_t holoBase = labBase + set.lab.size();
  const std::size_t holoTokenBase = holoBase + set.holo.size();
  const std::size_t holoBeamBase = holoTokenBase + set.holoTokens.size();
  const std::size_t adjacentBase = holoBeamBase + set.holoBeam.size();
  const std::size_t instanceCount = adjacentBase + set.adjacent.size();
  if (auto r = ensureInstanceCapacity(frame, instanceCount); !r.has_value()) return r;
  // M28: within each shape's batch the pieces are ordered by level of detail - coarsest
  // first, which for the blended copies is also farthest first - so one batch becomes at
  // most `kPieceLods` draws from the reduced meshes. The shape view's icon pucks keep
  // their disc-then-icon order and a single level. Each instance's level is computed once
  // into a byte, and the batch is laid out by a counting sort straight into the mapped
  // buffer - no copy of the instance list and no comparator re-projecting it (review
  // round 1); the order within one level is the set's own, as a stable sort would give.
  const bool cylinderPiecesForLod = options_.shapePieceCylinders && options_.surface &&
                                    !options_.flat && !set.surfaceIndices.empty();
  using LodCounts = std::array<std::array<std::uint32_t, kPieceLods>, kShapeSlots>;
  LodCounts opaqueLods{};
  LodCounts adjacentLods{};
  lodKeys_.assign(set.instances.size() + set.adjacent.size(), 0);
  std::uint8_t* const opaqueKeys = lodKeys_.data();
  std::uint8_t* const adjacentKeys = lodKeys_.data() + set.instances.size();
  {
    view::Vec3 fwd, rgt, upv;
    camera.basis(fwd, rgt, upv);
    const view::Vec3 eye = camera.eye();
    // M28b: the thresholds of the device drawing this frame, or the run's pin.
    const LodProfile profile = lodProfile();
    const float viewportH =
        std::max(1.0f, boardRect.height > 0 ? boardRect.height
                                            : static_cast<float>(target.height()));
    const float halfTan = std::tan(0.5f * camera.fovY);
    const auto lodOf = [&](const Instance& inst, std::size_t shape) {
      const view::Vec3 centre{inst.center[0], inst.center[1], inst.center[2]};
      const float depth = camera.orthographic
                              ? camera.distance
                              : std::max(camera.nearZ, view::dot(centre - eye, fwd));
      const float height =
          std::abs(inst.scale[2]) * std::max(0.3f, meshes_.heights[shape]);
      const float pixels = viewportH * height / std::max(1e-4f, 2.0f * depth * halfTan);
      return lodFor(pixels, profile);
    };
    // Every batch that is not partitioned keeps level 0 for all its instances (key 0).
    const auto classify = [&](const std::vector<Instance>& items, std::uint8_t* keys,
                              const std::array<InstanceSet::Batch, kShapeSlots>& batches,
                              LodCounts& counts) {
      for (std::size_t s = 0; s < batches.size(); ++s) {
        const auto& batch = batches[s];
        if (batch.count == 0) continue;
        if (cylinderPiecesForLod || !meshes_.hasLods[s] ||
            batch.first + batch.count > items.size()) {
          counts[s][0] = batch.count;
          continue;
        }
        for (std::size_t i = batch.first; i < batch.first + batch.count; ++i) {
          const int lod = lodOf(items[i], s);
          keys[i] = static_cast<std::uint8_t>(lod);
          ++counts[s][static_cast<std::size_t>(lod)];
        }
      }
    };
    classify(set.instances, opaqueKeys, set.batches, opaqueLods);
    classify(set.adjacent, adjacentKeys, set.adjacentBatches, adjacentLods);
  }
  // Writes `items` to `dst` in the set's order, then lays each batch with more than one
  // level out again coarsest level first: a counting sort over the keys, in the set's
  // order within a level. A batch that was not partitioned is left as copied.
  const auto layOut = [&](const std::vector<Instance>& items, const std::uint8_t* keys,
                          const std::array<InstanceSet::Batch, kShapeSlots>& batches,
                          const LodCounts& counts, Instance* dst) {
    if (items.empty()) return;
    std::memcpy(dst, items.data(), items.size() * sizeof(Instance));
    for (std::size_t s = 0; s < batches.size(); ++s) {
      const auto& batch = batches[s];
      if (batch.count == 0 || batch.first + batch.count > items.size()) continue;
      if (counts[s][0] == batch.count) continue;  // one level: the copy is the layout
      std::array<std::uint32_t, kPieceLods> next{};
      std::uint32_t at = 0;
      for (int lod = kPieceLods - 1; lod >= 0; --lod) {
        next[static_cast<std::size_t>(lod)] = at;
        at += counts[s][static_cast<std::size_t>(lod)];
      }
      for (std::size_t i = batch.first; i < batch.first + batch.count; ++i) {
        dst[batch.first + next[keys[i]]++] = items[i];
      }
    }
  };
  if (instanceCount > 0) {
    void* mapped = nullptr;
    vkMapMemory(ctx_->device(), instanceMem_[frame], 0, instanceCount * sizeof(Instance),
                0, &mapped);
    layOut(set.instances, opaqueKeys, set.batches, opaqueLods,
           static_cast<Instance*>(mapped));
    std::memcpy(static_cast<char*>(mapped) + flourishBase * sizeof(Instance),
                set.flourish.data(), set.flourish.size() * sizeof(Instance));
    std::memcpy(static_cast<char*>(mapped) + scaffoldBase * sizeof(Instance),
                set.scaffold.data(), set.scaffold.size() * sizeof(Instance));
    std::memcpy(static_cast<char*>(mapped) + shadowBase * sizeof(Instance),
                set.shadows.data(), set.shadows.size() * sizeof(Instance));
    if (set.standbyLed)
      std::memcpy(static_cast<char*>(mapped) + standbyBase * sizeof(Instance),
                  &*set.standbyLed, sizeof(Instance));
    if (!set.lab.empty())
      std::memcpy(static_cast<char*>(mapped) + labBase * sizeof(Instance), set.lab.data(),
                  set.lab.size() * sizeof(Instance));
    const auto copyHolo = [&](const std::vector<Instance>& items, std::size_t base) {
      if (!items.empty())
        std::memcpy(static_cast<char*>(mapped) + base * sizeof(Instance), items.data(),
                    items.size() * sizeof(Instance));
    };
    copyHolo(set.holo, holoBase);
    copyHolo(set.holoTokens, holoTokenBase);
    copyHolo(set.holoBeam, holoBeamBase);
    layOut(set.adjacent, adjacentKeys, set.adjacentBatches, adjacentLods,
           static_cast<Instance*>(mapped) + adjacentBase);
    vkUnmapMemory(ctx_->device(), instanceMem_[frame]);
  }

  if (auto r = uploadFx(frame, set); !r.has_value()) return r;
  if (auto r = uploadLights(frame); !r.has_value()) return r;
  if (auto r = ensureSurfaceCapacity(frame, set.surfaceVertices.size(),
                                     set.surfaceIndices.size());
      !r.has_value()) {
    return r;
  }
  if (!set.surfaceIndices.empty()) {
    void* mapped = nullptr;
    const std::size_t vbytes = set.surfaceVertices.size() * sizeof(MeshVertex);
    vkMapMemory(ctx_->device(), surfaceVertexMem_[frame], 0, vbytes, 0, &mapped);
    std::memcpy(mapped, set.surfaceVertices.data(), vbytes);
    vkUnmapMemory(ctx_->device(), surfaceVertexMem_[frame]);
    const std::size_t ibytes = set.surfaceIndices.size() * sizeof(std::uint32_t);
    vkMapMemory(ctx_->device(), surfaceIndexMem_[frame], 0, ibytes, 0, &mapped);
    std::memcpy(mapped, set.surfaceIndices.data(), ibytes);
    vkUnmapMemory(ctx_->device(), surfaceIndexMem_[frame]);
  }

  if (auto r = bindBlurTarget(target, frame); !r.has_value()) return r;
  // Depth of field (M24.4c): the depth-aware pass where the device can read depth, the
  // uniform defocus otherwise. The pause defocus, when running, wins over both.
  const bool dofDepth = dof_ && blur_ <= 0.001f && dofPipeline_ != VK_NULL_HANDLE &&
                        ctx_->depthSampleable();
  if (dofDepth) {
    if (auto r = bindDofTarget(target, frame); !r.has_value()) return r;
  }
  const float blurStrength =
      blur_ > 0.001f
          ? blur_
          : (dof_ && !dofDepth ? std::clamp(dof_->fallback, 0.0f, 1.0f) : 0.0f);

  // The effective scene format for this whole recording (ADR-0025): requested and
  // supported. The background callback reads the same answer through `hdrScene()`.
  const bool hdr = hdrScene();
  const float bloomStrength = hdr ? theme_.bloomStrength * bloomScale_ : 0.0f;
  if (hdr) {
    if (auto r = post_.prepare(target.width(), target.height(), frame, bloomStrength > 0);
        !r.has_value())
      return r;
  }
  const VkPipeline scenePipeline = hdr ? hdrPipeline_ : pipeline_;
  const VkPipeline blendPipeline = hdr ? hdrBlendPipeline_ : surfaceBlendPipeline_;
  const VkPipeline adjacentPipeline = hdr ? hdrAdjacentPipeline_ : adjacentPipeline_;
  const VkPipeline backdropPipeline = hdr ? hdrBackdropPipeline_ : backdropPipeline_;

  const BoardRect board = boardRect.valid()
                              ? boardRect
                              : BoardRect{0, 0, static_cast<float>(target.width()),
                                          static_cast<float>(target.height())};
  PushConstants push{};
  push.viewProj = (options_.labMode ? camera : camera.withNearClip(options_.nearClip))
                      .viewProj(board.width / board.height);
  const view::Vec3 eye = camera.eye();
  push.eyePos[0] = eye.x;
  push.eyePos[1] = eye.y;
  push.eyePos[2] = eye.z;
  push.material[0] = theme_.ember.r;
  push.material[1] = theme_.ember.g;
  push.material[2] = theme_.ember.b;
  push.visual[0] = static_cast<float>(std::fmod(visualTime_, 120.0));
  // The one shared presentation intensity (M23.9 F) and the glitch schedule's modulus.
  push.visual[1] = std::clamp(options_.presentationIntensity, 0.0f, 1.0f);
  push.visual[2] = glitchModulus(set.panelCells);
  // Selects the HDR emission gain in board.frag; the legacy path keeps its own look.
  push.visual[3] = hdr ? 1.0f : 0.0f;

  // The light the board spills into the room (M23.9 B): centred on where the board
  // actually lands on screen. Only the LED theme has an emitting board; other themes keep
  // their plain clear colour.
  const bool emits = view::gameScreenHasStars(theme_);
  BoardGlow glow;
  if (emits) {
    std::vector<std::array<float, 3>> points;
    constexpr std::size_t kMaxPoints = 4096;
    const auto& cells = set.batches[static_cast<std::size_t>(Archetype::Cell)];
    const std::size_t stride = std::max<std::size_t>(1, cells.count / kMaxPoints + 1);
    for (std::size_t i = 0; i < cells.count; i += stride) {
      const Instance& in = set.instances[cells.first + i];
      if (static_cast<int>(in.material) == 7)
        points.push_back({in.center[0], in.center[1], in.center[2]});
    }
    const std::size_t vstride =
        std::max<std::size_t>(1, set.surfaceVertices.size() / kMaxPoints + 1);
    for (std::size_t i = 0; i < set.surfaceVertices.size(); i += vstride) {
      const auto& pos = set.surfaceVertices[i].pos;
      points.push_back({pos[0], pos[1], pos[2]});
    }
    glow = projectBoardGlow(
        points, push.viewProj, {board.x, board.y, board.width, board.height},
        static_cast<float>(target.width()), static_cast<float>(target.height()));
  }

  {
    const auto barrier = [&](VkImage image, VkImageAspectFlags aspectMask,
                             VkImageLayout from, VkImageLayout to,
                             VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                             VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
      VkImageMemoryBarrier2 b{};
      b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
      b.srcStageMask = srcStage;
      b.srcAccessMask = srcAccess;
      b.dstStageMask = dstStage;
      b.dstAccessMask = dstAccess;
      b.oldLayout = from;
      b.newLayout = to;
      b.image = image;
      b.subresourceRange = {aspectMask, 0, 1, 0, 1};
      VkDependencyInfo dep{};
      dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
      dep.imageMemoryBarrierCount = 1;
      dep.pImageMemoryBarriers = &b;
      vkCmdPipelineBarrier2(cmd, &dep);
    };

    // The resolved colour is an attachment too - the multisample resolve writes it - so
    // it needs the layout transition whether or not MSAA is on.
    // With post the scene resolves into the float image instead; the target's own colour
    // image is first written by the composite pass.
    const VkImage resolveImage = hdr ? post_.sceneImage(frame) : target.colorImage();
    const VkImage msaaImage = hdr ? post_.msaaImage(frame) : target.msaaColorImage();
    barrier(resolveImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
            0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    if (OffscreenTarget::msaaEnabled()) {
      barrier(msaaImage, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
              VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0,
              VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    }
    barrier(target.depthImage(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
            0, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);

    VkRenderingAttachmentInfo color{};
    color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color.imageView = hdr ? post_.msaaView(frame) : target.msaaColorView();
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.clearValue.color = {{theme_.ink.r, theme_.ink.g, theme_.ink.b, 1.0f}};
    if (OffscreenTarget::msaaEnabled()) {
      // Resolve the multisampled attachment into the one-sample image the blur and
      // readPixels expect, at the end of this pass.
      color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
      color.resolveImageView = hdr ? post_.sceneView(frame) : target.colorView();
      color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }

    VkRenderingAttachmentInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depth.imageView = target.depthView();
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp =
        dofDepth ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.clearValue.depthStencil = {1.0f, 0};

    VkRenderingInfo ri{};
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea = {{0, 0}, {target.width(), target.height()}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &color;
    ri.pDepthAttachment = &depth;

    // The full frame, used both by the ambient background drawn first and by the late
    // overlay pass: both cover the whole target, while the board itself is confined to
    // `board`.
    const VkViewport full{0,
                          0,
                          static_cast<float>(target.width()),
                          static_cast<float>(target.height()),
                          0.0f,
                          1.0f};
    const VkRect2D fullScissor{{0, 0}, {target.width(), target.height()}};

    vkCmdBeginRendering(cmd, &ri);
    const bool horizon = options_.lucidHorizon > 0.0f && !camera.orthographic;
    if (!options_.labMode && (glow.valid || horizon) &&
        backdropPipeline != VK_NULL_HANDLE) {
      vkCmdSetViewport(cmd, 0, 1, &full);
      vkCmdSetScissor(cmd, 0, 1, &fullScissor);
      BackdropPush bp{};
      const view::Rgba lit = theme_.boardLight;
      // The emission colour: the board's own light, lifted off the room's black.
      bp.inner[0] = theme_.ink.r + lit.r * 0.80f + theme_.ember.r * 0.035f;
      bp.inner[1] = theme_.ink.g + lit.g * 0.80f + theme_.ember.g * 0.035f;
      bp.inner[2] = theme_.ink.b + lit.b * 0.80f + theme_.ember.b * 0.035f;
      bp.inner[3] = hdr ? 0.0f : 1.0f;  // HDR gets dither once, in the composite
      toFloat4(theme_.ink, bp.outer);
      bp.params[0] = glow.cx;
      bp.params[1] = glow.cy;
      bp.params[2] = camera.orthographic ? 0.0f : 1.0f;
      bp.board[0] = glow.hx;
      bp.board[1] = glow.hy;
      // Boot ramps the room's glow up with the board (M23.10 section 3).
      const float ramp = std::clamp(set.fxGlobals.backdrop, 0.0f, 1.0f);
      for (int c = 0; c < 3; ++c)
        bp.inner[c] = bp.outer[c] + (bp.inner[c] - bp.outer[c]) * ramp;
      bp.board[2] = 0.45f * ramp;
      bp.board[3] = push.visual[1];
      // The corner falloff moves into the composite when post is on, so it is applied
      // once and reaches the board's geometry too.
      if (hdr) bp.params[3] = 0.0f;
      view::Vec3 f, r, u;
      camera.basis(f, r, u);
      bp.right[0] = r.x;
      bp.right[1] = r.y;
      bp.right[2] = r.z;
      bp.right[3] = std::tan(camera.fovY * 0.5f);
      bp.up[0] = u.x;
      bp.up[1] = u.y;
      bp.up[2] = u.z;
      bp.up[3] = board.width / board.height;
      bp.fwd[0] = f.x;
      bp.fwd[1] = f.y;
      bp.fwd[2] = f.z;
      bp.fwd[3] = push.visual[0];
      const float tw = static_cast<float>(target.width());
      const float th = static_cast<float>(target.height());
      bp.map[0] = 2.0f * tw / board.width;
      bp.map[1] = -2.0f * board.x / board.width - 1.0f;
      bp.map[2] = 2.0f * th / board.height;
      bp.map[3] = -2.0f * board.y / board.height - 1.0f;
      if (horizon) {
        // M25.5: the implant's space, lit in its synaptic hue.
        const view::Rgba synaptic = theme_.implantDeep;
        const view::Rgba sky = mix(theme_.ink, view::Rgba::hex(0x0B0A1A), 0.7f);
        bp.inner[0] = synaptic.r;
        bp.inner[1] = synaptic.g;
        bp.inner[2] = synaptic.b;
        toFloat4(sky, bp.outer);
        const view::Vec3 eyeAt = camera.eye();
        bp.params[0] = eyeAt.x;
        bp.params[1] = eyeAt.y;
        bp.params[2] = 2.0f;
        bp.board[0] = 8.0f;  // a grid line every eight cells
        bp.board[2] = eyeAt.z - options_.lucidFloorZ;
        bp.board[3] = std::clamp(options_.lucidHorizon, 0.0f, 1.0f);
      }
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, backdropPipeline);
      vkCmdPushConstants(cmd, backdropLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                         sizeof(BackdropPush), &bp);
      vkCmdDraw(cmd, 3, 1, 0, 0);
    }
    // Whatever is already out there is painted before the board, not over it. The ambient
    // field lands in the same pass, ahead of the board's own viewport and draws, so the
    // board's opaque geometry simply covers it where the board actually sits.
    if (background) {
      vkCmdSetViewport(cmd, 0, 1, &full);
      vkCmdSetScissor(cmd, 0, 1, &fullScissor);
      background(cmd);
    }
    // The board gets its own viewport - the area the interface leaves free - while the
    // overlay is drawn across the whole frame.
    VkViewport boardViewport{board.x, board.y, board.width, board.height, 0.0f, 1.0f};
    VkRect2D boardScissor{
        {static_cast<std::int32_t>(board.x), static_cast<std::int32_t>(board.y)},
        {static_cast<std::uint32_t>(board.width),
         static_cast<std::uint32_t>(board.height)}};
    vkCmdSetViewport(cmd, 0, 1, &boardViewport);
    vkCmdSetScissor(cmd, 0, 1, &boardScissor);
    // The effect records: bound after the background callback, which may have bound
    // layouts of its own.
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1,
                            &fxSets_[frame], 0, nullptr);

    // The shape view's icon-faced pucks (M17.25): one option for the whole frame, because
    // every surface piece switches together. Scoped to the surface path - the flat board
    // and the ordinary solid board keep the sculptural meshes whatever the setting says.
    const bool cylinderPieces = options_.shapePieceCylinders && options_.surface &&
                                !options_.flat && !set.surfaceIndices.empty();
    struct GlassDraw {
      float distanceSquared;
      MeshRange range;
      std::uint32_t instance;
    };
    std::vector<GlassDraw> glassDraws;
    if (!set.instances.empty() || set.standbyLed || !set.lab.empty() ||
        !set.holo.empty() || !set.holoTokens.empty()) {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, scenePipeline);
      vkCmdPushConstants(cmd, layout_,
                         VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                         sizeof(PushConstants), &push);
      const VkDeviceSize zero = 0;
      vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer_, &zero);
      vkCmdBindVertexBuffers(cmd, 1, 1, &instanceBuffer_[frame], &zero);
      vkCmdBindIndexBuffer(cmd, indexBuffer_, 0, VK_INDEX_TYPE_UINT16);
      // M27 item 2: a lab part of glass leaves the opaque pass (a batch is drawn as runs
      // either side of it) and, when it is see-through, is drawn after it, blended, far
      // to near. With `labGlass` 0 every batch is one draw, exactly as before.
      const auto drawLab = [&](const MeshRange& range, const InstanceSet::Batch& batch) {
        if (!batch.count) return;
        const std::uint32_t base = static_cast<std::uint32_t>(labBase) + batch.first;
        if (options_.labGlass == 0) {
          vkCmdDrawIndexed(cmd, range.indexCount, batch.count, range.firstIndex,
                           range.vertexOffset, base);
          return;
        }
        std::uint32_t runStart = 0;
        for (std::uint32_t k = 0; k <= batch.count; ++k) {
          const bool glass =
              k < batch.count && set.lab[batch.first + k].material == kLabGlassMaterial;
          if (k < batch.count && !glass) continue;
          if (k > runStart)
            vkCmdDrawIndexed(cmd, range.indexCount, k - runStart, range.firstIndex,
                             range.vertexOffset, base + runStart);
          runStart = k + 1;
          if (glass && options_.labGlass == 1) {
            const Instance& inst = set.lab[batch.first + k];
            const view::Vec3 d{inst.center[0] - eye.x, inst.center[1] - eye.y,
                               inst.center[2] - eye.z};
            glassDraws.push_back({view::dot(d, d), range, base + k});
          }
        }
      };
      for (std::size_t s = 0; s < set.labBatches.size(); ++s) {
        const auto& range =
            s < static_cast<std::size_t>(LabShape::Count)
                ? meshes_.labRanges[s]
                : meshes_.ranges[static_cast<std::size_t>(Archetype::Cell)];
        drawLab(range, set.labBatches[s]);
      }
      for (std::size_t s = 0; s < set.labFileBatches.size(); ++s)
        drawLab(meshes_.fileRanges.at(s), set.labFileBatches[s]);
      if (!set.holo.empty()) {
        const auto& mesh = meshes_.labRanges[static_cast<std::size_t>(LabShape::Box)];
        vkCmdDrawIndexed(cmd, mesh.indexCount,
                         static_cast<std::uint32_t>(set.holo.size()), mesh.firstIndex,
                         mesh.vertexOffset, static_cast<std::uint32_t>(holoBase));
      }
      for (std::size_t s = 0; s < set.holoTokenBatches.size(); ++s) {
        const auto& batch = set.holoTokenBatches[s];
        const auto& mesh = meshes_.ranges[s];
        if (batch.count)
          vkCmdDrawIndexed(cmd, mesh.indexCount, batch.count, mesh.firstIndex,
                           mesh.vertexOffset,
                           static_cast<std::uint32_t>(holoTokenBase) + batch.first);
      }
      // One draw per shape, not per piece: eight calls for any board of any size.
      for (std::size_t s = 0; s < set.batches.size(); ++s) {
        const auto& batch = set.batches[s];
        if (batch.count == 0) continue;
        // M17.26: the puck board is a token disc under an icon decal. The disc is the
        // neutral furniture colour, drawn first from `discRanges`; the icon follows from
        // `cylinderRanges`. Every other board has `discCounts` zero and stays exactly one
        // draw with the sculptural mesh - which is what keeps the flourish's blood flash
        // (a Cell, with no disc) on its ordinary mesh too.
        const std::uint32_t discs =
            cylinderPieces ? std::min(set.discCounts[s], batch.count) : 0u;
        if (discs > 0) {
          const MeshRange& dr = meshes_.discRanges[s];
          if (dr.indexCount > 0) {
            vkCmdDrawIndexed(cmd, dr.indexCount, discs, dr.firstIndex, dr.vertexOffset,
                             batch.first);
          }
        }
        const std::uint32_t icons = batch.count - discs;
        if (icons > 0 && discs > 0) {
          const MeshRange& ir = meshes_.cylinderRanges[s];
          if (ir.indexCount > 0) {
            vkCmdDrawIndexed(cmd, ir.indexCount, icons, ir.firstIndex, ir.vertexOffset,
                             batch.first + discs);
          }
        } else if (icons > 0) {
          // M28: coarsest level first, in the order the partition laid them out.
          std::uint32_t first = batch.first;
          for (int lod = kPieceLods - 1; lod >= 0; --lod) {
            const std::uint32_t n = opaqueLods[s][static_cast<std::size_t>(lod)];
            if (n == 0) continue;
            const MeshRange& ir = lod == 0 ? opaqueBoardRange(meshes_, s, options_, set)
                                           : meshes_.lodRange(s, lod);
            if (ir.indexCount > 0)
              vkCmdDrawIndexed(cmd, ir.indexCount, n, ir.firstIndex, ir.vertexOffset,
                               first);
            first += n;
          }
        }
      }
      if (set.standbyLed) {
        const auto& mesh = meshes_.ranges[static_cast<std::size_t>(Archetype::Cell)];
        vkCmdDrawIndexed(cmd, mesh.indexCount, 1, mesh.firstIndex, mesh.vertexOffset,
                         static_cast<std::uint32_t>(standbyBase));
      }
      // And one more for the geometry view's board, which is a mesh rather than a shape
      // repeated: the same pipeline, a different vertex buffer, one identity instance.
      // A ghosted board takes the blended pipeline instead - depth writes off, so the far
      // side blends over the near one (M17.10).
      if (!set.surfaceIndices.empty()) {
        vkCmdBindPipeline(
            cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
            surfaceOpacity(theme_, options_) < 0.99f ? blendPipeline : scenePipeline);
        vkCmdBindVertexBuffers(cmd, 0, 1, &surfaceVertexBuffer_[frame], &zero);
        vkCmdBindIndexBuffer(cmd, surfaceIndexBuffer_[frame], 0, VK_INDEX_TYPE_UINT32);
        if (set.surfaceDraws.empty()) {
          vkCmdDrawIndexed(cmd, static_cast<std::uint32_t>(set.surfaceIndices.size()), 1,
                           0, 0, set.surfaceInstance);
        } else {
          for (const auto& d : set.surfaceDraws) {
            if (d.indexCount == 0) continue;
            if (d.blend)
              vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blendPipeline);
            vkCmdDrawIndexed(cmd, d.indexCount, 1, d.firstIndex, 0, d.instance);
          }
        }
      }
    }
    // M27 item 2: the lab's glass, blended over the opaque room, far to near so one pane
    // shows through another; depth-tested, writing none. The other blended layers (the
    // beam, the tiled copies) write no depth either, so the glass is interleaved with
    // them by distance from the eye (review fix 4): a pane farther than a layer is drawn
    // under it, a nearer one over it. A layer's distance is that of its nearest instance.
    std::stable_sort(glassDraws.begin(), glassDraws.end(),
                     [](const GlassDraw& a, const GlassDraw& b) {
                       return a.distanceSquared > b.distanceSquared;
                     });
    std::vector<float> glassDistances;
    glassDistances.reserve(glassDraws.size());
    for (const GlassDraw& g : glassDraws) glassDistances.push_back(g.distanceSquared);
    std::size_t glassNext = 0;
    const auto flushGlass = [&](float limitSquared) {
      const std::size_t glassEnd = glassRunEnd(glassDistances, glassNext, limitSquared);
      if (glassEnd == glassNext) return;
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blendPipeline);
      vkCmdPushConstants(cmd, layout_,
                         VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                         sizeof(PushConstants), &push);
      const VkDeviceSize zero = 0;
      vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer_, &zero);
      vkCmdBindVertexBuffers(cmd, 1, 1, &instanceBuffer_[frame], &zero);
      vkCmdBindIndexBuffer(cmd, indexBuffer_, 0, VK_INDEX_TYPE_UINT16);
      for (; glassNext < glassEnd; ++glassNext) {
        const GlassDraw& g = glassDraws[glassNext];
        vkCmdDrawIndexed(cmd, g.range.indexCount, 1, g.range.firstIndex,
                         g.range.vertexOffset, g.instance);
      }
    };
    const auto nearestSquared = [&](const std::vector<Instance>& layer) {
      float best = std::numeric_limits<float>::max();
      for (const Instance& inst : layer) {
        const view::Vec3 d{inst.center[0] - eye.x, inst.center[1] - eye.y,
                           inst.center[2] - eye.z};
        best = std::min(best, view::dot(d, d));
      }
      return best;
    };
    if (!glassDraws.empty() && !set.holoBeam.empty())
      flushGlass(nearestSquared(set.holoBeam));
    // The projector beam is translucent, depth-tested against the opaque room.
    if (!set.holoBeam.empty()) {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blendPipeline);
      vkCmdPushConstants(cmd, layout_,
                         VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                         sizeof(PushConstants), &push);
      const VkDeviceSize zero = 0;
      vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer_, &zero);
      vkCmdBindVertexBuffers(cmd, 1, 1, &instanceBuffer_[frame], &zero);
      vkCmdBindIndexBuffer(cmd, indexBuffer_, 0, VK_INDEX_TYPE_UINT16);
      const auto& mesh = meshes_.labRanges[static_cast<std::size_t>(LabShape::Cylinder)];
      vkCmdDrawIndexed(cmd, mesh.indexCount,
                       static_cast<std::uint32_t>(set.holoBeam.size()), mesh.firstIndex,
                       mesh.vertexOffset, static_cast<std::uint32_t>(holoBeamBase));
    }
    // The tesseract scaffold (M17.12 part D), blended so it reads as a wire: depth-tested
    // against the board but writing no depth, so an edge behind the patches is hidden and
    // one in front lays over them. Drawn before the shadows, which belong under pieces.
    if (!set.scaffold.empty()) {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blendPipeline);
      vkCmdPushConstants(cmd, layout_,
                         VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                         sizeof(PushConstants), &push);
      const VkDeviceSize zero = 0;
      vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer_, &zero);
      vkCmdBindVertexBuffers(cmd, 1, 1, &instanceBuffer_[frame], &zero);
      vkCmdBindIndexBuffer(cmd, indexBuffer_, 0, VK_INDEX_TYPE_UINT16);
      const std::uint32_t base = static_cast<std::uint32_t>(scaffoldBase);
      for (std::size_t s = 0; s < set.scaffoldBatches.size(); ++s) {
        const auto& batch = set.scaffoldBatches[s];
        if (batch.count == 0) continue;
        const MeshRange& range = meshes_.ranges[s];
        vkCmdDrawIndexed(cmd, range.indexCount, batch.count, range.firstIndex,
                         range.vertexOffset, base + batch.first);
      }
    }
    // The tiled view's copies (M22.2), blended: farthest ring first within each batch,
    // depth-tested against the opaque centre and writing none, so a far ring never hides
    // a nearer one. The same meshes as the opaque board (a VR cell is the light sheet).
    if (!set.adjacent.empty()) {
      if (!glassDraws.empty()) flushGlass(nearestSquared(set.adjacent));
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, adjacentPipeline);
      vkCmdPushConstants(cmd, layout_,
                         VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                         sizeof(PushConstants), &push);
      const VkDeviceSize zero = 0;
      vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer_, &zero);
      vkCmdBindVertexBuffers(cmd, 1, 1, &instanceBuffer_[frame], &zero);
      vkCmdBindIndexBuffer(cmd, indexBuffer_, 0, VK_INDEX_TYPE_UINT16);
      const std::uint32_t base = static_cast<std::uint32_t>(adjacentBase);
      for (std::size_t s = 0; s < set.adjacentBatches.size(); ++s) {
        const auto& batch = set.adjacentBatches[s];
        if (batch.count == 0) continue;
        std::uint32_t first = base + batch.first;
        for (int lod = kPieceLods - 1; lod >= 0; --lod) {
          const std::uint32_t n = adjacentLods[s][static_cast<std::size_t>(lod)];
          if (n == 0) continue;
          const MeshRange& range = lod == 0 ? opaqueBoardRange(meshes_, s, options_, set)
                                            : meshes_.lodRange(s, lod);
          vkCmdDrawIndexed(cmd, range.indexCount, n, range.firstIndex, range.vertexOffset,
                           first);
          first += n;
        }
      }
    }
    flushGlass(-1.0f);  // the panes nearer than every other blended layer
    // The contact shadows (M18.2), blended like the flourish: a soft decal under each
    // occupied cell. Depth writes are off but the test stays on, so a piece in front of a
    // shadow still hides it. Drawn before the flourish, which belongs on top.
    if (!set.shadows.empty()) {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blendPipeline);
      vkCmdPushConstants(cmd, layout_,
                         VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                         sizeof(PushConstants), &push);
      const VkDeviceSize zero = 0;
      vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer_, &zero);
      vkCmdBindVertexBuffers(cmd, 1, 1, &instanceBuffer_[frame], &zero);
      vkCmdBindIndexBuffer(cmd, indexBuffer_, 0, VK_INDEX_TYPE_UINT16);
      const std::uint32_t base = static_cast<std::uint32_t>(shadowBase);
      for (std::size_t s = 0; s < set.shadowBatches.size(); ++s) {
        const auto& batch = set.shadowBatches[s];
        if (batch.count == 0) continue;
        const MeshRange& range = meshes_.ranges[s];
        vkCmdDrawIndexed(cmd, range.indexCount, batch.count, range.firstIndex,
                         range.vertexOffset, base + batch.first);
      }
    }
    // The capture flourish (M18.1), last and blended: alpha is the fade, so it cannot
    // ride the opaque per-shape batches above. Depth writes are off but the test stays
    // on, so a fading piece is still hidden by whatever is in front of it.
    if (!set.flourish.empty()) {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blendPipeline);
      vkCmdPushConstants(cmd, layout_,
                         VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                         sizeof(PushConstants), &push);
      const VkDeviceSize zero = 0;
      vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer_, &zero);
      vkCmdBindVertexBuffers(cmd, 1, 1, &instanceBuffer_[frame], &zero);
      vkCmdBindIndexBuffer(cmd, indexBuffer_, 0, VK_INDEX_TYPE_UINT16);
      const std::uint32_t base = static_cast<std::uint32_t>(set.instances.size());
      for (std::size_t s = 0; s < set.flourishBatches.size(); ++s) {
        const auto& batch = set.flourishBatches[s];
        if (batch.count == 0) continue;
        // The captured piece flourishes in whatever style the board is drawn in, so on a
        // puck board it is a shrinking token disc under a shrinking icon decal (M17.25,
        // M17.26) rather than a mismatched sculpt.
        const std::uint32_t discs =
            cylinderPieces ? std::min(set.flourishDiscCounts[s], batch.count) : 0u;
        if (discs > 0) {
          const MeshRange& dr = meshes_.discRanges[s];
          if (dr.indexCount > 0) {
            vkCmdDrawIndexed(cmd, dr.indexCount, discs, dr.firstIndex, dr.vertexOffset,
                             base + batch.first);
          }
        }
        const std::uint32_t icons = batch.count - discs;
        if (icons > 0) {
          const MeshRange& ir = discs > 0 ? meshes_.cylinderRanges[s] : meshes_.ranges[s];
          if (ir.indexCount > 0) {
            vkCmdDrawIndexed(cmd, ir.indexCount, icons, ir.firstIndex, ir.vertexOffset,
                             base + batch.first + discs);
          }
        }
      }
    }
    vkCmdEndRendering(cmd);

    // Bloom, tone map, vignette and grain: the float scene becomes the target's colour,
    // left as an attachment exactly as the legacy resolve leaves it.
    if (hdr) {
      post_.record(cmd, target, theme_, bloomStrength, push.visual[1], visualTime_, frame,
                   wake_ ? &*wake_ : nullptr);
    }

    // Defocus, in two separable passes that ping-pong between the target's two colour
    // images and therefore leave the result back in the first one. Skipped entirely when
    // nothing is out of focus, so a game in play pays for none of this.
    if (blurStrength > 0.001f) {
      const auto blurPass = [&](VkImageView into, VkDescriptorSet from, float dx,
                                float dy) {
        VkRenderingAttachmentInfo att{};
        att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        att.imageView = into;
        att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo info{};
        info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        info.renderArea = fullScissor;
        info.layerCount = 1;
        info.colorAttachmentCount = 1;
        info.pColorAttachments = &att;

        BlurPush bp{};
        bp.direction[0] = dx;
        bp.direction[1] = dy;
        bp.strength = std::clamp(blurStrength, 0.0f, 1.0f);
        // Only the second pass dims: doing it in both would square the effect.
        bp.dim = dy != 0.0f ? 0.22f * bp.strength : 0.0f;
        toFloat4(theme_.ink, bp.ground);

        vkCmdBeginRendering(cmd, &info);
        vkCmdSetViewport(cmd, 0, 1, &full);
        vkCmdSetScissor(cmd, 0, 1, &fullScissor);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blurPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blurLayout_, 0, 1,
                                &from, 0, nullptr);
        vkCmdPushConstants(cmd, blurLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(BlurPush), &bp);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
      };

      // Across, into the scratch image.
      barrier(target.colorImage(), VK_IMAGE_ASPECT_COLOR_BIT,
              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
              VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
              VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
      barrier(target.scratchImage(), VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
              VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0,
              VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
      const float radius = 2.6f;
      blurPass(target.scratchView(), blurFromColor_[frame],
               radius / static_cast<float>(target.width()), 0.0f);

      // And down, back into the image everything else expects to find the frame in.
      barrier(target.scratchImage(), VK_IMAGE_ASPECT_COLOR_BIT,
              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
              VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
              VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
      barrier(target.colorImage(), VK_IMAGE_ASPECT_COLOR_BIT,
              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
              VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
              VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
      blurPass(target.colorView(), blurFromScratch_[frame], 0.0f,
               radius / static_cast<float>(target.height()));
    }

    // Depth of field: across into the scratch image, then down back into the colour.
    if (dofDepth) {
      const float nearZ =
          options_.labMode ? camera.nearZ : std::max(camera.nearZ, options_.nearClip);
      const auto dofPass = [&](VkImageView into, VkDescriptorSet from, float dx,
                               float dy) {
        VkRenderingAttachmentInfo att{};
        att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        att.imageView = into;
        att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo info{};
        info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        info.renderArea = fullScissor;
        info.layerCount = 1;
        info.colorAttachmentCount = 1;
        info.pColorAttachments = &att;
        DofPush dp{};
        dp.direction[0] = dx;
        dp.direction[1] = dy;
        dp.focus = dof_->focus;
        dp.cocScale = dof_->cocScale;
        dp.maxPx = dof_->maxPx;
        dp.nearZ = nearZ;
        dp.farZ = camera.farZ;
        dp.floorPx = dof_->floorPx;
        dp.spot[0] = dof_->spot[0];
        dp.spot[1] = dof_->spot[1];
        dp.spotRadius = dof_->spotRadius;
        dp.spotFeather = dof_->spotFeather;
        dp.spotFraction = dof_->spotFraction;
        vkCmdBeginRendering(cmd, &info);
        vkCmdSetViewport(cmd, 0, 1, &full);
        vkCmdSetScissor(cmd, 0, 1, &fullScissor);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, dofPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, dofLayout_, 0, 1,
                                &from, 0, nullptr);
        vkCmdPushConstants(cmd, dofLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(DofPush), &dp);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
      };
      barrier(target.depthImage(), VK_IMAGE_ASPECT_DEPTH_BIT,
              VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
              VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
              VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
              VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
              VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
      barrier(target.colorImage(), VK_IMAGE_ASPECT_COLOR_BIT,
              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
              VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
              VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
      barrier(target.scratchImage(), VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
              VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0,
              VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
      dofPass(target.scratchView(), dofFromColor_[frame],
              1.0f / static_cast<float>(target.width()), 0.0f);
      barrier(target.scratchImage(), VK_IMAGE_ASPECT_COLOR_BIT,
              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
              VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
              VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
      barrier(target.colorImage(), VK_IMAGE_ASPECT_COLOR_BIT,
              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
              VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
              VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
      dofPass(target.colorView(), dofFromScratch_[frame], 0.0f,
              1.0f / static_cast<float>(target.height()));
    }

    // The interface is drawn last and never blurred: the menu in front of a defocused
    // board is the one thing on screen that has to stay sharp.
    if (overlay && implant_ && implantParams_) {
      if (auto r = implant_->prepare(target.width(), target.height(), frame); !r)
        return r;
      implant_->beginLayer(cmd, frame);
      vkCmdSetViewport(cmd, 0, 1, &full);
      vkCmdSetScissor(cmd, 0, 1, &fullScissor);
      overlay(cmd);
      implant_->endLayer(cmd, frame);
      implant_->composite(cmd, target, *implantParams_, frame);
    } else if (overlay) {
      VkRenderingAttachmentInfo att{};
      att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
      att.imageView = target.colorView();
      att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
      att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      VkRenderingInfo info{};
      info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
      info.renderArea = fullScissor;
      info.layerCount = 1;
      info.colorAttachmentCount = 1;
      info.pColorAttachments = &att;
      vkCmdBeginRendering(cmd, &info);
      vkCmdSetViewport(cmd, 0, 1, &full);
      vkCmdSetScissor(cmd, 0, 1, &fullScissor);
      overlay(cmd);
      vkCmdEndRendering(cmd);
    }
  }
  return {};
}

Result<Image> BoardRenderer::renderToImage(const OffscreenTarget& target,
                                           const view::PositionView& p,
                                           const view::ViewConfig& cfg,
                                           const view::OrbitCamera& camera) {
  const InstanceSet set = buildInstances(p, cfg);
  if (auto r = render(target, set, camera); !r.has_value()) {
    return fail(r.error().code, r.error().message);
  }
  auto pixels = target.readPixels();
  if (!pixels.has_value()) return fail(pixels.error().code, pixels.error().message);
  Image img;
  img.width = target.width();
  img.height = target.height();
  img.rgba = std::move(*pixels);
  return img;
}

BoardRenderer& BoardRenderer::operator=(BoardRenderer&& o) noexcept {
  if (this == &o) return *this;
  std::swap(ctx_, o.ctx_);
  std::swap(colorFormat_, o.colorFormat_);
  std::swap(theme_, o.theme_);
  std::swap(options_, o.options_);
  std::swap(visualTime_, o.visualTime_);
  std::swap(meshes_, o.meshes_);
  std::swap(customSlot_, o.customSlot_);
  std::swap(bodiesSig_, o.bodiesSig_);
  std::swap(figurines_, o.figurines_);
  std::swap(useFigurines_, o.useFigurines_);
  std::swap(lodKeys_, o.lodKeys_);
  // M28b review round 1: `create` decides the device's profile before the renderer is
  // moved out of it, and this hand-written move left it behind - every GPU drew the
  // software profile and said so in `--bench-frame`'s "lod software".
  std::swap(deviceLod_, o.deviceLod_);
  std::swap(lodPin_, o.lodPin_);
  std::swap(lastFrom_, o.lastFrom_);
  std::swap(lastTo_, o.lastTo_);
  std::swap(checkCell_, o.checkCell_);
  std::swap(vert_, o.vert_);
  std::swap(frag_, o.frag_);
  std::swap(layout_, o.layout_);
  std::swap(pipeline_, o.pipeline_);
  std::swap(surfaceBlendPipeline_, o.surfaceBlendPipeline_);
  std::swap(adjacentPipeline_, o.adjacentPipeline_);
  std::swap(hdrPipeline_, o.hdrPipeline_);
  std::swap(hdrBlendPipeline_, o.hdrBlendPipeline_);
  std::swap(hdrAdjacentPipeline_, o.hdrAdjacentPipeline_);
  std::swap(hdrBackdropPipeline_, o.hdrBackdropPipeline_);
  std::swap(postEnabled_, o.postEnabled_);
  std::swap(bloomScale_, o.bloomScale_);
  std::swap(post_, o.post_);
  std::swap(wake_, o.wake_);
  std::swap(implant_, o.implant_);
  std::swap(implantParams_, o.implantParams_);
  std::swap(postUnavailable_, o.postUnavailable_);
  std::swap(blurVert_, o.blurVert_);
  std::swap(blurFrag_, o.blurFrag_);
  std::swap(blurLayout_, o.blurLayout_);
  std::swap(blurPipeline_, o.blurPipeline_);
  std::swap(blurSetLayout_, o.blurSetLayout_);
  std::swap(blurPool_, o.blurPool_);
  std::swap(blurSampler_, o.blurSampler_);
  std::swap(blurFromColor_, o.blurFromColor_);
  std::swap(blurFromScratch_, o.blurFromScratch_);
  std::swap(blurBoundColor_, o.blurBoundColor_);
  std::swap(blur_, o.blur_);
  std::swap(dofFrag_, o.dofFrag_);
  std::swap(dofLayout_, o.dofLayout_);
  std::swap(dofPipeline_, o.dofPipeline_);
  std::swap(dofSetLayout_, o.dofSetLayout_);
  std::swap(dofPool_, o.dofPool_);
  std::swap(dofFromColor_, o.dofFromColor_);
  std::swap(dofFromScratch_, o.dofFromScratch_);
  std::swap(dofBoundColor_, o.dofBoundColor_);
  std::swap(dofBoundDepth_, o.dofBoundDepth_);
  std::swap(dof_, o.dof_);
  std::swap(labMeshes_, o.labMeshes_);
  std::swap(backdropVert_, o.backdropVert_);
  std::swap(backdropFrag_, o.backdropFrag_);
  std::swap(backdropLayout_, o.backdropLayout_);
  std::swap(backdropPipeline_, o.backdropPipeline_);
  std::swap(vertexBuffer_, o.vertexBuffer_);
  std::swap(vertexMem_, o.vertexMem_);
  std::swap(indexBuffer_, o.indexBuffer_);
  std::swap(indexMem_, o.indexMem_);
  std::swap(fxSetLayout_, o.fxSetLayout_);
  std::swap(fxPool_, o.fxPool_);
  std::swap(fxSets_, o.fxSets_);
  std::swap(lights_, o.lights_);
  std::swap(lightBuffer_, o.lightBuffer_);
  std::swap(lightMem_, o.lightMem_);
  std::swap(fxBuffer_, o.fxBuffer_);
  std::swap(fxMem_, o.fxMem_);
  std::swap(fxCapacity_, o.fxCapacity_);
  std::swap(instanceBuffer_, o.instanceBuffer_);
  std::swap(instanceMem_, o.instanceMem_);
  std::swap(instanceCapacity_, o.instanceCapacity_);
  std::swap(surfaceVertexBuffer_, o.surfaceVertexBuffer_);
  std::swap(surfaceVertexMem_, o.surfaceVertexMem_);
  std::swap(surfaceVertexCapacity_, o.surfaceVertexCapacity_);
  std::swap(surfaceIndexBuffer_, o.surfaceIndexBuffer_);
  std::swap(surfaceIndexMem_, o.surfaceIndexMem_);
  std::swap(surfaceIndexCapacity_, o.surfaceIndexCapacity_);
  return *this;
}

BoardRenderer::~BoardRenderer() {
  if (ctx_ == nullptr || ctx_->device() == VK_NULL_HANDLE) return;
  const VkDevice d = ctx_->device();
  if (pipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(d, pipeline_, nullptr);
  if (surfaceBlendPipeline_ != VK_NULL_HANDLE)
    vkDestroyPipeline(d, surfaceBlendPipeline_, nullptr);
  if (adjacentPipeline_ != VK_NULL_HANDLE)
    vkDestroyPipeline(d, adjacentPipeline_, nullptr);
  if (hdrAdjacentPipeline_ != VK_NULL_HANDLE)
    vkDestroyPipeline(d, hdrAdjacentPipeline_, nullptr);
  for (VkPipeline hp : {hdrPipeline_, hdrBlendPipeline_, hdrBackdropPipeline_})
    if (hp != VK_NULL_HANDLE) vkDestroyPipeline(d, hp, nullptr);
  if (layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, layout_, nullptr);
  if (fxPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(d, fxPool_, nullptr);
  if (fxSetLayout_ != VK_NULL_HANDLE)
    vkDestroyDescriptorSetLayout(d, fxSetLayout_, nullptr);
  if (backdropPipeline_ != VK_NULL_HANDLE)
    vkDestroyPipeline(d, backdropPipeline_, nullptr);
  if (backdropLayout_ != VK_NULL_HANDLE)
    vkDestroyPipelineLayout(d, backdropLayout_, nullptr);
  if (blurPipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(d, blurPipeline_, nullptr);
  if (blurLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, blurLayout_, nullptr);
  if (blurPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(d, blurPool_, nullptr);
  if (blurSetLayout_ != VK_NULL_HANDLE)
    vkDestroyDescriptorSetLayout(d, blurSetLayout_, nullptr);
  if (blurSampler_ != VK_NULL_HANDLE) vkDestroySampler(d, blurSampler_, nullptr);
  if (blurVert_ != VK_NULL_HANDLE) vkDestroyShaderModule(d, blurVert_, nullptr);
  if (blurFrag_ != VK_NULL_HANDLE) vkDestroyShaderModule(d, blurFrag_, nullptr);
  if (dofPipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(d, dofPipeline_, nullptr);
  if (dofLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, dofLayout_, nullptr);
  if (dofPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(d, dofPool_, nullptr);
  if (dofSetLayout_ != VK_NULL_HANDLE)
    vkDestroyDescriptorSetLayout(d, dofSetLayout_, nullptr);
  if (dofFrag_ != VK_NULL_HANDLE) vkDestroyShaderModule(d, dofFrag_, nullptr);
  if (backdropVert_ != VK_NULL_HANDLE) vkDestroyShaderModule(d, backdropVert_, nullptr);
  if (backdropFrag_ != VK_NULL_HANDLE) vkDestroyShaderModule(d, backdropFrag_, nullptr);
  if (vert_ != VK_NULL_HANDLE) vkDestroyShaderModule(d, vert_, nullptr);
  if (frag_ != VK_NULL_HANDLE) vkDestroyShaderModule(d, frag_, nullptr);
  const auto destroyBuffer = [&](VkBuffer buf, VkDeviceMemory mem) {
    if (buf != VK_NULL_HANDLE) vkDestroyBuffer(d, buf, nullptr);
    if (mem != VK_NULL_HANDLE) vkFreeMemory(d, mem, nullptr);
  };
  destroyBuffer(vertexBuffer_, vertexMem_);
  destroyBuffer(indexBuffer_, indexMem_);
  for (std::uint32_t f = 0; f < kFramesInFlight; ++f) {
    destroyBuffer(instanceBuffer_[f], instanceMem_[f]);
    destroyBuffer(fxBuffer_[f], fxMem_[f]);
    destroyBuffer(lightBuffer_[f], lightMem_[f]);
    destroyBuffer(surfaceVertexBuffer_[f], surfaceVertexMem_[f]);
    destroyBuffer(surfaceIndexBuffer_[f], surfaceIndexMem_[f]);
  }
}

}  // namespace cb::render
