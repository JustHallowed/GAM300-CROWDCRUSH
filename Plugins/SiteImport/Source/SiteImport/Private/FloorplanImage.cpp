#include "FloorplanImage.h"

#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

namespace {
	/** Lengths divided by the pixel or cell size land on whole numbers give or take rounding error (0.3 / 0.05 = 5.999...) */
	constexpr double RoundingSlack = 1e-6;

	/** Metres / Unit as a count, rounded up (Ceil) or down, clamped so a typo in the UI can't overflow */
	int32 CountUp(double Metres, double Unit) {
		return int32(FMath::Clamp(FMath::CeilToDouble(Metres / Unit - RoundingSlack), 0.0, 1e6));
	}
	int32 CountDown(double Metres, double Unit) {
		return int32(FMath::Clamp(FMath::FloorToDouble(Metres / Unit + RoundingSlack), 0.0, 1e6));
	}
}

namespace SiteImport {
	double ClampMetresPerPixel(double MetresPerPixel) {
		return FMath::Clamp(MetresPerPixel, 1e-4, 100.0);
	}

	FVector2D GetPlanSizeMetres(const FGrayImage& Image, double MetresPerPixel) {
		const double Scale = ClampMetresPerPixel(MetresPerPixel);
		return FVector2D(Image.Height * Scale, Image.Width * Scale);
	}

	bool IsFloorplanImageFile(const FString& Path) {
		const FString Extension = FPaths::GetExtension(Path).ToLower();
		return Extension == TEXT("png") || Extension == TEXT("jpg") || Extension == TEXT("jpeg") || Extension == TEXT("bmp");
	}

	bool CheckFloorplanFile(const FString& Path, FString& OutError) {
		if (IsFloorplanImageFile(Path)) {
			return true;
		}
		const FString Extension = FPaths::GetExtension(Path).ToLower();
		if (Extension == TEXT("pdf")) {
			OutError = TEXT("PDFs can't be read directly: export the page as a PNG (e.g. from a PDF viewer) and open that");
		} else if (Extension == TEXT("dwg") || Extension == TEXT("dxf")) {
			OutError = TEXT("CAD drawings can't be read yet: export the plan as a PNG and open that");
		} else {
			OutError = FString::Printf(TEXT("%s isn't a floorplan picture: open a PNG, JPG or BMP"), *FPaths::GetCleanFilename(Path));
		}
		return false;
	}

	bool LoadGrayImage(const FString& Path, FGrayImage& OutImage, FString& OutError) {
		OutImage = FGrayImage();
		if (!CheckFloorplanFile(Path, OutError)) {
			return false;
		}
		TArray64<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *Path)) {
			OutError = FString::Printf(TEXT("Couldn't read %s"), *FPaths::GetCleanFilename(Path));
			return false;
		}
		return DecodeGrayImage(Bytes, OutImage, OutError);
	}

	bool DecodeGrayImage(const TArray64<uint8>& FileBytes, FGrayImage& OutImage, FString& OutError) {
		OutImage = FGrayImage();
		if (FileBytes.IsEmpty()) {
			OutError = TEXT("The file is empty");
			return false;
		}

		// The header first: a huge scan would take gigabytes to decode before it could be refused
		IImageWrapperModule& ImageWrapperModule = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
		const EImageFormat Format = ImageWrapperModule.DetectImageFormat(FileBytes.GetData(), FileBytes.Num());
		const TSharedPtr<IImageWrapper> Wrapper = Format != EImageFormat::Invalid ? ImageWrapperModule.CreateImageWrapper(Format) : nullptr;
		if (!Wrapper || !Wrapper->SetCompressed(FileBytes.GetData(), FileBytes.Num()) || Wrapper->GetWidth() <= 0 || Wrapper->GetHeight() <= 0) {
			OutError = TEXT("Not an image that can be read (PNG, JPG or BMP)");
			return false;
		}
		const int64 NumPixels = Wrapper->GetWidth() * Wrapper->GetHeight();
		if (NumPixels > MaxImagePixels) {
			OutError = FString::Printf(TEXT("The image is too large (%lld x %lld); at most %lld megapixels"),
				Wrapper->GetWidth(), Wrapper->GetHeight(), MaxImagePixels / 1'000'000);
			return false;
		}

		// Decoded by the module (IImageWrapper::GetRawImage isn't exported); the header is parsed again, which is cheap
		FImage Image;
		if (!ImageWrapperModule.DecompressImage(FileBytes.GetData(), FileBytes.Num(), Image) || int64(Image.SizeX) * Image.SizeY != NumPixels) {
			OutError = TEXT("The image couldn't be decoded");
			return false;
		}

		// 8-bit colour whatever the file had (grey, 16-bit, float), then luminance over white paper
		Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		const TArrayView64<FColor> Colors = Image.AsBGRA8();
		OutImage.Width = Image.SizeX;
		OutImage.Height = Image.SizeY;
		OutImage.Pixels.SetNumUninitialized(NumPixels);
		for (int64 Index = 0; Index < NumPixels; ++Index) {
			const FColor Color = Colors[Index];
			const int32 Luma = (299 * Color.R + 587 * Color.G + 114 * Color.B + 500) / 1000;
			OutImage.Pixels[Index] = uint8((Luma * Color.A + 255 * (255 - Color.A) + 127) / 255);
		}
		return true;
	}

	uint8 FindThreshold(const FGrayImage& Image) {
		int64 Histogram[256] = {};
		for (const uint8 Pixel : Image.Pixels) {
			++Histogram[Pixel];
		}
		const int64 Total = Image.Pixels.Num();
		double SumAll = 0.0;
		for (int32 Level = 0; Level < 256; ++Level) {
			SumAll += double(Level) * Histogram[Level];
		}

		// Between-class variance for every split "Level and darker | lighter". A black-and-white drawing has the same
		// variance for every level between its two colours: take the middle of that run, so anti-aliased edges split evenly
		double BestVariance = -1.0;
		int32 FirstBest = 0;
		int32 LastBest = 0;
		int64 DarkCount = 0;
		double DarkSum = 0.0;
		for (int32 Level = 0; Level < 256; ++Level) {
			DarkCount += Histogram[Level];
			DarkSum += double(Level) * Histogram[Level];
			const int64 LightCount = Total - DarkCount;
			if (DarkCount == 0) {
				continue;
			}
			if (LightCount == 0) {
				break;
			}
			const double DarkMean = DarkSum / DarkCount;
			const double LightMean = (SumAll - DarkSum) / LightCount;
			const double Variance = double(DarkCount) * double(LightCount) * FMath::Square(DarkMean - LightMean);
			if (Variance > BestVariance * (1.0 + 1e-9)) {
				BestVariance = Variance;
				FirstBest = LastBest = Level;
			} else if (Variance >= BestVariance * (1.0 - 1e-9)) {
				LastBest = Level;
			}
		}
		return uint8((FirstBest + LastBest) / 2);
	}

	FOccupancyGrid ThresholdImage(const FGrayImage& Image, uint8 Threshold, bool bInvert) {
		FOccupancyGrid Grid(Image.Width, Image.Height);
		TArray<uint8>& Cells = Grid.GetCells();
		for (int32 Index = 0; Index < Cells.Num(); ++Index) {
			const bool bDark = Image.Pixels[Index] <= Threshold;
			Cells[Index] = (bDark != bInvert) ? 1 : 0;
		}
		return Grid;
	}

	FFloorplanResult BuildWallsFromImage(const FGrayImage& Image, const FFloorplanSettings& Settings, int32 MaxWalls) {
		FFloorplanResult Result;
		if (Image.IsEmpty()) {
			return Result;
		}
		// Settings come straight from the UI: keep them in ranges the steps below can't overflow on
		const double MetresPerPixel = ClampMetresPerPixel(Settings.MetresPerPixel);
		const double WallHeight = FMath::Clamp(Settings.WallHeight, 0.05, 100.0);
		Result.PlanSizeMetres = GetPlanSizeMetres(Image, MetresPerPixel);

		Result.Threshold = Settings.Threshold < 0 ? FindThreshold(Image) : FMath::Clamp(Settings.Threshold, 0, 255);
		FOccupancyGrid Pixels = ThresholdImage(Image, uint8(Result.Threshold), Settings.bInvert);

		// Text and symbols go at full resolution, before coarsening merges them with nearby walls
		Result.MarksRemoved = RemoveSmallMarks(Pixels, CountUp(Settings.MinMarkSize, MetresPerPixel));

		// A cell is a whole number of pixels, at least CellSize
		const int32 Factor = FMath::Max(1, CountUp(Settings.CellSize, MetresPerPixel));
		FOccupancyGrid Grid = Downsample(Pixels, Factor);
		Result.CellSize = Factor * MetresPerPixel;

		// Closing fills gaps up to 2 * Radius cells wide
		const int32 GapRadius = CountDown(Settings.MaxGapWidth, 2.0 * Result.CellSize);
		CloseGaps(Grid, GapRadius);
		Result.GapWidthFilled = 2 * GapRadius * Result.CellSize;

		// Image rows run down the picture (towards -X), columns to its right (+Y); centred on the image, not the grid,
		// whose last block may stick out
		const TArray<FGridRect> Rects = ExtractRects(Grid, MaxWalls);
		Result.bTooManyWalls = Rects.Num() > MaxWalls;
		Result.Walls.Reserve(Rects.Num());
		for (const FGridRect& Rect : Rects) {
			const double Row = (Rect.Y + Rect.Height * 0.5) * Result.CellSize;
			const double Column = (Rect.X + Rect.Width * 0.5) * Result.CellSize;
			FWallBox& Wall = Result.Walls.AddDefaulted_GetRef();
			Wall.BottomCentre = FVector(Result.PlanSizeMetres.X * 0.5 - Row, Column - Result.PlanSizeMetres.Y * 0.5, 0.0);
			Wall.Size = FVector(Rect.Height * Result.CellSize, Rect.Width * Result.CellSize, WallHeight);
		}
		return Result;
	}
}
