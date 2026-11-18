#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CrowdSimulationSubsystem.generated.h"

class APawn;

/**
 * Play / pause / restart and speed for the whole simulation.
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
class CROWDSIM_API UCrowdSimulationSubsystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	UFUNCTION(BlueprintCallable, Category = "Simulation")
	void SetPaused(bool bPaused);

	UFUNCTION(BlueprintPure, Category = "Simulation")
	bool IsPaused() const;

	/**
	 * Simulation seconds per real second asked for, clamped to MinSpeed..MaxSpeed; kept by pause and Restart. It is the
	 * world's time dilation, so everything that ticks with the game runs faster or slower together. Above 1 it's a
	 * maximum: a frame never simulates more than MaxSimStep (GetEffectiveSpeed), as bigger steps make agents skip
	 * through throughput gates and coarsen avoidance. The player's pawn (camera) and the actors it owns (gizmo) are
	 * given the inverse dilation so they keep real time (a Blueprint reading the world's delta seconds doesn't).
	 */
	UFUNCTION(BlueprintCallable, Category = "Simulation")
	void SetSpeed(float Speed);

	/** The speed asked for (SetSpeed) */
	UFUNCTION(BlueprintPure, Category = "Simulation")
	float GetSpeed() const { return Speed; }

	/** The speed the simulation runs at now: GetSpeed, or less on slow frames */
	UFUNCTION(BlueprintPure, Category = "Simulation")
	float GetEffectiveSpeed() const;

	/** Lowers the effective speed so a frame of RealDeltaSeconds simulates at most MaxSimStep. Tick calls it; public for tests. */
	void LimitSpeedFor(float RealDeltaSeconds);

	static constexpr float MinSpeed = 0.25f;
	static constexpr float MaxSpeed = 8.f;

	/**
	 * Most simulated seconds in one frame when sped up (an agent walks about 15 cm in it; a gate sees about 40 cm), so
	 * the full speed needs a frame rate of at least speed / MaxSimStep (8x: 80 fps)
	 */
	static constexpr float MaxSimStep = 0.1f;

	/** A frame up to this many times longer than the last one isn't cut short (a hitch simulates up to MaxSimStep × it) */
	static constexpr float HitchHeadroom = 1.5f;

	//Removes all spawned agents and restarts the spawners; the layout and the pause state stay as they are.
	void Restart();

	/**
	 * No spawner spawns while held (their timers wait too), e.g. while the crowd replay brings agents in from a
	 * recording instead. Not saved; spawners placed while held are held as well.
	 */
	void SetSpawningHeld(bool bHeld) { bSpawningHeld = bHeld; }
	bool IsSpawningHeld() const { return bSpawningHeld; }

	/**
	 * Calls Visit for the first player's pawn (the free-fly camera) and every actor it owns (the transform gizmo); nothing
	 * without a pawn. Walks every actor. Shared by whatever must treat the player's tools apart, e.g. keep them out of a
	 * screenshot or of camera traces.
	 */
	static void ForEachPlayerTool(const UWorld& World, TFunctionRef<void(AActor&)> Visit);

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** Lets the player's pawn and the actors it owns (camera, gizmo) tick and handle input while the game is paused. */
	void KeepPlayerToolsRunning();

	/** Sets the world's dilation, and its longest frame for it (capped only sped up and running) */
	void ApplyDilation(float Dilation);

	/**
	 * Gives the player's pawn and the actors it owns the inverse of the world's dilation, so they run in real time.
	 * bFindTools: look for them again (walks every actor); otherwise only when the pawn changed.
	 */
	void KeepPlayerToolsAtRealTime(bool bFindTools);

	float Speed = 1.f;
	bool bSpawningHeld = false;

	/** The level's own longest frame (AWorldSettings::MaxUndilatedFrameTime), before a speed-up lowered it */
	TOptional<float> LevelMaxFrameTime;

	/** The player's tools as of the last KeepPlayerToolsAtRealTime that looked for them, and the pawn they belong to */
	TArray<TWeakObjectPtr<AActor>> PlayerTools;
	TWeakObjectPtr<APawn> PlayerToolsPawn;
};
