#pragma once

#include "Fonts/SlateFontInfo.h"

class UCanvas;
class UFont;

/** The HUD's colors: red is bad, green is good, the rest is text. */
namespace NetDemoHudColors
{
	inline const FLinearColor Good(0.04f, 0.7f, 0.1f);
	inline const FLinearColor Bad(1.f, 0.05f, 0.03f);
	inline const FLinearColor Text = FLinearColor::White;
	inline const FLinearColor Dim(0.45f, 0.45f, 0.45f);
	inline const FLinearColor Plate(0.f, 0.f, 0.f, 0.7f);
}

/** One line of a block of text: one cell, or several that line up with the cells of the other lines. */
struct FNetDemoHudRow
{
	TArray<FString> Cells;
	FLinearColor Color = NetDemoHudColors::Text;
};

/** A piece of a line of text in its own color. */
struct FNetDemoHudSpan
{
	FString Text;
	FLinearColor Color = NetDemoHudColors::Text;
};

/** A line of a caption: the lines of one caption may differ in size. */
struct FNetDemoHudLine
{
	TArray<FNetDemoHudSpan> Spans;
	FSlateFontInfo Font;
};

/**
 * Draws text and plates on a HUD's canvas. All sizes are given for a screen 1080 lines high and follow the real height, so a
 * video looks the same in any window. Glyphs are made in the size they are shown in, never stretched.
 * Lives for one frame, on the client that draws its HUD.
 */
class FNetDemoHudCanvas
{
public:
	/** The font must be one that makes its glyphs at run time: a canvas draws no other in a free size. */
	FNetDemoHudCanvas(UCanvas& InCanvas, const UFont& InTypeface, float InTextScale = 1.f);

	float GetWidth() const;
	float GetHeight() const;

	/** A length on a 1080-line screen, in pixels of this one. */
	float Scaled(float Length) const { return Length * Scale; }

	/** Size is in points. Small text stops shrinking where it would become hard to read. */
	FSlateFontInfo MakeFont(float Size, bool bBold = false) const;
	FVector2D Measure(const FString& Text, const FSlateFontInfo& Font) const;

	void DrawPlate(const FVector2D& Position, const FVector2D& Size, const FLinearColor& Color = NetDemoHudColors::Plate);
	void DrawText(const FString& Text, const FVector2D& Position, const FSlateFontInfo& Font, const FLinearColor& Color);

	/** Where a block of rows goes: Pivot is the point of the block that lands on Position, (0, 0) its top left corner. */
	struct FPlacement
	{
		FVector2D Position;
		FVector2D Pivot;
	};

	/** Draws rows one under another on a common plate and returns the size of the plate. */
	FVector2D DrawRows(TConstArrayView<FNetDemoHudRow> Rows, const FSlateFontInfo& Font, const FPlacement& Placement);

	/** Draws centred lines one under another on a common plate and returns the size of the plate. */
	FVector2D DrawCaption(TConstArrayView<FNetDemoHudLine> Lines, const FPlacement& Placement, float Opacity = 1.f);

private:
	UCanvas& Canvas;
	const UFont& Typeface;
	float Scale;
	float TextScale;
};
