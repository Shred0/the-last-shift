// SPDX-License-Identifier: MIT

// The scan's wave: a scan's points appear in a front that spreads from the player (the lidar's reveal by distance, its
// values owned by ScanReveal in UTheLastShiftSettings and pushed by the scan director).
//
// The one place that switches the wave off for the tests: a hook that sees every console command before it runs
// (FStaticSelfRegisteringExec: UEngine::Exec asks it before the console manager). Every tls.* command of a play session
// that is not one of the wave's own (tls.Scan.Reveal, tls.ScanRevealCheck) or the developer's tls.Entity.Show switches the
// wave off for that session's game instance, if it is on (the first such command, and again any later one after
// tls.Scan.Reveal has put the session's values back) (UScanDirectorComponent::SetRevealOffForTests): every director pushes 0, 0 to its
// lidar at once and before every scan, so every test sees a scan whole however it fires it (the director, tls.Key, the
// lidar's Scan() directly). The session's values are not touched; they come back, logged, when the play session ends (and
// with tls.Scan.Reveal).
//
// Brief 54: the same hook keeps the engineer's steps and the creaks out of every test's run: every tls.* command of a play
// session that is not one of theirs (tls.StepCheck, tls.Audio.Live) or one of the audio's developer commands (tls.Audio.Set,
// .Report, .Play, .Record) or a way into a place to listen (tls.Run.Chamber, tls.Chamber.Battery, tls.Scan.Reveal,
// tls.Entity.Show) switches them off for that session's game instance (UGameAudioSubsystem::SetStepsAndCreaksOff), if they
// are on. Nothing else changes; they come back with the next play session, or with tls.Audio.Live 1 (until the next such command).
//
// Brief 58: the same hook keeps the exits' hold while a line is said and the Stop and Scan hints out of every test's run
// (Brief 60: and the held doors' blink and the Skip line hint): every tls.* command of a play session that is not
// tls.KeyHintCheck, tls.SkipLineCheck, tls.HoldAndHints.Live or one of the developer's commands above (tls.Audio.Live, .Set,
// .Report, .Play, .Record, tls.Run.Chamber, tls.Chamber.Battery, tls.Scan.Reveal, tls.Entity.Show) switches them off for
// that session's game instance (URunSubsystem::SetExitHoldAndHintsOff), if they are on; they come back with the next play
// session, or with tls.HoldAndHints.Live 1 (until the next such command). tls.ExitCheck switches the hold on for its own
// cases. The Skip line key itself is never switched off.
//
// tls.Scan.Reveal [Seconds] sets the wave's time for the session, from the next scan (no argument: logs it with the range,
// the speed and its ini line; 0: off). tls.ScanRevealCheck (an area map, PIE; Area1_Hull in the report): the player down a
// corridor at least 20 m long, a residue and the entity's figure in the scan's coverage (held still by the forms' test scope),
// the camera still; every time is read from the scan's own clock (its points' age) with each shot. Development builds only.

#include "Debug/TlsDebugCommon.h"
#include "Area/AreaInfo.h"
#include "Area/AreaTypes.h"
#include "Audio/GameAudioSubsystem.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Containers/Ticker.h"
#include "Debug/EntityFormTestScope.h"
#include "Debug/FrameCapsTestScope.h"
#include "Energy/PowerTerminal.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Entity/Entity.h"
#include "Framework/StdPlayerController.h"
#include "GameDelegates.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ImageUtils.h"
#include "LidarScanComponent.h"
#include "Misc/CoreMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NavigationSystem.h"
#include "Residue/Residue.h"
#include "Run/RunSubsystem.h"
#include "Run/TheLastShiftSettings.h"
#include "Scan/ScanDirectorComponent.h"
#include "TheLastShift.h"
#include "Time/TimeStateSubsystem.h"
#include "UnrealClient.h"

#if !UE_BUILD_SHIPPING

namespace ScanRevealDebug
{
	using TimeStateDebug::ResolveGameWorld;

	static FString IniLine(const FScanReveal& V)
	{
		return FString::Printf(TEXT("ScanReveal=(Seconds=%.2f)"), V.Seconds);
	}

	static FString LidarText(const ULidarScanComponent* L)
	{
		return L ? FString::Printf(TEXT("the player's lidar: RevealSpeed %.0f cm/s, RevealMaxSeconds %.2f s (%s)"), L->RevealSpeed, L->RevealMaxSeconds, L->IsRevealOn() ? TEXT("on") : TEXT("off"))
			: FString(TEXT("no player lidar"));
	}

	static ULidarScanComponent* PlayerLidar(UWorld* World)
	{
		const UScanDirectorComponent* D = World ? TimeStateDebug::FindPlayerDirector(World) : nullptr;
		return D ? D->GetLidarScan() : nullptr;
	}

	// =====================================================================================================
	// The one place: every tls.* command a test runs switches the wave off for its play session
	// =====================================================================================================

	/** The wave's own commands and the developer's tls.Entity.Show (Brief 33's developer check) leave the wave as it is. */
	static bool IsExempt(const FString& Name)
	{
		return Name.Equals(TEXT("tls.Scan.Reveal"), ESearchCase::IgnoreCase) || Name.Equals(TEXT("tls.ScanRevealCheck"), ESearchCase::IgnoreCase)
			|| Name.Equals(TEXT("tls.Entity.Show"), ESearchCase::IgnoreCase);
	}

	static FDelegateHandle GEndPlayHandle;
	static FString GSwitchedBy;

	static void HandleEndPlayMap()
	{
		if (!GSwitchedBy.IsEmpty())
		{
			UScanDirectorComponent::SetRevealOffForTests(nullptr, false);
			UE_LOG(LogTheLastShift, Log, TEXT("ScanReveal: the play session ended: the scan's wave is back to the session's values after the test run started by %s: %s."),
				*GSwitchedBy, *IniLine(UTheLastShiftSettings::GetScanReveal()));
			GSwitchedBy.Reset();
		}
	}

	/** Switches the wave off for World's game instance; Why names the command. Returns whether it was on before. */
	static bool SwitchOffForTests(UWorld* World, const FString& Why)
	{
		if (!World || !World->GetGameInstance() || UScanDirectorComponent::IsRevealOffForTests(World))
		{
			return false;
		}
		UScanDirectorComponent::SetRevealOffForTests(World->GetGameInstance(), true);
		GSwitchedBy = Why;
		if (!GEndPlayHandle.IsValid())
		{
			GEndPlayHandle = FGameDelegates::Get().GetEndPlayMapDelegate().AddStatic(&HandleEndPlayMap);
		}
		UE_LOG(LogTheLastShift, Log, TEXT("ScanReveal: %s: the scan's wave is off for this play session's test run (the session's values, %s, stay as they are and come back when the play session ends, or with tls.Scan.Reveal); %s."),
			*Why, *IniLine(UTheLastShiftSettings::GetScanReveal()), *LidarText(PlayerLidar(World)));
		return true;
	}

	/** Puts the session's values back now (the end of a test's run, or tls.Scan.Reveal), logged. */
	static void PutSessionValuesBack(const TCHAR* Why)
	{
		if (GSwitchedBy.IsEmpty())
		{
			return;
		}
		UScanDirectorComponent::SetRevealOffForTests(nullptr, false);
		UE_LOG(LogTheLastShift, Log, TEXT("ScanReveal: %s: the scan's wave is back to the session's values after the test run started by %s: %s; %s."), Why, *GSwitchedBy,
			*IniLine(UTheLastShiftSettings::GetScanReveal()), *LidarText(PlayerLidar(ResolveGameWorld(nullptr))));
		GSwitchedBy.Reset();
	}

	/**
	 * Brief 54: the commands that leave the steps and the creaks as they are: their own check and switch, the audio's
	 * developer commands (tuning, reporting, playing, the seam's recording) and the developer's ways into a place to listen.
	 */
	static bool IsExemptForSteps(const FString& Name)
	{
		static const TCHAR* Exempt[] = { TEXT("tls.StepCheck"), TEXT("tls.Audio.Live"), TEXT("tls.Audio.Set"), TEXT("tls.Audio.Report"), TEXT("tls.Audio.Play"),
			TEXT("tls.Audio.Record"), TEXT("tls.Run.Chamber"), TEXT("tls.Chamber.Battery"), TEXT("tls.Scan.Reveal"), TEXT("tls.Entity.Show") };
		for (const TCHAR* E : Exempt)
		{
			if (Name.Equals(E, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * Brief 58: the commands that leave the exits' hold and the Stop and Scan hints as they are: this brief's check of the
	 * hints and their switch, and the developer's commands (the audio's, which the developer's check of the steps uses, and
	 * the ways into a place to listen or look). tls.ExitCheck is not among them: it switches the hold on for its own cases.
	 */
	static bool IsExemptForHoldAndHints(const FString& Name)
	{
		static const TCHAR* Exempt[] = { TEXT("tls.KeyHintCheck"), TEXT("tls.SkipLineCheck"), TEXT("tls.HoldAndHints.Live"), TEXT("tls.Audio.Live"), TEXT("tls.Audio.Set"),
			TEXT("tls.Audio.Report"), TEXT("tls.Audio.Play"), TEXT("tls.Audio.Record"), TEXT("tls.Run.Chamber"), TEXT("tls.Chamber.Battery"),
			TEXT("tls.Scan.Reveal"), TEXT("tls.Entity.Show") };
		for (const TCHAR* E : Exempt)
		{
			if (Name.Equals(E, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	static bool HookExec(UWorld* InWorld, const TCHAR* Cmd, FOutputDevice&)
	{
		const TCHAR* Cursor = Cmd;
		FString Name;
		if (!Cmd || !FParse::Token(Cursor, Name, false) || !Name.StartsWith(TEXT("tls."), ESearchCase::IgnoreCase))
		{
			return false;
		}
		UWorld* World = InWorld && InWorld->IsGameWorld() ? InWorld : ResolveGameWorld(nullptr);
		if (World && World->IsGameWorld())
		{
			if (!IsExempt(Name))
			{
				SwitchOffForTests(World, Name);
			}
			// Brief 54: the same place keeps the steps and the creaks out of every test's run (for this play session's game
			// instance: they come back with the next play session, or with tls.Audio.Live 1).
			UGameAudioSubsystem* Audio = UGameAudioSubsystem::Get(World);
			if (Audio && !Audio->AreStepsAndCreaksOff() && !IsExemptForSteps(Name))
			{
				Audio->SetStepsAndCreaksOff(true, FString::Printf(TEXT("%s: off for this play session's test run (tls.Audio.Live 1 brings them back)"), *Name));
				UE_LOG(LogTheLastShift, Log, TEXT("Steps: %s: the steps and the creaks are off for this play session's test run (tls.Audio.Live 1 brings them back)."), *Name);
			}
			// Brief 58: the same place keeps the exits' hold while a line is said and the Stop and Scan hints out of every test's
			// run (for this play session's game instance: back with the next play session, or with tls.HoldAndHints.Live 1).
			URunSubsystem* Run = URunSubsystem::Get(World);
			if (Run && !Run->AreExitHoldAndHintsOff() && !IsExemptForHoldAndHints(Name))
			{
				Run->SetExitHoldAndHintsOff(true, FString::Printf(TEXT("%s: off for this play session's test run (tls.HoldAndHints.Live 1 brings them back)"), *Name));
			}
		}
		// Never claims the command: it runs as it always did.
		return false;
	}
}

static FStaticSelfRegisteringExec GTlsScanRevealTestHook(&ScanRevealDebug::HookExec);

// Brief 58: tls.HoldAndHints.Live [0|1]: the exits' hold while a line is said, the held doors' blink (Brief 60) and the
// Stop, Scan and Skip line hints on (1) or off (0) for this play session (no argument: logs them). The hook switches them
// off again at the play session's next other tls.* command.
static FAutoConsoleCommandWithWorldAndArgs GTlsHoldAndHintsLiveCommand(
	TEXT("tls.HoldAndHints.Live"),
	TEXT("tls.HoldAndHints.Live [0|1]: the exits' hold while a line is said, the held doors' blink and the Stop, Scan and Skip line hints on or off for this play session (no argument: logs them)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UWorld* Game = World && World->IsGameWorld() ? World : TimeStateDebug::ResolveGameWorld(nullptr);
		URunSubsystem* Run = Game ? URunSubsystem::Get(Game) : nullptr;
		if (!Run)
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("tls.HoldAndHints.Live: no game world."));
			return;
		}
		if (Args.Num() > 0)
		{
			Run->SetExitHoldAndHintsOff(!FCString::ToBool(*Args[0]), TEXT("tls.HoldAndHints.Live"));
		}
		const UTheLastShiftSettings* S = UTheLastShiftSettings::Get();
		UE_LOG(LogTheLastShift, Log, TEXT("tls.HoldAndHints.Live: the exits' hold, the held doors' blink and the Stop, Scan and Skip line hints are %s for this play session (bExitHold=%s, StopHintRow=%s, ExitHoldBlinkSeconds=%.2f, ExitHoldBlinksPerSecond=%.2f, HeldDoorReachCm=%.0f)."),
			Run->AreExitHoldAndHintsOff() ? TEXT("off") : TEXT("on"), S->bExitHold ? TEXT("True") : TEXT("False"), *S->StopHintRow.ToString(), S->GetExitHoldBlinkSeconds(),
			S->GetExitHoldBlinksPerSecond(), S->GetHeldDoorReachCm());
	}));

namespace ScanRevealDebug
{
	// =====================================================================================================
	// tls.ScanRevealCheck: the step runner on the core ticker
	// =====================================================================================================

	struct FStep
	{
		FString Label;
		TFunction<float()> Do;
		TFunction<bool()> Until;
		float Timeout = 0.f;
	};

	struct FRun
	{
		FString Name;
		TArray<FStep> Steps;
		int32 Next = 0;
		int32 Passed = 0;
		int32 Failed = 0;
		double WaitUntilReal = 0.0;
		double ConditionStartReal = -1.0;
		bool bRunning = false;
		TFunction<void()> Cleanup;
		FTSTicker::FDelegateHandle Ticker;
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

	static double Real() { return FPlatformTime::Seconds(); }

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

	static void Finish(const TCHAR* Why)
	{
		if (GRun.Cleanup)
		{
			GRun.Cleanup();
			GRun.Cleanup = nullptr;
		}
		GRun.bRunning = false;
		UE_LOG(LogTheLastShift, Log, TEXT("%s summary (%s): %d checks passed, %d failed%s."), *GRun.Name,
			GRun.Failed == 0 && GRun.Next >= GRun.Steps.Num() ? TEXT("PASS") : TEXT("FAIL"), GRun.Passed, GRun.Failed, Why);
	}

	static UWorld* W() { return ResolveGameWorld(nullptr); }

	static bool TickRun(float)
	{
		if (!GRun.bRunning)
		{
			return false;
		}
		const double Now = Real();
		if (Now < GRun.WaitUntilReal)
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
			if (GRun.ConditionStartReal < 0.0)
			{
				GRun.ConditionStartReal = Now;
			}
			const bool bMet = W() && Step.Until();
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
		GRun.WaitUntilReal = Real() + Delay;
		return true;
	}

	// --- World access ---

	static APlayerController* PC() { UWorld* World = W(); return World ? World->GetFirstPlayerController() : nullptr; }
	static AStdPlayerController* StdPC() { return Cast<AStdPlayerController>(PC()); }
	static APawn* Pawn() { const APlayerController* C = PC(); return C ? C->GetPawn() : nullptr; }
	static UTimeStateSubsystem* TS() { UWorld* World = W(); return World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr; }
	static UScanDirectorComponent* Director() { UWorld* World = W(); return World ? TimeStateDebug::FindPlayerDirector(World) : nullptr; }
	static ULidarScanComponent* Lidar() { const UScanDirectorComponent* D = Director(); return D ? D->GetLidarScan() : nullptr; }
	static URunSubsystem* Run() { return URunSubsystem::Get(W()); }
	static bool IsStopped() { const UTimeStateSubsystem* T = TS(); return T && T->IsStopped(); }
	static double WorldSeconds() { const UWorld* World = W(); return World ? World->GetTimeSeconds() : 0.0; }

	static AEntity* FindEntity()
	{
		UWorld* World = W();
		for (TActorIterator<AEntity> It(World); World && It; ++It)
		{
			return *It;
		}
		return nullptr;
	}

	static FVector EyeOf(const APawn* P)
	{
		const UCameraComponent* Camera = P ? P->FindComponentByClass<UCameraComponent>() : nullptr;
		return Camera ? Camera->GetComponentLocation() : (P ? P->GetActorLocation() + FVector(0.f, 0.f, 62.f) : FVector::ZeroVector);
	}

	static float EyeAboveFloor()
	{
		const ACharacter* Character = Cast<ACharacter>(Pawn());
		return Character ? Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2.f + static_cast<float>(EyeOf(Character).Z - Character->GetActorLocation().Z) : 160.f;
	}

	static bool OnNav(const FVector& Point, FVector& Out, const FVector& Extent = FVector(60.f, 60.f, 300.f))
	{
		UWorld* World = W();
		const UNavigationSystemV1* Nav = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
		FNavLocation Location;
		if (!Nav || !Nav->ProjectPointToNavigation(Point, Location, Extent))
		{
			return false;
		}
		Out = Location.Location;
		return true;
	}

	static void StandOn(const FVector& Floor, const FVector& LookAt)
	{
		ACharacter* Character = Cast<ACharacter>(Pawn());
		if (!Character)
		{
			return;
		}
		const float Half = Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		Character->SetActorLocation(Floor + FVector(0.f, 0.f, Half + 2.f), false, nullptr, ETeleportType::TeleportPhysics);
		Character->GetCharacterMovement()->StopMovementImmediately();
		if (APlayerController* C = PC())
		{
			C->SetControlRotation((LookAt - EyeOf(Character)).Rotation());
		}
	}

	static bool InSight(const FVector& Eye, const FVector& Target, const AActor* AlsoIgnore = nullptr)
	{
		FCollisionQueryParams Params(SCENE_QUERY_STAT(TlsRevealSight), false, FindEntity());
		Params.AddIgnoredActor(Pawn());
		Params.AddIgnoredActor(AlsoIgnore);
		FHitResult Hit;
		return !W()->LineTraceSingleByChannel(Hit, Eye, Target, ECC_Visibility, Params);
	}

	static void ResumeNow()
	{
		if (UTimeStateSubsystem* T = TS(); T && T->IsStopped())
		{
			T->Resume();
		}
	}

	static void StopNow()
	{
		if (UTimeStateSubsystem* T = TS(); T && !T->IsStopped())
		{
			T->Stop();
		}
	}

	// =====================================================================================================
	// State of the check
	// =====================================================================================================

	struct FShot
	{
		/** The scan's clock of the frame the shot shows (ClockNow or ClockPrev, as the calibration found). */
		double Clock = -1.0;
		/** The point system's age read in the frame's draw (after its world tick), and the age it had a frame before. */
		double ClockNow = -1.0;
		double ClockPrev = -1.0;
		float Dt = 0.f;
		uint64 Frame = 0;
		int32 Width = 0;
		int32 Height = 0;
		TArray<FColor> Px;
		bool IsValid() const { return Width > 0 && Px.Num() == Width * Height; }
	};

	/** What one front's numbers on one shot are. */
	struct FFront
	{
		int64 Lit = 0;
		int64 Beyond = 0;
		int32 BeyondMaxLevel = 0;
		int64 BeyondInWhole = 0;
		int64 Near = 0;
		int64 NearMismatch = 0;
		int32 NearMaxDiff = 0;
		float FarthestLitCm = 0.f;
	};

	struct FCalShot
	{
		double Now = -1.0;
		double Prev = -1.0;
		float Share = -1.f;
		/** The case's spawn frame: its points' ages lie within it below the scan's clock. */
		float Spread = -1.f;
	};

	struct FCase
	{
		FString Label;
		int32 Scan = INDEX_NONE;
		float Speed = 0.f;
		float Max = 0.f;
		TArray<float> Targets;
		float WholeAt = 1.f;
		bool bSave = false;
		/** The point system's age at its first frame: the spawn frame, over which interpolated spawning spreads the burst. */
		float SpawnDt = -1.f;
		int32 NextShot = 0;
		TArray<FShot> Shots;
		FShot Whole;
	};

	struct FCheck
	{
		// Saved, put back by Cleanup.
		bool bSavedFound = false;
		float SavedAlphaFloor = 0.12f;
		float SavedJitter = 0.5f;
		float SavedThinning = 250.f;
		float SavedPointPx = 3.5f;
		float SavedTrailReach = 600.f;
		FLinearColor SavedPointColor = FLinearColor::White;
		TArray<FLidarChannel> SavedChannels;
		bool bSwitchedOffBefore = false;
		bool bFormScope = false;
		TArray<TPair<TWeakObjectPtr<AResidue>, FVector>> MovedResidues;
		TWeakObjectPtr<AResidue> Residue;

		// Poses.
		FVector CorridorPlayer = FVector::ZeroVector;
		FVector CorridorLook = FVector::ZeroVector;
		FVector CorridorFigure = FVector::ZeroVector;
		FVector CorridorResidue = FVector::ZeroVector;
		float CorridorLengthM = 0.f;
		bool bRoom = false;
		FVector RoomPlayer = FVector::ZeroVector;
		FVector RoomLook = FVector::ZeroVector;
		FVector RoomResidue = FVector::ZeroVector;
		FString RoomWhat;

		// The view's depth, per shot pixel: distance from the scan's origin (cm, a large value where nothing).
		int32 Width = 0;
		int32 Height = 0;
		int32 RadiusPx = 4;
		TArray<float> Dist;
		TArray<float> DMin;
		TArray<float> DMax;
		FIntRect FigRect;
		FIntRect ResRect;
		float FigDMin = 0.f, FigDMax = 0.f, ResDMin = 0.f, ResDMax = 0.f;
		bool bMaskInjected = true;

		// The scan's clock of the frame before, recorded every frame (after the draw), and which clock a shot shows.
		double PrevTickAge = -1.0;
		uint64 PrevTickFrame = 0;
		int32 PrevTickScan = INDEX_NONE;
		bool bClockPrev = false;
		FTSTicker::FDelegateHandle ClockTicker;
		TArray<FCalShot> Calibration;

		// The shot in flight.
		bool bRequested = false;
		bool bReady = false;
		uint64 RequestedAtFrame = 0;
		uint64 NextRequestFrame = 0;
		FShot Incoming;

		FCase Case;

		// Brief 53: the scan's farthest point and its samples beyond 18 m (from its own capture).
		float FarthestCm = 0.f;
		float CaptureFarthestCm = 0.f;
		bool bCapsLifted = false;
		int32 SamplesBeyond18 = 0;

		// Numbers kept between cases.
		TArray<TPair<double, float>> Front40;
		TArray<TPair<double, float>> Front20;
		// Brief 53: the game's front, one case per shot: the shots (with their whole scans), and their judging.
		struct FGameShot
		{
			FShot Shot;
			FShot Whole;
			float SpawnDt = -1.f;
			float Speed = 0.f;
			float Max = 0.f;
		};
		TArray<FGameShot> GameShots;
		TArray<FGameShot> DoubledShots;
		FGameShot DoneShot;
		FGameShot BlockShot;
		FShot DoneLater;
		bool bOffFromSettings = false;
		/** The session's ScanReveal.Seconds, put back after the cases that set it and by Cleanup. */
		float SavedSeconds = 0.45f;
		FShot PausedA;
		FShot PausedB;
		double PausedAge = -1.0;
		FShot FirstA;
		FShot FirstB;
		FShot WholeA;
		FShot WholeB;
		FShot TodayOn;
		FShot TodayOff;
		FLidarScanSlotStats StatsOn;
		FLidarScanSlotStats StatsOff;
		FLidarLinkStats LinksOn;
		FLidarLinkStats LinksOff;
		FLidarInjectionStats InjOn;
		FLidarInjectionStats InjOff;
		float FirstAgeOn = -1.f;
		float FirstAgeOff = -1.f;
		double ScanWorldOn = 0.0;
		double ScanWorldOff = 0.0;

		// The director's clocks with the wave on and off (criterion 5).
		struct FClocks
		{
			double Stop = 0.0;
			double Scan = -1.0;
			double Ready = -1.0;
			double Beat = -1.0;
			int32 RecordFrom = 0;
			int32 ScanSounds = 0;
			int32 ReadySounds = 0;
			bool bRevealAtScan = false;
		};
		FClocks ClocksOn;
		FClocks ClocksOff;
		FClocks* Clocks = nullptr;

		// The clear sighting with the wave on and off: every check that ran ran in its scan's frame, and the sighting came in
		// the frame of the scan that completed it.
		bool bChecksInFrame[2] = { true, true };
		bool bSighted[2] = { false, false };
		int32 SightScan[2] = { INDEX_NONE, INDEX_NONE };
		int32 SightChecks[2] = { 0, 0 };
	};
	static FCheck G;
	static FDelegateHandle GShotHandle;

	static int32 MaxChannel(const FColor& C) { return FMath::Max3<int32>(C.R, C.G, C.B); }

	static int32 MaxStep(const FColor& A, const FColor& B)
	{
		return FMath::Max3(FMath::Abs(int32(A.R) - int32(B.R)), FMath::Abs(int32(A.G) - int32(B.G)), FMath::Abs(int32(A.B) - int32(B.B)));
	}

	static void SavePng(const FString& Name, const FShot& Shot)
	{
		if (!Shot.IsValid())
		{
			return;
		}
		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(Shot.Width, Shot.Height, TArrayView64<const FColor>(Shot.Px.GetData(), Shot.Px.Num()), Png);
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Screenshots"), TEXT("Brief53"), Name + TEXT(".png")));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		FFileHelper::SaveArrayToFile(Png, *Path);
		Note(FString::Printf(TEXT("shot %s saved (%d x %d, the scan's clock %.3f s): %s"), *Name, Shot.Width, Shot.Height, Shot.Clock, *Path));
	}

	// --- Shots: each carries the scan's own clock (its points' age) of the frame it shows ---

	static void HandleShot(int32 Width, int32 Height, const TArray<FColor>& Pixels)
	{
		if (!G.bRequested)
		{
			return;
		}
		const ULidarScanComponent* L = Lidar();
		const UWorld* World = W();
		G.Incoming = FShot();
		G.Incoming.Width = Width;
		G.Incoming.Height = Height;
		G.Incoming.Px = Pixels;
		// Read in the frame's draw, after its world tick; and the age of the frame before, recorded by the clock's ticker.
		G.Incoming.Dt = World ? World->GetDeltaSeconds() : 0.f;
		G.Incoming.ClockNow = L ? L->GetScanPointAge(G.Case.Scan) : -1.0;
		G.Incoming.ClockPrev = G.PrevTickFrame + 1 == GFrameCounter && G.PrevTickScan == G.Case.Scan ? G.PrevTickAge : G.Incoming.ClockNow - G.Incoming.Dt;
		G.Incoming.Clock = G.bClockPrev ? G.Incoming.ClockPrev : G.Incoming.ClockNow;
		G.Incoming.Frame = GFrameCounter;
		G.bReady = true;
	}

	static void RequestShot()
	{
		if (!GShotHandle.IsValid())
		{
			GShotHandle = UGameViewportClient::OnScreenshotCaptured().AddStatic(&HandleShot);
		}
		G.bReady = false;
		G.bRequested = true;
		G.RequestedAtFrame = GFrameCounter;
		FScreenshotRequest::RequestScreenshot(FString(), false, false);
	}

	/** True once the shot asked for has arrived (into G.Incoming); asks again for a request lost to the engine's clearing. */
	static bool ShotArrived()
	{
		if (G.bRequested && G.bReady)
		{
			G.bRequested = false;
			// The engine clears the screenshot request a frame after delivering one: the next request waits three frames.
			G.NextRequestFrame = GFrameCounter + 3;
			return true;
		}
		if (G.bRequested && GFrameCounter > G.RequestedAtFrame + 6)
		{
			RequestShot();
		}
		return false;
	}

	// --- The view's depth: one capture from the camera, at the shot's size and the camera's field of view ---

	static FVector2D ViewSize()
	{
		FVector2D Size(0.0, 0.0);
		if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
		{
			const FIntPoint P = GEngine->GameViewport->Viewport->GetSizeXY();
			Size = FVector2D(P.X, P.Y);
		}
		return Size;
	}

	static bool ProjectToShot(const FVector& World, FVector2D& Out)
	{
		const APlayerController* C = PC();
		int32 VX = 0, VY = 0;
		if (!C)
		{
			return false;
		}
		C->GetViewportSize(VX, VY);
		FVector2D S;
		if (VX <= 0 || VY <= 0 || !C->ProjectWorldLocationToScreen(World, S, false))
		{
			return false;
		}
		Out = FVector2D(S.X * G.Width / VX, S.Y * G.Height / VY);
		return true;
	}

	static FIntRect RectOf(const TArray<FVector>& Points, int32 Grow)
	{
		FBox2D Box(ForceInit);
		for (const FVector& P : Points)
		{
			FVector2D S;
			if (ProjectToShot(P, S))
			{
				Box += S;
			}
		}
		if (!Box.bIsValid)
		{
			return FIntRect();
		}
		FIntRect R(FMath::FloorToInt32(Box.Min.X) - Grow, FMath::FloorToInt32(Box.Min.Y) - Grow, FMath::CeilToInt32(Box.Max.X) + Grow + 1, FMath::CeilToInt32(Box.Max.Y) + Grow + 1);
		R.Clip(FIntRect(0, 0, G.Width, G.Height));
		return R;
	}

	static constexpr float NoSurface = 1.0e8f;
	/** Brief 53: the distance beyond which the old rule (40 m a second, at the latest 0.45 s) showed everything together. */
	static constexpr float BlockCm = 1800.f;

	/** The scan's origin: the newest alive scan's capture origin, else the camera. */
	static FVector ScanOrigin()
	{
		FVector Origin = FVector::ZeroVector;
		int32 Newest = INDEX_NONE;
		if (const ULidarScanComponent* L = Lidar())
		{
			for (const FLidarScanContext& C : L->GetAliveScans())
			{
				if (C.ScanIndex > Newest)
				{
					Newest = C.ScanIndex;
					Origin = C.CaptureOrigin;
				}
			}
		}
		if (Newest == INDEX_NONE)
		{
			FRotator Rot;
			if (const APlayerController* C = PC())
			{
				C->GetPlayerViewPoint(Origin, Rot);
			}
		}
		return Origin;
	}

	/**
	 * Every shot pixel's distance from the scan's origin, read from the scan's own capture (the newest alive scan's depth): the
	 * camera stands at the capture's pose, so a pixel's ray falls in one capture texel, and a point drawn there comes from
	 * that texel or a neighbour (its sample is jittered within its texel, its sprite is a few pixels). Dist: the pixel's own
	 * texel; DMin and DMax: the nearest and farthest of the 5 x 5 texels round it that hold a sample (Brief 55: 3 x 3 before;
	 * at 40 m a second a frame's travel is 33 cm, and a point's sprite at a depth edge reaches past the next texel). Also the injected
	 * points' rectangles and their distances.
	 */
	static bool BuildDepth()
	{
		APlayerController* C = PC();
		const ULidarScanComponent* L = Lidar();
		const FVector2D Size = ViewSize();
		if (!C || !L || Size.X <= 0 || !C->PlayerCameraManager)
		{
			return false;
		}
		TArray<float> Depth;
		int32 CW = 0, CH = 0;
		FLidarScanContext Ctx;
		if (!L->ReadNewestScanDepth(Depth, CW, CH, Ctx) || CW <= 0 || CH <= 0 || Depth.Num() != CW * CH)
		{
			return false;
		}
		G.Width = static_cast<int32>(Size.X);
		G.Height = static_cast<int32>(Size.Y);
		FVector CamLoc;
		FRotator CamRot;
		C->GetPlayerViewPoint(CamLoc, CamRot);
		const float Fov = C->PlayerCameraManager->GetFOVAngle();
		const FVector Origin = Ctx.CaptureOrigin;

		// Each texel's distance from the origin (NoSurface where it holds no sample).
		TArray<float> TexelDist;
		TexelDist.SetNumUninitialized(CW * CH);
		for (int32 Y = 0; Y < CH; ++Y)
		{
			for (int32 X = 0; X < CW; ++X)
			{
				const float Z = Depth[Y * CW + X];
				const double U = 2.0 * (X + 0.5) / CW - 1.0;
				const double V = 1.0 - 2.0 * (Y + 0.5) / CH;
				const FVector Ray = Ctx.CaptureForward + Ctx.CaptureRight * (U * Ctx.TanHalfFOV.X) + Ctx.CaptureUp * (V * Ctx.TanHalfFOV.Y);
				TexelDist[Y * CW + X] = Z > 1.f && Z < Ctx.MaxRange ? static_cast<float>(Ray.Size() * FMath::Max(Z - L->SurfaceBias, 1.f)) : NoSurface;
			}
		}

		const FRotationMatrix M(CamRot);
		const FVector Fwd = M.GetUnitAxis(EAxis::X), Right = M.GetUnitAxis(EAxis::Y), Up = M.GetUnitAxis(EAxis::Z);
		const double TanX = FMath::Tan(FMath::DegreesToRadians(Fov * 0.5));
		const double TanY = TanX * G.Height / G.Width;
		G.Dist.SetNumUninitialized(G.Width * G.Height);
		G.DMin.SetNumUninitialized(G.Width * G.Height);
		G.DMax.SetNumUninitialized(G.Width * G.Height);
		for (int32 Y = 0; Y < G.Height; ++Y)
		{
			for (int32 X = 0; X < G.Width; ++X)
			{
				const double U = 2.0 * (X + 0.5) / G.Width - 1.0;
				const double V = 1.0 - 2.0 * (Y + 0.5) / G.Height;
				const FVector Ray = Fwd + Right * (U * TanX) + Up * (V * TanY);
				const double F = FVector::DotProduct(Ray, Ctx.CaptureForward);
				const int32 I = Y * G.Width + X;
				G.Dist[I] = NoSurface;
				G.DMin[I] = NoSurface;
				G.DMax[I] = NoSurface;
				if (F <= 0.0)
				{
					continue;
				}
				const double CU = FVector::DotProduct(Ray, Ctx.CaptureRight) / (F * Ctx.TanHalfFOV.X);
				const double CV = FVector::DotProduct(Ray, Ctx.CaptureUp) / (F * Ctx.TanHalfFOV.Y);
				const int32 TX = FMath::FloorToInt32((CU + 1.0) * 0.5 * CW);
				const int32 TY = FMath::FloorToInt32((1.0 - CV) * 0.5 * CH);
				if (TX < -1 || TX > CW || TY < -1 || TY > CH)
				{
					continue;
				}
				if (TX >= 0 && TX < CW && TY >= 0 && TY < CH)
				{
					G.Dist[I] = TexelDist[TY * CW + TX];
				}
				float Mn = NoSurface, Mx = 0.f;
				for (int32 DY = -2; DY <= 2; ++DY)
				{
					for (int32 DX = -2; DX <= 2; ++DX)
					{
						const int32 QX = TX + DX, QY = TY + DY;
						if (QX < 0 || QX >= CW || QY < 0 || QY >= CH)
						{
							continue;
						}
						const float D = TexelDist[QY * CW + QX];
						if (D < NoSurface)
						{
							Mn = FMath::Min(Mn, D);
							Mx = FMath::Max(Mx, D);
						}
					}
				}
				G.DMin[I] = Mn;
				G.DMax[I] = Mn < NoSurface ? Mx : NoSurface;
			}
		}
		const float PointPx = L->PointPixelSize;
		G.RadiusPx = FMath::CeilToInt32(FMath::Max(PointPx, 1.5f) * 0.5f) + 2;

		// The injected points' rectangles and their distances from the scan's origin.
		G.FigRect = FIntRect();
		G.ResRect = FIntRect();
		if (const AEntity* E = FindEntity())
		{
			TArray<FVector> Points;
			E->BuildFigurePoints(Points);
			G.FigRect = RectOf(Points, G.RadiusPx + 2);
			G.FigDMin = NoSurface;
			G.FigDMax = 0.f;
			for (const FVector& Q : Points)
			{
				const float D = static_cast<float>(FVector::Dist(Q, Origin));
				G.FigDMin = FMath::Min(G.FigDMin, D);
				G.FigDMax = FMath::Max(G.FigDMax, D);
			}
		}
		if (const AResidue* R = G.Residue.Get())
		{
			const float Radius = R->ClusterRadius;
			TArray<FVector> Corners;
			for (int32 I = 0; I < 8; ++I)
			{
				Corners.Add(R->GetActorLocation() + FVector(I & 1 ? Radius : -Radius, I & 2 ? Radius : -Radius, I & 4 ? Radius : -Radius));
			}
			G.ResRect = RectOf(Corners, G.RadiusPx + 2);
			const float D = static_cast<float>(FVector::Dist(R->GetActorLocation(), Origin));
			G.ResDMin = D - Radius;
			G.ResDMax = D + Radius;
		}
		int32 Samples = 0;
		float Farthest = 0.f;
		G.SamplesBeyond18 = 0;
		for (const float D : TexelDist)
		{
			Samples += D < NoSurface ? 1 : 0;
			Farthest = D < NoSurface ? FMath::Max(Farthest, D) : Farthest;
			// Brief 53: the old rule's block: every point beyond 18 m (40 m a second x 0.45 s) appeared together.
			G.SamplesBeyond18 += D < NoSurface && D > BlockCm ? 1 : 0;
		}
		G.CaptureFarthestCm = Farthest;
		Note(FString::Printf(TEXT("the scan's own capture: %d x %d texels, %d with a sample, the farthest %.1f m from its origin; the shots %d x %d, FOV %.1f; figure rect %s at %.2f to %.2f m, residue rect %s at %.2f to %.2f m"),
			CW, CH, Samples, Farthest / 100.f, G.Width, G.Height, Fov, *G.FigRect.ToString(), G.FigDMin / 100.f, G.FigDMax / 100.f, *G.ResRect.ToString(), G.ResDMin / 100.f, G.ResDMax / 100.f));
		return true;
	}

	static bool InMask(int32 X, int32 Y)
	{
		const FIntPoint P(X, Y);
		return G.bMaskInjected && ((G.FigRect.Area() > 0 && G.FigRect.Contains(P)) || (G.ResRect.Area() > 0 && G.ResRect.Contains(P)));
	}

	static float RevealAt(float Distance, float Speed, float Max)
	{
		return Distance >= NoSurface ? Max : ULidarScanComponent::GetRevealSeconds(Distance, Speed, Max);
	}

	/**
	 * The front on Shot against Whole (the same scan once it is whole): Beyond = pixels lit (above 3 levels) whose nearest
	 * surface within the neighbourhood is revealed later than the shot's clock by more than its frame; Near = pixels whose
	 * farthest surface within the neighbourhood is revealed earlier than the clock by more than its frame, and of those, how
	 * many differ from Whole by more than 3 levels. Injected points' rectangles left out (G.bMaskInjected).
	 */
	static FFront MeasureFront(const FShot& Shot, const FShot& Whole, float Speed, float Max)
	{
		FFront F;
		if (!Shot.IsValid() || !Whole.IsValid() || Shot.Width != G.Width || Shot.Height != G.Height || Whole.Px.Num() != Shot.Px.Num())
		{
			return F;
		}
		const double Clock = Shot.Clock;
		// A point's own age is the scan's clock less up to its spawn frame: Niagara's interpolated spawning spreads the burst
		// over it. Brief 53: one frame (the longer of the shot's own and the spawn frame) on each side of the front; before,
		// the shot's frame beyond it and the spawn frame and the shot's frame nearer than it.
		const double Spread = G.Case.SpawnDt >= 0.f ? G.Case.SpawnDt : FMath::Max(Shot.Dt, 0.001f);
		const double Frame = FMath::Max3(static_cast<double>(Shot.Dt), Spread, 0.001);
		for (int32 Y = 0; Y < G.Height; ++Y)
		{
			for (int32 X = 0; X < G.Width; ++X)
			{
				if (InMask(X, Y))
				{
					continue;
				}
				const int32 I = Y * G.Width + X;
				const int32 Level = MaxChannel(Shot.Px[I]);
				const bool bLit = Level > 3;
				F.Lit += bLit ? 1 : 0;
				const float TNear = RevealAt(G.DMin[I], Speed, Max);
				const float TFar = RevealAt(G.DMax[I], Speed, Max);
				if (TNear > Clock + Frame)
				{
					F.BeyondInWhole += MaxChannel(Whole.Px[I]) > 3 ? 1 : 0;
					if (bLit)
					{
						++F.Beyond;
						F.BeyondMaxLevel = FMath::Max(F.BeyondMaxLevel, Level);
					}
				}
				if (TFar < Clock - Frame)
				{
					++F.Near;
					const int32 Diff = MaxStep(Shot.Px[I], Whole.Px[I]);
					F.NearMismatch += Diff > 3 ? 1 : 0;
					F.NearMaxDiff = FMath::Max(F.NearMaxDiff, Diff);
				}
				if (bLit && G.DMin[I] < NoSurface)
				{
					F.FarthestLitCm = FMath::Max(F.FarthestLitCm, G.DMin[I]);
				}
			}
		}
		return F;
	}

	static int32 MaxDiff(const FShot& A, const FShot& B, int64& OutOver3, const FIntRect* Only = nullptr)
	{
		OutOver3 = 0;
		int32 Max = 0;
		if (!A.IsValid() || !B.IsValid() || A.Px.Num() != B.Px.Num())
		{
			OutOver3 = -1;
			return 255;
		}
		for (int32 Y = 0; Y < A.Height; ++Y)
		{
			for (int32 X = 0; X < A.Width; ++X)
			{
				if (Only && !Only->Contains(FIntPoint(X, Y)))
				{
					continue;
				}
				const int32 D = MaxStep(A.Px[Y * A.Width + X], B.Px[Y * A.Width + X]);
				Max = FMath::Max(Max, D);
				OutOver3 += D > 3 ? 1 : 0;
			}
		}
		return Max;
	}

	static int64 LitIn(const FShot& S, const FIntRect& R)
	{
		int64 N = 0;
		for (int32 Y = R.Min.Y; Y < R.Max.Y; ++Y)
		{
			for (int32 X = R.Min.X; X < R.Max.X; ++X)
			{
				N += MaxChannel(S.Px[Y * S.Width + X]) > 3 ? 1 : 0;
			}
		}
		return N;
	}

	static int64 LitOutside(const FShot& S)
	{
		int64 N = 0;
		for (int32 Y = 0; Y < S.Height; ++Y)
		{
			for (int32 X = 0; X < S.Width; ++X)
			{
				const FIntPoint P(X, Y);
				if (!G.FigRect.Contains(P) && !G.ResRect.Contains(P))
				{
					N += MaxChannel(S.Px[Y * S.Width + X]) > 3 ? 1 : 0;
				}
			}
		}
		return N;
	}

	static FLidarScanSlotStats SlotOf(int32 ScanIndex)
	{
		if (const ULidarScanComponent* L = Lidar())
		{
			for (const FLidarScanSlotStats& S : L->GetScanSlotStats())
			{
				if (S.ScanIndex == ScanIndex)
				{
					return S;
				}
			}
		}
		return FLidarScanSlotStats();
	}

	// =====================================================================================================
	// Poses
	// =====================================================================================================

	/** A point of a closed corridor from which the route runs straight for Length, in sight, on the navmesh. */
	static bool FindCorridor(float Length)
	{
		const AAreaInfo* Info = AAreaInfo::Find(W());
		if (!Info)
		{
			return false;
		}
		const float EyeAbove = EyeAboveFloor();
		for (const bool bExit : { false, true })
		{
			for (const FAreaSegmentRecord& Seg : Info->Segments)
			{
				if (Seg.Type != EAreaSegmentType::Corridor || Seg.bExitCorridor != bExit || Seg.RouteEnd - Seg.RouteStart < Length + 200.f)
				{
					continue;
				}
				for (float D = Seg.RouteStart + 100.f; D + Length <= Seg.RouteEnd - 50.f; D += 100.f)
				{
					const FVector Dir = Info->GetRouteDirectionAtDistance(D + 50.f);
					bool bStraight = true;
					for (float A = D; A <= D + Length; A += 250.f)
					{
						bStraight &= FVector::DotProduct(Info->GetRouteDirectionAtDistance(A + 1.f), Dir) > 0.9995f;
					}
					if (!bStraight)
					{
						continue;
					}
					int32 Unused = 0;
					FVector Player, Far, Figure, Residue;
					if (!OnNav(Info->GetRoutePointAtDistance(D, Unused) + FVector(0.f, 0.f, 50.f), Player) || !OnNav(Info->GetRoutePointAtDistance(D + 800.f, Unused) + FVector(0.f, 0.f, 50.f), Figure))
					{
						continue;
					}
					Far = Info->GetRoutePointAtDistance(D + Length, Unused);
					const FVector Eye = Player + FVector(0.f, 0.f, EyeAbove);
					if (!InSight(Eye, Far + FVector(0.f, 0.f, EyeAbove)) || !InSight(Eye, Figure + FVector(0.f, 0.f, 100.f)))
					{
						continue;
					}
					const FVector Side = FVector::CrossProduct(FVector::UpVector, Dir).GetSafeNormal();
					// Low and to the side, so that on screen it lies clear of the figure.
					Residue = Info->GetRoutePointAtDistance(D + 260.f, Unused) + Side * 90.f + FVector(0.f, 0.f, 40.f);
					if (!InSight(Eye, Residue))
					{
						continue;
					}
					G.CorridorPlayer = Player;
					// Looking down the corridor at eye height, a little down so the floor and the far end are both in view.
					G.CorridorLook = Info->GetRoutePointAtDistance(D + Length, Unused) + FVector(0.f, 0.f, EyeAbove - 80.f);
					G.CorridorFigure = Figure;
					G.CorridorResidue = Residue;
					G.CorridorLengthM = (Seg.RouteEnd - D) / 100.f;
					Note(FString::Printf(TEXT("the corridor: %s segment, route %.1f to %.1f m, the player at %.1f m, straight and in sight for %.0f m (%.1f m to the segment's end)%s"),
						LexToString(Seg.Type), Seg.RouteStart / 100.f, Seg.RouteEnd / 100.f, D / 100.f, Length / 100.f, G.CorridorLengthM, bExit ? TEXT(", the exit corridor") : TEXT("")));
					return true;
				}
			}
		}
		return false;
	}

	/** A terminal seen from 3 to 6 m away on the navmesh, preferring one inside a room. */
	static bool FindRoom()
	{
		const AAreaInfo* Info = AAreaInfo::Find(W());
		const float EyeAbove = EyeAboveFloor();
		int32 Terminals = 0;
		for (TActorIterator<APowerTerminal> It(W()); It; ++It)
		{
			++Terminals;
		}
		for (const bool bWantRoom : { true, false })
		{
			for (TActorIterator<APowerTerminal> It(W()); It; ++It)
			{
				const FVector T = It->GetActorLocation();
				FString Segment = TEXT("none");
				bool bInRoom = false;
				for (int32 I = 0; Info && I < Info->Segments.Num(); ++I)
				{
					if (Info->Segments[I].Bounds.ExpandBy(FVector(50.f, 50.f, 400.f)).IsInsideXY(T) && FMath::Abs(T.Z - Info->Segments[I].Bounds.Min.Z) < 400.f)
					{
						Segment = LexToString(Info->Segments[I].Type);
						bInRoom |= Info->Segments[I].Type == EAreaSegmentType::Room;
					}
				}
				if (bInRoom != bWantRoom)
				{
					continue;
				}
				for (const float Distance : { 600.f, 500.f, 400.f, 300.f, 250.f })
				{
					for (int32 A = 0; A < 8; ++A)
					{
						const FVector Dir = It->GetActorForwardVector().GetSafeNormal2D().RotateAngleAxis(45.f * A, FVector::UpVector);
						FVector Player;
						const FVector Want = T + Dir * Distance;
						if (!OnNav(Want + FVector(0.f, 0.f, 50.f), Player, FVector(60.f, 60.f, 300.f)) || FVector::Dist2D(Player, Want) > 80.f)
						{
							continue;
						}
						const FVector Eye = Player + FVector(0.f, 0.f, EyeAbove);
						if (!InSight(Eye, T + FVector(0.f, 0.f, 100.f), *It))
						{
							continue;
						}
						const FVector Toward = (T - Player).GetSafeNormal2D();
						const FVector Side = FVector::CrossProduct(FVector::UpVector, Toward);
						bool bPlaced = false;
						FVector Residue = Player;
						for (const float Along : { 0.5f, 0.4f, 0.6f })
						{
							for (const float Across : { 80.f, -80.f, 40.f, -40.f })
							{
								Residue = Player + Toward * (Distance * Along) + Side * Across + FVector(0.f, 0.f, 60.f);
								if (!bPlaced && InSight(Eye, Residue))
								{
									bPlaced = true;
								}
								if (bPlaced)
								{
									break;
								}
							}
							if (bPlaced)
							{
								break;
							}
						}
						if (!bPlaced)
						{
							continue;
						}
						G.bRoom = true;
						G.RoomPlayer = Player;
						G.RoomLook = T + FVector(0.f, 0.f, 90.f);
						G.RoomResidue = Residue;
						G.RoomWhat = FString::Printf(TEXT("%s in a %s segment, seen from %.0f m (%d terminals in the area)"), *It->GetName(), *Segment, Distance / 100.f, Terminals);
						return true;
					}
				}
			}
		}
		Note(FString::Printf(TEXT("no terminal seen from 3 to 6 m on the navmesh (%d terminals in the area)"), Terminals));
		return false;
	}

	static void PutResiduesBack()
	{
		for (const TPair<TWeakObjectPtr<AResidue>, FVector>& Moved : G.MovedResidues)
		{
			if (AResidue* R = Moved.Key.Get())
			{
				R->SetActorLocation(Moved.Value);
			}
		}
		G.MovedResidues.Reset();
	}

	/** One residue at Where (in sight), the others out of every scan's way. */
	static void PlaceResidue(const FVector& Where)
	{
		PutResiduesBack();
		G.Residue.Reset();
		for (TActorIterator<AResidue> It(W()); It; ++It)
		{
			G.MovedResidues.Emplace(*It, It->GetActorLocation());
			if (!G.Residue.IsValid() && It->GetState() == EResidueState::Available)
			{
				G.Residue = *It;
				It->SetActorLocation(Where);
			}
			else
			{
				It->SetActorLocation(It->GetActorLocation() - FVector(0.f, 0.f, 100000.f));
			}
		}
	}

	// =====================================================================================================
	// The lidar's values for a case (the director's values come back with ApplyScanColor)
	// =====================================================================================================

	static void LinesOn(bool bOn)
	{
		if (bOn)
		{
			Director()->ApplyScanLinks();
		}
		else if (ULidarScanComponent* L = Lidar())
		{
			L->LinkNeighbours = 0;
		}
	}

	static void Deterministic(bool bOn)
	{
		ULidarScanComponent* L = Lidar();
		L->SampleJitter = bOn ? 0.f : G.SavedJitter;
		L->NearThinningDistance = bOn ? 0.f : G.SavedThinning;
	}

	/** The scan's colours as the director set them, and its pushed values from their owner (the occlusion, the lines, the memory, the wave). */
	static void RestoreLidarFromOwners()
	{
		if (ULidarScanComponent* L = Lidar())
		{
			L->PointColor = G.SavedPointColor;
			for (int32 C = 0; C < G.SavedChannels.Num(); ++C)
			{
				L->SetChannel(C + 1, G.SavedChannels[C].Color, G.SavedChannels[C].IntensityMultiplier);
			}
			L->ApplyLiveSettings();
		}
		if (UScanDirectorComponent* D = Director())
		{
			D->ApplyScanOcclusion();
			D->ApplyScanLinks();
			D->ApplyScanMemory();
			D->ApplyScanReveal();
		}
	}

	/** Brief 53: the wave the director pushes: the scanner's limit over the settings' time (cm a second), and that time. */
	static float GameSpeed() { const UScanDirectorComponent* D = Director(); return D ? D->GetRevealSpeed() : 0.f; }
	static float GameMax() { return UTheLastShiftSettings::GetScanReveal().Seconds; }
	static float GameRange() { const UScanDirectorComponent* D = Director(); return D ? D->GetRevealRange() : 0.f; }

	/**
	 * One scan with the reveal at Speed (cm/s) and Max: Setup sets the lidar, the scans are cleared, the scan is taken; a shot
	 * at each of Targets of its clock, then the whole scan at WholeAt.
	 */
	static void AddCase(TArray<FStep>& S, const FString& Label, float Speed, float Max, TArray<float> Targets, float WholeAt, bool bSave, TFunction<void()> Setup,
		TFunction<TArray<float>()> TargetsFn = nullptr)
	{
		S.Add(Do(Label + TEXT(": scan"), [Label, Speed, Max, Targets, WholeAt, bSave, Setup, TargetsFn]()
		{
			ULidarScanComponent* L = Lidar();
			G.Case = FCase();
			G.Case.Label = Label;
			G.Case.Speed = Speed;
			G.Case.Max = Max;
			G.Case.Targets = TargetsFn ? TargetsFn() : Targets;
			G.Case.WholeAt = WholeAt;
			G.Case.bSave = bSave;
			if (Setup)
			{
				Setup();
			}
			if (Speed < 0.f)
			{
				// Brief 53: the wave as the director pushed it (the settings' time over the scanner's limit).
				Director()->ApplyScanReveal();
				G.Case.Speed = L->RevealSpeed;
				G.Case.Max = L->RevealMaxSeconds;
			}
			else
			{
				L->SetReveal(Speed, Max);
			}
			// Brief 55: a WholeAt below 0 is that many seconds past the farthest point's time at the case's speed (a wave of
			// 6.25 s draws the corridor's farthest point at 2.08 s: a fixed 0.6 s no longer shows the whole scan).
			if (WholeAt < 0.f)
			{
				G.Case.WholeAt = (G.Case.Speed > 0.f ? G.FarthestCm / G.Case.Speed : 0.f) - WholeAt;
			}
			L->ClearScans(0.f);
			L->Scan();
			G.Case.Scan = L->GetScanCount() - 1;
			G.bRequested = false;
			G.NextRequestFrame = GFrameCounter;
			// Brief 53: a first shot due within the scan's first frame is asked now: it shows the frame the points appear in.
			if (G.Case.Targets.Num() > 0 && G.Case.Targets[0] <= 1.25f * W()->GetDeltaSeconds())
			{
				RequestShot();
			}
			return 0.f;
		}));
		S.Add(WaitFor(Label + TEXT(": its shots"), []()
		{
			const ULidarScanComponent* L = Lidar();
			if (ShotArrived())
			{
				if (G.Case.NextShot < G.Case.Targets.Num())
				{
					G.Case.Shots.Add(G.Incoming);
				}
				else
				{
					G.Case.Whole = G.Incoming;
				}
				++G.Case.NextShot;
			}
			if (!G.bRequested && G.Case.NextShot <= G.Case.Targets.Num() && GFrameCounter >= G.NextRequestFrame)
			{
				const float Age = L ? L->GetScanPointAge(G.Case.Scan) : -1.f;
				const float Target = G.Case.NextShot < G.Case.Targets.Num() ? G.Case.Targets[G.Case.NextShot] : G.Case.WholeAt;
				const float Dt = W()->GetDeltaSeconds();
				// The age read now is the last frame's; the frame drawn next is about one frame older.
				if (Age >= 0.f && Age + Dt >= Target - 0.25f * Dt)
				{
					RequestShot();
				}
			}
			return G.Case.NextShot > G.Case.Targets.Num();
		}, 30.f, [Label]()
		{
			FString Clocks;
			for (const FShot& Shot : G.Case.Shots)
			{
				Clocks += FString::Printf(TEXT("%s%.3f"), Clocks.IsEmpty() ? TEXT("") : TEXT(", "), Shot.Clock);
			}
			Note(FString::Printf(TEXT("%s: scan %d, reveal %.0f cm/s, at the latest %.2f s: shots at the scan's clock %s s; whole at %.3f s"), *Label, G.Case.Scan, G.Case.Speed, G.Case.Max, *Clocks, G.Case.Whole.Clock));
			return 0.f;
		}));
	}

	/** Of the whole scan's lit pixels (outside the injected points' rectangles), the share lit on Shot, by distance in 1 m bins (diagnostics). */
	static FString Profile(const FShot& Shot, const FShot& Whole)
	{
		if (!Shot.IsValid() || !Whole.IsValid() || Shot.Px.Num() != G.Dist.Num())
		{
			return TEXT("-");
		}
		int32 Lit[40] = {}, All[40] = {};
		for (int32 I = 0; I < G.Dist.Num(); ++I)
		{
			if (G.Dist[I] >= NoSurface || InMask(I % G.Width, I / G.Width) || MaxChannel(Whole.Px[I]) <= 3)
			{
				continue;
			}
			const int32 Bin = FMath::Min(39, FMath::FloorToInt32(G.Dist[I] / 100.f));
			++All[Bin];
			Lit[Bin] += MaxChannel(Shot.Px[I]) > 3 ? 1 : 0;
		}
		FString Out;
		for (int32 B = 0; B < 40; ++B)
		{
			if (All[B] > 50)
			{
				Out += FString::Printf(TEXT(" %d:%.2f"), B, float(Lit[B]) / All[B]);
			}
		}
		return Out;
	}

	/**
	 * Where the front is on Shot, measured: going outward in 25 cm steps of distance (each pixel's own capture texel), the
	 * start of the first step where fewer than half of the whole scan's lit pixels are lit; -1 when the first step is
	 * already under half (nothing reached yet) or no step is.
	 */
	static float MeasuredFront(const FShot& Shot, const FShot& Whole)
	{
		if (!Shot.IsValid() || !Whole.IsValid() || Shot.Px.Num() != G.Dist.Num())
		{
			return -1.f;
		}
		// Brief 53: the whole scan's lit pixels in order of distance, walked outward in groups of 50 (before: fixed 25 cm steps
		// with at least 50 pixels each, which skip the sparse far end of a long view); the start of the first group with fewer
		// than half of them lit.
		TArray<TPair<float, bool>> Pixels;
		for (int32 I = 0; I < G.Dist.Num(); ++I)
		{
			if (G.DMax[I] >= NoSurface || InMask(I % G.Width, I / G.Width) || MaxChannel(Whole.Px[I]) <= 3)
			{
				continue;
			}
			// Brief 55: by the farthest of its 5 x 5 texels (before: its own texel). At a depth edge the sprite drawn on a pixel can
			// be a farther point's: at 555 m a second it was drawn in the same frame, at 40 m a second up to seconds later. A
			// pixel is past the front only when every point that may draw it is.
			Pixels.Emplace(G.DMax[I], MaxChannel(Shot.Px[I]) > 3);
		}
		Pixels.Sort([](const TPair<float, bool>& A, const TPair<float, bool>& B) { return A.Key < B.Key; });
		constexpr int32 Group = 50;
		bool bAnyReached = false;
		for (int32 Start = 0; Start + Group <= Pixels.Num(); Start += Group)
		{
			int32 Lit = 0;
			for (int32 K = Start; K < Start + Group; ++K)
			{
				Lit += Pixels[K].Value ? 1 : 0;
			}
			if (Lit * 2 < Group)
			{
				return bAnyReached ? Pixels[Start].Key : -1.f;
			}
			bAnyReached = true;
		}
		return -1.f;
	}

	/** The front criteria on the case's shots: from the player outward, nothing beyond, everything nearer as in the whole scan. */
	static void JudgeFront(const FString& Label, bool bChecks, TArray<TPair<double, float>>* OutFronts)
	{
		int32 Measured = 0, NearShots = 0;
		bool bAllBeyond = true, bAllNear = true, bBites = false;
		for (int32 I = 0; I < G.Case.Shots.Num(); ++I)
		{
			const FShot& Shot = G.Case.Shots[I];
			if (Shot.Clock >= G.Case.Max)
			{
				continue;
			}
			const FFront F = MeasureFront(Shot, G.Case.Whole, G.Case.Speed, G.Case.Max);
			++Measured;
			bAllBeyond &= F.Beyond == 0;
			bAllNear &= F.NearMismatch == 0;
			NearShots += F.Near > 0 ? 1 : 0;
			bBites |= F.BeyondInWhole > 0;
			if (OutFronts)
			{
				OutFronts->Emplace(Shot.Clock, MeasuredFront(Shot, G.Case.Whole));
			}
			Note(FString::Printf(TEXT("%s NUMBERS shot %d: the scan's clock %.3f s (frame %.4f s, spawn frame %.4f s), the front at %.2f m (one frame's travel %.2f m), measured at %.2f m; lit pixels %lld, the farthest lit %.2f m; beyond the front: %lld pixels lit in the whole scan, %lld lit here (brightest %d); nearer than the front: %lld pixels, %lld differ from the whole scan by more than 3 levels (largest %d)"),
				*Label, I, Shot.Clock, Shot.Dt, G.Case.SpawnDt, G.Case.Speed * Shot.Clock / 100.f, G.Case.Speed * Shot.Dt / 100.f, MeasuredFront(Shot, G.Case.Whole) / 100.f, F.Lit, F.FarthestLitCm / 100.f, F.BeyondInWhole, F.Beyond, F.BeyondMaxLevel,
				F.Near, F.NearMismatch, F.NearMaxDiff));
			Note(FString::Printf(TEXT("%s PROFILE shot %d at %.3f s (metre: share of the whole scan's lit pixels lit):%s"), *Label, I, Shot.Clock, *Profile(Shot, G.Case.Whole)));
		}
		if (bChecks)
		{
			Check(Measured >= 2 && bBites, FString::Printf(TEXT("%s: %d shots while the front travels, each with points beyond it in the whole scan"), *Label, Measured));
			Check(bAllBeyond, FString::Printf(TEXT("%s: a front from the player outward: on every shot no pixel of a point farther than the front (by more than one frame's travel) is lit"), *Label));
			Check(bAllNear && NearShots >= 2, FString::Printf(TEXT("%s: every point nearer than the front (by more than one frame's travel, past its spawn frame's spread) is lit as it is in the whole scan (within 3 levels; %d shots with points nearer than the front)"), *Label, NearShots));
		}
	}

	// =====================================================================================================
	// The check
	// =====================================================================================================

	static void Cleanup()
	{
		if (AStdPlayerController* C = StdPC(); C && C->IsPausedByMenu())
		{
			C->ResumeGame();
		}
		PutResiduesBack();
		GetMutableDefault<UTheLastShiftSettings>()->ScanReveal.Seconds = G.SavedSeconds;
		if (G.bCapsLifted)
		{
			FrameCapsTest::Restore(W(), TEXT("tls.ScanRevealCheck"));
			G.bCapsLifted = false;
		}
		if (ULidarScanComponent* L = Lidar())
		{
			L->AlphaFloor = G.SavedAlphaFloor;
			L->SampleJitter = G.SavedJitter;
			L->NearThinningDistance = G.SavedThinning;
			L->PointPixelSize = G.SavedPointPx;
			L->ApplyLiveSettings();
		}
		if (AEntity* E = FindEntity())
		{
			E->TrailReach = G.SavedTrailReach;
		}
		ResumeNow();
		if (URunSubsystem* R = Run())
		{
			R->SetEntityFound(G.bSavedFound, TEXT("tls.ScanRevealCheck: end"));
		}
		if (G.bFormScope)
		{
			EntityFormTest::Restore(TEXT("tls.ScanRevealCheck"));
			G.bFormScope = false;
		}
		// The wave as the session had it: off again for a test run that switched it off before this check, else the session's values.
		UWorld* World = W();
		if (G.bSwitchedOffBefore && World)
		{
			UScanDirectorComponent::SetRevealOffForTests(World->GetGameInstance(), true);
		}
		// The colour, the channels, the occlusion, the lines, the memory and the wave from their owner.
		RestoreLidarFromOwners();
		if (GShotHandle.IsValid())
		{
			UGameViewportClient::OnScreenshotCaptured().Remove(GShotHandle);
			GShotHandle.Reset();
		}
		if (G.ClockTicker.IsValid())
		{
			FTSTicker::RemoveTicker(G.ClockTicker);
			G.ClockTicker.Reset();
		}
		Note(FString::Printf(TEXT("the session's values back: %s; %s%s"), *IniLine(UTheLastShiftSettings::GetScanReveal()), *LidarText(Lidar()),
			G.bSwitchedOffBefore ? TEXT(" (a test run before this check had switched the wave off: it stays off for that run)") : TEXT("")));
	}

	/** The director's clocks of one Stop: the automatic scan, the cooldown's end (ready, its signal), the first beat, the scan's sound. */
	static void AddDirectorStop(TArray<FStep>& S, const FString& Label, FCheck::FClocks* Clocks, bool bWaveOn)
	{
		S.Add(Do(Label + TEXT(": Stop"), [Clocks, bWaveOn]()
		{
			ResumeNow();
			UWorld* World = W();
			UScanDirectorComponent::SetRevealOffForTests(World->GetGameInstance(), !bWaveOn);
			*Clocks = FCheck::FClocks();
			G.Clocks = Clocks;
			const UGameAudioSubsystem* A = UGameAudioSubsystem::Get(World);
			Clocks->RecordFrom = A ? A->GetRecordEnd() : 0;
			StandOn(G.CorridorPlayer, G.CorridorLook);
			Clocks->Stop = WorldSeconds();
			StopNow();
			return 0.f;
		}));
		S.Add(WaitFor(Label + TEXT(": the automatic scan, the cooldown's end and the first beat"), []()
		{
			FCheck::FClocks* C = G.Clocks;
			const UScanDirectorComponent* D = Director();
			const double Now = WorldSeconds() - C->Stop;
			if (C->Scan < 0.0 && D->GetScansThisStop() >= 1)
			{
				C->Scan = Now;
				C->bRevealAtScan = Lidar()->IsRevealOn();
			}
			if (C->Scan >= 0.0 && C->Ready < 0.0 && D->IsScanReady())
			{
				C->Ready = Now;
			}
			if (C->Beat < 0.0 && D->GetBeatCount() >= 1)
			{
				C->Beat = Now;
			}
			return C->Scan >= 0.0 && C->Ready >= 0.0 && C->Beat >= 0.0;
		}, 12.f, [Label]()
		{
			FCheck::FClocks* C = G.Clocks;
			const UGameAudioSubsystem* A = UGameAudioSubsystem::Get(W());
			C->ScanSounds = A ? A->CountRequests(EGameSound::Scan, C->RecordFrom) : -1;
			C->ReadySounds = A ? A->CountRequests(EGameSound::ScanReady, C->RecordFrom) : -1;
			Note(FString::Printf(TEXT("%s NUMBERS from the Stop: the automatic scan at %.3f s (the lidar's reveal %s), ready at %.3f s, the first beat at %.3f s; scan sounds %d, ready signals %d"),
				*Label, C->Scan, C->bRevealAtScan ? TEXT("on") : TEXT("off"), C->Ready, C->Beat, C->ScanSounds, C->ReadySounds));
			ResumeNow();
			return 0.3f;
		}));
	}

	/** One Stop with the figure in clear sight: two scans in a row; the sighting is read in the frame of each scan. */
	static void AddSighting(TArray<FStep>& S, const FString& Label, bool bWaveOn)
	{
		S.Add(Do(Label + TEXT(": Stop"), [bWaveOn]()
		{
			ResumeNow();
			Run()->SetEntityFound(false, TEXT("tls.ScanRevealCheck: sighting"));
			UScanDirectorComponent::SetRevealOffForTests(W()->GetGameInstance(), !bWaveOn);
			StandOn(G.CorridorPlayer, G.CorridorLook);
			StopNow();
			return 0.f;
		}));
		S.Add(WaitFor(Label + TEXT(": Stopped, the automatic scan fired"), []()
		{
			const UScanDirectorComponent* D = Director();
			return IsStopped() && D && D->GetScansThisStop() >= 1;
		}, 6.f, []()
		{
			AEntity* E = FindEntity();
			if (!E->IsManifested())
			{
				E->SpawnNow(800.f);
			}
			E->PlaceFigure(G.CorridorFigure, true);
			StandOn(G.CorridorPlayer, E->GetFigureLocation() + FVector(0.f, 0.f, 100.f));
			return 0.4f;
		}));
		for (int32 K = 0; K < 3; ++K)
		{
			S.Add(Do(Label + FString::Printf(TEXT(": scan %d"), K + 1), [K, bWaveOn]()
			{
				ULidarScanComponent* L = Lidar();
				AEntity* E = FindEntity();
				const int32 W = bWaveOn ? 0 : 1;
				const bool bBefore = E->WasSightedThisStop();
				if (bBefore)
				{
					return 0.f;
				}
				// The lidar as the director left it at the Stop: the wave on (the settings') or off (the tests' switch). Everything
				// below is read in the frame of the scan, right after it.
				L->Scan();
				const int32 Index = L->GetScanCount() - 1;
				const bool bInFrame = E->GetLastKeptCheckScan() == Index;
				G.bChecksInFrame[W] &= bInFrame;
				++G.SightChecks[W];
				if (E->WasSightedThisStop())
				{
					G.bSighted[W] = true;
					G.SightScan[W] = Index;
				}
				Note(FString::Printf(TEXT("sighting, wave %s (the lidar's reveal %s): scan %d: the figure's check of scan %d, in the frame of the scan: kept %d of %d (%s), %d in a row, sighted %s"),
					bWaveOn ? TEXT("on") : TEXT("off"), L->IsRevealOn() ? TEXT("on") : TEXT("off"), Index, E->GetLastKeptCheckScan(), E->GetLastKeptCheckKept(), E->GetLastKeptCheckFigurePoints(),
					E->GetLastKeptCheckResult() ? TEXT("a clear sighting's share") : TEXT("not"), E->GetSightingStreak(), E->WasSightedThisStop() ? TEXT("yes") : TEXT("no")));
				return 0.25f;
			}));
		}
	}

	static void StartCheck()
	{
		if (GRun.Ticker.IsValid())
		{
			FTSTicker::RemoveTicker(GRun.Ticker);
		}
		GRun = FRun();
		GRun.Name = TEXT("tls.ScanRevealCheck");
		G = FCheck();
		TArray<FStep>& S = GRun.Steps;

		S.Add(Do(TEXT("setup"), []()
		{
			UWorld* World = W();
			AEntity* E = FindEntity();
			ULidarScanComponent* L = Lidar();
			if (!World || !E || !L || !Run() || !TS() || !AAreaInfo::Find(World))
			{
				Check(false, TEXT("an area map with the entity, the player's lidar, the area's plan and the run"));
				return -1.f;
			}
			GRun.Cleanup = &Cleanup;
			// The scan's clock of every frame, recorded after its draw: a shot can then read the age of the frame before its own.
			G.ClockTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
			{
				const ULidarScanComponent* L = Lidar();
				G.PrevTickAge = L ? L->GetScanPointAge(G.Case.Scan) : -1.0;
				if (G.Case.SpawnDt < 0.f && G.PrevTickAge > 0.0)
				{
					G.Case.SpawnDt = static_cast<float>(G.PrevTickAge);
				}
				G.PrevTickFrame = GFrameCounter;
				G.PrevTickScan = G.Case.Scan;
				return true;
			}), 0.f);
			G.bSavedFound = Run()->IsEntityFound();
			G.SavedAlphaFloor = L->AlphaFloor;
			G.SavedJitter = L->SampleJitter;
			G.SavedThinning = L->NearThinningDistance;
			G.SavedPointPx = L->PointPixelSize;
			G.SavedTrailReach = E->TrailReach;
			G.SavedPointColor = L->PointColor;
			G.SavedChannels = L->Channels;
			G.bSwitchedOffBefore = UScanDirectorComponent::IsRevealOffForTests(World);
			// Brief 53: the frame-rate limit lifted for the run (the editor holds PIE at 120 frames a second): the front moves
			// 555 m a second, and a frame's travel is what every shot is judged within.
			FrameCapsTest::Lift(World, TEXT("tls.ScanRevealCheck"));
			G.bCapsLifted = true;
			// The figure held still, its walls off: the forms' test scope.
			EntityFormTest::ForceAreaOneForm(TEXT("tls.ScanRevealCheck"));
			G.bFormScope = true;
			const FScanReveal& R = UTheLastShiftSettings::GetScanReveal();
			G.SavedSeconds = R.Seconds;
			UScanDirectorComponent::SetRevealOffForTests(nullptr, false);
			Director()->ApplyScanReveal();
			const float Range = GameRange();
			// Brief 58: 5.0 s over the lidar's 250 m, 50 m a second (Brief 55: 6.25 s, 40 m a second; before: 0.45 s, 555.6 m a second).
			Check(FMath::IsNearlyEqual(R.Seconds, 5.f) && Range > 0.f && FMath::IsNearlyEqual(Range, FMath::Max(L->MaxRange, 1.f))
				&& FMath::IsNearlyEqual(L->RevealSpeed, Range / 5.f, 1.f) && FMath::IsNearlyEqual(L->RevealMaxSeconds, 5.f) && FMath::IsNearlyEqual(L->RevealSpeed, 5000.f, 1.f),
				FString::Printf(TEXT("the settings' value: %s (the front at the scanner's limit in 5.0 s, 50 m a second); the range the lidar's MaxRange, %.0f cm; the director pushes %.0f cm/s (%.1f m a second) and at the latest %.2f s"),
					*IniLine(R), Range, L->RevealSpeed, L->RevealSpeed / 100.f, L->RevealMaxSeconds));
			Check(FindCorridor(2000.f), TEXT("a corridor straight and in sight for 20 m, the figure 8 m and a residue 2.6 m down it"));
			G.bRoom = FindRoom();
			Note(G.bRoom ? FString::Printf(TEXT("the room: the terminal %s, a residue between it and the player"), *G.RoomWhat) : FString(TEXT("no room shots")));
			// The scans' own age fade held at full (the alpha floor at 1): a shot and the whole scan differ only by the wave.
			L->AlphaFloor = 1.f;
			E->TrailReach = 0.f;
			UScanDirectorComponent::SetRevealOffForTests(nullptr, false);
			return G.CorridorLengthM > 0.f ? 0.f : -1.f;
		}));

		// --- 4: the one place ---
		S.Add(Do(TEXT("4 the one place"), []()
		{
			UWorld* World = W();
			const ULidarScanComponent* L = Lidar();
			const FString SavedBy = GSwitchedBy;
			GSwitchedBy.Reset();
			Director()->ApplyScanReveal();
			const bool bOnBefore = L->IsRevealOn();
			FOutputDevice& Ar = *GLog;
			HookExec(World, TEXT("tls.ScanRevealCheck"), Ar);
			HookExec(World, TEXT("tls.Scan.Reveal 0.9"), Ar);
			HookExec(World, TEXT("tls.Entity.Show"), Ar);
			const bool bOnAfterExempt = L->IsRevealOn() && !UScanDirectorComponent::IsRevealOffForTests(World);
			HookExec(World, TEXT("tls.OcclusionTest 0 0"), Ar);
			const bool bOffForTest = !L->IsRevealOn() && UScanDirectorComponent::IsRevealOffForTests(World);
			PutSessionValuesBack(TEXT("tls.ScanRevealCheck (the end of a test's run, simulated)"));
			const bool bBack = L->IsRevealOn() && !UScanDirectorComponent::IsRevealOffForTests(World)
				&& FMath::IsNearlyEqual(L->RevealSpeed, GameSpeed()) && FMath::IsNearlyEqual(L->RevealMaxSeconds, GameMax());
			GSwitchedBy = SavedBy;
			Check(bOnBefore && bOnAfterExempt, FString::Printf(TEXT("4: the wave on from the settings (%s), and left on by the wave's own commands and tls.Entity.Show"), *LidarText(L)));
			Check(bOffForTest, TEXT("4: any other tls.* command (tls.OcclusionTest given to the hook) switches it off for its play session at once, the lidar at 0, 0"));
			Check(bBack, FString::Printf(TEXT("4: at the end of the run the session's values are back (logged): %s"), *LidarText(L)));
			return 0.f;
		}));

		// --- 5: the director's clocks and the scan's sound with the wave on and off ---
		AddDirectorStop(S, TEXT("5 wave on"), &G.ClocksOn, true);
		AddDirectorStop(S, TEXT("5 wave off"), &G.ClocksOff, false);
		S.Add(Do(TEXT("5 compare"), []()
		{
			const FCheck::FClocks& A = G.ClocksOn;
			const FCheck::FClocks& B = G.ClocksOff;
			const double Frame = 1.0 / 30.0;
			UScanDirectorComponent::SetRevealOffForTests(nullptr, false);
			Check(A.bRevealAtScan && !B.bRevealAtScan, TEXT("5: the automatic scan took the wave from the director: on with the settings' values, off with the tests' switch"));
			Check(FMath::Abs(A.Scan - B.Scan) <= Frame && FMath::Abs(A.Ready - B.Ready) <= Frame && FMath::Abs(A.Beat - B.Beat) <= Frame,
				FString::Printf(TEXT("5: the automatic scan, the cooldown's end and the beat at the same times from the Stop, on / off: %.3f / %.3f, %.3f / %.3f, %.3f / %.3f s"),
					A.Scan, B.Scan, A.Ready, B.Ready, A.Beat, B.Beat));
			Check(A.ScanSounds == 1 && B.ScanSounds == 1 && A.ReadySounds == 1 && B.ReadySounds == 1,
				FString::Printf(TEXT("5: the scan's sound once at the scan and the ready signal once, on / off: %d / %d, %d / %d"), A.ScanSounds, B.ScanSounds, A.ReadySounds, B.ReadySounds));
			return 0.f;
		}));

		// --- The scene: one Stop, the entity awake, its figure 8 m down the corridor and held, a residue 3.6 m ---
		S.Add(Do(TEXT("scene: Stop"), []()
		{
			ResumeNow();
			Run()->SetEntityFound(false, TEXT("tls.ScanRevealCheck"));
			StandOn(G.CorridorPlayer, G.CorridorLook);
			StopNow();
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("scene: Stopped, the automatic scan fired"), []()
		{
			const UScanDirectorComponent* D = Director();
			return IsStopped() && D && D->GetScansThisStop() >= 1;
		}, 6.f, []()
		{
			AEntity* E = FindEntity();
			if (!E->IsManifested())
			{
				E->SpawnNow(800.f);
			}
			E->PlaceFigure(G.CorridorFigure, true);
			PlaceResidue(G.CorridorResidue);
			StandOn(G.CorridorPlayer, G.CorridorLook);
			// Found, the figure is in the entity's own colour: the injected points read apart from the scan's colour on the shots.
			Run()->SetEntityFound(true, TEXT("tls.ScanRevealCheck: the figure's colour"));
			return 0.5f;
		}));
		S.Add(Do(TEXT("scene: the view's depth"), []()
		{
			Lidar()->ClearScans(0.f);
			Lidar()->Scan();
			return 0.2f;
		}));
		S.Add(Do(TEXT("scene: the view's depth, measured"), []()
		{
			const bool bOk = BuildDepth();
			Check(bOk && G.FigRect.Area() > 0 && G.ResRect.Area() > 0, FString::Printf(TEXT("the scan's own capture read and mapped onto the shots (%d x %d), the figure and the residue on screen"), G.Width, G.Height));
			return bOk ? 0.f : -1.f;
		}));

		// --- The scan's clock of a shot: every point due at 0.30 s (1 m a second, at the latest 0.30 s); five scans, each shot
		// about a frame later than the one before, settle whether a shot shows its own frame's age or the frame before's ---
		// Brief 53: nine shots 1/120 s apart (five 1/60 s apart before): at 60 and at 120 frames a second one of them lands in
		// the spawn frame's window after 0.30 s, where only one of the two clocks fits.
		TArray<float> CalTargets;
		for (int32 K = 0; K < 9; ++K)
		{
			CalTargets.Add(0.2667f + K / 120.f);
		}
		for (const float Target : CalTargets)
		{
			AddCase(S, FString::Printf(TEXT("0 clock %.3f"), Target), 100.f, 0.30f, { Target }, 0.6f, false, []()
			{
				LinesOn(false);
				Deterministic(false);
			});
			S.Add(Do(TEXT("0 clock: keep"), []()
			{
				if (G.Case.Shots.Num() > 0)
				{
					const FShot& Shot = G.Case.Shots[0];
					const int64 Whole = LitIn(G.Case.Whole, FIntRect(0, 0, G.Case.Whole.Width, G.Case.Whole.Height));
					FCalShot Cal;
					Cal.Now = Shot.ClockNow;
					Cal.Prev = Shot.ClockPrev;
					Cal.Share = Whole > 0 ? float(LitIn(Shot, FIntRect(0, 0, Shot.Width, Shot.Height))) / Whole : -1.f;
					Cal.Spread = G.Case.SpawnDt >= 0.f ? G.Case.SpawnDt : Shot.Dt;
					G.Calibration.Add(Cal);
					Note(FString::Printf(TEXT("0 clock NUMBERS a shot with the age read in its draw %.4f s, a frame before %.4f s (spawn frame %.4f s): %.3f of the whole scan's lit pixels lit"), Cal.Now, Cal.Prev, Cal.Spread, Cal.Share));
				}
				return 0.f;
			}));
		}
		S.Add(Do(TEXT("0 clock: judge"), []()
		{
			bool bNowFits = true, bPrevFits = true, bClean = G.Calibration.Num() == 9;
			int32 Splits = 0;
			// A point's age lies within the spawn frame S below the scan's clock. Brief 53: a clock fits a shot when it is under
			// 0.30 s on a dark shot (no point's age at 0.30 s yet), at or over 0.30 s + S on a whole one (every point's), and
			// between 0.30 s and 0.30 s + S on a shot with only some of them (each with half a millisecond, and a tenth of S on
			// the two ends that hold S). Before: a whole shot at or over 0.30 s, a partial one at 0.30 s within a millisecond.
			for (const FCalShot& Cal : G.Calibration)
			{
				const bool bDark = Cal.Share >= 0.f && Cal.Share < 0.01f;
				const bool bWhole = Cal.Share > 0.99f;
				const double S = FMath::Max(Cal.Spread, 0.001f);
				bClean &= Cal.Share >= 0.f;
				auto Fits = [bDark, bWhole, S](double Clock)
				{
					return bDark ? Clock < 0.3005 : (bWhole ? Clock >= 0.2995 + 0.9 * S : Clock >= 0.2995 && Clock <= 0.3005 + 1.1 * S);
				};
				bNowFits &= Fits(Cal.Now);
				bPrevFits &= Fits(Cal.Prev);
				Splits += Fits(Cal.Now) != Fits(Cal.Prev) ? 1 : 0;
			}
			G.bClockPrev = bPrevFits && !bNowFits;
			// Brief 53: the scan's farthest point as the shots show it: the farthest texel any pixel of the view looks at (the
			// capture holds samples off the screen too: its field of view is wider). Behind the figure's rectangle the corridor's
			// end shows points far beyond the rest: the front's cases take the injected points out of the view.
			G.FarthestCm = 0.f;
			for (const float D : G.Dist)
			{
				G.FarthestCm = D < NoSurface ? FMath::Max(G.FarthestCm, D) : G.FarthestCm;
			}
			Note(FString::Printf(TEXT("the scan's farthest point on the shots %.2f m (in its capture, off the screen included, %.2f m)"), G.FarthestCm / 100.f, G.CaptureFarthestCm / 100.f));
			Check(bClean && Splits > 0 && bNowFits != bPrevFits,
				FString::Printf(TEXT("the scan's clock of a shot, calibrated: with every point due at 0.30 s, of the two ages a shot could show only %s fits the %d shots (dark before it, whole after it, partly lit only at it; %d shots tell the two apart): %s"),
					bPrevFits && !bNowFits ? TEXT("the age a frame before its draw") : (bNowFits && !bPrevFits ? TEXT("the age read in its draw") : TEXT("neither, or both")), G.Calibration.Num(), Splits,
					G.bClockPrev ? TEXT("a shot shows the points as the frame before simulated them (Niagara's GPU simulation is drawn a frame later)") : TEXT("a shot shows the points of its own frame")));
			return 0.f;
		}));

		// --- 1: the front at the settings' values (Brief 53: one front to the scanner's limit), lines off (they grow over their
		// link time, the points do not). It crosses the corridor's farthest point in a few frames and a shot needs three frames
		// after the one before: one scan for each shot, at a quarter, a half and three quarters of the farthest point's time,
		// then one shot past that time and one frame (done in time) ---
		S.Add(Do(TEXT("1 front: the figure and the residue out of the view"), []()
		{
			// Every point of these scans is a captured one: no rectangle left out of the shots.
			const FVector Back = (G.CorridorPlayer - G.CorridorLook).GetSafeNormal2D();
			AEntity* E = FindEntity();
			const bool bPlaced = E && (E->PlaceFigure(G.CorridorPlayer + Back * 200.f, true) || E->PlaceFigure(G.CorridorPlayer + Back * 120.f, true));
			PlaceResidue(G.CorridorPlayer - FVector(0.f, 0.f, 100000.f));
			StandOn(G.CorridorPlayer, G.CorridorLook);
			G.bMaskInjected = false;
			Note(FString::Printf(TEXT("1 front: the figure behind the player (%s, at %s), the residue far below: the front's cases judge every pixel"),
				bPlaced ? TEXT("placed") : TEXT("NOT placed"), E ? *E->GetFigureLocation().ToCompactString() : TEXT("-")));
			return 0.3f;
		}));
		const float Shares[] = { 0.25f, 0.5f, 0.75f };
		const TCHAR* ShareNames[] = { TEXT("quarter"), TEXT("half"), TEXT("three quarters") };
		for (int32 K = 0; K < 3; ++K)
		{
			const float Share = Shares[K];
			const FString Label = FString::Printf(TEXT("1 front, %s"), ShareNames[K]);
			AddCase(S, Label, -1.f, 0.f, {}, -0.6f, true, []()
			{
				LinesOn(false);
				Deterministic(false);
			}, [Share]()
			{
				// The farthest point's time at the pushed speed (GameSpeed: the scanner's limit over the settings' time).
				// The captured points are drawn at the scan's clock less their spawn frame (about a frame): the front stands at
				// Speed x (clock - frame).
				const float Speed = GameSpeed();
				const float TFar = Speed > 0.f ? G.FarthestCm / Speed : 0.f;
				return TArray<float>{ Share * TFar + W()->GetDeltaSeconds() };
			});
			S.Add(Do(Label + TEXT(": kept"), []()
			{
				FCheck::FGameShot Kept;
				Kept.Shot = G.Case.Shots.Num() > 0 ? G.Case.Shots[0] : FShot();
				Kept.Whole = G.Case.Whole;
				Kept.SpawnDt = G.Case.SpawnDt;
				Kept.Speed = G.Case.Speed;
				Kept.Max = G.Case.Max;
				G.GameShots.Add(Kept);
				return 0.f;
			}));
		}
		AddCase(S, TEXT("1 done in time"), -1.f, 0.f, {}, -0.6f, false, []()
		{
			LinesOn(false);
			Deterministic(false);
		}, []()
		{
			// Past the farthest point's time by its spawn frame (about a frame: every point's age then past it), a third of a frame on.
			const float Speed = GameSpeed();
			const float Dt = W()->GetDeltaSeconds();
			const float TFar = Speed > 0.f ? G.FarthestCm / Speed : 0.f;
			// A second shot five frames later: where the pixels still differing from the whole scan lie (diagnostics).
			return TArray<float>{ TFar + Dt * (G.bClockPrev ? 2.3f : 1.3f), TFar + Dt * 6.3f };
		});
		S.Add(Do(TEXT("1 done in time: kept"), []()
		{
			G.DoneLater = G.Case.Shots.Num() > 1 ? G.Case.Shots[1] : FShot();
			G.DoneShot.Shot = G.Case.Shots.Num() > 0 ? G.Case.Shots[0] : FShot();
			G.DoneShot.Whole = G.Case.Whole;
			G.DoneShot.SpawnDt = G.Case.SpawnDt;
			G.DoneShot.Speed = G.Case.Speed;
			G.DoneShot.Max = G.Case.Max;
			return 0.f;
		}));
		// The block's shot: the front midway between 18 m and the farthest point.
		AddCase(S, TEXT("1 block"), -1.f, 0.f, {}, -0.6f, false, []()
		{
			LinesOn(false);
			Deterministic(false);
		}, []()
		{
			const float Speed = GameSpeed();
			const float Mid = 0.5f * (BlockCm + G.FarthestCm);
			return TArray<float>{ (Speed > 0.f ? Mid / Speed : 0.f) + W()->GetDeltaSeconds() };
		});
		S.Add(Do(TEXT("1 block: kept"), []()
		{
			G.BlockShot.Shot = G.Case.Shots.Num() > 0 ? G.Case.Shots[0] : FShot();
			G.BlockShot.Whole = G.Case.Whole;
			G.BlockShot.SpawnDt = G.Case.SpawnDt;
			G.BlockShot.Speed = G.Case.Speed;
			G.BlockShot.Max = G.Case.Max;
			return 0.f;
		}));
		S.Add(Do(TEXT("1 front: judge"), []()
		{
			G.bMaskInjected = false;
			const float Range = GameRange();
			const float Speed = GameSpeed();
			const float TFar = Speed > 0.f ? G.FarthestCm / Speed : 0.f;
			Note(FString::Printf(TEXT("1 NUMBERS the wave: range %.0f cm (the lidar's MaxRange), %.2f s, %.0f cm/s (%.1f m a second); the scan's farthest point %.2f m, its time %.4f s (%.2f x %.2f / %.0f m); %d samples of the scan beyond 18 m (its capture, off the screen included; its farthest %.2f m)"),
				Range, GameMax(), Speed, Speed / 100.f, G.FarthestCm / 100.f, TFar, GameMax(), G.FarthestCm / 100.f, Range / 100.f, G.SamplesBeyond18, G.CaptureFarthestCm / 100.f));
			// The front on each shot: nothing beyond it, everything nearer as in the whole scan (one frame on each side).
			int32 Measured = 0, NearShots = 0, SpeedShots = 0;
			bool bAllBeyond = true, bAllNear = true, bBites = false, bSpeed = true;
			const TCHAR* Names[] = { TEXT("Corridor_Front_1_Quarter"), TEXT("Corridor_Front_2_Half"), TEXT("Corridor_Front_3_ThreeQuarters") };
			for (int32 I = 0; I < G.GameShots.Num(); ++I)
			{
				const FCheck::FGameShot& GS = G.GameShots[I];
				G.Case.SpawnDt = GS.SpawnDt;
				if (!GS.Shot.IsValid())
				{
					bAllBeyond = false;
					continue;
				}
				const FFront F = MeasureFront(GS.Shot, GS.Whole, GS.Speed, GS.Max);
				++Measured;
				bAllBeyond &= F.Beyond == 0;
				bAllNear &= F.NearMismatch == 0;
				NearShots += F.Near > 0 ? 1 : 0;
				bBites |= F.BeyondInWhole > 0;
				// The front measured (where half of the whole scan's pixels are lit) against the speed: the captured points are
				// drawn at the scan's clock less their spawn frame, Speed x (clock - spawn frame); within one frame's travel and the
				// measure's 25 cm step.
				const float Front = MeasuredFront(GS.Shot, GS.Whole);
				const float Spread = GS.SpawnDt >= 0.f ? GS.SpawnDt : GS.Shot.Dt;
				const float Expected = GS.Speed * static_cast<float>(GS.Shot.Clock - Spread);
				const float Allow = GS.Speed * FMath::Max(GS.Shot.Dt, Spread) + 25.f;
				// Where the view has no surface between the farthest lit pixel and the first mostly dark group (a gap in the
				// geometry), the front lies anywhere in it: the measure is that interval.
				const float FrontLo = FMath::Min(F.FarthestLitCm, Front);
				if (Front > 0.f && Expected > 0.f && Expected < G.FarthestCm)
				{
					++SpeedShots;
					bSpeed &= Expected >= FrontLo - Allow && Expected <= Front + Allow;
				}
				G.Front40.Emplace(GS.Shot.Clock, Front);
				Note(FString::Printf(TEXT("1 front NUMBERS shot %d (%s): the scan's clock %.4f s (frame %.4f s, spawn frame %.4f s), the front at %.2f m (the clock less the spawn frame: %.0f%% of the farthest point; one frame's travel %.2f m), measured between %.2f and %.2f m (expected %.2f m, allowed %.2f m off); lit pixels %lld, the farthest lit %.2f m; beyond the front: %lld pixels lit in the whole scan, %lld lit here (brightest %d); nearer than the front: %lld pixels, %lld differ from the whole scan by more than 3 levels (largest %d)"),
					I, Names[FMath::Min(I, 2)], GS.Shot.Clock, GS.Shot.Dt, Spread, Expected / 100.f, 100.f * Expected / FMath::Max(G.FarthestCm, 1.f), GS.Speed * FMath::Max(GS.Shot.Dt, Spread) / 100.f,
					FrontLo / 100.f, Front / 100.f, Expected / 100.f, Allow / 100.f, F.Lit, F.FarthestLitCm / 100.f, F.BeyondInWhole, F.Beyond, F.BeyondMaxLevel, F.Near, F.NearMismatch, F.NearMaxDiff));
				Note(FString::Printf(TEXT("1 front PROFILE shot %d at %.4f s (metre: share of the whole scan's lit pixels lit):%s"), I, GS.Shot.Clock, *Profile(GS.Shot, GS.Whole)));
				SavePng(Names[FMath::Min(I, 2)], GS.Shot);
			}
			if (G.GameShots.Num() > 0)
			{
				SavePng(TEXT("Corridor_Front_4_Whole"), G.GameShots.Last().Whole);
			}
			Check(Measured == 3 && bBites, FString::Printf(TEXT("1: one front to the end: %d shots while the front travels (at a quarter, a half and three quarters of the farthest point's %.4f s), with points beyond it in the whole scan"), Measured, TFar));
			Check(bAllBeyond, TEXT("1: on every shot no pixel of a point farther than the front (by more than one frame's travel) is lit"));
			Check(bAllNear && NearShots >= 2, FString::Printf(TEXT("1: every point nearer than the front (by more than one frame's travel) is lit as it is in the whole scan (within 3 levels; %d shots with points nearer than the front)"), NearShots));
			Check(SpeedShots >= 2 && bSpeed, FString::Printf(TEXT("1: the time sets the speed: the front measured on %d shots stands at Range / Seconds (%.1f m a second) x the scan's clock less its spawn frame, within one frame's travel (the measure: from the farthest lit pixel to the first group of 50 pixels mostly dark)"), SpeedShots, Speed / 100.f));

			// Nothing appears in a block: the old rule held every point beyond 18 m dark until 0.45 s, then lit them together. On
			// the shot with the front between 18 m and the farthest point, the points beyond 18 m: some lit, the nearer ones, and
			// those beyond the front dark.
			const FCheck::FGameShot* Block = nullptr;
			const float BlockSpread = G.BlockShot.SpawnDt >= 0.f ? G.BlockShot.SpawnDt : G.BlockShot.Shot.Dt;
			const float BlockFront = G.BlockShot.Speed * static_cast<float>(G.BlockShot.Shot.Clock - BlockSpread);
			if (G.BlockShot.Shot.IsValid() && BlockFront > BlockCm && BlockFront < G.FarthestCm)
			{
				Block = &G.BlockShot;
			}
			int64 Lit18 = 0, Dark18 = 0, BeyondLit = 0, BeyondAll = 0, Near18 = 0, NearMismatch18 = 0;
			TArray<float> LitD, DarkD;
			if (Block)
			{
				const double Frame = FMath::Max3(static_cast<double>(Block->Shot.Dt), static_cast<double>(Block->SpawnDt), 0.001);
				for (int32 P = 0; P < G.Dist.Num(); ++P)
				{
					if (G.Dist[P] >= NoSurface || G.DMin[P] <= BlockCm || InMask(P % G.Width, P / G.Width) || MaxChannel(Block->Whole.Px[P]) <= 3)
					{
						continue;
					}
					const bool bLit = MaxChannel(Block->Shot.Px[P]) > 3;
					(bLit ? Lit18 : Dark18) += 1;
					(bLit ? LitD : DarkD).Add(G.Dist[P]);
					if (RevealAt(G.DMin[P], Block->Speed, Block->Max) > Block->Shot.Clock + Frame)
					{
						++BeyondAll;
						BeyondLit += bLit ? 1 : 0;
					}
					if (RevealAt(G.DMax[P], Block->Speed, Block->Max) < Block->Shot.Clock - Frame)
					{
						++Near18;
						NearMismatch18 += MaxStep(Block->Shot.Px[P], Block->Whole.Px[P]) > 3 ? 1 : 0;
					}
				}
			}
			LitD.Sort();
			DarkD.Sort();
			const float LitMedian = LitD.Num() > 0 ? LitD[LitD.Num() / 2] : 0.f;
			const float DarkMedian = DarkD.Num() > 0 ? DarkD[DarkD.Num() / 2] : 0.f;
			// The last of them appeared with the farthest point: its time, and the done shot's clock below.
			if (Block)
			{
				SavePng(TEXT("Corridor_Front_Block"), Block->Shot);
			}
			Check(Block && Lit18 > 0 && Dark18 > 0 && BeyondLit == 0 && NearMismatch18 == 0 && LitMedian < DarkMedian && G.SamplesBeyond18 > 0,
				FString::Printf(TEXT("1: nothing appears in a block: on the shot at the scan's clock %.4f s (the front at %.2f m, between 18 m and the farthest point's %.2f m) of the whole scan's pixels beyond 18 m %lld are lit (median %.2f m) and %lld still dark (median %.2f m); nearer than the front by more than a frame's travel %lld, %lld not as in the whole scan; beyond it by more than a frame's travel %lld, %lld lit; %d samples of the scan beyond 18 m, the last of them on the shots due at %.4f s (the old rule: none before 0.45 s, all at 0.45 s)"),
					Block ? Block->Shot.Clock : -1.0, BlockFront / 100.f, G.FarthestCm / 100.f, Lit18, LitMedian / 100.f, Dark18, DarkMedian / 100.f, Near18, NearMismatch18, BeyondAll, BeyondLit,
					G.SamplesBeyond18, TFar));

			// Done in time: by Seconds x farthest / Range and one frame (the spawn frame: every point's age then past its time) every
			// point is drawn, the farthest included. Before Brief 53: chosen at 0.45 s and half a frame, judged by 0.45 s and two frames.
			const FCheck::FGameShot& D = G.DoneShot;
			int64 Over = 0;
			const int32 Diff = D.Shot.IsValid() ? MaxDiff(D.Shot, D.Whole, Over) : 255;
			const float DoneSpread = D.SpawnDt >= 0.f ? D.SpawnDt : D.Shot.Dt;
			const double Due = TFar + DoneSpread;
			// Where the pixels that differ from the whole scan lie: by the distance of their own texel (metres), in the injected
			// rectangles, lit in the shot or only in the whole scan; on the shot and on the one five frames later.
			auto Where = [&D](const FShot& Shot)
			{
				TMap<int32, int32> Bins;
				int32 InRect = 0, NoTexel = 0, OnlyWhole = 0, Brighter = 0;
				for (int32 P = 0; Shot.IsValid() && P < Shot.Px.Num() && P < D.Whole.Px.Num() && P < G.Dist.Num(); ++P)
				{
					if (MaxStep(Shot.Px[P], D.Whole.Px[P]) <= 3)
					{
						continue;
					}
					InRect += InMask(P % G.Width, P / G.Width) ? 1 : 0;
					NoTexel += G.Dist[P] >= NoSurface ? 1 : 0;
					OnlyWhole += MaxChannel(Shot.Px[P]) <= 3 && MaxChannel(D.Whole.Px[P]) > 3 ? 1 : 0;
					Brighter += MaxChannel(Shot.Px[P]) > MaxChannel(D.Whole.Px[P]) ? 1 : 0;
					if (G.Dist[P] < NoSurface)
					{
						Bins.FindOrAdd(FMath::FloorToInt32(G.Dist[P] / 100.f))++;
					}
				}
				Bins.KeySort([](int32 A, int32 B) { return A < B; });
				FString Out = FString::Printf(TEXT("clock %.4f s: in the injected rectangles %d, no texel %d, lit only in the whole scan %d, brighter on the shot %d; by metre:"), Shot.Clock, InRect, NoTexel, OnlyWhole, Brighter);
				for (const TPair<int32, int32>& B : Bins)
				{
					Out += FString::Printf(TEXT(" %d:%d"), B.Key, B.Value);
				}
				return Out;
			};
			Note(FString::Printf(TEXT("1 done in time NUMBERS the pixels differing from the whole scan: %s"), *Where(D.Shot)));
			Note(FString::Printf(TEXT("1 done in time NUMBERS five frames later: %s"), *Where(G.DoneLater)));
			Note(FString::Printf(TEXT("1 done in time PROFILE (metre: share of the whole scan's lit pixels lit):%s"), *Profile(D.Shot, D.Whole)));
			// The shot within one frame of that, and half a frame of the frames' own jitter (a frame at 120 frames a second varies by
			// a millisecond or so); before Brief 53: chosen at 0.45 s and half a frame, judged by 0.45 s and two frames and 1 ms.
			Check(D.Shot.IsValid() && D.Shot.Clock >= Due - 0.0005 && D.Shot.Clock <= Due + 1.5 * D.Shot.Dt + 0.001 && Diff <= 3,
				FString::Printf(TEXT("1: done in time: at the scan's clock %.4f s (the farthest point's %.4f s and its spawn frame %.4f s, by one frame %.4f s and half a frame) every point is drawn, the farthest at %.2f m included: the shot and the whole scan differ by at most %d levels (%lld pixels over 3); the last of the points beyond 18 m appeared by then"),
					D.Shot.Clock, TFar, DoneSpread, D.Shot.Dt, G.FarthestCm / 100.f, Diff, Over));
			return 0.f;
		}));

		// --- 1: the values followed: the time doubled for the session (the front half as far at the same clock time) ---
		for (int32 K = 0; K < 3; ++K)
		{
			const FString Label = FString::Printf(TEXT("1 time doubled, shot %d"), K);
			AddCase(S, Label, -1.f, 0.f, {}, -0.75f, false, []()
			{
				LinesOn(false);
				Deterministic(false);
				// Brief 55: twice the settings' time (before: 0.9 s, twice 0.45 s).
				GetMutableDefault<UTheLastShiftSettings>()->ScanReveal.Seconds = 2.f * G.SavedSeconds;
			}, [K]()
			{
				return TArray<float>{ G.GameShots.IsValidIndex(K) ? static_cast<float>(G.GameShots[K].Shot.Clock) : 0.03f };
			});
			S.Add(Do(Label + TEXT(": kept"), []()
			{
				GetMutableDefault<UTheLastShiftSettings>()->ScanReveal.Seconds = G.SavedSeconds;
				FCheck::FGameShot Kept;
				Kept.Shot = G.Case.Shots.Num() > 0 ? G.Case.Shots[0] : FShot();
				Kept.Whole = G.Case.Whole;
				Kept.SpawnDt = G.Case.SpawnDt;
				Kept.Speed = G.Case.Speed;
				Kept.Max = G.Case.Max;
				G.DoubledShots.Add(Kept);
				Director()->ApplyScanReveal();
				return 0.f;
			}));
		}
		S.Add(Do(TEXT("1 time doubled: judge"), []()
		{
			// Brief 55: each shot's measured interval (from the farthest lit pixel to the first mostly dark group, by the farthest
			// of each pixel's 5 x 5 texels) holds half the game's speed x its clock less its spawn frame, within a frame's travel
			// and 25 cm: the game's own check at half the speed. Before: against half the game shots' measured fronts, which at
			// 40 m a second snap to the edges of the geometry's gaps.
			FString Pairs;
			int32 Compared = 0;
			bool bWithin = true;
			bool bHalfSpeed = G.DoubledShots.Num() == 3;
			for (const FCheck::FGameShot& A : G.DoubledShots)
			{
				// The lidar caps the latest time at 10 s (RevealMaxSeconds' ClampMax): only a point beyond 200 m at half the speed would wait for it.
				bHalfSpeed &= FMath::IsNearlyEqual(A.Speed, 0.5f * GameSpeed(), 1.f) && FMath::IsNearlyEqual(A.Max, FMath::Min(2.f * G.SavedSeconds, 10.f), 0.001f);
				const float Spread = A.SpawnDt >= 0.f ? A.SpawnDt : A.Shot.Dt;
				G.Case.SpawnDt = A.SpawnDt;
				const FFront F = MeasureFront(A.Shot, A.Whole, A.Speed, A.Max);
				const float Mine = MeasuredFront(A.Shot, A.Whole);
				const float Lo = FMath::Min(F.FarthestLitCm, Mine);
				const float Expected = 0.5f * GameSpeed() * static_cast<float>(A.Shot.Clock - Spread);
				const float Allow = A.Speed * FMath::Max(A.Shot.Dt, Spread) + 25.f;
				if (Mine <= 0.f || Expected <= 0.f)
				{
					continue;
				}
				++Compared;
				const bool bOk = Expected >= Lo - Allow && Expected <= Mine + Allow;
				bWithin &= bOk;
				Pairs += FString::Printf(TEXT("%s%.4f s: half the speed %.2f m, measured between %.2f and %.2f m (%.2f m allowed)%s"), Pairs.IsEmpty() ? TEXT("") : TEXT("; "), A.Shot.Clock,
					Expected / 100.f, Lo / 100.f, Mine / 100.f, Allow / 100.f, bOk ? TEXT("") : TEXT(" OUT"));
			}
			Check(bHalfSpeed && Compared >= 2 && bWithin, FString::Printf(TEXT("1: the values followed: the time doubled for the session (%.2f s) halves the pushed speed and each shot's front stands at half the speed x its clock (%s)"),
				2.f * G.SavedSeconds, *Pairs));
			// The figure and the residue back where the cases after these want them.
			if (AEntity* E = FindEntity())
			{
				E->PlaceFigure(G.CorridorFigure, true);
			}
			PlaceResidue(G.CorridorResidue);
			StandOn(G.CorridorPlayer, G.CorridorLook);
			G.bMaskInjected = true;
			return 0.3f;
		}));

		// --- 1: everything follows the one front: the residue's and the figure's points (the captured points drawn black) ---
		// Brief 53: at 40 m a second and at the latest 0.9 s, set by the test (the settings' front crosses the residue and the
		// figure within its first frame): the rule is the lidar's, the same at any speed. Before: the settings' 40 m a second.
		AddCase(S, TEXT("1 injected"), 4000.f, 0.9f, { 0.03f, 0.13f, 0.30f }, 1.0f, false, []()
		{
			LinesOn(false);
			Deterministic(false);
			ULidarScanComponent* L = Lidar();
			L->PointColor = FLinearColor(0.f, 0.f, 0.f, 1.f);
			for (int32 C = 1; C <= ULidarScanComponent::NumChannels; ++C)
			{
				L->SetChannel(C, FLinearColor(0.f, 0.f, 0.f, 1.f), 1.f);
			}
		});
		S.Add(Do(TEXT("1 injected: judge"), []()
		{
			RestoreLidarFromOwners();
			bool bOk = true;
			int32 Before = 0, After = 0;
			for (int32 I = 0; I < G.Case.Shots.Num(); ++I)
			{
				const FShot& Shot = G.Case.Shots[I];
				const double Lo = Shot.Clock - Shot.Dt, Hi = Shot.Clock + Shot.Dt;
				int64 FigOver = 0, ResOver = 0;
				const int32 FigDiff = MaxDiff(Shot, G.Case.Whole, FigOver, &G.FigRect);
				const int32 ResDiff = MaxDiff(Shot, G.Case.Whole, ResOver, &G.ResRect);
				const int64 FigLit = LitIn(Shot, G.FigRect), ResLit = LitIn(Shot, G.ResRect), Outside = LitOutside(Shot);
				const float TFigLo = RevealAt(G.FigDMin, G.Case.Speed, G.Case.Max), TFigHi = RevealAt(G.FigDMax, G.Case.Speed, G.Case.Max);
				const float TResLo = RevealAt(G.ResDMin, G.Case.Speed, G.Case.Max), TResHi = RevealAt(G.ResDMax, G.Case.Speed, G.Case.Max);
				auto Judge = [&](const TCHAR* What, float TLo, float THi, int64 Lit, int32 Diff)
				{
					if (Hi < TLo)
					{
						++Before;
						bOk &= Lit == 0;
						return FString::Printf(TEXT("%s not reached (from %.3f s): %lld lit"), What, TLo, Lit);
					}
					if (Lo > THi)
					{
						++After;
						bOk &= Diff <= 3;
						return FString::Printf(TEXT("%s reached (all by %.3f s): within %d levels of the whole scan"), What, THi, Diff);
					}
					return FString::Printf(TEXT("%s being reached (%.3f to %.3f s): %lld lit"), What, TLo, THi, Lit);
				};
				const FString A = Judge(TEXT("the residue"), TResLo, TResHi, ResLit, ResDiff);
				const FString B = Judge(TEXT("the figure"), TFigLo, TFigHi, FigLit, FigDiff);
				bOk &= Outside == 0;
				Note(FString::Printf(TEXT("1 injected NUMBERS shot %d at the scan's clock %.3f s: %s; %s; lit outside both %lld"), I, Shot.Clock, *A, *B, Outside));
			}
			const bool bApart = !G.FigRect.Intersect(G.ResRect);
			Check(bOk && bApart && Before >= 2 && After >= 2 && LitIn(G.Case.Whole, G.FigRect) > 0 && LitIn(G.Case.Whole, G.ResRect) > 0,
				FString::Printf(TEXT("1: the residue's and the figure's points appear when the front reaches their place, by the same rule (%d cases before their time all dark, %d after it all as in the whole scan; nothing else lit with the captured points drawn black; their rectangles apart on screen: %s)"),
					Before, After, bApart ? TEXT("yes") : TEXT("no")));
			return 0.f;
		}));

		// --- 1: the lines: none lit before both of its points are (points drawn at size 0, a slow front) ---
		AddCase(S, TEXT("1 lines"), 300.f, 5.f, { 1.5f, 2.5f }, 7.5f, false, []()
		{
			LinesOn(true);
			Deterministic(false);
			// The points at their least size (the lidar clamps it to 0.5 px): the lines stand out.
			Lidar()->PointPixelSize = 0.5f;
		});
		S.Add(Do(TEXT("1 lines: judge"), []()
		{
			ULidarScanComponent* L = Lidar();
			L->PointPixelSize = G.SavedPointPx;
			L->ApplyLiveSettings();
			TArray<FLidarLink> Links;
			TArray<float> Depths;
			TArray<int32> Degrees;
			int32 Wd = 0;
			const bool bLinks = L->GetLastScanLinks(Links, Depths, Degrees, Wd) && L->GetLastLinkStats().ScanIndex == G.Case.Scan;
			const FVector Origin = ScanOrigin();
			TArray<FVector> Normals;
			const bool bNormals = L->GetLastScanSampleNormals(Normals);
			FLidarScanContext Ctx;
			for (const FLidarScanContext& C : L->GetAliveScans())
			{
				Ctx = C.ScanIndex == G.Case.Scan ? C : Ctx;
			}
			// A line's end as the Lines emitter draws it: its point lifted along the sample's normal by the surface offset and
			// the line lift (a share of a capture texel at the point's depth, capped).
			auto Lifted = [&](const FVector& P, int32 Texel)
			{
				const FVector N = Normals.IsValidIndex(Texel) ? Normals[Texel] : FVector::ZeroVector;
				const double Depth = FMath::Max(FVector::DotProduct(P - Ctx.CaptureOrigin, Ctx.CaptureForward), 0.0);
				const double Lift = FMath::Min<double>(L->LineLiftMaxCm, L->LineLiftTexels * 2.0 * Ctx.TanHalfFOV.X / FMath::Max(Wd, 1) * Depth);
				return P + N * (L->SurfaceOffset + Lift);
			};
			// Each link's end points on the shot and the age at which both of its points are drawn.
			struct FSeg { FVector2D A, B; FVector WA, WB; float T; };
			TArray<FSeg> Segs;
			Segs.Reserve(Links.Num());
			for (const FLidarLink& Link : Links)
			{
				FSeg Seg;
				Seg.WA = Lifted(Link.Start, Link.StartTexel);
				Seg.WB = Lifted(Link.End, Link.EndTexel);
				if (ProjectToShot(Seg.WA, Seg.A) && ProjectToShot(Seg.WB, Seg.B))
				{
					Seg.T = FMath::Max(RevealAt(FVector::Dist(Link.Start, Origin), G.Case.Speed, G.Case.Max), RevealAt(FVector::Dist(Link.End, Origin), G.Case.Speed, G.Case.Max));
					Segs.Add(Seg);
				}
			}
			// Marks the pixels within Half px of a link's segment on the shot.
			auto Raster = [](TArray<uint8>& Mask, const FVector2D& A, const FVector2D& B, int32 Half)
			{
				const int32 Steps = FMath::Max(1, FMath::CeilToInt32(FVector2D::Distance(A, B)));
				for (int32 K = 0; K <= Steps; ++K)
				{
					const FVector2D P = FMath::Lerp(A, B, double(K) / Steps);
					for (int32 Y = FMath::FloorToInt32(P.Y) - Half; Y <= FMath::FloorToInt32(P.Y) + Half; ++Y)
					{
						for (int32 X = FMath::FloorToInt32(P.X) - Half; X <= FMath::FloorToInt32(P.X) + Half; ++X)
						{
							if (X >= 0 && X < G.Width && Y >= 0 && Y < G.Height)
							{
								Mask[Y * G.Width + X] = 1;
							}
						}
					}
				}
			};
			bool bNone = true;
			int32 Straddling = 0, Measured = 0;
			for (int32 I = 0; I < G.Case.Shots.Num(); ++I)
			{
				const FShot& Shot = G.Case.Shots[I];
				if (!Shot.IsValid() || Shot.Width != G.Width || Shot.Height != G.Height)
				{
					continue;
				}
				++Measured;
				// Allowed: the links whose two points are both drawn (by this shot's clock and one frame); waiting: the others, and
				// of them the part past the front (by more than one frame's travel): a line drawn early would light it.
				TArray<uint8> Allowed, Waiting, WaitingFar;
				Allowed.SetNumZeroed(G.Width * G.Height);
				Waiting.SetNumZeroed(G.Width * G.Height);
				WaitingFar.SetNumZeroed(G.Width * G.Height);
				int32 Here = 0, Drawn = 0;
				for (const FSeg& Seg : Segs)
				{
					if (Seg.T <= Shot.Clock + Shot.Dt)
					{
						++Drawn;
						Raster(Allowed, Seg.A, Seg.B, 3);
						continue;
					}
					Raster(Waiting, Seg.A, Seg.B, 0);
					const int32 Steps = FMath::Max(1, FMath::CeilToInt32(FVector2D::Distance(Seg.A, Seg.B)));
					for (int32 K = 0; K <= Steps; ++K)
					{
						const double T = double(K) / Steps;
						if (RevealAt(FVector::Dist(FMath::Lerp(Seg.WA, Seg.WB, T), Origin), G.Case.Speed, G.Case.Max) > Shot.Clock + Shot.Dt)
						{
							const FVector2D P = FMath::Lerp(Seg.A, Seg.B, T);
							const int32 X = FMath::FloorToInt32(P.X), Y = FMath::FloorToInt32(P.Y);
							if (X >= 0 && X < G.Width && Y >= 0 && Y < G.Height && !InMask(X, Y))
							{
								WaitingFar[Y * G.Width + X] = 1;
							}
						}
					}
				}
				for (const FLidarLink& Link : Links)
				{
					const float TA = RevealAt(FVector::Dist(Link.Start, Origin), G.Case.Speed, G.Case.Max);
					const float TB = RevealAt(FVector::Dist(Link.End, Origin), G.Case.Speed, G.Case.Max);
					Here += FMath::Min(TA, TB) < Shot.Clock - Shot.Dt && FMath::Max(TA, TB) > Shot.Clock + Shot.Dt ? 1 : 0;
				}
				Straddling += Here;
				int64 Lit = 0, LitOutside = 0, WaitingOnly = 0, WaitingLit = 0, FarOnly = 0, FarLit = 0;
				for (int32 P = 0; P < Shot.Px.Num(); ++P)
				{
					const bool bLit = MaxChannel(Shot.Px[P]) > 3;
					Lit += bLit ? 1 : 0;
					LitOutside += bLit && !Allowed[P] ? 1 : 0;
					if (Waiting[P] && !Allowed[P])
					{
						++WaitingOnly;
						WaitingLit += bLit ? 1 : 0;
					}
					if (WaitingFar[P] && !Allowed[P])
					{
						++FarOnly;
						FarLit += bLit ? 1 : 0;
					}
				}
				// Past the front nothing is lit (the points there wait too: they are drawn at their least size, 0.5 px, in this case).
				const FFront Front = MeasureFront(Shot, G.Case.Whole, G.Case.Speed, G.Case.Max);
				bNone &= FarOnly > 0 && FarLit == 0 && Front.Beyond == 0;
				Note(FString::Printf(TEXT("1 lines NUMBERS shot %d: the parts of waiting links past the front: %lld pixels, %lld lit; lit pixels past the front %lld (lit there in the whole scan %lld)"),
					I, FarOnly, FarLit, Front.Beyond, Front.BeyondInWhole));
				Note(FString::Printf(TEXT("1 lines NUMBERS shot %d at the scan's clock %.3f s (frame %.4f s): the front at %.2f m; links with both points drawn %d of %d, with one point drawn and the other not %d; lit pixels %lld, of them off every link with both points drawn %lld; pixels only on links still waiting %lld, lit %lld"),
					I, Shot.Clock, Shot.Dt, G.Case.Speed * Shot.Clock / 100.f, Drawn, Segs.Num(), Here, Lit, LitOutside, WaitingOnly, WaitingLit));
			}
			Check(bLinks && bNormals && Measured >= 2 && Straddling > 0 && bNone, FString::Printf(TEXT("1: no pixel of a line is lit before both its points are: on %d shots the part past the front of every link whose two points are not both drawn is dark, and nothing past the front is lit (the points at their least size, a front at 3 m a second; %d links with one point drawn and the other not)"),
				Measured, Straddling));
			return 0.f;
		}));

		// --- 1: behind the pause menu the front stands still ---
		S.Add(Do(TEXT("1 pause: scan"), []()
		{
			LinesOn(false);
			Deterministic(false);
			ULidarScanComponent* L = Lidar();
			G.Case = FCase();
			// Brief 53: 40 m a second, at the latest 0.9 s, set by the test (the settings' front is whole within a few frames).
			G.Case.Speed = 4000.f;
			G.Case.Max = 0.9f;
			L->SetReveal(G.Case.Speed, G.Case.Max);
			L->ClearScans(0.f);
			L->Scan();
			G.Case.Scan = L->GetScanCount() - 1;
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("1 pause: the front a third of the way"), []()
		{
			return Lidar()->GetScanPointAge(G.Case.Scan) >= 0.12f;
		}, 5.f, []()
		{
			Check(StdPC() && StdPC()->PauseGame() && StdPC()->IsPausedByMenu(), TEXT("1: the pause menu opens while the front travels"));
			G.PausedAge = Lidar()->GetScanPointAge(G.Case.Scan);
			return 0.3f;
		}));
		S.Add(Do(TEXT("1 pause: shot A"), []() { RequestShot(); return 0.f; }));
		S.Add(WaitFor(TEXT("1 pause: shot A arrives"), []() { return ShotArrived(); }, 5.f, []() { G.PausedA = G.Incoming; return 0.6f; }));
		S.Add(Do(TEXT("1 pause: shot B"), []() { RequestShot(); return 0.f; }));
		S.Add(WaitFor(TEXT("1 pause: shot B arrives"), []() { return ShotArrived(); }, 5.f, []()
		{
			G.PausedB = G.Incoming;
			int64 Over = 0;
			const int32 Diff = MaxDiff(G.PausedA, G.PausedB, Over);
			Check(Diff <= 3 && FMath::IsNearlyEqual(G.PausedA.Clock, G.PausedB.Clock, 1.0e-6) && G.PausedA.Clock < G.Case.Max,
				FString::Printf(TEXT("1: behind the pause menu the front stands still: two shots 0.6 s apart, the same pixels (largest difference %d levels, %lld over 3), the scan's clock %.3f / %.3f s"),
					Diff, Over, G.PausedA.Clock, G.PausedB.Clock));
			StdPC()->ResumeGame();
			return 0.f;
		}));
		S.Add(Do(TEXT("1 pause: the clock goes on from where it was"), []()
		{
			const float Age = Lidar()->GetScanPointAge(G.Case.Scan);
			Check(!StdPC()->IsPausedByMenu() && Age >= G.PausedAge && Age - G.PausedAge < 0.1f,
				FString::Printf(TEXT("1: the menu closed, the scan's clock goes on from where it was (%.3f s at the pause, %.3f s now)"), G.PausedAge, Age));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("1 pause: the front goes on"), []() { return Lidar()->GetScanPointAge(G.Case.Scan) >= 0.28f; }, 5.f, []() { RequestShot(); return 0.f; }));
		S.Add(WaitFor(TEXT("1 pause: shot C arrives"), []() { return ShotArrived(); }, 5.f, []()
		{
			const FFront A = MeasureFront(G.PausedA, G.PausedA, G.Case.Speed, G.Case.Max);
			const FFront C = MeasureFront(G.Incoming, G.Incoming, G.Case.Speed, G.Case.Max);
			Check(C.FarthestLitCm > A.FarthestLitCm + 200.f && C.Lit > A.Lit, FString::Printf(TEXT("1: after the menu the front goes on: the farthest lit point %.2f m at %.3f s, %.2f m at %.3f s"),
				A.FarthestLitCm / 100.f, G.PausedA.Clock, C.FarthestLitCm / 100.f, G.Incoming.Clock));
			return 0.f;
		}));

		// --- 1: off is off (0 0): the scan's first frame holds every point; shot in the frame of the scan and in the next ---
		for (int32 K = 0; K < 2; ++K)
		{
			S.Add(Do(FString::Printf(TEXT("1 off: scan %c"), TEXT('A') + K), [K]()
			{
				LinesOn(false);
				Deterministic(false);
				ULidarScanComponent* L = Lidar();
				G.Case = FCase();
				if (K == 0)
				{
					// Brief 53: 0 set for the session, pushed by the director (scan B: the lidar at 0, 0 directly, as before).
					GetMutableDefault<UTheLastShiftSettings>()->ScanReveal.Seconds = 0.f;
					Director()->ApplyScanReveal();
					G.bOffFromSettings = !L->IsRevealOn();
					GetMutableDefault<UTheLastShiftSettings>()->ScanReveal.Seconds = G.SavedSeconds;
				}
				else
				{
					L->SetReveal(0.f, 0.f);
				}
				L->ClearScans(0.f);
				L->Scan();
				G.Case.Scan = L->GetScanCount() - 1;
				if (K == 0)
				{
					RequestShot();
				}
				return 0.f;
			}));
			if (K == 1)
			{
				S.Add(Do(TEXT("1 off: shot B, the frame after the scan"), []() { RequestShot(); return 0.f; }));
			}
			S.Add(WaitFor(FString::Printf(TEXT("1 off: first shot %c"), TEXT('A') + K), []() { return ShotArrived(); }, 5.f, [K]()
			{
				(K == 0 ? G.FirstA : G.FirstB) = G.Incoming;
				return 1.0f;
			}));
			S.Add(Do(FString::Printf(TEXT("1 off: whole %c"), TEXT('A') + K), []() { RequestShot(); return 0.f; }));
			S.Add(WaitFor(FString::Printf(TEXT("1 off: whole %c arrives"), TEXT('A') + K), []() { return ShotArrived(); }, 5.f, [K]()
			{
				(K == 0 ? G.WholeA : G.WholeB) = G.Incoming;
				return 0.f;
			}));
		}
		S.Add(Do(TEXT("1 off: judge"), []()
		{
			int64 OverA = 0, OverB = 0;
			const int32 DiffA = MaxDiff(G.FirstA, G.WholeA, OverA);
			const int32 DiffB = MaxDiff(G.FirstB, G.WholeB, OverB);
			const int64 LitA = LitIn(G.FirstA, FIntRect(0, 0, G.FirstA.Width, G.FirstA.Height));
			const int64 LitB = LitIn(G.FirstB, FIntRect(0, 0, G.FirstB.Width, G.FirstB.Height));
			const bool bFirstIsA = LitA > 0;
			const FShot& First = bFirstIsA ? G.FirstA : G.FirstB;
			const int32 Diff = bFirstIsA ? DiffA : DiffB;
			Note(FString::Printf(TEXT("1 off NUMBERS the frame of the scan: clock %.3f s, %lld pixels lit, %d levels from the whole scan; the frame after: clock %.3f s, %lld lit, %d levels from its whole scan"),
				G.FirstA.Clock, LitA, DiffA, G.FirstB.Clock, LitB, DiffB));
			Director()->ApplyScanReveal();
			Check((LitA > 0 || LitB > 0) && Diff <= 3 && First.Clock <= 2.0 * First.Dt + 0.001 && G.bOffFromSettings,
				FString::Printf(TEXT("1: off is off (ScanReveal.Seconds 0 for the session: the director pushes 0, 0; it shows the scan whole at once): the scan's first frame with points (%s, the scan's clock %.3f s) holds every point: within %d levels of the whole scan"),
					bFirstIsA ? TEXT("the frame of the scan") : TEXT("the frame after it"), First.Clock, Diff));
			return 0.f;
		}));

		// --- 1: then it is today's scan; what a scan decides; the counts: the same pose, the reveal on and off, lines on ---
		for (int32 K = 0; K < 2; ++K)
		{
			const bool bOn = K == 0;
			// Brief 55: with the wave on, the whole scan a second past the farthest point's time (3.08 s at 40 m a second), off at 3 s as before.
			// Brief 58: the lines grow for ScanOcclusion.LinkSeconds (1.5 s) once both their points are drawn, so the whole scan is
			// shot that long and 0.1 s past the farthest point's time (3.26 s at 50 m a second): a second past it (2.66 s) a far line
			// was still growing (at 40 m a second none happened to lie where it would).
			AddCase(S, bOn ? TEXT("1 today, reveal on") : TEXT("1 today, reveal off"), bOn ? GameSpeed() : 0.f, bOn ? GameMax() : 0.f, {},
				bOn ? -(UTheLastShiftSettings::GetScanOcclusion().LinkSeconds + 0.1f) : 3.0f, false, [bOn]()
			{
				LinesOn(true);
				// Jitter and near thinning off for both: two scans from one pose then sample the same texels.
				Deterministic(true);
				(void)bOn;
			});
			S.Add(Do(bOn ? TEXT("1 today, reveal on: counts") : TEXT("1 today, reveal off: counts"), [bOn]()
			{
				const ULidarScanComponent* L = Lidar();
				(bOn ? G.TodayOn : G.TodayOff) = G.Case.Whole;
				(bOn ? G.StatsOn : G.StatsOff) = SlotOf(G.Case.Scan);
				(bOn ? G.LinksOn : G.LinksOff) = L->GetLastLinkStats();
				(bOn ? G.InjOn : G.InjOff) = L->GetLastInjectionStats();
				return 0.f;
			}));
		}
		S.Add(Do(TEXT("1 today: judge"), []()
		{
			Deterministic(false);
			int64 Over = 0;
			const int32 Diff = MaxDiff(G.TodayOn, G.TodayOff, Over);
			Check(Diff <= 3, FString::Printf(TEXT("1: then it is today's scan: 3 s after the scan (the front passed, the lines grown in both) the shot and the same scan fired from the same pose with the reveal off differ by at most %d levels (3 allowed; %lld pixels over 3)"),
				Diff, Over));
			const FLidarScanSlotStats& A = G.StatsOn;
			const FLidarScanSlotStats& B = G.StatsOff;
			Check(A.CapturedParticles == B.CapturedParticles && A.InjectedParticles == B.InjectedParticles && A.LineParticles == B.LineParticles && A.CapturedParticles > 0 && A.LineParticles > 0,
				FString::Printf(TEXT("1: off is off: the counts alive, reveal on / off: points %d / %d, injected %d / %d, lines %d / %d"),
					A.CapturedParticles, B.CapturedParticles, A.InjectedParticles, B.InjectedParticles, A.LineParticles, B.LineParticles));
			const FLidarLinkStats& LA = G.LinksOn;
			const FLidarLinkStats& LB = G.LinksOff;
			const FLidarInjectionStats& IA = G.InjOn;
			const FLidarInjectionStats& IB = G.InjOff;
			Check(LA.Points == LB.Points && LA.Links == LB.Links && LA.Dropped == LB.Dropped && LA.MaxDegree == LB.MaxDegree && !LA.bRejected && !LB.bRejected
				&& IA.Gathered == IB.Gathered && IA.OutsideCoverage == IB.OutsideCoverage && IA.OverCap == IB.OverCap && IA.Uploaded == IB.Uploaded && IA.BehindCapturedDepth == IB.BehindCapturedDepth,
				FString::Printf(TEXT("1: what a scan decides is unchanged, reveal on / off: captured %d / %d, links %d / %d (dropped %d / %d, most on one point %d / %d), injected gathered %d / %d, outside the coverage %d / %d, over the cap %d / %d, uploaded %d / %d, behind the captured depth %d / %d"),
					LA.Points, LB.Points, LA.Links, LB.Links, LA.Dropped, LB.Dropped, LA.MaxDegree, LB.MaxDegree, IA.Gathered, IB.Gathered, IA.OutsideCoverage, IB.OutsideCoverage,
					IA.OverCap, IB.OverCap, IA.Uploaded, IB.Uploaded, IA.BehindCapturedDepth, IB.BehindCapturedDepth));
			return 0.f;
		}));
		// The fades' clocks: the points' age starts when they are spawned and the transient fades at the scan, whatever the wave.
		for (int32 K = 0; K < 2; ++K)
		{
			const bool bOn = K == 0;
			S.Add(Do(bOn ? TEXT("1 fades: scan, reveal on") : TEXT("1 fades: scan, reveal off"), [bOn]()
			{
				ULidarScanComponent* L = Lidar();
				L->SetReveal(bOn ? GameSpeed() : 0.f, bOn ? GameMax() : 0.f);
				L->ClearScans(0.f);
				(bOn ? G.ScanWorldOn : G.ScanWorldOff) = WorldSeconds();
				L->Scan();
				G.Case.Scan = L->GetScanCount() - 1;
				return 0.f;
			}));
			S.Add(Do(bOn ? TEXT("1 fades: the age, reveal on") : TEXT("1 fades: the age, reveal off"), [bOn]()
			{
				const double Since = WorldSeconds() - (bOn ? G.ScanWorldOn : G.ScanWorldOff);
				(bOn ? G.FirstAgeOn : G.FirstAgeOff) = static_cast<float>(Since - Lidar()->GetScanPointAge(G.Case.Scan));
				return 0.f;
			}));
		}
		S.Add(Do(TEXT("1 fades: judge"), []()
		{
			Check(FMath::Abs(G.FirstAgeOn - G.FirstAgeOff) <= 1.0e-4f && G.FirstAgeOn >= 0.f,
				FString::Printf(TEXT("1: the times at which the scan's fades start are the same, reveal on / off: its points' age starts %.4f / %.4f s after the scan (the age fade's clock; the transient fades count from the scan in both)"),
					G.FirstAgeOn, G.FirstAgeOff));
			return 0.f;
		}));

		// --- 6: the room: a terminal and a residue, four moments of the front and whole ---
		S.Add(Do(TEXT("6 room: the pose"), []()
		{
			if (!G.bRoom)
			{
				return 0.f;
			}
			PlaceResidue(G.RoomResidue);
			StandOn(G.RoomPlayer, G.RoomLook);
			Lidar()->ClearScans(0.f);
			return 0.5f;
		}));
		S.Add(Do(TEXT("6 room: the view's depth"), []()
		{
			if (G.bRoom)
			{
				Lidar()->Scan();
			}
			return 0.2f;
		}));
		S.Add(Do(TEXT("6 room: measured"), []()
		{
			if (G.bRoom)
			{
				BuildDepth();
			}
			return 0.f;
		}));
		AddCase(S, TEXT("6 room"), GameSpeed(), GameMax(), { 0.05f, 0.10f, 0.20f, 0.30f }, 2.5f, true, []()
		{
			LinesOn(true);
			Deterministic(false);
		});
		S.Add(Do(TEXT("6 room: shots"), []()
		{
			if (!G.bRoom)
			{
				Note(TEXT("6: no room pose: no room shots"));
				return 0.f;
			}
			G.bMaskInjected = true;
			for (int32 I = 0; I < G.Case.Shots.Num(); ++I)
			{
				const FFront F = MeasureFront(G.Case.Shots[I], G.Case.Whole, G.Case.Speed, G.Case.Max);
				Note(FString::Printf(TEXT("6 room NUMBERS shot %d: the scan's clock %.3f s, the front at %.2f m, the farthest lit %.2f m, lit beyond the front %lld (the lines grow in this case: no comparison with the whole scan)"),
					I, G.Case.Shots[I].Clock, G.Case.Speed * G.Case.Shots[I].Clock / 100.f, F.FarthestLitCm / 100.f, F.Beyond));
			}
			// Brief 53: no room shots (the front crosses the room within its first frames: the corridor's shots show it).
			StandOn(G.CorridorPlayer, G.CorridorLook);
			PlaceResidue(G.CorridorResidue);
			return 0.f;
		}));

		// --- 1: what the game decides is decided at the scan's instant: the clear sighting, the wave on and off ---
		AddSighting(S, TEXT("1 sighting, wave on"), true);
		AddSighting(S, TEXT("1 sighting, wave off"), false);
		S.Add(Do(TEXT("1 sighting: judge"), []()
		{
			Check(G.bSighted[0] && G.bChecksInFrame[0] && G.SightChecks[0] > 0,
				FString::Printf(TEXT("1: what the game decides is decided at the scan's instant: with the wave on the figure in clear sight was checked in the frame of each of %d scans and the clear sighting was recorded in the frame of scan %d, the scan that completed it"),
					G.SightChecks[0], G.SightScan[0]));
			Check(G.bSighted[1] && G.bChecksInFrame[1] && G.SightChecks[1] > 0,
				FString::Printf(TEXT("1: as with the wave off (checked in the frame of each of %d scans, recorded in the frame of scan %d)"), G.SightChecks[1], G.SightScan[1]));
			UScanDirectorComponent::SetRevealOffForTests(nullptr, false);
			ResumeNow();
			return 0.3f;
		}));

		// --- Nothing new per frame (read from the code, logged for the report) ---
		S.Add(Do(TEXT("1 nothing new per frame"), []()
		{
			Note(TEXT("1: nothing new per frame: the reveal's three values (User.RevealSpeed, User.RevealMaxSeconds, User.LinkSecondsOfScan) are set once per scan in ULidarScanComponent::Scan(); a steady scan's tick pushes what it pushed at 6a0d1f9 (ScanRealAge, SupersededAge, LinkGrowth when it changes, InjectedMotionSeconds for moving injected points, ViewPixelScale and the occluded factor); the reveal reads Particles.Age"));
			return 0.f;
		}));

		GRun.bRunning = true;
		GRun.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickRun), 0.f);
		UE_LOG(LogTheLastShift, Log, TEXT("%s: started (%d steps)."), *GRun.Name, GRun.Steps.Num());
	}

	// =====================================================================================================
	// tls.Scan.Reveal
	// =====================================================================================================

	static void ScanRevealCommand(const TArray<FString>& Args, UWorld* InWorld)
	{
		UWorld* World = ResolveGameWorld(InWorld);
		if (Args.Num() > 0)
		{
			UTheLastShiftSettings* Settings = GetMutableDefault<UTheLastShiftSettings>();
			Settings->ScanReveal.Seconds = FMath::Clamp(FCString::Atof(*Args[0]), 0.f, 10.f);
			// The developer asks to see it: a test run's switch is lifted (logged), and every director pushes the session's values.
			PutSessionValuesBack(TEXT("tls.Scan.Reveal"));
			UScanDirectorComponent::SetRevealOffForTests(nullptr, false);
		}
		const FScanReveal& V = UTheLastShiftSettings::GetScanReveal();
		const UScanDirectorComponent* D = World ? TimeStateDebug::FindPlayerDirector(World) : nullptr;
		const float Range = D ? D->GetRevealRange() : 0.f;
		UE_LOG(LogTheLastShift, Log, TEXT("tls.Scan.Reveal: the scan's wave %s: one front to the scanner's limit (%.0f m, the lidar's MaxRange) in %.2f s, %.1f m a second (from the next scan)%s. Ini ([/Script/TheLastShift.TheLastShiftSettings]): %s; %s."),
			V.IsOn() ? TEXT("on") : TEXT("off"), Range / 100.f, V.Seconds, V.Seconds > 0.f ? Range / V.Seconds / 100.f : 0.f,
			World && UScanDirectorComponent::IsRevealOffForTests(World) ? TEXT(" (switched off for this play session's test run)") : TEXT(""), *IniLine(V), *LidarText(PlayerLidar(World)));
	}
}

static FAutoConsoleCommandWithWorldAndArgs GTlsScanRevealCheckCommand(
	TEXT("tls.ScanRevealCheck"),
	TEXT("tls.ScanRevealCheck: the scan's wave (an area map, PIE): a front from the player outward, done in time, then today's scan, off is off, the residue's, the figure's and the lines' points on the one front, what a scan and the game decide unchanged, the pause menu, the values followed, the one place that switches it off for the tests, the director's clocks and the scan's sound; shots to Saved/Screenshots/Brief53."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld*)
	{
		ScanRevealDebug::StartCheck();
	}));

static FAutoConsoleCommandWithWorldAndArgs GTlsScanRevealCommand(
	TEXT("tls.Scan.Reveal"),
	TEXT("tls.Scan.Reveal [Seconds]: the scan's wave for the session, from the next scan: the time in which its one front reaches the scanner's limit (no argument: logs it with the range, the speed that follows and its ini line; 0: off)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		ScanRevealDebug::ScanRevealCommand(Args, World);
	}));

#endif // !UE_BUILD_SHIPPING
