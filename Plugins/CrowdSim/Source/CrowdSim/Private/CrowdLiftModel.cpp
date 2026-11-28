#include "CrowdLiftModel.h"

namespace {
	// The least a panel narrows to (cm) however far the door is open: the stack of door left in the frame, and the share of its width it gives up
	constexpr float StackedWidth{ 8.f };
	constexpr float MaxGiveUpShare{ 0.95f };
}

float CrowdLiftModel::DoorOpenFraction(CrowdLift::EPhase Phase, float PhaseSeconds, float OpenSeconds, float CloseSeconds) {
	switch (Phase) {
		case CrowdLift::EPhase::DoorsOpening:
			return OpenSeconds > 0.f ? FMath::Clamp(PhaseSeconds / OpenSeconds, 0.f, 1.f) : 1.f;
		case CrowdLift::EPhase::DoorsOpen:
			return 1.f;
		case CrowdLift::EPhase::DoorsClosing:
			return CloseSeconds > 0.f ? 1.f - FMath::Clamp(PhaseSeconds / CloseSeconds, 0.f, 1.f) : 0.f;
		default:
			return 0.f;
	}
}

CrowdLiftModel::FDoorPanel CrowdLiftModel::DoorPanel(float OpenFraction, float OpeningWidth, int32 Side) {
	const float Closed{ OpeningWidth * 0.5f };
	const float Width{ FMath::Max(FMath::Min(StackedWidth, Closed), Closed * (1.f - MaxGiveUpShare * FMath::Clamp(OpenFraction, 0.f, 1.f))) };
	FDoorPanel Panel;
	Panel.Width = Width;
	// Pinned to its edge of the opening, so shut the two meet in the middle and open each has slid into its side
	Panel.CentreY = float(Side >= 0 ? 1 : -1) * (OpeningWidth * 0.5f - Width * 0.5f);
	return Panel;
}
