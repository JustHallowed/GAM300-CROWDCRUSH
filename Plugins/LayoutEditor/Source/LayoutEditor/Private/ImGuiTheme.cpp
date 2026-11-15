#include "ImGuiTheme.h"

#include "Misc/Paths.h"
#include "ThirdParty/IconsFontAwesome6.h"

DEFINE_LOG_CATEGORY_STATIC(LogImGuiTheme, Log, All);

// Inside ImGuiTheme, not at file scope: unity builds compile this file together with others, whose names (e.g. a
// variable called Text) would clash with these
namespace ImGuiTheme {
namespace {
	ImVec4 Rgb(int32 R, int32 G, int32 B, float A = 1.f) {
		return ImVec4(R / 255.f, G / 255.f, B / 255.f, A);
	}

	// Color for differnt UI elements
	const ImVec4 Background = Rgb(53, 58, 92);
	const ImVec4 BackgroundDark = Rgb(44, 49, 80);
	const ImVec4 Border = Rgb(91, 102, 168);
	const ImVec4 Field = Rgb(62, 95, 199);
	const ImVec4 FieldHovered = Rgb(78, 112, 214);
	const ImVec4 FieldActive = Rgb(95, 128, 228);
	const ImVec4 Button = Rgb(59, 91, 219);
	const ImVec4 ButtonHovered = Rgb(79, 111, 235);
	const ImVec4 ButtonActive = Rgb(99, 131, 245);
	const ImVec4 Text = Rgb(240, 242, 250);
	const ImVec4 TextDisabled = Rgb(150, 158, 195);
	const ImVec4 AccentColor = Rgb(74, 144, 226);	// Main action buttons, e.g. Run Simulation
	const ImVec4 IconColor = Rgb(125, 186, 255);	// Icons on buttons and in lists

	// Font sizes in pixels. The plugin adds Roboto Regular at 16 as the default font.
	constexpr float TextSize = 16.f;
	constexpr float HeadingSize = 17.f;
	constexpr float IconSize = 14.f;	// A bit smaller than the text, so icons sit inside a line

	// Also how ApplyOnce tells that a context is already styled
	const char* const HeadingFontName = "CrowdCrush Heading";

	void ApplyColors(ImGuiStyle& Style) {
		ImVec4* Colors = Style.Colors;
		Colors[ImGuiCol_Text] = Text;
		Colors[ImGuiCol_TextDisabled] = TextDisabled;
		Colors[ImGuiCol_WindowBg] = Background;
		Colors[ImGuiCol_ChildBg] = ImVec4(0.f, 0.f, 0.f, 0.f);
		Colors[ImGuiCol_PopupBg] = BackgroundDark;
		Colors[ImGuiCol_Border] = Border;
		Colors[ImGuiCol_BorderShadow] = ImVec4(0.f, 0.f, 0.f, 0.f);
		Colors[ImGuiCol_FrameBg] = Field;
		Colors[ImGuiCol_FrameBgHovered] = FieldHovered;
		Colors[ImGuiCol_FrameBgActive] = FieldActive;
		Colors[ImGuiCol_TitleBg] = BackgroundDark;
		Colors[ImGuiCol_TitleBgActive] = BackgroundDark;
		Colors[ImGuiCol_TitleBgCollapsed] = BackgroundDark;
		Colors[ImGuiCol_MenuBarBg] = BackgroundDark;
		Colors[ImGuiCol_ScrollbarBg] = ImVec4(0.f, 0.f, 0.f, 0.f);
		Colors[ImGuiCol_ScrollbarGrab] = Border;
		Colors[ImGuiCol_ScrollbarGrabHovered] = FieldHovered;
		Colors[ImGuiCol_ScrollbarGrabActive] = FieldActive;
		Colors[ImGuiCol_CheckMark] = Text;
		Colors[ImGuiCol_SliderGrab] = Text;
		Colors[ImGuiCol_SliderGrabActive] = Rgb(255, 255, 255);
		Colors[ImGuiCol_Button] = Button;
		Colors[ImGuiCol_ButtonHovered] = ButtonHovered;
		Colors[ImGuiCol_ButtonActive] = ButtonActive;
		Colors[ImGuiCol_Header] = Rgb(62, 95, 199, 0.55f);
		Colors[ImGuiCol_HeaderHovered] = Rgb(78, 112, 214, 0.8f);
		Colors[ImGuiCol_HeaderActive] = FieldActive;
		Colors[ImGuiCol_Separator] = Border;
		Colors[ImGuiCol_SeparatorHovered] = FieldHovered;
		Colors[ImGuiCol_SeparatorActive] = FieldActive;
		Colors[ImGuiCol_ResizeGrip] = Rgb(91, 102, 168, 0.4f);
		Colors[ImGuiCol_ResizeGripHovered] = FieldHovered;
		Colors[ImGuiCol_ResizeGripActive] = FieldActive;
		Colors[ImGuiCol_InputTextCursor] = Text;
		Colors[ImGuiCol_Tab] = Background;
		Colors[ImGuiCol_TabHovered] = Rgb(82, 95, 160);
		Colors[ImGuiCol_TabSelected] = Rgb(76, 95, 168);
		Colors[ImGuiCol_TabSelectedOverline] = ImVec4(0.f, 0.f, 0.f, 0.f);
		// Tabs look the same whether or not their panel has focus
		Colors[ImGuiCol_TabDimmed] = Colors[ImGuiCol_Tab];
		Colors[ImGuiCol_TabDimmedSelected] = Colors[ImGuiCol_TabSelected];
		Colors[ImGuiCol_TabDimmedSelectedOverline] = Colors[ImGuiCol_TabSelectedOverline];
		Colors[ImGuiCol_DockingPreview] = Rgb(74, 144, 226, 0.6f);
		Colors[ImGuiCol_DockingEmptyBg] = Background;
		Colors[ImGuiCol_TableHeaderBg] = BackgroundDark;
		Colors[ImGuiCol_TableBorderStrong] = Border;
		Colors[ImGuiCol_TableBorderLight] = Rgb(91, 102, 168, 0.5f);
		Colors[ImGuiCol_TableRowBg] = ImVec4(0.f, 0.f, 0.f, 0.f);
		Colors[ImGuiCol_TableRowBgAlt] = Rgb(255, 255, 255, 0.04f);
		Colors[ImGuiCol_TextSelectedBg] = Rgb(74, 144, 226, 0.45f);
		Colors[ImGuiCol_NavCursor] = AccentColor;
		Colors[ImGuiCol_ModalWindowDimBg] = Rgb(20, 22, 40, 0.6f);
	}

	void ApplySizes(ImGuiStyle& Style) {
		Style.WindowPadding = ImVec2(14.f, 12.f);
		Style.FramePadding = ImVec2(8.f, 5.f);
		Style.ItemSpacing = ImVec2(10.f, 8.f);
		Style.ItemInnerSpacing = ImVec2(6.f, 4.f);
		Style.WindowRounding = 8.f;
		Style.ChildRounding = 8.f;
		Style.PopupRounding = 6.f;
		Style.FrameRounding = 4.f;
		Style.GrabRounding = 4.f;
		Style.TabRounding = 6.f;
		Style.ScrollbarRounding = 6.f;
		Style.WindowBorderSize = 1.f;
		Style.ChildBorderSize = 1.f;
		Style.FrameBorderSize = 0.f;
		Style.PopupBorderSize = 1.f;
		Style.TabBorderSize = 1.f;
		Style.TabBarBorderSize = 1.f;
		Style.WindowTitleAlign = ImVec2(0.f, 0.5f);

		// Docked panels like the mock-up: a gap between them, and an X on every tab (no window menu, no X at the bar's end)
		Style.DockingSeparatorSize = 8.f;
		Style.WindowMenuButtonPosition = ImGuiDir_None;
		Style.TabCloseButtonMinWidthSelected = -1.f;
		Style.TabCloseButtonMinWidthUnselected = -1.f;
		Style.DockingNodeHasCloseButton = false;
	}

	// Merges the icon font into Font. False if the file is missing. 
	bool MergeIcons(ImFontAtlas& Atlas, ImFont* Font, const char* IconFontPath) {
		ImFontConfig Config;
		Config.MergeMode = true;
		Config.DstFont = Font;
		Config.PixelSnapH = true;
		Config.GlyphMinAdvanceX = IconSize;	// Icons of one width, so a column of icon labels lines up
		Config.GlyphOffset = ImVec2(0.f, 1.f);	// Centred on the text's line
		return Atlas.AddFontFromFileTTF(IconFontPath, IconSize, &Config) != nullptr;
	}
}
}

namespace ImGuiTheme {
	const ImVec4 WarningColor(1.f, 0.8f, 0.2f, 1.f);
	const ImVec4 SuccessColor(0.5f, 1.f, 0.5f, 1.f);
	const ImVec4 FailureColor(1.f, 0.4f, 0.4f, 1.f);
	const ImVec4 StartPointColor = Rgb(64, 199, 84);
	const ImVec4 EndPointColor = Rgb(224, 43, 43);
	const ImVec4 QueuePointColor = ImVec4(0.95f, 0.65f, 0.15f, 1.f);
	const ImVec4 ListBackgroundColor = Rgb(64, 74, 143);
	const ImU32 HighlightColor = IM_COL32(255, 200, 50, 255);

	void ApplyOnce() {
		ImFontAtlas& Atlas = *ImGui::GetIO().Fonts;
		if (GetHeadingFont(Atlas)) {
			return;
		}

		ImGuiStyle& Style = ImGui::GetStyle();
		ApplyColors(Style);
		ApplySizes(Style);
		AddFonts(Atlas);
	}

	bool AddFonts(ImFontAtlas& Atlas) {
		//Add roboto regular as the default font. If it couldn't (file missing), use ImGui's own font, 
		if (Atlas.Fonts.Size == 0) {
			ImFontConfig DefaultConfig;
			DefaultConfig.SizePixels = TextSize;
			Atlas.AddFontDefaultVector(&DefaultConfig);
		}
		ImFont* const DefaultFont = Atlas.Fonts[0];

		// Engine fonts ship with every game (Engine/Content/Slate is always staged)
		ImFontConfig HeadingConfig;
		HeadingConfig.SizePixels = TextSize;
		FCStringAnsi::Strncpy(HeadingConfig.Name, HeadingFontName, UE_ARRAY_COUNT(HeadingConfig.Name));
		const FString BoldPath = FPaths::EngineContentDir() / TEXT("Slate/Fonts/Roboto-Bold.ttf");
		ImFont* HeadingFont = FPaths::FileExists(BoldPath) ? Atlas.AddFontFromFileTTF(TCHAR_TO_UTF8(*BoldPath), TextSize, &HeadingConfig) : nullptr;
		if (!HeadingFont) {
			HeadingFont = Atlas.AddFontDefaultVector(&HeadingConfig);
		}

		const FString IconFontPath = GetIconFontPath();
		if (!FPaths::FileExists(IconFontPath)) {
			UE_LOG(LogImGuiTheme, Warning, TEXT("Icon font %s is missing: icons show as boxes"), *IconFontPath);
			return false;
		}
		const auto IconFontPathUtf8 = StringCast<UTF8CHAR>(*IconFontPath);
		const char* const IconFontPathChars = reinterpret_cast<const char*>(IconFontPathUtf8.Get());
		return MergeIcons(Atlas, DefaultFont, IconFontPathChars) && MergeIcons(Atlas, HeadingFont, IconFontPathChars);
	}

	FString GetIconFontPath() {
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("UI/Fonts") / UTF8_TO_TCHAR(FONT_ICON_FILE_NAME_FAS));
	}

	ImFont* GetHeadingFont(const ImFontAtlas& Atlas) {
		for (ImFont* Font : Atlas.Fonts) {
			if (FCStringAnsi::Strcmp(Font->GetDebugName(), HeadingFontName) == 0) {
				return Font;
			}
		}
		return nullptr;
	}

	void Heading(const char* Label) {
		ImGui::PushFont(GetHeadingFont(*ImGui::GetIO().Fonts), HeadingSize);
		ImGui::TextUnformatted(Label);
		ImGui::PopFont();
	}

	void SeparatorHeading(const char* Label) {
		ImGui::PushFont(GetHeadingFont(*ImGui::GetIO().Fonts), 0.f);
		ImGui::SeparatorText(Label);
		ImGui::PopFont();
	}

	void LogoPlaceholder(float Size) {
		const ImVec2 Min = ImGui::GetCursorScreenPos();
		ImGui::Dummy(ImVec2(Size, Size));
		ImDrawList& DrawList = *ImGui::GetWindowDrawList();
		DrawList.AddRectFilled(Min, ImVec2(Min.x + Size, Min.y + Size), IM_COL32(217, 219, 224, 255), 8.f);
		ImGui::PushFont(GetHeadingFont(*ImGui::GetIO().Fonts), Size * 0.3f);
		const ImVec2 LabelSize = ImGui::CalcTextSize("LOGO");
		DrawList.AddText(ImVec2(Min.x + (Size - LabelSize.x) * 0.5f, Min.y + (Size - LabelSize.y) * 0.5f), IM_COL32(20, 20, 30, 255), "LOGO");
		ImGui::PopFont();
	}

	bool AccentButton(const char* Label, const ImVec2& Size) {
		ImGui::PushStyleColor(ImGuiCol_Button, AccentColor);
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Rgb(96, 163, 240));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, Rgb(60, 125, 205));
		const bool bPressed = ImGui::Button(Label, Size);
		ImGui::PopStyleColor(3);
		return bPressed;
	}

	bool TextButton(const char* Label) {
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.f, 0.f, 0.f, 0.f));
		const bool bPressed = ImGui::Button(Label);
		ImGui::PopStyleColor();
		return bPressed;
	}

	bool IconTile(const char* Glyph, bool bActive, float Size) {
		ImGui::PushStyleColor(ImGuiCol_Button, Field);
		ImGui::PushStyleColor(ImGuiCol_Text, IconColor);
		ImGui::PushStyleColor(ImGuiCol_Border, bActive ? IconColor : Border);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, bActive ? 2.5f : 1.f);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f);
		ImGui::PushFont(nullptr, Size * 0.5f);
		const bool bPressed = ImGui::Button(Glyph, ImVec2(Size, Size));
		ImGui::PopFont();
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor(3);
		return bPressed;
	}

	bool ImageTile(ImTextureRef Texture, bool bActive, float Size) {
		// The border is drawn inside the frame padding, so the picture stays clear of it
		const float Padding = bActive ? 3.f : 2.f;
		ImGui::PushStyleColor(ImGuiCol_Button, Field);
		ImGui::PushStyleColor(ImGuiCol_Border, bActive ? IconColor : Border);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, bActive ? 2.5f : 1.f);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f);
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Padding, Padding));
		const float ImageSize = FMath::Max(1.f, Size - Padding * 2.f);
		const bool bPressed = ImGui::ImageButton("##ImageTile", Texture, ImVec2(ImageSize, ImageSize));
		ImGui::PopStyleVar(3);
		ImGui::PopStyleColor(2);
		return bPressed;
	}

	bool SmallIconButton(const char* Glyph) {
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.f, 0.f, 0.f, 0.f));
		ImGui::PushStyleColor(ImGuiCol_Text, IconColor);
		const float Size = ImGui::GetFrameHeight();
		const bool bPressed = ImGui::Button(Glyph, ImVec2(Size, Size));
		ImGui::PopStyleColor(2);
		return bPressed;
	}

	bool PinButton(const char* Id, const char* Label, const ImVec4& PinColor, const ImVec2& Size, bool bActive) {
		const ImVec2 Min = ImGui::GetCursorScreenPos();
		const ImVec2 Max(Min.x + Size.x, Min.y + Size.y);
		const bool bPressed = ImGui::InvisibleButton(Id, Size);
		const ImVec4& Fill = ImGui::IsItemActive() ? FieldActive : (ImGui::IsItemHovered() ? FieldHovered : Field);

		ImDrawList& DrawList = *ImGui::GetWindowDrawList();
		DrawList.AddRectFilled(Min, Max, ImGui::GetColorU32(Fill), 4.f);
		DrawList.AddRect(Min, Max, ImGui::GetColorU32(bActive ? IconColor : Border), 4.f, bActive ? 2.5f : 1.f);

		// The pin a bit bigger than the text, then the label, both centred vertically
		const float PinFontSize = ImGui::GetFontSize() * 1.3f;
		ImFont* const Font = ImGui::GetFont();
		const ImVec2 PinSize = Font->CalcTextSizeA(PinFontSize, FLT_MAX, 0.f, ICON_FA_LOCATION_DOT);
		const ImVec2 PinPos(Min.x + 12.f, Min.y + (Size.y - PinSize.y) * 0.5f);
		DrawList.AddText(Font, PinFontSize, PinPos, ImGui::GetColorU32(PinColor), ICON_FA_LOCATION_DOT);
		const ImVec2 LabelSize = ImGui::CalcTextSize(Label);
		DrawList.AddText(ImVec2(PinPos.x + PinSize.x + 10.f, Min.y + (Size.y - LabelSize.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), Label);
		return bPressed;
	}

	bool InputFloatRow(const char* Id, const char* const (&Labels)[3], float (&Values)[3], bool bLabelsAbove, bool& bOutEditFinished) {
		bOutEditFinished = false;
		bool bChanged = false;
		if (!ImGui::BeginTable(Id, 3, ImGuiTableFlags_SizingStretchSame)) {
			return false;
		}

		if (bLabelsAbove) {
			ImGui::TableNextRow();
			for (const char* Label : Labels) {
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(Label);
			}
		}

		ImGui::TableNextRow();
		for (int32 Index = 0; Index < 3; ++Index) {
			ImGui::TableNextColumn();
			ImGui::PushID(Index);
			if (!bLabelsAbove) {
				ImGui::AlignTextToFramePadding();
				ImGui::TextUnformatted(Labels[Index]);
				ImGui::SameLine();
			}
			ImGui::SetNextItemWidth(-FLT_MIN);
			bChanged |= ImGui::InputFloat("##Value", &Values[Index], 0.f, 0.f, "%.2f");
			bOutEditFinished |= ImGui::IsItemDeactivatedAfterEdit();
			ImGui::PopID();
		}

		ImGui::EndTable();
		return bChanged;
	}
}
