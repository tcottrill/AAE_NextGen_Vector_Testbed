#pragma once

#ifndef SPRITESHEET_H
#define SPRITESHEET_H

#include "sys_gl.h"
#include "sys_texture.h"
#include <vector>
#include <string>
#include <memory>
#include <algorithm>
#include <unordered_map>
#include "MathUtils.h"
#include "colordefs.h"
#include "Vertex_Helpers.h"

using Vec2 = aae::math::vec2;

// -----------------------------------------------------------------------------
// SpriteParams
// -----------------------------------------------------------------------------
// spritesheet.h
struct SpriteParams {
	Vec2     pos = { 0.0f, 0.0f };
	rgb_t    color = RGB_WHITE;
	float    scale = 1.0f;
	float    angle = 0.0f;
	float    zIndex = 1.0f;
	int      spriteID = -1;

	// NEW: optional per-instance emissive (bloom) controls
	float    fxGlowIntensity = 0.0f;       // 0 = off
	rgb_t    fxGlowRGBA = 0x00000000; // tint for emissive

	SpriteParams() = default;
	SpriteParams(Vec2 p, int id, rgb_t c = RGB_WHITE, float s = 1.0f,
		float a = 0.0f, float z = 1.0f)
		: pos(p), color(c), scale(s), angle(a), zIndex(z), spriteID(id) {
	}
};

// -----------------------------------------------------------------------------
// SpriteDescriptor
// -----------------------------------------------------------------------------
class SpriteDescriptor {
	friend class Sprite;
private:
	short x{ 0 }, y{ 0 };
	short width{ 0 }, height{ 0 };
	std::string name;
	Vec2 offset{};
	Vec2 uvs[4]{};
	float scale{ 1.0f };
	int   angle{ 0 };
	int   rotation{ 0 };
	int   layer{ 0 }; // NEW: texture array layer
};

// -----------------------------------------------------------------------------
// Sprite - OpenGL 4.3+ only
// -----------------------------------------------------------------------------
class Sprite {
public:
	Sprite();
	~Sprite();

	// Single-sheet loader (auto builds a 1-layer texture array internally)
	bool LoadSheet(std::string jsonFile);

	// Multi-sheet loader: builds a texture array in one go.
	// All sheets must share identical atlas width/height & format.
	bool LoadSheetsAsArray(const std::vector<std::string>& jsonFiles);

	// GL init
	void InitGL(int screenW, int screenH);

	// Global color / blend
	void SetColor(int r, int g, int b, int a);
	void SetColor(rgb_t newColor);
	void SetBlend(int b);

	// Per-sprite overrides
	void SetScale(int spritenum, float scale);
	void SetRotationAngle(int spritenum, int sangle);
	void SetOriginOffset(float x, float y, int spritenum);
	void SetOriginOffset(Vec2 a, int spritenum);
	Vec2 GetOriginOffset(int spritenum);

	// Batch / sorting
	void EnableBatching(bool enable);
	void SetZSort(bool enable);

	// Queue draws
	void Add(float x, float y, int spriteid,
		rgb_t color = RGB_WHITE,
		float scale = 1.0f,
		float angle = 0.0f,
		float zIndex = 1.0f);
	inline void Add(Vec2 pos, int spriteid,
		rgb_t color = RGB_WHITE,
		float scale = 1.0f,
		float angle = 0.0f,
		float zIndex = 1.0f) {
		Add(pos.x, pos.y, spriteid, color, scale, angle, zIndex);
	}
	void Add(const SpriteParams& params);

	// Dump sprites to PNG (still works; uses layer-aware sampling)
	void DumpAllSpritesToPNG();

	// Draw
	void Render();

	// Name <-> ID
	int         ByName(const std::string name);
	std::string ByNum(int spritenum);

	// Sizes
	int  GetSpriteWidth(int spritenum) const;
	int  GetSpriteHeight(int spritenum) const;
	Vec2 GetSpriteSize(int spritenum) const;

	// Paths
	void SetPath(const std::string& path);
	void SetPath(const char* path);
	std::string GetPath();

	// Debug
	const std::vector<SpriteInstance>& GetInstances() const { return instances; }

	// Screen
	int screenWidth{ 0 };
	int screenHeight{ 0 };

private:
	// GL objects
	GLuint vao = 0;
	GLuint vbo_quad = 0;
	GLuint vbo_instance = 0;
	GLuint shaderProgram = 0;
	GLuint uboGlobals = 0;

	// Persistently mapped instance stream
	void* mappedInstances = nullptr;
	size_t mappedCapacity = 0;
	GLsync uploadFence = 0;

	// Texture array (target we actually sample)
	GLuint texArray = 0;
	int    texArrayLayers = 0;
	int    texArrayW = 0;
	int    texArrayH = 0;

	// For compatibility we keep the first TEX to leverage its blend and
	// to GPU-copy into the array. Additional sheets are loaded transiently.
	std::unique_ptr<TEX> firstSheetTexture;

	// Sheet data
	std::vector<SpriteDescriptor> sprites;
	std::string pngFileName;
	std::string dataPath;
	short sheetWidth{ 0 }, sheetHeight{ 0 };
	short spriteCount{ 0 };

	// Instances
	std::vector<SpriteInstance> instances;

	// Globals
	rgb_t color = RGB_WHITE;
	float globalScale{ 1.0f };
	int   blend{ 0 };
	int   globalAngle{ 0 };
	bool  keepInstances{ false };
	bool  sortZIndex{ false };

	struct FXInstance { float intensity; rgb_t rgba; };

	GLuint vbo_instance_fx = 0;
	void* mappedInstancesFX = nullptr;
	size_t mappedCapacityFX = 0;

	std::vector<FXInstance> fxInstances;

	void EnsureFXCapacity(size_t neededBytes);

	// Parsing / building
	bool ParseDefinition(const std::string& jsonFile, int layerIndex);
	bool BuildArrayFromTexIDs(const std::vector<GLuint>& srcTexIDs, int w, int h);

	// Adds a single instance
	void InternalAdd(float x, float y, int spriteid, float z);
	void InternalAdd(float x, float y, int spriteid);

	// Helpers
	static void UnmapIfMapped(GLuint buffer, void*& ptr);
	void EnsureInstanceCapacity(size_t neededBytes);
};

#endif // SPRITESHEET_H
