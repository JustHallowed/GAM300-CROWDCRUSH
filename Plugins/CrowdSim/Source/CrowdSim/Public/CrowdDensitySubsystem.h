#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CrowdDensitySubsystem.generated.h"

struct FCrowdDensityField;

/**
 * Where the crowd is, as the path searches see it: the latest FCrowdDensityField, made by UCrowdDensityProcessor from where the
 * agents are and replaced every FCrowdRouteChoiceTuning::DensitySampleSeconds. A field is never changed once published, so a
 * search that holds one reads it without a lock while the next is made.
 */
UCLASS()
class CROWDSIM_API UCrowdDensitySubsystem : public UWorldSubsystem {
	GENERATED_BODY()

public:
	// The latest field if it's no older than MaxAgeSeconds (world time); otherwise, or before the first is made, null: no crowd
	// known (the processor stops with no agents, so an old field would describe a crowd that has gone)
	TSharedPtr<const FCrowdDensityField> GetField(double MaxAgeSeconds) const;

	// Makes Field the one the path searches use (UCrowdDensityProcessor, and the tests), from now
	void Publish(TSharedRef<const FCrowdDensityField> Field);

	// No crowd (nobody is counted now), from now: the processor looks again after its sample time
	void Clear();

	// When the last field was made or cleared (world seconds)
	double GetPublishedTime() const;

private:
	mutable FCriticalSection Lock;
	TSharedPtr<const FCrowdDensityField> Field;
	double PublishedTime{ -1.e9 };
};
