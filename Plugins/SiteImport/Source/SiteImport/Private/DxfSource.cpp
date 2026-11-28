#include "DxfSource.h"

#include "Escalators.h"
#include "Stairs.h"
#include "Labels.h"
#include "Matching.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace {
	// --- Units ----------------------------------------------------------------------------------------------------

	struct FDxfUnit {
		int32 Code;	// $INSUNITS
		const TCHAR* Name;
		double MetresPerUnit;
	};

	/** The $INSUNITS codes the importer knows; any other is read as mm (and says so) */
	const FDxfUnit KnownUnits[] = {
		{ 4, TEXT("mm"), 0.001 },
		{ 5, TEXT("cm"), 0.01 },
		{ 14, TEXT("dm"), 0.1 },
		{ 6, TEXT("m"), 1.0 },
		{ 7, TEXT("km"), 1000.0 },
		{ 1, TEXT("inch"), 0.0254 },
		{ 2, TEXT("foot"), 0.3048 },
		{ 10, TEXT("yard"), 0.9144 },
	};

	const FDxfUnit* FindUnit(int32 Code) {
		for (const FDxfUnit& Unit : KnownUnits) {
			if (Unit.Code == Code) {
				return &Unit;
			}
		}
		return nullptr;
	}

	// --- Reading the file ------------------------------------------------------------------------------------------

	/** One group of a DXF file: a code line and the value line after it */
	struct FGroup {
		int32 Code = -1;
		FStringView Value;
	};

	bool Is(FStringView Value, const TCHAR* Text) {
		return Value.Equals(FStringView(Text), ESearchCase::IgnoreCase);
	}

	/** Value as a number. Values are followed by a line break or the end of the text, which stops the conversion */
	double ToDouble(FStringView Value) {
		return Value.IsEmpty() ? 0.0 : FCString::Atod(Value.GetData());
	}

	int32 ToInt(FStringView Value) {
		return Value.IsEmpty() ? 0 : FCString::Atoi(Value.GetData());
	}

	/** Group codes are whole numbers, optionally negative (e.g. -1, -2 in some files) */
	bool ParseCode(FStringView Line, int32& OutCode) {
		if (Line.IsEmpty() || Line.Len() > 6) {
			return false;
		}
		int32 Index = Line[0] == TEXT('-') ? 1 : 0;
		if (Index >= Line.Len()) {
			return false;
		}
		int32 Value = 0;
		for (; Index < Line.Len(); ++Index) {
			if (!FChar::IsDigit(Line[Index])) {
				return false;
			}
			Value = Value * 10 + (Line[Index] - TEXT('0'));
		}
		OutCode = Line[0] == TEXT('-') ? -Value : Value;
		return true;
	}

	/** Reads code/value pairs from the text in place (no copy of the file), with one group of lookahead */
	class FDxfReader {
	public:
		explicit FDxfReader(const FString& Text) : Cursor(*Text), End(*Text + Text.Len()) {}

		/** The next group; false at the end, or on a line that isn't a group code (IsBad) */
		bool Next(FGroup& Out) {
			if (bHasPeeked) {
				Out = Peeked;
				bHasPeeked = false;
				return true;
			}
			return Read(Out);
		}

		bool Peek(FGroup& Out) {
			if (!bHasPeeked) {
				if (!Read(Peeked)) {
					return false;
				}
				bHasPeeked = true;
			}
			Out = Peeked;
			return true;
		}

		bool IsBad() const { return bBad; }
		int32 GetLine() const { return Line; }

	private:
		FStringView ReadLine() {
			const TCHAR* Start = Cursor;
			while (Cursor < End && *Cursor != TEXT('\n')) {
				++Cursor;
			}
			const TCHAR* LineEnd = Cursor;
			if (Cursor < End) {
				++Cursor;
			}
			++Line;
			return FStringView(Start, int32(LineEnd - Start)).TrimStartAndEnd();
		}

		bool Read(FGroup& Out) {
			if (bBad || Cursor >= End) {
				return false;
			}
			const FStringView CodeLine = ReadLine();
			if (CodeLine.IsEmpty() && Cursor >= End) {
				return false;	// A line break after EOF
			}
			if (!ParseCode(CodeLine, Out.Code) || Cursor >= End) {
				bBad = true;
				return false;
			}
			Out.Value = ReadLine();
			return true;
		}

		const TCHAR* Cursor;
		const TCHAR* End;
		FGroup Peeked;
		bool bHasPeeked = false;
		bool bBad = false;
		int32 Line = 0;
	};

	/** The groups of the entity whose type was just read, up to the next code 0 (left for the caller) */
	void ReadEntityGroups(FDxfReader& Reader, TArray<FGroup>& OutGroups) {
		OutGroups.Reset();
		FGroup Group;
		while (Reader.Peek(Group) && Group.Code != 0) {
			Reader.Next(Group);
			OutGroups.Add(Group);
		}
	}

	// --- The drawing as read: blocks of lines and inserts, before blocks are expanded -------------------------------

	struct FRawLine {
		FVector2D A;
		FVector2D B;
		int32 Layer;	// index into FRawDrawing::LayerNames
		double ShapeLength;	// FDxfSegment::ShapeLength, in the block's units
	};

	struct FRawInsert {
		FString Block;
		FVector2D Position = FVector2D::ZeroVector;
		FVector2D Scale = FVector2D(1.0, 1.0);
		double RotationDegrees = 0.0;
		bool bMirrored = false;	// extrusion (0, 0, -1): the object coordinate system's X is the world's -X
		int32 Layer = 0;
		int32 Columns = 1;
		int32 Rows = 1;
		double ColumnSpacing = 0.0;
		double RowSpacing = 0.0;
	};

	/** A closed polyline as read: its corners (curves as chords, the first not repeated), in the block's units */
	struct FRawShape {
		TArray<FVector2D> Points;
		int32 Layer;	// index into FRawDrawing::LayerNames
	};

	struct FRawBlock {
		FVector2D Base = FVector2D::ZeroVector;
		TArray<FRawLine> Lines;
		TArray<FRawShape> Shapes;
		TArray<FRawInsert> Inserts;
	};

	struct FRawDrawing {
		TArray<FString> LayerNames;
		TMap<FString, int32> LayerIndex;	// FString keys ignore case, as CAD layer and block names do
		TMap<FString, FRawBlock> Blocks;
		FRawBlock Model;
		TArray<FDxfText> Texts;
		TArray<FDxfText> Attributes;
		int32 Units = 0;
		int32 EntitiesSkipped = 0;
		int64 RawLines = 0;

		int32 GetLayer(FStringView Name) {
			const FString Key = Name.IsEmpty() ? FString(TEXT("0")) : FString(Name);
			if (const int32* Found = LayerIndex.Find(Key)) {
				return *Found;
			}
			const int32 Index = LayerNames.Add(Key);
			LayerIndex.Add(Key, Index);
			return Index;
		}
	};

	/** Common fields of an entity */
	struct FEntityBase {
		FStringView Layer;
		bool bPaperSpace = false;
		bool bMirrored = false;
	};

	FEntityBase ReadBase(const TArray<FGroup>& Groups) {
		FEntityBase Base;
		for (const FGroup& Group : Groups) {
			if (Group.Code == 8) {
				Base.Layer = Group.Value;
			} else if (Group.Code == 67) {
				Base.bPaperSpace = ToInt(Group.Value) == 1;
			} else if (Group.Code == 230) {
				Base.bMirrored = ToDouble(Group.Value) < 0.0;
			}
		}
		return Base;
	}


	/** Adds the points after P0 of the arc to P1 with this bulge (tan of a quarter of its angle; 0 straight), P1 last */
	void AddBulge(const FVector2D& P0, const FVector2D& P1, double Bulge, TArray<FVector2D>& OutPoints) {
		if (FMath::Abs(Bulge) < 1e-9 || P0.Equals(P1, 1e-12)) {
			OutPoints.Add(P1);
			return;
		}
		Bulge = FMath::Clamp(Bulge, -1e6, 1e6);
		const double Angle = 4.0 * FMath::Atan(Bulge);
		const int32 Pieces = FMath::Clamp(FMath::CeilToInt(FMath::Abs(FMath::RadiansToDegrees(Angle)) / SiteImport::MaxChordDegrees), 1, 64);
		const FVector2D Chord = P1 - P0;
		// The centre is to the left of the chord for a counter-clockwise arc (positive bulge) of under half a turn
		const FVector2D Centre = (P0 + P1) * 0.5 + FVector2D(-Chord.Y, Chord.X) * ((1.0 - Bulge * Bulge) / (4.0 * Bulge));
		const double Radius = FVector2D::Distance(P0, Centre);
		const double StartAngle = FMath::Atan2(P0.Y - Centre.Y, P0.X - Centre.X);
		for (int32 Piece = 1; Piece < Pieces; ++Piece) {
			const double A = StartAngle + Angle * Piece / Pieces;
			OutPoints.Add(Centre + FVector2D(FMath::Cos(A), FMath::Sin(A)) * Radius);
		}
		OutPoints.Add(P1);
	}

	struct FVertex {
		FVector2D Point = FVector2D::ZeroVector;
		double Bulge = 0.0;
	};

	/**
	 * Lines along the vertices (curved parts as chords), closed back to the first if bClosed; each knows the whole polyline's
	 * length. A closed one (or one ending where it starts) is also kept whole as a shape, for slabs
	 */
	void AddPolyline(const TArray<FVertex>& Vertices, bool bClosed, bool bMirrored, int32 Layer, FRawDrawing& Drawing, FRawBlock& Block) {
		if (Vertices.Num() < 2) {
			return;
		}
		TArray<FVector2D> Points;
		Points.Add(Vertices[0].Point);
		const int32 NumSpans = bClosed ? Vertices.Num() : Vertices.Num() - 1;
		for (int32 Index = 0; Index < NumSpans; ++Index) {
			AddBulge(Vertices[Index].Point, Vertices[(Index + 1) % Vertices.Num()].Point, Vertices[Index].Bulge, Points);
		}
		double Length = 0.0;
		for (int32 Index = 0; Index + 1 < Points.Num(); ++Index) {
			Length += FVector2D::Distance(Points[Index], Points[Index + 1]);
		}
		for (int32 Index = 0; Index + 1 < Points.Num(); ++Index) {
			FVector2D A = Points[Index];
			FVector2D B = Points[Index + 1];
			if (bMirrored) {
				A.X = -A.X;
				B.X = -B.X;
			}
			Block.Lines.Add({ A, B, Layer, Length });
			++Drawing.RawLines;
		}
		// A closed outline is also kept whole (a floor's shape): flagged closed, or ending where it started
		const bool bEndsAtStart = Points.Num() >= 4 && Points.Last().Equals(Points[0], 1e-9);
		if ((bClosed || bEndsAtStart) && Points.Num() >= 3) {
			FRawShape& Shape = Block.Shapes.AddDefaulted_GetRef();
			Shape.Layer = Layer;
			Shape.Points = MoveTemp(Points);
			if (Shape.Points.Num() > 1 && Shape.Points.Last().Equals(Shape.Points[0], 1e-9)) {
				Shape.Points.Pop();	// the first corner repeated at the end (a closed span leads back to it)
			}
			if (bMirrored) {
				for (FVector2D& Point : Shape.Points) {
					Point.X = -Point.X;
				}
			}
			if (Shape.Points.Num() < 3) {
				Block.Shapes.Pop();
			}
		}
	}

	void ParseLine(const TArray<FGroup>& Groups, const FEntityBase& Base, FRawDrawing& Drawing, FRawBlock& Block) {
		FVector2D A = FVector2D::ZeroVector, B = FVector2D::ZeroVector;
		for (const FGroup& Group : Groups) {
			switch (Group.Code) {
			case 10: A.X = ToDouble(Group.Value); break;
			case 20: A.Y = ToDouble(Group.Value); break;
			case 11: B.X = ToDouble(Group.Value); break;
			case 21: B.Y = ToDouble(Group.Value); break;
			default: break;
			}
		}
		// LINE is in world coordinates: no mirroring
		Block.Lines.Add({ A, B, Drawing.GetLayer(Base.Layer), FVector2D::Distance(A, B) });
		++Drawing.RawLines;
	}

	void ParseLwPolyline(const TArray<FGroup>& Groups, const FEntityBase& Base, FRawDrawing& Drawing, FRawBlock& Block) {
		TArray<FVertex> Vertices;
		bool bClosed = false;
		for (const FGroup& Group : Groups) {
			switch (Group.Code) {
			case 70: bClosed = (ToInt(Group.Value) & 1) != 0; break;
			case 10: Vertices.AddDefaulted_GetRef().Point.X = ToDouble(Group.Value); break;
			case 20: if (!Vertices.IsEmpty()) Vertices.Last().Point.Y = ToDouble(Group.Value); break;
			case 42: if (!Vertices.IsEmpty()) Vertices.Last().Bulge = ToDouble(Group.Value); break;
			default: break;
			}
		}
		AddPolyline(Vertices, bClosed, Base.bMirrored, Drawing.GetLayer(Base.Layer), Drawing, Block);
	}

	/** A CIRCLE as a closed polyline of SiteImport::CircleCorners (a round column's outline) */
	void ParseCircle(const TArray<FGroup>& Groups, const FEntityBase& Base, FRawDrawing& Drawing, FRawBlock& Block) {
		FVector2D Centre = FVector2D::ZeroVector;
		double Radius = 0.0;
		for (const FGroup& Group : Groups) {
			switch (Group.Code) {
			case 10: Centre.X = ToDouble(Group.Value); break;
			case 20: Centre.Y = ToDouble(Group.Value); break;
			case 40: Radius = ToDouble(Group.Value); break;
			default: break;
			}
		}
		// A dot (tactile paving, a symbol) is no column and would only use up the lines and shapes a drawing may have.
		// The file's units are known here (its header comes first); a block's scale isn't
		const bool bTooSmall = 2.0 * Radius * SiteImport::GetMetresPerUnit(Drawing.Units) < SiteImport::MinObjectSizeMetres;
		if (!(Radius > 0.0) || !FMath::IsFinite(Radius) || bTooSmall) {
			++Drawing.EntitiesSkipped;
			return;
		}
		TArray<FVertex> Vertices;
		Vertices.Reserve(SiteImport::CircleCorners);
		for (int32 Corner = 0; Corner < SiteImport::CircleCorners; ++Corner) {
			const double Angle = UE_DOUBLE_TWO_PI * Corner / SiteImport::CircleCorners;
			Vertices.Add({ Centre + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius, 0.0 });
		}
		// Its centre is in the object coordinate system, mirrored as a polyline's points are
		AddPolyline(Vertices, true, Base.bMirrored, Drawing.GetLayer(Base.Layer), Drawing, Block);
	}

	/** An old-style POLYLINE: its VERTEX entities follow, then SEQEND, read here too */
	void ParsePolyline(const TArray<FGroup>& Groups, const FEntityBase& Base, FDxfReader& Reader, FRawDrawing& Drawing, FRawBlock& Block) {
		int32 Flags = 0;
		for (const FGroup& Group : Groups) {
			if (Group.Code == 70) {
				Flags = ToInt(Group.Value);
			}
		}
		TArray<FVertex> Vertices;
		FGroup Group;
		TArray<FGroup> VertexGroups;
		while (Reader.Peek(Group) && Group.Code == 0 && Is(Group.Value, TEXT("VERTEX"))) {
			Reader.Next(Group);
			ReadEntityGroups(Reader, VertexGroups);
			FVertex Vertex;
			int32 VertexFlags = 0;
			for (const FGroup& VertexGroup : VertexGroups) {
				switch (VertexGroup.Code) {
				case 10: Vertex.Point.X = ToDouble(VertexGroup.Value); break;
				case 20: Vertex.Point.Y = ToDouble(VertexGroup.Value); break;
				case 42: Vertex.Bulge = ToDouble(VertexGroup.Value); break;
				case 70: VertexFlags = ToInt(VertexGroup.Value); break;
				default: break;
				}
			}
			// Spline frame control points and polyface face records aren't points on the line
			if ((VertexFlags & (16 | 128)) == 0) {
				Vertices.Add(Vertex);
			}
		}
		if (Reader.Peek(Group) && Group.Code == 0 && Is(Group.Value, TEXT("SEQEND"))) {
			Reader.Next(Group);
			ReadEntityGroups(Reader, VertexGroups);
		}
		// Meshes (16) and polyface meshes (64) aren't plan lines; a 3D polyline (8) is in world coordinates, used from above
		if (!Base.bPaperSpace && (Flags & (16 | 64)) == 0) {
			AddPolyline(Vertices, (Flags & 1) != 0, Base.bMirrored && (Flags & 8) == 0, Drawing.GetLayer(Base.Layer), Drawing, Block);
		}
	}

	void ParseInsert(const TArray<FGroup>& Groups, const FEntityBase& Base, FRawDrawing& Drawing, FRawBlock& Block) {
		FRawInsert Insert;
		for (const FGroup& Group : Groups) {
			switch (Group.Code) {
			case 2: Insert.Block = FString(Group.Value); break;
			case 10: Insert.Position.X = ToDouble(Group.Value); break;
			case 20: Insert.Position.Y = ToDouble(Group.Value); break;
			case 41: Insert.Scale.X = ToDouble(Group.Value); break;
			case 42: Insert.Scale.Y = ToDouble(Group.Value); break;
			case 50: Insert.RotationDegrees = ToDouble(Group.Value); break;
			case 70: Insert.Columns = FMath::Clamp(ToInt(Group.Value), 1, 1000); break;
			case 71: Insert.Rows = FMath::Clamp(ToInt(Group.Value), 1, 1000); break;
			case 44: Insert.ColumnSpacing = ToDouble(Group.Value); break;
			case 45: Insert.RowSpacing = ToDouble(Group.Value); break;
			default: break;
			}
		}
		Insert.bMirrored = Base.bMirrored;
		Insert.Layer = Drawing.GetLayer(Base.Layer);
		if (!Insert.Block.IsEmpty()) {
			Block.Inserts.Add(MoveTemp(Insert));
		}
		// Attributes (ATTRIB ... SEQEND) after it are read as entities of their own (ParseEntity: model space's kept)
	}

	/**
	 * A TEXT, MTEXT or ATTRIB in model space, kept in OutTexts (the drawing's texts, for views' titles, or its attributes;
	 * up to MaxDxfTexts), decoded (SiteImport::DecodeDxfText). An attribute's text is its value (1), its tag (2) not kept;
	 * a multi-line attribute's embedded MTEXT (after group 101, repeating its value and place) isn't read
	 */
	void ParseText(const TArray<FGroup>& Groups, const FEntityBase& Base, bool bMText, TArray<FDxfText>& OutTexts) {
		FDxfText Text;
		FString Raw;
		// MTEXT gives its way as an angle (50) or a direction (11, 21), the later one winning
		FVector2D Direction = FVector2D::ZeroVector;
		for (const FGroup& Group : Groups) {
			if (Group.Code == 101) {
				break;
			}
			switch (Group.Code) {
			case 10: Text.Position.X = ToDouble(Group.Value); break;
			case 20: Text.Position.Y = ToDouble(Group.Value); break;
			case 40: Text.Height = ToDouble(Group.Value); break;
			case 50: Text.RotationDegrees = ToDouble(Group.Value); Direction = FVector2D::ZeroVector; break;
			case 11: if (bMText) { Direction.X = ToDouble(Group.Value); } break;	// TEXT: its second alignment point
			case 21: if (bMText) { Direction.Y = ToDouble(Group.Value); } break;
			case 1: case 3: Raw += FString(Group.Value); break;	// MTEXT: 3 the first chunks, 1 the last
			default: break;
			}
		}
		Text.Text = SiteImport::DecodeDxfText(Raw, bMText);
		Text.Layer = Base.Layer.IsEmpty() ? FString(TEXT("0")) : FString(Base.Layer);
		if (FMath::IsFinite(Direction.X) && FMath::IsFinite(Direction.Y) && !Direction.IsNearlyZero()) {
			Text.RotationDegrees = FMath::RadiansToDegrees(FMath::Atan2(Direction.Y, Direction.X));
		}
		Text.RotationDegrees = FMath::IsFinite(Text.RotationDegrees) ? FRotator::NormalizeAxis(Text.RotationDegrees) : 0.0;
		if (!Text.Text.IsEmpty() && FMath::IsFinite(Text.Position.X) && FMath::IsFinite(Text.Position.Y) && OutTexts.Num() < SiteImport::MaxDxfTexts) {
			Text.Height = FMath::IsFinite(Text.Height) ? FMath::Max(Text.Height, 0.0) : 0.0;
			OutTexts.Add(MoveTemp(Text));
		}
	}

	/** Reads one entity (its type just read) into Block, or skips it */
	void ParseEntity(FStringView Type, FDxfReader& Reader, FRawDrawing& Drawing, FRawBlock& Block, TArray<FGroup>& Groups) {
		ReadEntityGroups(Reader, Groups);
		const FEntityBase Base = ReadBase(Groups);
		if (Is(Type, TEXT("POLYLINE"))) {
			ParsePolyline(Groups, Base, Reader, Drawing, Block);	// reads its vertices even in paper space
		} else if (Base.bPaperSpace) {
			// Not part of the plan
		} else if (Is(Type, TEXT("LINE"))) {
			ParseLine(Groups, Base, Drawing, Block);
		} else if (Is(Type, TEXT("LWPOLYLINE"))) {
			ParseLwPolyline(Groups, Base, Drawing, Block);
		} else if (Is(Type, TEXT("CIRCLE"))) {
			ParseCircle(Groups, Base, Drawing, Block);
		} else if (Is(Type, TEXT("INSERT"))) {
			ParseInsert(Groups, Base, Drawing, Block);
		} else if (Is(Type, TEXT("TEXT")) || Is(Type, TEXT("MTEXT"))) {
			// Not walls (counted as skipped, as before), but kept as titles when drawn in model space itself
			if (&Block == &Drawing.Model) {
				ParseText(Groups, Base, Is(Type, TEXT("MTEXT")), Drawing.Texts);
			}
			++Drawing.EntitiesSkipped;
		} else if (Is(Type, TEXT("ATTRIB"))) {
			// A model-space insert's attribute, unless invisible (70 bit 1); those of inserts inside blocks aren't kept
			const FGroup* AttributeFlagsGroup = Groups.FindByPredicate([](const FGroup& Group) { return Group.Code == 70; });
			if (&Block == &Drawing.Model && !(AttributeFlagsGroup && (ToInt(AttributeFlagsGroup->Value) & 1) != 0)) {
				ParseText(Groups, Base, false, Drawing.Attributes);
			}
		} else if (!Is(Type, TEXT("SEQEND")) && !Is(Type, TEXT("VERTEX"))) {
			++Drawing.EntitiesSkipped;
		}
	}

	bool ParseRaw(const FString& Text, FRawDrawing& Out, FString& OutError) {
		FDxfReader Reader(Text);
		TArray<FGroup> Groups;
		FGroup Group;
		FString Section;
		FStringView HeaderVariable;
		FRawBlock* Current = nullptr;	// where entities go: model space, a block, or nowhere (paper space blocks)
		bool bSawSection = false;

		while (Reader.Next(Group)) {
			if (Group.Code != 0) {
				if (Section == TEXT("HEADER")) {
					if (Group.Code == 9) {
						HeaderVariable = Group.Value;
					} else if (Group.Code == 70 && Is(HeaderVariable, TEXT("$INSUNITS"))) {
						Out.Units = ToInt(Group.Value);
					}
				}
				continue;
			}
			const FStringView Type = Group.Value;
			if (Is(Type, TEXT("SECTION"))) {
				bSawSection = true;
				Section.Reset();
				if (Reader.Peek(Group) && Group.Code == 2) {
					Reader.Next(Group);
					Section = FString(Group.Value).ToUpper();
				}
				Current = Section == TEXT("ENTITIES") ? &Out.Model : nullptr;
				continue;
			}
			if (Is(Type, TEXT("ENDSEC"))) {
				Section.Reset();
				Current = nullptr;
				continue;
			}
			if (Is(Type, TEXT("EOF"))) {
				break;
			}
			if (Section == TEXT("BLOCKS") && Is(Type, TEXT("BLOCK"))) {
				ReadEntityGroups(Reader, Groups);
				FString Name;
				FVector2D BasePoint = FVector2D::ZeroVector;
				for (const FGroup& BlockGroup : Groups) {
					switch (BlockGroup.Code) {
					case 2: Name = FString(BlockGroup.Value); break;
					case 10: BasePoint.X = ToDouble(BlockGroup.Value); break;
					case 20: BasePoint.Y = ToDouble(BlockGroup.Value); break;
					default: break;
					}
				}
				// Paper space layouts are never drawn into the plan; *Model_Space is the ENTITIES section in newer files.
				// The pointer into Blocks is only used until the next BLOCK, the only place Blocks grows
				const bool bDrawn = !Name.IsEmpty() && !Name.StartsWith(TEXT("*Paper_Space"), ESearchCase::IgnoreCase);
				if (bDrawn) {
					Current = &Out.Blocks.Add(Name);
					Current->Base = BasePoint;
				} else {
					Current = nullptr;
				}
				continue;
			}
			if (Section == TEXT("BLOCKS") && Is(Type, TEXT("ENDBLK"))) {
				ReadEntityGroups(Reader, Groups);
				Current = nullptr;
				continue;
			}
			if (Current && (Section == TEXT("ENTITIES") || Section == TEXT("BLOCKS"))) {
				ParseEntity(Type, Reader, Out, *Current, Groups);
				if (Out.RawLines > SiteImport::MaxDxfSegments) {
					OutError = FString::Printf(TEXT("The drawing has more than %d lines: too large to read"), SiteImport::MaxDxfSegments);
					return false;
				}
			} else {
				ReadEntityGroups(Reader, Groups);
			}
		}
		if (Reader.IsBad()) {
			OutError = FString::Printf(TEXT("Not a DXF file that can be read (line %d isn't a group code)"), Reader.GetLine());
			return false;
		}
		if (!bSawSection) {
			OutError = TEXT("Not a DXF file (no sections)");
			return false;
		}
		return true;
	}

	// --- Expanding blocks into the drawing's lines ----------------------------------------------------------------

	/** P -> (XX x + XY y, YX x + YY y) + T */
	struct FAffine2D {
		double XX = 1.0, XY = 0.0, YX = 0.0, YY = 1.0;
		FVector2D T = FVector2D::ZeroVector;

		FVector2D Apply(const FVector2D& P) const {
			return FVector2D(XX * P.X + XY * P.Y, YX * P.X + YY * P.Y) + T;
		}

		/** This after Inner */
		FAffine2D Compose(const FAffine2D& Inner) const {
			FAffine2D Out;
			Out.XX = XX * Inner.XX + XY * Inner.YX;
			Out.XY = XX * Inner.XY + XY * Inner.YY;
			Out.YX = YX * Inner.XX + YY * Inner.YX;
			Out.YY = YX * Inner.XY + YY * Inner.YY;
			Out.T = Apply(Inner.T);
			return Out;
		}
	};

	/** Where an insert puts its block's points (one cell of its array) */
	FAffine2D InsertTransform(const FRawInsert& Insert, const FVector2D& Base, int32 Column, int32 Row) {
		double Sin, Cos;
		FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(Insert.RotationDegrees));
		FAffine2D Local;
		Local.XX = Cos * Insert.Scale.X;
		Local.XY = -Sin * Insert.Scale.Y;
		Local.YX = Sin * Insert.Scale.X;
		Local.YY = Cos * Insert.Scale.Y;
		// The array runs along the insert's turned axes
		const FVector2D ArrayOffset(Column * Insert.ColumnSpacing, Row * Insert.RowSpacing);
		const FVector2D Turned(Cos * ArrayOffset.X - Sin * ArrayOffset.Y, Sin * ArrayOffset.X + Cos * ArrayOffset.Y);
		Local.T = Insert.Position + Turned - FVector2D(Local.XX * Base.X + Local.XY * Base.Y, Local.YX * Base.X + Local.YY * Base.Y);
		if (Insert.bMirrored) {
			Local.XX = -Local.XX;
			Local.XY = -Local.XY;
			Local.T.X = -Local.T.X;
		}
		return Local;
	}

	/** Blocks nested deeper than this aren't drawn (a guard against a block that inserts itself through others) */
	constexpr int32 MaxBlockDepth = 8;

	/** Inserts expanded in all: a drawing of nested arrays could otherwise take forever without making lines */
	constexpr int64 MaxInsertExpansions = 1000000;

	bool IsFinite(const FVector2D& P) {
		return FMath::IsFinite(P.X) && FMath::IsFinite(P.Y);
	}

	struct FExpander {
		const FRawDrawing& Raw;
		FDxfDrawing& Out;
		TMap<int32, int32> FinalLayer;	// raw layer -> FDxfDrawing::Layers
		TMap<FString, int32> FinalBlock;	// block name -> FDxfDrawing::Blocks
		TArray<const FRawBlock*> Stack;
		int64 Expansions = 0;
		bool bTooLarge = false;
		int32 ZeroLayer = INDEX_NONE;

		FExpander(const FRawDrawing& InRaw, FDxfDrawing& InOut) : Raw(InRaw), Out(InOut) {
			if (const int32* Zero = Raw.LayerIndex.Find(TEXT("0"))) {
				ZeroLayer = *Zero;
			}
		}

		int32 GetFinalLayer(int32 RawLayer) {
			if (const int32* Found = FinalLayer.Find(RawLayer)) {
				return *Found;
			}
			const int32 Index = Out.Layers.Add({ Raw.LayerNames[RawLayer], 0, 0 });
			FinalLayer.Add(RawLayer, Index);
			return Index;
		}

		/** The FDxfDrawing::Blocks entry of a block inserted in model space (FString keys ignore case, as CAD does) */
		int32 GetFinalBlock(const FString& Name) {
			if (const int32* Found = FinalBlock.Find(Name)) {
				return *Found;
			}
			const int32 Index = Out.Blocks.Add({ Name, 0, 0 });
			FinalBlock.Add(Name, Index);
			return Index;
		}

		/** Blocks that drew no line (empty, or only text) aren't worth listing: dropped, and the lines' indices moved down */
		void DropEmptyBlocks() {
			TArray<int32> NewIndex;
			NewIndex.Init(INDEX_NONE, Out.Blocks.Num());
			TArray<FDxfBlock> Kept;
			for (int32 Index = 0; Index < Out.Blocks.Num(); ++Index) {
				if (Out.Blocks[Index].NumSegments > 0) {
					NewIndex[Index] = Kept.Add(Out.Blocks[Index]);
				}
			}
			for (FDxfSegment& Segment : Out.Segments) {
				if (Segment.Block != INDEX_NONE) {
					Segment.Block = NewIndex[Segment.Block];
				}
			}
			for (FDxfShape& Shape : Out.Shapes) {
				if (Shape.Block != INDEX_NONE) {
					Shape.Block = NewIndex[Shape.Block];
				}
			}
			// Inserts are kept only when they drew a line, so their block is kept too
			for (FDxfInsert& Insert : Out.Inserts) {
				Insert.Block = NewIndex[Insert.Block];
			}
			Out.Blocks = MoveTemp(Kept);
		}

		/**
		 * Keeps a model-space insert's cell that drew lines (Out.Segments from SegmentsBefore on) as an FDxfInsert: the box
		 * round them along the block's X axis as Transform turns it, and its shapes (from ShapesBefore on) pointed to it
		 */
		void AddInsert(int32 Block, int32 RawLayer, const FAffine2D& Transform, int32 SegmentsBefore, int32 ShapesBefore) {
			if (Out.Segments.Num() <= SegmentsBefore || Out.Inserts.Num() >= SiteImport::MaxDxfInserts) {
				return;
			}
			FVector2D U = FVector2D(Transform.XX, Transform.YX).GetSafeNormal();
			if (U.IsNearlyZero()) {
				U = FVector2D(1.0, 0.0);
			}
			const FVector2D V(-U.Y, U.X);
			FVector2D Min(TNumericLimits<double>::Max()), Max(TNumericLimits<double>::Lowest());
			TMap<int32, int32> LinesPerLayer;
			for (int32 Index = SegmentsBefore; Index < Out.Segments.Num(); ++Index) {
				++LinesPerLayer.FindOrAdd(Out.Segments[Index].Layer);
				for (const FVector2D& Point : { Out.Segments[Index].A, Out.Segments[Index].B }) {
					const FVector2D Local(FVector2D::DotProduct(Point, U), FVector2D::DotProduct(Point, V));
					Min = FVector2D::Min(Min, Local);
					Max = FVector2D::Max(Max, Local);
				}
			}
			FDxfInsert& Insert = Out.Inserts.AddDefaulted_GetRef();
			Insert.Block = Block;
			Insert.Layer = GetFinalLayer(RawLayer);
			Insert.LineLayer = Insert.Layer;
			int32 MostLines = 0;
			for (const TPair<int32, int32>& LayerLines : LinesPerLayer) {
				if (LayerLines.Value > MostLines) {
					MostLines = LayerLines.Value;
					Insert.LineLayer = LayerLines.Key;
				}
			}
			const FVector2D Middle = (Min + Max) * 0.5;
			Insert.Centre = U * Middle.X + V * Middle.Y;
			Insert.Size = Max - Min;
			Insert.RotationDegrees = FMath::RadiansToDegrees(FMath::Atan2(U.Y, U.X));
			// The block's Y axis turned the other way from its X than V is
			Insert.bMirrored = Transform.XX * Transform.YY - Transform.XY * Transform.YX < 0.0;
			++Out.Layers[Insert.Layer].NumInserts;
			const int32 InsertIndex = Out.Inserts.Num() - 1;
			for (int32 Index = ShapesBefore; Index < Out.Shapes.Num(); ++Index) {
				Out.Shapes[Index].Insert = InsertIndex;
			}
		}

		/**
		 * InheritedLayer: the raw layer lines on layer 0 take (the insert's), or INDEX_NONE in model space. TopBlock: the
		 * FDxfDrawing::Blocks entry of the model-space insert this is drawn by, or INDEX_NONE in model space itself
		 */
		void Expand(const FRawBlock& Block, const FAffine2D& Transform, int32 InheritedLayer, int32 TopBlock) {
			for (const FRawLine& Line : Block.Lines) {
				if (Out.Segments.Num() >= SiteImport::MaxDxfSegments) {
					bTooLarge = true;
					return;
				}
				const FVector2D A = Transform.Apply(Line.A);
				const FVector2D B = Transform.Apply(Line.B);
				if (!IsFinite(A) || !IsFinite(B)) {
					++Out.EntitiesSkipped;	// "nan", "1e999": would spoil the plan's bounds
					continue;
				}
				// The shape's length scales as this piece of it does
				const double RawLength = FVector2D::Distance(Line.A, Line.B);
				const double Length = FVector2D::Distance(A, B);
				const double ShapeLength = RawLength > 0.0 ? Line.ShapeLength * Length / RawLength : Length;
				const int32 RawLayer = (Line.Layer == ZeroLayer && InheritedLayer != INDEX_NONE) ? InheritedLayer : Line.Layer;
				const int32 Layer = GetFinalLayer(RawLayer);
				Out.Segments.Add({ A, B, Layer, ShapeLength, TopBlock });
				++Out.Layers[Layer].NumSegments;
				if (TopBlock != INDEX_NONE) {
					++Out.Blocks[TopBlock].NumSegments;
				}
			}
			for (const FRawShape& RawShape : Block.Shapes) {
				if (Out.Shapes.Num() >= SiteImport::MaxDxfShapes) {
					break;	// its lines are kept: only no slab comes from it
				}
				FDxfShape Shape;
				Shape.Points.Reserve(RawShape.Points.Num());
				bool bFinite = true;
				for (const FVector2D& Point : RawShape.Points) {
					const FVector2D Placed = Transform.Apply(Point);
					bFinite &= IsFinite(Placed);
					Shape.Points.Add(Placed);
				}
				if (!bFinite) {
					continue;	// its lines were counted as skipped above
				}
				const int32 RawLayer = (RawShape.Layer == ZeroLayer && InheritedLayer != INDEX_NONE) ? InheritedLayer : RawShape.Layer;
				Shape.Layer = GetFinalLayer(RawLayer);
				Shape.Block = TopBlock;
				++Out.Layers[Shape.Layer].NumShapes;
				Out.Shapes.Add(MoveTemp(Shape));
			}
			for (const FRawInsert& Insert : Block.Inserts) {
				const FRawBlock* Child = Raw.Blocks.Find(Insert.Block);
				if (!Child || Stack.Num() >= MaxBlockDepth || Stack.Contains(Child)) {
					continue;
				}
				const int32 ChildLayer = (Insert.Layer == ZeroLayer && InheritedLayer != INDEX_NONE) ? InheritedLayer : Insert.Layer;
				// Blocks nested in a model-space insert belong to it: a door block made of a frame block and a leaf block is one door
				const int32 ChildBlock = TopBlock != INDEX_NONE ? TopBlock : GetFinalBlock(Insert.Block);
				if (TopBlock == INDEX_NONE) {
					Out.Blocks[ChildBlock].NumInserts += Insert.Rows * Insert.Columns;
				}
				Stack.Push(Child);
				for (int32 Row = 0; Row < Insert.Rows && !bTooLarge; ++Row) {
					for (int32 Column = 0; Column < Insert.Columns && !bTooLarge; ++Column) {
						if (++Expansions > MaxInsertExpansions) {
							bTooLarge = true;
							break;
						}
						const FAffine2D CellTransform = Transform.Compose(InsertTransform(Insert, Child->Base, Column, Row));
						const int32 SegmentsBefore = Out.Segments.Num();
						const int32 ShapesBefore = Out.Shapes.Num();
						Expand(*Child, CellTransform, ChildLayer, ChildBlock);
						if (TopBlock == INDEX_NONE && !bTooLarge) {
							AddInsert(ChildBlock, ChildLayer, CellTransform, SegmentsBefore, ShapesBefore);
						}
					}
				}
				Stack.Pop();
				if (bTooLarge) {
					return;
				}
			}
		}
	};

	// --- Walls from lines: geometry -------------------------------------------------------------------------------

	/** A straight line in metres, about the origin: from A along the unit direction U for Length */
	struct FLine {
		FVector2D A;
		FVector2D U;
		double Length;
		double ShapeLength;	// FDxfSegment::ShapeLength in metres; for joined lines, the longest of theirs

		FVector2D B() const { return A + U * Length; }
		FVector2D At(double T) const { return A + U * T; }
		double Project(const FVector2D& P) const { return FVector2D::DotProduct(U, P - A); }
	};

	double Cross(const FVector2D& A, const FVector2D& B) {
		return A.X * B.Y - A.Y * B.X;
	}

	/** Left of U */
	FVector2D Perp(const FVector2D& U) {
		return FVector2D(-U.Y, U.X);
	}

	double DistanceToSegment(const FVector2D& P, const FLine& Line) {
		const double T = FMath::Clamp(Line.Project(P), 0.0, Line.Length);
		return FVector2D::Distance(P, Line.At(T));
	}

	/**
	 * Lines filed under the grid cells they pass through, to find the lines near a line or point without testing every
	 * pair. Cells are a bit larger than the search distance and lines are sampled at a quarter of it, so two lines within
	 * the distance of each other have samples in the same or touching cells.
	 */
	class FLineHash {
	public:
		explicit FLineHash(double SearchDistance) : CellSize(FMath::Max(SearchDistance, 0.05) * 1.3), Step(FMath::Max(SearchDistance, 0.05) * 0.25) {}

		void Add(int32 Index, const FVector2D& A, const FVector2D& B) {
			const double Length = FVector2D::Distance(A, B);
			const int32 Samples = FMath::Clamp(FMath::CeilToInt(Length / Step), 1, 200000);
			FIntPoint LastCell(MAX_int32, MAX_int32);
			for (int32 Sample = 0; Sample <= Samples; ++Sample) {
				const FIntPoint Cell = CellOf(FMath::Lerp(A, B, double(Sample) / Samples));
				if (Cell != LastCell) {
					TArray<int32>& Entries = Cells.FindOrAdd(Cell);
					if (Entries.IsEmpty() || Entries.Last() != Index) {
						Entries.Add(Index);
					}
					LastCell = Cell;
				}
			}
		}

		/**
		 * Every pair of lines in the same or touching cells, once each (lower index first). False, part-way, once there are
		 * more than MaxPairs: the lines are too dense to compare (wrong units, dense hatching)
		 */
		bool GetNearbyPairs(int64 MaxPairs, TArray<TPair<int32, int32>>& OutPairs) const {
			TSet<uint64> Seen;
			OutPairs.Reset();
			for (const TPair<FIntPoint, TArray<int32>>& Cell : Cells) {
				for (int32 DY = -1; DY <= 1; ++DY) {
					for (int32 DX = -1; DX <= 1; ++DX) {
						const TArray<int32>* Other = Cells.Find(Cell.Key + FIntPoint(DX, DY));
						if (!Other) {
							continue;
						}
						for (const int32 I : Cell.Value) {
							for (const int32 J : *Other) {
								if (I >= J) {
									continue;
								}
								bool bAlreadySeen = false;
								Seen.Add((uint64(uint32(I)) << 32) | uint32(J), &bAlreadySeen);
								if (!bAlreadySeen) {
									if (OutPairs.Num() >= MaxPairs) {
										return false;
									}
									OutPairs.Emplace(I, J);
								}
							}
						}
					}
				}
			}
			return true;
		}

		/** Lines in the cell of P and the ones touching it (may repeat) */
		void Query(const FVector2D& P, TArray<int32>& Out) const {
			Out.Reset();
			const FIntPoint Centre = CellOf(P);
			for (int32 DY = -1; DY <= 1; ++DY) {
				for (int32 DX = -1; DX <= 1; ++DX) {
					if (const TArray<int32>* Entries = Cells.Find(Centre + FIntPoint(DX, DY))) {
						Out.Append(*Entries);
					}
				}
			}
		}

	private:
		FIntPoint CellOf(const FVector2D& P) const {
			return FIntPoint(int32(FMath::Clamp(FMath::FloorToDouble(P.X / CellSize), -1e9, 1e9)),
				int32(FMath::Clamp(FMath::FloorToDouble(P.Y / CellSize), -1e9, 1e9)));
		}

		double CellSize;
		double Step;
		TMap<FIntPoint, TArray<int32>> Cells;
	};

	/** Collinear pieces closer than this (across and between their ends) are one line: polylines split walls at every vertex */
	constexpr double JoinTolerance = 0.002;
	const double JoinSin = FMath::Sin(FMath::DegreesToRadians(0.5));

	/** A group of touching collinear pieces bigger than this is left as it is (checking it against itself would be slow) */
	constexpr int32 MaxJoinGroup = 2000;

	/** Lines at most this many degrees apart can be the two faces of one wall */
	const double PairSin = FMath::Sin(FMath::DegreesToRadians(2.0));

	/** Two lines closer than this are drawn on top of each other, not a wall's two faces */
	constexpr double MinPairGap = 0.02;

	/** Two faces must run side by side at least this long to be a wall */
	constexpr double MinPairOverlap = 0.05;

	/** How near the end of a short leftover piece must be to another line for it to be a corner (taken into the wall beside it) */
	constexpr double CornerTolerance = 0.02;

	/** Slack on a paired wall's box when dropping its end caps */
	constexpr double CapTolerance = 0.02;

	/** A wall being built: along its centre line from Origin + U * T0 to Origin + U * T1, Thickness across */
	struct FBuildBox {
		FVector2D Origin;
		FVector2D U;
		double T0;
		double T1;
		double Thickness;

		void Cover(const FVector2D& P) {
			const double T = FVector2D::DotProduct(U, P - Origin);
			T0 = FMath::Min(T0, T);
			T1 = FMath::Max(T1, T);
		}

		bool Contains(const FVector2D& P, double Slack) const {
			const FVector2D Offset = P - Origin;
			const double Along = FVector2D::DotProduct(U, Offset);
			const double Across = FVector2D::DotProduct(Perp(U), Offset);
			return Along >= T0 - Slack && Along <= T1 + Slack && FMath::Abs(Across) <= Thickness * 0.5 + Slack;
		}
	};

	/** Part of a line taken by a wall: from T0 to T1 along it, by Boxes[Box] */
	struct FClaim {
		double T0;
		double T1;
		int32 Box;
	};

	/** Per line: the parts no wall has taken yet ([T0, T1] along it, sorted, disjoint), and the parts walls took */
	struct FLineCoverage {
		TArray<TArray<FVector2D>> Free;
		TArray<TArray<FClaim>> Claims;

		explicit FLineCoverage(const TArray<FLine>& Lines) {
			Free.SetNum(Lines.Num());
			Claims.SetNum(Lines.Num());
			for (int32 Index = 0; Index < Lines.Num(); ++Index) {
				Free[Index].Emplace(0.0, Lines[Index].Length);
			}
		}

		void Claim(int32 Line, double T0, double T1, int32 Box) {
			constexpr double Sliver = 1e-4;
			TArray<FVector2D> Left;
			for (const FVector2D& Interval : Free[Line]) {
				if (T1 <= Interval.X || T0 >= Interval.Y) {
					Left.Add(Interval);
					continue;
				}
				if (T0 - Interval.X > Sliver) {
					Left.Emplace(Interval.X, T0);
				}
				if (Interval.Y - T1 > Sliver) {
					Left.Emplace(T1, Interval.Y);
				}
			}
			Free[Line] = MoveTemp(Left);
			Claims[Line].Add({ T0, T1, Box });
		}

		/** The claim on Line ending at T (the one before a free part starting there) */
		const FClaim* ClaimEndingAt(int32 Line, double T) const {
			return Claims[Line].FindByPredicate([T](const FClaim& Claim) { return FMath::Abs(Claim.T1 - T) < 1e-3; });
		}

		/** The claim on Line starting at T (the one after a free part ending there) */
		const FClaim* ClaimStartingAt(int32 Line, double T) const {
			return Claims[Line].FindByPredicate([T](const FClaim& Claim) { return FMath::Abs(Claim.T0 - T) < 1e-3; });
		}
	};

	/** Two lines that may be a wall's two faces: Gap is J's offset from I, positive on I's left */
	struct FPairCandidate {
		int32 I;
		int32 J;
		double Gap;
	};

	/**
	 * J's offset from I's line (positive on I's left) at both ends of [T0, T1] along I, and their mean in OutGap. False if
	 * either end is closer than MinPairGap or further than MaxGap, or they're on opposite sides: lines a few degrees apart
	 * are only a wall's two faces where they're really that far apart
	 */
	bool GetPairGap(const FLine& I, const FLine& J, double T0, double T1, double MaxGap, double& OutGap) {
		const FVector2D Normal = Perp(I.U);
		auto OffsetAt = [&](double T) {
			const FVector2D OnJ = J.At(J.Project(I.At(T)));
			return FVector2D::DotProduct(Normal, OnJ - I.A);
		};
		const double Start = OffsetAt(T0);
		const double End = OffsetAt(T1);
		const auto InRange = [MaxGap](double Offset) { return FMath::Abs(Offset) >= MinPairGap && FMath::Abs(Offset) <= MaxGap; };
		if (Start * End <= 0.0 || !InRange(Start) || !InRange(End)) {
			return false;
		}
		OutGap = 0.5 * (Start + End);
		return true;
	}

	/** Where J lies along I: [Min, Max] of its ends projected on I */
	FVector2D ProjectOnto(const FLine& I, const FLine& J) {
		const double J0 = I.Project(J.A);
		const double J1 = I.Project(J.B());
		return FVector2D(FMath::Min(J0, J1), FMath::Max(J0, J1));
	}

	// --- Walls from lines: the stages of BuildWallsFromDxf ---------------------------------------------------------

	/** Liang-Barsky: clips the segment to Box; false if nothing of it is inside */
	bool ClipToBox(FVector2D& A, FVector2D& B, const FBox2D& Box) {
		double T0 = 0.0, T1 = 1.0;
		const FVector2D D = B - A;
		const double P[4] = { -D.X, D.X, -D.Y, D.Y };
		const double Q[4] = { A.X - Box.Min.X, Box.Max.X - A.X, A.Y - Box.Min.Y, Box.Max.Y - A.Y };
		for (int32 Edge = 0; Edge < 4; ++Edge) {
			if (FMath::IsNearlyZero(P[Edge])) {
				if (Q[Edge] < 0.0) {
					return false;
				}
				continue;
			}
			const double T = Q[Edge] / P[Edge];
			if (P[Edge] < 0.0) {
				T0 = FMath::Max(T0, T);
			} else {
				T1 = FMath::Min(T1, T);
			}
			if (T0 > T1) {
				return false;
			}
		}
		const FVector2D Start = A + D * T0;
		B = A + D * T1;
		A = Start;
		return true;
	}

	/**
	 * What counts of a drawing: lines and shapes on the layers of one role (walls unless told otherwise), not drawn by an
	 * excluded block, and for lines their part inside the keep area. The one place the rule is (SiteImport::IsWallSegment,
	 * the plan's box, the walls, the picture on the floor, the slabs all use it); layers and blocks are flags looked up once
	 * per conversion, not by name per line
	 */
	struct FLayerFilter {
		TArray<bool> LayerFlags;
		TArray<bool> ExcludedBlockFlags;
		FBox2D KeepArea;	// not valid: no cut

		/** bWithKeepArea false: whole lines (the picture on the floor still shows what the keep area leaves out) */
		FLayerFilter(const FDxfDrawing& Drawing, const FDxfSettings& Settings, bool bWithKeepArea = true, EDxfLayerRole Role = EDxfLayerRole::Walls)
			: KeepArea(bWithKeepArea ? Settings.KeepArea : FBox2D(ForceInit)) {
			LayerFlags.SetNumZeroed(Drawing.Layers.Num());
			for (int32 Layer = 0; Layer < Drawing.Layers.Num(); ++Layer) {
				const FString& Name = Drawing.Layers[Layer].Name;
				LayerFlags[Layer] = Role == EDxfLayerRole::Walls ? SiteImport::IsWallLayer(Settings, Name) : SiteImport::GetLayerRole(Settings, Name) == Role;
			}
			ExcludedBlockFlags.SetNumZeroed(Drawing.Blocks.Num());
			for (int32 Block = 0; Block < Drawing.Blocks.Num(); ++Block) {
				ExcludedBlockFlags[Block] = SiteImport::IsExcludedBlock(Settings, Drawing.Blocks[Block].Name);
			}
		}

		/** On one of the layers and not drawn by an excluded block (the keep area isn't looked at) */
		bool IsKept(int32 Layer, int32 Block) const {
			return LayerFlags.IsValidIndex(Layer) && LayerFlags[Layer] && !(ExcludedBlockFlags.IsValidIndex(Block) && ExcludedBlockFlags[Block]);
		}

		bool HasAnyLayer() const {
			return LayerFlags.Contains(true);
		}

		bool IsWall(const FDxfSegment& Segment) const {
			return IsKept(Segment.Layer, Segment.Block);
		}

		/** The part of a wall line inside the keep area (all of it without one) in OutA, OutB; false if it isn't a wall line or lies outside */
		bool GetKeptPart(const FDxfSegment& Segment, FVector2D& OutA, FVector2D& OutB) const {
			OutA = Segment.A;
			OutB = Segment.B;
			return IsWall(Segment) && (!KeepArea.bIsValid || ClipToBox(OutA, OutB, KeepArea));
		}
	};

	/**
	 * 1. The wall lines, cut to the keep area, in metres about the origin (only lines of no length dropped: short ones go
	 * after joining; a line cut by the keep area keeps its shape's length)
	 */
	TArray<FLine> GatherWallLines(const FDxfDrawing& Drawing, const FDxfSettings& Settings, const FVector2D& Origin, double MetresPerUnit, EDxfLayerRole Role) {
		const FLayerFilter Filter(Drawing, Settings, true, Role);
		TArray<FLine> Lines;
		for (const FDxfSegment& Segment : Drawing.Segments) {
			FVector2D SegmentA, SegmentB;
			if (!Filter.GetKeptPart(Segment, SegmentA, SegmentB)) {
				continue;
			}
			const FVector2D A = (SegmentA - Origin) * MetresPerUnit;
			const FVector2D B = (SegmentB - Origin) * MetresPerUnit;
			const double Length = FVector2D::Distance(A, B);
			if (Length > 1e-6) {
				Lines.Add({ A, (B - A) / Length, Length, Segment.ShapeLength * MetresPerUnit });
			}
		}
		return Lines;
	}

	/**
	 * The members of one group of touching collinear pieces as straight lines: the longest is the reference, the members
	 * lying on its line (both ends within JoinTolerance, at most 0.5 degrees off) become one line per stretch they cover
	 * without a gap, and the rest go round again. So a curve drawn in fine pieces, which touch two by two, stays a curve.
	 */
	void JoinStraightRuns(const TArray<FLine>& Lines, TArray<int32> Remaining, TArray<FLine>& Out) {
		while (!Remaining.IsEmpty()) {
			if (Remaining.Num() > MaxJoinGroup) {
				for (const int32 Index : Remaining) {
					Out.Add(Lines[Index]);
				}
				return;
			}
			int32 Reference = Remaining[0];
			for (const int32 Index : Remaining) {
				if (Lines[Index].Length > Lines[Reference].Length) {
					Reference = Index;
				}
			}
			const FLine& Ref = Lines[Reference];
			const FVector2D Normal = Perp(Ref.U);
			struct FSpan {
				double T0;
				double T1;
				double ShapeLength;
			};
			TArray<FSpan> OnLine;
			TArray<int32> Others;
			for (const int32 Index : Remaining) {
				const FLine& Line = Lines[Index];
				const bool bOnLine = FMath::Abs(Cross(Ref.U, Line.U)) <= JoinSin
					&& FMath::Abs(FVector2D::DotProduct(Normal, Line.A - Ref.A)) <= JoinTolerance
					&& FMath::Abs(FVector2D::DotProduct(Normal, Line.B() - Ref.A)) <= JoinTolerance;
				if (bOnLine) {
					const FVector2D Span = ProjectOnto(Ref, Line);
					OnLine.Add({ Span.X, Span.Y, Line.ShapeLength });
				} else {
					Others.Add(Index);
				}
			}
			OnLine.Sort([](const FSpan& L, const FSpan& R) { return L.T0 < R.T0; });
			FSpan Run = OnLine[0];
			for (int32 Index = 1; Index <= OnLine.Num(); ++Index) {
				if (Index < OnLine.Num() && OnLine[Index].T0 <= Run.T1 + JoinTolerance) {
					Run.T1 = FMath::Max(Run.T1, OnLine[Index].T1);
					Run.ShapeLength = FMath::Max(Run.ShapeLength, OnLine[Index].ShapeLength);
					continue;
				}
				Out.Add({ Ref.At(Run.T0), Ref.U, Run.T1 - Run.T0, Run.ShapeLength });
				if (Index < OnLine.Num()) {
					Run = OnLine[Index];
				}
			}
			Remaining = MoveTemp(Others);
		}
	}

	int32 FindRoot(TArray<int32>& Parents, int32 Index) {
		while (Parents[Index] != Index) {
			Parents[Index] = Parents[Parents[Index]];
			Index = Parents[Index];
		}
		return Index;
	}

	/** 2. Joins collinear pieces that touch or overlap (polylines split walls at every vertex; some lines are drawn twice). False if too dense */
	bool JoinCollinear(TArray<FLine>& Lines) {
		FLineHash Hash(CornerTolerance);	// joining only looks millimetres away
		for (int32 Index = 0; Index < Lines.Num(); ++Index) {
			Hash.Add(Index, Lines[Index].A, Lines[Index].B());
		}
		TArray<TPair<int32, int32>> Pairs;
		if (!Hash.GetNearbyPairs(SiteImport::MaxDxfLinePairs, Pairs)) {
			return false;
		}
		TArray<int32> Parents;
		Parents.SetNumUninitialized(Lines.Num());
		for (int32 Index = 0; Index < Lines.Num(); ++Index) {
			Parents[Index] = Index;
		}
		for (const TPair<int32, int32>& Pair : Pairs) {
			const FLine& I = Lines[Pair.Key];
			const FLine& J = Lines[Pair.Value];
			if (FMath::Abs(Cross(I.U, J.U)) > JoinSin) {
				continue;
			}
			const FVector2D Normal = Perp(I.U);
			if (FMath::Abs(FVector2D::DotProduct(Normal, J.A - I.A)) > JoinTolerance || FMath::Abs(FVector2D::DotProduct(Normal, J.B() - I.A)) > JoinTolerance) {
				continue;
			}
			const FVector2D Span = ProjectOnto(I, J);
			if (Span.X > I.Length + JoinTolerance || Span.Y < -JoinTolerance) {
				continue;
			}
			Parents[FindRoot(Parents, Pair.Key)] = FindRoot(Parents, Pair.Value);
		}

		// Touching two by two isn't enough (a finely drawn curve does): each group is checked against one straight line
		TMap<int32, TArray<int32>> Groups;
		for (int32 Index = 0; Index < Lines.Num(); ++Index) {
			Groups.FindOrAdd(FindRoot(Parents, Index)).Add(Index);
		}
		TArray<FLine> Joined;
		Joined.Reserve(Groups.Num());
		for (TPair<int32, TArray<int32>>& Group : Groups) {
			if (Group.Value.Num() == 1) {
				Joined.Add(Lines[Group.Value[0]]);
			} else {
				JoinStraightRuns(Lines, MoveTemp(Group.Value), Joined);
			}
		}
		Lines = MoveTemp(Joined);
		return true;
	}

	/** 3. Drops lines shorter than MinLength, unless part of a longer shape (a small round column's outline, a curve) */
	void DropShortLines(TArray<FLine>& Lines, double MinLength) {
		Lines.RemoveAll([MinLength](const FLine& Line) { return Line.Length < MinLength && Line.ShapeLength < MinLength; });
	}

	/** 4a. Pairs of lines that may be one wall's two faces, closest first. False if too dense */
	bool FindPairCandidates(const TArray<FLine>& Lines, const FLineHash& Hash, double MaxPairGap, TArray<FPairCandidate>& OutCandidates) {
		OutCandidates.Reset();
		if (MaxPairGap < MinPairGap) {
			return true;
		}
		TArray<TPair<int32, int32>> Pairs;
		if (!Hash.GetNearbyPairs(SiteImport::MaxDxfLinePairs, Pairs)) {
			return false;
		}
		for (const TPair<int32, int32>& Pair : Pairs) {
			const FLine& I = Lines[Pair.Key];
			const FLine& J = Lines[Pair.Value];
			if (FMath::Abs(Cross(I.U, J.U)) > PairSin) {
				continue;
			}
			const FVector2D Span = ProjectOnto(I, J);
			const double T0 = FMath::Max(0.0, Span.X);
			const double T1 = FMath::Min(I.Length, Span.Y);
			double Gap;
			if (T1 - T0 >= MinPairOverlap && GetPairGap(I, J, T0, T1, MaxPairGap, Gap)) {
				OutCandidates.Add({ Pair.Key, Pair.Value, Gap });
			}
		}
		OutCandidates.Sort([](const FPairCandidate& L, const FPairCandidate& R) { return FMath::Abs(L.Gap) < FMath::Abs(R.Gap); });
		return true;
	}

	/**
	 * 4b. Makes a wall wherever a candidate's two lines still both have free parts side by side: from the middle between
	 * them at one end of the overlap to the middle at the other, as thick as they're apart there on average
	 */
	TArray<FBuildBox> ClaimPairs(const TArray<FPairCandidate>& Candidates, const TArray<FLine>& Lines, double MaxPairGap, FLineCoverage& Coverage) {
		TArray<FBuildBox> Boxes;
		TArray<FVector2D> Overlaps;
		for (const FPairCandidate& Candidate : Candidates) {
			const FLine& I = Lines[Candidate.I];
			const FLine& J = Lines[Candidate.J];
			// J's free parts seen along I, where I is free too
			Overlaps.Reset();
			for (const FVector2D& JFree : Coverage.Free[Candidate.J]) {
				const double S0 = I.Project(J.At(JFree.X));
				const double S1 = I.Project(J.At(JFree.Y));
				for (const FVector2D& IFree : Coverage.Free[Candidate.I]) {
					const double T0 = FMath::Max(IFree.X, FMath::Min(S0, S1));
					const double T1 = FMath::Min(IFree.Y, FMath::Max(S0, S1));
					if (T1 - T0 >= MinPairOverlap) {
						Overlaps.Emplace(T0, T1);
					}
				}
			}
			for (const FVector2D& Overlap : Overlaps) {
				double Gap;
				if (!GetPairGap(I, J, Overlap.X, Overlap.Y, MaxPairGap, Gap)) {
					continue;
				}
				const double S0 = J.Project(I.At(Overlap.X));
				const double S1 = J.Project(I.At(Overlap.Y));
				const FVector2D Start = (I.At(Overlap.X) + J.At(S0)) * 0.5;
				const FVector2D End = (I.At(Overlap.Y) + J.At(S1)) * 0.5;
				const double Length = FVector2D::Distance(Start, End);
				if (Length < 1e-6) {
					continue;
				}
				const int32 Box = Boxes.Add({ Start, (End - Start) / Length, 0.0, Length, FMath::Abs(Gap) });
				Coverage.Claim(Candidate.I, Overlap.X, Overlap.Y, Box);
				Coverage.Claim(Candidate.J, FMath::Min(S0, S1), FMath::Max(S0, S1), Box);
			}
		}
		return Boxes;
	}

	/**
	 * 4c. Short free parts (at most MaxPairGap) between two walls on the same line (a T-junction: the outer face runs on
	 * where the side wall meets the inner one) or from a wall to another line (a corner: the outer face is longer than the
	 * inner one by the other wall's thickness) go into the wall beside them, closing junctions and corners
	 */
	void AbsorbShortLeftovers(const TArray<FLine>& Lines, const FLineHash& Hash, double MaxPairGap, FLineCoverage& Coverage, TArray<FBuildBox>& Boxes) {
		TArray<int32> Nearby;
		auto TouchesOtherLine = [&](const FVector2D& P, int32 Self) {
			Hash.Query(P, Nearby);
			return Nearby.ContainsByPredicate([&](int32 Other) { return Other != Self && DistanceToSegment(P, Lines[Other]) <= CornerTolerance; });
		};
		for (int32 Index = 0; Index < Lines.Num(); ++Index) {
			const FLine& Line = Lines[Index];
			TArray<FVector2D> Kept;
			for (const FVector2D& Part : Coverage.Free[Index]) {
				if (Part.Y - Part.X > MaxPairGap + CornerTolerance) {
					Kept.Add(Part);
					continue;
				}
				const FClaim* Before = Coverage.ClaimEndingAt(Index, Part.X);
				const FClaim* After = Coverage.ClaimStartingAt(Index, Part.Y);
				const bool bJunction = Before && After;
				const bool bCorner = (Before && TouchesOtherLine(Line.At(Part.Y), Index)) || (After && TouchesOtherLine(Line.At(Part.X), Index));
				if (bJunction || bCorner) {
					FBuildBox& Box = Boxes[(Before ? Before : After)->Box];
					Box.Cover(Line.At(Part.X));
					Box.Cover(Line.At(Part.Y));
				} else {
					Kept.Add(Part);
				}
			}
			Coverage.Free[Index] = MoveTemp(Kept);
		}
	}

	/** The box as a wall: world axes (the plan's up is +X, its right +Y), metres */
	FWallBox ToWall(const FVector2D& Centre, const FVector2D& U, double Length, double Thickness, double Height, double MinThickness) {
		FWallBox Wall;
		Wall.BottomCentre = FVector(Centre.Y, Centre.X, 0.0);
		Wall.Size = FVector(FMath::Max(Length, MinThickness), FMath::Max(Thickness, MinThickness), Height);
		// The direction on world axes is (X = U.Y, Y = U.X); a wall is the same turned half a turn
		double Yaw = FMath::RadiansToDegrees(FMath::Atan2(U.X, U.Y));
		if (Yaw > 90.0) {
			Yaw -= 180.0;
		} else if (Yaw <= -90.0) {
			Yaw += 180.0;
		}
		Wall.Yaw = Yaw;
		return Wall;
	}

	/**
	 * 5. The walls: one per paired box, then one per free part left (SingleLineThickness thick, half that longer at each
	 * end so single-line corners close), except end caps lying inside a paired box. False once over MaxWalls
	 */
	bool EmitWalls(const TArray<FLine>& Lines, const FLineCoverage& Coverage, const TArray<FBuildBox>& Boxes, const FDxfSettings& Settings,
		double SearchDistance, int32 MaxWalls, double MinWallThickness, FDxfResult& Result) {
		auto AddWall = [&](FWallBox&& Wall) {
			if (Result.Walls.Num() <= MaxWalls) {
				Result.Walls.Add(MoveTemp(Wall));
			}
			Result.bTooManyWalls = Result.Walls.Num() > MaxWalls;
			return !Result.bTooManyWalls;
		};
		FLineHash BoxHash(SearchDistance);
		for (int32 Index = 0; Index < Boxes.Num(); ++Index) {
			const FBuildBox& Box = Boxes[Index];
			BoxHash.Add(Index, Box.Origin + Box.U * Box.T0, Box.Origin + Box.U * Box.T1);
			const FVector2D Middle = Box.Origin + Box.U * ((Box.T0 + Box.T1) * 0.5);
			if (!AddWall(ToWall(Middle, Box.U, Box.T1 - Box.T0, Box.Thickness, Settings.WallHeight, MinWallThickness))) {
				return false;
			}
			++Result.PairedWalls;
		}

		const double Thickness = Settings.SingleLineThickness;
		TArray<int32> Nearby;
		for (int32 Index = 0; Index < Lines.Num(); ++Index) {
			const FLine& Line = Lines[Index];
			for (const FVector2D& Part : Coverage.Free[Index]) {
				const double Length = Part.Y - Part.X;
				// A whole line was already judged by DropShortLines (a short piece of a long shape stays); a part of one
				// shorter than that is a sliver left between walls
				const bool bWholeLine = Part.X <= 1e-6 && Part.Y >= Line.Length - 1e-6;
				if (!bWholeLine && Length < Settings.MinSegmentLength) {
					continue;
				}
				const FVector2D Start = Line.At(Part.X);
				const FVector2D End = Line.At(Part.Y);
				BoxHash.Query(Start, Nearby);
				const bool bCap = Nearby.ContainsByPredicate([&](int32 Box) { return Boxes[Box].Contains(Start, CapTolerance) && Boxes[Box].Contains(End, CapTolerance); });
				if (bCap) {
					continue;
				}
				if (!AddWall(ToWall((Start + End) * 0.5, Line.U, Length + Thickness, Thickness, Settings.WallHeight, MinWallThickness))) {
					return false;
				}
				++Result.SingleLineWalls;
			}
		}
		return true;
	}

	// --- The drawing as a picture ---------------------------------------------------------------------------------

	/** Draws the line in Value where it's darker than what's there; Thick: 2 x 2 pixels a step */
	void DrawLine(FGrayImage& Image, FVector2D A, FVector2D B, uint8 Value, bool bThick) {
		if (!ClipToBox(A, B, FBox2D(FVector2D::ZeroVector, FVector2D(Image.Width, Image.Height)))) {
			return;
		}
		const int32 Steps = FMath::Max(1, FMath::CeilToInt(FMath::Max(FMath::Abs(B.X - A.X), FMath::Abs(B.Y - A.Y))));
		const int32 Size = bThick ? 2 : 1;
		for (int32 Step = 0; Step <= Steps; ++Step) {
			const FVector2D P = FMath::Lerp(A, B, double(Step) / Steps);
			const int32 X = FMath::FloorToInt(P.X) - (bThick ? 1 : 0);
			const int32 Y = FMath::FloorToInt(P.Y) - (bThick ? 1 : 0);
			for (int32 DY = 0; DY < Size; ++DY) {
				for (int32 DX = 0; DX < Size; ++DX) {
					const int32 PX = X + DX;
					const int32 PY = Y + DY;
					if (PX >= 0 && PY >= 0 && PX < Image.Width && PY < Image.Height) {
						uint8& Pixel = Image.Pixels[PY * Image.Width + PX];
						Pixel = FMath::Min(Pixel, Value);
					}
				}
			}
		}
	}
}

namespace {
	/** Two layer names are the same layer: case ignored, as in CAD, and spaces round them */
	bool IsSameLayerName(const FString& A, const FString& B) {
		return A.TrimStartAndEnd().Equals(B.TrimStartAndEnd(), ESearchCase::IgnoreCase);
	}

	bool ContainsLayerName(const TArray<FString>& Names, const FString& Layer) {
		return Names.ContainsByPredicate([&Layer](const FString& Name) { return IsSameLayerName(Name, Layer); });
	}

	FDxfLayerRole* FindLayerRole(TArray<FDxfLayerRole>& Roles, const FString& Layer) {
		return Roles.FindByPredicate([&Layer](const FDxfLayerRole& Role) { return IsSameLayerName(Role.Layer, Layer); });
	}

	TArray<FString> GetRoleLayers(const TArray<FDxfLayerRole>& Roles, EDxfLayerRole Wanted) {
		TArray<FString> Layers;
		for (const FDxfLayerRole& Role : Roles) {
			if (Role.Role == Wanted) {
				Layers.Add(Role.Layer);
			}
		}
		return Layers;
	}

	/** WallLayers kept in step with the Walls roles: every change of roles ends with this */
	void MakeWallLayersFromRoles(FDxfSettings& Settings) {
		Settings.WallLayers = GetRoleLayers(Settings.LayerRoles, EDxfLayerRole::Walls);
	}

	bool IsKnownLayerRole(EDxfLayerRole Role) {
		for (const EDxfLayerRole Known : SiteImport::AllLayerRoles) {
			if (Known == Role) {
				return true;
			}
		}
		return false;
	}
}

void FDxfSettings::Sanitize() {
	if (Units >= 0 && !FindUnit(Units)) {
		Units = -1;
	}
	if (!IsFinite(Origin)) {
		Origin = FVector2D::ZeroVector;
		bHasOrigin = false;
	}
	if (bUseDrawingOrigin) {
		Origin = FVector2D::ZeroVector;
		bHasOrigin = true;
	}
	// An unreadable or empty keep area is none (everywhere)
	if (!SiteImport::IsUsableArea(KeepArea)) {
		KeepArea = FBox2D(ForceInit);
	}
	SiteImport::SanitizeImportAreas(Areas, ImportArea, KeepArea);
	if (bHasLayerRoles) {
		// One role per layer, the last given, names trimmed; an unknown value read from a file (a newer build's role) ignored
		TArray<FDxfLayerRole> Kept;
		for (int32 Index = LayerRoles.Num() - 1; Index >= 0; --Index) {
			FDxfLayerRole Role = LayerRoles[Index];
			Role.Layer.TrimStartAndEndInline();
			if (!IsKnownLayerRole(Role.Role)) {
				Role.Role = EDxfLayerRole::Ignore;
			}
			if (!Role.Layer.IsEmpty() && !FindLayerRole(Kept, Role.Layer)) {
				Kept.Insert(MoveTemp(Role), 0);
			}
		}
		LayerRoles = MoveTemp(Kept);
		// WallLayers that no longer match the Walls roles were set straight (code from before roles; SetLayerRole and
		// InitLayerRoles keep them in step), so they win: their layers become Walls, the other Walls layers Ignore
		const TArray<FString> RoleWalls = GetRoleLayers(LayerRoles, EDxfLayerRole::Walls);
		const bool bInStep = RoleWalls.Num() == WallLayers.Num() && !WallLayers.ContainsByPredicate([&RoleWalls](const FString& Wall) { return !ContainsLayerName(RoleWalls, Wall); });
		if (!bInStep) {
			for (FDxfLayerRole& Role : LayerRoles) {
				if (ContainsLayerName(WallLayers, Role.Layer)) {
					Role.Role = EDxfLayerRole::Walls;
				} else if (Role.Role == EDxfLayerRole::Walls) {
					Role.Role = EDxfLayerRole::Ignore;
				}
			}
			for (const FString& Wall : WallLayers) {
				const FString Trimmed = Wall.TrimStartAndEnd();
				if (!Trimmed.IsEmpty() && !FindLayerRole(LayerRoles, Trimmed)) {
					LayerRoles.Add({ Trimmed, EDxfLayerRole::Walls });
				}
			}
		}
		MakeWallLayersFromRoles(*this);
	}
	MaxPairGap = FMath::Clamp(MaxPairGap, 0.0, 10.0);
	SingleLineThickness = FMath::Clamp(SingleLineThickness, 0.01, 10.0);
	MinSegmentLength = FMath::Clamp(MinSegmentLength, 0.0, 10.0);
	WallHeight = FMath::Clamp(WallHeight, 0.05, 100.0);
	BarrierHeight = FMath::Clamp(BarrierHeight, 0.05, 100.0);
	BoxHeight = FMath::Clamp(BoxHeight, 0.05, 100.0);
	TopFloorPillarHeight = FMath::Clamp(TopFloorPillarHeight, 0.05, 100.0);
	TopFloorEscalatorRise = FMath::Clamp(TopFloorEscalatorRise, 0.05, 100.0);
}

namespace SiteImport {
	bool IsDxfFile(const FString& Path) {
		return FPaths::GetExtension(Path).Equals(TEXT("dxf"), ESearchCase::IgnoreCase);
	}

	TArray<int32> GetSupportedUnits() {
		TArray<int32> Codes;
		for (const FDxfUnit& Unit : KnownUnits) {
			Codes.Add(Unit.Code);
		}
		return Codes;
	}

	double GetMetresPerUnit(int32 InsUnits) {
		const FDxfUnit* Unit = FindUnit(InsUnits);
		return Unit ? Unit->MetresPerUnit : 0.001;
	}

	FString GetUnitsName(int32 InsUnits) {
		if (const FDxfUnit* Unit = FindUnit(InsUnits)) {
			return Unit->Name;
		}
		return InsUnits == 0 ? FString(TEXT("none given, read as mm")) : FString::Printf(TEXT("unit %d, read as mm"), InsUnits);
	}

	int32 GetEffectiveUnits(const FDxfDrawing& Drawing, const FDxfSettings& Settings) {
		return Settings.Units >= 0 ? Settings.Units : Drawing.FileUnits;
	}

	bool ParseDxf(const FString& Text, FDxfDrawing& OutDrawing, FString& OutError) {
		OutDrawing = FDxfDrawing();
		FRawDrawing Raw;
		if (!ParseRaw(Text, Raw, OutError)) {
			return false;
		}
		FExpander Expander(Raw, OutDrawing);
		Expander.Expand(Raw.Model, FAffine2D(), INDEX_NONE, INDEX_NONE);
		if (Expander.bTooLarge) {
			OutDrawing = FDxfDrawing();
			OutError = FString::Printf(TEXT("The drawing has more than %d lines once its blocks are drawn: too large to read"), MaxDxfSegments);
			return false;
		}
		Expander.DropEmptyBlocks();
		OutDrawing.FileUnits = Raw.Units;
		OutDrawing.EntitiesSkipped += Raw.EntitiesSkipped;
		OutDrawing.Texts = MoveTemp(Raw.Texts);
		OutDrawing.Attributes = MoveTemp(Raw.Attributes);
		// A text's layer is listed too, with its texts counted: a labels layer may have no lines
		for (const FDxfText& DrawingText : OutDrawing.Texts) {
			FDxfLayer* Layer = OutDrawing.Layers.FindByPredicate([&DrawingText](const FDxfLayer& Existing) {
				return Existing.Name.Equals(DrawingText.Layer, ESearchCase::IgnoreCase);
			});
			if (!Layer) {
				Layer = &OutDrawing.Layers.Add_GetRef({ DrawingText.Layer, 0, 0 });
			}
			++Layer->NumTexts;
		}
		return true;
	}

	bool LoadDxf(const FString& Path, FDxfDrawing& OutDrawing, FString& OutError) {
		OutDrawing = FDxfDrawing();
		if (!CheckFloorplanFile(Path, OutError)) {
			return false;
		}
		const FString Name = FPaths::GetCleanFilename(Path);
		if (!IsDxfFile(Path)) {
			OutError = FString::Printf(TEXT("%s isn't a DXF drawing"), *Name);
			return false;
		}
		const int64 Size = IFileManager::Get().FileSize(*Path);
		if (Size < 0) {
			OutError = FString::Printf(TEXT("Couldn't read %s"), *Name);
			return false;
		}
		if (Size > MaxDxfFileBytes) {
			OutError = FString::Printf(TEXT("%s is too large (%lld MB; at most %lld MB)"), *Name, Size / (1024 * 1024), MaxDxfFileBytes / (1024 * 1024));
			return false;
		}
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path)) {
			OutError = FString::Printf(TEXT("Couldn't read %s"), *Name);
			return false;
		}
		if (Text.StartsWith(TEXT("AutoCAD Binary DXF"))) {
			OutError = TEXT("Binary DXF can't be read: save it as ASCII DXF (Save As > DXF, ASCII) and open that");
			return false;
		}
		if (!ParseDxf(Text, OutDrawing, OutError)) {
			return false;
		}
		if (OutDrawing.IsEmpty()) {
			OutError = FString::Printf(TEXT("%s has no lines in model space"), *Name);
			return false;
		}
		return true;
	}

	bool IsWallLayer(const FDxfSettings& Settings, const FString& Layer) {
		return Settings.WallLayers.ContainsByPredicate([&Layer](const FString& Wall) { return Wall.Equals(Layer, ESearchCase::IgnoreCase); });
	}

	TArray<FString> GuessWallLayers(const FDxfDrawing& Drawing) {
		// Layers with lines only: a layer of wall tags (A-WALL-IDEN) has none
		TArray<FString> Walls;
		for (const FDxfLayer& Layer : Drawing.Layers) {
			if (Layer.NumSegments > 0 && Layer.Name.Contains(TEXT("WALL"), ESearchCase::IgnoreCase)) {
				Walls.Add(Layer.Name);
			}
		}
		if (Walls.IsEmpty()) {
			// Every layer with lines (not one of texts only)
			for (const FDxfLayer& Layer : Drawing.Layers) {
				if (Layer.NumSegments > 0) {
					Walls.Add(Layer.Name);
				}
			}
		}
		return Walls;
	}

	EDxfLayerRole GetLayerRole(const FDxfSettings& Settings, const FString& Layer) {
		if (!Settings.bHasLayerRoles) {
			return IsWallLayer(Settings, Layer) ? EDxfLayerRole::Walls : EDxfLayerRole::Ignore;
		}
		const FDxfLayerRole* Found = Settings.LayerRoles.FindByPredicate([&Layer](const FDxfLayerRole& Role) { return IsSameLayerName(Role.Layer, Layer); });
		return Found ? Found->Role : EDxfLayerRole::Ignore;
	}

	void SetLayerRole(FDxfSettings& Settings, const FString& Layer, EDxfLayerRole Role) {
		if (!Settings.bHasLayerRoles) {
			// From WallLayers, so turning roles on changes nothing else
			Settings.LayerRoles.Reset();
			for (const FString& Wall : Settings.WallLayers) {
				Settings.LayerRoles.Add({ Wall.TrimStartAndEnd(), EDxfLayerRole::Walls });
			}
			Settings.bHasLayerRoles = true;
		}
		Settings.LayerRoles.RemoveAll([&Layer](const FDxfLayerRole& Other) { return IsSameLayerName(Other.Layer, Layer); });
		Settings.LayerRoles.Add({ Layer.TrimStartAndEnd(), Role });
		MakeWallLayersFromRoles(Settings);	// at once: code reading them before the next Sanitize sees the new walls
	}

	namespace {
		/** The parts of a layer name between its dashes, upper case, trimmed (A-COLS: A, COLS) */
		TArray<FString> GetNameParts(const FString& Name) {
			TArray<FString> Parts;
			Name.ToUpper().ParseIntoArray(Parts, TEXT("-"));
			for (FString& Part : Parts) {
				Part.TrimStartAndEndInline();
			}
			return Parts;
		}

		/**
		 * A layer of floors' outlines: FLOOR or SLAB in its name, or FLOR as the last part of it or before OTLN (A-FLOR,
		 * A-FLOR-OTLN). Not the US National CAD Standard's other A-FLOR-... layers (casework, fixtures, toilet partitions,
		 * stairs, handrails, lifts), whose outlines on a raised floor would all become slabs
		 */
		bool IsFloorLayerName(const FString& Name) {
			if (Name.Contains(TEXT("FLOOR"), ESearchCase::IgnoreCase) || Name.Contains(TEXT("SLAB"), ESearchCase::IgnoreCase)) {
				return true;
			}
			const TArray<FString> Parts = GetNameParts(Name);
			const int32 Flor = Parts.IndexOfByKey(TEXT("FLOR"));
			return Flor != INDEX_NONE && (Flor == Parts.Num() - 1 || Parts[Flor + 1] == TEXT("OTLN"));
		}

		bool ContainsAny(const FString& Name, std::initializer_list<const TCHAR*> Words) {
			for (const TCHAR* Word : Words) {
				if (Name.Contains(Word, ESearchCase::IgnoreCase)) {
					return true;
				}
			}
			return false;
		}

		/** A column's block or layer: COLUMN or PILLAR in its name */
		bool IsColumnName(const FString& Name) {
			return ContainsAny(Name, { TEXT("COLUMN"), TEXT("PILLAR") });
		}

		/**
		 * A fare gantry's block or layer: GANTRY, FAREGATE, FARE-GATE or TURNSTILE in its name, or FARE as a part of it between
		 * dashes, underscores or spaces (A-FARE, FARE_GATE_A; not WELFARE nor FARECARD)
		 */
		bool IsGantryName(const FString& Name) {
			if (ContainsAny(Name, { TEXT("GANTRY"), TEXT("FAREGATE"), TEXT("FARE-GATE"), TEXT("TURNSTILE") })) {
				return true;
			}
			for (const FString& Part : GetNameParts(Name)) {
				TArray<FString> Words;
				Part.Replace(TEXT("_"), TEXT(" ")).ParseIntoArrayWS(Words);
				if (Words.Contains(TEXT("FARE"))) {
					return true;
				}
			}
			return false;
		}

		/** An escalator's block or layer: ESCALATOR or ESCL in its name */
		bool IsEscalatorName(const FString& Name) {
			return ContainsAny(Name, { TEXT("ESCALATOR"), TEXT("ESCL") });
		}

		/**
		 * A stair's block or layer: STAIR in its name, or RAMP, RAMPS or STRS as a part of it (not inside a word: TRAMPOLINE); not
		 * with WALL in it too (a stair core's walls: A-WALL-STAIR stays a wall layer)
		 */
		bool IsStairName(const FString& Name) {
			if (ContainsAny(Name, { TEXT("WALL") })) {
				return false;
			}
			const TArray<FString> Parts = GetNameParts(Name);
			return ContainsAny(Name, { TEXT("STAIR") }) || Parts.Contains(TEXT("RAMP")) || Parts.Contains(TEXT("RAMPS")) || Parts.Contains(TEXT("STRS"));
		}

		/**
		 * An object layer's role by its name, or Ignore. Barriers first: A-WALL-BARRIER is a barrier layer, not a wall layer.
		 * Not RAIL alone (a track's rails), nor COL or ESC inside a word (COLOUR, ESCAPE). Stairs before equipment and
		 * escalators: A-EQPM-STAIR is a stair, and A-STAIR-ESC an escape stair
		 */
		EDxfLayerRole GuessObjectRoleByName(const FString& Name) {
			const TArray<FString> Parts = GetNameParts(Name);
			if (ContainsAny(Name, { TEXT("BARRIER"), TEXT("HANDRAIL"), TEXT("RAILING"), TEXT("FENCE") }) || Parts.Contains(TEXT("PSD"))) {
				return EDxfLayerRole::Barriers;
			}
			if (IsColumnName(Name) || Parts.Contains(TEXT("COLS")) || Parts.Contains(TEXT("COL"))) {
				return EDxfLayerRole::Pillars;
			}
			if (IsStairName(Name)) {
				return EDxfLayerRole::Stairs;
			}
			// Equipment before gantries: A-EQPM-FARE is ticket machines
			if (ContainsAny(Name, { TEXT("EQPM"), TEXT("EQUIP") })) {
				return EDxfLayerRole::Boxes;
			}
			if (IsGantryName(Name)) {
				return EDxfLayerRole::Gantries;
			}
			if (IsEscalatorName(Name) || Parts.Contains(TEXT("ESC"))) {
				return EDxfLayerRole::Escalators;
			}
			return EDxfLayerRole::Ignore;
		}

		/** Lines a layer of labels has at most per text (a cross each, a spawn area's rectangle): more, and it's a drawing's layer with a few notes */
		constexpr int32 MaxLabelLayerLinesPerText = 10;

		/**
		 * Per layer (FDxfDrawing::Layers), whether it's a layer of labels: LABEL, WAYPOINT or SPAWN in its name, or a
		 * "SPAWN <name>" text on it (SiteImport::ParseLabelText) while it has at most MaxLabelLayerLinesPerText lines per
		 * text (so a drawing with everything on layer 0 doesn't lose its walls to one label). Not ANNO or TEXT alone: a
		 * real drawing's notes and room names would all become waypoints
		 */
		TArray<bool> FindLabelLayerFlags(const FDxfDrawing& Drawing) {
			TSet<FString> SpawnTextLayers;	// FString keys ignore case
			for (const FDxfText& Text : Drawing.Texts) {
				FString Name;
				bool bSpawner = false;
				if (SiteImport::ParseLabelText(Text.Text, Name, bSpawner) && bSpawner) {
					SpawnTextLayers.Add(Text.Layer);
				}
			}
			TArray<bool> LayerFlags;
			LayerFlags.SetNumZeroed(Drawing.Layers.Num());
			for (int32 Index = 0; Index < Drawing.Layers.Num(); ++Index) {
				const FDxfLayer& Layer = Drawing.Layers[Index];
				LayerFlags[Index] = ContainsAny(Layer.Name, { TEXT("LABEL"), TEXT("WAYPOINT"), TEXT("SPAWN") })
					|| (SpawnTextLayers.Contains(Layer.Name) && Layer.NumSegments <= Layer.NumTexts * MaxLabelLayerLinesPerText);
			}
			return LayerFlags;
		}

		/**
		 * Per layer (FDxfDrawing::Layers), whether most of its lines (four in five) are drawn by blocks IsBlockName says yes
		 * to (columns, gantries, ...). The build looks at an insert's own layer and then the one most of its lines are on
		 * (FDxfInsert::LineLayer), so a layer guessed this way gives those objects
		 */
		TArray<bool> FindBlockLayerFlags(const FDxfDrawing& Drawing, TFunctionRef<bool(const FString&)> IsBlockName) {
			TArray<bool> BlockFlags;
			BlockFlags.SetNumZeroed(Drawing.Blocks.Num());
			for (int32 Block = 0; Block < Drawing.Blocks.Num(); ++Block) {
				BlockFlags[Block] = IsBlockName(Drawing.Blocks[Block].Name);
			}
			TArray<int32> BlockLineCounts;
			BlockLineCounts.SetNumZeroed(Drawing.Layers.Num());
			for (const FDxfSegment& Segment : Drawing.Segments) {
				if (BlockFlags.IsValidIndex(Segment.Block) && BlockFlags[Segment.Block] && BlockLineCounts.IsValidIndex(Segment.Layer)) {
					++BlockLineCounts[Segment.Layer];
				}
			}
			TArray<bool> LayerFlags;
			LayerFlags.SetNumZeroed(Drawing.Layers.Num());
			for (int32 Layer = 0; Layer < Drawing.Layers.Num(); ++Layer) {
				LayerFlags[Layer] = BlockLineCounts[Layer] > 0 && BlockLineCounts[Layer] * 5 >= Drawing.Layers[Layer].NumSegments * 4;
			}
			return LayerFlags;
		}
	}

	TArray<FDxfLayerRole> GuessLayerRoles(const FDxfDrawing& Drawing) {
		// Object layers first, then floors; walls guessed among the layers left (a drawing with no WALL layer: all of them)
		const TArray<bool> ColumnLayerFlags = FindBlockLayerFlags(Drawing, IsColumnName);
		const TArray<bool> GantryLayerFlags = FindBlockLayerFlags(Drawing, IsGantryName);
		const TArray<bool> EscalatorLayerFlags = FindBlockLayerFlags(Drawing, IsEscalatorName);
		const TArray<bool> StairLayerFlags = FindBlockLayerFlags(Drawing, IsStairName);
		const TArray<bool> LabelLayerFlags = FindLabelLayerFlags(Drawing);
		TArray<EDxfLayerRole> RolesBeforeWalls;
		FDxfDrawing UnclaimedLayers;	// only its Layers, for GuessWallLayers
		for (int32 Index = 0; Index < Drawing.Layers.Num(); ++Index) {
			const FDxfLayer& Layer = Drawing.Layers[Index];
			EDxfLayerRole Role = GuessObjectRoleByName(Layer.Name);
			if (Role == EDxfLayerRole::Ignore && IsFloorLayerName(Layer.Name)) {
				Role = EDxfLayerRole::Floors;
			}
			if (Role == EDxfLayerRole::Ignore && LabelLayerFlags[Index]) {
				Role = EDxfLayerRole::Labels;
			}
			if (Role == EDxfLayerRole::Ignore) {
				Role = ColumnLayerFlags[Index] ? EDxfLayerRole::Pillars : GantryLayerFlags[Index] ? EDxfLayerRole::Gantries
					: EscalatorLayerFlags[Index] ? EDxfLayerRole::Escalators : StairLayerFlags[Index] ? EDxfLayerRole::Stairs : EDxfLayerRole::Ignore;
			}
			if (Role == EDxfLayerRole::Ignore) {
				UnclaimedLayers.Layers.Add(Layer);
			}
			RolesBeforeWalls.Add(Role);
		}
		const TArray<FString> Walls = GuessWallLayers(UnclaimedLayers);
		TArray<FDxfLayerRole> Guessed;
		for (int32 Index = 0; Index < Drawing.Layers.Num(); ++Index) {
			const FString& Name = Drawing.Layers[Index].Name;
			const EDxfLayerRole Role = RolesBeforeWalls[Index];
			Guessed.Add({ Name, Role == EDxfLayerRole::Ignore && Walls.Contains(Name) ? EDxfLayerRole::Walls : Role });
		}
		return Guessed;
	}

	void InitLayerRoles(const FDxfDrawing& Drawing, FDxfSettings& Settings) {
		if (Settings.bHasLayerRoles) {
			return;
		}
		const TArray<FDxfLayerRole> Guessed = GuessLayerRoles(Drawing);
		const bool bHasWalls = !Settings.WallLayers.IsEmpty();
		TArray<FDxfLayerRole> Roles;
		for (const FDxfLayerRole& Guess : Guessed) {
			const bool bWall = bHasWalls ? IsWallLayer(Settings, Guess.Layer) : Guess.Role == EDxfLayerRole::Walls;
			// The other guesses (floors, objects) for the layers that aren't walls
			const EDxfLayerRole Role = bWall ? EDxfLayerRole::Walls : (Guess.Role == EDxfLayerRole::Walls ? EDxfLayerRole::Ignore : Guess.Role);
			Roles.Add({ Guess.Layer, Role });
		}
		// Wall layers the drawing no longer has stay walls, as they were
		for (const FString& Wall : Settings.WallLayers) {
			if (!FindLayerRole(Roles, Wall)) {
				Roles.Add({ Wall, EDxfLayerRole::Walls });
			}
		}
		Settings.LayerRoles = MoveTemp(Roles);
		Settings.bHasLayerRoles = true;
		MakeWallLayersFromRoles(Settings);	// first, or Sanitize would take the old ones as set straight
		Settings.Sanitize();
	}

	const TCHAR* GetLayerRoleName(EDxfLayerRole Role) {
		switch (Role) {
		case EDxfLayerRole::Ignore: return TEXT("Ignore");
		case EDxfLayerRole::Walls: return TEXT("Walls");
		case EDxfLayerRole::Floors: return TEXT("Floors");
		case EDxfLayerRole::Barriers: return TEXT("Barriers");
		case EDxfLayerRole::Boxes: return TEXT("Boxes");
		case EDxfLayerRole::Pillars: return TEXT("Pillars");
		case EDxfLayerRole::Gantries: return TEXT("Gantries");
		case EDxfLayerRole::Escalators: return TEXT("Escalators");
		case EDxfLayerRole::Labels: return TEXT("Labels");
		case EDxfLayerRole::Stairs: return TEXT("Stairs");
		}
		return TEXT("Ignore");
	}

	bool IsExcludedBlock(const FDxfSettings& Settings, const FString& Block) {
		return Settings.ExcludedBlocks.ContainsByPredicate([&Block](const FString& Excluded) { return Excluded.Equals(Block, ESearchCase::IgnoreCase); });
	}

	TArray<FString> GuessExcludedBlocks(const FDxfDrawing& Drawing) {
		// Not windows: a wall's face lines stop at a window's jambs and the window block draws the sill across the opening,
		// so leaving it out would make a gap agents walk through. Doors are openings, so they go
		static const TCHAR* const NotWalls[] = { TEXT("DOOR"), TEXT("FURN"), TEXT("CHAIR"), TEXT("DESK"), TEXT("TABLE"),
			TEXT("TITLE"), TEXT("NORTH"), TEXT("LOGO") };
		TArray<FString> Excluded;
		for (const FDxfBlock& Block : Drawing.Blocks) {
			for (const TCHAR* const Word : NotWalls) {
				if (Block.Name.Contains(Word, ESearchCase::IgnoreCase)) {
					Excluded.Add(Block.Name);
					break;
				}
			}
		}
		return Excluded;
	}

	bool IsWallSegment(const FDxfDrawing& Drawing, const FDxfSettings& Settings, const FDxfSegment& Segment) {
		return FLayerFilter(Drawing, Settings, false).IsWall(Segment);
	}

	FBox2D GetDxfPlanBounds(const FDxfDrawing& Drawing, const FDxfSettings& Settings, bool bWithKeepArea) {
		const FLayerFilter Filter(Drawing, Settings, bWithKeepArea);
		FBox2D Walls(ForceInit), All(ForceInit);
		for (const FDxfSegment& Segment : Drawing.Segments) {
			All += Segment.A;
			All += Segment.B;
			FVector2D A, B;
			if (Filter.GetKeptPart(Segment, A, B)) {
				Walls += A;
				Walls += B;
			}
		}
		// A keep area with no wall line in it is nothing (Generate says so), not the whole drawing
		if (bWithKeepArea && Settings.KeepArea.bIsValid) {
			return Walls;
		}
		return Walls.bIsValid ? Walls : All;
	}

	bool ChangesDrawingPicture(const FDxfSettings& Old, const FDxfSettings& New) {
		// Marking the first area (or removing the last) crops the picture to the import area (or shows it all again)
		return Old.WallLayers != New.WallLayers || Old.ExcludedBlocks != New.ExcludedBlocks || Old.Units != New.Units
			|| Old.Origin != New.Origin || Old.bHasOrigin != New.bHasOrigin || Old.bUseDrawingOrigin != New.bUseDrawingOrigin
			|| !IsSameBox(Old.KeepArea, New.KeepArea)
			|| Old.Areas.IsEmpty() != New.Areas.IsEmpty();
	}

	FVector2D GetDxfOrigin(const FDxfDrawing& Drawing, const FDxfSettings& Settings) {
		if (Settings.bUseDrawingOrigin) {
			return FVector2D::ZeroVector;
		}
		if (Settings.bHasOrigin) {
			return Settings.Origin;
		}
		return GetDxfWallLayersCentre(Drawing, Settings);
	}

	FVector2D GetDxfWallLayersCentre(const FDxfDrawing& Drawing, const FDxfSettings& Settings) {
		const FBox2D Bounds = GetDxfPlanBounds(Drawing, Settings, false);
		return Bounds.bIsValid ? Bounds.GetCenter() : FVector2D::ZeroVector;
	}

	double GetDxfReachMetres(const FDxfDrawing& Drawing, const FDxfSettings& Settings) {
		const FBox2D Bounds = GetDxfPlanBounds(Drawing, Settings);
		if (!Bounds.bIsValid) {
			return 0.0;
		}
		const FVector2D Origin = GetDxfOrigin(Drawing, Settings);
		const FVector2D Far(FMath::Max(FMath::Abs(Bounds.Min.X - Origin.X), FMath::Abs(Bounds.Max.X - Origin.X)),
			FMath::Max(FMath::Abs(Bounds.Min.Y - Origin.Y), FMath::Abs(Bounds.Max.Y - Origin.Y)));
		return Far.Size() * GetMetresPerUnit(GetEffectiveUnits(Drawing, Settings));
	}

	FVector2D GetDxfPlanSizeMetres(const FDxfDrawing& Drawing, const FDxfSettings& Settings) {
		const FBox2D Bounds = GetDxfPlanBounds(Drawing, Settings);
		if (!Bounds.bIsValid) {
			return FVector2D::ZeroVector;
		}
		const FVector2D Size = Bounds.GetSize() * GetMetresPerUnit(GetEffectiveUnits(Drawing, Settings));
		return FVector2D(Size.Y, Size.X);
	}

	FDxfResult BuildWallsFromDxf(const FDxfDrawing& Drawing, const FDxfSettings& InSettings, int32 MaxWalls, double MinWallThickness, EDxfLayerRole Role) {
		FDxfSettings Settings = InSettings;
		Settings.Sanitize();
		FDxfResult Result;
		Result.PlanSizeMetres = GetDxfPlanSizeMetres(Drawing, Settings);
		const double MetresPerUnit = GetMetresPerUnit(GetEffectiveUnits(Drawing, Settings));

		TArray<FLine> Lines = GatherWallLines(Drawing, Settings, GetDxfOrigin(Drawing, Settings), MetresPerUnit, Role);
		if (!JoinCollinear(Lines)) {
			Result.bTooDense = true;
			return Result;
		}
		DropShortLines(Lines, Settings.MinSegmentLength);
		if (Lines.IsEmpty()) {
			return Result;
		}

		const double SearchDistance = FMath::Max(Settings.MaxPairGap, CornerTolerance);
		FLineHash Hash(SearchDistance);
		for (int32 Index = 0; Index < Lines.Num(); ++Index) {
			Hash.Add(Index, Lines[Index].A, Lines[Index].B());
		}
		TArray<FPairCandidate> Candidates;
		if (!FindPairCandidates(Lines, Hash, Settings.MaxPairGap, Candidates)) {
			Result.bTooDense = true;
			return Result;
		}
		FLineCoverage Coverage(Lines);
		TArray<FBuildBox> Boxes = ClaimPairs(Candidates, Lines, Settings.MaxPairGap, Coverage);
		AbsorbShortLeftovers(Lines, Hash, Settings.MaxPairGap, Coverage, Boxes);
		EmitWalls(Lines, Coverage, Boxes, Settings, SearchDistance, MaxWalls, MinWallThickness, Result);
		return Result;
	}

	FGrayImage RasterizeDxf(const FDxfDrawing& Drawing, const FDxfSettings& Settings, int32 MaxSize, double& OutMetresPerPixel) {
		OutMetresPerPixel = 0.0;
		// Not cut to the keep area: what's left out stays visible (grey), so the area can be drawn again. With areas
		// marked, they're chosen on the whole drawing in the panel, and the floor shows only the import area: the other
		// plans and sections beside it would only be in the way
		const bool bCropToImportArea = !Settings.Areas.IsEmpty() && Settings.KeepArea.bIsValid;
		const FBox2D Bounds = bCropToImportArea ? Settings.KeepArea : GetDxfPlanBounds(Drawing, Settings, false);
		if (!Bounds.bIsValid) {
			return FGrayImage();
		}
		MaxSize = FMath::Max(MaxSize, 16);
		const double MetresPerUnit = GetMetresPerUnit(GetEffectiveUnits(Drawing, Settings));
		// Symmetric about the origin, so the picture's centre is where the walls' origin is (the underlay is centred on it)
		const FVector2D Origin = GetDxfOrigin(Drawing, Settings);
		const FVector2D HalfSize(FMath::Max(Bounds.Max.X - Origin.X, Origin.X - Bounds.Min.X), FMath::Max(Bounds.Max.Y - Origin.Y, Origin.Y - Bounds.Min.Y));
		const FVector2D SizeMetres = HalfSize * 2.0 * MetresPerUnit;
		const double Margin = FMath::Max(SizeMetres.GetMax() * 0.05, 0.5);
		const FVector2D Framed = SizeMetres + FVector2D(2.0 * Margin);
		const double MetresPerPixel = FMath::Max(Framed.GetMax() / MaxSize, 0.01);

		FGrayImage Image;
		// Less a rounding error, so 11 m at 1 cm is 1100 pixels, not 1101
		Image.Width = FMath::Clamp(FMath::CeilToInt(Framed.X / MetresPerPixel - 1e-6), 1, MaxSize);
		Image.Height = FMath::Clamp(FMath::CeilToInt(Framed.Y / MetresPerPixel - 1e-6), 1, MaxSize);
		Image.Pixels.Init(255, Image.Width * Image.Height);

		// Its right is the drawing's +X, its top +Y
		const double PixelsPerUnit = MetresPerUnit / MetresPerPixel;
		auto ToPixel = [&](const FVector2D& P) {
			return FVector2D(Image.Width * 0.5 + (P.X - Origin.X) * PixelsPerUnit, Image.Height * 0.5 - (P.Y - Origin.Y) * PixelsPerUnit);
		};
		// Every line grey (with areas, only inside the import area: with the drawing's own (0, 0) the frame round it can
		// take in other views), then what becomes walls (the wall lines' parts inside the keep area) black over it
		const FLayerFilter Filter(Drawing, Settings);
		constexpr uint8 OtherLayerGrey = 170;
		for (const FDxfSegment& Segment : Drawing.Segments) {
			FVector2D A = Segment.A, B = Segment.B;
			if (!bCropToImportArea || ClipToBox(A, B, Settings.KeepArea)) {
				DrawLine(Image, ToPixel(A), ToPixel(B), OtherLayerGrey, false);
			}
		}
		for (const FDxfSegment& Segment : Drawing.Segments) {
			FVector2D A, B;
			if (Filter.GetKeptPart(Segment, A, B)) {
				DrawLine(Image, ToPixel(A), ToPixel(B), 0, true);
			}
		}
		OutMetresPerPixel = MetresPerPixel;
		return Image;
	}

	FGrayImage RasterizeDxfArea(const FDxfDrawing& Drawing, const FDxfSettings& Settings, int32 MaxSize, double& OutMetresPerPixel,
		FVector2D& OutCentreMetres) {
		OutMetresPerPixel = 0.0;
		OutCentreMetres = FVector2D::ZeroVector;
		if (!Settings.KeepArea.bIsValid) {
			return FGrayImage();
		}
		// RasterizeDxf about the box's own centre: the same picture as the main floor's, without the empty half round the origin
		FDxfSettings Centred = Settings;
		Centred.bUseDrawingOrigin = false;
		Centred.bHasOrigin = true;
		Centred.Origin = Settings.KeepArea.GetCenter();
		const FGrayImage Image = RasterizeDxf(Drawing, Centred, MaxSize, OutMetresPerPixel);
		const FVector2D Offset = (Centred.Origin - GetDxfOrigin(Drawing, Settings)) * GetMetresPerUnit(GetEffectiveUnits(Drawing, Settings));
		OutCentreMetres = FVector2D(Offset.Y, Offset.X);
		return Image;
	}

	namespace {
		/**
		 * A turned box (a slab, a Box, a pillar's footprint): Size (metres, along U and across it) round Centre (metres from
		 * the origin, the drawing's axes), Height high, placed as a wall is (ToWall's length, thickness and height are its two
		 * sides and its height; at least 1 cm a side, a guard only: callers skip smaller things)
		 */
		FWallBox MakeTurnedBox(const FVector2D& Centre, const FVector2D& U, const FVector2D& Size, double Height) {
			return ToWall(Centre, U, Size.X, Size.Y, Height, 0.01);
		}

		/** Whether the shape is a rectangle: four corners (corners on a straight edge not counted), right angles within a degree */
		bool IsRectangle(TArray<FVector2D> Points) {
			// Corners on a straight edge (an exporter's extra vertex) aren't corners
			for (int32 Index = Points.Num() - 1; Index >= 0 && Points.Num() > 4; --Index) {
				const FVector2D& Before = Points[(Index + Points.Num() - 1) % Points.Num()];
				const FVector2D& After = Points[(Index + 1) % Points.Num()];
				const FVector2D In = (Points[Index] - Before).GetSafeNormal();
				const FVector2D Out = (After - Points[Index]).GetSafeNormal();
				if (FMath::Abs(Cross(In, Out)) < 1e-4 && FVector2D::DotProduct(In, Out) > 0.0) {
					Points.RemoveAt(Index);
				}
			}
			if (Points.Num() != 4) {
				return false;
			}
			// Two sides meet at a right angle within a degree when the cosine between them is under cos 89 = sin 1
			const double MaxCornerCos = FMath::Sin(FMath::DegreesToRadians(1.0));
			for (int32 Index = 0; Index < 4; ++Index) {
				const FVector2D A = (Points[(Index + 1) % 4] - Points[Index]).GetSafeNormal();
				const FVector2D B = (Points[(Index + 2) % 4] - Points[(Index + 1) % 4]).GetSafeNormal();
				if (A.IsNearlyZero() || B.IsNearlyZero() || FMath::Abs(FVector2D::DotProduct(A, B)) > MaxCornerCos) {
					return false;
				}
			}
			return true;
		}

		/**
		 * Marks the cells of Grid whose centres lie inside the outline (even-odd, as a polyline is filled), row by row: each
		 * row crosses the edges once, and the cells between pairs of crossings are filled. CellOrigin is the corner of cell
		 * (0, 0), in the outline's units
		 */
		void FillOutline(FOccupancyGrid& Grid, TConstArrayView<FVector2D> Outline, const FVector2D& CellOrigin, double Cell) {
			TArray<double> Crossings;
			for (int32 Y = 0; Y < Grid.GetHeight(); ++Y) {
				const double RowY = CellOrigin.Y + (Y + 0.5) * Cell;
				Crossings.Reset();
				for (int32 Index = 0, Previous = Outline.Num() - 1; Index < Outline.Num(); Previous = Index++) {
					const FVector2D& A = Outline[Index];
					const FVector2D& B = Outline[Previous];
					if ((A.Y > RowY) != (B.Y > RowY)) {
						Crossings.Add(A.X + (RowY - A.Y) * (B.X - A.X) / (B.Y - A.Y));
					}
				}
				Crossings.Sort();
				for (int32 Pair = 0; Pair + 1 < Crossings.Num(); Pair += 2) {
					// Cells whose centre lies strictly between the two crossings
					const int32 First = FMath::Max(FMath::FloorToInt((Crossings[Pair] - CellOrigin.X) / Cell - 0.5) + 1, 0);
					const int32 Last = FMath::Min(FMath::CeilToInt((Crossings[Pair + 1] - CellOrigin.X) / Cell - 0.5) - 1, Grid.GetWidth() - 1);
					for (int32 X = First; X <= Last; ++X) {
						Grid.SetSolid(X, Y, true);
					}
				}
			}
		}

		/** Cells of the grid an odd-shaped slab is filled on, metres */
		constexpr double SlabCellMetres = 0.1;

		/** Most cells on a side of that grid: a shape larger than this many cells is filled on coarser ones */
		constexpr int32 MaxSlabGridCells = 4000;

		/** A shape seen along its longest side: its corners in metres about the origin, and along U and across it (V) */
		struct FShapeFrame {
			TArray<FVector2D> PointsMetres;
			TArray<FVector2D> LocalPoints;
			FVector2D U = FVector2D(1.0, 0.0);
			FVector2D V = FVector2D(0.0, 1.0);
			FVector2D Min = FVector2D::ZeroVector;
			FVector2D Max = FVector2D::ZeroVector;

			FVector2D GetSize() const { return Max - Min; }

			/** A point along U and V back on the drawing's axes, metres about the origin */
			FVector2D ToDrawingAxes(const FVector2D& LocalPoint) const { return U * LocalPoint.X + V * LocalPoint.Y; }
		};

		/** The shape (corners in drawing units) seen along its longest side; false if it has no length */
		bool GetShapeFrame(TConstArrayView<FVector2D> Points, const FVector2D& Origin, double MetresPerUnit, FShapeFrame& Out) {
			Out.PointsMetres.Reset(Points.Num());
			for (const FVector2D& Point : Points) {
				Out.PointsMetres.Add((Point - Origin) * MetresPerUnit);
			}
			const TArray<FVector2D>& PointsMetres = Out.PointsMetres;
			if (PointsMetres.Num() < 2) {
				return false;
			}
			int32 LongestSideIndex = 0;
			auto SideLengthSquared = [&PointsMetres](int32 Index) { return FVector2D::DistSquared(PointsMetres[Index], PointsMetres[(Index + 1) % PointsMetres.Num()]); };
			for (int32 Index = 1; Index < PointsMetres.Num(); ++Index) {
				if (SideLengthSquared(Index) > SideLengthSquared(LongestSideIndex)) {
					LongestSideIndex = Index;
				}
			}
			Out.U = (PointsMetres[(LongestSideIndex + 1) % PointsMetres.Num()] - PointsMetres[LongestSideIndex]).GetSafeNormal();
			if (Out.U.IsNearlyZero()) {
				return false;
			}
			Out.V = Perp(Out.U);
			Out.Min = FVector2D(TNumericLimits<double>::Max());
			Out.Max = FVector2D(TNumericLimits<double>::Lowest());
			Out.LocalPoints.Reset(PointsMetres.Num());
			for (const FVector2D& Point : PointsMetres) {
				const FVector2D LocalPoint(FVector2D::DotProduct(Point, Out.U), FVector2D::DotProduct(Point, Out.V));
				Out.LocalPoints.Add(LocalPoint);
				Out.Min = FVector2D::Min(Out.Min, LocalPoint);
				Out.Max = FVector2D::Max(Out.Max, LocalPoint);
			}
			return true;
		}

		/**
		 * The boxes covering one shape, Height high (a slab's thickness, a box's height), standing on Z = 0: a rectangle
		 * one turned box, any other shape filled on a grid of SlabCellMetres along its longest side and covered with at most
		 * MaxBoxes + 1 rectangles. None for a shape under MinSize (metres) across (a line, not a floor). Appended to Out; how many added
		 */
		int32 AppendShapeBoxes(TConstArrayView<FVector2D> Points, const FVector2D& Origin, double MetresPerUnit, double Height, int32 MaxBoxes,
			double MinSize, TArray<FWallBox>& Out) {
			FShapeFrame Frame;
			if (!GetShapeFrame(Points, Origin, MetresPerUnit, Frame)) {
				return 0;
			}
			const FVector2D Size = Frame.GetSize();
			if (Size.X < MinSize || Size.Y < MinSize) {
				return 0;
			}
			const int32 Before = Out.Num();
			if (IsRectangle(Frame.PointsMetres)) {
				Out.Add(MakeTurnedBox(Frame.ToDrawingAxes((Frame.Min + Frame.Max) * 0.5), Frame.U, Size, Height));
			} else {
				// Filled on a grid along U, covered with rectangles
				const double Cell = FMath::Max(SlabCellMetres, Size.GetMax() / MaxSlabGridCells);
				FOccupancyGrid Grid(FMath::Max(1, FMath::CeilToInt(Size.X / Cell)), FMath::Max(1, FMath::CeilToInt(Size.Y / Cell)));
				FillOutline(Grid, Frame.LocalPoints, Frame.Min, Cell);
				for (const FGridRect& Rect : ExtractRects(Grid, MaxBoxes + 1)) {
					const FVector2D RectMin(Frame.Min.X + Rect.X * Cell, Frame.Min.Y + Rect.Y * Cell);
					const FVector2D RectSize(Rect.Width * Cell, Rect.Height * Cell);
					Out.Add(MakeTurnedBox(Frame.ToDrawingAxes(RectMin + RectSize * 0.5), Frame.U, RectSize, Height));
				}
			}
			return Out.Num() - Before;
		}

	}

	bool IsRoundShape(TConstArrayView<FVector2D> Points, double& OutRadiusUnits) {
		OutRadiusUnits = 0.0;
		if (Points.Num() < MinRoundCorners) {
			return false;
		}
		FVector2D Middle = FVector2D::ZeroVector;
		for (const FVector2D& Point : Points) {
			Middle += Point / Points.Num();
		}
		double MeanRadius = 0.0;
		for (const FVector2D& Point : Points) {
			MeanRadius += FVector2D::Distance(Point, Middle) / Points.Num();
		}
		if (MeanRadius <= 0.0) {
			return false;
		}
		for (const FVector2D& Point : Points) {
			if (FMath::Abs(FVector2D::Distance(Point, Middle) - MeanRadius) > MeanRadius * RoundTolerance) {
				return false;
			}
		}
		OutRadiusUnits = MeanRadius;
		return true;
	}

	namespace {
		/** The insert's block's X and Y axes in the drawing (unit length; Y the other way when it's mirrored) */
		void GetInsertAxes(const FDxfInsert& Insert, FVector2D& OutX, FVector2D& OutY) {
			double Sin, Cos;
			FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(Insert.RotationDegrees));
			OutX = FVector2D(Cos, Sin);
			OutY = Insert.bMirrored ? FVector2D(Sin, -Cos) : FVector2D(-Sin, Cos);
		}

		/** The insert's box (drawing units) as a wall box, Height high, about Origin (at least 1 cm a side: callers skip smaller inserts) */
		FWallBox MakeInsertBox(const FDxfInsert& Insert, const FVector2D& Origin, double MetresPerUnit, double Height) {
			FVector2D BlockX, BlockY;
			GetInsertAxes(Insert, BlockX, BlockY);
			return MakeTurnedBox((Insert.Centre - Origin) * MetresPerUnit, BlockX, Insert.Size * MetresPerUnit, Height);
		}

		/** Per insert (FDxfDrawing::Inserts), the indices into Drawing.Shapes of the shapes it drew */
		TArray<TArray<int32>> GetInsertShapeIndices(const FDxfDrawing& Drawing) {
			TArray<TArray<int32>> ShapeIndices;
			ShapeIndices.SetNum(Drawing.Inserts.Num());
			for (int32 Index = 0; Index < Drawing.Shapes.Num(); ++Index) {
				if (ShapeIndices.IsValidIndex(Drawing.Shapes[Index].Insert)) {
					ShapeIndices[Drawing.Shapes[Index].Insert].Add(Index);
				}
			}
			return ShapeIndices;
		}

		/** Of the shapes (indices into Drawing.Shapes), the one with the largest box, or INDEX_NONE */
		int32 FindLargestShapeIndex(const FDxfDrawing& Drawing, TConstArrayView<int32> ShapeIndices) {
			int32 LargestShapeIndex = INDEX_NONE;
			double LargestBoxArea = -1.0;
			for (const int32 ShapeIndex : ShapeIndices) {
				const double BoxArea = FBox2D(Drawing.Shapes[ShapeIndex].Points).GetArea();
				if (BoxArea > LargestBoxArea) {
					LargestBoxArea = BoxArea;
					LargestShapeIndex = ShapeIndex;
				}
			}
			return LargestShapeIndex;
		}

		/**
		 * Whether an insert is a group of things (two columns in one block, a whole column grid) rather than one: some of its
		 * shapes lie apart from its largest (their boxes don't meet). A column drawn as an outline with a hatch or a ring
		 * inside is one
		 */
		bool IsGroupOfShapes(const FDxfDrawing& Drawing, TConstArrayView<int32> ShapeIndices, int32 LargestShapeIndex) {
			if (ShapeIndices.Num() < 2 || LargestShapeIndex == INDEX_NONE) {
				return false;
			}
			const FBox2D Largest(Drawing.Shapes[LargestShapeIndex].Points);
			return ShapeIndices.ContainsByPredicate([&](int32 ShapeIndex) { return !FBox2D(Drawing.Shapes[ShapeIndex].Points).Intersect(Largest); });
		}

		/**
		 * A box with a way (a gantry's passage, an escalator's outline): MakeTurnedBox, its X along U itself (a wall's yaw is
		 * only a line, either way)
		 */
		FWallBox MakeDirectedBox(const FVector2D& Centre, const FVector2D& U, const FVector2D& Size, double Height) {
			FWallBox Box = MakeTurnedBox(Centre, U, Size, Height);
			// On world axes the direction is (X = U.Y, Y = U.X), as ToWall's
			Box.Yaw = FMath::RadiansToDegrees(FMath::Atan2(U.X, U.Y));
			return Box;
		}

		/** A text saying which way an escalator beside it runs: where (metres about the origin, drawing axes), whether down, and its index in FDxfDrawing::Texts */
		struct FDirectionText {
			FVector2D Position = FVector2D::ZeroVector;
			bool bDown = false;
			int32 TextIndex = INDEX_NONE;
		};

		/** The texts with UP, DN or DOWN among their words (not both ways: such a text tells nothing) */
		TArray<FDirectionText> FindDirectionTexts(const FDxfDrawing& Drawing, const FVector2D& Origin, double MetresPerUnit) {
			TArray<FDirectionText> Out;
			TArray<FString> Words;
			for (int32 TextIndex = 0; TextIndex < Drawing.Texts.Num(); ++TextIndex) {
				const FDxfText& Text = Drawing.Texts[TextIndex];
				Words.Reset();
				FString Upper = Text.Text.ToUpper();
				for (TCHAR& Char : Upper) {
					if (!FChar::IsAlnum(Char)) {
						Char = TEXT(' ');
					}
				}
				Upper.ParseIntoArrayWS(Words);
				const bool bUp = Words.Contains(TEXT("UP"));
				const bool bDown = Words.Contains(TEXT("DN")) || Words.Contains(TEXT("DOWN"));
				if (bUp != bDown) {
					Out.Add({ (Text.Position - Origin) * MetresPerUnit, bDown, TextIndex });
				}
			}
			return Out;
		}

		/** A gantry block's shapes at least this fraction of its largest's box are its cabinets (not the paddles or a ticket slot) */
		constexpr double MinCabinetAreaFraction = 1.0 / 3.0;

		/**
		 * Builds the objects of a drawing's object layers (BuildObjectsFromDxf), in this order: barriers, then the inserts
		 * that are one object each (a box, pillar, escalator or stair) or a bank of gantries, then the closed shapes no such
		 * insert drew (boxes, pillars, escalators' and stairs' rectangles), then which way each escalator runs. Each
		 * Append... returns false once over MaxObjects (or the barriers' lines are too dense): building stops there
		 */
		class FObjectBuilder {
		public:
			FObjectBuilder(const FDxfDrawing& InDrawing, const FDxfSettings& InSettings, double InPillarHeight, int32 InMaxObjects, double InMinSize,
				TFunction<bool(const FVector2D&)> InIsOnFloor, FDxfObjectsResult& OutResult)
				: Drawing(InDrawing), Settings(InSettings), Origin(GetDxfOrigin(InDrawing, InSettings)),
				MetresPerUnit(GetMetresPerUnit(GetEffectiveUnits(InDrawing, InSettings))), PillarHeight(InPillarHeight), MaxObjects(InMaxObjects),
				MinSize(InMinSize), IsOnFloor(MoveTemp(InIsOnFloor)), BoxFilter(InDrawing, InSettings, false, EDxfLayerRole::Boxes),
				PillarFilter(InDrawing, InSettings, false, EDxfLayerRole::Pillars), GantryFilter(InDrawing, InSettings, false, EDxfLayerRole::Gantries),
				EscalatorFilter(InDrawing, InSettings, false, EDxfLayerRole::Escalators), StairFilter(InDrawing, InSettings, false, EDxfLayerRole::Stairs),
				Result(OutResult) {
				if (EscalatorFilter.HasAnyLayer()) {
					DirectionTexts = FindDirectionTexts(Drawing, Origin, MetresPerUnit);
					// A stair's UP / DN beside an escalator isn't the escalator's
					DirectionTexts.RemoveAll([this](const FDirectionText& Text) {
						return GetLayerRole(Settings, Drawing.Texts[Text.TextIndex].Layer) == EDxfLayerRole::Stairs;
					});
				}
			}

			/** The Barriers layers' lines made into walls, at their own height */
			bool AppendBarriers() {
				if (!FLayerFilter(Drawing, Settings, false, EDxfLayerRole::Barriers).HasAnyLayer()) {
					return true;
				}
				FDxfSettings BarrierSettings = Settings;
				BarrierSettings.WallHeight = Settings.BarrierHeight;
				const FDxfResult Barriers = BuildWallsFromDxf(Drawing, BarrierSettings, MaxObjects, MinSize, EDxfLayerRole::Barriers);
				if (Barriers.bTooDense) {
					Result.bTooDense = true;
					return false;
				}
				for (const FWallBox& Barrier : Barriers.Walls) {
					if (!AddObject(MakeObject(EDxfLayerRole::Barriers, Barrier))) {
						return false;
					}
				}
				return true;
			}

			/**
			 * Each insert on a Boxes, Pillars, Gantries, Escalators or Stairs layer (its own, or the one most of its lines are on):
			 * one object, unless it's a group of things (IsGroupOfShapes); a gantry block is its passages (its cabinets lie
			 * apart by design). OutMadeObject: per insert, whether it made them (its shapes are then done; a group's, or an
			 * insert's on no object layer, are left to AppendShapeObjects)
			 */
			bool AppendInsertObjects(TArray<bool>& OutMadeObject) {
				OutMadeObject.Init(false, Drawing.Inserts.Num());
				if (!BoxFilter.HasAnyLayer() && !PillarFilter.HasAnyLayer() && !GantryFilter.HasAnyLayer() && !EscalatorFilter.HasAnyLayer()
					&& !StairFilter.HasAnyLayer()) {
					return true;
				}
				const TArray<TArray<int32>> InsertShapeIndices = GetInsertShapeIndices(Drawing);
				for (int32 Index = 0; Index < Drawing.Inserts.Num(); ++Index) {
					const FDxfInsert& Insert = Drawing.Inserts[Index];
					const EDxfLayerRole Role = GetInsertRole(Insert);
					const int32 LargestShapeIndex = FindLargestShapeIndex(Drawing, InsertShapeIndices[Index]);
					if (Role == EDxfLayerRole::Ignore
						|| (Role != EDxfLayerRole::Gantries && IsGroupOfShapes(Drawing, InsertShapeIndices[Index], LargestShapeIndex))) {
						continue;
					}
					OutMadeObject[Index] = true;	// done, even when it's too small or on another floor: its shapes are part of it
					if (!IsOnThisFloor(Insert.Centre) || Insert.Size.GetMin() * MetresPerUnit < MinSize) {
						continue;
					}
					bool bUnderMax = true;
					switch (Role) {
					case EDxfLayerRole::Gantries:
						bUnderMax = AddGantries(Insert, InsertShapeIndices[Index]);
						break;
					case EDxfLayerRole::Escalators:
					case EDxfLayerRole::Stairs: {
						// Its box along its longer side
						FVector2D BlockX, BlockY;
						GetInsertAxes(Insert, BlockX, BlockY);
						const bool bAlongY = Insert.Size.Y > Insert.Size.X;
						const FVector2D Size = (bAlongY ? FVector2D(Insert.Size.Y, Insert.Size.X) : Insert.Size) * MetresPerUnit;
						const FVector2D Centre = (Insert.Centre - Origin) * MetresPerUnit;
						bUnderMax = Role == EDxfLayerRole::Stairs ? AddStair(Centre, bAlongY ? BlockY : BlockX, Size) : AddEscalator(Centre, bAlongY ? BlockY : BlockX, Size);
						break;
					}
					case EDxfLayerRole::Boxes:
						bUnderMax = AddObject(MakeObject(EDxfLayerRole::Boxes, MakeInsertBox(Insert, Origin, MetresPerUnit, Settings.BoxHeight)));
						break;
					default: {
						double RadiusUnits = 0.0;
						if (LargestShapeIndex != INDEX_NONE) {
							IsRoundShape(Drawing.Shapes[LargestShapeIndex].Points, RadiusUnits);
						}
						bUnderMax = AddPillar(MakeInsertBox(Insert, Origin, MetresPerUnit, PillarHeight), RadiusUnits);
						break;
					}
					}
					if (!bUnderMax) {
						return false;
					}
				}
				return true;
			}

			/**
			 * Each closed shape on a Boxes, Pillars, Escalators or Stairs layer that no object-making insert drew (InsertMadeObject):
			 * boxes, pillars, and escalators and stairs from rectangles
			 */
			bool AppendShapeObjects(const TArray<bool>& InsertMadeObject) {
				if (!BoxFilter.HasAnyLayer() && !PillarFilter.HasAnyLayer() && !EscalatorFilter.HasAnyLayer() && !StairFilter.HasAnyLayer()) {
					return true;
				}
				TArray<FWallBox> ShapeBoxes;
				for (const FDxfShape& Shape : Drawing.Shapes) {
					const bool bInsertMadeObject = InsertMadeObject.IsValidIndex(Shape.Insert) && InsertMadeObject[Shape.Insert];
					if (bInsertMadeObject || Shape.Points.Num() < 3 || !IsOnThisFloor(FBox2D(Shape.Points).GetCenter())) {
						continue;
					}
					if (BoxFilter.IsKept(Shape.Layer, Shape.Block)) {
						ShapeBoxes.Reset();
						AppendShapeBoxes(Shape.Points, Origin, MetresPerUnit, Settings.BoxHeight, MaxObjects, MinSize, ShapeBoxes);
						for (const FWallBox& Box : ShapeBoxes) {
							if (!AddObject(MakeObject(EDxfLayerRole::Boxes, Box))) {
								return false;
							}
						}
					} else if (const bool bStair = StairFilter.IsKept(Shape.Layer, Shape.Block); bStair || EscalatorFilter.IsKept(Shape.Layer, Shape.Block)) {
						// Its outline: a rectangle (anything else isn't read as one)
						FShapeFrame Frame;
						if (GetShapeFrame(Shape.Points, Origin, MetresPerUnit, Frame) && IsRectangle(Frame.PointsMetres)) {
							const FVector2D Centre = Frame.ToDrawingAxes((Frame.Min + Frame.Max) * 0.5);
							if (!(bStair ? AddStair(Centre, Frame.U, Frame.GetSize()) : AddEscalator(Centre, Frame.U, Frame.GetSize()))) {
								return false;
							}
						}
					} else if (PillarFilter.IsKept(Shape.Layer, Shape.Block)) {
						FShapeFrame Frame;
						if (!GetShapeFrame(Shape.Points, Origin, MetresPerUnit, Frame) || Frame.GetSize().GetMin() < MinSize) {
							continue;
						}
						const FWallBox Footprint = MakeTurnedBox(Frame.ToDrawingAxes((Frame.Min + Frame.Max) * 0.5), Frame.U, Frame.GetSize(), PillarHeight);
						double RadiusUnits = 0.0;
						IsRoundShape(Shape.Points, RadiusUnits);
						if (!AddPillar(Footprint, RadiusUnits)) {
							return false;
						}
					}
				}
				return true;
			}

			/**
			 * Which way each escalator made runs: one UP / DN text each, a text for one escalator only, within
			 * EscalatorTextReachMetres of its outline, the pairs as near as can be in all (SiteImport::MatchByLeastCost). A
			 * label between two escalators beside each other is often nearer the one it isn't for: the other's own label
			 * settles it. An escalator without one runs up
			 */
			void AssignEscalatorDirections() {
				if (EscalatorOutlines.IsEmpty() || DirectionTexts.IsEmpty()) {
					return;
				}
				// The texts within reach of some escalator, and each one's distance from each outline (zero inside it; -1 out of reach)
				TArray<int32> ReachableTextIndices;
				TArray<TArray<double>> TextDistances;
				TextDistances.SetNum(EscalatorOutlines.Num());
				TArray<double> DistancesToEscalators;
				for (int32 TextIndex = 0; TextIndex < DirectionTexts.Num(); ++TextIndex) {
					DistancesToEscalators.Reset();
					bool bInReach = false;
					for (const FEscalatorOutline& Outline : EscalatorOutlines) {
						const FVector2D Offset = DirectionTexts[TextIndex].Position - Outline.Centre;
						const FVector2D Local(FVector2D::DotProduct(Offset, Outline.U), FVector2D::DotProduct(Offset, Perp(Outline.U)));
						const double Distance = FVector2D(FMath::Max(FMath::Abs(Local.X) - Outline.Size.X * 0.5, 0.0),
							FMath::Max(FMath::Abs(Local.Y) - Outline.Size.Y * 0.5, 0.0)).Size();
						DistancesToEscalators.Add(Distance <= EscalatorTextReachMetres ? Distance : -1.0);
						bInReach |= Distance <= EscalatorTextReachMetres;
					}
					if (bInReach) {
						ReachableTextIndices.Add(TextIndex);
						for (int32 EscalatorIndex = 0; EscalatorIndex < EscalatorOutlines.Num(); ++EscalatorIndex) {
							TextDistances[EscalatorIndex].Add(DistancesToEscalators[EscalatorIndex]);
						}
					}
				}
				const TArray<int32> MatchedTextColumns = MatchByLeastCost(TextDistances);
				for (int32 EscalatorIndex = 0; EscalatorIndex < EscalatorOutlines.Num(); ++EscalatorIndex) {
					const int32 Column = MatchedTextColumns.IsValidIndex(EscalatorIndex) ? MatchedTextColumns[EscalatorIndex] : INDEX_NONE;
					if (ReachableTextIndices.IsValidIndex(Column)) {
						FDxfObject& Escalator = Result.Objects[EscalatorOutlines[EscalatorIndex].ObjectIndex];
						const FDirectionText& Text = DirectionTexts[ReachableTextIndices[Column]];
						Escalator.bRunsDown = Text.bDown;
						Escalator.bRunsDownFromText = true;
						Result.DirectionTextIndices.Add(Text.TextIndex);
					}
				}
			}

		private:
			/** An escalator made, for AssignEscalatorDirections: its index in the result, its outline (metres about the origin, drawing axes) */
			struct FEscalatorOutline {
				int32 ObjectIndex = INDEX_NONE;
				FVector2D Centre = FVector2D::ZeroVector;
				FVector2D U = FVector2D(1.0, 0.0);
				FVector2D Size = FVector2D::ZeroVector;
			};

			/** The object role by the insert's own layer, or else by the layer most of its lines are on; Ignore if neither has one */
			EDxfLayerRole GetInsertRole(const FDxfInsert& Insert) const {
				const TPair<const FLayerFilter*, EDxfLayerRole> RoleFilters[] = { { &BoxFilter, EDxfLayerRole::Boxes }, { &PillarFilter, EDxfLayerRole::Pillars },
					{ &GantryFilter, EDxfLayerRole::Gantries }, { &EscalatorFilter, EDxfLayerRole::Escalators }, { &StairFilter, EDxfLayerRole::Stairs } };
				for (const int32 Layer : { Insert.Layer, Insert.LineLayer }) {
					for (const TPair<const FLayerFilter*, EDxfLayerRole>& RoleFilter : RoleFilters) {
						if (RoleFilter.Key->IsKept(Layer, Insert.Block)) {
							return RoleFilter.Value;
						}
					}
				}
				return EDxfLayerRole::Ignore;
			}

			/** Whether an object centred there (drawing units) is this floor's: IsOnFloor, or else in the keep area */
			bool IsOnThisFloor(const FVector2D& Centre) const {
				return IsOnFloor ? IsOnFloor(Centre) : IsInKeepArea(Settings.KeepArea, Centre);
			}

			static FDxfObject MakeObject(EDxfLayerRole Role, const FWallBox& Box) {
				FDxfObject Object;
				Object.Role = Role;
				Object.Box = Box;
				return Object;
			}

			/** False once over MaxObjects */
			bool AddObject(const FDxfObject& Object) {
				Result.Objects.Add(Object);
				Result.bTooMany = Result.Objects.Num() > MaxObjects;
				return !Result.bTooMany;
			}

			/** A pillar as tall as the floor allows: round (RadiusUnits > 0, drawing units) a Pillar as wide as its circle, else a box of its footprint */
			bool AddPillar(const FWallBox& Footprint, double RadiusUnits) {
				FDxfObject Pillar = MakeObject(EDxfLayerRole::Pillars, Footprint);
				Pillar.Box.Size.Z = PillarHeight;
				Pillar.bRound = RadiusUnits > 0.0;
				if (Pillar.bRound) {
					Pillar.Box.Size.X = 2.0 * RadiusUnits * MetresPerUnit;
					Pillar.Box.Size.Y = Pillar.Box.Size.X;
				}
				return AddObject(Pillar);
			}

			/**
			 * A gantry (metres about the origin, drawing axes): its passage's middle, its way through (unit), its length along
			 * that and its width; none if the passage is narrower than MinGantryPassageMetres. False once over MaxObjects
			 */
			bool AddGantry(const FVector2D& Centre, const FVector2D& Through, double Length, double Width) {
				if (Width < MinGantryPassageMetres || Length < MinSize) {
					return true;	// no passage: not a gantry (a card reader, a ticket machine)
				}
				FDxfObject Gantry = MakeObject(EDxfLayerRole::Gantries, MakeDirectedBox(Centre, Through, FVector2D(Length, Width), 0.0));
				Gantry.bAccessible = Width >= MinAccessibleGantryWidthMetres - 1e-3;
				return AddObject(Gantry);
			}

			/**
			 * The gantries of a gantry block: its cabinets (shapes at least MinCabinetAreaFraction of its largest, not lying
			 * inside another: a panel drawn in a cabinet) side by side across the passages, a gantry between each two beside
			 * each other (one for a single gantry, more for a bank); the way through the block's own axis along the passages,
			 * its positive way. Without two cabinets, or no passage between them: the insert's box less two
			 * GantryCabinetWidthMetres cabinets across its X, through along its Y
			 */
			bool AddGantries(const FDxfInsert& Insert, TConstArrayView<int32> ShapeIndices) {
				FVector2D BlockX, BlockY;
				GetInsertAxes(Insert, BlockX, BlockY);
				auto AddFromInsertBox = [&]() {
					return AddGantry((Insert.Centre - Origin) * MetresPerUnit, BlockY, Insert.Size.Y * MetresPerUnit,
						Insert.Size.X * MetresPerUnit - 2.0 * GantryCabinetWidthMetres);
				};
				const int32 LargestShapeIndex = FindLargestShapeIndex(Drawing, ShapeIndices);
				const double LargestArea = LargestShapeIndex != INDEX_NONE ? FBox2D(Drawing.Shapes[LargestShapeIndex].Points).GetArea() : 0.0;
				TArray<int32> CabinetShapeIndices;
				for (const int32 ShapeIndex : ShapeIndices) {
					const FBox2D Box(Drawing.Shapes[ShapeIndex].Points);
					const bool bInsideAnother = ShapeIndices.ContainsByPredicate([&](int32 Other) {
						const FBox2D OtherBox(Drawing.Shapes[Other].Points);
						return Other != ShapeIndex && OtherBox.GetArea() > Box.GetArea() && OtherBox.IsInsideOrOn(Box.Min) && OtherBox.IsInsideOrOn(Box.Max);
					});
					if (Box.GetArea() >= LargestArea * MinCabinetAreaFraction && !bInsideAnother) {
						CabinetShapeIndices.Add(ShapeIndex);
					}
				}
				if (CabinetShapeIndices.Num() < 2) {
					return AddFromInsertBox();
				}
				// Metres about the origin from here on. The cabinets lie along the block's axis their middles spread along
				// most, the passages across that
				TArray<FVector2D> CabinetMiddles;
				for (const int32 ShapeIndex : CabinetShapeIndices) {
					CabinetMiddles.Add((FBox2D(Drawing.Shapes[ShapeIndex].Points).GetCenter() - Origin) * MetresPerUnit);
				}
				auto SpreadAlong = [&CabinetMiddles](const FVector2D& Axis) {
					TInterval<double> Spread;
					for (const FVector2D& Middle : CabinetMiddles) {
						Spread.Include(FVector2D::DotProduct(Middle, Axis));
					}
					return Spread.Size();
				};
				const FVector2D Across = SpreadAlong(BlockX) >= SpreadAlong(BlockY) ? BlockX : BlockY;
				const FVector2D& ThroughAxis = Across == BlockX ? BlockY : BlockX;
				TArray<int32> CabinetsAcross;
				for (int32 CabinetIndex = 0; CabinetIndex < CabinetShapeIndices.Num(); ++CabinetIndex) {
					CabinetsAcross.Add(CabinetIndex);
				}
				CabinetsAcross.Sort([&](int32 A, int32 B) {
					return FVector2D::DotProduct(CabinetMiddles[A], Across) < FVector2D::DotProduct(CabinetMiddles[B], Across);
				});
				// Each cabinet's extent across and along
				auto Measure = [&](int32 CabinetIndex, TInterval<double>& OutAcross, TInterval<double>& OutAlong) {
					for (const FVector2D& Point : Drawing.Shapes[CabinetShapeIndices[CabinetIndex]].Points) {
						const FVector2D Metres = (Point - Origin) * MetresPerUnit;
						OutAcross.Include(FVector2D::DotProduct(Metres, Across));
						OutAlong.Include(FVector2D::DotProduct(Metres, ThroughAxis));
					}
				};
				const int32 ObjectsBefore = Result.Objects.Num();
				for (int32 Pair = 0; Pair + 1 < CabinetsAcross.Num(); ++Pair) {
					TInterval<double> LeftAcross, RightAcross, Along;
					Measure(CabinetsAcross[Pair], LeftAcross, Along);
					Measure(CabinetsAcross[Pair + 1], RightAcross, Along);
					const double Width = RightAcross.Min - LeftAcross.Max;
					const FVector2D Centre = Across * ((LeftAcross.Max + RightAcross.Min) * 0.5) + ThroughAxis * ((Along.Min + Along.Max) * 0.5);
					if (!AddGantry(Centre, ThroughAxis, Along.Size(), Width)) {
						return false;
					}
				}
				// No passage between its shapes (paddles drawn closed, cabinets drawn as lines): as one without cabinets
				return Result.Objects.Num() > ObjectsBefore || AddFromInsertBox();
			}

			/**
			 * An escalator from its outline (metres about the origin, drawing axes; U along its length): long enough for its
			 * landings and a run. Which way it runs is settled once they're all made (AssignEscalatorDirections)
			 */
			bool AddEscalator(const FVector2D& Centre, const FVector2D& U, const FVector2D& Size) {
				if (Size.X < 2.0 * EscalatorLandingMetres + MinEscalatorRunMetres || Size.Y < MinSize) {
					return true;
				}
				EscalatorOutlines.Add({ Result.Objects.Num(), Centre, U, Size });
				return AddObject(MakeObject(EDxfLayerRole::Escalators, MakeDirectedBox(Centre, U, Size, 0.0)));
			}

			/**
			 * A stair from its outline (metres about the origin, drawing axes; U along its longer side): long and wide enough
			 * for a flight (a tread isn't). Which end is its top, and along which side it runs, is settled once every floor is
			 * built (SiteImport::ResolveStairs)
			 */
			bool AddStair(const FVector2D& Centre, const FVector2D& U, const FVector2D& Size) {
				if (Size.X < MinStairRunMetres || Size.Y < FMath::Max(MinSize, MinStairWidthMetres)) {
					return true;
				}
				return AddObject(MakeObject(EDxfLayerRole::Stairs, MakeDirectedBox(Centre, U, Size, 0.0)));
			}

			const FDxfDrawing& Drawing;
			const FDxfSettings& Settings;
			const FVector2D Origin;
			const double MetresPerUnit;
			const double PillarHeight;
			const int32 MaxObjects;
			const double MinSize;
			const TFunction<bool(const FVector2D&)> IsOnFloor;
			const FLayerFilter BoxFilter;
			const FLayerFilter PillarFilter;
			const FLayerFilter GantryFilter;
			const FLayerFilter EscalatorFilter;
			const FLayerFilter StairFilter;
			TArray<FDirectionText> DirectionTexts;
			TArray<FEscalatorOutline> EscalatorOutlines;
			FDxfObjectsResult& Result;
		};
	}

	bool GetRectangleBox(TConstArrayView<FVector2D> Points, const FVector2D& Origin, double MetresPerUnit, FWallBox& OutBox) {
		FShapeFrame Frame;
		if (!GetShapeFrame(Points, Origin, MetresPerUnit, Frame) || !IsRectangle(Frame.PointsMetres)) {
			return false;
		}
		OutBox = MakeTurnedBox(Frame.ToDrawingAxes((Frame.Min + Frame.Max) * 0.5), Frame.U, Frame.GetSize(), 0.0);
		return true;
	}

	bool IsInKeepArea(const FBox2D& KeepArea, const FVector2D& Point) {
		return !KeepArea.bIsValid || KeepArea.IsInsideOrOn(Point);
	}

	TArray<int32> GetRoleShapeIndices(const FDxfDrawing& Drawing, const FDxfSettings& Settings, EDxfLayerRole Role) {
		TArray<int32> Indices;
		const FLayerFilter Filter(Drawing, Settings, false, Role);
		if (!Filter.HasAnyLayer()) {
			return Indices;
		}
		for (int32 Index = 0; Index < Drawing.Shapes.Num(); ++Index) {
			const FDxfShape& Shape = Drawing.Shapes[Index];
			if (Filter.IsKept(Shape.Layer, Shape.Block) && Shape.Points.Num() >= 3) {
				Indices.Add(Index);
			}
		}
		return Indices;
	}

	TArray<int32> GetRoleSegmentIndices(const FDxfDrawing& Drawing, const FDxfSettings& Settings, EDxfLayerRole Role) {
		TArray<int32> Indices;
		const FLayerFilter Filter(Drawing, Settings, false, Role);
		if (!Filter.HasAnyLayer()) {
			return Indices;
		}
		for (int32 Index = 0; Index < Drawing.Segments.Num(); ++Index) {
			if (Filter.IsWall(Drawing.Segments[Index])) {
				Indices.Add(Index);
			}
		}
		return Indices;
	}

	TArray<int32> GetFloorsShapeIndices(const FDxfDrawing& Drawing, const FDxfSettings& InSettings) {
		FDxfSettings Settings = InSettings;
		Settings.Sanitize();
		if (!Settings.bHasLayerRoles) {
			return TArray<int32>();	// no Floors layers
		}
		return GetRoleShapeIndices(Drawing, Settings, EDxfLayerRole::Floors);
	}

	TArray<FWallBox> BuildSlabsFromDxf(const FDxfDrawing& Drawing, const FDxfSettings& InSettings, int32 MaxSlabs, bool& OutTooMany,
		TArray<int32>* OutShapeIndices, TFunction<bool(int32 ShapeIndex)> IsShapeWanted) {
		OutTooMany = false;
		FDxfSettings Settings = InSettings;
		Settings.Sanitize();
		TArray<FWallBox> Slabs;
		if (OutShapeIndices) {
			OutShapeIndices->Reset();
		}
		const FVector2D Origin = GetDxfOrigin(Drawing, Settings);
		const double MetresPerUnit = GetMetresPerUnit(GetEffectiveUnits(Drawing, Settings));

		for (const int32 ShapeIndex : GetFloorsShapeIndices(Drawing, Settings)) {
			if (IsShapeWanted && !IsShapeWanted(ShapeIndex)) {
				continue;
			}
			const FDxfShape& Shape = Drawing.Shapes[ShapeIndex];
			if (!IsInKeepArea(Settings.KeepArea, FBox2D(Shape.Points).GetCenter())) {
				continue;
			}
			const int32 Added = AppendShapeBoxes(Shape.Points, Origin, MetresPerUnit, SlabThicknessMetres, MaxSlabs, MinObjectSizeMetres, Slabs);
			if (OutShapeIndices) {
				for (int32 Count = 0; Count < Added; ++Count) {
					OutShapeIndices->Add(ShapeIndex);
				}
			}
			if (Slabs.Num() > MaxSlabs) {
				OutTooMany = true;
				return Slabs;
			}
		}
		return Slabs;
	}

	FDxfObjectsResult BuildObjectsFromDxf(const FDxfDrawing& Drawing, const FDxfSettings& InSettings, double PillarHeightMetres, int32 MaxObjects,
		double MinObjectSize, TFunction<bool(const FVector2D& Centre)> IsOnFloor) {
		FDxfSettings Settings = InSettings;
		Settings.Sanitize();
		FDxfObjectsResult Result;
		if (!Settings.bHasLayerRoles) {
			return Result;	// no object layers
		}
		const double PillarHeight = FMath::Clamp(FMath::IsFinite(PillarHeightMetres) ? PillarHeightMetres : Settings.TopFloorPillarHeight, 0.05, 100.0);
		FObjectBuilder Builder(Drawing, Settings, PillarHeight, MaxObjects, FMath::Max(MinObjectSize, 0.01), MoveTemp(IsOnFloor), Result);
		TArray<bool> InsertMadeObject;
		if (Builder.AppendBarriers() && Builder.AppendInsertObjects(InsertMadeObject)) {
			Builder.AppendShapeObjects(InsertMadeObject);
		}
		Builder.AssignEscalatorDirections();
		return Result;
	}

	FString DecodeDxfText(FStringView Raw, bool bMText) {
		FString Out;
		Out.Reserve(Raw.Len());
		auto IsHex = [](TCHAR Char) { return FChar::IsHexDigit(Char); };
		for (int32 Index = 0; Index < Raw.Len(); ++Index) {
			const TCHAR Char = Raw[Index];
			const int32 Left = Raw.Len() - Index - 1;
			// %% codes, in TEXT and MTEXT
			if (Char == TEXT('%') && Left >= 2 && Raw[Index + 1] == TEXT('%')) {
				const TCHAR Code = FChar::ToLower(Raw[Index + 2]);
				if (Code == TEXT('c') || Code == TEXT('d') || Code == TEXT('p')) {
					Out.AppendChar(Code == TEXT('c') ? TEXT('\u2300') : Code == TEXT('d') ? TEXT('\u00B0') : TEXT('\u00B1'));
					Index += 2;
					continue;
				}
				if (Code == TEXT('u') || Code == TEXT('o') || Code == TEXT('k')) {
					Index += 2;	// underline, overline, strike on or off
					continue;
				}
				if (Code == TEXT('%')) {
					Out.AppendChar(TEXT('%'));
					Index += 2;
					continue;
				}
				if (Left >= 4 && FChar::IsDigit(Raw[Index + 2]) && FChar::IsDigit(Raw[Index + 3]) && FChar::IsDigit(Raw[Index + 4])) {
					const int32 Value = (Raw[Index + 2] - TEXT('0')) * 100 + (Raw[Index + 3] - TEXT('0')) * 10 + (Raw[Index + 4] - TEXT('0'));
					if (Value > 0) {
						Out.AppendChar(TCHAR(Value));
					}
					Index += 4;
					continue;
				}
			}
			// \U+XXXX: a Unicode character, in TEXT too (files before AutoCAD 2007 write non-ASCII characters so)
			if (Char == TEXT('\\') && Left >= 6 && (Raw[Index + 1] == TEXT('U') || Raw[Index + 1] == TEXT('u')) && Raw[Index + 2] == TEXT('+')
				&& IsHex(Raw[Index + 3]) && IsHex(Raw[Index + 4]) && IsHex(Raw[Index + 5]) && IsHex(Raw[Index + 6])) {
				Out.AppendChar(TCHAR(FParse::HexNumber(*FString(Raw.Mid(Index + 3, 4)))));
				Index += 6;
				continue;
			}
			if (!bMText) {
				Out.AppendChar(Char);
				continue;
			}
			// MTEXT formatting
			if (Char == TEXT('{') || Char == TEXT('}')) {
				continue;
			}
			if (Char != TEXT('\\') || Left < 1) {
				Out.AppendChar(Char);
				continue;
			}
			const TCHAR Code = Raw[++Index];
			switch (Code) {
			case TEXT('P'): case TEXT('X'): case TEXT('~'): Out.AppendChar(TEXT(' ')); break;
			case TEXT('\\'): case TEXT('{'): case TEXT('}'): Out.AppendChar(Code); break;
			case TEXT('f'): case TEXT('F'): case TEXT('H'): case TEXT('W'): case TEXT('C'): case TEXT('c'): case TEXT('T'):
			case TEXT('Q'): case TEXT('A'): case TEXT('S'): case TEXT('p'):
				while (Index + 1 < Raw.Len() && Raw[Index + 1] != TEXT(';')) {
					++Index;
				}
				++Index;	// the ;
				break;
			default: break;	// \L \l \O \o \K \k: underline, overline, strike on and off
			}
		}
		while (Out.ReplaceInline(TEXT("  "), TEXT(" ")) > 0) {
		}
		Out.TrimStartAndEndInline();
		return Out;
	}

	bool ShouldReadAsMetres(const FVector2D& PlanSizeMetres, int32 EffectiveUnits, double MinSizeMetres, double MaxSizeMetres) {
		const double Size = PlanSizeMetres.GetMax();
		if (EffectiveUnits == DxfUnitsMetres || Size <= 0.0 || Size >= MinSizeMetres) {
			return false;
		}
		const double InMetres = Size / GetMetresPerUnit(EffectiveUnits);
		return InMetres >= MinSizeMetres && InMetres <= MaxSizeMetres;
	}

	bool IsDrawingOriginInsideWallLayers(const FDxfDrawing& Drawing, const FDxfSettings& Settings) {
		const FBox2D Bounds = GetDxfPlanBounds(Drawing, Settings, false);
		if (!Bounds.bIsValid) {
			return false;
		}
		// A tenth of the plan's size in from every edge: a plan drawn from its corner at (0, 0) doesn't count
		constexpr double InsetShare = 0.1;
		const FBox2D Inner = Bounds.ExpandBy(-Bounds.GetSize().GetMin() * InsetShare);
		return Inner.bIsValid && Inner.Max.X > Inner.Min.X && Inner.Max.Y > Inner.Min.Y && Inner.IsInsideOrOn(FVector2D::ZeroVector);
	}

	FBox2D GetDxfOverviewBounds(const FDxfDrawing& Drawing) {
		FBox2D All(ForceInit);
		for (const FDxfSegment& Segment : Drawing.Segments) {
			All += Segment.A;
			All += Segment.B;
		}
		// Too few lines to tell strays from the drawing: all of them
		constexpr int32 MinLinesToTrim = 200;
		if (Drawing.Segments.Num() < MinLinesToTrim || !All.bIsValid) {
			return All;
		}
		// The middle 99.6 % of the lines' midpoints on each axis (at least one cut off each side), grown by a tenth of
		// its size; the lines wholly inside that: a few stray lines far away are left out, the drawing's own edges (and
		// everything near them) are kept
		TArray<double> Xs, Ys;
		Xs.Reserve(Drawing.Segments.Num());
		Ys.Reserve(Drawing.Segments.Num());
		for (const FDxfSegment& Segment : Drawing.Segments) {
			Xs.Add((Segment.A.X + Segment.B.X) * 0.5);
			Ys.Add((Segment.A.Y + Segment.B.Y) * 0.5);
		}
		Xs.Sort();
		Ys.Sort();
		const int32 Trim = FMath::Max(1, Drawing.Segments.Num() / 500);
		const FBox2D Core(FVector2D(Xs[Trim], Ys[Trim]), FVector2D(Xs[Xs.Num() - 1 - Trim], Ys[Ys.Num() - 1 - Trim]));
		const FBox2D Near = Core.ExpandBy(FMath::Max(Core.GetSize().GetMax() * 0.1, UE_KINDA_SMALL_NUMBER));
		FBox2D Kept(ForceInit);
		for (const FDxfSegment& Segment : Drawing.Segments) {
			if (Near.IsInside(Segment.A) && Near.IsInside(Segment.B)) {
				Kept += Segment.A;
				Kept += Segment.B;
			}
		}
		return Kept.bIsValid ? Kept : All;
	}

	FGrayImage RasterizeDxfOverview(const FDxfDrawing& Drawing, int32 MaxSize, FBox2D& OutBox) {
		OutBox = FBox2D(ForceInit);
		const FBox2D Bounds = GetDxfOverviewBounds(Drawing);
		if (!Bounds.bIsValid) {
			return FGrayImage();
		}
		MaxSize = FMath::Max(MaxSize, 16);
		// A small margin so lines on the edge show, and never a box of no width or height
		const double Margin = FMath::Max(Bounds.GetSize().GetMax() * 0.02, 1e-6);
		const FBox2D Framed = Bounds.ExpandBy(Margin);
		const FVector2D FramedSize = Framed.GetSize();
		const double UnitsPerPixel = FramedSize.GetMax() / MaxSize;

		FGrayImage Image;
		Image.Width = FMath::Clamp(FMath::CeilToInt(FramedSize.X / UnitsPerPixel - 1e-6), 1, MaxSize);
		Image.Height = FMath::Clamp(FMath::CeilToInt(FramedSize.Y / UnitsPerPixel - 1e-6), 1, MaxSize);
		Image.Pixels.Init(255, Image.Width * Image.Height);
		auto ToPixel = [&](const FVector2D& P) {
			return FVector2D((P.X - Framed.Min.X) / UnitsPerPixel, (Framed.Max.Y - P.Y) / UnitsPerPixel);
		};
		constexpr uint8 LineGrey = 40;
		for (const FDxfSegment& Segment : Drawing.Segments) {
			DrawLine(Image, ToPixel(Segment.A), ToPixel(Segment.B), LineGrey, false);
		}
		// Exactly what the pixels cover, so the panel maps clicks back without drift
		OutBox = FBox2D(FVector2D(Framed.Min.X, Framed.Max.Y - Image.Height * UnitsPerPixel),
			FVector2D(Framed.Min.X + Image.Width * UnitsPerPixel, Framed.Max.Y));
		return Image;
	}

	FDxfHighlightParts FindHighlightParts(const FDxfDrawing& Drawing, const FDxfHighlight& Highlight) {
		FDxfHighlightParts Parts;
		if (!Drawing.Layers.IsValidIndex(Highlight.Layer) && !Drawing.Blocks.IsValidIndex(Highlight.Block)) {
			return Parts;
		}
		for (int32 Index = 0; Index < Drawing.Segments.Num(); ++Index) {
			const FDxfSegment& Segment = Drawing.Segments[Index];
			if (Highlight.Matches(Segment)) {
				Parts.SegmentIndices.Add(Index);
				Parts.Bounds += Segment.A;
				Parts.Bounds += Segment.B;
			}
		}
		for (const FDxfInsert& Insert : Drawing.Inserts) {
			if (!Highlight.Matches(Insert)) {
				continue;
			}
			FVector2D BlockX, BlockY;
			GetInsertAxes(Insert, BlockX, BlockY);
			const FVector2D HalfX = BlockX * (Insert.Size.X * 0.5), HalfY = BlockY * (Insert.Size.Y * 0.5);
			for (const FVector2D& Corner : { Insert.Centre - HalfX - HalfY, Insert.Centre + HalfX - HalfY, Insert.Centre + HalfX + HalfY, Insert.Centre - HalfX + HalfY }) {
				Parts.InsertCorners.Add(Corner);
				Parts.Bounds += Corner;
			}
		}
		if (Drawing.Layers.IsValidIndex(Highlight.Layer)) {
			const FString& LayerName = Drawing.Layers[Highlight.Layer].Name;
			for (int32 Index = 0; Index < Drawing.Texts.Num(); ++Index) {
				if (Drawing.Texts[Index].Layer.Equals(LayerName, ESearchCase::IgnoreCase)) {
					Parts.TextIndices.Add(Index);
					Parts.Bounds += Drawing.Texts[Index].Position;
				}
			}
		}
		return Parts;
	}
}
