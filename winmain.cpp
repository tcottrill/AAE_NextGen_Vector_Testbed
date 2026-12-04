// Asteroid
// .cpp : Win32 entry + window proc (merged baseline template + high-perf emu loop)
//

#include <windows.h>
#include <string>

#include "framework.h"
#include "winmain.h"

#include "sys_log.h"
#include "rawinput.h"
#include "emulator.h"
#include "iniFile.h"
#include "crt_dialog.h"
#include "artwork.h"
#include "vk_renderer.h"
#include "monitor_select.h"
#include "vector_draw.h"

// To remove those stupid rounded corners in Windows 11
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")
// Per-Monitor V2 DPI: the monitor's DPI for the starting window size.
#include <ShellScalingApi.h>
#pragma comment(lib, "Shcore.lib")

#define MAX_LOADSTRING 100

// -----------------------------------------------------------------------------
// Baseline globals (resource-driven template)
// -----------------------------------------------------------------------------
HINSTANCE hInst;                                // current instance
WCHAR     szTitle[MAX_LOADSTRING];              // The title bar text
WCHAR     szWindowClass[MAX_LOADSTRING];        // the main window class name

// -----------------------------------------------------------------------------
// Extra globals 
// -----------------------------------------------------------------------------
static HWND g_hWnd = NULL;

// Track actual client size separately from SCREEN_W/SCREEN_H (requested size).
static int  g_clientW = 0;
static int  g_clientH = 0;

// Requested render size (client area target).
int SCREEN_W = 1024;
int SCREEN_H = 768;   // 4:3, the Asteroids monitor's aspect

// Throttle states.
static bool g_minimized = false;
static bool g_active = true;
static bool g_inSizeMove = false;

// -----------------------------------------------------------------------------
// Forward declarations (baseline)
// -----------------------------------------------------------------------------
ATOM                MyRegisterClass(HINSTANCE hInstance);
BOOL                InitInstance(HINSTANCE, int);
LRESULT CALLBACK    WndProc(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK    About(HWND, UINT, WPARAM, LPARAM);


// -----------------------------------------------------------------------------
// DisableRoundedCorners
// Disables the default rounded corners applied to windows on Windows 11.
// Has no effect on earlier Windows versions.
// -----------------------------------------------------------------------------
void DisableRoundedCorners(HWND hwnd)
{
	if (!hwnd) return;

	// Disable rounded corners on Windows 11
	DWM_WINDOW_CORNER_PREFERENCE preference = DWMWCP_DONOTROUND;
	HRESULT hr = DwmSetWindowAttribute(
		hwnd,
		DWMWA_WINDOW_CORNER_PREFERENCE,
		&preference,
		sizeof(preference)
	);

	if (FAILED(hr)) {
		LOG_ERROR("Failed to disable rounded corners (DwmSetWindowAttribute)");
	}
}


// -----------------------------------------------------------------------------
// Set the window title (ANSI)
// -----------------------------------------------------------------------------
void set_window_title(const char* title)
{
	if (!g_hWnd)
		return;

	SetWindowTextA(g_hWnd, title ? title : "");
}

// -----------------------------------------------------------------------------
// Get last error as std::string (ANSI-safe)
// -----------------------------------------------------------------------------
static std::string GetLastErrorStdStrA()
{
	DWORD error = GetLastError();
	if (!error)
		return std::string();

	LPSTR lpMsgBuf = nullptr;
	DWORD bufLen = FormatMessageA(
		FORMAT_MESSAGE_ALLOCATE_BUFFER |
		FORMAT_MESSAGE_FROM_SYSTEM |
		FORMAT_MESSAGE_IGNORE_INSERTS,
		NULL,
		error,
		MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
		(LPSTR)&lpMsgBuf,
		0,
		NULL);

	if (!bufLen || !lpMsgBuf)
		return std::string();

	std::string result(lpMsgBuf, lpMsgBuf + bufLen);
	LocalFree(lpMsgBuf);
	return result;
}

// -----------------------------------------------------------------------------
// Popup a Windows Error Message, Allegro Style
// -----------------------------------------------------------------------------
void allegro_message(const char* title, const char* message)
{
	MessageBoxA(NULL,
		message ? message : "",
		title ? title : "",
		MB_ICONEXCLAMATION | MB_OK);
}

// -----------------------------------------------------------------------------
// Return the Window Handle
// -----------------------------------------------------------------------------
HWND win_get_window()
{
	return g_hWnd;
}

void win_get_client_size(int* w, int* h)
{
	if (w) *w = g_clientW;
	if (h) *h = g_clientH;
}

// -----------------------------------------------------------------------------
// Settings > Renderer (OpenGL / Vulkan). Stored in game.ini [main] renderer
// and read by emu_init before any graphics start, so a change applies the
// next time the program starts (emulator.cpp; Vulkan: vk_renderer.cpp).
// -----------------------------------------------------------------------------
static RendererKind g_renderer = RENDERER_OPENGL;

RendererKind win_get_renderer()
{
	return g_renderer;
}

static void UpdateRendererMenu()
{
	HMENU menu = GetMenu(g_hWnd);
	if (!menu) return;
	CheckMenuRadioItem(menu, IDM_RENDERER_OPENGL, IDM_RENDERER_VULKAN,
		(g_renderer == RENDERER_VULKAN) ? IDM_RENDERER_VULKAN : IDM_RENDERER_OPENGL,
		MF_BYCOMMAND);
}

// Settings > HDR Output (Vulkan). Stored in game.ini [main] hdr. Read by
// emu_init before Vulkan starts; a change switches a running Vulkan window
// live. HDR10 is used only while Windows HDR is on for the window's display.
static bool g_hdr = false;

// The menu bar also carries a right-aligned HDR status item (click to toggle):
// "HDR: ON" only while HDR10 is really being output, "HDR: ON (not active)"
// when the setting is on but the output is SDR (OpenGL renderer, Windows HDR
// off), "HDR: OFF" otherwise. A timer re-checks it, since the output can
// change without a menu click (Windows HDR toggled, window moved).
static const UINT_PTR kHdrTimer = 2;
static int g_hdrShown = -1;   // state the status item shows; -1 = not drawn yet

static void UpdateHdrMenu()
{
	HMENU menu = GetMenu(g_hWnd);
	if (!menu) return;
	CheckMenuItem(menu, IDM_HDR_OUTPUT, MF_BYCOMMAND | (g_hdr ? MF_CHECKED : MF_UNCHECKED));

	const int state = !g_hdr ? 0 : (vkr_hdr_active() ? 1 : 2);
	if (state == g_hdrShown) return;
	static const wchar_t* const kText[] = { L"HDR: OFF", L"HDR: ON", L"HDR: ON (not active)" };
	MENUITEMINFOW mi{ sizeof(mi) };
	mi.fMask = MIIM_FTYPE | MIIM_STRING;
	mi.fType = MFT_STRING | MFT_RIGHTJUSTIFY;
	mi.dwTypeData = const_cast<wchar_t*>(kText[state]);
	if (g_hdrShown < 0) {
		mi.fMask |= MIIM_ID;
		mi.wID = IDM_HDR_STATUS;
		InsertMenuItemW(menu, GetMenuItemCount(menu), TRUE, &mi);
	}
	else SetMenuItemInfoW(menu, IDM_HDR_STATUS, FALSE, &mi);
	g_hdrShown = state;
	DrawMenuBar(g_hWnd);
}

static void ToggleHdr(HWND hWnd)
{
	g_hdr = !g_hdr;
	set_config_int("main", "hdr", g_hdr ? 1 : 0);
	UpdateHdrMenu();
	LOG_INFO("HDR output set to %s", g_hdr ? "on" : "off");
	if (!g_hdr) {
		if (vkr_active()) { vkr_set_hdr(false); emu_redraw(); }
		return;
	}
	if (!vkr_active()) {
		MessageBoxA(hWnd,
			"HDR Output is saved. It works with the Vulkan renderer: choose Settings > Renderer > Vulkan "
			"and restart the program.",
			"HDR Output", MB_ICONINFORMATION | MB_OK);
		return;
	}
	vkr_set_hdr(true);
	emu_redraw();
	if (!vkr_hdr_active())
		MessageBoxA(hWnd,
			"HDR Output is on, but the picture stays SDR: Windows HDR is off for this display, "
			"or the display does not offer HDR10.\n\n"
			"Turn on Use HDR in Windows Settings > System > Display. The reason is in emulatorlog.txt.",
			"HDR Output", MB_ICONINFORMATION | MB_OK);
}

// Settings > Keep 4:3 Aspect: letterbox the picture, or stretch it over the
// whole client area. Stored in game.ini [main] keep_aspect.
static bool g_keepAspect = true;

bool win_get_keep_aspect()
{
	return g_keepAspect;
}

static void UpdateAspectMenu()
{
	HMENU menu = GetMenu(g_hWnd);
	if (menu) CheckMenuItem(menu, IDM_KEEP_ASPECT, MF_BYCOMMAND | (g_keepAspect ? MF_CHECKED : MF_UNCHECKED));
}

// Settings > Render Resolution: Match Window draws the game frame at the
// picture's size on screen; 1024 draws it at 1024 x 768 and scales that up.
// Stored in game.ini [main] render_res (0 = match window, 1024).
static bool g_renderNative = true;

bool win_get_render_native()
{
	return g_renderNative;
}

static void UpdateResolutionMenu()
{
	HMENU menu = GetMenu(g_hWnd);
	if (!menu) return;
	CheckMenuRadioItem(menu, IDM_RES_NATIVE, IDM_RES_1024,
		g_renderNative ? IDM_RES_NATIVE : IDM_RES_1024, MF_BYCOMMAND);
}

static void SelectResolution(bool native)
{
	if (native == g_renderNative) return;
	g_renderNative = native;
	set_config_int("main", "render_res", native ? 0 : 1024);
	UpdateResolutionMenu();
	emu_redraw();   // rebuilds the frame at the new size and redraws the beams
}

// Settings > Area-Coverage Line Edges (vector_draw.h). Stored in game.ini
// [main] line_area_coverage (1 = on, 0 = the old centre-sampled edges).
static void UpdateAreaCoverageMenu()
{
	HMENU menu = GetMenu(g_hWnd);
	if (menu) CheckMenuItem(menu, IDM_AREA_COVERAGE, MF_BYCOMMAND | (beam_get_area_coverage() ? MF_CHECKED : MF_UNCHECKED));
}

// Settings > Artwork (Backdrop) / Overlay / Textured Shots (artwork.h).
static void UpdateArtMenu()
{
	HMENU menu = GetMenu(g_hWnd);
	if (!menu) return;
	CheckMenuItem(menu, IDM_ART_BACKDROP, MF_BYCOMMAND | (art_get_backdrop_enabled() ? MF_CHECKED : MF_UNCHECKED));
	CheckMenuItem(menu, IDM_ART_OVERLAY, MF_BYCOMMAND | (art_get_overlay_enabled() ? MF_CHECKED : MF_UNCHECKED));
	CheckMenuItem(menu, IDM_SHOTS_TEXTURED, MF_BYCOMMAND | (art_get_shots_textured() ? MF_CHECKED : MF_UNCHECKED));
}

// Settings > Game: Asteroids / Asteroids Deluxe. Stored in game.ini [main] game.
static void UpdateGameMenu()
{
	HMENU menu = GetMenu(g_hWnd);
	if (!menu) return;
	// One item per game; their IDs are not contiguous, so no radio range.
	const UINT ids[GAME_COUNT] = { IDM_GAME_ASTEROID, IDM_GAME_ASTDELUX, IDM_GAME_SPACDUEL, IDM_GAME_SOLARQ, IDM_GAME_STARWARS };
	for (int g = 0; g < GAME_COUNT; g++)
		CheckMenuItem(menu, ids[g], MF_BYCOMMAND | (emu_get_game() == g ? MF_CHECKED : MF_UNCHECKED));
}

static void SelectGame(int game)
{
	if (game == emu_get_game()) return;
	emu_select_game(game);
	set_config_int("main", "game", emu_get_game());
	UpdateGameMenu();
	crt_dialog_refresh();   // afterglow and bloom settings are per game
}

// Live resize: Windows runs its own modal loop while the frame is dragged, so
// the main loop stops. A timer keeps the game running inside that loop, and
// every WM_SIZE re-presents the last frame at the new size straight away.
static const UINT_PTR kResizeTimer = 1;

static void LoadRendererSetting()
{
	g_keepAspect = get_config_int("main", "keep_aspect", 1) != 0;
	UpdateAspectMenu();
	g_renderNative = get_config_int("main", "render_res", 0) != 1024;
	UpdateResolutionMenu();
	beam_set_area_coverage(get_config_int("main", "line_area_coverage", 1) != 0);
	UpdateAreaCoverageMenu();
	UpdateGameMenu();
	UpdateArtMenu();

	g_renderer = (get_config_int("main", "renderer", RENDERER_OPENGL) == RENDERER_VULKAN)
		? RENDERER_VULKAN : RENDERER_OPENGL;
	UpdateRendererMenu();

	g_hdr = get_config_int("main", "hdr", 0) != 0;
	UpdateHdrMenu();
	SetTimer(g_hWnd, kHdrTimer, 1000, NULL);
}

// Settings > Fullscreen (Alt+Enter): a borderless window over the whole
// monitor the window is on, with the menu bar taken off. Stored in game.ini
// [main] fullscreen and applied at startup. Alt+Enter goes back to the window
// at the size and place it had.
static void RefreshClientSizeFromWindow(HWND hwnd);

static const DWORD kWindowedStyle =WS_OVERLAPPEDWINDOW | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
static const DWORD kFullscreenStyle = WS_POPUP | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
static bool g_fullscreen = false;
static WINDOWPLACEMENT g_windowedPlacement{ sizeof(WINDOWPLACEMENT) };
static HMENU g_savedMenu = NULL;   // the menu bar while it is off in fullscreen

static void FitToMonitor(HWND hWnd)
{
	const RECT r = monsel::FromWindow(hWnd).monitorRect;
	SetWindowPos(hWnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top,
		SWP_FRAMECHANGED | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
}

static void SetFullscreen(HWND hWnd, bool on)
{
	if (on == g_fullscreen) return;
	g_fullscreen = on;
	if (on) {
		g_windowedPlacement.length = sizeof(g_windowedPlacement);
		GetWindowPlacement(hWnd, &g_windowedPlacement);
		g_savedMenu = GetMenu(hWnd);
		CheckMenuItem(g_savedMenu, IDM_FULLSCREEN, MF_BYCOMMAND | MF_CHECKED);
		SetMenu(hWnd, NULL);
		SetWindowLongPtrW(hWnd, GWL_STYLE, kFullscreenStyle | WS_VISIBLE);
		FitToMonitor(hWnd);
	}
	else {
		SetWindowLongPtrW(hWnd, GWL_STYLE, kWindowedStyle | WS_VISIBLE);
		SetMenu(hWnd, g_savedMenu);
		g_savedMenu = NULL;
		SetWindowPlacement(hWnd, &g_windowedPlacement);
		SetWindowPos(hWnd, NULL, 0, 0, 0, 0,
			SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER);
		CheckMenuItem(GetMenu(hWnd), IDM_FULLSCREEN, MF_BYCOMMAND | MF_UNCHECKED);
		g_hdrShown = 3;   // the status item is still there; force a text refresh
		UpdateHdrMenu();
	}
	set_config_int("main", "fullscreen", on ? 1 : 0);
	LOG_INFO("Fullscreen %s", on ? "on" : "off");
	RefreshClientSizeFromWindow(hWnd);
	emu_redraw();
}

static void SelectRenderer(HWND hWnd, RendererKind r)
{
	if (r == g_renderer) return;
	g_renderer = r;
	set_config_int("main", "renderer", (int)r);
	UpdateRendererMenu();
	LOG_INFO("Renderer set to %s", r == RENDERER_VULKAN ? "Vulkan" : "OpenGL");

	MessageBoxA(hWnd,
		r == RENDERER_VULKAN
			? "Vulkan is saved as the renderer. It takes over the next time the program starts."
			: "OpenGL is saved as the renderer. It takes over the next time the program starts.",
		"Renderer", MB_ICONINFORMATION | MB_OK);
}

// -----------------------------------------------------------------------------
// Update client size and projection/ortho
// -----------------------------------------------------------------------------
static void UpdateClientSizeAndOrtho(HWND hwnd, int newClientW, int newClientH)
{
	(void)hwnd;

	if (newClientW <= 0 || newClientH <= 0)
		return;

	g_clientW = newClientW;
	g_clientH = newClientH;

	// If you have a projection/viewport function, call it here.
	// Example:
	// ViewOrtho(g_clientW, g_clientH);
}

// -----------------------------------------------------------------------------
// Query current client size and apply projection
// -----------------------------------------------------------------------------
static void RefreshClientSizeFromWindow(HWND hwnd)
{
	RECT rc;
	GetClientRect(hwnd, &rc);
	UpdateClientSizeAndOrtho(hwnd, (int)(rc.right - rc.left), (int)(rc.bottom - rc.top));
}

// -----------------------------------------------------------------------------
// High-performance message drain
// Returns false if WM_QUIT was received.
// -----------------------------------------------------------------------------
static bool PumpAllMessages(MSG& msg, HACCEL hAccelTable)
{
	while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
	{
		if (msg.message == WM_QUIT)
			return false;

		// Tab / Enter / Esc in the CRT Effects window.
		if (crt_dialog_pre_translate(&msg))
			continue;

		// Preserve baseline accelerator behavior.
		if (!TranslateAcceleratorW(msg.hwnd, hAccelTable, &msg))
		{
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
	}
	return true;
}

// -----------------------------------------------------------------------------
// WinMain 
// -----------------------------------------------------------------------------
int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
	_In_opt_ HINSTANCE hPrevInstance,
	_In_ LPWSTR lpCmdLine,
	_In_ int nCmdShow)
{
	UNREFERENCED_PARAMETER(hPrevInstance);
	UNREFERENCED_PARAMETER(lpCmdLine);

	// Per-Monitor V2 DPI awareness, before any window exists: the client area
	// is then in real pixels, so the game frame (Render Resolution > Match
	// Window) is drawn at the display's own resolution instead of being
	// stretched by Windows at scaling above 100%. Menus, dialogs and the
	// title bar are scaled by Windows; the window size is set per DPI below
	// and on WM_DPICHANGED.
	if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
		SetProcessDPIAware();

	// Initialize global strings (baseline)
	LoadStringW(hInstance, IDS_APP_TITLE, szTitle, MAX_LOADSTRING);
	LoadStringW(hInstance, IDC_ASTEROIDSOPENGL, szWindowClass, MAX_LOADSTRING);

	// Register class (baseline function, but updated style inside)
	MyRegisterClass(hInstance);

	// Perform application initialization (baseline function, but window creation updated inside)
	if (!InitInstance(hInstance, nCmdShow))
		return FALSE;

	HACCEL hAccelTable = LoadAcceleratorsW(hInstance, MAKEINTRESOURCEW(IDC_ASTEROIDSOPENGL));

	DisableRoundedCorners(g_hWnd);

	// -------------------------------------------------------------------------
	// Initialize subsystems 
	// -------------------------------------------------------------------------
	LogOpen("emulatorlog.txt");
	LOG_INFO("Opening Log");

	if (FAILED(RawInput_Initialize(g_hWnd)))
	{
		MessageBoxA(g_hWnd, "Failed to initialize raw input.", "Error", MB_ICONERROR);
		// Continue anyway, matching your current behavior.
	}

	// Establish initial client sizing
	RefreshClientSizeFromWindow(g_hWnd);

	emu_init();
	LoadRendererSetting();   // game.ini is open once emu_init has run
	if (get_config_int("main", "fullscreen", 0) != 0)
		SetFullscreen(g_hWnd, true);

	// -------------------------------------------------------------------------
	// Main loop (high-performance emulation pump)
	// -------------------------------------------------------------------------
	MSG msg;
	ZeroMemory(&msg, sizeof(msg));

	while (true)
	{
		// Drain all pending messages first (low latency).
		if (!PumpAllMessages(msg, hAccelTable))
			break;

		// If minimized/inactive/sizing, do not peg a core.
		if (g_minimized || !g_active || g_inSizeMove)
		{
			MsgWaitForMultipleObjectsEx(
				0, NULL,
				INFINITE,
				QS_ALLINPUT,
				MWMO_INPUTAVAILABLE);
			continue;
		}

		// Normal running: run emulator update at full speed.
		emu_update();
	}

	// -------------------------------------------------------------------------
	// Shutdown
	// -------------------------------------------------------------------------
	emu_end();

	RawInput_Shutdown();

	LOG_INFO("Closing Log");
	LogClose();

	return (int)msg.wParam;
}
//
//  FUNCTION: MyRegisterClass()
//
//  PURPOSE: Registers the window class.
//
ATOM MyRegisterClass(HINSTANCE hInstance)
{
	WNDCLASSEXW wcex;
	ZeroMemory(&wcex, sizeof(wcex));

	wcex.cbSize = sizeof(WNDCLASSEXW);

	// Current winmain wants CS_OWNDC; keep baseline redraw flags too.
	wcex.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;

	wcex.lpfnWndProc = WndProc;
	wcex.cbClsExtra = 0;
	wcex.cbWndExtra = 0;
	wcex.hInstance = hInstance;
	wcex.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_ASTEROIDSOPENGL));
	wcex.hCursor = LoadCursorW(nullptr, IDC_ARROW);

	// Black background to match emulator default.
	wcex.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);

	// Keep baseline resources: menu + class name.
	wcex.lpszMenuName = MAKEINTRESOURCEW(IDC_ASTEROIDSOPENGL);
	wcex.lpszClassName = szWindowClass;
	wcex.hIconSm = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_SMALL));

	return RegisterClassExW(&wcex);
}

//
//   FUNCTION: InitInstance(HINSTANCE, int)
//
//   PURPOSE: Saves instance handle and creates main window
//
BOOL InitInstance(HINSTANCE hInstance, int nCmdShow)
{
	hInst = hInstance;

	const DWORD dwExStyle = WS_EX_APPWINDOW;
	const DWORD dwStyle = WS_OVERLAPPEDWINDOW | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;

	// Requested client size is SCREEN_W/SCREEN_H at 100% scaling, scaled to
	// the primary monitor's DPI (the window opens there).
	const monsel::MonitorDesc primary = monsel::Primary();
	UINT dpiX = 96, dpiY = 96;
	if (FAILED(GetDpiForMonitor(primary.handle, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) || dpiX == 0)
		dpiX = 96;
	RECT wr;
	wr.left = 0;
	wr.top = 0;
	wr.right = MulDiv(SCREEN_W, (int)dpiX, 96);
	wr.bottom = MulDiv(SCREEN_H, (int)dpiX, 96);

	AdjustWindowRectExForDpi(&wr, dwStyle, TRUE, dwExStyle, dpiX);

	const int winW = (wr.right - wr.left);
	const int winH = (wr.bottom - wr.top);

	// Centred in the primary monitor's work area (excludes taskbar).
	const RECT start = monsel::CenterInWorkArea(winW, winH, primary);
	const int posX = start.left;
	const int posY = start.top;

	HWND hWnd = CreateWindowExW(
		dwExStyle,
		szWindowClass,
		szTitle,
		dwStyle,
		posX, posY,
		winW, winH,
		nullptr,
		nullptr,
		hInstance,
		nullptr);

	if (!hWnd)
	{
		// Use ANSI error string for a simple popup.
		std::string err = GetLastErrorStdStrA();
		if (err.empty()) err = "CreateWindowExW failed.";
		MessageBoxA(NULL, err.c_str(), "ERROR", MB_OK | MB_ICONEXCLAMATION);
		return FALSE;
	}

	g_hWnd = hWnd;

	ShowWindow(hWnd, nCmdShow);
	UpdateWindow(hWnd);

	SetForegroundWindow(hWnd);
	SetFocus(hWnd);

	return TRUE;
}

//
//  FUNCTION: WndProc(HWND, UINT, WPARAM, LPARAM)
//
//  PURPOSE: Processes messages for the main window.
//
LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_COMMAND:
	{
		int wmId = LOWORD(wParam);
		switch (wmId)
		{
		case IDM_ABOUT:
			DialogBoxW(hInst, MAKEINTRESOURCEW(IDD_ABOUTBOX), hWnd, About);
			return 0;

		case IDM_EXIT:
			DestroyWindow(hWnd);
			return 0;

		case IDM_RENDERER_OPENGL:
			SelectRenderer(hWnd, RENDERER_OPENGL);
			return 0;

		case IDM_RENDERER_VULKAN:
			SelectRenderer(hWnd, RENDERER_VULKAN);
			return 0;

		case IDM_HDR_OUTPUT:
		case IDM_HDR_STATUS:
			ToggleHdr(hWnd);
			return 0;

		case IDM_FULLSCREEN:
			SetFullscreen(hWnd, !g_fullscreen);
			return 0;

		case IDM_KEEP_ASPECT:
			g_keepAspect = !g_keepAspect;
			set_config_int("main", "keep_aspect", g_keepAspect ? 1 : 0);
			UpdateAspectMenu();
			emu_redraw();
			return 0;

		case IDM_RES_NATIVE:
			SelectResolution(true);
			return 0;

		case IDM_RES_1024:
			SelectResolution(false);
			return 0;

		case IDM_AREA_COVERAGE:
			beam_set_area_coverage(!beam_get_area_coverage());
			set_config_int("main", "line_area_coverage", beam_get_area_coverage() ? 1 : 0);
			UpdateAreaCoverageMenu();
			emu_redraw();
			return 0;

		case IDM_GAME_ASTEROID:
			SelectGame(GAME_ASTEROID);
			return 0;

		case IDM_GAME_ASTDELUX:
			SelectGame(GAME_ASTDELUX);
			return 0;

		case IDM_GAME_SPACDUEL:
			SelectGame(GAME_SPACDUEL);
			return 0;

		case IDM_GAME_SOLARQ:
			SelectGame(GAME_SOLARQ);
			return 0;

		case IDM_GAME_STARWARS:
			SelectGame(GAME_STARWARS);
			return 0;

		case IDM_CRT_EFFECTS:
			crt_dialog_show(hWnd);
			return 0;

		case IDM_ART_BACKDROP:
			art_set_backdrop_enabled(!art_get_backdrop_enabled());
			UpdateArtMenu();
			emu_apply_art_settings();
			return 0;

		case IDM_ART_OVERLAY:
			art_set_overlay_enabled(!art_get_overlay_enabled());
			UpdateArtMenu();
			emu_apply_art_settings();
			return 0;

		case IDM_SHOTS_TEXTURED:
			art_set_shots_textured(!art_get_shots_textured());
			UpdateArtMenu();
			emu_apply_art_settings();
			return 0;

		default:
			return DefWindowProcW(hWnd, message, wParam, lParam);
		}
	}

	case WM_CLOSE:
		DestroyWindow(hWnd);
		return 0;

	case WM_DESTROY:
		if (g_savedMenu) { DestroyMenu(g_savedMenu); g_savedMenu = NULL; }   // detached in fullscreen
		PostQuitMessage(0);
		return 0;

	case WM_DISPLAYCHANGE:
		// A monitor was added, removed or changed mode: keep the picture on a
		// monitor that is still there.
		if (g_fullscreen)
			FitToMonitor(hWnd);
		else {
			RECT wr;
			GetWindowRect(hWnd, &wr);
			if (!monsel::IsRectVisible(wr)) {
				const RECT c = monsel::CenterInWorkArea(wr.right - wr.left, wr.bottom - wr.top, monsel::Primary());
				SetWindowPos(hWnd, NULL, c.left, c.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
			}
		}
		return DefWindowProcW(hWnd, message, wParam, lParam);

	case WM_SYSKEYDOWN:
		// Alt+Enter: fullscreen on/off (bit 29 = Alt held, bit 30 = key repeat).
		if (wParam == VK_RETURN && (lParam & (1 << 29)) && !(lParam & (1 << 30))) {
			SetFullscreen(hWnd, !g_fullscreen);
			return 0;
		}
		return DefWindowProcW(hWnd, message, wParam, lParam);

	case WM_SYSCHAR:
		if (wParam == VK_RETURN) return 0;   // no beep for Alt+Enter
		return DefWindowProcW(hWnd, message, wParam, lParam);

	case WM_ACTIVATEAPP:
		g_active = (wParam != 0);
		return 0;

	case WM_ENTERSIZEMOVE:
		g_inSizeMove = true;
		SetTimer(hWnd, kResizeTimer, USER_TIMER_MINIMUM, NULL);
		return 0;

	case WM_EXITSIZEMOVE:
		g_inSizeMove = false;
		KillTimer(hWnd, kResizeTimer);
		RefreshClientSizeFromWindow(hWnd);
		return 0;

	case WM_TIMER:
		if (wParam == kHdrTimer)
		{
			UpdateHdrMenu();
			return 0;
		}
		if (wParam == kResizeTimer && g_inSizeMove)
		{
			emu_update();   // keeps the game running and drawing while dragging
			return 0;
		}
		return DefWindowProcW(hWnd, message, wParam, lParam);

	case WM_ERASEBKGND:
		return 1;   // GL paints the whole client; skipping the erase stops flicker

	case WM_SIZE:
	{
		if (wParam == SIZE_MINIMIZED)
		{
			g_minimized = true;
			return 0;
		}

		g_minimized = false;

		const int newW = (int)LOWORD(lParam);
		const int newH = (int)HIWORD(lParam);
		UpdateClientSizeAndOrtho(hWnd, newW, newH);
		emu_redraw();   // show the frame at the new size right away
		return 0;
	}

	case WM_DPICHANGED:
	{
		// Moved to a monitor with other scaling (or the scaling changed):
		// take Windows' suggested rect, or refill the monitor in fullscreen.
		// WM_SIZE then resizes the game frame.
		if (g_fullscreen)
			FitToMonitor(hWnd);
		else
		{
			const RECT* r = (const RECT*)lParam;
			SetWindowPos(hWnd, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
				SWP_NOZORDER | SWP_NOACTIVATE);
		}
		return 0;
	}

	case WM_INPUT:
		RawInput_ProcessInput(hWnd, wParam, lParam);
		return 0;

	case WM_SETCURSOR:
		if (LOWORD(lParam) == HTCLIENT)
		{
			SetCursor(NULL);
			return TRUE;
		}
		return DefWindowProcW(hWnd, message, wParam, lParam);

	case WM_SYSCOMMAND:
	{
		switch (wParam & 0xFFF0)
		{
		case SC_SCREENSAVE:
		case SC_MONITORPOWER:
			return 0;
		case SC_KEYMENU:
			return 0;
		default:
			break;
		}
		return DefWindowProcW(hWnd, message, wParam, lParam);
	}

	case WM_KEYDOWN:
		if (wParam == VK_ESCAPE)
		{
			DestroyWindow(hWnd);
			return 0;
		}
		return 0;

	case WM_PAINT:
	{
		PAINTSTRUCT ps;
		HDC hdc = BeginPaint(hWnd, &ps);
		(void)hdc;
		EndPaint(hWnd, &ps);
		return 0;
	}

	default:
		return DefWindowProcW(hWnd, message, wParam, lParam);
	}
}

// Message handler for about box (baseline unchanged).
INT_PTR CALLBACK About(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam)
{
	UNREFERENCED_PARAMETER(lParam);

	switch (message)
	{
	case WM_INITDIALOG:
		return (INT_PTR)TRUE;

	case WM_COMMAND:
		if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)
		{
			EndDialog(hDlg, LOWORD(wParam));
			return (INT_PTR)TRUE;
		}
		break;
	}
	return (INT_PTR)FALSE;
}
