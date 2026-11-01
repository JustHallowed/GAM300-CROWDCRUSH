#pragma once

#include "CoreMinimal.h"

#include <imgui.h>

//Setup use for the in game editor
namespace ImGuiTheme {
	extern const ImVec4 WarningColor;	// Warning text under a setting
	extern const ImVec4 SuccessColor;	// Result of a save or load that worked
	extern const ImVec4 FailureColor;	
	extern const ImVec4 StartPointColor;	// Spawner startpoint
	extern const ImVec4 EndPointColor;		// Waypoint end point
	extern const ImVec4 ListBackgroundColor;	// Box around the crowd point list
	extern const ImU32 HighlightColor;		// Names drawn over selected objects

	// Styles the current ImGui context: colours, sizes and fonts. Does nothing if it is already styled.s
	void ApplyOnce();

	//Add fonts
	bool AddFonts(ImFontAtlas& Atlas);

	// Full path of the icon font. A plain .ttf, not an asset: DefaultGame.ini stages its folder as loose files. 
	FString GetIconFontPath();

	// The bold font for headings, or null if this context isn't styled
	ImFont* GetHeadingFont(const ImFontAtlas& Atlas);

	// A section heading in the bold font, a bit bigger than the text, e.g. "Blocks & Environment". 
	void Heading(const char* Label);

	// A smaller heading inside a section (bold at the text's size) with a line after it, e.g. "Spawner" under "Edit Selected Point".
	void SeparatorHeading(const char* Label);

	// Placeholder for the logo in the top bar: a light rounded square with LOGO in it, Size pixels across.
	void LogoPlaceholder(float Size);

	// A button in the accent colour.
	bool AccentButton(const char* Label, const ImVec2& Size = ImVec2(0.f, 0.f));

	// A button without a background until hovered, such as used in the top bar
	bool TextButton(const char* Label);

	// Square tile with a big icon (one Font Awesome glyph), outlined brighter while bActive. 
	bool IconTile(const char* Glyph, bool bActive, float Size);

	// IconTile with a picture filling it instead of the icon. Its ImGui ID is "##ImageTile".
	bool ImageTile(ImTextureRef Texture, bool bActive, float Size);

	// Small icon-only button with a background only while hovered, e.g. the pencil and bin in a list. 
	bool SmallIconButton(const char* Glyph);

	// Wide button with a map pin in PinColor before the label (Add Start Point / Add End Point). 
	bool PinButton(const char* Id, const char* Label, const ImVec4& PinColor, const ImVec2& Size, bool bActive);

	//Three boxes in a row X,Y,Z, or width / length / height
	bool InputFloatRow(const char* Id, const char* const (&Labels)[3], float (&Values)[3], bool bLabelsAbove, bool& bOutEditFinished);
}
