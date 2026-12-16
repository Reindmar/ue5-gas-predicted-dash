#include "UI/NetDemoDashTimeline.h"

#include "Engine/World.h"
#include "Measurement/NetDemoCorrectionHistory.h"
#include "Measurement/NetDemoDashHistory.h"
#include "Measurement/NetDemoStopwatch.h"

namespace
{
	constexpr int32 MaxDashes = 3;

	/** The time a track covers: a dash of one second that begins up to 0.8 s late. */
	constexpr double TrackSeconds = 1.8;

	constexpr float FontSize = 11.f;

	const FLinearColor EmptyTrack(1.f, 1.f, 1.f, 0.12f);
	const FLinearColor WaitingTrack(0.6f, 0.6f, 0.6f, 0.4f);

	/** Where the parts of a line of the timeline stand, in pixels. */
	struct FLayout
	{
		FSlateFontInfo Font;
		double LineHeight;
		double TrackLeft;
		double TrackWidth;

		double ToX(double SecondsSincePress) const
		{
			return TrackLeft + FMath::Clamp(SecondsSincePress / TrackSeconds, 0.0, 1.0) * TrackWidth;
		}
	};

	void DrawTrack(FNetDemoHudCanvas& HudCanvas, const FLayout& Layout, double Y, const FNetDemoDash& Dash, double StartSeconds)
	{
		const double Height = Layout.LineHeight * 0.6;
		const double Top = Y + (Layout.LineHeight - Height) * 0.5;
		HudCanvas.DrawPlate(FVector2D(Layout.TrackLeft, Top), FVector2D(Layout.TrackWidth, Height), EmptyTrack);

		FString Text = TEXT("not seen");
		if (StartSeconds > 0.0)
		{
			const double Delay = StartSeconds - Dash.PressSeconds;
			const double Left = Layout.ToX(Delay);
			HudCanvas.DrawPlate(FVector2D(Left, Top), FVector2D(Layout.ToX(Delay + Dash.DurationSeconds) - Left, Height), NetDemoHudColors::Good);
			Text = FString::Printf(TEXT("%+.0f ms"), Delay * 1000.0);
		}
		HudCanvas.DrawText(Text, FVector2D(Layout.TrackLeft + Layout.TrackWidth + HudCanvas.Scaled(8.f), Y), Layout.Font, NetDemoHudColors::Text);
	}

	/** Marks across the track of this player and, on the line above it, how far each correction moved the character. */
	void DrawCorrections(FNetDemoHudCanvas& HudCanvas, const FLayout& Layout, double Y, const FNetDemoDash& Dash,
		const TArray<FNetDemoCorrection>& Corrections)
	{
		double LabelEnd = 0.0;
		for (const FNetDemoCorrection& Correction : Corrections)
		{
			const double X = Layout.ToX(Correction.MoveSeconds - Dash.PressSeconds);
			HudCanvas.DrawPlate(FVector2D(X, Y), FVector2D(HudCanvas.Scaled(4.f), Layout.LineHeight), NetDemoHudColors::Bad);

			// Corrections come in quick succession; a number that would cover the one before it is left out.
			if (X >= LabelEnd)
			{
				const FString Label = FString::Printf(TEXT("%.0f cm"), FMath::Max(1.f, Correction.JumpDistance));
				HudCanvas.DrawText(Label, FVector2D(X, Y - Layout.LineHeight), Layout.Font, NetDemoHudColors::Bad);
				LabelEnd = X + HudCanvas.Measure(Label, Layout.Font).X + HudCanvas.Scaled(6.f);
			}
		}
	}
}

void NetDemoDashTimeline::Draw(FNetDemoHudCanvas& HudCanvas, const UWorld& World, int32 PlayerId,
	const FNetDemoHudCanvas::FPlacement& Placement)
{
	const UNetDemoDashHistory& History = *World.GetSubsystem<UNetDemoDashHistory>();
	const UNetDemoStopwatch& Stopwatch = *World.GetSubsystem<UNetDemoStopwatch>();
	const TArray<FNetDemoDash>& Dashes = History.GetDashes();
	const int32 NumShown = FMath::Min(MaxDashes, Dashes.Num());
	if (NumShown == 0)
	{
		return;
	}

	// The mode with the centimetres beside it, three tracks and half a line of space for each dash; a title and small print.
	constexpr double LinesPerDash = 4.5;
	FLayout Layout;
	Layout.Font = HudCanvas.MakeFont(FontSize);
	Layout.LineHeight = HudCanvas.Measure(TEXT("X"), Layout.Font).Y;
	const double Padding = HudCanvas.Scaled(10.f);
	const double NamesWidth = HudCanvas.Measure(TEXT("other player  "), Layout.Font).X;
	const double DelaysWidth = HudCanvas.Measure(TEXT("  +1000 ms"), Layout.Font).X;
	Layout.TrackWidth = HudCanvas.Scaled(230.f);
	const FVector2D Size(NamesWidth + Layout.TrackWidth + DelaysWidth + Padding * 2.0,
		Layout.LineHeight * (NumShown * LinesPerDash + 2.5) + Padding * 2.0);
	const FVector2D TopLeft = Placement.Position - Size * Placement.Pivot;
	Layout.TrackLeft = TopLeft.X + Padding + NamesWidth;
	HudCanvas.DrawPlate(TopLeft, Size);

	const double Left = TopLeft.X + Padding;
	double Y = TopLeft.Y + Padding;
	HudCanvas.DrawText(TEXT("Last dashes: who saw them when, after the key press"), FVector2D(Left, Y), Layout.Font, NetDemoHudColors::Dim);
	Y += Layout.LineHeight * 1.5;
	for (int32 Index = 0; Index < NumShown; ++Index)
	{
		const FNetDemoDash& Dash = Dashes.Last(Index);
		HudCanvas.DrawText(Dash.bAfter ? TEXT("AFTER") : TEXT("BEFORE"), FVector2D(Left, Y), HudCanvas.MakeFont(FontSize, true),
			Dash.bAfter ? NetDemoHudColors::Good : NetDemoHudColors::Bad);
		Y += Layout.LineHeight;

		const FNetDemoStopwatchRecord* Record = Stopwatch.FindRecord(PlayerId, Dash.PressSeconds);
		const TPair<const TCHAR*, double> Tracks[] = {
			{ TEXT("you"), Record ? Record->OwnerSeconds : 0.0 },
			{ TEXT("server"), Record ? Record->ServerSeconds : 0.0 },
			{ TEXT("other player"), Record ? Record->ObserverSeconds : 0.0 } };
		for (const TPair<const TCHAR*, double>& Track : Tracks)
		{
			HudCanvas.DrawText(Track.Key, FVector2D(Left, Y), Layout.Font, NetDemoHudColors::Text);
			if (Record)
			{
				DrawTrack(HudCanvas, Layout, Y, Dash, Track.Value);
			}
			else
			{
				HudCanvas.DrawPlate(FVector2D(Layout.TrackLeft, Y), FVector2D(Layout.TrackWidth, Layout.LineHeight * 0.9), WaitingTrack);
				HudCanvas.DrawText(TEXT("measuring…"), FVector2D(Layout.TrackLeft + Padding, Y), Layout.Font, NetDemoHudColors::Text);
			}

			if (Record && &Track == &Tracks[0])
			{
				DrawCorrections(HudCanvas, Layout, Y, Dash, History.FindCorrections(Dash));
			}
			Y += Layout.LineHeight;
		}
		Y += Layout.LineHeight * 0.5;
	}
	HudCanvas.DrawText(TEXT("one PC, shared clock"), FVector2D(Left, Y), Layout.Font, NetDemoHudColors::Dim);
}
