#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CrowdSimulationSubsystem.generated.h"

/**
 * Play / pause / restart for the whole simulation.
 *
 * Pausing is the engine's game pause: world time stops and nothing that ticks with the game runs, so the Mass
 * crowd, physics, heatmap, throughput counters and anything added later (cars, events) all freeze together.
 * Mass isn't ticked at all while paused, so agents stay rendered where they stopped.
 *
 * The layout editor keeps working: UImGuiSystem ticks when paused, and pausing makes the player's pawn
 * (free-fly camera) and every actor it owns (the transform gizmo) tick and receive input while paused.
 * The navmesh still rebuilds while paused, so agents re-plan around anything placed once play resumes.
 */
UCLASS()
class CROWDSIM_API UCrowdSimulationSubsystem : public UWorldSubsystem {
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "Simulation")
	void SetPaused(bool bPaused);

	UFUNCTION(BlueprintPure, Category = "Simulation")
	bool IsPaused() const;

	//Removes all spawned agents and restarts the spawners; the layout and the pause state stay as they are. 
	void Restart();

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** Lets the player's pawn and the actors it owns (camera, gizmo) tick and handle input while the game is paused. */
	void KeepPlayerToolsRunning() const;
};
