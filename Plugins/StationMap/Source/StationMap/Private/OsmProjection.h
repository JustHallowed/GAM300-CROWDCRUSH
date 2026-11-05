// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"

// The map's projection, used by AOsmMapActor and the tile loader (geometry and tile borders):
// equirectangular around the map's origin, with the prof's viewer's metres per degree. +X = north, +Y = east, in cm.
namespace OsmProjection
{
	constexpr double MetresPerDegLat = 110540.0;
	constexpr double MetresPerDegLonAtEquator = 111320.0;

	inline double CmPerDegLon(double OriginLat)
	{
		return MetresPerDegLonAtEquator * FMath::Cos(FMath::DegreesToRadians(OriginLat)) * 100.0;
	}

	inline FVector GeoToLocal(double Lat, double Lon, double OriginLat, double OriginLon)
	{
		return FVector((Lat - OriginLat) * MetresPerDegLat * 100.0, (Lon - OriginLon) * CmPerDegLon(OriginLat), 0.0);
	}

	// The inverse of GeoToLocal (tile borders are made with it and tile contents placed with GeoToLocal)
	inline void LocalToGeo(const FVector& Local, double OriginLat, double OriginLon, double& OutLat, double& OutLon)
	{
		OutLat = OriginLat + Local.X / (MetresPerDegLat * 100.0);
		OutLon = OriginLon + Local.Y / CmPerDegLon(OriginLat);
	}
}
