#include "UI/NetDemoHudCanvas.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"

namespace
{
	constexpr float DesignHeight = 1080.f;
	constexpr float MinScale = 0.6f;
	constexpr float MaxScale = 2.f;
	constexpr float MinFontSize = 9.f;
}

FNetDemoHudCanvas::FNetDemoHudCanvas(UCanvas& InCanvas, const UFont& InTypeface, float InTextScale)
	: Canvas(InCanvas)
	, Typeface(InTypeface)
	, Scale(FMath::Clamp(InCanvas.ClipY / DesignHeight, MinScale, MaxScale))
	, TextScale(InTextScale)
{
}

float FNetDemoHudCanvas::GetWidth() const
{
	return Canvas.ClipX;
}

float FNetDemoHudCanvas::GetHeight() const
{
	return Canvas.ClipY;
}

FSlateFontInfo FNetDemoHudCanvas::MakeFont(float Size, bool bBold) const
{
	const float FontSize = FMath::Max(MinFontSize, FMath::RoundToFloat(Scaled(Size) * TextScale));
	return FSlateFontInfo(&Typeface, FontSize, bBold ? TEXT("Bold") : TEXT("Regular"));
}

FVector2D FNetDemoHudCanvas::Measure(const FString& Text, const FSlateFontInfo& Font) const
{
	return FVector2D(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text, Font));
}

void FNetDemoHudCanvas::DrawPlate(const FVector2D& Position, const FVector2D& Size, const FLinearColor& Color)
{
	FCanvasTileItem Plate(Position, Size, Color);
	Plate.BlendMode = SE_BLEND_Translucent;
	Canvas.DrawItem(Plate);
}

void FNetDemoHudCanvas::DrawText(const FString& Text, const FVector2D& Position, const FSlateFontInfo& Font,
	const FLinearColor& Color)
{
	// Whole pixels: between two of them a glyph would be blurred.
	FCanvasTextItem Item(FVector2D(FMath::RoundToDouble(Position.X), FMath::RoundToDouble(Position.Y)), FText::FromString(Text), Font, Color);
	Item.BlendMode = SE_BLEND_Translucent;
	Canvas.DrawItem(Item);
}

FVector2D FNetDemoHudCanvas::DrawRows(TConstArrayView<FNetDemoHudRow> Rows, const FSlateFontInfo& Font,
	const FPlacement& Placement)
{
	const double Gap = Scaled(14.f);
	const FVector2D Padding(Scaled(10.f), Scaled(6.f));
	const double RowHeight = Measure(TEXT("X"), Font).Y;

	// A line of one cell may be longer than the first column without pushing the others aside.
	TArray<double> ColumnWidths;
	double Width = 0.0;
	for (const FNetDemoHudRow& Row : Rows)
	{
		if (Row.Cells.Num() == 1)
		{
			Width = FMath::Max(Width, Measure(Row.Cells[0], Font).X);
			continue;
		}
		ColumnWidths.SetNumZeroed(FMath::Max(ColumnWidths.Num(), Row.Cells.Num()));
		for (int32 Index = 0; Index < Row.Cells.Num(); ++Index)
		{
			ColumnWidths[Index] = FMath::Max(ColumnWidths[Index], Measure(Row.Cells[Index], Font).X + Gap);
		}
	}
	double ColumnsWidth = -Gap;
	for (const double ColumnWidth : ColumnWidths)
	{
		ColumnsWidth += ColumnWidth;
	}
	Width = FMath::Max(Width, ColumnsWidth);

	const FVector2D Size = FVector2D(Width, RowHeight * Rows.Num()) + Padding * 2.0;
	const FVector2D TopLeft = Placement.Position - Size * Placement.Pivot;
	DrawPlate(TopLeft, Size);

	FVector2D Cursor = TopLeft + Padding;
	for (const FNetDemoHudRow& Row : Rows)
	{
		double X = Cursor.X;
		for (int32 Index = 0; Index < Row.Cells.Num(); ++Index)
		{
			DrawText(Row.Cells[Index], FVector2D(X, Cursor.Y), Font, Row.Color);
			X += ColumnWidths.IsValidIndex(Index) ? ColumnWidths[Index] : 0.0;
		}
		Cursor.Y += RowHeight;
	}
	return Size;
}

FVector2D FNetDemoHudCanvas::DrawCaption(TConstArrayView<FNetDemoHudLine> Lines, const FPlacement& Placement, float Opacity)
{
	TArray<FVector2D> LineSizes;
	FVector2D Size = FVector2D::ZeroVector;
	for (const FNetDemoHudLine& Line : Lines)
	{
		FVector2D& LineSize = LineSizes.Add_GetRef(FVector2D::ZeroVector);
		for (const FNetDemoHudSpan& Span : Line.Spans)
		{
			const FVector2D SpanSize = Measure(Span.Text, Line.Font);
			LineSize = FVector2D(LineSize.X + SpanSize.X, FMath::Max(LineSize.Y, SpanSize.Y));
		}
		Size = FVector2D(FMath::Max(Size.X, LineSize.X), Size.Y + LineSize.Y);
	}

	const FVector2D Padding(Scaled(16.f), Scaled(6.f));
	const FVector2D PlateSize = Size + Padding * 2.0;
	const FVector2D TopLeft = Placement.Position - PlateSize * Placement.Pivot;
	DrawPlate(TopLeft, PlateSize, NetDemoHudColors::Plate.CopyWithNewOpacity(NetDemoHudColors::Plate.A * Opacity));

	double Y = TopLeft.Y + Padding.Y;
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		double X = TopLeft.X + (PlateSize.X - LineSizes[Index].X) * 0.5;
		for (const FNetDemoHudSpan& Span : Lines[Index].Spans)
		{
			DrawText(Span.Text, FVector2D(X, Y), Lines[Index].Font, Span.Color.CopyWithNewOpacity(Span.Color.A * Opacity));
			X += Measure(Span.Text, Lines[Index].Font).X;
		}
		Y += LineSizes[Index].Y;
	}
	return PlateSize;
}
