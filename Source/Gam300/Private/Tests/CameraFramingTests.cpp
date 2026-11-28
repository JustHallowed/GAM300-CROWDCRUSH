// Tests of FrameCameraOn (LayoutEditor): a view of a spot with nothing in the way, out of walls and under ceilings.

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CameraFraming.h"
#include "CollisionQueryParams.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "ThroughputTrigger.h"

namespace CameraFramingTests {
	/** A solid box (the engine cube, 1 m, scaled), blocking like layout walls and floors */
	AStaticMeshActor* SpawnBlock(UWorld& World, const FVector& Center, const FVector& Size) {
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		AStaticMeshActor* Block = World.SpawnActor<AStaticMeshActor>(Center, FRotator::ZeroRotator);
		Block->SetMobility(EComponentMobility::Movable);
		Block->GetStaticMeshComponent()->SetStaticMesh(Cube);
		Block->GetStaticMeshComponent()->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		Block->SetActorScale3D(Size / 100.0);
		return Block;
	}

	/** A floor 60 m across under the origin */
	void SpawnFloor(UWorld& World) {
		SpawnBlock(World, FVector(0, 0, -50), FVector(6000, 6000, 100));
	}

	/** Where the preferred view of a default request at the origin puts the camera */
	FVector PreferredLocation(const FCameraFramingRequest& Request) {
		const FVector Target = Request.Focus + FVector(0, 0, Request.TargetHeight);
		return Target - FRotator(-Request.Pitch, Request.Yaw, 0.0).Vector() * Request.Distance;
	}

	bool IsLineClear(const UWorld& World, const FVector& From, const FVector& To, ECollisionChannel Channel = ECC_Camera) {
		FHitResult Hit;
		return !World.LineTraceSingleByChannel(Hit, From, To, Channel);
	}

	/** Whether a camera at Location would be inside (or touching) geometry */
	bool IsInsideGeometry(const UWorld& World, const FVector& Location) {
		FCollisionQueryParams Params;
		return World.OverlapAnyTestByChannel(Location, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(20.f), Params);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCameraFramingOpen, "CrowdCrush.Camera.Framing.OpenFloor", CC_TEST_FLAGS)
bool FCrowdCrushCameraFramingOpen::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CameraFramingTests::SpawnFloor(World);

	// Nothing in the way: exactly the view asked for
	FCameraFramingRequest Request;
	const FCameraFramingResult View = FrameCameraOn(World, Request);
	TestTrue(TEXT("Fully visible"), View.bFullyVisible);
	TestEqual(TEXT("Visibility"), View.Visibility, 1.f);
	TestTrue(TEXT("The preferred place"), View.Location.Equals(CameraFramingTests::PreferredLocation(Request), 1.0));
	TestEqual(TEXT("Same heading"), View.Rotation.Yaw, Request.Yaw, 0.5);
	TestEqual(TEXT("Looking down at the preferred angle"), -View.Rotation.Pitch, Request.Pitch, 0.5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCameraFramingWall, "CrowdCrush.Camera.Framing.BlockedByWall", CC_TEST_FLAGS)
bool FCrowdCrushCameraFramingWall::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CameraFramingTests::SpawnFloor(World);
	// A tall, wide wall 6 m behind the spot, between it and the preferred camera (which is about 12 m back along -X)
	CameraFramingTests::SpawnBlock(World, FVector(-600, 0, 2500), FVector(50, 4000, 5000));

	FCameraFramingRequest Request;
	TestFalse(TEXT("The preferred view is blocked"),
		CameraFramingTests::IsLineClear(World, CameraFramingTests::PreferredLocation(Request), FVector(0, 0, Request.TargetHeight)));
	const FCameraFramingResult View = FrameCameraOn(World, Request);
	TestTrue(TEXT("A clear view found"), View.bFullyVisible);
	TestTrue(TEXT("Nothing between it and the spot"), CameraFramingTests::IsLineClear(World, View.Location, FVector(0, 0, Request.TargetHeight)));
	TestTrue(TEXT("On the open side of the wall"), View.Location.X > -600.0);
	TestTrue(TEXT("Not too close"), FVector::Dist(View.Location, FVector(0, 0, Request.TargetHeight)) >= Request.MinDistance);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCameraFramingCeiling, "CrowdCrush.Camera.Framing.UnderCeiling", CC_TEST_FLAGS)
bool FCrowdCrushCameraFramingCeiling::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CameraFramingTests::SpawnFloor(World);
	// The next floor's slab, its underside 4 m up, wider than any view
	constexpr double SlabBottom = 400.0;
	CameraFramingTests::SpawnBlock(World, FVector(0, 0, SlabBottom + 50), FVector(8000, 8000, 100));

	FCameraFramingRequest Request;
	const FCameraFramingResult View = FrameCameraOn(World, Request);
	TestTrue(TEXT("Under the slab"), View.Location.Z < SlabBottom);
	TestTrue(TEXT("A clear view found"), View.bFullyVisible);
	TestTrue(TEXT("Not too close"), FVector::Dist(View.Location, FVector(0, 0, Request.TargetHeight)) >= Request.MinDistance);
	FCollisionQueryParams Params;
	TestFalse(TEXT("Not inside the slab"), World.OverlapAnyTestByChannel(View.Location, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(20.f), Params));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCameraFramingEnclosed, "CrowdCrush.Camera.Framing.EnclosedSpot", CC_TEST_FLAGS)
bool FCrowdCrushCameraFramingEnclosed::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CameraFramingTests::SpawnFloor(World);
	// A small closed room round the spot: 5 m across, 3 m high
	CameraFramingTests::SpawnBlock(World, FVector(-275, 0, 150), FVector(50, 600, 300));
	CameraFramingTests::SpawnBlock(World, FVector(275, 0, 150), FVector(50, 600, 300));
	CameraFramingTests::SpawnBlock(World, FVector(0, -275, 150), FVector(600, 50, 300));
	CameraFramingTests::SpawnBlock(World, FVector(0, 275, 150), FVector(600, 50, 300));
	CameraFramingTests::SpawnBlock(World, FVector(0, 0, 325), FVector(600, 600, 50));

	// No view far enough away: the best there is, inside the room and never inside a wall or the roof
	FCameraFramingRequest Request;
	const FCameraFramingResult View = FrameCameraOn(World, Request);
	TestTrue(TEXT("Inside the room"), FMath::Abs(View.Location.X) < 250.0 && FMath::Abs(View.Location.Y) < 250.0 && View.Location.Z < 300.0);
	FCollisionQueryParams Params;
	TestFalse(TEXT("Not inside geometry"), World.OverlapAnyTestByChannel(View.Location, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(20.f), Params));
	TestTrue(TEXT("Sees the spot"), CameraFramingTests::IsLineClear(World, View.Location, FVector(0, 0, Request.TargetHeight)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCameraFramingObjects, "CrowdCrush.Camera.Framing.Objects", CC_TEST_FLAGS)
bool FCrowdCrushCameraFramingObjects::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CameraFramingTests::SpawnFloor(World);
	AStaticMeshActor* Small = CameraFramingTests::SpawnBlock(World, FVector(0, 0, 50), FVector(100, 100, 100));
	AStaticMeshActor* Large = CameraFramingTests::SpawnBlock(World, FVector(1500, 0, 200), FVector(1000, 1000, 400));

	TestFalse(TEXT("Nothing selected: no view"), MakeObjectFramingRequest(World, {}).IsSet());
	TestFalse(TEXT("Only a null object: no view"), MakeObjectFramingRequest(World, { nullptr }).IsSet());

	const TOptional<FCameraFramingRequest> SmallRequest = MakeObjectFramingRequest(World, { Small });
	const TOptional<FCameraFramingRequest> LargeRequest = MakeObjectFramingRequest(World, { Large });
	const TOptional<FCameraFramingRequest> BothRequest = MakeObjectFramingRequest(World, { Small, nullptr, Large });
	if (!TestTrue(TEXT("Views asked for"), SmallRequest.IsSet() && LargeRequest.IsSet() && BothRequest.IsSet())) return false;
	TestEqual(TEXT("A small object isn't looked at too closely"), SmallRequest->Distance, 400.0, 0.1);
	TestTrue(TEXT("The object doesn't block the view of itself"), LargeRequest->IgnoredActors.Contains(Large));
	TestTrue(TEXT("Aims at the object's middle"), SmallRequest->Focus.Equals(FVector(0, 0, 50), 1.0));
	TestTrue(TEXT("Further back for a larger object"), LargeRequest->Distance > SmallRequest->Distance);
	TestTrue(TEXT("Further back still for both"), BothRequest->Distance > LargeRequest->Distance);
	TestEqual(TEXT("Both: aims between them"), BothRequest->Focus.X, 975.0, 1.0);

	// The object's own geometry is round the point looked at, and doesn't count as in the way
	const FCameraFramingResult View = FrameCameraOn(World, LargeRequest.GetValue());
	TestTrue(TEXT("Looks at the object's middle"), FVector::DotProduct(View.Rotation.Vector(), (LargeRequest->Focus - View.Location).GetSafeNormal()) > 0.999);
	TestFalse(TEXT("The camera isn't inside anything"), CameraFramingTests::IsInsideGeometry(World, View.Location));
	TestTrue(TEXT("Fully visible"), View.bFullyVisible);

	AStaticMeshActor* Ground = CameraFramingTests::SpawnBlock(World, FVector(0, 0, -5000), FVector(30000, 30000, 100));
	const TOptional<FCameraFramingRequest> GroundRequest = MakeObjectFramingRequest(World, { Ground });
	TestTrue(TEXT("A whole floor is looked at from 300 m at most"), GroundRequest.IsSet() && FMath::IsNearlyEqual(GroundRequest->Distance, 30000.0, 0.1));

	// Nothing to measure: its place, which without a root component is the origin
	AActor* Bare = World.SpawnActor<AActor>();
	const TOptional<FCameraFramingRequest> BareRequest = MakeObjectFramingRequest(World, { Bare });
	TestTrue(TEXT("An actor without components is looked at where it is"), BareRequest.IsSet() && BareRequest->Focus.Equals(FVector::ZeroVector, 1.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCameraFramingClickVolumes, "CrowdCrush.Camera.Framing.ClickVolumesDontBlock", CC_TEST_FLAGS)
bool FCrowdCrushCameraFramingClickVolumes::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CameraFramingTests::SpawnFloor(World);

	// A clickable throughput gate across the preferred line of sight: it blocks clicks (Visibility), not the view
	FCameraFramingRequest Request;
	const FVector Target(0, 0, Request.TargetHeight);
	const FVector Preferred = CameraFramingTests::PreferredLocation(Request);
	AThroughputTrigger* Gate = World.SpawnActor<AThroughputTrigger>((Preferred + Target) * 0.5, FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("Gate spawned"), Gate)) return false;
	Gate->SetPlaneSize(FVector2D(4000.0, 4000.0));
	Gate->SetClickable(true);
	TestFalse(TEXT("The gate is in the way of clicks"), CameraFramingTests::IsLineClear(World, Preferred, Target, ECC_Visibility));

	const FCameraFramingResult View = FrameCameraOn(World, Request);
	TestTrue(TEXT("Still fully visible"), View.bFullyVisible);
	TestTrue(TEXT("Still the preferred place"), View.Location.Equals(Preferred, 1.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCameraFramingInsidePillar, "CrowdCrush.Camera.Framing.FocusInsidePillar", CC_TEST_FLAGS)
bool FCrowdCrushCameraFramingInsidePillar::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CameraFramingTests::SpawnFloor(World);
	// A pillar 60 cm across standing on the spot, up to the next floor's slab (underside 4 m up, wider than any view)
	constexpr double SlabBottom = 400.0;
	CameraFramingTests::SpawnBlock(World, FVector(0, 0, SlabBottom / 2), FVector(60, 60, SlabBottom));
	CameraFramingTests::SpawnBlock(World, FVector(0, 0, SlabBottom + 50), FVector(8000, 8000, 100));

	// The target is inside the pillar: the view is taken of free space next to it
	FCameraFramingRequest Request;
	TestTrue(TEXT("The target is inside the pillar"), CameraFramingTests::IsInsideGeometry(World, FVector(0, 0, Request.TargetHeight)));
	const FCameraFramingResult View = FrameCameraOn(World, Request);
	TestFalse(TEXT("Not inside geometry"), CameraFramingTests::IsInsideGeometry(World, View.Location));
	TestTrue(TEXT("Under the slab"), View.Location.Z < SlabBottom);
	TestTrue(TEXT("Sees something"), View.Visibility > 0.f);

	// Some point just beside the pillar (50 cm out from its faces) is in sight
	bool bSeesPillarSide = false;
	for (const FVector& Side : { FVector(80, 0, 0), FVector(-80, 0, 0), FVector(0, 80, 0), FVector(0, -80, 0) }) {
		bSeesPillarSide |= CameraFramingTests::IsLineClear(World, View.Location, Side + FVector(0, 0, Request.TargetHeight));
	}
	TestTrue(TEXT("Sees beside the pillar"), bSeesPillarSide);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCameraFramingLowCeiling, "CrowdCrush.Camera.Framing.LowCeiling", CC_TEST_FLAGS)
bool FCrowdCrushCameraFramingLowCeiling::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CameraFramingTests::SpawnFloor(World);
	// A ceiling 2.5 m up: 1.2 m of room over the target for the camera, which a 20° view reaches about 3.5 m out
	constexpr double SlabBottom = 250.0;
	CameraFramingTests::SpawnBlock(World, FVector(0, 0, SlabBottom + 50), FVector(8000, 8000, 100));

	// With the default 4 m minimum no view fits: 3 m lets the low view count
	FCameraFramingRequest Request;
	Request.MinDistance = 300.0;
	const FCameraFramingResult View = FrameCameraOn(World, Request);
	TestFalse(TEXT("Not inside geometry"), CameraFramingTests::IsInsideGeometry(World, View.Location));
	TestTrue(TEXT("Under the ceiling"), View.Location.Z < SlabBottom);
	TestTrue(TEXT("A low view, not straight down"), View.Rotation.Pitch > -40.0);
	TestTrue(TEXT("Not too close"), FVector::Dist(View.Location, FVector(0, 0, Request.TargetHeight)) >= Request.MinDistance);
	TestTrue(TEXT("Sees the spot"), CameraFramingTests::IsLineClear(World, View.Location, FVector(0, 0, Request.TargetHeight)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCameraFramingPlayerRequest, "CrowdCrush.Camera.Framing.PlayerRequestWithoutPlayer", CC_TEST_FLAGS)
bool FCrowdCrushCameraFramingPlayerRequest::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;

	// No player controller or pawn: no preferred heading, nothing ignored, the defaults otherwise
	const FVector Focus(120, -340, 15);
	const FCameraFramingRequest Request = MakePlayerFramingRequest(World, Focus);
	const FCameraFramingRequest Defaults;
	TestTrue(TEXT("Focus"), Request.Focus.Equals(Focus));
	TestEqual(TEXT("Yaw"), Request.Yaw, 0.0);
	TestEqual(TEXT("No ignored actors"), Request.IgnoredActors.Num(), 0);
	TestEqual(TEXT("Default pitch"), Request.Pitch, Defaults.Pitch);
	TestEqual(TEXT("Default distance"), Request.Distance, Defaults.Distance);
	return true;
}

#endif
