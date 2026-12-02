#include <cmath>
#include <algorithm>
#include <string>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <iomanip>
#include <mutex>
#include "sys_texture.h"
#include "sys_gl.h"
#include "sys_log.h"
#include "framework.h"
#include "sys_fileio.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image.h"
#include "stb_image_write.h"

TEX::TEX() = default;

TEX::~TEX() {
	if (texid) {
		glDeleteTextures(1, &texid);
	}
}

// Replace your TEX::TEX(...) body with this (same signature)
TEX::TEX(const std::string& filename, const std::string& archive, int filter, bool modernGL)
	: name(filename), archive(archive), filter(filter), modernGL(true), loaded(false) // force modern GL4+ path
{
	stbi_set_flip_vertically_on_load(true);

	unsigned char* image_data = nullptr;
	int widthOut = 0, heightOut = 0, compOut = 0;

	if (archive.empty()) {
		image_data = stbi_load(filename.c_str(), &widthOut, &heightOut, &compOut, STBI_rgb_alpha);
	}
	else {
		unsigned char* zipBuf = loadZip(archive.c_str(), filename.c_str());
		size_t zsize = getLastZSize();
		if (!zipBuf || zsize == 0) {
			LOG_INFO("ERROR: Could not read zip for %s from %s", filename.c_str(), archive.c_str());
			return;
		}
		image_data = stbi_load_from_memory(zipBuf, (int)zsize, &widthOut, &heightOut, &compOut, STBI_rgb_alpha);
		// IMPORTANT: free the raw zip buffer; replace free(...) with your archive free helper if needed.
		free(zipBuf);
	}

	if (!image_data) {
		LOG_INFO("ERROR: Could not load texture %s", filename.c_str());
		return;
	}

	width = widthOut;
	height = heightOut;
	comp = 4; // STBI_rgb_alpha guarantees RGBA8

	if ((width & (width - 1)) || (height & (height - 1))) {
		LOG_INFO("WARNING: Texture %s is not power-of-two.", filename.c_str());
	}

	// DSA path (GL 4.3+)
	glCreateTextures(GL_TEXTURE_2D, 1, &texid);

	// Compute mip levels and allocate immutable storage
	const int mipLevels = (int)std::floor(std::log2(std::max(width, height))) + 1;
	glTextureStorage2D(texid, mipLevels, GL_RGBA8, width, height);

	// Safe unpack alignment (restore after)
	GLint prevUnpack = 0;
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevUnpack);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

	glTextureSubImage2D(texid, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, image_data);

	// Restore unpack alignment
	glPixelStorei(GL_UNPACK_ALIGNMENT, prevUnpack);

	// Per-texture parameters (set once)
	switch (filter) {
	case FILTER_MIPMAP_NEAREST:
		glTextureParameteri(texid, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
		glTextureParameteri(texid, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glGenerateTextureMipmap(texid);
		break;
	case FILTER_MIPMAP_LINEAR:
		glTextureParameteri(texid, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
		glTextureParameteri(texid, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glGenerateTextureMipmap(texid);
		break;
	case FILTER_NEAREST:
		glTextureParameteri(texid, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTextureParameteri(texid, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		break;
	default: // FILTER_LINEAR
		glTextureParameteri(texid, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTextureParameteri(texid, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		break;
	}

	glTextureParameteri(texid, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTextureParameteri(texid, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	// Anisotropy only if mipmaps are present
	if (filter == FILTER_MIPMAP_LINEAR || filter == FILTER_MIPMAP_NEAREST) {
		if (glewIsExtensionSupported("GL_EXT_texture_filter_anisotropic")) {
			GLfloat maxAniso = 0.0f;
			glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxAniso);
			if (maxAniso > 0.0f) {
				glTextureParameterf(texid, GL_TEXTURE_MAX_ANISOTROPY_EXT, maxAniso);
			}
		}
	}

	stbi_image_free(image_data);
	loaded = true;

	LOG_INFO("Texture Loaded: ID=%u Size=%dx%d Components=%d File=%s", texid, width, height, comp, name.c_str());
}

void TEX::UseTexture(bool /*linear*/, bool /*mipmapping*/) const {
	// Just bind to unit 0 (or expose a unit parameter if you prefer)
	glBindTextureUnit(0, texid);
}


void TEX::UseTextureUnit(GLuint unit) const {
	if (!loaded || texid == 0) return;
	TEX::BindTextureUnit(unit, texid, GL_TEXTURE_2D);
}

void TEX::BindTextureUnit(GLuint unit, GLuint id, GLenum target) {
	// Prefer DSA if available (GL 4.5 or ARB_direct_state_access)
	if (glBindTextureUnit) {
		glBindTextureUnit(unit, id);
		return;
	}

	// Fallback for GL 4.3 core
	glActiveTexture(GL_TEXTURE0 + unit);
	glBindTexture(target, id);
}

void TEX::SetBlendMode(bool alphaTest) const {

	if (alphaTest) {
		glDisable(GL_BLEND);
	}
	else {
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	}
}

GLuint TEX::GetTexID() const {
	return texid;
}

TextureInfo TEX::GetInfo() const {
	return TextureInfo{
		width,
		height,
		comp,
		name,
		archive,
		loaded
	};
}

// -----------------------------------------------------------------------------
// SaveFramebufferToPNG
// Static helper to dump the current framebuffer (bottom-left origin) to PNG
// -----------------------------------------------------------------------------
void TEX::SaveFramebufferToPNG(int width, int height, const std::string& filename, const std::string& folder)
{
	std::vector<unsigned char> buffer(static_cast<size_t>(width) * height * 4);
	glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, buffer.data());


	// Force RGB = 0 to have alpha = 0
	for (int y = 0; y < height; ++y) {
		for (int x = 0; x < width; ++x) {
			unsigned char* px = &buffer[(y * width + x) * 4];
			if (px[0] == 0 && px[1] == 0 && px[2] == 0)
				px[3] = 0; // set alpha to 0
		}
	}

	// Flip vertically
	for (int y = 0; y < height / 2; ++y) {
		std::swap_ranges(
			buffer.data() + y * width * 4,
			buffer.data() + (y + 1) * width * 4,
			buffer.data() + (height - y - 1) * width * 4
		);
	}

	std::string outName = filename;
	std::filesystem::path pathCheck(outName);
	if (!pathCheck.has_extension())
		outName += ".png";

	std::filesystem::path outPath;
	if (!folder.empty()) {
		std::filesystem::create_directories(folder);
		outPath = std::filesystem::path(folder) / outName;
	}
	else {
		outPath = outName;
	}

	stbi_write_png(outPath.string().c_str(), width, height, 4, buffer.data(), width * 4);
	LOG_INFO("Sprite snapshot saved: %s", outPath.string().c_str());
}


void TEX::Snapshot(const std::string& filename, const std::string& folder) {
	RECT rc{};
	GetClientRect(win_get_window(), &rc);
	int width = rc.right - rc.left;
	int height = rc.bottom - rc.top;

	if (width <= 0 || height <= 0) {
		LOG_ERROR("TEX::Snapshot - invalid window size");
		return;
	}

	std::vector<unsigned char> buffer(static_cast<size_t>(width) * height * 4);
	glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, buffer.data());

	for (int y = 0; y < height / 2; ++y) {
		std::swap_ranges(buffer.data() + y * width * 4,
			buffer.data() + (y + 1) * width * 4,
			buffer.data() + (height - y - 1) * width * 4);
	}

	std::string outName = filename;
	if (outName.empty()) {
		const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
		tm tmNow{};
		localtime_s(&tmNow, &now);

		std::ostringstream oss;
		oss << std::put_time(&tmNow, "%Y%m%d_%H%M%S");
		std::string stamp = oss.str();

		outName = std::string("snapshot") + "_" + stamp + ".png";
	}
	else {
		std::filesystem::path pathCheck(outName);
		if (!pathCheck.has_extension()) {
			outName += ".png";
		}
	}

	std::filesystem::path outPath;
	if (!folder.empty()) {
		std::filesystem::create_directories(folder);
		outPath = std::filesystem::path(folder) / outName;
	}
	else {
		outPath = outName;
	}

	stbi_write_png(outPath.string().c_str(), width, height, 4, buffer.data(), width * 4);
	LOG_INFO("Snapshot saved: %s", outPath.string().c_str());
}