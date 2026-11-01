// Fill out your copyright notice in the Description page of Project Settings.


#include "StationBrowserGameMode.h"

#include "Camera/CameraComponent.h"
#include "EngineUtils.h"
#include "StationMarker.h"

#include <imgui.h>

namespace
{
	// Right-drag pan: dragging across the whole viewport height moves the view this many camera altitudes
	constexpr double DragAltitudesPerViewportHeight = 1.5;
}

// ---------------------------------------------------------------------------
// AStationBrowserPawn
// ---------------------------------------------------------------------------

AStationBrowserPawn::AStationBrowserPawn()
{
	PrimaryActorTick.bCanEverTick = false;

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	RootComponent = Camera;
	Camera->bUsePawnControlRotation = false;
	// A little narrower than the 90° default, so the slanted view has less distortion at the edges
	Camera->SetFieldOfView(70.f);
}

void AStationBrowserPawn::FocusOn(const FVector& Point)
{
	Focus = Point;
	UpdateCamera();
}

void AStationBrowserPawn::Pan(double NorthM, double EastM)
{
	Focus += FVector(NorthM * 100.0, EastM * 100.0, 0.0);
	UpdateCamera();
}

void AStationBrowserPawn::Zoom(float Factor)
{
	AltitudeM = FMath::Clamp(AltitudeM * Factor, MinAltitudeM, MaxAltitudeM);
	UpdateCamera();
}

// The camera sits south of the focus so that, tilted PitchDeg down and facing north, it looks straight at it
void AStationBrowserPawn::UpdateCamera()
{
	const double Altitude = AltitudeM * 100.0;
	const double BackOff = Altitude / FMath::Tan(FMath::DegreesToRadians(FMath::Max(PitchDeg, 10.f)));
	SetActorLocationAndRotation(Focus + FVector(-BackOff, 0.0, Altitude), FRotator(-PitchDeg, 0.0, 0.0));
}

// ---------------------------------------------------------------------------
// AStationBrowserController
// ---------------------------------------------------------------------------

AStationBrowserController::AStationBrowserController()
{
	bShowMouseCursor = true;
	bEnableClickEvents = true;
	// Hover is traced in UpdateHoveredStation instead (see the class comment)
	bEnableMouseOverEvents = false;
	DefaultMouseCursor = EMouseCursor::Default;
	// The map camera is up to 3 km up and looks out at a slant, so the mouse trace (hover and click on stations)
	// must reach well past the 1 km default
	HitResultTraceDistance = 1000000.f; // 10 km
}

void AStationBrowserController::BeginPlay()
{
	Super::BeginPlay();

	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	SetInputMode(InputMode);
}

// Start looking at the first station on the map. Done on the first tick, not on possess: the pawn is possessed
// before the world's BeginPlay, when the station list's markers aren't spawned yet and placed markers haven't moved
// onto their footprints.
void AStationBrowserController::FocusOnFirstStation(AStationBrowserPawn& BrowserPawn)
{
	FVector Start = FVector::ZeroVector;
	for (TActorIterator<AStationMarker> It(GetWorld()); It; ++It)
	{
		Start = It->GetActorLocation();
		break;
	}
	BrowserPawn.FocusOn(FVector(Start.X, Start.Y, 0.0));
}

void AStationBrowserController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);

	AStationBrowserPawn* BrowserPawn = GetPawn<AStationBrowserPawn>();
	if (!BrowserPawn)
	{
		return;
	}
	if (!bFocusedOnStation)
	{
		FocusOnFirstStation(*BrowserPawn);
		bFocusedOnStation = true;
	}

	// Keys: W/S north/south, D/A east/west
	const double North = (IsInputKeyDown(EKeys::W) || IsInputKeyDown(EKeys::Up) ? 1.0 : 0.0)
		- (IsInputKeyDown(EKeys::S) || IsInputKeyDown(EKeys::Down) ? 1.0 : 0.0);
	const double East = (IsInputKeyDown(EKeys::D) || IsInputKeyDown(EKeys::Right) ? 1.0 : 0.0)
		- (IsInputKeyDown(EKeys::A) || IsInputKeyDown(EKeys::Left) ? 1.0 : 0.0);
	if (North != 0.0 || East != 0.0)
	{
		const double Step = BrowserPawn->AltitudeM * KeyPanSpeed * DeltaTime;
		BrowserPawn->Pan(North * Step, East * Step);
	}

	// Right-drag moves the map with the mouse
	FVector2D MousePosition;
	const bool bHasMouse = GetMousePosition(MousePosition.X, MousePosition.Y);
	if (bHasMouse && IsInputKeyDown(EKeys::RightMouseButton))
	{
		if (bDragging)
		{
			int32 ViewportX = 0, ViewportY = 0;
			GetViewportSize(ViewportX, ViewportY);
			const FVector2D Delta = MousePosition - LastMousePosition;
			const double MetresPerPixel = DragAltitudesPerViewportHeight * BrowserPawn->AltitudeM / FMath::Max(ViewportY, 1);
			// Mouse down drags the map down, which moves the view north; mouse right moves the view west
			BrowserPawn->Pan(Delta.Y * MetresPerPixel, -Delta.X * MetresPerPixel);
		}
		bDragging = true;
	}
	else
	{
		bDragging = false;
	}
	if (bHasMouse)
	{
		LastMousePosition = MousePosition;
	}

	UpdateHoveredStation();

	if (WasInputKeyJustPressed(EKeys::MouseScrollUp))
	{
		BrowserPawn->Zoom(ZoomStep);
	}
	if (WasInputKeyJustPressed(EKeys::MouseScrollDown))
	{
		BrowserPawn->Zoom(1.f / ZoomStep);
	}
}

void AStationBrowserController::UpdateHoveredStation()
{
	// Nothing is hovered under an ImGui window (the hint): ImGui takes the click there
	const ImGui::FScopedContext ScopedContext;
	const bool bOverImGui = ScopedContext && ImGui::GetIO().WantCaptureMouse;

	AStationMarker* Station = nullptr;
	FHitResult Hit;
	if (!bOverImGui && GetHitResultUnderCursor(CurrentClickTraceChannel, true, Hit))
	{
		Station = Cast<AStationMarker>(Hit.GetActor());
	}

	if (Station == HoveredStation.Get())
	{
		return;
	}
	if (AStationMarker* Previous = HoveredStation.Get())
	{
		Previous->SetHovered(false);
	}
	if (Station)
	{
		Station->SetHovered(true);
	}
	HoveredStation = Station;
}

// ---------------------------------------------------------------------------
// AStationBrowserGameMode
// ---------------------------------------------------------------------------

AStationBrowserGameMode::AStationBrowserGameMode()
{
	DefaultPawnClass = AStationBrowserPawn::StaticClass();
	PlayerControllerClass = AStationBrowserController::StaticClass();
}
