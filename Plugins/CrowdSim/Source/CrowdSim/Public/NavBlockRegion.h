// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"

class ANavRefinementBlocker;

/** What decides whether a region blocks agents. */
enum class ENavBlockMode : uint8
{
	Auto,		// blocks while the slope it covers is steeper than the cap
	ForceBlock,	// always blocks, whatever its slope: e.g. a decoration that is gentle but not meant to be walked on
	ForceAllow	// never blocks, whatever its slope: e.g. an escalator that is steeper than the cap
};

/** One box of a region: upright, turned around the vertical axis only. Its centre and turn are in Transform. */
struct FNavBlockBox
{
	FTransform Transform;
	FVector HalfExtent{ FVector::ZeroVector };

	/** True if the world position is inside the box, grown by skin (cm) on every side. */
	bool Contains(const FVector& worldPosition, float skin = 0.f) const
	{
		const FVector local{ Transform.InverseTransformPosition(worldPosition) };
		return FMath::Abs(local.X) <= HalfExtent.X + skin
			&& FMath::Abs(local.Y) <= HalfExtent.Y + skin
			&& FMath::Abs(local.Z) <= HalfExtent.Z + skin;
	}
};

/**
 * A slope found on the navmesh, with the row of boxes that follows it. The region is what the user sees and decides
 * about: it stays in the list whether or not it is blocking, so its slope can be allowed again later (Mode), and so the
 * scan doesn't find the same slope twice. While it blocks, each box has an ANavRefinementBlocker in Blockers.
 */
struct FNavBlockRegion
{
	int32 Id{ INDEX_NONE };
	ENavBlockMode Mode{ ENavBlockMode::Auto };

	/** Average tilt (degrees from flat) of the surface the region covers */
	float AngleDegrees{};

	float AreaSquareMetres{};

	TArray<FNavBlockBox> Boxes;

	/** One per box while the region blocks, empty otherwise */
	TArray<TWeakObjectPtr<ANavRefinementBlocker>> Blockers;

	/** Whether the region should block, given the slope cap (degrees) */
	bool ShouldBlock(float capDegrees) const
	{
		switch (Mode) {
		case ENavBlockMode::ForceBlock: return true;
		case ENavBlockMode::ForceAllow: return false;
		default: return AngleDegrees > capDegrees;
		}
	}

	/** True if the world position is inside any of its boxes, grown by skin (cm). */
	bool Contains(const FVector& worldPosition, float skin = 0.f) const
	{
		for (const FNavBlockBox& box : Boxes) {
			if (box.Contains(worldPosition, skin)) return true;
		}
		return false;
	}
};
