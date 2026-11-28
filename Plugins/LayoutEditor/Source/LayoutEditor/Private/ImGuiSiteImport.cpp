// The Import Floorplan panel of UImGuiSystem (File > Import floorplan), in four steps: choosing areas on the whole
// floorplan, a drawing's units and wall layers or a picture's scale, the filters, and the preview and Generate. Also its
// clicks on the floor (measuring the scale, drawing the keep area) and what it draws over the 3D view: kept out of
// ImGuiSystem.cpp, which is long enough.

#include "ImGuiSystem.h"
#include "ImGuiTheme.h"
#include "Algo/Count.h"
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
#include "CrowdSimulationSubsystem.h"
#include "SpawnerWaypoint.h"
#include "ThirdParty/IconsFontAwesome6.h"

#include <imgui.h>

namespace {
	/** A press that moves less than this (pixels) is a click, not a drag */
	constexpr float ClickSlopPixels = 4.f;
}

/**
 * The layer or block hovered in steps 2 and 3 (a layer's or block's row) and what it holds, highlighted in its row's
 * tooltip and in step 1's picker. A row hovered shows it at once (Show: its tooltip has it the same frame). Step 1 is
 * drawn before steps 2 and 3, so the picker shows the row hovered last frame: each frame starts with ShowHovered, which
 * also clears it when no row was hovered.
 */
struct FDrawingHighlightState {
	/** Painted this frame, and what it holds (SiteImport::FindHighlightParts, worked out when it changes) */
	FDxfHighlight Shown;
	FDxfHighlightParts Parts;

	/** The row hovered this frame so far */
	FDxfHighlight Hovered;

	void Show(const FDxfDrawing& Drawing, const FDxfHighlight& Highlight) {
		if (Highlight != Shown) {
			Shown = Highlight;
			Parts = SiteImport::FindHighlightParts(Drawing, Highlight);
		}
	}

	/** Starts a frame: shows the row hovered last frame (or nothing), and collects this frame's afresh */
	void ShowHovered(const FDxfDrawing& Drawing) {
		Show(Drawing, Hovered);
		Hovered = FDxfHighlight();
	}
};

/** What a click in the area picker does: draw and select areas, pick a side view's levels, or align a floor by two points */
enum class EAreaPickerMode { Areas, Levels, Alignment };

/**
 * The area picker's state: what part of the overview picture is shown, a box being drawn or an area's corner being
 * dragged (in fractions of the picture), the area selected in the list, the suggestions shown, a floor being aligned,
 * and the layer or block highlighted (steps 2 and 3 set it; kept here so another floorplan clears it with the rest)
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

	/** Set through StartPickingLevels, StartAligning and ReturnToAreasMode only */
	EAreaPickerMode Mode = EAreaPickerMode::Areas;

	/**
	 * Aligning a floor (EAreaPickerMode::Alignment): the floor to move (INDEX_NONE: the one the first click is on) and the
	 * point clicked on it (floorplan units), set by the first click
	 */
	int32 FloorToAlign = INDEX_NONE;
	TOptional<FVector2D> PointOnFloorToAlign;

	/** The floor last aligned by clicks and the one it was lined up with: its ghost is drawn over that one while it's selected */
	int32 LastAlignedFloor = INDEX_NONE;
	int32 LastReferenceFloor = INDEX_NONE;

	/** Step 1 is open (after opening a floorplan) or closed (after Continue); applied once when it changes */
	bool bChoosingAreas = true;
	bool bApplyOpenState = true;

	/** The Simple view's picture: zoom and pan only, no box drawn or corner dragged (set while it's drawn) */
	bool bViewOnly = false;

	/** A step header (its Id) a Fix in the Simple view asked to open in All settings: opened once, then the user's */
	const char* PendingOpenStep = nullptr;

	/** Takes PendingOpenStep if it's this step's: true once (open it), else unset */
	TOptional<bool> TakePendingOpen(const char* StepId) {
		if (PendingOpenStep && FCStringAnsi::Strcmp(PendingOpenStep, StepId) == 0) {
			PendingOpenStep = nullptr;
			return true;
		}
		return TOptional<bool>();
	}

	/** USiteImportSubsystem::GetFloorplanRevision this state is for: another floorplan starts afresh */
	int32 FloorplanRevision = INDEX_NONE;

	FDrawingHighlightState Highlight;

	void Reset() {
		*this = FAreaPickerState();
	}

	void StopDragging() {
		bPressed = false;
		DragArea = INDEX_NONE;
	}

	bool IsPickingLevels() const { return Mode == EAreaPickerMode::Levels; }
	bool IsAligning() const { return Mode == EAreaPickerMode::Alignment; }

	/** Clicks pick the selected side view's levels (aligning a floor stops: one thing at a time) */
	void StartPickingLevels() {
		ReturnToAreasMode();
		Mode = EAreaPickerMode::Levels;
	}

	/** Clicks align a floor (FloorIndex INDEX_NONE: the one the first click is on); level picking stops */
	void StartAligning(int32 FloorIndex) {
		ReturnToAreasMode();
		Mode = EAreaPickerMode::Alignment;
		FloorToAlign = FloorIndex;
	}

	/** Back to drawing and selecting areas: level picking or aligning stops */
	void ReturnToAreasMode() {
		Mode = EAreaPickerMode::Areas;
		FloorToAlign = INDEX_NONE;
		PointOnFloorToAlign.Reset();
	}

	/** The areas were removed or their indices moved: nothing kept points at them any more */
	void ForgetAreas() {
		Selected = INDEX_NONE;
		LastAlignedFloor = LastReferenceFloor = INDEX_NONE;
		ReturnToAreasMode();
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
	const ImU32 PreviewBarrierColour = IM_COL32(240, 140, 20, 230);
	const ImU32 PreviewPillarColour = IM_COL32(30, 165, 75, 230);
	const ImU32 PreviewBoxColour = IM_COL32(105, 105, 115, 230);
	const ImU32 PreviewGantryColour = IM_COL32(0, 170, 200, 230);
	const ImU32 PreviewEscalatorColour = IM_COL32(215, 175, 0, 230);
	const ImU32 PreviewStairColour = IM_COL32(160, 95, 40, 230);
	const ImU32 PreviewSpawnerColour = IM_COL32(215, 40, 150, 230);
	const ImU32 PreviewWaypointColour = IM_COL32(120, 60, 210, 230);
	const ImU32 OriginColour = IM_COL32(20, 160, 60, 255);
	const ImU32 LevelColour = IM_COL32(0, 150, 170, 255);
	/** The level or point a click would pick (section levels, aligning floors) */
	const ImU32 SnapColour = IM_COL32(255, 120, 0, 255);
	const ImU32 HighlightColour = IM_COL32(225, 0, 225, 255);
	/** A floor's ghost (where its plan lands on another's): a drawing's lines, and the tint of a picture's part (lighter: its paper is white too) */
	const ImU32 AlignGhostColour = IM_COL32(0, 175, 215, 170);
	const ImU32 AlignGhostPictureTint = IM_COL32(0, 175, 215, 80);

	/** How much the rest of the picture fades while a layer or block is highlighted (alpha of the white over it) */
	constexpr uint8 HighlightFadeAlpha = 190;

	/**
	 * A highlighted layer with more lines (or inserts, or texts) than this has them left out of the picker, and with more
	 * than the tooltip's (a small picture) out of the tooltip: the box round them still shows where they are (a whole plan
	 * on one layer)
	 */
	constexpr int32 MaxPickerHighlightItems = 100000;

	/** A floor's ghost with more lines than this is drawn as its box only: the selected floor's is drawn every frame step 1 is open */
	constexpr int32 MaxGhostLines = 20000;
	constexpr int32 MaxTooltipHighlightItems = 5000;

	/** A highlighted layer's lines (whole pixels: ImGui draws those fastest) */
	constexpr float HighlightLineThickness = 2.f;

	/** Half the side of the square at each of a highlighted layer's texts, and the margin of the box round it all (pixels) */
	constexpr float HighlightTextMarkPixels = 3.f;
	constexpr float HighlightBoxMarginPixels = 2.f;

	/**
	 * A highlighted layer or block whose box is smaller than this on screen (pixels) gets a ring round it, to be found
	 * zoomed out; the ring's radius is larger, so it shows round the speck
	 */
	constexpr float MinHighlightBoxPixels = 8.f;
	constexpr float HighlightRingRadiusPixels = 12.f;

	/** Width of the picture in the tooltip of a hovered layer or block, and the limits of its height (pixels) */
	constexpr float HighlightTooltipWidth = 360.f;
	constexpr float HighlightTooltipMinHeight = 120.f;
	constexpr float HighlightTooltipMaxHeight = 300.f;

	/** Grab distance of an area's corner in the picker, pixels */
	constexpr float CornerGrabPixels = 7.f;

	/** How near the mouse (pixels) a click snaps: to a section's line as a level, to a floor's point when aligning floors */
	constexpr float SnapPixels = 8.f;

	/** Magnification of one wheel notch in the picker, and the most */
	constexpr double PickerZoomStep = 1.25;
	constexpr double MaxPickerZoom = 400.0;

	ImU32 AreaColour(EImportAreaKind Kind) {
		return Kind == EImportAreaKind::Side ? SideAreaColour : TopAreaColour;
	}

	/**
	 * Whether a previewed object is drawn with its way (an outline and an arrow): gantries (through) and escalators (up),
	 * and stairs that slope (up). Not FDxfObject::HasDirection, which also means placed as its actor
	 */
	bool ShowsWay(const FDxfObject& Object) {
		return Object.HasDirection() || (Object.Role == EDxfLayerRole::Stairs && Object.Box.Size.Z > 0.0);
	}

	/** A previewed object's colour, by the kind it's placed as */
	ImU32 PreviewObjectColour(const FDxfObject& Object) {
		switch (USiteImportSubsystem::GetObjectKind(Object)) {
		case ESiteImportObjectKind::Barrier: return PreviewBarrierColour;
		case ESiteImportObjectKind::Pillar: return PreviewPillarColour;
		case ESiteImportObjectKind::Box: return PreviewBoxColour;
		case ESiteImportObjectKind::Gantry: case ESiteImportObjectKind::AccessibleGantry: return PreviewGantryColour;
		case ESiteImportObjectKind::Escalator: case ESiteImportObjectKind::SingleLaneEscalator: return PreviewEscalatorColour;
		case ESiteImportObjectKind::Stair: return PreviewStairColour;
		}
		return PreviewBoxColour;
	}

	/** A previewed spawner's or waypoint's colour */
	ImU32 PreviewLabelPointColour(const FDxfLabelPoint& Point) {
		return Point.bSpawner ? PreviewSpawnerColour : PreviewWaypointColour;
	}

	/** A previewed label's name is written beside it once its square is at least this big on screen (pixels): not a smudge of names zoomed out */
	constexpr float MinLabelPointNamePixels = 6.f;

	/**
	 * An arrow across a previewed gantry or escalator, from the middle of its back edge (corners 0 and 3) to its front
	 * (corners 1 and 2), on screen
	 */
	void DrawDirectionArrow(ImDrawList& DrawList, const ImVec2 (&Quad)[4], ImU32 Colour, float Thickness) {
		const ImVec2 Back((Quad[0].x + Quad[3].x) * 0.5f, (Quad[0].y + Quad[3].y) * 0.5f);
		const ImVec2 Front((Quad[1].x + Quad[2].x) * 0.5f, (Quad[1].y + Quad[2].y) * 0.5f);
		const FVector2D Way(Front.x - Back.x, Front.y - Back.y);
		const double Length = Way.Size();
		if (Length < 4.0) {
			return;	// too small to see
		}
		const FVector2D Along = Way / Length;
		const FVector2D Across(-Along.Y, Along.X);
		const double Head = FMath::Min(Length * 0.35, 10.0);
		auto At = [&Front](const FVector2D& Offset) { return ImVec2(Front.x + float(Offset.X), Front.y + float(Offset.Y)); };
		DrawList.AddLine(Back, Front, Colour, Thickness);
		DrawList.AddLine(Front, At(-Along * Head + Across * Head * 0.6), Colour, Thickness);
		DrawList.AddLine(Front, At(-Along * Head - Across * Head * 0.6), Colour, Thickness);
	}

	ImU32 WithAlpha(ImU32 Colour, uint8 Alpha) {
		return (Colour & ~IM_COL32_A_MASK) | (ImU32(Alpha) << IM_COL32_A_SHIFT);
	}

	/** DragScalar on a double setting in metres (or another unit given in Format), clamped to [Min, Max]. Returns true when it changed. */
	bool DragMetres(const char* Label, double& Value, double Speed, double Min, double Max, const char* Format = "%.2f m") {
		return ImGui::DragScalar(Label, ImGuiDataType_Double, &Value, float(Speed), &Min, &Max, Format, ImGuiSliderFlags_AlwaysClamp);
	}

	/**
	 * The mouse is over the list row just ended (a group, EndGroup): across the window's width and down to the next row
	 * (the spacing below it included, so moving between rows never leaves both), in this window, not covered by another,
	 * also while an item is held. IsItemHovered isn't used: a group of a checkbox and plain text forwards its hover only
	 * while the checkbox is under the mouse
	 */
	bool IsRowHovered() {
		const float Left = ImGui::GetWindowPos().x;
		const ImVec2 Min(Left, ImGui::GetItemRectMin().y);
		const ImVec2 Max(Left + ImGui::GetWindowWidth(), ImGui::GetItemRectMax().y + ImGui::GetStyle().ItemSpacing.y);
		return ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(Min, Max);
	}

	/** Height of a scrolling list of Num rows, at most MaxRows of them shown */
	float GetListHeight(int32 Num, int32 MaxRows) {
		const float RowHeight = ImGui::GetFrameHeightWithSpacing();
		return FMath::Min(RowHeight * Num, RowHeight * MaxRows) + ImGui::GetStyle().WindowPadding.y;
	}

	/**
	 * All / None buttons, a hint, and a scrolling list (at most MaxRows high) of Num names with a checkbox each and a
	 * detail beside it, ticked when in Ticked (case ignored, as CAD names are); ticking adds the name, unticking removes it.
	 * Id keeps the widgets of two lists apart. Returns the row under the mouse, or INDEX_NONE
	 */
	int32 DrawNameChecklist(const char* Id, const char* Hint, int32 Num, int32 MaxRows, TFunctionRef<FString(int32)> Name,
		TFunctionRef<FString(int32)> Detail, TArray<FString>& Ticked) {
		int32 HoveredRow = INDEX_NONE;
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
				ImGui::BeginGroup();
				if (ImGui::Checkbox(TCHAR_TO_UTF8(*FString::Printf(TEXT("%s##%d"), *ItemName, Index)), &bTicked)) {
					if (bTicked) {
						Ticked.Add(ItemName);
					} else {
						Ticked.RemoveAll(IsThis);
					}
				}
				ImGui::SameLine();
				ImGui::TextDisabled("%s", TCHAR_TO_UTF8(*Detail(Index)));
				ImGui::EndGroup();
				if (IsRowHovered()) {
					HoveredRow = Index;
				}
			}
		}
		ImGui::EndChild();
		ImGui::PopID();
		return HoveredRow;
	}

	/** What a layer holds: its lines, and its closed shapes, blocks and texts when it has any */
	FString LayerDetail(const FDxfLayer& Layer) {
		FString Detail = FString::Printf(TEXT("%d lines"), Layer.NumSegments);
		if (Layer.NumShapes > 0) {
			Detail += FString::Printf(TEXT(", %d closed shapes"), Layer.NumShapes);
		}
		if (Layer.NumInserts > 0) {
			Detail += FString::Printf(TEXT(", %d blocks"), Layer.NumInserts);
		}
		if (Layer.NumTexts > 0) {
			Detail += FString::Printf(TEXT(", %d texts"), Layer.NumTexts);
		}
		return Detail;
	}

	/** What a block is: how often it's placed and the lines it drew in all */
	FString BlockDetail(const FDxfBlock& Block) {
		return FString::Printf(TEXT("%d placed, %d lines"), Block.NumInserts, Block.NumSegments);
	}

	/** The layer row the user is on in the layer list: under the mouse, or with its role combo open */
	struct FLayerRowFocus {
		int32 LayerIndex = INDEX_NONE;
		bool bRoleComboOpen = false;
	};

	/**
	 * All walls / All ignored buttons, a hint, and a scrolling list of the drawing's layers, each with a combo of its role
	 * (SiteImport::AllLayerRoles) and what it holds (LayerDetail). Changes the roles in Settings. Returns the row the user
	 * is on (no layer when none)
	 */
	FLayerRowFocus DrawLayerRoleList(const FDxfDrawing& Drawing, FDxfSettings& Settings) {
		FLayerRowFocus Focus;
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
		ImGui::TextDisabled("Walls: its lines are walls (A-WALL). Floors: slabs under floors. Barriers ... Stairs: those objects (hover)");
		ImGui::SetItemTooltip("Walls: its lines become walls (e.g. A-WALL).\n"
			"Floors: its closed shapes become the slabs under floors (at 0 m too) and landings.\n"
			"Barriers: its lines become barriers (railings, partitions), made as walls are.\n"
			"Boxes: its closed shapes and blocks become boxes (equipment, kiosks).\n"
			"Pillars: its blocks and closed shapes become pillars (round) or boxes (square), up to the floor above.\n"
			"%s", TCHAR_TO_UTF8(*FString::Printf(TEXT("Gantries: its blocks (cabinets side by side) become fare gantries, one per passage, through along\n"
			"    the block's own axis; accessible ones when the passage is %.1f m or wider.\n"
			"Escalators: its rectangles and blocks (the escalator with a %.0f m landing at each end) become escalators,\n"
			"    up to the floor at one end; down when a text beside it says DN.\n"
			"Stairs: its rectangles and blocks (a flight's outline) become sloping slabs, from the floor or landing at one\n"
			"    end up to the one it arrives at the other (e.g. A-STAIR, RAMP).\n"
			"Labels: its texts become spawners (SPAWN <name>, on the rectangle beside it: its spawn area) and\n"
			"    waypoints (any other text, named by it, on the small cross or circle beside it). Spawners come\n"
			"    with no steps: give them steps after Generate (kept when you generate again)."),
			SiteImport::MinAccessibleGantryWidthMetres, SiteImport::EscalatorLandingMetres)));
		if (ImGui::BeginChild("##List", ImVec2(0.f, GetListHeight(Drawing.Layers.Num(), 8)), ImGuiChildFlags_Borders)) {
			for (int32 Index = 0; Index < Drawing.Layers.Num(); ++Index) {
				const FDxfLayer& Layer = Drawing.Layers[Index];
				ImGui::PushID(Index);
				const EDxfLayerRole Role = SiteImport::GetLayerRole(Settings, Layer.Name);
				ImGui::BeginGroup();
				ImGui::SetNextItemWidth(90.f);
				if (ImGui::BeginCombo("##Role", TCHAR_TO_UTF8(SiteImport::GetLayerRoleName(Role)))) {
					// Its lines stay highlighted while its role is chosen
					Focus.LayerIndex = Index;
					Focus.bRoleComboOpen = true;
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
				ImGui::TextDisabled("%s", TCHAR_TO_UTF8(*LayerDetail(Layer)));
				ImGui::EndGroup();
				if (!Focus.bRoleComboOpen && IsRowHovered()) {
					Focus.LayerIndex = Index;
				}
				ImGui::PopID();
			}
		}
		ImGui::EndChild();
		ImGui::PopID();
		return Focus;
	}

	/**
	 * The heights of the objects the layers' roles make, for the roles some layer has (a drawing has no heights of its
	 * own). Changes them in Settings
	 */
	void DrawObjectHeights(FDxfSettings& Settings) {
		// Roles are one per layer (FDxfSettings::Sanitize); a role for a layer the drawing hasn't any more makes no object, but costs a field only
		auto HasRole = [&Settings](EDxfLayerRole Role) {
			return Settings.LayerRoles.ContainsByPredicate([Role](const FDxfLayerRole& LayerRole) { return LayerRole.Role == Role; });
		};
		const bool bBarriers = HasRole(EDxfLayerRole::Barriers);
		const bool bBoxes = HasRole(EDxfLayerRole::Boxes);
		const bool bPillars = HasRole(EDxfLayerRole::Pillars);
		const bool bEscalators = HasRole(EDxfLayerRole::Escalators);
		if (!bBarriers && !bBoxes && !bPillars && !bEscalators) {
			return;
		}
		ImGui::TextDisabled("A drawing has no heights: its objects get these (each can be changed after Generate)");
		if (bBarriers) {
			DragMetres("Barrier height", Settings.BarrierHeight, 0.05, 0.05, 20.0);
		}
		if (bBoxes) {
			DragMetres("Box height", Settings.BoxHeight, 0.05, 0.05, 20.0);
		}
		if (bPillars) {
			DragMetres("Pillar height on the top floor", Settings.TopFloorPillarHeight, 0.05, 0.05, 50.0);
			ImGui::SetItemTooltip("Pillars on a floor with another above it reach up to that floor's slab; on the top floor\n"
				"(or with no floors marked) they are this tall.");
		}
		if (bEscalators) {
			DragMetres("Escalator rise on the top floor", Settings.TopFloorEscalatorRise, 0.05, 0.05, 50.0);
			ImGui::SetItemTooltip("An escalator rises to the floor (or landing) at one of its ends. When neither end meets another\n"
				"floor, it rises to the floor above, or by this much on the top floor (or with no floors marked).");
		}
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

	/** What Generate and Clear (and Make the layout) say while the timeline shows a past moment */
	constexpr const char* ShowingPastTip = "The timeline shows a past moment: press Live (or Run from Here) first";

	/** The step headers' IDs (StepHeader); a Fix in the Simple view opens a step by its ID (FAreaPickerState::PendingOpenStep) */
	namespace SiteImportStepIds {
		constexpr const char* Areas = "Areas";
		constexpr const char* Layers = "Layers";
		constexpr const char* Scale = "Scale";
		constexpr const char* Filters = "Filters";
		constexpr const char* Generate = "Generate";
	}

	/** The preview's colours, each a small square in its colour before what it outlines, wrapped to the panel's width */
	void DrawPreviewLegend() {
		struct FLegendEntry {
			ImU32 Colour;
			const char* Label;
		};
		const FLegendEntry Entries[] = {
			{ PreviewWallColour, "walls" }, { PreviewSlabColour, "floors" }, { PreviewBarrierColour, "barriers" },
			{ PreviewPillarColour, "pillars" }, { PreviewBoxColour, "boxes" }, { PreviewGantryColour, "gantries" },
			{ PreviewEscalatorColour, "escalators" }, { PreviewStairColour, "stairs" }, { PreviewSpawnerColour, "spawners" },
			{ PreviewWaypointColour, "waypoints" },
		};
		const float LineHeight = ImGui::GetTextLineHeight();
		const float SquareSize = LineHeight * 0.7f;
		const ImGuiStyle& Style = ImGui::GetStyle();
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Entries); ++Index) {
			const FLegendEntry& Entry = Entries[Index];
			if (Index > 0) {
				ImGui::SameLine(0.f, Style.ItemSpacing.x * 2.f);
				if (ImGui::GetContentRegionAvail().x < SquareSize + Style.ItemInnerSpacing.x + ImGui::CalcTextSize(Entry.Label).x) {
					ImGui::NewLine();
				}
			}
			const ImVec2 Corner = ImGui::GetCursorScreenPos();
			const float Inset = (LineHeight - SquareSize) * 0.5f;
			ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(Corner.x, Corner.y + Inset), ImVec2(Corner.x + SquareSize, Corner.y + Inset + SquareSize), Entry.Colour);
			ImGui::Dummy(ImVec2(SquareSize, LineHeight));
			ImGui::SameLine(0.f, Style.ItemInnerSpacing.x);
			ImGui::TextDisabled("%s", Entry.Label);
		}
	}

	/** The preview's floors, a bullet each, by the names their areas have now (renaming an area doesn't rebuild the preview) */
	void DrawPreviewFloorList(const USiteImportSubsystem& Importer) {
		for (FSiteImportFloor Floor : Importer.GetPreviewFloors()) {
			if (Importer.GetAreas().IsValidIndex(Floor.AreaIndex)) {
				Floor.Name = Importer.GetAreas()[Floor.AreaIndex].Name;
			}
			ImGui::BulletText("%s", TCHAR_TO_UTF8(*USiteImportSubsystem::DescribeFloor(Floor)));
		}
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

	/** The area selected in the picker, if it's a drawing's side view (where section levels are picked); else INDEX_NONE */
	int32 GetSelectedSideArea(const FAreaPickerState& Picker, const USiteImportSubsystem& Importer) {
		const TArray<FImportArea>& Areas = Importer.GetAreas();
		return Importer.IsDrawing() && Areas.IsValidIndex(Picker.Selected) && Areas[Picker.Selected].Kind == EImportAreaKind::Side ? Picker.Selected : INDEX_NONE;
	}

	/** The topmost area (the last drawn) under Mouse (fractions of the overview picture) that Filter accepts, or INDEX_NONE */
	int32 FindAreaAt(const USiteImportSubsystem& Importer, const FVector2D& Mouse, TFunctionRef<bool(const FImportArea&)> Filter) {
		const TArray<FImportArea>& Areas = Importer.GetAreas();
		for (int32 Index = Areas.Num() - 1; Index >= 0; --Index) {
			if (Filter(Areas[Index]) && ToOverviewRect(Importer, Areas[Index].Box).IsInsideOrOn(Mouse)) {
				return Index;
			}
		}
		return INDEX_NONE;
	}

	/** SnapPixels at the mouse in floorplan units at this zoom (the overview is scaled alike both ways) */
	double GetSnapToleranceUnits(const FPickerView& View, const USiteImportSubsystem& Importer, const ImVec2& MousePos) {
		const FVector2D Mouse = Importer.OverviewToSource(View.ToFraction(MousePos));
		return FVector2D::Distance(Mouse, Importer.OverviewToSource(View.ToFraction(ImVec2(MousePos.x + SnapPixels, MousePos.y))));
	}

	/**
	 * The left button while clicks pick a point (a level, a floor's point): a press on the canvas noted; true when it's let
	 * go without having moved (a click, not a drag). Forgets the press once the button is up.
	 */
	bool TakePointClick(FAreaPickerState& Picker, bool bHovered) {
		const ImGuiIO& IO = ImGui::GetIO();
		if (bHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
			Picker.bPressed = true;
			Picker.PressScreen = IO.MousePos;
		}
		const bool bClicked = ImGui::IsMouseReleased(ImGuiMouseButton_Left) && Picker.bPressed && !Picker.HasMovedSincePress(IO.MousePos);
		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
			Picker.StopDragging();	// released outside the canvas, or the window lost the mouse
		}
		return bClicked;
	}

	/** The height (drawing Y) a click at the mouse would pick on the selected side view, while picking section levels */
	TOptional<double> GetSnapYUnderMouse(const FAreaPickerState& Picker, const FPickerView& View, const USiteImportSubsystem& Importer) {
		const int32 SideArea = GetSelectedSideArea(Picker, Importer);
		if (!Picker.IsPickingLevels() || SideArea == INDEX_NONE) {
			return TOptional<double>();
		}
		const ImVec2 MousePos = ImGui::GetIO().MousePos;
		const FVector2D Mouse = Importer.OverviewToSource(View.ToFraction(MousePos));
		if (!Importer.GetAreas()[SideArea].Box.IsInsideOrOn(Mouse)) {
			return TOptional<double>();
		}
		double SnapY = 0.0;
		return Importer.SnapToSectionLine(SideArea, Mouse, GetSnapToleranceUnits(View, Importer, MousePos), SnapY) ? TOptional<double>(SnapY) : TOptional<double>();
	}

	/** How high a line of a side area drawn at Y is (metres above 0 m) */
	double GetHeightAtY(const USiteImportSubsystem& Importer, int32 SideArea, double Y) {
		return SiteImport::GetSectionHeightAtY(Importer.GetAreas()[SideArea], Y, Importer.GetDrawingMetresPerUnit());
	}

	/**
	 * A horizontal line across a side area at drawing height Y, in the picker (dashed: a picked section level; solid: the
	 * one under the mouse), only where the canvas shows it (zoomed in, a box is far wider than the canvas)
	 */
	void DrawLevelLine(ImDrawList* DrawList, const FPickerView& View, const USiteImportSubsystem& Importer, const FBox2D& Box, double Y, ImU32 Colour,
		bool bDashed, const FString& Label) {
		const ImVec2 From = View.ToScreen(Importer.SourceToOverview(FVector2D(Box.Min.X, Y)));
		const ImVec2 To = View.ToScreen(Importer.SourceToOverview(FVector2D(Box.Max.X, Y)));
		const float Left = FMath::Max(From.x, View.Min.x);
		const float Right = FMath::Min(To.x, View.Max.x);
		if (From.y < View.Min.y || From.y > View.Max.y || Left >= Right) {
			return;
		}
		if (bDashed) {
			// Dashes kept where they are on the line while panning: started from the first one on the canvas
			constexpr float Dash = 6.f;
			const float First = From.x + FMath::FloorToFloat((Left - From.x) / (Dash * 2.f)) * Dash * 2.f;
			for (float X = First; X < Right; X += Dash * 2.f) {
				DrawList->AddLine(ImVec2(FMath::Max(X, Left), From.y), ImVec2(FMath::Min(X + Dash, Right), From.y), Colour, 1.5f);
			}
		} else {
			DrawList->AddLine(ImVec2(Left, From.y), ImVec2(Right, From.y), Colour, 2.f);
		}
		DrawList->AddText(ImVec2(FMath::Min(To.x, View.Max.x - 60.f) + 3.f, To.y - ImGui::GetTextLineHeight() * 0.5f), Colour, TCHAR_TO_UTF8(*Label));
	}

	/** "Platform 0 m, Concourse 6 m": floors given levels from their Floors shapes (LinkFloorsToShapeLevels), with their heights now */
	FString DescribeLinkedFloors(const USiteImportSubsystem& Importer, TConstArrayView<int32> Floors) {
		TArray<FString> Parts;
		for (const int32 Index : Floors) {
			if (Importer.GetAreas().IsValidIndex(Index)) {
				const FImportArea& Floor = Importer.GetAreas()[Index];
				Parts.Add(FString::Printf(TEXT("%s %s"), *Floor.Name, *SiteImport::FormatFloorHeight(Floor.FloorHeight)));
			}
		}
		return FString::Join(Parts, TEXT(", "));
	}

	/**
	 * Picking section levels: a click on the selected side view adds the line under it (SnapY, from GetSnapYUnderMouse) as a
	 * level; a click on another side view selects it, anywhere else stops picking
	 */
	void HandleLevelClicks(FAreaPickerState& Picker, const FPickerView& View, USiteImportSubsystem& Importer, bool bHovered, const TOptional<double>& SnapY,
		TFunctionRef<void(const FString& Message, bool bFailed)> SetMessage) {
		if (TakePointClick(Picker, bHovered)) {
			const int32 SideArea = GetSelectedSideArea(Picker, Importer);
			const FVector2D Mouse = View.ToFraction(ImGui::GetIO().MousePos);
			if (SnapY.IsSet() && SideArea != INDEX_NONE) {
				const double Height = GetHeightAtY(Importer, SideArea, SnapY.GetValue());
				const FString SideName = Importer.GetAreas()[SideArea].Name;	// adding the level replaces the areas
				TArray<int32> Linked;
				const int32 Added = Importer.AddSectionLevel(SideArea, SnapY.GetValue(), &Linked);
				if (Added == INDEX_NONE) {
					SetMessage(FString::Printf(TEXT("That level is in %s already (or it has %d)"), *SideName, SiteImport::MaxSectionLevels), true);
				} else if (!Linked.IsEmpty()) {
					SetMessage(FString::Printf(TEXT("Level %s added to %s; floors given levels from their Floors shapes: %s"), *SiteImport::FormatFloorHeight(Height),
						*SideName, *DescribeLinkedFloors(Importer, Linked)), false);
				} else {
					SetMessage(FString::Printf(TEXT("Level %s added to %s: give floors it in their Height"), *SiteImport::FormatFloorHeight(Height), *SideName), false);
				}
			} else if (SideArea != INDEX_NONE && ToOverviewRect(Importer, Importer.GetAreas()[SideArea].Box).IsInsideOrOn(Mouse)) {
				SetMessage(TEXT("No line there: click on a floor's line (zoom in with the wheel)"), true);
			} else {
				Picker.Selected = FindAreaAt(Importer, Mouse, [](const FImportArea& Area) { return Area.Kind == EImportAreaKind::Side; });
				if (Picker.Selected != INDEX_NONE) {
					Picker.StartPickingLevels();
				} else {
					Picker.ReturnToAreasMode();
				}
			}
		}
	}

	/** Where a click would put a point while aligning a floor: on which floor (a top area), where (floorplan units), and whether it snapped there */
	struct FAlignTarget {
		int32 FloorIndex = INDEX_NONE;
		FVector2D Point = FVector2D::ZeroVector;
		bool bSnapped = false;
	};

	/**
	 * While aligning a floor, the point a click at the mouse would give. The first click's floor is the one being aligned
	 * (when a row's button fixed it) or the topmost floor under the mouse; the second's is the topmost other floor under
	 * it (the aligned one only where no other is, so that click is told it's on the same floor). A drawing's point snaps
	 * to the nearest line end, crossing or column within SnapPixels (SiteImport::SnapToAlignmentPoint); a picture's
	 * is where it's clicked.
	 */
	TOptional<FAlignTarget> GetAlignTargetUnderMouse(const FAreaPickerState& Picker, const FPickerView& View, const USiteImportSubsystem& Importer) {
		if (!Picker.IsAligning()) {
			return TOptional<FAlignTarget>();
		}
		const ImVec2 MousePos = ImGui::GetIO().MousePos;
		const FVector2D Mouse = Importer.OverviewToSource(View.ToFraction(MousePos));
		const TArray<FImportArea>& Areas = Importer.GetAreas();
		auto IsFloorUnderMouse = [&](int32 Index) { return SiteImport::IsFloorArea(Areas, Index) && Areas[Index].Box.IsInsideOrOn(Mouse); };
		const bool bFirstClick = !Picker.PointOnFloorToAlign.IsSet();
		FAlignTarget Target;
		if (bFirstClick && Picker.FloorToAlign != INDEX_NONE) {
			Target.FloorIndex = IsFloorUnderMouse(Picker.FloorToAlign) ? Picker.FloorToAlign : INDEX_NONE;
		} else {
			for (int32 Index = Areas.Num() - 1; Index >= 0 && Target.FloorIndex == INDEX_NONE; --Index) {
				if (IsFloorUnderMouse(Index) && (bFirstClick || Index != Picker.FloorToAlign)) {
					Target.FloorIndex = Index;
				}
			}
			if (Target.FloorIndex == INDEX_NONE && !bFirstClick && IsFloorUnderMouse(Picker.FloorToAlign)) {
				Target.FloorIndex = Picker.FloorToAlign;
			}
		}
		if (Target.FloorIndex == INDEX_NONE) {
			return TOptional<FAlignTarget>();
		}
		Target.Point = Mouse;
		if (Importer.IsDrawing()) {
			Target.bSnapped = Importer.SnapToAlignmentPoint(Target.FloorIndex, Mouse, GetSnapToleranceUnits(View, Importer, MousePos), Target.Point);
		}
		return Target;
	}

	/**
	 * Aligning a floor: the first click (on a floor, Target) gives the point to move, the second the same point on the
	 * floor it lines up with (USiteImportSubsystem::AlignFloor sets its shift, and aligning ends); a click off every floor
	 * says so
	 */
	void HandleAlignClicks(FAreaPickerState& Picker, USiteImportSubsystem& Importer, bool bHovered, const TOptional<FAlignTarget>& Target,
		TFunctionRef<void(const FString& Message, bool bFailed)> SetMessage) {
		if (!TakePointClick(Picker, bHovered)) {
			return;
		}
		const TArray<FImportArea>& Areas = Importer.GetAreas();
		if (!Target.IsSet()) {
			SetMessage(Picker.PointOnFloorToAlign.IsSet() ? FString(TEXT("Click the same point on another floor's plan (inside its box)"))
				: Areas.IsValidIndex(Picker.FloorToAlign) ? FString::Printf(TEXT("Click a point on %s's plan (inside its box)"), *Areas[Picker.FloorToAlign].Name)
				: FString(TEXT("Click a point on the plan to move (inside a Top view's box)")), true);
		} else if (!Picker.PointOnFloorToAlign.IsSet()) {
			Picker.FloorToAlign = Target->FloorIndex;
			Picker.PointOnFloorToAlign = Target->Point;
			Picker.Selected = Target->FloorIndex;
			SetMessage(FString::Printf(TEXT("Now click the same point on the plan %s lines up with"), *Areas[Target->FloorIndex].Name), false);
		} else {
			FString Message;
			const int32 FloorIndex = Picker.FloorToAlign;
			const bool bAligned = Importer.AlignFloor(FloorIndex, Picker.PointOnFloorToAlign.GetValue(), Target->FloorIndex, Target->Point, Message);
			if (bAligned) {
				Picker.LastAlignedFloor = FloorIndex;
				Picker.LastReferenceFloor = Target->FloorIndex;
				Picker.Selected = FloorIndex;
				Picker.ReturnToAreasMode();
			}
			SetMessage(Message, !bAligned);
		}
	}

	/**
	 * Clicks in the picker align a floor (FloorIndex INDEX_NONE: the one the first click is on; else it's selected), saying
	 * what to click
	 */
	void BeginFloorAlignment(FAreaPickerState& Picker, const USiteImportSubsystem& Importer, int32 FloorIndex,
		TFunctionRef<void(const FString& Message, bool bFailed)> SetMessage) {
		Picker.StartAligning(FloorIndex);
		if (Importer.GetAreas().IsValidIndex(FloorIndex)) {
			Picker.Selected = FloorIndex;
			SetMessage(FString::Printf(TEXT("Click a point on %s's plan (a column, a corner), then the same point on the plan it lines up with"),
				*Importer.GetAreas()[FloorIndex].Name), false);
		} else {
			SetMessage(TEXT("Click a point on the plan to move (a column, a corner), then the same point on the plan it lines up with"), false);
		}
	}

	/** "Section 1: 6 m": a side area's section level as the Height combo lists it */
	FString DescribeSectionLevel(const USiteImportSubsystem& Importer, int32 SideAreaIndex, int32 LevelIndex) {
		const TArray<FImportArea>& Areas = Importer.GetAreas();
		return Areas.IsValidIndex(SideAreaIndex) ? FString::Printf(TEXT("%s: %s"), *Areas[SideAreaIndex].Name,
			*SiteImport::FormatFloorHeight(Importer.GetSectionLevelHeight(SideAreaIndex, LevelIndex))) : FString();
	}

	/**
	 * A top area's Height cell (Floor: the row's area, as the table drew it): typed (a drag) with a button listing the side
	 * views' section levels beside it, or from a section level (a combo showing it, where Typed undoes the link)
	 */
	void DrawFloorHeight(USiteImportSubsystem& Importer, int32 TopAreaIndex, const FImportArea& Floor) {
		const TArray<FImportArea>& Areas = Importer.GetAreas();
		const bool bHasLevels = Areas.ContainsByPredicate([](const FImportArea& Area) { return Area.Kind == EImportAreaKind::Side && !Area.SectionLevels.IsEmpty(); });
		const bool bFromLevel = Floor.IsHeightFromLevel() && Areas.IsValidIndex(Floor.HeightFrom.SideAreaIndex);
		const char* const Tooltip = "The floor's height above 0 m (its walking surface). Floors get slabs under them\n"
			"from the Floors layers' shapes (at 0 m too); a floor not at 0 m without any, one under its walls.";
		bool bOpen = false;
		if (bFromLevel) {
			ImGui::SetNextItemWidth(-FLT_MIN);
			bOpen = ImGui::BeginCombo("##Level", TCHAR_TO_UTF8(*DescribeSectionLevel(Importer, Floor.HeightFrom.SideAreaIndex, Floor.HeightFrom.LevelIndex)));
			ImGui::SetItemTooltip("%s\nFrom a side view's level: it moves with it. Typed: set it by hand.", Tooltip);
		} else {
			double Height = Floor.FloorHeight;
			ImGui::SetNextItemWidth(bHasLevels ? -(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x) : -FLT_MIN);
			if (DragMetres("##Height", Height, 0.05, -SiteImport::MaxFloorHeightMetres, SiteImport::MaxFloorHeightMetres, "%.2f m")) {
				Importer.SetFloorHeight(TopAreaIndex, Height);
			}
			ImGui::SetItemTooltip("%s", Tooltip);
			if (bHasLevels) {
				ImGui::SameLine(0.f, ImGui::GetStyle().ItemInnerSpacing.x);
				bOpen = ImGui::BeginCombo("##Level", nullptr, ImGuiComboFlags_NoPreview);
				ImGui::SetItemTooltip("Take the height from a level picked in a side view");
			}
		}
		if (!bOpen) {
			return;
		}
		// Applied after the list: changing the areas replaces the array being listed
		TOptional<FSectionLevelLink> Chosen;
		if (ImGui::Selectable("Typed", !bFromLevel) && bFromLevel) {
			Chosen = FSectionLevelLink();
		}
		for (int32 SideAreaIndex = 0; SideAreaIndex < Areas.Num(); ++SideAreaIndex) {
			const FImportArea& Side = Areas[SideAreaIndex];
			for (int32 LevelIndex = 0; LevelIndex < Side.SectionLevels.Num() && Side.Kind == EImportAreaKind::Side; ++LevelIndex) {
				const bool bThis = bFromLevel && Floor.HeightFrom.SideAreaIndex == SideAreaIndex && Floor.HeightFrom.LevelIndex == LevelIndex;
				ImGui::PushID(SideAreaIndex * SiteImport::MaxSectionLevels + LevelIndex);
				if (ImGui::Selectable(TCHAR_TO_UTF8(*DescribeSectionLevel(Importer, SideAreaIndex, LevelIndex)), bThis) && !bThis) {
					Chosen = FSectionLevelLink();
					Chosen->SideAreaIndex = SideAreaIndex;
					Chosen->LevelIndex = LevelIndex;
				}
				ImGui::PopID();
			}
		}
		ImGui::EndCombo();
		if (Chosen.IsSet()) {
			Importer.SetFloorHeightFromLevel(TopAreaIndex, Chosen->SideAreaIndex, Chosen->LevelIndex);
		}
	}

	/**
	 * Which way of the plans a side view runs along (Auto: found by itself, saying what it found) and how many Floors shapes
	 * meet its levels: those give their slabs the levels' heights. True if the direction was changed (the areas changed:
	 * the caller's copy of them is out of date)
	 */
	bool DrawSectionDirection(USiteImportSubsystem& Importer, int32 SideAreaIndex, const FImportArea& Side,
		TFunctionRef<void(const FString& Message, bool bFailed)> SetMessage) {
		const FSectionFit Fit = Importer.GetSectionFit(SideAreaIndex);
		auto DirectionWord = [](ESectionDirection Direction) { return FString(SiteImport::GetSectionDirectionName(Direction)).ToLower(); };
		const FString AutoLabel = Side.SectionDirection == ESectionDirection::Auto && Fit.IsFound()
			? FString::Printf(TEXT("Auto (%s)"), *DirectionWord(Fit.Direction)) : FString(TEXT("Auto"));
		const FString Preview = Side.SectionDirection == ESectionDirection::Auto ? AutoLabel : FString(SiteImport::GetSectionDirectionName(Side.SectionDirection));
		bool bChanged = false;
		TArray<int32> Linked;
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted("Runs along");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(130.f);
		if (ImGui::BeginCombo("##Direction", TCHAR_TO_UTF8(*Preview))) {
			if (ImGui::Selectable(TCHAR_TO_UTF8(*AutoLabel), Side.SectionDirection == ESectionDirection::Auto)) {
				bChanged = Importer.SetSectionDirection(SideAreaIndex, ESectionDirection::Auto, &Linked);
			}
			for (const ESectionDirection Direction : SiteImport::AllSectionDirections) {
				if (ImGui::Selectable(TCHAR_TO_UTF8(SiteImport::GetSectionDirectionName(Direction)), Side.SectionDirection == Direction)) {
					bChanged = Importer.SetSectionDirection(SideAreaIndex, Direction, &Linked);
				}
			}
			ImGui::EndCombo();
		}
		if (!Linked.IsEmpty()) {
			SetMessage(FString::Printf(TEXT("Floors given levels from their Floors shapes: %s"), *DescribeLinkedFloors(Importer, Linked)), false);
		}
		ImGui::SetItemTooltip("Which way of the plans this section runs along, left to right (Auto: the way most Floors shapes\n"
			"meet a level's line at both ends). Floors shapes meeting a level get its height as their slab's");
		if (Fit.NumShapes == 0) {
			ImGui::TextDisabled("No Floors shapes in the top views (give a layer the Floors role)");
		} else if (Fit.bTooManyPairs) {
			ImGui::TextColored(ImGuiTheme::WarningColor, "Too many Floors shapes and lines to compare: give the Floors role only to layers with floors' outlines");
		} else if (Fit.NumMatched == 0) {
			ImGui::TextColored(ImGuiTheme::WarningColor, "No Floors shape meets a level: pick more levels, or check the Floors layers or the direction");
		} else if (Fit.bAmbiguous) {
			ImGui::TextColored(ImGuiTheme::WarningColor, "%d of %d Floors shapes meet a level, but the direction isn't certain (another fits as well,\n"
				"or only one shape meets): pick more levels, or choose it if the slabs' heights look wrong", Fit.NumMatched, Fit.NumShapes);
		} else {
			ImGui::TextDisabled("%d of %d Floors shapes meet a level", Fit.NumMatched, Fit.NumShapes);
		}
		return bChanged;
	}

	/** Each side view's picked section levels: which is the datum and its height, the others' heights, removing one */
	void DrawSectionLevels(USiteImportSubsystem& Importer, TFunctionRef<void(const FString& Message, bool bFailed)> SetMessage) {
		// A copy: the rows change the areas while the list is drawn. Removing a level moves the indices after it: the list
		// stops there for this frame (changing the datum moves none, and stops nothing while its height is dragged)
		const TArray<FImportArea> Areas = Importer.GetAreas();
		bool bChanged = false;
		for (int32 SideAreaIndex = 0; SideAreaIndex < Areas.Num() && !bChanged; ++SideAreaIndex) {
			const FImportArea& Side = Areas[SideAreaIndex];
			if (Side.Kind != EImportAreaKind::Side || Side.SectionLevels.IsEmpty()) {
				continue;
			}
			ImGui::PushID(SideAreaIndex);
			if (ImGui::TreeNodeEx("##Levels", ImGuiTreeNodeFlags_DefaultOpen, "Levels of %s", TCHAR_TO_UTF8(*Side.Name))) {
				bChanged = Importer.IsDrawing() && DrawSectionDirection(Importer, SideAreaIndex, Side, SetMessage);
				// Highest first, as a section is read
				TArray<int32> Order;
				for (int32 LevelIndex = 0; LevelIndex < Side.SectionLevels.Num(); ++LevelIndex) {
					Order.Add(LevelIndex);
				}
				Order.Sort([&Side](int32 A, int32 B) { return Side.SectionLevels[A].Y > Side.SectionLevels[B].Y; });
				for (const int32 LevelIndex : Order) {
					if (bChanged) {
						break;	// the areas changed: the copy is out of date
					}
					ImGui::PushID(LevelIndex);
					const double Height = Importer.GetSectionLevelHeight(SideAreaIndex, LevelIndex);
					const bool bDatum = Side.DatumLevelIndex == LevelIndex;
					if (ImGui::RadioButton("##Datum", bDatum) && !bDatum) {
						Importer.SetSectionDatum(SideAreaIndex, LevelIndex, Height);	// at the height it has: nothing moves
					}
					ImGui::SetItemTooltip("The datum: its height is typed, the other levels are as far from it as drawn");
					ImGui::SameLine();
					if (bDatum) {
						double DatumHeight = Side.DatumHeight;
						ImGui::SetNextItemWidth(90.f);
						if (DragMetres("##Height", DatumHeight, 0.05, -SiteImport::MaxFloorHeightMetres, SiteImport::MaxFloorHeightMetres, "%.2f m")) {
							Importer.SetSectionDatum(SideAreaIndex, LevelIndex, DatumHeight);
						}
						ImGui::SetItemTooltip("The datum level's height above 0 m (usually 0 m: the lowest floor)");
					} else {
						ImGui::AlignTextToFramePadding();
						ImGui::Text("%s", TCHAR_TO_UTF8(*SiteImport::FormatFloorHeight(Height)));
					}
					const int32 NumFloors = Algo::CountIf(Areas, [&](const FImportArea& Area) {
						return Area.Kind == EImportAreaKind::Top && Area.HeightFrom.SideAreaIndex == SideAreaIndex && Area.HeightFrom.LevelIndex == LevelIndex;
					});
					if (NumFloors > 0) {
						ImGui::SameLine();
						ImGui::TextDisabled("(%s)", TCHAR_TO_UTF8(*USiteImportSubsystem::CountOf(NumFloors, TEXT("floor"), TEXT("floors"))));
					}
					ImGui::SameLine();
					if (ImGui::SmallButton(ICON_FA_XMARK)) {
						Importer.RemoveSectionLevel(SideAreaIndex, LevelIndex);
						bChanged = true;
					}
					ImGui::SetItemTooltip("Remove this level (floors given it keep their height, typed)");
					ImGui::PopID();
				}
				ImGui::TreePop();
			}
			ImGui::PopID();
		}
	}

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
				Picker.Selected = FindAreaAt(Importer, Mouse, [](const FImportArea&) { return true; });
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

	/** The floorplan's overview picture (GetOverviewTexture), or null when it has none to show */
	UTexture2D* GetOverviewPicture(const USiteImportSubsystem& Importer) {
		UTexture2D* Texture = Importer.GetOverviewTexture();
		return Texture && Texture->GetSizeX() > 0 && Texture->GetSizeY() > 0 ? Texture : nullptr;
	}

	/** The overview picture on white across View's canvas, clipped to it: the caller pops the clip rectangle */
	void PaintOverviewPicture(ImDrawList& DrawList, const FPickerView& View, UTexture2D* Texture) {
		DrawList.PushClipRect(View.Min, View.Max, true);
		DrawList.AddRectFilled(View.Min, View.Max, IM_COL32(255, 255, 255, 255));
		DrawList.AddImage(Texture, View.ToScreen(FVector2D(0.0, 0.0)), View.ToScreen(FVector2D(1.0, 1.0)));
	}

	/** A line from A to B (screen) lies wholly to one side of View's canvas: drawing it would show nothing */
	bool IsOffCanvas(const FPickerView& View, const ImVec2& A, const ImVec2& B) {
		return (A.x < View.Min.x && B.x < View.Min.x) || (A.x > View.Max.x && B.x > View.Max.x)
			|| (A.y < View.Min.y && B.y < View.Min.y) || (A.y > View.Max.y && B.y > View.Max.y);
	}

	/**
	 * The highlighted layer or block over the overview picture drawn in View: the rest faded, its lines, its inserts'
	 * outlines and (a layer's) texts in HighlightColour, each kind only when it has at most MaxItems (the picker's or the
	 * tooltip's), and the box round them all, with a ring when it's too small to see
	 */
	void PaintHighlight(ImDrawList& DrawList, const FPickerView& View, const USiteImportSubsystem& Importer, const FDrawingHighlightState& HighlightState,
		int32 MaxItems) {
		if (!HighlightState.Shown.IsSet()) {
			return;
		}
		const FDxfHighlightParts& Parts = HighlightState.Parts;
		const FDxfDrawing& Drawing = Importer.GetDrawing();
		DrawList.AddRectFilled(View.Min, View.Max, IM_COL32(255, 255, 255, HighlightFadeAlpha));
		auto ToScreen = [&](const FVector2D& Source) { return View.ToScreen(Importer.SourceToOverview(Source)); };

		// Its lines, but not those wholly to one side of the canvas
		if (Parts.SegmentIndices.Num() <= MaxItems) {
			for (const int32 Index : Parts.SegmentIndices) {
				if (!Drawing.Segments.IsValidIndex(Index)) {
					continue;
				}
				const ImVec2 A = ToScreen(Drawing.Segments[Index].A), B = ToScreen(Drawing.Segments[Index].B);
				if (!IsOffCanvas(View, A, B)) {
					DrawList.AddLine(A, B, HighlightColour, HighlightLineThickness);
				}
			}
		}
		// Its inserts (a layer's gantries or columns may be drawn on other layers): their boxes
		if (Parts.InsertCorners.Num() / 4 <= MaxItems) {
			for (int32 Index = 0; Index + 3 < Parts.InsertCorners.Num(); Index += 4) {
				DrawList.AddQuad(ToScreen(Parts.InsertCorners[Index]), ToScreen(Parts.InsertCorners[Index + 1]), ToScreen(Parts.InsertCorners[Index + 2]),
					ToScreen(Parts.InsertCorners[Index + 3]), HighlightColour, HighlightLineThickness);
			}
		}
		// A layer's texts (a labels layer may have nothing else): a small square at each
		if (Parts.TextIndices.Num() <= MaxItems) {
			for (const int32 Index : Parts.TextIndices) {
				if (!Drawing.Texts.IsValidIndex(Index)) {
					continue;
				}
				const ImVec2 At = ToScreen(Drawing.Texts[Index].Position);
				DrawList.AddRect(ImVec2(At.x - HighlightTextMarkPixels, At.y - HighlightTextMarkPixels),
					ImVec2(At.x + HighlightTextMarkPixels, At.y + HighlightTextMarkPixels), HighlightColour, 0.f, HighlightLineThickness);
			}
		}
		// The box round it all, and a ring when that is a speck at this zoom
		if (Parts.Bounds.bIsValid) {
			const ImVec2 P0 = ToScreen(Parts.Bounds.Min), P1 = ToScreen(Parts.Bounds.Max);
			const ImVec2 Min(FMath::Min(P0.x, P1.x), FMath::Min(P0.y, P1.y)), Max(FMath::Max(P0.x, P1.x), FMath::Max(P0.y, P1.y));
			DrawList.AddRect(ImVec2(Min.x - HighlightBoxMarginPixels, Min.y - HighlightBoxMarginPixels),
				ImVec2(Max.x + HighlightBoxMarginPixels, Max.y + HighlightBoxMarginPixels), WithAlpha(HighlightColour, 120), 0.f, 1.f);
			if (FMath::Max(Max.x - Min.x, Max.y - Min.y) < MinHighlightBoxPixels) {
				DrawList.AddCircle(ImVec2((Min.x + Max.x) * 0.5f, (Min.y + Max.y) * 0.5f), HighlightRingRadiusPixels, HighlightColour, 0, HighlightLineThickness);
			}
		}
	}

	/**
	 * A tooltip with the whole overview picture, the highlighted layer or block on it (PaintHighlight), Caption under it,
	 * and Note (if any) under that, greyed: where the hovered row's lines are, even with step 1 (the picker) closed
	 */
	void DrawHighlightTooltip(const USiteImportSubsystem& Importer, const FDrawingHighlightState& HighlightState, const FString& Caption, const TCHAR* Note) {
		UTexture2D* Texture = GetOverviewPicture(Importer);
		if (!HighlightState.Shown.IsSet() || !Texture) {
			return;
		}
		const FVector2D PictureSize(Texture->GetSizeX(), Texture->GetSizeY());
		const float Height = FMath::Clamp(HighlightTooltipWidth * float(PictureSize.Y / PictureSize.X), HighlightTooltipMinHeight, HighlightTooltipMaxHeight);
		ImGui::BeginTooltip();
		const ImVec2 Min = ImGui::GetCursorScreenPos();
		ImGui::Dummy(ImVec2(HighlightTooltipWidth, Height));
		const FAreaPickerState WholePicture;	// centred, zoom 1: all of it fits
		const FPickerView View(WholePicture, Min, ImVec2(Min.x + HighlightTooltipWidth, Min.y + Height), PictureSize);
		ImDrawList* DrawList = ImGui::GetWindowDrawList();
		PaintOverviewPicture(*DrawList, View, Texture);
		PaintHighlight(*DrawList, View, Importer, HighlightState, MaxTooltipHighlightItems);
		DrawList->PopClipRect();
		DrawList->AddRect(View.Min, View.Max, ImGui::GetColorU32(ImGuiCol_Border));
		ImGui::TextUnformatted(TCHAR_TO_UTF8(*Caption));
		if (Note) {
			ImGui::TextDisabled("%s", TCHAR_TO_UTF8(Note));
		}
		ImGui::EndTooltip();
	}

	/**
	 * A layer or block row is hovered (steps 2 and 3): highlighted at once, in its tooltip with bShowTooltip (Caption and
	 * Note as DrawHighlightTooltip's), and in the picker from the next frame on (FDrawingHighlightState)
	 */
	void HighlightHovered(FDrawingHighlightState& HighlightState, const USiteImportSubsystem& Importer, const FDxfHighlight& Hovered, bool bShowTooltip,
		const FString& Caption, const TCHAR* Note = nullptr) {
		HighlightState.Hovered = Hovered;
		HighlightState.Show(Importer.GetDrawing(), Hovered);
		if (bShowTooltip) {
			DrawHighlightTooltip(Importer, HighlightState, Caption, Note);
		}
	}

	/**
	 * A floor's plan drawn faintly, moved by Offset (floorplan units) from its own place in the picture, with its box: where
	 * it lands on another floor's plan. A drawing's lines (only its box past MaxGhostLines of them), a picture's part of the
	 * picture.
	 */
	void PaintFloorGhost(ImDrawList& DrawList, const FPickerView& View, const USiteImportSubsystem& Importer, UTexture2D* Texture, int32 FloorIndex,
		const FVector2D& Offset) {
		const TArray<FImportArea>& Areas = Importer.GetAreas();
		if (!Areas.IsValidIndex(FloorIndex)) {
			return;
		}
		auto ToScreen = [&](const FVector2D& Source) { return View.ToScreen(Importer.SourceToOverview(Source + Offset)); };
		const FBox2D& Box = Areas[FloorIndex].Box;
		if (Importer.IsDrawing()) {
			const FFloorAlignmentGeometry& Geometry = Importer.GetAlignmentGeometry(FloorIndex);
			const TArray<FDxfSegment>& Segments = Importer.GetDrawing().Segments;
			if (Geometry.SegmentIndices.Num() <= MaxGhostLines) {
				for (const int32 Index : Geometry.SegmentIndices) {
					const ImVec2 A = ToScreen(Segments[Index].A), B = ToScreen(Segments[Index].B);
					if (!IsOffCanvas(View, A, B)) {
						DrawList.AddLine(A, B, AlignGhostColour, 1.f);
					}
				}
			}
		} else {
			// A picture's fractions are its overview's: the box is its part of the texture
			DrawList.AddImage(Texture, ToScreen(Box.Min), ToScreen(Box.Max), ImVec2(float(Box.Min.X), float(Box.Min.Y)), ImVec2(float(Box.Max.X), float(Box.Max.Y)),
				AlignGhostPictureTint);
		}
		const ImVec2 P0 = ToScreen(Box.Min), P1 = ToScreen(Box.Max);
		const ImVec2 Min(FMath::Min(P0.x, P1.x), FMath::Min(P0.y, P1.y)), Max(FMath::Max(P0.x, P1.x), FMath::Max(P0.y, P1.y));
		DrawList.AddRect(Min, Max, AlignGhostColour, 0.f, 1.5f);
		DrawList.AddText(ImVec2(Min.x + 4.f, Max.y - ImGui::GetTextLineHeight() - 3.f), AlignGhostColour,
			TCHAR_TO_UTF8(*FString::Printf(TEXT("%s lands here"), *Areas[FloorIndex].Name)));
	}

	/** The selected floor's ghost is drawn over this floor: the one it was last aligned to, else the main floor; INDEX_NONE for none */
	int32 GetGhostReference(const FAreaPickerState& Picker, const USiteImportSubsystem& Importer) {
		const TArray<FImportArea>& Areas = Importer.GetAreas();
		if (!SiteImport::IsFloorArea(Areas, Picker.Selected)) {
			return INDEX_NONE;
		}
		const int32 Reference = Picker.LastAlignedFloor == Picker.Selected && SiteImport::IsFloorArea(Areas, Picker.LastReferenceFloor)
			? Picker.LastReferenceFloor : Importer.GetImportArea();
		return Reference != Picker.Selected && SiteImport::IsFloorArea(Areas, Reference) ? Reference : INDEX_NONE;
	}

	/** Not aligning: the selected floor's ghost where it lands on its reference (GetGhostReference), unless it's drawn there already */
	void PaintSelectedFloorGhost(ImDrawList& DrawList, const FAreaPickerState& Picker, const FPickerView& View, const USiteImportSubsystem& Importer,
		UTexture2D* Texture) {
		const int32 Reference = GetGhostReference(Picker, Importer);
		if (Picker.IsAligning() || Reference == INDEX_NONE) {
			return;
		}
		const FVector2D Offset = Importer.GetFloorOffsetOntoPlan(Picker.Selected, Reference);
		const FVector2D Corner = Importer.GetAreas()[Picker.Selected].Box.Min;
		const ImVec2 From = View.ToScreen(Importer.SourceToOverview(Corner)), To = View.ToScreen(Importer.SourceToOverview(Corner + Offset));
		if (FMath::Abs(From.x - To.x) >= 1.f || FMath::Abs(From.y - To.y) >= 1.f) {
			PaintFloorGhost(DrawList, View, Importer, Texture, Picker.Selected, Offset);
		}
	}

	/**
	 * Aligning: once the first point is clicked, the floor's ghost following the mouse (its point on the one under the
	 * mouse), the point and a line from it to the mouse; and the point a click would give (Target: a ring when it snapped)
	 */
	void PaintAlignmentInProgress(ImDrawList& DrawList, const FAreaPickerState& Picker, const FPickerView& View, const USiteImportSubsystem& Importer,
		UTexture2D* Texture, const TOptional<FAlignTarget>& Target) {
		if (!Picker.IsAligning()) {
			return;
		}
		auto ToScreen = [&](const FVector2D& Source) { return View.ToScreen(Importer.SourceToOverview(Source)); };
		const ImVec2 At = Target.IsSet() ? ToScreen(Target->Point) : ImGui::GetIO().MousePos;
		if (Picker.PointOnFloorToAlign.IsSet()) {
			if (Target.IsSet() && Target->FloorIndex != Picker.FloorToAlign) {
				PaintFloorGhost(DrawList, View, Importer, Texture, Picker.FloorToAlign, Target->Point - Picker.PointOnFloorToAlign.GetValue());
			}
			const ImVec2 From = ToScreen(Picker.PointOnFloorToAlign.GetValue());
			DrawList.AddLine(From, At, SnapColour, 1.5f);
			DrawList.AddCircleFilled(From, 4.f, SnapColour);
		}
		if (Target.IsSet()) {
			constexpr float CrossSize = 5.f;
			DrawList.AddLine(ImVec2(At.x - CrossSize, At.y), ImVec2(At.x + CrossSize, At.y), SnapColour, 1.5f);
			DrawList.AddLine(ImVec2(At.x, At.y - CrossSize), ImVec2(At.x, At.y + CrossSize), SnapColour, 1.5f);
			if (Target->bSnapped) {
				DrawList.AddCircle(At, SnapPixels, SnapColour, 0, 2.f);
			}
		}
	}

	/**
	 * The picture, the previewed walls, the highlighted layer or block (PaintHighlight, over the preview and under the
	 * areas), the suggestions, the areas (one being resized as it will be), the side views' levels (and the one a click
	 * would pick, SnapY), the box being drawn, and the selected floor's ghost or the floor being aligned (AlignTarget)
	 */
	void PaintPicker(const FAreaPickerState& Picker, const FPickerView& View, const USiteImportSubsystem& Importer, UTexture2D* Texture, bool bShowPreview,
		const TOptional<double>& SnapY, const TOptional<FAlignTarget>& AlignTarget) {
		const ImGuiIO& IO = ImGui::GetIO();
		const FVector2D Mouse = View.ToFraction(IO.MousePos);
		const bool bMoved = Picker.bPressed && Picker.HasMovedSincePress(IO.MousePos);
		ImDrawList* DrawList = ImGui::GetWindowDrawList();
		PaintOverviewPicture(*DrawList, View, Texture);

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
			// Objects in their kinds' colours
			const TArray<FDxfObject>& Objects = Importer.GetPreviewObjects();
			const TArray<FVector2D>& ObjectCorners = Importer.GetPreviewObjectOverviewCorners();
			for (int32 Index = 0; Index < Objects.Num() && Index * 4 + 3 < ObjectCorners.Num(); ++Index) {
				const FVector2D* BoxCorners = &ObjectCorners[Index * 4];
				const ImVec2 Quad[4] = { View.ToScreen(BoxCorners[0]), View.ToScreen(BoxCorners[1]), View.ToScreen(BoxCorners[2]), View.ToScreen(BoxCorners[3]) };
				const ImU32 Colour = PreviewObjectColour(Objects[Index]);
				if (ShowsWay(Objects[Index])) {
					// An outline with its way, so what's under it still shows
					DrawList->AddQuadFilled(Quad[0], Quad[1], Quad[2], Quad[3], WithAlpha(Colour, 70));
					DrawList->AddQuad(Quad[0], Quad[1], Quad[2], Quad[3], Colour, 1.5f);
					DrawDirectionArrow(*DrawList, Quad, Colour, 1.5f);
				} else {
					DrawList->AddQuadFilled(Quad[0], Quad[1], Quad[2], Quad[3], Colour);
				}
			}
			// Slabs at another height than their floor's (landings), with that height
			// and escalators whose direction is a guess
			auto DrawLabels = [&](const TArray<FSiteImportPreviewLabel>& Labels, ImU32 Colour) {
				for (const FSiteImportPreviewLabel& Label : Labels) {
					const FTCHARToUTF8 Text(*Label.Text);
					const ImVec2 Size = ImGui::CalcTextSize(Text.Get());
					const ImVec2 Centre = View.ToScreen(Label.OverviewCentre);
					DrawList->AddText(ImVec2(Centre.x - Size.x * 0.5f, Centre.y - Size.y * 0.5f), Colour, Text.Get());
				}
			};
			DrawLabels(Importer.GetPreviewSlabLabels(), PreviewSlabColour);
			DrawLabels(Importer.GetPreviewObjectLabels(), ImGui::GetColorU32(ImGuiTheme::FailureColor));
			// Spawners (their spawn areas) and waypoints, named once zoomed in enough to read
			const TArray<FDxfLabelPoint>& LabelPoints = Importer.GetPreviewLabelPoints();
			const TArray<FVector2D>& LabelPointCorners = Importer.GetPreviewLabelPointOverviewCorners();
			for (int32 Index = 0; Index < LabelPoints.Num() && Index * 4 + 3 < LabelPointCorners.Num(); ++Index) {
				const FVector2D* BoxCorners = &LabelPointCorners[Index * 4];
				const ImVec2 Quad[4] = { View.ToScreen(BoxCorners[0]), View.ToScreen(BoxCorners[1]), View.ToScreen(BoxCorners[2]), View.ToScreen(BoxCorners[3]) };
				const ImU32 Colour = PreviewLabelPointColour(LabelPoints[Index]);
				DrawList->AddQuadFilled(Quad[0], Quad[1], Quad[2], Quad[3], WithAlpha(Colour, 70));
				DrawList->AddQuad(Quad[0], Quad[1], Quad[2], Quad[3], Colour, 1.5f);
				const float Side = FMath::Min(FVector2D(Quad[1].x - Quad[0].x, Quad[1].y - Quad[0].y).Size(),
					FVector2D(Quad[3].x - Quad[0].x, Quad[3].y - Quad[0].y).Size());
				if (Side >= MinLabelPointNamePixels && !LabelPoints[Index].Name.IsEmpty()) {
					const ImVec2 Centre((Quad[0].x + Quad[2].x) * 0.5f, (Quad[0].y + Quad[2].y) * 0.5f);
					DrawList->AddText(ImVec2(Centre.x + Side * 0.5f + 2.f, Centre.y - ImGui::GetTextLineHeight() * 0.5f), Colour,
						TCHAR_TO_UTF8(*LabelPoints[Index].Name));
				}
			}
		}
		// The layer or block hovered in steps 2 and 3, over the picture and the preview, under the areas
		PaintHighlight(*DrawList, View, Importer, Picker.Highlight, MaxPickerHighlightItems);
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
			// A side view's picked section levels, with their heights (the datum marked)
			const FImportArea& Area = Areas[Index];
			for (int32 LevelIndex = 0; LevelIndex < Area.SectionLevels.Num() && Area.Kind == EImportAreaKind::Side; ++LevelIndex) {
				const FString LevelLabel = SiteImport::FormatFloorHeight(Importer.GetSectionLevelHeight(Index, LevelIndex))
					+ (LevelIndex == Area.DatumLevelIndex ? TEXT(" (datum)") : TEXT(""));
				DrawLevelLine(DrawList, View, Importer, Area.Box, Area.SectionLevels[LevelIndex].Y, LevelColour, true, LevelLabel);
			}
		}
		const int32 SideArea = GetSelectedSideArea(Picker, Importer);
		if (SnapY.IsSet() && SideArea != INDEX_NONE) {
			DrawLevelLine(DrawList, View, Importer, Areas[SideArea].Box, SnapY.GetValue(), SnapColour, false,
				SiteImport::FormatFloorHeight(GetHeightAtY(Importer, SideArea, SnapY.GetValue())));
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
		PaintSelectedFloorGhost(*DrawList, Picker, View, Importer, Texture);
		PaintAlignmentInProgress(*DrawList, Picker, View, Importer, Texture, AlignTarget);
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

	/** One numbered line of the How to use help, wrapped under its number */
	void DrawHelpStep(int32 Number, const char* Text) {
		ImGui::Text("%d.", Number);
		ImGui::SameLine();
		ImGui::TextWrapped("%s", Text);
	}

	/** One bullet of the How to use help, wrapped */
	void DrawHelpBullet(const char* Text) {
		ImGui::Bullet();
		ImGui::TextWrapped("%s", Text);
	}

	/**
	 * The Import Floorplan panel's How to use: what to do, in order, for the view shown (Simple or All settings), and how
	 * to draw a DXF so it comes in by itself. Open until a floorplan is opened the first time; folded after that
	 */
	void DrawSiteImportHowTo(bool bSimple, bool bHasFloorplan) {
		ImGui::SetNextItemOpen(!bHasFloorplan, ImGuiCond_Once);
		if (!ImGui::CollapsingHeader(bSimple ? ICON_FA_CIRCLE_QUESTION "  How to use###SiteImportHowToSimple"
			: ICON_FA_CIRCLE_QUESTION "  How to use###SiteImportHowToAll")) {
			return;
		}
		ImGui::Indent();
		if (bSimple) {
			DrawHelpStep(1, "Open a station drawing (DXF) or a floorplan picture (PNG, JPG, BMP). A PDF: export the page as "
				"PNG first. A DWG: convert it to DXF first (Save As DXF in AutoCAD, or the free ODA File Converter).");
			DrawHelpStep(2, "A drawing sets itself up: each plan becomes a floor, a section gives the floors their heights, and "
				"plans drawn side by side are put over each other by their grid labels. A picture: measure something you "
				"know the length of (a platform, a wall), and type that length.");
			DrawHelpStep(3, "Read What I found. A green tick was found; a yellow warning is a guess to check; a red cross is "
				"missing and the layout comes out wrong without it. Fix opens the setting to change.");
			DrawHelpStep(4, "Look at the drawing at the bottom: what will be made is outlined on it (walls in red, the other "
				"objects in their colours), each floor where it will be.");
			DrawHelpStep(5, "Press Make the layout. The walls, floors, gantries, escalators, spawners and waypoints are ordinary "
				"objects you can move and edit. Ctrl+Z undoes it all; making it again replaces it and keeps the spawners' steps.");
			DrawHelpStep(6, "Then Next steps: give each spawner its steps (where its people walk to), run the simulation, and "
				"save it as a station.");
		} else {
			DrawHelpStep(1, "Choose areas: drag a box round each plan (Top view: a floor) and each section (Side view: gives "
				"heights), or press Suggest areas, or Set up for me for all of it. Give each floor its Height (from a level "
				"picked on a section with Pick levels, or typed) and its Shift if it's drawn beside the others (Line up floors, "
				"Align floors, or typed). The main floor is placed at the middle of the world.");
			DrawHelpStep(2, "Units and layers: check the drawing's units, then give each layer what it holds (Walls, Floors, "
				"Barriers, Boxes, Pillars, Gantries, Escalators, Stairs, Labels, or Ignore). Hover over a layer to see where its "
				"lines are. A picture: set its scale instead.");
			DrawHelpStep(3, "Filters: leave out blocks that aren't walls (doors, furniture), or keep only an area drawn on the floor.");
			DrawHelpStep(4, "Preview and generate: check what will be made (outlined on the drawing and on the floor), then Generate.");
			ImGui::TextDisabled("A tick on a step: it's set. Hover over any button or setting to see what it does.");
		}
		if (ImGui::TreeNode("Drawing a DXF so it comes in by itself")) {
			DrawHelpBullet("One layer per kind of object, named for it: walls A-WALL, floor outlines A-FLOR, barriers "
				"...-BARRIER or RAILING, columns A-COLS, equipment A-EQPM, gantries A-GANTRY, escalators A-ESCL, stairs A-STAIR, "
				"labels A-ANNO or LABEL. Other names: set the layer's role in step 2.");
			DrawHelpBullet("Floors as closed outlines on the Floors layer; walls as lines (a wall drawn as its two faces is one wall).");
			DrawHelpBullet("A section (titled SECTION ...) with each floor drawn as a slab: its heights come from it.");
			DrawHelpBullet("Structural grid bubbles (A, B, 1, 2 in circles) at the same places on every plan, so plans drawn "
				"side by side are lined up.");
			DrawHelpBullet("SPAWN <name> beside a rectangle for a spawner, and a short name beside a cross or small circle for a "
				"waypoint; UP or DN beside each escalator.");
			DrawHelpBullet("Each plan and section titled (... LEVEL PLAN, SECTION ...) and drawn apart from the others.");
			ImGui::TreePop();
		}
		ImGui::Unindent();
		ImGui::Spacing();
	}
}

void UImGuiSystem::OpenSiteImportWindow() {
	bShowSiteImportWindow = true;
	ImGui::SetWindowFocus(SiteImportWindowName);
}

void UImGuiSystem::DrawSiteImportMessage() const {
	if (!SiteImportMessage.IsEmpty()) {
		ImGui::PushStyleColor(ImGuiCol_Text, bSiteImportFailed ? ImGuiTheme::FailureColor : ImGuiTheme::SuccessColor);
		ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*SiteImportMessage));
		ImGui::PopStyleColor();
	}
}

void UImGuiSystem::SetSiteImportMessage(const FString& Message, bool bFailed) {
	SiteImportMessage = Message;
	bSiteImportFailed = bFailed;
}

void UImGuiSystem::DrawSiteImportWindow() {
	USiteImportSubsystem* Importer = GetWorld()->GetSubsystem<USiteImportSubsystem>();
	// Leaving the level (Back to Menu, opening a project, ...): the panel closes, as the last frame stays on screen
	// while the next level loads, and its pictures are the importer's, which go with this world. Drawn, they would be
	// painted after they were freed (an ensure in SImGuiOverlay::OnPaint, or a crash)
	if (IsLevelOpening()) {
		bShowSiteImportWindow = false;
	}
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
		bShowSiteImportNextSteps = false;
	}
	AreaPicker->Highlight.ShowHovered(Importer->GetDrawing());
	// The Simple view has no step 1 to continue from: its preview is built at once (and All settings shows step 1 closed),
	// once a drawing is set up (not a whole drawing's walls for nothing)
	if (bSimpleSiteImport && Importer->HasFloorplan() && AreaPicker->bChoosingAreas && !IsWaitingForSiteImportSetUp(*Importer)) {
		AreaPicker->bChoosingAreas = false;
		AreaPicker->bApplyOpenState = true;
	}
	// Built a moment after the last change, once the areas are chosen (a large drawing's whole set of walls isn't
	// built for nothing while they're being chosen)
	if (!AreaPicker->bChoosingAreas) {
		Importer->UpdatePreview();
	}

	// A floating dialog like Save / Load: it's used once per station, not kept docked. Most of the viewport's height from
	// the start: fitted to the empty panel it would stay that small once a floorplan fills it (What I found, Make the
	// layout out of sight); it scrolls when its content is taller
	const ImGuiViewport* MainViewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(MainViewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(640.f, MainViewport->Size.y * 0.85f), ImGuiCond_Appearing);
	if (!ImGui::Begin(SiteImportWindowName, &bShowSiteImportWindow, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
		ImGui::End();
		return;
	}

	DrawSiteImportModeSwitch();
	DrawSiteImportHowTo(bSimpleSiteImport, Importer->HasFloorplan());
	if (bSimpleSiteImport) {
		DrawSimpleSiteImport(*Importer);
	} else {
		DrawSiteImportSteps(*Importer);
	}

	// The Simple view has its message and next steps under its Make button
	if (!bSimpleSiteImport) {
		DrawSiteImportMessage();
		DrawSiteImportNextSteps(*Importer);
		ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
		ImGui::TextWrapped("The main floor is centred on the world origin, the top of the plan towards +X; every other Top "
			"view is a floor at its height and shift. The walls are ordinary Wall objects and the slabs Floor objects: fix them with "
			"the gizmo, add start and end points, then save; the floorplan and these settings are saved with the layout. Generating "
			"again replaces the generated walls and slabs (also ones brought back by Ctrl+Z); one Ctrl+Z undoes a Generate or a Clear.");
		ImGui::PopStyleColor();
	}
	DrawSiteImportAutoSetUpConfirmation(*Importer);

	ImGui::End();

	DrawFloorplanOverlay();
}

void UImGuiSystem::DrawSiteImportModeSwitch() {
	if (ImGui::RadioButton(ICON_FA_WAND_MAGIC_SPARKLES " Simple", bSimpleSiteImport) && !bSimpleSiteImport) {
		bSimpleSiteImport = true;
		StopFloorplanClicks();
		AreaPicker->ReturnToAreasMode();
	}
	ImGui::SetItemTooltip("Open a drawing, check what was found, make the layout. Everything is set up for you.");
	ImGui::SameLine();
	if (ImGui::RadioButton(ICON_FA_SLIDERS " All settings", !bSimpleSiteImport)) {
		bSimpleSiteImport = false;
	}
	ImGui::SetItemTooltip("Every setting, in four steps: the areas of the drawing, its layers, filters, and the preview.");
	ImGui::Separator();
}

void UImGuiSystem::OpenFloorplanFromDialog(USiteImportSubsystem& Importer) {
	FString Path, Error;
	if (!Importer.OpenFileDialog(Path, Error)) {
		if (!Error.IsEmpty()) {
			SetSiteImportMessage(Error, true);
		}
		return;
	}
	if (!Importer.LoadFloorplan(Path, Error)) {
		SetSiteImportMessage(Error, true);
		return;
	}
	StopFloorplanClicks();
	bShowSiteImportNextSteps = false;
	if (Importer.IsDrawing()) {
		if (bSimpleSiteImport) {
			RunSiteImportAutoSetUp(Importer);
		} else {
			SetSiteImportMessage(FString::Printf(TEXT("Opened %s: drag a box round the plan to import (Top view), and round sections (Side view)"),
				*Importer.GetFloorplanName()), false);
		}
		return;
	}
	// A plan drawn at an angle would give staircase walls: measure its angle straight away (0 for a straight plan)
	FFloorplanSettings Settings = Importer.GetSettings();
	Settings.WallAngle = Importer.DetectWallAngle();
	Importer.SetSettings(Settings);
	const FString Name = Importer.GetFloorplanName();
	if (!FMath::IsNearlyZero(Settings.WallAngle, 0.05)) {
		SetSiteImportMessage(FString::Printf(TEXT("Opened %s. Its walls run at %.1f degrees: Wall angle set to that"), *Name, Settings.WallAngle), false);
	} else if (bSimpleSiteImport) {
		SetSiteImportMessage(FString::Printf(TEXT("Opened %s: say how big it is, then make the layout"), *Name), false);
	} else {
		SetSiteImportMessage(FString::Printf(TEXT("Opened %s: drag a box round the plan to import, or Continue for all of it"), *Name), false);
	}
}

void UImGuiSystem::DrawFloorplanInfo(USiteImportSubsystem& Importer) {
	const bool bUnreadable = !Importer.HasFloorplan() && !Importer.GetSourceFile().IsEmpty();
	if (bUnreadable) {
		// The layout's floorplan couldn't be read: still saved with it until removed
		ImGui::TextColored(ImGuiTheme::FailureColor, "%s couldn't be read", TCHAR_TO_UTF8(*Importer.GetFloorplanName()));
		ImGui::SameLine();
		if (ImGui::SmallButton("Remove")) {
			Importer.ClearFloorplan();
			SetSiteImportMessage(TEXT("Floorplan removed"), false);
		}
		ImGui::SetItemTooltip("It's kept with the layout until removed or replaced by another floorplan.");
		return;
	}
	if (!Importer.HasFloorplan()) {
		ImGui::TextDisabled("A PNG, JPG or BMP picture, or a DXF drawing.\nA PDF: export the page as PNG. A DWG: convert it to DXF first.");
		return;
	}
	if (Importer.IsDrawing()) {
		const FDxfDrawing& Drawing = Importer.GetDrawing();
		ImGui::Text("%s  (%d lines on %d layers)", TCHAR_TO_UTF8(*Importer.GetFloorplanName()), Drawing.Segments.Num(), Drawing.Layers.Num());
	} else {
		const FIntPoint Size = Importer.GetFloorplanSize();
		ImGui::Text("%s  (%d x %d px)", TCHAR_TO_UTF8(*Importer.GetFloorplanName()), Size.X, Size.Y);
	}
	bool bShowPicture = Importer.IsShowingPicture();
	if (ImGui::Checkbox("Show on the floor", &bShowPicture)) {
		Importer.SetShowPicture(bShowPicture);
	}
	ImGui::SameLine();
	float Opacity = Importer.GetPictureOpacity();
	ImGui::SetNextItemWidth(120.f);
	if (ImGui::SliderFloat("Opacity", &Opacity, 0.05f, 1.f, "%.2f", ImGuiSliderFlags_AlwaysClamp)) {
		Importer.SetPictureOpacity(Opacity);
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Remove")) {
		Importer.ClearFloorplan();
		StopFloorplanClicks();
		bShowSiteImportNextSteps = false;
		SetSiteImportMessage(TEXT("Floorplan removed; the walls made from it stay"), false);
	}
	ImGui::SetItemTooltip("Takes the floorplan away (and out of the layout when it's next saved). The walls stay.");
}

void UImGuiSystem::DrawSiteImportSteps(USiteImportSubsystem& Importer) {
	FAreaPickerState& Picker = *AreaPicker;
	// --- The picture or drawing
	if (ImGui::Button(ICON_FA_IMAGE "  Open floorplan (picture or DXF)...")) {
		OpenFloorplanFromDialog(Importer);
	}
	DrawFloorplanInfo(Importer);
	const bool bUnreadable = !Importer.HasFloorplan() && !Importer.GetSourceFile().IsEmpty();

	// --- 1 Choose areas (needs the floorplan's picture). A Fix from the Simple view opens its step whatever else
	if (Importer.HasFloorplan()) {
		const EStepState AreaState = Importer.GetAreas().IsValidIndex(Importer.GetImportArea()) ? EStepState::Done
			: SiteImport::HasAreasButNoTop(Importer.GetAreas(), Importer.GetImportArea()) ? EStepState::Problem : EStepState::None;
		TOptional<bool> ForceOpen;
		if (Picker.bApplyOpenState) {
			ForceOpen = Picker.bChoosingAreas;
			Picker.bApplyOpenState = false;
		}
		if (const TOptional<bool> PendingOpen = Picker.TakePendingOpen(SiteImportStepIds::Areas); PendingOpen.IsSet()) {
			ForceOpen = PendingOpen;
		}
		if (StepHeader(SiteImportStepIds::Areas, "1  Choose areas", AreaState, ForceOpen)) {
			DrawAreaStep(Importer);
		}
	}

	// --- 2 Units and wall layers / scale, 3 Filters. An unreadable drawing has no layers to show (its settings stay
	// saved); a picture's settings are always shown
	const bool bDrawingSettings = Importer.IsDrawing() && !bUnreadable;
	if (bDrawingSettings) {
		const FVector2D PlanSize = Importer.GetDrawingPlanSizeMetres();
		const bool bLayersProblem = PlanSize.GetMax() < USiteImportSubsystem::MinDrawingSizeMetres || Importer.GetDrawingSettings().WallLayers.IsEmpty();
		if (StepHeader(SiteImportStepIds::Layers, "2  Units and layers", bLayersProblem ? EStepState::Problem : EStepState::Done,
			Picker.TakePendingOpen(SiteImportStepIds::Layers))) {
			DrawDrawingLayers(Importer);
		}
		if (StepHeader(SiteImportStepIds::Filters, "3  Filters", EStepState::None, TOptional<bool>(), false)) {
			DrawDrawingFilters(Importer);
		}
	} else if (!Importer.IsDrawing()) {
		if (StepHeader(SiteImportStepIds::Scale, "2  Scale", Importer.HasFloorplan() ? EStepState::Done : EStepState::None)) {
			DrawPictureScale(Importer);
		}
		if (StepHeader(SiteImportStepIds::Filters, "3  Filters", EStepState::None, TOptional<bool>(), false)) {
			DrawPictureFilters(Importer);
		}
	}

	// --- 4 Preview and Generate
	// No preview while the areas are being chosen: nothing to wait for yet
	const EStepState PreviewState = (!Importer.HasFloorplan() || Picker.bChoosingAreas) ? EStepState::None
		: Importer.IsPreviewPending() ? EStepState::Busy
		: Importer.IsPreviewOk() ? EStepState::Done : EStepState::Problem;
	if (StepHeader(SiteImportStepIds::Generate, "4  Preview and generate", PreviewState)) {
		DrawGenerateStep(Importer);
	}
}

void UImGuiSystem::DrawSimpleSiteImport(USiteImportSubsystem& Importer) {
	FAreaPickerState& Picker = *AreaPicker;
	const float BigButtonHeight = ImGui::GetFrameHeight() * 1.6f;

	// --- Open
	if (!Importer.HasFloorplan()) {
		ImGui::TextWrapped("Turn a station drawing into a layout in two clicks: open it, check what was found, then make the layout.");
		ImGui::Spacing();
		if (ImGuiTheme::AccentButton(ICON_FA_FOLDER_OPEN "  Open a station drawing (DXF) or floorplan picture...", ImVec2(-FLT_MIN, BigButtonHeight))) {
			OpenFloorplanFromDialog(Importer);
		}
		DrawFloorplanInfo(Importer);
		ImGui::TextDisabled("The team's drawings are in the Floorplans folder, where the Open dialog starts.");
		return;
	}
	DrawFloorplanInfo(Importer);
	if (!Importer.HasFloorplan()) {
		return;	// just removed
	}
	if (ImGui::SmallButton(ICON_FA_FOLDER_OPEN " Open another...")) {
		OpenFloorplanFromDialog(Importer);
	}
	// A drawing opened in All settings (or a layout's, with no areas) isn't set up yet: the button is all there is to show
	const bool bWaitingForSetUp = IsWaitingForSiteImportSetUp(Importer);
	if (Importer.IsDrawing() && !bWaitingForSetUp) {
		ImGui::SameLine();
		if (ImGui::SmallButton(ICON_FA_ROTATE_LEFT " Start again from the drawing")) {
			RequestSiteImportAutoSetUp(Importer);
		}
		ImGui::SetItemTooltip("Sets everything up from the drawing again: the plans and sections, the floors' heights and\n"
			"the levels. What you changed in All settings is replaced (the layer roles and filters stay).");
	}

	// --- A picture: how big it is is the one thing it can't say
	if (!Importer.IsDrawing()) {
		ImGui::SeparatorText("How big is it?");
		ImGui::TextDisabled("Measure on the picture: click both ends of something you know the length of (a platform, a\n"
			"wall), then type that length. The picture must be shown on the floor.");
		DrawPictureScale(Importer);
	}

	// The drawing with what will be made on it, last: what was found and the Make button come first, without scrolling
	auto DrawFloorplanPicture = [this, &Importer, &Picker]() {
		ImGui::SeparatorText(Importer.IsDrawing() ? "The drawing" : "The picture");
		Picker.bViewOnly = true;
		DrawAreaPicker(Importer);
		Picker.bViewOnly = false;
	};
	if (bWaitingForSetUp) {
		if (ImGuiTheme::AccentButton(ICON_FA_WAND_MAGIC_SPARKLES "  Set up for me", ImVec2(-FLT_MIN, BigButtonHeight))) {
			RunSiteImportAutoSetUp(Importer);
		}
		ImGui::SetItemTooltip("Finds the drawing's plans and sections, each floor's height and where the station sits.");
		DrawFloorplanPicture();
		return;
	}

	// --- What was found, each doubt with its fix
	ImGui::SeparatorText("What I found");
	const TArray<FSiteImportFinding> Findings = Importer.GetSetUpFindings();
	for (int32 Index = 0; Index < Findings.Num(); ++Index) {
		const FSiteImportFinding& Finding = Findings[Index];
		ImGui::PushID(Index);
		switch (Finding.State) {
		case ESiteImportFindingState::Ok:
			ImGui::TextColored(ImGuiTheme::SuccessColor, ICON_FA_CIRCLE_CHECK);
			ImGui::SetItemTooltip("Found in the drawing");
			break;
		case ESiteImportFindingState::Check:
			ImGui::TextColored(ImGuiTheme::WarningColor, ICON_FA_TRIANGLE_EXCLAMATION);
			ImGui::SetItemTooltip("A guess: check it (Fix opens the setting)");
			break;
		case ESiteImportFindingState::Missing:
			ImGui::TextColored(ImGuiTheme::FailureColor, ICON_FA_CIRCLE_XMARK);
			ImGui::SetItemTooltip("Missing: the layout comes out wrong without it (Fix opens the setting)");
			break;
		}
		ImGui::SameLine();
		if (Finding.State != ESiteImportFindingState::Ok && Finding.Fix != ESiteImportFix::None) {
			if (ImGui::SmallButton("Fix")) {
				ApplySiteImportFix(Importer, Finding);
			}
			ImGui::SetItemTooltip("Opens All settings at what to change, and says what to do.");
			ImGui::SameLine();
		}
		ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*Finding.Text));
		ImGui::PopID();
	}

	// --- What it will make
	ImGui::SeparatorText("It will make");
	if (Importer.IsPreviewPending()) {
		ImGui::TextDisabled("Working it out...");
	} else if (Importer.IsPreviewOk()) {
		ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*Importer.GetPreviewCountsText()));
		if (Importer.GetPreviewFloors().Num() > 1) {
			DrawPreviewFloorList(Importer);
		}
	} else {
		ImGui::PushStyleColor(ImGuiCol_Text, ImGuiTheme::FailureColor);
		ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*Importer.GetPreviewMessage()));
		ImGui::PopStyleColor();
	}

	// --- Make it, as step 4's Generate (not while the timeline shows the past)
	const bool bShowingPast = IsTimelineShowingPast();
	const bool bReady = Importer.IsPreviewOk() && !Importer.IsPreviewPending();
	ImGui::Spacing();
	ImGui::BeginDisabled(!bReady || bShowingPast);
	if (ImGuiTheme::AccentButton(ICON_FA_HAMMER "  Make the layout", ImVec2(-FLT_MIN, BigButtonHeight))) {
		GenerateSiteImportFromPanel(Importer);
	}
	ImGui::EndDisabled();
	if (bShowingPast) {
		ImGui::SetItemTooltip("%s", ShowingPastTip);
	} else if (!bReady) {
		ImGui::SetItemTooltip("Waiting for what it will make (above)");
	}
	if (Importer.GetGeneratedCount() > 0) {
		ImGui::TextDisabled("Making it again replaces what it made before, keeping the spawners' steps. Ctrl+Z undoes it.");
	}
	// What making it did, and what to do next, under the button
	DrawSiteImportMessage();
	DrawSiteImportNextSteps(Importer);

	DrawFloorplanPicture();
	DrawPreviewLegend();
}

bool UImGuiSystem::IsWaitingForSiteImportSetUp(const USiteImportSubsystem& Importer) const {
	return Importer.IsDrawing() && Importer.GetAreas().IsEmpty() && !Importer.HasAutoSetUpRun();
}

void UImGuiSystem::RequestSiteImportAutoSetUp(USiteImportSubsystem& Importer) {
	if (Importer.GetAreas().IsEmpty()) {
		RunSiteImportAutoSetUp(Importer);
	} else {
		bConfirmSiteImportAutoSetUp = true;
	}
}

void UImGuiSystem::RunSiteImportAutoSetUp(USiteImportSubsystem& Importer) {
	FAreaPickerState& Picker = *AreaPicker;
	if (!Importer.AutoSetUp()) {
		SetSiteImportMessage(TEXT("Only a DXF drawing can be set up by itself"), true);
		return;
	}
	Picker.ForgetAreas();
	Picker.Suggestions.Reset();
	// The preview starts; in All settings step 1 stays open, to show what was set up
	Picker.bChoosingAreas = false;
	Picker.bApplyOpenState = bSimpleSiteImport;
	bShowSiteImportNextSteps = false;
	const TArray<FSiteImportFinding> Findings = Importer.GetSetUpFindings();
	const int32 NumDoubts = Algo::CountIf(Findings, [](const FSiteImportFinding& Finding) { return Finding.State != ESiteImportFindingState::Ok; });
	SetSiteImportMessage(NumDoubts == 0
		? FString::Printf(TEXT("Set up %s from the drawing: check what was found, then Make the layout"), *Importer.GetFloorplanName())
		: FString::Printf(TEXT("Set up %s from the drawing: %s to check (Fix), then Make the layout"), *Importer.GetFloorplanName(),
			*USiteImportSubsystem::CountOf(NumDoubts, TEXT("thing"), TEXT("things"))), false);
}

void UImGuiSystem::DrawSiteImportAutoSetUpConfirmation(USiteImportSubsystem& Importer) {
	constexpr const char* PopupName = "Set up from the drawing?";
	if (bConfirmSiteImportAutoSetUp) {
		ImGui::OpenPopup(PopupName);
		bConfirmSiteImportAutoSetUp = false;
	}
	if (ImGui::BeginPopupModal(PopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::TextUnformatted("The plans and sections, the floors' heights, shifts and the levels are\n"
			"set up from the drawing again, replacing what was marked or typed.\n"
			"The layer roles and filters stay. Nothing in the layout changes until Make the layout.");
		if (ImGuiTheme::AccentButton("Set up again")) {
			RunSiteImportAutoSetUp(Importer);
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
}

void UImGuiSystem::ApplySiteImportFix(USiteImportSubsystem& Importer, const FSiteImportFinding& Finding) {
	FAreaPickerState& Picker = *AreaPicker;
	auto SetMessage = [this](const FString& Message, bool bFailed) { SetSiteImportMessage(Message, bFailed); };
	bSimpleSiteImport = false;
	Picker.ReturnToAreasMode();
	const TArray<FImportArea>& Areas = Importer.GetAreas();
	const bool bHasArea = Areas.IsValidIndex(Finding.AreaIndex);
	const FString Name = bHasArea ? Areas[Finding.AreaIndex].Name : FString();
	if (bHasArea) {
		Picker.Selected = Finding.AreaIndex;
	}
	switch (Finding.Fix) {
	case ESiteImportFix::Units:
		Picker.PendingOpenStep = SiteImportStepIds::Layers;
		SetMessage(TEXT("Step 2: choose the drawing's units (Drawing units), or Read as metres"), false);
		break;
	case ESiteImportFix::Layers:
		Picker.PendingOpenStep = SiteImportStepIds::Layers;
		SetMessage(TEXT("Step 2: give each layer what it holds (Walls for the walls' layer, Floors for floor outlines; hover a layer to see it)"), false);
		break;
	case ESiteImportFix::Levels:
		Picker.PendingOpenStep = SiteImportStepIds::Areas;
		SetMessage(FString::Printf(TEXT("%s is selected: check its levels under the areas (remove a wrong one; Pick levels adds one by clicking its line)"),
			*Name), false);
		break;
	case ESiteImportFix::FloorHeight:
		Picker.PendingOpenStep = SiteImportStepIds::Areas;
		SetMessage(FString::Printf(TEXT("Type %s's height in its Height box (metres above the lowest floor), or pick a section's level there"), *Name), false);
		break;
	case ESiteImportFix::FloorShift:
		Picker.PendingOpenStep = SiteImportStepIds::Areas;
		if (bHasArea) {
			BeginFloorAlignment(Picker, Importer, Finding.AreaIndex, SetMessage);	// says what to click
		} else {
			SetMessage(TEXT("Type each floor's Shift, or align it by clicks (the crosshair beside it)"), false);
		}
		break;
	case ESiteImportFix::Areas:
	case ESiteImportFix::None:
		Picker.PendingOpenStep = SiteImportStepIds::Areas;
		SetMessage(Importer.IsDrawing()
			? FString(TEXT("Drag a box round each plan (New box: Top view) and each section (Side view) in the picture, or press Suggest areas"))
			: FString(TEXT("Drag a box round each plan in the picture: each one is a floor")), false);
		break;
	}
}

bool UImGuiSystem::GenerateSiteImportFromPanel(USiteImportSubsystem& Importer) {
	HideGizmoOnGeneratedObjects(Importer);
	FString Message;
	const bool bGenerated = Importer.Generate(Message);
	SetSiteImportMessage(Message, !bGenerated);
	bShowSiteImportNextSteps = bGenerated;
	return bGenerated;
}

void UImGuiSystem::HideGizmoOnGeneratedObjects(const USiteImportSubsystem& Importer) {
	const TArray<AActor*> Generated = Importer.GetGeneratedActors();
	HideGizmoIf([&Generated](const AActor* GizmoTarget) { return Generated.Contains(GizmoTarget); });
}

bool UImGuiSystem::IsTimelineShowingPast() const {
	// Play Replay only runs while scrubbing, so this covers it too
	const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld());
	return Replay && Replay->IsScrubbing();
}

void UImGuiSystem::DrawSiteImportNextSteps(USiteImportSubsystem& Importer) {
	if (!bShowSiteImportNextSteps || Importer.GetGeneratedCount() == 0) {
		return;
	}
	ImGui::SeparatorText("Next steps");
	// 1: where the crowd goes. Spawners from a drawing have no steps, and a drawing without a Labels layer (or a
	// picture) gives none at all
	const TArray<ASpawnerWaypoint*> Spawners = Importer.GetGeneratedSpawners();
	const TArray<ASpawnerWaypoint*> SpawnersWithoutSteps = Spawners.FilterByPredicate([](const ASpawnerWaypoint* Spawner) {
		return !USiteImportSubsystem::HasWalkStep(*Spawner);
	});
	if (Spawners.IsEmpty()) {
		ImGui::TextColored(ImGuiTheme::WarningColor, ICON_FA_TRIANGLE_EXCLAMATION);
		ImGui::SameLine();
		ImGui::TextWrapped("No spawners were made: place a Spawner and the waypoints its people walk to (or give the drawing a Labels layer)");
	} else if (!SpawnersWithoutSteps.IsEmpty()) {
		ImGui::TextColored(ImGuiTheme::WarningColor, ICON_FA_TRIANGLE_EXCLAMATION);
		ImGui::SameLine();
		if (ImGui::SmallButton("Show me")) {
			SelectWithGizmo(SpawnersWithoutSteps[0]);
			SetSiteImportMessage(FString::Printf(TEXT("Selected %s: in its Spawner panel, add a step walking to a waypoint (or a set of them), then End"),
				*SpawnersWithoutSteps[0]->GetWaypointName()), false);
		}
		ImGui::SetItemTooltip("Selects the first of them: its Spawner panel has its steps");
		ImGui::SameLine();
		ImGui::TextWrapped("%s: give each one steps, where its people walk to", TCHAR_TO_UTF8(*USiteImportSubsystem::CountOf(SpawnersWithoutSteps.Num(),
			TEXT("spawner sends nobody anywhere yet"), TEXT("spawners send nobody anywhere yet"))));
	} else {
		ImGui::TextColored(ImGuiTheme::SuccessColor, ICON_FA_CIRCLE_CHECK);
		ImGui::SameLine();
		ImGui::TextUnformatted("Every spawner has somewhere to send people");
	}
	// 2 and 3: run it, keep it. While the timeline shows the past, running is the Simulation bar's Run from Here
	if (UCrowdSimulationSubsystem* Simulation = GetWorld()->GetSubsystem<UCrowdSimulationSubsystem>()) {
		const bool bPaused = Simulation->IsPaused();
		const bool bShowingPast = IsTimelineShowingPast();
		ImGui::BeginDisabled(bShowingPast);
		if (ImGui::Button(bPaused ? ICON_FA_PLAY "  Run the simulation" : ICON_FA_PAUSE "  Pause the simulation")) {
			Simulation->SetPaused(!bPaused);
		}
		ImGui::EndDisabled();
		if (bShowingPast) {
			ImGui::SetItemTooltip("The timeline shows a past moment: use Run from Here or Live in the Simulation bar");
		}
		ImGui::SameLine();
	}
	if (ImGui::Button(ICON_FA_FLOPPY_DISK "  Save as a station...")) {
		OpenSaveLoadWindow();
	}
	ImGui::TextDisabled("To count people through a gate line or an exit, place Throughput Gates yourself.");
}

void UImGuiSystem::DrawAreaStep(USiteImportSubsystem& Importer) {
	FAreaPickerState& Picker = *AreaPicker;
	auto SetMessage = [this](const FString& Message, bool bFailed) { SetSiteImportMessage(Message, bFailed); };
	// Aligning and lining up need two floors (the toolbar's buttons and the rows')
	const bool bHasTwoFloors = SiteImport::GetFloorAreaIndices(Importer.GetAreas()).Num() >= 2;
	ImGui::TextDisabled("Drag a box round each plan to make walls from (Top view: a floor) and round sections (Side view: never\n"
		"walls). Give each floor its height, and a shift if its plan is drawn beside the others. Everything outside the\n"
		"boxes is left out. No boxes: the whole floorplan, one floor.");

	// --- Toolbar: the kind of the next box, view, suggestions, level picking, aligning floors, back to the whole floorplan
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
		ImGui::SameLine();
		if (ImGui::SmallButton(ICON_FA_WAND_MAGIC_SPARKLES " Set up for me")) {
			RequestSiteImportAutoSetUp(Importer);
		}
		ImGui::SetItemTooltip("Sets every area up from the drawing: its views as areas, each section's floor levels, every\n"
			"floor's height, the lowest the main one, and where the station sits. Replaces the areas marked.");
		ImGui::SameLine();
		const bool bSideSelected = GetSelectedSideArea(Picker, Importer) != INDEX_NONE;
		ImGui::BeginDisabled(!bSideSelected && !Picker.IsPickingLevels());
		if (ImGui::SmallButton(Picker.IsPickingLevels() ? ICON_FA_STOP " Stop picking" : ICON_FA_RULER_VERTICAL " Pick levels")) {
			if (Picker.IsPickingLevels()) {
				Picker.ReturnToAreasMode();
			} else {
				Picker.StartPickingLevels();
				SetSiteImportMessage(TEXT("Click each floor's line in the side view (the first is the datum, 0 m), then give the floors their level in Height"), false);
			}
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Select a Side view (click it), then click its floors' lines: each becomes a level, its height\n"
			"from how far it's drawn above the datum level. Floors take a level in their Height.");
	}
	// The floors' buttons on a row of their own: one row ran past the panel's edge (found in the game)
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted("Floors:");
	ImGui::SameLine();
	// Stops aligning however it was started (here or a floor's row), also after the first click
	const bool bAligning = Picker.IsAligning();
	ImGui::BeginDisabled(!bAligning && !bHasTwoFloors);
	if (ImGui::SmallButton(bAligning ? ICON_FA_STOP " Stop aligning" : ICON_FA_CROSSHAIRS " Align floors")) {
		if (bAligning) {
			Picker.ReturnToAreasMode();
		} else {
			BeginFloorAlignment(Picker, Importer, INDEX_NONE, SetMessage);
		}
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("%s", bAligning ? "Stop aligning (Esc)"
		: "Click a point on a plan (a column, a corner), then the same point on the plan it lines up with:\n"
		"the first plan's Shift is set so the two land on each other. Needs two Top views.");
	if (Importer.IsDrawing()) {
		ImGui::SameLine();
		ImGui::BeginDisabled(!bHasTwoFloors);
		if (ImGui::SmallButton(ICON_FA_WAND_MAGIC_SPARKLES " Line up floors")) {
			Picker.ReturnToAreasMode();
			FString Message;
			const int32 NumLinedUp = Importer.LineUpFloors(&Message);
			SetSiteImportMessage(Message, NumLinedUp == 0);
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Sets every floor's Shift from the drawing: the grid labels (A, B, 1, 2 in circles) drawn on\n"
			"both plans, else escalators drawn on both. Floors neither lines up keep their Shift.");
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(!Importer.HasKeepArea() && Importer.GetAreas().IsEmpty());
	if (ImGui::SmallButton("Whole floorplan")) {
		Importer.ClearKeepArea();	// with areas, removes them all
		Picker.ForgetAreas();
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
			ImGui::TableSetupColumn("Height", ImGuiTableColumnFlags_WidthFixed, 120.f);
			ImGui::TableSetupColumn("Shift right, up", ImGuiTableColumnFlags_WidthFixed, 170.f);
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
					DrawFloorHeight(Importer, Index, Area);
					ImGui::TableNextColumn();
					double Shift[2] = { Area.Shift.X, Area.Shift.Y };
					const double MaxShift = SiteImport::MaxFloorShiftMetres;
					const double MinShift = -MaxShift;
					ImGui::SetNextItemWidth(-(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x));
					if (ImGui::DragScalarN("##Shift", ImGuiDataType_Double, Shift, 2, 0.1f, &MinShift, &MaxShift, "%.2f m", ImGuiSliderFlags_AlwaysClamp)) {
						Importer.SetFloorShift(Index, FVector2D(Shift[0], Shift[1]));
					}
					ImGui::SetItemTooltip("Where the plan really is from where it's drawn, in metres to the plan's right and up: a plan\n"
						"drawn 40 m right of the one below it gets -40, 0. Plans drawn on top of each other: 0, 0.\n"
						"Or set it by clicks with the button beside it.");
					ImGui::SameLine(0.f, ImGui::GetStyle().ItemInnerSpacing.x);
					const bool bAligningThis = Picker.IsAligning() && Picker.FloorToAlign == Index;
					ImGui::BeginDisabled(!bAligningThis && !bHasTwoFloors);
					if (ImGui::Button(bAligningThis ? ICON_FA_STOP "##Align" : ICON_FA_CROSSHAIRS "##Align", ImVec2(ImGui::GetFrameHeight(), 0.f))) {
						if (bAligningThis) {
							Picker.ReturnToAreasMode();
						} else {
							BeginFloorAlignment(Picker, Importer, Index, SetMessage);
						}
					}
					ImGui::EndDisabled();
					ImGui::SetItemTooltip("%s", bAligningThis ? "Stop aligning (Esc)"
						: "Align this floor by clicks: a point on its plan, then the same point on the plan it lines up\n"
						"with, in the picture above. Its Shift is set so the two land on each other.");
				} else {
					if (Importer.IsDrawing()) {
						ImGui::TextDisabled("%s", TCHAR_TO_UTF8(*USiteImportSubsystem::CountOf(Area.SectionLevels.Num(), TEXT("level"), TEXT("levels"))));
					}
					ImGui::TableNextColumn();
				}
				ImGui::TableNextColumn();
				bool bRemoved = false;
				if (ImGui::SmallButton(ICON_FA_XMARK)) {
					Importer.RemoveArea(Index);
					Picker.ForgetAreas();
					bRemoved = true;
				}
				ImGui::SetItemTooltip("Remove this area");
				ImGui::PopID();
				if (bRemoved) {
					break;	// the rows after it are drawn from the areas as they are, next frame (their indices moved)
				}
			}
			ImGui::EndTable();
		}
		DrawSectionLevels(Importer, [this](const FString& Message, bool bFailed) { SetSiteImportMessage(Message, bFailed); });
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
		Picker.ReturnToAreasMode();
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
	UTexture2D* Texture = GetOverviewPicture(Importer);
	if (!Texture) {
		ImGui::TextDisabled("(no picture to choose on)");
		return;
	}
	const float Width = FMath::Max(ImGui::GetContentRegionAvail().x, 100.f);
	// Shorter in the Simple view, whose What I found and Make button are above it
	const float Height = Picker.bViewOnly ? FMath::Clamp(Width * 0.45f, 200.f, 380.f) : FMath::Clamp(Width * 0.62f, 220.f, 560.f);
	const ImVec2 CanvasMin = ImGui::GetCursorScreenPos();
	ImGui::InvisibleButton("##AreaPicker", ImVec2(Width, Height), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
	const bool bHovered = ImGui::IsItemHovered();
	const bool bActive = ImGui::IsItemActive();
	// The wheel zooms the picture, not the panel
	ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);

	const FPickerView View(Picker, CanvasMin, ImVec2(CanvasMin.x + Width, CanvasMin.y + Height), FVector2D(Texture->GetSizeX(), Texture->GetSizeY()));
	HandlePickerZoomAndPan(Picker, View, bHovered, bActive);
	// Picking levels needs a drawing's side view selected (removed, or its kind changed: picking stops)
	if (Picker.IsPickingLevels() && (GetSelectedSideArea(Picker, Importer) == INDEX_NONE || ImGui::IsKeyPressed(ImGuiKey_Escape))) {
		Picker.ReturnToAreasMode();
	}
	// Aligning needs two floors, and the one being aligned still a floor (removed, or its kind changed: aligning stops)
	const TArray<FImportArea>& Areas = Importer.GetAreas();
	if (Picker.IsAligning() && (ImGui::IsKeyPressed(ImGuiKey_Escape) || SiteImport::GetFloorAreaIndices(Areas).Num() < 2
		|| (Picker.FloorToAlign != INDEX_NONE && !SiteImport::IsFloorArea(Areas, Picker.FloorToAlign)))) {
		Picker.ReturnToAreasMode();
	}
	auto SetMessage = [this](const FString& Message, bool bFailed) { SetSiteImportMessage(Message, bFailed); };
	// What a click would pick, once a frame (painted as it was before this frame's click: a frame late after one)
	const TOptional<double> SnapY = bHovered ? GetSnapYUnderMouse(Picker, View, Importer) : TOptional<double>();
	const TOptional<FAlignTarget> AlignTarget = bHovered ? GetAlignTargetUnderMouse(Picker, View, Importer) : TOptional<FAlignTarget>();
	// The Simple view's picture only shows: its clicks change nothing
	switch (Picker.bViewOnly ? EAreaPickerMode::Areas : Picker.Mode) {
	case EAreaPickerMode::Levels:
		HandleLevelClicks(Picker, View, Importer, bHovered, SnapY, SetMessage);
		break;
	case EAreaPickerMode::Alignment:
		HandleAlignClicks(Picker, Importer, bHovered, AlignTarget, SetMessage);
		break;
	case EAreaPickerMode::Areas:
		if (!Picker.bViewOnly) {
			HandlePickerClicks(Picker, View, Importer, bHovered, SetMessage);
		}
		break;
	}
	PaintPicker(Picker, View, Importer, Texture, bShowWallPreview, Picker.IsPickingLevels() ? SnapY : TOptional<double>(), AlignTarget);

	if (bHovered && !Picker.bPressed) {
		if (Picker.bViewOnly) {
			ImGui::SetTooltip("What the layout will be made of, on the drawing. Wheel: zoom. Right or middle drag: pan.");
		} else if (Picker.IsPickingLevels()) {
			ImGui::SetTooltip("%s", SnapY.IsSet() ? "Click: add this level (a slab's bottom line gives its top)"
				: "Point at a floor's line in the side view. Wheel: zoom. Right drag: pan. Esc: stop picking.");
		} else if (Picker.IsAligning()) {
			const bool bFirstClick = !Picker.PointOnFloorToAlign.IsSet();
			const bool bFloorFixed = bFirstClick && Areas.IsValidIndex(Picker.FloorToAlign);
			const FString Step = !bFirstClick ? FString(TEXT("Click the same point on the plan it lines up with."))
				: bFloorFixed ? FString::Printf(TEXT("Click a point on %s's plan (a column, a corner)."), *Areas[Picker.FloorToAlign].Name)
				: FString(TEXT("Click a point on the plan to move (a column, a corner)."));
			// Before the first click with a row's floor fixed, another floor's plan isn't one to click
			const FString Snap = !AlignTarget.IsSet() ? (bFloorFixed ? FString::Printf(TEXT("Not on %s's plan."), *Areas[Picker.FloorToAlign].Name)
					: FString(TEXT("Not on a floor's plan.")))
				: AlignTarget->bSnapped ? FString(TEXT("Snapped (orange ring)."))
				: Importer.IsDrawing() ? FString(TEXT("No line end or column here: the click is used as it is.")) : FString();
			ImGui::SetTooltip("%s %s\nWheel: zoom. Right drag: pan. Esc: stop aligning.", TCHAR_TO_UTF8(*Step), TCHAR_TO_UTF8(*Snap));
		} else {
			ImGui::SetTooltip("Drag: a %s box. Drag a corner: resize. Wheel: zoom. Right drag: pan.", TCHAR_TO_UTF8(SiteImport::GetAreaKindName(Picker.NewKind)));
		}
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
	const FLayerRowFocus FocusedLayer = DrawLayerRoleList(Drawing, Settings);
	if (Drawing.Layers.IsValidIndex(FocusedLayer.LayerIndex)) {
		// No tooltip over the open role combo
		const FDxfLayer& Layer = Drawing.Layers[FocusedLayer.LayerIndex];
		HighlightHovered(AreaPicker->Highlight, Importer, FDxfHighlight::OfLayer(FocusedLayer.LayerIndex), !FocusedLayer.bRoleComboOpen,
			FString::Printf(TEXT("%s: %s"), *Layer.Name, *LayerDetail(Layer)));
	}
	DrawObjectHeights(Settings);
	if (Drawing.Layers.Num() <= 2 && Drawing.Segments.Num() > 10000) {
		ImGui::TextColored(ImGuiTheme::WarningColor, "Nearly every line is on one layer (an export from a 3D program?):\n"
			"the layers can't tell walls apart. Choose the area carefully; a 3D model (glTF) may import better.");
	}

	if (Drawing.EntitiesSkipped > 0) {
		ImGui::TextDisabled("%d texts, dimensions, hatches and arcs skipped", Drawing.EntitiesSkipped);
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
		const int32 HoveredBlock = DrawNameChecklist("ExcludedBlocks", "Ticked blocks are never walls or objects (doors, furniture)", Drawing.Blocks.Num(), 6,
			[&Drawing](int32 Index) { return Drawing.Blocks[Index].Name; },
			[&Drawing](int32 Index) { return BlockDetail(Drawing.Blocks[Index]); },
			Settings.ExcludedBlocks);
		const TCHAR* const BlockListHelp = TEXT("Blocks named *U... are dynamic blocks: CAD gives them no readable name. A block nested in\n"
			"another counts as the outer one (a whole plan inserted as one block can't have its doors left out).");
		if (Drawing.Blocks.IsValidIndex(HoveredBlock)) {
			// Where the block is placed, with the list's own help under it
			const FDxfBlock& Block = Drawing.Blocks[HoveredBlock];
			HighlightHovered(AreaPicker->Highlight, Importer, FDxfHighlight::OfBlock(HoveredBlock), true,
				FString::Printf(TEXT("%s: %s"), *Block.Name, *BlockDetail(Block)), BlockListHelp);
		} else {
			ImGui::SetItemTooltip("%s", TCHAR_TO_UTF8(BlockListHelp));
		}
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
				const FString Heading = FString::Printf(TEXT("Would place %s on %d floors:"), *Importer.GetPreviewCountsText(), Floors.Num());
				ImGui::TextColored(ImGuiTheme::SuccessColor, "%s", TCHAR_TO_UTF8(*Heading));
				DrawPreviewFloorList(Importer);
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
		ImGui::Checkbox("Show the preview", &bShowWallPreview);
		ImGui::SetItemTooltip("The walls, floors and objects Generate would place, drawn in the picture above and on the floor.\n"
			"Nothing is placed until you press Generate walls.");
		DrawPreviewLegend();
	}

	// --- Generate / Clear. Not while the timeline shows the past (nor replay playback, which only runs then): Live would
	// put back the walls they removed and keep the ones Generate placed alongside them (the recording doesn't know those)
	const bool bShowingPast = IsTimelineShowingPast();
	ImGui::BeginDisabled(!Importer.HasFloorplan() || bShowingPast);
	if (ImGui::Button(ICON_FA_FILE_IMPORT "  Generate walls")) {
		GenerateSiteImportFromPanel(Importer);
	}
	ImGui::EndDisabled();
	if (bShowingPast) {
		ImGui::SetItemTooltip("%s", ShowingPastTip);
	}
	const int32 NumGenerated = Importer.GetGeneratedCount();
	ImGui::SameLine();
	ImGui::BeginDisabled(NumGenerated == 0 || bShowingPast);
	if (ImGui::Button(TCHAR_TO_UTF8(*FString::Printf(TEXT("%s  Clear generated (%d)###ClearGenerated"), UTF8_TO_TCHAR(ICON_FA_TRASH), NumGenerated)))) {
		HideGizmoOnGeneratedObjects(Importer);
		SetSiteImportMessage(FString::Printf(TEXT("Removed %d generated walls, slabs and objects"), Importer.ClearGenerated()), false);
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
		AreaPicker->ReturnToAreasMode();	// level picking and aligning floors too: reopened, the picker starts afresh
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
		// Box N (corners 4N to 4N + 3) in ColourOf(N), with an arrow across it where HasArrow(N)
		auto DrawBoxes = [&](const TArray<FVector>& Corners, TFunctionRef<ImU32(int32)> ColourOf, float Thickness,
			TFunctionRef<bool(int32)> HasArrow) {
			ImVec2 Points[4];
			for (int32 Index = 0; Index + 3 < Corners.Num(); Index += 4) {
				const ImU32 Colour = ColourOf(Index / 4);
				FBox2D Extent(ForceInit);
				bool bInFront = true;
				for (int32 Corner = 0; Corner < 4 && bInFront; ++Corner) {
					bInFront = Projector.Project(Corners[Index + Corner], Points[Corner]);
					Extent += FVector2D(Points[Corner].x, Points[Corner].y);
				}
				if (bInFront && Extent.Intersect(Screen)) {
					DrawList->AddPolyline(Points, 4, Colour, Thickness, ImDrawFlags_Closed);
					if (HasArrow(Index / 4)) {
						DrawDirectionArrow(*DrawList, Points, Colour, Thickness);
					}
				}
			}
		};
		auto NoArrow = [](int32) { return false; };
		DrawBoxes(Importer->GetPreviewSlabCorners(), [](int32) { return PreviewSlabColour; }, 2.f, NoArrow);
		DrawBoxes(Importer->GetPreviewCorners(), [](int32) { return PreviewWallColour; }, 1.5f, NoArrow);
		const TArray<FDxfObject>& Objects = Importer->GetPreviewObjects();
		DrawBoxes(Importer->GetPreviewObjectCorners(), [&Objects](int32 BoxIndex) {
			return Objects.IsValidIndex(BoxIndex) ? PreviewObjectColour(Objects[BoxIndex]) : PreviewBoxColour;
		}, 1.5f, [&Objects](int32 BoxIndex) { return Objects.IsValidIndex(BoxIndex) && ShowsWay(Objects[BoxIndex]); });
		const TArray<FDxfLabelPoint>& LabelPoints = Importer->GetPreviewLabelPoints();
		DrawBoxes(Importer->GetPreviewLabelPointCorners(), [&LabelPoints](int32 BoxIndex) {
			return LabelPoints.IsValidIndex(BoxIndex) ? PreviewLabelPointColour(LabelPoints[BoxIndex]) : PreviewWaypointColour;
		}, 2.f, NoArrow);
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
