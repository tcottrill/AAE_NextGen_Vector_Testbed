// -----------------------------------------------------------------------------
// spritesheet.cpp
// GL 4.3+ instanced sprite renderer with texture array batching.
// -----------------------------------------------------------------------------

#include "spritesheet.h"
#include "sys_log.h"
#include <fstream>
#include <stdexcept>
#include <algorithm>
#include <filesystem>
#include "json.hpp"
#include "shader_util.h"


using json = nlohmann::json;

static inline std::string StripPathAndExtension(const std::string& filepath) {
	std::size_t slash = filepath.find_last_of("/\\");
	std::size_t dot = filepath.find_last_of('.');
	std::size_t start = (slash == std::string::npos) ? 0 : slash + 1;
	if (dot == std::string::npos || dot < start) return filepath.substr(start);
	return filepath.substr(start, dot - start);
}

Sprite::Sprite() = default;

Sprite::~Sprite() {
	sprites.clear();
	instances.clear();

	if (uploadFence) { glDeleteSync(uploadFence); uploadFence = 0; }
	if (mappedInstances) { glUnmapNamedBuffer(vbo_instance); mappedInstances = nullptr; }
	if (vbo_instance) glDeleteBuffers(1, &vbo_instance);
	if (vbo_quad)     glDeleteBuffers(1, &vbo_quad);
	if (uboGlobals)   glDeleteBuffers(1, &uboGlobals);
	if (vao)          glDeleteVertexArrays(1, &vao);
	if (shaderProgram) glDeleteProgram(shaderProgram);
	if (texArray)     glDeleteTextures(1, &texArray);
	if (mappedInstancesFX) { glUnmapNamedBuffer(vbo_instance_fx); mappedInstancesFX = nullptr; }
	if (vbo_instance_fx)   glDeleteBuffers(1, &vbo_instance_fx);
}

void Sprite::SetPath(const std::string& path) { dataPath = path; }
void Sprite::SetPath(const char* path) { dataPath = path; }
std::string Sprite::GetPath() { return dataPath; }

// -----------------------------------------------------------------------------
// Shaders (GL 4.3+) — note sampler2DArray and explicit bindings.
// -----------------------------------------------------------------------------
// --- Sprite shaders (GL 4.3+) ---

static const char* kSpriteVS = R"(
#version 430 core
layout(location = 0)  in vec2 in_quad;
layout(location = 1)  in vec4 in_color;
layout(location = 2)  in float in_angle;
layout(location = 3)  in float in_scale;
layout(location = 4)  in vec2 in_center;
layout(location = 5)  in vec2 in_offset;
layout(location = 6)  in vec2 in_size;
layout(location = 7)  in vec2 in_uvTL;
layout(location = 8)  in vec2 in_uvBR;
layout(location = 9)  in float in_zIndex;
layout(location = 10) in float in_layer;

// Per-instance FX sidecar attributes
layout(location = 11) in float in_fxGlowIntensity;
layout(location = 12) in vec4  in_fxGlowRGBA;

layout(std140, binding = 0) uniform Globals { mat4 u_proj; };

out vec2 frag_uv;
out vec4 frag_color;
flat out int frag_layer;
out float v_fxGlowIntensity;
out vec4  v_fxGlowRGBA;

void main() {
    float rad = radians(in_angle);
    float c = cos(rad), s = sin(rad);

    vec2 pos     = in_quad * in_size * in_scale - in_offset * in_scale;
    vec2 rotated = vec2(pos.x * c - pos.y * s, pos.x * s + pos.y * c);
    vec2 world   = rotated + in_center;

    vec2 uv = vec2(
        mix(in_uvTL.x, in_uvBR.x, in_quad.x + 0.5),
        mix(in_uvBR.y, in_uvTL.y, in_quad.y + 0.5)
    );

    gl_Position       = u_proj * vec4(world, in_zIndex, 1.0);
    frag_uv           = uv;
    frag_color        = in_color;
    frag_layer        = int(in_layer + 0.5);
    v_fxGlowIntensity = in_fxGlowIntensity;
    v_fxGlowRGBA      = in_fxGlowRGBA;
}
)";

static const char* kSpriteFS = R"(
#version 430 core
in vec2 frag_uv;
in vec4 frag_color;
flat in int frag_layer;
in float v_fxGlowIntensity;
in vec4  v_fxGlowRGBA;

layout(location=0) out vec4 out_scene;
layout(location=1) out vec4 out_emissive;

layout(binding = 0) uniform sampler2DArray texArray0;

void main() {
    vec4 texel = texture(texArray0, vec3(frag_uv, float(frag_layer)));
    vec4 base  = texel * frag_color;

    // Emissive = tint * intensity * sprite alpha
    vec3 emisRGB = v_fxGlowRGBA.rgb * v_fxGlowIntensity * base.a;

    out_scene    = base;
    out_emissive = vec4(emisRGB, 1.0);

}
)";


// -----------------------------------------------------------------------------
// InitGL
// -----------------------------------------------------------------------------
void Sprite::InitGL(int screenW, int screenH) {
	screenWidth = screenW;
	screenHeight = screenH;

	GLuint vs = CompileShader(GL_VERTEX_SHADER, kSpriteVS, "Sprite VS");
	GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kSpriteFS, "Sprite FS");
	shaderProgram = LinkShaderProgram(vs, fs);

	glCreateVertexArrays(1, &vao);

	// Static quad (triangle strip)
	static const float quadVerts[] = {
		-0.5f,  0.5f,
		 0.5f,  0.5f,
		-0.5f, -0.5f,
		 0.5f, -0.5f
	};
	glCreateBuffers(1, &vbo_quad);
	glNamedBufferStorage(vbo_quad, sizeof(quadVerts), quadVerts, 0);
	glVertexArrayVertexBuffer(vao, 0, vbo_quad, 0, sizeof(float) * 2);
	glEnableVertexArrayAttrib(vao, 0);
	glVertexArrayAttribFormat(vao, 0, 2, GL_FLOAT, GL_FALSE, 0);
	glVertexArrayAttribBinding(vao, 0, 0);

	// Instance buffer (persistently mapped)
	const size_t initialInstanceCapacity = 4096;
	mappedCapacity = initialInstanceCapacity * sizeof(SpriteInstance);

	glCreateBuffers(1, &vbo_instance);
	glNamedBufferStorage(
		vbo_instance,
		mappedCapacity,
		nullptr,
		GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT | GL_DYNAMIC_STORAGE_BIT
	);

	mappedInstances = glMapNamedBufferRange(
		vbo_instance, 0, mappedCapacity,
		GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT
	);

	// Bind instance stream to binding=1
	glVertexArrayVertexBuffer(vao, 1, vbo_instance, 0, sizeof(SpriteInstance));
	auto set_inst_attrib = [&](GLuint loc, GLint comps, GLenum type, GLboolean norm, GLuint relOffset) {
		glEnableVertexArrayAttrib(vao, loc);
		glVertexArrayAttribFormat(vao, loc, comps, type, norm, relOffset);
		glVertexArrayAttribBinding(vao, loc, 1);
		glVertexArrayBindingDivisor(vao, 1, 1);
		};

	set_inst_attrib(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, offsetof(SpriteInstance, color));
	set_inst_attrib(2, 1, GL_FLOAT, GL_FALSE, offsetof(SpriteInstance, angle));
	set_inst_attrib(3, 1, GL_FLOAT, GL_FALSE, offsetof(SpriteInstance, scale));
	set_inst_attrib(4, 2, GL_FLOAT, GL_FALSE, offsetof(SpriteInstance, centerX));
	set_inst_attrib(5, 2, GL_FLOAT, GL_FALSE, offsetof(SpriteInstance, offset));
	set_inst_attrib(6, 2, GL_FLOAT, GL_FALSE, offsetof(SpriteInstance, size));
	set_inst_attrib(7, 2, GL_FLOAT, GL_FALSE, offsetof(SpriteInstance, uvTL));
	set_inst_attrib(8, 2, GL_FLOAT, GL_FALSE, offsetof(SpriteInstance, uvBR));
	set_inst_attrib(9, 1, GL_FLOAT, GL_FALSE, offsetof(SpriteInstance, zIndex));
	set_inst_attrib(10, 1, GL_FLOAT, GL_FALSE, offsetof(SpriteInstance, layer));
	
	// --- FX sidecar instance buffer (binding = 2) ---
	const size_t initialFXCapacity = 4096;
	mappedCapacityFX = initialFXCapacity * sizeof(FXInstance);

	glCreateBuffers(1, &vbo_instance_fx);
	glNamedBufferStorage(
		vbo_instance_fx,
		mappedCapacityFX,
		nullptr,
		GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT | GL_DYNAMIC_STORAGE_BIT
	);

	mappedInstancesFX = glMapNamedBufferRange(
		vbo_instance_fx, 0, mappedCapacityFX,
		GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT
	);

	// Bind sidecar as vertex buffer binding 2
	glVertexArrayVertexBuffer(vao, 2, vbo_instance_fx, 0, sizeof(FXInstance));
	auto set_fx_attrib = [&](GLuint loc, GLint comps, GLenum type, GLboolean norm, GLuint relOffset) {
		glEnableVertexArrayAttrib(vao, loc);
		glVertexArrayAttribFormat(vao, loc, comps, type, norm, relOffset);
		glVertexArrayAttribBinding(vao, loc, 2);
		glVertexArrayBindingDivisor(vao, 2, 1);
		};

	// location 11: float intensity at offset 0
	set_fx_attrib(11, 1, GL_FLOAT, GL_FALSE, offsetof(FXInstance, intensity));
	// location 12: rgba8 normalized at offset sizeof(float)
	set_fx_attrib(12, 4, GL_UNSIGNED_BYTE, GL_TRUE, offsetof(FXInstance, rgba));

	// UBO for projection
	glCreateBuffers(1, &uboGlobals);
	glNamedBufferStorage(uboGlobals, sizeof(float) * 16, nullptr, GL_DYNAMIC_STORAGE_BIT);
	glBindBufferBase(GL_UNIFORM_BUFFER, 0, uboGlobals);

	aae::math::mat4 proj = aae::math::ortho(0.0f, (float)screenWidth, 0.0f, (float)screenHeight);
	glNamedBufferSubData(uboGlobals, 0, sizeof(proj), aae::math::value_ptr(proj));

	glDisable(GL_DEPTH_TEST);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

// -----------------------------------------------------------------------------
// ParseDefinition
// -----------------------------------------------------------------------------
bool Sprite::ParseDefinition(const std::string& jsonFile, int layerIndex) {
	std::ifstream file(jsonFile);
	if (!file.is_open()) {
		LOG_ERROR("Unable to open JSON file: %s", jsonFile.c_str());
		return false;
	}

	json j;
	try { file >> j; }
	catch (const std::exception& e) {
		LOG_ERROR("JSON parse error in %s: %s", jsonFile.c_str(), e.what());
		return false;
	}

	try {
		pngFileName = j["meta"]["image"].get<std::string>();
		sheetWidth = j["meta"]["size"]["w"].get<int>();
		sheetHeight = j["meta"]["size"]["h"].get<int>();
	}
	catch (const std::exception& e) {
		LOG_ERROR("Failed to parse meta in %s: %s", jsonFile.c_str(), e.what());
		return false;
	}

	auto parseFrame = [&](const std::string& name, const json& frameData) {
		const auto& frame = frameData["frame"];
		bool rotated = frameData["rotated"].get<bool>();
		bool trimmed = frameData["trimmed"].get<bool>();

		int fx = frame["x"].get<int>();
		int fy = frame["y"].get<int>();
		int fw = frame["w"].get<int>();
		int fh = frame["h"].get<int>();

		int sourceW = frameData["sourceSize"]["w"].get<int>();
		int sourceH = frameData["sourceSize"]["h"].get<int>();

		SpriteDescriptor desc;
		desc.name = StripPathAndExtension(name);
		desc.width = sourceW;
		desc.height = sourceH;
		desc.rotation = rotated ? 1 : 0;
		desc.angle = 0;
		desc.layer = layerIndex;

		if (trimmed) {
			int ox = frameData["spriteSourceSize"]["x"].get<int>();
			int oy = frameData["spriteSourceSize"]["y"].get<int>();
			int subW = rotated ? fh : fw;
			int subH = rotated ? fw : fh;

			float cx = sourceW * 0.5f;
			float cy = sourceH * 0.5f;
			float trimCx = ox + subW * 0.5f;
			float trimCy = oy + subH * 0.5f;

			desc.offset.x = trimCx - cx;
			desc.offset.y = cy - trimCy;
		}
		else {
			desc.offset = Vec2(0.0f, 0.0f);
		}

		int atlasW = rotated ? fh : fw;
		int atlasH = rotated ? fw : fh;

		float u0 = static_cast<float>(fx) / sheetWidth;
		float u1 = static_cast<float>(fx + atlasW) / sheetWidth;
		float vT = static_cast<float>(fy) / sheetHeight;
		float vB = static_cast<float>(fy + atlasH) / sheetHeight;

		// Convert to OpenGL bottom-left origin
		vT = 1.0f - vT;
		vB = 1.0f - vB;

		if (!rotated) {
			desc.uvs[0] = { u0, vT }; // TL
			desc.uvs[1] = { u1, vT }; // TR
			desc.uvs[2] = { u1, vB }; // BR
			desc.uvs[3] = { u0, vB }; // BL
		}
		else {
			desc.uvs[0] = { u1, vB };
			desc.uvs[1] = { u1, vT };
			desc.uvs[2] = { u0, vT };
			desc.uvs[3] = { u0, vB };
		}

		LOG_DEBUG("Parsed sprite: %-20s | trimmed: %d | rotated: %d | frame: %d,%d %dx%d",
			desc.name.c_str(), trimmed, rotated, fx, fy, fw, fh);
		sprites.emplace_back(desc);
		};

	try {
		if (j["frames"].is_array()) {
			for (const auto& frameData : j["frames"]) {
				std::string name = frameData["filename"].get<std::string>();
				parseFrame(name, frameData);
			}
		}
		else if (j["frames"].is_object()) {
			for (const auto& kv : j["frames"].items()) {
				parseFrame(kv.key(), kv.value());
			}
		}
		else {
			LOG_ERROR("Invalid frame format in: %s", jsonFile.c_str());
			return false;
		}
	}
	catch (const std::exception& e) {
		LOG_ERROR("Frame parsing error: %s", e.what());
		return false;
	}

	spriteCount = static_cast<short>(sprites.size());
	LOG_INFO("Loaded %d sprites from %s", spriteCount, jsonFile.c_str());
	return true;
}

// -----------------------------------------------------------------------------
// BuildArrayFromTexIDs
// Creates a GL_TEXTURE_2D_ARRAY and GPU-copies each 2D texture into its layer.
// -----------------------------------------------------------------------------
bool Sprite::BuildArrayFromTexIDs(const std::vector<GLuint>& srcTexIDs, int w, int h) {
	if (srcTexIDs.empty()) return false;

	// Destroy previous
	if (texArray) { glDeleteTextures(1, &texArray); texArray = 0; }

	texArrayW = w;
	texArrayH = h;
	texArrayLayers = (int)srcTexIDs.size();

	glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &texArray);
	// NOTE: use sRGB8_ALPHA8 here if your pipeline is sRGB.
	glTextureStorage3D(texArray, 1, GL_RGBA8, texArrayW, texArrayH, texArrayLayers);

	glTextureParameteri(texArray, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTextureParameteri(texArray, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTextureParameteri(texArray, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTextureParameteri(texArray, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	for (int i = 0; i < texArrayLayers; ++i) {
		glCopyImageSubData(
			srcTexIDs[i], GL_TEXTURE_2D, 0, 0, 0, 0,
			texArray, GL_TEXTURE_2D_ARRAY, 0, 0, 0, i,
			texArrayW, texArrayH, 1
		);
	}
	return true;
}

// -----------------------------------------------------------------------------
// LoadSheet (single) — builds a 1-layer array
// -----------------------------------------------------------------------------
bool Sprite::LoadSheet(std::string jsonFile) {
	if (!dataPath.empty()) jsonFile = dataPath + jsonFile;

	std::ifstream stream(jsonFile);
	if (!stream.is_open()) {
		LOG_ERROR("Cannot open Sprite Definition File: %s", jsonFile.c_str());
		return false;
	}
	stream.close();

	// Parse with layer=0
	if (!ParseDefinition(jsonFile, 0)) {
		LOG_ERROR("Failed to parse: %s", jsonFile.c_str());
		return false;
	}

	std::string png = pngFileName;
	if (!dataPath.empty()) png = dataPath + png;

	try {
		firstSheetTexture = std::make_unique<TEX>(png);
	}
	catch (const std::exception& e) {
		LOG_ERROR("Failed to load PNG: %s", e.what());
		return false;
	}

	// Create a 1-layer array by GPU-copying the 2D texture into layer 0.
	std::vector<GLuint> src{ firstSheetTexture->GetTexID() };
	if (!BuildArrayFromTexIDs(src, sheetWidth, sheetHeight)) return false;

	return true;
}

// -----------------------------------------------------------------------------
// LoadSheetsAsArray (multi) — jsonFiles must share same atlas W/H
// -----------------------------------------------------------------------------
bool Sprite::LoadSheetsAsArray(const std::vector<std::string>& jsonFiles) {
	if (jsonFiles.empty()) return false;

	std::vector<std::unique_ptr<TEX>> tempTex;
	std::vector<GLuint> texIDs;
	tempTex.reserve(jsonFiles.size());
	texIDs.reserve(jsonFiles.size());

	int expectedW = -1, expectedH = -1;
	sprites.clear();
	int layerIdx = 0;

	for (const std::string& jf : jsonFiles) {
		std::string path = dataPath.empty() ? jf : (dataPath + jf);
		if (!ParseDefinition(path, layerIdx)) return false;

		// Resolve PNG name set by ParseDefinition
		std::string png = pngFileName;
		if (!dataPath.empty()) png = dataPath + png;

		try {
			auto tex = std::make_unique<TEX>(png);
			GLuint id = tex->GetTexID();

			// We assume TEX loaded a texture with dimensions == sheetWidth/Height.
			// If TEX tracks W/H separately, you can assert here.

			if (expectedW < 0) { expectedW = sheetWidth; expectedH = sheetHeight; }
			if (sheetWidth != expectedW || sheetHeight != expectedH) {
				LOG_ERROR("All sheets must have identical atlas size. Got %dx%d vs %dx%d",
					sheetWidth, sheetHeight, expectedW, expectedH);
				return false;
			}

			texIDs.push_back(id);
			tempTex.push_back(std::move(tex));
		}
		catch (const std::exception& e) {
			LOG_ERROR("Failed to load PNG for %s: %s", jf.c_str(), e.what());
			return false;
		}

		++layerIdx;
	}

	// Keep first texture in member for blend mode compatibility
	if (!tempTex.empty()) firstSheetTexture = std::move(tempTex[0]);

	if (!BuildArrayFromTexIDs(texIDs, expectedW, expectedH)) return false;

	return true;
}

// -----------------------------------------------------------------------------
// Name/ID and sizes
// -----------------------------------------------------------------------------
int Sprite::ByName(const std::string name) {
	for (size_t i = 0; i < sprites.size(); ++i)
		if (sprites[i].name == name) return (int)i;

	LOG_INFO("Sprite name '%s' not found, returning 0", name.c_str());
	return 0;
}

std::string Sprite::ByNum(int spritenum) {
	if (spritenum >= 0 && spritenum < (int)sprites.size())
		return sprites[spritenum].name;

	LOG_INFO("Sprite index %d out of range", spritenum);
	return "Sprite not found";
}

int Sprite::GetSpriteWidth(int spritenum) const {
	if (spritenum >= 0 && spritenum < (int)sprites.size())
		return sprites[spritenum].width;
	return 0;
}

int Sprite::GetSpriteHeight(int spritenum) const {
	if (spritenum >= 0 && spritenum < (int)sprites.size())
		return sprites[spritenum].height;
	return 0;
}

Vec2 Sprite::GetSpriteSize(int spritenum) const
{
	if (spritenum >= 0 && spritenum < static_cast<int>(sprites.size()))
	{
		const float w = static_cast<float>(sprites[spritenum].width);
		const float h = static_cast<float>(sprites[spritenum].height);
		return Vec2(w, h);
	}

	LOG_INFO("Sprite index %d out of range", spritenum);
	return Vec2(0.0f, 0.0f);
}
// -----------------------------------------------------------------------------
// Global modifiers
// -----------------------------------------------------------------------------
void Sprite::SetRotationAngle(int spritenum, int sangle) {
	if (spritenum >= 0 && spritenum < (int)sprites.size())
		sprites[spritenum].angle = (sangle % 360 + 360) % 360;
}
void Sprite::SetScale(int spritenum, float newscale) {
	if (spritenum >= 0 && spritenum < (int)sprites.size())
		if (newscale > 0.1f && newscale < 10.0f) sprites[spritenum].scale = newscale;
}
void Sprite::SetOriginOffset(float x, float y, int spritenum) {
	if (spritenum >= 0 && spritenum < (int)sprites.size())
		sprites[spritenum].offset = Vec2(x, y);
}
void Sprite::SetOriginOffset(Vec2 a, int spritenum) {
	if (spritenum >= 0 && spritenum < (int)sprites.size())
		sprites[spritenum].offset = a;
}
Vec2 Sprite::GetOriginOffset(int spritenum) {
	if (spritenum >= 0 && spritenum < (int)sprites.size())
		return sprites[spritenum].offset;
	return Vec2(0.0f, 0.0f);
}
void Sprite::EnableBatching(bool enable) { keepInstances = enable; }
void Sprite::SetZSort(bool enable) { sortZIndex = enable; }
void Sprite::SetColor(int r, int g, int b, int a) { color = MAKE_RGBA(r, g, b, a); }
void Sprite::SetColor(rgb_t newColor) { color = newColor; }
void Sprite::SetBlend(int b) { blend = b; }

// -----------------------------------------------------------------------------
// Add
// -----------------------------------------------------------------------------
void Sprite::Add(const SpriteParams& p) {
	if (p.spriteID < 0) return;
	SetRotationAngle(p.spriteID, (int)p.angle);
	SetScale(p.spriteID, p.scale);
	SetColor(p.color);

	const size_t before = instances.size();
	InternalAdd(p.pos.x, p.pos.y, p.spriteID, p.zIndex);

	// overwrite the FX defaults we just pushed for this instance
	fxInstances[before].intensity = p.fxGlowIntensity;
	fxInstances[before].rgba = p.fxGlowRGBA;
}

void Sprite::Add(float x, float y, int spriteid,
	rgb_t colorIn, float scale, float angle, float zIndex) {
	SetRotationAngle(spriteid, (int)angle);
	SetScale(spriteid, scale);
	SetColor(colorIn);
	InternalAdd(x, y, spriteid, zIndex);
}

// -----------------------------------------------------------------------------
// InternalAdd
// -----------------------------------------------------------------------------
void Sprite::InternalAdd(float x, float y, int spriteid, float z) {
	const SpriteDescriptor& f = sprites[spriteid];

	SpriteInstance s;
	s.color = color;
	s.angle = (float)f.angle;
	s.scale = f.scale;
	s.centerX = x;
	s.centerY = y;
	s.offset = f.offset;
	s.size = Vec2((float)f.width, (float)f.height);
	s.uvTL = f.uvs[0];
	s.uvBR = f.uvs[2];
	s.zIndex = z;
	s.layer = (float)f.layer;

	instances.push_back(s);
	// Default: no glow unless user provided via SpriteParams
	fxInstances.push_back({ 0.0f, (rgb_t)0x00000000 });
}

void Sprite::InternalAdd(float x, float y, int spriteid) {
	InternalAdd(x, y, spriteid, 1.0f);
}

// -----------------------------------------------------------------------------
// Render
// -----------------------------------------------------------------------------
void Sprite::Render() {
	if (instances.empty() || texArray == 0) return;

	// Wait on previous frame fence (single-buffered convenience)
	if (uploadFence) {
		GLenum res = glClientWaitSync(uploadFence, 0, 0);
		if (res == GL_TIMEOUT_EXPIRED || res == GL_WAIT_FAILED) {
			glClientWaitSync(uploadFence, GL_SYNC_FLUSH_COMMANDS_BIT, (GLuint64)5e6);
		}
		glDeleteSync(uploadFence);
		uploadFence = 0;
	}

	// Keep FX sidecar aligned with instances even if caller misused API
	if (fxInstances.size() != instances.size()) {
		fxInstances.resize(instances.size(), FXInstance{ 0.0f, (rgb_t)0x00000000 });
	}

	// Optional z-sort: apply the same permutation to instances AND fxInstances
	if (sortZIndex && instances.size() > 1) {
		std::vector<size_t> idx(instances.size());
		std::iota(idx.begin(), idx.end(), 0);

		std::sort(idx.begin(), idx.end(),
			[&](size_t a, size_t b) {
				return instances[a].zIndex < instances[b].zIndex;
			});

		std::vector<SpriteInstance> inst_sorted;
		inst_sorted.reserve(instances.size());
		std::vector<FXInstance> fx_sorted;
		fx_sorted.reserve(fxInstances.size());

		for (size_t i : idx) {
			inst_sorted.push_back(instances[i]);
			fx_sorted.push_back(fxInstances[i]);
		}
		instances.swap(inst_sorted);
		fxInstances.swap(fx_sorted);
	}

	// Upload instance stream
	const size_t bytes = instances.size() * sizeof(SpriteInstance);
	EnsureInstanceCapacity(bytes);
	memcpy(mappedInstances, instances.data(), bytes);

	// Upload FX sidecar stream
	const size_t fxBytes = fxInstances.size() * sizeof(FXInstance);
	EnsureFXCapacity(fxBytes);
	memcpy(mappedInstancesFX, fxInstances.data(), fxBytes);

	// Update projection if needed (safe to always update)
	aae::math::mat4 proj = aae::math::ortho(0.0f, (float)screenWidth, 0.0f, (float)screenHeight);
	glNamedBufferSubData(uboGlobals, 0, sizeof(proj), aae::math::value_ptr(proj));

	glUseProgram(shaderProgram);

	// Bind the texture array to unit 0 (FS expects binding=0)
	glBindTextureUnit(0, texArray);

	// Let TEX still drive blend mode policy if needed
	if (firstSheetTexture) {
		firstSheetTexture->SetBlendMode(blend);
	}

	glBindVertexArray(vao);
	glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, (GLsizei)instances.size());
	glBindVertexArray(0);

	uploadFence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);

	if (!keepInstances) {
		instances.clear();
		fxInstances.clear();
	}
}

// -----------------------------------------------------------------------------
// DumpAllSpritesToPNG — renders per-sprite into a layer-aware FBO
// -----------------------------------------------------------------------------
void Sprite::DumpAllSpritesToPNG() {
	namespace fs = std::filesystem;
	fs::create_directory("dump");

	if (sprites.empty() || texArray == 0) {
		LOG_INFO("No sprites/texture array to dump.");
		return;
	}

	GLint prevFBO = 0; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFBO);
	GLint viewport[4]; glGetIntegerv(GL_VIEWPORT, viewport);

	glUseProgram(shaderProgram);
	glBindVertexArray(vao);

	GLuint fbo = 0; glGenFramebuffers(1, &fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);

	GLuint colorTex = 0;

	for (int i = 0; i < (int)sprites.size(); ++i) {
		const SpriteDescriptor& desc = sprites[i];
		const Vec2* uv = desc.uvs;

		float uSpan = std::abs(uv[2].x - uv[0].x);
		float vSpan = std::abs(uv[2].y - uv[0].y);
		int trimmedW = (int)std::round(uSpan * texArrayW);
		int trimmedH = (int)std::round(vSpan * texArrayH);
		if (trimmedW <= 0 || trimmedH <= 0) continue;

		if (colorTex) glDeleteTextures(1, &colorTex);
		glCreateTextures(GL_TEXTURE_2D, 1, &colorTex);
		glTextureStorage2D(colorTex, 1, GL_RGBA8, trimmedW, trimmedH);
		glTextureParameteri(colorTex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTextureParameteri(colorTex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glNamedFramebufferTexture(fbo, GL_COLOR_ATTACHMENT0, colorTex, 0);

		if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
			LOG_ERROR("Dump FBO incomplete for sprite %d", i);
			continue;
		}

		glViewport(0, 0, trimmedW, trimmedH);
		glClearColor(0, 0, 0, 0);
		glClear(GL_COLOR_BUFFER_BIT);

		aae::math::mat4 projFBO = aae::math::ortho(0.0f, (float)trimmedW, 0.0f, (float)trimmedH);
		glNamedBufferSubData(uboGlobals, 0, sizeof(projFBO), aae::math::value_ptr(projFBO));

		SpriteInstance s;
		s.color = RGB_WHITE;
		s.angle = 0.0f;
		s.scale = 1.0f;
		s.centerX = trimmedW * 0.5f;
		s.centerY = trimmedH * 0.5f;
		s.size = Vec2((float)trimmedW * 2.0f, (float)trimmedH * 2.0f);
		s.offset = Vec2((float)-trimmedW * 0.5f, (float)-trimmedH * 0.5f);
		s.uvTL = uv[0];
		s.uvBR = uv[2];
		s.zIndex = 1.0f;
		s.layer = (float)desc.layer;

		instances.clear();
		instances.push_back(s);
		fxInstances.clear();
		fxInstances.push_back({ 0.0f, (rgb_t)0x00000000 });
		Render();

		TEX::SaveFramebufferToPNG(trimmedW, trimmedH, desc.name, "dump");
	}

	glBindFramebuffer(GL_FRAMEBUFFER, prevFBO);
	glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
	glBindVertexArray(0);
	glUseProgram(0);

	if (colorTex) glDeleteTextures(1, &colorTex);
	if (fbo) glDeleteFramebuffers(1, &fbo);
}

// -----------------------------------------------------------------------------
// Helpers
// -----------------------------------------------------------------------------
void Sprite::UnmapIfMapped(GLuint buffer, void*& ptr) {
	if (ptr) {
		glUnmapNamedBuffer(buffer);
		ptr = nullptr;
	}
}

void Sprite::EnsureInstanceCapacity(size_t neededBytes) {
	if (neededBytes <= mappedCapacity) return;

	if (uploadFence) {
		glClientWaitSync(uploadFence, GL_SYNC_FLUSH_COMMANDS_BIT, (GLuint64)1e9);
		glDeleteSync(uploadFence);
		uploadFence = 0;
	}

	size_t newCapacity = mappedCapacity ? mappedCapacity : (size_t)1024 * sizeof(SpriteInstance);
	while (newCapacity < neededBytes) newCapacity *= 2;

	GLuint newBuf = 0;
	glCreateBuffers(1, &newBuf);
	glNamedBufferStorage(
		newBuf, newCapacity, nullptr,
		GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT | GL_DYNAMIC_STORAGE_BIT
	);

	void* newPtr = glMapNamedBufferRange(
		newBuf, 0, newCapacity,
		GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT
	);

	UnmapIfMapped(vbo_instance, mappedInstances);
	if (vbo_instance) glDeleteBuffers(1, &vbo_instance);

	vbo_instance = newBuf;
	mappedInstances = newPtr;
	mappedCapacity = newCapacity;

	glVertexArrayVertexBuffer(vao, 1, vbo_instance, 0, sizeof(SpriteInstance));
}

// spritesheet.cpp (near EnsureInstanceCapacity)
void Sprite::EnsureFXCapacity(size_t neededBytes) {
	if (neededBytes <= mappedCapacityFX) return;

	if (uploadFence) {
		glClientWaitSync(uploadFence, GL_SYNC_FLUSH_COMMANDS_BIT, (GLuint64)1e9);
		glDeleteSync(uploadFence);
		uploadFence = 0;
	}

	size_t newCap = mappedCapacityFX ? mappedCapacityFX : (size_t)1024 * sizeof(FXInstance);
	while (newCap < neededBytes) newCap *= 2;

	GLuint newBuf = 0;
	glCreateBuffers(1, &newBuf);
	glNamedBufferStorage(
		newBuf, newCap, nullptr,
		GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT | GL_DYNAMIC_STORAGE_BIT
	);

	void* newPtr = glMapNamedBufferRange(
		newBuf, 0, newCap,
		GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT
	);

	if (mappedInstancesFX) { glUnmapNamedBuffer(vbo_instance_fx); mappedInstancesFX = nullptr; }
	if (vbo_instance_fx) glDeleteBuffers(1, &vbo_instance_fx);

	vbo_instance_fx = newBuf;
	mappedInstancesFX = newPtr;
	mappedCapacityFX = newCap;

	// Rebind sidecar buffer as VAO binding 2 with the same stride
	glVertexArrayVertexBuffer(vao, 2, vbo_instance_fx, 0, sizeof(FXInstance));
}
