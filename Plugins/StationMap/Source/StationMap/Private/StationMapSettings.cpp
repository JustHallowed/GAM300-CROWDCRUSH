// Fill out your copyright notice in the Description page of Project Settings.


#include "StationMapSettings.h"

#include "StationNames.h"

UStationMapSettings::UStationMapSettings()
{
	CategoryName = TEXT("Game");
}

bool UStationMapSettings::StationNamesMatch(const FString& A, const FString& B)
{
	const FString KeyA = StationNames::Key(A);
	return !KeyA.IsEmpty() && KeyA == StationNames::Key(B);
}
