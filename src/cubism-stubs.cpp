// We draw Live2D models with OBS's own graphics system (see l2d-renderer.cpp), so none of
// Live2D's GPU renderers are compiled in. The Framework still references these two
// functions, so we give it empty versions.

#include <Rendering/CubismRenderer.hpp>

namespace Live2D { namespace Cubism { namespace Framework { namespace Rendering {

CubismRenderer *CubismRenderer::Create(csmUint32, csmUint32)
{
	return nullptr;
}

void CubismRenderer::StaticRelease() {}

}}}}
