#include "ImGuiTextureLifetime.h"

#include "Containers/Ticker.h"
#include "Engine/Texture.h"

void ImGuiTextureLifetime::ReleaseAfterDrawn(UTexture* Texture) {
	if (!Texture) {
		return;
	}

	Texture->AddToRoot();
	const uint64 ReleaseFrame = GFrameCounter + 3;
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Texture, ReleaseFrame](float) {
		if (GFrameCounter < ReleaseFrame) {
			return true;
		}
		Texture->RemoveFromRoot();
		return false;
	}));
}
