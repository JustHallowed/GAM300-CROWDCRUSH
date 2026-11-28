#include "FloorAlignment.h"

#include "DxfSource.h"
#include "FloorplanImage.h"
#include "ImportArea.h"

namespace SiteImport {
	namespace {
		/** The squared distance from P to the segment A-B */
		double DistanceToSegmentSquared(const FVector2D& P, const FVector2D& A, const FVector2D& B) {
			const FVector2D AB = B - A;
			const double LengthSquared = AB.SizeSquared();
			const double T = LengthSquared > 0.0 ? FMath::Clamp(FVector2D::DotProduct(P - A, AB) / LengthSquared, 0.0, 1.0) : 0.0;
			return FVector2D::DistSquared(P, A + AB * T);
		}

		/** Where the segments A-B and C-D cross, if they do (parallel ones never) */
		bool FindSegmentCrossing(const FVector2D& A, const FVector2D& B, const FVector2D& C, const FVector2D& D, FVector2D& Out) {
			const FVector2D AB = B - A, CD = D - C;
			const double Denominator = FVector2D::CrossProduct(AB, CD);
			if (FMath::Abs(Denominator) <= UE_DOUBLE_SMALL_NUMBER * AB.Size() * CD.Size()) {
				return false;
			}
			const FVector2D AC = C - A;
			const double T = FVector2D::CrossProduct(AC, CD) / Denominator;
			const double U = FVector2D::CrossProduct(AC, AB) / Denominator;
			if (T < 0.0 || T > 1.0 || U < 0.0 || U > 1.0) {
				return false;
			}
			Out = A + AB * T;
			return true;
		}
	}

	FVector2D GetDrawingMetresPerSourceUnit(double MetresPerUnit) {
		return FVector2D(MetresPerUnit, MetresPerUnit);
	}

	FVector2D GetPictureMetresPerSourceUnit(const FVector2D& PictureSizeMetres) {
		return FVector2D(PictureSizeMetres.Y, -PictureSizeMetres.X);
	}

	FVector2D GetAlignedShift(const FVector2D& ReferenceShift, const FVector2D& PointOnFloor, const FVector2D& PointOnReference,
		const FVector2D& MetresPerSourceUnit) {
		return ReferenceShift + (PointOnReference - PointOnFloor) * MetresPerSourceUnit;
	}

	FVector2D GetShiftOffsetInSourceUnits(const FVector2D& FloorShift, const FVector2D& ReferenceShift, const FVector2D& MetresPerSourceUnit) {
		const FVector2D Metres = FloorShift - ReferenceShift;
		auto Divide = [](double Value, double PerUnit) { return FMath::Abs(PerUnit) > UE_DOUBLE_SMALL_NUMBER ? Value / PerUnit : 0.0; };
		return FVector2D(Divide(Metres.X, MetresPerSourceUnit.X), Divide(Metres.Y, MetresPerSourceUnit.Y));
	}

	FFloorAlignmentGeometry FindAlignmentGeometry(const FDxfDrawing& Drawing, const FBox2D& Box, double MetresPerUnit) {
		FFloorAlignmentGeometry Found;
		if (!Box.bIsValid || MetresPerUnit <= 0.0) {
			return Found;
		}
		Found.Box = Box;
		for (int32 Index = 0; Index < Drawing.Segments.Num(); ++Index) {
			const FDxfSegment& Segment = Drawing.Segments[Index];
			const bool bAInside = Box.IsInsideOrOn(Segment.A), bBInside = Box.IsInsideOrOn(Segment.B);
			// Across the box: its own box overlaps (a line passing a corner outside is kept too: it's only drawn and crossed)
			if (!bAInside && !bBInside && !Box.Intersect(FBox2D(Segment.A.ComponentMin(Segment.B), Segment.A.ComponentMax(Segment.B)))) {
				continue;
			}
			Found.SegmentIndices.Add(Index);
			if (bAInside) {
				Found.SnapPoints.Add(Segment.A);
			}
			if (bBInside) {
				Found.SnapPoints.Add(Segment.B);
			}
		}
		const double MaxShapeUnits = MaxSnapShapeMetres / MetresPerUnit;
		for (const FDxfShape& Shape : Drawing.Shapes) {
			if (Shape.Points.IsEmpty()) {
				continue;
			}
			const FBox2D Bounds(Shape.Points);
			const FVector2D Middle = Bounds.GetCenter();
			if (Bounds.GetSize().GetMax() <= MaxShapeUnits && Box.IsInsideOrOn(Middle)) {
				Found.SnapPoints.Add(Middle);
			}
		}
		return Found;
	}

	bool SnapToAlignmentPoint(const FDxfDrawing& Drawing, const FFloorAlignmentGeometry& Geometry, const FVector2D& Point, double ToleranceUnits,
		FVector2D& OutPoint) {
		if (!Geometry.Box.bIsValid || !(ToleranceUnits > 0.0)) {
			return false;
		}
		const double ToleranceSquared = FMath::Square(ToleranceUnits);
		double NearestSquared = ToleranceSquared;
		bool bFound = false;
		auto Consider = [&](const FVector2D& Candidate) {
			const double DistanceSquared = FVector2D::DistSquared(Candidate, Point);
			if (DistanceSquared <= NearestSquared) {
				NearestSquared = DistanceSquared;
				OutPoint = Candidate;
				bFound = true;
			}
		};
		for (const FVector2D& Candidate : Geometry.SnapPoints) {
			Consider(Candidate);
		}
		// Crossings of the lines near the click (grid lines, walls running through each other): of a hatch's many, the nearest
		struct FNearSegment {
			double DistanceSquared;
			int32 Index;
		};
		TArray<FNearSegment, TInlineAllocator<MaxSnapCrossingSegments>> Near;
		for (const int32 Index : Geometry.SegmentIndices) {
			if (!Drawing.Segments.IsValidIndex(Index)) {
				continue;
			}
			const double DistanceSquared = DistanceToSegmentSquared(Point, Drawing.Segments[Index].A, Drawing.Segments[Index].B);
			if (DistanceSquared <= ToleranceSquared) {
				Near.Add({ DistanceSquared, Index });
			}
		}
		if (Near.Num() > MaxSnapCrossingSegments) {
			Near.Sort([](const FNearSegment& A, const FNearSegment& B) { return A.DistanceSquared < B.DistanceSquared; });
			Near.SetNum(MaxSnapCrossingSegments);
		}
		for (int32 First = 0; First < Near.Num(); ++First) {
			const FDxfSegment& A = Drawing.Segments[Near[First].Index];
			for (int32 Second = First + 1; Second < Near.Num(); ++Second) {
				const FDxfSegment& B = Drawing.Segments[Near[Second].Index];
				FVector2D Crossing;
				if (FindSegmentCrossing(A.A, A.B, B.A, B.B, Crossing) && Geometry.Box.IsInsideOrOn(Crossing)) {
					Consider(Crossing);
				}
			}
		}
		return bFound;
	}

	bool IsGridLabelText(const FString& Text, FString& OutLabel) {
		FString Label = Text.TrimStartAndEnd().ToUpper();
		const bool bMarked = Label.EndsWith(TEXT("'")) || Label.EndsWith(TEXT("."));
		const FString Core = bMarked ? Label.LeftChop(1) : Label;
		if (Core.IsEmpty() || Core.Len() > 4) {
			return false;
		}
		for (const TCHAR Character : Core) {
			if (!FChar::IsAlnum(Character) || Character > 127) {
				return false;
			}
		}
		OutLabel = MoveTemp(Label);
		return true;
	}

	TArray<FGridLabel> FindGridLabels(const FDxfDrawing& Drawing, const FBox2D& Box, double MetresPerUnit) {
		TArray<FGridLabel> Labels;
		if (!Box.bIsValid || !(MetresPerUnit > 0.0)) {
			return Labels;
		}
		// Bubbles near the plan, in cells a bubble across: a text's bubble is in its cell or the next ones
		struct FBubble {
			FVector2D Middle;
			double Radius;
		};
		const double CellUnits = MaxGridBubbleMetres / MetresPerUnit;
		const FBox2D BubbleSearchBox = Box.ExpandBy(CellUnits);
		auto GetCell = [CellUnits](const FVector2D& Point) {
			return FIntPoint(FMath::FloorToInt32(Point.X / CellUnits), FMath::FloorToInt32(Point.Y / CellUnits));
		};
		TArray<FBubble> Bubbles;
		TMultiMap<FIntPoint, int32> BubblesByCell;
		for (const FDxfShape& Shape : Drawing.Shapes) {
			double Radius = 0.0;
			if (Shape.Points.IsEmpty() || !IsRoundShape(Shape.Points, Radius) || Radius * 2.0 > CellUnits) {
				continue;
			}
			const FVector2D Middle = FBox2D(Shape.Points).GetCenter();
			if (BubbleSearchBox.IsInsideOrOn(Middle)) {
				BubblesByCell.Add(GetCell(Middle), Bubbles.Add({ Middle, Radius }));
			}
		}
		auto FindBubble = [&](const FDxfText& Text) -> const FBubble* {
			const FBubble* Nearest = nullptr;
			double NearestDistance = TNumericLimits<double>::Max();
			const FIntPoint Cell = GetCell(Text.Position);
			for (int32 DX = -1; DX <= 1; ++DX) {
				for (int32 DY = -1; DY <= 1; ++DY) {
					for (auto It = BubblesByCell.CreateConstKeyIterator(Cell + FIntPoint(DX, DY)); It; ++It) {
						const FBubble& Bubble = Bubbles[It.Value()];
						const double Distance = FVector2D::Distance(Bubble.Middle, Text.Position);
						if (Distance <= Bubble.Radius * GridBubbleReachRadii + Text.Height && Distance < NearestDistance) {
							Nearest = &Bubble;
							NearestDistance = Distance;
						}
					}
				}
			}
			return Nearest;
		};
		for (const TArray<FDxfText>* Texts : { &Drawing.Texts, &Drawing.Attributes }) {
			for (const FDxfText& Text : *Texts) {
				FString Label;
				if (Labels.Num() >= MaxGridLabelsPerPlan || !Box.IsInsideOrOn(Text.Position) || !IsGridLabelText(Text.Text, Label)) {
					continue;
				}
				if (const FBubble* Bubble = FindBubble(Text)) {
					Labels.Add({ MoveTemp(Label), Bubble->Middle });
				} else if (Text.Layer.Contains(TEXT("GRID"), ESearchCase::IgnoreCase)) {
					Labels.Add({ MoveTemp(Label), Text.Position });
				}
			}
		}
		return Labels;
	}

	FFloorShiftResult VoteFloorShift(TConstArrayView<FFloorShiftVote> Votes, double ToleranceMetres) {
		FFloorShiftResult Result;
		const int32 NumVotes = FMath::Min(Votes.Num(), MaxFloorShiftVotes);
		if (NumVotes == 0) {
			return Result;
		}
		const double ToleranceSquared = FMath::Square(FMath::Max(ToleranceMetres, 0.0));
		auto Agree = [&Votes, ToleranceSquared](int32 A, int32 B) {
			return FVector2D::DistSquared(Votes[A].OffsetMetres, Votes[B].OffsetMetres) <= ToleranceSquared;
		};
		// Each vote's score: the floor's items with a vote agreeing with it
		TArray<int32> Scores;
		Scores.SetNumZeroed(NumVotes);
		TSet<int32> AgreeingItems;
		for (int32 VoteIndex = 0; VoteIndex < NumVotes; ++VoteIndex) {
			AgreeingItems.Reset();
			for (int32 OtherIndex = 0; OtherIndex < NumVotes; ++OtherIndex) {
				if (Agree(VoteIndex, OtherIndex)) {
					AgreeingItems.Add(Votes[OtherIndex].FloorItemIndex);
				}
			}
			Scores[VoteIndex] = AgreeingItems.Num();
		}
		int32 BestVoteIndex = 0;
		for (int32 VoteIndex = 1; VoteIndex < NumVotes; ++VoteIndex) {
			if (Scores[VoteIndex] > Scores[BestVoteIndex]) {
				BestVoteIndex = VoteIndex;
			}
		}
		// Another cluster as strong: the votes don't say which
		const double ClusterApartSquared = ToleranceSquared * 4.0;
		Result.bUnique = true;
		for (int32 VoteIndex = 0; VoteIndex < NumVotes; ++VoteIndex) {
			if (Scores[VoteIndex] == Scores[BestVoteIndex]
				&& FVector2D::DistSquared(Votes[VoteIndex].OffsetMetres, Votes[BestVoteIndex].OffsetMetres) > ClusterApartSquared) {
				Result.bUnique = false;
				break;
			}
		}
		TSet<int32> AgreeingGroups;
		FVector2D Sum = FVector2D::ZeroVector;
		int32 NumAgreeingVotes = 0;
		for (int32 VoteIndex = 0; VoteIndex < NumVotes; ++VoteIndex) {
			if (Agree(VoteIndex, BestVoteIndex)) {
				Sum += Votes[VoteIndex].OffsetMetres;
				++NumAgreeingVotes;
				AgreeingGroups.Add(Votes[VoteIndex].GroupId);
			}
		}
		Result.OffsetMetres = Sum / NumAgreeingVotes;
		Result.NumAgreeingGroups = AgreeingGroups.Num();
		return Result;
	}

	FFloorShiftResult FindShiftFromGridLabels(TConstArrayView<FGridLabel> FloorLabels, TConstArrayView<FGridLabel> ReferenceLabels,
		const FVector2D& MetresPerSourceUnit) {
		TMap<FString, int32> GroupByLabelText;
		TArray<FFloorShiftVote> Votes;
		for (int32 FloorLabelIndex = 0; FloorLabelIndex < FloorLabels.Num(); ++FloorLabelIndex) {
			const FGridLabel& FloorLabel = FloorLabels[FloorLabelIndex];
			for (const FGridLabel& ReferenceLabel : ReferenceLabels) {
				if (FloorLabel.Text == ReferenceLabel.Text) {
					const int32 GroupId = GroupByLabelText.FindOrAdd(FloorLabel.Text, GroupByLabelText.Num());
					Votes.Add({ FloorLabelIndex, GroupId, GetAlignedShift(FVector2D::ZeroVector, FloorLabel.Point, ReferenceLabel.Point, MetresPerSourceUnit) });
				}
			}
		}
		return VoteFloorShift(Votes);
	}

	FFloorShiftResult FindShiftFromOutlineCopies(TConstArrayView<FWallBox> FloorOutlines, TConstArrayView<FWallBox> ReferenceOutlines) {
		TArray<FFloorShiftVote> Votes;
		for (int32 FloorOutlineIndex = 0; FloorOutlineIndex < FloorOutlines.Num(); ++FloorOutlineIndex) {
			const FWallBox& FloorOutline = FloorOutlines[FloorOutlineIndex];
			for (const FWallBox& ReferenceOutline : ReferenceOutlines) {
				// Either end first: an outline's own X runs along it whichever way it was drawn
				const double YawDifferenceDegrees = FMath::Abs(FRotator::NormalizeAxis(FloorOutline.Yaw - ReferenceOutline.Yaw));
				const bool bSameWay = FMath::Min(YawDifferenceDegrees, 180.0 - YawDifferenceDegrees) <= OutlineCopyDegrees;
				const bool bSameSize = FMath::Abs(FloorOutline.Size.X - ReferenceOutline.Size.X) <= OutlineCopySizeMetres
					&& FMath::Abs(FloorOutline.Size.Y - ReferenceOutline.Size.Y) <= OutlineCopySizeMetres;
				if (bSameWay && bSameSize) {
					const FVector2D WorldOffset(ReferenceOutline.BottomCentre.X - FloorOutline.BottomCentre.X,
						ReferenceOutline.BottomCentre.Y - FloorOutline.BottomCentre.Y);
					Votes.Add({ FloorOutlineIndex, FloorOutlineIndex, GetShiftForWorldOffset(WorldOffset) });
				}
			}
		}
		return VoteFloorShift(Votes);
	}

	bool DoShiftedPlansOverlap(const FBox2D& FloorBox, const FVector2D& FloorShift, const FBox2D& ReferenceBox, const FVector2D& ReferenceShift,
		const FVector2D& MetresPerSourceUnit) {
		if (!FloorBox.bIsValid || !ReferenceBox.bIsValid || FMath::IsNearlyZero(MetresPerSourceUnit.X) || FMath::IsNearlyZero(MetresPerSourceUnit.Y)) {
			return false;
		}
		// The floor's plan moved onto the reference's drawn place: the shifts' difference in floorplan units (a picture's Y runs down)
		const FVector2D OffsetUnits = (FloorShift - ReferenceShift) / MetresPerSourceUnit;
		return FBox2D(FloorBox.Min + OffsetUnits, FloorBox.Max + OffsetUnits).Intersect(ReferenceBox);
	}
}
