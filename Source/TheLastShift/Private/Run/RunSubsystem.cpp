// SPDX-License-Identifier: MIT

#include "Run/RunSubsystem.h"

#include "Energy/EnergySubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Flow/StdFlowSubsystem.h"
#include "Framework/StdPlayerController.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Run/HomeAIComponent.h"
#include "Run/RunSceneSubsystem.h"
#include "Run/RunActListWidget.h"
#include "Run/TheLastShiftSettings.h"
#include "UI/StdUIStyle.h"
#include "Scan/ScanDirectorComponent.h"
#include "Time/HomeStateSubsystem.h"
#include "Time/TimeStateSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RunSubsystem)

DEFINE_LOG_CATEGORY(LogRun);

void URunSubsystem::SetExitHoldAndHintsOff(bool bOff, const FString& Why)
{
	if (bOff == bExitHoldAndHintsOff)
	{
		return;
	}
	bExitHoldAndHintsOff = bOff;
	UE_LOG(LogRun, Log, TEXT("Run: the exits' hold while a line is said, the held doors' blink and the Stop, Scan and Skip line hints are %s (%s)."),
		bOff ? TEXT("off") : TEXT("on"), *Why);
}

bool URunSubsystem::AreExitHoldAndHintsOffFor(const UObject* WorldContext)
{
	const URunSubsystem* Run = Get(WorldContext);
	return Run && Run->AreExitHoldAndHintsOff();
}

void URunSubsystem::MarkSkipLineUsed()
{
	if (!bSkipLineUsed)
	{
		bSkipLineUsed = true;
		UE_LOG(LogRun, Log, TEXT("Run: the player skipped a message with the Skip line key: its hint is done for this game session."));
	}
}

URunSubsystem* URunSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<URunSubsystem>() : nullptr;
}

void URunSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// Brief 27: the menus' accent is home's tint, the hue of the scan's points; its one owner is SurfaceLook.Home.Tint.
	StdUIStyle::SetAccentColor(UTheLastShiftSettings::Get()->GetSurfaceVariant(true).Tint);
	if (UStdFlowSubsystem* Flow = Collection.InitializeDependency<UStdFlowSubsystem>())
	{
		Flow->OnStateChanged.AddUniqueDynamic(this, &URunSubsystem::HandleFlowStateChanged);
	}
	Collection.InitializeDependency<UEnergySubsystem>();
	if (UHomeStateSubsystem* Home = Collection.InitializeDependency<UHomeStateSubsystem>())
	{
		Home->OnRunLost.AddUniqueDynamic(this, &URunSubsystem::HandleRunLost);
	}
	LoadSave();
}

void URunSubsystem::Deinitialize()
{
	if (UStdFlowSubsystem* Flow = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStdFlowSubsystem>() : nullptr)
	{
		Flow->OnStateChanged.RemoveDynamic(this, &URunSubsystem::HandleFlowStateChanged);
	}
	if (UHomeStateSubsystem* Home = GetGameInstance() ? GetGameInstance()->GetSubsystem<UHomeStateSubsystem>() : nullptr)
	{
		Home->OnRunLost.RemoveDynamic(this, &URunSubsystem::HandleRunLost);
	}
	Super::Deinitialize();
}

int32 URunSubsystem::GetActIndexOf(const UWorld* World)
{
	return World ? UTheLastShiftSettings::Get()->GetActOfMap(World->GetOutermost()->GetName()) : 0;
}

int32 URunSubsystem::GetActIndex() const
{
	return GetActIndexOf(GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr);
}

int32 URunSubsystem::GetPrologueStageOf(const UWorld* World)
{
	return World ? UTheLastShiftSettings::Get()->GetPrologueStageOfMap(World->GetOutermost()->GetName()) : 0;
}

int32 URunSubsystem::GetPrologueStage() const
{
	return GetPrologueStageOf(GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr);
}

bool URunSubsystem::StartNewGame()
{
	const UTheLastShiftSettings* Settings = UTheLastShiftSettings::Get();
	if (!Settings->ArePrologueMapsOn())
	{
		UE_LOG(LogRun, Log, TEXT("New game: the prologue's maps are off, the new run starts at once."));
		return StartNewRun();
	}
	if (!CanTravelNow(TEXT("New game")))
	{
		return false;
	}
	// The prologue's maps are outside the run: nothing is saved there; the run starts for real at the arrival's exit.
	ResetRunState(TEXT("new game, prologue"));
	UE_LOG(LogRun, Log, TEXT("New game: battery 1, home 0 s, banked 0, archive empty, entity not found in memory; save kept (%d snapshots); to the prologue's home."), Snapshots.Num());
	return TravelToLevel(Settings->PrologueHomeMap, false, FText::GetEmpty(), 0.f, TEXT("new game -> prologue home"));
}

bool URunSubsystem::TravelToNextArea()
{
	const UTheLastShiftSettings* Settings = UTheLastShiftSettings::Get();
	const int32 Stage = GetPrologueStage();
	if (Stage == 1 && IsReturnStateOf(GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr))
	{
		// The corridor of the way home: the battery's chamber when it is on, else the ending, as the last area's exit did before.
		if (Settings->IsChoiceChamberOn())
		{
			UE_LOG(LogRun, Log, TEXT("The way home's corridor: the battery's chamber."));
			return TravelToChamber();
		}
		UE_LOG(LogRun, Log, TEXT("The way home's corridor: the ending (the chamber is off)."));
		return TravelToEnding();
	}
	if (Stage == 1)
	{
		// The flight: the travel screen carries the first Flight line.
		FText Label;
		float ReadingSeconds = 0.f;
		const UGameInstance* GameInstance = GetGameInstance();
		UHomeAIComponent::BuildPrologueTravelLabel(GameInstance ? GameInstance->GetWorld() : nullptr, Label, ReadingSeconds);
		return TravelToLevel(Settings->PrologueArrivalMap, false, Label, ReadingSeconds, TEXT("prologue home -> prologue arrival (the flight)"));
	}
	if (Stage == 2)
	{
		UE_LOG(LogRun, Log, TEXT("Prologue arrival left: the new run starts."));
		return StartNewRun();
	}
	const int32 Act = GetActIndex();
	if (Act >= Settings->AreaMaps.Num() && Act > 0)
	{
		// Brief 31A: the way home first, when it is on; else the ending, as before.
		return Settings->IsReturnHomeOn() ? StartReturnHome() : TravelToEnding();
	}
	const int32 Next = Act + 1;
	if (!Settings->AreaMaps.IsValidIndex(Next - 1))
	{
		UE_LOG(LogRun, Error, TEXT("TravelToNextArea: no map for act %d (AreaMaps has %d)."), Next, Settings->AreaMaps.Num());
		return false;
	}
	return TravelTo(Settings->AreaMaps[Next - 1], false, FString::Printf(TEXT("act %d -> act %d"), Act, Next));
}

bool URunSubsystem::TravelToArea(int32 Act)
{
	const UTheLastShiftSettings* Settings = UTheLastShiftSettings::Get();
	if (!Settings->AreaMaps.IsValidIndex(Act - 1))
	{
		UE_LOG(LogRun, Error, TEXT("TravelToArea: no map for act %d (AreaMaps has %d)."), Act, Settings->AreaMaps.Num());
		return false;
	}
	return TravelTo(Settings->AreaMaps[Act - 1], false, FString::Printf(TEXT("act %d -> act %d"), GetActIndex(), Act));
}

bool URunSubsystem::TravelToEnding()
{
	const int32 Act = GetActIndex();
	if (!TravelTo(TSoftObjectPtr<UWorld>(), true, FString::Printf(TEXT("act %d: the ending, in the main menu"), Act)))
	{
		return false;
	}
	if (URunSceneSubsystem* Scenes = GetGameInstance()->GetSubsystem<URunSceneSubsystem>())
	{
		Scenes->SetEndingPending(true);
	}
	return true;
}

bool URunSubsystem::TravelTo(const TSoftObjectPtr<UWorld>& Level, bool bMainMenu, const FString& What)
{
	if (bMainMenu)
	{
		return TravelToLevel(Level, true, FText::GetEmpty(), 0.f, What);
	}
	// The label is the destination act's AreaEntry line, never typed out; it stays at least as long as it takes to read.
	const UGameInstance* GameInstance = GetGameInstance();
	const int32 DestinationAct = UTheLastShiftSettings::Get()->GetActOfMap(Level.ToSoftObjectPath().GetLongPackageName());
	float ReadingSeconds = 0.f;
	FText Label;
	UHomeAIComponent::BuildTravelLabel(GameInstance ? GameInstance->GetWorld() : nullptr, DestinationAct, Label, ReadingSeconds);
	return TravelToLevel(Level, false, Label, ReadingSeconds, What);
}

bool URunSubsystem::TravelToLevel(const TSoftObjectPtr<UWorld>& Level, bool bMainMenu, const FText& Label, float ReadingSeconds, const FString& What, bool bMarkerRightToLeft)
{
	UGameInstance* GameInstance = GetGameInstance();
	UWorld* World = GameInstance ? GameInstance->GetWorld() : nullptr;
	UStdFlowSubsystem* Flow = GameInstance ? GameInstance->GetSubsystem<UStdFlowSubsystem>() : nullptr;
	if (!World || !Flow)
	{
		UE_LOG(LogRun, Error, TEXT("Travel (%s) refused: no world or no StdCore flow."), *What);
		return false;
	}
	if (const UTimeStateSubsystem* Time = World->GetSubsystem<UTimeStateSubsystem>(); Time && Time->IsStopped())
	{
		UE_LOG(LogRun, Warning, TEXT("Travel (%s) refused: time is Stopped (an area is left in Normal time only)."), *What);
		return false;
	}
	bool bStarted = false;
	if (bMainMenu)
	{
		bStarted = Flow->ReturnToMainMenu();
		if (bStarted)
		{
			LastTravelLabel = FText::GetEmpty();
			LastTravelMinCovered = 0.f;
		}
	}
	else
	{
		FStdTravelOptions Options;
		Options.Label = Label;
		Options.MinCoveredSeconds = FMath::Clamp(FMath::Max(UTheLastShiftSettings::Get()->TravelHoldSeconds, ReadingSeconds), 0.f, 60.f);
		Options.bMarkerRightToLeft = bMarkerRightToLeft;
		bStarted = Flow->TravelToLevelWithOptions(Level, Options);
		if (bStarted)
		{
			LastTravelLabel = Options.Label;
			LastTravelMinCovered = Options.MinCoveredSeconds;
		}
	}
	if (bStarted)
	{
		// Only the travel out of the last area opens the ending (TravelToEnding sets it again after this).
		if (URunSceneSubsystem* Scenes = GameInstance->GetSubsystem<URunSceneSubsystem>())
		{
			Scenes->SetEndingPending(false);
		}
		TravelRequestTime = FPlatformTime::Seconds();
		LastTravelCovered = LastTravelReady = LastTravelFadeIn = -1.f;
		LastTravelSteps.Reset();
	}
	UE_LOG(LogRun, Log, TEXT("Travel (%s): %s."), *What, bStarted ? TEXT("started") : TEXT("refused by the flow"));
	return bStarted;
}

void URunSubsystem::NotifyAreaReady(UWorld* World)
{
	const int32 Act = GetActIndexOf(World);
	if (TravelRequestTime >= 0.0)
	{
		LastTravelReady = static_cast<float>(FPlatformTime::Seconds() - TravelRequestTime);
	}
	UE_LOG(LogRun, Log, TEXT("Area entered: act %d (%s)%s."), Act, *GetNameSafe(World),
		LastTravelReady >= 0.f ? *FString::Printf(TEXT(", %.2f s after the travel request"), LastTravelReady) : TEXT(""));
	RecordTravelStep(TEXT("AreaReady"));
	if (Act > 0)
	{
		TakeSnapshot(Act);
	}
	OnAreaEntered.Broadcast(Act);
}

// --- Snapshots and save ---

void URunSubsystem::TakeSnapshot(int32 Act)
{
	const UGameInstance* GameInstance = GetGameInstance();
	const UHomeStateSubsystem* Home = GameInstance ? GameInstance->GetSubsystem<UHomeStateSubsystem>() : nullptr;
	const UEnergySubsystem* Energy = GameInstance ? GameInstance->GetSubsystem<UEnergySubsystem>() : nullptr;
	FAreaSnapshot Snapshot;
	Snapshot.ActIndex = Act;
	Snapshot.BatteryFraction = Home ? Home->GetBatteryFraction() : 1.0;
	Snapshot.HomeSecondsElapsed = Home ? Home->GetHomeSecondsElapsed() : 0.0;
	Snapshot.BankedEnergy = Energy ? Energy->GetBankedEnergy() : 0;
	Snapshot.Archive = Archive;
	Snapshot.bEntityFound = bEntityFound;
	Snapshot.bFirstContact = bFirstContact;

	int32 Discarded = Snapshots.RemoveAll([Act](const FAreaSnapshot& Old) { return Old.ActIndex >= Act; });
	// The return comes after every act: entering an area discards it, as it discards the later acts.
	if (bHasReturnSnapshot)
	{
		bHasReturnSnapshot = false;
		ReturnSnapshot = FAreaSnapshot();
		++Discarded;
		UE_LOG(LogRun, Log, TEXT("Snapshot: the return's entry discarded on entering act %d."), Act);
	}
	Snapshots.Add(Snapshot);
	UE_LOG(LogRun, Log, TEXT("Snapshot: act %d, battery %.4f, home %.0f s, banked %d, archive %d log entries and %d twin parts, entity %s, first contact %s (%d replaced or discarded, %d snapshots)."),
		Act, Snapshot.BatteryFraction, Snapshot.HomeSecondsElapsed, Snapshot.BankedEnergy, Snapshot.Archive.LogOrders.Num(), Snapshot.Archive.TwinPartsPlayed,
		Snapshot.bEntityFound ? TEXT("found") : TEXT("not found"), Snapshot.bFirstContact ? TEXT("happened") : TEXT("not happened"), Discarded, Snapshots.Num());
	WriteSave();
	OnSnapshotsChanged.Broadcast();
}

void URunSubsystem::WriteSave()
{
	URunSaveGame* Save = Cast<URunSaveGame>(UGameplayStatics::CreateSaveGameObject(URunSaveGame::StaticClass()));
	if (!Save)
	{
		bLastSaveOk = false;
		return;
	}
	Save->Version = URunSaveGame::CurrentVersion;
	Save->Snapshots = Snapshots;
	Save->bHasReturn = bHasReturnSnapshot;
	Save->Return = bHasReturnSnapshot ? ReturnSnapshot : FAreaSnapshot();
	bLastSaveOk = UGameplayStatics::SaveGameToSlot(Save, SaveSlotName(), 0);
	++SaveWrites;
	UE_LOG(LogRun, Log, TEXT("Save: %d snapshots%s written to slot '%s' (version %d): %s."), Snapshots.Num(), bHasReturnSnapshot ? TEXT(" and the return's") : TEXT(""), SaveSlotName(),
		URunSaveGame::CurrentVersion, bLastSaveOk ? TEXT("ok") : TEXT("FAILED"));
}

bool URunSubsystem::LoadSave()
{
	Snapshots.Reset();
	bHasReturnSnapshot = false;
	ReturnSnapshot = FAreaSnapshot();
	LoadedSaveVersion = 0;
	if (UGameplayStatics::DoesSaveGameExist(SaveSlotName(), 0))
	{
		if (const URunSaveGame* Save = Cast<URunSaveGame>(UGameplayStatics::LoadGameFromSlot(SaveSlotName(), 0)))
		{
			// Tagged properties: a version 1 file has no archive in its snapshots, which then load with an empty one; a file
			// before version 3 has no entity state, which then loads as not found; a file before version 4 has no first
			// contact, which then loads as not happened.
			LoadedSaveVersion = Save->Version;
			const int32 ActCount = UTheLastShiftSettings::Get()->AreaMaps.Num();
			for (const FAreaSnapshot& Snapshot : Save->Snapshots)
			{
				// One per act, in act order, acts that exist.
				if (Snapshot.ActIndex >= 1 && Snapshot.ActIndex <= ActCount && (Snapshots.IsEmpty() || Snapshot.ActIndex > Snapshots.Last().ActIndex))
				{
					Snapshots.Add(Snapshot);
				}
			}
			// A file before version 5 holds no return: it loads with none (bHasReturn at its default).
			if (Save->bHasReturn)
			{
				bHasReturnSnapshot = true;
				ReturnSnapshot = Save->Return;
				ReturnSnapshot.ActIndex = 0;
			}
		}
		else
		{
			UE_LOG(LogRun, Warning, TEXT("Save: slot '%s' exists but does not load as a run save; ignored."), SaveSlotName());
		}
	}
	UE_LOG(LogRun, Log, TEXT("Save: %d snapshots read from slot '%s' (save version %d)%s."), Snapshots.Num(), SaveSlotName(), LoadedSaveVersion,
		bHasReturnSnapshot ? (HasReturnEntry() ? TEXT(", with the return's entry") : TEXT(", with a return's entry that the way home, off, does not offer")) : TEXT(""));
	OnSnapshotsChanged.Broadcast();
	return HasSavedRun();
}

void URunSubsystem::ClearSave()
{
	Snapshots.Reset();
	bHasReturnSnapshot = false;
	ReturnSnapshot = FAreaSnapshot();
	if (UGameplayStatics::DoesSaveGameExist(SaveSlotName(), 0))
	{
		UGameplayStatics::DeleteGameInSlot(SaveSlotName(), 0);
	}
	UE_LOG(LogRun, Log, TEXT("Save: slot '%s' cleared."), SaveSlotName());
	OnSnapshotsChanged.Broadcast();
}

// --- The suit's archive ---

int32 URunSubsystem::StoreLogEntries(const TArray<int32>& Orders)
{
	int32 Added = 0;
	for (const int32 Order : Orders)
	{
		if (!Archive.LogOrders.Contains(Order))
		{
			Archive.LogOrders.Add(Order);
			++Added;
		}
	}
	UE_LOG(LogRun, Log, TEXT("Archive: %d of %d log entries stored (%d log entries, %d twin parts)."), Added, Orders.Num(), Archive.LogOrders.Num(),
		Archive.TwinPartsPlayed);
	if (Added > 0)
	{
		OnArchiveChanged.Broadcast();
	}
	return Added;
}

bool URunSubsystem::StoreTwinPart(int32 Part)
{
	if (Part != Archive.TwinPartsPlayed + 1)
	{
		UE_LOG(LogRun, Warning, TEXT("Archive: twin part %d refused, the next one is %d."), Part, Archive.TwinPartsPlayed + 1);
		return false;
	}
	Archive.TwinPartsPlayed = Part;
	UE_LOG(LogRun, Log, TEXT("Archive: twin part %d stored (%d log entries, %d twin parts)."), Part, Archive.LogOrders.Num(), Archive.TwinPartsPlayed);
	OnArchiveChanged.Broadcast();
	return true;
}

void URunSubsystem::ClearArchive()
{
	SetArchive(FSuitArchive(), TEXT("cleared"));
}

// --- The entity ---

bool URunSubsystem::MarkEntityFound(const FString& Why, EEntityFoundBy By)
{
	if (bEntityFound)
	{
		return false;
	}
	bEntityFound = true;
	UE_LOG(LogRun, Log, TEXT("Entity found by %s (%s): from the next Stop on its points show in its own colour."), LexToString(By), *Why);
	OnEntityFound.Broadcast(By);
	return true;
}

bool URunSubsystem::MarkFirstContact(const FString& Why)
{
	if (bFirstContact)
	{
		return false;
	}
	bFirstContact = true;
	UE_LOG(LogRun, Log, TEXT("First contact with the entity (%s)."), *Why);
	OnFirstContact.Broadcast();
	return true;
}

void URunSubsystem::SetFirstContact(bool bHappened, const FString& Why)
{
	bFirstContact = bHappened;
	UE_LOG(LogRun, Log, TEXT("First contact (%s): %s."), *Why, bFirstContact ? TEXT("happened") : TEXT("not happened"));
}

void URunSubsystem::SetEntityFound(bool bFound, const FString& Why)
{
	bEntityFound = bFound;
	UE_LOG(LogRun, Log, TEXT("Entity (%s): %s."), *Why, bEntityFound ? TEXT("found") : TEXT("not found"));
}

void URunSubsystem::SetArchive(const FSuitArchive& InArchive, const TCHAR* Why)
{
	Archive = InArchive;
	UE_LOG(LogRun, Log, TEXT("Archive (%s): %d log entries, %d twin parts."), Why, Archive.LogOrders.Num(), Archive.TwinPartsPlayed);
	OnArchiveChanged.Broadcast();
}

bool URunSubsystem::CanTravelNow(const TCHAR* What) const
{
	const UGameInstance* GameInstance = GetGameInstance();
	const UWorld* World = GameInstance ? GameInstance->GetWorld() : nullptr;
	const UStdFlowSubsystem* Flow = GameInstance ? GameInstance->GetSubsystem<UStdFlowSubsystem>() : nullptr;
	if (!World || !Flow || Flow->IsTransitioning())
	{
		UE_LOG(LogRun, Warning, TEXT("%s refused: no world or flow, or a transition is running."), What);
		return false;
	}
	if (const UTimeStateSubsystem* Time = World->GetSubsystem<UTimeStateSubsystem>(); Time && Time->IsStopped())
	{
		UE_LOG(LogRun, Warning, TEXT("%s refused: time is Stopped."), What);
		return false;
	}
	return true;
}

bool URunSubsystem::StartNewRun()
{
	if (!CanTravelNow(TEXT("New run")) || UTheLastShiftSettings::Get()->GetFirstAreaMap().IsNull())
	{
		return false;
	}
	ResetRunState(TEXT("new run"));
	ClearSave();
	UE_LOG(LogRun, Log, TEXT("New run: battery 1, home 0 s, banked 0, archive empty, entity not found, no first contact, save cleared."));
	return TravelToArea(1);
}

void URunSubsystem::ResetRunState(const TCHAR* Why)
{
	UGameInstance* GameInstance = GetGameInstance();
	if (UHomeStateSubsystem* Home = GameInstance ? GameInstance->GetSubsystem<UHomeStateSubsystem>() : nullptr)
	{
		Home->ResetRun();
	}
	if (UEnergySubsystem* Energy = GameInstance ? GameInstance->GetSubsystem<UEnergySubsystem>() : nullptr)
	{
		Energy->RestoreBankedEnergy(0);
	}
	SetArchive(FSuitArchive(), Why);
	SetEntityFound(false, Why);
	SetFirstContact(false, Why);
	SetReturningHome(false, Why);
}

bool URunSubsystem::RestartFromAct(int32 Act)
{
	if (Act == 1)
	{
		return StartNewRun();
	}
	const FAreaSnapshot* Snapshot = Snapshots.FindByPredicate([Act](const FAreaSnapshot& S) { return S.ActIndex == Act; });
	if (!Snapshot)
	{
		UE_LOG(LogRun, Warning, TEXT("Restart from act %d refused: no snapshot for it (%d snapshots)."), Act, Snapshots.Num());
		return false;
	}
	if (!CanTravelNow(*FString::Printf(TEXT("Restart from act %d"), Act)))
	{
		return false;
	}
	const FAreaSnapshot Restored = *Snapshot;
	RestoreRunState(Restored, FString::Printf(TEXT("restart from act %d"), Act));
	SetReturningHome(false, *FString::Printf(TEXT("restart from act %d"), Act));
	int32 Discarded = Snapshots.RemoveAll([Act](const FAreaSnapshot& S) { return S.ActIndex > Act; });
	// The return comes after every act: restarting from one discards it.
	if (bHasReturnSnapshot)
	{
		bHasReturnSnapshot = false;
		ReturnSnapshot = FAreaSnapshot();
		++Discarded;
	}
	UE_LOG(LogRun, Log, TEXT("Restart from act %d: battery %.4f, home %.0f s, banked %d, archive %d log entries and %d twin parts, entity %s, first contact %s; %d later snapshots discarded."),
		Act, Restored.BatteryFraction, Restored.HomeSecondsElapsed, Restored.BankedEnergy, Restored.Archive.LogOrders.Num(), Restored.Archive.TwinPartsPlayed,
		Restored.bEntityFound ? TEXT("found") : TEXT("not found"), Restored.bFirstContact ? TEXT("happened") : TEXT("not happened"), Discarded);
	WriteSave();
	OnSnapshotsChanged.Broadcast();
	return TravelToArea(Act);
}

bool URunSubsystem::ContinueRun()
{
	if (HasReturnEntry())
	{
		// Brief 31A: the latest entry is the return.
		return RestartFromReturn();
	}
	if (Snapshots.IsEmpty())
	{
		UE_LOG(LogRun, Warning, TEXT("Continue refused: no saved run."));
		return false;
	}
	return RestartFromAct(Snapshots.Last().ActIndex);
}

// --- The way home (Brief 31A) ---

void URunSubsystem::RestoreRunState(const FAreaSnapshot& Restored, const FString& Why)
{
	UGameInstance* GameInstance = GetGameInstance();
	if (UHomeStateSubsystem* Home = GameInstance ? GameInstance->GetSubsystem<UHomeStateSubsystem>() : nullptr)
	{
		Home->RestoreState(Restored.BatteryFraction, Restored.HomeSecondsElapsed);
	}
	if (UEnergySubsystem* Energy = GameInstance ? GameInstance->GetSubsystem<UEnergySubsystem>() : nullptr)
	{
		Energy->RestoreBankedEnergy(Restored.BankedEnergy);
	}
	SetArchive(Restored.Archive, *Why);
	SetEntityFound(Restored.bEntityFound, Why);
	SetFirstContact(Restored.bFirstContact, Why);
}

void URunSubsystem::SetReturningHome(bool bReturning, const TCHAR* Why)
{
	if (bReturningHome != bReturning)
	{
		UE_LOG(LogRun, Log, TEXT("The run is %s (%s)."), bReturning ? TEXT("on its way home") : TEXT("no longer on its way home"), Why);
	}
	bReturningHome = bReturning;
}

bool URunSubsystem::IsReturnStateOf(const UWorld* World)
{
	const URunSubsystem* Run = World ? URunSubsystem::Get(World) : nullptr;
	return Run && Run->IsReturningHome() && UTheLastShiftSettings::Get()->IsReturnHomeOn() && GetPrologueStageOf(World) == 1;
}

bool URunSubsystem::HasReturnEntry() const
{
	return bHasReturnSnapshot && UTheLastShiftSettings::Get()->IsReturnHomeOn();
}

bool URunSubsystem::TravelHome(const FString& What)
{
	const UGameInstance* GameInstance = GetGameInstance();
	FText Label;
	float ReadingSeconds = 0.f;
	UHomeAIComponent::BuildReturnTravelLabel(GameInstance ? GameInstance->GetWorld() : nullptr, Label, ReadingSeconds);
	// The flight back: the marker crosses the other way.
	const bool bStarted = TravelToLevel(UTheLastShiftSettings::Get()->PrologueHomeMap, false, Label, ReadingSeconds, What, true);
	if (bStarted)
	{
		SetReturningHome(true, *What);
	}
	return bStarted;
}

bool URunSubsystem::StartReturnHome()
{
	if (!UTheLastShiftSettings::Get()->IsReturnHomeOn())
	{
		UE_LOG(LogRun, Log, TEXT("The way home is off: the ending."));
		return TravelToEnding();
	}
	if (!CanTravelNow(TEXT("The way home")))
	{
		return false;
	}
	return TravelHome(FString::Printf(TEXT("act %d -> home (the flight back)"), GetActIndex()));
}

void URunSubsystem::NotifyReturnEntered(UWorld* World)
{
	if (TravelRequestTime >= 0.0)
	{
		LastTravelReady = static_cast<float>(FPlatformTime::Seconds() - TravelRequestTime);
	}
	RecordTravelStep(TEXT("AreaReady"));
	const UGameInstance* GameInstance = GetGameInstance();
	const UHomeStateSubsystem* Home = GameInstance ? GameInstance->GetSubsystem<UHomeStateSubsystem>() : nullptr;
	const UEnergySubsystem* Energy = GameInstance ? GameInstance->GetSubsystem<UEnergySubsystem>() : nullptr;
	FAreaSnapshot Snapshot;
	Snapshot.ActIndex = 0;
	Snapshot.BatteryFraction = Home ? Home->GetBatteryFraction() : 1.0;
	Snapshot.HomeSecondsElapsed = Home ? Home->GetHomeSecondsElapsed() : 0.0;
	Snapshot.BankedEnergy = Energy ? Energy->GetBankedEnergy() : 0;
	Snapshot.Archive = Archive;
	Snapshot.bEntityFound = bEntityFound;
	Snapshot.bFirstContact = bFirstContact;
	ReturnSnapshot = Snapshot;
	bHasReturnSnapshot = true;
	UE_LOG(LogRun, Log, TEXT("Snapshot: the return (%s), battery %.4f, home %.0f s, banked %d, archive %d log entries and %d twin parts, entity %s, first contact %s (%d act snapshots)."),
		*GetNameSafe(World), Snapshot.BatteryFraction, Snapshot.HomeSecondsElapsed, Snapshot.BankedEnergy, Snapshot.Archive.LogOrders.Num(), Snapshot.Archive.TwinPartsPlayed,
		Snapshot.bEntityFound ? TEXT("found") : TEXT("not found"), Snapshot.bFirstContact ? TEXT("happened") : TEXT("not happened"), Snapshots.Num());
	WriteSave();
	OnSnapshotsChanged.Broadcast();
}

// --- The battery's chamber ---

bool URunSubsystem::IsChamberOf(const UWorld* World)
{
	return World && UTheLastShiftSettings::Get()->IsChamberMap(World->GetOutermost()->GetName());
}

bool URunSubsystem::TravelToChamber()
{
	const UTheLastShiftSettings* Settings = UTheLastShiftSettings::Get();
	if (Settings->ChamberMap.IsNull())
	{
		UE_LOG(LogRun, Error, TEXT("TravelToChamber: no ChamberMap in the settings."));
		return false;
	}
	if (!CanTravelNow(TEXT("The battery's chamber")))
	{
		return false;
	}
	const UGameInstance* GameInstance = GetGameInstance();
	FText Label;
	float ReadingSeconds = 0.f;
	UHomeAIComponent::BuildPassageTravelLabel(GameInstance ? GameInstance->GetWorld() : nullptr, Label, ReadingSeconds);
	// The run stays on its way home: the chamber is part of the return, with no entry of its own.
	return TravelToLevel(Settings->ChamberMap, false, Label, ReadingSeconds, TEXT("home -> the battery's chamber"));
}

bool URunSubsystem::TravelToChosenEnding(FName Ending)
{
	if (Ending.IsNone() || !CanTravelNow(*FString::Printf(TEXT("The ending %s"), *Ending.ToString())))
	{
		return false;
	}
	if (!TravelTo(TSoftObjectPtr<UWorld>(), true, FString::Printf(TEXT("the chamber: the ending %s, in the main menu"), *Ending.ToString())))
	{
		return false;
	}
	if (URunSceneSubsystem* Scenes = GetGameInstance()->GetSubsystem<URunSceneSubsystem>())
	{
		Scenes->SetEndingPending(true);
		Scenes->SetChosenEnding(Ending);
	}
	return true;
}

bool URunSubsystem::RestartFromReturn()
{
	if (!HasReturnEntry())
	{
		UE_LOG(LogRun, Warning, TEXT("Restart from the return refused: no return entry (stored %d, the way home %s)."), bHasReturnSnapshot ? 1 : 0,
			UTheLastShiftSettings::Get()->IsReturnHomeOn() ? TEXT("on") : TEXT("off"));
		return false;
	}
	if (!CanTravelNow(TEXT("Restart from the return")))
	{
		return false;
	}
	const FAreaSnapshot Restored = ReturnSnapshot;
	RestoreRunState(Restored, TEXT("restart from the return"));
	UE_LOG(LogRun, Log, TEXT("Restart from the return: battery %.4f, home %.0f s, banked %d, archive %d log entries and %d twin parts, entity %s, first contact %s; nothing discarded."),
		Restored.BatteryFraction, Restored.HomeSecondsElapsed, Restored.BankedEnergy, Restored.Archive.LogOrders.Num(), Restored.Archive.TwinPartsPlayed,
		Restored.bEntityFound ? TEXT("found") : TEXT("not found"), Restored.bFirstContact ? TEXT("happened") : TEXT("not happened"));
	return TravelHome(TEXT("the return's entry -> home"));
}

bool URunSubsystem::ReturnToMainMenu()
{
	return TravelTo(TSoftObjectPtr<UWorld>(), true, TEXT("main menu"));
}

// --- Loss ---

void URunSubsystem::HandleRunLost()
{
	UGameInstance* GameInstance = GetGameInstance();
	UWorld* World = GameInstance ? GameInstance->GetWorld() : nullptr;
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC)
	{
		UE_LOG(LogRun, Warning, TEXT("Run lost: no player controller to show the loss screen on."));
		return;
	}
	if (AStdPlayerController* StdPC = Cast<AStdPlayerController>(PC))
	{
		StdPC->ResumeGame();
		StdPC->bCanPause = false;
	}
	// Time resumes if a debug jump ended the run while Stopped (the home subsystem ignores that exit).
	if (const UTimeStateSubsystem* Time = World->GetSubsystem<UTimeStateSubsystem>(); Time && Time->IsStopped())
	{
		if (APawn* Pawn = PC->GetPawn())
		{
			if (UScanDirectorComponent* Director = Pawn->FindComponentByClass<UScanDirectorComponent>())
			{
				Director->ForceExit(EStopExitReason::Resumed);
			}
		}
	}
	PC->SetIgnoreMoveInput(true);
	PC->SetIgnoreLookInput(true);
	if (APawn* Pawn = PC->GetPawn())
	{
		Pawn->DisableInput(PC);
	}
	PC->FlushPressedKeys();

	URunActListWidget* Screen = CreateWidget<URunActListWidget>(PC, URunActListWidget::StaticClass());
	if (!Screen)
	{
		return;
	}
	Screen->Configure(ERunActListMode::RunLost);
	Screen->ShowAsRoot(60);
	FInputModeUIOnly InputMode;
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	PC->SetInputMode(InputMode);
	PC->SetShowMouseCursor(true);
	Screen->FocusDefaultWidget();
	LossScreen = Screen;
	UE_LOG(LogRun, Log, TEXT("Run lost in act %d: loss screen shown with %d acts."), GetActIndexOf(World), Snapshots.Num());
}

void URunSubsystem::ReportAreaLoadStep(EAreaLoadStep Step)
{
	UGameInstance* GameInstance = GetGameInstance();
	UStdFlowSubsystem* Flow = GameInstance ? GameInstance->GetSubsystem<UStdFlowSubsystem>() : nullptr;
	if (!Flow)
	{
		return;
	}
	const float Fraction = UTheLastShiftSettings::Get()->TravelProgress.GetFraction(Step);
	Flow->ReportTransitionProgress(Fraction);
	const FName StepName(*StaticEnum<EAreaLoadStep>()->GetNameStringByValue(static_cast<int64>(Step)));
	UE_LOG(LogRun, Log, TEXT("Travel progress: %s reports %.2f (bar %.2f)."), *StepName.ToString(), Fraction, Flow->GetTransitionProgress());
	RecordTravelStep(StepName);
}

void URunSubsystem::RecordTravelStep(FName Step)
{
	const UGameInstance* GameInstance = GetGameInstance();
	const UStdFlowSubsystem* Flow = GameInstance ? GameInstance->GetSubsystem<UStdFlowSubsystem>() : nullptr;
	if (TravelRequestTime < 0.0 || !Flow)
	{
		return;
	}
	FTravelStepRecord& Record = LastTravelSteps.AddDefaulted_GetRef();
	Record.Step = Step;
	Record.Seconds = static_cast<float>(FPlatformTime::Seconds() - TravelRequestTime);
	Record.Progress = Flow->GetTransitionProgress();
	Record.Marker = Flow->GetTransitionMarkerFraction();
}

void URunSubsystem::HandleFlowStateChanged(EStdFlowState NewState)
{
	if (TravelRequestTime < 0.0)
	{
		return;
	}
	const float Since = static_cast<float>(FPlatformTime::Seconds() - TravelRequestTime);
	if (NewState == EStdFlowState::Loading)
	{
		LastTravelCovered = Since;
		RecordTravelStep(TEXT("Covered"));
	}
	else if (NewState == EStdFlowState::WaitingToFadeIn)
	{
		RecordTravelStep(TEXT("MapLoaded"));
	}
	else if (NewState == EStdFlowState::FadingIn)
	{
		LastTravelFadeIn = Since;
		RecordTravelStep(TEXT("FadeIn"));
		UE_LOG(LogRun, Log, TEXT("Travel: black at %.2f s, area ready at %.2f s, fade in at %.2f s after the request (black for %.2f s)."),
			LastTravelCovered, LastTravelReady, LastTravelFadeIn, LastTravelFadeIn - LastTravelCovered);
		TravelRequestTime = -1.0;
	}
	else if (NewState == EStdFlowState::Idle && LastTravelFadeIn < 0.f)
	{
		TravelRequestTime = -1.0;
	}
}
