// SPDX-License-Identifier: MIT

// Brief 60: tls.SkipLineCheck, the Skip line key, its hint and the held doors of the prologue. Area1_Hull: the hint (not
// before the first hold; at the exit's wall, its key, place and look; behind the pause menu; kept by a press that only
// completes; hidden when the channel has nothing left to say and back at the next hold; a hold met while Stopped shown at
// the Resume; stacked above the Stop hint; gone at the first message skipped with the key, never back; a skip before any
// hold: never shown), the key (a typing completed at a tenth, a half and nine tenths, glyph for glyph the text typed out
// and held for its own time from the key; a message typed out skipped, the next from its first character, never a mix; the
// last message skipped and the exit lets the pawn through; held down for 2 s: one step; the engineer's line; the Stop
// hint's row and the entity's found rows completed and skipped; a twin AI's part; nothing while Stopped, behind the pause
// menu or once the run is lost; a rebinding) and the hook. Prologue_Home: the hangar's door held while the briefing is said
// (the blink and the hint, not started over, the hook), then the briefing's rows completed and skipped one by one (the
// route's share never back, the terminal works within a frame of the last row's completion with the route still under
// whole, Brief 63: the route on its own clock, RouteDrawSeconds 30 s for the session, goes on to whole, nothing twice). It installs
// the narrative fixture (its own rows) and puts the fixture, the settings, the bindings and the run's state back.
// Development builds only.

#include "Debug/TlsDebugCommon.h"
#include "Area/AreaExit.h"
#include "Area/AreaGenerator.h"
#include "Components/Border.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/Widget.h"
#include "Containers/Ticker.h"
#include "Debug/NarrativeFixture.h"
#include "Debug/TestLidarCharacter.h"
#include "Debug/TextTestListener.h"
#include "Energy/EnergySubsystem.h"
#include "Energy/TwinAITerminal.h"
#include "Engine/DataTable.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Entity/Entity.h"
#include "Flow/StdFlowSubsystem.h"
#include "Framework/StdPlayerController.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Input/StdInputSubsystem.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/App.h"
#include "Narrative/NarrativeRows.h"
#include "Prologue/PrologueBriefingTerminal.h"
#include "Prologue/PrologueHologram.h"
#include "Prologue/PrologueLineTrigger.h"
#include "Run/HomeAIComponent.h"
#include "Run/RunActListWidget.h"
#include "Run/RunSubsystem.h"
#include "Run/TextChannelWidget.h"
#include "Run/TheLastShiftSettings.h"
#include "TextChannel/TextChannelComponent.h"
#include "TheLastShift.h"
#include "Time/HomeStateSubsystem.h"
#include "Time/TimeStateSubsystem.h"
#include "UI/FlashlightHintWidget.h"
#include "UObject/StrongObjectPtr.h"
#include "UnrealClient.h"
#include "Widgets/SWindow.h"

#if !UE_BUILD_SHIPPING

namespace SkipLineDebug
{
	using TimeStateDebug::ResolveGameWorld;

	struct FStep
	{
		FString Label;
		TFunction<float()> Do;
		TFunction<bool()> Until;
		float Timeout = 0.f;
	};

	struct FRun
	{
		TArray<FStep> Steps;
		int32 Next = 0;
		int32 Passed = 0;
		int32 Failed = 0;
		double WaitUntil = 0.0;
		double ConditionStart = -1.0;
		bool bRunning = false;
		FString Map;
		FTSTicker::FDelegateHandle Ticker;
		TArray<FStdKeyBindingRow> SavedBindings;
		FName SavedRow;
		bool bFixture = false;
		bool bWalking = false;
		FVector WalkDir = FVector::ForwardVector;
		FVector Mouth = FVector::ZeroVector;
		FRotator MouthFacing = FRotator::ZeroRotator;
		TWeakObjectPtr<AEntity> Entity;
		float SavedThreshold = 18.f;
		TStrongObjectPtr<UTlsTextTestListener> Listener;
		int32 SavedEnergy = -1;
		int32 SavedTwinParts = -1;
		bool bSavedFound = false;
		/** Brief 63: the route's time of the settings, put back at the end (the home part sets its own for the session). */
		float SavedRouteSeconds = -1.f;
		TWeakObjectPtr<ATwinAITerminal> Twin;
		FKey NewKey;
		/** Prologue_Home: the terminal, where the pawn starts its walks to it and the walk's direction. */
		TWeakObjectPtr<APrologueBriefingTerminal> Terminal;
		FVector Away = FVector::ZeroVector;
		/** Per-case values carried between steps. */
		int32 Int0 = 0;
		int32 Int1 = 0;
		double Real0 = 0.0;
		FName Row0;
		FString Text0;
		uint64 Frame0 = 0;
		double BlinkStart0 = -1.0;
		/** The pawn's presses before the last one sent, and when it was sent. */
		int32 PressesBefore = 0;
		double SentReal = -1.0;
		/** Every row that ended by itself with another queued: the time to the next row's start, its frames, within two frames. */
		int32 GapsMeasured = 0;
		int32 GapsOff = 0;
		double LastGap = -1.0;
		int64 LastGapFrames = -1;
		double LastGapTolerance = 0.0;
		FString Gaps;
		bool bHeldKey = false;
		double HeldKeyUntil = 0.0;
		double NextRepeat = 0.0;
		/** The reference shot of the box (a row typed out without the key) and its size. */
		TArray<FColor> RefBox;
		FIntPoint RefSize = FIntPoint::ZeroValue;
	};
	static FRun GRun;

	/** What the sampler saw, every frame. */
	struct FSample
	{
		bool bOn = false;
		int32 Presses = 0;
		uint64 PressFrame = 0;
		double PressReal = -1.0;
		FName Row;
		uint64 RowFrame = 0;
		double RowReal = -1.0;
		bool bTypedOut = false;
		uint64 TypedOutFrame = 0;
		double TypedOutReal = -1.0;
		bool bBusy = false;
		uint64 NotBusyFrame = 0;
		int32 MixViolations = 0;
		int32 WidgetMismatches = 0;
		bool bHint = false;
		bool bHintEver = false;
		uint64 HintShownFrame = 0;
		uint64 HintHiddenFrame = 0;
		bool bHintShownStopped = false;
		bool bHintShownCovered = false;
		int32 Asks = 0;
		uint64 AskFrame = 0;
		bool bStopHint = false;
		uint64 StopShownFrame = 0;
		bool bWallUp = false;
		uint64 WallDownFrame = 0;
		float Progress = 0.f;
		bool bProgressBack = false;
		bool bBriefed = false;
		uint64 BriefedFrame = 0;
		float MaxDelta = 0.f;
		uint64 ResumeFrame = 0;
		bool bStopped = false;
		/** The current row's first character shown. */
		bool bFirstChar = false;
		uint64 FirstCharFrame = 0;
		double FirstCharReal = -1.0;
		/** A row ended by itself with another queued: the gap that follows it. */
		bool bNaturalEnd = false;
		uint64 EndFrame = 0;
		double EndReal = -1.0;
		float GapMaxDelta = 0.f;
		bool bGapSuspended = false;
	};
	static FSample GS;

	static void Check(bool bOk, const FString& What)
	{
		(bOk ? GRun.Passed : GRun.Failed) += 1;
		UE_LOG(LogTheLastShift, Log, TEXT("SkipLineCheck   %s  %s"), bOk ? TEXT("OK  ") : TEXT("FAIL"), *What);
	}

	static void Note(const FString& What) { UE_LOG(LogTheLastShift, Log, TEXT("SkipLineCheck   ..  %s"), *What); }

	static FStep Do(const FString& Label, TFunction<float()> Fn) { FStep S; S.Label = Label; S.Do = MoveTemp(Fn); return S; }

	static FStep WaitFor(const FString& Label, TFunction<bool()> Until, float Timeout, TFunction<float()> Then = nullptr)
	{
		FStep S;
		S.Label = Label;
		S.Until = MoveTemp(Until);
		S.Timeout = Timeout;
		S.Do = MoveTemp(Then);
		return S;
	}

	static UWorld* W() { return ResolveGameWorld(nullptr); }
	static APlayerController* PC() { UWorld* World = W(); return World ? World->GetFirstPlayerController() : nullptr; }
	static AStdPlayerController* StdPC() { return Cast<AStdPlayerController>(PC()); }
	static ATestLidarCharacter* Char() { const APlayerController* C = PC(); return C ? Cast<ATestLidarCharacter>(C->GetPawn()) : nullptr; }
	static UFlashlightHintWidget* SkipHint() { const ATestLidarCharacter* C = Char(); return C ? C->GetSkipHint() : nullptr; }
	static UFlashlightHintWidget* StopHint() { const ATestLidarCharacter* C = Char(); return C ? C->GetStopHint() : nullptr; }
	static UFlashlightHintWidget* FlashHint() { const ATestLidarCharacter* C = Char(); return C ? C->GetFlashlightHint() : nullptr; }
	static UTextChannelComponent* Channel() { ATestLidarCharacter* C = Char(); return C ? C->FindComponentByClass<UTextChannelComponent>() : nullptr; }
	static UTimeStateSubsystem* TS() { UWorld* World = W(); return World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr; }
	static bool IsStopped() { const UTimeStateSubsystem* T = TS(); return T && T->IsStopped(); }
	static URunSubsystem* Run() { return URunSubsystem::Get(W()); }
	static UTheLastShiftSettings* MutableSettings() { return GetMutableDefault<UTheLastShiftSettings>(); }
	static double RealNow() { const UWorld* World = W(); return World ? World->GetRealTimeSeconds() : 0.0; }
	static FKey SkipKey() { return TimeStateDebug::BoundKey(W(), TEXT("SkipLineAction")); }
	static int32 Presses() { const ATestLidarCharacter* C = Char(); return C ? C->GetSkipLinePresses() : 0; }
	static int32 Completions() { const ATestLidarCharacter* C = Char(); return C ? C->GetSkipLineCompletions() : 0; }
	static int32 Skips() { const ATestLidarCharacter* C = Char(); return C ? C->GetSkipLineSkips() : 0; }

	static AAreaExit* Exit()
	{
		UWorld* World = W();
		for (TActorIterator<AAreaExit> It(World); World && It; ++It) { return *It; }
		return nullptr;
	}

	static UTextChannelWidget* ChannelWidget()
	{
		const UWorld* World = W();
		for (TObjectIterator<UTextChannelWidget> It; It; ++It)
		{
			if (It->GetWorld() == World && It->IsInViewport())
			{
				return *It;
			}
		}
		return nullptr;
	}

	static int32 Asks()
	{
		const AAreaExit* E = Exit();
		const APrologueBriefingTerminal* T = GRun.Terminal.Get();
		return (E ? E->GetHoldBlinkRequests() : 0) + (T ? T->GetHeldDoorWatch().GetAnswers() : 0);
	}

	static FString HintText(const UFlashlightHintWidget* H)
	{
		if (!H)
		{
			return TEXT("no hint");
		}
		return FString::Printf(TEXT("%s, %s, \"%s\", raised %.0f"), H->IsShown() ? TEXT("shown") : TEXT("hidden"),
			*StaticEnum<EFlashlightHintState>()->GetNameStringByValue(static_cast<int64>(H->GetHintState())), *H->GetShownText(), H->GetRaisedBy());
	}

	static bool IsTransitioning()
	{
		const UWorld* World = W();
		const UGameInstance* GI = World ? World->GetGameInstance() : nullptr;
		const UStdFlowSubsystem* Flow = GI ? GI->GetSubsystem<UStdFlowSubsystem>() : nullptr;
		return Flow && Flow->IsTransitioning();
	}

	/** A neutral fixture text of at least Chars characters, pushed on the player's channel under Name. */
	static void Say(int32 Chars, const FString& Name)
	{
		UTextChannelComponent* C = Channel();
		if (!C)
		{
			return;
		}
		FString Text = FString::Printf(TEXT("Fixture line %s for the Skip line key."), *Name);
		while (Text.Len() < Chars)
		{
			Text += TEXT(" It is said while the check presses the key.");
		}
		FTextChannelContext Context;
		Context.BatteryFraction = 1.0;
		C->PushText(Text, Context, FName(*Name));
	}

	static bool IsTyping() { const UTextChannelComponent* C = Channel(); return C && C->GetShownCells() > 0 && !C->IsCurrentTypedOut() && C->IsVisible(); }

	/** As at the start of a case: Normal time, the channel empty, the sampler's events cleared. */
	static void ResetCase()
	{
		if (IsStopped()) { TS()->Toggle(); }
		if (UTextChannelComponent* C = Channel())
		{
			C->ClearAll();
			C->ResetSaidEngineerLines();
		}
		const bool bOn = GS.bOn;
		const float MaxDelta = GS.MaxDelta;
		GS = FSample();
		GS.bOn = bOn;
		GS.MaxDelta = MaxDelta;
		GS.Presses = Presses();
		GS.Asks = Asks();
		GS.bHint = SkipHint() && SkipHint()->IsShown();
		GS.bStopHint = StopHint() && StopHint()->IsShown();
		if (GRun.Listener.IsValid()) { GRun.Listener->Reset(); }
	}

	static void Sample()
	{
		if (!GS.bOn)
		{
			return;
		}
		GS.MaxDelta = FMath::Max(GS.MaxDelta, static_cast<float>(FApp::GetDeltaTime()));
		const uint64 Frame = GFrameCounter;
		const double Now = RealNow();
		const UTextChannelComponent* C = Channel();
		if (Presses() != GS.Presses)
		{
			GS.Presses = Presses();
			GS.PressFrame = Frame;
			GS.PressReal = Now;
		}
		if (C)
		{
			const FName Row = C->GetCurrentRowName();
			if (Row != GS.Row)
			{
				if (Row.IsNone() && !GS.Row.IsNone())
				{
					// Ended: by itself when no press was taken in this frame and something is still queued (a skip never passes
					// through no row; a ClearAll leaves nothing queued).
					GS.bNaturalEnd = C->IsBusy() && GS.PressFrame != Frame;
					GS.EndFrame = Frame;
					GS.EndReal = Now;
					GS.GapMaxDelta = static_cast<float>(FApp::GetDeltaTime());
					GS.bGapSuspended = false;
				}
				else if (!Row.IsNone() && GS.Row.IsNone() && GS.bNaturalEnd)
				{
					GS.bNaturalEnd = false;
					const float Frames = FMath::Max(GS.GapMaxDelta, static_cast<float>(FApp::GetDeltaTime()));
					if (!GS.bGapSuspended)
					{
						GRun.LastGap = Now - GS.EndReal;
						GRun.LastGapFrames = static_cast<int64>(Frame - GS.EndFrame);
						GRun.LastGapTolerance = 2.0 * Frames;
						const bool bOk = FMath::Abs(GRun.LastGap - C->GapSeconds) <= GRun.LastGapTolerance;
						++GRun.GapsMeasured;
						GRun.GapsOff += bOk ? 0 : 1;
						GRun.Gaps += FString::Printf(TEXT("%s%.0f ms/%lld fr%s"), GRun.Gaps.IsEmpty() ? TEXT("") : TEXT(", "), GRun.LastGap * 1000.0, GRun.LastGapFrames,
							bOk ? TEXT("") : TEXT(" OFF"));
					}
				}
				GS.Row = Row;
				GS.RowFrame = Frame;
				GS.RowReal = Now;
				GS.bTypedOut = false;
				GS.bFirstChar = false;
			}
			if (Row.IsNone() && GS.bNaturalEnd)
			{
				GS.GapMaxDelta = FMath::Max(GS.GapMaxDelta, static_cast<float>(FApp::GetDeltaTime()));
				GS.bGapSuspended |= C->IsSuspended();
			}
			if (!Row.IsNone() && !GS.bFirstChar && !C->GetVisibleText().IsEmpty())
			{
				GS.bFirstChar = true;
				GS.FirstCharFrame = Frame;
				GS.FirstCharReal = Now;
			}
			if (C->IsCurrentTypedOut() && !GS.bTypedOut)
			{
				GS.bTypedOut = true;
				GS.TypedOutFrame = Frame;
				GS.TypedOutReal = Now;
			}
			const bool bBusy = C->IsBusy();
			if (GS.bBusy && !bBusy) { GS.NotBusyFrame = Frame; }
			GS.bBusy = bBusy;
			// Never a mix of two messages: what is shown is always the start of the current text.
			// (FString::StartsWith is false for an empty prefix: nothing shown is no mix.)
			if (!C->GetVisibleText().IsEmpty() && !C->GetCurrentText().StartsWith(C->GetVisibleText(), ESearchCase::CaseSensitive))
			{
				if (++GS.MixViolations <= 3)
				{
					Note(FString::Printf(TEXT("mix at frame %llu: row %s, visible \"%s\", current \"%s\", typed out %d, visible %d, suspended %d"), Frame,
						*C->GetCurrentRowName().ToString(), *C->GetVisibleText(), *C->GetCurrentText(), C->IsCurrentTypedOut() ? 1 : 0, C->IsVisible() ? 1 : 0,
						C->IsSuspended() ? 1 : 0));
				}
			}
			if (const UTextChannelWidget* Widget = ChannelWidget(); Widget && Widget->IsShown() && C->GetCurrentVoice() != ETextVoice::Twin)
			{
				GS.WidgetMismatches += Widget->GetShownText() == C->GetVisibleText() ? 0 : 1;
			}
		}
		if (const UFlashlightHintWidget* H = SkipHint())
		{
			const bool bShown = H->IsShown();
			if (bShown && !GS.bHint) { GS.HintShownFrame = Frame; }
			if (!bShown && GS.bHint) { GS.HintHiddenFrame = Frame; }
			GS.bHint = bShown;
			GS.bHintEver |= bShown;
			GS.bHintShownStopped |= bShown && IsStopped();
			const UTimeStateSubsystem* T = TS();
			GS.bHintShownCovered |= bShown && ((T && T->IsRunFrozen()) || IsTransitioning());
		}
		if (const UFlashlightHintWidget* H = StopHint())
		{
			if (H->IsShown() && !GS.bStopHint) { GS.StopShownFrame = Frame; }
			GS.bStopHint = H->IsShown();
		}
		if (Asks() != GS.Asks)
		{
			GS.Asks = Asks();
			GS.AskFrame = Frame;
		}
		if (const AAreaExit* E = Exit())
		{
			if (GS.bWallUp && !E->IsHoldWallUp()) { GS.WallDownFrame = Frame; }
			GS.bWallUp = E->IsHoldWallUp();
		}
		if (const APrologueBriefingTerminal* T = GRun.Terminal.Get())
		{
			// Brief 63: the hologram's route, on its own clock.
			const APrologueHologram* H = nullptr;
			for (TActorIterator<APrologueHologram> It(W()); It; ++It) { H = *It; break; }
			const float P = H ? H->GetRouteProgress01() : 0.f;
			GS.bProgressBack |= P + 1.e-5f < GS.Progress;
			GS.Progress = FMath::Max(GS.Progress, P);
			if (T->IsBriefed() && !GS.bBriefed) { GS.BriefedFrame = Frame; }
			GS.bBriefed = T->IsBriefed();
		}
		const bool bStopped = IsStopped();
		if (GS.bStopped && !bStopped) { GS.ResumeFrame = Frame; }
		GS.bStopped = bStopped;
		if (GRun.bWalking)
		{
			if (ATestLidarCharacter* P = Char()) { P->AddMovementInput(GRun.WalkDir, 1.f); }
		}
		// A key held down: the OS repeats it while it is down.
		if (GRun.bHeldKey && PC())
		{
			const double RealSeconds = FPlatformTime::Seconds();
			if (RealSeconds >= GRun.NextRepeat)
			{
				GRun.NextRepeat = RealSeconds + 0.1;
				PC()->InputKey(FInputKeyEventArgs::CreateSimulated(GRun.NewKey, IE_Repeat, 1.f));
			}
		}
	}

	// --- The shots (the game's window with its UI) ---

	static FDelegateHandle GShotHandle;
	static bool GShotReady = false;
	static TArray<FColor> GShotBox;
	static FIntPoint GShotBoxSize = FIntPoint::ZeroValue;
	static float GShotFrameLevel = 0.f;
	static bool GShotBright = false;
	static TArray<TPair<bool, float>> GFrameLevels;
	static bool GCollectFrames = false;
	static FString GShotName;

	/** A rectangle of absolute desktop pixels in the shot (the game's window, its title bar included). */
	static FBox2D RectInShot(const FBox2D& Rect, int32 Width)
	{
		if (!Rect.bIsValid || !GEngine || !GEngine->GameViewport)
		{
			return FBox2D(ForceInit);
		}
		const TSharedPtr<SWindow> Window = GEngine->GameViewport->GetWindow();
		if (!Window.IsValid())
		{
			return FBox2D(ForceInit);
		}
		const FVector2D Origin = Window->GetPositionInScreen();
		const double Scale = Window->GetSizeInScreen().X > 0.0 ? Width / Window->GetSizeInScreen().X : 1.0;
		return FBox2D((Rect.Min - Origin) * Scale, (Rect.Max - Origin) * Scale);
	}

	static float Level(const FColor& C) { return static_cast<float>(FMath::Max3(C.R, C.G, C.B)); }

	static void HandleShot(int32 Width, int32 Height, const TArray<FColor>& Pixels)
	{
		if (!GCollectFrames)
		{
			UGameViewportClient::OnScreenshotCaptured().Remove(GShotHandle);
			GShotHandle.Reset();
		}
		const UTextChannelWidget* Widget = ChannelWidget();
		const FBox2D Rect = RectInShot(Widget ? Widget->GetFrameRect() : FBox2D(ForceInit), Width);
		GShotBox.Reset();
		GShotBoxSize = FIntPoint::ZeroValue;
		GShotFrameLevel = 0.f;
		const UTextChannelComponent* C = Channel();
		GShotBright = C && C->IsFrameBright();
		if (Rect.bIsValid && Pixels.Num() >= Width * Height)
		{
			const int32 X0 = FMath::Clamp(FMath::FloorToInt32(Rect.Min.X), 0, Width - 1);
			const int32 X1 = FMath::Clamp(FMath::CeilToInt32(Rect.Max.X), 0, Width);
			const int32 Y0 = FMath::Clamp(FMath::FloorToInt32(Rect.Min.Y), 0, Height - 1);
			const int32 Y1 = FMath::Clamp(FMath::CeilToInt32(Rect.Max.Y), 0, Height);
			GShotBoxSize = FIntPoint(X1 - X0, Y1 - Y0);
			for (int32 Y = Y0; Y < Y1; ++Y)
			{
				for (int32 X = X0; X < X1; ++X)
				{
					GShotBox.Add(Pixels[Y * Width + X]);
				}
			}
			// The frame line: the box's top edge (ExitCheck's measure): of the rows from 2 above its top to 3 below it, the
			// highest median, over the columns from 16 px in to short of the cut corner.
			const int32 FX0 = FMath::Clamp(FMath::CeilToInt32(Rect.Min.X) + 16, 0, Width - 1);
			const int32 FX1 = FMath::Clamp(FMath::FloorToInt32(Rect.Max.X) - 40, 0, Width - 1);
			for (int32 Y = FMath::Max(0, Y0 - 2); Y <= FMath::Min(Height - 1, Y0 + 3); ++Y)
			{
				TArray<float> Columns;
				for (int32 X = FX0; X < FX1; ++X)
				{
					Columns.Add(Level(Pixels[Y * Width + X]));
				}
				Columns.Sort();
				GShotFrameLevel = FMath::Max(GShotFrameLevel, Columns.Num() > 0 ? Columns[Columns.Num() / 2] : 0.f);
			}
		}
		if (GCollectFrames && C && C->IsFrameBlinking())
		{
			GFrameLevels.Emplace(GShotBright, GShotFrameLevel);
		}
		if (!GShotName.IsEmpty() && Pixels.Num() >= Width * Height)
		{
			TArray64<uint8> Png;
			FImageUtils::PNGCompressImageArray(Width, Height, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
			const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Screenshots"), TEXT("Brief60"), GShotName + TEXT(".png")));
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			FFileHelper::SaveArrayToFile(Png, *Path);
			Note(FString::Printf(TEXT("shot saved (%d x %d): %s"), Width, Height, *Path));
			GShotName.Reset();
		}
		GShotReady = true;
	}

	static void RequestShot(const FString& Name = FString())
	{
		GShotName = Name;
		GShotReady = false;
		if (!GShotHandle.IsValid())
		{
			GShotHandle = UGameViewportClient::OnScreenshotCaptured().AddStatic(&HandleShot);
		}
		FScreenshotRequest::RequestScreenshot(FString(), true, false);
	}

	/** Pixels of two crops of the box that differ by more than 6 levels on a channel (-1 when their sizes differ). */
	static int32 BoxDiff(const TArray<FColor>& A, const FIntPoint& SizeA, const TArray<FColor>& B, const FIntPoint& SizeB)
	{
		if (SizeA != SizeB || A.Num() != B.Num() || A.Num() == 0)
		{
			return -1;
		}
		int32 Diff = 0;
		for (int32 I = 0; I < A.Num(); ++I)
		{
			Diff += FMath::Max3(FMath::Abs(A[I].R - B[I].R), FMath::Abs(A[I].G - B[I].G), FMath::Abs(A[I].B - B[I].B)) > 6 ? 1 : 0;
		}
		return Diff;
	}

	/** A widget's rectangle in absolute desktop pixels. */
	static FBox2D AbsRect(const UWidget* Widget)
	{
		if (!Widget)
		{
			return FBox2D(ForceInit);
		}
		const FGeometry& G = Widget->GetCachedGeometry();
		return FBox2D(G.GetAbsolutePosition(), G.GetAbsolutePosition() + G.GetAbsoluteSize());
	}

	static bool Overlap(const FBox2D& A, const FBox2D& B)
	{
		return A.bIsValid && B.bIsValid && A.Min.X < B.Max.X && B.Min.X < A.Max.X && A.Min.Y < B.Max.Y && B.Min.Y < A.Max.Y;
	}

	// --- The pawn at the exit ---

	static void StandAtMouth()
	{
		GRun.bWalking = false;
		if (ATestLidarCharacter* P = Char())
		{
			P->SetActorLocation(GRun.Mouth, false, nullptr, ETeleportType::ResetPhysics);
			PC()->SetControlRotation(GRun.MouthFacing);
		}
	}

	static void WalkAtExit()
	{
		StandAtMouth();
		GRun.WalkDir = GRun.MouthFacing.Vector().GetSafeNormal2D();
		GRun.bWalking = true;
	}

	// --- Pressing the key ---

	/** Sends one press of Key (the Skip line key by default) and waits until the pawn has taken it; Judge then runs. */
	static void AddPress(TArray<FStep>& S, const FString& Label, TFunction<void()> Judge, TFunction<FKey()> KeyOf = nullptr)
	{
		S.Add(Do(Label + TEXT(": press"), [KeyOf]()
		{
			GRun.PressesBefore = Presses();
			GRun.Frame0 = GFrameCounter;
			GRun.SentReal = RealNow();
			TimeStateDebug::PressKey(W(), KeyOf ? KeyOf() : SkipKey());
			return 0.f;
		}));
		S.Add(WaitFor(Label + TEXT(": the press taken"), []() { return Presses() > GRun.PressesBefore; }, 2.f, [Judge]()
		{
			if (Judge) { Judge(); }
			return 0.f;
		}));
	}

	/**
	 * A press where the game may not even hand the key to the pawn (the pause menu, the loss screen, a key bound to nothing):
	 * sent, then judged 0.3 s later whether the pawn took it or not.
	 */
	static void AddPressMaybeIgnored(TArray<FStep>& S, const FString& Label, TFunction<void()> Judge, TFunction<FKey()> KeyOf = nullptr)
	{
		S.Add(Do(Label + TEXT(": press"), [KeyOf]()
		{
			GRun.PressesBefore = Presses();
			TimeStateDebug::PressKey(W(), KeyOf ? KeyOf() : SkipKey());
			return 0.3f;
		}));
		S.Add(Do(Label + TEXT(": judged"), [Label, Judge]()
		{
			Note(FString::Printf(TEXT("%s: the pawn %s the press"), *Label, Presses() > GRun.PressesBefore ? TEXT("took") : TEXT("was not handed")));
			if (Judge) { Judge(); }
			return 0.f;
		}));
	}

	// --- Runner ---

	static void Finish(const TCHAR* Why)
	{
		GRun.bRunning = false;
		GRun.bWalking = false;
		GRun.bHeldKey = false;
		GS.bOn = false;
		GCollectFrames = false;
		if (GShotHandle.IsValid())
		{
			UGameViewportClient::OnScreenshotCaptured().Remove(GShotHandle);
			GShotHandle.Reset();
		}
		UWorld* World = W();
		if (World)
		{
			if (GRun.SavedBindings.Num() > 0)
			{
				TimeStateDebug::RestoreBindings(World, GRun.SavedBindings);
			}
			if (GRun.bFixture)
			{
				NarrativeFixture::Restore(World);
			}
		}
		MutableSettings()->StopHintRow = GRun.SavedRow;
		if (GRun.SavedRouteSeconds > 0.f) { MutableSettings()->Hologram.RouteDrawSeconds = GRun.SavedRouteSeconds; }
		if (AAreaExit* E = Exit()) { E->bTestHoldTravel = false; E->TestTravelRequests = 0; }
		if (AEntity* E = GRun.Entity.Get()) { E->AwakenThresholdSeconds = GRun.SavedThreshold; }
		if (UEnergySubsystem* Energy = World ? UEnergySubsystem::Get(World) : nullptr; Energy && GRun.SavedEnergy >= 0) { Energy->RestoreBankedEnergy(GRun.SavedEnergy); }
		if (URunSubsystem* R = Run())
		{
			if (GRun.SavedTwinParts == 0) { R->ClearArchive(); }
			R->SetEntityFound(GRun.bSavedFound, TEXT("tls.SkipLineCheck: put back"));
			R->ResetSkipLineUsedForTests();
		}
		if (ATwinAITerminal* T = GRun.Twin.Get()) { T->Destroy(); }
		if (GRun.Listener.IsValid()) { GRun.Listener->Unbind(); GRun.Listener.Reset(); }
		UE_LOG(LogTheLastShift, Log, TEXT("SkipLineCheck summary (%s) in %s: %d checks passed, %d failed%s."), GRun.Failed == 0 && GRun.Next >= GRun.Steps.Num() ? TEXT("PASS") : TEXT("FAIL"),
			*GRun.Map, GRun.Passed, GRun.Failed, Why);
	}

	static bool TickRun(float)
	{
		if (!GRun.bRunning)
		{
			return false;
		}
		if (!W())
		{
			Finish(TEXT(", aborted: the map is gone"));
			return false;
		}
		Sample();
		const double Now = FPlatformTime::Seconds();
		if (Now < GRun.WaitUntil)
		{
			return true;
		}
		if (GRun.Next >= GRun.Steps.Num())
		{
			Finish(TEXT(""));
			return false;
		}
		const FStep Step = GRun.Steps[GRun.Next];
		if (Step.Until)
		{
			if (GRun.ConditionStart < 0.0) { GRun.ConditionStart = Now; }
			const bool bMet = Step.Until();
			const bool bTimedOut = Now - GRun.ConditionStart > Step.Timeout;
			if (!bMet && !bTimedOut)
			{
				return true;
			}
			Check(bMet, FString::Printf(TEXT("%s (waited %.2f s%s)"), *Step.Label, Now - GRun.ConditionStart, bTimedOut && !bMet ? TEXT(", TIMEOUT") : TEXT("")));
			GRun.ConditionStart = -1.0;
		}
		++GRun.Next;
		const float Delay = Step.Do ? Step.Do() : 0.f;
		if (Delay < 0.f)
		{
			Finish(*FString::Printf(TEXT(", aborted at step '%s'"), *Step.Label));
			return false;
		}
		GRun.WaitUntil = Now + Delay;
		return true;
	}

	static int32 Started(FName Row)
	{
		int32 N = 0;
		for (const FName& Name : GRun.Listener.IsValid() ? GRun.Listener->Started : TArray<FName>()) { N += Name == Row ? 1 : 0; }
		return N;
	}

	static int32 FinishedCount(FName Row)
	{
		int32 N = 0;
		for (const FName& Name : GRun.Listener.IsValid() ? GRun.Listener->Finished : TArray<FName>()) { N += Name == Row ? 1 : 0; }
		return N;
	}

	/** The frames between two frame numbers (0 when either is unknown or they are the wrong way round: then -1). */
	static int64 Lag(uint64 From, uint64 To) { return From == 0 || To == 0 ? -1 : static_cast<int64>(To) - static_cast<int64>(From); }

	/** After a skip by the key: the next row's first character within one frame of the key (frames and ms, from its taking and its sending). */
	static void CheckFirstChar(const FString& L)
	{
		const int64 Taken = Lag(GS.PressFrame, GS.FirstCharFrame);
		const int64 Sent = GS.FirstCharFrame == 0 ? -1 : static_cast<int64>(GS.FirstCharFrame) - static_cast<int64>(GRun.Frame0);
		const double MsTaken = GS.FirstCharReal >= 0.0 ? (GS.FirstCharReal - GS.PressReal) * 1000.0 : -1.0;
		const double MsSent = GS.FirstCharReal >= 0.0 ? (GS.FirstCharReal - GRun.SentReal) * 1000.0 : -1.0;
		Check(GS.bFirstChar && Taken >= 0 && Taken <= 1 && GS.RowFrame == GS.PressFrame,
			FString::Printf(TEXT("%s: no rest after the skip: the next row's first character within one frame of the key (%lld frames and %.1f ms from the frame the key was taken; %lld frames and %.1f ms from the key sent)"),
				*L, Taken, MsTaken, Sent, MsSent));
	}

	static void CheckNaturalGaps(const FString& L)
	{
		Check(GRun.GapsMeasured > 0 && GRun.GapsOff == 0, FString::Printf(TEXT("%s: every row that ended by itself was followed by the next after GapSeconds (%.2f s) within two frames (%d measured: %s)"),
			*L, Channel() ? Channel()->GapSeconds : -1.f, GRun.GapsMeasured, *GRun.Gaps));
	}

	// =====================================================================================================
	// Area1_Hull: the hint
	// =====================================================================================================

	static void AddWallWalk(TArray<FStep>& S, const FString& L)
	{
		S.Add(Do(L + TEXT(": walk into the exit's wall"), []()
		{
			GRun.Int0 = Asks();
			WalkAtExit();
			return 0.f;
		}));
		S.Add(WaitFor(L + TEXT(": the pawn walked into the held exit's wall (the hold answered)"), []() { return Asks() > GRun.Int0; }, 6.f, []()
		{
			GRun.bWalking = false;
			return 0.05f;
		}));
	}

	static void AddHintSteps(TArray<FStep>& S)
	{
		S.Add(Do(TEXT("hint: a line on the channel, no hold yet"), []()
		{
			ResetCase();
			StandAtMouth();
			Say(160, TEXT("Fx_Skip_H1"));
			return 0.8f;
		}));
		S.Add(Do(TEXT("hint: not before the first hold"), []()
		{
			Check(!GS.bHintEver && SkipHint() && !SkipHint()->IsShown(), FString::Printf(TEXT("hint: not shown before the first hold, a line said (%s)"), *HintText(SkipHint())));
			return 0.f;
		}));
		AddWallWalk(S, TEXT("hint, first hold"));
		S.Add(Do(TEXT("hint, first hold: judged"), []()
		{
			const UFlashlightHintWidget* H = SkipHint();
			const UFlashlightHintWidget* F = FlashHint();
			const int64 L = Lag(GS.AskFrame, GS.HintShownFrame);
			Check(H && H->IsShown() && L >= 0 && L <= 1, FString::Printf(TEXT("hint: shown within a frame of the blink asked by the exit's wall (%lld frames; %s)"), L, *HintText(H)));
			const FKey Bound = SkipKey();
			Check(H && Bound.IsValid() && H->GetShownKey() == Bound && H->GetShownText().EndsWith(H->SkipLineLabel.ToString()) && H->GetKind() == EKeyHintKind::SkipLine,
				FString::Printf(TEXT("hint: the key bound to Skip line, %s, and its label (%s)"), *Bound.ToString(), *HintText(H)));
			Check(Channel() && Channel()->IsFrameBlinking(), TEXT("hint: the channel's frame blinks (the same hold answered it)"));
			// Its place and look: the flashlight hint's (no other hint shown under it).
			const FBox2D Mine = AbsRect(H ? H->GetHintBorder() : nullptr);
			const FBox2D Root = AbsRect(H);
			const float Centre = static_cast<float>(0.5 * (Mine.Min.X + Mine.Max.X) - 0.5 * (Root.Min.X + Root.Max.X));
			const float Scale = H && H->GetCachedGeometry().GetLocalSize().Y > 0.f ? static_cast<float>(Root.GetSize().Y / H->GetCachedGeometry().GetLocalSize().Y) : 1.f;
			const float Bottom = static_cast<float>((Root.Max.Y - Mine.Max.Y) / FMath::Max(Scale, 0.01f));
			// Another hint shown under it (the setup's Stop hint: its row was never queued) raises it by that hint's height and the gap.
			float Expected = 0.f;
			FString Under = TEXT("none");
			for (const UFlashlightHintWidget* O : { FlashHint(), StopHint() })
			{
				if (O && O->IsShown() && O->GetHintBorder())
				{
					Expected = FMath::Max(Expected, static_cast<float>(O->GetHintBorder()->GetDesiredSize().Y) + H->StackGap);
					Under = O->GetShownText();
				}
			}
			Check(H && F && H->GetClass() == F->GetClass() && FMath::Abs(Centre) <= 1.5f && FMath::Abs(Bottom - (F->BottomMargin + Expected)) <= 1.5f
				&& FMath::Abs(H->GetRaisedBy() - Expected) <= 0.5f,
				FString::Printf(TEXT("hint: where the other hints stand (centre %.1f px from the middle, bottom %.1f above the bottom; theirs %.0f, raised %.1f above another hint shown under it: %s)"),
					Centre, Bottom, F ? F->BottomMargin : -1.f, H ? H->GetRaisedBy() : -1.f, *Under));
			Check(H && F && H->FontSize == F->FontSize && H->TextColor == F->TextColor && H->BackdropColor == F->BackdropColor,
				FString::Printf(TEXT("hint: in the other hints' look (font %d, colour %s, backdrop %s)"), H ? H->FontSize : -1, H ? *H->TextColor.ToString() : TEXT("-"), H ? *H->BackdropColor.ToString() : TEXT("-")));
			StandAtMouth();
			return 0.f;
		}));
		// Behind the pause menu.
		S.Add(Do(TEXT("hint: the pause menu"), []()
		{
			Check(StdPC() && StdPC()->PauseGame(), TEXT("hint: the pause menu opens"));
			return 0.4f;
		}));
		S.Add(Do(TEXT("hint: behind the pause menu"), []()
		{
			Check(SkipHint() && !SkipHint()->IsShown(), FString::Printf(TEXT("hint: hidden behind the pause menu (%s)"), *HintText(SkipHint())));
			if (StdPC()) { StdPC()->ResumeGame(); }
			return 0.4f;
		}));
		S.Add(Do(TEXT("hint: after the pause menu"), []()
		{
			Check(SkipHint() && SkipHint()->IsShown(), FString::Printf(TEXT("hint: back after the pause menu (%s)"), *HintText(SkipHint())));
			return 0.f;
		}));
		// A press that only completes a typing keeps it.
		S.Add(WaitFor(TEXT("hint: the line being typed"), []() { return IsTyping(); }, 10.f));
		AddPress(S, TEXT("hint, completed"), []()
		{
			Check(Completions() > 0 && Skips() == 0 && SkipHint() && SkipHint()->IsShown(),
				FString::Printf(TEXT("hint: still shown after a press that only completes a typing (%d completed, %d skipped; %s)"), Completions(), Skips(), *HintText(SkipHint())));
		});
		// Hidden when the channel has nothing left to say (the line ends by itself).
		S.Add(WaitFor(TEXT("hint: the line ends by itself"), []() { return GS.NotBusyFrame != 0 && GFrameCounter > GS.NotBusyFrame + 2; }, 20.f, []()
		{
			const int64 L = Lag(GS.NotBusyFrame, GS.HintHiddenFrame);
			Check(SkipHint() && !SkipHint()->IsShown() && L >= 0 && L <= 1,
				FString::Printf(TEXT("hint: hidden within a frame of the channel having nothing left to say (%lld frames; %s)"), L, *HintText(SkipHint())));
			Say(120, TEXT("Fx_Skip_H2"));
			return 0.3f;
		}));
		AddWallWalk(S, TEXT("hint, next hold"));
		S.Add(Do(TEXT("hint, next hold: judged"), []()
		{
			Check(SkipHint() && SkipHint()->IsShown(), FString::Printf(TEXT("hint: back at the next hold (%s)"), *HintText(SkipHint())));
			// A hold met while Stopped: the channel emptied first, then a Stop, a line, the wall.
			Channel()->ClearAll();
			StandAtMouth();
			return 0.2f;
		}));
		S.Add(Do(TEXT("hint, stopped: a Stop and a line"), []()
		{
			Check(SkipHint() && !SkipHint()->IsShown() && SkipHint()->GetHintState() == EFlashlightHintState::Idle,
				FString::Printf(TEXT("hint: the channel emptied, hidden and waiting for the next hold (%s)"), *HintText(SkipHint())));
			TS()->Toggle();
			Say(120, TEXT("Fx_Skip_H3"));
			GS.bHintShownStopped = false;
			return 0.2f;
		}));
		AddWallWalk(S, TEXT("hint, stopped"));
		S.Add(Do(TEXT("hint, stopped: judged"), []()
		{
			Check(IsStopped() && !GS.bHintShownStopped && SkipHint() && !SkipHint()->IsShown() && SkipHint()->GetHintState() == EFlashlightHintState::Active,
				FString::Printf(TEXT("hint: a hold met while Stopped: not shown while Stopped (%s)"), *HintText(SkipHint())));
			StandAtMouth();
			TS()->Toggle();
			return 0.15f;
		}));
		S.Add(Do(TEXT("hint, stopped: the Resume"), []()
		{
			const int64 L = Lag(GS.ResumeFrame, GS.HintShownFrame);
			Check(!IsStopped() && Channel()->IsBusy() && SkipHint() && SkipHint()->IsShown() && L >= 0 && L <= 1,
				FString::Printf(TEXT("hint: shown at the Resume while the channel speaks (%lld frames; %s)"), L, *HintText(SkipHint())));
			return 0.f;
		}));
	}

	// The Stop hint's row completed by the key, the two hints together, the first skip.
	static void AddStopRowSteps(TArray<FStep>& S)
	{
		S.Add(Do(TEXT("stop row: rows 901 to 903, the Stop hint waits for 902"), []()
		{
			ResetCase();
			StandAtMouth();
			if (UFlashlightHintWidget* H = StopHint()) { H->ResetForTests(); }
			for (int32 Order = 901; Order <= 903; ++Order)
			{
				FTextChannelContext Context;
				Context.BatteryFraction = 1.0;
				Channel()->PushRow(FName(*FString::Printf(TEXT("A1_AreaStart_%d"), Order)), Context);
			}
			return 0.1f;
		}));
		AddWallWalk(S, TEXT("stop row, a hold"));
		S.Add(Do(TEXT("stop row: back from the wall"), []() { StandAtMouth(); return 0.f; }));
		S.Add(WaitFor(TEXT("stop row: A1_AreaStart_902 being typed"), []() { return Channel()->GetCurrentRowName() == TEXT("A1_AreaStart_902") && IsTyping(); }, 30.f));
		AddPress(S, TEXT("stop row, completed"), []()
		{
			Check(Channel()->GetCurrentRowName() == TEXT("A1_AreaStart_902") && Channel()->IsCurrentTypedOut() && Skips() == 0,
				TEXT("stop row: the Stop hint's row completed by the key, not ended"));
		});
		S.Add(Do(TEXT("stop row: the Stop hint"), []()
		{
			const int64 L = Lag(GS.PressFrame, GS.StopShownFrame);
			Check(StopHint() && StopHint()->IsShown() && L >= 0 && L <= 1 && Channel()->GetCurrentRowName() == TEXT("A1_AreaStart_902"),
				FString::Printf(TEXT("stop row: the Stop hint shows within a frame of the key (%lld frames), before the skip"), L));
			RequestShot(TEXT("SkipHint_AboveStopHint_Area1"));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("stop row: the two hints' shot"), []() { return GShotReady; }, 3.f, []()
		{
			const UFlashlightHintWidget* Skip = SkipHint();
			const UFlashlightHintWidget* Stop = StopHint();
			const FBox2D A = AbsRect(Skip ? Skip->GetHintBorder() : nullptr);
			const FBox2D B = AbsRect(Stop ? Stop->GetHintBorder() : nullptr);
			const UTextChannelWidget* Widget = ChannelWidget();
			const FBox2D Box = Widget ? Widget->GetFrameRect() : FBox2D(ForceInit);
			Check(Skip && Skip->IsShown() && Stop && Stop->IsShown() && Skip->GetRaisedBy() > 0.f && !Overlap(A, B) && !Overlap(A, Box) && !Overlap(B, Box) && A.Max.Y <= B.Min.Y + 0.5,
				FString::Printf(TEXT("stop row: both hints shown, the Skip line hint above the Stop hint, no two of them and the box overlapping (skip %s, stop %s, box %s; raised %.0f)"),
					*A.ToString(), *B.ToString(), *Box.ToString(), Skip ? Skip->GetRaisedBy() : -1.f));
			return 0.f;
		}));
		AddPress(S, TEXT("stop row, skipped"), []()
		{
			Check(Skips() > 0 && Channel()->GetCurrentRowName() == TEXT("A1_AreaStart_903") && Run() && Run()->HasUsedSkipLine(),
				FString::Printf(TEXT("stop row: the row skipped, the next started (%s)"), *Channel()->GetCurrentRowName().ToString()));
		});
		S.Add(Do(TEXT("stop row: after the skip"), []()
		{
			const int64 L = Lag(GS.PressFrame, GS.HintHiddenFrame);
			Check(SkipHint() && !SkipHint()->IsShown() && SkipHint()->GetHintState() == EFlashlightHintState::Done && L >= 0 && L <= 1,
				FString::Printf(TEXT("hint: gone at the first message skipped with the key (%lld frames; %s)"), L, *HintText(SkipHint())));
			return 0.f;
		}));
		AddWallWalk(S, TEXT("hint, after the skip"));
		S.Add(Do(TEXT("hint, after the skip: judged"), []()
		{
			Check(SkipHint() && !SkipHint()->IsShown() && Channel()->IsBusy(), FString::Printf(TEXT("hint: not back at the next hold (%s)"), *HintText(SkipHint())));
			StandAtMouth();
			// As at the start of the game: a skip before any hold.
			ResetCase();
			Run()->ResetSkipLineUsedForTests();
			SkipHint()->ResetForTests();
			Say(60, TEXT("Fx_Skip_H4"));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("hint, skip first: the line being typed"), []() { return IsTyping(); }, 10.f));
		AddPress(S, TEXT("hint, skip first, completed"), nullptr);
		AddPress(S, TEXT("hint, skip first, skipped"), []()
		{
			Check(Run()->HasUsedSkipLine() && !GS.bHintEver, TEXT("hint: a message skipped before any hold (the hint never shown)"));
			Say(120, TEXT("Fx_Skip_H5"));
		});
		AddWallWalk(S, TEXT("hint, skip first, a hold"));
		S.Add(Do(TEXT("hint, skip first: judged"), []()
		{
			Check(!GS.bHintEver && SkipHint() && !SkipHint()->IsShown(), FString::Printf(TEXT("hint: a skip before any hold: never shown, not at the hold either (%s)"), *HintText(SkipHint())));
			StandAtMouth();
			return 0.f;
		}));
	}

	// =====================================================================================================
	// Area1_Hull: the key
	// =====================================================================================================

	static void AddCompleteCase(TArray<FStep>& S, float Fraction)
	{
		const FString L = FString::Printf(TEXT("key, completed at %.0f%%"), Fraction * 100.f);
		S.Add(Do(L + TEXT(": the row and one behind it"), []()
		{
			ResetCase();
			Say(140, TEXT("Fx_Skip_Ref"));
			Say(60, TEXT("Fx_Skip_After"));
			return 0.f;
		}));
		S.Add(WaitFor(L + TEXT(": the row typed to its share"), [Fraction]()
		{
			const UTextChannelComponent* C = Channel();
			return C && C->GetCurrentRowName() == TEXT("Fx_Skip_Ref") && C->GetShownCells() >= FMath::CeilToInt32(Fraction * C->GetCurrentText().Len());
		}, 15.f));
		AddPress(S, L, [L]()
		{
			const UTextChannelComponent* C = Channel();
			const UTextChannelWidget* Widget = ChannelWidget();
			GRun.Int0 = C->GetCurrentText().Len();
			const int64 Whole = Lag(GS.PressFrame, GS.TypedOutFrame);
			Check(C->GetCurrentRowName() == TEXT("Fx_Skip_Ref") && C->IsCurrentTypedOut() && C->GetVisibleText() == C->GetCurrentText() && Whole == 0
				&& Widget && Widget->GetShownText() == C->GetCurrentText() && FinishedCount(TEXT("Fx_Skip_Ref")) == 0 && Completions() > 0,
				FString::Printf(TEXT("%s: within a frame of the key the box shows the row's whole text, the row not ended (%lld frames; %d of %d characters)"),
					*L, Whole, C->GetShownCells(), C->GetCurrentText().Len()));
			RequestShot(FString::Printf(TEXT("Key_Completed_%s"), *L.Right(4).Replace(TEXT("%"), TEXT("pc")).TrimStartAndEnd()));
		});
		S.Add(WaitFor(L + TEXT(": the shot"), []() { return GShotReady; }, 3.f, [L]()
		{
			const int32 Diff = BoxDiff(GShotBox, GShotBoxSize, GRun.RefBox, GRun.RefSize);
			Check(Diff >= 0 && Diff <= GShotBox.Num() / 200, FString::Printf(TEXT("%s: the box glyph for glyph as at the end of its typing without the key (%d of %d pixels differ by more than 6 levels)"),
				*L, Diff, GShotBox.Num()));
			return 0.f;
		}));
		S.Add(WaitFor(L + TEXT(": the row held, then ended"), []() { return Channel()->GetCurrentRowName() != TEXT("Fx_Skip_Ref"); }, 20.f, [L]()
		{
			const double Held = GS.RowReal - GS.PressReal;
			const double Expected = Channel()->GetHoldSecondsFor(GRun.Int0);
			Check(FMath::Abs(Held - Expected) <= 2.0 * GS.MaxDelta + 0.02, FString::Printf(TEXT("%s: held for the time a row typed out is held, counted from the key (%.3f s, expected %.3f s, frames up to %.3f s)"),
				*L, Held, Expected, GS.MaxDelta));
			return 0.f;
		}));
	}

	static void AddKeySteps(TArray<FStep>& S)
	{
		// The reference: the same row typed out without the key.
		S.Add(Do(TEXT("key: the reference, typed out without the key"), []()
		{
			ResetCase();
			StandAtMouth();
			Say(140, TEXT("Fx_Skip_Ref"));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("key: the reference typed out"), []() { return Channel()->IsCurrentTypedOut(); }, 15.f, []() { return 0.1f; }));
		S.Add(Do(TEXT("key: the reference's shot"), []() { RequestShot(TEXT("Key_Reference_TypedOut")); return 0.f; }));
		S.Add(WaitFor(TEXT("key: the reference's shot taken"), []() { return GShotReady; }, 3.f, []()
		{
			GRun.RefBox = GShotBox;
			GRun.RefSize = GShotBoxSize;
			Note(FString::Printf(TEXT("the reference box: %d x %d pixels"), GShotBoxSize.X, GShotBoxSize.Y));
			return 0.f;
		}));
		AddCompleteCase(S, 0.1f);
		AddCompleteCase(S, 0.5f);
		AddCompleteCase(S, 0.9f);

		// A row typed out by itself, skipped; then one typed out by the key, skipped.
		S.Add(Do(TEXT("key, skipped: three rows"), []()
		{
			ResetCase();
			Say(60, TEXT("Fx_Skip_A"));
			Say(60, TEXT("Fx_Skip_B"));
			Say(60, TEXT("Fx_Skip_C"));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("key, skipped: the first typed out by itself"), []() { return Channel()->GetCurrentRowName() == TEXT("Fx_Skip_A") && Channel()->IsCurrentTypedOut(); }, 15.f));
		AddPress(S, TEXT("key, skipped (typed out by itself)"), []()
		{
			const UTextChannelComponent* C = Channel();
			const int64 L = Lag(GS.PressFrame, GS.RowFrame);
			Check(C->GetCurrentRowName() == TEXT("Fx_Skip_B") && L == 0 && C->GetShownCells() <= 2 && FinishedCount(TEXT("Fx_Skip_A")) == 1,
				FString::Printf(TEXT("key, skipped: within a frame of the key the row is gone and the next has started from its first character (%lld frames, %d characters shown)"),
					L, C->GetShownCells()));
			CheckFirstChar(TEXT("key, skipped (typed out by itself)"));
		});
		S.Add(WaitFor(TEXT("key, skipped: the second being typed"), []() { return IsTyping(); }, 10.f));
		AddPress(S, TEXT("key, completed then skipped, completed"), nullptr);
		AddPress(S, TEXT("key, completed then skipped, skipped"), []()
		{
			const UTextChannelComponent* C = Channel();
			Check(C->GetCurrentRowName() == TEXT("Fx_Skip_C") && C->GetShownCells() <= 2 && FinishedCount(TEXT("Fx_Skip_B")) == 1,
				FString::Printf(TEXT("key, skipped: a row typed out by the key, skipped: the next from its first character (%d characters)"), C->GetShownCells()));
			CheckFirstChar(TEXT("key, skipped (typed out by the key)"));
			Check(GS.MixViolations == 0 && GS.WidgetMismatches == 0, FString::Printf(TEXT("key, skipped: the visible text never a mix of two messages, every frame (%d mixed, %d box mismatches)"),
				GS.MixViolations, GS.WidgetMismatches));
		});

		// A row that ends by itself: the next after the gap, as before.
		S.Add(Do(TEXT("key, gap: two rows, the first ends by itself"), []()
		{
			ResetCase();
			Say(40, TEXT("Fx_Skip_G1"));
			Say(40, TEXT("Fx_Skip_G2"));
			GRun.LastGap = -1.0;
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("key, gap: the second row started"), []() { return Channel()->GetCurrentRowName() == TEXT("Fx_Skip_G2"); }, 20.f, []()
		{
			Check(GRun.LastGap >= 0.0 && FMath::Abs(GRun.LastGap - Channel()->GapSeconds) <= GRun.LastGapTolerance,
				FString::Printf(TEXT("key, gap: after a row that ends by itself the next starts after GapSeconds within two frames (%.1f ms, %lld frames; GapSeconds %.0f ms, two frames %.1f ms)"),
					GRun.LastGap * 1000.0, GRun.LastGapFrames, Channel()->GapSeconds * 1000.0, GRun.LastGapTolerance * 1000.0));
			return 0.f;
		}));

		// The last message, typed out and skipped: the exit lets the pawn through.
		S.Add(Do(TEXT("key, last: one line, the pawn at the exit's wall"), []()
		{
			ResetCase();
			Say(80, TEXT("Fx_Skip_Last"));
			return 0.f;
		}));
		AddWallWalk(S, TEXT("key, last"));
		S.Add(Do(TEXT("key, last: pressed against the wall"), []()
		{
			GRun.WalkDir = GRun.MouthFacing.Vector().GetSafeNormal2D();
			GRun.bWalking = true;
			if (AAreaExit* E = Exit()) { E->TestTravelRequests = 0; }
			return 0.2f;
		}));
		S.Add(WaitFor(TEXT("key, last: being typed, the wall up"), []() { return IsTyping() && Exit() && Exit()->IsHoldWallUp(); }, 10.f));
		AddPress(S, TEXT("key, last, completed"), nullptr);
		AddPress(S, TEXT("key, last, skipped"), []()
		{
			const int64 L = Lag(GS.PressFrame, GS.NotBusyFrame);
			Check(!Channel()->IsBusy() && L == 0, FString::Printf(TEXT("key, last: within a frame of the key the channel has nothing left to say (%lld frames)"), L));
		});
		S.Add(WaitFor(TEXT("key, last: the pawn through the exit"), []() { return Exit() && Exit()->TestTravelRequests > 0; }, 3.f, []()
		{
			const int64 L = Lag(GS.NotBusyFrame, GS.WallDownFrame);
			Check(L >= 0 && L <= 1 && Exit()->TestTravelRequests >= 1, FString::Printf(TEXT("key, last: the exit's wall down within a frame after (%lld frames), the pawn walked through: the travel asked (%d)"),
				L, Exit()->TestTravelRequests));
			StandAtMouth();
			Exit()->TestTravelRequests = 0;
			// The queue was empty at the skip: a message pushed later starts as on an empty channel, no rest of a gap.
			Say(40, TEXT("Fx_Skip_Later"));
			Check(Channel()->GetCurrentRowName() == TEXT("Fx_Skip_Later"), FString::Printf(TEXT("key, last: a message pushed after the skip that emptied the channel starts at once (%s)"),
				*Channel()->GetCurrentRowName().ToString()));
			Channel()->ClearAll();
			return 0.f;
		}));

		// The key held down for 2 s: one step.
		S.Add(Do(TEXT("key, held: a row and three behind it"), []()
		{
			ResetCase();
			Say(140, TEXT("Fx_Skip_Held"));
			Say(70, TEXT("Fx_Skip_Q1"));
			Say(70, TEXT("Fx_Skip_Q2"));
			Say(70, TEXT("Fx_Skip_Q3"));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("key, held: the row being typed"), []() { return IsTyping() && Channel()->GetShownCells() >= 5; }, 10.f, []()
		{
			GRun.Int0 = Completions();
			GRun.Int1 = Skips();
			GRun.Real0 = Presses();
			GRun.NewKey = SkipKey();
			PC()->InputKey(FInputKeyEventArgs::CreateSimulated(GRun.NewKey, IE_Pressed, 1.f));
			GRun.bHeldKey = true;
			GRun.NextRepeat = FPlatformTime::Seconds() + 0.5;
			return 2.f;
		}));
		S.Add(Do(TEXT("key, held: released after 2 s"), []()
		{
			GRun.bHeldKey = false;
			PC()->InputKey(FInputKeyEventArgs::CreateSimulated(GRun.NewKey, IE_Released, 0.f));
			return 0.1f;
		}));
		S.Add(Do(TEXT("key, held: judged"), []()
		{
			Check(Completions() - GRun.Int0 == 1 && Skips() - GRun.Int1 == 0 && Channel()->GetCurrentRowName() == TEXT("Fx_Skip_Held") && Channel()->GetQueuedCount() == 3,
				FString::Printf(TEXT("key, held for 2 s (with the OS's repeats): the row completed and nothing else (%d presses taken, %d completed, %d skipped, %d queued)"),
					Presses() - static_cast<int32>(GRun.Real0), Completions() - GRun.Int0, Skips() - GRun.Int1, Channel()->GetQueuedCount()));
			return 0.f;
		}));
		AddPress(S, TEXT("key, held, pressed again"), []()
		{
			Check(Channel()->GetCurrentRowName() == TEXT("Fx_Skip_Q1") && Channel()->GetShownCells() <= 2, TEXT("key, held: pressed again, the row skipped, the second from its first character"));
			CheckFirstChar(TEXT("key, held, pressed again"));
			GRun.Real0 = GS.RowReal;
		});
		S.Add(WaitFor(TEXT("key, held: the second typed out"), []() { return Channel()->GetCurrentRowName() == TEXT("Fx_Skip_Q1") && Channel()->IsCurrentTypedOut(); }, 10.f, []()
		{
			const double Typing = GS.TypedOutReal - GS.RowReal;
			// Its first character came with the key; the rest at its own speed.
			const double Expected = (Channel()->GetCurrentText().Len() - 1) / static_cast<double>(Channel()->GetCharsPerSecond(1.0));
			Check(FMath::Abs(Typing - Expected) <= 2.0 * GS.MaxDelta + 0.02, FString::Printf(TEXT("key, held: the rest of the second row typed at its own speed (%.3f s, expected %.3f s, frames up to %.3f s)"),
				Typing, Expected, GS.MaxDelta));
			return 0.f;
		}));

		// The engineer's line before a row: two presses pass it, then two the row.
		S.Add(Do(TEXT("key, engineer: a line before the row"), []()
		{
			ResetCase();
			NarrativeFixture::SetEngineerLines(W(), { { TEXT("Fx_Skip_Eng"), 1 } });
			Say(80, TEXT("Fx_Skip_Eng"));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("key, engineer: the engineer's line being typed"), []() { return IsTyping() && Channel()->GetCurrentVoice() == ETextVoice::Engineer; }, 10.f));
		AddPress(S, TEXT("key, engineer, 1"), nullptr);
		AddPress(S, TEXT("key, engineer, 2"), []()
		{
			Check(Channel()->GetCurrentRowName() == TEXT("Fx_Skip_Eng") && Channel()->GetCurrentVoice() == ETextVoice::Home && Channel()->GetShownCells() <= 2,
				FString::Printf(TEXT("key, engineer: two presses pass the engineer's line and the row follows (%s)"), *Channel()->GetCurrentRowName().ToString()));
		});
		AddPress(S, TEXT("key, engineer, 3"), nullptr);
		AddPress(S, TEXT("key, engineer, 4"), []()
		{
			Check(!Channel()->IsBusy() && FinishedCount(TEXT("Fx_Skip_Eng")) == 1 && Started(NarrativeFixture::GetEngineerLineName(TEXT("Fx_Skip_Eng"), 1)) == 1,
				TEXT("key, engineer: two more pass the row; each said once"));
			NarrativeFixture::SetEngineerLines(W(), {});
		});

		// The entity's found rows (what the red marking is told with), completed and skipped.
		S.Add(Do(TEXT("key, found: the entity found"), []()
		{
			ResetCase();
			Check(Run() && !Run()->IsEntityFound() && Run()->MarkEntityFound(TEXT("tls.SkipLineCheck"), EEntityFoundBy::Sighting), TEXT("key, found: the entity marked found (by a sighting)"));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("key, found: the engineer's EntitySeen row being typed"), []() { return IsTyping(); }, 10.f, []()
		{
			Note(FString::Printf(TEXT("before the found row: %s (%s voice)"), *Channel()->GetCurrentRowName().ToString(),
				Channel()->GetCurrentVoice() == ETextVoice::Engineer ? TEXT("the engineer's") : TEXT("another")));
			return 0.f;
		}));
		AddPress(S, TEXT("key, found, the seen row completed"), nullptr);
		AddPress(S, TEXT("key, found, the seen row skipped"), []()
		{
			Check(Channel()->GetCurrentRowName() == TEXT("A1_EntityFound_1"), FString::Printf(TEXT("key, found: the found row follows at once (%s)"), *Channel()->GetCurrentRowName().ToString()));
		});
		S.Add(WaitFor(TEXT("key, found: A1_EntityFound_1 being typed"), []() { return Channel()->GetCurrentRowName() == TEXT("A1_EntityFound_1") && IsTyping(); }, 10.f));
		AddPress(S, TEXT("key, found, completed"), nullptr);
		AddPress(S, TEXT("key, found, skipped"), []()
		{
			Check(Run()->IsEntityFound() && Started(TEXT("A1_EntityFound_1")) == 1 && FinishedCount(TEXT("A1_EntityFound_1")) == 1,
				FString::Printf(TEXT("key, found: completed and skipped, the marking on and its row said once (%d started, %d finished)"), Started(TEXT("A1_EntityFound_1")),
					FinishedCount(TEXT("A1_EntityFound_1"))));
		});
		S.Add(Do(TEXT("key, found: once"), []()
		{
			Check(Run()->IsEntityFound() && !Run()->MarkEntityFound(TEXT("tls.SkipLineCheck: again"), EEntityFoundBy::Sighting),
				TEXT("key, found: the marking switched on once (marking it again does nothing)"));
			return 1.f;
		}));
		S.Add(Do(TEXT("key, found: nothing more said"), []()
		{
			Check(!Channel()->IsBusy() && Started(TEXT("A1_EntityFound_1")) == 1, TEXT("key, found: nothing said twice"));
			Run()->SetEntityFound(GRun.bSavedFound, TEXT("tls.SkipLineCheck: put back"));
			return 0.f;
		}));

		// A twin AI's part, completed and skipped: its translation whole, stored as a part played.
		S.Add(Do(TEXT("key, twin: a payment at a twin AI's terminal"), []()
		{
			ResetCase();
			UWorld* World = W();
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ATwinAITerminal* T = World->SpawnActor<ATwinAITerminal>(ATwinAITerminal::StaticClass(), FTransform(Char()->GetActorLocation() + FVector(0, 0, -5000)), Params);
			if (!T)
			{
				Check(false, TEXT("key, twin: a twin AI's terminal spawned"));
				return 0.f;
			}
			GRun.Twin = T;
			T->InteractRadius = 100000.f;
			UEnergySubsystem* Energy = UEnergySubsystem::Get(World);
			Energy->AddBankedEnergy(T->GetCost() + 1);
			GRun.Int0 = Run()->GetArchive().TwinPartsPlayed;
			Check(T->TryActivate(Char()), TEXT("key, twin: the payment taken"));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("key, twin: the twin AI's row being typed"), []() { return Channel()->GetCurrentVoice() == ETextVoice::Twin && IsTyping() && Channel()->GetTranslatedCells() < Channel()->GetCurrentText().Len(); }, 20.f));
		AddPress(S, TEXT("key, twin, completed"), []()
		{
			const UTextChannelComponent* C = Channel();
			const int32 Len = C->GetCurrentText().Len();
			GRun.Row0 = C->GetCurrentRowName();
			Check(C->GetCurrentVoice() == ETextVoice::Twin && C->GetShownCells() == Len && C->GetTranslatedCells() == Len && C->IsCurrentTypedOut(),
				FString::Printf(TEXT("key, twin: completed, its translation whole (%d shown, %d translated of %d)"), C->GetShownCells(), C->GetTranslatedCells(), Len));
		});
		AddPress(S, TEXT("key, twin, skipped"), []()
		{
			Check(Channel()->GetCurrentRowName() != GRun.Row0 && Run()->GetArchive().TwinPartsPlayed == GRun.Int0 + 1,
				FString::Printf(TEXT("key, twin: skipped; the part is in the archive as a part played (%d, before %d)"), Run()->GetArchive().TwinPartsPlayed, GRun.Int0));
			if (ATwinAITerminal* T = GRun.Twin.Get()) { T->Destroy(); }
		});

		// Where the key does nothing: Stopped, the pause menu, the run lost.
		S.Add(Do(TEXT("key, stopped: a line being typed, then a Stop"), []()
		{
			ResetCase();
			Say(80, TEXT("Fx_Skip_Stopped"));
			return 0.6f;
		}));
		S.Add(Do(TEXT("key, stopped: a Stop"), []()
		{
			TS()->Toggle();
			GRun.Int0 = Completions();
			GRun.Int1 = Skips();
			return 0.3f;
		}));
		AddPress(S, TEXT("key, stopped"), []()
		{
			const UTextChannelComponent* C = Channel();
			Check(IsStopped() && Completions() == GRun.Int0 && Skips() == GRun.Int1 && C->IsSuspended() && !C->IsVisible() && C->GetCurrentRowName() == TEXT("Fx_Skip_Stopped")
				&& !C->IsCurrentTypedOut(), TEXT("key, stopped: the key changes nothing (the line waits for Normal time)"));
			TS()->Toggle();
		});
		S.Add(Do(TEXT("key, stopped: after the Resume"), []()
		{
			const UTextChannelComponent* C = Channel();
			Check(!IsStopped() && C->GetCurrentRowName() == TEXT("Fx_Skip_Stopped") && C->GetShownCells() <= 2 && Completions() == GRun.Int0 && Skips() == GRun.Int1,
				FString::Printf(TEXT("key, stopped: after the Resume the line is typed from its first character (%d characters)"), C->GetShownCells()));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("key, pause: the line being typed"), []() { return IsTyping(); }, 10.f, []()
		{
			Check(StdPC() && StdPC()->PauseGame(), TEXT("key, pause: the pause menu opens"));
			GRun.Int0 = Completions();
			GRun.Int1 = Skips();
			return 0.3f;
		}));
		AddPressMaybeIgnored(S, TEXT("key, pause"), []()
		{
			Check(Completions() == GRun.Int0 && Skips() == GRun.Int1 && !Channel()->IsCurrentTypedOut(), TEXT("key, pause: behind the pause menu the key changes nothing"));
			StdPC()->ResumeGame();
		});
		S.Add(Do(TEXT("key, lost: the run lost"), []()
		{
			UHomeStateSubsystem* H = UHomeStateSubsystem::Get(W());
			GRun.Real0 = H ? H->GetBatteryFraction() : 1.0;
			GRun.BlinkStart0 = H ? H->GetHomeSecondsElapsed() : 0.0;
			if (H)
			{
				H->RestoreState(0.0001, GRun.BlinkStart0);
				H->ApplyJump(EHomeJumpCause::Contact, 1, 0.f);
			}
			Say(80, TEXT("Fx_Skip_Lost"));
			GRun.Int0 = Completions();
			GRun.Int1 = Skips();
			return 0.3f;
		}));
		AddPressMaybeIgnored(S, TEXT("key, lost"), []()
		{
			const UHomeStateSubsystem* H = UHomeStateSubsystem::Get(W());
			Check(H && H->IsRunLost() && Completions() == GRun.Int0 && Skips() == GRun.Int1, TEXT("key, lost: once the run is lost the key changes nothing"));
		});
		S.Add(Do(TEXT("key, lost: the run given back"), []()
		{
			if (UHomeStateSubsystem* H = UHomeStateSubsystem::Get(W())) { H->RestoreState(GRun.Real0, GRun.BlinkStart0); }
			if (URunSubsystem* R = Run(); R && R->GetLossScreen())
			{
				R->GetLossScreen()->CloseScreen();
				R->GetLossScreen()->RemoveFromParent();
			}
			if (APlayerController* C = PC())
			{
				C->ResetIgnoreMoveInput();
				C->ResetIgnoreLookInput();
				if (APawn* P = C->GetPawn()) { P->EnableInput(C); }
				C->SetInputMode(FInputModeGameOnly());
				C->SetShowMouseCursor(false);
				if (AStdPlayerController* Std = Cast<AStdPlayerController>(C)) { Std->bCanPause = true; }
			}
			ResetCase();
			return 0.3f;
		}));

		// The key follows a rebinding.
		S.Add(Do(TEXT("key, rebinding"), []()
		{
			GRun.NewKey = TimeStateDebug::FreeKey(W(), { SkipKey() });
			FText Message;
			UStdInputSubsystem* Input = TimeStateDebug::StdInputOf(W());
			const EStdRemapResult Result = Input ? Input->RemapKey(TEXT("SkipLine"), EPlayerMappableKeySlot::First, GRun.NewKey, Message) : EStdRemapResult::Rejected;
			Note(FString::Printf(TEXT("Skip line rebound to %s: result %d, \"%s\""), *GRun.NewKey.ToString(), static_cast<int32>(Result), *Message.ToString()));
			Say(80, TEXT("Fx_Skip_Rebound"));
			return 0.4f;
		}));
		S.Add(WaitFor(TEXT("key, rebinding: the line being typed"), []() { return IsTyping(); }, 10.f, []()
		{
			GRun.Int0 = Completions();
			return 0.f;
		}));
		AddPressMaybeIgnored(S, TEXT("key, rebinding: the old key"), []()
		{
			Check(Completions() == GRun.Int0 && !Channel()->IsCurrentTypedOut(), TEXT("key, rebinding: the old key does nothing"));
		}, []() { return FKey(EKeys::R); });
		AddPress(S, TEXT("key, rebinding: the new key"), []()
		{
			Check(GRun.NewKey.IsValid() && SkipKey() == GRun.NewKey && Completions() == GRun.Int0 + 1 && Channel()->IsCurrentTypedOut(),
				FString::Printf(TEXT("key, rebinding: the key follows a rebinding (%s completes the line)"), *GRun.NewKey.ToString()));
			TimeStateDebug::RestoreBindings(W(), GRun.SavedBindings);
		}, []() { return GRun.NewKey; });
	}

	// The tests' hook: another tls.* command switches the hold, the doors' blink and the hint off; the key still skips.
	static void AddHookSteps(TArray<FStep>& S, bool bArea)
	{
		S.Add(Do(TEXT("hook: another tls.* command"), []()
		{
			ResetCase();
			GEngine->Exec(W(), TEXT("tls.Report"));
			Run()->ResetSkipLineUsedForTests();
			SkipHint()->ResetForTests();
			Say(120, TEXT("Fx_Skip_Hook"));
			return 0.2f;
		}));
		S.Add(Do(TEXT("hook: off"), [bArea]()
		{
			const int32 Before = Asks();
			const bool bAnswered = Char()->NotifyHeldByLines(TEXT("tls.SkipLineCheck: the hook's case"));
			Check(Run()->AreExitHoldAndHintsOff() && !bAnswered && Asks() == Before && !SkipHint()->IsShown() && (!bArea || (Exit() && !Exit()->IsHeldByLines())),
				FString::Printf(TEXT("hook: after tls.Report the hold%s, the doors' blink and the hint are off (a hold is not answered, the hint hidden)"), bArea ? TEXT(" of the exit") : TEXT("")));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("hook: the line being typed"), []() { return IsTyping(); }, 10.f));
		AddPress(S, TEXT("hook, key 1"), nullptr);
		AddPress(S, TEXT("hook, key 2"), []()
		{
			Check(!Channel()->IsBusy() && Skips() > 0 && !GS.bHintEver, TEXT("hook: the key still completes and skips; the hint never shown"));
			GEngine->Exec(W(), TEXT("tls.HoldAndHints.Live 1"));
			Run()->ResetSkipLineUsedForTests();
			SkipHint()->ResetForTests();
			Say(80, TEXT("Fx_Skip_Hook_On"));
		});
		S.Add(Do(TEXT("hook: tls.HoldAndHints.Live 1"), [bArea]()
		{
			if (bArea) { CheckNaturalGaps(TEXT("area 1")); }
			Check(!Run()->AreExitHoldAndHintsOff() && (!bArea || (Exit() && Exit()->IsHeldByLines())),
				FString::Printf(TEXT("hook: tls.HoldAndHints.Live 1 brings them back%s"), bArea ? TEXT(" (the exit held with the line on the channel)") : TEXT("")));
			Channel()->ClearAll();
			return 0.2f;
		}));
	}

	// =====================================================================================================
	// Prologue_Home: the hangar's door held while the briefing is said, then the briefing completed and skipped
	// =====================================================================================================

	static FVector FloorAt(const FVector& Where)
	{
		FHitResult Hit;
		FCollisionQueryParams Params(TEXT("SkipLineFloor"), false, Char());
		if (W()->LineTraceSingleByChannel(Hit, Where + FVector(0, 0, 150), Where - FVector(0, 0, 400), ECC_Visibility, Params))
		{
			return Hit.ImpactPoint;
		}
		return Where;
	}

	static void StandAway()
	{
		GRun.bWalking = false;
		ATestLidarCharacter* P = Char();
		const APrologueBriefingTerminal* T = GRun.Terminal.Get();
		if (!P || !T)
		{
			return;
		}
		const FVector Target = T->GetActorLocation() + T->GetActorForwardVector() * 110.f;
		const FVector Feet = FloorAt(GRun.Away);
		P->SetActorLocation(Feet + FVector(0, 0, P->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2.f), false, nullptr, ETeleportType::ResetPhysics);
		GRun.WalkDir = (Target - GRun.Away).GetSafeNormal2D();
		PC()->SetControlRotation(GRun.WalkDir.Rotation());
	}

	static void AddDoorWalk(TArray<FStep>& S, const FString& L)
	{
		S.Add(Do(L + TEXT(": walk to the terminal"), []()
		{
			GRun.Int0 = Asks();
			StandAway();
			Check(GRun.Terminal.IsValid() && !GRun.Terminal->IsInRange(Char()), TEXT("held door: the walk starts out of the terminal's reach"));
			GRun.bWalking = true;
			return 0.f;
		}));
		S.Add(WaitFor(L + TEXT(": within the terminal's reach"), []() { return GRun.Terminal.IsValid() && GRun.Terminal->IsInRange(Char()); }, 8.f, []()
		{
			GRun.bWalking = false;
			return 0.1f;
		}));
	}

	static void AddHomeSteps(TArray<FStep>& S)
	{
		S.Add(Do(TEXT("home: the briefing asked for, the pawn away from the terminal"), []()
		{
			ResetCase();
			StandAway();
			GS.Progress = 0.f;
			// Brief 63: the route's time for the session, long enough that the rows completed and skipped end before it.
			GRun.SavedRouteSeconds = UTheLastShiftSettings::Get()->Hologram.RouteDrawSeconds;
			MutableSettings()->Hologram.RouteDrawSeconds = 30.f;
			APrologueLineTrigger::Say(W(), PrologueGroups::Hologram);
			Check(GRun.Terminal->HasBriefingStarted() && !GRun.Terminal->IsBriefed() && Channel()->IsBusy(), TEXT("home: the briefing started, the terminal not yet working, the channel speaks"));
			return 0.3f;
		}));
		AddDoorWalk(S, TEXT("home, held door"));
		S.Add(Do(TEXT("home, held door: judged"), []()
		{
			const int64 L = Lag(GS.AskFrame, GS.HintShownFrame);
			Check(Asks() - GRun.Int0 == 1 && GRun.Terminal->GetHeldDoorWatch().GetAnswers() == 1 && Channel()->IsFrameBlinking(),
				FString::Printf(TEXT("held door: walked to the hangar's terminal with a Hologram row on the channel, the blink asked once (%d)"), Asks() - GRun.Int0));
			Check(SkipHint() && SkipHint()->IsShown() && L >= 0 && L <= 1 && SkipHint()->GetShownKey() == SkipKey(),
				FString::Printf(TEXT("held door: the hint shows, with the key bound to Skip line (%lld frames; %s)"), L, *HintText(SkipHint())));
			GRun.BlinkStart0 = RealNow() - Channel()->GetFrameBlinkSeconds();
			return 0.f;
		}));
		AddDoorWalk(S, TEXT("home, held door again"));
		S.Add(Do(TEXT("home, held door again: judged"), []()
		{
			const double Start = RealNow() - Channel()->GetFrameBlinkSeconds();
			Check(Channel()->IsFrameBlinking() && FMath::Abs(Start - GRun.BlinkStart0) < 0.02 && Asks() - GRun.Int0 == 1,
				FString::Printf(TEXT("held door: walked away and back while it blinks: asked again (%d), the blink not started over (started %.3f s and %.3f s)"),
					Asks() - GRun.Int0, GRun.BlinkStart0, Start));
			GFrameLevels.Reset();
			GCollectFrames = true;
			RequestShot(TEXT("HeldDoor_Home_Blink"));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("held door: shots of the blink"), []()
		{
			// One shot each frame while the blink lasts, half a second.
			if (GShotReady) { RequestShot(); }
			return Channel()->GetFrameBlinkSeconds() > 1.85 || !Channel()->IsFrameBlinking();
		}, 3.f, []()
		{
			GCollectFrames = false;
			// By measure: the frame line's highest and lowest median over the shots of the blink (the flag of each shot logged).
			float High = 0.f, Low = 255.f;
			int32 NBright = 0;
			for (const TPair<bool, float>& P : GFrameLevels)
			{
				NBright += P.Key ? 1 : 0;
				High = FMath::Max(High, P.Value);
				Low = FMath::Min(Low, P.Value);
			}
			Check(GFrameLevels.Num() >= 2 && High - Low >= 60.f, FString::Printf(TEXT("held door: the frame line's pixels at two levels at least 60 apart (%.0f and %.0f over %d shots of the blink, %d in its bright half)"),
				High, Low, GFrameLevels.Num(), NBright));
			return 0.f;
		}));
		S.Add(Do(TEXT("held door: the blink's end"), []() { return 0.6f; }));
		// The hook for the doors (the briefing goes on: nothing is cleared).
		S.Add(Do(TEXT("home, hook: another tls.* command"), []()
		{
			GEngine->Exec(W(), TEXT("tls.Report"));
			return 0.1f;
		}));
		S.Add(Do(TEXT("home, hook: the doors' blink off"), []()
		{
			const bool bAnswered = Char()->NotifyHeldByLines(TEXT("tls.SkipLineCheck: the hook's case"));
			Check(Run()->AreExitHoldAndHintsOff() && !bAnswered && !SkipHint()->IsShown(), TEXT("hook: after tls.Report the doors' blink and the hint are off (a hold is not answered, the hint hidden)"));
			return 0.1f;
		}));
		AddDoorWalk(S, TEXT("home, hook"));
		S.Add(Do(TEXT("home, hook: judged"), []()
		{
			Check(Channel()->IsBusy() && Asks() == GRun.Int0 && !Channel()->IsFrameBlinking() && !SkipHint()->IsShown(),
				TEXT("hook: off, walked to the held door with a row on the channel: no blink, no hint"));
			GEngine->Exec(W(), TEXT("tls.HoldAndHints.Live 1"));
			StandAway();
			return 0.2f;
		}));
	}

	static void AddBriefingSteps(TArray<FStep>& S)
	{
		// The briefing's rows, from where they are now: each completed and skipped with the key.
		S.Add(Do(TEXT("briefing: completed and skipped one by one"), []()
		{
			Check(!GRun.Terminal->IsBriefed() && Channel()->IsBusy(), FString::Printf(TEXT("briefing: the terminal not working while its rows are said (now %s, %d queued)"),
				*Channel()->GetCurrentRowName().ToString(), Channel()->GetQueuedCount()));
			return 0.f;
		}));
		for (int32 I = 0; I < 6; ++I)
		{
			S.Add(WaitFor(FString::Printf(TEXT("briefing, row %d: being typed, or the briefing said"), I + 1), []() { return IsTyping() || !Channel()->IsBusy(); }, 15.f));
			AddPress(S, FString::Printf(TEXT("briefing, row %d, completed"), I + 1), [I]()
			{
				if (!Channel()->IsBusy() && GS.bBriefed)
				{
					return;
				}
				const bool bLast = Channel()->GetQueuedCount() == 0;
				if (bLast)
				{
					const int64 L = Lag(GS.PressFrame, GS.BriefedFrame);
					// Brief 63: the terminal's wait as before; the route on its own clock, still under whole (it was whole here before).
					Check(GRun.Terminal->IsBriefed() && GRun.Terminal->AcceptsPayment() && L >= 0 && L <= 1 && GS.Progress > 0.f && GS.Progress < 1.f,
						FString::Printf(TEXT("briefing: the last row completed: the terminal works within a frame (%lld frames), the route under whole on its own clock (%.4f)"), L, GS.Progress));
				}
				else
				{
					Check(!GRun.Terminal->IsBriefed(), FString::Printf(TEXT("briefing, row %d (%s): completed, the terminal not yet working (route %.3f)"), I + 1,
						*Channel()->GetCurrentRowName().ToString(), GS.Progress));
				}
			});
			AddPress(S, FString::Printf(TEXT("briefing, row %d, skipped"), I + 1), [I]()
			{
				if (Channel()->GetCurrentRowName() != GS.Row || GS.RowFrame != GS.PressFrame || Channel()->GetCurrentRowName().IsNone())
				{
					return;
				}
				CheckFirstChar(FString::Printf(TEXT("briefing, row %d, skipped"), I + 1));
			});
		}
		S.Add(Do(TEXT("briefing: judged"), []()
		{
			bool bOnce = true;
			FString Counts;
			for (const FName& Row : GRun.Listener.IsValid() ? GRun.Listener->Started : TArray<FName>())
			{
				bOnce &= Started(Row) == 1 && FinishedCount(Row) <= 1;
				Counts += FString::Printf(TEXT("%s%s %d/%d"), Counts.IsEmpty() ? TEXT("") : TEXT(", "), *Row.ToString(), Started(Row), FinishedCount(Row));
			}
			Check(GRun.Terminal->IsBriefed() && !GS.bProgressBack && bOnce && !Channel()->IsBusy(),
				FString::Printf(TEXT("briefing: the route's share never went back, every row said once and ended once, the terminal working (%s)"), *Counts));
			Check(FMath::IsNearlyEqual(GRun.Terminal->GetBriefedRunSeconds(), GRun.Terminal->GetBriefedRunSeconds()) && GS.BriefedFrame != 0,
				FString::Printf(TEXT("briefing: briefed once (run clock %.3f s)"), GRun.Terminal->GetBriefedRunSeconds()));
			return 0.f;
		}));
		// Brief 63: the briefing said, the route goes on by itself to whole, RouteDrawSeconds after its start.
		S.Add(WaitFor(TEXT("briefing: the route goes on to whole"), []() { return GS.Progress >= 1.f; }, 45.f, []()
		{
			const float Start = GRun.Terminal->GetRouteStartRunSeconds();
			const double Clock = (TS() ? TS()->GetRunSeconds() : 0.0) - Start;
			Check(Start >= 0.f && !GS.bProgressBack && FMath::Abs(Clock - UTheLastShiftSettings::Get()->GetHologramTuning().RouteDrawSeconds) <= 0.1,
				FString::Printf(TEXT("briefing: the route went on by itself to whole, %.3f s after its start (RouteDrawSeconds %.1f), never back"), Clock,
					UTheLastShiftSettings::Get()->GetHologramTuning().RouteDrawSeconds));
			return 0.f;
		}));
		AddDoorWalk(S, TEXT("briefing, the terminal working"));
		S.Add(Do(TEXT("briefing, the terminal working: judged"), []()
		{
			Check(Asks() == GRun.Int0 && !Channel()->IsFrameBlinking() && !SkipHint()->IsShown(),
				TEXT("held door: the channel empty and the terminal working: no blink and no hint"));
			CheckNaturalGaps(TEXT("home"));
			return 0.f;
		}));
	}

	static void Start()
	{
		if (GRun.bRunning)
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("tls.SkipLineCheck is already running."));
			return;
		}
		GRun = FRun();
		GS = FSample();
		UWorld* World = W();
		GRun.Map = World ? World->GetMapName() : TEXT("none");
		GRun.Map.RemoveFromStart(World ? World->StreamingLevelsPrefix : FString());
		GRun.SavedRow = UTheLastShiftSettings::Get()->StopHintRow;
		const bool bArea = URunSubsystem::GetActIndexOf(World) == 1;
		bool bHome = false;
		for (TActorIterator<APrologueBriefingTerminal> It(World); World && It; ++It)
		{
			GRun.Terminal = *It;
			bHome = true;
		}
		TArray<FStep>& S = GRun.Steps;
		S.Add(WaitFor(TEXT("the map is playable"), [bArea]() { return (!bArea || AAreaGenerator::IsAreaReady(W())) && Char() && SkipHint() && Channel() && ChannelWidget(); }, 90.f, [bArea]()
		{
			Check(SkipHint()->GetKind() == EKeyHintKind::SkipLine && SkipHint() != StopHint() && SkipHint() != FlashHint(), TEXT("the pawn has the Skip line hint (the same widget, its own kind)"));
			Check(Run() && !Run()->AreExitHoldAndHintsOff(), TEXT("the hold and the hints are on for this play session (this check is exempt from the tests' switch)"));
			Check(SkipKey() == EKeys::R, FString::Printf(TEXT("Skip line is bound to R by default (%s)"), *SkipKey().ToString()));
			if (IsStopped()) { TS()->Toggle(); }
			GRun.SavedBindings = TimeStateDebug::SaveBindings(W());
			NarrativeFixture::Install(W());
			GRun.bFixture = true;
			GRun.Listener.Reset(NewObject<UTlsTextTestListener>());
			GRun.Listener->Bind(Channel());
			Run()->ResetSkipLineUsedForTests();
			SkipHint()->ResetForTests();
			GRun.bSavedFound = Run()->IsEntityFound();
			GRun.SavedTwinParts = Run()->GetArchive().TwinPartsPlayed;
			GRun.SavedEnergy = UEnergySubsystem::Get(W()) ? UEnergySubsystem::Get(W())->GetBankedEnergy() : -1;
			if (bArea)
			{
				for (TActorIterator<AEntity> It(W()); It; ++It)
				{
					GRun.Entity = *It;
					GRun.SavedThreshold = It->AwakenThresholdSeconds;
					It->AwakenThresholdSeconds = 100000.f;
					Check(It->GetState() == EEntityState::Dormant, TEXT("the entity dormant, and held so for the run"));
					break;
				}
				for (int32 Order = 901; Order <= 903; ++Order)
				{
					NarrativeFixture::AddMessageRow(ETextTrigger::AreaStart, 1, Order);
				}
				MutableSettings()->StopHintRow = TEXT("A1_AreaStart_902");
				AAreaExit* E = Exit();
				if (!E)
				{
					Check(false, TEXT("an area exit"));
					return -1.f;
				}
				E->bTestHoldTravel = true;
				E->TestTravelRequests = 0;
				const FVector Fwd = E->GetActorForwardVector().GetSafeNormal2D();
				const FVector Ext = E->GetVolume()->GetUnscaledBoxExtent();
				const UCapsuleComponent* Cap = Char()->GetCapsuleComponent();
				GRun.Mouth = E->GetActorLocation() - Fwd * (Ext.X + 300.f) - FVector(0, 0, Ext.Z) + FVector(0, 0, Cap->GetScaledCapsuleHalfHeight() + 2.f);
				GRun.MouthFacing = Fwd.Rotation();
				Note(TEXT("the narrative fixture installed with A1_AreaStart_901 to 903; StopHintRow A1_AreaStart_902 for the run; the exit's travel held (counted)"));
			}
			else
			{
				// The briefing: the fixture's Hologram_1 and three rows of its own, an engineer's line before the second.
				UDataTable* Prologue = UTheLastShiftSettings::Get()->LoadPrologueTable();
				for (int32 Order = 901; Order <= 903; ++Order)
				{
					FPrologueRow Row;
					Row.Group = PrologueGroups::Hologram;
					Row.Order = Order;
					Row.Text = FText::FromString(FString::Printf(TEXT("Fixture briefing row %d: a neutral line said while the check presses the Skip line key."), Order));
					Prologue->AddRow(FName(*FString::Printf(TEXT("Hologram_%d"), Order)), Row);
				}
				NarrativeFixture::SetEngineerLines(W(), { { TEXT("Hologram_901"), 1 } });
				// Away: along the corridor from the terminal's front, the side with more room.
				const APrologueBriefingTerminal* T = GRun.Terminal.Get();
				const FVector Front = T->GetActorLocation() + T->GetActorForwardVector() * 110.f;
				FVector Best = Front;
				float BestFree = -1.f;
				for (const float Sign : { 1.f, -1.f })
				{
					const FVector Dir = T->GetActorRightVector() * Sign;
					FHitResult Hit;
					FCollisionQueryParams Params(TEXT("SkipLineAway"), false, Char());
					const FVector From = Front + FVector(0, 0, 100);
					const float Free = W()->LineTraceSingleByChannel(Hit, From, From + Dir * 800.f, ECC_Visibility, Params) ? Hit.Distance : 800.f;
					if (Free > BestFree)
					{
						BestFree = Free;
						Best = Front + Dir * FMath::Min(Free - 60.f, T->GetInteractRadius() + 250.f);
					}
				}
				GRun.Away = Best;
				Channel()->ClearAll();
				Note(FString::Printf(TEXT("the narrative fixture installed with Hologram_901 to 903 and an engineer's line before Hologram_901; the terminal's reach %.0f cm, the walk from %.0f cm"),
					T->GetInteractRadius(), FVector::Dist2D(Best, T->GetActorLocation())));
			}
			GS.bOn = true;
			return 0.5f;
		}));
		if (bArea)
		{
			AddHintSteps(S);
			AddStopRowSteps(S);
			AddKeySteps(S);
			AddHookSteps(S, true);
		}
		else if (bHome)
		{
			AddHomeSteps(S);
			AddBriefingSteps(S);
		}
		else
		{
			S.Add(Do(TEXT("map"), []() { Check(false, TEXT("tls.SkipLineCheck runs in Area1_Hull or Prologue_Home (its departure state)")); return -1.f; }));
		}
		GRun.bRunning = true;
		GRun.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickRun));
		UE_LOG(LogTheLastShift, Log, TEXT("SkipLineCheck started in %s: %d steps."), *GRun.Map, S.Num());
	}
}

static FAutoConsoleCommandWithWorldAndArgs GTlsSkipLineCheckCommand(
	TEXT("tls.SkipLineCheck"),
	TEXT("tls.SkipLineCheck: (fresh PIE, a window of its own) Brief 60's Skip line key, its hint and the held doors. Area1_Hull: the hint at the exit's "
		"wall (key, place, look, the pause menu, kept by a completion, hidden when the channel is empty and back at the next hold, a hold while "
		"Stopped, stacked above the Stop hint, gone at the first skip, a skip before any hold); the key (a typing completed at 10, 50 and 90% "
		"glyph for glyph and held for its own time, a message skipped, the last one and the exit, held down 2 s, the engineer's line, the Stop "
		"hint's row, the found rows, a twin AI's part, Stopped, the pause menu, the run lost, a rebinding); the hook. Prologue_Home: the hangar's "
		"door held while the briefing is said (blink, hint, not started over, the hook), then the briefing completed and skipped row by row."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld*)
	{
		SkipLineDebug::Start();
	}));

#endif // !UE_BUILD_SHIPPING
