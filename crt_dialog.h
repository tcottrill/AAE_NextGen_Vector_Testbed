#pragma once
// Settings > CRT Effects: modeless window with a slider and value box for every
// CRT knob (crt_post.h), live apply, saved to the ini on each change.
#include <windows.h>

void crt_dialog_show(HWND owner);
// Reload the values shown (after a game change: afterglow and bloom are per game).
void crt_dialog_refresh();
// Call for every message in the main loop before TranslateMessage/DispatchMessage;
// returns true when the dialog handled it (Tab, Enter, Esc navigation).
bool crt_dialog_pre_translate(MSG* msg);
