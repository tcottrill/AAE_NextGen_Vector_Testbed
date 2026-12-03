#pragma once
// -----------------------------------------------------------------------------
// picture_size.h - The size of the game frame and where the beams land on it,
// shared by the OpenGL path (emulator.cpp) and the Vulkan one (vk_renderer.cpp)
// so the two stay pixel for pixel alike.
//
// The beams are drawn straight into the game frame, no intermediate square
// texture. The frame is either the picture's size on screen (Settings >
// Render Resolution > Match Window) or the 1024 x 768 reference frame. Every
// knob that is measured in frame pixels (beam blur, halation radius) is kept
// in units of that 1024 x 768 reference and scaled by pic_ref_scale_x/y, so a
// saved setting looks the same at any size.
// Copyright (C) 2026 Tim Cottrill - GNU GPL v3 or later.
// -----------------------------------------------------------------------------

#include <algorithm>

// The reference frame: what every knob's pixel units mean, and the frame size
// with Render Resolution set to 1024.
const int PIC_REF_W = 1024;
const int PIC_REF_H = 768;
// Bloom pyramid level 0 is always half the reference frame, so the bloom
// keeps the same spread relative to the picture at any frame size.
const int PIC_BLOOM_W = PIC_REF_W / 2;
const int PIC_BLOOM_H = PIC_REF_H / 2;
// Most halving passes between a native frame and bloom level 0 (16K wide).
const int PIC_BLOOM_MAX_REDUCE = 5;

// The picture's place in a cw x ch window: letterboxed at 4:3 or stretched
// over the whole client (Settings > Keep 4:3 Aspect). GL coordinates: y from
// the bottom.
inline void pic_viewport(int cw, int ch, bool keepAspect, int* vx, int* vy, int* vw, int* vh)
{
	*vx = 0; *vy = 0; *vw = cw; *vh = ch;
	if (keepAspect)
	{
		const float aspect = (float)PIC_REF_W / (float)PIC_REF_H;
		*vh = (int)(cw / aspect);
		if (*vh > ch) { *vh = ch; *vw = (int)(ch * aspect); }
		*vx = (cw - *vw) / 2;
		*vy = (ch - *vh) / 2;
	}
}

// The game frame's size for a vw x vh picture on screen.
inline void pic_frame_size(bool native, int vw, int vh, int* fw, int* fh)
{
	if (!native || vw <= 0 || vh <= 0) { *fw = PIC_REF_W; *fh = PIC_REF_H; return; }
	*fw = (std::max)(vw, 16);
	*fh = (std::max)(vh, 12);
}

inline float pic_ref_scale_x(int fw) { return (float)fw / (float)PIC_REF_W; }
inline float pic_ref_scale_y(int fh) { return (float)fh / (float)PIC_REF_H; }

// The game's rect (emulator.cpp GameRect: where the 1024 x 1024 beam canvas
// sits on a 1024 x 1024 frame canvas; left, right, bottom, top) turned into
// the orthographic bounds that draw the beams straight into the frame: the
// canvas range the frame shows. Beam y runs top to bottom, as the canvas.
// A rect of 0, 1024, 0, 1024 gives ortho(0, 1024, 1024, 0).
struct PicBeamView
{
	float left, right, bottom, top;   // ortho bounds in beam canvas units
	int   sx, sy, sw, sh;             // scissor on the frame (GL: y from the bottom): the rect
};

inline PicBeamView pic_beam_view(float rl, float rr, float rb, float rt, int fw, int fh)
{
	PicBeamView v{};
	const float w = (rr - rl != 0.0f) ? (rr - rl) : 1.0f;
	const float h = (rt - rb != 0.0f) ? (rt - rb) : 1.0f;
	// Frame fraction fx = (rl + u * w) / 1024 with u = x / 1024; fx 0..1 gives x.
	v.left = -rl * 1024.0f / w;
	v.right = (1024.0f - rl) * 1024.0f / w;
	// Frame fraction fy (from the bottom) = (rb + v * h) / 1024 with v = 1 - y / 1024.
	v.bottom = 1024.0f * (1.0f + rb / h);
	v.top = 1024.0f * (1.0f - (1024.0f - rb) / h);
	// Outside the rect the canvas ended: the old 1024 x 1024 texture clipped there.
	const float x0 = rl / 1024.0f * fw, x1 = rr / 1024.0f * fw;
	const float y0 = rb / 1024.0f * fh, y1 = rt / 1024.0f * fh;
	const int ix0 = (std::max)(0, (int)(x0 + 0.5f)), ix1 = (std::min)(fw, (int)(x1 + 0.5f));
	const int iy0 = (std::max)(0, (int)(y0 + 0.5f)), iy1 = (std::min)(fh, (int)(y1 + 0.5f));
	v.sx = ix0; v.sy = iy0;
	v.sw = (std::max)(0, ix1 - ix0);
	v.sh = (std::max)(0, iy1 - iy0);
	return v;
}

// The bloom reduce chain for a fw x fh frame: the sizes between the frame and
// bloom level 0, each half the one before, until one more step of at most 2:1
// reaches level 0. Returns the count (0 = the prefilter writes level 0
// directly, as with the 1024 x 768 frame).
inline int pic_bloom_reduce_sizes(int fw, int fh, int* w, int* h)
{
	int n = 0, lw = fw, lh = fh;
	while ((lw > 2 * PIC_BLOOM_W || lh > 2 * PIC_BLOOM_H) && n < PIC_BLOOM_MAX_REDUCE)
	{
		lw = (std::max)((lw + 1) / 2, 1);
		lh = (std::max)((lh + 1) / 2, 1);
		w[n] = lw; h[n] = lh;
		++n;
	}
	return n;
}
