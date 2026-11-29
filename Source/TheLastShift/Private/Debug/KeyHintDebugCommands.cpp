// SPDX-License-Identifier: MIT

// Brief 58: tls.KeyHintCheck, the two key hints of area 1 (the flashlight hint's widget showing the Stop/Resume key and the
// Scan key) and the tests' switch of the hook. Area1_Hull: the Stop hint after its row (typed out, dropped, no row of that
// key, no AreaStart row), its key and a rebinding, gone at the first Stop and never back, never shown after a Stop before
// its row; the Scan hint at the first ready signal while Stopped, hidden at a Resume and shown again at the next ready, gone
// at the first scan fired with the key, its key; both hidden behind the pause menu and under a travel screen, where the
// flashlight hint stands and in its look; a scan's capture with the Scan hint shown is the capture without it; then the
// hook (another tls.* command switches the exits' hold and the hints off: a row on the channel and the exit travels, a Stop
// shows no hint; tls.HoldAndHints.Live 1 brings them back), and last a travel to the next area with a hint shown.
// Area2_ServerHalls (any other area): a short run, a Stop, the cooldown's end and a Resume show neither hint. It installs
// the narrative fixture (its own rows A1_AreaStart_901 to 903) and puts the fixture, the settings' row and the player's
// bindings back. Development builds only.

#include "Debug/TlsDebugCommon.h"
#include "Area/AreaExit.h"
#include "Area/AreaGenerator.h"
#include "Blueprint/UserWidget.h"
#include "Components/Border.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Containers/Ticker.h"
#include "Debug/NarrativeFixture.h"
#include "Debug/TestLidarCharacter.h"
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
#include "HAL/IConsoleManager.h"
#include "ImageUtils.h"
#include "Input/StdInputSubsystem.h"
#include "LidarScanComponent.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Narrative/NarrativeRows.h"
#include "Run/RunSubsystem.h"
#include "Run/TheLastShiftSettings.h"
#include "Scan/ScanDirectorComponent.h"
#include "TextChannel/TextChannelComponent.h"
#include "TheLastShift.h"
#include "Time/TimeStateSubsystem.h"
#include "UI/FlashlightHintWidget.h"
#include "UnrealClient.h"

#if !UE_BUILD_SHIPPING

namespace KeyHintDebug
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
		FKey FreeKey;
		bool bWalking = false;
		FVector WalkDir = FVector::ForwardVector;
		FVector WalkStart = FVector::ZeroVector;
		TArray<float> DepthShown;
		int32 DepthW = 0;
		int32 DepthH = 0;
		/** The entity held dormant for the run (its many Stops would awaken it, and a contact would end a Stop). */
		TWeakObjectPtr<AEntity> Entity;
		float SavedThreshold = 18.f;
	};
	static FRun GRun;

	/** What the sampler saw, every frame. */
	struct FSample
	{
		bool bOn = false;
		FName Watch;
		bool bWatchQueued = false;
		uint64 TypedOutFrame = 0;
		uint64 LeftQueueFrame = 0;
		uint64 StopShownFrame = 0;
		uint64 ScanShownFrame = 0;
		uint64 ReadyFrame = 0;
		bool bPrevReady = true;
		bool bStopEverShown = false;
		bool bScanEverShown = false;
		bool bStopShownBeforeTypedOut = false;
		bool bScanShownBeforeReady = false;
		int32 ScansAtStart = 0;
		uint64 CoveredFrame = 0;
		bool bStopShownCovered = false;
		bool bScanShownCovered = false;
	};
	static FSample GS;

	static void Check(bool bOk, const FString& What)
	{
		(bOk ? GRun.Passed : GRun.Failed) += 1;
		UE_LOG(LogTheLastShift, Log, TEXT("KeyHintCheck   %s  %s"), bOk ? TEXT("OK  ") : TEXT("FAIL"), *What);
	}

	static void Note(const FString& What) { UE_LOG(LogTheLastShift, Log, TEXT("KeyHintCheck   ..  %s"), *What); }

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
	static UFlashlightHintWidget* StopHint() { const ATestLidarCharacter* C = Char(); return C ? C->GetStopHint() : nullptr; }
	static UFlashlightHintWidget* ScanHint() { const ATestLidarCharacter* C = Char(); return C ? C->GetScanHint() : nullptr; }
	static UFlashlightHintWidget* FlashHint() { const ATestLidarCharacter* C = Char(); return C ? C->GetFlashlightHint() : nullptr; }
	static UTextChannelComponent* Channel() { ATestLidarCharacter* C = Char(); return C ? C->FindComponentByClass<UTextChannelComponent>() : nullptr; }
	static UScanDirectorComponent* Director() { ATestLidarCharacter* C = Char(); return C ? C->FindComponentByClass<UScanDirectorComponent>() : nullptr; }
	static ULidarScanComponent* Lidar() { ATestLidarCharacter* C = Char(); return C ? C->FindComponentByClass<ULidarScanComponent>() : nullptr; }
	static UTimeStateSubsystem* TS() { UWorld* World = W(); return World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr; }
	static bool IsStopped() { const UTimeStateSubsystem* T = TS(); return T && T->IsStopped(); }
	static URunSubsystem* Run() { return URunSubsystem::Get(W()); }
	static UTheLastShiftSettings* MutableSettings() { return GetMutableDefault<UTheLastShiftSettings>(); }

	static bool IsTransitioning()
	{
		const UWorld* World = W();
		const UGameInstance* GI = World ? World->GetGameInstance() : nullptr;
		const UStdFlowSubsystem* Flow = GI ? GI->GetSubsystem<UStdFlowSubsystem>() : nullptr;
		return Flow && Flow->IsTransitioning();
	}

	static AAreaExit* Exit()
	{
		UWorld* World = W();
		for (TActorIterator<AAreaExit> It(World); World && It; ++It) { return *It; }
		return nullptr;
	}

	static FString HintText(const UFlashlightHintWidget* H)
	{
		if (!H)
		{
			return TEXT("no hint");
		}
		return FString::Printf(TEXT("%s, %s, \"%s\""), H->IsShown() ? TEXT("shown") : TEXT("hidden"),
			*StaticEnum<EFlashlightHintState>()->GetNameStringByValue(static_cast<int64>(H->GetHintState())), *H->GetShownText());
	}

	static FName RowName(int32 Order) { return FName(*FString::Printf(TEXT("A1_AreaStart_%d"), Order)); }

	/** A level of the text channel at which a message is dropped (Silent): the lowest battery fraction. */
	static double SilentBattery()
	{
		const UTextChannelComponent* C = Channel();
		for (double B : { 0.0, 0.001, 0.005, 0.01 })
		{
			if (C && C->GetLevelForBattery(B) == ETextDegradation::Silent)
			{
				return B;
			}
		}
		return 0.0;
	}

	/** The fixture's three AreaStart rows of area 1, pushed in order (the second at Silent when asked). */
	static void PushStartRows(bool bSecondSilent)
	{
		UTextChannelComponent* C = Channel();
		for (int32 Order = 901; Order <= 903; ++Order)
		{
			FTextChannelContext Context;
			Context.BatteryFraction = Order == 902 && bSecondSilent ? SilentBattery() : 1.0;
			C->PushRow(RowName(Order), Context);
		}
	}

	/** As at the start of the map: Normal time, the channel empty, both hints as new, the sampler watching Watch. */
	static void ResetCase(FName Watch)
	{
		if (IsStopped()) { TS()->Toggle(); }
		if (UTextChannelComponent* C = Channel())
		{
			C->ClearAll();
			C->ResetSaidEngineerLines();
		}
		if (UFlashlightHintWidget* H = StopHint()) { H->ResetForTests(); }
		if (UFlashlightHintWidget* H = ScanHint()) { H->ResetForTests(); }
		GS = FSample();
		GS.bOn = true;
		GS.Watch = Watch;
		const UScanDirectorComponent* D = Director();
		GS.bPrevReady = D && D->IsScanReady();
	}

	static void Sample()
	{
		if (!GS.bOn)
		{
			return;
		}
		const UTextChannelComponent* C = Channel();
		const UFlashlightHintWidget* SH = StopHint();
		const UFlashlightHintWidget* KH = ScanHint();
		const UScanDirectorComponent* D = Director();
		if (C && !GS.Watch.IsNone())
		{
			if (GS.TypedOutFrame == 0 && C->GetCurrentRowName() == GS.Watch && C->IsCurrentTypedOut())
			{
				GS.TypedOutFrame = GFrameCounter;
			}
			const bool bQueued = C->IsQueued(GS.Watch);
			if (GS.bWatchQueued && !bQueued && GS.LeftQueueFrame == 0)
			{
				GS.LeftQueueFrame = GFrameCounter;
			}
			GS.bWatchQueued = bQueued;
		}
		if (SH && SH->IsShown())
		{
			GS.bStopEverShown = true;
			GS.bStopShownBeforeTypedOut |= GS.TypedOutFrame == 0 && GS.LeftQueueFrame == 0;
			if (GS.StopShownFrame == 0) { GS.StopShownFrame = GFrameCounter; }
		}
		const bool bReady = D && D->IsScanReady() && IsStopped();
		if (bReady && !GS.bPrevReady && GS.ReadyFrame == 0)
		{
			GS.ReadyFrame = GFrameCounter;
		}
		GS.bPrevReady = bReady;
		if (KH && KH->IsShown())
		{
			GS.bScanEverShown = true;
			GS.bScanShownBeforeReady |= GS.ReadyFrame == 0;
			if (GS.ScanShownFrame == 0) { GS.ScanShownFrame = GFrameCounter; }
		}
		if (IsTransitioning())
		{
			if (GS.CoveredFrame == 0) { GS.CoveredFrame = GFrameCounter; }
			GS.bStopShownCovered |= SH && SH->IsShown();
			GS.bScanShownCovered |= KH && KH->IsShown();
		}
		if (GRun.bWalking)
		{
			if (ATestLidarCharacter* P = Char()) { P->AddMovementInput(GRun.WalkDir, 1.f); }
		}
	}

	// --- Where the hint stands, and its look ---

	static FDelegateHandle GShotHandle;
	static bool GShotReady = false;

	static void HandleShot(int32 Width, int32 Height, const TArray<FColor>& Pixels)
	{
		UGameViewportClient::OnScreenshotCaptured().Remove(GShotHandle);
		GShotHandle.Reset();
		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(Width, Height, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Screenshots"), TEXT("Brief58"), TEXT("StopHint_Area1.png")));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		FFileHelper::SaveArrayToFile(Png, *Path);
		Note(FString::Printf(TEXT("shot saved (%d x %d): %s"), Width, Height, *Path));
		GShotReady = true;
	}

	/** The hint's panel in its own widget's space (the viewport): its centre's offset from the middle, its bottom's distance from the bottom. */
	static bool PanelPlace(const UFlashlightHintWidget* H, float& OutCentreOffset, float& OutBottom)
	{
		const UBorder* B = H ? H->GetHintBorder() : nullptr;
		if (!B)
		{
			return false;
		}
		const FGeometry& Root = H->GetCachedGeometry();
		const FGeometry& Panel = B->GetCachedGeometry();
		const FVector2D TopLeft = Root.AbsoluteToLocal(Panel.GetAbsolutePosition());
		const FVector2D BottomRight = Root.AbsoluteToLocal(Panel.GetAbsolutePosition() + Panel.GetAbsoluteSize());
		const FVector2D Size = Root.GetLocalSize();
		OutCentreOffset = static_cast<float>(0.5 * (TopLeft.X + BottomRight.X) - 0.5 * Size.X);
		OutBottom = static_cast<float>(Size.Y - BottomRight.Y);
		return Size.X > 0.0 && BottomRight.X > TopLeft.X;
	}

	static void CheckPlaceAndLook(const UFlashlightHintWidget* H, const FString& L)
	{
		const UFlashlightHintWidget* F = FlashHint();
		float Centre = 0.f, Bottom = 0.f;
		const bool bPlaced = PanelPlace(H, Centre, Bottom);
		Check(H && F && H->GetClass() == F->GetClass() && bPlaced && FMath::Abs(Centre) <= 1.f && F && FMath::Abs(Bottom - F->BottomMargin) <= 1.f,
			FString::Printf(TEXT("%s: it stands where the flashlight hint stands (the same widget %s; its panel's centre %.1f from the middle, its bottom %.1f above the bottom, the flashlight hint's place %.0f)"),
				*L, H ? *H->GetClass()->GetName() : TEXT("-"), Centre, Bottom, F ? F->BottomMargin : -1.f));
		Check(H && F && H->FontSize == F->FontSize && H->TextColor == F->TextColor && H->BackdropColor == F->BackdropColor && H->BottomMargin == F->BottomMargin,
			FString::Printf(TEXT("%s: in the flashlight hint's look (font size %d, text colour %s, backdrop %s)"), *L, H ? H->FontSize : -1, H ? *H->TextColor.ToString() : TEXT("-"),
				H ? *H->BackdropColor.ToString() : TEXT("-")));
	}

	// --- Runner ---

	static void Finish(const TCHAR* Why)
	{
		GRun.bRunning = false;
		GRun.bWalking = false;
		GS.bOn = false;
		if (UWorld* World = W())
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
		if (AAreaExit* E = Exit()) { E->bTestHoldTravel = false; E->TestTravelRequests = 0; }
		if (AEntity* E = GRun.Entity.Get()) { E->AwakenThresholdSeconds = GRun.SavedThreshold; }
		UE_LOG(LogTheLastShift, Log, TEXT("KeyHintCheck summary (%s) in %s: %d checks passed, %d failed%s."), GRun.Failed == 0 && GRun.Next >= GRun.Steps.Num() ? TEXT("PASS") : TEXT("FAIL"),
			*GRun.Map, GRun.Passed, GRun.Failed, Why);
	}

	static bool TickRun(float)
	{
		if (!GRun.bRunning)
		{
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

	// --- The Stop hint ---

	static void AddStopHintSteps(TArray<FStep>& S)
	{
		// 1: typed out.
		S.Add(Do(TEXT("stop, typed: the three AreaStart rows, the hint waits for the second"), []()
		{
			ResetCase(RowName(902));
			PushStartRows(false);
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("stop, typed: the row typed out and the hint shown"), []() { return GS.TypedOutFrame != 0 && GS.StopShownFrame != 0; }, 40.f, []()
		{
			const int64 Lag = static_cast<int64>(GS.StopShownFrame) - static_cast<int64>(GS.TypedOutFrame);
			Check(!GS.bStopShownBeforeTypedOut && Lag >= 0 && Lag <= 1,
				FString::Printf(TEXT("stop, typed: not shown before %s is typed out, shown within a frame after (%lld frames)"), *GS.Watch.ToString(), Lag));
			const FKey Bound = TimeStateDebug::BoundKey(W(), TEXT("TimeStopAction"));
			const UFlashlightHintWidget* H = StopHint();
			Check(H && Bound.IsValid() && H->GetShownKey() == Bound && H->GetShownText().EndsWith(H->StopTimeLabel.ToString()),
				FString::Printf(TEXT("stop, typed: it shows the key bound to Stop/Resume, %s (%s)"), *Bound.ToString(), *HintText(H)));
			CheckPlaceAndLook(H, TEXT("stop hint"));
			GShotReady = false;
			GShotHandle = UGameViewportClient::OnScreenshotCaptured().AddStatic(&HandleShot);
			FScreenshotRequest::RequestScreenshot(FString(), true, false);
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("stop, typed: the shot"), []() { return GShotReady; }, 3.f, []()
		{
			// A rebinding: the hint follows it at once.
			GRun.FreeKey = TimeStateDebug::FreeKey(W(), { TimeStateDebug::BoundKey(W(), TEXT("TimeStopAction")) });
			FText Message;
			UStdInputSubsystem* Input = TimeStateDebug::StdInputOf(W());
			const EStdRemapResult Result = Input ? Input->RemapKey(TEXT("StopTime"), EPlayerMappableKeySlot::First, GRun.FreeKey, Message) : EStdRemapResult::Rejected;
			Note(FString::Printf(TEXT("Stop time rebound to %s: result %d, \"%s\""), *GRun.FreeKey.ToString(), static_cast<int32>(Result), *Message.ToString()));
			return 0.4f;
		}));
		S.Add(Do(TEXT("stop, rebinding: the hint's key"), []()
		{
			const FKey Bound = TimeStateDebug::BoundKey(W(), TEXT("TimeStopAction"));
			Check(GRun.FreeKey.IsValid() && Bound == GRun.FreeKey && StopHint() && StopHint()->GetShownKey() == GRun.FreeKey,
				FString::Printf(TEXT("stop, rebinding: the hint follows a rebinding (%s; bound %s)"), *HintText(StopHint()), *Bound.ToString()));
			TimeStateDebug::RestoreBindings(W(), GRun.SavedBindings);
			return 0.3f;
		}));
		S.Add(Do(TEXT("stop, first Stop"), []()
		{
			Check(StopHint() && StopHint()->IsShown() && StopHint()->GetShownKey() == TimeStateDebug::BoundKey(W(), TEXT("TimeStopAction")),
				FString::Printf(TEXT("stop: the player's key back, the hint shows it (%s)"), *HintText(StopHint())));
			TS()->Toggle();
			return 0.3f;
		}));
		S.Add(Do(TEXT("stop, after the first Stop"), []()
		{
			const UFlashlightHintWidget* H = StopHint();
			Check(IsStopped() && H && !H->IsShown() && H->GetHintState() == EFlashlightHintState::Done, FString::Printf(TEXT("stop: gone at the first Stop (%s)"), *HintText(H)));
			TS()->Toggle();
			return 0.4f;
		}));
		S.Add(Do(TEXT("stop, Resume, second Stop"), []()
		{
			const UFlashlightHintWidget* H = StopHint();
			Check(!IsStopped() && H && !H->IsShown(), FString::Printf(TEXT("stop: not back after the Resume (%s)"), *HintText(H)));
			TS()->Toggle();
			return 0.4f;
		}));
		S.Add(Do(TEXT("stop, second Resume"), []()
		{
			Check(IsStopped() && StopHint() && !StopHint()->IsShown(), TEXT("stop: not shown at the second Stop"));
			TS()->Toggle();
			return 0.6f;
		}));
		S.Add(Do(TEXT("stop, second Resume: judged"), []()
		{
			const UFlashlightHintWidget* H = StopHint();
			Check(!IsStopped() && H && !H->IsShown() && H->GetHintState() == EFlashlightHintState::Done, FString::Printf(TEXT("stop: not back after a second Stop and Resume (%s)"), *HintText(H)));
			return 0.f;
		}));

		// 2: a Stop before the row.
		S.Add(Do(TEXT("stop, early: the rows, a Stop at once"), []()
		{
			ResetCase(RowName(902));
			PushStartRows(false);
			TS()->Toggle();
			return 0.4f;
		}));
		S.Add(Do(TEXT("stop, early: Resume"), []() { TS()->Toggle(); return 0.f; }));
		S.Add(WaitFor(TEXT("stop, early: the row typed out"), []() { return GS.TypedOutFrame != 0; }, 40.f, []() { return 1.f; }));
		S.Add(Do(TEXT("stop, early: judged"), []()
		{
			Check(!GS.bStopEverShown && StopHint() && StopHint()->GetHintState() == EFlashlightHintState::Done,
				FString::Printf(TEXT("stop, early: a Stop before the row: never shown (%s)"), *HintText(StopHint())));
			return 0.f;
		}));

		// 3: the row dropped (Silent).
		S.Add(Do(TEXT("stop, dropped: the second row at Silent"), []()
		{
			ResetCase(RowName(902));
			PushStartRows(true);
			Note(FString::Printf(TEXT("the second row pushed at battery %.3f (level %s)"), SilentBattery(), Channel() ? *StaticEnum<ETextDegradation>()->GetNameStringByValue(static_cast<int64>(Channel()->GetLevelForBattery(SilentBattery()))) : TEXT("-")));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("stop, dropped: the row left the queue and the hint shown"), []() { return GS.LeftQueueFrame != 0 && GS.StopShownFrame != 0; }, 40.f, []()
		{
			const int64 Lag = static_cast<int64>(GS.StopShownFrame) - static_cast<int64>(GS.LeftQueueFrame);
			Check(GS.TypedOutFrame == 0 && !GS.bStopShownBeforeTypedOut && Lag >= 0 && Lag <= 1,
				FString::Printf(TEXT("stop, dropped: never typed, the hint shown when it would have been said (it left the queue; %lld frames)"), Lag));
			return 0.f;
		}));

		// 4: no row of that key.
		S.Add(Do(TEXT("stop, no row: the settings name a row that does not exist"), []()
		{
			MutableSettings()->StopHintRow = TEXT("A1_AreaStart_999");
			ResetCase(RowName(903));
			PushStartRows(false);
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("stop, no row: the last AreaStart row typed out and the hint shown"), []() { return GS.TypedOutFrame != 0 && GS.StopShownFrame != 0; }, 40.f, []()
		{
			const int64 Lag = static_cast<int64>(GS.StopShownFrame) - static_cast<int64>(GS.TypedOutFrame);
			Check(!GS.bStopShownBeforeTypedOut && Lag >= 0 && Lag <= 1,
				FString::Printf(TEXT("stop, no row of that key: shown after the AreaStart rows (the last, %s, typed out; %lld frames)"), *GS.Watch.ToString(), Lag));
			MutableSettings()->StopHintRow = TEXT("A1_AreaStart_902");
			return 0.f;
		}));

		// 5: no AreaStart row at all.
		S.Add(Do(TEXT("stop, none: area 1 with no AreaStart row"), []()
		{
			UDataTable* Table = Channel() ? Channel()->GetMessageTable() : nullptr;
			for (const FName& Name : UTextChannelComponent::FindRows(Table, ETextTrigger::AreaStart, 1))
			{
				Table->RemoveRow(Name);
			}
			ResetCase(NAME_None);
			return 0.3f;
		}));
		S.Add(Do(TEXT("stop, none: judged"), []()
		{
			Check(GS.StopShownFrame != 0 && StopHint() && StopHint()->IsShown(), FString::Printf(TEXT("stop, none: shown at once (%s)"), *HintText(StopHint())));
			// The pause menu: hidden behind it, back after it.
			Check(StdPC() && StdPC()->PauseGame(), TEXT("stop, menu: the pause menu opens"));
			return 0.3f;
		}));
		S.Add(Do(TEXT("stop, menu: behind the pause menu"), []()
		{
			Check(StopHint() && !StopHint()->IsShown(), FString::Printf(TEXT("stop, menu: hidden behind the pause menu (%s)"), *HintText(StopHint())));
			Check(StdPC() && StdPC()->ResumeGame(), TEXT("stop, menu: the pause menu closes"));
			return 0.3f;
		}));
		S.Add(Do(TEXT("stop, menu: after it"), []()
		{
			Check(StopHint() && StopHint()->IsShown(), FString::Printf(TEXT("stop, menu: shown again after it (%s)"), *HintText(StopHint())));
			for (int32 Order = 901; Order <= 903; ++Order)
			{
				NarrativeFixture::AddMessageRow(ETextTrigger::AreaStart, 1, Order);
			}
			return 0.f;
		}));
	}

	// --- The Scan hint ---

	/** The sampler watches again; the hints keep their state. */
	static void ResetSampler()
	{
		GS = FSample();
		GS.bOn = true;
		GS.bPrevReady = true;
	}

	static void AddScanHintSteps(TArray<FStep>& S)
	{
		S.Add(Do(TEXT("scan: Stop"), []()
		{
			ResetCase(NAME_None);
			TS()->Toggle();
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("scan: the ready signal and the hint"), []() { return GS.ReadyFrame != 0 && GS.ScanShownFrame != 0; }, 12.f, []()
		{
			const int64 Lag = static_cast<int64>(GS.ScanShownFrame) - static_cast<int64>(GS.ReadyFrame);
			const FKey Bound = TimeStateDebug::BoundKey(W(), TEXT("ScanAction"));
			const UFlashlightHintWidget* H = ScanHint();
			Check(!GS.bScanShownBeforeReady && Lag >= 0 && Lag <= 1, FString::Printf(TEXT("scan: not shown before the first cooldown ends while Stopped, shown within a frame of the ready signal (%lld frames)"), Lag));
			Check(H && Bound.IsValid() && H->GetShownKey() == Bound && H->GetShownText().EndsWith(H->ScanLabel.ToString()),
				FString::Printf(TEXT("scan: it shows the key bound to Scan, %s (%s)"), *Bound.ToString(), *HintText(H)));
			Check(Lidar() && Lidar()->GetAliveScanCount() >= 1 && H && H->GetHintState() == EFlashlightHintState::Active,
				FString::Printf(TEXT("scan: the Stop's automatic first scan does not remove it (%d scans alive)"), Lidar() ? Lidar()->GetAliveScanCount() : -1));
			CheckPlaceAndLook(H, TEXT("scan hint"));
			Check(StdPC() && StdPC()->PauseGame(), TEXT("scan, menu: the pause menu opens"));
			return 0.3f;
		}));
		S.Add(Do(TEXT("scan, menu: behind the pause menu"), []()
		{
			Check(ScanHint() && !ScanHint()->IsShown(), FString::Printf(TEXT("scan, menu: hidden behind the pause menu (%s)"), *HintText(ScanHint())));
			Check(StdPC() && StdPC()->ResumeGame(), TEXT("scan, menu: the pause menu closes"));
			return 0.3f;
		}));
		S.Add(Do(TEXT("scan, menu: after it; Resume"), []()
		{
			Check(ScanHint() && ScanHint()->IsShown(), FString::Printf(TEXT("scan, menu: shown again after it (%s)"), *HintText(ScanHint())));
			TS()->Toggle();
			return 0.4f;
		}));
		S.Add(Do(TEXT("scan, Resume: hidden; Stop again"), []()
		{
			const UFlashlightHintWidget* H = ScanHint();
			Check(!IsStopped() && H && !H->IsShown() && H->GetHintState() == EFlashlightHintState::Idle,
				FString::Printf(TEXT("scan: hidden at a Resume before any scan by the key (%s)"), *HintText(H)));
			ResetSampler();
			TS()->Toggle();
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("scan: shown again at the next ready"), []() { return GS.ReadyFrame != 0 && GS.ScanShownFrame != 0; }, 12.f, []()
		{
			const int64 Lag = static_cast<int64>(GS.ScanShownFrame) - static_cast<int64>(GS.ReadyFrame);
			Check(!GS.bScanShownBeforeReady && Lag >= 0 && Lag <= 1, FString::Printf(TEXT("scan: at the next Stop not shown before the ready signal, shown again within a frame of it (%lld frames)"), Lag));
			// A scan the director fires (not the key): the hint stays; its capture is read back.
			Check(Director() && Director()->RequestScan() && ScanHint() && ScanHint()->IsShown(), TEXT("scan, capture: a scan fired by the director (not the key) with the hint shown"));
			return 0.4f;
		}));
		S.Add(Do(TEXT("scan, capture: read back"), []()
		{
			FLidarScanContext Context;
			const bool bShown = ScanHint() && ScanHint()->IsShown();
			const bool bRead = Lidar() && Lidar()->ReadNewestScanDepth(GRun.DepthShown, GRun.DepthW, GRun.DepthH, Context);
			Check(bShown && bRead, FString::Printf(TEXT("scan, capture: read back with the hint shown (%d x %d)"), GRun.DepthW, GRun.DepthH));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("scan, capture: ready again"), []() { return Director() && Director()->IsScanReady(); }, 8.f, []()
		{
			// The hint hidden for this scan (as new: it shows again at the next ready).
			ScanHint()->ResetForTests();
			return 0.1f;
		}));
		S.Add(Do(TEXT("scan, capture: a scan with the hint hidden"), []()
		{
			Check(ScanHint() && !ScanHint()->IsShown() && Director() && Director()->RequestScan(), TEXT("scan, capture: a scan fired with the hint hidden"));
			return 0.4f;
		}));
		S.Add(Do(TEXT("scan, capture: compared"), []()
		{
			TArray<float> Depth;
			int32 DW = 0, DH = 0;
			FLidarScanContext Context;
			const bool bOk = Lidar() && Lidar()->ReadNewestScanDepth(Depth, DW, DH, Context);
			int32 Differ = 0;
			for (int32 I = 0; bOk && I < Depth.Num() && I < GRun.DepthShown.Num(); ++I)
			{
				Differ += FMath::Abs(Depth[I] - GRun.DepthShown[I]) > 0.5f ? 1 : 0;
			}
			Check(bOk && DW == GRun.DepthW && DH == GRun.DepthH && Differ == 0,
				FString::Printf(TEXT("scan, capture: the capture with the Scan hint shown is the capture without it (%d of %d texels differ)"), Differ, Depth.Num()));
			ResetSampler();
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("scan: shown at the ready, then the key"), []() { return GS.ScanShownFrame != 0; }, 8.f, []()
		{
			Check(TimeStateDebug::PressKey(W(), TimeStateDebug::BoundKey(W(), TEXT("ScanAction"))), TEXT("scan: a scan fired with the key"));
			return 0.4f;
		}));
		S.Add(Do(TEXT("scan: after the key"), []()
		{
			const UFlashlightHintWidget* H = ScanHint();
			Check(H && !H->IsShown() && H->GetHintState() == EFlashlightHintState::Done, FString::Printf(TEXT("scan: gone at the first scan fired with the key (%s)"), *HintText(H)));
			ResetSampler();
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("scan: ready again"), []() { return GS.ReadyFrame != 0; }, 8.f, []() { return 0.5f; }));
		S.Add(Do(TEXT("scan: Resume, then the next Stop"), []()
		{
			TS()->Toggle();
			return 0.4f;
		}));
		S.Add(Do(TEXT("scan: the next Stop"), []()
		{
			const bool bShownSoFar = GS.bScanEverShown;
			ResetSampler();
			GS.bScanEverShown = bShownSoFar;
			TS()->Toggle();
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("scan: its ready signal"), []() { return GS.ReadyFrame != 0; }, 12.f, []()
		{
			Check(!GS.bScanEverShown && ScanHint() && !ScanHint()->IsShown() && ScanHint()->GetHintState() == EFlashlightHintState::Done,
				FString::Printf(TEXT("scan: never back after the scan by the key, at the next ready and the next Stop's (%s)"), *HintText(ScanHint())));
			TS()->Toggle();
			return 0.4f;
		}));
	}

	// --- The hook ---

	static void AddHookSteps(TArray<FStep>& S)
	{
		S.Add(Do(TEXT("hook: another tls.* command"), []()
		{
			Check(Run() && !Run()->AreExitHoldAndHintsOff(), TEXT("hook: before it, the exits' hold and the hints are on (this check is exempt)"));
			GEngine->Exec(W(), TEXT("tls.Report"));
			Check(Run() && Run()->AreExitHoldAndHintsOff(), TEXT("hook: after tls.Report the exits' hold and the hints are off for this play session"));
			ResetCase(RowName(902));
			PushStartRows(false);
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("hook: the Stop hint's row typed out"), []() { return GS.TypedOutFrame != 0; }, 40.f, []()
		{
			Check(!GS.bStopEverShown, TEXT("hook, off: the Stop hint not shown after its row"));
			TS()->Toggle();
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("hook: the ready signal while Stopped"), []() { return GS.ReadyFrame != 0; }, 12.f, []()
		{
			Check(!GS.bScanEverShown && ScanHint() && !ScanHint()->IsShown(), TEXT("hook, off: a Stop in area 1 shows no Scan hint at the ready signal"));
			TS()->Toggle();
			// A row on the channel and the pawn walked at the exit: it travels (held by the check: counted).
			AAreaExit* E = Exit();
			FTextChannelContext Context;
			Channel()->PushText(TEXT("Fixture line said while the pawn walks at the exit."), Context, TEXT("Fx_KeyHint_Exit"));
			if (E && Char())
			{
				E->bTestHoldTravel = true;
				E->TestTravelRequests = 0;
				const FVector Fwd = E->GetActorForwardVector().GetSafeNormal2D();
				const FVector Ext = E->GetVolume()->GetUnscaledBoxExtent();
				const UCapsuleComponent* Cap = Char()->GetCapsuleComponent();
				const FVector Start = E->GetActorLocation() - Fwd * (Ext.X + 300.f) - FVector(0, 0, Ext.Z) + FVector(0, 0, Cap->GetScaledCapsuleHalfHeight() + 2.f);
				Char()->SetActorLocation(Start, false, nullptr, ETeleportType::ResetPhysics);
				PC()->SetControlRotation(Fwd.Rotation());
				GRun.WalkStart = Start;
				GRun.WalkDir = Fwd;
				GRun.bWalking = true;
			}
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("hook, off: the exit travels with a row on the channel"), []() { const AAreaExit* E = Exit(); return E && E->TestTravelRequests > 0; }, 4.f, []()
		{
			GRun.bWalking = false;
			const AAreaExit* E = Exit();
			Check(E && Channel() && Channel()->IsBusy() && !E->IsHoldWallUp(), FString::Printf(TEXT("hook, off: a row on the channel and the pawn walked through the exit: it travels (%d asked, wall up %d)"),
				E ? E->TestTravelRequests : -1, E && E->IsHoldWallUp() ? 1 : 0));
			GEngine->Exec(W(), TEXT("tls.HoldAndHints.Live 1"));
			return 0.2f;
		}));
		S.Add(Do(TEXT("hook: tls.HoldAndHints.Live 1"), []()
		{
			const AAreaExit* E = Exit();
			Check(Run() && !Run()->AreExitHoldAndHintsOff() && E && E->IsHeldByLines(),
				FString::Printf(TEXT("hook: tls.HoldAndHints.Live 1 brings them back (the exit held with the row on the channel: %s)"), E && E->IsHeldByLines() ? TEXT("yes") : TEXT("no")));
			// Out of the exit's box first (its travel still held): emptied, the channel releases the exit, and a pawn inside it
			// would travel at once, by design.
			if (Char()) { Char()->SetActorLocation(GRun.WalkStart, false, nullptr, ETeleportType::ResetPhysics); }
			Channel()->ClearAll();
			return 0.3f;
		}));
	}

	// --- Under a travel screen ---

	static void AddTravelSteps(TArray<FStep>& S)
	{
		S.Add(Do(TEXT("travel: the Stop hint shown"), []()
		{
			// Area 1 now has its AreaStart rows again; with nothing on the channel the hint waits for nothing (its row never queued).
			ResetCase(RowName(902));
			if (AAreaExit* M = Exit()) { M->bTestHoldTravel = false; M->TestTravelRequests = 0; }
			return 0.4f;
		}));
		S.Add(Do(TEXT("travel: to the next area"), []()
		{
			Check(StopHint() && StopHint()->IsShown(), FString::Printf(TEXT("travel: the Stop hint shown before the travel (%s)"), *HintText(StopHint())));
			if (GRun.bFixture)
			{
				NarrativeFixture::Restore(W());
				GRun.bFixture = false;
			}
			MutableSettings()->StopHintRow = GRun.SavedRow;
			Check(Run() && Run()->TravelToNextArea(), TEXT("travel: the travel to the next area asked"));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("travel: under the travel screen"), []() { return GS.CoveredFrame != 0 && GFrameCounter > GS.CoveredFrame + 3; }, 5.f, []()
		{
			Check(!GS.bStopShownCovered && !GS.bScanShownCovered, TEXT("travel: both hints hidden under a travel screen"));
			return 0.f;
		}));
	}

	// --- Another area: neither hint ---

	static void AddOtherAreaSteps(TArray<FStep>& S)
	{
		S.Add(Do(TEXT("other area: a Stop"), []()
		{
			GS = FSample();
			GS.bOn = true;
			GS.bPrevReady = true;
			TS()->Toggle();
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("other area: the cooldown's end while Stopped"), []() { return GS.ReadyFrame != 0; }, 12.f, []()
		{
			TS()->Toggle();
			return 1.f;
		}));
		S.Add(Do(TEXT("other area: judged"), []()
		{
			Check(!IsStopped() && !GS.bStopEverShown && !GS.bScanEverShown && StopHint() && ScanHint() && StopHint()->GetHintState() == EFlashlightHintState::Idle
				&& ScanHint()->GetHintState() == EFlashlightHintState::Idle,
				FString::Printf(TEXT("other area (act %d): a Stop, the cooldown's end and a Resume show neither hint (stop %s; scan %s)"), URunSubsystem::GetActIndexOf(W()),
					*HintText(StopHint()), *HintText(ScanHint())));
			return 0.f;
		}));
	}

	static void Start()
	{
		if (GRun.bRunning)
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("tls.KeyHintCheck is already running."));
			return;
		}
		GRun = FRun();
		GS = FSample();
		UWorld* World = W();
		GRun.Map = World ? World->GetMapName() : TEXT("none");
		GRun.Map.RemoveFromStart(World ? World->StreamingLevelsPrefix : FString());
		GRun.SavedRow = UTheLastShiftSettings::Get()->StopHintRow;
		TArray<FStep>& S = GRun.Steps;
		const int32 Act = URunSubsystem::GetActIndexOf(World);
		S.Add(WaitFor(TEXT("the map is playable"), []() { return AAreaGenerator::IsAreaReady(W()) && Char() && StopHint() && ScanHint() && Channel() && Director(); }, 90.f, []()
		{
			const UFlashlightHintWidget* SH = StopHint();
			const UFlashlightHintWidget* KH = ScanHint();
			Check(SH->GetKind() == EKeyHintKind::StopTime && KH->GetKind() == EKeyHintKind::Scan && FlashHint() && FlashHint()->GetKind() == EKeyHintKind::Flashlight,
				TEXT("the pawn has the three hints: the flashlight's, the Stop hint and the Scan hint (the same widget)"));
			Check(Run() && !Run()->AreExitHoldAndHintsOff(), TEXT("the hints are on for this play session (this check is exempt from the tests' switch)"));
			if (IsStopped()) { TS()->Toggle(); }
			for (TActorIterator<AEntity> It(W()); It; ++It)
			{
				GRun.Entity = *It;
				GRun.SavedThreshold = It->AwakenThresholdSeconds;
				It->AwakenThresholdSeconds = 100000.f;
				Check(It->GetState() == EEntityState::Dormant, TEXT("the entity dormant, and held so for the run"));
				break;
			}
			return 0.2f;
		}));
		if (Act == 1)
		{
			S.Add(Do(TEXT("fixture"), []()
			{
				GRun.SavedBindings = TimeStateDebug::SaveBindings(W());
				NarrativeFixture::Install(W());
				GRun.bFixture = true;
				for (int32 Order = 901; Order <= 903; ++Order)
				{
					NarrativeFixture::AddMessageRow(ETextTrigger::AreaStart, 1, Order);
				}
				MutableSettings()->StopHintRow = TEXT("A1_AreaStart_902");
				Note(TEXT("the narrative fixture installed with A1_AreaStart_901 to 903; StopHintRow A1_AreaStart_902 for the run"));
				return 0.2f;
			}));
			AddStopHintSteps(S);
			AddScanHintSteps(S);
			AddHookSteps(S);
			AddTravelSteps(S);
		}
		else
		{
			AddOtherAreaSteps(S);
		}
		GRun.bRunning = true;
		GRun.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickRun));
		UE_LOG(LogTheLastShift, Log, TEXT("KeyHintCheck started in %s (act %d): %d steps."), *GRun.Map, Act, S.Num());
	}
}

static FAutoConsoleCommandWithWorldAndArgs GTlsKeyHintCheckCommand(
	TEXT("tls.KeyHintCheck"),
	TEXT("tls.KeyHintCheck: (fresh PIE) Brief 58's two key hints. Area1_Hull: the Stop hint after its row (typed out, dropped, no row of that key, none), its "
		"key and a rebinding, gone at the first Stop and never back, never shown after a Stop before its row; the Scan hint at the first ready signal while "
		"Stopped, hidden at a Resume and shown again at the next ready, gone at the first scan fired with the key; both hidden behind the pause menu and under "
		"a travel screen, where the flashlight hint stands and in its look; a scan's capture with the Scan hint shown is the capture without it; the tests' "
		"switch of the hook and tls.HoldAndHints.Live 1; then a travel to the next area. Another area (Area2_ServerHalls): a Stop, the cooldown's end and a "
		"Resume show neither hint."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld*)
	{
		KeyHintDebug::Start();
	}));

#endif
