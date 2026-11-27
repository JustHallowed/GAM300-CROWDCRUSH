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
			if (WalkTowards(Step.Location, Context.Slot, Distance, ReachCm)) Rider.Phase = ERiderPhase::Riding;
			break;
		case ERiderPhase::Riding:
			// In its place whatever the cabin does; the doors opening at its stop is its turn
			Step.Location = Context.Slot;
			if (Context.bDoorsOpenAtTo) Rider.Phase = ERiderPhase::Alighting;
			break;
		case ERiderPhase::Alighting:
			if (WalkTowards(Step.Location, Context.Exit, Distance, ReachCm)) Step.bRelease = true;
			break;
	}
	return Step;
}
