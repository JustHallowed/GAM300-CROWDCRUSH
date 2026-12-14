#include "CrowdStuckCause.h"

#include "CrowdPassing.h"

ECrowdStuckBlocker CrowdStuckCause::ClassifyBlocker(const FVector& Forward, TConstArrayView<FCrowdStuckNeighbour> Neighbours, float Reach, float HalfWidth,
	const FCrowdPassingTuning& Tuning) {
	if (Forward.IsNearlyZero()) return ECrowdStuckBlocker::Nothing;
	const FVector Left{ CrowdPassing::LeftOf(Forward) };
	const FCrowdStuckNeighbour* Blocker{};
	float BestAsk{};
	for (const FCrowdStuckNeighbour& Neighbour : Neighbours) {
		const float Ask{ CrowdPassing::Ask(float(FVector::DotProduct(Neighbour.Offset, Forward)), float(FVector::DotProduct(Neighbour.Offset, Left)), Reach, HalfWidth) };
		if (Ask > BestAsk) {
			BestAsk = Ask;
			Blocker = &Neighbour;
		}
	}
	if (!Blocker) return ECrowdStuckBlocker::Nothing;

	const float Speed{ float(Blocker->IntendedVelocity.Size2D()) };
	if (Speed < FMath::Max(Tuning.MinSpeedCmPerSecond, 1.f)) return ECrowdStuckBlocker::Standing;
	const FVector Heading{ Blocker->IntendedVelocity.X / Speed, Blocker->IntendedVelocity.Y / Speed, 0. };
	if (CrowdPassing::IsOncoming(Forward, Heading, Tuning.MinOpposition)) return ECrowdStuckBlocker::Oncoming;
	if (FVector::DotProduct(Forward, Heading) >= Tuning.MinOpposition) return ECrowdStuckBlocker::SameWay;
	return ECrowdStuckBlocker::Crossing;
}

ECrowdStuckPlace CrowdStuckCause::ClassifyPlace(float ClearCm, float NearCm) {
	if (ClearCm < 0.f) return ECrowdStuckPlace::InKeepClear;
	return ClearCm <= NearCm ? ECrowdStuckPlace::NearKeepClear : ECrowdStuckPlace::OpenFloor;
}

const TCHAR* CrowdStuckCause::NameOf(ECrowdStuckBlocker Blocker) {
	switch (Blocker) {
		case ECrowdStuckBlocker::Oncoming: return TEXT("oncoming");
		case ECrowdStuckBlocker::SameWay: return TEXT("same_way");
		case ECrowdStuckBlocker::Crossing: return TEXT("crossing");
		case ECrowdStuckBlocker::Standing: return TEXT("standing");
		case ECrowdStuckBlocker::Nothing: return TEXT("nothing");
		default: return TEXT("?");
	}
}

const TCHAR* CrowdStuckCause::NameOf(ECrowdStuckPlace Place) {
	switch (Place) {
		case ECrowdStuckPlace::InKeepClear: return TEXT("in_keep_clear");
		case ECrowdStuckPlace::NearKeepClear: return TEXT("near_keep_clear");
		case ECrowdStuckPlace::OpenFloor: return TEXT("open_floor");
		default: return TEXT("?");
	}
}
