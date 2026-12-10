#include "CrowdLiftRiding.h"

namespace {
	// Moves Location towards To along the floor by at most Distance; true (and exactly at To) once it is within Reach of To. The height is To's at
	// once: the cabin's floor and the lobby's are level while the doors are open
	bool WalkTowards(FVector& Location, const FVector& To, double Distance, double Reach) {
		const FVector2D Delta{ To.X - Location.X, To.Y - Location.Y };
		const double Remaining{ Delta.Size() };
		if (Remaining - Distance <= Reach) {
			Location = To;
			return true;
		}
		Location.X += Delta.X / Remaining * Distance;
		Location.Y += Delta.Y / Remaining * Distance;
		Location.Z = To.Z;
		return false;
	}
}

void CrowdLift::MakeWaitingSpots(const FVector& Lobby, const FVector& Inward, double HalfDoorCm, double LaneLengthCm, double LaneMarginCm, double SpacingCm,
	double ReachCm, int32 MaxSpots, TFunctionRef<bool(const FVector&)> IsFloor, TArray<FVector>& OutSpots) {
	OutSpots.Reset();
	const double Step{ FMath::Max(SpacingCm, 20.) };
	const FVector Outward{ -Inward.GetSafeNormal2D() };
	const FVector Left{ Outward.Y * -1., Outward.X, 0. };
	struct FSpot { FVector Point; double Score; };
	TArray<FSpot> Candidates;
	const int32 Cells{ FMath::CeilToInt(float(ReachCm / Step)) };
	for (int32 Along{ 0 }; Along <= Cells; ++Along) {
		for (int32 Across{ -Cells }; Across <= Cells; ++Across) {
			const double U{ double(Along) * Step }, V{ double(Across) * Step };
			const double Distance{ FMath::Sqrt(U * U + V * V) };
			if (Distance > ReachCm) continue;
			// The lane out of the door is kept clear
			if (U < LaneLengthCm && FMath::Abs(V) < HalfDoorCm + LaneMarginCm) continue;
			// Nearer the door first; at the same distance the two sides alternate
			Candidates.Add({ Lobby + Outward * U + Left * V, Distance + (Across > 0 ? 0.01 : 0.) });
		}
	}
	Candidates.Sort([](const FSpot& A, const FSpot& B) { return A.Score < B.Score; });
	for (const FSpot& Candidate : Candidates) {
		if (OutSpots.Num() >= MaxSpots) break;
		if (IsFloor(Candidate.Point)) OutSpots.Add(Candidate.Point);
	}
}

CrowdLift::ELegStep CrowdLift::DecideLegStep(const FLegFacts& Facts) {
	if (Facts.bIsRider) return ELegStep::Riding;
	if (!Facts.bHasRide) return ELegStep::NotOnALift;
	if (Facts.bAdmitted) return ELegStep::Board;
	return Facts.bQueued ? ELegStep::Queued : ELegStep::Ask;
}

FVector2D CrowdLift::SlotOffset(int32 Slot, int32 Capacity, const FVector2D& CabinSizeCm, float MarginCm) {
	const int32 Places{ FMath::Max(Capacity, 1) };
	const double Depth{ FMath::Max(double(CabinSizeCm.X) - 2. * double(MarginCm), 0.) };
	const double Width{ FMath::Max(double(CabinSizeCm.Y) - 2. * double(MarginCm), 0.) };
	// As many columns across the width as keeps the places square on the floor, rows behind each other
	const int32 Columns{ FMath::Clamp(FMath::CeilToInt(float(FMath::Sqrt(double(Places) * Width / FMath::Max(Depth, 1.)))), 1, Places) };
	const int32 Rows{ FMath::DivideAndRoundUp(Places, Columns) };
	const int32 Wrapped{ ((Slot % Places) + Places) % Places };
	const int32 Column{ Wrapped % Columns };
	const int32 Row{ Wrapped / Columns };
	// Row 0 at the back (negative x), column 0 at the right
	const double X{ -0.5 * Depth + (double(Row) + 0.5) / double(Rows) * Depth };
	const double Y{ -0.5 * Width + (double(Column) + 0.5) / double(Columns) * Width };
	return FVector2D(X, Y);
}

int32 CrowdLift::ChooseSlot(const TSet<int32>& Taken, int32 Capacity, const FVector2D& CabinSizeCm, float MarginCm, bool bFromRear) {
	// x runs towards the front: the front door's entrants want the smallest x (the back), the rear door's the largest
	int32 Best{ INDEX_NONE };
	double BestDepth{ -DBL_MAX };
	for (int32 Slot{ 0 }; Slot < FMath::Max(Capacity, 1); ++Slot) {
		if (Taken.Contains(Slot)) continue;
		const double X{ SlotOffset(Slot, Capacity, CabinSizeCm, MarginCm).X };
		const double Depth{ bFromRear ? X : -X };
		if (Depth > BestDepth + 1.) {
			Best = Slot;
			BestDepth = Depth;
		}
	}
	return Best;
}

CrowdLift::FRiderStep CrowdLift::StepRider(FRider& Rider, const FVector& Location, const FRiderContext& Context, float DeltaSeconds, float ReachCm) {
	FRiderStep Step;
	Step.Location = Location;
	const double Distance{ double(Rider.Speed) * double(DeltaSeconds) };
	switch (Rider.Phase) {
		case ERiderPhase::Boarding:
			// The cabin left (or never was here): back where it came from
			if (!Context.bDoorsOpenAtFrom) {
				Step.Location = Context.Entry;
				Step.bRelease = true;
				break;
			}
			// In through the doorway: always by the lobby in front of the door first (a straight line from a spot beside the door to its place would cross the
			// cabin's side), then to its place
			if (!Rider.bAtDoor) {
				Rider.bAtDoor = WalkTowards(Step.Location, Context.Entry, Distance, ReachCm * 2.f);
				if (!Rider.bAtDoor) break;
			}
			if (WalkTowards(Step.Location, Context.Slot, Distance, ReachCm)) Rider.Phase = ERiderPhase::Riding;
			break;
		case ERiderPhase::Riding:
			// In its place whatever the cabin does; the doors opening at its stop is its turn
			Step.Location = Context.Slot;
			if (Context.bDoorsOpenAtTo && Context.bMayLeave) Rider.Phase = ERiderPhase::Alighting;
			break;
		case ERiderPhase::Alighting:
			if (WalkTowards(Step.Location, Context.Exit, Distance, ReachCm)) Step.bRelease = true;
			break;
	}
	return Step;
}

const TCHAR* CrowdLift::GetLegStepName(CrowdLift::ELegStep Step) {
	switch (Step) {
		case CrowdLift::ELegStep::NotOnALift: return TEXT("not_on_a_lift");
		case CrowdLift::ELegStep::Riding: return TEXT("riding");
		case CrowdLift::ELegStep::Board: return TEXT("boarding");
		case CrowdLift::ELegStep::Queued: return TEXT("queued");
		case CrowdLift::ELegStep::Ask: return TEXT("asking");
	}
	return TEXT("unknown");
}
