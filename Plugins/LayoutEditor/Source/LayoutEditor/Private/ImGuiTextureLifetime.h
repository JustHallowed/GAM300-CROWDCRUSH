#pragma once
#include "CoreMinimal.h"

class UTexture;

/** Keeping textures the ImGui panels draw alive long enough, only used inside this module */
namespace ImGuiTextureLifetime {
	/**
	 * Lets go of a texture a few frames from now instead of straight away. ImGui only keeps a raw pointer to it in the
	 * frame it has just built, which Slate draws later; if a garbage collection ran in between (e.g. when Play stops)
	 * it would draw a destroyed texture. Rooted rather than strongly referenced, so a release still pending when the
	 * application exits is harmless. Call it when dropping the last reference to a texture that may have been drawn.
	 */
	void ReleaseAfterDrawn(UTexture* Texture);
}
