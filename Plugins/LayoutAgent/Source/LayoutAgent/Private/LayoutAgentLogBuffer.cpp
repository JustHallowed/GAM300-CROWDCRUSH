#include "LayoutAgentLogBuffer.h"

#include "HAL/PlatformTime.h"
#include "Misc/OutputDeviceRedirector.h"

FLayoutAgentLogBuffer& FLayoutAgentLogBuffer::Get() {
	static FLayoutAgentLogBuffer Buffer;
	return Buffer;
}

void FLayoutAgentLogBuffer::Attach() {
	if (!bAttached && GLog) {
		GLog->AddOutputDevice(this);
		bAttached = true;
	}
}

void FLayoutAgentLogBuffer::Detach() {
	if (bAttached && GLog) {
		GLog->RemoveOutputDevice(this);
	}
	bAttached = false;
}

TArray<FLayoutAgentLogBuffer::FLine> FLayoutAgentLogBuffer::GetLines() const {
	FScopeLock ScopeLock(&Lock);
	TArray<FLine> Ordered;
	Ordered.Reserve(Lines.Num());
	// Once full, the oldest line is the one NextIndex will replace
	for (int32 Index = 0; Index < Lines.Num(); ++Index) {
		Ordered.Add(Lines[(NextIndex + Index) % Lines.Num()]);
	}
	return Ordered;
}

void FLayoutAgentLogBuffer::Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) {
	// A colour change (SET_WARN_COLOR) is no line
	const ELogVerbosity::Type Level = ELogVerbosity::Type(Verbosity & ELogVerbosity::VerbosityMask);
	if (Level == ELogVerbosity::NoLogging) {
		return;
	}
	FLine Line;
	Line.LoggedAtSeconds = FPlatformTime::Seconds();
	Line.Category = Category;
	Line.Verbosity = Level;
	Line.Text = Text;
	FScopeLock ScopeLock(&Lock);
	if (Lines.Num() < Capacity) {
		Lines.Add(MoveTemp(Line));
	} else {
		Lines[NextIndex] = MoveTemp(Line);
		NextIndex = (NextIndex + 1) % Capacity;
	}
}
