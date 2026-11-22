// Automation tests for the heatmap's Fruin tables per kind of area, its levels (stacked floors), the kinds of area its
// cells get (Density Areas, escalators), its settings and how a layout saves them. Run with the other CrowdCrush tests
// (see CrowdCrushTests.cpp).

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/BoxComponent.h"
#include "CrowdEscalator.h"
#include "DensityArea.h"
#include "DensityHeatmap.h"
#include "DensityProbe.h"
#include "FruinScale.h"
#include "HeatmapLayoutSubsystem.h"
#include "HAL/FileManager.h"
#include "LayoutObjectState.h"
#include "LayoutReplayTrack.h"
#include "LayoutSaveLoad.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace HeatmapLevelTestUtil {
	// Levels compared as strings, so a failure prints the letters
	FString L(TCHAR Level) { return FString::Chr(Level); }

	// An area 20 x 20 m from -100 to 800 cm high with 1 m cells: cell centres at ..., -50, 50, 150, ... across the floor
	const FVector AreaCentre(0, 0, 350);
	const FVector AreaExtent(1000, 1000, 450);
	const FVector2D Spot(50, 50);

	ADensityHeatmap* SpawnHeatmap(UWorld& World) {
		ADensityHeatmap* Heatmap = World.SpawnActor<ADensityHeatmap>(FVector::ZeroVector, FRotator::ZeroRotator);
		if (Heatmap) {
			Heatmap->SetArea(AreaCentre, AreaExtent);
			Heatmap->Mode = EHeatmapMode::Live;
		}
		return Heatmap;
	}

	/** Count people standing on one spot at a height (a cell centre, so all of each lands in that cell) */
	void AddPeople(TArray<FVector>& Positions, const FVector2D& Where, double Z, int32 Count) {
		for (int32 Index = 0; Index < Count; ++Index) {
			Positions.Add(FVector(Where, Z));
		}
	}

	TArray<FHeatmapLevel> TwoLevels() {
		return HeatmapLevels::MakeLevels({ 0.0, 600.0 });
	}

	FDensityAreaBox MakeBox(const FVector& Centre, const FVector& HalfSize, EFruinAreaType Type) {
		FDensityAreaBox Box;
		Box.Transform = FTransform(Centre);
		Box.Extent = HalfSize;
		Box.Type = Type;
		return Box;
	}

	/** Layout files in a folder of their own, removed afterwards (named layouts land in GetLayoutDirectory) */
	struct FTempLayoutFolder {
		const FString Directory = FPaths::AutomationTransientDir() / (TEXT("CrowdCrushHeatmapTest_") + FGuid::NewGuid().ToString()) / TEXT("Layouts");
		FTempLayoutFolder() { FLayoutSaveLoad::SetLayoutDirectoryOverride(Directory); }
		~FTempLayoutFolder() {
			FLayoutSaveLoad::SetLayoutDirectoryOverride(FString());
			IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Directory), false, true);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHeatmapFruinTables, "CrowdCrush.Heatmap.Fruin.TablesPerAreaType", CC_TEST_FLAGS)
bool FCrowdCrushHeatmapFruinTables::RunTest(const FString& Parameters) {
	using namespace HeatmapLevelTestUtil;
	const FFruinScale Walkway = FFruinScale::Standard(EFruinAreaType::Walkway);
	const FFruinScale Stairway = FFruinScale::Standard(EFruinAreaType::Stairway);
	const FFruinScale Queuing = FFruinScale::Standard(EFruinAreaType::Queuing);

	// Fruin's tables (ft²/person turned into people/m²)
	TestEqual(TEXT("Walkway E"), Walkway.GetMinDensity(TEXT('E')), 1.08f);
	TestEqual(TEXT("Stairway E"), Stairway.GetMinDensity(TEXT('E')), 1.54f);
	TestEqual(TEXT("Queuing E"), Queuing.GetMinDensity(TEXT('E')), 3.59f);
	TestEqual(TEXT("Queuing F"), Queuing.GetMinDensity(TEXT('F')), 5.38f);
	TestEqual(TEXT("A starts at 0"), Stairway.GetMinDensity(TEXT('A')), 0.f);
	TestTrue(TEXT("The default table is the walkway's"), FFruinScale() == Walkway);
	TestTrue(TEXT("FruinLOS is the standard walkway"), L(FruinLOS::GetLevel(1.2f)) == L(Walkway.GetLevel(1.2f)));

	// One density, three levels: the same crowd is worse in a corridor than in a queue
	TestEqual(TEXT("1.2/m² on a walkway"), L(Walkway.GetLevel(1.2f)), L('E'));
	TestEqual(TEXT("1.2/m² on a stairway"), L(Stairway.GetLevel(1.2f)), L('D'));
	TestEqual(TEXT("1.2/m² in a queue"), L(Queuing.GetLevel(1.2f)), L('C'));

	// The level as a number: each level's start is its index, straight lines between, on past F
	for (const FFruinScale* Scale : { &Walkway, &Stairway, &Queuing }) {
		for (int32 Index = 0; Index < FFruinScale::NumThresholds; ++Index) {
			TestEqual(TEXT("A level's start is its index"), Scale->GetLevelValue(Scale->GetThreshold(Index)), float(Index + 1), 0.0001f);
		}
		float Previous = -1.f;
		for (float Density = 0.f; Density < 12.f; Density += 0.05f) {
			const float Value = Scale->GetLevelValue(Density);
			if (!TestTrue(TEXT("Grows with density"), Value > Previous)) break;
			TestEqual(TEXT("Its letter is the level's"), L(FruinLOS::GetLevelFromValue(Value)), L(Scale->GetLevel(Density)));
			Previous = Value;
		}
	}
	TestEqual(TEXT("0 is 0"), Walkway.GetLevelValue(0.f), 0.f);
	TestEqual(TEXT("Halfway through A"), Walkway.GetLevelValue(0.155f), 0.5f, 0.0001f);
	TestEqual(TEXT("Twice F's density is 6"), Walkway.GetLevelValue(4.34f), 6.f, 0.0001f);

	// Made valid: in rising order, at least MinStep apart
	FFruinScale Muddled;
	Muddled.B = 1.f;
	Muddled.C = 0.5f;
	Muddled.D = 0.f;
	Muddled.E = 3.f;
	Muddled.F = 3.f;
	Muddled.MakeValid();
	TestTrue(TEXT("Rising after MakeValid"), Muddled.B < Muddled.C && Muddled.C < Muddled.D && Muddled.D < Muddled.E && Muddled.E < Muddled.F);
	TestEqual(TEXT("A start already in order is kept"), Muddled.B, 1.f);
	TestEqual(TEXT("A start too low is put just above the one before"), Muddled.C, 1.f + FFruinScale::MinStep, 0.0001f);

	FFruinScales Scales;
	TestTrue(TEXT("Get by kind"), Scales.Get(EFruinAreaType::Queuing) == Queuing && Scales.Get(EFruinAreaType::Stairway) == Stairway);
	TestEqual(TEXT("Kind names"), FString(GetFruinAreaTypeName(EFruinAreaType::Queuing)), FString(TEXT("Queuing")));
	for (int32 Index = 0; Index < FruinAreaTypeCount; ++Index) {
		const EFruinAreaType Type = EFruinAreaType(Index);
		TestTrue(TEXT("A name finds its kind"), FindFruinAreaType(GetFruinAreaTypeName(Type)) == Type);
	}
	TestTrue(TEXT("Case ignored"), FindFruinAreaType(TEXT("stairWAY")) == EFruinAreaType::Stairway);
	TestFalse(TEXT("Anything else: none"), FindFruinAreaType(TEXT("Escalator")).IsSet());
	TestFalse(TEXT("Empty: none"), FindFruinAreaType(TEXT("")).IsSet());
	TestTrue(TEXT("LOS colours differ"), FruinLOS::GetLosColor(0) != FruinLOS::GetLosColor(5));
	TestTrue(TEXT("LOS colour index clamped"), FruinLOS::GetLosColor(9) == FruinLOS::GetLosColor(5));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHeatmapLevelBands, "CrowdCrush.Heatmap.Levels.BandsAndDetection", CC_TEST_FLAGS)
bool FCrowdCrushHeatmapLevelBands::RunTest(const FString& Parameters) {
	// Bands of levels given out of order: lowest first, split halfway, the outer ones to the area's bottom and top
	TArray<FHeatmapLevel> Levels = HeatmapLevels::MakeLevels({ 0.0, 600.0 });
	Swap(Levels[0], Levels[1]);
	const TArray<HeatmapLevels::FBand> Bands = HeatmapLevels::GetBands(Levels, -100.0, 800.0);
	if (TestEqual(TEXT("A band per level"), Bands.Num(), 2)) {
		TestEqual(TEXT("Lowest from the bottom"), Bands[0].Bottom, -100.0);
		TestEqual(TEXT("Split halfway"), Bands[0].Top, 300.0);
		TestEqual(TEXT("Next from there"), Bands[1].Bottom, 300.0);
		TestEqual(TEXT("Highest to the top"), Bands[1].Top, 800.0);
		TestEqual(TEXT("Lowest band is the level at 0 (index 1 here)"), Bands[0].LevelIndex, 1);
		TestEqual(TEXT("Upper band is the level at 600"), Bands[1].LevelIndex, 0);
	}
	const TArray<HeatmapLevels::FBand> Single = HeatmapLevels::GetBands({}, -100.0, 800.0);
	TestTrue(TEXT("No levels: one band over everything"), Single.Num() == 1 && Single[0].Bottom == -100.0 && Single[0].Top == 800.0
		&& Single[0].LevelIndex == INDEX_NONE);

	// Detection: two big floors with a little unevenness, box tops and a stair landing too small, a mezzanine too close
	TArray<HeatmapLevels::FWalkablePatch> Patches;
	for (int32 Index = 0; Index < 40; ++Index) {
		Patches.Add({ (Index % 3) * 5.0, 10.0 });		// Concourse around 5 cm, 400 m²
		Patches.Add({ 600.0 + (Index % 2) * 8.0, 5.0 });	// Platform around 604 cm, 200 m²
	}
	Patches.Add({ 100.0, 3.0 });	// A box top
	Patches.Add({ 300.0, 6.0 });	// A landing
	Patches.Add({ 150.0, 30.0 });	// A mezzanine 1.5 m up: big enough, but too close to the concourse
	const TArray<double> Found = HeatmapLevels::Detect(Patches);
	if (TestEqual(TEXT("Two levels found"), Found.Num(), 2)) {
		TestEqual(TEXT("Concourse height (the bigger floor's, not the mezzanine's)"), Found[0], 5.0, 0.5);
		TestEqual(TEXT("Platform height"), Found[1], 604.0, 0.5);
	}
	TestEqual(TEXT("Nothing walkable: no levels"), HeatmapLevels::Detect({}).Num(), 0);
	TestEqual(TEXT("Heights in whole cm"), HeatmapLevels::Detect({ { 12.4, 30.0 } })[0], 12.0);

	// Same heights: as many levels, each within the tolerance, names and visibility not counted
	const TArray<FHeatmapLevel> Base = HeatmapLevels::MakeLevels({ 0.0, 600.0 });
	TArray<FHeatmapLevel> Renamed = Base;
	Renamed[0].Name = TEXT("Concourse");
	Renamed[1].bVisible = false;
	TestTrue(TEXT("Renamed and hidden: same heights"), HeatmapLevels::HaveSameHeights(Base, Renamed));
	const TArray<FHeatmapLevel> Shifted = HeatmapLevels::MakeLevels({ 3.0, 600.0 });
	TestFalse(TEXT("Shifted 3 cm: not the same exactly"), HeatmapLevels::HaveSameHeights(Base, Shifted));
	TestTrue(TEXT("... but within a detection's tolerance"), HeatmapLevels::HaveSameHeights(Base, Shifted, HeatmapLevels::FDetectParams().FloorTolerance));
	TestFalse(TEXT("Another count"), HeatmapLevels::HaveSameHeights(Base, HeatmapLevels::MakeLevels({ 0.0 }), 1000.0));

	// Names: new ones counted from the bottom; the previous ones kept (by height) when there are as many
	TArray<FHeatmapLevel> Named = HeatmapLevels::MakeLevels(Found);
	TestEqual(TEXT("Default name"), Named[1].Name, FString(TEXT("Level 2")));
	Named[0].Name = TEXT("Concourse");
	Named[1].Name = TEXT("Platform");
	Named[1].bVisible = false;
	Swap(Named[0], Named[1]);
	const TArray<FHeatmapLevel> Again = HeatmapLevels::MakeLevels({ 10.0, 610.0 }, Named);
	TestTrue(TEXT("Names kept by height"), Again[0].Name == TEXT("Concourse") && Again[1].Name == TEXT("Platform"));
	TestFalse(TEXT("Hidden stays hidden"), Again[1].bVisible);
	TestEqual(TEXT("New height"), Again[1].FloorZ, 610.f);
	TestEqual(TEXT("A different count: default names"), HeatmapLevels::MakeLevels({ 0.0 }, Named)[0].Name, FString(TEXT("Level 1")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHeatmapStackedFloors, "CrowdCrush.Heatmap.Levels.StackedFloorsApart", CC_TEST_FLAGS)
bool FCrowdCrushHeatmapStackedFloors::RunTest(const FString& Parameters) {
	using namespace HeatmapLevelTestUtil;
	CrowdCrushTests::FTestWorld TestWorld;
	ADensityHeatmap* Heatmap = SpawnHeatmap(*TestWorld.World);
	if (!TestNotNull(TEXT("Heatmap spawned"), Heatmap)) return false;

	// 4 people on the concourse and 3 right above them on the platform
	TArray<FVector> Positions;
	AddPeople(Positions, Spot, 0.0, 4);
	AddPeople(Positions, Spot, 600.0, 3);

	// Without levels the floors are added up
	Heatmap->AddRecordedSample(Positions, 0.0);
	Heatmap->RefreshDisplay();
	TestEqual(TEXT("One level: both floors in one cell"), Heatmap->GetDensityAt(FVector(Spot, 0.0)), 7.f, 0.001f);

	// With two levels each floor on its own
	Heatmap->SetLevels(TwoLevels());
	if (!TestEqual(TEXT("A grid per level"), Heatmap->GetLevelLayers().Num(), 2)) return false;
	TestEqual(TEXT("New grids start empty"), Heatmap->GetPeakDensity(), 0.f);
	Heatmap->AddRecordedSample(Positions, 0.0);
	Heatmap->RefreshDisplay();
	TestEqual(TEXT("Concourse"), Heatmap->GetDensityAt(FVector(Spot, 0.0)), 4.f, 0.001f);
	TestEqual(TEXT("Platform"), Heatmap->GetDensityAt(FVector(Spot, 600.0)), 3.f, 0.001f);
	TestEqual(TEXT("Peak is the concourse's"), Heatmap->GetPeakDensity(), 4.f, 0.001f);
	const TArray<FHeatmapLevelPeak> Peaks = Heatmap->GetLevelPeaks();
	if (TestEqual(TEXT("A peak per level"), Peaks.Num(), 2)) {
		TestTrue(TEXT("Lowest first, with its level"), Peaks[0].LevelIndex == 0 && Peaks[1].LevelIndex == 1);
		TestEqual(TEXT("Platform peak"), Peaks[1].PeakDensity, 3.f, 0.001f);
		TestEqual(TEXT("Platform level of service (walkway)"), L(Peaks[1].WorstLos), L('F'));
	}
	const FDensityHeatmapLayer& Lower = Heatmap->GetLevelLayers()[0];
	const FDensityHeatmapLayer& Upper = Heatmap->GetLevelLayers()[1];
	TestTrue(TEXT("Each level has its own decal"), Lower.Decal && Upper.Decal && Lower.Decal != Upper.Decal);
	TestTrue(TEXT("The lowest uses the Decal component"), Lower.Decal == Heatmap->Decal);

	// An escalator between them is split at its middle (300 cm): below in the concourse, from there up in the platform
	Positions.Reset();
	AddPeople(Positions, Spot, 250.0, 2);
	AddPeople(Positions, Spot, 300.0, 5);
	Heatmap->AddRecordedSample(Positions, 0.0);
	Heatmap->RefreshDisplay();
	TestEqual(TEXT("Lower half counts on the concourse"), Heatmap->GetDensityAt(FVector(Spot, 0.0)), 2.f, 0.001f);
	TestEqual(TEXT("Halfway and up count on the platform, once"), Heatmap->GetDensityAt(FVector(Spot, 600.0)), 5.f, 0.001f);

	// Renaming or hiding a level keeps the densities; a new height makes new grids
	TArray<FHeatmapLevel> Levels = Heatmap->GetLevels();
	Levels[1].Name = TEXT("Platform");
	Levels[1].bVisible = false;
	const uint32 BeforeRename = Heatmap->GetSetupRevision();
	Heatmap->SetLevels(Levels);
	TestEqual(TEXT("Renamed and hidden: densities kept"), Heatmap->GetDensityAt(FVector(Spot, 600.0)), 5.f, 0.001f);
	TestEqual(TEXT("Renamed and hidden: same set-up (congestion not measured again)"), Heatmap->GetSetupRevision(), BeforeRename);
	Levels[1].FloorZ = 500.f;
	Heatmap->SetLevels(Levels);
	TestEqual(TEXT("Moved: grids start again"), Heatmap->GetPeakDensity(), 0.f);
	TestTrue(TEXT("Moved: a new set-up"), Heatmap->GetSetupRevision() != BeforeRename);
	const TArray<HeatmapLevels::FBand> Bands = Heatmap->GetLevelBands();
	TestTrue(TEXT("Bands follow the new height (split at 250 cm)"), Bands.Num() == 2 && FMath::IsNearlyEqual(Bands[0].Top, 250.0));

	// The probes give the heatmap's numbers, level by level
	Heatmap->SetLevels(TwoLevels());
	Positions.Reset();
	AddPeople(Positions, Spot, 0.0, 4);
	AddPeople(Positions, Spot, 600.0, 3);
	Heatmap->AddRecordedSample(Positions, 0.0);
	Heatmap->RefreshDisplay();
	TArray<FDensityLevelProbe> Probes = FDensityProbe::FromHeatmapLevels(*Heatmap);
	if (TestEqual(TEXT("A probe per level"), Probes.Num(), 2)) {
		TestEqual(TEXT("Concourse probe"), Probes[0].Probe.Measure(Positions).PeakDensity, 4.f, 0.001f);
		TestEqual(TEXT("Platform probe"), Probes[1].Probe.Measure(Positions).PeakDensity, 3.f, 0.001f);
	}

	// Back to one level: one grid over everything again
	Heatmap->SetLevels({});
	TestEqual(TEXT("One grid"), Heatmap->GetLevelLayers().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHeatmapAreaTypes, "CrowdCrush.Heatmap.AreaTypes.CellsJudgedByTheirKind", CC_TEST_FLAGS)
bool FCrowdCrushHeatmapAreaTypes::RunTest(const FString& Parameters) {
	using namespace HeatmapLevelTestUtil;
	CrowdCrushTests::FTestWorld TestWorld;
	ADensityHeatmap* Heatmap = SpawnHeatmap(*TestWorld.World);
	if (!TestNotNull(TEXT("Heatmap spawned"), Heatmap)) return false;
	Heatmap->SetLevels(TwoLevels());

	// A stairway (an escalator from floor to floor) with a queue box over part of it on the concourse, and a queue box on
	// the platform only
	const uint32 Revision = Heatmap->GetSetupRevision();
	Heatmap->SetAreaBoxes({
		MakeBox(FVector(50, 50, 300), FVector(150, 150, 300), EFruinAreaType::Stairway),
		MakeBox(FVector(50, 50, 100), FVector(40, 40, 100), EFruinAreaType::Queuing),
		MakeBox(FVector(-450, 50, 700), FVector(100, 100, 100), EFruinAreaType::Queuing),
	});
	TestTrue(TEXT("New boxes are a new set-up"), Heatmap->GetSetupRevision() != Revision);
	TestTrue(TEXT("The later box wins"), Heatmap->GetAreaTypeAt(FVector(50, 50, 0)) == EFruinAreaType::Queuing);
	TestTrue(TEXT("The stairway around it"), Heatmap->GetAreaTypeAt(FVector(150, 50, 0)) == EFruinAreaType::Stairway);
	TestTrue(TEXT("The stairway reaches the platform too"), Heatmap->GetAreaTypeAt(FVector(50, 50, 600)) == EFruinAreaType::Stairway);
	TestTrue(TEXT("Outside every box: walkway"), Heatmap->GetAreaTypeAt(FVector(-850, -850, 0)) == EFruinAreaType::Walkway);
	TestTrue(TEXT("The platform box marks the platform"), Heatmap->GetAreaTypeAt(FVector(-450, 50, 600)) == EFruinAreaType::Queuing);
	TestTrue(TEXT("... not the concourse under it"), Heatmap->GetAreaTypeAt(FVector(-450, 50, 0)) == EFruinAreaType::Walkway);

	// A turned box: only its turn about the vertical counts, its footprint across the floor
	Heatmap->SetAreaBoxes({ FDensityAreaBox{ FTransform(FRotator(0, 45, 0), FVector(-450, -450, 100)), FVector(200, 20, 100), EFruinAreaType::Stairway } });
	TestTrue(TEXT("Along its diagonal"), Heatmap->GetAreaTypeAt(FVector(-350, -350, 0)) == EFruinAreaType::Stairway);
	TestTrue(TEXT("Off its diagonal"), Heatmap->GetAreaTypeAt(FVector(-350, -550, 0)) == EFruinAreaType::Walkway);

	// A pitched box is taken as if level: its footprint is its own length (-630 to -270 cm), not stretched by the tilt (the
	// full turn would reach -215, over the cell centred at -250)
	Heatmap->SetAreaBoxes({ FDensityAreaBox{ FTransform(FRotator(40, 0, 0), FVector(-450, 450, 100)), FVector(180, 150, 100), EFruinAreaType::Stairway } });
	TestTrue(TEXT("Tilted: inside its length"), Heatmap->GetAreaTypeAt(FVector(-350, 450, 0)) == EFruinAreaType::Stairway);
	TestTrue(TEXT("Tilted: not past its length"), Heatmap->GetAreaTypeAt(FVector(-250, 450, 0)) == EFruinAreaType::Walkway);

	// 4 people in a queue cell: E by the queuing table (F on a walkway); 3 on a walkway: F
	Heatmap->SetAreaBoxes({ MakeBox(FVector(50, 50, 100), FVector(40, 40, 100), EFruinAreaType::Queuing) });
	TArray<FVector> Positions;
	AddPeople(Positions, Spot, 0.0, 4);
	AddPeople(Positions, FVector2D(-450, -450), 0.0, 3);
	Heatmap->AddRecordedSample(Positions, 0.0);
	Heatmap->RefreshDisplay();
	TestEqual(TEXT("Queue cell by the queuing table"), L(Heatmap->GetLevelOfServiceAt(FVector(Spot, 0.0))), L('E'));
	TestEqual(TEXT("Walkway cell"), L(Heatmap->GetLevelOfServiceAt(FVector(-450, -450, 0))), L('F'));
	TestEqual(TEXT("Worst of all: the walkway's F, though the queue is denser"), L(Heatmap->GetWorstLos()), L('F'));
	TestEqual(TEXT("Peak density is still the densest cell"), Heatmap->GetPeakDensity(), 4.f, 0.001f);

	// A probe measuring with the tables picks the worst level, not the densest cell
	TArray<FDensityLevelProbe> Probes = FDensityProbe::FromHeatmapLevels(*Heatmap);
	if (TestEqual(TEXT("Two probes"), Probes.Num(), 2)) {
		const FDensityProbeResult ByLevel = Probes[0].Probe.Measure(Positions, &Heatmap->Scales);
		TestEqual(TEXT("Worst cell's density"), ByLevel.PeakDensity, 3.f, 0.001f);
		TestTrue(TEXT("on the walkway"), ByLevel.PeakAreaType == EFruinAreaType::Walkway);
		TestEqual(TEXT("its level value"), ByLevel.PeakLevelValue, Heatmap->Scales.Walkway.GetLevelValue(3.f), 0.0001f);
		TestTrue(TEXT("Its location"), FVector::Dist2D(ByLevel.PeakLocation, FVector(-450, -450, 0)) < 1.0);
		const FDensityProbeResult ByDensity = Probes[0].Probe.Measure(Positions);
		TestEqual(TEXT("Without tables: the densest"), ByDensity.PeakDensity, 4.f, 0.001f);
	}

	// Tables changed: a new set-up, and the colours and levels follow
	FDensityHeatmapSettings Settings = Heatmap->GetSettings();
	Settings.Scales.Queuing.E = 5.f;
	Settings.Scales.Queuing.F = 6.f;
	const uint32 BeforeTables = Heatmap->GetSetupRevision();
	Heatmap->ApplySettings(Settings);
	TestTrue(TEXT("Tables changed: new set-up"), Heatmap->GetSetupRevision() != BeforeTables);
	TestEqual(TEXT("4/m² in a queue is now D"), L(Heatmap->GetLevelOfServiceAt(FVector(Spot, 0.0))), L('D'));
	const uint32 BeforeMode = Heatmap->GetSetupRevision();
	Settings.Mode = EHeatmapMode::Cumulative;
	Heatmap->ApplySettings(Settings);
	TestEqual(TEXT("Mode only: same set-up"), Heatmap->GetSetupRevision(), BeforeMode);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHeatmapSettingsValid, "CrowdCrush.Heatmap.Settings.MadeValid", CC_TEST_FLAGS)
bool FCrowdCrushHeatmapSettingsValid::RunTest(const FString& Parameters) {
	using namespace HeatmapLevelTestUtil;
	CrowdCrushTests::FTestWorld TestWorld;
	ADensityHeatmap* Heatmap = SpawnHeatmap(*TestWorld.World);
	if (!TestNotNull(TEXT("Heatmap spawned"), Heatmap)) return false;

	FDensityHeatmapSettings Settings;
	Settings.CellSize = 1.f;
	Settings.MaxDensity = 1000.f;
	Settings.SmoothingTime = -3.f;
	Settings.Scales.Stairway.C = 0.f;
	for (int32 Index = 0; Index < FDensityHeatmapSettings::MaxLevels + 3; ++Index) {
		FHeatmapLevel& Level = Settings.Levels.AddDefaulted_GetRef();
		Level.Name = FString::Printf(TEXT("L%d"), Index);
		Level.FloorZ = Index * 400.f;
	}
	Heatmap->ApplySettings(Settings);
	const FDensityHeatmapSettings Applied = Heatmap->GetSettings();
	TestEqual(TEXT("Cell size clamped"), Applied.CellSize, FDensityHeatmapSettings::MinCellSize);
	TestEqual(TEXT("Max density clamped"), Applied.MaxDensity, FDensityHeatmapSettings::MaxMaxDensity);
	TestEqual(TEXT("Smoothing clamped"), Applied.SmoothingTime, 0.f);
	TestTrue(TEXT("Tables in order"), Applied.Scales.Stairway.C > Applied.Scales.Stairway.B);
	TestEqual(TEXT("At most MaxLevels levels"), Applied.Levels.Num(), FDensityHeatmapSettings::MaxLevels);
	TestEqual(TEXT("A grid per level"), Heatmap->GetLevelLayers().Num(), FDensityHeatmapSettings::MaxLevels);

	FDensityHeatmapSettings Defaults;
	Heatmap->ApplySettings(Defaults);
	TestTrue(TEXT("Back to the defaults"), Heatmap->GetSettings() == Defaults);
	TestEqual(TEXT("One grid"), Heatmap->GetLevelLayers().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushDensityAreaObject, "CrowdCrush.Heatmap.AreaTypes.DensityAreaInLayout", CC_TEST_FLAGS)
bool FCrowdCrushDensityAreaObject::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UHeatmapLayoutSubsystem* HeatmapLayout = TestWorld.World->GetSubsystem<UHeatmapLayoutSubsystem>();
	if (!TestNotNull(TEXT("Layout system"), Layout) || !TestNotNull(TEXT("Heatmap layout subsystem"), HeatmapLayout)) return false;

	const int32 AreaType = Layout->GetDensityAreaType();
	if (!TestTrue(TEXT("Density Area type"), AreaType != INDEX_NONE && Layout->FindObjectType(TEXT("Density Area")) == AreaType)) return false;
	TestTrue(TEXT("It can be placed"), Layout->IsPlaceableType(AreaType));

	// Placed standing on the floor (its pivot is its middle), queuing by default
	ADensityArea* Area = Cast<ADensityArea>(Layout->SpawnObject(AreaType, FVector(1000, 0, 0)));
	if (!TestNotNull(TEXT("Placed"), Area)) return false;
	TestEqual(TEXT("Stands on the floor"), Area->GetActorLocation().Z, Area->GetHalfHeight(), 0.1);
	TestEqual(TEXT("Base height"), ULayoutEditorSystem::GetPivotHeightAboveBase(*Area), Area->GetHalfHeight(), 0.1);
	TestTrue(TEXT("Queuing by default"), Area->AreaType == EFruinAreaType::Queuing);

	// Clickable for the layout editor's own trace only: Visibility traces (placing, the crowd audio's probes) pass through
	const FVector Above(1000, 0, 1000), Below(1000, 0, -1000);
	FHitResult Hit;
	const bool bVisibilityHit = TestWorld.World->LineTraceSingleByChannel(Hit, Above, Below, ECC_Visibility);
	TestFalse(TEXT("A Visibility trace passes through it"), bVisibilityHit && Hit.GetActor() == Area);
	TestTrue(TEXT("A trace against its box finds it"), Area->GetBox()->LineTraceComponent(Hit, Above, Below, FCollisionQueryParams()));

	// An escalator before it in the layout, and the area over it: escalator boxes first, so the area wins
	ACrowdEscalator* Escalator = Cast<ACrowdEscalator>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Escalator (2 lanes)")), FVector(-1000, 0, 0)));
	if (!TestNotNull(TEXT("Escalator placed"), Escalator)) return false;
	TArray<FDensityAreaBox> Boxes = HeatmapLayout->CollectAreaBoxes();
	if (TestEqual(TEXT("Escalator and area"), Boxes.Num(), 2)) {
		TestTrue(TEXT("The escalator first, a stairway"), Boxes[0].Type == EFruinAreaType::Stairway);
		TestTrue(TEXT("Over its walkway"), Boxes[0].ContainsAcross(Escalator->GetBox()->GetComponentLocation()));
		TestTrue(TEXT("The Density Area after it"), Boxes[1].Type == EFruinAreaType::Queuing && Boxes[1].ContainsAcross(FVector(1000, 0, 0)));
	}

	// Undo / copy / replay photo: read, put back, through a replay file (format 3 keeps the default)
	Area->SetAreaType(EFruinAreaType::Stairway);
	FLayoutObjectState Photo;
	Photo.Refresh(*Area);
	TestTrue(TEXT("Photo has its kind"), Photo.DensityAreaType == EFruinAreaType::Stairway);
	Area->SetAreaType(EFruinAreaType::Walkway);
	TestTrue(TEXT("A change shows in the photo"), Photo.Refresh(*Area));
	Photo.DensityAreaType = EFruinAreaType::Stairway;
	Photo.ApplyTo(*Area);
	TestTrue(TEXT("Undo puts it back"), Area->AreaType == EFruinAreaType::Stairway);
	FLayoutObjectState Other = Photo;
	Other.DensityAreaType = EFruinAreaType::Queuing;
	TestFalse(TEXT("Photos with another kind differ"), Other == Photo);

	auto RoundTrip = [&Photo](int32 FileVersion) {
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		FLayoutObjectState Saved = Photo;
		Saved.Serialize(Writer, FileVersion);
		FMemoryReader Reader(Bytes);
		FLayoutObjectState Read;
		Read.Serialize(Reader, FileVersion);
		return Read;
	};
	TestTrue(TEXT("Replay file keeps it"), RoundTrip(FLayoutReplayTrack::Version).DensityAreaType == EFruinAreaType::Stairway);
	TestTrue(TEXT("Format 3 file: the default"), RoundTrip(3).DensityAreaType == EFruinAreaType::Queuing);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHeatmapLayoutSaveLoad, "CrowdCrush.Heatmap.Settings.SavedWithLayout", CC_TEST_FLAGS)
bool FCrowdCrushHeatmapLayoutSaveLoad::RunTest(const FString& Parameters) {
	using namespace HeatmapLevelTestUtil;
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UHeatmapLayoutSubsystem* HeatmapLayout = TestWorld.World->GetSubsystem<UHeatmapLayoutSubsystem>();
	if (!TestNotNull(TEXT("Layout system"), Layout) || !TestNotNull(TEXT("Heatmap layout subsystem"), HeatmapLayout)) return false;
	ADensityHeatmap* Heatmap = SpawnHeatmap(*TestWorld.World);
	if (!TestNotNull(TEXT("Heatmap spawned"), Heatmap)) return false;
	FTempLayoutFolder Folder;

	// Settings edited in the panel reach every heatmap; levels set by hand stop detection
	TestTrue(TEXT("Levels found automatically at first"), HeatmapLayout->AreLevelsAuto());
	FDensityHeatmapSettings Settings = HeatmapLayout->GetSettings();
	Settings.Scales.Queuing.D = 2.f;
	Settings.Levels = TwoLevels();
	Settings.Levels[1].Name = TEXT("Platform");
	Settings.ColorScale = EHeatmapColorScale::Gradient;
	Settings.CellSize = 50.f;
	HeatmapLayout->SetSettings(Settings);
	TestFalse(TEXT("Levels added by hand: not automatic"), HeatmapLayout->AreLevelsAuto());
	TestTrue(TEXT("The heatmap has them"), Heatmap->GetSettings() == HeatmapLayout->GetSettings());

	// Renaming or hiding a level doesn't stop detection
	HeatmapLayout->ApplyLayoutSettings(HeatmapLayout->GetSettings(), true);
	Settings = HeatmapLayout->GetSettings();
	Settings.Levels[0].Name = TEXT("Concourse");
	Settings.Levels[0].bVisible = false;
	HeatmapLayout->SetSettings(Settings);
	TestTrue(TEXT("Renamed and hidden: still automatic"), HeatmapLayout->AreLevelsAuto());
	Settings.Levels[0].FloorZ = 20.f;
	HeatmapLayout->SetSettings(Settings);
	TestFalse(TEXT("Moved: set by hand"), HeatmapLayout->AreLevelsAuto());

	ADensityArea* Area = Cast<ADensityArea>(Layout->SpawnObject(Layout->GetDensityAreaType(), FVector(500, 0, 0)));
	if (!TestNotNull(TEXT("Density Area placed"), Area)) return false;
	Area->SetAreaType(EFruinAreaType::Stairway);
	Area->SetActorScale3D(FVector(3, 4, 1.5));
	const FDensityHeatmapSettings Saved = HeatmapLayout->GetSettings();

	FString Message;
	if (!TestTrue(TEXT("Save"), FLayoutSaveLoad::Save(*Layout, TEXT("CrowdCrushTest_Heatmap"), Message))) return false;

	// Everything changed after saving comes back on load
	HeatmapLayout->ApplyLayoutSettings(FDensityHeatmapSettings(), true);
	Layout->DeleteAllObjects();
	if (!TestTrue(TEXT("Load"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_Heatmap"), Message))) return false;
	TestTrue(TEXT("Settings back"), HeatmapLayout->GetSettings() == Saved);
	TestFalse(TEXT("Levels set by hand still"), HeatmapLayout->AreLevelsAuto());
	TestTrue(TEXT("The heatmap has them"), Heatmap->GetSettings() == Saved);
	ADensityArea* Loaded = Cast<ADensityArea>(CrowdCrushTests::FindOnlyObjectOfType(*Layout, Layout->GetDensityAreaType()));
	if (TestNotNull(TEXT("Density Area back"), Loaded)) {
		TestTrue(TEXT("Its kind"), Loaded->AreaType == EFruinAreaType::Stairway);
		TestTrue(TEXT("Its size"), Loaded->GetActorScale3D().Equals(FVector(3, 4, 1.5), 0.001));
	}

	// A file from before version 13 has no heatmap settings: the defaults, levels found automatically
	FFileHelper::SaveStringToFile(TEXT(R"({"Version":12,"Objects":[]})"), *(FLayoutSaveLoad::GetLayoutDirectory() / TEXT("CrowdCrushTest_Old.json")));
	if (TestTrue(TEXT("Old file loads"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_Old"), Message))) {
		TestTrue(TEXT("Default settings"), HeatmapLayout->GetSettings() == FDensityHeatmapSettings());
		TestTrue(TEXT("Levels automatic"), HeatmapLayout->AreLevelsAuto());
	}
	return true;
}

#endif
