// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"

class ANavRefinementBlocker;

/** What decides whether a region blocks agents. */
enum class ENavBlockMode : uint8
{
	Auto,		// blocks while the slope it covers is steeper than the cap
	ForceBlock,	// always blocks, whatever its slope: e.g. a decoration that is gentle but not meant to be walked on
	ForceAllow	// never blocks, whatever its slope: e.g. a hand-built ramp steeper than the cap that the user decides to allow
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

	/**
	 * At least half of its boxes are in allow zones (UNavRefinementSubsystem::AddAllowZone): something built to be walked
	 * whatever its angle, e.g. an escalator, so in Auto it never blocks. Worked out again whenever the blockers are
	 * refreshed; an Auto region that leaves its allow zones is forgotten then (see UNavRefinementSubsystem::RemoveAllowZone).
	 */
	bool bInAllowZone{ false };

	/** One per box while the region blocks, empty otherwise */
	TArray<TWeakObjectPtr<ANavRefinementBlocker>> Blockers;

	/** Whether the region should block, given the slope cap (degrees) */
	bool ShouldBlock(float capDegrees) const
	{
		switch (Mode) {
		case ENavBlockMode::ForceBlock: return true;
		case ENavBlockMode::ForceAllow: return false;
		default: return !bInAllowZone && AngleDegrees > capDegrees;
		}
	}

	/**
	 * True if at least half of its boxes have their centre in one of the zones (on a zone's face counts as in). A slope
	 * that belongs to an allowed one can run on past its zone (an escalator's landing meeting its ramp: 2-4 m onto the floor
	 * on PunggolCoast), and a region blocks whole or not at all. One that only touches a zone is still a slope of its own.
	 */
	bool IsAtLeastHalfInZones(const TArray<FNavBlockBox>& zones) const
	{
		int32 boxesInZones{};
		for (const FNavBlockBox& box : Boxes) {
			const FVector centre{ box.Transform.GetLocation() };
			boxesInZones += zones.ContainsByPredicate([&centre](const FNavBlockBox& zone) { return zone.Contains(centre); });
		}
		return boxesInZones > 0 && boxesInZones * 2 >= Boxes.Num();
	}

	/** Where its middle box is, to show or report where the region is. False for a region without boxes. */
	bool GetMiddleLocation(FVector& outLocation) const
	{
		if (Boxes.IsEmpty()) return false;
		outLocation = Boxes[Boxes.Num() / 2].Transform.GetLocation();
		return true;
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
