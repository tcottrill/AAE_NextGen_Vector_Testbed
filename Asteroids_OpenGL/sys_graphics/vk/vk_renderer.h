#pragma once
// -----------------------------------------------------------------------------
// vk_renderer.h - The Vulkan twin of emulator.cpp's OpenGL frame
// (Settings > Renderer > Vulkan). Built on AAE's Vulkan base (sys_vk: device,
// swapchain, upload; RenderTargetVK: offscreen targets with mips).
//
// Every pass is the GL pass with the same shader maths (shaders/vk/*.vert/frag
// are line-for-line ports), the same render target sizes and formats and the
// same blend modes:
//   1. beams straight into the game frame through the game's rect (RGBA8;
//      RGBA16F with HDR output, so overdriven dots keep values above 1.0),
//      the overlay gel multiplied in, then the frame's mip chain. The frame
//      is the picture's size on screen (Render Resolution > Match Window) or
//      1024 x 768 (picture_size.h)
//   2. to the window: backdrop, then the CRT pass (RGBA16F phosphor state and
//      bloom pyramid) or the plain / additive blit
// Offscreen passes use the GL viewports unchanged; only the window pass is
// flipped, so the picture lands the right way up.
//
// No Vulkan types here: emulator.cpp and artwork.cpp include this.
// Copyright (C) 2026 Tim Cottrill - GNU GPL v3 or later.
// -----------------------------------------------------------------------------

// Creates the device and swapchain on the program's window and every pipeline
// and target. false = Vulkan is not usable here (logged); nothing is left
// behind and the caller runs OpenGL instead.
bool vkr_init();
void vkr_shutdown();
bool vkr_active();

// Settings > HDR Output. Call before vkr_init with the saved setting; a later
// call switches live. HDR10 is used only while Windows HDR is on for the
// window's display (request "auto"); otherwise the output stays SDR.
void vkr_set_hdr(bool on);
// HDR10 output is actually in use (Vulkan running, HDR on, display HDR on).
bool vkr_hdr_active();

// What one frame needs from the emulator.
struct VkrFrame
{
	// Where the beam canvas goes on the 1024 x 1024 frame canvas (emulator.cpp
	// GameRect: left, right, bottom, top).
	float rectLeft, rectRight, rectBottom, rectTop;
	bool  keepAspect;       // Settings > Keep 4:3 Aspect
	bool  nativeRes;        // Settings > Render Resolution: Match Window (false = 1024 x 768)
	double elapsedSeconds;  // emulated time since the last new frame; 0 = redraw
};

// A new game frame: beams, game frame, window. Presents.
void vkr_render_frame(const VkrFrame& f);
// The last game frame again at the window's current size (window resize). If
// the game frame had to be rebuilt for the new size, the beams (kept until the
// game's next frame) are drawn into it again first.
void vkr_redraw(const VkrFrame& f);
// Presents a black frame (no game running).
void vkr_present_blank();

// Artwork layer pixels from artwork.cpp: 0 backdrop, 1 overlay, 2 shot sprite.
// rgba == nullptr drops the layer. RGBA8, bottom row first (as GL's TEX).
bool vkr_art_set_layer(int layer, const unsigned char* rgba, int w, int h);
