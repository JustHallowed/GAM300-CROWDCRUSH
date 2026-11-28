#include "FloorplanImage.h"

#include "DxfSource.h"
#include "HAL/FileManager.h"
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

	/**
	 * The walls seen on a grid of CellPixels-pixel cells turned by AngleDegrees (a yaw) about the plan's centre: the turned
	 * counterpart of Downsample. A cell is solid if more than half of the sample points spread over it land on solid
	 * pixels. Not "any", as Downsample does: a wall drawn at an angle has a one-pixel staircase along its edges, which "any"
	 * would turn into bumps a cell high that split every long wall; "more than half" leaves small dents instead, which
	 * CloseGaps fills. The result is just big enough for the whole turned plan and centred on the same point. Works in
	 * pixels on world axes: pixel (x, y)'s centre is at X = H/2 - (y + 0.5), Y = (x + 0.5) - W/2; the same for the cells.
	 */
	FOccupancyGrid TurnGrid(const FOccupancyGrid& Pixels, double AngleDegrees, int32 CellPixels) {
		double Sin, Cos;
		FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(AngleDegrees));
		const double HalfX = Pixels.GetHeight() * 0.5;
		const double HalfY = Pixels.GetWidth() * 0.5;
		const double Cell = CellPixels;
		const int32 TurnedHeight = FMath::CeilToInt(2.0 * (HalfX * FMath::Abs(Cos) + HalfY * FMath::Abs(Sin)) / Cell - RoundingSlack);
		const int32 TurnedWidth = FMath::CeilToInt(2.0 * (HalfX * FMath::Abs(Sin) + HalfY * FMath::Abs(Cos)) / Cell - RoundingSlack);
		// At least 2 x 2 samples, so a one-pixel cell still weighs its neighbours
		const int32 Samples = FMath::Max(2, CellPixels);

		FOccupancyGrid Turned(TurnedWidth, TurnedHeight);
		for (int32 Row = 0; Row < TurnedHeight; ++Row) {
			for (int32 Column = 0; Column < TurnedWidth; ++Column) {
				int32 SolidSamples = 0;
				for (int32 SampleRow = 0; SampleRow < Samples; ++SampleRow) {
					const double TurnedX = TurnedHeight * Cell * 0.5 - (Row + (SampleRow + 0.5) / Samples) * Cell;
					for (int32 SampleColumn = 0; SampleColumn < Samples; ++SampleColumn) {
						const double TurnedY = (Column + (SampleColumn + 0.5) / Samples) * Cell - TurnedWidth * Cell * 0.5;
						// Turn back by the angle into the picture's axes, then to the pixel under that point
						const double X = TurnedX * Cos - TurnedY * Sin;
						const double Y = TurnedX * Sin + TurnedY * Cos;
						SolidSamples += Pixels.IsSolid(FMath::FloorToInt(Y + HalfY), FMath::FloorToInt(HalfX - X)) ? 1 : 0;
					}
				}
				if (2 * SolidSamples > Samples * Samples) {
					Turned.SetSolid(Column, Row, true);
				}
			}
		}
		return Turned;
	}
}

void FFloorplanSettings::Sanitize() {
	MetresPerPixel = SiteImport::ClampMetresPerPixel(MetresPerPixel);
	Threshold = FMath::Clamp(Threshold, -1, 255);
	MinMarkSize = FMath::Clamp(MinMarkSize, 0.0, 100.0);
	MaxGapWidth = FMath::Clamp(MaxGapWidth, 0.0, 100.0);
	CellSize = FMath::Clamp(CellSize, 0.0, 100.0);
	WallAngle = FMath::Clamp(WallAngle, -45.0, 45.0);
	WallHeight = FMath::Clamp(WallHeight, 0.05, 100.0);
	MinLineThickness = FMath::Clamp(MinLineThickness, 0.0, 10.0);
	// Fractions of the picture: clipped to it; an empty, inverted or unreadable one is no keep area (the whole picture)
	if (SiteImport::IsUsableArea(KeepArea)) {
		KeepArea = KeepArea.Overlap(FBox2D(FVector2D(0.0, 0.0), FVector2D(1.0, 1.0)));
	}
	if (!SiteImport::IsUsableArea(KeepArea)) {
		KeepArea = FBox2D(ForceInit);
	}
	SiteImport::SanitizeImportAreas(Areas, ImportArea, KeepArea, FBox2D(FVector2D(0.0, 0.0), FVector2D(1.0, 1.0)));
}

FVector2D FWallBox::GetDirection() const {
	double Sin, Cos;
	FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(Yaw));
	return FVector2D(Cos, Sin);
}

TArray<FVector2D> FWallBox::GetFootprintCorners() const {
	const FVector2D Direction = GetDirection();
	const FVector2D Along = Direction * (Size.X * 0.5);
	const FVector2D Across = FVector2D(-Direction.Y, Direction.X) * (Size.Y * 0.5);
	const FVector2D Centre(BottomCentre.X, BottomCentre.Y);
	return { Centre - Along - Across, Centre + Along - Across, Centre + Along + Across, Centre - Along + Across };
}

bool FWallBox::IsOnFootprint(const FVector2D& Point, double Margin) const {
	const FVector2D U = GetDirection();
	const FVector2D Offset = Point - FVector2D(BottomCentre.X, BottomCentre.Y);
	return FMath::Abs(FVector2D::DotProduct(Offset, U)) <= Size.X * 0.5 + Margin
		&& FMath::Abs(FVector2D::DotProduct(Offset, FVector2D(-U.Y, U.X))) <= Size.Y * 0.5 + Margin;
}

double FWallBox::GetDistanceToFootprint(const FVector2D& Point) const {
	const FVector2D U = GetDirection();
	const FVector2D Offset = Point - FVector2D(BottomCentre.X, BottomCentre.Y);
	const double OutAlong = FMath::Max(FMath::Abs(FVector2D::DotProduct(Offset, U)) - Size.X * 0.5, 0.0);
	const double OutAcross = FMath::Max(FMath::Abs(FVector2D::DotProduct(Offset, FVector2D(-U.Y, U.X))) - Size.Y * 0.5, 0.0);
	return FVector2D(OutAlong, OutAcross).Size();
}

namespace SiteImport {
	bool IsUsableArea(const FBox2D& Box) {
		return Box.bIsValid && FMath::IsFinite(Box.Min.X) && FMath::IsFinite(Box.Min.Y) && FMath::IsFinite(Box.Max.X) && FMath::IsFinite(Box.Max.Y)
			&& Box.Max.X > Box.Min.X && Box.Max.Y > Box.Min.Y;
	}

	FGridRect GetKeepAreaPixels(const FGrayImage& Image, const FBox2D& KeepArea) {
		if (!KeepArea.bIsValid) {
			return FGridRect{ 0, 0, Image.Width, Image.Height };
		}
		const int32 X0 = FMath::Clamp(FMath::FloorToInt(KeepArea.Min.X * Image.Width), 0, Image.Width);
		const int32 Y0 = FMath::Clamp(FMath::FloorToInt(KeepArea.Min.Y * Image.Height), 0, Image.Height);
		const int32 X1 = FMath::Clamp(FMath::CeilToInt(KeepArea.Max.X * Image.Width), X0, Image.Width);
		const int32 Y1 = FMath::Clamp(FMath::CeilToInt(KeepArea.Max.Y * Image.Height), Y0, Image.Height);
		return FGridRect{ X0, Y0, X1 - X0, Y1 - Y0 };
	}

	FGrayImage CropGrayImage(const FGrayImage& Image, const FBox2D& Fractions) {
		FGrayImage Out;
		if (Image.IsEmpty() || !Fractions.bIsValid) {
			return Out;
		}
		const FGridRect Rect = GetKeepAreaPixels(Image, Fractions);
		if (Rect.Width <= 0 || Rect.Height <= 0) {
			return Out;
		}
		Out.Width = Rect.Width;
		Out.Height = Rect.Height;
		Out.Pixels.SetNumUninitialized(Out.Width * Out.Height);
		for (int32 Y = 0; Y < Out.Height; ++Y) {
			FMemory::Memcpy(&Out.Pixels[Y * Out.Width], &Image.Pixels[(Rect.Y + Y) * Image.Width + Rect.X], Out.Width);
		}
		return Out;
	}

	FWallBox MakeSlabUnderWalls(TConstArrayView<FWallBox> Walls) {
		if (Walls.IsEmpty()) {
			return FWallBox();
		}
		// In the frame of the longest wall (a plan turned on the drawing gives a turned slab, not a box round it)
		const FWallBox* LongestWall = &Walls[0];
		for (const FWallBox& Wall : Walls) {
			if (Wall.Size.X > LongestWall->Size.X) {
				LongestWall = &Wall;
			}
		}
		const double Yaw = FMath::DegreesToRadians(LongestWall->Yaw);
		const FVector2D U(FMath::Cos(Yaw), FMath::Sin(Yaw));	// world axes
		const FVector2D V(-U.Y, U.X);
		FVector2D Min(TNumericLimits<double>::Max()), Max(TNumericLimits<double>::Lowest());
		for (const FWallBox& Wall : Walls) {
			const double WallYaw = FMath::DegreesToRadians(Wall.Yaw);
			const FVector2D Along = FVector2D(FMath::Cos(WallYaw), FMath::Sin(WallYaw)) * (Wall.Size.X * 0.5);
			const FVector2D Across = FVector2D(-FMath::Sin(WallYaw), FMath::Cos(WallYaw)) * (Wall.Size.Y * 0.5);
			const FVector2D Centre(Wall.BottomCentre.X, Wall.BottomCentre.Y);
			for (const FVector2D& Corner : { Centre - Along - Across, Centre + Along - Across, Centre + Along + Across, Centre - Along + Across }) {
				const FVector2D LocalCorner(FVector2D::DotProduct(Corner, U), FVector2D::DotProduct(Corner, V));
				Min = FVector2D::Min(Min, LocalCorner);
				Max = FVector2D::Max(Max, LocalCorner);
			}
		}
		const FVector2D Middle = U * ((Min.X + Max.X) * 0.5) + V * ((Min.Y + Max.Y) * 0.5);
		FWallBox Slab;
		Slab.BottomCentre = FVector(Middle.X, Middle.Y, 0.0);
		Slab.Size = FVector(Max.X - Min.X, Max.Y - Min.Y, SlabThicknessMetres);
		Slab.Yaw = LongestWall->Yaw;
		return Slab;
	}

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
		if (IsFloorplanImageFile(Path) || IsDxfFile(Path)) {
			return true;
		}
		const FString Extension = FPaths::GetExtension(Path).ToLower();
		if (Extension == TEXT("pdf")) {
			OutError = TEXT("PDFs can't be read directly: export the page as a PNG (e.g. from a PDF viewer) and open that");
		} else if (Extension == TEXT("dwg")) {
			OutError = TEXT("DWG can't be read directly: convert it to DXF (the free ODA File Converter, or Save As DXF in AutoCAD) and open that");
		} else {
			OutError = FString::Printf(TEXT("%s isn't a floorplan: open a PNG, JPG or BMP picture, or a DXF drawing"), *FPaths::GetCleanFilename(Path));
		}
		return false;
	}

	bool LoadGrayImage(const FString& Path, FGrayImage& OutImage, FString& OutError) {
		OutImage = FGrayImage();
		if (!CheckFloorplanFile(Path, OutError)) {
			return false;
		}
		if (!IsFloorplanImageFile(Path)) {
			OutError = FString::Printf(TEXT("%s isn't a picture"), *FPaths::GetCleanFilename(Path));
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

	FFloorplanResult BuildWallsFromImage(const FGrayImage& Image, const FFloorplanSettings& InSettings, int32 MaxWalls) {
		FFloorplanResult Result;
		if (Image.IsEmpty()) {
			return Result;
		}
		// Settings come straight from the UI or a file: keep them in ranges the steps below can't overflow on
		FFloorplanSettings Settings = InSettings;
		Settings.Sanitize();
		const double MetresPerPixel = Settings.MetresPerPixel;
		const bool bTurned = !FMath::IsNearlyZero(Settings.WallAngle, 1e-3);
		Result.PlanSizeMetres = GetPlanSizeMetres(Image, MetresPerPixel);

		Result.Threshold = Settings.Threshold < 0 ? FindThreshold(Image) : Settings.Threshold;
		FOccupancyGrid Pixels = ThresholdImage(Image, uint8(Result.Threshold), Settings.bInvert);

		// Only the keep area (the title block, tables, a legend beside the plan cut away); the plan stays centred as before
		if (Settings.KeepArea.bIsValid) {
			KeepOnly(Pixels, GetKeepAreaPixels(Image, Settings.KeepArea));
		}

		// Text and symbols go at full resolution, before coarsening merges them with nearby walls
		Result.MarksRemoved = RemoveSmallMarks(Pixels, CountUp(Settings.MinMarkSize, MetresPerPixel));

		// Lines thinner than the walls (door swings, table rules, dimension lines), also where they touch a wall. Opening
		// keeps what's at least 2 * Radius + 1 pixels thick, along the picture's axes: a line at an angle a fits that square
		// only if it's (|cos a| + |sin a|) times thicker (1.41 at 45 degrees). On a turned plan its walls run at WallAngle,
		// so the square is made smaller by that much and they're judged by their real thickness
		double SquarePerThickness = 1.0;
		if (bTurned) {
			double TurnSin, TurnCos;
			FMath::SinCos(&TurnSin, &TurnCos, FMath::DegreesToRadians(Settings.WallAngle));
			SquarePerThickness = FMath::Abs(TurnCos) + FMath::Abs(TurnSin);
		}
		const double ThinPixels = Settings.MinLineThickness / MetresPerPixel / SquarePerThickness;
		// Rounded down: the square is never thicker than the setting, so a line at least that thick always stays
		const int32 ThinRadius = ThinPixels > 1.0 ? FMath::Clamp(FMath::FloorToInt((ThinPixels - 1.0) * 0.5 + RoundingSlack), 0, 10000) : 0;
		if (ThinRadius > 0) {
			RemoveThin(Pixels, ThinRadius);
			Result.ThinLineWidth = (2 * ThinRadius + 1) * MetresPerPixel * SquarePerThickness;
		}

		// A cell is a whole number of pixels, at least CellSize. Walls at an angle are seen on a grid turned by it, where a
		// cell needs more than half of it solid: grown by half a cell first, a line thinner than half a cell still makes one
		// (as Downsample's "any" does), at the cost of walls about one cell thicker
		const int32 Factor = FMath::Max(1, CountUp(Settings.CellSize, MetresPerPixel));
		if (bTurned) {
			Grow(Pixels, FMath::DivideAndRoundUp(Factor, 2));
		}
		FOccupancyGrid Grid = bTurned ? TurnGrid(Pixels, Settings.WallAngle, Factor) : Downsample(Pixels, Factor);
		Result.CellSize = Factor * MetresPerPixel;

		// What the grid covers, centred on the plan's centre: the picture, or the larger rectangle around the turned picture
		const FVector2D FrameSize = bTurned ? FVector2D(Grid.GetHeight(), Grid.GetWidth()) * Result.CellSize : Result.PlanSizeMetres;

		// Closing fills gaps up to 2 * Radius cells wide
		const int32 GapRadius = CountDown(Settings.MaxGapWidth, 2.0 * Result.CellSize);
		CloseGaps(Grid, GapRadius);
		Result.GapWidthFilled = 2 * GapRadius * Result.CellSize;

		// On a turned grid a wall's edge falls part-way into a row of cells, solid here and there: each piece would split the wall
		// into boxes
		if (bTurned) {
			TrimEdgeLayers(Grid);
		}

		// Grid rows run down the frame (towards -X), columns to its right (+Y); centred on the frame, not the grid, whose
		// last block may stick out. Then turned back by the angle about the centre
		const double Yaw = bTurned ? Settings.WallAngle : 0.0;
		double Sin, Cos;
		FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(Yaw));
		const TArray<FGridRect> Rects = ExtractRects(Grid, MaxWalls);
		Result.bTooManyWalls = Rects.Num() > MaxWalls;
		Result.Walls.Reserve(Rects.Num());
		for (const FGridRect& Rect : Rects) {
			const double FrameX = FrameSize.X * 0.5 - (Rect.Y + Rect.Height * 0.5) * Result.CellSize;
			const double FrameY = (Rect.X + Rect.Width * 0.5) * Result.CellSize - FrameSize.Y * 0.5;
			FWallBox& Wall = Result.Walls.AddDefaulted_GetRef();
			Wall.BottomCentre = FVector(FrameX * Cos - FrameY * Sin, FrameX * Sin + FrameY * Cos, 0.0);
			Wall.Size = FVector(Rect.Height * Result.CellSize, Rect.Width * Result.CellSize, Settings.WallHeight);
			Wall.Yaw = Yaw;
		}
		return Result;
	}

	double FindWallAngle(const FGrayImage& Image, uint8 Threshold, bool bInvert, const FBox2D& KeepArea) {
		if (Image.IsEmpty()) {
			return 0.0;
		}
		// Only the keep area: a title block's text and tables are drawn straight and would pull a turned plan's angle to 0
		FOccupancyGrid Pixels = ThresholdImage(Image, Threshold, bInvert);
		if (KeepArea.bIsValid) {
			KeepOnly(Pixels, GetKeepAreaPixels(Image, KeepArea));
		}
		// A coarse grid is plenty for a direction, and keeps the search quick on a large scan
		const int32 Factor = FMath::Max(1, FMath::DivideAndRoundUp(FMath::Max(Image.Width, Image.Height), 512));
		const FOccupancyGrid Grid = Downsample(Pixels, Factor);

		// Solid cells on world axes (X up the picture, Y to its right), centred
		TArray<FVector2D> Points;
		for (int32 Y = 0; Y < Grid.GetHeight(); ++Y) {
			for (int32 X = 0; X < Grid.GetWidth(); ++X) {
				if (Grid.IsSolid(X, Y)) {
					Points.Emplace(Grid.GetHeight() * 0.5 - (Y + 0.5), (X + 0.5) - Grid.GetWidth() * 0.5);
				}
			}
		}
		if (Points.Num() < 2) {
			return 0.0;
		}

		// Projection profiles, as for straightening a scanned page: count the cells in each one-cell strip along and across
		// a direction. Where walls run that way their cells fall into few strips, so the sum of squared counts peaks
		const double Reach = FMath::Sqrt(FMath::Square(double(Grid.GetWidth())) + FMath::Square(double(Grid.GetHeight()))) * 0.5 + 1.0;
		const int32 NumStrips = FMath::CeilToInt(2.0 * Reach) + 1;
		TArray<int32> Along, Across;
		auto Score = [&](double AngleDegrees) {
			Along.Init(0, NumStrips);
			Across.Init(0, NumStrips);
			double Sin, Cos;
			FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(AngleDegrees));
			for (const FVector2D& Point : Points) {
				++Along[FMath::FloorToInt(Point.X * Cos + Point.Y * Sin + Reach)];
				++Across[FMath::FloorToInt(-Point.X * Sin + Point.Y * Cos + Reach)];
			}
			double Sum = 0.0;
			for (int32 Strip = 0; Strip < NumStrips; ++Strip) {
				Sum += double(Along[Strip]) * Along[Strip] + double(Across[Strip]) * Across[Strip];
			}
			return Sum;
		};

		// Every half degree, then every 0.05 around the best. On a tie the angle nearer 0 stays: a straight plan stays straight
		double BestAngle = 0.0;
		double BestScore = Score(0.0);
		auto Try = [&](double AngleDegrees) {
			const double AngleScore = Score(AngleDegrees);
			if (AngleScore > BestScore * (1.0 + 1e-9) || (AngleScore >= BestScore * (1.0 - 1e-9) && FMath::Abs(AngleDegrees) < FMath::Abs(BestAngle))) {
				BestScore = AngleScore;
				BestAngle = AngleDegrees;
			}
		};
		for (int32 Step = -90; Step < 90; ++Step) {
			Try(Step * 0.5);
		}
		const double Coarse = BestAngle;
		for (int32 Step = -9; Step <= 9; ++Step) {
			Try(Coarse + Step * 0.05);
		}
		// Within [-45, 45): walls at right angles count the same
		if (BestAngle >= 45.0) {
			BestAngle -= 90.0;
		} else if (BestAngle < -45.0) {
			BestAngle += 90.0;
		}
		return BestAngle;
	}

	FGrayImage ShrinkImage(const FGrayImage& Image, int32 MaxSize) {
		const int32 Factor = MaxSize > 0 ? FMath::Max(1, FMath::DivideAndRoundUp(FMath::Max(Image.Width, Image.Height), MaxSize)) : 1;
		if (Factor == 1 || Image.IsEmpty()) {
			return Image;
		}
		FGrayImage Small;
		Small.Width = FMath::DivideAndRoundUp(Image.Width, Factor);
		Small.Height = FMath::DivideAndRoundUp(Image.Height, Factor);
		TArray<uint32> Sum, Count;
		Sum.SetNumZeroed(Small.Width * Small.Height);
		Count.SetNumZeroed(Small.Width * Small.Height);
		for (int32 Y = 0; Y < Image.Height; ++Y) {
			for (int32 X = 0; X < Image.Width; ++X) {
				const int32 Index = (Y / Factor) * Small.Width + X / Factor;
				Sum[Index] += Image.Get(X, Y);
				++Count[Index];
			}
		}
		Small.Pixels.SetNumUninitialized(Sum.Num());
		for (int32 Index = 0; Index < Sum.Num(); ++Index) {
			Small.Pixels[Index] = uint8((Sum[Index] + Count[Index] / 2) / Count[Index]);
		}
		return Small;
	}

	bool SaveGrayImageAsPng(const FGrayImage& Image, const FString& Path, FString& OutError) {
		if (Image.IsEmpty()) {
			OutError = TEXT("No picture to save");
			return false;
		}
		IImageWrapperModule& ImageWrapperModule = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
		const FImageView View(const_cast<uint8*>(Image.Pixels.GetData()), Image.Width, Image.Height, ERawImageFormat::G8);
		TArray64<uint8> Png;
		if (!ImageWrapperModule.CompressImage(Png, EImageFormat::PNG, View)) {
			OutError = TEXT("Couldn't encode the picture as PNG");
			return false;
		}
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		if (!FFileHelper::SaveArrayToFile(Png, *Path)) {
			OutError = FString::Printf(TEXT("Couldn't write %s"), *Path);
			return false;
		}
		return true;
	}
}
