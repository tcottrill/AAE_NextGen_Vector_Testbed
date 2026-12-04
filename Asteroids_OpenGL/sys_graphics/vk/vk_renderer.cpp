// -----------------------------------------------------------------------------
// vk_renderer.cpp - The Vulkan frame; see vk_renderer.h for the pipeline.
// Every pass names the GL code it mirrors (emulator.cpp, vector_draw.cpp,
// artwork.cpp, crt_post.cpp). Keep the two in step: a change to one renderer's
// passes, blend modes or shader maths belongs in the other as well.
// Copyright (C) 2026 Tim Cottrill - GNU GPL v3 or later.
// -----------------------------------------------------------------------------
#include "vk_renderer.h"
#include "sys_vk.h"
#include "render_target_vk.h"
#include "sys_window.h"
#include "vector_draw.h"
#include "crt_post.h"
#include "artwork.h"
#include "picture_size.h"
#include "MathUtils.h"
#include "sys_log.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

// ---- Formats (emulator.cpp); sizes in picture_size.h ---------------------------------
const VkFormat kFrameFormat = VK_FORMAT_R8G8B8A8_UNORM;     // GL_RGBA8 FBOs
const VkFormat kStateFormat = VK_FORMAT_R16G16B16A16_SFLOAT; // GL_RGBA16F phosphor / bloom
// With HDR output active the game frame is float too, so
// overdriven dots and additive overlaps keep their values above 1.0.
const VkFormat kFrameFormatHdr = VK_FORMAT_R16G16B16A16_SFLOAT;

VkContext g_vk;
bool s_init = false;
bool s_hdrWanted = false;      // Settings > HDR Output (applied as request "auto")
bool s_swapchainBad = false;   // a recreate failed; retried every frame
uint32_t s_imageIndex = 0;
PFN_vkResetDescriptorPool s_resetDescriptorPool = nullptr;

// ---- Targets ----------------------------------------------------------------------
RenderTargetVK s_gameRT;         // g_gameFbo: the game frame, trilinear, full mip chain
int  s_gameW = PIC_REF_W, s_gameH = PIC_REF_H;   // its size (picture_size.h)
bool s_gameValid = false;        // the game frame holds the current beams
VkFormat s_picFormat = VK_FORMAT_UNDEFINED;   // format s_gameRT and the pipelines drawing into it use
bool s_lastNative = true, s_lastKeepAspect = true;   // the last frame's settings, for sizing in begin_frame

RenderTargetVK s_phosF[2], s_phosS[2];   // crt_post s_phosTex / s_phosSlow ping-pong
int  s_phosCur = 0;
int  s_phosW = 0, s_phosH = 0;   // size the state targets were made at
bool s_phosReady = false;        // targets exist
bool s_phosLive = false;         // state is current (false = clear before use)
unsigned s_phosEpoch = 0;

RenderTargetVK s_bloomDown[4], s_bloomUp[3];
int  s_bloomLW[4], s_bloomLH[4];
RenderTargetVK s_bloomRed[PIC_BLOOM_MAX_REDUCE];   // crt_post s_bloomRed: frame -> level 0
int  s_bloomRW[PIC_BLOOM_MAX_REDUCE], s_bloomRH[PIC_BLOOM_MAX_REDUCE];
int  s_bloomRN = 0;
int  s_bloomSrcW = 0, s_bloomSrcH = 0;   // frame size the reduce chain was made for
bool s_bloomReady = false;

// ---- Textures ---------------------------------------------------------------------
VkTexture s_art[3];              // backdrop, overlay, shot sprite
bool      s_artHave[3] = { false, false, false };
VkTexture s_dummy;               // 1 x 1 black, for samplers a pass does not read

// ---- Pipeline plumbing --------------------------------------------------------------
VkDescriptorSetLayout s_setLayout = VK_NULL_HANDLE;   // 4 combined image samplers
VkPipelineLayout      s_pipeLayout = VK_NULL_HANDLE;  // + 128 bytes of push constants
VkDescriptorPool      s_pools[VkContext::kFramesInFlight] = {};

struct StreamBuf { VkBuffer buf = VK_NULL_HANDLE; VkDeviceMemory mem = VK_NULL_HANDLE; void* map = nullptr; VkDeviceSize size = 0, used = 0; };
StreamBuf s_stream[VkContext::kFramesInFlight];

enum Blend {
	BLEND_NONE,
	BLEND_ALPHA,        // SRC_ALPHA, ONE_MINUS_SRC_ALPHA
	BLEND_SRCA_ONE,     // SRC_ALPHA, ONE
	BLEND_ONE_ONE,      // ONE, ONE
	BLEND_GEL,          // DST_COLOR, SRC_COLOR (2 x gel x picture)
	BLEND_MAX,          // equation MAX
	// Beams into the game frame. The frame's alpha is the shot tag the
	// afterglow pass reads (phos.frag): lines and joins leave it alone,
	// shots add to it, the gel does not write it.
	BLEND_BEAM_ALPHA,   // colour as BLEND_ALPHA, alpha kept
	BLEND_BEAM_ADD,     // colour as BLEND_SRCA_ONE, alpha kept
	BLEND_BEAM_MAX,     // colour as BLEND_MAX, alpha kept
	BLEND_SHOT,         // colour as BLEND_SRCA_ONE, alpha added
};
enum VertexKind { VERT_NONE, VERT_LINE, VERT_POINT };   // BeamLine / BeamJoin+BeamShot

enum PipeId {
	// game frame (RGBA8; RGBA16F with HDR output): beams, then the overlay
	P_LINE_ALPHA, P_LINE_ADD, P_JOIN_ALPHA, P_JOIN_MAX, P_SHOT, P_SHOT_TEX,
	P_OVERLAY,
	// CRT state (RGBA16F)
	P_PHOS, P_BLOOM_PRE, P_BLOOM_DOWN, P_BLOOM_UP, P_BLOOM_REDUCE,
	// window
	P_SC_BACKDROP, P_SC_BLIT, P_SC_ADD, P_SC_CRT, P_SC_CRT_ADD,
	P_COUNT
};
VkPipeline s_pipe[P_COUNT] = {};
VkFormat   s_scFormat = VK_FORMAT_UNDEFINED;   // window pipelines were built for this

struct ShaderSet { VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE; };

// Push constant blocks (match the shaders).
struct BeamPC {
	float proj[16];
	float aa, premult, corePower, bloomPower, bloomIntensity, overdrive, fadeInner, fadeOuter;
	float areaCov, pad;   // area-coverage line edges (vector_draw.h)
};
struct TintPC { float r, g, b, a; };
struct CrtPC { float srcW, srcH, blurH, blurV, hal, halR, contrast, bright, persist, tail, bloomAmt,
               mask, maskPitch, maskOrgX, maskOrgY, maskMax; };
struct PhosPC { float logDecayF, logDecayS, boost, thresh, curve, outSlow, dim, byHue; };
struct PrePC { float persist, tail; };
struct DownPC { float hx, hy; };
struct ReducePC { float qx, qy; };
struct UpPC { float hx, hy, weight, gain, maxv; };

// ---- Helpers ----------------------------------------------------------------------------
bool read_file(const char* path, std::vector<char>& out)
{
	FILE* f = fopen(path, "rb");
	if (!f) return false;
	fseek(f, 0, SEEK_END);
	const long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	out.resize(n > 0 ? (size_t)n : 0);
	const bool ok = n > 0 && fread(out.data(), 1, out.size(), f) == out.size();
	fclose(f);
	return ok;
}

VkShaderModule load_shader(const char* name)
{
	char path[260];
	snprintf(path, sizeof(path), "shaders\\vk\\%s.spv", name);
	std::vector<char> code;
	if (!read_file(path, code) || (code.size() % 4) != 0) {
		LOG_ERROR("Vulkan renderer: shader %s missing or bad", path);
		return VK_NULL_HANDLE;
	}
	VkShaderModuleCreateInfo ci{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
	ci.codeSize = code.size();
	ci.pCode = (const uint32_t*)code.data();
	VkShaderModule m = VK_NULL_HANDLE;
	if (g_vk.vkCreateShaderModule_(g_vk.device, &ci, nullptr, &m) != VK_SUCCESS) {
		LOG_ERROR("Vulkan renderer: vkCreateShaderModule failed for %s", path);
		return VK_NULL_HANDLE;
	}
	return m;
}

uint32_t find_memory(uint32_t typeBits, VkMemoryPropertyFlags want)
{
	VkPhysicalDeviceMemoryProperties mp{};
	g_vk.vkGetPhysicalDeviceMemoryProperties_(g_vk.phys, &mp);
	for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
		if ((typeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want)
			return i;
	return UINT32_MAX;
}

void blend_state(Blend b, VkPipelineColorBlendAttachmentState& a)
{
	a = {};
	a.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
		VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
	if (b == BLEND_NONE) return;
	a.blendEnable = VK_TRUE;
	a.colorBlendOp = a.alphaBlendOp = VK_BLEND_OP_ADD;
	VkBlendFactor s = VK_BLEND_FACTOR_ONE, d = VK_BLEND_FACTOR_ONE;
	switch (b) {
	case BLEND_BEAM_ALPHA:
	case BLEND_ALPHA:    s = VK_BLEND_FACTOR_SRC_ALPHA; d = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; break;
	case BLEND_BEAM_ADD:
	case BLEND_SHOT:
	case BLEND_SRCA_ONE: s = VK_BLEND_FACTOR_SRC_ALPHA; d = VK_BLEND_FACTOR_ONE; break;
	case BLEND_ONE_ONE:  break;
	case BLEND_GEL:      s = VK_BLEND_FACTOR_DST_COLOR; d = VK_BLEND_FACTOR_SRC_COLOR; break;
	case BLEND_BEAM_MAX:
	case BLEND_MAX:      a.colorBlendOp = a.alphaBlendOp = VK_BLEND_OP_MAX; break;
	default: break;
	}
	// glBlendFunc sets the same factors for colour and alpha.
	a.srcColorBlendFactor = a.srcAlphaBlendFactor = s;
	a.dstColorBlendFactor = a.dstAlphaBlendFactor = d;
	// The game frame's alpha (the shot tag) gets its own rule.
	if (b == BLEND_BEAM_ALPHA || b == BLEND_BEAM_ADD || b == BLEND_BEAM_MAX || b == BLEND_SHOT) {
		a.alphaBlendOp = VK_BLEND_OP_ADD;
		a.srcAlphaBlendFactor = (b == BLEND_SHOT) ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ZERO;
		a.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
	}
	if (b == BLEND_GEL)
		a.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
}

VkPipeline make_pipeline(const ShaderSet& sh, VkFormat format, Blend blend, VertexKind vk)
{
	VkPipelineShaderStageCreateInfo st[2]{};
	st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;   st[0].module = sh.vs; st[0].pName = "main";
	st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = sh.fs; st[1].pName = "main";

	// Instanced attributes (glVertexAttribDivisor 1), as vector_draw.cpp's VAOs.
	VkVertexInputBindingDescription bind{};
	VkVertexInputAttributeDescription attr[4]{};
	VkPipelineVertexInputStateCreateInfo vi{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
	if (vk == VERT_LINE) {
		bind = { 0, (uint32_t)sizeof(BeamLine), VK_VERTEX_INPUT_RATE_INSTANCE };
		attr[0] = { 0, 0, VK_FORMAT_R32G32_SFLOAT, (uint32_t)offsetof(BeamLine, p0) };
		attr[1] = { 1, 0, VK_FORMAT_R32G32_SFLOAT, (uint32_t)offsetof(BeamLine, p1) };
		attr[2] = { 2, 0, VK_FORMAT_R32_SFLOAT,    (uint32_t)offsetof(BeamLine, half) };
		attr[3] = { 3, 0, VK_FORMAT_R8G8B8A8_UNORM, (uint32_t)offsetof(BeamLine, color) };
		vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &bind;
		vi.vertexAttributeDescriptionCount = 4; vi.pVertexAttributeDescriptions = attr;
	}
	else if (vk == VERT_POINT) {
		static_assert(sizeof(BeamJoin) == sizeof(BeamShot), "join and shot share a layout");
		static_assert(offsetof(BeamJoin, half) == offsetof(BeamShot, size), "join and shot share a layout");
		bind = { 0, (uint32_t)sizeof(BeamShot), VK_VERTEX_INPUT_RATE_INSTANCE };
		attr[0] = { 0, 0, VK_FORMAT_R32G32_SFLOAT,  (uint32_t)offsetof(BeamShot, pos) };
		attr[1] = { 1, 0, VK_FORMAT_R32_SFLOAT,     (uint32_t)offsetof(BeamShot, size) };
		attr[2] = { 2, 0, VK_FORMAT_R8G8B8A8_UNORM, (uint32_t)offsetof(BeamShot, color) };
		vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &bind;
		vi.vertexAttributeDescriptionCount = 3; vi.pVertexAttributeDescriptions = attr;
	}

	VkPipelineInputAssemblyStateCreateInfo ia{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
	ia.topology = (vk == VERT_NONE) ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;

	VkPipelineViewportStateCreateInfo vp{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
	vp.viewportCount = 1; vp.scissorCount = 1;

	VkPipelineRasterizationStateCreateInfo rs{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
	rs.polygonMode = VK_POLYGON_MODE_FILL;
	rs.cullMode = VK_CULL_MODE_NONE;
	rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
	rs.lineWidth = 1.0f;

	VkPipelineMultisampleStateCreateInfo ms{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
	ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

	VkPipelineColorBlendAttachmentState ba;
	blend_state(blend, ba);
	VkPipelineColorBlendStateCreateInfo cb{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
	cb.attachmentCount = 1; cb.pAttachments = &ba;

	const VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo ds{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
	ds.dynamicStateCount = 2; ds.pDynamicStates = dyn;

	VkPipelineRenderingCreateInfo rci{ VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
	rci.colorAttachmentCount = 1;
	rci.pColorAttachmentFormats = &format;

	VkGraphicsPipelineCreateInfo pci{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
	pci.pNext = &rci;
	pci.stageCount = 2; pci.pStages = st;
	pci.pVertexInputState = &vi;
	pci.pInputAssemblyState = &ia;
	pci.pViewportState = &vp;
	pci.pRasterizationState = &rs;
	pci.pMultisampleState = &ms;
	pci.pColorBlendState = &cb;
	pci.pDynamicState = &ds;
	pci.layout = s_pipeLayout;

	VkPipeline p = VK_NULL_HANDLE;
	if (g_vk.vkCreateGraphicsPipelines_(g_vk.device, g_vk.pipelineCache, 1, &pci, nullptr, &p) != VK_SUCCESS)
		return VK_NULL_HANDLE;
	return p;
}

// Shader modules, kept for rebuilding the window pipelines on a format change.
ShaderSet s_shQuadTint, s_shCrt, s_shPhos, s_shPre, s_shDown, s_shUp, s_shReduce;
ShaderSet s_shLine, s_shJoin, s_shShot, s_shShotTex;

void destroy_shader(ShaderSet& s)
{
	if (s.vs) g_vk.vkDestroyShaderModule_(g_vk.device, s.vs, nullptr);
	if (s.fs) g_vk.vkDestroyShaderModule_(g_vk.device, s.fs, nullptr);
	s = ShaderSet{};
}

void destroy_window_pipelines()
{
	for (int i = P_SC_BACKDROP; i <= P_SC_CRT_ADD; ++i)
		if (s_pipe[i]) { g_vk.vkDestroyPipeline_(g_vk.device, s_pipe[i], nullptr); s_pipe[i] = VK_NULL_HANDLE; }
	s_scFormat = VK_FORMAT_UNDEFINED;
}

// The window pass draws in ctx.frameFormat (the swapchain's, HDR off).
bool ensure_window_pipelines()
{
	const VkFormat f = (g_vk.frameFormat != VK_FORMAT_UNDEFINED) ? g_vk.frameFormat : g_vk.swapchainFormat;
	if (f == s_scFormat && s_pipe[P_SC_BLIT]) return true;
	if (s_scFormat != VK_FORMAT_UNDEFINED) g_vk.vkDeviceWaitIdle_(g_vk.device);
	destroy_window_pipelines();
	s_pipe[P_SC_BACKDROP] = make_pipeline(s_shQuadTint, f, BLEND_NONE, VERT_NONE);
	s_pipe[P_SC_BLIT]     = make_pipeline(s_shQuadTint, f, BLEND_NONE, VERT_NONE);
	s_pipe[P_SC_ADD]      = make_pipeline(s_shQuadTint, f, BLEND_ONE_ONE, VERT_NONE);
	s_pipe[P_SC_CRT]      = make_pipeline(s_shCrt, f, BLEND_NONE, VERT_NONE);
	s_pipe[P_SC_CRT_ADD]  = make_pipeline(s_shCrt, f, BLEND_ONE_ONE, VERT_NONE);
	for (int i = P_SC_BACKDROP; i <= P_SC_CRT_ADD; ++i)
		if (!s_pipe[i]) { LOG_ERROR("Vulkan renderer: window pipeline %d failed", i); return false; }
	s_scFormat = f;
	return true;
}

// ---- Per-frame resources ------------------------------------------------------------------
VkCommandBuffer cur_cmd() { return g_vk.cmdBuffers[g_vk.frameIndex]; }

// Room for this frame's instance data (sized before anything is recorded, so
// a reallocation never pulls a buffer out from under a recorded draw).
bool stream_reserve(VkDeviceSize bytes)
{
	StreamBuf& s = s_stream[g_vk.frameIndex];
	s.used = 0;
	if (bytes <= s.size) return true;
	if (s.buf) {
		g_vk.vkUnmapMemory_(g_vk.device, s.mem);
		g_vk.vkDestroyBuffer_(g_vk.device, s.buf, nullptr);
		g_vk.vkFreeMemory_(g_vk.device, s.mem, nullptr);
		s = StreamBuf{};
	}
	VkDeviceSize size = 64 * 1024;
	while (size < bytes) size *= 2;
	VkBufferCreateInfo bi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
	bi.size = size;
	bi.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
	bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	if (g_vk.vkCreateBuffer_(g_vk.device, &bi, nullptr, &s.buf) != VK_SUCCESS) return false;
	VkMemoryRequirements mr{};
	g_vk.vkGetBufferMemoryRequirements_(g_vk.device, s.buf, &mr);
	VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
	ai.allocationSize = mr.size;
	ai.memoryTypeIndex = find_memory(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
	if (ai.memoryTypeIndex == UINT32_MAX ||
		g_vk.vkAllocateMemory_(g_vk.device, &ai, nullptr, &s.mem) != VK_SUCCESS) {
		g_vk.vkDestroyBuffer_(g_vk.device, s.buf, nullptr);
		s = StreamBuf{};
		return false;
	}
	g_vk.vkBindBufferMemory_(g_vk.device, s.buf, s.mem, 0);
	g_vk.vkMapMemory_(g_vk.device, s.mem, 0, VK_WHOLE_SIZE, 0, &s.map);
	s.size = size;
	return true;
}

// Copies count elements into the frame's buffer and binds them at binding 0.
template<typename T>
void bind_instances(VkCommandBuffer cmd, const std::vector<T>& v)
{
	StreamBuf& s = s_stream[g_vk.frameIndex];
	const VkDeviceSize bytes = (VkDeviceSize)(v.size() * sizeof(T));
	const VkDeviceSize off = (s.used + 15) & ~(VkDeviceSize)15;
	memcpy((char*)s.map + off, v.data(), (size_t)bytes);
	s.used = off + bytes;
	g_vk.vkCmdBindVertexBuffers_(cmd, 0, 1, &s.buf, &off);
}

struct Img { VkImageView view; VkSampler sampler; };
Img img(const RenderTargetVK& rt) { return { rt.VK_GetColorView(), rt.VK_GetSampler() }; }
Img img(const VkTexture& t) { return { t.view, t.sampler }; }
Img dummy() { return img(s_dummy); }

// Binds the four samplers (unused ones get the black dummy).
void bind_images(VkCommandBuffer cmd, Img a, Img b = dummy(), Img c = dummy(), Img d = dummy())
{
	VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
	ai.descriptorPool = s_pools[g_vk.frameIndex];
	ai.descriptorSetCount = 1;
	ai.pSetLayouts = &s_setLayout;
	VkDescriptorSet set = VK_NULL_HANDLE;
	if (g_vk.vkAllocateDescriptorSets_(g_vk.device, &ai, &set) != VK_SUCCESS) {
		LOG_ERROR("Vulkan renderer: descriptor pool exhausted");
		return;
	}
	const Img im[4] = { a, b, c, d };
	VkDescriptorImageInfo ii[4];
	VkWriteDescriptorSet w[4]{};
	for (int i = 0; i < 4; ++i) {
		ii[i].imageView = im[i].view;
		ii[i].sampler = im[i].sampler;
		ii[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		w[i].dstSet = set;
		w[i].dstBinding = (uint32_t)i;
		w[i].descriptorCount = 1;
		w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		w[i].pImageInfo = &ii[i];
	}
	g_vk.vkUpdateDescriptorSets_(g_vk.device, 4, w, 0, nullptr);
	g_vk.vkCmdBindDescriptorSets_(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s_pipeLayout, 0, 1, &set, 0, nullptr);
}

template<typename T>
void push(VkCommandBuffer cmd, const T& pc)
{
	static_assert(sizeof(T) <= 128, "push constants over 128 bytes");
	g_vk.vkCmdPushConstants_(cmd, s_pipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
		0, (uint32_t)sizeof(T), &pc);
}

void bind_pipe(VkCommandBuffer cmd, PipeId p)
{
	g_vk.vkCmdBindPipeline_(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s_pipe[p]);
}

// An offscreen pass's glViewport(x, y, w, h): rows count from image row 0, as
// in GL, and the scissor is the whole target (GL clips to the framebuffer).
void viewport_rt(VkCommandBuffer cmd, int x, int y, int w, int h, int rtW, int rtH)
{
	VkViewport vp{ (float)x, (float)y, (float)w, (float)h, 0.0f, 1.0f };
	g_vk.vkCmdSetViewport_(cmd, 0, 1, &vp);
	VkRect2D sc{ { 0, 0 }, { (uint32_t)rtW, (uint32_t)rtH } };
	g_vk.vkCmdSetScissor_(cmd, 0, 1, &sc);
}

// The window pass's glViewport(x, y, w, h) with y up from the bottom: flipped,
// so GL's bottom-left origin lands at the bottom of the swapchain image.
void viewport_window(VkCommandBuffer cmd, int x, int y, int w, int h)
{
	const int ch = (int)g_vk.swapchainExtent.height;
	VkViewport vp{ (float)x, (float)(ch - y), (float)w, -(float)h, 0.0f, 1.0f };
	g_vk.vkCmdSetViewport_(cmd, 0, 1, &vp);
	VkRect2D sc{ { 0, 0 }, g_vk.swapchainExtent };
	g_vk.vkCmdSetScissor_(cmd, 0, 1, &sc);
}

void draw_quad(VkCommandBuffer cmd) { g_vk.vkCmdDraw_(cmd, 6, 1, 0, 0); }

// ---- 1 + 2: the game frame (emulator.cpp render_game_to_fbo) ---------------------------------
void record_game(VkCommandBuffer cmd, const VkrFrame& f)
{
	const bool any = beam_prepare(false);   // beam_draw_all(s_proj, false)
	const auto& lines = beam_lines();
	const auto& joins = beam_joins();
	const auto& shots = beam_shots();
	const auto& tex = beam_tex_shots();
	const bool texShots = !tex.empty() && s_artHave[2];
	const VkDeviceSize bytes = 64 * 4 +
		lines.size() * sizeof(BeamLine) + joins.size() * sizeof(BeamJoin) +
		shots.size() * sizeof(BeamShot) + tex.size() * sizeof(BeamShot);
	const bool streamOk = stream_reserve(bytes);
	if (!streamOk) LOG_ERROR("Vulkan renderer: no memory for %llu bytes of beams", (unsigned long long)bytes);

	// 1. Beams straight into the game frame, through the game's rect; the
	//    scissor clips them where the old 1024 x 1024 beam canvas ended.
	// Alpha 0: the frame's alpha is the shot tag, not opacity.
	s_gameRT.Begin(g_vk, cmd, true, 0.0f, 0.0f, 0.0f, 0.0f);
	if (any && streamOk) {
		const PicBeamView v = pic_beam_view(f.rectLeft, f.rectRight, f.rectBottom, f.rectTop, s_gameW, s_gameH);
		viewport_rt(cmd, 0, 0, s_gameW, s_gameH, s_gameW, s_gameH);
		VkRect2D sc{ { v.sx, v.sy }, { (uint32_t)v.sw, (uint32_t)v.sh } };
		g_vk.vkCmdSetScissor_(cmd, 0, 1, &sc);
		BeamPC pc{};
		const aae::math::mat4 proj = aae::math::ortho(v.left, v.right, v.bottom, v.top);
		memcpy(pc.proj, aae::math::value_ptr(proj), sizeof(pc.proj));
		pc.aa = beam_aa();
		pc.premult = 0.0f;   // additive = false
		pc.corePower = 6.0f; pc.bloomPower = 2.5f; pc.bloomIntensity = 0.3f; pc.overdrive = 1.5f;
		pc.fadeInner = 0.20f; pc.fadeOuter = 1.00f;
		pc.areaCov = beam_get_area_coverage() ? 1.0f : 0.0f;
		pc.pad = beam_area_pad((v.right - v.left) / (float)s_gameW, (v.bottom - v.top) / (float)s_gameH);
		if (!lines.empty()) {
			bind_pipe(cmd, P_LINE_ALPHA);
			push(cmd, pc);
			bind_instances(cmd, lines);
			g_vk.vkCmdDraw_(cmd, 4, (uint32_t)lines.size(), 0, 0);
		}
		if (!joins.empty()) {
			bind_pipe(cmd, P_JOIN_ALPHA);
			push(cmd, pc);
			bind_instances(cmd, joins);
			g_vk.vkCmdDraw_(cmd, 4, (uint32_t)joins.size(), 0, 0);
		}
		if (!shots.empty()) {
			bind_pipe(cmd, P_SHOT);
			push(cmd, pc);
			bind_instances(cmd, shots);
			g_vk.vkCmdDraw_(cmd, 4, (uint32_t)shots.size(), 0, 0);
		}
		if (texShots) {
			bind_pipe(cmd, P_SHOT_TEX);
			push(cmd, pc);
			bind_images(cmd, img(s_art[2]));
			bind_instances(cmd, tex);
			g_vk.vkCmdDraw_(cmd, 4, (uint32_t)tex.size(), 0, 0);
		}
	}
	// Colour gel over the whole picture, before the CRT pass.
	if (art_overlay_active() && s_artHave[1]) {
		viewport_rt(cmd, 0, 0, s_gameW, s_gameH, s_gameW, s_gameH);
		bind_pipe(cmd, P_OVERLAY);
		push(cmd, TintPC{ 1.0f, 1.0f, 1.0f, 1.0f });
		bind_images(cmd, img(s_art[1]));
		draw_quad(cmd);
	}
	s_gameRT.End(g_vk, cmd);
	// Fresh mips: halation reads them, and the blit minifies from them.
	s_gameRT.GenerateMips(g_vk, cmd);
	s_gameValid = true;
}

// ---- 3: the CRT pass's offscreen state (crt_post.cpp) ----------------------------------------
bool init_state_rt(RenderTargetVK& rt, int w, int h)
{
	RenderTargetVKCreateInfo ci;
	ci.width = w; ci.height = h;
	ci.filter = rtFilterVK::Linear;
	ci.colorFormat = kStateFormat;
	ci.mipLevels = 1;
	return rt.Init(g_vk, ci);
}

void destroy_phosphor()
{
	for (int i = 0; i < 2; ++i) { s_phosF[i].Shutdown(g_vk); s_phosS[i].Shutdown(g_vk); }
	s_phosReady = s_phosLive = false;
	s_phosW = s_phosH = 0;
}

// ensure_phosphor: both state images at the frame size; cleared when (re)started.
// A new frame size remakes them (the caller has waited for the device).
bool ensure_phosphor(VkCommandBuffer cmd)
{
	if (s_phosReady && (s_phosW != s_gameW || s_phosH != s_gameH)) destroy_phosphor();
	if (!s_phosReady) {
		bool ok = true;
		for (int i = 0; i < 2 && ok; ++i)
			ok = init_state_rt(s_phosF[i], s_gameW, s_gameH) && init_state_rt(s_phosS[i], s_gameW, s_gameH);
		if (!ok) {
			LOG_ERROR("Vulkan CRT: phosphor state (RGBA16F %dx%d) unavailable; persistence disabled", s_gameW, s_gameH);
			destroy_phosphor();
			return false;
		}
		s_phosReady = true;
		s_phosLive = false;
		s_phosW = s_gameW; s_phosH = s_gameH;
	}
	if (s_phosEpoch != crt_afterglow_epoch()) { s_phosEpoch = crt_afterglow_epoch(); s_phosLive = false; }
	if (!s_phosLive) {
		for (int i = 0; i < 2; ++i) {
			s_phosF[i].Begin(g_vk, cmd, true, 0, 0, 0, 0); s_phosF[i].End(g_vk, cmd);
			s_phosS[i].Begin(g_vk, cmd, true, 0, 0, 0, 0); s_phosS[i].End(g_vk, cmd);
		}
		s_phosCur = 0;
		s_phosLive = true;
	}
	return true;
}

void update_phosphor(VkCommandBuffer cmd, double dt)
{
	const int dst = 1 - s_phosCur;
	const double tauF = (std::max)(crt_get_knob(CRT_K_PERSIST_MS) * 0.001, 1e-3);
	const double tauS = (std::max)(crt_get_knob(CRT_K_TAIL_MS) * 0.001, 1e-3);
	PhosPC pc{ (float)(-dt / tauF), (float)(-dt / tauS),
		crt_get_knob(CRT_K_WBOOST), crt_get_knob(CRT_K_WTHRESH), crt_get_knob(CRT_K_WCURVE), 0.0f, crt_get_knob(CRT_K_TRAIL_DIM), crt_color_tube() ? 1.0f : 0.0f };
	// Fast image, then the slow one, from the same previous state.
	for (int out = 0; out < 2; ++out) {
		RenderTargetVK& rt = out ? s_phosS[dst] : s_phosF[dst];
		rt.Begin(g_vk, cmd, true, 0, 0, 0, 0);
		viewport_rt(cmd, 0, 0, s_gameW, s_gameH, s_gameW, s_gameH);
		bind_pipe(cmd, P_PHOS);
		pc.outSlow = (float)out;
		push(cmd, pc);
		bind_images(cmd, img(s_gameRT), img(s_phosF[s_phosCur]), img(s_phosS[s_phosCur]));
		draw_quad(cmd);
		rt.End(g_vk, cmd);
	}
	s_phosCur = dst;
}

void destroy_bloom()
{
	for (auto& rt : s_bloomDown) rt.Shutdown(g_vk);
	for (auto& rt : s_bloomUp) rt.Shutdown(g_vk);
	for (auto& rt : s_bloomRed) rt.Shutdown(g_vk);
	s_bloomRN = 0;
	s_bloomSrcW = s_bloomSrcH = 0;
	s_bloomReady = false;
}

// crt_post ensure_bloom: level 0 is always half the 1024 x 768 reference, each
// next level half again; a larger frame reaches level 0 by the reduce chain.
// A new frame size remakes them (the caller has waited for the device).
bool ensure_bloom()
{
	if (s_bloomReady && (s_bloomSrcW != s_gameW || s_bloomSrcH != s_gameH)) destroy_bloom();
	if (s_bloomReady) return true;
	int lw = PIC_REF_W, lh = PIC_REF_H;
	for (int i = 0; i < 4; ++i) {
		lw = (std::max)((lw + 1) / 2, 1);
		lh = (std::max)((lh + 1) / 2, 1);
		s_bloomLW[i] = lw; s_bloomLH[i] = lh;
	}
	s_bloomRN = pic_bloom_reduce_sizes(s_gameW, s_gameH, s_bloomRW, s_bloomRH);
	bool ok = true;
	for (int i = 0; i < 4 && ok; ++i) ok = init_state_rt(s_bloomDown[i], s_bloomLW[i], s_bloomLH[i]);
	for (int i = 0; i < 3 && ok; ++i) ok = init_state_rt(s_bloomUp[i], s_bloomLW[i], s_bloomLH[i]);
	for (int i = 0; i < s_bloomRN && ok; ++i) ok = init_state_rt(s_bloomRed[i], s_bloomRW[i], s_bloomRH[i]);
	if (!ok) {
		LOG_ERROR("Vulkan CRT: bloom pyramid (RGBA16F, %dx%d source) unavailable; bloom disabled", s_gameW, s_gameH);
		destroy_bloom();
		return false;
	}
	s_bloomSrcW = s_gameW; s_bloomSrcH = s_gameH;
	s_bloomReady = true;
	return true;
}

void update_bloom(VkCommandBuffer cmd, bool persistOn)
{
	const float spread = crt_get_knob(CRT_K_BSPREAD);

	// a) Prefilter into level 0, or, for a frame larger than the reference,
	//    into the first reduce step.
	RenderTargetVK& pre = s_bloomRN > 0 ? s_bloomRed[0] : s_bloomDown[0];
	const int pw = s_bloomRN > 0 ? s_bloomRW[0] : s_bloomLW[0];
	const int ph = s_bloomRN > 0 ? s_bloomRH[0] : s_bloomLH[0];
	pre.Begin(g_vk, cmd, true);
	viewport_rt(cmd, 0, 0, pw, ph, pw, ph);
	bind_pipe(cmd, P_BLOOM_PRE);
	push(cmd, PrePC{ persistOn ? crt_get_knob(CRT_K_PERSIST) : 0.0f, crt_get_knob(CRT_K_TAIL) });
	bind_images(cmd, img(s_gameRT),
		persistOn ? img(s_phosF[s_phosCur]) : dummy(),
		persistOn ? img(s_phosS[s_phosCur]) : dummy());
	draw_quad(cmd);
	pre.End(g_vk, cmd);

	// a2) Reduce chain down to level 0, steps of at most 2:1.
	for (int r = 1; r <= s_bloomRN; ++r) {
		RenderTargetVK& dst = r < s_bloomRN ? s_bloomRed[r] : s_bloomDown[0];
		const int dw = r < s_bloomRN ? s_bloomRW[r] : s_bloomLW[0];
		const int dh = r < s_bloomRN ? s_bloomRH[r] : s_bloomLH[0];
		dst.Begin(g_vk, cmd, true);
		viewport_rt(cmd, 0, 0, dw, dh, dw, dh);
		bind_pipe(cmd, P_BLOOM_REDUCE);
		push(cmd, ReducePC{ 0.25f / (float)dw, 0.25f / (float)dh });
		bind_images(cmd, img(s_bloomRed[r - 1]));
		draw_quad(cmd);
		dst.End(g_vk, cmd);
	}

	// b) Down chain 0 -> 1 -> 2 -> 3.
	for (int l = 1; l < 4; ++l) {
		s_bloomDown[l].Begin(g_vk, cmd, true);
		viewport_rt(cmd, 0, 0, s_bloomLW[l], s_bloomLH[l], s_bloomLW[l], s_bloomLH[l]);
		bind_pipe(cmd, P_BLOOM_DOWN);
		push(cmd, DownPC{ 0.5f / (float)s_bloomLW[l] * spread, 0.5f / (float)s_bloomLH[l] * spread });
		bind_images(cmd, img(s_bloomDown[l - 1]));
		draw_quad(cmd);
		s_bloomDown[l].End(g_vk, cmd);
	}

	// c) Up chain 3 -> 2 -> 1 -> 0, re-adding the same-size down level.
	for (int l = 2; l >= 0; --l) {
		s_bloomUp[l].Begin(g_vk, cmd, true);
		viewport_rt(cmd, 0, 0, s_bloomLW[l], s_bloomLH[l], s_bloomLW[l], s_bloomLH[l]);
		bind_pipe(cmd, P_BLOOM_UP);
		push(cmd, UpPC{ 0.5f / (float)s_bloomLW[l + 1] * spread, 0.5f / (float)s_bloomLH[l + 1] * spread,
			l == 0 ? crt_get_knob(CRT_K_BCORE) : crt_get_knob(CRT_K_BTAIL),
			l == 0 ? crt_get_knob(CRT_K_BGAIN) : 1.0f,
			l == 0 ? 1.0f : 65504.0f });
		bind_images(cmd, img(l == 2 ? s_bloomDown[3] : s_bloomUp[l + 1]), img(s_bloomDown[l]));
		draw_quad(cmd);
		s_bloomUp[l].End(g_vk, cmd);
	}
}

// ---- 3: to the window (emulator.cpp present_game_frame + crt_present) ---------------------------
void record_present(VkCommandBuffer cmd, const VkrFrame& f)
{
	// CRT state first: the window pass is opened after the offscreen work.
	const bool crtOn = crt_get_enabled() && s_gameValid;
	bool persistOn = false, bloomOn = false;
	if (crtOn) {
		if (crt_get_knob(CRT_K_PERSIST) > 0.0f && ensure_phosphor(cmd)) {
			if (f.elapsedSeconds > 0.0) update_phosphor(cmd, f.elapsedSeconds);
			persistOn = true;
		}
		else s_phosLive = false;   // GL drops the state when persistence goes off
		if (crt_get_knob(CRT_K_BLOOM) > 0.0f && ensure_bloom()) {
			update_bloom(cmd, persistOn);
			bloomOn = true;
		}
	}
	else s_phosLive = false;       // CRT off: the afterglow must not flash back

	VK_EnsureFramePass(g_vk, cmd);   // clears the window to black

	const int cw = (int)g_vk.swapchainExtent.width, ch = (int)g_vk.swapchainExtent.height;
	int vx, vy, vw, vh;
	pic_viewport(cw, ch, f.keepAspect, &vx, &vy, &vw, &vh);

	// Backdrop behind the picture; the picture is then added on top.
	const bool backdrop = art_backdrop_active() && s_artHave[0];
	if (backdrop) {
		viewport_window(cmd, vx, vy, vw, vh);
		bind_pipe(cmd, P_SC_BACKDROP);
		push(cmd, TintPC{ 0.5f, 0.5f, 0.5f, 1.0f });
		bind_images(cmd, img(s_art[0]));
		draw_quad(cmd);
	}
	if (!s_gameValid) return;

	viewport_window(cmd, vx, vy, vw, vh);
	if (crtOn) {
		bind_pipe(cmd, backdrop ? P_SC_CRT_ADD : P_SC_CRT);
		CrtPC pc{};
		// Blur and halation radius in 1024 x 768 reference pixels (crt_present).
		pc.srcW = (float)s_gameW; pc.srcH = (float)s_gameH;
		pc.blurH = crt_get_knob(CRT_K_BLUR_H) * pic_ref_scale_x(s_gameW);
		pc.blurV = crt_get_knob(CRT_K_BLUR_V) * pic_ref_scale_y(s_gameH);
		pc.hal = crt_get_knob(CRT_K_HAL);
		pc.halR = crt_get_knob(CRT_K_HAL_R) * pic_ref_scale_y(s_gameH);
		pc.contrast = crt_get_knob(CRT_K_CONTRAST);
		pc.bright = crt_get_knob(CRT_K_BRIGHT);
		pc.persist = persistOn ? crt_get_knob(CRT_K_PERSIST) : 0.0f;
		pc.tail = crt_get_knob(CRT_K_TAIL);
		pc.bloomAmt = bloomOn ? crt_get_knob(CRT_K_BLOOM) : 0.0f;
		// Slot mask in window pixels from the picture's top-left corner
		// (gl_FragCoord is y-down here). With HDR output the lit phosphor
		// may go past paper white, up to the beam peak, which gives back
		// the brightness the mask takes away.
		pc.mask = crt_mask_strength();
		pc.maskPitch = crt_mask_pitch_px(vw);
		pc.maskOrgX = (float)vx;
		pc.maskOrgY = (float)(ch - vy - vh);
		pc.maskMax = g_vk.hdrActive
			? std::max(1.0f, crt_get_knob(CRT_K_HDR_PEAK) / crt_get_knob(CRT_K_HDR_PAPER)) : 1.0f;
		push(cmd, pc);
		bind_images(cmd, img(s_gameRT),
			persistOn ? img(s_phosF[s_phosCur]) : dummy(),
			bloomOn ? img(s_bloomUp[0]) : dummy(),
			persistOn ? img(s_phosS[s_phosCur]) : dummy());
	}
	else {
		bind_pipe(cmd, backdrop ? P_SC_ADD : P_SC_BLIT);
		push(cmd, TintPC{ 1.0f, 1.0f, 1.0f, 1.0f });
		bind_images(cmd, img(s_gameRT));
	}
	draw_quad(cmd);
}

// ---- Frame bracket --------------------------------------------------------------------------------
void recreate_swapchain()
{
	if (VK_RecreateSwapchain(g_vk)) {
		if (s_swapchainBad) LOG_INFO("Vulkan renderer: swapchain recreated");
		s_swapchainBad = false;
	}
	else if (!s_swapchainBad) {
		s_swapchainBad = true;
		LOG_INFO("Vulkan renderer: swapchain recreate failed; retrying each frame");
	}
}

bool ensure_picture();

// f: the frame about to be drawn (sizes the game frame); nullptr keeps the
// last frame's settings (blank frames).
bool begin_frame(const VkrFrame* f)
{
	if (f) { s_lastNative = f->nativeRes; s_lastKeepAspect = f->keepAspect; }
	int cw = 0, ch = 0;
	vk_window_surface().GetDrawableSize(&cw, &ch);
	if (cw <= 0 || ch <= 0) return false;   // minimised: nothing to present
	if (s_swapchainBad || (uint32_t)cw != g_vk.swapchainExtent.width || (uint32_t)ch != g_vk.swapchainExtent.height) {
		recreate_swapchain();
		if (s_swapchainBad) return false;
	}
	if (!ensure_window_pipelines()) return false;
	if (!ensure_picture()) return false;
	VK_SetHdrLevels(g_vk, crt_get_knob(CRT_K_HDR_PAPER), crt_get_knob(CRT_K_HDR_PEAK), 1.0f);
	if (!VK_BeginFrame(g_vk, s_imageIndex)) {
		recreate_swapchain();
		return false;
	}
	// This slot's fence has been waited on: its descriptors and buffer are free.
	s_resetDescriptorPool(g_vk.device, s_pools[g_vk.frameIndex], 0);
	s_stream[g_vk.frameIndex].used = 0;
	return true;
}

void end_frame()
{
	if (!VK_EndFrame(g_vk, s_imageIndex))
		recreate_swapchain();
}

// ---- Setup ----------------------------------------------------------------------------------------
bool load_shaders()
{
	struct { ShaderSet* s; const char* vs; const char* fs; } list[] = {
		{ &s_shQuadTint, "fs_quad.vert", "tex_tint.frag" },
		{ &s_shCrt,      "fs_quad.vert", "crt.frag" },
		{ &s_shPhos,     "fs_quad.vert", "phos.frag" },
		{ &s_shPre,      "fs_quad.vert", "bloom_pre.frag" },
		{ &s_shDown,     "fs_quad.vert", "bloom_down.frag" },
		{ &s_shUp,       "fs_quad.vert", "bloom_up.frag" },
		{ &s_shReduce,   "fs_quad.vert", "bloom_reduce.frag" },
		{ &s_shLine,    "beam_line.vert", "beam_line.frag" },
		{ &s_shJoin,     "beam_join.vert", "beam_join.frag" },
		{ &s_shShot,     "beam_shot.vert", "beam_shot.frag" },
		{ &s_shShotTex,  "beam_shot.vert", "beam_shot_tex.frag" },
	};
	for (auto& e : list) {
		e.s->vs = load_shader(e.vs);
		e.s->fs = load_shader(e.fs);
		if (!e.s->vs || !e.s->fs) return false;
	}
	return true;
}

bool create_layouts()
{
	VkDescriptorSetLayoutBinding b[4]{};
	for (int i = 0; i < 4; ++i) {
		b[i].binding = (uint32_t)i;
		b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		b[i].descriptorCount = 1;
		b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	}
	VkDescriptorSetLayoutCreateInfo lci{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
	lci.bindingCount = 4; lci.pBindings = b;
	if (g_vk.vkCreateDescriptorSetLayout_(g_vk.device, &lci, nullptr, &s_setLayout) != VK_SUCCESS) return false;

	VkPushConstantRange pr{ VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128 };
	VkPipelineLayoutCreateInfo pci{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
	pci.setLayoutCount = 1; pci.pSetLayouts = &s_setLayout;
	pci.pushConstantRangeCount = 1; pci.pPushConstantRanges = &pr;
	if (g_vk.vkCreatePipelineLayout_(g_vk.device, &pci, nullptr, &s_pipeLayout) != VK_SUCCESS) return false;

	// A frame uses about 20 sets; a resize redraw is its own frame.
	VkDescriptorPoolSize ps{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 * 128 };
	VkDescriptorPoolCreateInfo dci{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
	dci.maxSets = 128; dci.poolSizeCount = 1; dci.pPoolSizes = &ps;
	for (auto& p : s_pools)
		if (g_vk.vkCreateDescriptorPool_(g_vk.device, &dci, nullptr, &p) != VK_SUCCESS) return false;
	return true;
}

bool create_pipelines()
{
	// The vector target and game frame pipelines are made by ensure_picture.
	struct { PipeId id; ShaderSet* s; VkFormat f; Blend b; VertexKind v; } list[] = {
		{ P_PHOS,        &s_shPhos,    kStateFormat, BLEND_NONE,     VERT_NONE },
		{ P_BLOOM_PRE,   &s_shPre,     kStateFormat, BLEND_NONE,     VERT_NONE },
		{ P_BLOOM_DOWN,  &s_shDown,    kStateFormat, BLEND_NONE,     VERT_NONE },
		{ P_BLOOM_UP,    &s_shUp,      kStateFormat, BLEND_NONE,     VERT_NONE },
		{ P_BLOOM_REDUCE, &s_shReduce, kStateFormat, BLEND_NONE,     VERT_NONE },
	};
	for (auto& e : list) {
		s_pipe[e.id] = make_pipeline(*e.s, e.f, e.b, e.v);
		if (!s_pipe[e.id]) { LOG_ERROR("Vulkan renderer: pipeline %d failed", (int)e.id); return false; }
	}
	return ensure_window_pipelines();
}

void destroy_picture()
{
	for (int i = P_LINE_ALPHA; i <= P_OVERLAY; ++i)
		if (s_pipe[i]) { g_vk.vkDestroyPipeline_(g_vk.device, s_pipe[i], nullptr); s_pipe[i] = VK_NULL_HANDLE; }
	s_gameRT.Shutdown(g_vk);
	s_gameValid = false;
	s_picFormat = VK_FORMAT_UNDEFINED;
}

// The game frame's size for the swapchain as it is now (picture_size.h).
void wanted_frame_size(int* fw, int* fh)
{
	int vx, vy, vw, vh;
	pic_viewport((int)g_vk.swapchainExtent.width, (int)g_vk.swapchainExtent.height, s_lastKeepAspect,
		&vx, &vy, &vw, &vh);
	pic_frame_size(s_lastNative, vw, vh, fw, fh);
}

// The game frame and the pipelines that draw into it, in RGBA8 (SDR, as GL)
// or RGBA16F (HDR output active). The pipelines are rebuilt when HDR output
// turns on or off; the frame (and the CRT state sized from it) also when the
// picture's size on screen or Render Resolution changes. The picture is then
// gone: the next new game frame, or vkr_redraw, draws the beams again.
bool ensure_picture()
{
	const VkFormat f = g_vk.hdrActive ? kFrameFormatHdr : kFrameFormat;
	int fw, fh;
	wanted_frame_size(&fw, &fh);
	if (f == s_picFormat && fw == s_gameW && fh == s_gameH && s_gameRT.GetMipLevels() > 1) return true;
	if (s_picFormat != VK_FORMAT_UNDEFINED) g_vk.vkDeviceWaitIdle_(g_vk.device);

	if (f != s_picFormat) {
		destroy_picture();
		struct { PipeId id; ShaderSet* s; Blend b; VertexKind v; } list[] = {
			{ P_LINE_ALPHA,  &s_shLine,     BLEND_BEAM_ALPHA, VERT_LINE },
			{ P_LINE_ADD,    &s_shLine,     BLEND_BEAM_ADD,   VERT_LINE },
			{ P_JOIN_ALPHA,  &s_shJoin,     BLEND_BEAM_ALPHA, VERT_POINT },
			{ P_JOIN_MAX,    &s_shJoin,     BLEND_BEAM_MAX,   VERT_POINT },
			{ P_SHOT,        &s_shShot,     BLEND_SHOT,       VERT_POINT },
			{ P_SHOT_TEX,    &s_shShotTex,  BLEND_SHOT,       VERT_POINT },
			{ P_OVERLAY,     &s_shQuadTint, BLEND_GEL,      VERT_NONE },
		};
		for (auto& e : list) {
			s_pipe[e.id] = make_pipeline(*e.s, f, e.b, e.v);
			if (!s_pipe[e.id]) { LOG_ERROR("Vulkan renderer: pipeline %d failed", (int)e.id); destroy_picture(); return false; }
		}
	}
	else {
		s_gameRT.Shutdown(g_vk);
		s_gameValid = false;
	}
	// The afterglow and bloom targets follow the frame's size.
	destroy_phosphor();
	destroy_bloom();

	RenderTargetVKCreateInfo game;
	game.width = fw; game.height = fh;
	game.filter = rtFilterVK::Linear;  // fboFilter::Trilinear: linear + full mip chain
	game.colorFormat = f;
	game.mipLevels = -1;
	if (!s_gameRT.Init(g_vk, game) || s_gameRT.GetMipLevels() <= 1) {
		LOG_ERROR("Vulkan renderer: game frame %dx%d (format %d) failed", fw, fh, (int)f);
		destroy_picture();
		return false;
	}
	s_gameW = fw;
	s_gameH = fh;
	s_picFormat = f;
	LOG_INFO("Vulkan renderer: game frame %dx%d %s", fw, fh, g_vk.hdrActive ? "RGBA16F (HDR output)" : "RGBA8");
	return true;
}

void destroy_all()
{
	if (!g_vk.device) return;
	g_vk.vkDeviceWaitIdle_(g_vk.device);
	destroy_phosphor();
	destroy_bloom();
	destroy_picture();
	for (int i = 0; i < 3; ++i) { if (s_artHave[i]) VK_DestroyTexture(g_vk, s_art[i]); s_art[i] = VkTexture{}; s_artHave[i] = false; }
	if (s_dummy.image) VK_DestroyTexture(g_vk, s_dummy);
	s_dummy = VkTexture{};
	for (auto& p : s_pipe) if (p) { g_vk.vkDestroyPipeline_(g_vk.device, p, nullptr); p = VK_NULL_HANDLE; }
	s_scFormat = VK_FORMAT_UNDEFINED;
	ShaderSet* sets[] = { &s_shQuadTint, &s_shCrt, &s_shPhos, &s_shPre, &s_shDown, &s_shUp, &s_shReduce,
		&s_shLine, &s_shJoin, &s_shShot, &s_shShotTex };
	for (ShaderSet* s : sets) destroy_shader(*s);
	for (auto& s : s_stream) {
		if (s.buf) {
			g_vk.vkUnmapMemory_(g_vk.device, s.mem);
			g_vk.vkDestroyBuffer_(g_vk.device, s.buf, nullptr);
			g_vk.vkFreeMemory_(g_vk.device, s.mem, nullptr);
		}
		s = StreamBuf{};
	}
	for (auto& p : s_pools) if (p) { g_vk.vkDestroyDescriptorPool_(g_vk.device, p, nullptr); p = VK_NULL_HANDLE; }
	if (s_pipeLayout) g_vk.vkDestroyPipelineLayout_(g_vk.device, s_pipeLayout, nullptr);
	if (s_setLayout) g_vk.vkDestroyDescriptorSetLayout_(g_vk.device, s_setLayout, nullptr);
	s_pipeLayout = VK_NULL_HANDLE;
	s_setLayout = VK_NULL_HANDLE;
}

} // namespace

// ---- Public API ---------------------------------------------------------------------------------
bool vkr_init()
{
	if (s_init) return true;
	LOG_INFO("Vulkan renderer: starting");
	// "Auto": HDR10 only while Windows HDR is on for the window's display.
	VK_SetHdrRequest(g_vk, s_hdrWanted ? 1 : 0);
	if (!VK_Init(g_vk, vk_window_surface(), false, true)) {
		LOG_ERROR("Vulkan renderer: VK_Init failed");
		VK_Shutdown(g_vk);
		g_vk = VkContext{};
		return false;
	}
	s_resetDescriptorPool = (PFN_vkResetDescriptorPool)g_vk.vkGetDeviceProcAddr_(g_vk.device, "vkResetDescriptorPool");
	bool ok = s_resetDescriptorPool != nullptr;
	if (ok) ok = load_shaders();
	if (ok) ok = create_layouts();
	if (ok) ok = create_pipelines();
	if (ok) ok = ensure_picture();
	if (ok) {
		const unsigned char black[4] = { 0, 0, 0, 0 };
		ok = VK_CreateTextureRGBA8_UNORM_FromPixels(g_vk, black, 1, 1, s_dummy, false, false);
	}
	if (!ok) {
		LOG_ERROR("Vulkan renderer: setup failed");
		destroy_all();
		VK_Shutdown(g_vk);
		g_vk = VkContext{};
		return false;
	}
	s_init = true;
	LOG_INFO("Vulkan renderer: ready (swapchain %ux%u, format %d)",
		g_vk.swapchainExtent.width, g_vk.swapchainExtent.height, (int)g_vk.swapchainFormat);
	return true;
}

void vkr_shutdown()
{
	if (!s_init) return;
	destroy_all();
	VK_Shutdown(g_vk);
	g_vk = VkContext{};
	s_init = false;
	LOG_INFO("Vulkan renderer: shut down");
}

bool vkr_active() { return s_init; }

void vkr_set_hdr(bool on)
{
	s_hdrWanted = on;
	if (!s_init) return;   // vkr_init picks it up
	VK_SetHdrRequest(g_vk, on ? 1 : 0);
	recreate_swapchain();  // the next begin_frame rebuilds the window pipelines and picture targets
}

bool vkr_hdr_active() { return s_init && g_vk.hdrActive; }

void vkr_render_frame(const VkrFrame& f)
{
	if (!s_init || !begin_frame(&f)) return;
	VkCommandBuffer cmd = cur_cmd();
	record_game(cmd, f);
	record_present(cmd, f);
	end_frame();
}

void vkr_redraw(const VkrFrame& f)
{
	if (!s_init || !begin_frame(&f)) return;
	VkrFrame again = f;
	again.elapsedSeconds = 0.0;   // a redraw does not fade the afterglow
	VkCommandBuffer cmd = cur_cmd();
	// The frame was rebuilt for a new size: draw the kept beams into it again.
	if (!s_gameValid) record_game(cmd, again);
	record_present(cmd, again);
	end_frame();
}

void vkr_present_blank()
{
	if (!s_init || !begin_frame(nullptr)) return;
	VK_EnsureFramePass(g_vk, cur_cmd());
	end_frame();
}

bool vkr_art_set_layer(int layer, const unsigned char* rgba, int w, int h)
{
	if (!s_init || layer < 0 || layer > 2) return false;
	if (s_artHave[layer]) {
		g_vk.vkDeviceWaitIdle_(g_vk.device);   // a frame in flight may still sample it
		VK_DestroyTexture(g_vk, s_art[layer]);
		s_art[layer] = VkTexture{};
		s_artHave[layer] = false;
	}
	if (!rgba || w <= 0 || h <= 0) return false;
	// GL: GL_RGBA8, GL_LINEAR_MIPMAP_LINEAR with a full mip chain.
	s_artHave[layer] = VK_CreateTextureRGBA8_UNORM_FromPixels(g_vk, rgba, (uint32_t)w, (uint32_t)h,
		s_art[layer], true, false);
	return s_artHave[layer];
}
