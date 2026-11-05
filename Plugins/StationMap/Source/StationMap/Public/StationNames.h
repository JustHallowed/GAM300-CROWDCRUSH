// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"

namespace StationNames
{
	/**
	 * What makes two station names the same station: lower case, without a trailing "MRT", "LRT" or "Station" (in any
	 * order, e.g. "Punggol MRT Station" -> "punggol"). OSM names stations without these words; people often add them.
	 * Used by the station list (matching rows to the database's stations).
	 */
	STATIONMAP_API FString Key(const FString& Name);
}
