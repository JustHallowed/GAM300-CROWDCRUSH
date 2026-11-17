#include "CrowdReplayTypes.h"

namespace {
	int16 ToSteps(double Centimetres) {
		return int16(FMath::Clamp(FMath::RoundToInt64(Centimetres / FReplayPose::Unit), int64(MIN_int16), int64(MAX_int16)));
	}
}

FReplayPose FReplayPose::Encode(const FVector& Location, double YawDegrees, const FVector& Origin) {
	const FVector Offset = Location - Origin;
	FReplayPose Pose;
	Pose.X = ToSteps(Offset.X);
	Pose.Y = ToSteps(Offset.Y);
	Pose.Z = ToSteps(Offset.Z);
	Pose.Yaw = uint16(FMath::RoundToInt64(FRotator::ClampAxis(YawDegrees) / 360.0 * 65536.0) & 0xFFFF);
	return Pose;
}

FVector FReplayPose::GetLocation(const FVector& Origin) const {
	return Origin + FVector(X, Y, Z) * Unit;
}

double FReplayPose::GetYaw() const {
	return Yaw / 65536.0 * 360.0;
}

void FReplayPose::Lerp(const FReplayPose& A, const FReplayPose& B, double Alpha, const FVector& Origin, FVector& OutLocation, double& OutYaw) {
	OutLocation = FMath::Lerp(A.GetLocation(Origin), B.GetLocation(Origin), Alpha);
	const double YawA = A.GetYaw();
	OutYaw = FRotator::ClampAxis(YawA + FRotator::NormalizeAxis(B.GetYaw() - YawA) * Alpha);
}

int32 ReplayArchive::SerializeVersion(FArchive& Ar, int32 CurrentVersion) {
	int32 Version = CurrentVersion;
	Ar << Version;
	if (Ar.IsLoading() && (Version > CurrentVersion || Version < 1)) {
		Ar.SetError();
	}
	return Version;
}

FReplayStepList FReplayStepList::FromEntries(TConstArrayView<FControllerEntry> Entries) {
	FReplayStepList List;
	List.Steps.Reserve(Entries.Num());
	for (const FControllerEntry& Entry : Entries) {
		List.Steps.Add(FControllerEntryPaths::FromEntry(Entry));
	}
	return List;
}

bool FReplayStepList::ToEntries(TArray<FControllerEntry>& OutEntries) const {
	OutEntries.Reset(Steps.Num());
	bool bAllFound = true;
	for (const FControllerEntryPaths& Step : Steps) {
		FControllerEntry Entry;
		if (Step.ToEntry(Entry)) {
			OutEntries.Add(MoveTemp(Entry));
		} else {
			bAllFound = false;
		}
	}
	return bAllFound;
}

void ReplayArchive::SerializeSteps(FArchive& Ar, TArray<FControllerEntryPaths>& Steps) {
	constexpr int64 StepBytes = 4 * sizeof(int32);	// Four strings, each at least its length
	SerializeArray(Ar, Steps, StepBytes, [](FArchive& InAr, FControllerEntryPaths& Step) {
		InAr << Step.StepType << Step.TargetClass << Step.Mode << Step.Name;
	});
}

FArchive& operator<<(FArchive& Ar, FReplayStepList& List) {
	ReplayArchive::SerializeSteps(Ar, List.Steps);
	return Ar;
}
