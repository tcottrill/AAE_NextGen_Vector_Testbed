// Settings > CRT Effects window. Same layout as PetGPT's CRT Monitor Settings
// dialog (wx/crt_dialog.cpp), in plain Win32: enable checkbox, one row per
// knob (label, slider, value box), Restore Defaults and Close.

#include "crt_dialog.h"
#include "crt_post.h"

#include <commctrl.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>

#pragma comment(lib, "comctl32.lib")
// Common Controls 6 for native-looking sliders, buttons and checkboxes.
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

static const wchar_t* kClass = L"CrtEffectsWindow";
enum {
    ID_ENABLE = 100, ID_DEFAULTS = 101, ID_CLOSE = 102,
    ID_SLIDER0 = 200, ID_VALUE0 = 300,
};
static const int kSliderMax = 1000;

static HWND  s_wnd = nullptr;
static HFONT s_font = nullptr;
static HWND  s_enable = nullptr;
static HWND  s_slider[CRT_KNOB_COUNT];
static HWND  s_value[CRT_KNOB_COUNT];
static bool  s_syncing = false;   // suppress EN_CHANGE-style feedback while filling the controls

static void set_value_text(int i, float v)
{
    wchar_t buf[32];
    swprintf(buf, 32, L"%.2f", v);
    SetWindowTextW(s_value[i], buf);
}

static int slider_pos(int i, float v)
{
    float lo, hi, step;
    crt_knob_range(i, &lo, &hi, &step);
    return hi > lo ? (int)std::lround((v - lo) * kSliderMax / (hi - lo)) : 0;
}

static void sync_all()
{
    s_syncing = true;
    // Every setting is per game: the title says which game is being tuned.
    wchar_t game[64], title[128];
    MultiByteToWideChar(CP_UTF8, 0, crt_game_name(), -1, game, 64);
    swprintf(title, 128, L"CRT Effects - %s", game);
    SetWindowTextW(s_wnd, title);
    SendMessageW(s_enable, BM_SETCHECK, crt_get_enabled() ? BST_CHECKED : BST_UNCHECKED, 0);
    for (int i = 0; i < CRT_KNOB_COUNT; ++i) {
        const float v = crt_get_knob(i);
        SendMessageW(s_slider[i], TBM_SETPOS, TRUE, slider_pos(i, v));
        set_value_text(i, v);
        // A knob with no effect for this game (the mask on a black-and-white tube) is greyed.
        const BOOL on = crt_knob_available(i) ? TRUE : FALSE;
        EnableWindow(s_slider[i], on);
        EnableWindow(s_value[i], on);
    }
    s_syncing = false;
}

// Slider moved: value from the position, snapped to the knob's step.
static void on_slider(int i)
{
    float lo, hi, step;
    crt_knob_range(i, &lo, &hi, &step);
    const int pos = (int)SendMessageW(s_slider[i], TBM_GETPOS, 0, 0);
    float v = lo + (hi - lo) * pos / (float)kSliderMax;
    if (step > 0.0f) v = lo + std::round((v - lo) / step) * step;
    crt_set_knob(i, v);
    set_value_text(i, crt_get_knob(i));
}

// Value typed: apply on Enter or when the box loses focus.
static void on_value(int i)
{
    wchar_t buf[32];
    GetWindowTextW(s_value[i], buf, 32);
    wchar_t* end = nullptr;
    const double v = wcstod(buf, &end);
    if (end != buf) crt_set_knob(i, (float)v);
    s_syncing = true;
    SendMessageW(s_slider[i], TBM_SETPOS, TRUE, slider_pos(i, crt_get_knob(i)));
    set_value_text(i, crt_get_knob(i));
    s_syncing = false;
}

static HWND add(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style,
                int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
        parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)s_font, FALSE);
    return c;
}

static void build_controls(HWND wnd, int dpi)
{
    auto S = [dpi](int v) { return MulDiv(v, dpi, 96); };
    const int margin = S(12), rowH = S(26), labelW = S(130), sliderW = S(230), valueW = S(70);
    int y = margin;

    s_enable = add(wnd, L"BUTTON", L"Enable CRT effects", BS_AUTOCHECKBOX | WS_TABSTOP,
        margin, y, S(200), S(22), ID_ENABLE);
    y += S(24);
    add(wnd, L"STATIC", L"Settings are saved separately for each game.", SS_LEFT,
        margin, y, S(400), S(18), -1);
    y += S(26);

    // Each group of knobs gets a heading; every group after the first also
    // gets a dividing line above it.
    static const struct { int first; const wchar_t* title; } kSections[] = {
        { CRT_K_BLUR_H,  L"Beam and picture" },
        { CRT_K_PERSIST, L"Phosphor afterglow" },
        { CRT_K_WBOOST,  L"White level" },
        { CRT_K_BLOOM,   L"Bloom" },
        { CRT_K_HDR_PAPER, L"HDR output (Vulkan, Settings > HDR Output)" },
        { CRT_K_LINE_WIDTH, L"Vector lines" },
        { CRT_K_MASK, L"Shadow mask (colour games only)" },
    };
    const int rowW = labelW + sliderW + S(8) + valueW;
    size_t nextSection = 0;

    for (int i = 0; i < CRT_KNOB_COUNT; ++i) {
        if (nextSection < std::size(kSections) && i == kSections[nextSection].first) {
            if (nextSection > 0) {
                y += S(6);
                add(wnd, L"STATIC", L"", SS_ETCHEDHORZ, margin, y, rowW, S(2), -1);
                y += S(8);
            }
            add(wnd, L"STATIC", kSections[nextSection].title, SS_LEFT,
                margin, y, rowW, S(18), -1);
            y += S(22);
            ++nextSection;
        }
        wchar_t label[64];
        MultiByteToWideChar(CP_UTF8, 0, crt_knob_label(i), -1, label, 64);
        add(wnd, L"STATIC", label, SS_LEFT | SS_CENTERIMAGE,
            margin, y, labelW, S(22), -1);
        s_slider[i] = add(wnd, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP,
            margin + labelW, y, sliderW, S(24), ID_SLIDER0 + i);
        SendMessageW(s_slider[i], TBM_SETRANGE, FALSE, MAKELPARAM(0, kSliderMax));
        SendMessageW(s_slider[i], TBM_SETPAGESIZE, 0, kSliderMax / 20);
        s_value[i] = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_RIGHT,
            margin + labelW + sliderW + S(8), y, valueW, S(22),
            wnd, (HMENU)(INT_PTR)(ID_VALUE0 + i), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(s_value[i], WM_SETFONT, (WPARAM)s_font, FALSE);
        y += rowH;
    }

    y += S(10);
    const int totalW = labelW + sliderW + S(8) + valueW;
    add(wnd, L"BUTTON", L"Restore Defaults", BS_PUSHBUTTON | WS_TABSTOP,
        margin, y, S(130), S(28), ID_DEFAULTS);
    add(wnd, L"BUTTON", L"Close", BS_DEFPUSHBUTTON | WS_TABSTOP,
        margin + totalW - S(90), y, S(90), S(28), ID_CLOSE);
    y += S(28) + margin;

    // Size the window around the controls.
    RECT rc = { 0, 0, margin * 2 + totalW, y };
    AdjustWindowRectExForDpi(&rc, GetWindowLongW(wnd, GWL_STYLE), FALSE,
        GetWindowLongW(wnd, GWL_EXSTYLE), dpi);
    SetWindowPos(wnd, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static LRESULT CALLBACK WndProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_HSCROLL:
        for (int i = 0; i < CRT_KNOB_COUNT; ++i)
            if ((HWND)lp == s_slider[i] && !s_syncing) on_slider(i);
        return 0;

    case WM_COMMAND: {
        const int id = LOWORD(wp), code = HIWORD(wp);
        if (id == ID_ENABLE && code == BN_CLICKED) {
            crt_set_enabled(SendMessageW(s_enable, BM_GETCHECK, 0, 0) == BST_CHECKED);
        }
        else if (id == ID_DEFAULTS && code == BN_CLICKED) {
            crt_restore_defaults();
            sync_all();
        }
        else if (id == ID_CLOSE || id == IDCANCEL) {
            ShowWindow(wnd, SW_HIDE);
        }
        else if (id == IDOK) {
            // Enter in a value box applies it.
            HWND focus = GetFocus();
            for (int i = 0; i < CRT_KNOB_COUNT; ++i)
                if (focus == s_value[i]) { on_value(i); return 0; }
            ShowWindow(wnd, SW_HIDE);
        }
        else if (id >= ID_VALUE0 && id < ID_VALUE0 + CRT_KNOB_COUNT && code == EN_KILLFOCUS && !s_syncing) {
            on_value(id - ID_VALUE0);
        }
        return 0;
    }

    case WM_CLOSE:
        ShowWindow(wnd, SW_HIDE);
        return 0;

    case WM_DESTROY:
        s_wnd = nullptr;
        if (s_font) { DeleteObject(s_font); s_font = nullptr; }
        return 0;
    }
    return DefWindowProcW(wnd, msg, wp, lp);
}

void crt_dialog_show(HWND owner)
{
    if (s_wnd) {
        sync_all();
        ShowWindow(s_wnd, SW_SHOW);
        SetForegroundWindow(s_wnd);
        return;
    }

    static bool s_registered = false;
    if (!s_registered) {
        INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
        InitCommonControlsEx(&icc);
        WNDCLASSEXW wc = { sizeof(wc) };
        wc.lpfnWndProc = WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = kClass;
        RegisterClassExW(&wc);
        s_registered = true;
    }

    const int dpi = owner ? (int)GetDpiForWindow(owner) : 96;
    NONCLIENTMETRICSW ncm = { sizeof(ncm) };
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, dpi);
    s_font = CreateFontIndirectW(&ncm.lfMessageFont);

    s_wnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, kClass, L"CRT Effects",
        WS_POPUP | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, 100, 100,
        owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!s_wnd) return;
    build_controls(s_wnd, dpi);

    // Open beside the game window's right edge, on the same monitor's work area.
    RECT ow = {}, dw = {};
    if (owner) GetWindowRect(owner, &ow);
    GetWindowRect(s_wnd, &dw);
    const int w = dw.right - dw.left, h = dw.bottom - dw.top;
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &mi);
    int x = ow.right - w - 20, y = ow.top + 40;
    if (x < mi.rcWork.left) x = mi.rcWork.left;
    if (y + h > mi.rcWork.bottom) y = mi.rcWork.bottom - h;
    if (y < mi.rcWork.top) y = mi.rcWork.top;
    SetWindowPos(s_wnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);

    sync_all();
    ShowWindow(s_wnd, SW_SHOW);
}

void crt_dialog_refresh()
{
    if (s_wnd) sync_all();
}

bool crt_dialog_pre_translate(MSG* msg)
{
    return s_wnd && IsWindowVisible(s_wnd) && IsDialogMessageW(s_wnd, msg);
}
