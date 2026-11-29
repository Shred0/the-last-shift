// SPDX-License-Identifier: MIT

// Brief 54, the engineer's steps and the creaks of the open spaces. tls.StepCheck (an area with an open segment and a closed
// corridor: Area1_Hull; PIE; not with a Quit argument) reads the audio's record and its live values:
//
// - The steps (criterion 2), in a closed corridor: the pawn walked 6.1 m on the floor at its walking speed asks for one step
//   each StepStrideCm (Brief 58: 160 cm, 3 steps; 75 cm and 8 before) within a frame's travel, the steps the stride at the
//   walking speed apart in time within a frame (0.40 s), each pitch and volume inside its spread and not all equal; none standing
//   still for 2 s, in the air (launched, walking), behind the pause menu (input given and the pawn's travel announced) and
//   under a travel screen (the same, through a real travel to the same map, last); while Stopped at StepStoppedVolume of
//   their volume through the low-pass at StepStoppedLowPassHz (the record and the playing component's filter), at the Resume
//   at their own again (walks of two strides and 20 cm, 2 steps; 1.6 m before); values set for the session followed (stride 100 cm, 0.3, 1200 Hz); the slot emptied for the session:
//   asked for, nothing played, nothing failing.
// - The creaks (criterion 3): in an open segment, Normal time, the waits at 1 and 2 s for the session: over 20 s between 9
//   and 21 creaks, each wait inside its bounds (two frames), each from a point between CreakNearM and CreakFarM, each one of
//   the three, not all the same; none in a closed corridor over 10 s; none while Stopped over 10 s, a creak playing at the
//   Stop silent within the fade, the wait standing still; none behind the pause menu, the wait standing still; the layout
//   hash the reference's and the validation at the first seed, before and after a second build of the area (the travel)
//   with the creaks on; the tests' switch on (through the one place, the tls.* hook): a 20 s walk through the open segment
//   asks for no step and no creak.
//
// It puts back the audio's values, the switch as it found it, the entity's threshold, the time state and the pawn. The entity
// is held dormant for the run. Development builds only.

#include "Debug/TlsDebugCommon.h"
#include "Area/AreaGenerator.h"
#include "Area/AreaInfo.h"
#include "Area/AreaTypes.h"
#include "Audio/GameAudioSubsystem.h"
#include "Components/AudioComponent.h"
#include "Components/CapsuleComponent.h"
#include "Containers/Ticker.h"
#include "Debug/TestLidarCharacter.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Entity/Entity.h"
#include "Flow/StdFlowSubsystem.h"
#include "Framework/StdPlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "Run/TheLastShiftSettings.h"
#include "TheLastShift.h"
#include "Time/TimeStateSubsystem.h"

#if !UE_BUILD_SHIPPING

namespace StepCheck
{
	using TimeStateDebug::ResolveGameWorld;

	static const TCHAR* Name() { return TEXT("tls.StepCheck"); }

	struct FStep
	{
		FString Label;
		TFunction<float()> Do;
		TFunction<bool()> Until;
		float Timeout = 0.f;
	};

	struct FWalk
	{
		bool bActive = false;
		FVector Dir = FVector::ForwardVector;
		FVector Start = FVector::ZeroVector;
		float Target = 0.f;
		float Travelled = 0.f;
		float MaxFrameTravel = 0.f;
		FVector Prev = FVector::ZeroVector;
		/** Back and forth along Dir, turning every ReverseSeconds (0: straight on). */
		float ReverseSeconds = 0.f;
		double NextReverseReal = 0.0;
		/** Launched into the air at the start: ends on landing. */
		bool bAir = false;
		int32 AirFrames = 0;
		bool bLanded = false;
	};

	struct FRun
	{
		TArray<FStep> Steps;
		int32 Next = 0;
		int32 Passed = 0;
		int32 Failed = 0;
		double WaitUntilReal = 0.0;
		double ConditionStartReal = -1.0;
		bool bRunning = false;
		FTSTicker::FDelegateHandle Ticker;
		FString Map;

		FGameAudio SavedAudio;
		bool bSavedOff = false;
		TWeakObjectPtr<AEntity> Entity;
		float SavedThreshold = 18.f;
		FVector StartLocation = FVector::ZeroVector;
		FRotator StartRotation = FRotator::ZeroRotator;
		TWeakObjectPtr<UWorld> StartWorld;

		// Poses.
		FVector CorridorStart = FVector::ZeroVector;
		FVector CorridorDir = FVector::ForwardVector;
		float CorridorLength = 0.f;
		FVector OpenPoint = FVector::ZeroVector;
		FVector OpenDir = FVector::ForwardVector;
		FString OpenWhat;

		FWalk Walk;
		/** The record's index at the start of the part under measure; requests seen so far by the sampler. */
		int32 Mark = 0;
		int32 Seen = 0;
		double MarkReal = 0.0;
		TArray<float> StepTravel;
		/** Brief 58: the world's time of the frame each step was asked for. */
		TArray<double> StepTimes;
		int32 AirSteps = 0;
		int32 TransitionSteps = 0;
		int32 TransitionFrames = 0;
		bool bInTransition = false;
		/** The playing step's filter, read when each step is asked for. */
		TArray<TPair<bool, float>> StepFilters;
		TWeakObjectPtr<UAudioComponent> StepBefore;
		float ElapsedHeld = 0.f;
		double StopReal = 0.0;
		int64 Hash1 = 0;
		float LongestFrame = 0.f;
	};

	static FRun GRun;

	static void Check(bool bOk, const FString& What)
	{
		(bOk ? GRun.Passed : GRun.Failed) += 1;
		UE_LOG(LogTheLastShift, Log, TEXT("%s   %s  %s"), Name(), bOk ? TEXT("OK  ") : TEXT("FAIL"), *What);
	}

	static void Note(const FString& What)
	{
		UE_LOG(LogTheLastShift, Log, TEXT("%s   ..  %s"), Name(), *What);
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

	// --- World access ---

	static UWorld* W() { return ResolveGameWorld(nullptr); }
	static APlayerController* PC() { UWorld* World = W(); return World ? World->GetFirstPlayerController() : nullptr; }
	static AStdPlayerController* StdPC() { return Cast<AStdPlayerController>(PC()); }
	static ATestLidarCharacter* Pawn() { const APlayerController* C = PC(); return C ? Cast<ATestLidarCharacter>(C->GetPawn()) : nullptr; }
	static UTimeStateSubsystem* TS() { UWorld* World = W(); return World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr; }
	static UGameAudioSubsystem* Audio() { return UGameAudioSubsystem::Get(W()); }
	static UStdFlowSubsystem* Flow() { const UWorld* World = W(); return World && World->GetGameInstance() ? World->GetGameInstance()->GetSubsystem<UStdFlowSubsystem>() : nullptr; }
	static FGameAudio& MutableAudio() { return GetMutableDefault<UTheLastShiftSettings>()->Audio; }
	static const FGameAudio& Settings() { return UTheLastShiftSettings::Get()->Audio; }
	static bool IsStopped() { const UTimeStateSubsystem* T = TS(); return T && T->IsStopped(); }
	static void StopTime() { if (UTimeStateSubsystem* T = TS(); T && !T->IsStopped()) { T->Stop(); } }
	static void ResumeTime() { if (UTimeStateSubsystem* T = TS(); T && T->IsStopped()) { T->Resume(); } }
	static float FrameMargin() { return 2.f * FMath::Max(GRun.LongestFrame, 1.f / 120.f); }

	static AAreaGenerator* Generator()
	{
		UWorld* World = W();
		for (TActorIterator<AAreaGenerator> It(World); World && It; ++It)
		{
			return *It;
		}
		return nullptr;
	}

	static AEntity* FindEntity()
	{
		UWorld* World = W();
		for (TActorIterator<AEntity> It(World); World && It; ++It)
		{
			return *It;
		}
		return nullptr;
	}

	static TArray<FGameSoundRequest> Since(EGameSound Sound, int32 From)
	{
		TArray<FGameSoundRequest> Out;
		if (const UGameAudioSubsystem* A = Audio())
		{
			for (int32 I = From; I < A->GetRecordEnd(); ++I)
			{
				if (const FGameSoundRequest* R = A->GetRequest(I); R && R->Sound == Sound && !R->bStop)
				{
					Out.Add(*R);
				}
			}
		}
		return Out;
	}

	static void MarkNow()
	{
		GRun.Mark = Audio() ? Audio()->GetRecordEnd() : 0;
		GRun.Seen = GRun.Mark;
		GRun.MarkReal = FPlatformTime::Seconds();
		GRun.StepTravel.Reset();
	GRun.StepTimes.Reset();
		GRun.StepFilters.Reset();
		GRun.AirSteps = 0;
	}

	static void StandOn(const FVector& Floor, const FVector& Dir)
	{
		ACharacter* Character = Pawn();
		if (!Character)
		{
			return;
		}
		const float Half = Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		Character->SetActorLocation(Floor + FVector(0.f, 0.f, Half + 2.f), false, nullptr, ETeleportType::TeleportPhysics);
		Character->GetCharacterMovement()->StopMovementImmediately();
		if (APlayerController* C = PC())
		{
			C->SetControlRotation(Dir.Rotation());
		}
	}

	// --- Poses from the area's plan ---

	static bool StraightAt(const AAreaInfo& Info, float From, float To)
	{
		const FVector Dir = Info.GetRouteDirectionAtDistance(From + 10.f);
		for (float D = From; D <= To; D += 50.f)
		{
			if (FVector::DotProduct(Info.GetRouteDirectionAtDistance(D), Dir) < 0.999f)
			{
				return false;
			}
		}
		return true;
	}

	static bool FindPoses()
	{
		const AAreaInfo* Info = AAreaInfo::Find(W());
		if (!Info)
		{
			return false;
		}
		bool bCorridor = false;
		for (const FAreaSegmentRecord& Seg : Info->Segments)
		{
			if (bCorridor || Seg.Type != EAreaSegmentType::Corridor || Seg.bExitCorridor)
			{
				continue;
			}
			for (float D = Seg.RouteStart + 150.f; D + 950.f <= Seg.RouteEnd - 100.f; D += 100.f)
			{
				int32 S = -1;
				const FVector P = Info->GetRoutePointAtDistance(D, S);
				const int32 Rect = Info->FindFloorRect(P, 5.f);
				const int32 RectEnd = Info->FindFloorRect(Info->GetRoutePointAtDistance(D + 950.f, S), 5.f);
				if (StraightAt(*Info, D, D + 950.f) && Info->FloorRects.IsValidIndex(Rect) && !Info->FloorRects[Rect].bOpen && Info->FloorRects.IsValidIndex(RectEnd)
					&& !Info->FloorRects[RectEnd].bOpen)
				{
					GRun.CorridorStart = P;
					GRun.CorridorDir = Info->GetRouteDirectionAtDistance(D + 10.f).GetSafeNormal2D();
					GRun.CorridorLength = 950.f;
					bCorridor = true;
					break;
				}
			}
		}
		bool bOpen = false;
		for (int32 SegIndex = 0; SegIndex < Info->Segments.Num() && !bOpen; ++SegIndex)
		{
			const FAreaSegmentRecord& Seg = Info->Segments[SegIndex];
			if (Seg.bClosed)
			{
				continue;
			}
			const float Mid = 0.5f * (Seg.RouteStart + Seg.RouteEnd);
			for (float Off = 0.f; Off < 0.5f * (Seg.RouteEnd - Seg.RouteStart) - 400.f && !bOpen; Off += 100.f)
			{
				for (const float D : { Mid + Off, Mid - Off })
				{
					int32 S = -1;
					const FVector P = Info->GetRoutePointAtDistance(D, S);
					bool bAllOpen = StraightAt(*Info, D - 350.f, D + 350.f);
					for (float E = D - 350.f; E <= D + 350.f && bAllOpen; E += 50.f)
					{
						const int32 Rect = Info->FindFloorRect(Info->GetRoutePointAtDistance(E, S), 5.f);
						bAllOpen &= Info->FloorRects.IsValidIndex(Rect) && Info->FloorRects[Rect].bOpen;
					}
					if (bAllOpen)
					{
						GRun.OpenPoint = P;
						GRun.OpenDir = Info->GetRouteDirectionAtDistance(D).GetSafeNormal2D();
						GRun.OpenWhat = FString::Printf(TEXT("segment %d (%s), %.1f m along the route"), SegIndex, LexToString(Seg.Type), D / 100.f);
						bOpen = true;
						break;
					}
				}
			}
		}
		Note(FString::Printf(TEXT("poses: a closed corridor straight for %.1f m from %s along %s (%s); an open segment straight for 7 m round %s along %s: %s"), GRun.CorridorLength / 100.f,
			*GRun.CorridorStart.ToCompactString(), *GRun.CorridorDir.ToCompactString(), bCorridor ? TEXT("found") : TEXT("NOT FOUND"), *GRun.OpenPoint.ToCompactString(),
			*GRun.OpenDir.ToCompactString(), bOpen ? *GRun.OpenWhat : TEXT("NOT FOUND")));
		return bCorridor && bOpen;
	}

	// --- The walk, sampled every frame ---

	static void StartWalk(const FVector& Dir, float Target, float ReverseSeconds = 0.f, bool bAir = false)
	{
		ATestLidarCharacter* P = Pawn();
		FWalk& Walk = GRun.Walk;
		Walk = FWalk();
		if (!P)
		{
			return;
		}
		Walk.bActive = true;
		Walk.Dir = Dir.GetSafeNormal2D();
		Walk.Start = P->GetActorLocation();
		Walk.Prev = Walk.Start;
		Walk.Target = Target;
		Walk.ReverseSeconds = ReverseSeconds;
		Walk.NextReverseReal = FPlatformTime::Seconds() + ReverseSeconds;
		Walk.bAir = bAir;
		if (bAir)
		{
			P->LaunchCharacter(FVector(0.f, 0.f, 450.f), false, true);
		}
	}

	/** The corridor's way with room for Distance from where the pawn stands (forward, else back). */
	/** Brief 58: two of the settings' strides and 20 cm: a walk that asks for 2 steps at any stride (1.6 m at 75 cm before). */
	static float TwoStrides()
	{
		return Settings().GetStepStrideCm() * 2.f + 20.f;
	}

	static FVector CorridorWay(float Distance)
	{
		const ATestLidarCharacter* P = Pawn();
		const float Along = P ? static_cast<float>(FVector::DotProduct(P->GetActorLocation() - GRun.CorridorStart, GRun.CorridorDir)) : 0.f;
		return Along + Distance <= GRun.CorridorLength - 50.f ? GRun.CorridorDir : -GRun.CorridorDir;
	}

	static void StopWalk()
	{
		GRun.Walk.bActive = false;
		if (ATestLidarCharacter* P = Pawn())
		{
			P->GetCharacterMovement()->StopMovementImmediately();
		}
	}

	static void SampleWalk()
	{
		GRun.LongestFrame = FMath::Max(GRun.LongestFrame, static_cast<float>(FMath::Min(FApp::GetDeltaTime(), 0.25)));
		ATestLidarCharacter* P = Pawn();
		FWalk& Walk = GRun.Walk;
		const UStdFlowSubsystem* F = Flow();
		const bool bTransition = F && F->IsTransitioning();
		if (GRun.bInTransition && bTransition)
		{
			++GRun.TransitionFrames;
			if (P)
			{
				// Under the travel screen: the pawn given input and its travel announced, as if walking.
				P->AddMovementInput(GRun.CorridorDir, 1.f);
				P->OnWalked.Broadcast(40.f);
			}
		}
		// The requests since the last frame.
		if (const UGameAudioSubsystem* A = Audio())
		{
			for (int32 I = FMath::Max(GRun.Seen, A->GetRecordOffset()); I < A->GetRecordEnd(); ++I)
			{
				const FGameSoundRequest* R = A->GetRequest(I);
				if (!R || R->Sound != EGameSound::Step || R->bStop)
				{
					continue;
				}
				GRun.StepTravel.Add(Walk.Travelled);
				GRun.StepTimes.Add(P && P->GetWorld() ? P->GetWorld()->GetTimeSeconds() : 0.0);
				const UAudioComponent* C = A->GetLastStepComponent();
				GRun.StepFilters.Add(TPair<bool, float>(C && C->bEnableLowPassFilter, C ? C->LowPassFilterFrequency : 0.f));
				GRun.AirSteps += P && P->GetCharacterMovement()->IsFalling() ? 1 : 0;
				GRun.TransitionSteps += bTransition ? 1 : 0;
			}
			GRun.Seen = A->GetRecordEnd();
		}
		if (!Walk.bActive || !P)
		{
			return;
		}
		const FVector Now = P->GetActorLocation();
		Walk.MaxFrameTravel = FMath::Max(Walk.MaxFrameTravel, static_cast<float>(FVector::Dist2D(Now, Walk.Prev)));
		Walk.Prev = Now;
		Walk.Travelled = static_cast<float>(FVector::Dist2D(Now, Walk.Start));
		const UCharacterMovementComponent* M = P->GetCharacterMovement();
		if (Walk.bAir)
		{
			Walk.AirFrames += M->IsFalling() ? 1 : 0;
			if (Walk.AirFrames > 3 && M->IsMovingOnGround())
			{
				Walk.bLanded = true;
				StopWalk();
				return;
			}
		}
		if (Walk.ReverseSeconds > 0.f && FPlatformTime::Seconds() >= Walk.NextReverseReal)
		{
			Walk.Dir = -Walk.Dir;
			Walk.NextReverseReal = FPlatformTime::Seconds() + Walk.ReverseSeconds;
		}
		if (Walk.Target > 0.f && Walk.Travelled >= Walk.Target)
		{
			StopWalk();
			return;
		}
		P->AddMovementInput(Walk.Dir, 1.f);
	}

	// --- The runner ---

	static void Finish(const TCHAR* Why)
	{
		GRun.bRunning = false;
		StopWalk();
		GRun.bInTransition = false;
		MutableAudio() = GRun.SavedAudio;
		if (UGameAudioSubsystem* A = Audio())
		{
			A->SetStepsAndCreaksOff(GRun.bSavedOff, TEXT("tls.StepCheck ends: the switch as it found it"));
		}
		if (StdPC() && StdPC()->IsPausedByMenu())
		{
			StdPC()->ResumeGame();
		}
		ResumeTime();
		if (AEntity* E = GRun.Entity.Get())
		{
			E->AwakenThresholdSeconds = GRun.SavedThreshold;
		}
		if (ATestLidarCharacter* P = Pawn(); P && W() == GRun.StartWorld.Get())
		{
			P->SetActorLocation(GRun.StartLocation, false, nullptr, ETeleportType::TeleportPhysics);
			if (APlayerController* C = PC())
			{
				C->SetControlRotation(GRun.StartRotation);
			}
		}
		UE_LOG(LogTheLastShift, Log, TEXT("%s summary (%s, %s): %d checks passed, %d failed%s."), Name(), *GRun.Map,
			GRun.Failed == 0 && GRun.Next >= GRun.Steps.Num() ? TEXT("PASS") : TEXT("FAIL"), GRun.Passed, GRun.Failed, Why);
	}

	static bool TickRun(float)
	{
		if (!GRun.bRunning)
		{
			GRun.Ticker.Reset();
			return false;
		}
		SampleWalk();
		const double Now = FPlatformTime::Seconds();
		if (Now < GRun.WaitUntilReal)
		{
			return true;
		}
		if (GRun.Next >= GRun.Steps.Num())
		{
			Finish(TEXT(""));
			GRun.Ticker.Reset();
			return false;
		}
		const FStep Step = GRun.Steps[GRun.Next];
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
			if (!bMet)
			{
				Check(false, FString::Printf(TEXT("%s (TIMEOUT after %.1f s)"), *Step.Label, Now - GRun.ConditionStartReal));
				GRun.ConditionStartReal = -1.0;
				Finish(*FString::Printf(TEXT(", aborted at step '%s'"), *Step.Label));
				GRun.Ticker.Reset();
				return false;
			}
			GRun.ConditionStartReal = -1.0;
		}
		++GRun.Next;
		const float Delay = Step.Do ? Step.Do() : 0.f;
		if (Delay < 0.f)
		{
			Finish(*FString::Printf(TEXT(", aborted at step '%s'"), *Step.Label));
			GRun.Ticker.Reset();
			return false;
		}
		GRun.WaitUntilReal = FPlatformTime::Seconds() + Delay;
		return true;
	}

	// --- Criterion 2: the steps ---

	static void CheckSpread(const FString& Label, const TArray<FGameSoundRequest>& Steps, float VolumeBase, float LowPassHz)
	{
		const FGameAudio& A = Settings();
		const float PS = A.GetStepPitchSpread(), VS = A.GetStepVolumeSpread();
		bool bInside = Steps.Num() > 0;
		TSet<int32> Pitches, Volumes;
		FString List;
		for (const FGameSoundRequest& R : Steps)
		{
			bInside &= R.Pitch >= 1.f - PS - 1.e-4f && R.Pitch <= 1.f + PS + 1.e-4f && R.Volume >= VolumeBase * (1.f - VS) - 1.e-4f && R.Volume <= VolumeBase * (1.f + VS) + 1.e-4f
				&& FMath::IsNearlyEqual(R.LowPassHz, LowPassHz, 0.5f) && !R.bInWorld;
			Pitches.Add(FMath::RoundToInt(R.Pitch * 10000.f));
			Volumes.Add(FMath::RoundToInt(R.Volume * 10000.f));
			List += FString::Printf(TEXT("%s%.3f/%.3f/%.0f"), List.IsEmpty() ? TEXT("") : TEXT(" "), R.Pitch, R.Volume, R.LowPassHz);
		}
		Check(bInside, FString::Printf(TEXT("%s: every step the suit's, its pitch within 1 +- %.2f, its volume within %.3f x (1 +- %.2f), its low-pass %.0f Hz (pitch/volume/low-pass: %s)"), *Label, PS,
			VolumeBase, VS, LowPassHz, *List));
		if (Steps.Num() > 1)
		{
			Check(Pitches.Num() > 1 && Volumes.Num() > 1, FString::Printf(TEXT("%s: not all equal (%d pitches and %d volumes among %d steps)"), *Label, Pitches.Num(), Volumes.Num(), Steps.Num()));
		}
	}

	static void CheckFilters(const FString& Label, bool bOn, float Hz)
	{
		bool bOk = GRun.StepFilters.Num() > 0;
		FString List;
		for (const TPair<bool, float>& F : GRun.StepFilters)
		{
			bOk &= F.Key == bOn && (!bOn || FMath::IsNearlyEqual(F.Value, Hz, 0.5f));
			List += FString::Printf(TEXT("%s%s %.0f Hz"), List.IsEmpty() ? TEXT("") : TEXT(", "), F.Key ? TEXT("on") : TEXT("off"), F.Value);
		}
		Check(bOk, FString::Printf(TEXT("%s: the playing step's own filter %s (%s)"), *Label, bOn ? *FString::Printf(TEXT("on at %.0f Hz"), Hz) : TEXT("off"), *List));
	}

	static void AddSteps(TArray<FStep>& S)
	{
		S.Add(Do(TEXT("2 walk: the closed corridor"), []()
		{
			ResumeTime();
			StandOn(GRun.CorridorStart, GRun.CorridorDir);
			return 0.6f;
		}));
		S.Add(Do(TEXT("2 walk: 6.1 m on the floor"), []()
		{
			MarkNow();
			StartWalk(GRun.CorridorDir, 610.f);
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("2 walk: the walk ends"), []() { return !GRun.Walk.bActive; }, 15.f, []()
		{
			const FGameAudio& A = Settings();
			const TArray<FGameSoundRequest> Steps = Since(EGameSound::Step, GRun.Mark);
			const float Stride = A.GetStepStrideCm();
			const float Margin = GRun.Walk.MaxFrameTravel + 1.f;
			bool bPlaced = GRun.StepTravel.Num() == Steps.Num();
			FString Where;
			for (int32 K = 0; K < GRun.StepTravel.Num(); ++K)
			{
				bPlaced &= FMath::Abs(GRun.StepTravel[K] - Stride * (K + 1)) <= Margin;
				Where += FString::Printf(TEXT("%s%.1f"), Where.IsEmpty() ? TEXT("") : TEXT(" "), GRun.StepTravel[K]);
			}
			const ATestLidarCharacter* P = Pawn();
			const float Speed = P ? P->GetCharacterMovement()->MaxWalkSpeed : 0.f;
			Note(FString::Printf(TEXT("WALK the pawn's walking speed %.0f cm/s: %.2f steps a second at the stride %.0f cm; the walk %.1f cm, the largest frame's travel %.1f cm"), Speed,
				Speed / Stride, Stride, GRun.Walk.Travelled, GRun.Walk.MaxFrameTravel));
			// Brief 58: the count follows the settings' stride (8 at 75 cm before; 3 at 160 cm), and the steps' spacing in time
			// is the stride at the walking speed (0.40 s at 160 cm and 400 cm/s) within a frame.
			const int32 Expected = FMath::FloorToInt(GRun.Walk.Travelled / Stride);
			Check(Steps.Num() == Expected && Expected >= 3, FString::Printf(TEXT("2 walk: %.1f m walked on the floor at the walking speed asks for %d steps at the stride %.0f cm (%d)"),
				GRun.Walk.Travelled / 100.f, Expected, Stride, Steps.Num()));
			Check(bPlaced, FString::Printf(TEXT("2 walk: one step each %.0f cm within a frame's travel (%.1f cm): at %s cm"), Stride, Margin, *Where));
			const double Spacing = Speed > 0.f ? Stride / Speed : 0.0;
			const double FrameTime = Speed > 0.f ? (GRun.Walk.MaxFrameTravel + 1.f) / Speed : 0.0;
			bool bSpaced = GRun.StepTimes.Num() >= 2 && Spacing > 0.0;
			FString Gaps;
			for (int32 K = 1; K < GRun.StepTimes.Num(); ++K)
			{
				const double Gap = GRun.StepTimes[K] - GRun.StepTimes[K - 1];
				bSpaced &= FMath::Abs(Gap - Spacing) <= FrameTime + 0.002;
				Gaps += FString::Printf(TEXT("%s%.3f"), Gaps.IsEmpty() ? TEXT("") : TEXT(" "), Gap);
			}
			Check(bSpaced, FString::Printf(TEXT("2 walk: the steps %.3f s apart at the walking speed (the stride over %.0f cm/s) within a frame (%.3f s): %s s"), Spacing, Speed, FrameTime, *Gaps));
			CheckSpread(TEXT("2 walk"), Steps, A.GetVolume(EGameSound::Step), 0.f);
			return 0.f;
		}));
		S.Add(Do(TEXT("2 still: 2 s standing still"), []() { MarkNow(); return 2.f; }));
		S.Add(Do(TEXT("2 still: check"), []()
		{
			Check(Since(EGameSound::Step, GRun.Mark).Num() == 0, FString::Printf(TEXT("2 still: standing still for 2 s asks for no step (%d)"), Since(EGameSound::Step, GRun.Mark).Num()));
			return 0.f;
		}));
		S.Add(Do(TEXT("2 air: launched, walking"), []()
		{
			MarkNow();
			StartWalk(CorridorWay(400.f), 0.f, 0.f, true);
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("2 air: landed"), []() { return !GRun.Walk.bActive; }, 5.f, []()
		{
			Check(GRun.Walk.AirFrames > 5 && GRun.AirSteps == 0, FString::Printf(TEXT("2 air: %d frames in the air walking ask for no step (%d asked in the air)"), GRun.Walk.AirFrames, GRun.AirSteps));
			return 0.5f;
		}));
		S.Add(Do(TEXT("2 menu: the pause menu"), []()
		{
			MarkNow();
			Check(StdPC() && StdPC()->PauseGame(), TEXT("2 menu: the pause menu opens"));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("2 menu: 1 s behind it, input and travel announced"), []()
		{
			if (ATestLidarCharacter* P = Pawn())
			{
				P->AddMovementInput(GRun.CorridorDir, 1.f);
				P->OnWalked.Broadcast(40.f);
			}
			return FPlatformTime::Seconds() - GRun.MarkReal >= 1.0;
		}, 3.f, []()
		{
			const int32 N = Since(EGameSound::Step, GRun.Mark).Num();
			Check(StdPC() && StdPC()->IsPausedByMenu() && N == 0, FString::Printf(TEXT("2 menu: behind the pause menu, the pawn given input and 40 cm announced every frame for 1 s, no step (%d)"), N));
			Check(StdPC() && StdPC()->ResumeGame(), TEXT("2 menu: the pause menu closes"));
			return 0.5f;
		}));
		S.Add(Do(TEXT("2 stopped: Stop, then walk two strides and 20 cm"), []()
		{
			StopTime();
			MarkNow();
			StartWalk(CorridorWay(TwoStrides()), TwoStrides());
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("2 stopped: the walk ends"), []() { return !GRun.Walk.bActive; }, 6.f, []()
		{
			const FGameAudio& A = Settings();
			const TArray<FGameSoundRequest> Steps = Since(EGameSound::Step, GRun.Mark);
			Check(IsStopped() && Steps.Num() == 2, FString::Printf(TEXT("2 stopped: %.1f m walked while Stopped asks for 2 steps (%d)"), TwoStrides() / 100.f, Steps.Num()));
			CheckSpread(TEXT("2 stopped"), Steps, A.GetVolume(EGameSound::Step) * A.GetStepStoppedVolume(), A.GetStepStoppedLowPassHz());
			CheckFilters(TEXT("2 stopped"), true, A.GetStepStoppedLowPassHz());
			ResumeTime();
			return 0.5f;
		}));
		S.Add(Do(TEXT("2 resumed: walk two strides and 20 cm"), []()
		{
			MarkNow();
			StartWalk(CorridorWay(TwoStrides()), TwoStrides());
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("2 resumed: the walk ends"), []() { return !GRun.Walk.bActive; }, 6.f, []()
		{
			const FGameAudio& A = Settings();
			const TArray<FGameSoundRequest> Steps = Since(EGameSound::Step, GRun.Mark);
			Check(!IsStopped() && Steps.Num() == 2, FString::Printf(TEXT("2 resumed: after the Resume %.1f m asks for 2 steps (%d)"), TwoStrides() / 100.f, Steps.Num()));
			CheckSpread(TEXT("2 resumed"), Steps, A.GetVolume(EGameSound::Step), 0.f);
			CheckFilters(TEXT("2 resumed"), false, 0.f);
			return 0.f;
		}));
		S.Add(Do(TEXT("2 session values: stride 100, 0.3, 1200 Hz"), []()
		{
			GEngine->Exec(W(), TEXT("tls.Audio.Set StepStride 100"));
			GEngine->Exec(W(), TEXT("tls.Audio.Set StepStoppedVolume 0.3"));
			GEngine->Exec(W(), TEXT("tls.Audio.Set StepLowPassHz 1200"));
			StopTime();
			MarkNow();
			StartWalk(CorridorWay(210.f), 210.f);
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("2 session values: the walk ends"), []() { return !GRun.Walk.bActive; }, 6.f, []()
		{
			const FGameAudio& A = Settings();
			const TArray<FGameSoundRequest> Steps = Since(EGameSound::Step, GRun.Mark);
			bool bPlaced = GRun.StepTravel.Num() == Steps.Num();
			for (int32 K = 0; K < GRun.StepTravel.Num(); ++K)
			{
				bPlaced &= FMath::Abs(GRun.StepTravel[K] - 100.f * (K + 1)) <= GRun.Walk.MaxFrameTravel + 1.f;
			}
			Check(Steps.Num() == 2 && bPlaced && FMath::IsNearlyEqual(A.GetStepStrideCm(), 100.f),
				FString::Printf(TEXT("2 session values: the stride set to 100 cm for the session: 2.1 m asks for 2 steps (%d), one each 100 cm"), Steps.Num()));
			CheckSpread(TEXT("2 session values"), Steps, A.GetVolume(EGameSound::Step) * 0.3f, 1200.f);
			CheckFilters(TEXT("2 session values"), true, 1200.f);
			ResumeTime();
			FGameAudio& M = MutableAudio();
			M.StepStrideCm = GRun.SavedAudio.StepStrideCm;
			M.StepStoppedVolume = GRun.SavedAudio.StepStoppedVolume;
			M.StepStoppedLowPassHz = GRun.SavedAudio.StepStoppedLowPassHz;
			return 0.5f;
		}));
		S.Add(Do(TEXT("2 empty: the slot emptied for the session"), []()
		{
			GEngine->Exec(W(), TEXT("tls.Audio.Set Step Empty"));
			GRun.StepBefore = Audio() ? Audio()->GetLastStepComponent() : nullptr;
			MarkNow();
			StartWalk(CorridorWay(TwoStrides()), TwoStrides());
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("2 empty: the walk ends"), []() { return !GRun.Walk.bActive; }, 6.f, []()
		{
			const TArray<FGameSoundRequest> Steps = Since(EGameSound::Step, GRun.Mark);
			bool bEmpty = Steps.Num() == 2;
			for (const FGameSoundRequest& R : Steps)
			{
				bEmpty &= !R.bHadSound;
			}
			Check(bEmpty && Audio() && Audio()->GetLastStepComponent() == GRun.StepBefore.Get(),
				FString::Printf(TEXT("2 empty: with the slot empty the 2 steps are asked for (%d) and nothing plays (no new component), nothing fails"), Steps.Num()));
			MutableAudio().Step = GRun.SavedAudio.Step;
			return 0.f;
		}));
	}

	// --- Criterion 3: the creaks ---

	static void AddCreaks(TArray<FStep>& S)
	{
		S.Add(Do(TEXT("3 open: the waits 1 and 2 s for the session, into the open segment"), []()
		{
			StopWalk();
			GEngine->Exec(W(), TEXT("tls.Audio.Set CreakMin 1"));
			GEngine->Exec(W(), TEXT("tls.Audio.Set CreakMax 2"));
			// From a closed corridor into the open segment: entering it starts the wait again (with the session's bounds).
			StandOn(GRun.CorridorStart, GRun.CorridorDir);
			return 0.5f;
		}));
		S.Add(Do(TEXT("3 open: 20 s in Normal time"), []()
		{
			StandOn(GRun.OpenPoint, GRun.OpenDir);
			MarkNow();
			return 20.f;
		}));
		S.Add(Do(TEXT("3 open: check"), []()
		{
			const FGameAudio& A = Settings();
			const TArray<FGameSoundRequest> Creaks = Since(EGameSound::Creak, GRun.Mark);
			const ATestLidarCharacter* P = Pawn();
			const FVector At = P ? P->GetActorLocation() : FVector::ZeroVector;
			Check(Audio() && Audio()->IsInOpenSegment(), FString::Printf(TEXT("3 open: the audio reads the pawn in an open segment (%s)"), *GRun.OpenWhat));
			Check(Creaks.Num() >= 9 && Creaks.Num() <= 21, FString::Printf(TEXT("3 open: over 20 s with the waits 1 to 2 s, %d creaks asked for (9 to 21)"), Creaks.Num()));
			const float Margin = FrameMargin();
			bool bWaits = Creaks.Num() > 0;
			bool bPlaces = Creaks.Num() > 0;
			bool bKinds = Creaks.Num() > 0;
			TSet<int32> Variants;
			FString Waits, Places;
			double Prev = GRun.MarkReal;
			for (const FGameSoundRequest& R : Creaks)
			{
				const double Wait = R.RealSeconds - Prev;
				Prev = R.RealSeconds;
				// The first wait is counted from the entry, which the audio reads in its next frame.
				bWaits &= Wait >= A.GetCreakMinSeconds() - Margin && Wait <= A.GetCreakMaxSeconds() + Margin;
				const float D = static_cast<float>(FVector::Dist(R.Location, At));
				bPlaces &= R.bInWorld && D >= A.GetCreakNearCm() - 1.f && D <= A.GetCreakFarCm() + 1.f;
				bKinds &= R.Variant >= 0 && R.Variant < 3 && R.bHadSound && FMath::IsNearlyEqual(R.Volume, A.GetCreakVolume())
					&& FMath::Abs(R.Pitch - 1.f) <= A.GetCreakPitchSpread() + 1.e-4f;
				Variants.Add(R.Variant);
				Waits += FString::Printf(TEXT("%s%.2f"), Waits.IsEmpty() ? TEXT("") : TEXT(" "), Wait);
				Places += FString::Printf(TEXT("%s%.1f m (%d, z %+.0f)"), Places.IsEmpty() ? TEXT("") : TEXT(", "), D / 100.f, R.Variant + 1, R.Location.Z - At.Z);
			}
			Check(bWaits, FString::Printf(TEXT("3 open: each wait between %.1f and %.1f s (two frames, %.3f s): %s"), A.GetCreakMinSeconds(), A.GetCreakMaxSeconds(), Margin, *Waits));
			Check(bPlaces, FString::Printf(TEXT("3 open: each from a point between %.0f and %.0f m from the pawn: %s"), A.GetCreakNearCm() / 100.f, A.GetCreakFarCm() / 100.f, *Places));
			Check(bKinds && Variants.Num() >= 2, FString::Printf(TEXT("3 open: each one of the three at the creaks' volume %.2f and a pitch within 1 +- %.2f, not all the same one (%d kinds)"),
				A.GetCreakVolume(), A.GetCreakPitchSpread(), Variants.Num()));
			return 0.f;
		}));
		S.Add(Do(TEXT("3 closed: 10 s in the closed corridor"), []()
		{
			StandOn(GRun.CorridorStart, GRun.CorridorDir);
			return 0.3f;
		}));
		S.Add(Do(TEXT("3 closed: mark"), []() { MarkNow(); return 10.f; }));
		S.Add(Do(TEXT("3 closed: check"), []()
		{
			const int32 N = Since(EGameSound::Creak, GRun.Mark).Num();
			Check(N == 0 && Audio() && !Audio()->IsInOpenSegment(), FString::Printf(TEXT("3 closed: in a closed corridor over 10 s no creak (%d)"), N));
			StandOn(GRun.OpenPoint, GRun.OpenDir);
			MarkNow();
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("3 stopped: a creak playing"), []() { return Since(EGameSound::Creak, GRun.Mark).Num() > 0 && Audio() && Audio()->GetCreaksPlaying() > 0; }, 5.f, []()
		{
			StopTime();
			GRun.StopReal = FPlatformTime::Seconds();
			return Settings().GetMotionFadeOutSeconds() + FrameMargin();
		}));
		S.Add(Do(TEXT("3 stopped: within the fade"), []()
		{
			Check(IsStopped() && Audio() && Audio()->GetCreaksPlaying() == 0, FString::Printf(TEXT("3 stopped: %.3f s after the Stop (the fade %.2f s and two frames) the creak playing at the Stop is silent (%d playing)"),
				FPlatformTime::Seconds() - GRun.StopReal, Settings().GetMotionFadeOutSeconds(), Audio() ? Audio()->GetCreaksPlaying() : -1));
			GRun.ElapsedHeld = Audio() ? Audio()->GetCreakElapsedSeconds() : -1.f;
			MarkNow();
			return 10.f;
		}));
		S.Add(Do(TEXT("3 stopped: 10 s later"), []()
		{
			const int32 N = Since(EGameSound::Creak, GRun.Mark).Num();
			const float E = Audio() ? Audio()->GetCreakElapsedSeconds() : -2.f;
			Check(IsStopped() && N == 0 && Audio() && Audio()->GetCreaksPlaying() == 0, FString::Printf(TEXT("3 stopped: while Stopped over 10 s no creak (%d), none taken up again"), N));
			Check(FMath::IsNearlyEqual(E, GRun.ElapsedHeld, 1.e-4f), FString::Printf(TEXT("3 stopped: the wait stood still (%.3f -> %.3f s of %.3f)"), GRun.ElapsedHeld, E,
				Audio() ? Audio()->GetCreakWaitSeconds() : -1.f));
			ResumeTime();
			return 0.3f;
		}));
		S.Add(Do(TEXT("3 menu: the pause menu for 3 s"), []()
		{
			Check(StdPC() && StdPC()->PauseGame(), TEXT("3 menu: the pause menu opens"));
			GRun.ElapsedHeld = Audio() ? Audio()->GetCreakElapsedSeconds() : -1.f;
			MarkNow();
			return 3.f;
		}));
		S.Add(Do(TEXT("3 menu: check"), []()
		{
			const int32 N = Since(EGameSound::Creak, GRun.Mark).Num();
			const float E = Audio() ? Audio()->GetCreakElapsedSeconds() : -2.f;
			Check(N == 0 && FMath::IsNearlyEqual(E, GRun.ElapsedHeld, 1.e-4f), FString::Printf(TEXT("3 menu: behind the pause menu over 3 s no creak (%d), the wait stood still (%.3f -> %.3f s)"), N,
				GRun.ElapsedHeld, E));
			Check(StdPC() && StdPC()->ResumeGame(), TEXT("3 menu: the pause menu closes"));
			return 0.3f;
		}));
		S.Add(Do(TEXT("3 plan: the first build"), []()
		{
			const AAreaGenerator* G = Generator();
			GRun.Hash1 = G ? G->GetLayoutHash() : 0;
			Check(G && G->GetLayoutHash() == static_cast<int64>(0x7f1032152054f0a3ull) && G->bLastValidationPassed && G->LastSeedsTried == 1,
				FString::Printf(TEXT("3 plan: the layout hash %016llx (reference 7f1032152054f0a3), the validation %s at the first seed (seeds tried %d)"),
					G ? static_cast<uint64>(G->GetLayoutHash()) : 0ull, G && G->bLastValidationPassed ? TEXT("passed") : TEXT("FAILED"), G ? G->LastSeedsTried : -1));
			return 0.f;
		}));
		// The tests' switch, through the one place: a tls.* command that is not exempt.
		S.Add(Do(TEXT("3 switch: a test's command, then 20 s walking in the open segment"), []()
		{
			GEngine->Exec(W(), TEXT("tls.Look.Print"));
			Check(Audio() && Audio()->AreStepsAndCreaksOff(), TEXT("3 switch: a tls.* command that is not exempt (tls.Look.Print) switches the steps and the creaks off through the hook"));
			StandOn(GRun.OpenPoint, GRun.OpenDir);
			MarkNow();
			// Back and forth over 3 m along the open segment's straight route.
			const ATestLidarCharacter* P = Pawn();
			StartWalk(GRun.OpenDir, 0.f, P ? 300.f / FMath::Max(P->GetCharacterMovement()->MaxWalkSpeed, 100.f) : 1.f);
			return 20.f;
		}));
		S.Add(Do(TEXT("3 switch: check"), []()
		{
			StopWalk();
			const int32 Steps = Since(EGameSound::Step, GRun.Mark).Num();
			const int32 Creaks = Since(EGameSound::Creak, GRun.Mark).Num();
			Check(Steps == 0 && Creaks == 0 && GRun.Walk.MaxFrameTravel > 0.5f,
				FString::Printf(TEXT("3 switch: with the test's switch on a 20 s walk through the open segment asks for no step (%d) and no creak (%d)"), Steps, Creaks));
			GEngine->Exec(W(), TEXT("tls.Audio.Live 1"));
			Check(Audio() && !Audio()->AreStepsAndCreaksOff(), TEXT("3 switch: tls.Audio.Live 1 brings them back"));
			return 0.f;
		}));
	}

	// --- Last: a travel screen (criterion 2) and the area's second build (criterion 3) ---

	static void AddTravel(TArray<FStep>& S)
	{
		S.Add(Do(TEXT("2 travel: a travel to the same map, the pawn walking under the travel screen"), []()
		{
			StandOn(GRun.CorridorStart, GRun.CorridorDir);
			UStdFlowSubsystem* F = Flow();
			const FString Package = UWorld::RemovePIEPrefix(W()->GetOutermost()->GetName());
			const FSoftObjectPath Path(Package + TEXT(".") + FPackageName::GetShortName(Package));
			MarkNow();
			GRun.TransitionSteps = 0;
			GRun.TransitionFrames = 0;
			GRun.bInTransition = true;
			const bool bStarted = F && F->TravelToLevel(TSoftObjectPtr<UWorld>(Path));
			Check(bStarted, FString::Printf(TEXT("2 travel: the travel to %s starts"), *Path.ToString()));
			return bStarted ? 0.f : -1.f;
		}));
		S.Add(WaitFor(TEXT("2 travel: the area built again and shown"), []()
		{
			const UStdFlowSubsystem* F = Flow();
			const UWorld* World = W();
			return World && F && !F->IsTransitioning() && World != GRun.StartWorld.Get() && AAreaGenerator::IsAreaReady(World) && Pawn() != nullptr;
		}, 90.f, []()
		{
			GRun.bInTransition = false;
			Check(GRun.TransitionFrames > 5 && GRun.TransitionSteps == 0,
				FString::Printf(TEXT("2 travel: under the travel screen, %d frames with the pawn given input and its travel announced, no step (%d)"), GRun.TransitionFrames, GRun.TransitionSteps));
			const AAreaGenerator* G = Generator();
			Check(G && G->GetLayoutHash() == GRun.Hash1 && G->GetLayoutHash() == static_cast<int64>(0x7f1032152054f0a3ull) && G->bLastValidationPassed && G->LastSeedsTried == 1
				&& Audio() && !Audio()->AreStepsAndCreaksOff(),
				FString::Printf(TEXT("3 plan: the second build of the area with the creaks on gives the same hash %016llx (the first %016llx), the validation %s at the first seed"),
					G ? static_cast<uint64>(G->GetLayoutHash()) : 0ull, static_cast<uint64>(GRun.Hash1), G && G->bLastValidationPassed ? TEXT("passed") : TEXT("FAILED")));
			return 0.f;
		}));
	}

	static void Start()
	{
		if (GRun.bRunning)
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("%s: already running."), Name());
			return;
		}
		GRun = FRun();
		UWorld* World = W();
		ATestLidarCharacter* P = Pawn();
		UGameAudioSubsystem* A = Audio();
		if (!World || !P || !A || !AAreaInfo::Find(World))
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("%s: needs an area map in a play session with the player's pawn (Area1_Hull)."), Name());
			return;
		}
		GRun.Map = UWorld::RemovePIEPrefix(World->GetOutermost()->GetName());
		GRun.StartWorld = World;
		GRun.SavedAudio = Settings();
		GRun.bSavedOff = A->AreStepsAndCreaksOff();
		GRun.StartLocation = P->GetActorLocation();
		GRun.StartRotation = PC()->GetControlRotation();
		TArray<FStep>& S = GRun.Steps;
		S.Add(WaitFor(TEXT("setup: the area ready"), []() { return AAreaGenerator::IsAreaReady(W()); }, 60.f, []()
		{
			UGameAudioSubsystem* Sub = Audio();
			Sub->SetStepsAndCreaksOff(false, TEXT("tls.StepCheck: on for its run"));
			ResumeTime();
			if (AEntity* E = FindEntity())
			{
				GRun.Entity = E;
				GRun.SavedThreshold = E->AwakenThresholdSeconds;
				// Dormant for the run: its Stops are long.
				E->AwakenThresholdSeconds = 100000.f;
			}
			const FGameAudio& Au = Settings();
			Note(FString::Printf(TEXT("===== %s: Step %s at %.2f, stride %.0f cm, pitch +-%.2f, volume +-%.2f, Stopped x%.2f through %.0f Hz; %d creaks at %.2f, %.1f to %.1f s, %.0f to %.0f m, pitch +-%.2f, falloff %.0f cm ====="),
				*GRun.Map, *Au.Step.Sound.GetAssetName(), Au.GetVolume(EGameSound::Step), Au.GetStepStrideCm(), Au.GetStepPitchSpread(), Au.GetStepVolumeSpread(), Au.GetStepStoppedVolume(),
				Au.GetStepStoppedLowPassHz(), Au.Creaks.Num(), Au.GetCreakVolume(), Au.GetCreakMinSeconds(), Au.GetCreakMaxSeconds(), Au.GetCreakNearCm() / 100.f, Au.GetCreakFarCm() / 100.f,
				Au.GetCreakPitchSpread(), Au.GetCreakFalloffCm()));
			const bool bPoses = FindPoses();
			Check(bPoses, TEXT("setup: a closed corridor straight for 9.5 m and an open segment straight for 7 m in the area's plan"));
			return bPoses ? 0.3f : -1.f;
		}));
		AddSteps(S);
		AddCreaks(S);
		AddTravel(S);
		GRun.bRunning = true;
		GRun.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickRun));
		UE_LOG(LogTheLastShift, Log, TEXT("%s: started in %s (%d steps)."), Name(), *GRun.Map, S.Num());
	}

	static FAutoConsoleCommandWithWorldAndArgs GStepCheckCommand(
		TEXT("tls.StepCheck"),
		TEXT("tls.StepCheck (an area with an open segment and a closed corridor: Area1_Hull; PIE): the engineer's steps (stride, spreads, none still, in the air, behind the pause menu or a travel screen, muffled while Stopped, session values, an empty slot) and the creaks of the open spaces (waits, places, kinds, none in a closed corridor, while Stopped or behind the pause menu, the plan's hash and validation, the tests' switch). It ends with a travel to the same map."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>&, UWorld*) { Start(); }));

	static FAutoConsoleCommandWithWorldAndArgs GAudioLiveCommand(
		TEXT("tls.Audio.Live"),
		TEXT("tls.Audio.Live [0|1]: the steps and the creaks for this play session: 1 brings them back after a test's command switched them off (the tls.* hook), 0 switches them off; no argument: logs them."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* InWorld)
		{
			UGameAudioSubsystem* Sub = UGameAudioSubsystem::Get(ResolveGameWorld(InWorld));
			if (!Sub)
			{
				UE_LOG(LogTheLastShift, Warning, TEXT("tls.Audio.Live: no game instance."));
				return;
			}
			if (Args.Num() > 0)
			{
				Sub->SetStepsAndCreaksOff(FCString::Atoi(*Args[0]) == 0, TEXT("tls.Audio.Live"));
			}
			UE_LOG(LogTheLastShift, Log, TEXT("tls.Audio.Live: the steps and the creaks are %s for this play session."), Sub->AreStepsAndCreaksOff() ? TEXT("off") : TEXT("on"));
		}));
}

#endif // !UE_BUILD_SHIPPING
