// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "StationBrowserGameMode.generated.h"

class AStationMarker;
class UCameraComponent;

/**
 * Top-down camera over the station map. It looks at a point on the ground (Focus) from AltitudeM metres up,
 * tilted PitchDeg below the horizon, facing north (+X).
 */
UCLASS()
class STATIONMAP_API AStationBrowserPawn : public APawn
{
	GENERATED_BODY()

public:
	AStationBrowserPawn();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera", meta = (ClampMin = "10"))
	float AltitudeM = 800.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera", meta = (ClampMin = "10"))
	float MinAltitudeM = 150.f;

	// High enough to see all of a city-sized map (the map loads overview tiles of main roads above 3 km)
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera", meta = (ClampMin = "10"))
	float MaxAltitudeM = 15000.f;

	// Degrees below the horizon
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera", meta = (ClampMin = "10", ClampMax = "90"))
	float PitchDeg = 60.f;

	// Point on the ground the camera looks at (world space, cm)
	UFUNCTION(BlueprintCallable, Category = "Camera")
	void FocusOn(const FVector& Point);

	// Moves the focus by north/east metres
	void Pan(double NorthM, double EastM);

	// Multiplies the altitude (below 1 zooms in), keeping GroundPoint (world space, on the ground) where it is on
	// screen, so the view zooms towards it
	void ZoomAt(float Factor, const FVector& GroundPoint);

	FVector GetFocus() const { return Focus; }

private:
	void UpdateCamera();

	UPROPERTY(VisibleAnywhere, Category = "Camera")
	TObjectPtr<UCameraComponent> Camera;

	FVector Focus = FVector::ZeroVector;
};

/**
 * Mouse-driven controller for the station map: the cursor is shown, stations react to hover and click
 * (AStationMarker), WASD/arrows or right-drag pans and the mouse wheel zooms. Keys are polled, so no input assets
 * are needed.
 *
 * Hover is traced here every frame instead of with the engine's mouse-over events: those only fire while the game
 * viewport itself is the widget directly under the cursor, which an overlay on the viewport (e.g. ImGui's) prevents.
 */
UCLASS()
class STATIONMAP_API AStationBrowserController : public APlayerController
{
	GENERATED_BODY()

public:
	AStationBrowserController();

	// Pan speed with the keys, in camera altitudes per second
	UPROPERTY(EditAnywhere, Category = "Camera", meta = (ClampMin = "0"))
	float KeyPanSpeed = 0.8f;

	// Zoom step per mouse-wheel notch
	UPROPERTY(EditAnywhere, Category = "Camera", meta = (ClampMin = "0.5", ClampMax = "0.99"))
	float ZoomStep = 0.85f;

protected:
	virtual void BeginPlay() override;
	virtual void PlayerTick(float DeltaTime) override;

private:
	void FocusOnStartStation(AStationBrowserPawn& BrowserPawn);
	// Lights up the station under the cursor and un-lights the previous one
	void UpdateHoveredStation();

	FVector2D LastMousePosition = FVector2D::ZeroVector;
	bool bDragging = false;
	bool bFocusedOnStation = false;
	TWeakObjectPtr<AStationMarker> HoveredStation;
};

/**
 * Game mode of the station map level (set as the GameMode Override in its World Settings): the top-down browser
 * camera instead of the layout editor's free-fly pawn and gizmo.
 */
UCLASS()
class STATIONMAP_API AStationBrowserGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AStationBrowserGameMode();
};
