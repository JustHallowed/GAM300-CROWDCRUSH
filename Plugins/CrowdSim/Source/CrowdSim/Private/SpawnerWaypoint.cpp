// Fill out your copyright notice in the Description page of Project Settings.


#include "SpawnerWaypoint.h"
#include "CrowdAvoidanceBody.h"
#include "MassEntitySubsystem.h"
#include "MassEntityManager.h"
#include "MassEntityView.h"
#include "MassSpawnerSubsystem.h"
#include "MassRepresentationFragments.h"
#include "MassActorSubsystem.h"
#include "MassNavigationFragments.h"
#include "NavigationSystem.h"
#include "ControllerStorageFragment.h"
#include "ControllerIndexFragment.h"
#include "CrowdAgentFragment.h"
#include "Components/StaticMeshComponent.h"
#include "ControllerEndFragment.h"
#include "ControllerFloorFragment.h"
#include "CrowdSpawnerMarker.h"
#include "CrowdPersonalityLibrary.h"
#include "CrowdPersonalityProfile.h"
#include "CrowdSimulationSubsystem.h"
#include "MassMovementFragments.h"
#include "UObject/CoreRedirects.h"

// Sets default values
ASpawnerWaypoint::ASpawnerWaypoint()
{
 	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = true;
	// After Mass's processing phases: creating entities while Mass processes asserts (crashed the .exe). Same as ADensityHeatmap.
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	// Movable so the gizmo can move the spawner while playing
	USceneComponent* root{ CreateDefaultSubobject<USceneComponent>(TEXT("Root")) };
	root->SetMobility(EComponentMobility::Movable);
	SetRootComponent(root);

	marker = CrowdSpawnerMarker::CreateMarker(*this, root);
}

void ASpawnerWaypoint::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	CrowdSpawnerMarker::ApplyTint(*marker);
}

// Called when the game starts or when spawned (registers in UWaypointHandlerSubsystem, see ABaseWaypoint)
void ASpawnerWaypoint::BeginPlay()
{
	Super::BeginPlay();

	CrowdSpawnerMarker::ApplyTint(*marker);
	// A layout sets the area before BeginPlay; the Blueprint only redraws on Tick, which doesn't run while paused
	UpdateSpawnAreaDisplay();

	spawnRandom.Initialize(FMath::Rand32());

	// A level's spawner holds a PP_* asset: use the shared copy of it, so edits in the Personalities window reach it
	if (personality && !personality->IsLibraryCopy()) {
		UCrowdPersonalityLibrary* Library{ UCrowdPersonalityLibrary::Get(this) };
		if (Library) {
			// Its copy, or what that copy's deletion gave its spawners; the asset itself if it never had a copy
			bool bDeleted = false;
			personality = Library->ResolveAsset(FSoftObjectPath(personality), bDeleted, /*bAllowAsset*/ true);
		}
	}

	// Spawners placed at runtime have no level settings: use the project's crowd agent
	if (!entityConfig) {
		entityConfig = LoadObject<UMassEntityConfigAsset>(nullptr, CrowdSpawnerMarker::DefaultEntityConfigPath);
	}
}

void ASpawnerWaypoint::AddWalkStep()
{
	FControllerEntry step;
	step.Fragment.InitializeAs<FControllerFloorFragment>();
	step.Mode = EControllerNameMode::NAME;

	const bool bEndsWithEnd{ !controllers.IsEmpty() && controllers.Last().IsStep<FControllerEndFragment>() };
	controllers.Insert(MoveTemp(step), bEndsWithEnd ? controllers.Num() - 1 : controllers.Num());
}



void ASpawnerWaypoint::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// Deleted while playing: take its agents with it. When the whole world ends Mass cleans them up itself.
	if (EndPlayReason == EEndPlayReason::Destroyed) {
		DestroyAgents();
	}

	Super::EndPlay(EndPlayReason);
}

// Called every frame
void ASpawnerWaypoint::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	// Paused by the user: no spawning, and the timer waits too
	if (bSpawningPaused)  return;
	// Held for the whole simulation (the crowd replay brings agents in from a recording)
	const UCrowdSimulationSubsystem* simulation{ GetWorld()->GetSubsystem<UCrowdSimulationSubsystem>() };
	if (simulation && simulation->IsSpawningHeld())  return;

	const UMassEntitySubsystem* entitySubsystem{ GetWorld()->GetSubsystem<UMassEntitySubsystem>() };
	const bool bMassProcessing{ entitySubsystem && entitySubsystem->GetEntityManager().IsProcessing() };

	if (internalTimer <= currentSpawnDelay || bMassProcessing) {
		// not yet, or Mass is mid-phase (spawning now would assert): the timer keeps running, so it spawns on a later frame
	}
	else {

		SpawnAgent();

		// The next delay: spawnDelay, give or take up to spawnDelayVariance (never below MinSpawnDelay, or it would spawn every frame)
		internalTimer = internalTimer - currentSpawnDelay;
		currentSpawnDelay = FMath::Max(spawnDelay + spawnRandom.FRandRange(-spawnDelayVariance, spawnDelayVariance), MinSpawnDelay);
	}

	// if the spawn delay variable has been changed (e.g. in the layout editor), the current wait changes by as much
	if (oldSpawnDelay != spawnDelay) {
		currentSpawnDelay = FMath::Max(currentSpawnDelay - oldSpawnDelay + spawnDelay, FMath::Max(internalTimer, MinSpawnDelay));
		oldSpawnDelay = spawnDelay;
	}


	internalTimer += DeltaTime;
}

int32 ASpawnerWaypoint::GetAgentCount() const
{
	const UMassEntitySubsystem* entitySubsystem{ GetWorld() ? GetWorld()->GetSubsystem<UMassEntitySubsystem>() : nullptr };
	if (!entitySubsystem) return 0;

	const FMassEntityManager& entityManager{ entitySubsystem->GetEntityManager() };
	int32 count{};
	for (const FMassEntityHandle handle : spawnedAgents) {
		count += entityManager.IsEntityValid(handle);
	}
	return count;
}

void ASpawnerWaypoint::RestartSpawning()
{
	DestroyAgents();

	// As for a newly placed spawner: wait for spawndelay before spawning new agents
	internalTimer = 0.f;
	currentSpawnDelay = FMath::Max(spawnDelay, MinSpawnDelay);	//Wait spawnDelay before next spawn, but never below MinSpawnDelay
	oldSpawnDelay = spawnDelay;
	spawnRandom.Initialize(FMath::Rand32());
}

void ASpawnerWaypoint::AdoptAgents(TConstArrayView<FMassEntityHandle> agents)
{
	spawnedAgents.Append(agents.GetData(), agents.Num());
}

void ASpawnerWaypoint::SetSpawnTimerState(const FSpawnTimerState& state)
{
	internalTimer = FMath::Max(state.InternalTimer, 0.f);
	currentSpawnDelay = FMath::Max(state.CurrentSpawnDelay, MinSpawnDelay);
	// The delay already follows the current spawnDelay: Tick mustn't shift it again
	oldSpawnDelay = spawnDelay;
	if (state.bHasRandomSeed) {
		spawnRandom.Initialize(state.RandomSeed);
	}
}

void ASpawnerWaypoint::UpdateSpawnAreaDisplay()
{
	// Found by name: the bare C++ class has no such function and draws no area
	UFunction* update{ FindFunction(TEXT("UpdatePlaneScale")) };
	if (update && update->NumParms == 0) {
		ProcessEvent(update, nullptr);
	}
}

void ASpawnerWaypoint::DestroyAgents()
{
	UWorld* world{ GetWorld() };
	UMassSpawnerSubsystem* spawnerSubsystem{ world ? world->GetSubsystem<UMassSpawnerSubsystem>() : nullptr };
	if (!spawnerSubsystem) return;

	// Mass can't destroy entities while its processors are running (asserts). 
	// Only called from the game thread outside Mass's phases (layout editor, EndPlay), so this is just a safety net.
	FMassEntityManager& entityManager{ spawnerSubsystem->GetEntityManagerChecked() };
	if (entityManager.IsProcessing()) {
		UE_LOG(LogTemp, Warning, TEXT("SpawnerWaypoint: %s can't remove its agents while Mass is processing"), *GetActorNameOrLabel());
		return;
	}

	spawnedAgents.RemoveAll([&entityManager](const FMassEntityHandle handle) { return !entityManager.IsEntityValid(handle); });
	spawnerSubsystem->DestroyEntities(spawnedAgents);
	spawnedAgents.Reset();
}

void ASpawnerWaypoint::SpawnAgent()
{
	UWorld* world{ GetWorld() };

	UMassSpawnerSubsystem* spawnerSubsystem{ world->GetSubsystem<UMassSpawnerSubsystem>() };

	if (!spawnerSubsystem) return;

	if (!entityConfig) return;

	if (controllers.IsEmpty() || !controllers[0].Fragment.IsValid()) return;  // shouldnt be needed by right

	if (HasWalkWithoutTarget()) return;  // don't spawn agents as they will get stuck as no "destination" is set for them to walk to

	const FMassEntityTemplate& entityTemplate{ entityConfig->GetOrCreateEntityTemplate(*world) };

	TArray<FMassEntityHandle> entities;

	spawnerSubsystem->SpawnEntities(entityTemplate, batchCount, entities);

	FMassEntityManager& entityManager{ spawnerSubsystem->GetEntityManagerChecked() };

	// Agents that reached an End step are gone their handles aren't kept
	spawnedAgents.RemoveAll([&entityManager](const FMassEntityHandle handle) { return !entityManager.IsEntityValid(handle); });
	spawnedAgents.Append(entities);

	InitAgentSteps(entityManager, entities, controllers);

	float halfwid = spawnWidth * 50.f;
	float halflen = spawnLength * 50.f;

	for (FMassEntityHandle handle : entities) {
		FMassEntityView entityView{ FMassEntityView::TryMakeView(entityManager, handle) };
		if (!entityView.IsValid()) continue;

		// Each agent rolls its own personality from this spawner's profile (neutral values if none is assigned), and gets
		// its own random stream. All drawn from spawnRandom, so a replay's Run from Here spawns the same batches again
		if (FCrowdAgentFragment * crowd{ entityView.GetFragmentDataPtr<FCrowdAgentFragment>() }) {
			UCrowdPersonalityProfile* const profile{ PickPersonality(spawnRandom) };
			crowd->Personality = profile ? profile->Roll(spawnRandom) : FCrowdPersonality{};
			crowd->PersonalityProfile = profile;
			crowd->SeedRandom(int32(spawnRandom.GetUnsignedInt()));
			CrowdAvoidance::ApplyPersonalSpace(entityView, crowd->Personality, *world);
		}

		// Randomly setting spawnpoint based on spawn area width and length (two statements: argument order is unspecified)
		const double dispX = spawnRandom.FRandRange(-halflen, halflen);
		const double dispY = spawnRandom.FRandRange(-halfwid, halfwid);
		FVector disp = { dispX, dispY, 0 };

		// Turned and scaled with the spawner, like the area the Blueprint draws
		const FVector spawnPoint{ GetActorTransform().TransformPosition(disp) };
		const FTransform& current{ entityView.GetFragmentData<FTransformFragment>().GetTransform() };
		PlaceAgent(entityView, FTransform(current.GetRotation(), spawnPoint, current.GetScale3D()), *world);
	}
}

void ASpawnerWaypoint::InitAgentSteps(FMassEntityManager& entityManager, TConstArrayView<FMassEntityHandle> agents, const TArray<FControllerEntry>& steps)
{
	check(!steps.IsEmpty());
	// Only the first step's fragment is added; the step index and the shared list say which step an agent is on
	entityManager.BatchAddElementToEntities(agents, steps[0].Fragment.GetScriptStruct());
	entityManager.BatchAddElementToEntities(agents, FControllerIndexFragment::StaticStruct());

	FControllerStorageFragment controllerStorage; controllerStorage.ControllerList = steps;
	const FConstSharedStruct shared{ entityManager.GetOrCreateConstSharedFragment(controllerStorage) };
	for (const FMassEntityHandle handle : agents) {
		entityManager.AddConstSharedFragmentToEntity(handle, shared);
	}
}

void ASpawnerWaypoint::PlaceAgent(FMassEntityView& agent, const FTransform& transform, const UWorld& world)
{
	agent.GetFragmentData<FTransformFragment>().GetMutableTransform() = transform;
	if (FMassVelocityFragment* velocity{ agent.GetFragmentDataPtr<FMassVelocityFragment>() }) {
		velocity->Value = FVector::ZeroVector;
	}
	// Be stationary on spawn (where it stands: standing agents steer back to Center while they wait for a path)
	if (FMassMoveTargetFragment* moveTarget{ agent.GetFragmentDataPtr<FMassMoveTargetFragment>() }) {
		moveTarget->Center = transform.GetLocation();
		moveTarget->DistanceToGoal = 0.f;
		moveTarget->CreateNewAction(EMassMovementAction::Stand, world);
	}
}

FControllerEntryPaths FControllerEntryPaths::FromEntry(const FControllerEntry& Entry)
{
	FControllerEntryPaths Paths;
	Paths.StepType = Entry.Fragment.GetScriptStruct() ? Entry.Fragment.GetScriptStruct()->GetPathName() : FString();
	Paths.TargetClass = Entry.ActorClass ? Entry.ActorClass->GetPathName() : FString();
	Paths.Mode = StaticEnum<EControllerNameMode>()->GetNameStringByValue(int64(Entry.Mode));
	Paths.Name = Entry.Name;
	return Paths;
}

UClass* FControllerEntryPaths::LoadRedirectedClass(const FString& Path)
{
	if (Path.IsEmpty()) return nullptr;
	const FString Redirected{ FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Class, FCoreRedirectObjectName(Path)).ToString() };
	return LoadObject<UClass>(nullptr, *Redirected);
}

bool FControllerEntryPaths::ToEntry(FControllerEntry& OutEntry) const
{
	const FString StructPath{ FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Struct, FCoreRedirectObjectName(StepType)).ToString() };
	const UScriptStruct* StepStruct{ StepType.IsEmpty() ? nullptr : LoadObject<UScriptStruct>(nullptr, *StructPath) };
	if (!StepStruct || !StepStruct->IsChildOf(FControllerBaseFragment::StaticStruct()) || StepStruct == FControllerBaseFragment::StaticStruct()) {
		UE_LOG(LogTemp, Warning, TEXT("Spawner step %s isn't a step type, left out"), *StepType);
		return false;
	}
	OutEntry.Fragment.InitializeAsScriptStruct(StepStruct);
	UClass* Class{ LoadRedirectedClass(TargetClass) };
	OutEntry.ActorClass = Class && Class->IsChildOf(ABaseWaypoint::StaticClass()) ? Class : nullptr;
	if (!TargetClass.IsEmpty() && !OutEntry.ActorClass) {
		UE_LOG(LogTemp, Warning, TEXT("Spawner step target class %s isn't a waypoint class, the step is kept without its target"), *TargetClass);
	}
	const int64 ModeValue{ StaticEnum<EControllerNameMode>()->GetValueByNameString(Mode) };
	OutEntry.Mode = ModeValue == INDEX_NONE ? EControllerNameMode::NAME : EControllerNameMode(ModeValue);
	OutEntry.Name = Name;
	return true;
}

bool ASpawnerWaypoint::HasWalkWithoutTarget() const
{
	for (const FControllerEntry& entry : controllers) {
		if (entry.IsStep<FControllerFloorFragment>() && !entry.HasTarget()) {
			return true;
		}
	}
	return false;
}

UCrowdPersonalityProfile* ASpawnerWaypoint::PickPersonality(FRandomStream& Random) const {
	const TArray<float, TInlineAllocator<16>> Weights{ CrowdPersonalityMix::WeightsOf(personalityMix) };
	// Not mixed: the one profile, and no number drawn (so a spawner without a mix spawns as it always did)
	if (CrowdPersonalityMix::Total(Weights) <= 0.f) return personality;
	const int32 Index{ CrowdPersonalityMix::Pick(Weights, Random.FRand()) };
	return personalityMix.IsValidIndex(Index) ? personalityMix[Index].Profile.Get() : personality.Get();
}
