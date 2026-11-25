#include "CrowdReportPictures.h"
#include "CrowdReportStyle.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"

namespace CrowdReportPictures {
	FIntPoint GetGridPictureSize(const FCrowdReportDensityGrid& Grid) {
		// Top = +X, right = +Y: a column per Y cell, a row per X cell
		return FIntPoint(Grid.GridY, Grid.GridX);
	}

	void MakeGridPixels(const FCrowdReportDensityGrid& Grid, FColor Empty, TArray<FColor>& OutPixels, FIntPoint& OutSize) {
		OutSize = GetGridPictureSize(Grid);
		OutPixels.Reset();
		const int32 NumCells = Grid.GridX * Grid.GridY;
		if (Grid.GridX <= 0 || Grid.GridY <= 0 || Grid.MaxDensity.Num() != NumCells || Grid.AreaTypes.Num() != NumCells) {
			OutSize = FIntPoint::ZeroValue;
			return;
		}
		OutPixels.SetNumUninitialized(OutSize.X * OutSize.Y);
		for (int32 Row = 0; Row < OutSize.Y; ++Row) {
			const int32 CellX = Grid.GridX - 1 - Row;	// The top row is the box's +X end
			for (int32 Column = 0; Column < OutSize.X; ++Column) {
				const int32 Cell = Column * Grid.GridX + CellX;	// Index Y * GridX + X
				const float Density = Grid.MaxDensity[Cell];
				OutPixels[Row * OutSize.X + Column] = Density > 0.f
					? CrowdReportStyle::GetLOSColor(Grid.Scales.Get(Grid.AreaTypes[Cell]).GetLevel(Density)) : Empty;
			}
		}
	}

	TArray<uint8> EncodePng(const TArray<FColor>& Pixels, FIntPoint Size, int32 Scale) {
		Scale = FMath::Max(Scale, 1);
		if (Size.X <= 0 || Size.Y <= 0 || Pixels.Num() != Size.X * Size.Y) {
			return {};
		}
		const TArray<FColor>* Source = &Pixels;
		TArray<FColor> Scaled;
		const FIntPoint OutSize(Size.X * Scale, Size.Y * Scale);
		if (Scale > 1) {
			Scaled.SetNumUninitialized(OutSize.X * OutSize.Y);
			for (int32 Y = 0; Y < OutSize.Y; ++Y) {
				for (int32 X = 0; X < OutSize.X; ++X) {
					Scaled[Y * OutSize.X + X] = Pixels[(Y / Scale) * Size.X + X / Scale];
				}
			}
			Source = &Scaled;
		}

		// FColor is laid out B, G, R, A
		IImageWrapperModule& ImageWrappers = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
		const TSharedPtr<IImageWrapper> Png = ImageWrappers.CreateImageWrapper(EImageFormat::PNG);
		if (!Png || !Png->SetRaw(Source->GetData(), int64(Source->Num()) * sizeof(FColor), OutSize.X, OutSize.Y, ERGBFormat::BGRA, 8)) {
			return {};
		}
		return TArray<uint8>(Png->GetCompressed());
	}
}
