// SPDX-License-Identifier: MIT

// Debug console commands for the home AI's text channel (Brief 6): tls.Text.Push, tls.Text.Trigger, tls.Text.Say,
// tls.Text.Print, tls.Text.State and tls.TextChannelTest. The battery is set with tls.Home.Set. tls.TextChannelTest
// runs on the core ticker, so it survives map changes, and reads the neutral fixture tables of NarrativeFixture, never
// the rows of Narrative/ (Brief 7). Development builds only. In area 1 it also checks the marks of a colour named in a text
// ({interactable}green{/}): on a channel of its own bound to the HUD's widget, typed character by character, each marked
// text is shot against the same text without marks (shots to Saved/Screenshots/Brief57).

#include "Debug/HomeTestListener.h"
#include "Debug/NarrativeFixture.h"
#include "Debug/TextTestListener.h"
#include "Debug/TlsDebugCommon.h"
#include "Debug/EntityFormTestScope.h"
#include "Area/AreaGenerator.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CapsuleComponent.h"
#include "Components/RichTextBlock.h"
#include "Components/TextBlock.h"
#include "Containers/Ticker.h"
#include "Energy/EnergySubsystem.h"
#include "Energy/PowerTerminal.h"
#include "Engine/DataTable.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Entity/Entity.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Flow/StdFlowSubsystem.h"
#include "Framework/StdPlayerController.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Rendering/SlateRenderer.h"
#include "Run/ArchiveScreenWidget.h"
#include "Run/HomeAIComponent.h"
#include "Run/RunActListWidget.h"
#include "Run/RunSceneSubsystem.h"
#include "Run/RunSubsystem.h"
#include "Run/TextChannelWidget.h"
#include "Run/TheLastShiftSettings.h"
#include "Scan/ScanColorChoice.h"
#include "TextChannel/TextChannelComponent.h"
#include "TextChannel/TextMarks.h"
#include "TheLastShift.h"
#include "Time/HomeStateSubsystem.h"
#include "Time/TimeStateSubsystem.h"
#include "UI/InteractPromptWidget.h"
#include "UI/StdRadialProgress.h"
#include "UI/StdUIStyle.h"
#include "UnrealClient.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SWindow.h"

#if !UE_BUILD_SHIPPING

namespace TextDebug
{
	using TimeStateDebug::ResolveGameWorld;

	// --- World access ---

	static UWorld* W() { return ResolveGameWorld(nullptr); }
	static APlayerController* PC() { UWorld* World = W(); return World ? World->GetFirstPlayerController() : nullptr; }
	static APawn* Pawn() { const APlayerController* C = PC(); return C ? C->GetPawn() : nullptr; }
	static UTimeStateSubsystem* TS() { UWorld* World = W(); return World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr; }
	static UHomeStateSubsystem* Home() { return UHomeStateSubsystem::Get(W()); }
	static URunSubsystem* Run() { return URunSubsystem::Get(W()); }
	static UEnergySubsystem* Energy() { return UEnergySubsystem::Get(W()); }
	static int32 Act() { return URunSubsystem::GetActIndexOf(W()); }
	static UTextChannelComponent* Channel() { const APawn* P = Pawn(); return P ? P->FindComponentByClass<UTextChannelComponent>() : nullptr; }
	static UHomeAIComponent* HomeAI() { const APawn* P = Pawn(); return P ? P->FindComponentByClass<UHomeAIComponent>() : nullptr; }
	static bool IsStopped() { const UTimeStateSubsystem* T = TS(); return T && T->IsStopped(); }

	static UTextChannelComponent* ChannelOf(UWorld* World)
	{
		const APlayerController* C = World ? World->GetFirstPlayerController() : nullptr;
		const APawn* P = C ? C->GetPawn() : nullptr;
		return P ? P->FindComponentByClass<UTextChannelComponent>() : nullptr;
	}

	template <typename T>
	static T* FindWidget(UWorld* World)
	{
		TArray<UUserWidget*> Found;
		if (World)
		{
			UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Found, T::StaticClass(), false);
		}
		return Found.Num() > 0 ? Cast<T>(Found[0]) : nullptr;
	}

	static AEntity* Entity()
	{
		if (UWorld* World = W())
		{
			for (TActorIterator<AEntity> It(World); It; ++It) { return *It; }
		}
		return nullptr;
	}

	static APowerTerminal* Terminal()
	{
		if (UWorld* World = W())
		{
			for (TActorIterator<APowerTerminal> It(World); It; ++It)
			{
				if (It->HasUnpoweredTarget()) { return *It; }
			}
		}
		return nullptr;
	}

	/** The context of a debug push: the home AI's (home time, battery, last Stop), the act's jump size, the battery overridden when given. */
	static FTextChannelContext SampleContext(UWorld* World, TOptional<double> Battery)
	{
		FTextChannelContext Context;
		const APlayerController* C = World ? World->GetFirstPlayerController() : nullptr;
		const APawn* P = C ? C->GetPawn() : nullptr;
		if (const UHomeAIComponent* AI = P ? P->FindComponentByClass<UHomeAIComponent>() : nullptr)
		{
			Context = AI->MakeContext();
		}
		FActTuning Tuning;
		if (UTheLastShiftSettings::Get()->GetActTuning(URunSubsystem::GetActIndexOf(World), Tuning))
		{
			Context.JumpSeconds = Tuning.JumpHomeSeconds;
		}
		if (Battery.IsSet())
		{
			Context.BatteryFraction = FMath::Clamp(Battery.GetValue(), 0.0, 1.0);
		}
		return Context;
	}

	static FString ContextLine(const FTextChannelContext& C)
	{
		return FString::Printf(TEXT("still %.1f s, jump %.0f s, home %.0f s, battery %.4f"), C.StoppedSeconds, C.JumpSeconds, C.HomeSecondsElapsed, C.BatteryFraction);
	}

	static TOptional<double> OptionalBattery(const TArray<FString>& Args, int32 Index)
	{
		return Args.IsValidIndex(Index) ? TOptional<double>(FCString::Atod(*Args[Index])) : TOptional<double>();
	}

	static bool ParseTrigger(const FString& Text, ETextTrigger& Out)
	{
		const UEnum* Enum = StaticEnum<ETextTrigger>();
		const int64 Value = Enum ? Enum->GetValueByNameString(Text, EGetByNameFlags::None) : INDEX_NONE;
		if (Value == INDEX_NONE)
		{
			return false;
		}
		Out = static_cast<ETextTrigger>(Value);
		return true;
	}

	/** Prints a row at every level with Context. */
	static void PrintRow(FName RowName, const FTextChannelContext& Context)
	{
		const UDataTable* Table = UTheLastShiftSettings::Get()->LoadAIMessagesTable();
		const FAIMessageRow* Row = Table ? Table->FindRow<FAIMessageRow>(RowName, TEXT("tls.Text.Print"), false) : nullptr;
		if (!Row)
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("tls.Text.Print: no row '%s' in %s."), *RowName.ToString(), *GetNameSafe(Table));
			return;
		}
		UE_LOG(LogTheLastShift, Display, TEXT("tls.Text.Print %s (%s):"), *RowName.ToString(), *ContextLine(Context));
		for (const ETextDegradation Level : { ETextDegradation::Full, ETextDegradation::NoArticles, ETextDegradation::Abbreviated, ETextDegradation::Scattered, ETextDegradation::Silent })
		{
			const FString Text = UTextChannelComponent::ComposeMessage(*Row, Level, Context);
			UE_LOG(LogTheLastShift, Display, TEXT("  %-11s \"%s\""), LexToString(Level), *Text);
		}
	}

	// --- Warnings of the channel during a test ---

	class FWarningCounter : public FOutputDevice
	{
	public:
		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (Category == LogTextChannel.GetCategoryName() && (Verbosity & ELogVerbosity::VerbosityMask) <= ELogVerbosity::Warning)
			{
				++Count;
				Lines.Add(Message);
			}
		}

		int32 Count = 0;
		TArray<FString> Lines;
	};

	// --- Step runner (core ticker) ---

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
		TStrongObjectPtr<UTlsTextTestListener> Text;
		TStrongObjectPtr<UTlsHomeTestListener> Jumps;
		TSharedPtr<FWarningCounter> Warnings;
		TWeakObjectPtr<UWorld> TravelFrom;
		TWeakObjectPtr<UTextChannelComponent> BoundChannel;
		/** Values kept between steps. */
		int32 SavedStarts = 0;
		int32 SavedJumps = 0;
		float SavedGrazeRadius = 0.f;
		int32 SavedWarnings = 0;
		TMap<FString, double> TypingSeconds;
		TMap<FString, double> TypingRate;
		/** Brief 20: the channel an engineer's row was pushed on before a travel; the engineer's text at a battery. */
		TWeakObjectPtr<UTextChannelComponent> EngineerChannel;
		FString EngineerText;
		/** The marks' part: the message typed on the test's channel, its marked runs and the characters typed; a typing time. */
		FString MarkText;
		TArray<FTextMarkSpan> MarkMarks;
		int32 MarkChars = 0;
		double MarkTypingSeconds = -1.0;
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

	/** Brief 30: this run switched the entity's walls off (EntityWallsTest), to put back at its end. */
	static bool GWallsOff = false;

	static void Finish(const TCHAR* Why)
	{
		// Brief 30: the walls go back to the session's switch.
		if (GWallsOff)
		{
			EntityWallsTest::Restore(TEXT("tls.TextChannelTest"));
			GWallsOff = false;
		}
		if (GRun.Text)
		{
			GRun.Text->Unbind();
			GRun.Text.Reset();
		}
		if (GRun.Jumps)
		{
			GRun.Jumps->Unbind();
			GRun.Jumps.Reset();
		}
		if (GRun.Warnings)
		{
			GLog->RemoveOutputDevice(GRun.Warnings.Get());
			GRun.Warnings.Reset();
		}
		NarrativeFixture::Restore(W());
		GRun.bRunning = false;
		UE_LOG(LogTheLastShift, Log, TEXT("%s summary (%s): %d checks passed, %d failed%s."), *GRun.Name,
			GRun.Failed == 0 && GRun.Next >= GRun.Steps.Num() ? TEXT("PASS") : TEXT("FAIL"), GRun.Passed, GRun.Failed, Why);
	}

	static bool TickRun(float)
	{
		if (!GRun.bRunning)
		{
			return false;
		}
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

	// --- Helpers of the PIE test ---

	static int32 Starts() { return GRun.Text ? GRun.Text->Started.Num() : 0; }
	static FName LastStarted() { return GRun.Text && GRun.Text->Started.Num() > 0 ? GRun.Text->Started.Last() : NAME_None; }

	static int32 StartsOf(const FString& Part)
	{
		int32 N = 0;
		if (GRun.Text)
		{
			for (const FName& Name : GRun.Text->Started)
			{
				N += Name.ToString().Contains(Part) ? 1 : 0;
			}
		}
		return N;
	}

	static void BindChannel()
	{
		UTextChannelComponent* C = Channel();
		if (!GRun.Text)
		{
			GRun.Text.Reset(NewObject<UTlsTextTestListener>());
			GRun.Text->bUseRealClock = true;
		}
		GRun.Text->Bind(C);
	}

	static void StopTime()
	{
		if (UTimeStateSubsystem* T = TS(); T && !T->IsStopped())
		{
			T->Stop();
		}
	}

	static void ResumeTime()
	{
		if (UTimeStateSubsystem* T = TS(); T && T->IsStopped())
		{
			T->Resume(EStopExitReason::Resumed);
		}
	}

	static void Shot(const FString& Name)
	{
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Screenshots"), TEXT("Brief6"), Name + TEXT(".png")));
		FScreenshotRequest::RequestScreenshot(Path, true, false);
		Note(FString::Printf(TEXT("screenshot requested: %s"), *Path));
	}

	static FString Expected(FName RowName, const FTextChannelContext& Context)
	{
		const UDataTable* Table = UTheLastShiftSettings::Get()->LoadAIMessagesTable();
		const FAIMessageRow* Row = Table ? Table->FindRow<FAIMessageRow>(RowName, TEXT("Test"), false) : nullptr;
		const UTextChannelComponent* C = Channel();
		return Row && C ? UTextChannelComponent::ComposeMessage(*Row, C->GetLevelForBattery(Context.BatteryFraction), Context) : FString();
	}

	static float CapsuleHalfHeight()
	{
		const ACharacter* Character = Cast<ACharacter>(Pawn());
		return Character ? Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
	}

	static void PlacePawn(const FVector& FloorLocation, const FVector& LookAt)
	{
		APawn* P = Pawn();
		if (!P)
		{
			return;
		}
		P->SetActorLocation(FloorLocation + FVector(0.f, 0.f, CapsuleHalfHeight() + 2.f), false, nullptr, ETeleportType::TeleportPhysics);
		if (const ACharacter* Character = Cast<ACharacter>(P))
		{
			Character->GetCharacterMovement()->StopMovementImmediately();
		}
		if (APlayerController* Controller = PC())
		{
			Controller->SetControlRotation((LookAt - P->GetPawnViewLocation()).Rotation());
		}
	}

	static FBox2D RectOf(const UWidget* Widget)
	{
		if (!Widget || !Widget->IsVisible())
		{
			return FBox2D(ForceInit);
		}
		const FGeometry& Geometry = Widget->GetCachedGeometry();
		const FVector2D TopLeft = Geometry.GetAbsolutePosition();
		return FBox2D(TopLeft, TopLeft + Geometry.GetAbsoluteSize());
	}

	static FString RectLine(const FBox2D& Box)
	{
		return Box.bIsValid ? FString::Printf(TEXT("(%.0f,%.0f)-(%.0f,%.0f)"), Box.Min.X, Box.Min.Y, Box.Max.X, Box.Max.Y) : FString(TEXT("none"));
	}

	/** No new message within Seconds. */
	static void AddSilence(TArray<FStep>& S, const FString& Label, float Seconds, const FString& Part = FString())
	{
		S.Add(Do(Label + TEXT(": start"), []() { GRun.SavedStarts = Starts(); return 0.f; }));
		S.Add(Do(Label + TEXT(": wait"), [Seconds]() { return Seconds; }));
		S.Add(Do(Label, [Label, Part]()
		{
			const int32 New = Starts() - GRun.SavedStarts;
			Check(New == 0, FString::Printf(TEXT("%s: no message (%d started%s)"), *Label, New, New > 0 ? *FString::Printf(TEXT(", last %s"), *LastStarted().ToString()) : TEXT("")));
			return 0.f;
		}));
	}

	static FStep WaitIdle(const FString& Label)
	{
		return WaitFor(Label + TEXT(": channel idle"), []() { const UTextChannelComponent* C = Channel(); return C && !C->IsBusy(); }, 90.f, []() { return 1.0f; });
	}

	/** Waits for a world other than the one the travel left, with its area ready and no transition; binds the listener to its channel as soon as it exists. */
	static FStep WaitArrival(const FString& Label, int32 ExpectedAct)
	{
		return WaitFor(Label, []()
		{
			UWorld* World = W();
			if (!World || World == GRun.TravelFrom.Get())
			{
				return false;
			}
			// Bound as soon as the new pawn exists: the area's first messages may start in the frame it becomes ready.
			if (UTextChannelComponent* C = ChannelOf(World); C && GRun.BoundChannel.Get() != C)
			{
				GRun.BoundChannel = C;
				BindChannel();
			}
			const UGameInstance* GI = World->GetGameInstance();
			const UStdFlowSubsystem* F = GI ? GI->GetSubsystem<UStdFlowSubsystem>() : nullptr;
			const AAreaGenerator* Gen = AAreaGenerator::Find(World);
			return (!F || !F->IsTransitioning()) && (!Gen || Gen->IsReady()) && World->GetFirstPlayerController() != nullptr;
		}, 120.f, [Label, ExpectedAct]()
		{
			Check(Act() == ExpectedAct, FString::Printf(TEXT("%s: arrived in %s, act %d (expected %d)"), *Label, *UWorld::RemovePIEPrefix(W()->GetOutermost()->GetName()), Act(), ExpectedAct));
			if (GRun.Jumps && Home())
			{
				GRun.Jumps->Bind(Home());
			}
			GRun.TravelFrom.Reset();
			return 0.5f;
		});
	}

	/** Travels to the next area with the battery at Battery; checks the label against the destination's AreaEntry row (or none). */
	static void AddTravel(TArray<FStep>& S, int32 FromAct, double Battery, bool bExpectLabel, const FString& ShotName)
	{
		const int32 ToAct = FromAct + 1;
		const FString Label = FString::Printf(TEXT("travel %d -> %d at battery %.2f"), FromAct, ToAct, Battery);
		S.Add(WaitIdle(Label));
		S.Add(Do(Label, [Label, FromAct, ToAct, Battery, bExpectLabel]()
		{
			Home()->RestoreState(Battery, Home()->GetHomeSecondsElapsed());
			const FName RowName(*FString::Printf(TEXT("A%d_AreaEntry_1"), ToAct));
			FTextChannelContext Context;
			Context.HomeSecondsElapsed = Home()->GetHomeSecondsElapsed();
			Context.BatteryFraction = Home()->GetBatteryFraction();
			const FString Want = bExpectLabel ? Expected(RowName, Context) : FString();
			const ETextDegradation Level = Channel() ? Channel()->GetLevelForBattery(Battery) : ETextDegradation::Full;
			if (FromAct == 1)
			{
				// Brief 20: an engineer's row on the channel when the travel starts.
				GRun.EngineerChannel = Channel();
				Channel()->PushRow(TEXT("A1_EntitySeen_1"), SampleContext(W(), TOptional<double>()));
			}
			GRun.TravelFrom = W();
			const bool bStarted = Run()->TravelToNextArea();
			const FString Got = Run()->GetLastTravelLabel().ToString();
			const float Hold = UTheLastShiftSettings::Get()->TravelHoldSeconds;
			const float Reading = Channel() ? Channel()->GetHoldSecondsFor(Got.Len()) : 0.f;
			Check(bStarted && Got == Want, FString::Printf(TEXT("%s: label at %s = %s row: \"%s\" (expected \"%s\")"), *Label, LexToString(Level),
				bExpectLabel ? *RowName.ToString() : TEXT("no"), *Got, *Want));
			Check(FMath::IsNearlyEqual(Run()->GetLastTravelMinCoveredSeconds(), FMath::Max(Hold, Got.IsEmpty() ? 0.f : Reading), 0.01f),
				FString::Printf(TEXT("%s: covered at least %.2f s = max(TravelHoldSeconds %.1f, reading time %.2f for %d characters)"), *Label,
					Run()->GetLastTravelMinCoveredSeconds(), Hold, Got.IsEmpty() ? 0.f : Reading, Got.Len()));
			return bStarted ? 0.f : -1.f;
		}));
		if (FromAct == 1)
		{
			// Brief 20: the engineer's row pushed as the travel started, on the old pawn's channel, once the screen is covered.
			S.Add(WaitFor(Label + TEXT(": engineer: the screen covered"), []()
			{
				const UGameInstance* GI = W() ? W()->GetGameInstance() : nullptr;
				const UStdFlowSubsystem* F = GI ? GI->GetSubsystem<UStdFlowSubsystem>() : nullptr;
				return !GRun.EngineerChannel.IsValid() || (F && F->GetCoveredSeconds() > 0.f);
			}, 30.f, []()
			{
				const UTextChannelComponent* Old = GRun.EngineerChannel.Get();
				Check(Old && Old->IsSuspended() && !Old->IsVisible() && Old->GetCurrentVoice() == ETextVoice::Engineer,
					FString::Printf(TEXT("engineer: behind the travel screen the channel is suspended and the engineer's row hidden (%s)"),
						Old ? TEXT("the old pawn's channel") : TEXT("the old pawn's channel is already gone")));
				return 0.f;
			}));
		}
		if (!ShotName.IsEmpty())
		{
			S.Add(WaitFor(Label + TEXT(": covered"), []()
			{
				const UGameInstance* GI = W() ? W()->GetGameInstance() : nullptr;
				const UStdFlowSubsystem* F = GI ? GI->GetSubsystem<UStdFlowSubsystem>() : nullptr;
				return F && F->GetCoveredSeconds() > 1.0f;
			}, 30.f, [ShotName]()
			{
				Shot(ShotName);
				return 0.f;
			}));
		}
		S.Add(WaitArrival(Label + TEXT(": arrival"), ToAct));
		S.Add(Do(Label + TEXT(": black time"), [Label]()
		{
			const float Black = Run()->GetLastTravelToFadeInSeconds() - Run()->GetLastTravelToCoveredSeconds();
			const float Min = Run()->GetLastTravelMinCoveredSeconds();
			Check(Black + 0.05f >= Min, FString::Printf(TEXT("%s: black for %.2f s, at least %.2f s"), *Label, Black, Min));
			GRun.SavedWarnings = GRun.Warnings ? GRun.Warnings->Count : 0;
			return 0.f;
		}));
		if (ToAct > 1)
		{
			AddSilence(S, FString::Printf(TEXT("area %d start"), ToAct), 2.5f);
			S.Add(Do(FString::Printf(TEXT("area %d start: no warning"), ToAct), [ToAct]()
			{
				const int32 New = (GRun.Warnings ? GRun.Warnings->Count : 0) - GRun.SavedWarnings;
				Check(New == 0, FString::Printf(TEXT("area %d: no AreaStart row, no message and no warning (%d warnings)"), ToAct, New));
				return 0.f;
			}));
		}
	}

	/** Stop, the figure at the minimum distance and the pawn on it: the map's contact response ends the Stop. */
	static void AddContact(TArray<FStep>& S, const FString& Label)
	{
		S.Add(Do(Label + TEXT(": stop and contact"), [Label]()
		{
			AEntity* E = Entity();
			APawn* P = Pawn();
			if (!E || !P)
			{
				Check(false, Label + TEXT(": needs an entity and a pawn"));
				return -1.f;
			}
			GRun.SavedStarts = Starts();
			GRun.SavedJumps = GRun.Jumps->Jumps;
			StopTime();
			const bool bSpawned = E->SpawnNow(E->MinSpawnDistance);
			const float FeetToActor = P->GetActorLocation().Z - P->GetNavAgentLocation().Z;
			P->SetActorLocation(E->GetFigureLocation() + FVector(0.f, 0.f, FeetToActor + 2.f), false, nullptr, ETeleportType::TeleportPhysics);
			Note(FString::Printf(TEXT("%s: stopped in act %d, response %s, spawned %d"), *Label, Act(), LexToString(E->ContactResponse), bSpawned ? 1 : 0));
			return bSpawned ? 0.f : -1.f;
		}));
		S.Add(WaitFor(Label + TEXT(": the contact ends the Stop"), []() { return !IsStopped(); }, 10.f));
	}

	/** Checks that the jump just made started its act's first JumpReturn row with the four numbers of that jump. */
	static FStep CheckJumpMessage(const FString& Label, int32 ExpectedAct)
	{
		return WaitFor(Label + TEXT(": JumpReturn message"), []() { return Starts() > GRun.SavedStarts; }, 5.f, [Label, ExpectedAct]()
		{
			const FHomeJump& J = GRun.Jumps->LastJump;
			FTextChannelContext Context;
			Context.StoppedSeconds = J.StoppedSeconds;
			Context.JumpSeconds = J.HomeSecondsAdded;
			Context.HomeSecondsElapsed = Home()->GetHomeSecondsElapsed();
			Context.BatteryFraction = J.BatteryAfter;
			const FName Row = LastStarted();
			const FString Got = GRun.Text->StartedTexts.Last();
			const FString Want = Expected(Row, Context);
			Check(GRun.Jumps->Jumps == GRun.SavedJumps + 1 && J.ActIndex == ExpectedAct && Row.ToString().StartsWith(FString::Printf(TEXT("A%d_JumpReturn_"), ExpectedAct)) && Got == Want,
				FString::Printf(TEXT("%s: %s jump in act %d (%s) shows %s: \"%s\" (expected \"%s\")"), *Label, LexToString(J.Cause), J.ActIndex, *ContextLine(Context),
					*Row.ToString(), *Got, *Want));
			return 0.f;
		});
	}

	// --- Brief 20: a shot with the UI, measured on its pixels ---

	struct FUIShot
	{
		FString Label;
		int32 Width = 0;
		int32 Height = 0;
		TArray<FColor> Pixels;
		bool bReady = false;
		FBox2D Rect = FBox2D(ForceInit);
		/** The engineer's bar, in the shot's pixels (invalid when it is not shown): left out of the glyphs' sample (Brief 21). */
		FBox2D BarRect = FBox2D(ForceInit);
		/** The folder of Saved/Screenshots the shot is saved to. */
		FString Folder = TEXT("Brief20");
		/** The widget's shown text and whether it drew marks, when the shot was taken (the marks' part). */
		FString Shown;
		bool bRich = false;
	};
	static FUIShot GUIShot;
	static FDelegateHandle GUIShotHandle;

	static void HandleUIShot(int32 Width, int32 Height, const TArray<FColor>& Pixels)
	{
		// Unbound at once: while the delegate is bound the engine saves no other screenshot to its file.
		UGameViewportClient::OnScreenshotCaptured().Remove(GUIShotHandle);
		GUIShotHandle.Reset();
		GUIShot.Width = Width;
		GUIShot.Height = Height;
		GUIShot.Pixels = Pixels;
		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(Width, Height, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Screenshots"), GUIShot.Folder, GUIShot.Label + TEXT(".png")));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		FFileHelper::SaveArrayToFile(Png, *Path);
		Note(FString::Printf(TEXT("shot %s saved (%d x %d): %s"), *GUIShot.Label, Width, Height, *Path));
		GUIShot.bReady = true;
	}

	/** A shot of the game's window with its UI; the text box's rectangle is taken now, in the shot's pixels. */
	static void RequestUIShot(const FString& Label, const TCHAR* Folder = TEXT("Brief20"))
	{
		GUIShot = FUIShot();
		GUIShot.Label = Label;
		GUIShot.Folder = Folder;
		const UTextChannelWidget* Widget = FindWidget<UTextChannelWidget>(W());
		FBox2D Rect = Widget ? Widget->GetShownRect() : FBox2D(ForceInit);
		FBox2D Bar(ForceInit);
		if (const UBorder* VoiceBar = Widget ? Widget->GetVoiceBar() : nullptr; VoiceBar && VoiceBar->IsVisible())
		{
			const FGeometry& G = VoiceBar->GetCachedGeometry();
			Bar = FBox2D(G.GetAbsolutePosition(), G.GetAbsolutePosition() + G.GetAbsoluteSize());
		}
		if (GEngine && GEngine->GameViewport)
		{
			if (const TSharedPtr<SWindow> Window = GEngine->GameViewport->GetWindow())
			{
				Rect = Rect.ShiftBy(-Window->GetPositionInScreen());
				Bar = Bar.bIsValid ? Bar.ShiftBy(-Window->GetPositionInScreen()) : Bar;
			}
		}
		GUIShot.Rect = Rect;
		GUIShot.BarRect = Bar;
		if (!GUIShotHandle.IsValid())
		{
			GUIShotHandle = UGameViewportClient::OnScreenshotCaptured().AddStatic(&HandleUIShot);
		}
		FScreenshotRequest::RequestScreenshot(FString(), true, false);
	}

	/** Inside the engineer's bar, grown by 2 pixels (its edge is blended with the box). */
	static bool InBar(int32 X, int32 Y)
	{
		const FBox2D& B = GUIShot.BarRect;
		return B.bIsValid && X >= B.Min.X - 2 && X <= B.Max.X + 2 && Y >= B.Min.Y - 2 && Y <= B.Max.Y + 2;
	}

	/** Mean colour of the bar's inner pixels (1 pixel in from each edge); false when no bar is shown. */
	static bool MeasureBar(FColor& OutMean, int32& OutCount)
	{
		const FUIShot& Shot = GUIShot;
		OutCount = 0;
		if (!Shot.BarRect.bIsValid || Shot.Pixels.Num() < Shot.Width * Shot.Height)
		{
			return false;
		}
		int64 R = 0, G = 0, B = 0;
		for (int32 Y = FMath::Max(0, FMath::CeilToInt32(Shot.BarRect.Min.Y) + 1); Y < FMath::Min(Shot.Height, FMath::FloorToInt32(Shot.BarRect.Max.Y) - 1); ++Y)
		{
			for (int32 X = FMath::Max(0, FMath::CeilToInt32(Shot.BarRect.Min.X)); X < FMath::Min(Shot.Width, FMath::FloorToInt32(Shot.BarRect.Max.X)); ++X)
			{
				const FColor& C = Shot.Pixels[Y * Shot.Width + X];
				R += C.R; G += C.G; B += C.B; ++OutCount;
			}
		}
		if (OutCount == 0)
		{
			return false;
		}
		OutMean = FColor(static_cast<uint8>(R / OutCount), static_cast<uint8>(G / OutCount), static_cast<uint8>(B / OutCount));
		return true;
	}

	/** Mean colour of the brightest pixels of the text box: the glyphs' cores, the engineer's bar left out (Brief 21); false when the box is empty. */
	static bool MeasureBox(FColor& OutMean, int32& OutCount)
	{
		const FUIShot& Shot = GUIShot;
		OutCount = 0;
		if (!Shot.Rect.bIsValid || Shot.Pixels.Num() < Shot.Width * Shot.Height)
		{
			return false;
		}
		const int32 X0 = FMath::Clamp(FMath::FloorToInt32(Shot.Rect.Min.X) + 2, 0, Shot.Width);
		const int32 X1 = FMath::Clamp(FMath::CeilToInt32(Shot.Rect.Max.X) - 2, 0, Shot.Width);
		const int32 Y0 = FMath::Clamp(FMath::FloorToInt32(Shot.Rect.Min.Y) + 2, 0, Shot.Height);
		const int32 Y1 = FMath::Clamp(FMath::CeilToInt32(Shot.Rect.Max.Y) - 2, 0, Shot.Height);
		auto Lum = [](const FColor& C) { return C.R * 2 + C.G * 5 + C.B; };
		int32 MaxLum = 0;
		for (int32 Y = Y0; Y < Y1; ++Y)
		{
			for (int32 X = X0; X < X1; ++X)
			{
				if (!InBar(X, Y))
				{
					MaxLum = FMath::Max(MaxLum, Lum(Shot.Pixels[Y * Shot.Width + X]));
				}
			}
		}
		int64 R = 0, G = 0, B = 0;
		for (int32 Y = Y0; Y < Y1; ++Y)
		{
			for (int32 X = X0; X < X1; ++X)
			{
				const FColor& C = Shot.Pixels[Y * Shot.Width + X];
				if (MaxLum > 0 && !InBar(X, Y) && Lum(C) * 100 >= MaxLum * 92)
				{
					R += C.R;
					G += C.G;
					B += C.B;
					++OutCount;
				}
			}
		}
		if (OutCount == 0)
		{
			return false;
		}
		OutMean = FColor(static_cast<uint8>(R / OutCount), static_cast<uint8>(G / OutCount), static_cast<uint8>(B / OutCount));
		return true;
	}

	/** The colour Color reaches on screen (sRGB): drawn with its alpha over the box's dark backdrop (taken as black). */
	static FColor OnScreen(const FLinearColor& Color)
	{
		return FLinearColor(Color.R * Color.A, Color.G * Color.A, Color.B * Color.A, 1.f).ToFColor(true);
	}

	static bool Near(const FColor& A, const FColor& B, int32 Tolerance)
	{
		return FMath::Abs(A.R - B.R) <= Tolerance && FMath::Abs(A.G - B.G) <= Tolerance && FMath::Abs(A.B - B.B) <= Tolerance;
	}

	/** A shot of the box now, its brightest pixels measured against the voice's colour of TextColors (and not the other voice's). */
	static void AddBoxShot(TArray<FStep>& S, const FString& Label, const FString& ShotName, bool bEngineer)
	{
		S.Add(Do(Label + TEXT(": shot"), [ShotName]() { RequestUIShot(ShotName); return 0.f; }));
		S.Add(WaitFor(Label + TEXT(": shot taken"), []() { return GUIShot.bReady; }, 5.f, [Label, bEngineer]()
		{
			const FSuitTextColors& Colors = UTheLastShiftSettings::GetTextColors();
			const FLinearColor Want = bEngineer ? Colors.Engineer : Colors.HomeAI;
			const FColor Expected = OnScreen(Want);
			const FColor Other = OnScreen(bEngineer ? Colors.HomeAI : Colors.Engineer);
			FColor Mean;
			int32 Count = 0;
			const bool bMeasured = MeasureBox(Mean, Count);
			// Brief 21: the glyphs' cores are measured without the engineer's bar; the bar, measured on its own, is in the
			// engineer's colour too (and there is no bar on a home AI row).
			FColor BarMean(0, 0, 0);
			int32 BarCount = 0;
			const bool bBar = MeasureBar(BarMean, BarCount);
			const bool bBarOk = bEngineer ? (bBar && BarCount >= 10 && Near(BarMean, Expected, 14)) : !bBar;
			Check(bMeasured && Count >= 10 && Near(Mean, Expected, 14) && !Near(Mean, Other, 14) && bBarOk,
				FString::Printf(TEXT("%s: the brightest %d pixels of the glyphs (the bar left out) are (%d, %d, %d) on the shot: the %s colour of TextColors (%s, on screen (%d, %d, %d)), not the %s one ((%d, %d, %d)); bar %s; box %s"),
					*Label, Count, Mean.R, Mean.G, Mean.B, bEngineer ? TEXT("Engineer") : TEXT("HomeAI"), *Want.ToString(), Expected.R, Expected.G, Expected.B,
					bEngineer ? TEXT("HomeAI") : TEXT("Engineer"), Other.R, Other.G, Other.B,
					bBar ? *FString::Printf(TEXT("(%d, %d, %d) over %d pixels"), BarMean.R, BarMean.G, BarMean.B, BarCount) : TEXT("not shown"), *GUIShot.Rect.ToString()));
			return 0.f;
		}));
	}

	static bool RowTypedOut(const TCHAR* Row)
	{
		const UTextChannelComponent* C = Channel();
		return C && C->GetCurrentRowName() == FName(Row) && C->GetVisibleText().Len() > 0 && C->GetVisibleText().Len() == C->GetCurrentText().Len();
	}

	static FString FullText(FName RowName, const FTextChannelContext& Context)
	{
		const UDataTable* Table = UTheLastShiftSettings::Get()->LoadAIMessagesTable();
		const FAIMessageRow* Row = Table ? Table->FindRow<FAIMessageRow>(RowName, TEXT("Test"), false) : nullptr;
		return Row ? UTextChannelComponent::ComposeMessage(*Row, ETextDegradation::Full, Context) : FString();
	}

	/**
	 * Brief 20: the engineer's row in full at five battery levels, each followed by a home AI row at the same battery
	 * (shortened, or dropped at Silent); shots at 0.35; hidden while Stopped, restarted, suspended behind the pause menu.
	 */
	static void AddEngineerVoice(TArray<FStep>& S)
	{
		S.Add(WaitIdle(TEXT("engineer")));
		S.Add(Do(TEXT("engineer: the trigger decides the voice"), []()
		{
			bool bOk = UTextChannelComponent::GetVoiceForTrigger(ETextTrigger::EntitySeen) == ETextVoice::Engineer;
			for (const ETextTrigger T : { ETextTrigger::JumpReturn, ETextTrigger::AreaEntry, ETextTrigger::AreaStart, ETextTrigger::FirstEnergy, ETextTrigger::Spend,
				ETextTrigger::EntityFound, ETextTrigger::EntityContact })
			{
				bOk &= UTextChannelComponent::GetVoiceForTrigger(T) == ETextVoice::Home;
			}
			Check(bOk, TEXT("engineer: EntitySeen rows are the engineer's, every other trigger the home AI's"));
			return 0.f;
		}));
		for (const double Battery : { 1.0, 0.65, 0.35, 0.05, 0.02 })
		{
			const FString Label = FString::Printf(TEXT("engineer at battery %.2f"), Battery);
			S.Add(WaitIdle(Label));
			S.Add(Do(Label + TEXT(": push the engineer's row, then a home AI row"), [Battery]()
			{
				Home()->RestoreState(Battery, Home()->GetHomeSecondsElapsed());
				GRun.SavedStarts = Starts();
				const FTextChannelContext Context = SampleContext(W(), TOptional<double>());
				GRun.EngineerText = FullText(TEXT("A1_EntitySeen_1"), Context);
				Channel()->PushRow(TEXT("A1_EntitySeen_1"), Context);
				Channel()->PushRow(TEXT("A1_JumpReturn_1"), Context);
				return 0.f;
			}));
			S.Add(WaitFor(Label + TEXT(": typed out"), []() { return RowTypedOut(TEXT("A1_EntitySeen_1")); }, 30.f, [Label]()
			{
				const UTextChannelComponent* C = Channel();
				const UTextChannelWidget* Widget = FindWidget<UTextChannelWidget>(W());
				const FString Text = GRun.Text->StartedTexts.Last();
				const double Seconds = GRun.Text->LastTypingSeconds;
				const double Rate = Seconds > 0.0 ? Text.Len() / Seconds : 0.0;
				const double Full = C->GetCharsPerSecond(1.0);
				Check(C->GetCurrentVoice() == ETextVoice::Engineer && GRun.Text->StartedVoices.Last() == ETextVoice::Engineer && GRun.Text->StartedLevels.Last() == ETextDegradation::Full
					&& Text == GRun.EngineerText && !Text.IsEmpty(),
					FString::Printf(TEXT("%s: the engineer's row in full, never shortened (%d characters): \"%s\""), *Label, Text.Len(), *Text));
				Check(Rate > Full * 0.75 && Rate < Full * 1.3, FString::Printf(TEXT("%s: typed at the full battery's speed (%.1f chars/s, %.1f at full)"), *Label, Rate, Full));
				const UBorder* Bar = Widget ? Widget->GetVoiceBar() : nullptr;
				Check(Widget && Widget->IsShowingEngineer() && Widget->GetShownText() == Text && Widget->GetHomeTextBlock()
					&& Widget->GetHomeTextBlock()->GetColorAndOpacity().GetSpecifiedColor().Equals(UTheLastShiftSettings::GetTextColors().Engineer)
					&& Bar && Bar->IsVisible() && Bar->GetBrushColor().Equals(UTheLastShiftSettings::GetTextColors().Engineer),
					FString::Printf(TEXT("%s: the widget shows it in the Engineer colour of TextColors, with its bar"), *Label));
				return 0.f;
			}));
			if (FMath::IsNearlyEqual(Battery, 0.35))
			{
				AddBoxShot(S, Label, TEXT("Engineer_Row_035"), true);
			}
			if (Battery >= 0.03)
			{
				S.Add(WaitFor(Label + TEXT(": the home AI row after it"), []() { return RowTypedOut(TEXT("A1_JumpReturn_1")); }, 40.f, [Label, Battery]()
				{
					const UTextChannelWidget* Widget = FindWidget<UTextChannelWidget>(W());
					const ETextDegradation Level = GRun.Text->StartedLevels.Last();
					const FString HomeText = GRun.Text->StartedTexts.Last();
					const FString HomeFull = FullText(TEXT("A1_JumpReturn_1"), SampleContext(W(), TOptional<double>()));
					const bool bAsWanted = Battery >= 0.70 ? (Level == ETextDegradation::Full && HomeText == HomeFull) : (Level != ETextDegradation::Full && HomeText != HomeFull);
					Check(GRun.Text->StartedVoices.Last() == ETextVoice::Home && bAsWanted && Widget && !Widget->IsShowingEngineer() && Widget->GetVoiceBar() && !Widget->GetVoiceBar()->IsVisible(),
						FString::Printf(TEXT("%s: the home AI row after it at %s, %s, without the bar: \"%s\""), *Label, LexToString(Level),
							Battery >= 0.70 ? TEXT("in full") : TEXT("shortened"), *HomeText));
					return 0.f;
				}));
				if (FMath::IsNearlyEqual(Battery, 0.35))
				{
					AddBoxShot(S, Label + TEXT(": the home AI row"), TEXT("HomeAI_Row_After_Engineer_035"), false);
				}
			}
			else
			{
				S.Add(Do(Label + TEXT(": the home AI row"), []() { return 3.0f; }));
				S.Add(Do(Label + TEXT(": Silent"), [Label]()
				{
					Check(Starts() == GRun.SavedStarts + 1 && LastStarted() == FName(TEXT("A1_EntitySeen_1")),
						FString::Printf(TEXT("%s: at Silent the home AI row is dropped, the engineer's was said in full (%d started)"), *Label, Starts() - GRun.SavedStarts));
					return 0.f;
				}));
			}
		}

		// Hidden while Stopped, restarted after the Stop, suspended behind the pause menu.
		S.Add(WaitIdle(TEXT("engineer: Stop and menu")));
		S.Add(Do(TEXT("engineer: Stop and menu: push"), []()
		{
			Home()->RestoreState(0.6, Home()->GetHomeSecondsElapsed());
			Channel()->PushRow(TEXT("A1_EntitySeen_1"), SampleContext(W(), TOptional<double>()));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("engineer: being typed"), []() { const UTextChannelComponent* C = Channel(); return C && C->GetCurrentVoice() == ETextVoice::Engineer && C->GetVisibleText().Len() >= 12; }, 10.f, []()
		{
			GRun.SavedStarts = Starts();
			StopTime();
			const UTextChannelComponent* C = Channel();
			const UTextChannelWidget* Widget = FindWidget<UTextChannelWidget>(W());
			Check(!C->IsVisible() && C->GetVisibleText().IsEmpty() && Widget && !Widget->IsShown(), TEXT("engineer: a Stop hides its row at once (channel and widget)"));
			return 1.0f;
		}));
		S.Add(Do(TEXT("engineer: Resume"), []()
		{
			const UTextChannelComponent* C = Channel();
			Check(IsStopped() && !C->IsVisible() && C->GetCurrentRowName() == FName(TEXT("A1_EntitySeen_1")), TEXT("engineer: 1 s Stopped, nothing shown, its row kept"));
			ResumeTime();
			Check(C->IsVisible() && C->GetVisibleText().Len() <= 1 && C->GetCurrentVoice() == ETextVoice::Engineer && Starts() == GRun.SavedStarts,
				FString::Printf(TEXT("engineer: after the Stop the row restarts from its first character (\"%s\")"), *C->GetVisibleText()));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("engineer: typed again"), []() { const UTextChannelComponent* C = Channel(); return C && C->GetVisibleText().Len() >= 12; }, 10.f, []()
		{
			AStdPlayerController* SPC = Cast<AStdPlayerController>(PC());
			const bool bOpened = SPC && SPC->PauseGame();
			Check(bOpened, TEXT("engineer: the pause menu opens during its row"));
			return 1.0f;
		}));
		S.Add(Do(TEXT("engineer: close the menu"), []()
		{
			const UTextChannelComponent* C = Channel();
			Check(C->IsSuspended() && !C->IsVisible() && C->GetVisibleText().IsEmpty(), TEXT("engineer: behind the pause menu the channel is suspended, nothing typed or shown"));
			AStdPlayerController* SPC = Cast<AStdPlayerController>(PC());
			const bool bClosed = SPC && SPC->ResumeGame();
			return bClosed ? 0.1f : -1.f;
		}));
		S.Add(Do(TEXT("engineer: after the menu"), []()
		{
			const UTextChannelComponent* C = Channel();
			Check(!C->IsSuspended() && C->IsVisible() && C->GetCurrentVoice() == ETextVoice::Engineer && C->GetVisibleText().Len() < 12,
				FString::Printf(TEXT("engineer: the menu closed, the row restarts from its first character (\"%s\")"), *C->GetVisibleText()));
			return 0.f;
		}));
		S.Add(WaitIdle(TEXT("engineer: done")));
	}

	// --- tls.TextChannelTest ---


	// --- The marks of a colour named in a text: the word drawn in its entry's colour (criteria 4 and 7) ---

	/** The fixture's marked rows (orders 901 to 999: no narrative row uses them). */
	static const TCHAR* MarkHomeRow = TEXT("A1_Spend_901");
	static const TCHAR* MarkTwoRow = TEXT("A1_Spend_902");
	static const TCHAR* MarkEngineerRow = TEXT("A1_EntitySeen_901");
	static const TCHAR* MarkEngineerPlainRow = TEXT("A1_EntitySeen_902");
	static const TCHAR* MarkHomeText = TEXT("Fixture marked line of act 1: the terminals of the tests are shown in {interactable}green{/} in the scans, battery {battery}.");
	static const TCHAR* MarkTwoText = TEXT("Fixture line with two marks: {interactable}green{/} for the terminals and {entity}red{/} for what moves.");
	static const TCHAR* MarkEngineerText = TEXT("Fixture engineer line: what moves shows in {entity}red{/} in my scans now.");

	/** The shots of the marks part, by name (the shot pipeline's own copy). */
	static TMap<FString, FUIShot> GMarkShots;
	/** The test's own channel, never ticked: the widget is bound to it, and its typing is advanced character by character. */
	static TStrongObjectPtr<UTextChannelComponent> GMarkChannel;
	/** The colour choice of Interactable as the run found it, to put back. */
	static bool GMarkHadChoice = false;
	static FScanColorHSV GMarkSavedChoice;

	static UDataTable* FixtureMessages() { return UTheLastShiftSettings::Get()->LoadAIMessagesTable(); }

	static void AddFixtureRow(const TCHAR* Name, ETextTrigger Trigger, int32 Order, const FString& Text)
	{
		FAIMessageRow Row;
		Row.Trigger = Trigger;
		Row.Act = 1;
		Row.Order = Order;
		Row.Text = FText::FromString(Text);
		FixtureMessages()->AddRow(FName(Name), Row);
	}

	static FTextChannelContext BatteryContext(double Battery)
	{
		FTextChannelContext Context = SampleContext(W(), TOptional<double>(Battery));
		return Context;
	}

	/** The composed text of a fixture row at a battery (marks kept), as the channel composes it. */
	static FString Composed(const TCHAR* Row, double Battery)
	{
		const FAIMessageRow* R = FixtureMessages()->FindRow<FAIMessageRow>(FName(Row), TEXT("Marks"), false);
		const UTextChannelComponent* C = GMarkChannel.Get();
		if (!R || !C)
		{
			return FString();
		}
		const bool bEngineer = UTextChannelComponent::GetVoiceForTrigger(R->Trigger) == ETextVoice::Engineer;
		return UTextChannelComponent::ComposeMessage(*R, bEngineer ? ETextDegradation::Full : C->GetLevelForBattery(Battery), BatteryContext(Battery));
	}

	/** Advances the test's channel until Chars characters are typed (-1: all of them). */
	static void TypeTo(int32 Chars)
	{
		UTextChannelComponent* C = GMarkChannel.Get();
		for (int32 Guard = 0; C && Guard < 40000; ++Guard)
		{
			const int32 Len = C->GetVisibleText().Len();
			if ((Chars < 0 && C->IsTypedOut()) || (Chars >= 0 && Len >= Chars) || !C->IsBusy())
			{
				break;
			}
			C->AdvanceSeconds(0.004f);
		}
	}

	static void BindWidgetTo(UTextChannelComponent* C)
	{
		if (UTextChannelWidget* Widget = FindWidget<UTextChannelWidget>(W()))
		{
			Widget->SetChannel(C);
		}
	}

	static void AddMarkShot(TArray<FStep>& S, const FString& Name)
	{
		// A frame for the widget's layout, then the shot with its UI.
		S.Add(Do(Name + TEXT(": shot"), [Name]() { RequestUIShot(Name, TEXT("Brief57")); return 0.f; }));
		S.Add(WaitFor(Name + TEXT(": shot taken"), []() { return GUIShot.bReady; }, 5.f, [Name]()
		{
			FUIShot Copy = GUIShot;
			if (const UTextChannelWidget* Widget = FindWidget<UTextChannelWidget>(W()))
			{
				Copy.Shown = Widget->GetShownText();
				Copy.bRich = Widget->IsShowingMarks();
			}
			GMarkShots.Add(Name, MoveTemp(Copy));
			return 0.f;
		}));
	}

	static int32 MaxC(const FColor& C) { return FMath::Max3(C.R, C.G, C.B); }

	/** Hue of an on-screen colour in degrees, -1 for a grey. */
	static float HueOf(const FColor& C)
	{
		const FLinearColor HSV = FLinearColor(C.R / 255.f, C.G / 255.f, C.B / 255.f).LinearRGBToHSV();
		return HSV.G < 0.15f ? -1.f : HSV.R;
	}

	static float HueDistance(float A, float B)
	{
		const float D = FMath::Abs(A - B);
		return FMath::Min(D, 360.f - D);
	}

	/** The pixels of the box common to two shots, inset by 2 pixels. */
	static FIntRect CommonRect(const FUIShot& A, const FUIShot& B)
	{
		const FBox2D R = A.Rect.bIsValid && B.Rect.bIsValid ? FBox2D(FVector2D::Min(A.Rect.Min, B.Rect.Min), FVector2D::Max(A.Rect.Max, B.Rect.Max)) : FBox2D(ForceInit);
		if (!R.bIsValid)
		{
			return FIntRect();
		}
		return FIntRect(FMath::Clamp(FMath::FloorToInt32(R.Min.X) + 2, 0, A.Width), FMath::Clamp(FMath::FloorToInt32(R.Min.Y) + 2, 0, A.Height),
			FMath::Clamp(FMath::CeilToInt32(R.Max.X) - 2, 0, A.Width), FMath::Clamp(FMath::CeilToInt32(R.Max.Y) - 2, 0, A.Height));
	}

	static bool InBarOf(const FUIShot& Shot, int32 X, int32 Y)
	{
		const FBox2D& B = Shot.BarRect;
		return B.bIsValid && X >= B.Min.X - 2 && X <= B.Max.X + 2 && Y >= B.Min.Y - 2 && Y <= B.Max.Y + 2;
	}

	/** One character's advance on screen in the channel's font, in pixels. */
	static float CharAdvance()
	{
		const UTextChannelWidget* Widget = FindWidget<UTextChannelWidget>(W());
		if (!Widget || !FSlateApplication::IsInitialized())
		{
			return 11.f;
		}
		const float Scale = Widget->GetRichTextBlock() ? Widget->GetRichTextBlock()->GetCachedGeometry().Scale : 1.f;
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		return static_cast<float>(Measure->Measure(TEXT("MMMMMMMMMM"), StdUIStyle::MakeFont(FMath::Clamp(Widget->FontSize, 8, 48)), Scale).X) / 10.f;
	}

	/**
	 * The same characters typed with and without their marks: the glyphs are at the same places (no brace, nothing more and
	 * nothing less shown: every pixel lit in one is lit in the other, but for a pixel or two of the glyphs' edges).
	 */
	static void CheckSameGlyphs(const FString& Label, const FUIShot& M, const FUIShot& P, int32 Chars)
	{
		const FIntRect R = CommonRect(M, P);
		int32 Lit = 0, Xor = 0;
		for (int32 Y = R.Min.Y; Y < R.Max.Y; ++Y)
		{
			for (int32 X = R.Min.X; X < R.Max.X; ++X)
			{
				if (InBarOf(M, X, Y))
				{
					continue;
				}
				const bool bM = MaxC(M.Pixels[Y * M.Width + X]) >= 60;
				const bool bP = MaxC(P.Pixels[Y * P.Width + X]) >= 60;
				Lit += bP ? 1 : 0;
				Xor += bM != bP ? 1 : 0;
			}
		}
		const bool bText = M.Shown == P.Shown && M.Shown.Len() == Chars && !M.Shown.Contains(TEXT("{")) && !M.Shown.Contains(TEXT("}"));
		Check(R.Area() > 0 && (Chars == 0 || Lit > 0) && Xor <= Lit / 50 + 6 && bText,
			FString::Printf(TEXT("%s: %d characters typed, the widget shows \"%s\" (no brace, the characters typed); the glyphs are those of the same text without marks: %d of %d lit pixels differ (at most %d)"),
				*Label, Chars, *M.Shown, Xor, Lit, Lit / 50 + 6));
	}

	/**
	 * The marked words' glyphs in their entries' colours and every other glyph in the voice's: the pixels that differ from
	 * the same text without marks, each given to the entry whose hue it is nearest (within 30 degrees), are within 12
	 * degrees of hue of that entry's colour, their core (the brightest tenth) within 20 levels of it, and they lie within the
	 * word's own characters; the pixels that do not differ hold the voice's colour (their brightest, within 14 levels).
	 */
	static void CheckMarkedColours(const FString& Label, const FUIShot& M, const FUIShot& P, const TArray<FTextMarkSpan>& Marks, bool bEngineer)
	{
		const FSuitTextColors& Colors = UTheLastShiftSettings::GetTextColors();
		const FColor Voice = OnScreen(bEngineer ? Colors.Engineer : Colors.HomeAI);
		const FIntRect R = CommonRect(M, P);
		struct FEntryRead
		{
			FName Entry;
			FColor Target;
			int32 Chars = 0;
			TArray<FIntPoint> Points;
		};
		TArray<FEntryRead> Reads;
		for (const FTextMarkSpan& Mark : Marks)
		{
			FEntryRead* Read = Reads.FindByPredicate([&Mark](const FEntryRead& E) { return E.Entry == Mark.Entry; });
			if (!Read)
			{
				Read = &Reads.AddDefaulted_GetRef();
				Read->Entry = Mark.Entry;
				Read->Target = OnScreen(UScanColorChoice::GetColor(Mark.Entry));
			}
			Read->Chars += Mark.Length;
		}
		int32 Changed = 0, Other = 0;
		TArray<FColor> Same;
		for (int32 Y = R.Min.Y; Y < R.Max.Y; ++Y)
		{
			for (int32 X = R.Min.X; X < R.Max.X; ++X)
			{
				if (InBarOf(M, X, Y))
				{
					continue;
				}
				const FColor& A = M.Pixels[Y * M.Width + X];
				const FColor& B = P.Pixels[Y * P.Width + X];
				const int32 Diff = FMath::Max3(FMath::Abs(A.R - B.R), FMath::Abs(A.G - B.G), FMath::Abs(A.B - B.B));
				if (Diff <= 20)
				{
					if (MaxC(A) >= 60)
					{
						Same.Add(A);
					}
					continue;
				}
				++Changed;
				const float Hue = HueOf(A);
				FEntryRead* Best = nullptr;
				float BestDistance = 30.f;
				for (FEntryRead& Read : Reads)
				{
					const float D = Hue < 0.f ? 999.f : HueDistance(Hue, HueOf(Read.Target));
					if (D <= BestDistance)
					{
						BestDistance = D;
						Best = &Read;
					}
				}
				if (Best)
				{
					Best->Points.Emplace(X, Y);
				}
				else
				{
					++Other;
				}
			}
		}
		const float Advance = CharAdvance();
		for (const FEntryRead& Read : Reads)
		{
			int32 Top = 0;
			for (const FIntPoint& Pt : Read.Points)
			{
				Top = FMath::Max(Top, MaxC(M.Pixels[Pt.Y * M.Width + Pt.X]));
			}
			int64 R0 = 0, G0 = 0, B0 = 0;
			int32 Core = 0;
			double SinSum = 0.0, CosSum = 0.0;
			FBox2D Box(ForceInit);
			for (const FIntPoint& Pt : Read.Points)
			{
				const FColor& C = M.Pixels[Pt.Y * M.Width + Pt.X];
				Box += FVector2D(Pt.X, Pt.Y);
				if (MaxC(C) * 2 >= Top)
				{
					const float H = HueOf(C);
					if (H >= 0.f)
					{
						SinSum += FMath::Sin(FMath::DegreesToRadians(H));
						CosSum += FMath::Cos(FMath::DegreesToRadians(H));
					}
				}
				if (MaxC(C) * 10 >= Top * 9)
				{
					R0 += C.R; G0 += C.G; B0 += C.B; ++Core;
				}
			}
			const float MeanHue = FMath::Fmod(FMath::RadiansToDegrees(static_cast<float>(FMath::Atan2(SinSum, CosSum))) + 360.f, 360.f);
			const FColor CoreMean = Core > 0 ? FColor(static_cast<uint8>(R0 / Core), static_cast<uint8>(G0 / Core), static_cast<uint8>(B0 / Core)) : FColor::Black;
			const float Width = Box.bIsValid ? static_cast<float>(Box.Max.X - Box.Min.X + 1) : 0.f;
			const float MaxWidth = (Read.Chars + 1) * Advance + 2.f;
			const bool bHue = Read.Points.Num() >= 8 && HueDistance(MeanHue, HueOf(Read.Target)) <= 12.f;
			const bool bCore = Core > 0 && Near(CoreMean, Read.Target, 20);
			Check(bHue && bCore && Width <= MaxWidth,
				FString::Printf(TEXT("%s: the %s word's %d glyph pixels: hue %.0f (its entry's %.0f, within 12), core (%d, %d, %d) over %d pixels (its entry's (%d, %d, %d), within 20), %.0f px wide (its %d characters: at most %.0f)"),
					*Label, *Read.Entry.ToString(), Read.Points.Num(), MeanHue, HueOf(Read.Target), CoreMean.R, CoreMean.G, CoreMean.B, Core, Read.Target.R, Read.Target.G,
					Read.Target.B, Width, Read.Chars, MaxWidth));
		}
		// The glyphs that do not differ: in the voice's colour, as before.
		int32 TopSame = 0;
		for (const FColor& C : Same)
		{
			TopSame = FMath::Max(TopSame, C.R * 2 + C.G * 5 + C.B);
		}
		int64 R1 = 0, G1 = 0, B1 = 0;
		int32 N1 = 0;
		for (const FColor& C : Same)
		{
			if ((C.R * 2 + C.G * 5 + C.B) * 100 >= TopSame * 92)
			{
				R1 += C.R; G1 += C.G; B1 += C.B; ++N1;
			}
		}
		const FColor SameMean = N1 > 0 ? FColor(static_cast<uint8>(R1 / N1), static_cast<uint8>(G1 / N1), static_cast<uint8>(B1 / N1)) : FColor::Black;
		Check(N1 >= 10 && Near(SameMean, Voice, 14) && Other <= FMath::Max(6, Changed / 20),
			FString::Printf(TEXT("%s: every other glyph in the %s colour: the brightest of the %d unchanged glyph pixels (%d, %d, %d), the voice's (%d, %d, %d) within 14; %d of %d changed pixels in no entry's hue"),
				*Label, bEngineer ? TEXT("Engineer") : TEXT("HomeAI"), Same.Num(), SameMean.R, SameMean.G, SameMean.B, Voice.R, Voice.G, Voice.B, Other, Changed));
	}

	/**
	 * A marked text and the same text without marks on the test's channel, each typed to Chars characters (-1: all), shot.
	 * Push gives the marked message; the reference is the marked text composed and stripped, said at full battery (unchanged
	 * by the shortening) in the same voice.
	 */
	static void AddMarkPair(TArray<FStep>& S, const FString& Name, const TCHAR* Row, double Battery, TFunction<int32(int32)> Chars, bool bColours)
	{
		S.Add(Do(Name + TEXT(": the marked row typed"), [Row, Battery, Chars]()
		{
			UTextChannelComponent* C = GMarkChannel.Get();
			C->ClearAll();
			C->PushRow(FName(Row), BatteryContext(Battery));
			TypeTo(-1);
			const int32 Len = C->GetCurrentText().Len();
			C->ClearAll();
			C->PushRow(FName(Row), BatteryContext(Battery));
			TypeTo(Chars(Len));
			GRun.MarkText = C->GetCurrentText();
			GRun.MarkMarks = C->GetCurrentMarks();
			GRun.MarkChars = C->GetVisibleText().Len();
			return 0.15f;
		}));
		AddMarkShot(S, Name + TEXT("_Marked"));
		S.Add(Do(Name + TEXT(": the same text without marks typed"), [Row]()
		{
			UTextChannelComponent* C = GMarkChannel.Get();
			C->ClearAll();
			const FAIMessageRow* R = FixtureMessages()->FindRow<FAIMessageRow>(FName(Row), TEXT("Marks"), false);
			if (R && UTextChannelComponent::GetVoiceForTrigger(R->Trigger) == ETextVoice::Engineer)
			{
				C->PushRow(FName(MarkEngineerPlainRow), BatteryContext(1.0));
			}
			else
			{
				C->PushText(GRun.MarkText, BatteryContext(1.0));
			}
			TypeTo(GRun.MarkChars);
			return 0.15f;
		}));
		AddMarkShot(S, Name + TEXT("_Plain"));
		S.Add(Do(Name + TEXT(": measured"), [Name, bColours]()
		{
			const FUIShot* M = GMarkShots.Find(Name + TEXT("_Marked"));
			const FUIShot* P = GMarkShots.Find(Name + TEXT("_Plain"));
			if (!M || !P || M->Pixels.Num() != P->Pixels.Num() || M->Pixels.IsEmpty())
			{
				Check(false, Name + TEXT(": both shots taken, same size"));
				return 0.f;
			}
			const bool bEngineer = GMarkChannel->GetCurrentVoice() == ETextVoice::Engineer;
			CheckSameGlyphs(Name, *M, *P, GRun.MarkChars);
			if (bColours)
			{
				TArray<FTextMarkSpan> Shown;
				for (const FTextMarkSpan& Mark : GRun.MarkMarks)
				{
					if (Mark.Start < GRun.MarkChars)
					{
						FTextMarkSpan Part = Mark;
						Part.Length = FMath::Min(Mark.Length, GRun.MarkChars - Mark.Start);
						Shown.Add(Part);
					}
				}
				Check(M->bRich && !P->bRich && Shown.Num() > 0, FString::Printf(TEXT("%s: the marked text drawn with its marks (%d marked words shown), the plain one without"), *Name, Shown.Num()));
				CheckMarkedColours(Name, *M, *P, Shown, bEngineer);
			}
			return 0.f;
		}));
	}

	static void AddMarks(TArray<FStep>& S)
	{
		S.Add(WaitIdle(TEXT("marks")));
		S.Add(Do(TEXT("marks: fixture rows, the test's channel bound to the widget"), []()
		{
			GMarkShots.Reset();
			AddFixtureRow(MarkHomeRow, ETextTrigger::Spend, 901, MarkHomeText);
			AddFixtureRow(MarkTwoRow, ETextTrigger::Spend, 902, MarkTwoText);
			AddFixtureRow(MarkEngineerRow, ETextTrigger::EntitySeen, 901, MarkEngineerText);
			AddFixtureRow(MarkEngineerPlainRow, ETextTrigger::EntitySeen, 902, UTextMarksLibrary::Strip(MarkEngineerText));
			GMarkChannel.Reset(NewObject<UTextChannelComponent>(GetTransientPackage()));
			GMarkChannel->SetMessageTable(FixtureMessages());
			GMarkHadChoice = UScanColorChoice::HasChosen(UScanColorChoice::Interactable);
			GMarkSavedChoice = UScanColorChoice::GetHSV(UScanColorChoice::Interactable);
			Note(FString::Printf(TEXT("marks: Interactable shows (%s)%s, Entity (%s)"), *UScanColorChoice::GetColor(UScanColorChoice::Interactable).ToString(),
				GMarkHadChoice ? TEXT(", the player's choice") : TEXT(""), *UScanColorChoice::GetColor(UScanColorChoice::Entity).ToString()));
			return 0.f;
		}));

		// The real channel, ticked: the typing takes the time of the same text without marks.
		S.Add(Do(TEXT("marks: the marked row on the player's channel"), []()
		{
			GRun.SavedStarts = Starts();
			Channel()->PushRow(FName(MarkHomeRow), BatteryContext(1.0));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("marks: the marked row typed out on the player's channel"), []() { const UTextChannelComponent* C = Channel(); return C && C->IsTypedOut() && Starts() > GRun.SavedStarts; }, 20.f, []()
		{
			const UTextChannelComponent* C = Channel();
			const UTextChannelWidget* Widget = FindWidget<UTextChannelWidget>(W());
			GRun.MarkTypingSeconds = GRun.Text->LastTypingSeconds;
			GRun.MarkText = C->GetCurrentText();
			Check(Widget && Widget->IsShowingMarks() && Widget->GetShownText() == C->GetCurrentText() && !C->GetCurrentText().Contains(TEXT("{"))
				&& C->GetCurrentMarks().Num() == 1 && GRun.Text->bAllPrefixes,
				FString::Printf(TEXT("marks: the player's channel types \"%s\" (no mark typed, every visible text a prefix), its word \"%s\" marked, the widget drawing its marks"),
					*C->GetCurrentText(), C->GetCurrentMarks().Num() == 1 ? *C->GetCurrentText().Mid(C->GetCurrentMarks()[0].Start, C->GetCurrentMarks()[0].Length) : TEXT("?")));
			return 0.f;
		}));
		AddMarkShot(S, TEXT("Channel_Marked_Home"));
		S.Add(WaitIdle(TEXT("marks: after the marked row")));
		S.Add(Do(TEXT("marks: the same text without marks on the player's channel"), []()
		{
			GRun.SavedStarts = Starts();
			Channel()->PushText(GRun.MarkText, BatteryContext(1.0));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("marks: the plain text typed out"), []() { const UTextChannelComponent* C = Channel(); return C && C->IsTypedOut() && Starts() > GRun.SavedStarts; }, 20.f, []()
		{
			const double Plain = GRun.Text->LastTypingSeconds;
			const double Tolerance = 2.0 * FMath::Max(1.0 / 60.0, FApp::GetDeltaTime()) + 0.01;
			Check(GRun.MarkTypingSeconds > 0.0 && FMath::Abs(GRun.MarkTypingSeconds - Plain) <= Tolerance,
				FString::Printf(TEXT("marks: the typing takes the time of the same text without marks: %.3f s with them, %.3f s without (%d characters, within %.3f s)"),
					GRun.MarkTypingSeconds, Plain, GRun.MarkText.Len(), Tolerance));
			return 0.f;
		}));
		S.Add(WaitIdle(TEXT("marks: the player's channel idle")));
		S.Add(Do(TEXT("marks: the widget bound to the test's channel"), []() { BindWidgetTo(GMarkChannel.Get()); return 0.1f; }));

		// Every tenth of the typing: no brace and no part of a mark shown, the glyphs those of the text without marks.
		for (int32 Tenth = 1; Tenth <= 10; ++Tenth)
		{
			AddMarkPair(S, FString::Printf(TEXT("Typing_%02d"), Tenth * 10), MarkTwoRow, 1.0, [Tenth](int32 Len) { return FMath::RoundToInt32(Len * Tenth / 10.0); }, Tenth == 10);
		}
		// The home AI's row at each battery level at which it is shown, and the engineer's row.
		for (const double Battery : { 1.0, 0.65, 0.35, 0.05 })
		{
			AddMarkPair(S, FString::Printf(TEXT("Home_Battery_%03d"), FMath::RoundToInt32(Battery * 100.0)), MarkHomeRow, Battery, [](int32) { return -1; }, true);
		}
		S.Add(Do(TEXT("marks: Silent"), []()
		{
			UTextChannelComponent* C = GMarkChannel.Get();
			C->ClearAll();
			C->PushRow(FName(MarkHomeRow), BatteryContext(0.02));
			C->AdvanceSeconds(0.1f);
			Check(!C->IsBusy() && !C->IsVisible() && C->GetCurrentMarks().IsEmpty(), TEXT("marks: at battery 0.02 (Silent) the marked row is dropped, nothing shown"));
			return 0.f;
		}));
		S.Add(Do(TEXT("marks: the word whole at every level"), []()
		{
			bool bOk = true;
			FString Lines;
			for (const double Battery : { 1.0, 0.65, 0.35, 0.05 })
			{
				FString Plain;
				TArray<FTextMarkSpan> Runs;
				UTextMarksLibrary::Parse(Composed(MarkHomeRow, Battery), Plain, Runs);
				bOk &= Runs.Num() == 1 && Plain.Mid(Runs[0].Start, Runs[0].Length) == TEXT("green") && Runs[0].Entry == UScanColorChoice::Interactable;
				Lines += FString::Printf(TEXT(" %.2f: \"%s\";"), Battery, *Plain);
			}
			Check(bOk, FString::Printf(TEXT("marks: the marked word whole and marked at every level shown:%s"), *Lines));
			return 0.f;
		}));
		AddMarkPair(S, TEXT("Engineer"), MarkEngineerRow, 0.35, [](int32) { return -1; }, true);
		S.Add(Do(TEXT("marks: the engineer's bar"), []()
		{
			const FUIShot* M = GMarkShots.Find(TEXT("Engineer_Marked"));
			GUIShot = M ? *M : FUIShot();
			FColor Bar;
			int32 Count = 0;
			const bool bBar = MeasureBar(Bar, Count);
			const FColor Want = OnScreen(UTheLastShiftSettings::GetTextColors().Engineer);
			Check(bBar && Count >= 10 && Near(Bar, Want, 14), FString::Printf(TEXT("marks: the engineer's marked row keeps its bar in its colour ((%d, %d, %d) over %d pixels, want (%d, %d, %d))"),
				Bar.R, Bar.G, Bar.B, Count, Want.R, Want.G, Want.B));
			return 0.f;
		}));
		AddMarkPair(S, TEXT("TwoMarks"), MarkTwoRow, 1.0, [](int32) { return -1; }, true);

		// The entry's colour changed for the session: the word follows the next time the row is said.
		S.Add(Do(TEXT("marks: Interactable's colour changed for the session"), []()
		{
			FScanColorHSV Other;
			Other.Hue = 50.f;
			Other.Saturation = 1.f;
			Other.Brightness = 1.f;
			UScanColorChoice::SetHSV(UScanColorChoice::Interactable, Other);
			Note(FString::Printf(TEXT("marks: Interactable now shows (%s)"), *UScanColorChoice::GetColor(UScanColorChoice::Interactable).ToString()));
			return 0.f;
		}));
		AddMarkPair(S, TEXT("Home_ColourChanged"), MarkHomeRow, 1.0, [](int32) { return -1; }, true);
		S.Add(Do(TEXT("marks: Interactable's colour put back"), []()
		{
			if (GMarkHadChoice)
			{
				UScanColorChoice::SetHSV(UScanColorChoice::Interactable, GMarkSavedChoice);
			}
			else
			{
				UScanColorChoice::ClearChoice(UScanColorChoice::Interactable);
			}
			Check(UScanColorChoice::HasChosen(UScanColorChoice::Interactable) == GMarkHadChoice, TEXT("marks: Interactable's colour as the run found it (in memory; nothing saved)"));
			return 0.f;
		}));

		// The places that colour no word: the marks stripped, the word plain, no brace.
		S.Add(Do(TEXT("marks: a scene, a travel label, the archive and the endings strip the marks"), []()
		{
			UTheLastShiftSettings* Settings = GetMutableDefault<UTheLastShiftSettings>();
			const FString Want = UTextMarksLibrary::Strip(TEXT("Fixture line of a place that colours no word: {entity}red{/} is plain here, battery {battery}."));
			const FString Marked = TEXT("Fixture line of a place that colours no word: {entity}red{/} is plain here, battery {battery}.");
			const auto Plain = [](const FString& Text) { return !Text.IsEmpty() && !UTextMarksLibrary::HasMarks(Text) && Text.Contains(TEXT("red is plain here")); };
			// A text scene (StdCore's): the home AI's line shortened, then stripped.
			bool bScene = false;
			FString SceneText;
			if (UDataTable* Scenes = Settings->LoadScenesTable())
			{
				FSceneRow Row;
				Row.Scene = TEXT("Ending");
				Row.Order = 901;
				Row.Voice = ESceneVoice::HomeAI;
				Row.Text = FText::FromString(Marked);
				Scenes->AddRow(TEXT("Ending_901"), Row);
				if (const URunSceneSubsystem* Sub = W()->GetGameInstance()->GetSubsystem<URunSceneSubsystem>())
				{
					for (const FRunSceneLine& Line : Sub->BuildScene(TEXT("Ending"), Sub->MakeRunContext()))
					{
						if (Line.RowName == FName(TEXT("Ending_901")))
						{
							SceneText = Line.Text;
							bScene = Plain(Line.Text);
						}
					}
				}
				Scenes->RemoveRow(TEXT("Ending_901"));
			}
			Check(bScene, FString::Printf(TEXT("marks: in a text scene (StdCore's) the word is plain, no mark shown: \"%s\""), *SceneText));
			// A travel label (StdCore's travel screen): its reading time that of the text without marks.
			bool bLabel = false;
			FString LabelText;
			if (UDataTable* Messages = FixtureMessages())
			{
				const TArray<FName> Rows = UTextChannelComponent::FindRows(Messages, ETextTrigger::AreaEntry, 2);
				if (FAIMessageRow* Row = Rows.Num() > 0 ? Messages->FindRow<FAIMessageRow>(Rows[0], TEXT("Marks"), false) : nullptr)
				{
					const FText Saved = Row->Text;
					Row->Text = FText::FromString(Marked);
					FText Label;
					float Reading = 0.f;
					UHomeAIComponent::BuildTravelLabel(W(), 2, Label, Reading);
					LabelText = Label.ToString();
					bLabel = Plain(LabelText) && FMath::IsNearlyEqual(Reading, Channel()->GetHoldSecondsFor(LabelText.Len()), 0.01f);
					Row->Text = Saved;
				}
			}
			Check(bLabel, FString::Printf(TEXT("marks: as a travel label (StdCore's travel screen) the word is plain, no mark shown, the reading time the text's without marks: \"%s\""), *LabelText));
			// The archive (StdCore's choice list) and a log's surface read the logs and the twin AI's parts the same way.
			bool bArchive = false;
			FString LogText, TwinText;
			UDataTable* Logs = Settings->LoadLogsTable();
			UDataTable* Twin = Settings->LoadTwinAITable();
			FLogRow* Log = Logs ? Logs->FindRow<FLogRow>(TEXT("L_1"), TEXT("Marks"), false) : nullptr;
			FTwinAIRow* Part = Twin ? Twin->FindRow<FTwinAIRow>(TEXT("T_1_1"), TEXT("Marks"), false) : nullptr;
			if (Log && Part)
			{
				const FText SavedLog = Log->Text;
				const FText SavedPart = Part->Text;
				Log->Text = FText::FromString(Marked);
				Part->Text = FText::FromString(Marked);
				FArchiveItem LogItem;
				LogItem.bLog = true;
				LogItem.Number = Log->Order;
				FArchiveItem TwinItem;
				TwinItem.bLog = false;
				TwinItem.Number = Part->Part;
				LogText = UArchiveScreenWidget::GetItemText(LogItem).ToString();
				TwinText = UArchiveScreenWidget::GetItemText(TwinItem).ToString();
				bArchive = !UTextMarksLibrary::HasMarks(LogText) && LogText.Contains(TEXT("red is plain here")) && !UTextMarksLibrary::HasMarks(TwinText)
					&& TwinText.Contains(TEXT("red is plain here"));
				Log->Text = SavedLog;
				Part->Text = SavedPart;
			}
			Check(bArchive, FString::Printf(TEXT("marks: in the archive (StdCore's screen) a log and a twin AI part are plain, no mark shown: \"%s\" | \"%s\""), *LogText, *TwinText));
			// The ending's text and the loss screen.
			bool bEnding = false;
			FString EndingText;
			if (UDataTable* Endings = Settings->LoadEndingsTable())
			{
				if (FEndingRow* Row = Endings->FindRow<FEndingRow>(TEXT("Loss"), TEXT("Marks"), false))
				{
					const FText Saved = Row->Text;
					Row->Text = FText::FromString(Marked);
					EndingText = Settings->GetEndingText(TEXT("Loss")).ToString();
					bEnding = !UTextMarksLibrary::HasMarks(EndingText) && EndingText.Contains(TEXT("red is plain here"));
					Row->Text = Saved;
				}
			}
			Check(bEnding, FString::Printf(TEXT("marks: an ending's text and the loss screen (StdCore's) are plain, no mark shown: \"%s\""), *EndingText));
			Note(Want);
			return 0.f;
		}));
		S.Add(Do(TEXT("marks: the widget back on the player's channel, fixture rows removed"), []()
		{
			if (GMarkChannel)
			{
				GMarkChannel->ClearAll();
			}
			BindWidgetTo(Channel());
			for (const TCHAR* Row : { MarkHomeRow, MarkTwoRow, MarkEngineerRow, MarkEngineerPlainRow })
			{
				FixtureMessages()->RemoveRow(FName(Row));
			}
			GMarkChannel.Reset();
			return 0.2f;
		}));
	}

	static void Build(TArray<FStep>& S)
	{
		// Started with -ExecCmds, the main menu is still fading in: a new run is refused until the flow is idle.
		S.Add(WaitFor(TEXT("main menu ready"), []()
		{
			const UGameInstance* GI = W() ? W()->GetGameInstance() : nullptr;
			const UStdFlowSubsystem* F = GI ? GI->GetSubsystem<UStdFlowSubsystem>() : nullptr;
			return F && !F->IsTransitioning() && W()->GetFirstPlayerController() != nullptr;
		}, 30.f, []() { return 0.5f; }));
		S.Add(Do(TEXT("setup"), []()
		{
			if (!Run() || !Home() || !Energy() || Act() != 0)
			{
				Check(false, TEXT("needs a fresh PIE in MainMenu (act 0) with the run, home and energy subsystems"));
				return -1.f;
			}
			GRun.Text.Reset(NewObject<UTlsTextTestListener>());
			GRun.Text->bUseRealClock = true;
			GRun.Jumps.Reset(NewObject<UTlsHomeTestListener>());
			GRun.Warnings = MakeShared<FWarningCounter>();
			GLog->AddOutputDevice(GRun.Warnings.Get());
			NarrativeFixture::Install(W());
			Note(FString::Printf(TEXT("tables: messages %s, endings %s"), *GetNameSafe(UTheLastShiftSettings::Get()->LoadAIMessagesTable()),
				*GetNameSafe(UTheLastShiftSettings::Get()->LoadEndingsTable())));
			GRun.TravelFrom = W();
			const bool bStarted = Run()->StartNewRun();
			Check(bStarted, TEXT("new run started (save cleared, battery 1)"));
			return bStarted ? 0.f : -1.f;
		}));
		S.Add(WaitArrival(TEXT("new run: area 1"), 1));
		S.Add(Do(TEXT("input after the travel"), []()
		{
			TimeStateDebug::LogInputReport(W(), *GRun.Name);
			Check(TimeStateDebug::BuildInputReport(W()).IsGameReady(), TEXT("input after the travel to area 1: game ready"));
			return 0.f;
		}));

		// Criterion 10 (area start) and 9 (Normal time only).
		S.Add(WaitFor(TEXT("area 1: the first AreaStart row is being typed"), []()
		{
			const UTextChannelComponent* C = Channel();
			return C && C->GetCurrentRowName() == FName(TEXT("A1_AreaStart_1")) && C->GetVisibleText().Len() >= 12;
		}, 20.f, []()
		{
			UTextChannelComponent* C = Channel();
			const UTextChannelWidget* Widget = FindWidget<UTextChannelWidget>(W());
			Check(Widget && Widget->IsShown() && Widget->GetShownText() == C->GetVisibleText(), FString::Printf(TEXT("the widget shows the channel's text: \"%s\""),
				Widget ? *Widget->GetShownText() : TEXT("<no widget>")));
			GRun.SavedStarts = Starts();
			StopTime();
			Check(!C->IsVisible() && C->GetVisibleText().IsEmpty() && Widget && !Widget->IsShown(),
				TEXT("a Stop during a message hides it at once (channel and widget)"));
			return 1.0f;
		}));
		S.Add(Do(TEXT("stopped: nothing visible"), []()
		{
			const UTextChannelComponent* C = Channel();
			const UTextChannelWidget* Widget = FindWidget<UTextChannelWidget>(W());
			Check(IsStopped() && !C->IsVisible() && C->GetVisibleText().IsEmpty() && !Widget->IsShown() && C->GetCurrentRowName() == FName(TEXT("A1_AreaStart_1")),
				FString::Printf(TEXT("1 s Stopped: nothing visible, current message kept (%s), %d queued"), *C->GetCurrentRowName().ToString(), C->GetQueuedCount()));
			ResumeTime();
			Check(C->IsVisible() && C->GetVisibleText().Len() <= 1 && C->GetCurrentRowName() == FName(TEXT("A1_AreaStart_1")) && Starts() == GRun.SavedStarts,
				FString::Printf(TEXT("Resume: the same message restarts from its first character (\"%s\")"), *C->GetVisibleText()));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("area 1: every AreaStart row"), []()
		{
			const UTextChannelComponent* C = Channel();
			const int32 Rows = UTextChannelComponent::FindRows(UTheLastShiftSettings::Get()->LoadAIMessagesTable(), ETextTrigger::AreaStart, 1).Num();
			return Rows > 0 && StartsOf(TEXT("AreaStart")) >= Rows && C && !C->IsBusy();
		}, 60.f, []()
		{
			const TArray<FName> Rows = UTextChannelComponent::FindRows(UTheLastShiftSettings::Get()->LoadAIMessagesTable(), ETextTrigger::AreaStart, 1);
			const FString Want = FString::JoinBy(Rows, TEXT(","), [](const FName& N) { return N.ToString(); });
			const FString Got = FString::JoinBy(GRun.Text->Started, TEXT(","), [](const FName& N) { return N.ToString(); });
			Check(Got == Want, FString::Printf(TEXT("area 1 shows the %d AreaStart rows of the table in order: %s (expected %s)"), Rows.Num(), *Got, *Want));
			return 1.0f;
		}));

		// Criterion 9: pushed while Stopped, it waits for Normal time.
		S.Add(Do(TEXT("push while Stopped"), []()
		{
			GRun.SavedStarts = Starts();
			StopTime();
			Channel()->PushRow(TEXT("A1_Spend_1"), SampleContext(W(), TOptional<double>()));
			return 1.0f;
		}));
		S.Add(Do(TEXT("push while Stopped: waits"), []()
		{
			Check(Starts() == GRun.SavedStarts && !Channel()->IsVisible() && Channel()->GetQueuedCount() == 1,
				FString::Printf(TEXT("a message pushed while Stopped waits (%d started, %d queued)"), Starts() - GRun.SavedStarts, Channel()->GetQueuedCount()));
			ResumeTime();
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("push while Stopped: shown in Normal time"), []() { return Starts() > GRun.SavedStarts; }, 3.f, []()
		{
			Check(LastStarted() == FName(TEXT("A1_Spend_1")) && !IsStopped(), TEXT("the waiting message starts in Normal time"));
			return 0.f;
		}));
		S.Add(WaitIdle(TEXT("after the waiting message")));

		// Criterion 10: first energy, once.
		S.Add(Do(TEXT("first banking: stop and collect"), []()
		{
			GRun.SavedStarts = Starts();
			Check(Energy()->GetBankedEnergy() == 0, FString::Printf(TEXT("banked energy is 0 before (%d)"), Energy()->GetBankedEnergy()));
			StopTime();
			Energy()->AddSessionEnergy(1);
			return 0.3f;
		}));
		S.Add(Do(TEXT("first banking: resume"), []() { ResumeTime(); return 0.f; }));
		S.Add(WaitFor(TEXT("first banking: FirstEnergy"), []() { return Starts() > GRun.SavedStarts; }, 3.f, []()
		{
			Check(LastStarted() == FName(TEXT("A1_FirstEnergy_1")) && StartsOf(TEXT("FirstEnergy")) == 1 && Energy()->GetBankedEnergy() == 1,
				FString::Printf(TEXT("the first banked energy shows A1_FirstEnergy_1 once (%s, banked %d)"), *LastStarted().ToString(), Energy()->GetBankedEnergy()));
			return 0.f;
		}));
		S.Add(WaitIdle(TEXT("after FirstEnergy")));
		S.Add(Do(TEXT("second banking: stop and collect"), []() { StopTime(); Energy()->AddSessionEnergy(1); return 0.3f; }));
		S.Add(Do(TEXT("second banking: resume"), []() { ResumeTime(); return 0.f; }));
		AddSilence(S, TEXT("second banking in the same map"), 2.f);

		// Criterion 11 and 15: the layout at a terminal, then a payment.
		S.Add(WaitIdle(TEXT("before the terminal")));
		S.Add(Do(TEXT("terminal: place the pawn"), []()
		{
			APowerTerminal* T = Terminal();
			if (!T)
			{
				Check(false, TEXT("area 1 has a terminal with something to power"));
				return -1.f;
			}
			PlacePawn(T->GetActorLocation() + T->GetActorForwardVector() * 110.f, T->GetActorLocation() + FVector(0.f, 0.f, 60.f));
			if (Energy()->GetBankedEnergy() < T->GetCost())
			{
				Energy()->AddBankedEnergy(T->GetCost() - Energy()->GetBankedEnergy());
			}
			Channel()->PushRow(TEXT("A1_JumpReturn_1"), SampleContext(W(), TOptional<double>()));
			return 0.f;
		}));
		S.Add(WaitFor(TEXT("layout: a message and the Interact prompt"), []()
		{
			const UInteractPromptWidget* Prompt = FindWidget<UInteractPromptWidget>(W());
			return Channel()->GetVisibleText().Len() >= 60 && Prompt && Prompt->GetMode() == EInteractPromptMode::Power;
		}, 10.f, []()
		{
			const UTextChannelWidget* Text = FindWidget<UTextChannelWidget>(W());
			const UInteractPromptWidget* Prompt = FindWidget<UInteractPromptWidget>(W());
			const FBox2D TextRect = Text ? Text->GetShownRect() : FBox2D(ForceInit);
			const FBox2D PromptRect = Prompt && Prompt->WidgetTree ? RectOf(Prompt->WidgetTree->FindWidget(TEXT("Border_Prompt"))) : FBox2D(ForceInit);
			FBox2D RingRect(ForceInit);
			TArray<UUserWidget*> Cues;
			UWidgetBlueprintLibrary::GetAllWidgetsOfClass(W(), Cues, UUserWidget::StaticClass(), false);
			for (UUserWidget* Cue : Cues)
			{
				if (Cue && Cue->WidgetTree)
				{
					Cue->WidgetTree->ForEachWidget([&RingRect](UWidget* Child)
					{
						if (Cast<UStdRadialProgress>(Child) && Child->IsVisible())
						{
							RingRect += RectOf(Child);
						}
					});
				}
			}
			const bool bPromptOverlap = TextRect.bIsValid && PromptRect.bIsValid && TextRect.Intersect(PromptRect);
			const bool bRingOverlap = TextRect.bIsValid && RingRect.bIsValid && TextRect.Intersect(RingRect);
			Check(TextRect.bIsValid && PromptRect.bIsValid && !bPromptOverlap && !bRingOverlap,
				FString::Printf(TEXT("layout: message %s, Interact prompt %s (\"%s\"), visible rings %s: no overlap"), *RectLine(TextRect), *RectLine(PromptRect),
					Prompt ? *Prompt->GetShownText() : TEXT(""), *RectLine(RingRect)));
			Shot(TEXT("Layout_Message_Prompt_Terminal"));
			return 1.0f;
		}));
		S.Add(Do(TEXT("terminal: pay"), []()
		{
			Channel()->ClearAll();
			GRun.SavedStarts = Starts();
			const bool bPaid = Terminal() && Terminal()->TryActivate(Pawn());
			Check(bPaid && Starts() == GRun.SavedStarts + 1 && LastStarted() == FName(TEXT("A1_Spend_1")),
				FString::Printf(TEXT("a successful payment shows A1_Spend_1 (paid %d, %s)"), bPaid ? 1 : 0, *LastStarted().ToString()));
			return 0.f;
		}));
		S.Add(WaitIdle(TEXT("after the payment")));
		S.Add(Do(TEXT("terminal: refused"), []()
		{
			Energy()->RestoreBankedEnergy(0);
			GRun.SavedStarts = Starts();
			APowerTerminal* T = nullptr;
			for (TActorIterator<APowerTerminal> It(W()); It; ++It) { T = *It; break; }
			const bool bPaid = T && T->TryActivate(Pawn());
			Note(FString::Printf(TEXT("refused payment at %s: %d"), *GetNameSafe(T), bPaid ? 0 : 1));
			return 0.f;
		}));
		AddSilence(S, TEXT("a refused payment"), 1.5f);

		// Criterion 8, act 1: no message on a plain Resume (all the ones above) or a rewind; one on a graze.
		S.Add(Do(TEXT("no JumpReturn so far"), []()
		{
			Check(StartsOf(TEXT("JumpReturn_")) == 1 && GRun.Jumps->Jumps == 0,
				FString::Printf(TEXT("plain Resumes: no jump and no JumpReturn but the one pushed for the layout (%d jumps)"), GRun.Jumps->Jumps));
			return 0.f;
		}));
		AddContact(S, TEXT("act 1 rewind"));
		S.Add(Do(TEXT("act 1 rewind: no jump"), []()
		{
			Check(GRun.Jumps->Jumps == GRun.SavedJumps, TEXT("an act 1 contact rewinds without a jump"));
			return 0.f;
		}));
		// Brief 20: the run's first contact found the entity: the home AI's EntityContact row, then its EntityFound row.
		S.Add(WaitFor(TEXT("act 1 rewind: the first contact's rows"), []()
		{
			const UTextChannelComponent* C = Channel();
			return Starts() >= GRun.SavedStarts + 2 && C && !C->IsBusy();
		}, 40.f, []()
		{
			FString Rows;
			for (int32 I = GRun.SavedStarts; I < Starts(); ++I)
			{
				Rows += (Rows.IsEmpty() ? TEXT("") : TEXT(",")) + GRun.Text->Started[I].ToString();
			}
			Check(Rows == TEXT("A1_EntityContact_1,A1_EntityFound_1") && Run()->HasFirstContact() && Run()->IsEntityFound(),
				FString::Printf(TEXT("act 1 rewind: the first contact of the run says A1_EntityContact_1 then A1_EntityFound_1, no return message (%s)"), *Rows));
			return 0.f;
		}));
		S.Add(Do(TEXT("act 1 graze: stop"), []()
		{
			AEntity* E = Entity();
			GRun.SavedGrazeRadius = E->GrazeRadius;
			E->GrazeRadius = 400.f;
			StopTime();
			return E->SpawnNow(E->MinSpawnDistance) ? 0.1f : -1.f;
		}));
		S.Add(Do(TEXT("act 1 graze: place the pawn"), []()
		{
			AEntity* E = Entity();
			APawn* P = Pawn();
			const TArray<FVector> Path = E->GetCurrentPath();
			FVector Target = Path.Num() > 0 ? Path.Last() : E->GetFigureLocation();
			float Left = 300.f;
			for (int32 I = 1; I < Path.Num(); ++I)
			{
				const float Leg = FVector::Dist(Path[I - 1], Path[I]);
				if (Leg >= Left)
				{
					Target = FMath::Lerp(Path[I - 1], Path[I], Leg > 0.f ? Left / Leg : 0.f);
					break;
				}
				Left -= Leg;
			}
			const float FeetToActor = P->GetActorLocation().Z - P->GetNavAgentLocation().Z;
			P->SetActorLocation(Target + FVector(0.f, 0.f, FeetToActor + 2.f), false, nullptr, ETeleportType::TeleportPhysics);
			GRun.SavedStarts = Starts();
			GRun.SavedJumps = GRun.Jumps->Jumps;
			return 0.05f;
		}));
		S.Add(Do(TEXT("act 1 graze: resume"), []()
		{
			ResumeTime();
			Entity()->GrazeRadius = GRun.SavedGrazeRadius;
			return 0.f;
		}));
		S.Add(CheckJumpMessage(TEXT("act 1 graze"), 1));

		// Criterion 13: the same row at four battery levels.
		for (const double Battery : { 0.65, 0.35, 0.05, 0.02 })
		{
			const FString Label = FString::Printf(TEXT("battery %.2f"), Battery);
			S.Add(WaitIdle(Label));
			S.Add(Do(Label + TEXT(": push"), [Battery]()
			{
				Home()->RestoreState(Battery, Home()->GetHomeSecondsElapsed());
				GRun.SavedStarts = Starts();
				Channel()->PushRow(TEXT("A1_JumpReturn_1"), SampleContext(W(), TOptional<double>()));
				return 0.f;
			}));
			if (Battery >= 0.03)
			{
				const ETextDegradation Want = Battery >= 0.40 ? ETextDegradation::NoArticles : Battery >= 0.10 ? ETextDegradation::Abbreviated : ETextDegradation::Scattered;
				S.Add(WaitFor(Label + TEXT(": typed"), []()
				{
					const UTextChannelComponent* C = Channel();
					return Starts() > GRun.SavedStarts && C->GetVisibleText().Len() > 0 && C->GetVisibleText().Len() == C->GetCurrentText().Len();
				}, 30.f, [Label, Want]()
				{
					const double Seconds = GRun.Text->LastTypingSeconds;
					const FString Text = GRun.Text->StartedTexts.Last();
					GRun.TypingSeconds.Add(Label, Seconds);
					GRun.TypingRate.Add(Label, Seconds > 0.0 ? Text.Len() / Seconds : 0.0);
					Check(GRun.Text->StartedLevels.Last() == Want && LastStarted() == FName(TEXT("A1_JumpReturn_1")),
						FString::Printf(TEXT("%s: A1_JumpReturn_1 at %s, %d characters typed in %.2f s (%.1f chars/s): \"%s\""), *Label,
							LexToString(GRun.Text->StartedLevels.Last()), Text.Len(), Seconds, Seconds > 0.0 ? Text.Len() / Seconds : 0.0, *Text));
					return 0.f;
				}));
			}
			else
			{
				AddSilence(S, Label + TEXT(": Silent"), 2.f);
			}
		}
		S.Add(Do(TEXT("battery: slower typing"), []()
		{
			const double Fast = GRun.TypingRate.FindRef(TEXT("battery 0.65"));
			const double Slow = GRun.TypingRate.FindRef(TEXT("battery 0.05"));
			Check(Slow > 0.0 && Fast > Slow * 1.5, FString::Printf(TEXT("typing at 0.05 (%.1f chars/s, %.2f s) is slower than at 0.65 (%.1f chars/s, %.2f s)"), Slow,
				GRun.TypingSeconds.FindRef(TEXT("battery 0.05")), Fast, GRun.TypingSeconds.FindRef(TEXT("battery 0.65"))));
			return 0.f;
		}));

		AddEngineerVoice(S);
		AddMarks(S);

		// Criterion 12: travel labels; criterion 8 in act 2; criterion 10 in areas 2 to 4.
		AddTravel(S, 1, 1.0, true, TEXT("Travel_Area1_to_Area2_Full"));
		S.Add(Do(TEXT("input after the travel to area 2"), []()
		{
			TimeStateDebug::LogInputReport(W(), *GRun.Name);
			Check(TimeStateDebug::BuildInputReport(W()).IsGameReady(), TEXT("input after the travel to area 2: game ready"));
			return 0.f;
		}));
		AddContact(S, TEXT("act 2 contact"));
		S.Add(CheckJumpMessage(TEXT("act 2 contact"), 2));
		AddTravel(S, 2, 0.35, true, TEXT("Travel_Area2_to_Area3_Abbreviated"));
		AddTravel(S, 3, 0.02, false, TEXT("Travel_Area3_to_Area4_Silent"));

		// Criterion 14: the loss.
		S.Add(WaitIdle(TEXT("before the loss")));
		S.Add(Do(TEXT("loss: queue two messages, then a jump to zero"), []()
		{
			Home()->RestoreState(0.5, Home()->GetHomeSecondsElapsed());
			Channel()->PushRow(TEXT("A4_Spend_1"), SampleContext(W(), TOptional<double>()));
			Channel()->PushRow(TEXT("A4_JumpReturn_2"), SampleContext(W(), TOptional<double>()));
			Home()->RestoreState(0.02, Home()->GetHomeSecondsElapsed());
			Note(FString::Printf(TEXT("before the loss: busy %d, %d queued"), Channel()->IsBusy() ? 1 : 0, Channel()->GetQueuedCount()));
			Home()->ApplyJump(EHomeJumpCause::Contact, 4, 1.f);
			return 0.5f;
		}));
		S.Add(Do(TEXT("loss: channel and screen"), []()
		{
			const UTextChannelComponent* C = Channel();
			const UTextChannelWidget* Widget = FindWidget<UTextChannelWidget>(W());
			const URunActListWidget* Screen = Run()->GetLossScreen();
			const FText Loss = UTheLastShiftSettings::Get()->GetEndingText(TEXT("Loss"));
			Check(Home()->IsRunLost() && C && !C->IsVisible() && !C->IsBusy() && C->GetQueuedCount() == 0 && C->IsSuspended() && Widget && !Widget->IsShown(),
				FString::Printf(TEXT("loss: the channel is hidden and empty (busy %d, %d queued, suspended %d)"), C && C->IsBusy() ? 1 : 0, C ? C->GetQueuedCount() : -1, C && C->IsSuspended() ? 1 : 0));
			Check(Screen && !Loss.IsEmpty() && Screen->GetBody().EqualTo(Loss) && Screen->GetEntryCount() > 0,
				FString::Printf(TEXT("loss screen body is the Loss row in full: \"%s\", above %d entries [%s]"), Screen ? *Screen->GetBody().ToString() : TEXT("<no screen>"),
					Screen ? Screen->GetEntryCount() : 0, *TimeStateDebug::DescribeChoiceList(W())));
			return 1.5f;
		}));
		S.Add(Do(TEXT("loss: screenshot"), []() { Shot(TEXT("Loss_Screen")); return 1.0f; }));
		S.Add(Do(TEXT("main menu: travel"), []()
		{
			GRun.TravelFrom = W();
			const bool bStarted = Run()->ReturnToMainMenu();
			Check(bStarted && Run()->GetLastTravelLabel().IsEmpty() && Run()->GetLastTravelMinCoveredSeconds() == 0.f, TEXT("travel to the main menu has no label"));
			return bStarted ? 0.f : -1.f;
		}));
		S.Add(WaitArrival(TEXT("main menu: arrival"), 0));
		S.Add(Do(TEXT("warnings"), []()
		{
			const int32 Count = GRun.Warnings ? GRun.Warnings->Count : -1;
			Check(Count == 0, FString::Printf(TEXT("no text channel warning during the run (%d%s)"), Count,
				Count > 0 ? *FString::Printf(TEXT(": %s"), *GRun.Warnings->Lines[0]) : TEXT("")));
			return 0.f;
		}));
	}

	static bool StartRun(const FString& Name, TArray<FStep>&& Steps)
	{
		if (GRun.bRunning)
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("%s: %s is already running."), *Name, *GRun.Name);
			return false;
		}
		GRun = FRun();
		// Brief 30: no entity wall for the run (it awakens the entity and measures contacts and grazes).
		if (!GWallsOff)
		{
			EntityWallsTest::SwitchOff(TEXT("tls.TextChannelTest"));
			GWallsOff = true;
		}
		GRun.Name = Name;
		GRun.Steps = MoveTemp(Steps);
		GRun.bRunning = true;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickRun));
		UE_LOG(LogTheLastShift, Log, TEXT("%s started: %d steps."), *Name, GRun.Steps.Num());
		return true;
	}
}

static FAutoConsoleCommandWithWorldAndArgs GTlsTextPushCommand(
	TEXT("tls.Text.Push"),
	TEXT("tls.Text.Push <RowName> [battery]: queues a row of DT_AIMessages on the player's text channel, with the home AI's context (the battery overridden when given)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* InWorld)
	{
		UWorld* World = TimeStateDebug::ResolveGameWorld(InWorld);
		UTextChannelComponent* C = TextDebug::ChannelOf(World);
		if (!C || Args.Num() < 1)
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("tls.Text.Push: needs a game world with a text channel and a row name."));
			return;
		}
		const FTextChannelContext Context = TextDebug::SampleContext(World, TextDebug::OptionalBattery(Args, 1));
		const bool bOk = C->PushRow(FName(*Args[0]), Context);
		UE_LOG(LogTheLastShift, Display, TEXT("tls.Text.Push %s (%s): %s."), *Args[0], *TextDebug::ContextLine(Context), bOk ? TEXT("queued") : TEXT("refused"));
	}));

static FAutoConsoleCommandWithWorldAndArgs GTlsTextTriggerCommand(
	TEXT("tls.Text.Trigger"),
	TEXT("tls.Text.Trigger <JumpReturn|AreaEntry|AreaStart|FirstEnergy|Spend> <act> [battery]: PushTrigger on the player's text channel, with the home AI's context (the battery overridden when given)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* InWorld)
	{
		UWorld* World = TimeStateDebug::ResolveGameWorld(InWorld);
		UTextChannelComponent* C = TextDebug::ChannelOf(World);
		ETextTrigger Trigger;
		if (!C || Args.Num() < 2 || !TextDebug::ParseTrigger(Args[0], Trigger))
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("tls.Text.Trigger: needs a game world with a text channel, a trigger and an act."));
			return;
		}
		const FTextChannelContext Context = TextDebug::SampleContext(World, TextDebug::OptionalBattery(Args, 2));
		const bool bOk = C->PushTrigger(Trigger, FCString::Atoi(*Args[1]), Context);
		UE_LOG(LogTheLastShift, Display, TEXT("tls.Text.Trigger %s %s (%s): %s."), *Args[0], *Args[1], *TextDebug::ContextLine(Context), bOk ? TEXT("queued") : TEXT("nothing"));
	}));

static FAutoConsoleCommandWithWorldAndArgs GTlsTextSayCommand(
	TEXT("tls.Text.Say"),
	TEXT("tls.Text.Say <battery> <text...>: queues a text that is no row on the player's text channel, degraded automatically for the battery."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* InWorld)
	{
		UWorld* World = TimeStateDebug::ResolveGameWorld(InWorld);
		UTextChannelComponent* C = TextDebug::ChannelOf(World);
		if (!C || Args.Num() < 2)
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("tls.Text.Say: needs a game world with a text channel, a battery and a text."));
			return;
		}
		FString Text;
		for (int32 I = 1; I < Args.Num(); ++I)
		{
			Text += (I > 1 ? TEXT(" ") : TEXT("")) + Args[I];
		}
		const FTextChannelContext Context = TextDebug::SampleContext(World, TOptional<double>(FCString::Atod(*Args[0])));
		const bool bOk = C->PushText(Text, Context);
		UE_LOG(LogTheLastShift, Display, TEXT("tls.Text.Say (%s): %s."), *TextDebug::ContextLine(Context), bOk ? TEXT("queued") : TEXT("refused"));
	}));

static FAutoConsoleCommandWithWorldAndArgs GTlsTextPrintCommand(
	TEXT("tls.Text.Print"),
	TEXT("tls.Text.Print <RowName> [stillSeconds jumpSeconds homeSeconds]: prints the row at the five levels (sample context 131 s, 600 s, 212 years by default)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* InWorld)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("tls.Text.Print: needs a row name."));
			return;
		}
		FTextChannelContext Context;
		Context.StoppedSeconds = Args.IsValidIndex(1) ? FCString::Atod(*Args[1]) : 131.0;
		Context.JumpSeconds = Args.IsValidIndex(2) ? FCString::Atod(*Args[2]) : 600.0;
		Context.HomeSecondsElapsed = Args.IsValidIndex(3) ? FCString::Atod(*Args[3]) : 212.0 * 365.25 * 86400.0;
		Context.BatteryFraction = 0.31;
		TextDebug::PrintRow(FName(*Args[0]), Context);
	}));

static FAutoConsoleCommandWithWorld GTlsTextStateCommand(
	TEXT("tls.Text.State"),
	TEXT("tls.Text.State: the player's text channel: suspended, visible, current row and level, queue, visible text."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* InWorld)
	{
		const UTextChannelComponent* C = TextDebug::ChannelOf(TimeStateDebug::ResolveGameWorld(InWorld));
		if (!C)
		{
			UE_LOG(LogTheLastShift, Warning, TEXT("tls.Text.State: no text channel."));
			return;
		}
		UE_LOG(LogTheLastShift, Display, TEXT("tls.Text.State: table %s, suspended %d, visible %d, current '%s' at %s, %d queued, text \"%s\"."),
			*GetNameSafe(C->GetMessageTable()), C->IsSuspended() ? 1 : 0, C->IsVisible() ? 1 : 0, *C->GetCurrentRowName().ToString(), LexToString(C->GetCurrentLevel()),
			C->GetQueuedCount(), *C->GetVisibleText());
	}));

static FAutoConsoleCommandWithWorldAndArgs GTlsTextChannelTestCommand(
	TEXT("tls.TextChannelTest"),
	TEXT("tls.TextChannelTest (fresh PIE in MainMenu; starts a new run and clears the save; reads neutral fixture tables, not Narrative/): area 1's AreaStart rows, a Stop during a message, a push while Stopped, the first banked energy once, the layout at a terminal, a payment and a refusal, a rewind and a graze in act 1, the same row at batteries 0.65/0.35/0.05/0.02, travel labels 1->2 (full), 2->3 (0.35) and 3->4 (0.02), a contact in act 2, the loss and the main menu; in area 1 the marks of a colour named in a text (shots to Saved/Screenshots/Brief57); screenshots in Saved/Screenshots/Brief6."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* InWorld)
	{
		TArray<TextDebug::FStep> Steps;
		TextDebug::Build(Steps);
		TextDebug::StartRun(TEXT("TextChannelTest"), MoveTemp(Steps));
	}));

#endif // !UE_BUILD_SHIPPING
