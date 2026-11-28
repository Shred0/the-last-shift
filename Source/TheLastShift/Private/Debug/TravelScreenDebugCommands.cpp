// SPDX-License-Identifier: MIT

// tls.TravelScreenTest (Brief 6b, Brief 34): the travel screen's progress bar and walk marker on every kind of travel the run
// makes. It samples StdCore's flow every frame on the core ticker (so it survives map changes): bar and marker never going
// back, both at their end when the screen uncovers, the longest interval without a frame, and the run subsystem's record of
// each real step of an area build. Brief 34: the marker is the engineer's walk sheet; shots of the covered screen are taken
// through the screenshot delegate, which fires in the same frame as the paint it reads, so the marker's clock read in the
// handler is the clock of the pixels: every shot's figure is matched against the sheet's frames, the frame the clock gives
// must be the one shown. The entry lines come from the neutral fixture tables of NarrativeFixture, never from the rows of
// Narrative/ (Brief 7); only the label check measures every real label the travel screen can show. Development builds only.

#include "Debug/NarrativeFixture.h"
#include "Debug/TlsDebugCommon.h"
#include "Area/AreaGenerator.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/UserInterfaceSettings.h"
#include "Engine/World.h"
#include "Flow/StdFlowSubsystem.h"
#include "Flow/StdTransitionProgress.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Run/HomeAIComponent.h"
#include "Run/RunSubsystem.h"
#include "Run/TheLastShiftSettings.h"
#include "Settings/StdProjectSettings.h"
#include "TextChannel/TextChannelComponent.h"
#include "TheLastShift.h"
#include "Time/HomeStateSubsystem.h"
#include "UnrealClient.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWidget.h"
#include "Widgets/Text/STextBlock.h"

#if !UE_BUILD_SHIPPING

namespace TravelScreenDebug
{
	using TimeStateDebug::ResolveGameWorld;

	static UWorld* W() { return ResolveGameWorld(nullptr); }
	static URunSubsystem* Run() { return URunSubsystem::Get(W()); }
	static UHomeStateSubsystem* Home() { return UHomeStateSubsystem::Get(W()); }
	static int32 Act() { return URunSubsystem::GetActIndexOf(W()); }

	static UStdFlowSubsystem* Flow()
	{
		const UGameInstance* GI = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetGameInstance() : nullptr;
		if (!GI)
		{
			const UWorld* World = W();
			GI = World ? World->GetGameInstance() : nullptr;
		}
		return GI ? GI->GetSubsystem<UStdFlowSubsystem>() : nullptr;
	}

	static const FName HoldName(TEXT("TravelScreenTest"));

	// --- Frame sampler: what the travel screen showed, frame after frame ---

	struct FWatch
	{
		bool bArmed = false;
		bool bSawTransition = false;
		double LastFrame = -1.0;
		float MaxFrameGap = 0.f;
		EStdFlowState MaxGapState = EStdFlowState::Idle;
		/** Seconds since the travel started (Arm) at the end of the longest gap, and the gap around the map load. */
		float MaxGapAt = 0.f;
		float LoadGap = 0.f;
		double ArmTime = 0.0;
		bool bLoadSeen = false;
		float LastBar = 0.f;
		float LastMarker = 0.f;
		bool bBarBack = false;
		bool bMarkerBack = false;
		bool bBarShown = false;
		bool bMarkerShown = false;
		bool bBarShownWhileCovered = false;
		float BarAtFadeIn = -1.f;
		float MarkerAtFadeIn = -1.f;
		float MarkerBeforeFadeIn = -1.f;
		float CoveredBeforeFadeIn = -1.f;
		float LastFrameDelta = 0.f;
		int32 Frames = 0;
		// Brief 34: the sheet's frame on the marker's clock, sample after sample.
		bool bSheetShown = false;
		bool bRightToLeftSeen = false;
		int32 LastSheetFrame = INDEX_NONE;
		int32 StandingSamples = 0;
		bool bFrameRanWhileStanding = false;
		TSet<int32> SheetFramesSampled;
	};

	// --- Step runner (core ticker) ---

	struct FStep
	{
		FString Label;
		TFunction<float()> Do;
		TFunction<bool()> Until;
		float Timeout = 0.f;
	};

	// --- Shots (Brief 34) ---

	enum class EShotMode : uint8
	{
		None,
		/** Saved as it is (the frame measured when the sheet is on screen). */
		Plain,
		/** Every frame while covered on the travel into area 1: the quarter, half and three-quarter shots saved. */
		Crossing,
		/** Every frame while covered on the flight back: the shot at half the crossing saved. */
		Back,
		/** The covered screen held at the right edge. */
		Hold,
		/** The sheet emptied for the session: the plain block. */
		Block
	};

	/** The sheet's alpha, read from the texture's source (editor builds). */
	struct FSheet
	{
		bool bOk = false;
		FString Why;
		int32 Width = 0;
		int32 Height = 0;
		int32 Columns = 1;
		int32 Rows = 1;
		int32 Frames = 1;
		TArray<uint8> Alpha;
		TMap<FString, TArray<uint8>> MaskCache;
	};

	struct FMeasure
	{
		bool bValid = false;
		FString Why;
		int32 ClockFrame = INDEX_NONE;
		int32 FlowFrame = INDEX_NONE;
		float Fraction = 0.f;
		float CoveredSeconds = 0.f;
		bool bRightToLeft = false;
		bool bMirrored = false;
		/** The marker's rect in the shot's pixels. */
		int32 X0 = 0;
		int32 Y0 = 0;
		int32 Width = 0;
		int32 Height = 0;
		int32 Level = 0;
		int32 BestDx = 0;
		int32 BestDy = 0;
		int32 Mismatch = 0;
		int32 OtherMin = 0;
		int32 OtherFrame = INDEX_NONE;
		TArray<int32> Twins;
		/** Rows between the figure's lowest lit row and the bar's top (the marker's bottom edge). */
		int32 FootGap = -1;
		/** The marker's centre against the plain marker's centre at the same clock (the place before Brief 34), in pixels. */
		float CentreErrPx = 0.f;
		/** The rect's pixels at the best offset (black outside the shot). */
		TArray<FColor> Crop;

		bool Ok() const
		{
			return bValid && ClockFrame == FlowFrame && Mismatch * 2 <= OtherMin && Mismatch <= FMath::Max(1, Width * Height * 3 / 100)
				&& FMath::Abs(BestDx) <= 2 && FMath::Abs(BestDy) <= 2;
		}
	};

	struct FShots
	{
		FDelegateHandle Handle;
		EShotMode Auto = EShotMode::None;
		EShotMode Mode = EShotMode::None;
		FString Name;
		bool bInFlight = false;
		bool bTaken = false;
		double RequestTime = 0.0;
		FSheet Sheet;
		FSoftObjectPath SavedSheetSetting;
		bool bSheetSettingChanged = false;
		// Crossing into area 1.
		TArray<FMeasure> Crossing;
		bool bSaved[3] = { false, false, false };
		FMeasure AtQuarter[3];
		// Flight back.
		TArray<FMeasure> Back;
		FMeasure BackHalf;
		bool bBackHalf = false;
		// Hold.
		FMeasure HoldA;
		FMeasure HoldB;
		// Block.
		bool bBlockDone = false;
		// Plain shots measured.
		int32 PlainMeasured = 0;
	};
	static FShots GShots;

	struct FRun
	{
		FString Name;
		FString ShotTag;
		bool bQuitAtEnd = false;
		TArray<FStep> Steps;
		int32 Next = 0;
		int32 Passed = 0;
		int32 Failed = 0;
		double WaitUntilReal = 0.0;
		double ConditionStartReal = -1.0;
		bool bRunning = false;
		TWeakObjectPtr<UWorld> TravelFrom;
		FWatch Watch;
		TArray<FString> Kinds;
	};
	static FRun GRun;

	static void Check(bool bOk, const FString& What)
	{
		(bOk ? GRun.Passed : GRun.Failed) += 1;
		UE_LOG(LogTheLastShift, Log, TEXT("%s   %s  %s"), *GRun.Name, bOk ? TEXT("OK  ") : TEXT("FAIL"), *What);
	}

	static void Note(const FString& What)
	{
		UE_LOG(LogTheLastShift, Log, TEXT("%s   ..  %s"), *GRun.Name, *What);
	}

	static void RestoreSheetSetting()
	{
		if (GShots.bSheetSettingChanged)
		{
			GetMutableDefault<UStdProjectSettings>()->TransitionMarkerSheet = GShots.SavedSheetSetting;
			GShots.bSheetSettingChanged = false;
		}
	}

	static void Finish(const TCHAR* Why)
	{
		NarrativeFixture::Restore(W());
		RestoreSheetSetting();
		if (UStdFlowSubsystem* F = Flow())
		{
			F->RemoveCoverHold(HoldName);
		}
		if (GShots.Handle.IsValid())
		{
			UGameViewportClient::OnScreenshotCaptured().Remove(GShots.Handle);
			GShots.Handle.Reset();
		}
		GShots.Auto = EShotMode::None;
		GRun.bRunning = false;
		for (const FString& Kind : GRun.Kinds)
		{
			UE_LOG(LogTheLastShift, Log, TEXT("%s   kind  %s"), *GRun.Name, *Kind);
		}
		UE_LOG(LogTheLastShift, Log, TEXT("%s summary (%s): %d checks passed, %d failed%s."), *GRun.Name,
			GRun.Failed == 0 && GRun.Next >= GRun.Steps.Num() ? TEXT("PASS") : TEXT("FAIL"), GRun.Passed, GRun.Failed, Why);
		if (GRun.bQuitAtEnd)
		{
			FPlatformMisc::RequestExit(false, TEXT("tls.TravelScreenTest"));
		}
	}

	// --- The covered screen's widgets ---

	static TSharedPtr<SWidget> FindByType(const TSharedRef<SWidget>& Root, FName Type, int32 Depth = 0)
	{
		if (Root->GetType() == Type)
		{
			return Root;
		}
		if (Depth > 200)
		{
			return nullptr;
		}
		FChildren* Children = Root->GetAllChildren();
		for (int32 I = 0; Children && I < Children->Num(); ++I)
		{
			if (TSharedPtr<SWidget> Found = FindByType(Children->GetChildAt(I), Type, Depth + 1))
			{
				return Found;
			}
		}
		return nullptr;
	}

	static void CollectTexts(const TSharedRef<SWidget>& Root, TArray<TSharedRef<STextBlock>>& Out)
	{
		if (Root->GetType() == FName(TEXT("STextBlock")))
		{
			Out.Add(StaticCastSharedRef<STextBlock>(Root));
		}
		FChildren* Children = Root->GetAllChildren();
		for (int32 I = 0; Children && I < Children->Num(); ++I)
		{
			CollectTexts(Children->GetChildAt(I), Out);
		}
	}

	/** The covered screen's progress widget and where its paint lies in a shot of the game viewport (restricted to it). */
	struct FCoverGeometry
	{
		bool bOk = false;
		TSharedPtr<SWidget> Progress;
		FVector2f Local = FVector2f::ZeroVector;
		FVector2D Origin = FVector2D::ZeroVector;
		float Scale = 1.f;
		FVector2D ViewportSize = FVector2D::ZeroVector;

		FVector2D ToPixel(const FVector2f& L) const { return Origin + FVector2D(L.X, L.Y) * Scale; }
	};

	static FCoverGeometry CoverGeometry()
	{
		FCoverGeometry G;
		UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport : nullptr;
		TSharedPtr<SViewport> ViewportWidget = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
		if (!ViewportWidget.IsValid())
		{
			return G;
		}
		G.Progress = FindByType(ViewportWidget.ToSharedRef(), TEXT("SStdTransitionProgress"));
		if (!G.Progress.IsValid())
		{
			return G;
		}
		const FGeometry& PG = G.Progress->GetPaintSpaceGeometry();
		const FGeometry& VG = ViewportWidget->GetPaintSpaceGeometry();
		G.Local = FVector2f(static_cast<float>(PG.GetLocalSize().X), static_cast<float>(PG.GetLocalSize().Y));
		G.Origin = PG.GetAbsolutePosition() - VG.GetAbsolutePosition();
		G.Scale = PG.Scale;
		G.ViewportSize = VG.GetAbsoluteSize();
		G.bOk = G.Local.X > 0.f && G.Local.Y > 0.f;
		return G;
	}

	/**
	 * The covered screen as last painted: every non-empty text of StdCore's overlay, and whether the label, the bar and
	 * the marker overlap. False when the overlay is not found.
	 */
	static bool InspectCoveredScreen(const FString& Label, const FString& ExpectedText)
	{
		const FCoverGeometry G = CoverGeometry();
		const TSharedPtr<SWidget> Overlay = G.Progress ? G.Progress->GetParentWidget() : nullptr;
		if (!G.Progress || !Overlay)
		{
			Check(false, Label + TEXT(": StdCore's covered screen found in the viewport"));
			return false;
		}
		TArray<TSharedRef<STextBlock>> Texts;
		CollectTexts(Overlay.ToSharedRef(), Texts);
		TArray<FString> Shown;
		TSharedPtr<STextBlock> LabelBlock;
		for (const TSharedRef<STextBlock>& T : Texts)
		{
			if (!T->GetText().IsEmpty())
			{
				Shown.Add(T->GetText().ToString());
				LabelBlock = T;
			}
		}
		const bool bTextOk = ExpectedText.IsEmpty() ? Shown.Num() == 0 : (Shown.Num() == 1 && Shown[0] == ExpectedText);
		Check(bTextOk, FString::Printf(TEXT("%s: the covered screen shows %d texts [%s] (expected %s)"), *Label, Shown.Num(),
			*FString::Join(Shown, TEXT(" | ")), ExpectedText.IsEmpty() ? TEXT("none") : TEXT("only the entry line")));

		const FGeometry& ScreenGeometry = G.Progress->GetPaintSpaceGeometry();
		const FVector2f ScreenSize = G.Local;
		const UStdFlowSubsystem* F = Flow();
		// Brief 34: the layout the covered screen draws now (the sheet's frame when it is shown), from StdCore itself.
		const FStdTransitionLayout Layout = F ? F->ComputeTransitionLayout(ScreenSize) : FStdTransitionLayout();
		const float BarTop = ScreenSize.Y - UStdProjectSettings::Get()->TransitionProgressBarHeight;
		const float MarkerTop = Layout.bShowMarker ? Layout.MarkerPosition.Y : BarTop;
		float LabelBottom = -1.f;
		if (LabelBlock)
		{
			const FGeometry& LG = LabelBlock->GetPaintSpaceGeometry();
			const FVector2D Top = ScreenGeometry.AbsoluteToLocal(LG.GetAbsolutePosition());
			const FVector2D Size = LG.GetAbsoluteSize();
			LabelBottom = static_cast<float>(Top.Y + Size.Y / FMath::Max(ScreenGeometry.Scale, 0.01f));
		}
		Check(Layout.bShowBar && (!Layout.bShowMarker || Layout.MarkerPosition.Y + Layout.MarkerSize.Y <= BarTop + 0.01f) && LabelBottom < MarkerTop,
			FString::Printf(TEXT("%s: no overlap on a %.0fx%.0f screen (scale %.2f): label bottom %.1f, marker %.1f-%.1f (%s), bar %.1f-%.1f"), *Label,
				ScreenSize.X, ScreenSize.Y, ScreenGeometry.Scale, LabelBottom, MarkerTop, MarkerTop + Layout.MarkerSize.Y,
				Layout.bMarkerSheet ? TEXT("the sheet's frame") : TEXT("plain"), BarTop, ScreenSize.Y));
		return true;
	}

	// --- The sheet and the shots (Brief 34) ---

	static void LoadSheet()
	{
		FSheet& S = GShots.Sheet;
		S = FSheet();
		const UStdProjectSettings* Std = UStdProjectSettings::Get();
		S.Columns = FMath::Clamp(Std->TransitionMarkerSheetColumns, 1, 64);
		S.Rows = FMath::Clamp(Std->TransitionMarkerSheetRows, 1, 64);
		S.Frames = FMath::Clamp(Std->TransitionMarkerSheetFrames, 1, S.Columns * S.Rows);
		UTexture2D* Texture = Cast<UTexture2D>(Std->TransitionMarkerSheet.TryLoad());
		if (!Texture)
		{
			S.Why = TEXT("the sheet does not load");
			return;
		}
#if WITH_EDITORONLY_DATA
		TArray64<uint8> Data;
		if (Texture->Source.GetFormat() != TSF_BGRA8 || !Texture->Source.GetMipData(Data, 0))
		{
			S.Why = FString::Printf(TEXT("the sheet's source is not BGRA8 (format %d)"), static_cast<int32>(Texture->Source.GetFormat()));
			return;
		}
		S.Width = Texture->Source.GetSizeX();
		S.Height = Texture->Source.GetSizeY();
		S.Alpha.SetNumUninitialized(S.Width * S.Height);
		for (int32 I = 0; I < S.Width * S.Height; ++I)
		{
			S.Alpha[I] = Data[I * 4 + 3];
		}
		S.bOk = true;
#else
		S.Why = TEXT("the sheet's source pixels exist in editor builds only");
#endif
	}

	/** The sheet's alpha at a point of its texture (pixels, texel centres at .5), bilinear and clamped as the texture is. */
	static float SheetAlpha(float X, float Y)
	{
		const FSheet& S = GShots.Sheet;
		const float FX = FMath::Clamp(X - 0.5f, 0.f, static_cast<float>(S.Width - 1));
		const float FY = FMath::Clamp(Y - 0.5f, 0.f, static_cast<float>(S.Height - 1));
		const int32 X0 = FMath::FloorToInt(FX);
		const int32 Y0 = FMath::FloorToInt(FY);
		const int32 X1 = FMath::Min(X0 + 1, S.Width - 1);
		const int32 Y1 = FMath::Min(Y0 + 1, S.Height - 1);
		const float TX = FX - X0;
		const float TY = FY - Y0;
		auto A = [&S](int32 PX, int32 PY) { return static_cast<float>(S.Alpha[PY * S.Width + PX]); };
		return FMath::Lerp(FMath::Lerp(A(X0, Y0), A(X1, Y0), TX), FMath::Lerp(A(X0, Y1), A(X1, Y1), TX), TY);
	}

	/** Frame Frame of the sheet drawn at W x H pixels (mirrored or not), as a mask: alpha at or above half. */
	static const TArray<uint8>& RefMask(int32 Frame, int32 Width, int32 Height, bool bMirror)
	{
		FSheet& S = GShots.Sheet;
		const FString Key = FString::Printf(TEXT("%d_%d_%d_%d"), Frame, Width, Height, bMirror ? 1 : 0);
		if (const TArray<uint8>* Found = S.MaskCache.Find(Key))
		{
			return *Found;
		}
		TArray<uint8>& Mask = S.MaskCache.Add(Key);
		Mask.SetNumZeroed(Width * Height);
		const float CellW = static_cast<float>(S.Width) / S.Columns;
		const float CellH = static_cast<float>(S.Height) / S.Rows;
		const float CX = (Frame % S.Columns) * CellW;
		const float CY = (Frame / S.Columns) * CellH;
		for (int32 Y = 0; Y < Height; ++Y)
		{
			for (int32 X = 0; X < Width; ++X)
			{
				const int32 XS = bMirror ? Width - 1 - X : X;
				const float U = (XS + 0.5f) / Width * CellW;
				const float V = (Y + 0.5f) / Height * CellH;
				Mask[Y * Width + X] = SheetAlpha(CX + U, CY + V) >= 127.5f ? 1 : 0;
			}
		}
		return Mask;
	}

	static int32 Level(const FColor& C) { return FMath::Max3(C.R, C.G, C.B); }

	struct FShotPixels
	{
		int32 Width = 0;
		int32 Height = 0;
		TArray<FColor> Pixels;

		const FColor* At(int32 X, int32 Y) const { return X >= 0 && Y >= 0 && X < Width && Y < Height ? &Pixels[Y * Width + X] : nullptr; }
	};

	/** The marker on a shot taken now: the frame shown matched against the sheet's frames at the place the layout gives. */
	static FMeasure Measure(const FShotPixels& Shot)
	{
		FMeasure M;
		const UStdFlowSubsystem* F = Flow();
		const UStdProjectSettings* Std = UStdProjectSettings::Get();
		if (!F || !F->IsTransitioning() || F->GetOverlayAlpha() < 1.f || F->GetState() == EStdFlowState::FadingIn)
		{
			M.Why = TEXT("the screen is not covered");
			return M;
		}
		if (!F->IsTransitionMarkerSheetShown())
		{
			M.Why = TEXT("no sheet shown");
			return M;
		}
		const FCoverGeometry G = CoverGeometry();
		if (!G.bOk || !GShots.Sheet.bOk)
		{
			M.Why = !G.bOk ? TEXT("the covered screen is not found") : GShots.Sheet.Why;
			return M;
		}
		const FStdTransitionLayout L = F->ComputeTransitionLayout(G.Local);
		M.ClockFrame = L.MarkerFrame;
		M.FlowFrame = F->GetTransitionMarkerFrame();
		M.Fraction = F->GetTransitionMarkerFraction();
		M.CoveredSeconds = F->GetCoveredSeconds();
		M.bRightToLeft = F->IsTransitionMarkerRightToLeft();
		M.bMirrored = L.bMarkerMirrored;

		// The place before Brief 34: the plain marker's layout at the same clock.
		FStdTransitionProgress Before;
		Before.Reset(F->GetMinCoveredSeconds(), M.bRightToLeft);
		Before.UpdateCovered(M.Fraction * F->GetMinCoveredSeconds());
		const FStdTransitionLayout Old = FStdTransitionLayout::Compute(*Std, G.Local, Before, 1.f, false);
		M.CentreErrPx = FMath::Abs((L.MarkerPosition.X + 0.5f * L.MarkerSize.X) - (Old.MarkerPosition.X + 0.5f * Old.MarkerSize.X)) * G.Scale;

		const FVector2D P0 = G.ToPixel(L.MarkerPosition);
		const FVector2D P1 = G.ToPixel(L.MarkerPosition + L.MarkerSize);
		M.X0 = FMath::RoundToInt(P0.X);
		M.Y0 = FMath::RoundToInt(P0.Y);
		M.Width = FMath::Max(FMath::RoundToInt(P1.X) - M.X0, 1);
		M.Height = FMath::Max(FMath::RoundToInt(P1.Y) - M.Y0, 1);
		M.bValid = true;
		// The bar (in the accent, brighter than the figure) lies under the marker: rows from its top down are never the figure's.
		const int32 BarTopPx = FMath::RoundToInt(G.ToPixel(FVector2f(0.f, G.Local.Y - FMath::Clamp(Std->TransitionProgressBarHeight, 1.f, 64.f))).Y);

		constexpr int32 Margin = 3;
		for (int32 Y = M.Y0 - Margin; Y < FMath::Min(M.Y0 + M.Height + Margin, BarTopPx); ++Y)
		{
			for (int32 X = M.X0 - Margin; X < M.X0 + M.Width + Margin; ++X)
			{
				if (const FColor* C = Shot.At(X, Y))
				{
					M.Level = FMath::Max(M.Level, Level(*C));
				}
			}
		}
		const int32 Area = M.Width * M.Height;
		if (M.Level < 16)
		{
			M.Why = TEXT("nothing drawn at the marker's place");
			M.Mismatch = Area;
			return M;
		}
		auto Lit = [&Shot, &M, BarTopPx](int32 X, int32 Y, bool& bInside)
		{
			const FColor* C = Y < BarTopPx ? Shot.At(X, Y) : nullptr;
			bInside = C != nullptr;
			return C && Level(*C) * 2 > M.Level;
		};
		auto Mismatch = [&](const TArray<uint8>& Ref, int32 Dx, int32 Dy)
		{
			int32 N = 0;
			for (int32 Y = 0; Y < M.Height; ++Y)
			{
				for (int32 X = 0; X < M.Width; ++X)
				{
					bool bInside = false;
					const bool bLit = Lit(M.X0 + Dx + X, M.Y0 + Dy + Y, bInside);
					N += bInside && bLit != (Ref[Y * M.Width + X] != 0) ? 1 : 0;
				}
			}
			return N;
		};
		const int32 Frames = GShots.Sheet.Frames;
		const int32 Clock = FMath::Clamp(M.ClockFrame, 0, Frames - 1);
		const TArray<uint8>& ClockRef = RefMask(Clock, M.Width, M.Height, M.bMirrored);
		M.Mismatch = MAX_int32;
		for (int32 Dy = -Margin; Dy <= Margin; ++Dy)
		{
			for (int32 Dx = -Margin; Dx <= Margin; ++Dx)
			{
				const int32 N = Mismatch(ClockRef, Dx, Dy);
				if (N < M.Mismatch || (N == M.Mismatch && FMath::Abs(Dx) + FMath::Abs(Dy) < FMath::Abs(M.BestDx) + FMath::Abs(M.BestDy)))
				{
					M.Mismatch = N;
					M.BestDx = Dx;
					M.BestDy = Dy;
				}
			}
		}
		// Frames whose silhouette is the clock frame's (within 1% of the rect) cannot be told from it: they are its twins.
		M.OtherMin = MAX_int32;
		for (int32 K = 0; K < Frames; ++K)
		{
			if (K == Clock)
			{
				continue;
			}
			const TArray<uint8>& Ref = RefMask(K, M.Width, M.Height, M.bMirrored);
			int32 RefDiff = 0;
			for (int32 I = 0; I < Area; ++I)
			{
				RefDiff += (Ref[I] != 0) != (ClockRef[I] != 0) ? 1 : 0;
			}
			if (RefDiff * 100 < Area)
			{
				M.Twins.Add(K);
				continue;
			}
			const int32 N = Mismatch(Ref, M.BestDx, M.BestDy);
			if (N < M.OtherMin)
			{
				M.OtherMin = N;
				M.OtherFrame = K;
			}
		}
		M.Crop.SetNumZeroed(Area);
		int32 Lowest = -1;
		for (int32 Y = 0; Y < M.Height; ++Y)
		{
			for (int32 X = 0; X < M.Width; ++X)
			{
				const int32 SY = M.Y0 + M.BestDy + Y;
				const FColor* C = SY < BarTopPx ? Shot.At(M.X0 + M.BestDx + X, SY) : nullptr;
				M.Crop[Y * M.Width + X] = C ? *C : FColor::Black;
				if (C && Level(*C) * 2 > M.Level)
				{
					Lowest = Y;
				}
			}
		}
		M.FootGap = Lowest >= 0 ? M.Height - 1 - Lowest : -1;
		return M;
	}

	static FString Describe(const FMeasure& M)
	{
		if (!M.bValid)
		{
			return FString::Printf(TEXT("not measured (%s)"), *M.Why);
		}
		return FString::Printf(TEXT("clock frame %d (flow %d) at %.3f of the crossing, %.2f s covered%s: %d px of %d x %d differ from it (offset %+d,%+d), %d from the nearest other silhouette (frame %d; twins %s), figure level %d, feet %d px above the bar, centre %.2f px from the plain marker's"),
			M.ClockFrame, M.FlowFrame, M.Fraction, M.CoveredSeconds, M.bMirrored ? TEXT(", mirrored") : TEXT(""), M.Mismatch, M.Width, M.Height, M.BestDx, M.BestDy,
			M.OtherMin, M.OtherFrame, *FString::JoinBy(M.Twins, TEXT("/"), [](int32 K) { return FString::FromInt(K); }), M.Level, M.FootGap, M.CentreErrPx);
	}

	static FString ShotPath(const FString& Name)
	{
		const FString File = GRun.ShotTag.IsEmpty() ? Name : FString::Printf(TEXT("%s_%s"), *Name, *GRun.ShotTag);
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Screenshots"), TEXT("Brief34"), File + TEXT(".png")));
	}

	static void SavePng(const FString& Name, int32 Width, int32 Height, const TArray<FColor>& Pixels)
	{
		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(Width, Height, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
		const FString Path = ShotPath(Name);
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		FFileHelper::SaveArrayToFile(Png, *Path);
		Note(FString::Printf(TEXT("screenshot %s (%d x %d)"), *Path, Width, Height));
	}

	static bool SameFigure(int32 A, int32 B)
	{
		if (A == B)
		{
			return true;
		}
		// The sheet's twins: frames whose silhouettes are the same at the drawn size.
		for (const FMeasure& M : GShots.Crossing)
		{
			if (M.ClockFrame == A && M.Twins.Contains(B))
			{
				return true;
			}
		}
		return false;
	}

	/** The plain block on a shot (the sheet emptied): every pixel above the bar black but the block's, the block one colour. */
	static void CheckBlock(const FShotPixels& Shot)
	{
		const UStdFlowSubsystem* F = Flow();
		const FCoverGeometry G = CoverGeometry();
		if (!F || !G.bOk)
		{
			Check(false, TEXT("sheet emptied: the covered screen found for its shot"));
			return;
		}
		const FStdTransitionLayout L = F->ComputeTransitionLayout(G.Local);
		const FStdTransitionLayout Plain = FStdTransitionLayout::Compute(*UStdProjectSettings::Get(), G.Local, [F]()
		{
			FStdTransitionProgress P;
			P.Reset(F->GetMinCoveredSeconds(), F->IsTransitionMarkerRightToLeft());
			P.Report(F->GetTransitionProgress());
			P.UpdateCovered(F->GetTransitionMarkerFraction() * F->GetMinCoveredSeconds());
			return P;
		}(), 1.f, false);
		Check(!F->IsTransitionMarkerSheetShown() && F->GetTransitionMarkerFrame() == INDEX_NONE && !L.bMarkerSheet && L.bShowMarker,
			FString::Printf(TEXT("sheet emptied for the session: no sheet shown (frame %d), the plain marker %.0f x %.0f"), F->GetTransitionMarkerFrame(), L.MarkerSize.X, L.MarkerSize.Y));
		Check(L.MarkerPosition.Equals(Plain.MarkerPosition, 0.001f) && L.MarkerSize.Equals(Plain.MarkerSize, 0.001f) && L.MarkerColor.Equals(Plain.MarkerColor),
			FString::Printf(TEXT("sheet emptied: the layout is the plain marker's (%.2f,%.2f %.0fx%.0f against %.2f,%.2f %.0fx%.0f)"),
				L.MarkerPosition.X, L.MarkerPosition.Y, L.MarkerSize.X, L.MarkerSize.Y, Plain.MarkerPosition.X, Plain.MarkerPosition.Y, Plain.MarkerSize.X, Plain.MarkerSize.Y));
		const FVector2D P0 = G.ToPixel(L.MarkerPosition);
		const FVector2D P1 = G.ToPixel(L.MarkerPosition + L.MarkerSize);
		const int32 BX0 = FMath::RoundToInt(P0.X);
		const int32 BY0 = FMath::RoundToInt(P0.Y);
		const int32 BX1 = FMath::RoundToInt(P1.X);
		const int32 BY1 = FMath::RoundToInt(P1.Y);
		TArray<int32> Inside;
		for (int32 Y = BY0 + 1; Y < BY1 - 1; ++Y)
		{
			for (int32 X = BX0 + 1; X < BX1 - 1; ++X)
			{
				if (const FColor* C = Shot.At(X, Y))
				{
					Inside.Add(Level(*C));
				}
			}
		}
		Inside.Sort();
		const int32 BlockLevel = Inside.Num() > 0 ? Inside[Inside.Num() / 2] : 0;
		int32 BadInside = 0;
		for (int32 V : Inside)
		{
			BadInside += FMath::Abs(V - BlockLevel) > 1 ? 1 : 0;
		}
		// Above the bar, from 40 px over the block down to the bar's top, across the whole screen.
		int32 BadOutside = 0;
		int32 MinX = MAX_int32, MinY = MAX_int32, MaxX = -1, MaxY = -1;
		for (int32 Y = FMath::Max(BY0 - 40, 0); Y < BY1; ++Y)
		{
			for (int32 X = 0; X < Shot.Width; ++X)
			{
				const FColor* C = Shot.At(X, Y);
				if (!C || Level(*C) <= 2)
				{
					continue;
				}
				MinX = FMath::Min(MinX, X); MaxX = FMath::Max(MaxX, X); MinY = FMath::Min(MinY, Y); MaxY = FMath::Max(MaxY, Y);
				const bool bEdge = X >= BX0 - 1 && X <= BX1 && Y >= BY0 - 1 && Y <= BY1;
				BadOutside += bEdge ? 0 : 1;
			}
		}
		Check(BlockLevel > 10 && BadInside == 0 && BadOutside == 0 && FMath::Abs(MinX - BX0) <= 1 && FMath::Abs(MaxX + 1 - BX1) <= 1
			&& FMath::Abs(MinY - BY0) <= 1 && FMath::Abs(MaxY + 1 - BY1) <= 1,
			FString::Printf(TEXT("sheet emptied: the covered screen shows the plain block: level %d, %d of %d inner pixels off it, %d lit pixels outside it above the bar, lit box x %d-%d y %d-%d against the layout's %d-%d %d-%d"),
				BlockLevel, BadInside, Inside.Num(), BadOutside, MinX, MaxX + 1, MinY, MaxY + 1, BX0, BX1, BY0, BY1));
	}

	static void HandleShot(int32 Width, int32 Height, const TArray<FColor>& Pixels)
	{
		FShotPixels Shot;
		Shot.Width = Width;
		Shot.Height = Height;
		Shot.Pixels = Pixels;
		for (FColor& C : Shot.Pixels)
		{
			C.A = 255;
		}
		const EShotMode Mode = GShots.Mode;
		const FString Name = GShots.Name;
		GShots.bInFlight = false;
		GShots.bTaken = true;
		GShots.Mode = EShotMode::None;
		const FCoverGeometry G = CoverGeometry();
		if (G.bOk && (FMath::Abs(G.ViewportSize.X - Width) > 1.0 || FMath::Abs(G.ViewportSize.Y - Height) > 1.0))
		{
			Note(FString::Printf(TEXT("shot %d x %d against the viewport's %.0f x %.0f"), Width, Height, G.ViewportSize.X, G.ViewportSize.Y));
		}
		switch (Mode)
		{
		case EShotMode::Crossing:
		{
			const FMeasure M = Measure(Shot);
			if (!M.bValid)
			{
				return;
			}
			GShots.Crossing.Add(M);
			static const float Quarters[3] = { 0.25f, 0.5f, 0.75f };
			static const TCHAR* Names[3] = { TEXT("Area1_Covered_Quarter"), TEXT("Area1_Covered_Half"), TEXT("Area1_Covered_ThreeQuarters") };
			for (int32 Q = 0; Q < 3; ++Q)
			{
				if (!GShots.bSaved[Q] && M.Fraction >= Quarters[Q])
				{
					GShots.bSaved[Q] = true;
					GShots.AtQuarter[Q] = M;
					SavePng(Names[Q], Width, Height, Shot.Pixels);
					break;
				}
			}
			return;
		}
		case EShotMode::Back:
		{
			const FMeasure M = Measure(Shot);
			if (!M.bValid)
			{
				return;
			}
			GShots.Back.Add(M);
			// The way out's figure at half the crossing, drawn in a box of the same pixels (its width rounds to 76 or 77 by its place).
			if (!GShots.bBackHalf && GShots.bSaved[1] && M.Fraction >= 0.5f && SameFigure(GShots.AtQuarter[1].ClockFrame, M.ClockFrame)
				&& M.Width == GShots.AtQuarter[1].Width && M.Height == GShots.AtQuarter[1].Height)
			{
				GShots.bBackHalf = true;
				GShots.BackHalf = M;
				SavePng(TEXT("FlightBack_Half"), Width, Height, Shot.Pixels);
			}
			return;
		}
		case EShotMode::Hold:
		{
			const FMeasure M = Measure(Shot);
			(Name.EndsWith(TEXT("A")) ? GShots.HoldA : GShots.HoldB) = M;
			SavePng(Name, Width, Height, Shot.Pixels);
			return;
		}
		case EShotMode::Block:
			GShots.bBlockDone = true;
			CheckBlock(Shot);
			SavePng(Name, Width, Height, Shot.Pixels);
			return;
		case EShotMode::Plain:
		{
			SavePng(Name, Width, Height, Shot.Pixels);
			const FMeasure M = Measure(Shot);
			if (M.bValid)
			{
				++GShots.PlainMeasured;
				Check(M.Ok(), FString::Printf(TEXT("%s: the frame shown is the clock's: %s"), *Name, *Describe(M)));
			}
			return;
		}
		default:
			return;
		}
	}

	static void RequestShot(EShotMode Mode, const FString& Name)
	{
		if (!GShots.Handle.IsValid())
		{
			GShots.Handle = UGameViewportClient::OnScreenshotCaptured().AddStatic(&HandleShot);
		}
		GShots.Mode = Mode;
		GShots.Name = Name;
		GShots.bInFlight = true;
		GShots.bTaken = false;
		GShots.RequestTime = FPlatformTime::Seconds();
		// The game viewport only (its pixels are the overlay's paint space), with the UI.
		FScreenshotRequest::RequestScreenshot(FString(), true, false, false, FIntRect(), true);
	}

	static void Shot(const FString& Name)
	{
		RequestShot(EShotMode::Plain, Name);
	}

	static void SampleFrame()
	{
		FWatch& Wt = GRun.Watch;
		const double Now = FPlatformTime::Seconds();
		const UStdFlowSubsystem* F = Flow();
		if (!Wt.bArmed || !F)
		{
			Wt.LastFrame = Now;
			return;
		}
		const float Gap = Wt.LastFrame > 0.0 ? static_cast<float>(Now - Wt.LastFrame) : 0.f;
		Wt.LastFrame = Now;
		if (!F->IsTransitioning())
		{
			return;
		}
		Wt.bSawTransition = true;
		++Wt.Frames;
		if (Gap > Wt.MaxFrameGap)
		{
			Wt.MaxFrameGap = Gap;
			Wt.MaxGapState = F->GetState();
			Wt.MaxGapAt = static_cast<float>(Now - Wt.ArmTime);
		}
		// The first frame after the new map has arrived ends the interval that holds the blocking load.
		if (!Wt.bLoadSeen && F->GetState() == EStdFlowState::WaitingToFadeIn)
		{
			Wt.bLoadSeen = true;
			Wt.LoadGap = Gap;
		}
		const float Bar = F->GetTransitionProgress();
		const float Marker = F->GetTransitionMarkerFraction();
		Wt.bBarBack |= Bar + KINDA_SMALL_NUMBER < Wt.LastBar;
		Wt.bMarkerBack |= Marker + KINDA_SMALL_NUMBER < Wt.LastMarker;
		// Brief 34: the sheet's frame never runs on while the marker stands.
		const int32 SheetFrame = F->GetTransitionMarkerFrame();
		if (SheetFrame != INDEX_NONE)
		{
			Wt.bSheetShown = true;
			Wt.SheetFramesSampled.Add(SheetFrame);
			if (Wt.LastSheetFrame != INDEX_NONE && Marker == Wt.LastMarker)
			{
				++Wt.StandingSamples;
				Wt.bFrameRanWhileStanding |= SheetFrame != Wt.LastSheetFrame;
			}
		}
		Wt.LastSheetFrame = SheetFrame;
		Wt.bRightToLeftSeen |= F->IsTransitionMarkerShown() && F->IsTransitionMarkerRightToLeft();
		Wt.LastBar = Bar;
		Wt.LastMarker = Marker;
		Wt.bBarShown |= F->IsTransitionProgressBarShown();
		Wt.bMarkerShown |= F->IsTransitionMarkerShown();
		Wt.bBarShownWhileCovered |= F->IsTransitionProgressBarShown() && F->GetOverlayAlpha() >= 1.f;
		if (F->GetState() == EStdFlowState::WaitingToFadeIn)
		{
			Wt.MarkerBeforeFadeIn = Marker;
			Wt.CoveredBeforeFadeIn = F->GetCoveredSeconds();
			Wt.LastFrameDelta = Gap;
		}
		if (F->GetState() == EStdFlowState::FadingIn && Wt.BarAtFadeIn < 0.f)
		{
			Wt.BarAtFadeIn = Bar;
			Wt.MarkerAtFadeIn = Marker;
		}

		// Brief 34: a shot every frame while the screen is covered, one at a time.
		// A request lost across a map change is asked again: a quarter of a second is several frames.
		if (GShots.bInFlight && Now - GShots.RequestTime > 0.25)
		{
			GShots.bInFlight = false;
		}
		if (GShots.Auto != EShotMode::None && !GShots.bInFlight && F->GetOverlayAlpha() >= 1.f && F->GetState() != EStdFlowState::FadingIn
			&& F->IsTransitionMarkerShown())
		{
			RequestShot(GShots.Auto, FString());
		}
	}

	static bool TickRun(float)
	{
		if (!GRun.bRunning)
		{
			return false;
		}
		SampleFrame();
		const double Now = FPlatformTime::Seconds();
		if (Now < GRun.WaitUntilReal)
		{
			return true;
		}
		if (GRun.Next >= GRun.Steps.Num())
		{
			Finish(TEXT(""));
			return false;
		}
		FStep& Step = GRun.Steps[GRun.Next];
		if (Step.Until)
		{
			if (GRun.ConditionStartReal < 0.0)
			{
				GRun.ConditionStartReal = Now;
			}
			const bool bMet = Step.Until();
			const bool bTimedOut = Now - GRun.ConditionStartReal > Step.Timeout;
			if (!bMet && !bTimedOut)
			{
				return true;
			}
			Check(bMet, FString::Printf(TEXT("%s (waited %.2f s%s)"), *Step.Label, Now - GRun.ConditionStartReal, bTimedOut && !bMet ? TEXT(", TIMEOUT") : TEXT("")));
			GRun.ConditionStartReal = -1.0;
			if (!bMet)
			{
				Finish(*FString::Printf(TEXT(", aborted at step '%s'"), *Step.Label));
				return false;
			}
		}
		++GRun.Next;
		const float Delay = Step.Do ? Step.Do() : 0.f;
		if (Delay < 0.f)
		{
			Finish(*FString::Printf(TEXT(", aborted at step '%s'"), *Step.Label));
			return false;
		}
		GRun.WaitUntilReal = Now + Delay;
		return true;
	}

	static FStep Do(const FString& Label, TFunction<float()> Fn)
	{
		FStep Step;
		Step.Label = Label;
		Step.Do = MoveTemp(Fn);
		return Step;
	}

	static FStep WaitFor(const FString& Label, TFunction<bool()> Until, float Timeout, TFunction<float()> Then = nullptr)
	{
		FStep Step;
		Step.Label = Label;
		Step.Until = MoveTemp(Until);
		Step.Timeout = Timeout;
		Step.Do = MoveTemp(Then);
		return Step;
	}

	// --- Travels ---

	static bool Arrived()
	{
		UWorld* World = W();
		if (!World || World == GRun.TravelFrom.Get())
		{
			return false;
		}
		const UStdFlowSubsystem* F = Flow();
		const AAreaGenerator* Gen = AAreaGenerator::Find(World);
		return F && !F->IsTransitioning() && (!Gen || Gen->IsReady()) && World->GetFirstPlayerController() != nullptr;
	}

	static void Arm()
	{
		GRun.Watch = FWatch();
		GRun.Watch.bArmed = true;
		GRun.Watch.ArmTime = FPlatformTime::Seconds();
		GRun.TravelFrom = W();
	}

	/** Brief 34: the sheet's frame on the marker's clock, sample after sample, on a travel that showed it. */
	static void CheckSheetSamples(const FString& Label)
	{
		const FWatch& Wt = GRun.Watch;
		if (!Wt.bSheetShown)
		{
			return;
		}
		Check(!Wt.bFrameRanWhileStanding, FString::Printf(TEXT("%s: the figure's frame never changed while the marker stood (%d samples of %d with the marker standing; frames sampled %d of 16)"),
			*Label, Wt.StandingSamples, Wt.Frames, Wt.SheetFramesSampled.Num()));
	}

	/** Checks the bar, the marker and the steps of the travel just finished. bArea: the destination is an area. */
	static void CheckTravel(const FString& Label, bool bArea, float ExpectedCovered)
	{
		const FWatch& Wt = GRun.Watch;
		const bool bMarkerExpected = ExpectedCovered > 0.f;
		Check(Wt.bSawTransition && Wt.bBarShownWhileCovered, FString::Printf(TEXT("%s: the bar is on the covered screen (%d frames)"), *Label, Wt.Frames));
		Check(Wt.bMarkerShown == bMarkerExpected, FString::Printf(TEXT("%s: covered time %.2f s, marker %s"), *Label, ExpectedCovered, Wt.bMarkerShown ? TEXT("shown") : TEXT("not shown")));
		Check(!Wt.bBarBack && !Wt.bMarkerBack, FString::Printf(TEXT("%s: frame after frame neither the bar nor the marker went back"), *Label));
		Check(FMath::IsNearlyEqual(Wt.BarAtFadeIn, 1.f), FString::Printf(TEXT("%s: the bar is full when the screen uncovers (%.3f)"), *Label, Wt.BarAtFadeIn));
		if (bMarkerExpected)
		{
			const float OneFrame = Wt.LastFrameDelta / ExpectedCovered;
			Check(FMath::IsNearlyEqual(Wt.MarkerAtFadeIn, 1.f) && Wt.MarkerBeforeFadeIn >= 1.f - OneFrame - 0.02f,
				FString::Printf(TEXT("%s: the marker reaches the right edge when the screen uncovers (%.3f; %.3f the frame before, after %.2f of %.2f s covered)"),
					*Label, Wt.MarkerAtFadeIn, Wt.MarkerBeforeFadeIn, Wt.CoveredBeforeFadeIn, ExpectedCovered));
		}
		CheckSheetSamples(Label);
		Note(FString::Printf(TEXT("%s: longest interval without a frame %.3f s (state %s, ending %.3f s after the request); the frame interval holding the map load %.3f s; %d frames covered"),
			*Label, Wt.MaxFrameGap, *StaticEnum<EStdFlowState>()->GetNameStringByValue(static_cast<int64>(Wt.MaxGapState)), Wt.MaxGapAt, Wt.LoadGap, Wt.Frames));

		const TArray<FTravelStepRecord>& Steps = Run()->GetLastTravelSteps();
		TArray<FString> Names;
		float Covered = 0.f;
		for (const FTravelStepRecord& R : Steps)
		{
			if (R.Step == FName(TEXT("Covered")))
			{
				Covered = R.Seconds;
			}
		}
		bool bMonotonic = true;
		float Previous = -1.f;
		float AtReady = -1.f;
		float AtFadeIn = -1.f;
		float MarkerAtFadeIn = -1.f;
		for (const FTravelStepRecord& R : Steps)
		{
			Names.Add(R.Step.ToString());
			Note(FString::Printf(TEXT("%s: step %-15s at %.3f s after the request (%+.3f s from covered): bar %.2f, marker %.2f"), *Label, *R.Step.ToString(), R.Seconds,
				R.Seconds - Covered, R.Progress, R.Marker));
			bMonotonic &= R.Progress + KINDA_SMALL_NUMBER >= Previous;
			Previous = R.Progress;
			if (R.Step == FName(TEXT("AreaReady"))) { AtReady = R.Progress; }
			if (R.Step == FName(TEXT("FadeIn"))) { AtFadeIn = R.Progress; MarkerAtFadeIn = R.Marker; }
		}
		const FString Order = FString::Join(Names, TEXT(","));
		const FString Want = bArea ? TEXT("Covered,MapLoaded,RoutePlanned,GeometryBuilt,NavigationReady,AreaReady,FadeIn") : TEXT("Covered,MapLoaded,FadeIn");
		Check(Order == Want, FString::Printf(TEXT("%s: steps in order: %s"), *Label, *Order));
		Check(bMonotonic, FString::Printf(TEXT("%s: the bar rises step after step"), *Label));
		if (bArea)
		{
			Check(FMath::IsNearlyEqual(AtReady, 1.f), FString::Printf(TEXT("%s: the bar is full when the player is released (%.2f)"), *Label, AtReady));
		}
		Check(FMath::IsNearlyEqual(AtFadeIn, 1.f) && (!bMarkerExpected || FMath::IsNearlyEqual(MarkerAtFadeIn, 1.f)),
			FString::Printf(TEXT("%s: at the fade in bar %.2f, marker %.2f"), *Label, AtFadeIn, MarkerAtFadeIn));
		GRun.Kinds.Add(FString::Printf(TEXT("%-34s covered %.2f s, marker %s, bar full at uncover %s"), *Label, ExpectedCovered,
			Wt.bMarkerShown ? (Wt.bSheetShown ? TEXT("shown (the walk)") : TEXT("shown (plain)")) : TEXT("not shown"), FMath::IsNearlyEqual(Wt.BarAtFadeIn, 1.f) ? TEXT("yes") : TEXT("NO")));
	}

	/** Expected covered time of a travel into Act at the current battery: max(TravelHoldSeconds, reading time of its entry line). */
	static float ExpectedCoveredInto(int32 ToAct, FText& OutLabel)
	{
		float Reading = 0.f;
		UHomeAIComponent::BuildTravelLabel(W(), ToAct, OutLabel, Reading);
		return FMath::Clamp(FMath::Max(UTheLastShiftSettings::Get()->TravelHoldSeconds, Reading), 0.f, 60.f);
	}

	/**
	 * One travel into an area, started by Start; checks it on arrival. A screenshot at ShotAt s covered when given (ShotMode
	 * Plain or Block). Auto: shots every frame while covered. Extra: steps between the start and the arrival.
	 */
	static void AddAreaTravel(TArray<FStep>& S, const FString& Label, int32 ToAct, TFunction<bool()> Start, float ShotAt = -1.f, const FString& ShotName = FString(),
		EShotMode ShotMode = EShotMode::Plain, EShotMode Auto = EShotMode::None, TFunction<void(TArray<FStep>&)> Extra = nullptr, TFunction<void()> OnArrival = nullptr)
	{
		TSharedRef<float> Expected = MakeShared<float>(0.f);
		TSharedRef<FString> LabelText = MakeShared<FString>();
		S.Add(Do(Label + TEXT(": start"), [Label, ToAct, Start, Expected, LabelText, Auto]()
		{
			FText Line;
			*Expected = ExpectedCoveredInto(ToAct, Line);
			*LabelText = Line.ToString();
			Arm();
			GShots.Auto = Auto;
			const bool bStarted = Start();
			Check(bStarted && FMath::IsNearlyEqual(Run()->GetLastTravelMinCoveredSeconds(), *Expected, 0.01f),
				FString::Printf(TEXT("%s: started, covered at least %.2f s (expected %.2f), line \"%s\""), *Label, Run()->GetLastTravelMinCoveredSeconds(), *Expected, **LabelText));
			return bStarted ? 0.f : -1.f;
		}));
		if (ShotAt >= 0.f)
		{
			S.Add(WaitFor(Label + TEXT(": covered for the screenshot"), [ShotAt]()
			{
				const UStdFlowSubsystem* F = Flow();
				return F && F->GetCoveredSeconds() >= ShotAt;
			}, 30.f, [Label, ShotName, LabelText, ShotMode]()
			{
				InspectCoveredScreen(Label, *LabelText);
				RequestShot(ShotMode, ShotName);
				return 0.f;
			}));
			S.Add(WaitFor(Label + TEXT(": screenshot taken"), []() { return GShots.bTaken; }, 10.f));
		}
		if (Extra)
		{
			Extra(S);
		}
		S.Add(WaitFor(Label + TEXT(": arrival"), []() { return Arrived(); }, 120.f, [Label, ToAct, Expected, OnArrival]()
		{
			GShots.Auto = EShotMode::None;
			Check(Act() == ToAct, FString::Printf(TEXT("%s: arrived in act %d (expected %d)"), *Label, Act(), ToAct));
			CheckTravel(Label, true, *Expected);
			TimeStateDebug::LogInputReport(W(), *GRun.Name);
			Check(TimeStateDebug::BuildInputReport(W()).IsGameReady(), FString::Printf(TEXT("%s: input after the travel: game ready"), *Label));
			if (OnArrival)
			{
				OnArrival();
			}
			GRun.Watch.bArmed = false;
			return 1.0f;
		}));
	}

	/** Brief 34, criterion 3: every label the travel screen can show (the real rows at full battery) stays above the marker. */
	static void CheckLabels()
	{
		const UStdProjectSettings* Std = UStdProjectSettings::Get();
		const float SheetHeight = FMath::Clamp(static_cast<float>(Std->TransitionMarkerSheetSize.Y), 1.f, 512.f);
		const float BarHeight = FMath::Clamp(Std->TransitionProgressBarHeight, 1.f, 64.f);
		struct FLabel { FString Name; FText Text; };
		TArray<FLabel> Labels;
		for (int32 ToAct = 1; ToAct <= 4; ++ToAct)
		{
			FLabel L;
			float Reading = 0.f;
			L.Name = FString::Printf(TEXT("area %d entry"), ToAct);
			if (UHomeAIComponent::BuildTravelLabel(W(), ToAct, L.Text, Reading))
			{
				Labels.Add(L);
			}
		}
		{
			FLabel L;
			float Reading = 0.f;
			L.Name = TEXT("flight");
			if (UHomeAIComponent::BuildPrologueTravelLabel(W(), L.Text, Reading)) { Labels.Add(L); }
		}
		{
			FLabel L;
			float Reading = 0.f;
			L.Name = TEXT("flight back");
			if (UHomeAIComponent::BuildReturnTravelLabel(W(), L.Text, Reading)) { Labels.Add(L); }
		}
		{
			FLabel L;
			float Reading = 0.f;
			L.Name = TEXT("into the battery's hall");
			if (UHomeAIComponent::BuildPassageTravelLabel(W(), L.Text, Reading)) { Labels.Add(L); }
		}
		// Slate units of the covered screen at 1080p and in this session's viewport.
		TArray<FVector2D> Screens;
		Screens.Add(FVector2D(1920.0, 1080.0) / FMath::Max(GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(FIntPoint(1920, 1080)), 0.01f));
		if (GEngine && GEngine->GameViewport)
		{
			FVector2D Size;
			GEngine->GameViewport->GetViewportSize(Size);
			const float Dpi = GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(FIntPoint(FMath::RoundToInt(Size.X), FMath::RoundToInt(Size.Y)));
			Screens.Add(Size / FMath::Max(Dpi, 0.01f));
		}
		float Longest = 0.f;
		FString LongestName;
		bool bAll = Labels.Num() > 0;
		FString Worst;
		for (const FLabel& L : Labels)
		{
			const TSharedRef<SWidget> Widget = UStdFlowSubsystem::MakeLabelWidget(L.Text, FSlateColor(FLinearColor::White));
			Widget->SlatePrepass(1.f);
			const FVector2D Desired = Widget->GetDesiredSize();
			if (Desired.Y > Longest)
			{
				Longest = static_cast<float>(Desired.Y);
				LongestName = L.Name;
			}
			for (const FVector2D& Screen : Screens)
			{
				const float Bottom = static_cast<float>(Screen.Y * 0.5 + Desired.Y * 0.5);
				const float MarkerTop = static_cast<float>(Screen.Y) - BarHeight - SheetHeight;
				bAll &= Bottom < MarkerTop;
				Note(FString::Printf(TEXT("label %-24s %4d characters, %.0f x %.0f on a %.0f x %.0f screen: bottom %.1f, marker top %.1f"), *L.Name, L.Text.ToString().Len(),
					Desired.X, Desired.Y, Screen.X, Screen.Y, Bottom, MarkerTop));
			}
		}
		Check(bAll, FString::Printf(TEXT("criterion 3: every label the travel screen can show (%d real rows at full battery, the tallest %s at %.0f units) ends above the walking marker at 1080p and in this viewport"),
			Labels.Num(), *LongestName, Longest));
	}

	static void Build(TArray<FStep>& S)
	{
		S.Add(WaitFor(TEXT("main menu ready"), []()
		{
			const UStdFlowSubsystem* F = Flow();
			return F && !F->IsTransitioning() && W() && W()->GetFirstPlayerController() != nullptr;
		}, 30.f, []() { return 0.5f; }));
		S.Add(Do(TEXT("setup"), []()
		{
			const UStdProjectSettings* Std = UStdProjectSettings::Get();
			if (!Run() || !Home() || Act() != 0)
			{
				Check(false, TEXT("needs a fresh PIE (or a package) in MainMenu, act 0"));
				return -1.f;
			}
			// Brief 34: the walk sheet replaces the placeholder block (Brief 6b checked "no image").
			Check(Std->bTransitionProgressBar && Std->bTransitionMarker && Std->TransitionMarkerImage.IsNull()
				&& Std->TransitionMarkerSheet.GetAssetPathString() == TEXT("/Game/TheLastShift/Art/Textures/T_EngineerWalkSheet.T_EngineerWalkSheet")
				&& Std->TransitionMarkerSheetColumns == 4 && Std->TransitionMarkerSheetRows == 4 && Std->TransitionMarkerSheetFrames == 16
				&& FMath::IsNearlyEqual(Std->TransitionMarkerSheetFramesPerSecond, 16.f) && Std->TransitionMarkerSheetSize.Equals(FVector2D(96.0, 96.0))
				&& !Std->bTransitionMarkerSheetFacesLeft,
				FString::Printf(TEXT("the game switches the bar and the marker on (bar %d, marker %d), no marker image, the walk sheet %s: %d x %d cells, %d frames at %.1f a second, %.0f x %.0f, faces %s"),
					Std->bTransitionProgressBar ? 1 : 0, Std->bTransitionMarker ? 1 : 0, *Std->TransitionMarkerSheet.ToString(), Std->TransitionMarkerSheetColumns,
					Std->TransitionMarkerSheetRows, Std->TransitionMarkerSheetFrames, Std->TransitionMarkerSheetFramesPerSecond, Std->TransitionMarkerSheetSize.X,
					Std->TransitionMarkerSheetSize.Y, Std->bTransitionMarkerSheetFacesLeft ? TEXT("left") : TEXT("right")));
			LoadSheet();
			Check(GShots.Sheet.bOk && GShots.Sheet.Width == 512 && GShots.Sheet.Height == 512,
				FString::Printf(TEXT("the sheet's pixels read for matching: %d x %d%s"), GShots.Sheet.Width, GShots.Sheet.Height, GShots.Sheet.bOk ? TEXT("") : *(TEXT(" - ") + GShots.Sheet.Why)));
			GShots.SavedSheetSetting = Std->TransitionMarkerSheet;
			Home()->RestoreState(1.0, Home()->GetHomeSecondsElapsed());
			CheckLabels();
			NarrativeFixture::Install(W());
			const FTravelProgressFractions& P = UTheLastShiftSettings::Get()->TravelProgress;
			Note(FString::Printf(TEXT("fractions: map loaded %.2f (StdCore), route planned %.2f, geometry built %.2f, navigation ready %.2f, player released 1"),
				Std->TransitionMapLoadedProgress, P.RoutePlanned, P.GeometryBuilt, P.NavigationReady));
			return 0.f;
		}));

		// Criteria 1, 3 and 7: into area 1, a shot of the covered screen every frame.
		AddAreaTravel(S, TEXT("new run: main menu -> area 1"), 1, []() { return Run()->StartNewRun(); }, -1.f, FString(), EShotMode::Plain, EShotMode::Crossing,
			nullptr, []()
		{
			const TArray<FMeasure>& C = GShots.Crossing;
			int32 Bad = 0;
			TSet<int32> Seen;
			for (const FMeasure& M : C)
			{
				if (M.Ok())
				{
					Seen.Add(M.ClockFrame);
				}
				else
				{
					++Bad;
					Note(FString::Printf(TEXT("crossing shot off the clock: %s"), *Describe(M)));
				}
			}
			for (const FMeasure& M : C)
			{
				Note(FString::Printf(TEXT("crossing shot: %s"), *Describe(M)));
			}
			Check(C.Num() > 0 && Bad == 0, FString::Printf(TEXT("criterion 1: every one of %d shots of the covered screen shows the figure, the frame the marker's clock gives (none off it: %d)"), C.Num(), Bad));
			Check(Seen.Num() >= 12, FString::Printf(TEXT("criterion 1: %d different frames of 16 seen over the crossing (%s)"), Seen.Num(),
				*FString::JoinBy(Seen.Array(), TEXT(","), [](int32 K) { return FString::FromInt(K); })));
			static const TCHAR* QName[3] = { TEXT("a quarter"), TEXT("a half"), TEXT("three quarters") };
			for (int32 Q = 0; Q < 3; ++Q)
			{
				const FMeasure& M = GShots.AtQuarter[Q];
				Check(GShots.bSaved[Q] && M.Ok() && M.CentreErrPx <= 2.f && FMath::Abs(M.BestDx) <= 2,
					FString::Printf(TEXT("criterion 1: at %s of the crossing the figure is where the marker was before (centre %.2f px from the plain marker's, drawn %+d px off its layout): %s"),
						QName[Q], M.CentreErrPx, M.BestDx, *Describe(M)));
			}
			const FMeasure& Half = GShots.AtQuarter[1];
			const int32 MaxGap = FMath::CeilToInt(Half.Height * 5.f / 128.f) + 1;
			Check(Half.bValid && Half.FootGap >= 0 && Half.FootGap <= MaxGap && !Half.bMirrored,
				FString::Printf(TEXT("criterion 1: the figure stands on the bar (the image's bottom on the bar's top, the feet %d px above it, at most %d: the sheet's own margin), facing right"),
					Half.FootGap, MaxGap));
			// Criterion 7: four frames in a row, close up (x3).
			const FMeasure* Strip[4] = { nullptr, nullptr, nullptr, nullptr };
			for (int32 Start = 0; Start < 16 && !Strip[3]; ++Start)
			{
				for (int32 I = 0; I < 4; ++I)
				{
					Strip[I] = C.FindByPredicate([Start, I](const FMeasure& M) { return M.Ok() && M.ClockFrame == (Start + I) % 16; });
					if (!Strip[I]) { break; }
				}
				if (!Strip[3]) { Strip[0] = Strip[1] = Strip[2] = Strip[3] = nullptr; }
			}
			bool bStripSaved = false;
			if (Strip[3])
			{
				// Each crop in a cell of the widest crop (a crop is 76 or 77 pixels wide by its place on the screen).
				const int32 Zoom = 3;
				int32 CW = 0;
				int32 CH = 0;
				for (int32 I = 0; I < 4; ++I)
				{
					CW = FMath::Max(CW, Strip[I]->Width);
					CH = FMath::Max(CH, Strip[I]->Height);
				}
				TArray<FColor> Out;
				Out.Init(FColor::Black, CW * Zoom * 4 * CH * Zoom);
				for (int32 I = 0; I < 4; ++I)
				{
					for (int32 Y = 0; Y < CH * Zoom; ++Y)
					{
						for (int32 X = 0; X < CW * Zoom; ++X)
						{
							const int32 SX = X / Zoom;
							const int32 SY = Y / Zoom;
							if (SX < Strip[I]->Width && SY < Strip[I]->Height)
							{
								Out[Y * CW * Zoom * 4 + I * CW * Zoom + X] = Strip[I]->Crop[SY * Strip[I]->Width + SX];
							}
						}
					}
				}
				SavePng(FString::Printf(TEXT("Marker_CloseUp_Frames_%02d-%02d"), Strip[0]->ClockFrame, Strip[3]->ClockFrame), CW * Zoom * 4, CH * Zoom, Out);
				bStripSaved = FPaths::FileExists(ShotPath(FString::Printf(TEXT("Marker_CloseUp_Frames_%02d-%02d"), Strip[0]->ClockFrame, Strip[3]->ClockFrame)));
			}
			Check(bStripSaved, FString::Printf(TEXT("criterion 7: four frames in a row shot close up (%s)"),
				Strip[3] ? *FString::Printf(TEXT("frames %d to %d"), Strip[0]->ClockFrame, Strip[3]->ClockFrame) : TEXT("not found")));
		});

		// Criteria 6, 7 and 8 of Brief 6b: area 1 -> 2 with the entry line at full battery.
		S.Add(Do(TEXT("battery 1"), []() { Home()->RestoreState(1.0, Home()->GetHomeSecondsElapsed()); return 0.f; }));
		AddAreaTravel(S, TEXT("next area: area 1 -> 2 (battery 1)"), 2, []() { return Run()->TravelToNextArea(); }, 2.0f, TEXT("Travel_1to2_Full"));

		// Criterion 5: back to area 1 with the cover held past the covered time: the marker stands at the edge, so does the figure.
		AddAreaTravel(S, TEXT("new run from area 2 -> area 1 (cover held)"), 1, []() { return Run()->StartNewRun(); }, -1.f, FString(), EShotMode::Plain, EShotMode::None,
			[](TArray<FStep>& T)
		{
			// Held once the area is ready (its own steps and the bar as without the hold), before the covered time is over.
			T.Add(WaitFor(TEXT("cover held: the area is ready"), []()
			{
				const UStdFlowSubsystem* F = Flow();
				const bool bReady = Run()->GetLastTravelSteps().ContainsByPredicate([](const FTravelStepRecord& R) { return R.Step == FName(TEXT("AreaReady")); });
				return F && (bReady || F->GetState() == EStdFlowState::FadingIn || !F->IsTransitioning());
			}, 60.f, []()
			{
				UStdFlowSubsystem* F = Flow();
				const bool bCanHold = F->GetState() == EStdFlowState::WaitingToFadeIn && F->GetTransitionMarkerFraction() < 1.f;
				Check(bCanHold, FString::Printf(TEXT("cover held: the area ready while the screen is still covered and the marker crossing (%.3f)"), F->GetTransitionMarkerFraction()));
				if (!bCanHold)
				{
					return -1.f;
				}
				F->AddCoverHold(HoldName);
				return 0.f;
			}));
			T.Add(WaitFor(TEXT("cover held: the marker at the edge"), []() { const UStdFlowSubsystem* F = Flow(); return F && F->GetTransitionMarkerFraction() >= 1.f; }, 30.f,
				[]() { return 0.3f; }));
			T.Add(Do(TEXT("cover held: shot A"), []() { RequestShot(EShotMode::Hold, TEXT("Hold_A")); return 0.f; }));
			T.Add(WaitFor(TEXT("cover held: shot A taken"), []() { return GShots.bTaken; }, 10.f, []() { return 0.8f; }));
			T.Add(Do(TEXT("cover held: shot B"), []() { RequestShot(EShotMode::Hold, TEXT("Hold_B")); return 0.f; }));
			T.Add(WaitFor(TEXT("cover held: shot B taken"), []() { return GShots.bTaken; }, 10.f, []()
			{
				const FMeasure& A = GShots.HoldA;
				const FMeasure& B = GShots.HoldB;
				int32 MaxDiff = -1;
				if (A.Crop.Num() == B.Crop.Num() && A.Crop.Num() > 0)
				{
					MaxDiff = 0;
					for (int32 I = 0; I < A.Crop.Num(); ++I)
					{
						MaxDiff = FMath::Max3(MaxDiff, FMath::Abs(A.Crop[I].R - B.Crop[I].R), FMath::Max(FMath::Abs(A.Crop[I].G - B.Crop[I].G), FMath::Abs(A.Crop[I].B - B.Crop[I].B)));
					}
				}
				Check(A.Ok() && B.Ok() && A.ClockFrame == B.ClockFrame && A.Fraction >= 1.f && B.Fraction >= 1.f && B.CoveredSeconds - A.CoveredSeconds >= 0.7f
					&& A.BestDx == B.BestDx && A.BestDy == B.BestDy && MaxDiff >= 0 && MaxDiff <= 1,
					FString::Printf(TEXT("criterion 5: the cover waiting, the marker at the edge, the figure holds its frame: frame %d then %d, %.2f s apart on the covered clock, the figure's pixels differ by at most %d levels (A: %s; B: %s)"),
						A.ClockFrame, B.ClockFrame, B.CoveredSeconds - A.CoveredSeconds, MaxDiff, *Describe(A), *Describe(B)));
				Flow()->RemoveCoverHold(HoldName);
				return 0.f;
			}));
		});

		// Criterion 4: the sheet emptied for the session: the block, as before Brief 34; area 1 -> 2 with no line.
		S.Add(Do(TEXT("battery 0.02, sheet emptied"), []()
		{
			Home()->RestoreState(0.02, Home()->GetHomeSecondsElapsed());
			GetMutableDefault<UStdProjectSettings>()->TransitionMarkerSheet.Reset();
			GShots.bSheetSettingChanged = true;
			return 0.f;
		}));
		AddAreaTravel(S, TEXT("next area: area 1 -> 2 (battery 0.02, no sheet)"), 2, []() { return Run()->TravelToNextArea(); }, 2.0f, TEXT("Travel_1to2_NoLine_NoSheet"),
			EShotMode::Block, EShotMode::None, nullptr, []()
		{
			Check(GShots.bBlockDone && !GRun.Watch.bSheetShown, TEXT("criterion 4: no frame of the sheet on that travel"));
			RestoreSheetSetting();
		});

		// A restart after a loss, through the loss screen's entry of act 2.
		S.Add(Do(TEXT("loss"), []()
		{
			Home()->ApplyJump(EHomeJumpCause::Contact, 2, 1.f);
			return 1.0f;
		}));
		AddAreaTravel(S, TEXT("restart after a loss: area 2 -> area 2"), 2, []()
		{
			Check(Home()->IsRunLost() && Run()->GetLossScreen() != nullptr, FString::Printf(TEXT("the run is lost, loss screen [%s]"), *TimeStateDebug::DescribeChoiceList(W())));
			const int32 Index = Run()->GetSnapshots().IndexOfByPredicate([](const FAreaSnapshot& Snap) { return Snap.ActIndex == 2; });
			return Index != INDEX_NONE && TimeStateDebug::ClickChoiceEntry(W(), Index);
		}, 1.0f, TEXT("Travel_Restart_Area2"));

		// Criterion 2: the flight back, right to left: the figure mirrored.
		S.Add(Do(TEXT("flight back: start"), []()
		{
			Arm();
			GShots.Auto = EShotMode::Back;
			const bool bStarted = Run()->StartReturnHome();
			Check(bStarted && Run()->GetLastTravelMinCoveredSeconds() > 0.f, FString::Printf(TEXT("flight back: started, covered at least %.2f s"), Run()->GetLastTravelMinCoveredSeconds()));
			return bStarted ? 0.f : -1.f;
		}));
		S.Add(WaitFor(TEXT("flight back: arrival"), []() { return Arrived(); }, 120.f, []()
		{
			GShots.Auto = EShotMode::None;
			const FWatch& Wt = GRun.Watch;
			Check(Wt.bMarkerShown && Wt.bSheetShown && Wt.bRightToLeftSeen && !Wt.bMarkerBack && FMath::IsNearlyEqual(Wt.MarkerAtFadeIn, 1.f),
				FString::Printf(TEXT("flight back: the walking marker crossed from right to left and reached its end as the screen uncovered (%.3f)"), Wt.MarkerAtFadeIn));
			CheckSheetSamples(TEXT("flight back"));
			int32 Bad = 0;
			bool bAllMirrored = GShots.Back.Num() > 0;
			for (const FMeasure& M : GShots.Back)
			{
				Bad += M.Ok() ? 0 : 1;
				bAllMirrored &= M.bMirrored && M.bRightToLeft;
				if (!M.Ok())
				{
					Note(FString::Printf(TEXT("flight back shot off the clock: %s"), *Describe(M)));
				}
			}
			Check(Bad == 0 && bAllMirrored, FString::Printf(TEXT("criteria 1 and 2: every one of %d shots of the flight back shows the clock's frame, mirrored (none off it: %d)"), GShots.Back.Num(), Bad));
			const FMeasure& Out = GShots.AtQuarter[1];
			const FMeasure& In = GShots.BackHalf;
			int32 Differ = -1;
			int32 Figure = 0;
			if (GShots.bBackHalf && Out.Width == In.Width && Out.Height == In.Height)
			{
				Differ = 0;
				for (int32 Y = 0; Y < In.Height; ++Y)
				{
					for (int32 X = 0; X < In.Width; ++X)
					{
						const bool bIn = Level(In.Crop[Y * In.Width + X]) * 2 > In.Level;
						const bool bOut = Level(Out.Crop[Y * Out.Width + (Out.Width - 1 - X)]) * 2 > Out.Level;
						Differ += bIn != bOut ? 1 : 0;
						Figure += bIn || bOut ? 1 : 0;
					}
				}
			}
			const int32 Area = FMath::Max(In.Width * In.Height, 1);
			Check(Differ >= 0 && Differ * 50 < Area,
				FString::Printf(TEXT("criterion 2: at half the crossing the flight back's figure is the way out's, mirrored: %d of the marker's %d pixels differ (%.2f%%; %d of the %d figure pixels), frames %d and %d (out: %s; back: %s)"),
					Differ, Area, 100.f * Differ / Area, Differ, Figure, Out.ClockFrame, In.ClockFrame, *Describe(Out), *Describe(In)));
			GRun.Kinds.Add(FString::Printf(TEXT("%-34s covered %.2f s, marker shown (the walk, mirrored), right to left"), TEXT("flight back: area 2 -> home"), Run()->GetLastTravelMinCoveredSeconds()));
			GRun.Watch.bArmed = false;
			return 1.0f;
		}));

		// To the main menu: no covered time, no marker; the bar still fills.
		S.Add(Do(TEXT("main menu: start"), []()
		{
			Arm();
			const bool bStarted = Run()->ReturnToMainMenu();
			Check(bStarted && Run()->GetLastTravelMinCoveredSeconds() == 0.f, TEXT("travel to the main menu started, no minimum covered time"));
			return bStarted ? 0.f : -1.f;
		}));
		S.Add(WaitFor(TEXT("main menu: covered"), []() { const UStdFlowSubsystem* F = Flow(); return F && F->GetOverlayAlpha() >= 1.f; }, 10.f, []()
		{
			InspectCoveredScreen(TEXT("main menu"), FString());
			Shot(TEXT("Travel_MainMenu"));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("main menu: arrival"), []() { return Arrived(); }, 60.f, []()
		{
			Check(Act() == 0, FString::Printf(TEXT("main menu: arrived in act %d"), Act()));
			CheckTravel(TEXT("return to the main menu"), false, 0.f);
			GRun.Watch.bArmed = false;
			return 0.f;
		}));
		S.Add(Do(TEXT("kinds not run here"), []()
		{
			GRun.Kinds.Add(FString::Printf(TEXT("%-34s covered %.2f s, marker shown (same path as next area)"), TEXT("continue / select act -> area k"), UTheLastShiftSettings::Get()->TravelHoldSeconds));
			GRun.Kinds.Add(TEXT("pause menu Main menu / after area 4     covered 0.00 s, marker not shown (StdCore ReturnToMainMenu)"));
			GRun.Kinds.Add(TEXT("startup fade in (first map)            covered 0.00 s, marker not shown"));
			return 0.f;
		}));
	}

	static bool StartRun(const FString& Name, const TArray<FString>& Args)
	{
		if (GRun.bRunning)
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("%s: already running."), *Name);
			return false;
		}
		GRun = FRun();
		if (GShots.Handle.IsValid())
		{
			UGameViewportClient::OnScreenshotCaptured().Remove(GShots.Handle);
		}
		GShots = FShots();
		GRun.Name = Name;
		GRun.ShotTag = Args.IsValidIndex(0) ? Args[0] : FString();
		GRun.bQuitAtEnd = Args.IsValidIndex(1) && FCString::Atoi(*Args[1]) != 0;
		Build(GRun.Steps);
		GRun.bRunning = true;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickRun));
		UE_LOG(LogTheLastShift, Log, TEXT("%s started: %d steps."), *Name, GRun.Steps.Num());
		return true;
	}
}

static FAutoConsoleCommandWithWorldAndArgs GTlsTravelScreenTestCommand(
	TEXT("tls.TravelScreenTest"),
	TEXT("tls.TravelScreenTest [ShotTag] [Quit=0] (fresh PIE or package in MainMenu; starts a new run and clears the save): the travel screen's bar and walking marker on a new run (a shot every frame: the frame the marker's clock gives, 12 of 16 frames, its place at a quarter, a half and three quarters), area 1 -> 2 at battery 1, a new run with the cover held (the figure holds its frame), area 1 -> 2 at 0.02 with the sheet emptied (the plain block), a restart after a loss, the flight back (mirrored) and the return to the main menu: steps in order with their times, bar full when the player is released, marker at the right edge as the screen uncovers, nothing going back, no overlap, every real label above the marker; screenshots in Saved/Screenshots/Brief34."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* InWorld)
	{
		TravelScreenDebug::StartRun(TEXT("TravelScreenTest"), Args);
	}));

#endif // !UE_BUILD_SHIPPING
