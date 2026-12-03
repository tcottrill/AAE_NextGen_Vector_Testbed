// -----------------------------------------------------------------------------
// vk_present_win32.cpp - IPresentSurface for the program's Win32 window, from
// AAE's Win32PresentSurface (system/window/winmain.cpp). vulkan-1.dll is
// loaded at run time; nothing links vulkan-1.lib.
// Copyright (C) 2026 Tim Cottrill - GNU GPL v3 or later.
// -----------------------------------------------------------------------------
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#define VK_USE_PLATFORM_WIN32_KHR
#include <vulkan/vulkan.h>
#include "sys_window.h"
#include "sys_log.h"

extern HWND win_get_window();
void win_get_client_size(int* w, int* h);

namespace {

class Win32PresentSurface : public IPresentSurface
{
public:
	void SwapBuffers() override {}   // Vulkan presents through sys_vk

	void GetDrawableSize(int* w, int* h) const override
	{
		win_get_client_size(w, h);
	}

	const char* const* RequiredVkInstanceExtensions(uint32_t* count) const override
	{
		static const char* kExtensions[] = { "VK_KHR_surface", "VK_KHR_win32_surface" };
		if (count) *count = 2;
		return kExtensions;
	}

	bool CreateVkSurface(void* instance, void* outSurface) override
	{
		HWND hwnd = win_get_window();
		if (!instance || !outSurface || !hwnd)
		{
			LOG_ERROR("Win32PresentSurface::CreateVkSurface: bad args or no window");
			return false;
		}
		HMODULE loader = LoadLibraryA("vulkan-1.dll");
		if (!loader)
		{
			LOG_ERROR("Win32PresentSurface::CreateVkSurface: vulkan-1.dll not found");
			return false;
		}
		PFN_vkGetInstanceProcAddr gipa =
			(PFN_vkGetInstanceProcAddr)GetProcAddress(loader, "vkGetInstanceProcAddr");
		PFN_vkCreateWin32SurfaceKHR create = gipa
			? (PFN_vkCreateWin32SurfaceKHR)gipa((VkInstance)instance, "vkCreateWin32SurfaceKHR")
			: nullptr;
		bool ok = false;
		if (create)
		{
			VkWin32SurfaceCreateInfoKHR sci{ VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR };
			sci.hinstance = GetModuleHandleW(nullptr);
			sci.hwnd = hwnd;
			const VkResult r = create((VkInstance)instance, &sci, nullptr, (VkSurfaceKHR*)outSurface);
			ok = (r == VK_SUCCESS);
			if (!ok) LOG_ERROR("Win32PresentSurface::CreateVkSurface: vkCreateWin32SurfaceKHR failed (VkResult=%d)", (int)r);
		}
		else LOG_ERROR("Win32PresentSurface::CreateVkSurface: vkCreateWin32SurfaceKHR not available");
		FreeLibrary(loader);   // refcounted; sys_vk holds its own reference
		return ok;
	}
};

} // namespace

IPresentSurface& vk_window_surface()
{
	static Win32PresentSurface s;
	return s;
}
