// The Import Floorplan panel of UImGuiSystem (File > Import floorplan), in four steps: choosing areas on the whole
// floorplan, a drawing's units and wall layers or a picture's scale, the filters, and the preview and Generate. Also its
// clicks on the floor (measuring the scale, drawing the keep area) and what it draws over the 3D view: kept out of
// ImGuiSystem.cpp, which is long enough.

#include "ImGuiSystem.h"
#include "ImGuiTheme.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "CrowdReplaySubsystem.h"
#include "FloorplanUnderlay.h"
#include "GameFramework/PlayerController.h"
#include "SceneView.h"
#include "LayoutEditorSystem.h"
#include "SiteImportSubsystem.h"
#include "ThirdParty/IconsFontAwesome6.h"

#include <imgui.h>

namespace {
	/** A press that moves less than this (pixels) is a click, not a drag */
	constexpr float ClickSlopPixels = 4.f;
}

/**
 * The area picker's state: what part of the overview picture is shown, a box being drawn or an area's corner being
 * dragged (in fractions of the picture), the area selected in the list, and the suggestions shown
 */
struct FAreaPickerState {
	/** The picture's point (fractions) at the middle of the canvas, and how much it's magnified (1: it all fits) */
	FVector2D Centre = FVector2D(0.5, 0.5);
	double Zoom = 1.0;

	/** The kind a new box gets */
	EImportAreaKind NewKind = EImportAreaKind::Top;

	/** Left button held on the canvas: where it went down, and whether it's dragging a new box */
	bool bPressed = false;
	FVector2D PressFraction = FVector2D::ZeroVector;
	ImVec2 PressScreen = ImVec2(0.f, 0.f);

	/**
	 * An area's corner grabbed: which area, its opposite corner (fixed while dragging) and where the corner was from the
	 * mouse when grabbed (fractions)
	 */
	int32 DragArea = INDEX_NONE;
	FVector2D DragOpposite = FVector2D::ZeroVector;
	FVector2D DragGrabOffset = FVector2D::ZeroVector;

	int32 Selected = INDEX_NONE;
	TArray<FDxfViewGuess> Suggestions;

	/** Step 1 is open (after opening a floorplan) or closed (after Continue); applied once when it changes */
	bool bChoosingAreas = true;
	bool bApplyOpenState = true;

	/** USiteImportSubsystem::GetFloorplanRevision this state is for: another floorplan starts afresh */
	int32 FloorplanRevision = INDEX_NONE;

	void Reset() {
		*this = FAreaPickerState();
	}

	void StopDragging() {
		bPressed = false;
		DragArea = INDEX_NONE;
	}

	/** The left button went down and the mouse has moved far enough since to be a drag */
	bool HasMovedSincePress(const ImVec2& Mouse) const {
		return bPressed && (FMath::Abs(Mouse.x - PressScreen.x) > ClickSlopPixels || FMath::Abs(Mouse.y - PressScreen.y) > ClickSlopPixels);
	}

	/** Where the grabbed corner is with the mouse at Mouse (fractions) */
	FVector2D GetDraggedCorner(const FVector2D& Mouse) const {
		return Mouse + DragGrabOffset;
	}
};

namespace {
	/** Shown name###ID: also the key ImGui.ini saves its place under */
	const char* const SiteImportWindowName = "Import Floorplan###SiteImport";

	/** Colours of the areas, the suggestions and the previewed walls in the picker and on the floor */
	const ImU32 TopAreaColour = IM_COL32(60, 140, 255, 255);
	const ImU32 SideAreaColour = IM_COL32(175, 95, 225, 255);
	const ImU32 SuggestionColour = IM_COL32(255, 150, 40, 230);
	const ImU32 PreviewWallColour = IM_COL32(225, 50, 40, 230);
	const ImU32 PreviewSlabColour = IM_COL32(40, 120, 235, 230);
	const ImU32 OriginColour = IM_COL32(20, 160, 60, 255);

	/** Grab distance of an area's corner in the picker, pixels */
	constexpr float CornerGrabPixels = 7.f;

	/** Magnification of one wheel notch in the picker, and the most */
	constexpr double PickerZoomStep = 1.25;
	constexpr double MaxPickerZoom = 400.0;

	ImU32 AreaColour(EImportAreaKind Kind) {
		return Kind == EImportAreaKind::Side ? SideAreaColour : TopAreaColour;
	}

	ImU32 WithAlpha(ImU32 Colour, uint8 Alpha) {
		return (Colour & ~IM_COL32_A_MASK) | (ImU32(Alpha) << IM_COL32_A_SHIFT);
	}

	/** DragScalar on a double setting in metres (or another unit given in Format), clamped to [Min, Max]. Returns true when it changed. */
	bool DragMetres(const char* Label, double& Value, double Speed, double Min, double Max, const char* Format = "%.2f m") {
		return ImGui::DragScalar(Label, ImGuiDataType_Double, &Value, float(Speed), &Min, &Max, Format, ImGuiSliderFlags_AlwaysClamp);
	}

	/** Height of a scrolling list of Num rows, at most MaxRows of them shown */
	float GetListHeight(int32 Num, int32 MaxRows) {
		const float RowHeight = ImGui::GetFrameHeightWithSpacing();
		return FMath::Min(RowHeight * Num, RowHeight * MaxRows) + ImGui::GetStyle().WindowPadding.y;
	}

	/**
	 * All / None buttons, a hint, and a scrolling list (at most MaxRows high) of Num names with a checkbox each and a
	 * detail beside it, ticked when in Ticked (case ignored, as CAD names are); ticking adds the name, unticking removes it.
	 * Id keeps the widgets of two lists apart
	 */
	void DrawNameChecklist(const char* Id, const char* Hint, int32 Num, int32 MaxRows, TFunctionRef<FString(int32)> Name,
		TFunctionRef<FString(int32)> Detail, TArray<FString>& Ticked) {
		ImGui::PushID(Id);
		if (ImGui::SmallButton("All")) {
			Ticked.Reset();
			for (int32 Index = 0; Index < Num; ++Index) {
				Ticked.Add(Name(Index));
			}
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("None")) {
			Ticked.Reset();
		}
		ImGui::SameLine();
		ImGui::TextDisabled("%s", Hint);
		if (ImGui::BeginChild("##List", ImVec2(0.f, GetListHeight(Num, MaxRows)), ImGuiChildFlags_Borders)) {
			for (int32 Index = 0; Index < Num; ++Index) {
				const FString ItemName = Name(Index);
				auto IsThis = [&ItemName](const FString& Other) { return Other.Equals(ItemName, ESearchCase::IgnoreCase); };
				bool bTicked = Ticked.ContainsByPredicate(IsThis);
				if (ImGui::Checkbox(TCHAR_TO_UTF8(*FString::Printf(TEXT("%s##%d"), *ItemName, Index)), &bTicked)) {
					if (bTicked) {
						Ticked.Add(ItemName);
					} else {
						Ticked.RemoveAll(IsThis);
					}
				}
				ImGui::SameLine();
				ImGui::TextDisabled("%s", TCHAR_TO_UTF8(*Detail(Index)));
			}
		}
		ImGui::EndChild();
		ImGui::PopID();
	}

	/**
	 * All walls / All ignored buttons, a hint, and a scrolling list of the drawing's layers, each with a combo of its role
	 * (SiteImport::AllLayerRoles) and its lines and closed shapes. Changes the roles in Settings
	 */
	void DrawLayerRoleList(const FDxfDrawing& Drawing, FDxfSettings& Settings) {
		ImGui::PushID("LayerRoles");
		if (ImGui::SmallButton("All walls")) {
			for (const FDxfLayer& Layer : Drawing.Layers) {
				SiteImport::SetLayerRole(Settings, Layer.Name, EDxfLayerRole::Walls);
			}
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("All ignored")) {
			for (const FDxfLayer& Layer : Drawing.Layers) {
				SiteImport::SetLayerRole(Settings, Layer.Name, EDxfLayerRole::Ignore);
			}
		}
		ImGui::SameLine();
		ImGui::TextDisabled("Walls: its lines are walls (e.g. A-WALL). Floors: its closed shapes are the slabs under upper floors");
		if (ImGui::BeginChild("##List", ImVec2(0.f, GetListHeight(Drawing.Layers.Num(), 8)), ImGuiChildFlags_Borders)) {
			for (int32 Index = 0; Index < Drawing.Layers.Num(); ++Index) {
				const FDxfLayer& Layer = Drawing.Layers[Index];
				ImGui::PushID(Index);
				const EDxfLayerRole Role = SiteImport::GetLayerRole(Settings, Layer.Name);
				ImGui::SetNextItemWidth(90.f);
				if (ImGui::BeginCombo("##Role", TCHAR_TO_UTF8(SiteImport::GetLayerRoleName(Role)))) {
					for (const EDxfLayerRole Choice : SiteImport::AllLayerRoles) {
						if (ImGui::Selectable(TCHAR_TO_UTF8(SiteImport::GetLayerRoleName(Choice)), Role == Choice) && Role != Choice) {
							SiteImport::SetLayerRole(Settings, Layer.Name, Choice);
						}
					}
					ImGui::EndCombo();
				}
				ImGui::SameLine();
				ImGui::TextUnformatted(TCHAR_TO_UTF8(*Layer.Name));
				ImGui::SameLine();
				const FString Detail = Layer.NumShapes > 0 ? FString::Printf(TEXT("%d lines, %d closed shapes"), Layer.NumSegments, Layer.NumShapes)
					: FString::Printf(TEXT("%d lines"), Layer.NumSegments);
				ImGui::TextDisabled("%s", TCHAR_TO_UTF8(*Detail));
				ImGui::PopID();
			}
		}
		ImGui::EndChild();
		ImGui::PopID();
	}

	/** A step's state, shown before its title */
	enum class EStepState { None, Done, Problem, Busy };

	/** A collapsing header "<icon> N  Title" with a stable ID; ForceOpen set: opened or closed to it this frame */
	bool StepHeader(const char* Id, const char* Title, EStepState State, TOptional<bool> ForceOpen = TOptional<bool>(), bool bDefaultOpen = true) {
		const char* Icon = State == EStepState::Done ? ICON_FA_CIRCLE_CHECK : State == EStepState::Problem ? ICON_FA_TRIANGLE_EXCLAMATION
			: State == EStepState::Busy ? ICON_FA_HOURGLASS : "  ";
		if (ForceOpen.IsSet()) {
			ImGui::SetNextItemOpen(ForceOpen.GetValue(), ImGuiCond_Always);
		}
		const FString Label = FString::Printf(TEXT("%s  %s###%s"), UTF8_TO_TCHAR(Icon), UTF8_TO_TCHAR(Title), UTF8_TO_TCHAR(Id));
		return ImGui::CollapsingHeader(TCHAR_TO_UTF8(*Label), bDefaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None);
	}

	/** An area's box (source coordinates) as a rectangle of the overview picture (fractions; a drawing's Y is flipped) */
	FBox2D ToOverviewRect(const USiteImportSubsystem& Importer, const FBox2D& Box) {
		FBox2D Rect(ForceInit);
		Rect += Importer.SourceToOverview(Box.Min);
		Rect += Importer.SourceToOverview(Box.Max);
		return Rect;
	}

	/**
	 * The picker's canvas this frame and how fractions of the overview picture map onto it: the state's Centre in the
	 * canvas' middle, the picture fitted at zoom 1 (read from the state each time, so zooming applies at once)
	 */
	struct FPickerView {
		const FAreaPickerState& State;
		ImVec2 Min;
		ImVec2 Max;
		FVector2D CanvasCentre;
		FVector2D PictureSize;

		FPickerView(const FAreaPickerState& InState, const ImVec2& InMin, const ImVec2& InMax, const FVector2D& InPictureSize)
			: State(InState), Min(InMin), Max(InMax), CanvasCentre((InMin.x + InMax.x) * 0.5, (InMin.y + InMax.y) * 0.5), PictureSize(InPictureSize) {}

		/** Canvas pixels per picture pixel */
		double GetScale() const {
			return State.Zoom * FMath::Min((Max.x - Min.x) / PictureSize.X, (Max.y - Min.y) / PictureSize.Y);
		}
		ImVec2 ToScreen(const FVector2D& Fraction) const {
			const FVector2D P = CanvasCentre + (Fraction - State.Centre) * PictureSize * GetScale();
			return ImVec2(float(P.X), float(P.Y));
		}
		FVector2D ToFraction(const ImVec2& Screen) const {
			return State.Centre + (FVector2D(Screen.x, Screen.y) - CanvasCentre) / (PictureSize * GetScale());
		}
	};

	/** Adds a suggestion as an area and takes it off the list (kept there if the area was refused). Returns the area's index or INDEX_NONE */
	int32 AcceptSuggestion(FAreaPickerState& Picker, USiteImportSubsystem& Importer, int32 Index) {
		const FDxfViewGuess& Guess = Picker.Suggestions[Index];
		const int32 Added = Importer.AddArea(Guess.Box.Min, Guess.Box.Max, Guess.Kind, Guess.Title);
		if (Added != INDEX_NONE) {
			Picker.Suggestions.RemoveAt(Index);
		}
		return Added;
	}

	/** Mouse wheel: zoom about the mouse; right or middle drag: pan */
	void HandlePickerZoomAndPan(FAreaPickerState& Picker, const FPickerView& View, bool bHovered, bool bActive) {
		const ImGuiIO& IO = ImGui::GetIO();
		if (bHovered && IO.MouseWheel != 0.f) {
			const FVector2D Before = View.ToFraction(IO.MousePos);
			Picker.Zoom = FMath::Clamp(Picker.Zoom * FMath::Pow(PickerZoomStep, double(IO.MouseWheel)), 1.0, MaxPickerZoom);
			Picker.Centre += Before - View.ToFraction(IO.MousePos);
		}
		if (bActive && (ImGui::IsMouseDragging(ImGuiMouseButton_Right) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle))) {
			Picker.Centre -= FVector2D(IO.MouseDelta.x, IO.MouseDelta.y) / (View.PictureSize * View.GetScale());
		}
		Picker.Centre.X = FMath::Clamp(Picker.Centre.X, 0.0, 1.0);
		Picker.Centre.Y = FMath::Clamp(Picker.Centre.Y, 0.0, 1.0);
	}

	/**
	 * The left button: pressed on a corner of an area grabs it (resized on release, if the mouse moved); else a click
	 * selects the area under the mouse or adds the suggestion there, and a drag draws a new box
	 */
	void HandlePickerClicks(FAreaPickerState& Picker, const FPickerView& View, USiteImportSubsystem& Importer, bool bHovered,
		TFunctionRef<void(const FString& Message, bool bFailed)> SetMessage) {
		const ImGuiIO& IO = ImGui::GetIO();
		const TArray<FImportArea>& Areas = Importer.GetAreas();
		const FVector2D Mouse = View.ToFraction(IO.MousePos);
		if (bHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
			Picker.StopDragging();
			for (int32 Index = Areas.Num() - 1; Index >= 0 && Picker.DragArea == INDEX_NONE; --Index) {
				const FBox2D Rect = ToOverviewRect(Importer, Areas[Index].Box);
				const FVector2D Corners[4] = { Rect.Min, FVector2D(Rect.Max.X, Rect.Min.Y), Rect.Max, FVector2D(Rect.Min.X, Rect.Max.Y) };
				for (int32 Corner = 0; Corner < 4; ++Corner) {
					const ImVec2 Screen = View.ToScreen(Corners[Corner]);
					if (FMath::Abs(Screen.x - IO.MousePos.x) <= CornerGrabPixels && FMath::Abs(Screen.y - IO.MousePos.y) <= CornerGrabPixels) {
						Picker.DragArea = Index;
						Picker.DragOpposite = Corners[(Corner + 2) % 4];
						// Where the corner is from the mouse, kept while dragging: the corner doesn't jump to the mouse
						Picker.DragGrabOffset = Corners[Corner] - Mouse;
						Picker.Selected = Index;
						break;
					}
				}
			}
			Picker.bPressed = true;
			Picker.PressFraction = Mouse;
			Picker.PressScreen = IO.MousePos;
		}
		if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && Picker.bPressed) {
			const bool bMoved = Picker.HasMovedSincePress(IO.MousePos);
			if (Picker.DragArea != INDEX_NONE) {
				// A corner clicked without moving only selects its area
				if (bMoved && Areas.IsValidIndex(Picker.DragArea)) {
					FImportArea Moved = Areas[Picker.DragArea];
					Moved.Box = FBox2D(ForceInit);
					Moved.Box += Importer.OverviewToSource(Picker.DragOpposite);
					Moved.Box += Importer.OverviewToSource(Picker.GetDraggedCorner(Mouse));
					if (!Importer.SetArea(Picker.DragArea, Moved)) {
						SetMessage(TEXT("That's not an area on the floorplan"), true);
					}
				}
			} else if (bMoved) {
				const int32 Added = Importer.AddArea(Importer.OverviewToSource(Picker.PressFraction), Importer.OverviewToSource(Mouse), Picker.NewKind);
				if (Added != INDEX_NONE) {
					Picker.Selected = Added;
					SetMessage(FString::Printf(TEXT("%s added (%s)%s"), *Importer.GetAreas()[Added].Name, SiteImport::GetAreaKindName(Picker.NewKind),
						Importer.GetImportArea() == Added ? TEXT(": walls come from it") : TEXT("")), false);
				} else {
					SetMessage(TEXT("That's not an area on the floorplan"), true);
				}
			} else {
				// A click: select the area under the mouse; outside every area, add the suggestion there
				Picker.Selected = INDEX_NONE;
				for (int32 Index = Areas.Num() - 1; Index >= 0 && Picker.Selected == INDEX_NONE; --Index) {
					if (ToOverviewRect(Importer, Areas[Index].Box).IsInsideOrOn(Mouse)) {
						Picker.Selected = Index;
					}
				}
				if (Picker.Selected == INDEX_NONE) {
					const int32 Hit = Picker.Suggestions.IndexOfByPredicate([&](const FDxfViewGuess& Guess) {
						return ToOverviewRect(Importer, Guess.Box).IsInsideOrOn(Mouse);
					});
					if (Hit != INDEX_NONE) {
						Picker.Selected = AcceptSuggestion(Picker, Importer, Hit);
					}
				}
			}
			Picker.StopDragging();
		}
		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
			Picker.StopDragging();	// released outside the canvas, or the window lost the mouse
		}
	}

	/** The picture, the previewed walls, the suggestions, the areas (one being resized as it will be) and the box being drawn */
	void PaintPicker(const FAreaPickerState& Picker, const FPickerView& View, const USiteImportSubsystem& Importer, UTexture2D* Texture, bool bShowPreview) {
		const ImGuiIO& IO = ImGui::GetIO();
		const FVector2D Mouse = View.ToFraction(IO.MousePos);
		const bool bMoved = Picker.bPressed && Picker.HasMovedSincePress(IO.MousePos);
		ImDrawList* DrawList = ImGui::GetWindowDrawList();
		DrawList->PushClipRect(View.Min, View.Max, true);
		DrawList->AddRectFilled(View.Min, View.Max, IM_COL32(255, 255, 255, 255));
		DrawList->AddImage(Texture, View.ToScreen(FVector2D(0.0, 0.0)), View.ToScreen(FVector2D(1.0, 1.0)));

		if (bShowPreview && !Importer.IsPreviewPending() && Importer.IsPreviewOk()) {
			// Slabs as outlines under the walls
			const TArray<FVector2D>& SlabCorners = Importer.GetPreviewSlabOverviewCorners();
			for (int32 Index = 0; Index + 3 < SlabCorners.Num(); Index += 4) {
				DrawList->AddQuad(View.ToScreen(SlabCorners[Index]), View.ToScreen(SlabCorners[Index + 1]), View.ToScreen(SlabCorners[Index + 2]),
					View.ToScreen(SlabCorners[Index + 3]), PreviewSlabColour, 2.f);
			}
			const TArray<FVector2D>& Corners = Importer.GetPreviewOverviewCorners();
			for (int32 Index = 0; Index + 3 < Corners.Num(); Index += 4) {
				DrawList->AddQuadFilled(View.ToScreen(Corners[Index]), View.ToScreen(Corners[Index + 1]), View.ToScreen(Corners[Index + 2]),
					View.ToScreen(Corners[Index + 3]), PreviewWallColour);
			}
		}
		for (const FDxfViewGuess& Guess : Picker.Suggestions) {
			const FBox2D Rect = ToOverviewRect(Importer, Guess.Box);
			const ImVec2 Min = View.ToScreen(Rect.Min), Max = View.ToScreen(Rect.Max);
			DrawList->AddRectFilled(Min, Max, WithAlpha(SuggestionColour, 30));
			DrawList->AddRect(Min, Max, SuggestionColour, 0.f, 1.5f);
			DrawList->AddText(ImVec2(Min.x + 3.f, Min.y + 2.f), SuggestionColour, Guess.Title.IsEmpty() ? "?" : TCHAR_TO_UTF8(*Guess.Title));
		}
		const TArray<FImportArea>& Areas = Importer.GetAreas();
		for (int32 Index = 0; Index < Areas.Num(); ++Index) {
			FBox2D Rect = ToOverviewRect(Importer, Areas[Index].Box);
			if (Index == Picker.DragArea && bMoved) {
				Rect = FBox2D(ForceInit);
				Rect += Picker.DragOpposite;
				Rect += Picker.GetDraggedCorner(Mouse);
			}
			const ImU32 Colour = AreaColour(Areas[Index].Kind);
			const bool bImport = Index == Importer.GetImportArea();
			const ImVec2 Min = View.ToScreen(Rect.Min), Max = View.ToScreen(Rect.Max);
			DrawList->AddRectFilled(Min, Max, WithAlpha(Colour, bImport ? 45 : 25));
			DrawList->AddRect(Min, Max, Colour, 0.f, (bImport || Index == Picker.Selected) ? 3.f : 1.5f);
			for (const ImVec2& Corner : { Min, ImVec2(Max.x, Min.y), Max, ImVec2(Min.x, Max.y) }) {
				DrawList->AddRectFilled(ImVec2(Corner.x - 3.f, Corner.y - 3.f), ImVec2(Corner.x + 3.f, Corner.y + 3.f), Colour);
			}
			const bool bOffLevelFloor = Areas[Index].Kind == EImportAreaKind::Top && !FMath::IsNearlyZero(Areas[Index].FloorHeight);
			const FString Label = FString::Printf(TEXT("%s%s%s"), *Areas[Index].Name,
				bOffLevelFloor ? *(TEXT("  ") + SiteImport::FormatFloorHeight(Areas[Index].FloorHeight)) : TEXT(""), bImport ? TEXT("  (main)") : TEXT(""));
			DrawList->AddText(ImVec2(Min.x + 4.f, Min.y + 3.f), Colour, TCHAR_TO_UTF8(*Label));
		}
		// Where the world centre is: the drawing point placed at the middle of the floor
		if (Importer.IsDrawing()) {
			const ImVec2 Origin = View.ToScreen(Importer.SourceToOverview(SiteImport::GetDxfOrigin(Importer.GetDrawing(), Importer.GetDrawingSettings())));
			constexpr float CrossSize = 7.f;
			DrawList->AddLine(ImVec2(Origin.x - CrossSize, Origin.y), ImVec2(Origin.x + CrossSize, Origin.y), OriginColour, 2.f);
			DrawList->AddLine(ImVec2(Origin.x, Origin.y - CrossSize), ImVec2(Origin.x, Origin.y + CrossSize), OriginColour, 2.f);
			DrawList->AddCircle(Origin, CrossSize * 0.6f, OriginColour, 0, 1.5f);
		}
		if (bMoved && Picker.DragArea == INDEX_NONE) {
			const ImU32 Colour = AreaColour(Picker.NewKind);
			DrawList->AddRectFilled(View.ToScreen(Picker.PressFraction), IO.MousePos, WithAlpha(Colour, 40));
			DrawList->AddRect(View.ToScreen(Picker.PressFraction), IO.MousePos, Colour, 0.f, 2.f);
		}
		DrawList->PopClipRect();
		DrawList->AddRect(View.Min, View.Max, ImGui::GetColorU32(ImGuiCol_Border));
	}

	/**
	 * Projects world points into ImGui's coordinates as UImGuiSystem::ProjectToImGui does, with the view's matrices worked
	 * out once (the floor preview projects thousands of corners a frame)
	 */
	struct FFloorProjector {
		FMatrix ViewProjection = FMatrix::Identity;
		FIntRect ViewRect;
		FVector2D ImGuiOrigin = FVector2D::ZeroVector;
		FVector2D ImGuiScale = FVector2D::UnitVector;
		bool bValid = false;

		explicit FFloorProjector(const APlayerController* PlayerController) {
			const ULocalPlayer* LocalPlayer = PlayerController ? PlayerController->GetLocalPlayer() : nullptr;
			if (!LocalPlayer || !LocalPlayer->ViewportClient || !LocalPlayer->ViewportClient->Viewport) {
				return;
			}
			FSceneViewProjectionData ProjectionData;
			if (!LocalPlayer->GetProjectionData(LocalPlayer->ViewportClient->Viewport, ProjectionData)) {
				return;
			}
			int32 ViewportWidth = 0;
			int32 ViewportHeight = 0;
			PlayerController->GetViewportSize(ViewportWidth, ViewportHeight);
			if (ViewportWidth <= 0 || ViewportHeight <= 0) {
				return;
			}
			ViewProjection = ProjectionData.ComputeViewProjectionMatrix();
			ViewRect = ProjectionData.GetConstrainedViewRect();
			const ImGuiViewport* MainViewport = ImGui::GetMainViewport();
			ImGuiOrigin = FVector2D(MainViewport->Pos.x, MainViewport->Pos.y);
			ImGuiScale = FVector2D(MainViewport->Size.x / ViewportWidth, MainViewport->Size.y / ViewportHeight);
			bValid = true;
		}

		/** False if the point is behind the camera */
		bool Project(const FVector& World, ImVec2& Out) const {
			FVector2D Screen;
			if (!bValid || !FSceneView::ProjectWorldToScreen(World, ViewRect, ViewProjection, Screen)) {
				return false;
			}
			const FVector2D Point = ImGuiOrigin + Screen * ImGuiScale;
			Out = ImVec2(float(Point.X), float(Point.Y));
			return true;
		}
	};
}

void UImGuiSystem::OpenSiteImportWindow() {
	bShowSiteImportWindow = true;
	ImGui::SetWindowFocus(SiteImportWindowName);
}

void UImGuiSystem::SetSiteImportMessage(const FString& Message, bool bFailed) {
	SiteImportMessage = Message;
	bSiteImportFailed = bFailed;
}

void UImGuiSystem::DrawSiteImportWindow() {
	USiteImportSubsystem* Importer = GetWorld()->GetSubsystem<USiteImportSubsystem>();
	if (!bShowSiteImportWindow || !Importer) {
		// Measuring and drawing the keep area belong to the panel: closing it stops them
		StopFloorplanClicks();
		return;
	}
	if (!AreaPicker) {
		AreaPicker = MakePimpl<FAreaPickerState>();
	}
	// Another floorplan (opened, loaded with a layout, removed): its own areas from the start, step 1 open if it has none
	if (AreaPicker->FloorplanRevision != Importer->GetFloorplanRevision()) {
		AreaPicker->Reset();
		AreaPicker->FloorplanRevision = Importer->GetFloorplanRevision();
		AreaPicker->bChoosingAreas = Importer->GetAreas().IsEmpty();
	}
	// Built a moment after the last change, once the areas are chosen (a large drawing's whole set of walls isn't
	// built for nothing while they're being chosen)
	if (!AreaPicker->bChoosingAreas) {
		Importer->UpdatePreview();
	}

	// A floating dialog like Save / Load: it's used once per station, not kept docked
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(600.f, 0.f), ImGuiCond_Appearing);
	if (!ImGui::Begin(SiteImportWindowName, &bShowSiteImportWindow, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
		ImGui::End();
		return;
	}

	// --- The picture or drawing
	if (ImGui::Button(ICON_FA_IMAGE "  Open floorplan (picture or DXF)...")) {
		FString Path, Error;
		if (Importer->OpenFileDialog(Path, Error)) {
			if (Importer->LoadFloorplan(Path, Error)) {
				if (Importer->IsDrawing()) {
					SetSiteImportMessage(FString::Printf(TEXT("Opened %s: drag a box round the plan to import (Top view), and round sections (Side view)"),
						*Importer->GetFloorplanName()), false);
				} else {
					// A plan drawn at an angle would give staircase walls: measure its angle straight away (0 for a straight plan)
					FFloorplanSettings Settings = Importer->GetSettings();
					Settings.WallAngle = Importer->DetectWallAngle();
					Importer->SetSettings(Settings);
					SetSiteImportMessage(FMath::IsNearlyZero(Settings.WallAngle, 0.05)
						? FString::Printf(TEXT("Opened %s: drag a box round the plan to import, or Continue for all of it"), *Importer->GetFloorplanName())
						: FString::Printf(TEXT("Opened %s. Its walls run at %.1f degrees: Wall angle set to that"), *Importer->GetFloorplanName(), Settings.WallAngle), false);
				}
				StopFloorplanClicks();
			} else {
				SetSiteImportMessage(Error, true);
			}
		} else if (!Error.IsEmpty()) {
			SetSiteImportMessage(Error, true);
		}
	}
	const bool bUnreadable = !Importer->HasFloorplan() && !Importer->GetSourceFile().IsEmpty();
	if (bUnreadable) {
		// The layout's floorplan couldn't be read: still saved with it until removed
		ImGui::TextColored(ImGuiTheme::FailureColor, "%s couldn't be read", TCHAR_TO_UTF8(*Importer->GetFloorplanName()));
		ImGui::SameLine();
		if (ImGui::SmallButton("Remove")) {
			Importer->ClearFloorplan();
			SetSiteImportMessage(TEXT("Floorplan removed"), false);
		}
		ImGui::SetItemTooltip("It's kept with the layout until removed or replaced by another floorplan.");
	} else if (!Importer->HasFloorplan()) {
		ImGui::TextDisabled("A PNG, JPG or BMP picture, or a DXF drawing.\nA PDF: export the page as PNG. A DWG: convert it to DXF first.");
	} else {
		if (Importer->IsDrawing()) {
			const FDxfDrawing& Drawing = Importer->GetDrawing();
			ImGui::Text("%s  (%d lines on %d layers)", TCHAR_TO_UTF8(*Importer->GetFloorplanName()), Drawing.Segments.Num(), Drawing.Layers.Num());
		} else {
			const FIntPoint Size = Importer->GetFloorplanSize();
			ImGui::Text("%s  (%d x %d px)", TCHAR_TO_UTF8(*Importer->GetFloorplanName()), Size.X, Size.Y);
		}
		bool bShowPicture = Importer->IsShowingPicture();
		if (ImGui::Checkbox("Show on the floor", &bShowPicture)) {
			Importer->SetShowPicture(bShowPicture);
		}
		ImGui::SameLine();
		float Opacity = Importer->GetPictureOpacity();
		ImGui::SetNextItemWidth(120.f);
		if (ImGui::SliderFloat("Opacity", &Opacity, 0.05f, 1.f, "%.2f", ImGuiSliderFlags_AlwaysClamp)) {
			Importer->SetPictureOpacity(Opacity);
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Remove")) {
			Importer->ClearFloorplan();
			StopFloorplanClicks();
			SetSiteImportMessage(TEXT("Floorplan removed; the walls made from it stay"), false);
		}
		ImGui::SetItemTooltip("Takes the floorplan away (and out of the layout when it's next saved). The walls stay.");
	}

	// --- 1 Choose areas (needs the floorplan's picture)
	if (Importer->HasFloorplan()) {
		const EStepState AreaState = Importer->GetAreas().IsValidIndex(Importer->GetImportArea()) ? EStepState::Done
			: SiteImport::HasAreasButNoTop(Importer->GetAreas(), Importer->GetImportArea()) ? EStepState::Problem : EStepState::None;
		TOptional<bool> ForceOpen;
		if (AreaPicker->bApplyOpenState) {
			ForceOpen = AreaPicker->bChoosingAreas;
			AreaPicker->bApplyOpenState = false;
		}
		if (StepHeader("Areas", "1  Choose areas", AreaState, ForceOpen)) {
			DrawAreaStep(*Importer);
		}
	}

	// --- 2 Units and wall layers / scale, 3 Filters. An unreadable drawing has no layers to show (its settings stay
	// saved); a picture's settings are always shown
	const bool bDrawingSettings = Importer->IsDrawing() && !bUnreadable;
	if (bDrawingSettings) {
		const FVector2D PlanSize = Importer->GetDrawingPlanSizeMetres();
		const bool bLayersProblem = PlanSize.GetMax() < USiteImportSubsystem::MinDrawingSizeMetres || Importer->GetDrawingSettings().WallLayers.IsEmpty();
		if (StepHeader("Layers", "2  Units and layers", bLayersProblem ? EStepState::Problem : EStepState::Done)) {
			DrawDrawingLayers(*Importer);
		}
		if (StepHeader("Filters", "3  Filters", EStepState::None, TOptional<bool>(), false)) {
			DrawDrawingFilters(*Importer);
		}
	} else if (!Importer->IsDrawing()) {
		if (StepHeader("Scale", "2  Scale", Importer->HasFloorplan() ? EStepState::Done : EStepState::None)) {
			DrawPictureScale(*Importer);
		}
		if (StepHeader("Filters", "3  Filters", EStepState::None, TOptional<bool>(), false)) {
			DrawPictureFilters(*Importer);
		}
	}

	// --- 4 Preview and Generate
	// No preview while the areas are being chosen: nothing to wait for yet
	const EStepState PreviewState = (!Importer->HasFloorplan() || AreaPicker->bChoosingAreas) ? EStepState::None
		: Importer->IsPreviewPending() ? EStepState::Busy
		: Importer->IsPreviewOk() ? EStepState::Done : EStepState::Problem;
	if (StepHeader("Generate", "4  Preview and generate", PreviewState)) {
		DrawGenerateStep(*Importer);
	}

	if (!SiteImportMessage.IsEmpty()) {
		ImGui::PushStyleColor(ImGuiCol_Text, bSiteImportFailed ? ImGuiTheme::FailureColor : ImGuiTheme::SuccessColor);
		ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*SiteImportMessage));
		ImGui::PopStyleColor();
	}

	ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
	ImGui::TextWrapped("The main floor is centred on the world origin, the top of the plan towards +X; every other Top "
		"view is a floor at its height and shift. The walls are ordinary Wall objects and the slabs Floor objects: fix them with "
		"the gizmo, add start and end points, then save; the floorplan and these settings are saved with the layout. Generating "
		"again replaces the generated walls and slabs (also ones brought back by Ctrl+Z); one Ctrl+Z undoes a Generate or a Clear.");
	ImGui::PopStyleColor();

	ImGui::End();

	DrawFloorplanOverlay();
}

void UImGuiSystem::DrawAreaStep(USiteImportSubsystem& Importer) {
	FAreaPickerState& Picker = *AreaPicker;
	ImGui::TextDisabled("Drag a box round each plan to make walls from (Top view: a floor) and round sections (Side view: never\n"
		"walls). Give each floor its height, and a shift if its plan is drawn beside the others. Everything outside the\n"
		"boxes is left out. No boxes: the whole floorplan, one floor.");

	// --- Toolbar: the kind of the next box, view, suggestions, back to the whole floorplan
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted("New box:");
	for (const EImportAreaKind Kind : { EImportAreaKind::Top, EImportAreaKind::Side }) {
		ImGui::SameLine();
		if (ImGui::RadioButton(TCHAR_TO_UTF8(SiteImport::GetAreaKindName(Kind)), Picker.NewKind == Kind)) {
			Picker.NewKind = Kind;
		}
	}
	ImGui::SameLine();
	if (ImGui::SmallButton(ICON_FA_EXPAND " Fit")) {
		Picker.Centre = FVector2D(0.5, 0.5);
		Picker.Zoom = 1.0;
	}
	ImGui::SetItemTooltip("Shows the whole floorplan. Mouse wheel: zoom; right or middle drag: pan.");
	if (Importer.IsDrawing()) {
		ImGui::SameLine();
		if (ImGui::SmallButton(ICON_FA_WAND_MAGIC_SPARKLES " Suggest areas")) {
			Picker.Suggestions = Importer.SuggestAreas();
			SetSiteImportMessage(Picker.Suggestions.IsEmpty() ? FString(TEXT("No separate views found: drag the boxes by hand"))
				: FString::Printf(TEXT("%d views found (orange): click one to add it, or Add all"), Picker.Suggestions.Num()), false);
		}
		ImGui::SetItemTooltip("Finds the separate views in the drawing (plans, sections) and their titles.\n"
			"Only suggestions: plans drawn touching come out as one.");
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(!Importer.HasKeepArea() && Importer.GetAreas().IsEmpty());
	if (ImGui::SmallButton("Whole floorplan")) {
		Importer.ClearKeepArea();	// with areas, removes them all
		Picker.Selected = INDEX_NONE;
		SetSiteImportMessage(TEXT("Walls come from the whole floorplan again"), false);
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Removes every area (and a keep area drawn on the floor): walls come from the whole floorplan.");
	DrawReadAsMetres(Importer);

	DrawAreaPicker(Importer);

	// --- Suggestions not yet added
	if (!Picker.Suggestions.IsEmpty()) {
		ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(SuggestionColour), "Suggested:");
		ImGui::SameLine();
		const bool bAddAll = ImGui::SmallButton("Add all");
		ImGui::SameLine();
		if (ImGui::SmallButton("Dismiss")) {
			Picker.Suggestions.Reset();
		}
		for (int32 Index = Picker.Suggestions.Num() - 1; Index >= 0 && bAddAll; --Index) {
			AcceptSuggestion(Picker, Importer, Index);
		}
		int32 ToAccept = INDEX_NONE;
		for (int32 Index = 0; Index < Picker.Suggestions.Num(); ++Index) {
			const FDxfViewGuess& Guess = Picker.Suggestions[Index];
			ImGui::PushID(Index);
			if (ImGui::SmallButton("Add")) {
				ToAccept = Index;
			}
			ImGui::SameLine();
			ImGui::Text("%s: %s  (%d lines)", TCHAR_TO_UTF8(SiteImport::GetAreaKindName(Guess.Kind)),
				Guess.Title.IsEmpty() ? "no title" : TCHAR_TO_UTF8(*Guess.Title), Guess.NumLines);
			ImGui::PopID();
		}
		if (ToAccept != INDEX_NONE) {
			Picker.Selected = AcceptSuggestion(Picker, Importer, ToAccept);
		}
	}

	// --- The areas. A copy: the rows below change the areas while the list is drawn
	const TArray<FImportArea> Areas = Importer.GetAreas();
	if (!Areas.IsEmpty()) {
		ImGui::SeparatorText("Areas");
		if (ImGui::BeginTable("##Areas", 6, ImGuiTableFlags_SizingFixedFit)) {
			ImGui::TableSetupColumn("Main", ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthFixed, 100.f);
			ImGui::TableSetupColumn("Height", ImGuiTableColumnFlags_WidthFixed, 70.f);
			ImGui::TableSetupColumn("Shift right, up", ImGuiTableColumnFlags_WidthFixed, 140.f);
			ImGui::TableSetupColumn("Remove", ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableHeadersRow();
			for (int32 Index = 0; Index < Areas.Num(); ++Index) {
				const FImportArea& Area = Areas[Index];
				ImGui::PushID(Index);
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				if (Area.Kind == EImportAreaKind::Top) {
					if (ImGui::RadioButton("##Import", Importer.GetImportArea() == Index)) {
						Importer.SetImportArea(Index);
					}
					ImGui::SetItemTooltip("The main floor: it's placed at the middle of the world (with the drawing's own (0, 0), where\n"
						"that is), and its picture is the one on the floor you click on. Every Top view is a floor.");
				}
				ImGui::TableNextColumn();
				char Name[128];
				FCStringAnsi::Strncpy(Name, TCHAR_TO_UTF8(*Area.Name), UE_ARRAY_COUNT(Name));
				ImGui::SetNextItemWidth(-FLT_MIN);
				if (Picker.Selected == Index) {
					ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::ColorConvertU32ToFloat4(WithAlpha(AreaColour(Area.Kind), 90)));
				}
				ImGui::InputText("##Name", Name, UE_ARRAY_COUNT(Name));
				if (Picker.Selected == Index) {
					ImGui::PopStyleColor();
				}
				if (ImGui::IsItemDeactivatedAfterEdit()) {
					FImportArea Renamed = Area;
					Renamed.Name = UTF8_TO_TCHAR(Name);
					Importer.SetArea(Index, Renamed);
				}
				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(-FLT_MIN);
				if (ImGui::BeginCombo("##Kind", TCHAR_TO_UTF8(SiteImport::GetAreaKindName(Area.Kind)))) {
					for (const EImportAreaKind Kind : { EImportAreaKind::Top, EImportAreaKind::Side }) {
						if (ImGui::Selectable(TCHAR_TO_UTF8(SiteImport::GetAreaKindName(Kind)), Area.Kind == Kind) && Area.Kind != Kind) {
							FImportArea Changed = Area;
							Changed.Kind = Kind;
							Importer.SetArea(Index, Changed);
						}
					}
					ImGui::EndCombo();
				}
				ImGui::TableNextColumn();
				if (Area.Kind == EImportAreaKind::Top) {
					double Height = Area.FloorHeight;
					ImGui::SetNextItemWidth(-FLT_MIN);
					if (DragMetres("##Height", Height, 0.05, -SiteImport::MaxFloorHeightMetres, SiteImport::MaxFloorHeightMetres, "%.2f m")) {
						Importer.SetFloorHeight(Index, Height);
					}
					ImGui::SetItemTooltip("The floor's height above the level's floor (its walking surface). Floors not at 0 m get\n"
						"slabs under them: from the Floors layers' shapes, else one under the floor's walls.");
					ImGui::TableNextColumn();
					double Shift[2] = { Area.Shift.X, Area.Shift.Y };
					const double MaxShift = SiteImport::MaxFloorShiftMetres;
					const double MinShift = -MaxShift;
					ImGui::SetNextItemWidth(-FLT_MIN);
					if (ImGui::DragScalarN("##Shift", ImGuiDataType_Double, Shift, 2, 0.1f, &MinShift, &MaxShift, "%.2f m", ImGuiSliderFlags_AlwaysClamp)) {
						Importer.SetFloorShift(Index, FVector2D(Shift[0], Shift[1]));
					}
					ImGui::SetItemTooltip("Where the plan really is from where it's drawn, in metres to the plan's right and up: a plan\n"
						"drawn 40 m right of the one below it gets -40, 0. Plans drawn on top of each other: 0, 0.");
				} else {
					ImGui::TableNextColumn();
				}
				ImGui::TableNextColumn();
				if (ImGui::SmallButton(ICON_FA_XMARK)) {
					Importer.RemoveArea(Index);
					Picker.Selected = INDEX_NONE;
				}
				ImGui::SetItemTooltip("Remove this area");
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		if (SiteImport::HasAreasButNoTop(Importer.GetAreas(), Importer.GetImportArea())) {
			ImGui::TextColored(ImGuiTheme::FailureColor, "No Top view: mark the plan to make walls from as one");
		}
	}

	// --- The old way: two clicks on the floor set the import area (or the keep area without areas)
	ImGui::AlignTextToFramePadding();
	ImGui::TextDisabled("Or on the floor:");
	ImGui::SameLine();
	ImGui::BeginDisabled(!bPickingKeepArea && !Importer.IsShowingPicture());
	if (ImGui::SmallButton(bPickingKeepArea ? "Stop drawing" : (Importer.HasKeepArea() ? "Draw the area again" : "Draw the area"))) {
		bPickingKeepArea = !bPickingKeepArea;
		KeepAreaFirstCorner.Reset();
		// Clicks go to one thing at a time: measuring in progress stops (a finished measurement waiting for Set scale stays)
		if (bPickingKeepArea && bMeasuringScale) {
			bMeasuringScale = false;
			MeasurePoints.Reset();
		}
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Click two opposite corners on the floorplan on the floor: only walls inside are made.\n"
		"With areas, this moves the import area (or adds one).");
	if (bPickingKeepArea) {
		ImGui::SameLine();
		ImGui::TextDisabled(!KeepAreaFirstCorner.IsSet() ? "Click one corner" : "Click the opposite corner");
	}

	// --- Continue: on to the other steps (and the preview)
	if (ImGui::Button(ICON_FA_ARROW_RIGHT "  Continue")) {
		Picker.StopDragging();
		Picker.bChoosingAreas = false;
		Picker.bApplyOpenState = true;
		const TArray<FImportArea>& Now = Importer.GetAreas();
		const int32 NumFloors = SiteImport::GetFloorAreaIndices(Now).Num();
		if (Now.IsValidIndex(Importer.GetImportArea()) && NumFloors > 1) {
			SetSiteImportMessage(FString::Printf(TEXT("Walls come from %d floors (main: %s). Check the preview, then Generate"), NumFloors,
				*Now[Importer.GetImportArea()].Name), false);
		} else if (Now.IsValidIndex(Importer.GetImportArea())) {
			SetSiteImportMessage(FString::Printf(TEXT("Walls come from %s. Check the preview, then Generate"), *Now[Importer.GetImportArea()].Name), false);
		} else if (Now.IsEmpty()) {
			SetSiteImportMessage(TEXT("Walls come from the whole floorplan. Check the preview, then Generate"), false);
		} else {
			SetSiteImportMessage(TEXT("Mark the plan to make walls from as a Top view"), true);
		}
	}
}

bool UImGuiSystem::DrawReadAsMetres(USiteImportSubsystem& Importer) {
	if (!Importer.ShouldSuggestMetres()) {
		return false;
	}
	ImGui::SameLine();
	const bool bPressed = ImGui::SmallButton("Read as metres");
	ImGui::SetItemTooltip("The drawing is far too small in its file's units, and the size of a station in metres.");
	if (bPressed) {
		FDxfSettings Settings = Importer.GetDrawingSettings();
		Settings.Units = SiteImport::DxfUnitsMetres;
		Importer.SetDrawingSettings(Settings);
		SetSiteImportMessage(TEXT("Read as metres: the file says another unit, but its plan only makes sense in metres"), false);
	}
	return bPressed;
}

void UImGuiSystem::DrawAreaPicker(USiteImportSubsystem& Importer) {
	FAreaPickerState& Picker = *AreaPicker;
	UTexture2D* Texture = Importer.GetOverviewTexture();
	if (!Texture || Texture->GetSizeX() <= 0 || Texture->GetSizeY() <= 0) {
		ImGui::TextDisabled("(no picture to choose on)");
		return;
	}
	const float Width = FMath::Max(ImGui::GetContentRegionAvail().x, 100.f);
	const float Height = FMath::Clamp(Width * 0.62f, 220.f, 560.f);
	const ImVec2 CanvasMin = ImGui::GetCursorScreenPos();
	ImGui::InvisibleButton("##AreaPicker", ImVec2(Width, Height), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
	const bool bHovered = ImGui::IsItemHovered();
	const bool bActive = ImGui::IsItemActive();
	// The wheel zooms the picture, not the panel
	ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);

	const FPickerView View(Picker, CanvasMin, ImVec2(CanvasMin.x + Width, CanvasMin.y + Height), FVector2D(Texture->GetSizeX(), Texture->GetSizeY()));
	HandlePickerZoomAndPan(Picker, View, bHovered, bActive);
	HandlePickerClicks(Picker, View, Importer, bHovered, [this](const FString& Message, bool bFailed) { SetSiteImportMessage(Message, bFailed); });
	PaintPicker(Picker, View, Importer, Texture, bShowWallPreview);

	if (bHovered && !Picker.bPressed) {
		ImGui::SetTooltip("Drag: a %s box. Drag a corner: resize. Wheel: zoom. Right drag: pan.", TCHAR_TO_UTF8(SiteImport::GetAreaKindName(Picker.NewKind)));
	}
}

void UImGuiSystem::DrawDrawingLayers(USiteImportSubsystem& Importer) {
	// Edited on a copy, handed back when changed (SetDrawingSettings redraws the drawing on the floor when needed)
	FDxfSettings Settings = Importer.GetDrawingSettings();
	const FDxfDrawing& Drawing = Importer.GetDrawing();

	// --- Units: the file's own, or another when it has none or the wrong one
	auto UnitsLabel = [&Drawing](int32 Code) {
		return Code >= 0 ? SiteImport::GetUnitsName(Code) : FString::Printf(TEXT("From the file (%s)"), *SiteImport::GetUnitsName(Drawing.FileUnits));
	};
	if (ImGui::BeginCombo("Drawing units", TCHAR_TO_UTF8(*UnitsLabel(Settings.Units)))) {
		TArray<int32> Choices = SiteImport::GetSupportedUnits();
		Choices.Insert(-1, 0);
		for (const int32 Code : Choices) {
			if (ImGui::Selectable(TCHAR_TO_UTF8(*UnitsLabel(Code)), Settings.Units == Code)) {
				Settings.Units = Code;
			}
		}
		ImGui::EndCombo();
	}
	ImGui::SetItemTooltip("One drawing unit in the real station. Building plans are usually drawn in millimetres.");
	const FVector2D PlanSize = Importer.GetDrawingPlanSizeMetres();
	if (Importer.HasKeepArea() && PlanSize.IsZero()) {
		ImGui::TextColored(ImGuiTheme::FailureColor, "No wall lines inside the %s", TCHAR_TO_UTF8(SiteImport::GetKeepAreaName(Importer.GetAreas())));
	} else if (PlanSize.GetMax() < USiteImportSubsystem::MinDrawingSizeMetres) {
		ImGui::TextColored(ImGuiTheme::FailureColor, "The wall layers cover only %.2f x %.2f m: check the units", PlanSize.Y, PlanSize.X);
	} else {
		ImGui::TextDisabled("The wall layers cover %.1f x %.1f m", PlanSize.Y, PlanSize.X);
	}
	if (DrawReadAsMetres(Importer)) {
		Settings.Units = Importer.GetDrawingSettings().Units;	// the copy mustn't put the old units back
	}

	// --- What each layer becomes
	ImGui::SeparatorText("Layers");
	DrawLayerRoleList(Drawing, Settings);
	if (Drawing.Layers.Num() <= 2 && Drawing.Segments.Num() > 10000) {
		ImGui::TextColored(ImGuiTheme::WarningColor, "Nearly every line is on one layer (an export from a 3D program?):\n"
			"the layers can't tell walls apart. Choose the area carefully; a 3D model (glTF) may import better.");
	}

	if (Drawing.EntitiesSkipped > 0) {
		ImGui::TextDisabled("%d texts, dimensions, hatches, arcs and circles skipped", Drawing.EntitiesSkipped);
	}
	// --- Where the drawing goes: its own (0, 0), or the middle of its wall layers
	ImGui::SeparatorText("World centre");
	bool bOwnOrigin = Settings.bUseDrawingOrigin;
	if (ImGui::Checkbox("Use the drawing's own (0, 0)", &bOwnOrigin)) {
		Importer.SetUseDrawingOrigin(bOwnOrigin);
		Settings = Importer.GetDrawingSettings();
		SetSiteImportMessage(bOwnOrigin ? TEXT("The drawing's (0, 0) is now the world centre: generate again to move the walls")
			: TEXT("The middle of the wall layers is now the world centre: generate again to move the walls"), false);
	}
	ImGui::SetItemTooltip("The drawing's own (0, 0) goes at the world centre and stays there (choosing areas doesn't move it).\n"
		"For a drawing exported from a layout, or one with its (0, 0) on the station: its walls then land where that\n"
		"layout's objects are. Not for a (0, 0) kilometres away (a national grid's): walls more than 2 km out are refused.\n"
		"Off: the middle of the wall layers (or of the import area) is the world centre.");
	if (!Settings.bUseDrawingOrigin && Importer.IsDrawingOriginInsideWallLayers()) {
		ImGui::SameLine();
		ImGui::TextColored(ImGuiTheme::WarningColor, "((0, 0) lies within the drawing: maybe meant)");
	} else if (Settings.bUseDrawingOrigin && Importer.GetDrawingReachMetres() > USiteImportSubsystem::FloorSizeMetres * 0.5) {
		ImGui::SameLine();
		ImGui::TextColored(ImGuiTheme::WarningColor, "(walls reach %.0f m from it: past the floor)", Importer.GetDrawingReachMetres());
	}
	ImGui::BeginDisabled(Settings.bUseDrawingOrigin);
	if (ImGui::SmallButton("Centre on the wall layers")) {
		Importer.CentreDrawingOnWallLayers();
		Settings = Importer.GetDrawingSettings();
		SetSiteImportMessage(TEXT("The wall layers' centre is now at the world origin: generate again to move the walls"), false);
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("The drawing's place is fixed when it's opened (and when areas are chosen), so changing layer roles\n"
		"doesn't move it. This puts the middle of the Walls layers (with areas, the main floor's) at the world origin\n"
		"instead (the walls move when generated again).");
	ImGui::SameLine();
	const FVector2D Origin = SiteImport::GetDxfOrigin(Drawing, Settings);
	ImGui::TextDisabled("World centre at drawing (%.0f, %.0f) %s", Origin.X, Origin.Y,
		TCHAR_TO_UTF8(*SiteImport::GetUnitsName(SiteImport::GetEffectiveUnits(Drawing, Settings))));
	// Read as metres, the World centre box and Centre change the settings themselves and re-read the copy above: fine
	// as only one widget acts in a frame. Hand back what the other widgets changed in the copy
	if (Settings != Importer.GetDrawingSettings()) {
		Importer.SetDrawingSettings(Settings);
	}
}

void UImGuiSystem::DrawDrawingFilters(USiteImportSubsystem& Importer) {
	FDxfSettings Settings = Importer.GetDrawingSettings();
	const FDxfDrawing& Drawing = Importer.GetDrawing();

	// --- Blocks left out, even on a wall layer (doors, furniture)
	if (!Drawing.Blocks.IsEmpty()) {
		ImGui::SeparatorText("Leave out blocks");
		DrawNameChecklist("ExcludedBlocks", "Ticked blocks are never walls (doors, furniture)", Drawing.Blocks.Num(), 6,
			[&Drawing](int32 Index) { return Drawing.Blocks[Index].Name; },
			[&Drawing](int32 Index) { return FString::Printf(TEXT("%d placed, %d lines"), Drawing.Blocks[Index].NumInserts, Drawing.Blocks[Index].NumSegments); },
			Settings.ExcludedBlocks);
		ImGui::SetItemTooltip("Blocks named *U... are dynamic blocks: CAD gives them no readable name. A block nested in\n"
			"another counts as the outer one (a whole plan inserted as one block can't have its doors left out).");
	}

	// --- Walls
	ImGui::SeparatorText("Walls");
	DragMetres("Two lines closer than", Settings.MaxPairGap, 0.01, 0.0, 2.0);
	ImGui::SetItemTooltip("Two parallel lines closer than this are one wall drawn as its two faces: one Wall as thick as\n"
		"they're apart. Keep it below the narrowest corridor.");
	DragMetres("Single-line thickness", Settings.SingleLineThickness, 0.01, ULayoutEditorSystem::MinBlockSize, 2.0);
	ImGui::SetItemTooltip("Thickness of a wall drawn as one line.");
	DragMetres("Ignore lines shorter than", Settings.MinSegmentLength, 0.01, 0.0, 5.0);
	ImGui::SetItemTooltip("Shorter lines on the wall layers (hatching, ticks) aren't made into walls,\n"
		"unless they're part of a longer outline (a small round column).");
	DragMetres("Wall height", Settings.WallHeight, 0.05, 0.5, 20.0);
	if (Settings != Importer.GetDrawingSettings()) {
		Importer.SetDrawingSettings(Settings);
	}
}

void UImGuiSystem::DrawPictureScale(USiteImportSubsystem& Importer) {
	// Edited on a copy, handed back when changed (SetSettings resizes the picture to a new scale)
	FFloorplanSettings Settings = Importer.GetSettings();

	// --- Scale: typed, or measured by clicking the two ends of something of known length on the picture
	DragMetres("Metres per pixel", Settings.MetresPerPixel, 0.0005, USiteImportSubsystem::MinMetresPerPixel, USiteImportSubsystem::MaxMetresPerPixel, "%.4f m");
	ImGui::SetItemTooltip("Real size of one pixel. Easiest: Measure below. By hand: a length you know in metres / its length in pixels.");
	// Clicking on the picture needs it shown (stopping is always possible)
	ImGui::BeginDisabled(!bMeasuringScale && (!Importer.HasFloorplan() || !Importer.IsShowingPicture()));
	if (ImGui::Button(bMeasuringScale ? "Stop measuring" : "Measure on the picture")) {
		const bool bStart = !bMeasuringScale;
		StopFloorplanClicks();
		bMeasuringScale = bStart;
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Click both ends of something whose real length you know (a platform, a gantry line), then type that length.");
	if (bMeasuringScale) {
		ImGui::SameLine();
		ImGui::TextDisabled(MeasurePoints.IsEmpty() ? "Click one end" : "Click the other end");
	} else if (MeasurePoints.Num() == 2 && MeasuredPixels > 0.0) {
		ImGui::Text("Measured %.0f px. Its real length:", MeasuredPixels);
		ImGui::SetNextItemWidth(120.f);
		ImGui::InputDouble("##MeasuredMetres", &MeasuredMetres, 0.0, 0.0, "%.2f m");
		ImGui::SameLine();
		if (ImGui::Button("Set scale")) {
			if (Importer.SetScaleFromMeasurement(MeasuredPixels, MeasuredMetres)) {
				Settings = Importer.GetSettings();
				SetSiteImportMessage(FString::Printf(TEXT("Scale set: %.4f m per pixel"), Settings.MetresPerPixel), false);
				MeasurePoints.Reset();
			} else {
				SetSiteImportMessage(FString::Printf(TEXT("%.2f m over %.0f px is outside %.4f - %.0f m per pixel"), MeasuredMetres, MeasuredPixels,
					USiteImportSubsystem::MinMetresPerPixel, USiteImportSubsystem::MaxMetresPerPixel), true);
			}
		}
	}
	if (Importer.HasFloorplan()) {
		const FVector2D PlanSize = Importer.GetPlanSizeMetres();
		ImGui::TextDisabled("The plan is %.1f x %.1f m", PlanSize.Y, PlanSize.X);
	}
	if (Settings != Importer.GetSettings()) {
		Importer.SetSettings(Settings);
	}
}

void UImGuiSystem::DrawPictureFilters(USiteImportSubsystem& Importer) {
	FFloorplanSettings Settings = Importer.GetSettings();
	// A negative threshold is the automatic one; unticking starts the slider from it
	bool bAutomaticThreshold = Settings.Threshold < 0;
	if (ImGui::Checkbox("Automatic threshold", &bAutomaticThreshold)) {
		Settings.Threshold = bAutomaticThreshold ? -1 : (Importer.HasFloorplan() ? Importer.GetAutomaticThreshold() : 128);
	}
	ImGui::SetItemTooltip("Picks the grey level between the walls and the paper from the picture.");
	if (bAutomaticThreshold) {
		if (Importer.HasFloorplan()) {
			ImGui::SameLine();
			ImGui::TextDisabled("(%d)", Importer.GetAutomaticThreshold());
		}
	} else {
		ImGui::SliderInt("Threshold", &Settings.Threshold, 0, 255, "%d", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SetItemTooltip("Pixels this dark or darker are walls (0 black, 255 white).");
	}
	ImGui::Checkbox("Light walls on dark background", &Settings.bInvert);
	DragMetres("Ignore marks smaller than", Settings.MinMarkSize, 0.01, 0.0, 10.0);
	ImGui::SetItemTooltip("Text, door numbers and symbols smaller than this (on both sides) aren't made into walls.");
	DragMetres("Ignore lines thinner than", Settings.MinLineThickness, 0.01, 0.0, 1.0);
	ImGui::SetItemTooltip("Lines thinner than this aren't made into walls, even where they touch one: door swings,\n"
		"table rules, dimension lines, frames. 0 = off. Keep it below the walls' thickness, and off for a\n"
		"plan that draws its walls as thin lines. Walls along the Wall angle are judged by their real\n"
		"thickness; lines at other angles count as up to 1.4 times thinner.");
	DragMetres("Close gaps up to", Settings.MaxGapWidth, 0.01, 0.0, 2.0);
	ImGui::SetItemTooltip("Fills gaps in walls (e.g. walls drawn as two lines). Keep it below the narrowest doorway,\n"
		"or doorways close. Rounded down to an even number of grid cells: the result says what was used.");
	DragMetres("Grid cell", Settings.CellSize, 0.01, ULayoutEditorSystem::MinBlockSize, 1.0);
	ImGui::SetItemTooltip("Walls are built on a grid this fine (at least one pixel). Coarser: fewer, blockier walls.");
	DragMetres("Wall angle", Settings.WallAngle, 0.1, -45.0, 45.0, "%.1f deg");
	ImGui::SetItemTooltip("The direction the walls run in. A plan drawn or scanned at an angle gives straight walls\n"
		"instead of staircases when this matches it. Detect measures it from the picture.");
	ImGui::SameLine();
	ImGui::BeginDisabled(!Importer.HasFloorplan());
	if (ImGui::SmallButton("Detect")) {
		Settings.WallAngle = Importer.DetectWallAngle();
		SetSiteImportMessage(FString::Printf(TEXT("The walls run at %.1f degrees"), Settings.WallAngle), false);
	}
	ImGui::EndDisabled();
	DragMetres("Wall height", Settings.WallHeight, 0.05, 0.5, 20.0);
	if (Settings != Importer.GetSettings()) {
		Importer.SetSettings(Settings);
	}
}

void UImGuiSystem::DrawGenerateStep(USiteImportSubsystem& Importer) {
	// --- The preview: what Generate would place, drawn in the picker and on the floor
	if (Importer.HasFloorplan()) {
		if (AreaPicker->bChoosingAreas) {
			ImGui::TextDisabled("Press Continue in step 1 to see the preview");
		} else if (Importer.IsPreviewPending()) {
			ImGui::TextDisabled("Updating the preview...");
		} else if (Importer.IsPreviewOk()) {
			const TArray<FSiteImportFloor>& Floors = Importer.GetPreviewFloors();
			if (Floors.Num() > 1) {
				const FString Heading = FString::Printf(TEXT("Would place %s and %s on %d floors:"),
					*USiteImportSubsystem::CountOf(Importer.GetPreviewWallCount(), TEXT("wall"), TEXT("walls")),
					*USiteImportSubsystem::CountOf(Importer.GetPreviewSlabCount(), TEXT("slab"), TEXT("slabs")), Floors.Num());
				ImGui::TextColored(ImGuiTheme::SuccessColor, "%s", TCHAR_TO_UTF8(*Heading));
				for (FSiteImportFloor Floor : Floors) {
					if (Importer.GetAreas().IsValidIndex(Floor.AreaIndex)) {
						Floor.Name = Importer.GetAreas()[Floor.AreaIndex].Name;	// renamed since the preview was built
					}
					ImGui::BulletText("%s", TCHAR_TO_UTF8(*USiteImportSubsystem::DescribeFloor(Floor)));
				}
			} else {
				ImGui::PushStyleColor(ImGuiCol_Text, ImGuiTheme::SuccessColor);
				ImGui::TextWrapped("Would place %s", TCHAR_TO_UTF8(*Importer.GetPreviewMessage()));
				ImGui::PopStyleColor();
			}
		} else if (!Importer.GetPreviewMessage().IsEmpty()) {
			ImGui::PushStyleColor(ImGuiCol_Text, ImGuiTheme::FailureColor);
			ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*Importer.GetPreviewMessage()));
			ImGui::PopStyleColor();
		}
		ImGui::Checkbox("Show the preview (walls red, slabs blue)", &bShowWallPreview);
		ImGui::SetItemTooltip("The walls and slabs Generate would place, drawn in the picture above and on the floor. Nothing is\n"
			"placed until you press Generate walls.");
	}

	// --- Generate / Clear. Both may delete generated walls: take the gizmo off them first (the selection drops deleted
	// objects by itself)
	auto HideGizmoIfOnGeneratedWall = [this, &Importer]() {
		const TArray<AActor*> Generated = Importer.GetGeneratedActors();
		HideGizmoIf([&Generated](const AActor* GizmoTarget) { return Generated.Contains(GizmoTarget); });
	};
	// Not while the timeline shows the past (nor replay playback, which only runs then): Live would put back the walls
	// they removed and keep the ones Generate placed alongside them (the recording doesn't know those)
	const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld());
	const bool bShowingPast = Replay && Replay->IsScrubbing();
	constexpr const char* ShowingPastTip = "The timeline shows a past moment: press Live (or Run from Here) first";
	ImGui::BeginDisabled(!Importer.HasFloorplan() || bShowingPast);
	if (ImGui::Button(ICON_FA_FILE_IMPORT "  Generate walls")) {
		HideGizmoIfOnGeneratedWall();
		FString Message;
		const bool bGenerated = Importer.Generate(Message);
		SetSiteImportMessage(Message, !bGenerated);
	}
	ImGui::EndDisabled();
	if (bShowingPast) {
		ImGui::SetItemTooltip("%s", ShowingPastTip);
	}
	const int32 NumGenerated = Importer.GetGeneratedCount();
	ImGui::SameLine();
	ImGui::BeginDisabled(NumGenerated == 0 || bShowingPast);
	if (ImGui::Button(TCHAR_TO_UTF8(*FString::Printf(TEXT("%s  Clear generated (%d)###ClearGenerated"), UTF8_TO_TCHAR(ICON_FA_TRASH), NumGenerated)))) {
		HideGizmoIfOnGeneratedWall();
		SetSiteImportMessage(FString::Printf(TEXT("Removed %d generated walls and slabs"), Importer.ClearGenerated()), false);
	}
	ImGui::EndDisabled();
	if (bShowingPast) {
		ImGui::SetItemTooltip("%s", ShowingPastTip);
	}
}

void UImGuiSystem::StopFloorplanClicks() {
	bMeasuringScale = false;
	MeasurePoints.Reset();
	bPickingKeepArea = false;
	KeepAreaFirstCorner.Reset();
	if (AreaPicker) {
		AreaPicker->StopDragging();
	}
}

bool UImGuiSystem::HandleFloorplanClick() {
	if (!IsTakingFloorplanClicks()) {
		return false;
	}
	USiteImportSubsystem* Importer = GetWorld()->GetSubsystem<USiteImportSubsystem>();
	// Measuring is for pictures (a drawing's scale is its units); the keep area for either
	if (!Importer || !Importer->HasFloorplan() || (bMeasuringScale && Importer->IsDrawing())) {
		StopFloorplanClicks();
		return false;
	}

	FVector Point;
	if (bPickingKeepArea) {
		ImGui::SetTooltip(!KeepAreaFirstCorner.IsSet() ? "Click one corner of the area to keep" : "Click the opposite corner");
		if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && GetFloorPointUnderMouse(Point)) {
			if (!KeepAreaFirstCorner.IsSet()) {
				KeepAreaFirstCorner = Point;
			} else {
				const bool bSet = Importer->SetKeepAreaFromWorld(KeepAreaFirstCorner.GetValue(), Point);
				SetSiteImportMessage(bSet ? TEXT("Area set: only walls inside it are made") : TEXT("That's not an area over the plan's walls: draw it again"), !bSet);
				bPickingKeepArea = false;
				KeepAreaFirstCorner.Reset();
			}
		}
		return true;
	}

	ImGui::SetTooltip(MeasurePoints.IsEmpty() ? "Click one end of something you know the length of" : "Click the other end");
	if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && GetFloorPointUnderMouse(Point)) {
		MeasurePoints.Add(Point);
		if (MeasurePoints.Num() == 2) {
			bMeasuringScale = false;
			MeasuredPixels = Importer->GetPixelsBetween(MeasurePoints[0], MeasurePoints[1]);
		}
	}
	return true;
}

bool UImGuiSystem::GetFloorPointUnderMouse(FVector& OutPoint) const {
	// The picture's plane, not a trace: walls on the picture mustn't stop the click
	const APlayerController* PlayerController = GetWorld()->GetFirstPlayerController();
	FVector RayOrigin, RayDirection;
	if (!PlayerController || !PlayerController->DeprojectMousePositionToWorld(RayOrigin, RayDirection) || RayDirection.Z > -UE_KINDA_SMALL_NUMBER) {
		return false;
	}
	const USiteImportSubsystem* Importer = GetWorld()->GetSubsystem<USiteImportSubsystem>();
	const double PlaneZ = Importer ? Importer->GetMainPictureZ() : AFloorplanUnderlay::HeightAboveGround;
	OutPoint = RayOrigin + RayDirection * ((PlaneZ - RayOrigin.Z) / RayDirection.Z);
	return true;
}

void UImGuiSystem::DrawFloorplanOverlay() const {
	ImDrawList* DrawList = ImGui::GetBackgroundDrawList(ImGui::GetMainViewport());
	// A closed outline through the corners (world), skipping edges with a corner behind the camera
	auto DrawOutline = [this, DrawList](TConstArrayView<FVector> Corners, ImU32 Colour, float Thickness) {
		for (int32 Index = 0; Index < Corners.Num(); ++Index) {
			FVector2D From, To;
			if (ProjectToImGui(Corners[Index], From) && ProjectToImGui(Corners[(Index + 1) % Corners.Num()], To)) {
				DrawList->AddLine(ImVec2(float(From.X), float(From.Y)), ImVec2(float(To.X), float(To.Y)), Colour, Thickness);
			}
		}
	};
	const USiteImportSubsystem* Importer = GetWorld()->GetSubsystem<USiteImportSubsystem>();

	// The walls Generate would place (one frame behind while the camera moves, as everything ImGui draws over the 3D view):
	// each corner projected once with the view worked out once, walls wholly off screen skipped
	if (Importer && bShowWallPreview && !Importer->IsPreviewPending() && Importer->IsPreviewOk()) {
		const FFloorProjector Projector(GetWorld()->GetFirstPlayerController());
		const ImGuiViewport* MainViewport = ImGui::GetMainViewport();
		const FBox2D Screen(FVector2D(MainViewport->Pos.x, MainViewport->Pos.y),
			FVector2D(MainViewport->Pos.x + MainViewport->Size.x, MainViewport->Pos.y + MainViewport->Size.y));
		auto DrawBoxes = [&](const TArray<FVector>& Corners, ImU32 Colour, float Thickness) {
			ImVec2 Points[4];
			for (int32 Index = 0; Index + 3 < Corners.Num(); Index += 4) {
				FBox2D Extent(ForceInit);
				bool bInFront = true;
				for (int32 Corner = 0; Corner < 4 && bInFront; ++Corner) {
					bInFront = Projector.Project(Corners[Index + Corner], Points[Corner]);
					Extent += FVector2D(Points[Corner].x, Points[Corner].y);
				}
				if (bInFront && Extent.Intersect(Screen)) {
					DrawList->AddPolyline(Points, 4, Colour, Thickness, ImDrawFlags_Closed);
				}
			}
		};
		DrawBoxes(Importer->GetPreviewSlabCorners(), PreviewSlabColour, 2.f);
		DrawBoxes(Importer->GetPreviewCorners(), PreviewWallColour, 1.5f);
	}

	// The keep area (with areas, the import area): the one being drawn (to the mouse), or the one set
	FVector Mouse;
	if (bPickingKeepArea && KeepAreaFirstCorner.IsSet() && GetFloorPointUnderMouse(Mouse)) {
		const FVector& First = KeepAreaFirstCorner.GetValue();
		DrawOutline({ First, FVector(Mouse.X, First.Y, First.Z), FVector(Mouse.X, Mouse.Y, First.Z), FVector(First.X, Mouse.Y, First.Z) },
			ImGuiTheme::HighlightColor, 2.f);
	} else if (Importer) {
		TArray<FVector> Corners;
		if (Importer->IsShowingPicture() && Importer->GetKeepAreaWorldCorners(Corners)) {
			DrawOutline(Corners, ImGuiTheme::HighlightColor, 2.f);
		}
	}

	if (MeasurePoints.IsEmpty()) {
		return;
	}
	// The line being measured: to the mouse while waiting for the second click
	FVector End;
	bool bHasEnd = true;
	if (MeasurePoints.Num() == 2) {
		End = MeasurePoints[1];
	} else {
		bHasEnd = GetFloorPointUnderMouse(End);
	}
	FVector2D Start2D, End2D;
	if (!ProjectToImGui(MeasurePoints[0], Start2D)) {
		return;
	}
	const ImVec2 Start(float(Start2D.X), float(Start2D.Y));
	DrawList->AddCircleFilled(Start, 5.f, ImGuiTheme::HighlightColor);
	if (bHasEnd && ProjectToImGui(End, End2D)) {
		const ImVec2 EndPoint(float(End2D.X), float(End2D.Y));
		DrawList->AddLine(Start, EndPoint, ImGuiTheme::HighlightColor, 2.f);
		DrawList->AddCircleFilled(EndPoint, 5.f, ImGuiTheme::HighlightColor);
	}
}
