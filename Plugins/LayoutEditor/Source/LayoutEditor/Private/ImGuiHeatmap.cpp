// The Heatmap panel of UImGuiSystem (View > Heatmap): the density heatmap's levels, its Fruin tables per kind of area and
// how it's drawn, all saved with the layout (UHeatmapLayoutSubsystem); and the selected Density Area's kind. Kept out of
// ImGuiSystem.cpp, which is long enough.

#include "ImGuiSystem.h"
#include "ImGuiTheme.h"
#include "DensityArea.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DensityHeatmap.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "HeatmapLayoutSubsystem.h"
#include "ThirdParty/IconsFontAwesome6.h"

#include <imgui.h>

namespace {
	/** Shown name###ID: also the key ImGui.ini saves its place under */
	const char* const HeatmapWindowName = "Heatmap###HeatmapSettings";

	/** A new level goes this far above the highest (cm) */
	constexpr float NewLevelSpacing = 500.f;

	/**
	 * Show areas: each heatmap's box and each level's floor drawn over the 3D view. Session only, and kept here rather than
	 * on UImGuiSystem so the panel's .cpp alone carries it
	 */
	bool bShowHeatmapAreas = false;

	const ImU32 HeatmapAreaColor = IM_COL32(255, 165, 0, 220);	// Orange, like the Area box in the editor

	/** A colour of its own for each level's outline (not the level-of-service colours, which mean something else) */
	ImU32 LevelOutlineColor(int32 LevelIndex, int32 Alpha = 230) {
		static const ImU32 Colors[] = {
			IM_COL32(80, 200, 255, 255), IM_COL32(255, 90, 200, 255), IM_COL32(170, 255, 90, 255),
			IM_COL32(255, 230, 90, 255), IM_COL32(170, 130, 255, 255), IM_COL32(90, 255, 210, 255),
		};
		const ImU32 Color = Colors[FMath::Max(LevelIndex, 0) % UE_ARRAY_COUNT(Colors)];
		return (Color & ~IM_COL32_A_MASK) | (ImU32(Alpha) << IM_COL32_A_SHIFT);
	}

	constexpr const char* LevelLetters[] = { "A", "B", "C", "D", "E", "F" };

	/** The heatmap's colour of each level, as ADensityHeatmap::DensityToColor draws it (opaque here) */
	ImVec4 LevelColor(int32 LevelIndex) {
		static const ImVec4 Colors[] = {
			ImVec4(0.f, 0.67f, 0.24f, 1.f), ImVec4(0.47f, 0.78f, 0.16f, 1.f), ImVec4(0.94f, 0.86f, 0.f, 1.f),
			ImVec4(1.f, 0.55f, 0.f, 1.f), ImVec4(0.9f, 0.12f, 0.08f, 1.f), ImVec4(0.59f, 0.f, 0.47f, 1.f),
		};
		return Colors[FMath::Clamp(LevelIndex, 0, int32(UE_ARRAY_COUNT(Colors)) - 1)];
	}

	ImVec4 AreaTypeColor(EFruinAreaType Type) {
		const FColor Color = ADensityArea::GetAreaTypeColor(Type);
		return ImVec4(Color.R / 255.f, Color.G / 255.f, Color.B / 255.f, 1.f);
	}

	const char* AreaTypeTooltip(EFruinAreaType Type) {
		switch (Type) {
		case EFruinAreaType::Stairway:
			return "Stairs and escalators (Fruin's stairway table). Escalators are stairways without a Density Area.";
		case EFruinAreaType::Queuing:
			return "Where people stand and wait: platforms, queues before gantries and escalators (Fruin's queuing table).";
		default:
			return "Where people walk: concourses, corridors, passageways (Fruin's walkway table). Everything is a walkway\n"
				"unless an escalator or a Density Area makes it something else.";
		}
	}

	/** One combo row per kind of area; true when Type changed */
	bool AreaTypeCombo(const char* Label, EFruinAreaType& Type) {
		bool bChanged = false;
		if (ImGui::BeginCombo(Label, TCHAR_TO_UTF8(GetFruinAreaTypeName(Type)))) {
			for (int32 Index = 0; Index < FruinAreaTypeCount; ++Index) {
				const EFruinAreaType Option = EFruinAreaType(Index);
				ImGui::PushStyleColor(ImGuiCol_Text, AreaTypeColor(Option));
				if (ImGui::Selectable(TCHAR_TO_UTF8(GetFruinAreaTypeName(Option)), Option == Type)) {
					Type = Option;
					bChanged = true;
				}
				ImGui::PopStyleColor();
				ImGui::SetItemTooltip("%s", AreaTypeTooltip(Option));
			}
			ImGui::EndCombo();
		}
		return bChanged;
	}

	/**
	 * Show areas' level planes: a thin translucent slab in each level's colour across the whole heatmap area at its floor
	 * height (a little above, so it doesn't flicker with the floor), as real 3D objects so they pass through walls and
	 * escalators and hide behind floors. Plain StaticMeshActors (transient, no collision, no navmesh, no shadow) made from
	 * the engine's cube and the translucent pass-through material the floorplan picture uses (both cooked already).
	 */
	namespace LevelPlanes {
		constexpr double LiftAboveFloor = 5.0;	// cm
		constexpr double Thickness = 1.0;		// cm
		constexpr float Opacity = 0.28f;
		constexpr float SplitOpacity = 0.14f;

		struct FWanted {
			FTransform Transform;
			FLinearColor Color;
		};

		TArray<TWeakObjectPtr<AStaticMeshActor>> Planes;
		TWeakObjectPtr<UWorld> PlanesWorld;

		AStaticMeshActor* MakePlane(UWorld& World) {
			UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent.Widget3DPassThrough_Translucent"));
			if (!Cube || !Base) {
				return nullptr;
			}
			FActorSpawnParameters Params;
			Params.ObjectFlags = RF_Transient;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			Params.bDeferConstruction = true;
			AStaticMeshActor* Plane = World.SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity, Params);
			if (!Plane) {
				return nullptr;
			}
			UStaticMeshComponent* Mesh = Plane->GetStaticMeshComponent();
			Mesh->SetMobility(EComponentMobility::Movable);
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetCanEverAffectNavigation(false);
			Mesh->SetCastShadow(false);
			Mesh->SetStaticMesh(Cube);

			// A white pixel tinted with the level's colour and opacity (the material's tint parameter)
			UTexture2D* White = UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8);
			FColor* Pixel = static_cast<FColor*>(White->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
			*Pixel = FColor::White;
			White->GetPlatformData()->Mips[0].BulkData.Unlock();
			White->UpdateResource();
			UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Base, Plane);
			Material->SetTextureParameterValue(TEXT("SlateUI"), White);
			Material->SetScalarParameterValue(TEXT("OpacityFromTexture"), 1.f);
			Mesh->SetMaterial(0, Material);

			Plane->SetActorEnableCollision(false);
			Plane->Tags.Add(TEXT("HeatmapLevelPlane"));
			Plane->FinishSpawning(FTransform::Identity);
			return Plane;
		}

		/** Makes, moves or removes planes so there's one per wanted plane (none: all removed) */
		void Sync(UWorld& World, TConstArrayView<FWanted> Wanted) {
			if (PlanesWorld.Get() != &World) {
				Planes.Reset();	// A new world (PIE again, another level): the old planes went with the old one
				PlanesWorld = &World;
			}
			Planes.RemoveAll([](const TWeakObjectPtr<AStaticMeshActor>& Plane) { return !Plane.IsValid(); });
			while (Planes.Num() > Wanted.Num()) {
				Planes.Pop()->Destroy();
			}
			for (int32 Index = 0; Index < Wanted.Num(); ++Index) {
				if (!Planes.IsValidIndex(Index)) {
					AStaticMeshActor* Plane = MakePlane(World);
					if (!Plane) {
						return;
					}
					Planes.Add(Plane);
				}
				AStaticMeshActor* Plane = Planes[Index].Get();
				if (!Plane->GetActorTransform().Equals(Wanted[Index].Transform, 0.01)) {
					Plane->SetActorTransform(Wanted[Index].Transform);
				}
				if (UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Plane->GetStaticMeshComponent()->GetMaterial(0))) {
					Material->SetVectorParameterValue(TEXT("TintColorAndOpacity"), Wanted[Index].Color);
				}
			}
		}

		/** A plane per level of each heatmap, over its whole area, in the level's outline colour; none for a heatmap without levels */
		TArray<FWanted> Collect(TConstArrayView<ADensityHeatmap*> Heatmaps, TFunctionRef<ImU32(int32)> LevelColor) {
			TArray<FWanted> Wanted;
			for (const ADensityHeatmap* Heatmap : Heatmaps) {
				if (!Heatmap || !Heatmap->Area) {
					continue;
				}
				// The engine cube is 1 m across with its pivot in its middle: scaled to the area's footprint, turned with it
				const FTransform AreaTransform = Heatmap->Area->GetComponentTransform();
				const FVector Footprint = 2.0 * Heatmap->Area->GetUnscaledBoxExtent() * AreaTransform.GetScale3D().GetAbs();
				const TArray<FHeatmapLevel>& Levels = Heatmap->GetLevels();
				for (int32 LevelIndex = 0; LevelIndex < Levels.Num(); ++LevelIndex) {
					if (!Levels[LevelIndex].bVisible) {
						continue;	// A hidden level's plane would hide the level under it too
					}
					FWanted& Plane = Wanted.AddDefaulted_GetRef();
					const FVector Centre(AreaTransform.GetLocation().X, AreaTransform.GetLocation().Y,
						Levels[LevelIndex].FloorZ + LiftAboveFloor + 0.5 * Thickness);
					Plane.Transform = FTransform(FRotator(0.0, AreaTransform.Rotator().Yaw, 0.0), Centre,
						FVector(Footprint.X / 100.0, Footprint.Y / 100.0, Thickness / 100.0));
					const ImVec4 Color = ImGui::ColorConvertU32ToFloat4(LevelColor(LevelIndex));
					Plane.Color = FLinearColor(Color.x, Color.y, Color.z, Opacity);
				}

				// The splits: at the halfway height between two levels (the top of every band but the highest), where an
				// escalator's agents go from the level below to the level above. White, fainter than the levels
				const TConstArrayView<FDensityHeatmapLayer> Layers = Heatmap->GetLevelLayers();
				for (int32 Index = 0; Index + 1 < Layers.Num(); ++Index) {
					FWanted& Split = Wanted.AddDefaulted_GetRef();
					const FVector Centre(AreaTransform.GetLocation().X, AreaTransform.GetLocation().Y, Layers[Index].Band.Top);
					Split.Transform = FTransform(FRotator(0.0, AreaTransform.Rotator().Yaw, 0.0), Centre,
						FVector(Footprint.X / 100.0, Footprint.Y / 100.0, Thickness / 100.0));
					Split.Color = FLinearColor(1.f, 1.f, 1.f, SplitOpacity);
				}
			}
			return Wanted;
		}
	}

	/**
	 * Show areas: each heatmap's box and each level's floor (labelled), and the split at the halfway height where the level above
	 * takes over, drawn over the 3D view. Project: a world point to the ImGui screen, false behind the camera
	 */
	void DrawHeatmapAreas(TConstArrayView<ADensityHeatmap*> Heatmaps, TFunctionRef<bool(const FVector&, FVector2D&)> Project) {
		ImDrawList* DrawList = ImGui::GetBackgroundDrawList(ImGui::GetMainViewport());	// Under the panels, like the selection's

		// A line between two world points; skipped if either is behind the camera
		auto Line = [&Project, DrawList](const FVector& A, const FVector& B, ImU32 Color, float Thickness) {
			FVector2D ScreenA, ScreenB;
			if (Project(A, ScreenA) && Project(B, ScreenB)) {
				DrawList->AddLine(ImVec2(float(ScreenA.X), float(ScreenA.Y)), ImVec2(float(ScreenB.X), float(ScreenB.Y)), Color, Thickness);
			}
		};
		auto Label = [&Project, DrawList](const FVector& At, ImU32 Color, const FString& Text) {
			FVector2D Screen;
			if (Project(At, Screen)) {
				const ImVec2 Position(float(Screen.X) + 4.f, float(Screen.Y) - ImGui::GetFontSize() - 2.f);
				DrawList->AddText(ImVec2(Position.x + 1.f, Position.y + 1.f), IM_COL32(0, 0, 0, 200), TCHAR_TO_UTF8(*Text));
				DrawList->AddText(Position, Color, TCHAR_TO_UTF8(*Text));
			}
		};
		// The four corners of the area's footprint at a world height (the area is only turned about the vertical)
		auto FloorCorners = [](const FTransform& AreaTransform, const FVector& Extent, double Z, FVector (&OutCorners)[4]) {
			const FVector2D Signs[4] = { FVector2D(-1, -1), FVector2D(1, -1), FVector2D(1, 1), FVector2D(-1, 1) };
			for (int32 Index = 0; Index < 4; ++Index) {
				FVector Corner = AreaTransform.TransformPosition(FVector(Signs[Index].X * Extent.X, Signs[Index].Y * Extent.Y, 0.0));
				Corner.Z = Z;
				OutCorners[Index] = Corner;
			}
		};
		auto Rectangle = [&Line](const FVector (&Corners)[4], ImU32 Color, float Thickness) {
			for (int32 Index = 0; Index < 4; ++Index) {
				Line(Corners[Index], Corners[(Index + 1) % 4], Color, Thickness);
			}
		};

		for (int32 HeatmapIndex = 0; HeatmapIndex < Heatmaps.Num(); ++HeatmapIndex) {
			const ADensityHeatmap* Heatmap = Heatmaps[HeatmapIndex];
			if (!Heatmap || !Heatmap->Area) {
				continue;
			}
			const FTransform AreaTransform = Heatmap->Area->GetComponentTransform();
			const FVector Extent = Heatmap->Area->GetUnscaledBoxExtent();
			const FBox Bounds = Heatmap->Area->Bounds.GetBox();

			// The measured box: its bottom and top outlines and the edges joining them
			FVector Bottom[4], Top[4];
			FloorCorners(AreaTransform, Extent, Bounds.Min.Z, Bottom);
			FloorCorners(AreaTransform, Extent, Bounds.Max.Z, Top);
			Rectangle(Bottom, HeatmapAreaColor, 2.f);
			Rectangle(Top, HeatmapAreaColor, 2.f);
			for (int32 Index = 0; Index < 4; ++Index) {
				Line(Bottom[Index], Top[Index], HeatmapAreaColor, 1.f);
			}
			const FVector Size = Bounds.GetSize() / 100.0;
			Label(Top[3], HeatmapAreaColor, FString::Printf(TEXT("Heatmap %d  (%.0f x %.0f m, %.1f to %.1f m high)"),
				HeatmapIndex + 1, Size.X, Size.Y, Bounds.Min.Z / 100.0, Bounds.Max.Z / 100.0));

			// Each level: its floor, labelled, and the split above it where the next level takes over
			const TArray<FHeatmapLevel>& Levels = Heatmap->GetLevels();
			for (const FDensityHeatmapLayer& Layer : Heatmap->GetLevelLayers()) {
				const int32 LevelIndex = Layer.Band.LevelIndex;
				if (!Levels.IsValidIndex(LevelIndex)) {
					continue;	// No levels: the box is all there is
				}
				const FHeatmapLevel& Level = Levels[LevelIndex];
				FVector Floor[4];
				FloorCorners(AreaTransform, Extent, Level.FloorZ, Floor);
				Rectangle(Floor, LevelOutlineColor(LevelIndex), 2.5f);
				Label(Floor[0], LevelOutlineColor(LevelIndex), FString::Printf(TEXT("%s  (%.2f m)%s"), *Level.Name, Level.FloorZ / 100.0,
					Level.bVisible ? TEXT("") : TEXT("  hidden")));
				// The split above it (not above the highest level): outlined in white and labelled with the levels either side
				if (Layer.Band.Top < Bounds.Max.Z - 1.0) {
					FVector Split[4];
					FloorCorners(AreaTransform, Extent, Layer.Band.Top, Split);
					Rectangle(Split, IM_COL32(255, 255, 255, 160), 1.5f);
					const FDensityHeatmapLayer* Above = Heatmap->GetLevelLayers().FindByPredicate(
						[&Layer](const FDensityHeatmapLayer& Other) { return Other.Band.Bottom == Layer.Band.Top && &Other != &Layer; });
					const FString AboveName = Above && Levels.IsValidIndex(Above->Band.LevelIndex) ? Levels[Above->Band.LevelIndex].Name : FString();
					Label(Split[0], IM_COL32(255, 255, 255, 230), FString::Printf(TEXT("Split %s / %s  (%.2f m): escalators change level here"),
						*Level.Name, *AboveName, Layer.Band.Top / 100.0));
				}
			}
		}
	}
}

void UImGuiSystem::DrawHeatmapWindow() {
	UHeatmapLayoutSubsystem* HeatmapLayout = GetWorld()->GetSubsystem<UHeatmapLayoutSubsystem>();
	if (!HeatmapLayout) {
		return;
	}
	// Shown while the box is ticked, even with the panel closed
	if (bShowHeatmapAreas) {
		const TArray<ADensityHeatmap*> Shown = HeatmapLayout->GetHeatmaps();
		DrawHeatmapAreas(Shown, [this](const FVector& World, FVector2D& Screen) { return ProjectToImGui(World, Screen); });
		LevelPlanes::Sync(*GetWorld(), LevelPlanes::Collect(Shown, [](int32 LevelIndex) { return LevelOutlineColor(LevelIndex); }));
	} else {
		LevelPlanes::Sync(*GetWorld(), {});
	}
	if (!bShowHeatmapWindow) {
		return;
	}
	ImGui::SetNextWindowSize(ImVec2(460.f, 0.f), ImGuiCond_FirstUseEver);
	if (!ImGui::Begin(HeatmapWindowName, &bShowHeatmapWindow)) {
		ImGui::End();
		return;
	}

	// Edited on a copy and given back in one go (made valid there)
	FDensityHeatmapSettings Settings = HeatmapLayout->GetSettings();
	bool bChanged = false;

	const TArray<ADensityHeatmap*> Heatmaps = HeatmapLayout->GetHeatmaps();
	const ADensityHeatmap* Heatmap = Heatmaps.IsEmpty() ? nullptr : Heatmaps[0];
	if (!Heatmap) {
		ImGui::TextDisabled("No heatmap yet: it appears once objects are placed.");
	}

	// --- Where the heatmaps are
	ImGui::Checkbox("Show areas", &bShowHeatmapAreas);
	ImGui::SetItemTooltip("Shows each level as a see-through plane in its own colour across the whole heatmap, just above its floor,\n"
		"labelled with its name and height (hidden levels have none), and each heatmap's measured box (orange outline).\n"
		"White planes are the splits halfway between levels: on an escalator, agents below one count on the lower level,\n"
		"above it on the upper level.");
	for (int32 Index = 0; Index < Heatmaps.Num(); ++Index) {
		const FBox Bounds = Heatmaps[Index]->Area->Bounds.GetBox();
		const FVector Centre = Bounds.GetCenter() / 100.0;
		const FVector Size = Bounds.GetSize() / 100.0;
		ImGui::TextDisabled("Heatmap %d: centre (%.1f, %.1f) m, %.0f x %.0f m, %.1f to %.1f m high", Index + 1, Centre.X, Centre.Y,
			Size.X, Size.Y, Bounds.Min.Z / 100.0, Bounds.Max.Z / 100.0);
	}

	// --- Levels
	ImGuiTheme::SeparatorHeading("Levels");
	ImGui::TextDisabled(HeatmapLayout->AreLevelsAuto() ? "Found in the navmesh, again after every change" : "Set by hand");
	ImGui::SameLine();
	ImGui::TextDisabled("(?)");
	ImGui::SetItemTooltip(
		"Each level (a concourse, a platform above it) is measured and drawn on its own, so stacked floors aren't added up.\n"
		"A level counts the people from halfway down to the level below up to halfway to the level above:\n"
		"an escalator between two levels is split at its middle.\n"
		"Changing a height or adding a level by hand stops them being found again; Detect levels starts it again.");

	TArray<FHeatmapLevelPeak> Peaks = Heatmap ? Heatmap->GetLevelPeaks() : TArray<FHeatmapLevelPeak>();
	auto FindPeak = [&Peaks](int32 LevelIndex) {
		return Peaks.FindByPredicate([LevelIndex](const FHeatmapLevelPeak& Peak) { return Peak.LevelIndex == LevelIndex; });
	};

	int32 LevelToRemove = INDEX_NONE;
	constexpr ImGuiTableFlags TableFlags = ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH;
	if (Settings.Levels.IsEmpty()) {
		ImGui::TextDisabled("One level over the whole station.");
		if (const FHeatmapLevelPeak* Peak = FindPeak(INDEX_NONE)) {
			ImGui::Text("Worst now: %c (%.2f people/m\xC2\xB2, %s)", Peak->WorstLevel, Peak->WorstDensity,
				TCHAR_TO_UTF8(GetFruinAreaTypeName(Peak->WorstAreaType)));
		}
	} else if (ImGui::BeginTable("##Levels", 5, TableFlags)) {
		ImGui::TableSetupColumn("Show", ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.6f);
		ImGui::TableSetupColumn("Floor", ImGuiTableColumnFlags_WidthStretch, 1.f);
		ImGui::TableSetupColumn("Worst now", ImGuiTableColumnFlags_WidthStretch, 1.4f);
		ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableHeadersRow();
		for (int32 Index = 0; Index < Settings.Levels.Num(); ++Index) {
			FHeatmapLevel& Level = Settings.Levels[Index];
			ImGui::PushID(Index);
			ImGui::TableNextRow();

			ImGui::TableNextColumn();
			bChanged |= ImGui::Checkbox("##Show", &Level.bVisible);
			ImGui::SetItemTooltip("Show its colours (hide an upper level to see the one under it from above)");

			ImGui::TableNextColumn();
			ImGui::SetNextItemWidth(-FLT_MIN);
			char NameBuffer[64];
			FCStringAnsi::Strncpy(NameBuffer, TCHAR_TO_UTF8(*Level.Name), UE_ARRAY_COUNT(NameBuffer));
			if (ImGui::InputText("##Name", NameBuffer, UE_ARRAY_COUNT(NameBuffer))) {
				Level.Name = UTF8_TO_TCHAR(NameBuffer);
				bChanged = true;
			}

			ImGui::TableNextColumn();
			ImGui::SetNextItemWidth(-FLT_MIN);
			float FloorMetres = Level.FloorZ / 100.f;
			if (ImGui::DragFloat("##Floor", &FloorMetres, 0.05f, -500.f, 500.f, "%.2f m", ImGuiSliderFlags_AlwaysClamp)) {
				Level.FloorZ = FloorMetres * 100.f;
				bChanged = true;
			}
			ImGui::SetItemTooltip("Height of its floor (world Z)");

			ImGui::TableNextColumn();
			if (const FHeatmapLevelPeak* Peak = FindPeak(Index); Peak && Peak->WorstDensity > 0.f) {
				ImGui::TextColored(LevelColor(FruinLOS::GetLevelIndex(Peak->WorstLevel)), "%c", Peak->WorstLevel);
				ImGui::SameLine();
				ImGui::TextDisabled("%.2f/m\xC2\xB2 %s", Peak->WorstDensity, TCHAR_TO_UTF8(GetFruinAreaTypeName(Peak->WorstAreaType)));
			} else {
				ImGui::TextDisabled("-");
			}

			ImGui::TableNextColumn();
			if (ImGui::SmallButton(ICON_FA_XMARK)) {
				LevelToRemove = Index;
			}
			ImGui::SetItemTooltip("Remove this level");
			ImGui::PopID();
		}
		ImGui::EndTable();
	}
	if (LevelToRemove != INDEX_NONE) {
		Settings.Levels.RemoveAt(LevelToRemove);
		bChanged = true;
	}

	ImGui::BeginDisabled(Settings.Levels.Num() >= FDensityHeatmapSettings::MaxLevels);
	if (ImGui::Button(ICON_FA_PLUS "  Add level")) {
		float Highest = -TNumericLimits<float>::Max();
		for (const FHeatmapLevel& Level : Settings.Levels) {
			Highest = FMath::Max(Highest, Level.FloorZ);
		}
		FHeatmapLevel& Level = Settings.Levels.AddDefaulted_GetRef();
		Level.FloorZ = Settings.Levels.Num() == 1 ? 0.f : Highest + NewLevelSpacing;
		Level.Name = FString::Printf(TEXT("Level %d"), Settings.Levels.Num());
		bChanged = true;
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_MAGNIFYING_GLASS "  Detect levels")) {
		bChanged = false;	// What was edited this frame is replaced by what's found
		if (!HeatmapLayout->DetectLevels()) {
			HeatmapMessage = TEXT("No floor big enough for a level in the navmesh yet (it may still be building)");
		} else {
			HeatmapMessage.Reset();
		}
		Settings = HeatmapLayout->GetSettings();
	}
	ImGui::SetItemTooltip("Find the levels in the navmesh: flat walkable floors of at least %.0f m\xC2\xB2, at least %.1f m apart.\n"
		"Found again whenever the navmesh is rebuilt, until a level is changed by hand.",
		HeatmapLevels::FDetectParams().MinAreaM2, HeatmapLevels::FDetectParams().MinSeparation / 100.0);
	if (!HeatmapMessage.IsEmpty()) {
		ImGui::TextColored(ImGuiTheme::WarningColor, "%s", TCHAR_TO_UTF8(*HeatmapMessage));
	}

	// --- Fruin tables
	ImGuiTheme::SeparatorHeading("Levels of service (people/m\xC2\xB2)");
	ImGui::TextDisabled("The density each level starts at, per kind of area");
	if (ImGui::BeginTable("##Fruin", 1 + FruinAreaTypeCount, TableFlags)) {
		ImGui::TableSetupColumn("LOS", ImGuiTableColumnFlags_WidthFixed);
		for (int32 Type = 0; Type < FruinAreaTypeCount; ++Type) {
			ImGui::TableSetupColumn(TCHAR_TO_UTF8(GetFruinAreaTypeName(EFruinAreaType(Type))));
		}
		ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
		ImGui::TableNextColumn();
		ImGui::TableHeader("LOS");
		for (int32 Type = 0; Type < FruinAreaTypeCount; ++Type) {
			ImGui::TableNextColumn();
			ImGui::PushStyleColor(ImGuiCol_Text, AreaTypeColor(EFruinAreaType(Type)));
			ImGui::TableHeader(TCHAR_TO_UTF8(GetFruinAreaTypeName(EFruinAreaType(Type))));
			ImGui::PopStyleColor();
			ImGui::SetItemTooltip("%s", AreaTypeTooltip(EFruinAreaType(Type)));
		}

		for (int32 Level = 0; Level <= FFruinScale::NumThresholds; ++Level) {
			ImGui::PushID(Level);
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextColored(LevelColor(Level), "%s", LevelLetters[Level]);
			for (int32 Type = 0; Type < FruinAreaTypeCount; ++Type) {
				ImGui::TableNextColumn();
				if (Level == 0) {
					ImGui::TextDisabled("0");	// A starts at no one
					continue;
				}
				ImGui::PushID(Type);
				ImGui::SetNextItemWidth(-FLT_MIN);
				float* Threshold = Settings.Scales.Get(EFruinAreaType(Type)).GetThreshold(Level - 1);
				bChanged |= ImGui::DragFloat("##Start", Threshold, 0.01f, FFruinScale::MinStep, 20.f, "%.2f+", ImGuiSliderFlags_AlwaysClamp);
				ImGui::PopID();
			}
			ImGui::PopID();
		}
		ImGui::EndTable();
	}
	if (ImGui::Button(ICON_FA_ROTATE_LEFT "  Reset to Fruin")) {
		Settings.Scales = FFruinScales();
		bChanged = true;
	}
	ImGui::SetItemTooltip("Fruin's standard tables (Pedestrian Planning and Design, 1971), in people per m\xC2\xB2.\n"
		"Each level must start above the one before; the congestion markers use the same tables.");

	// --- Kinds of area
	ImGuiTheme::SeparatorHeading("Kinds of area");
	for (int32 Type = 0; Type < FruinAreaTypeCount; ++Type) {
		if (Type > 0) {
			ImGui::SameLine();
		}
		ImGui::TextColored(AreaTypeColor(EFruinAreaType(Type)), ICON_FA_SQUARE " %s", TCHAR_TO_UTF8(GetFruinAreaTypeName(EFruinAreaType(Type))));
		ImGui::SetItemTooltip("%s", AreaTypeTooltip(EFruinAreaType(Type)));
	}
	ImGui::TextWrapped("Escalators are stairways. Mark platforms and queues with a Density Area (Create menu), "
		"drawn in its kind's colour; where they overlap, the one placed last counts.");

	// --- How it's drawn
	ImGuiTheme::SeparatorHeading("Display");
	int32 ColorScale = Settings.ColorScale == EHeatmapColorScale::FruinLOS ? 0 : 1;
	static const char* const ColorScaleNames[] = { "Level of service", "Gradient" };
	if (ImGui::Combo("Colours", &ColorScale, ColorScaleNames, UE_ARRAY_COUNT(ColorScaleNames))) {
		Settings.ColorScale = ColorScale == 0 ? EHeatmapColorScale::FruinLOS : EHeatmapColorScale::Gradient;
		bChanged = true;
	}
	ImGui::SetItemTooltip("Level of service: A-F colours, each spot by its kind of area's table.\n"
		"Gradient: blue to red, up to the density below.");
	if (Settings.ColorScale == EHeatmapColorScale::Gradient) {
		bChanged |= ImGui::DragFloat("Full red at", &Settings.MaxDensity, 0.05f, FDensityHeatmapSettings::MinMaxDensity,
			FDensityHeatmapSettings::MaxMaxDensity, "%.2f people/m\xC2\xB2", ImGuiSliderFlags_AlwaysClamp);
	}

	int32 Mode = Settings.Mode == EHeatmapMode::Live ? 0 : 1;
	static const char* const ModeNames[] = { "Live", "Cumulative" };
	if (ImGui::Combo("Mode", &Mode, ModeNames, UE_ARRAY_COUNT(ModeNames))) {
		Settings.Mode = Mode == 0 ? EHeatmapMode::Live : EHeatmapMode::Cumulative;
		bChanged = true;
	}
	ImGui::SetItemTooltip("Live: the density now. Cumulative: the average since the start (or the last reset).");
	if (Settings.Mode == EHeatmapMode::Cumulative) {
		ImGui::SameLine();
		if (ImGui::SmallButton("Reset")) {
			for (ADensityHeatmap* Each : Heatmaps) {
				Each->ResetCumulative();
				Each->RefreshDisplay();
			}
		}
	} else {
		bChanged |= ImGui::DragFloat("Smoothing", &Settings.SmoothingTime, 0.05f, 0.f, FDensityHeatmapSettings::MaxSmoothingTime,
			"%.2f s", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SetItemTooltip("How long the live map takes to catch up with a change. 0: none.");
	}

	float CellMetres = Settings.CellSize / 100.f;
	if (ImGui::DragFloat("Cell size", &CellMetres, 0.05f, FDensityHeatmapSettings::MinCellSize / 100.f,
		FDensityHeatmapSettings::MaxCellSize / 100.f, "%.2f m", ImGuiSliderFlags_AlwaysClamp)) {
		Settings.CellSize = CellMetres * 100.f;
		bChanged = true;
	}
	ImGui::SetItemTooltip("Width of one heatmap square. Smaller shows more detail but is noisier. Changing it starts the map again.");

	if (bChanged) {
		HeatmapLayout->SetSettings(Settings);
	}
	ImGui::End();
}

void UImGuiSystem::DrawSelectedDensityAreaSettings(ADensityArea& DensityArea) {
	ImGuiTheme::SeparatorHeading("Density area");
	EFruinAreaType Type = DensityArea.AreaType;
	if (AreaTypeCombo("Kind of area", Type)) {
		DensityArea.SetAreaType(Type);
	}
	ImGui::SetItemTooltip("The heatmap judges the density under it by this kind's Fruin table (View > Heatmap).\n"
		"Size it with scale mode (R): X, Y, Z in metres. Its height decides which levels it marks: keep it on its own floor.");
	ImGui::Separator();
}
