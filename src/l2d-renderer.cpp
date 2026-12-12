#include "l2d-renderer.hpp"
#include "l2d-model.hpp"
#include "plugin-support.h"

#include <CubismFramework.hpp>
#include <Model/CubismModel.hpp>

#include <obs-module.h>
#include <util/bmem.h>

#include <algorithm>
#include <cstring>

using namespace Live2D::Cubism::Framework;
namespace Core = Live2D::Cubism::Core;

// Builds all the smaller versions of a texture on the CPU (simple 2x2 average on premultiplied
// pixels) so it stays clean when drawn small, identically on Direct3D and OpenGL.
static gs_texture_t *create_mipmapped_texture(const uint8_t *data, uint32_t w, uint32_t h, enum gs_color_format fmt)
{
	bool pow2 = w && h && (w & (w - 1)) == 0 && (h & (h - 1)) == 0;
	if (!pow2 || (fmt != GS_RGBA && fmt != GS_BGRA)) {
		const uint8_t *one[1] = {data};
		return gs_texture_create(w, h, fmt, 1, one, 0);
	}
	std::vector<std::vector<uint8_t>> levels;
	std::vector<const uint8_t *> ptrs;
	ptrs.push_back(data);
	const uint8_t *prev = data;
	uint32_t pw = w, ph = h;
	while (pw > 1 || ph > 1) {
		uint32_t nw = std::max(1u, pw / 2), nh = std::max(1u, ph / 2);
		std::vector<uint8_t> lv((size_t)nw * nh * 4);
		for (uint32_t y = 0; y < nh; y++) {
			uint32_t y0 = std::min(ph - 1, y * 2), y1 = std::min(ph - 1, y * 2 + 1);
			for (uint32_t x = 0; x < nw; x++) {
				uint32_t x0 = std::min(pw - 1, x * 2), x1 = std::min(pw - 1, x * 2 + 1);
				for (int c = 0; c < 4; c++) {
					unsigned sum = prev[((size_t)y0 * pw + x0) * 4 + c] + prev[((size_t)y0 * pw + x1) * 4 + c] +
						       prev[((size_t)y1 * pw + x0) * 4 + c] + prev[((size_t)y1 * pw + x1) * 4 + c];
					lv[((size_t)y * nw + x) * 4 + c] = (uint8_t)((sum + 2) / 4);
				}
			}
		}
		levels.push_back(std::move(lv));
		pw = nw;
		ph = nh;
		prev = levels.back().data();
	}
	for (auto &l : levels)
		ptrs.push_back(l.data());
	return gs_texture_create(w, h, fmt, (uint32_t)ptrs.size(), ptrs.data(), 0);
}

L2DRenderer::~L2DRenderer()
{
	Release();
}

void L2DRenderer::Release()
{
	for (auto *t : textures_)
		gs_texture_destroy(t);
	textures_.clear();
	for (auto &d : drawables_) {
		gs_vertexbuffer_destroy(d.vb);
		gs_indexbuffer_destroy(d.ib);
	}
	drawables_.clear();
	for (auto *m : maskTargets_)
		gs_texrender_destroy(m);
	maskTargets_.clear();
	maskSets_.clear();
	gs_texrender_destroy(target_);
	target_ = nullptr;
	effect_ = nullptr;
}

bool L2DRenderer::Init(L2DModel &model, gs_effect_t *effect, std::string &error)
{
	Release();
	CubismModel *m = model.Model();
	if (!m || !effect) {
		error = "Nothing to draw.";
		return false;
	}
	effect_ = effect;
	pImage_ = gs_effect_get_param_by_name(effect, "image");
	pMask_ = gs_effect_get_param_by_name(effect, "mask_tex");
	pMul_ = gs_effect_get_param_by_name(effect, "mul_color");
	pScr_ = gs_effect_get_param_by_name(effect, "scr_color");
	pRect_ = gs_effect_get_param_by_name(effect, "mask_rect");

	// Canvas in model units (y up)
	Core::csmVector2 size, origin;
	float ppu = 1;
	Core::csmReadCanvasInfo(m->GetModel(), &size, &origin, &ppu);
	if (ppu <= 0)
		ppu = 1;
	left_ = -origin.X / ppu;
	right_ = (size.X - origin.X) / ppu;
	top_ = origin.Y / ppu;
	bottom_ = (origin.Y - size.Y) / ppu;

	// Textures: premultiplied alpha + mipmaps so big 4096/8192 textures still look clean when small.
	for (const std::string &path : model.TexturePaths()) {
		enum gs_color_format fmt = GS_RGBA;
		uint32_t w = 0, h = 0;
		uint8_t *data = path.empty() ? nullptr
					     : gs_create_texture_file_data2(path.c_str(), GS_IMAGE_ALPHA_PREMULTIPLY,
									   &fmt, &w, &h);
		gs_texture_t *tex = nullptr;
		if (data) {
			obs_log(LOG_DEBUG, "texture %s: %ux%u format %d", path.c_str(), w, h, (int)fmt);
			tex = create_mipmapped_texture(data, w, h, fmt);
			bfree(data);
		}
		if (!tex) {
			error = "Couldn't load texture: " + path;
			Release();
			return false;
		}
		textures_.push_back(tex);
	}

	// One vertex buffer per art mesh
	const int count = m->GetDrawableCount();
	drawables_.resize((size_t)count);
	std::map<std::vector<int>, int> setIndex;
	const int *maskCounts = m->GetDrawableMaskCounts();
	const int **masks = m->GetDrawableMasks();
	for (int i = 0; i < count; i++) {
		Drawable &d = drawables_[(size_t)i];
		d.vertexCount = m->GetDrawableVertexCount(i);
		d.indexCount = m->GetDrawableVertexIndexCount(i);
		if (d.vertexCount <= 0 || d.indexCount <= 0)
			continue;

		struct gs_vb_data *vbd = gs_vbdata_create();
		vbd->num = (size_t)d.vertexCount;
		vbd->points = (struct vec3 *)bzalloc(sizeof(struct vec3) * vbd->num);
		vbd->num_tex = 1;
		vbd->tvarray = (struct gs_tvertarray *)bzalloc(sizeof(struct gs_tvertarray));
		vbd->tvarray[0].width = 2;
		vbd->tvarray[0].array = bzalloc(sizeof(float) * 2 * vbd->num);
		const Core::csmVector2 *uvs = m->GetDrawableVertexUvs(i);
		memcpy(vbd->tvarray[0].array, uvs, sizeof(float) * 2 * vbd->num);
		d.vb = gs_vertexbuffer_create(vbd, GS_DYNAMIC);

		uint16_t *idx = (uint16_t *)bmalloc(sizeof(uint16_t) * (size_t)d.indexCount);
		memcpy(idx, m->GetDrawableVertexIndices(i), sizeof(uint16_t) * (size_t)d.indexCount);
		d.ib = gs_indexbuffer_create(GS_UNSIGNED_SHORT, idx, (size_t)d.indexCount, 0);

		if (maskCounts[i] > 0) {
			std::vector<int> key(masks[i], masks[i] + maskCounts[i]);
			std::sort(key.begin(), key.end());
			auto it = setIndex.find(key);
			if (it == setIndex.end()) {
				it = setIndex.emplace(key, (int)maskSets_.size()).first;
				maskSets_.push_back(key);
			}
			d.maskSet = it->second;
		}
	}
	for (size_t i = 0; i < maskSets_.size(); i++)
		maskTargets_.push_back(gs_texrender_create(GS_RGBA, GS_ZS_NONE));

	// Offscreen groups (Cubism 5.3 models): remember which parts own one so their opacity
	// still hides/shows the meshes inside (we draw those meshes directly).
	offscreenOfPart_.assign((size_t)m->GetPartCount(), -1);
	const int offCount = m->GetOffscreenCount();
	const int *owners = offCount > 0 ? m->GetOffscreenOwnerIndices() : nullptr;
	for (int o = 0; o < offCount; o++)
		if (owners && owners[o] >= 0 && owners[o] < (int)offscreenOfPart_.size())
			offscreenOfPart_[(size_t)owners[o]] = o;
	partFactor_.assign(offscreenOfPart_.size(), 1.0f);

	target_ = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	return true;
}

gs_texture_t *L2DRenderer::Texture() const
{
	return target_ ? gs_texrender_get_texture(target_) : nullptr;
}

void L2DRenderer::SetupProjection()
{
	gs_ortho(left_, right_, top_, bottom_, -100.0f, 100.0f);
}

static void set_blend_for(int colorType)
{
	switch (colorType) {
	case Core::csmColorBlendType_AddCompatible:
	case Core::csmColorBlendType_Add:
	case Core::csmColorBlendType_AddGlow:
		gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_ONE, GS_BLEND_ZERO, GS_BLEND_ONE);
		break;
	case Core::csmColorBlendType_MultiplyCompatible:
	case Core::csmColorBlendType_Multiply:
		gs_blend_function_separate(GS_BLEND_DSTCOLOR, GS_BLEND_INVSRCALPHA, GS_BLEND_ZERO, GS_BLEND_ONE);
		break;
	case Core::csmColorBlendType_Screen:
		gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_INVSRCCOLOR, GS_BLEND_ZERO, GS_BLEND_ONE);
		break;
	default:
		gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		break;
	}
}

void L2DRenderer::DrawMesh(L2DModel &model, int i, gs_technique_t *tech, gs_texture_t *mask, const struct vec4 *mul,
			   const struct vec4 *scr)
{
	CubismModel *m = model.Model();
	Drawable &d = drawables_[(size_t)i];
	if (!d.vb)
		return;
	int texIndex = m->GetDrawableTextureIndex(i);
	if (texIndex < 0 || texIndex >= (int)textures_.size())
		return;

	// Upload the new vertex positions
	struct gs_vb_data *vbd = gs_vertexbuffer_get_data(d.vb);
	const Core::csmVector2 *pos = m->GetDrawableVertexPositions(i);
	for (int v = 0; v < d.vertexCount; v++) {
		vbd->points[v].x = pos[v].X;
		vbd->points[v].y = pos[v].Y;
		vbd->points[v].z = 0.0f;
	}
	gs_vertexbuffer_flush(d.vb);

	// OBS forgets effect values after every draw, so set them all each time.
	gs_effect_set_texture(pImage_, textures_[(size_t)texIndex]);
	if (mask)
		gs_effect_set_texture(pMask_, mask);
	gs_effect_set_vec4(pRect_, &rect_);
	gs_effect_set_vec4(pMul_, mul);
	gs_effect_set_vec4(pScr_, scr);

	gs_load_vertexbuffer(d.vb);
	gs_load_indexbuffer(d.ib);
	size_t passes = gs_technique_begin(tech);
	for (size_t p = 0; p < passes; p++) {
		if (gs_technique_begin_pass(tech, p)) {
			gs_draw(GS_TRIS, 0, (uint32_t)d.indexCount);
			gs_technique_end_pass(tech);
		}
	}
	gs_technique_end(tech);
}

void L2DRenderer::Render(L2DModel &model, uint32_t cx, uint32_t cy, float maskScale)
{
	CubismModel *m = model.Model();
	if (!m || !target_ || !cx || !cy)
		return;

	const int count = m->GetDrawableCount();
	vec4_set(&rect_, left_, top_, 1.0f / (right_ - left_), 1.0f / (top_ - bottom_));

	gs_blend_state_push();
	gs_enable_blending(true);
	gs_set_cull_mode(GS_NEITHER);
	gs_enable_depth_test(false);

	// --- 1) clipping masks ---
	uint32_t mcx = std::max<uint32_t>(64, (uint32_t)(cx * maskScale));
	uint32_t mcy = std::max<uint32_t>(64, (uint32_t)(cy * maskScale));
	std::vector<bool> setUsed(maskSets_.size(), false);
	for (int i = 0; i < count; i++)
		if (drawables_[(size_t)i].maskSet >= 0 && m->GetDrawableDynamicFlagIsVisible(i) &&
		    m->GetDrawableOpacity(i) > 0.001f)
			setUsed[(size_t)drawables_[(size_t)i].maskSet] = true;

	gs_technique_t *maskTech = gs_effect_get_technique(effect_, "Mask");
	struct vec4 white, black;
	vec4_set(&white, 1, 1, 1, 1);
	vec4_set(&black, 0, 0, 0, 1);
	for (size_t s = 0; s < maskSets_.size(); s++) {
		if (!setUsed[s])
			continue;
		gs_texrender_t *tr = maskTargets_[s];
		gs_texrender_reset(tr);
		if (gs_texrender_begin(tr, mcx, mcy)) {
			struct vec4 clear;
			vec4_zero(&clear);
			gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
			SetupProjection();
			gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
			for (int mi : maskSets_[s])
				if (mi >= 0 && mi < count)
					DrawMesh(model, mi, maskTech, nullptr, &white, &black);
			gs_texrender_end(tr);
		}
	}

	// --- 2) the model itself, in Live2D's draw order ---
	const int *renderOrders = m->GetRenderOrders();
	order_.resize((size_t)count);
	for (int i = 0; i < count; i++)
		order_[(size_t)i] = i;
	std::stable_sort(order_.begin(), order_.end(),
			 [&](int a, int b) { return renderOrders[a] < renderOrders[b]; });

	// Opacity of offscreen-group parts that contain each mesh
	const int partCount = (int)offscreenOfPart_.size();
	bool anyOffscreen = m->GetOffscreenCount() > 0;
	if (anyOffscreen) {
		for (int p = 0; p < partCount; p++) {
			float f = 1.0f;
			for (int q = p, guard = 0; q >= 0 && guard < 64; q = m->GetPartParentPartIndex((csmUint32)q), guard++)
				if (offscreenOfPart_[(size_t)q] >= 0)
					f *= m->GetOffscreenOpacity(offscreenOfPart_[(size_t)q]);
			partFactor_[(size_t)p] = f;
		}
	}

	const int *blendModes = Core::csmGetDrawableBlendModes(m->GetModel());
	gs_technique_t *tNormal = gs_effect_get_technique(effect_, "Draw");
	gs_technique_t *tMasked = gs_effect_get_technique(effect_, "DrawMasked");
	gs_technique_t *tMaskedInv = gs_effect_get_technique(effect_, "DrawMaskedInv");

	gs_texrender_reset(target_);
	if (gs_texrender_begin(target_, cx, cy)) {
		struct vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		SetupProjection();

		for (int i : order_) {
			if (!m->GetDrawableDynamicFlagIsVisible(i))
				continue;
			float opacity = m->GetDrawableOpacity(i);
			if (anyOffscreen) {
				int part = m->GetDrawableParentPartIndex((csmUint32)i);
				if (part >= 0 && part < partCount)
					opacity *= partFactor_[(size_t)part];
			}
			const VtsMeshColor *vc = model.DrawableColor(i);
			if (vc)
				opacity *= vc->mul[3];
			if (opacity <= 0.001f)
				continue;

			Core::csmVector4 mc = m->GetDrawableMultiplyColor(i);
			Core::csmVector4 sc = m->GetDrawableScreenColor(i);
			struct vec4 mul, scr;
			vec4_set(&mul, mc.X, mc.Y, mc.Z, opacity);
			vec4_set(&scr, sc.X, sc.Y, sc.Z, 1.0f);
			if (vc) {
				mul.x *= vc->mul[0];
				mul.y *= vc->mul[1];
				mul.z *= vc->mul[2];
				// combine two screen colours: 1 - (1-a)(1-b)
				scr.x = 1.0f - (1.0f - scr.x) * (1.0f - vc->scr[0]);
				scr.y = 1.0f - (1.0f - scr.y) * (1.0f - vc->scr[1]);
				scr.z = 1.0f - (1.0f - scr.z) * (1.0f - vc->scr[2]);
			}

			set_blend_for(blendModes ? (blendModes[i] & 0xFF) : 0);

			const Drawable &d = drawables_[(size_t)i];
			gs_texture_t *mask = nullptr;
			gs_technique_t *tech = tNormal;
			if (d.maskSet >= 0) {
				mask = gs_texrender_get_texture(maskTargets_[(size_t)d.maskSet]);
				tech = m->GetDrawableInvertedMask(i) ? tMaskedInv : tMasked;
				if (!mask)
					continue;
			}
			DrawMesh(model, i, tech, mask, &mul, &scr);
		}
		gs_texrender_end(target_);
	}

	gs_blend_state_pop();
}
