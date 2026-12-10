#pragma once

#include "CoreMinimal.h"
#include "Misc/OutputDevice.h"

/**
 * The game log's recent lines, for get_log: an output device on GLog keeping the last Capacity lines (category, verbosity, when, text).
 * Attached while the server runs (ULayoutAgentServer::Start / Stop) and by the first get_log otherwise (the tests' servers have no
 * ULayoutAgentServer), so nothing is copied while the agent is off. Lines come from any thread.
 */
class FLayoutAgentLogBuffer : public FOutputDevice {
public:
	struct FLine {
		// FPlatformTime::Seconds when it was logged
		double LoggedAtSeconds = 0.0;
		FName Category;
		ELogVerbosity::Type Verbosity = ELogVerbosity::Log;
		FString Text;
	};

	static constexpr int32 Capacity = 4000;

	static FLayoutAgentLogBuffer& Get();

	// Starts or stops keeping lines (each idempotent). Lines kept so far stay
	void Attach();
	void Detach();
	bool IsAttached() const { return bAttached; }

	// The lines kept, oldest first
	TArray<FLine> GetLines() const;

	virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override;
	virtual bool CanBeUsedOnAnyThread() const override { return true; }
	virtual bool CanBeUsedOnMultipleThreads() const override { return true; }

private:
	mutable FCriticalSection Lock;
	// A ring: NextIndex is where the next line goes once it is full
	TArray<FLine> Lines;
	int32 NextIndex = 0;
	bool bAttached = false;
};
