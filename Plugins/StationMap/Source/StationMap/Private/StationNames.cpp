// Fill out your copyright notice in the Description page of Project Settings.

#include "StationNames.h"

FString StationNames::Key(const FString& Name)
{
	FString Key = Name.TrimStartAndEnd().ToLower();
	bool bRemoved = true;
	while (bRemoved)
	{
		bRemoved = false;
		for (const TCHAR* Suffix : { TEXT(" station"), TEXT(" mrt"), TEXT(" lrt") })
		{
			if (Key.RemoveFromEnd(Suffix))
			{
				Key.TrimEndInline();
				bRemoved = true;
			}
		}
	}
	return Key;
}
