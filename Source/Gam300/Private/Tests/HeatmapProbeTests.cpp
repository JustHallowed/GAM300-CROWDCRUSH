// Automation tests for the density probe (CrowdHeatmap): it measures the same as the heatmap, the congestion breach
// scanner, the Fruin levels, cell lookup and the peak's height, a moved heatmap. Run with the other CrowdCrush tests (see CrowdCrushTests.cpp).

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdHeatmapSettings.h"
#include "DensityHeatmap.h"
#include "DensityProbe.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHeatmapProbeMatches, "CrowdCrush.Heatmap.Probe.MatchesHeatmap", CC_TEST_FLAGS)
bool FCrowdCrushHeatmapProbeMatches::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ADensityHeatmap* Heatmap = TestWorld.World->SpawnActor<ADensityHeatmap>(FVector::ZeroVector, FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("Heatmap spawned"), Heatmap)) return false;

	// An area away from the origin, not a whole number of cells wide (cells are stretched), and its grid made again
	Heatmap->SetArea(FVector(3000, -2000, 200), FVector(1030, 770, 400));

	// A cluster of 6 around (3420, -1850), a pair elsewhere, some on cell borders, one outside the box
	const TArray<FVector> Positions = {
		FVector(3420, -1850, 0), FVector(3430, -1840, 0), FVector(3410, -1860, 0),
		FVector(3440, -1855, 0), FVector(3400, -1845, 0), FVector(3425, -1830, 0),
		FVector(2300, -1500, 0), FVector(2350, -1520, 0),
		FVector(3000, -2000, 0), FVector(50000, 0, 0)
	};
	Heatmap->Mode = EHeatmapMode::Live;
	Heatmap->AddRecordedSample(Positions, 0.0);
	Heatmap->RefreshDisplay();

	FDensityProbe Probe = FDensityProbe::FromHeatmap(*Heatmap);
	if (!TestTrue(TEXT("Probe configured from the heatmap"), Probe.IsConfigured())) return false;
	const FDensityProbeResult Result = Probe.Measure(Positions);

	TestEqual(TEXT("Same peak as the heatmap"), Result.PeakDensity, Heatmap->GetPeakDensity(), 0.0001f);
	TestTrue(TEXT("The cluster makes a peak"), Result.PeakDensity > 1.f);
	for (const FVector& Position : Positions) {
		TestEqual(*FString::Printf(TEXT("Same density at %s"), *Position.ToString()),
			Probe.GetDensityAt(Position), Heatmap->GetDensityAt(Position), 0.0001f);
	}
	TestEqual(TEXT("Outside the box reads 0"), Probe.GetDensityAt(FVector(50000, 0, 0)), 0.f);
	TestEqual(TEXT("One value per cell"), Probe.GetDensities().Num(), Probe.GetGridX() * Probe.GetGridY());

	// The peak is the cell under the cluster, at the cluster's height
	TestTrue(TEXT("Peak location near the cluster"), FVector::Dist2D(Result.PeakLocation, FVector(3420, -1850, 0)) < Probe.GetCellSize());
	TestEqual(TEXT("Peak location at the agents' height"), Result.PeakLocation.Z, 0.0, 0.01);

	// Nobody: no peak
	const FDensityProbeResult Empty = Probe.Measure({});
	TestEqual(TEXT("Empty peak"), Empty.PeakDensity, 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHeatmapProbeBreaches, "CrowdCrush.Heatmap.Probe.BreachScanner", CC_TEST_FLAGS)
bool FCrowdCrushHeatmapProbeBreaches::RunTest(const FString& Parameters) {
	// Samples every 0.5 s, peaks listed per sample
	auto MakeSamples = [](TConstArrayView<float> Peaks) {
		TArray<FDensitySample> Samples;
		for (int32 i = 0; i < Peaks.Num(); ++i) {
			FDensitySample& Sample = Samples.AddDefaulted_GetRef();
			Sample.Time = i * 0.5;
			Sample.Peak = Peaks[i];
			Sample.Density = Peaks[i] * 2.f;	// Carried along with the peak (the worst cell's density)
			Sample.AreaType = i % 2 ? EFruinAreaType::Queuing : EFruinAreaType::Walkway;
			Sample.Location = FVector(i * 100.0, 0, 0);
		}
		return Samples;
	};
	constexpr float Threshold = 1.f;

	// Nothing at or above the threshold
	TestEqual(TEXT("No breach under the threshold"), FDensityBreachScanner::Scan(MakeSamples({ 0.2f, 0.9f, 0.99f, 0.5f }), Threshold, 0.f, 0.f).Num(), 0);
	TestEqual(TEXT("No samples, no breach"), FDensityBreachScanner::Scan({}, Threshold, 0.f, 0.f).Num(), 0);

	// 0.5 s above (1.0 to 1.5) is dropped by a 1 s minimum, 1.5 s above (3.0 to 4.5) is kept; peak = its highest sample
	{
		const TArray<FDensitySample> Samples = MakeSamples({ 0.f, 0.f, 1.2f, 0.f, 0.f, 0.f, 1.1f, 1.8f, 1.3f, 0.5f });
		const TArray<FDensityBreach> Breaches = FDensityBreachScanner::Scan(Samples, Threshold, 1.f, 0.f);
		if (TestEqual(TEXT("Short run dropped"), Breaches.Num(), 1)) {
			TestEqual(TEXT("Starts at its first sample above"), Breaches[0].Start, 3.0);
			TestEqual(TEXT("Ends at the first sample below"), Breaches[0].End, 4.5);
			TestEqual(TEXT("Peak"), Breaches[0].Peak, 1.8f);
			TestEqual(TEXT("The peak sample's density with it"), Breaches[0].PeakDensity, 3.6f);
			TestTrue(TEXT("and its kind of area (sample 7)"), Breaches[0].PeakAreaType == EFruinAreaType::Queuing);
			TestEqual(TEXT("Peak time"), Breaches[0].PeakTime, 3.5);
			TestEqual(TEXT("Peak location"), Breaches[0].PeakLocation, FVector(700, 0, 0));
		}
		TestEqual(TEXT("With no minimum both count"), FDensityBreachScanner::Scan(Samples, Threshold, 0.f, 0.f).Num(), 2);
	}

	// Two runs 1.0 to 1.5 and 2.0 to 2.5 with a 0.5 s gap: joined by a 1 s merge gap (and then long enough), apart otherwise
	{
		const TArray<FDensitySample> Samples = MakeSamples({ 0.f, 0.f, 1.5f, 0.f, 2.5f, 0.f });
		const TArray<FDensityBreach> Joined = FDensityBreachScanner::Scan(Samples, Threshold, 1.f, 1.f);
		if (TestEqual(TEXT("Runs with a short gap joined"), Joined.Num(), 1)) {
			TestEqual(TEXT("Joined start"), Joined[0].Start, 1.0);
			TestEqual(TEXT("Joined end"), Joined[0].End, 2.5);
			TestEqual(TEXT("Joined peak is the higher run's"), Joined[0].Peak, 2.5f);
			TestEqual(TEXT("Joined keeps the higher run's density"), Joined[0].PeakDensity, 5.f);
			TestEqual(TEXT("Joined peak time"), Joined[0].PeakTime, 2.0);
		}
		TestEqual(TEXT("Without merging both are too short"), FDensityBreachScanner::Scan(Samples, Threshold, 1.f, 0.f).Num(), 0);
		TestEqual(TEXT("Gap not shorter than the merge gap: apart"), FDensityBreachScanner::Scan(Samples, Threshold, 0.f, 0.5f).Num(), 2);
	}

	// A run still open at the last sample counts, ending there; exactly the threshold counts as above
	{
		const TArray<FDensityBreach> Open = FDensityBreachScanner::Scan(MakeSamples({ 0.f, 1.f, 1.4f, 1.2f, 1.1f }), Threshold, 1.f, 0.f);
		if (TestEqual(TEXT("Open run counts"), Open.Num(), 1)) {
			TestEqual(TEXT("Open run start"), Open[0].Start, 0.5);
			TestEqual(TEXT("Open run ends at the last sample"), Open[0].End, 2.0);
			TestEqual(TEXT("Open run peak"), Open[0].Peak, 1.4f);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHeatmapProbeFruin, "CrowdCrush.Heatmap.Probe.FruinLevels", CC_TEST_FLAGS)
bool FCrowdCrushHeatmapProbeFruin::RunTest(const FString& Parameters) {
	// Levels compared as strings, so a failure prints the letters
	auto L = [](TCHAR Level) { return FString::Chr(Level); };
	TestEqual(TEXT("Empty is A"), L(FruinLOS::GetLevel(0.f)), L('A'));
	TestEqual(TEXT("Just under B"), L(FruinLOS::GetLevel(0.30f)), L('A'));
	TestEqual(TEXT("Jammed is F"), L(FruinLOS::GetLevel(5.f)), L('F'));
	TestEqual(TEXT("Heatmap forwards to it"), L(ADensityHeatmap::GetFruinLevel(1.5f)), L(FruinLOS::GetLevel(1.5f)));

	// Each level's minimum density is in that level, and just under it is the level below
	const TCHAR Levels[] = { TEXT('A'), TEXT('B'), TEXT('C'), TEXT('D'), TEXT('E'), TEXT('F') };
	for (int32 i = 0; i < int32(UE_ARRAY_COUNT(Levels)); ++i) {
		const float Min = FruinLOS::GetMinDensity(Levels[i]);
		TestEqual(*FString::Printf(TEXT("Minimum of %c is in %c"), Levels[i], Levels[i]), L(FruinLOS::GetLevel(Min)), L(Levels[i]));
		if (i > 0) {
			TestEqual(*FString::Printf(TEXT("Just under %c"), Levels[i]), L(FruinLOS::GetLevel(Min - 0.001f)), L(Levels[i - 1]));
		}
	}
	TestEqual(TEXT("E starts at 1.08"), FruinLOS::GetMinDensity(TEXT('E')), 1.08f);
	TestEqual(TEXT("Unknown level"), FruinLOS::GetMinDensity(TEXT('X')), 0.f);

	// Congestion settings' thresholds: levels as FFruinScale::GetLevelValue counts them
	TestEqual(TEXT("Congestion D"), GetCongestionThreshold(ECongestionLevel::D), 3.f);
	TestEqual(TEXT("Congestion E"), GetCongestionThreshold(ECongestionLevel::E), 4.f);
	TestEqual(TEXT("Congestion F"), GetCongestionThreshold(ECongestionLevel::F), 5.f);
	TestEqual(TEXT("Congestion off is never reached"), GetCongestionThreshold(ECongestionLevel::Off), TNumericLimits<float>::Max());
	TestEqual(TEXT("Congestion letter"), L(GetCongestionLetter(ECongestionLevel::E)), L('E'));
	TestEqual(TEXT("Congestion name Off"), GetCongestionLevelName(ECongestionLevel::Off), FString(TEXT("Off")));
	TestEqual(TEXT("Congestion name D"), GetCongestionLevelName(ECongestionLevel::D), FString(TEXT("D")));
	TestEqual(TEXT("Congestion name E"), GetCongestionLevelName(ECongestionLevel::E), FString(TEXT("E")));
	TestEqual(TEXT("Congestion name F"), GetCongestionLevelName(ECongestionLevel::F), FString(TEXT("F")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHeatmapProbeCells, "CrowdCrush.Heatmap.Probe.CellIndexAndPeakHeight", CC_TEST_FLAGS)
bool FCrowdCrushHeatmapProbeCells::RunTest(const FString& Parameters) {
	FDensityProbe Unconfigured;
	TestEqual(TEXT("No cell before Configure"), Unconfigured.GetCellIndex(FVector::ZeroVector), int32(INDEX_NONE));

	// A 10 x 10 grid of 1 m cells over (-500..500), and much taller than a floor (Z -1000..1000)
	FDensityProbe Probe;
	Probe.Configure(FTransform::Identity, FVector(500, 500, 1000), 100.f);
	if (!TestEqual(TEXT("10 cells across"), Probe.GetGridX(), 10)) return false;

	// Cell (5, 5) spans 0..100 on X and Y
	TestEqual(TEXT("Cell of its centre"), Probe.GetCellIndex(FVector(50, 50, 0)), 5 * 10 + 5);
	TestEqual(TEXT("Cell of a corner of the box"), Probe.GetCellIndex(FVector(-499, -499, 0)), 0);
	TestEqual(TEXT("Cell of the far corner"), Probe.GetCellIndex(FVector(499, 499, 0)), 99);
	TestEqual(TEXT("Outside across the floor"), Probe.GetCellIndex(FVector(5000, 0, 0)), int32(INDEX_NONE));
	TestEqual(TEXT("Outside above the box"), Probe.GetCellIndex(FVector(50, 50, 5000)), int32(INDEX_NONE));

	// Four agents just past the diagonal corners of cell (5, 5) at Z 120: none is nearest to the cell, but each puts
	// a quarter of its weight in it, so it is the peak; one more agent far away and high up doesn't count
	const TArray<FVector> Positions = {
		FVector(-1, -1, 120), FVector(101, -1, 120), FVector(-1, 101, 120), FVector(101, 101, 120),
		FVector(-400, -400, 900)
	};
	const FDensityProbeResult Result = Probe.Measure(Positions);
	TestTrue(TEXT("A peak"), Result.PeakDensity > 0.f);
	TestEqual(TEXT("Peak in cell (5, 5)"), Probe.GetCellIndex(Result.PeakLocation), 5 * 10 + 5);
	TestEqual(TEXT("Peak at the cell's centre on X"), Result.PeakLocation.X, 50.0, 0.01);
	TestEqual(TEXT("Peak at the cell's centre on Y"), Result.PeakLocation.Y, 50.0, 0.01);
	TestEqual(TEXT("Peak at the height of the agents around it, not the box's centre"), Result.PeakLocation.Z, 120.0, 0.01);

	// Nobody: no peak, no location
	const FDensityProbeResult Empty = Probe.Measure({});
	TestEqual(TEXT("Empty peak location"), Empty.PeakLocation, FVector::ZeroVector);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHeatmapMoved, "CrowdCrush.Heatmap.Probe.MovedHeatmapMeasuresWhereItIs", CC_TEST_FLAGS)
bool FCrowdCrushHeatmapMoved::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ADensityHeatmap* Heatmap = TestWorld.World->SpawnActor<ADensityHeatmap>(FVector::ZeroVector, FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("Heatmap spawned"), Heatmap)) return false;
	Heatmap->SetArea(FVector::ZeroVector, FVector(500, 500, 200));
	Heatmap->Mode = EHeatmapMode::Live;

	// Moved without SetArea: the grid it set up in SetArea is still at the origin
	const FVector NewCentre(10000, 4000, 0);
	Heatmap->SetActorLocation(NewCentre);

	// Four agents on the centre of one 1 m cell of the moved area: 4 people/m^2 there
	const FVector CellCentre = NewCentre + FVector(50, 50, 0);
	const TArray<FVector> Positions = { CellCentre, CellCentre, CellCentre, CellCentre };
	Heatmap->AddRecordedSample(Positions, 0.0);
	Heatmap->RefreshDisplay();

	TestEqual(TEXT("Agents at the new place are counted"), Heatmap->GetPeakDensity(), 4.f, 0.001f);
	TestEqual(TEXT("Density read at the new place"), Heatmap->GetDensityAt(CellCentre), 4.f, 0.001f);
	TestEqual(TEXT("Nothing at the old place"), Heatmap->GetDensityAt(FVector::ZeroVector), 0.f);

	FDensityProbe Probe = FDensityProbe::FromHeatmap(*Heatmap);
	TestEqual(TEXT("Same as a probe on the moved area"), Probe.Measure(Positions).PeakDensity, Heatmap->GetPeakDensity(), 0.0001f);
	return true;
}

#endif
