// Automation tests for the open-floor crowd density (CrowdSim): the floors a height falls in, the processor that counts real Mass
// agents, and a profile of what counting costs and what a path search pays per step. Times go to the log (grep "DensityPerf").
// Run with the other CrowdCrush tests (see CrowdCrushTests.cpp).

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdAgentFragment.h"
#include "CrowdDensityField.h"
#include "CrowdDensityProcessor.h"
#include "CrowdDensitySubsystem.h"
#include "CrowdLaneSettings.h"
#include "CrowdLaneTuning.h"
#include "CrowdRouteChoice.h"
#include "CrowdRoutePreference.h"
#include "HAL/PlatformTime.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassExecutor.h"
#include "MassProcessingContext.h"

DEFINE_LOG_CATEGORY_STATIC(LogDensityPerf, Log, All);

namespace CrowdDensityTests {
	constexpr float CellCm{ 200.f };
	constexpr float FloorCm{ 300.f };

	// Agents spread over a 300 m x 300 m floor, as in the layout editor's empty station level
	TArray<FVector> Crowd(int32 Count) {
		FRandomStream Random(7);
		TArray<FVector> Positions;
		Positions.Reserve(Count);
		for (int32 i{}; i < Count; ++i) Positions.Add(FVector(Random.FRandRange(0.f, 30000.f), Random.FRandRange(0.f, 30000.f), 0.));
		return Positions;
	}

	double Milliseconds(double Start) { return (FPlatformTime::Seconds() - Start) * 1000.; }
}

// Floors are centred on multiples of their height: an agent and a navmesh polygon a few cm either side of the ground (or of a
// platform) are on the same floor
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesDensityFloors, "CrowdCrush.Routes.DensityFloors", CC_TEST_FLAGS)
bool FCrowdCrushRoutesDensityFloors::RunTest(const FString& Parameters) {
	for (const double Floor : { 0., 300., 600., -300. }) {
		TArray<FVector> One;
		One.Add(FVector(1000., 1000., Floor + 0.5));
		const TSharedRef<FCrowdDensityField> Field = FCrowdDensityField::Build(One, 200.f, 300.f);
		for (const double Offset : { -20., -1., 0., 1., 20., 100. }) {
			TestTrue(*FString::Printf(TEXT("An agent at %.1f is found at %.1f on its floor"), Floor + 0.5, Floor + Offset), Field->DensityAt(FVector(1000., 1000., Floor + Offset)) > 0.f);
		}
		// The next floor up or down is another crowd
		TestEqual(TEXT("Not on the floor above"), Field->DensityAt(FVector(1000., 1000., Floor + 300.)), 0.f);
		TestEqual(TEXT("Not on the floor below"), Field->DensityAt(FVector(1000., 1000., Floor - 300.)), 0.f);
	}
	return true;
}

// The real processor on real Mass entities: the field it publishes holds every agent, once, in people per m2; it counts again
// only after its sample time, and nobody counted means no crowd
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesDensityProcessor, "CrowdCrush.Routes.DensityProcessor", CC_TEST_FLAGS)
bool FCrowdCrushRoutesDensityProcessor::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	UMassEntitySubsystem* MassSubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	UCrowdDensitySubsystem* Density = World->GetSubsystem<UCrowdDensitySubsystem>();
	if (!TestNotNull(TEXT("Mass entity subsystem"), MassSubsystem) || !TestNotNull(TEXT("Density subsystem"), Density)) return false;
	const FCrowdRouteChoiceTuning& Tuning = UCrowdLaneSettings::Get().RouteChoice;

	FMassEntityManager& Entities = MassSubsystem->GetMutableEntityManager();
	const FMassArchetypeHandle Archetype = Entities.CreateArchetype(TArray<const UScriptStruct*>{
		FTransformFragment::StaticStruct(), FCrowdAgentFragment::StaticStruct() });
	TArray<FMassEntityHandle> Agents;
	for (int32 i{}; i < 10; ++i) {
		const FMassEntityHandle Agent = Entities.CreateEntity(Archetype);
		Entities.GetFragmentDataChecked<FTransformFragment>(Agent).GetMutableTransform().SetLocation(FVector(1000. + 10. * i, 1000., 0.));
		Agents.Add(Agent);
	}

	UCrowdDensityProcessor* Processor = NewObject<UCrowdDensityProcessor>(World);
	Processor->CallInitialize(World, Entities.AsShared());
	TArray<UMassProcessor*> Processors;
	Processors.Add(Processor);
	const auto Count = [&]() {
		UE::Mass::FProcessingContext Context(Entities, 0.1f);
		UE::Mass::Executor::RunProcessorsView(Processors, Context);
	};

	Count();
	const TSharedPtr<const FCrowdDensityField> Field = Density->GetField(1e9);
	if (!TestTrue(TEXT("The processor published a field"), Field.IsValid())) return false;
	// Each agent adds one person, spread over cells, so the cells' people per m2 times a cell's area add up to the agents
	double People{};
	for (const TPair<FIntVector, float>& Cell : Field->People) People += double(Cell.Value) * FMath::Square(Field->CellCm * 0.01);
	TestTrue(*FString::Printf(TEXT("The field holds the ten agents (%.3f)"), People), FMath::IsNearlyEqual(People, 10., 1e-3));
	TestTrue(TEXT("The cells and floor are the tuning's"), Field->CellCm == Tuning.DensityCellCm && Field->FloorHeightCm == Tuning.DensityFloorHeightCm);
	TestTrue(TEXT("The crowd is found where it stands"), Field->DensityAt(FVector(1040., 1000., 0.)) > 0.f);

	// Counting again before the sample time has passed changes nothing: the same field
	Entities.GetFragmentDataChecked<FTransformFragment>(Agents[0]).GetMutableTransform().SetLocation(FVector(20000., 20000., 0.));
	Count();
	TestTrue(TEXT("Within the sample time: the same field"), Density->GetField(1e9) == Field);

	// Nobody counted: no crowd
	for (const FMassEntityHandle Agent : Agents) Entities.DestroyEntity(Agent);
	Density->Clear();
	TestTrue(TEXT("Cleared: no crowd"), Density->GetField(1e9) == nullptr);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesDensityPerformance, "CrowdCrush.Routes.DensityPerformance", CC_TEST_FLAGS)
bool FCrowdCrushRoutesDensityPerformance::RunTest(const FString& Parameters) {
	using namespace CrowdDensityTests;

	// What counting the crowd costs, once every DensitySampleSeconds (the best of five: the first run pays for the allocator)
	for (const int32 Count : { 1000, 10000, 50000 }) {
		const TArray<FVector> Positions{ Crowd(Count) };
		double Ms{ 1e9 };
		TSharedPtr<FCrowdDensityField> Field;
		for (int32 Run{}; Run < 5; ++Run) {
			const double Start{ FPlatformTime::Seconds() };
			Field = FCrowdDensityField::Build(Positions, CellCm, FloorCm);
			Ms = FMath::Min(Ms, Milliseconds(Start));
		}
		UE_LOG(LogDensityPerf, Display, TEXT("DensityPerf count %6d agents: %7.3f ms (%d cells)"), Count, Ms, Field->People.Num());
		TestTrue(*FString::Printf(TEXT("%d agents: a sample costs under 50 ms (%.2f ms)"), Count, Ms), Ms < 50.);
	}

	// What a path search pays per step: the field's lookup, and the step's cost. A search looks at a few thousand steps
	{
		const TSharedRef<FCrowdDensityField> Field{ FCrowdDensityField::Build(Crowd(10000), CellCm, FloorCm) };
		const TArray<FVector> Probes{ Crowd(4096) };
		constexpr int32 Lookups{ 2000000 };
		float Sum{};
		double Start{ FPlatformTime::Seconds() };
		for (int32 i{}; i < Lookups; ++i) Sum += Field->DensityAt(Probes[i & 4095]);
		const double LookupNs{ Milliseconds(Start) * 1e6 / Lookups };

		const FCrowdRouteChoiceTuning Tuning;
		const FCrowdRoutePreference Preference{ FCrowdRoutePreference::Default() };
		CrowdRouteChoice::FStep Step;
		Step.LengthCm = 150.f;
		Start = FPlatformTime::Seconds();
		double Cost{};
		for (int32 i{}; i < Lookups; ++i) {
			Step.DensityPerM2 = float(i & 7);
			Cost += CrowdRouteChoice::StepCost(Step, true, Preference, Tuning).Time;
		}
		const double StepNs{ Milliseconds(Start) * 1e6 / Lookups };
		UE_LOG(LogDensityPerf, Display, TEXT("DensityPerf per step: field lookup %.1f ns, step cost with density %.1f ns (checksums %.1f %.1f)"), LookupNs, StepNs, Sum, Cost);
		TestTrue(*FString::Printf(TEXT("A field lookup is under 1 us (%.1f ns)"), LookupNs), LookupNs < 1000.);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
