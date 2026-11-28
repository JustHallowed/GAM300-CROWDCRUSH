#include "CrowdDensitySubsystem.h"
#include "CrowdDensityField.h"
#include "Engine/World.h"

TSharedPtr<const FCrowdDensityField> UCrowdDensitySubsystem::GetField(double MaxAgeSeconds) const {
	FScopeLock ScopeLock(&Lock);
	return FMath::Abs(GetWorld()->GetTimeSeconds() - PublishedTime) <= MaxAgeSeconds ? Field : nullptr;
}

void UCrowdDensitySubsystem::Publish(TSharedRef<const FCrowdDensityField> NewField) {
	FScopeLock ScopeLock(&Lock);
	Field = NewField;
	PublishedTime = GetWorld()->GetTimeSeconds();
}

void UCrowdDensitySubsystem::Clear() {
	FScopeLock ScopeLock(&Lock);
	Field.Reset();
	PublishedTime = GetWorld()->GetTimeSeconds();
}

double UCrowdDensitySubsystem::GetPublishedTime() const {
	FScopeLock ScopeLock(&Lock);
	return PublishedTime;
}
