// Draws an L2DModel using OBS's own graphics (works with OBS's Direct3D 11 and OpenGL).
// All functions must be called inside the OBS graphics context.
#pragma once

#include <graphics/graphics.h>
#include <graphics/vec4.h>

#include <map>
#include <string>
#include <vector>

class L2DModel;

class L2DRenderer {
public:
	~L2DRenderer();

	bool Init(L2DModel &model, gs_effect_t *effect, std::string &error);
	void Release();

	// Renders the model into an internal texture of cx x cy pixels.
	// maskScale (0.25..1) = resolution of clipping masks relative to the output.
	void Render(L2DModel &model, uint32_t cx, uint32_t cy, float maskScale);
	gs_texture_t *Texture() const;

	// Size of the model's canvas (model units) -> aspect ratio for the source size.
	float CanvasAspect() const { return (right_ - left_) / (top_ - bottom_); }

private:
	struct Drawable {
		gs_vertbuffer_t *vb = nullptr;
		gs_indexbuffer_t *ib = nullptr;
		int vertexCount = 0;
		int indexCount = 0;
		int maskSet = -1;
	};
	void DrawMesh(L2DModel &model, int index, gs_technique_t *tech, gs_texture_t *mask, const struct vec4 *mul,
		      const struct vec4 *scr);
	void SetupProjection();

	gs_effect_t *effect_ = nullptr;
	gs_eparam_t *pImage_ = nullptr, *pMask_ = nullptr, *pMul_ = nullptr, *pScr_ = nullptr, *pRect_ = nullptr;
	std::vector<gs_texture_t *> textures_;
	std::vector<Drawable> drawables_;
	std::vector<std::vector<int>> maskSets_;
	std::vector<gs_texrender_t *> maskTargets_;
	gs_texrender_t *target_ = nullptr;
	std::vector<int> order_;
	std::vector<int> offscreenOfPart_; // part index -> offscreen index (-1 none)
	std::vector<float> partFactor_;
	struct vec4 rect_ = {};
	float left_ = -1, right_ = 1, top_ = 1, bottom_ = -1;
};
