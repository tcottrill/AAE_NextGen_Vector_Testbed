// -----------------------------------------------------------------------------
// BMFont Library - Bitmap Font Rendering System
// High-performance bitmap font rendering system supporting both OpenGL 2.x
// (immediate mode) and modern OpenGL 3+/4.x (VAO/VBO with shaders). This library
// loads AngelCode .fnt definitions, parses glyph metrics, and renders text with
// kerning, scaling, rotation, alignment, and batching support.
//
// Features:
//   - Parses AngelCode BMFont (.fnt) files for glyph layout and kerning.
//   - Supports both legacy OpenGL 2.x and modern OpenGL 4.x rendering paths.
//   - Provides real-time text rendering with batching and optional caching.
//   - Adjustable font scale, rotation, blending, alignment, and origin modes.
//   - Kerning support for precise character spacing.
//   - Optional text caching to improve performance in static UIs.
//
// Integration:
//   This library is an integral part of the **Game Engine Alpha** project.
//   It is designed to work seamlessly with the engine’s rendering pipeline and
//   texture management systems (`sys_texture`, `Vertex_Helpers`, etc.).
//
// Dependencies:
//   - OpenGL (2.x legacy or 4.x core profile)
//   - TEX texture system for image loading
//   - AngelCode .fnt files with corresponding texture atlas
//   - Logging and math utilities from Game Engine Alpha
//
// License:
//   This program is free software: you can redistribute it and/or modify
//   it under the terms of the GNU General Public License as published by
//   the Free Software Foundation, either version 3 of the License, or
//   (at your option) any later version.
//
//   This program is distributed in the hope that it will be useful,
//   but WITHOUT ANY WARRANTY; without even the implied warranty of
//   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
//   GNU General Public License for more details.
//
//   You should have received a copy of the GNU General Public License
//   along with this program. If not, see <https://www.gnu.org/licenses/>.
//
// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
// bmfont.h (OpenGL 4 version)
// -----------------------------------------------------------------------------
#pragma once

#ifndef __BMFONT__
#define __BMFONT__

#include <string>
#include <vector>
#include <map>
#include <unordered_map>
#include <memory>
#include "colordefs.h"
#include "MathUtils.h"
#include "sys_gl.h"
#include "sys_texture.h"
#include "Vertex_Helpers.h"


using Vec2 = aae::math::vec2;

// -----------------------------------------------------------------------------
// BMFont - Bitmap Font Renderer (OpenGL 4 version)
// Loads AngelCode .fnt file and renders bitmap glyphs using VAO/VBO and shaders
// -----------------------------------------------------------------------------
class BMFont
{
public:
	enum FontAlign : int { FONT_ALIGN_NONE, FONT_ALIGN_NEAR, FONT_ALIGN_CENTER, FONT_ALIGN_FAR };
	enum FontOrigin : int { FONT_ORIGIN_TOP, FONT_ORIGIN_BOTTOM };

	BMFont(int width, int height);
	~BMFont();

	// -----------------------------------------------------------------------------
	// PrintParagraphBoxPx
	// Renders a multi-line paragraph inside a rectangular listbox, wrapping based
	// on pixel width against boxW using glyph advances and kerning.
	// Supports vertical scrolling via contentOffsetY and optional scissor clipping.
	//
	// Parameters:
	//   x, y           - Bottom-left of the listbox rectangle in screen coords.
	//   boxW, boxH     - Width and height of the listbox rectangle in pixels.
	//   text           - Paragraph text (may include '\n').
	//   contentOffsetY - Vertical scroll offset in pixels (0 = top of content).
	//                    Increase to scroll downward through the content.
	//   enableClip     - If true, uses glScissor to clip to [x,y,boxW,boxH].
	//
	// Returns:
	//   void
	// -----------------------------------------------------------------------------
	void PrintParagraphBoxPx(float x, float y, float boxW, float boxH,
		const char* text, float contentOffsetY, bool enableClip);

	// Map a slider's thumb center to a content offset, given track and thumb.
	float MapSliderCenterToOffsetPx(float sliderCenterY,
		float lbY, float boxH,
		float thumbH,
		float maxScroll);

	// Convenience: take thumb center and do everything (measure + map + draw).
	void PrintParagraphBoxBySliderCenter(float x, float y, float boxW, float boxH,
		const char* text,
		float thumbCenterY, float thumbH,
		bool enableClip);

	//bool ParagraphNeedsScrollbarPx(float boxW, float boxH, const char* text,int* outTotalLines = nullptr,float* outContentHeight = nullptr);

	// -----------------------------------------------------------------------------
	// ComputeScrollMetricsPx
	// Returns the number of wrapped lines, total content height (px), and maxScroll.
	// -----------------------------------------------------------------------------
	struct ScrollMetrics {
		int   totalLines = 0;
		float contentH = 0.0f;
		float maxScroll = 0.0f;   // max contentOffsetY (contentH - boxH, clamped >= 0)
	};
	ScrollMetrics ComputeScrollMetricsPx(float boxW, float boxH, const char* text);

	// -----------------------------------------------------------------------------
	// RecommendThumbHeightPx
	// Proportional scrollbar thumb height (min capped). Typical UI formula:
	// thumbH = max(minThumb, boxH * (boxH / contentH)).
	// If content fits (contentH <= boxH), returns boxH (no scrolling).
	// -----------------------------------------------------------------------------
	float RecommendThumbHeightPx(float boxH, float contentH, float minThumbPx = 24.0f);

	// -----------------------------------------------------------------------------
	// Map slider center (TOP-DOWN) ↔ contentOffsetY
	// Track = [0 .. boxH - thumbH]. sliderDownPx is pixels from TOP of the track.
	// -----------------------------------------------------------------------------
	float MapOffsetToSliderCenterPx(float contentOffsetY, float boxH, float thumbH, float maxScroll);

	bool  loadFont(const std::string& fontFile);
	void  setPath(const std::string& path);
	void  setScale(float scale);
	void  setAngle(int degrees);
	void  setBlend(int mode);
	void  setAlign(FontAlign align);
	void  setOrigin(FontOrigin origin);
	void  setCaching(bool enable);
	void  setKerning(bool enable) { useKerning = enable; }
	void  setColor(rgb_t color);
	void  setColor(int r, int g, int b, int a);
	void  clearCache();
	float setHeight() const;

	std::string GetPath() const;

	void  fPrint(float x, float y, const char* fmt, ...);
	void  fPrint(float scale, float x, float y, const char* fmt, ...);
	void  fPrint(float x, float y, rgb_t color, float scale, const char* fmt, ...);
	void  fPrint(float x, float y, rgb_t color, float scale, int angle, const char* fmt, ...);
	void  fPrintCenter(float y, char* text);

	float getStrWidth(const char* text);
	float getStrWidth(const std::string& text);

	// -----------------------------------------------------------------------------
	// wrapTextByPixels
	// Splits 'text' into lines whose rendered pixel width does not exceed boxW.
	// Breaks at spaces where possible; if a single word exceeds boxW, performs a
	// hard break within the word at the largest character index that fits.
	//
	// Out lines reference the original buffer as (ptr,len) pairs.
	// -----------------------------------------------------------------------------
	void wrapTextByPixels(const char* text, float boxW, std::vector<std::pair<const char*, int>>& outLines);
	// -----------------------------------------------------------------------------
	// linePixelHeight
	// -----------------------------------------------------------------------------
	inline float linePixelHeight() const { return lineHeight * fontScale; }

	// -------------------------------------------------------------------------
	// OpenGL 4
	// -------------------------------------------------------------------------
	bool  InitGL();      // Must be called after font is loaded
	void  Render();      // Draw batched text
	void  Shutdown();    // Frees OpenGL resources

private:

	struct DrawBatch {
		int first = 0;      // first vertex in VBO
		int count = 0;      // vertex count
		bool clip = false;  // enable clip for this batch
		int x = 0, y = 0, w = 0, h = 0; // clip rect in framebuffer pixels
	};

	// Batches queued for the next Render()
	std::vector<DrawBatch> batches;

	struct CharDescriptor {
		short x = 0, y = 0;
		short width = 0, height = 0;
		short xOffset = 0, yOffset = 0;
		short xAdvance = 0;
		short page = 0;
		STCoords st;
	};

	struct KerningInfo {
		int first = 0;
		int second = 0;
		int amount = 0;
	};

	short lineHeight = 0;
	short base = 0;
	short sheetWidth = 0, sheetHeight = 0;
	short pages = 1;
	short outline = 0;

	std::string face;
	short size = 0;
	short bold = 0;
	short italic = 0;
	short charset = 0;

	std::string imageFileName;
	std::string dataPath;

	std::map<int, CharDescriptor> chars;
	std::unordered_map<std::size_t, int> kernMap;

	std::unique_ptr<TEX> texture;
	std::vector<TexVertex> vertices;

	int surfaceWidth = 0;
	int surfaceHeight = 0;

	rgb_t fontColor = RGB_WHITE;
	float fontScale = 1.0f;
	int fontBlend = 0;
	int fontAngle = 0;
	int fontAlign = FONT_ALIGN_NONE;
	bool fontOriginBottom = true;
	bool useKerning = true;
	bool cachingEnabled = false;

	float originalX = 0.0f;
	std::size_t kernCount = 0;

	// OpenGL 4 variables
	unsigned int vao = 0;
	unsigned int vbo = 0;
	unsigned int shader = 0;
	// Shader uniform locations (init in InitGL)
	int uProjLoc = -1;
	int uTextureLoc = -1;
	int uClipEnabledLoc = -1;
	int uClipRectLoc = -1;

	// Scissor state (applied in Render)
	bool clipEnabled = false;
	int  clipX = 0, clipY = 0, clipW = 0, clipH = 0;

	// Internal
	bool  parseFont(const std::string& file);
	void  calculateTextureCoords(CharDescriptor& c);
	void  printString(float x, float y, char* text);
	int   getKerningPair(int first, int second) const;
	Vec2  rotateAroundPoint(float x, float y, float cx, float cy, float cosTheta, float sinTheta);
	void  printKerningPairs(); // debug only
	// Computes rendered width in pixels for substring [s, s+len) using advances and kerning.
	float measureRunPixels(const char* s, int len) const;

	// Returns pixel width of a single ASCII space at current scale.
	float spaceAdvancePixels() const;

	// -----------------------------------------------------------------------------
	// printStringN (if not already added from earlier char-count version)
	// Low-level substring printer that mirrors printString but limits to 'len'.
	// -----------------------------------------------------------------------------
	void printStringN(float x, float y, const char* text, int len);
};

#endif
