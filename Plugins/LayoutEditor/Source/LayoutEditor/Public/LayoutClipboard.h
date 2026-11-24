#pragma once
#include "CoreMinimal.h"
#include "LayoutObjectState.h"
#include "Subsystems/WorldSubsystem.h"
#include "LayoutClipboard.generated.h"

class ULayoutEditorSystem;

// Copy and paste (Ctrl+C / Ctrl+V) of one or many layout objects, with all their settings.
// A pasted spawner walks to the copies of waypoints copied with it. Level objects can't be copied.
UCLASS()
class LAYOUTEDITOR_API ULayoutClipboard : public UWorldSubsystem {
	GENERATED_BODY()

public:
	// Copies the objects, replacing what was copied before. Returns how many were copied (level objects are skipped).
	// If none can be copied, what was copied before stays
	int32 Copy(TConstArrayView<AActor*> Actors);

	// Something has been copied
	bool HasCopy() const { return !Copied.IsEmpty(); }

	// Places a copy of everything copied and records it as one undo step. Returns the new objects
	TArray<AActor*> Paste();

	// Ctrl+D: copies the objects and pastes them straight away as one undo step, as Copy then Paste would, but what was
	// copied before stays on the clipboard. Returns the new objects (none if only level objects were given)
	TArray<AActor*> Duplicate(TConstArrayView<AActor*> Actors);

	// How far each paste is from the one before, in world X and Y (cm)
	static const FVector PasteOffset;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

private:
	struct FCopiedObject {
		int32 TypeIndex = INDEX_NONE;
		FLayoutObjectState State;
	};

	ULayoutEditorSystem* GetLayout() const;

	// A model was removed from the palette: its copies can't be placed any more
	void HandleObjectTypeRemoved(int32 TypeIndex);

	TArray<FCopiedObject> Copied;

	// Pastes since the last copy: each one goes PasteOffset further, so they don't land on top of each other
	int32 PasteCount = 0;
};
