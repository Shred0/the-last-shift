#include "Flow/StdTransitionProgress.h"

#include "Settings/StdProjectSettings.h"

void FStdTransitionProgress::Reset(float CoveredTargetSeconds, bool bInMarkerRightToLeft)
{
	Bar = 0.f;
	Marker = 0.f;
	CoveredTarget = FMath::Max(CoveredTargetSeconds, 0.f);
	bMarkerRightToLeft = bInMarkerRightToLeft;
}

void FStdTransitionProgress::Report(float Fraction)
{
	Bar = FMath::Max(Bar, FMath::Clamp(Fraction, 0.f, 1.f));
}

void FStdTransitionProgress::UpdateCovered(float CoveredSeconds)
{
	if (HasMarker())
	{
		Marker = FMath::Max(Marker, FMath::Clamp(CoveredSeconds / CoveredTarget, 0.f, 1.f));
	}
}

void FStdTransitionProgress::FinishCovered()
{
	if (HasMarker())
	{
		Marker = 1.f;
	}
}

FStdTransitionLayout FStdTransitionLayout::Compute(const UStdProjectSettings& Settings, const FVector2f& ScreenSize, const FStdTransitionProgress& Progress, float Alpha)
{
	return Compute(Settings, ScreenSize, Progress, Alpha, false);
}

int32 FStdTransitionLayout::SheetFrame(const UStdProjectSettings& Settings, const FStdTransitionProgress& Progress)
{
	const int32 Cells = FMath::Clamp(Settings.TransitionMarkerSheetColumns, 1, 64) * FMath::Clamp(Settings.TransitionMarkerSheetRows, 1, 64);
	const int32 Frames = FMath::Clamp(Settings.TransitionMarkerSheetFrames, 1, Cells);
	const float FramesPerSecond = FMath::Clamp(Settings.TransitionMarkerSheetFramesPerSecond, 0.f, 120.f);
	const int32 Played = FMath::Max(FMath::FloorToInt(Progress.GetMarkerSeconds() * FramesPerSecond), 0);
	return Played % Frames;
}

FStdTransitionLayout FStdTransitionLayout::Compute(const UStdProjectSettings& Settings, const FVector2f& ScreenSize, const FStdTransitionProgress& Progress, float Alpha, bool bUseSheet)
{
	FStdTransitionLayout Layout;
	const float Opacity = FMath::Clamp(Alpha, 0.f, 1.f);
	if (Opacity <= 0.f || ScreenSize.X <= 0.f || ScreenSize.Y <= 0.f)
	{
		return Layout;
	}

	const float BarHeight = FMath::Clamp(Settings.TransitionProgressBarHeight, 1.f, 64.f);
	Layout.bShowBar = Settings.bTransitionProgressBar;
	if (Layout.bShowBar)
	{
		Layout.BarPosition = FVector2f(0.f, ScreenSize.Y - BarHeight);
		Layout.BarSize = FVector2f(ScreenSize.X * Progress.GetBarFraction(), BarHeight);
		Layout.BarColor = Settings.TransitionProgressBarColor;
		if (Settings.bUseStyle && Settings.bTransitionUsesStyleAccent)
		{
			const FLinearColor Accent = StdUIStyle::GetAccentColor();
			Layout.BarColor = FLinearColor(Accent.R, Accent.G, Accent.B, Settings.TransitionProgressBarColor.A);
		}
		Layout.BarColor.A *= Opacity;
	}

	Layout.bShowMarker = Settings.bTransitionMarker && Progress.HasMarker();
	if (Layout.bShowMarker)
	{
		const FVector2f Size(
			FMath::Clamp(static_cast<float>(Settings.TransitionMarkerSize.X), 1.f, FMath::Min(512.f, ScreenSize.X)),
			FMath::Clamp(static_cast<float>(Settings.TransitionMarkerSize.Y), 1.f, 512.f));
		const float Bottom = ScreenSize.Y - (Layout.bShowBar ? BarHeight : 0.f);
		Layout.MarkerSize = Size;
		Layout.MarkerPosition = FVector2f((ScreenSize.X - Size.X) * Progress.GetMarkerPosition(), Bottom - Size.Y);
		Layout.MarkerColor = Settings.TransitionMarkerColor;
		Layout.MarkerColor.A *= Opacity;

		if (bUseSheet)
		{
			// The sheet's frame: its centre where the plain marker's centre is (the same place and speed across the screen),
			// its bottom on the bar.
			const FVector2f SheetSize(
				FMath::Clamp(static_cast<float>(Settings.TransitionMarkerSheetSize.X), 1.f, FMath::Min(512.f, ScreenSize.X)),
				FMath::Clamp(static_cast<float>(Settings.TransitionMarkerSheetSize.Y), 1.f, 512.f));
			const int32 Columns = FMath::Clamp(Settings.TransitionMarkerSheetColumns, 1, 64);
			const int32 Rows = FMath::Clamp(Settings.TransitionMarkerSheetRows, 1, 64);
			const int32 Frame = SheetFrame(Settings, Progress);
			const FVector2f Cell(1.f / static_cast<float>(Columns), 1.f / static_cast<float>(Rows));
			const FVector2f CellMin(static_cast<float>(Frame % Columns) * Cell.X, static_cast<float>(Frame / Columns) * Cell.Y);
			Layout.bMarkerSheet = true;
			Layout.MarkerFrame = Frame;
			Layout.MarkerUV = FBox2f(CellMin, CellMin + Cell);
			Layout.bMarkerMirrored = Progress.IsMarkerRightToLeft() != Settings.bTransitionMarkerSheetFacesLeft;
			Layout.MarkerPosition = FVector2f(Layout.MarkerPosition.X + 0.5f * (Size.X - SheetSize.X), Bottom - SheetSize.Y);
			Layout.MarkerSize = SheetSize;
		}
	}
	return Layout;
}
