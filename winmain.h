#pragma once

#include "resource.h"

// Current client-area size of the main window, in pixels.
void win_get_client_size(int* w, int* h);

// Renderer choice from Settings > Renderer, kept in game.ini [main] renderer.
enum RendererKind { RENDERER_OPENGL = 0, RENDERER_VULKAN = 1 };
RendererKind win_get_renderer();

// Settings > Keep 4:3 Aspect (true = letterbox, false = stretch to window).
bool win_get_keep_aspect();

// Settings > Render Resolution (true = Match Window: the game frame is the
// picture's size on screen; false = 1024 x 768, scaled up as before).
bool win_get_render_native();
