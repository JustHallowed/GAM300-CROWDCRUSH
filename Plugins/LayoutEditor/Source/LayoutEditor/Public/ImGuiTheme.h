#pragma once

#include "CoreMinimal.h"

#include <imgui.h>

//Setup use for the in game editor
namespace ImGuiTheme {
	extern LAYOUTEDITOR_API const ImVec4 WarningColor;	// Warning text under a setting
	extern LAYOUTEDITOR_API const ImVec4 SuccessColor;	// Result of a save or load that worked
	extern LAYOUTEDITOR_API const ImVec4 FailureColor;	
	extern LAYOUTEDITOR_API const ImVec4 StartPointColor;	// Spawner startpoint
	extern LAYOUTEDITOR_API const ImVec4 EndPointColor;		// Waypoint end point
	extern LAYOUTEDITOR_API const ImVec4 ListBackgroundColor;	// Box around the crowd point list
	extern LAYOUTEDITOR_API const ImU32 HighlightColor;		// Names drawn over selected objects
	extern LAYOUTEDITOR_API const ImVec4 QueuePointColor;	// Queue waypoint

	// Styles the current ImGui context: colours, sizes and fonts. Does nothing if it is already styled.s
	LAYOUTEDITOR_API void ApplyOnce();

	//Add fonts
	LAYOUTEDITOR_API bool AddFonts(ImFontAtlas& Atlas);

	// Full path of the icon font. A plain .ttf, not an asset: DefaultGame.ini stages its folder as loose files. 
	LAYOUTEDITOR_API FString GetIconFontPath();

	// The bold font for headings, or null if this context isn't styled
	LAYOUTEDITOR_API ImFont* GetHeadingFont(const ImFontAtlas& Atlas);

	// A section heading in the bold font, a bit bigger than the text, e.g. "Blocks & Environment". 
	LAYOUTEDITOR_API void Heading(const char* Label);

	// A smaller heading inside a section (bold at the text's size) with a line after it, e.g. "Spawner" under "Edit Selected Point".
	LAYOUTEDITOR_API void SeparatorHeading(const char* Label);

	// Placeholder for the logo in the top bar: a light rounded square with LOGO in it, Size pixels across.
	LAYOUTEDITOR_API void LogoPlaceholder(float Size);

	// A button in the accent colour.
	LAYOUTEDITOR_API bool AccentButton(const char* Label, const ImVec2& Size = ImVec2(0.f, 0.f));

	// A button without a background until hovered, such as used in the top bar
	LAYOUTEDITOR_API bool TextButton(const char* Label);

	// Square tile with a big icon (one Font Awesome glyph), outlined brighter while bActive. 
	LAYOUTEDITOR_API bool IconTile(const char* Glyph, bool bActive, float Size);

	// IconTile with a picture filling it instead of the icon. Its ImGui ID is "##ImageTile".
	LAYOUTEDITOR_API bool ImageTile(ImTextureRef Texture, bool bActive, float Size);

	// Small icon-only button with a background only while hovered, e.g. the pencil and bin in a list. 
	LAYOUTEDITOR_API bool SmallIconButton(const char* Glyph);

	// Wide button with a map pin in PinColor before the label (Add Start Point / Add End Point). 
	LAYOUTEDITOR_API bool PinButton(const char* Id, const char* Label, const ImVec4& PinColor, const ImVec2& Size, bool bActive);

	//Three boxes in a row X,Y,Z, or width / length / height
	LAYOUTEDITOR_API bool InputFloatRow(const char* Id, const char* const (&Labels)[3], float (&Values)[3], bool bLabelsAbove, bool& bOutEditFinished);
}
