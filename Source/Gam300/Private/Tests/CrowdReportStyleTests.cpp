// Tests of the report's shared presentation (CrowdReportStyle) and pictures (CrowdReportPictures): colours, words,
// times, titles, the methodology paragraph, the bottleneck picture and PNG encoding. No world.

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdReportPictures.h"
#include "CrowdReportStyle.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportStyleWords, "CrowdCrush.Report.Style.ColoursWordsTitles", CC_TEST_FLAGS)
bool FCrowdCrushReportStyleWords::RunTest(const FString& Parameters) {
	// The heatmap's Fruin colours, opaque
	TestTrue(TEXT("A green"), CrowdReportStyle::GetLOSColor('A') == FColor(0, 170, 60, 255));
	TestTrue(TEXT("E red"), CrowdReportStyle::GetLOSColor('E') == FColor(230, 30, 20, 255));
	TestTrue(TEXT("F purple"), CrowdReportStyle::GetLOSColor('F') == FColor(150, 0, 120, 255));
	for (const TCHAR Level : { TCHAR('A'), TCHAR('B'), TCHAR('C'), TCHAR('D'), TCHAR('E'), TCHAR('F') }) {
		TestTrue(*FString::Printf(TEXT("%c is the heatmap's"), Level), CrowdReportStyle::GetLOSColor(Level) == FruinLOS::GetColor(Level));
		TestTrue(*FString::Printf(TEXT("%c has a description"), Level), FCString::Strlen(CrowdReportStyle::GetLOSDescription(Level)) > 0);
	}
	TestTrue(TEXT("Anything else grey"), CrowdReportStyle::GetLOSColor('X') == FColor(128, 128, 128, 255));

	TestEqual(TEXT("A Excellent"), FString(CrowdReportStyle::GetLOSRating('A')), FString(TEXT("Excellent")));
	TestEqual(TEXT("E Very poor"), FString(CrowdReportStyle::GetLOSRating('E')), FString(TEXT("Very poor")));
	TestEqual(TEXT("F Failing"), FString(CrowdReportStyle::GetLOSRating('F')), FString(TEXT("Failing")));
	TestEqual(TEXT("Not a level: empty"), FString(CrowdReportStyle::GetLOSRating('Z')), FString());

	TestEqual(TEXT("Section 1"), FString(CrowdReportStyle::GetSectionTitle(1)), FString(TEXT("Executive summary")));
	TestEqual(TEXT("Section 5"), FString(CrowdReportStyle::GetSectionTitle(5)), FString(TEXT("Pedestrian density comparison")));
	TestEqual(TEXT("Section 19"), FString(CrowdReportStyle::GetSectionTitle(19)), FString(TEXT("Throughput gates")));
	TestEqual(TEXT("No section 0"), FString(CrowdReportStyle::GetSectionTitle(0)), FString());
	TestEqual(TEXT("No section 20"), FString(CrowdReportStyle::GetSectionTitle(20)), FString());
	TestEqual(TEXT("Gallery"), FString(CrowdReportStyle::GetGalleryTitle()), FString(TEXT("Problem areas")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportStyleTime, "CrowdCrush.Report.Style.FormatTime", CC_TEST_FLAGS)
bool FCrowdCrushReportStyleTime::RunTest(const FString& Parameters) {
	// Rounded down to the second, like the replay timeline's readout
	TestEqual(TEXT("0"), CrowdReportStyle::FormatTime(0.0), FString(TEXT("0:00")));
	TestEqual(TEXT("Rounded down"), CrowdReportStyle::FormatTime(59.99), FString(TEXT("0:59")));
	TestEqual(TEXT("Minutes"), CrowdReportStyle::FormatTime(70.0), FString(TEXT("1:10")));
	TestEqual(TEXT("Many minutes"), CrowdReportStyle::FormatTime(754.5), FString(TEXT("12:34")));
	TestEqual(TEXT("From an hour"), CrowdReportStyle::FormatTime(3725.0), FString(TEXT("1:02:05")));
	TestEqual(TEXT("Negative as 0"), CrowdReportStyle::FormatTime(-5.0), FString(TEXT("0:00")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportStyleMethodology, "CrowdCrush.Report.Style.MethodologyText", CC_TEST_FLAGS)
bool FCrowdCrushReportStyleMethodology::RunTest(const FString& Parameters) {
	FCrowdReport Report;
	Report.StartTime = 0.0;
	Report.EndTime = 60.0;
	Report.SampleCount = 121;
	Report.SampleRate = 2.f;
	Report.Params.CongestionLevel = ECongestionLevel::F;
	FCrowdReportDensityGrid Grid;
	Grid.CellSize = 50.f;
	Report.Grids.Add(Grid);
	const FString Text = CrowdReportStyle::GetMethodologyText(Report);
	TestTrue(TEXT("The report's own rate, not an assumed one"), Text.Contains(TEXT("about 2 times a second")));
	TestTrue(TEXT("Samples and time"), Text.Contains(TEXT("121 moments over 1:00")));
	TestTrue(TEXT("Cell size"), Text.Contains(TEXT("cells of 0.5 m")));
	TestTrue(TEXT("Congestion level"), Text.Contains(TEXT("LOS F or worse")));
	TestTrue(TEXT("Graded by kind of area"), Text.Contains(TEXT("kind of area")));

	Report.SampleRate = 0.5f;
	TestTrue(TEXT("Slow rates as an interval"), CrowdReportStyle::GetMethodologyText(Report).Contains(TEXT("about every 2.0 s")));
	Report.Grids.Reset();
	TestTrue(TEXT("No heatmap said so"), CrowdReportStyle::GetMethodologyText(Report).Contains(TEXT("no density heatmap")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportPictures, "CrowdCrush.Report.Pictures.GridAndPng", CC_TEST_FLAGS)
bool FCrowdCrushReportPictures::RunTest(const FString& Parameters) {
	// 3 cells along X, 2 along Y: one at A on the +X end, left column; one at F on the -X end, right column; 1 p/m² on a
	// stairway in the middle of the left column (C there; D on a walkway)
	FCrowdReportDensityGrid Grid;
	Grid.GridX = 3;
	Grid.GridY = 2;
	Grid.MaxDensity.Init(0.f, 6);
	Grid.AreaTypes.Init(EFruinAreaType::Walkway, 6);
	Grid.MaxDensity[0 * 3 + 2] = 0.1f;
	Grid.MaxDensity[1 * 3 + 0] = 5.f;
	Grid.MaxDensity[0 * 3 + 1] = 1.f;
	Grid.AreaTypes[0 * 3 + 1] = EFruinAreaType::Stairway;
	const FColor Empty(1, 2, 3, 0);

	TestTrue(TEXT("Size: a column per Y cell, a row per X cell"), CrowdReportPictures::GetGridPictureSize(Grid) == FIntPoint(2, 3));
	TArray<FColor> Pixels;
	FIntPoint Size;
	CrowdReportPictures::MakeGridPixels(Grid, Empty, Pixels, Size);
	if (!TestEqual(TEXT("One pixel per cell"), Pixels.Num(), 6)) return false;
	TestTrue(TEXT("Top left: +X end, Y 0, LOS A"), Pixels[0] == CrowdReportStyle::GetLOSColor('A'));
	TestTrue(TEXT("Bottom right: -X end, Y 1, LOS F"), Pixels[2 * 2 + 1] == CrowdReportStyle::GetLOSColor('F'));
	TestTrue(TEXT("Middle left: by the stairway table, LOS C"), Pixels[1 * 2 + 0] == CrowdReportStyle::GetLOSColor('C'));
	TestTrue(TEXT("Nobody: empty"), Pixels[1] == Empty);

	// A bad grid: nothing
	FCrowdReportDensityGrid Bad = Grid;
	Bad.MaxDensity.SetNum(5);
	TArray<FColor> None;
	FIntPoint NoSize;
	CrowdReportPictures::MakeGridPixels(Bad, Empty, None, NoSize);
	TestTrue(TEXT("Mismatched grid: no pixels"), None.IsEmpty() && NoSize == FIntPoint::ZeroValue);
	Bad = Grid;
	Bad.AreaTypes.SetNum(5);
	CrowdReportPictures::MakeGridPixels(Bad, Empty, None, NoSize);
	TestTrue(TEXT("Area types missing: no pixels"), None.IsEmpty() && NoSize == FIntPoint::ZeroValue);

	// PNG: the signature, and nothing for a wrong size
	const TArray<uint8> Png = CrowdReportPictures::EncodePng(Pixels, Size, 4);
	TestTrue(TEXT("A PNG"), Png.Num() > 8 && Png[0] == 0x89 && Png[1] == 'P' && Png[2] == 'N' && Png[3] == 'G');
	TestTrue(TEXT("Wrong size: empty"), CrowdReportPictures::EncodePng(Pixels, FIntPoint(4, 4)).IsEmpty());
	return true;
}

#endif
