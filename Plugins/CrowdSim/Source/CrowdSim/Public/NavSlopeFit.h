// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "NavBlockRegion.h"

/**
 * Geometry of the slope regions: grouping tilted navmesh polygons into slopes, and fitting a row of boxes to a slope.
 * Doesn't touch the navmesh or the world, so it can be tested on its own.
 *
 * The boxes are upright and turned around the vertical axis only, because that is all the navigation system's box
 * modifiers can be relied on to honour. A slope is cut into slices across its direction, and each slice gets its own
 * box with its own height range, so the boxes follow the slope instead of one tall box covering the floor around it.
 */
namespace NavSlopeFit
{
	/** A tilted navmesh polygon */
	struct FSteepPoly
	{
		TArray<FVector> Verts;
		FVector Normal{ FVector::UpVector };	// unit length, pointing up
		FVector Centre{ FVector::ZeroVector };
		float Area{};							// cm squared
		float AngleDegrees{};					// tilt of the polygon from flat
	};

	/** Fills outPoly from the polygon's corners. False for a polygon with fewer than 3 corners or no area. */
	bool MakePoly(const TArray<FVector>& verts, FSteepPoly& outPoly);

	/**
	 * Groups polygons that touch (share a corner, to the nearest cm) and tilt the same way: normals within
	 * normalToleranceDegrees of each other. outClusters holds indices into polys.
	 */
	void Cluster(const TArray<FSteepPoly>& polys, float normalToleranceDegrees, TArray<TArray<int32>>& outClusters);

	struct FFitSettings
	{
		/** Longest slice (cm) along the slope */
		float SliceLength{ 100.f };

		/** Slices get shorter on steep slopes so none rises more than this (cm), which keeps the boxes thin */
		float MaxSliceRise{ 50.f };

		/** Added to each box's half size (cm): along the slope (so slices overlap), across it, and vertically */
		FVector Padding{ 15.f, 15.f, 20.f };

		int32 MaxSlices{ 64 };
	};

	struct FFitResult
	{
		TArray<FNavBlockBox> Boxes;
		float AngleDegrees{};	// area-weighted average tilt
		float Area{};			// cm squared
	};

	/** Fits boxes to the cluster (indices into polys). False if there is nothing to fit. */
	bool FitBoxes(const TArray<FSteepPoly>& polys, const TArray<int32>& members, const FFitSettings& settings, FFitResult& out);
}
