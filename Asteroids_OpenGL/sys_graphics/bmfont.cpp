#include "bmfont.h"
#include "shader_util.h"
#include "sys_log.h"
#include <fstream>
#include <sstream>
#include <cstdarg>
#include <algorithm> // for std::clamp
#include "debug_draw.h"

static const char* vertexShaderSrc = R"(
		#version 330 core
		layout(location = 0) in vec3 aPos;
		layout(location = 1) in vec2 aUV;
		layout(location = 2) in vec4 aColor;
		out vec2 vUV;
		out vec4 vColor;
		uniform mat4 u_proj;
		void main() {
			vUV = aUV;
			vColor = aColor;
			gl_Position = u_proj * vec4(aPos.xy, 0.0, 1.0); // use Z=0.0
		}
	)";

static const char* fragmentShaderSrc = R"(
    #version 330 core
    in vec2 vUV;
    in vec4 vColor;

    uniform sampler2D tex;

    // NEW: clip uniforms (in framebuffer pixel coords, lower-left origin)
    uniform int   uClipEnabled;     // 0 = off, 1 = on
    uniform ivec4 uClipRect;        // (x, y, w, h)

    out vec4 FragColor;

    void main() {
        // Clip in fragment shader so partial glyphs are visible at edges
        if (uClipEnabled == 1) {
            ivec2 p = ivec2(int(gl_FragCoord.x), int(gl_FragCoord.y));
            if (p.x <  uClipRect.x ||
                p.y <  uClipRect.y ||
                p.x >= (uClipRect.x + uClipRect.z) ||
                p.y >= (uClipRect.y + uClipRect.w)) {
                discard;
            }
        }

        FragColor = texture(tex, vUV) * vColor;
    }
)";

static inline std::size_t key(int i, int j) {
	return ((std::size_t)i << 16) | (unsigned int)j;
}

// -----------------------------------------------------------------------------
// Constructor
// -----------------------------------------------------------------------------
BMFont::BMFont(int width, int height)
	: surfaceWidth(width),
	surfaceHeight(height),
	kernCount(0),
	fontBlend(0),
	fontScale(1.0f),
	fontAngle(0),
	cachingEnabled(false),
	fontAlign(FONT_ALIGN_NONE),
	fontOriginBottom(true),
	useKerning(true),
	vao(0),
	vbo(0),
	shader(0),
	uProjLoc(-1)
{
	setColor(RGB_WHITE);
}

// -----------------------------------------------------------------------------
// Destructor
// -----------------------------------------------------------------------------
BMFont::~BMFont() {
	Shutdown();
	LOG_INFO("BMFont instance freed");
}

// -----------------------------------------------------------------------------
// Load and Parse .fnt File
// -----------------------------------------------------------------------------
bool BMFont::loadFont(const std::string& fontFileName) {
	std::string fullPath = dataPath.empty() ? fontFileName : dataPath + fontFileName;

	LOG_INFO("Opening file: %s", fullPath.c_str());
	std::ifstream stream(fullPath);
	if (!stream) {
		LOG_ERROR("Cannot find font file: %s", fullPath.c_str());
		return false;
	}

	if (!parseFont(fullPath)) return false;

	kernCount = kernMap.size();

	if (!dataPath.empty()) {
		imageFileName = dataPath + imageFileName;
	}

	try {
		texture = std::make_unique<TEX>(imageFileName);
	}
	catch (const std::exception& e) {
		LOG_ERROR("Failed to load texture: %s", e.what());
		return false;
	}

	return true;
}

// -----------------------------------------------------------------------------
// InitGL - Setup OpenGL 4 shader, VAO, and VBO
// -----------------------------------------------------------------------------

bool BMFont::InitGL() {
	// Check if GL context is ready
	if (!wglGetCurrentContext()) {
		LOG_ERROR("BMFont::InitGL() - No OpenGL context is current");
		return false;
	}

	// Clear any previous GL errors
	glGetError();

	// Compile vertex shader
	GLuint vs = CompileShader(GL_VERTEX_SHADER, vertexShaderSrc, "Sprite Vertex");
	if (!vs) {
		LOG_ERROR("BMFont::InitGL() - Vertex shader compilation failed");
		return false;
	}
	LOG_INFO("BMFont::InitGL() - Vertex shader compiled successfully (ID: %u)", vs);

	// Compile fragment shader
	GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fragmentShaderSrc, "Sprite Fragment");
	if (!fs) {
		LOG_ERROR("BMFont::InitGL() - Fragment shader compilation failed");
		return false;
	}
	LOG_INFO("BMFont::InitGL() - Fragment shader compiled successfully (ID: %u)", fs);

	// Link shader program
	shader = LinkShaderProgram(vs, fs);
	if (!shader) {
		LOG_ERROR("BMFont::InitGL() - Shader program linking failed");
		return false;
	}
	LOG_INFO("BMFont::InitGL() - Shader program linked successfully (Program ID: %u)", shader);

	uProjLoc = glGetUniformLocation(shader, "u_proj");
	uTextureLoc = glGetUniformLocation(shader, "tex");
	uClipEnabledLoc = glGetUniformLocation(shader, "uClipEnabled");
	uClipRectLoc = glGetUniformLocation(shader, "uClipRect"); // ivec4(x,y,w,h)

	glGenVertexArrays(1, &vao);
	glGenBuffers(1, &vbo);

	glBindVertexArray(vao);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);

	glEnableVertexAttribArray(0); // Position
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(TexVertex), (void*)offsetof(TexVertex, x));

	glEnableVertexAttribArray(1); // TexCoord
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(TexVertex), (void*)offsetof(TexVertex, tx));

	glEnableVertexAttribArray(2); // Color
	glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(TexVertex), (void*)offsetof(TexVertex, color));

	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);

	LOG_INFO("BMFont::InitGL() - VAO and VBO setup complete");

	return true;
}

// -----------------------------------------------------------------------------
// Shutdown - Clean up OpenGL resources
// -----------------------------------------------------------------------------
void BMFont::Shutdown() {
	if (vbo) glDeleteBuffers(1, &vbo);
	if (vao) glDeleteVertexArrays(1, &vao);
	if (shader) glDeleteProgram(shader);
	vbo = vao = shader = 0;
}

// -----------------------------------------------------------------------------
// Render - Draw all queued glyphs using VAO/VBO and shader
// -----------------------------------------------------------------------------
void BMFont::Render() {
	if (!texture || vertices.empty() || !shader) {
		// Clear stale batches if any
		if (!batches.empty() && !cachingEnabled) batches.clear();
		return;
	}

	aae::math::mat4 proj = aae::math::ortho(0.0f, (float)surfaceWidth, 0.0f, (float)surfaceHeight);

	glUseProgram(shader);
	glUniformMatrix4fv(uProjLoc, 1, GL_FALSE, aae::math::value_ptr(proj));
	glUniform1i(uTextureLoc, 0);

	glActiveTexture(GL_TEXTURE0);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_STENCIL_TEST);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	texture->UseTexture(0, 0);

	glBindVertexArray(vao);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glBufferData(GL_ARRAY_BUFFER,
		(GLsizeiptr)(vertices.size() * sizeof(TexVertex)),
		vertices.data(),
		GL_DYNAMIC_DRAW);

	if (!batches.empty()) {
		// Draw each batch with its own clip state
		for (const DrawBatch& b : batches) {
			glUniform1i(uClipEnabledLoc, b.clip ? 1 : 0);
			glUniform4i(uClipRectLoc, b.x, b.y, b.w, b.h);
			glDrawArrays(GL_TRIANGLES, b.first, b.count);
		}
	}
	else {
		// Fallback: single draw using current global clip state
		glUniform1i(uClipEnabledLoc, clipEnabled ? 1 : 0);
		glUniform4i(uClipRectLoc, clipX, clipY, clipW, clipH);
		glDrawArrays(GL_TRIANGLES, 0, (GLsizei)vertices.size());
	}

	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glUseProgram(0);

	if (!cachingEnabled) {
		vertices.clear();
		batches.clear();
	}
}

// -----------------------------------------------------------------------------
// Parsing and Text Layout Helpers
// -----------------------------------------------------------------------------
bool BMFont::parseFont(const std::string& file) {
	std::ifstream stream(file);
	std::string line, read, keyStr, value;
	std::size_t i;
	CharDescriptor ch;
	KerningInfo kern;

	while (std::getline(stream, line)) {
		std::stringstream lineStream(line);
		lineStream >> read;

		if (read == "common") {
			while (!lineStream.eof()) {
				lineStream >> read;
				i = read.find('=');
				if (i == std::string::npos) continue;
				keyStr = read.substr(0, i);
				value = read.substr(i + 1);
				std::stringstream ss(value);
				if (keyStr == "lineHeight")	ss >> lineHeight;
				else if (keyStr == "base")		ss >> base;
				else if (keyStr == "scaleW")	ss >> sheetWidth;
				else if (keyStr == "scaleH")	ss >> sheetHeight;
				else if (keyStr == "pages")	ss >> pages;
				else if (keyStr == "outline")	ss >> outline;
			}
		}
		else if (read == "page") {
			while (!lineStream.eof()) {
				lineStream >> read;
				i = read.find('=');
				if (i == std::string::npos) continue;
				keyStr = read.substr(0, i);
				value = read.substr(i + 1);
				std::stringstream ss(value);
				if (keyStr == "file") {
					ss >> imageFileName;
					if (imageFileName.front() == '"')
						imageFileName = imageFileName.substr(1, imageFileName.size() - 2);
				}
			}
		}
		else if (read == "char") {
			int id = 0;
			while (!lineStream.eof()) {
				lineStream >> read;
				i = read.find('=');
				if (i == std::string::npos) continue;
				keyStr = read.substr(0, i);
				value = read.substr(i + 1);
				std::stringstream ss(value);
				if (keyStr == "id")			ss >> id;
				else if (keyStr == "x")		ss >> ch.x;
				else if (keyStr == "y")		ss >> ch.y;
				else if (keyStr == "width")	ss >> ch.width;
				else if (keyStr == "height")ss >> ch.height;
				else if (keyStr == "xoffset")ss >> ch.xOffset;
				else if (keyStr == "yoffset")ss >> ch.yOffset;
				else if (keyStr == "xadvance")ss >> ch.xAdvance;
				else if (keyStr == "page")	ss >> ch.page;
			}
			chars[id] = ch;
		}
		else if (read == "kernings") {
			while (!lineStream.eof()) {
				lineStream >> read;
				i = read.find('=');
				if (i == std::string::npos) continue;
				keyStr = read.substr(0, i);
				value = read.substr(i + 1);
				if (keyStr == "count") std::stringstream(value) >> kernCount;
			}
		}
		else if (read == "kerning") {
			while (!lineStream.eof()) {
				lineStream >> read;
				i = read.find('=');
				if (i == std::string::npos) continue;
				keyStr = read.substr(0, i);
				value = read.substr(i + 1);
				std::stringstream ss(value);
				if (keyStr == "first")		ss >> kern.first;
				else if (keyStr == "second")ss >> kern.second;
				else if (keyStr == "amount")ss >> kern.amount;
			}
			kernMap[key(kern.first, kern.second)] = kern.amount;
		}
	}
	stream.close();

	for (auto& pair : chars)
		calculateTextureCoords(pair.second);
	LOG_INFO("Font Parsed");

	int count = 0;
	for (const auto& [id, ch] : chars) {
		if (ch.width > 0 && ch.height > 0) {
			LOG_INFO("Glyph %d: ST(%f,%f) WH(%f,%f) Px(%d,%d)", id, ch.st.s, ch.st.t, ch.st.w, ch.st.h, ch.width, ch.height);
			if (++count > 5) break;
		}
	}

	return true;
}

void BMFont::calculateTextureCoords(CharDescriptor& c) {
	c.st.s = (float)c.x / sheetWidth;
	c.st.t = 1.0f - (float)c.y / sheetHeight;
	c.st.w = (float)c.width / sheetWidth;
	c.st.h = (float)c.height / sheetHeight;
}

int BMFont::getKerningPair(int first, int second) const {
	if (kernCount && useKerning) {
		auto it = kernMap.find(key(first, second));
		return (it != kernMap.end()) ? it->second : 0;
	}
	return 0;
}

Vec2 BMFont::rotateAroundPoint(float x, float y, float cx, float cy, float cosTheta, float sinTheta) {
	float dx = x - cx;
	float dy = y - cy;
	return Vec2(
		dx * cosTheta - dy * sinTheta + cx,
		dx * sinTheta + dy * cosTheta + cy
	);
}

void BMFont::printKerningPairs() {
	for (const auto& entry : kernMap) {
		int first = (entry.first >> 16) & 0xFFFF;
		int second = entry.first & 0xFFFF;
		int amount = entry.second;
		LOG_INFO("%d,%d,%d,", first, second, amount);
	}
}

void BMFont::printString(float x, float y, char* text) {
	if (!text || !*text) return;

	float cursorX = x;
	float cursorY = y;

	if (fontOriginBottom)
		cursorY += lineHeight * fontScale;

	cursorX *= 1.0f / fontScale;
	cursorY *= 1.0f / fontScale;

	originalX = x;
	size_t len = strlen(text);
	if (len == 0) return;

	switch (fontAlign) {
	case FONT_ALIGN_NEAR:
		cursorX = lineHeight;
		break;
	case FONT_ALIGN_CENTER:
		cursorX = surfaceWidth / 2.0f - getStrWidth(text) / 2.0f;
		break;
	case FONT_ALIGN_FAR:
		cursorX = surfaceWidth - getStrWidth(text);
		break;
	default:
		break;
	}

	Vec2 origin(cursorX, cursorY);

	for (size_t i = 0; i < len; ++i) {
		char ch = text[i];
		if (ch == '\n') {
			cursorX = originalX;
			cursorY -= (lineHeight * fontScale);
			continue;
		}

		auto it = chars.find(ch);
		if (it == chars.end()) continue;
		const auto& glyph = it->second;

		float cx = cursorX + glyph.xOffset;
		float cy = cursorY;

		if (fontOriginBottom)
			cy -= glyph.yOffset;
		else
			cy += glyph.yOffset;

		float dx = cx + glyph.width;
		float dy = fontOriginBottom ? (cy - glyph.height) : (cy + glyph.height);

		cx *= fontScale; cy *= fontScale;
		dx *= fontScale; dy *= fontScale;

		Vec2 p0(cx, cy);
		Vec2 p1(dx, cy);
		Vec2 p2(dx, dy);
		Vec2 p3(cx, dy);

		if (fontAngle != 0) {
			float angleRad = (fontAngle * aae::math::pi) / 180.0f;
			float cosA = cosf(angleRad);
			float sinA = sinf(angleRad);
			p0 = rotateAroundPoint(p0.x, p0.y, origin.x, origin.y, cosA, sinA);
			p1 = rotateAroundPoint(p1.x, p1.y, origin.x, origin.y, cosA, sinA);
			p2 = rotateAroundPoint(p2.x, p2.y, origin.x, origin.y, cosA, sinA);
			p3 = rotateAroundPoint(p3.x, p3.y, origin.x, origin.y, cosA, sinA);
		}

		const auto& st = glyph.st;
		vertices.emplace_back(p0.x, p0.y, 0.0f, st.s, st.t, fontColor);
		vertices.emplace_back(p1.x, p1.y, 0.0f, st.s + st.w, st.t, fontColor);
		vertices.emplace_back(p2.x, p2.y, 0.0f, st.s + st.w, st.t - st.h, fontColor);
		vertices.emplace_back(p2.x, p2.y, 0.0f, st.s + st.w, st.t - st.h, fontColor);
		vertices.emplace_back(p3.x, p3.y, 0.0f, st.s, st.t - st.h, fontColor);
		vertices.emplace_back(p0.x, p0.y, 0.0f, st.s, st.t, fontColor);

		if (i + 1 < len)
			cursorX += getKerningPair(ch, text[i + 1]);

		cursorX += glyph.xAdvance;
	}
}

void BMFont::fPrint(float x, float y, const char* fmt, ...) {
	if (!fmt) return;
	char buffer[1024] = { 0 };
	va_list args;
	va_start(args, fmt);
	vsprintf_s(buffer, sizeof(buffer), fmt, args);
	va_end(args);
	printString(x, y, buffer);
}

void BMFont::fPrint(float scale, float x, float y, const char* fmt, ...) {
	if (!fmt) return;
	char buffer[1024] = { 0 };
	va_list args;
	va_start(args, fmt);
	vsprintf_s(buffer, sizeof(buffer), fmt, args);
	va_end(args);
	setScale(scale);
	printString(x, y, buffer);
}

void BMFont::fPrint(float x, float y, rgb_t color, float scale, const char* fmt, ...) {
	if (!fmt) return;
	char buffer[1024] = { 0 };
	va_list args;
	va_start(args, fmt);
	vsprintf_s(buffer, sizeof(buffer), fmt, args);
	va_end(args);
	setColor(color);
	setScale(scale);
	printString(x, y, buffer);
}

void BMFont::fPrint(float x, float y, rgb_t color, float scale, int angle, const char* fmt, ...) {
	if (!fmt) return;
	char buffer[1024] = { 0 };
	va_list args;
	va_start(args, fmt);
	vsprintf_s(buffer, sizeof(buffer), fmt, args);
	va_end(args);
	setColor(color);
	setScale(scale);
	setAngle(angle);
	setAlign(FONT_ALIGN_CENTER);
	printString(x, y, buffer);
}

void BMFont::fPrintCenter(float y, char* text) {
	if (!text) return;
	float width = getStrWidth(text);
	originalX = width;
	printString((surfaceWidth / 2.0f) - (width / 2.0f), y, text);
}

float BMFont::getStrWidth(const char* str) {
	if (!str || !*str) return 0.0f;
	float total = 0.0f;
	for (size_t i = 0; str[i]; ++i) {
		auto it = chars.find(str[i]);
		if (it == chars.end()) continue;
		total += fontScale * it->second.xAdvance;
		if (str[i + 1])
			total += getKerningPair(str[i], str[i + 1]);
	}
	return total;
}

float BMFont::getStrWidth(const std::string& str) {
	return getStrWidth(str.c_str());
}
void BMFont::setPath(const std::string& path) {
	dataPath = path;
}

void BMFont::setScale(float scale) {
	if (scale > 0.1f && scale < 10.0f) {
		fontScale = scale;
	}
}

void BMFont::setAngle(int degrees) {
	// Normalize angle to range [0, 360)
	fontAngle = (degrees % 360 + 360) % 360;
}

void BMFont::setBlend(int mode) {
	fontBlend = mode;
}

void BMFont::setAlign(FontAlign align) {
	if (align <= FONT_ALIGN_FAR) {
		fontAlign = align;
	}
}

void BMFont::setOrigin(FontOrigin origin) {
	fontOriginBottom = (origin == FONT_ORIGIN_BOTTOM);
}

void BMFont::setCaching(bool enable) {
	cachingEnabled = enable;
}

//void BMFont::setKerning(bool enable) {
//	useKerning = enable;
//}

void BMFont::setColor(rgb_t color) {
	fontColor = color;
}

void BMFont::setColor(int r, int g, int b, int a) {
	fontColor = MAKE_RGBA(r, g, b, a);
}

void BMFont::clearCache() {
	vertices.clear();
}

float BMFont::setHeight() const {
	return lineHeight * fontScale;
}

std::string BMFont::GetPath() const {
	return dataPath;
}

// -----------------------------------------------------------------------------
// measureRunPixels
// Computes rendered width in pixels for a substring [s, s+len) using xAdvance
// plus kerning between consecutive characters. Returns 0 if empty or missing.
// -----------------------------------------------------------------------------
float BMFont::measureRunPixels(const char* s, int len) const
{
	if (!s || len <= 0) return 0.0f;

	float w = 0.0f;
	for (int i = 0; i < len; ++i) {
		const char c = s[i];
		auto it = chars.find(c);
		if (it == chars.end()) continue;

		if (i + 1 < len) {
			const char n = s[i + 1];
			w += getKerningPair(c, n);
		}
		w += it->second.xAdvance;
	}
	return w * fontScale;
}

// -----------------------------------------------------------------------------
// spaceAdvancePixels
// Returns pixel width of a single ASCII space at current scale.
// Falls back to a fraction of line height if ' ' is missing.
// -----------------------------------------------------------------------------
float BMFont::spaceAdvancePixels() const
{
	auto it = chars.find(' ');
	if (it != chars.end())
		return it->second.xAdvance * fontScale;

	return 0.25f * linePixelHeight();
}

// -----------------------------------------------------------------------------
// printStringN
// Print 'len' characters from 'text' starting at (x,y), mirroring printString.
// -----------------------------------------------------------------------------
void BMFont::printStringN(float x, float y, const char* text, int len)
{
	if (!text || len <= 0) return;

	float cursorX = x;
	float cursorY = y;

	if (fontOriginBottom)
		cursorY += lineHeight * fontScale;

	// Work in unscaled internal space (match existing math)
	const float invScale = (fontScale != 0.0f) ? (1.0f / fontScale) : 1.0f;
	cursorX *= invScale;
	cursorY *= invScale;

	Vec2 origin(cursorX, cursorY);

	for (int i = 0; i < len; ++i) {
		char ch = text[i];
		if (ch == '\n') {
			cursorX = x * invScale;
			cursorY -= lineHeight;
			continue;
		}

		auto it = chars.find(ch);
		if (it == chars.end()) continue;
		const auto& glyph = it->second;

		float cx = cursorX + glyph.xOffset;
		float cy = cursorY;

		if (fontOriginBottom)
			cy -= glyph.yOffset;
		else
			cy += glyph.yOffset;

		float dx = cx + glyph.width;
		float dy = fontOriginBottom ? (cy - glyph.height) : (cy + glyph.height);

		// Scale to pixels
		cx *= fontScale; cy *= fontScale;
		dx *= fontScale; dy *= fontScale;

		Vec2 p0(cx, cy);
		Vec2 p1(dx, cy);
		Vec2 p2(dx, dy);
		Vec2 p3(cx, dy);

		if (fontAngle != 0) {
			float angleRad = (fontAngle * aae::math::pi) / 180.0f;
			float cosA = cosf(angleRad);
			float sinA = sinf(angleRad);
			p0 = rotateAroundPoint(p0.x, p0.y, origin.x, origin.y, cosA, sinA);
			p1 = rotateAroundPoint(p1.x, p1.y, origin.x, origin.y, cosA, sinA);
			p2 = rotateAroundPoint(p2.x, p2.y, origin.x, origin.y, cosA, sinA);
			p3 = rotateAroundPoint(p3.x, p3.y, origin.x, origin.y, cosA, sinA);
		}

		const auto& st = glyph.st;
		vertices.emplace_back(p0.x, p0.y, 0.0f, st.s, st.t, fontColor);
		vertices.emplace_back(p1.x, p1.y, 0.0f, st.s + st.w, st.t, fontColor);
		vertices.emplace_back(p2.x, p2.y, 0.0f, st.s + st.w, st.t - st.h, fontColor);
		vertices.emplace_back(p2.x, p2.y, 0.0f, st.s + st.w, st.t - st.h, fontColor);
		vertices.emplace_back(p3.x, p3.y, 0.0f, st.s, st.t - st.h, fontColor);
		vertices.emplace_back(p0.x, p0.y, 0.0f, st.s, st.t, fontColor);

		if (i + 1 < len)
			cursorX += getKerningPair(ch, text[i + 1]);

		cursorX += glyph.xAdvance;
	}
}

//
// ALL OF THE MAJOR LIST OF CODE BELOW IS FOR A SINGLE PURPOSE, A SCROLLABLE TEXT LISTBOX
//
// 
// 
// 
// 
// 
// -----------------------------------------------------------------------------
// wrapTextByPixels (robust, cumulative-measure)
// Pixel-accurate word wrap against boxW in pixels. Honors explicit '\n'.
// Strategy:
//   - Build each visual line by cumulatively measuring the ENTIRE candidate
//     substring [lineStart, trialEnd). This naturally accounts for kerning
//     across token boundaries and the exact number of spaces present.
//   - If adding "spaces + next word" overflows, emit the line WITHOUT those
//     trailing spaces and start a new line from the word.
//   - If a single word exceeds boxW, hard-break inside that word.
//   - Trailing spaces are trimmed before emitting any line.
// -----------------------------------------------------------------------------
void BMFont::wrapTextByPixels(const char* text, float boxW,
	std::vector<std::pair<const char*, int>>& outLines)
{
	outLines.clear();
	if (!text || !*text || boxW <= 0.0f) return;

	const float wrapEps = 0.75f; // guard against scissor/float rounding
	const char* p = text;

	while (*p) {
		// Skip leading spaces at the start of a visual line
		while (*p == ' ') ++p;

		const char* lineStart = p;
		const char* t = p;

		bool restarted = false;

		// Accumulate tokens until newline or overflow
		while (*t && *t != '\n') {
			// Record where spaces (if any) begin before the next word
			const char* spacesBegin = t;
			while (*t == ' ') ++t; // spaces between words (0 for first word)
			const char* wordStart = t;
			while (*t && *t != ' ' && *t != '\n') ++t; // advance over the word
			const char* wordEnd = t;

			// If there was no word (e.g., trailing spaces before newline), stop
			if (wordStart == wordEnd) break;

			// Trial candidate includes the spaces and the word
			const int trialLen = static_cast<int>(wordEnd - lineStart);
			const float trialW = measureRunPixels(lineStart, trialLen);

			if (trialW <= boxW - wrapEps) {
				// Accept this "spaces + word" and continue growing the line
				continue;
			}

			// Overflow with "spaces + word"
			if (spacesBegin > lineStart) {
				// We already had at least one token on this line.
				// Emit everything up to the spaces that caused overflow.
				int lineLen = static_cast<int>(spacesBegin - lineStart);
				// Trim trailing spaces just in case
				while (lineLen > 0 && lineStart[lineLen - 1] == ' ')
					--lineLen;
				if (lineLen > 0)
					outLines.emplace_back(lineStart, lineLen);

				// Start the next line at the beginning of the overflowing word
				p = wordStart;
				restarted = true;
				break;
			}
			else {
				// First token on the line itself is too wide: hard-break inside the word
				const int wordLen = static_cast<int>(wordEnd - wordStart);
				int take = 0;
				for (int k = 1; k <= wordLen; ++k) {
					float w = measureRunPixels(wordStart, k);
					if (w <= boxW - wrapEps) take = k; else break;
				}
				if (take == 0) take = 1; // safety to guarantee progress

				outLines.emplace_back(wordStart, take);

				// Continue from after the taken prefix
				p = wordStart + take;
				while (*p == ' ') ++p; // skip any spaces immediately following
				restarted = true;
				break;
			}
		}

		if (restarted)
			continue;

		// Handle newline or end-of-text
		// 't' is at '\n' or end; emit whatever is on this line
		int lineLen = static_cast<int>(t - lineStart);
		while (lineLen > 0 && lineStart[lineLen - 1] == ' ')
			--lineLen;
		if (lineLen > 0)
			outLines.emplace_back(lineStart, lineLen);

		if (*t == '\n') {
			p = t + 1; // consume newline and build next line
		}
		else {
			// End of paragraph
			break;
		}
	}
}

// -----------------------------------------------------------------------------
// PrintParagraphBoxPx
// High-level paragraph renderer that uses pixel-accurate wrapping.
// -----------------------------------------------------------------------------
void BMFont::PrintParagraphBoxPx(float x, float y, float boxW, float boxH,
	const char* text, float contentOffsetY, bool enableClip)
{
	if (!text || !*text || boxW <= 0.0f || boxH <= 0.0f)
		return;

	// Remember where this paragraph's vertices start
	const int vFirst = (int)vertices.size();

	std::vector<std::pair<const char*, int>> lines;
	wrapTextByPixels(text, boxW, lines);
	if (lines.empty()) {
		// Still push an empty batch if you want; here we just early out.
		return;
	}

	const float lh = linePixelHeight();
	if (lh <= 0.0f) return;

	int firstVisible = (int)floorf(contentOffsetY / lh);
	if (firstVisible < 0) firstVisible = 0;

	float intraOffset = fmodf(contentOffsetY, lh);
	if (intraOffset < 0.0f) intraOffset += lh;

	// Your approved baseline math (content moves up as offset grows)
	float lineY = y + boxH - (lh - intraOffset);

	// Top-to-bottom draw (partial visibility allowed; shader will clip)
	for (int i = firstVisible; i < (int)lines.size(); ++i) {
		if (lineY + lh < y) break;          // fully below box
		if (lineY > y + boxH) {              // fully above box; step down
			lineY -= lh;
			continue;
		}

		const char* s = lines[i].first;
		int len = lines[i].second;

		while (len > 0 && *s == ' ') { ++s; --len; } // trim leading space

		if (len > 0) {
			printStringN(x, lineY, s, len);
		}

		lineY -= lh;
		if (lineY + lh < y) break;
	}

	// Record this paragraph as a batch with its own clip state
	const int vCount = (int)vertices.size() - vFirst;
	if (vCount > 0) {
		DrawBatch b;
		b.first = vFirst;
		b.count = vCount;
		b.clip = enableClip;
		b.x = (int)x; b.y = (int)y; b.w = (int)boxW; b.h = (int)boxH;
		batches.emplace_back(b);
	}
}

//-!-Possible Dead Code
// -----------------------------------------------------------------------------
// ParagraphNeedsScrollbarPx - I don't think this is needed anymore, attempt to remove
// -----------------------------------------------------------------------------
/*
bool BMFont::ParagraphNeedsScrollbarPx(float boxW, float boxH, const char* text,
	int* outTotalLines,
	float* outContentHeight)
{
	if (!text || !*text || boxW <= 0.0f || boxH <= 0.0f) {
		if (outTotalLines)    *outTotalLines = 0;
		if (outContentHeight) *outContentHeight = 0.0f;
		return false;
	}

	std::vector<std::pair<const char*, int>> lines;
	wrapTextByPixels(text, boxW, lines);

	const int totalLines = (int)lines.size();
	const float lh = linePixelHeight();
	const float contentH = (totalLines > 0) ? (totalLines * lh) : 0.0f;

	if (outTotalLines)    *outTotalLines = totalLines;
	if (outContentHeight) *outContentHeight = contentH;

	// Small epsilon to avoid off-by-one due to float rounding
	return contentH > (boxH + 0.5f);
}
*/
BMFont::ScrollMetrics BMFont::ComputeScrollMetricsPx(float boxW, float boxH, const char* text)
{
	ScrollMetrics m;
	if (!text || !*text || boxW <= 0.0f || boxH <= 0.0f) return m;

	std::vector<std::pair<const char*, int>> lines;
	wrapTextByPixels(text, boxW, lines);

	m.totalLines = (int)lines.size();
	const float lh = linePixelHeight();
	m.contentH = (m.totalLines > 0) ? m.totalLines * lh : 0.0f;
	m.maxScroll = std::max(0.0f, m.contentH - boxH);
	return m;
}

float BMFont::MapOffsetToSliderCenterPx(float contentOffsetY, float boxH, float thumbH, float maxScroll)
{
	if (boxH <= 0.0f || maxScroll <= 0.0f) return 0.0f;
	float track = std::max(1.0f, boxH - std::max(0.0f, thumbH));
	float t = std::clamp(contentOffsetY / maxScroll, 0.0f, 1.0f);
	return t * track;                      // pixels down from top (center)
}


//This is only if I want to make the slider bigger with longer text.
float BMFont::RecommendThumbHeightPx(float boxH, float contentH, float minThumbPx)
{
	if (boxH <= 0.0f) return 0.0f;
	if (contentH <= boxH) return boxH;  // fits; full height thumb
	float thumb = boxH * (boxH / std::max(contentH, 1.0f));
	if (thumb < minThumbPx) thumb = minThumbPx;
	if (thumb > boxH) thumb = boxH;
	return thumb;
}

// sliderCenterY is in the same pixel space as lbY/boxH.
// Track is [lbY + thumbH*0.5 .. lbY + boxH - thumbH*0.5].
float BMFont::MapSliderCenterToOffsetPx(float sliderCenterY,
	float lbY, float boxH,
	float thumbH,
	float maxScroll)
{
	if (boxH <= 0.0f) return 0.0f;
	const float halfThumb = std::max(0.0f, thumbH * 0.5f);
	const float trackTop = lbY + boxH - halfThumb;
	const float trackBot = lbY + halfThumb;
	const float trackLen = std::max(1.0f, trackTop - trackBot);

	float cy = sliderCenterY;
	if (cy > trackTop) cy = trackTop;
	if (cy < trackBot) cy = trackBot;

	const float downOnTrack = trackTop - cy;      // 0 at top, trackLen at bottom
	const float t = downOnTrack / trackLen;       // 0..1
	float offY = t * std::max(0.0f, maxScroll);
	// small epsilon so bottom is reachable despite floor/fmod
	if (offY > 0.0f) offY = std::min(maxScroll, offY + 0.5f);
	return offY;
}

void BMFont::PrintParagraphBoxBySliderCenter(float x, float y, float boxW, float boxH,
	const char* text,
	float thumbCenterY, float thumbH,
	bool enableClip)
{
	ScrollMetrics m = ComputeScrollMetricsPx(boxW, boxH, text);
	float contentOffsetY = MapSliderCenterToOffsetPx(thumbCenterY, y, boxH, thumbH, m.maxScroll);

	// Call your existing Version B function (6th arg = contentOffsetY)
	PrintParagraphBoxPx(x, y, boxW, boxH, text, contentOffsetY, enableClip);
}