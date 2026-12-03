// -----------------------------------------------------------------------------
// sys_window.h - The presentation contract sys_vk.cpp needs (from AAE's
// system/window/sys_window.h, cut down to the present surface only: this
// program has one Win32 window, see vk_present_win32.cpp).
// Copyright (C) 2026 Tim Cottrill - GNU GPL v3 or later.
// -----------------------------------------------------------------------------
#pragma once
#include <stdint.h>

// Display HDR state as the platform reports it for the monitor the window is
// on. known=false means the platform could not tell.
struct DisplayHdrInfo {
	bool  known;
	bool  hdrEnabled;
	float maxNits;
};

class IPresentSurface {
public:
	virtual ~IPresentSurface() = default;

	virtual bool QueryDisplayHdr(DisplayHdrInfo* out) const { (void)out; return false; }

	virtual void SwapBuffers() = 0;
	virtual void GetDrawableSize(int* w, int* h) const = 0;

	// VK_KHR_surface plus the platform extension, NULL-free array of *count.
	virtual const char* const* RequiredVkInstanceExtensions(uint32_t* count) const = 0;

	// The void* are VkInstance and VkSurfaceKHR*. Returns false on failure.
	virtual bool CreateVkSurface(void* instance, void* outSurface) = 0;
};

// The present surface for the program's window (vk_present_win32.cpp).
IPresentSurface& vk_window_surface();
