#pragma once
// -----------------------------------------------------------------------------
// debug_draw.h
//
// Header-only debug draw system for OpenGL 2.0 and OpenGL 3.3+
// Draws points and lines in a single call, with per-primitive color.
// Points and lines are kept in separate batches so both can be rendered
// simultaneously without switching modes.
//
// Usage (examples):
//   debugAddPoint(x, y);                          // default color (red)
//   debugAddPoint(x, y, Vec3(0,1,0));        // green point
//   debugAddLine(a, b);                           // default color (red)
//   debugAddLine(a, b, Vec3(1,1,0));         // yellow line
//   debugDrawAll();               // GL2 (calls fixed-function path)
//   debugDrawAll(projMatrix);     // GL3+ (uses VAO/VBO + shader)
//
// Notes:
//   - Batches auto-clear after each draw call.
//   - Circles/boxes/polygons use the line batch.
//   - All comments are ASCII only.
// -----------------------------------------------------------------------------

#include <vector>
#include "sys_gl.h"
#include "shader_util.h"
#include "MathUtils.h"

using Vec2 = aae::math::vec2;
using Vec3 = aae::math::vec3;

// -----------------------------------------------------------------------------
// Internal vertex type: position + color (RGB)
// -----------------------------------------------------------------------------
struct DebugVertex {
	Vec2 pos;
	Vec3 color;
};

// -----------------------------------------------------------------------------
// Internal state (function-local statics so header-only remains safe)
// -----------------------------------------------------------------------------
inline std::vector<DebugVertex>& dbg_points() {
	static std::vector<DebugVertex> s_points;
	return s_points;
}
inline std::vector<DebugVertex>& dbg_lines() {
	static std::vector<DebugVertex> s_lines;
	return s_lines;
}

inline Vec3& dbg_defaultColor() {
	static Vec3 s_def(1.0f, 0.0f, 0.0f); // default red
	return s_def;
}
inline float& dbg_pointSizePx() {
	static float s_ps = 6.0f;
	return s_ps;
}
inline float& dbg_lineWidthPx() {
	static float s_lw = 2.0f;
	return s_lw;
}

// -----------------------------------------------------------------------------
// Configuration helpers
// -----------------------------------------------------------------------------
inline void debugSetDefaultColor(const Vec3& rgb) { dbg_defaultColor() = rgb; }
inline void debugSetPointSize(float pixels) { dbg_pointSizePx() = (pixels > 0.0f ? pixels : 1.0f); }
inline void debugSetLineWidth(float pixels) { dbg_lineWidthPx() = (pixels > 0.0f ? pixels : 1.0f); }
inline void debugClearAll() { dbg_points().clear(); dbg_lines().clear(); }

// -----------------------------------------------------------------------------
// Add primitives (points)
// -----------------------------------------------------------------------------
inline void debugAddPoint(float x, float y) {
	dbg_points().push_back({ Vec2(x, y), dbg_defaultColor() });
}
inline void debugAddPoint(float x, float y, const Vec3& rgb) {
	dbg_points().push_back({ Vec2(x, y), rgb });
}
inline void debugAddPoint(const Vec2& p) {
	dbg_points().push_back({ p, dbg_defaultColor() });
}
inline void debugAddPoint(const Vec2& p, const Vec3& rgb) {
	dbg_points().push_back({ p, rgb });
}

// -----------------------------------------------------------------------------
// Add primitives (lines)
// Each call adds two vertices (a, b) with the same color.
// -----------------------------------------------------------------------------
inline void debugAddLine(const Vec2& a, const Vec2& b) {
	const Vec3 c = dbg_defaultColor();
	dbg_lines().push_back({ a, c });
	dbg_lines().push_back({ b, c });
}
inline void debugAddLine(const Vec2& a, const Vec2& b, const Vec3& rgb) {
	dbg_lines().push_back({ a, rgb });
	dbg_lines().push_back({ b, rgb });
}

// Convenience: triangles, polygons, circles, boxes (all line batch)
inline void debugAddTriangle(const Vec2& a, const Vec2& b, const Vec2& c, const Vec3& rgb) {
	debugAddLine(a, b, rgb); debugAddLine(b, c, rgb); debugAddLine(c, a, rgb);
}
inline void debugAddTriangle(const Vec2& a, const Vec2& b, const Vec2& c) {
	debugAddTriangle(a, b, c, dbg_defaultColor());
}

inline void debugAddPolygon(const std::vector<Vec2>& pts, const Vec3& rgb) {
	if (pts.size() < 2) return;
	for (size_t i = 0; i < pts.size(); ++i) {
		const Vec2& p0 = pts[i];
		const Vec2& p1 = pts[(i + 1) % pts.size()];
		debugAddLine(p0, p1, rgb);
	}
}
inline void debugAddPolygon(const std::vector<Vec2>& pts) {
	debugAddPolygon(pts, dbg_defaultColor());
}

inline void debugAddCircle(const Vec2& center, float radius, int segments, const Vec3& rgb) {
	if (segments < 3) segments = 3;
	const float kTau = 6.28318530718f;
	const float step = kTau / segments;
	Vec2 prev = center + Vec2(cosf(0.0f), sinf(0.0f)) * radius;
	for (int i = 1; i <= segments; ++i) {
		float a = i * step;
		Vec2 next = center + Vec2(cosf(a), sinf(a)) * radius;
		debugAddLine(prev, next, rgb);
		prev = next;
	}
}
inline void debugAddCircle(const Vec2& center, float radius, int segments = 32) {
	debugAddCircle(center, radius, segments, dbg_defaultColor());
}

inline void debugAddBox(const Vec2& mn, const Vec2& mx, const Vec3& rgb) {
	Vec2 a = mn;
	Vec2 b = { mx.x, mn.y };
	Vec2 c = mx;
	Vec2 d = { mn.x, mx.y };
	debugAddLine(a, b, rgb);
	debugAddLine(b, c, rgb);
	debugAddLine(c, d, rgb);
	debugAddLine(d, a, rgb);
}
inline void debugAddBox(const Vec2& mn, const Vec2& mx) {
	debugAddBox(mn, mx, dbg_defaultColor());
}

// Centered box (size sx,sy) at center (x,y) using default color.
// Adds 4 lines to the line batch.
inline void debugAddBoxCenter(float x, float y, float sx, float sy)
{
	const float hx = sx * 0.5f;
	const float hy = sy * 0.5f;
	Vec2 mn(x - hx, y - hy);
	Vec2 mx(x + hx, y + hy);
	debugAddBox(mn, mx); // uses default color
}

// Centered box with explicit color.
inline void debugAddBoxCenter(float x, float y, float sx, float sy, const Vec3& rgb)
{
	const float hx = sx * 0.5f;
	const float hy = sy * 0.5f;
	Vec2 mn(x - hx, y - hy);
	Vec2 mx(x + hx, y + hy);
	debugAddBox(mn, mx, rgb);
}

// Overloads using Vec2 for convenience.
inline void debugAddBoxCenter(const Vec2& center, const Vec2& size)
{
	debugAddBoxCenter(center.x, center.y, size.x, size.y);
}

inline void debugAddBoxCenter(const Vec2& center, const Vec2& size, const Vec3& rgb)
{
	debugAddBoxCenter(center.x, center.y, size.x, size.y, rgb);
}

// -----------------------------------------------------------------------------
// OpenGL 2.0 draw (fixed-function client arrays)
// Call ViewOrtho() before this if needed.
// -----------------------------------------------------------------------------
inline void debugDrawAll()
{
	const auto& P = dbg_points();
	const auto& L = dbg_lines();
	if (P.empty() && L.empty()) return;

	glUseProgram(0);
	glDisable(GL_TEXTURE_2D);

	// Points
	if (!P.empty()) {
		glPointSize(dbg_pointSizePx());
		glEnableClientState(GL_VERTEX_ARRAY);
		glEnableClientState(GL_COLOR_ARRAY);

		glVertexPointer(2, GL_FLOAT, sizeof(DebugVertex), &P[0].pos);
		glColorPointer(3, GL_FLOAT, sizeof(DebugVertex), &P[0].color);

		glDrawArrays(GL_POINTS, 0, (GLsizei)P.size());

		glDisableClientState(GL_COLOR_ARRAY);
		glDisableClientState(GL_VERTEX_ARRAY);
	}

	// Lines
	if (!L.empty()) {
		glLineWidth(dbg_lineWidthPx());
		glEnableClientState(GL_VERTEX_ARRAY);
		glEnableClientState(GL_COLOR_ARRAY);

		glVertexPointer(2, GL_FLOAT, sizeof(DebugVertex), &L[0].pos);
		glColorPointer(3, GL_FLOAT, sizeof(DebugVertex), &L[0].color);

		glDrawArrays(GL_LINES, 0, (GLsizei)L.size());

		glDisableClientState(GL_COLOR_ARRAY);
		glDisableClientState(GL_VERTEX_ARRAY);
	}

	glEnable(GL_TEXTURE_2D);

	// Auto clear after drawing
	debugClearAll();
}

// -----------------------------------------------------------------------------
// OpenGL 3.3+ draw (VAO + shader). Provide projection matrix.
// -----------------------------------------------------------------------------
inline void debugDrawAll(const aae::math::mat4& proj)
{
	const auto& P = dbg_points();
	const auto& L = dbg_lines();
	if (P.empty() && L.empty()) return;

	static GLuint vaoPts = 0, vboPts = 0;
	static GLuint vaoLines = 0, vboLines = 0;
	static GLuint shader = 0;
	static GLint  u_proj_loc = -1;

	// Lazy init
	if (shader == 0) {
		const char* vsSrc = R"(
			#version 330 core
			layout(location = 0) in Vec2 in_pos;
			layout(location = 1) in Vec3 in_color;
			uniform mat4 u_proj;
			out Vec3 v_color;
			void main() {
				gl_PointSize = 6.0; // updated at draw via glPointSize
				v_color = in_color;
				gl_Position = u_proj * vec4(in_pos, 0.0, 1.0);
			}
		)";
		const char* fsSrc = R"(
			#version 330 core
			in Vec3 v_color;
			out vec4 out_color;
			void main() {
				out_color = vec4(v_color, 1.0);
			}
		)";
		GLuint vs = CompileShader(GL_VERTEX_SHADER, vsSrc, "dbg_vs");
		GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fsSrc, "dbg_fs");
		shader = LinkShaderProgram(vs, fs);
		u_proj_loc = glGetUniformLocation(shader, "u_proj");
	}

	if (vaoPts == 0) {
		glGenVertexArrays(1, &vaoPts);
		glGenBuffers(1, &vboPts);
	}
	if (vaoLines == 0) {
		glGenVertexArrays(1, &vaoLines);
		glGenBuffers(1, &vboLines);
	}

	glUseProgram(shader);
	glUniformMatrix4fv(u_proj_loc, 1, GL_FALSE, value_ptr(proj));

	// Points batch
	if (!P.empty()) {
		glPointSize(dbg_pointSizePx());

		glBindVertexArray(vaoPts);
		glBindBuffer(GL_ARRAY_BUFFER, vboPts);
		glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(P.size() * sizeof(DebugVertex)), P.data(), GL_DYNAMIC_DRAW);

		glEnableVertexAttribArray(0); // pos
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(DebugVertex), (void*)offsetof(DebugVertex, pos));
		glEnableVertexAttribArray(1); // color
		glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(DebugVertex), (void*)offsetof(DebugVertex, color));

		glDrawArrays(GL_POINTS, 0, (GLsizei)P.size());

		glDisableVertexAttribArray(1);
		glDisableVertexAttribArray(0);
		glBindVertexArray(0);
	}

	// Lines batch
	if (!L.empty()) {
		glLineWidth(dbg_lineWidthPx());

		glBindVertexArray(vaoLines);
		glBindBuffer(GL_ARRAY_BUFFER, vboLines);
		glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(L.size() * sizeof(DebugVertex)), L.data(), GL_DYNAMIC_DRAW);

		glEnableVertexAttribArray(0); // pos
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(DebugVertex), (void*)offsetof(DebugVertex, pos));
		glEnableVertexAttribArray(1); // color
		glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(DebugVertex), (void*)offsetof(DebugVertex, color));

		glDrawArrays(GL_LINES, 0, (GLsizei)L.size());

		glDisableVertexAttribArray(1);
		glDisableVertexAttribArray(0);
		glBindVertexArray(0);
	}

	glUseProgram(0);

	// Auto clear after drawing
	debugClearAll();
}
