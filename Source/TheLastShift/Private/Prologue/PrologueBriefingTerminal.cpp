// SPDX-License-Identifier: MIT

#include "Prologue/PrologueBriefingTerminal.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/DataTable.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Narrative/NarrativeRows.h"
#include "Prologue/PrologueLineTrigger.h"
#include "Run/HomeAIComponent.h"
#include "Run/RunSubsystem.h"
#include "Run/TheLastShiftSettings.h"
#include "TextChannel/TextChannelComponent.h"
#include "TextChannel/TextMarks.h"
#include "TheLastShift.h"
#include "Time/TimeStateSubsystem.h"
#include "UObject/ConstructorHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PrologueBriefingTerminal)

APrologueBriefingTerminal::APrologueBriefingTerminal()
{
	PrimaryActorTick.bCanEverTick = true;
	BriefingGroup = PrologueGroups::Hologram;
	Cost = 0;
	// A terminal built on the power terminal with no body of its own: it shows the project's modelled body.
	bModelledBody = true;
}

void APrologueBriefingTerminal::BeginPlay()
{
	Super::BeginPlay();
	bAsked = bLastRowSeen = bBriefed = bPaid = false;
	// Brief 31A: on the way home the hangar's terminal offers and takes nothing.
	bReturnInert = URunSubsystem::IsReturnStateOf(GetWorld());
	BriefedRun = -1.0;
	RouteStartRun = -1.0;
	FirstHomeRow = NAME_None;
	LastRow = NAME_None;
	LineHandle = APrologueLineTrigger::OnAnyLine.AddUObject(this, &APrologueBriefingTerminal::HandleLine);
	UE_LOG(LogTheLastShift, Log, TEXT("%s: %s (group %s)."), *GetName(), bReturnInert ? TEXT("the way home: offers nothing") : TEXT("waits for the briefing before it works"),
		*BriefingGroup.ToString());
}

void APrologueBriefingTerminal::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UTextChannelComponent* Channel = BoundChannel.Get())
	{
		Channel->OnTypingStarted.RemoveDynamic(this, &APrologueBriefingTerminal::HandleTypingStarted);
	}
	BoundChannel.Reset();
	APrologueLineTrigger::OnAnyLine.Remove(LineHandle);
	LineHandle.Reset();
	Super::EndPlay(EndPlayReason);
}

void APrologueBriefingTerminal::HandleLine(UWorld* World, FName Group)
{
	if (World != GetWorld() || Group != BriefingGroup || bAsked)
	{
		return;
	}
	bAsked = true;
	// Brief 63: tick after the pawn's text channel and movement (a row starts in the channel's tick, or in a push from an
	// overlap during the movement), so that the route's start is recorded in the frame its first row starts.
	if (const APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr; PC && PC->GetPawn())
	{
		APawn* Pawn = PC->GetPawn();
		if (UTextChannelComponent* Channel = Pawn->FindComponentByClass<UTextChannelComponent>())
		{
			AddTickPrerequisiteComponent(Channel);
			// The instant a message starts to be typed, wherever it starts (the channel's tick, a push from an overlap).
			Channel->OnTypingStarted.AddUniqueDynamic(this, &APrologueBriefingTerminal::HandleTypingStarted);
			BoundChannel = Channel;
		}
		if (UPawnMovementComponent* Movement = Pawn->GetMovementComponent())
		{
			AddTickPrerequisiteComponent(Movement);
		}
	}
	const UDataTable* Table = UTheLastShiftSettings::Get()->LoadPrologueTable();
	const UDataTable* Engineer = UTheLastShiftSettings::Get()->LoadEngineerLinesTable();
	const TArray<FName> GroupRows = UHomeAIComponent::FindPrologueRows(Table, BriefingGroup);
	// The engineer's lines before a row of the briefing are said before it: the terminal waits for them with its last row.
	int32 EngineerLines = 0;
	for (const FName& RowName : GroupRows)
	{
		EngineerLines += UTextChannelComponent::FindEngineerLines(Engineer, RowName).Num();
	}
	if (GroupRows.IsEmpty())
	{
		StartRoute(TEXT("the briefing group has no row"));
		SetBriefed(TEXT("the briefing group has no row"));
		return;
	}
	// Brief 63: the route starts with the home AI's first row of the group (its rows are the home AI's; the engineer's
	// lines before it are not), by the group and the order, never by the words.
	FirstHomeRow = GroupRows[0];
	LastRow = GroupRows.Last();
	// Its typing may already have started, in the same instant, from the push that asked for the group.
	if (const UTextChannelComponent* Channel = BoundChannel.Get(); Channel && Channel->GetCurrentRowName() == FirstHomeRow)
	{
		StartRoute(*FString::Printf(TEXT("%s started to be typed as the group was asked for"), *FirstHomeRow.ToString()));
	}
	UE_LOG(LogTheLastShift, Log, TEXT("%s: the briefing started (%d rows, %d engineer lines before them); the route starts with %s; works once %s is typed out."), *GetName(),
		GroupRows.Num(), EngineerLines, *FirstHomeRow.ToString(), *LastRow.ToString());
}

void APrologueBriefingTerminal::SetBriefed(const TCHAR* Why)
{
	bBriefed = true;
	// Brief 63: the briefing said starts the route at the latest (its first row was typed or left the queue before).
	StartRoute(Why);
	const UTimeStateSubsystem* TimeState = GetWorld() ? GetWorld()->GetSubsystem<UTimeStateSubsystem>() : nullptr;
	BriefedRun = TimeState ? TimeState->GetRunSeconds() : -1.0;
	UE_LOG(LogTheLastShift, Log, TEXT("%s: briefed (%s, run clock %.3f s): it works now."), *GetName(), Why, BriefedRun);
	SetActorTickEnabled(false);
}

void APrologueBriefingTerminal::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bAsked || bBriefed)
	{
		return;
	}
	const APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	const UTextChannelComponent* Channel = Pawn ? Pawn->FindComponentByClass<UTextChannelComponent>() : nullptr;
	if (!Channel)
	{
		SetBriefed(TEXT("no text channel"));
		return;
	}
	// Brief 60: the hangar's door waits for the briefing: a player within the terminal's reach (where its prompt would show)
	// while the channel still speaks is answered as at an exit's wall (the pawn's one place decides).
	HeldDoor.Update(Pawn, !bReturnInert, IsInRange(Pawn), GetName());
	UpdateRouteStart(Channel);
	bLastRowSeen |= Channel->GetCurrentRowName() == LastRow;
	// The last row shown, or gone from the queue without being shown (dropped at Silent): what came before it is typed out.
	if ((bLastRowSeen || !Channel->IsQueued(LastRow)) && Channel->IsTypedOut())
	{
		SetBriefed(*FString::Printf(TEXT("%s typed out"), *LastRow.ToString()));
	}
}

void APrologueBriefingTerminal::UpdateRouteStart(const UTextChannelComponent* Channel)
{
	if (RouteStartRun >= 0.0 || FirstHomeRow.IsNone())
	{
		return;
	}
	// The home AI's first row being typed; or gone from the queue without being typed (dropped, refused) once what came
	// before it is typed out: the instant it would have started.
	if (Channel->GetCurrentRowName() == FirstHomeRow)
	{
		StartRoute(*FString::Printf(TEXT("%s starts to be typed"), *FirstHomeRow.ToString()));
	}
	else if (!Channel->IsQueued(FirstHomeRow) && Channel->IsTypedOut())
	{
		StartRoute(*FString::Printf(TEXT("%s left the queue without being typed"), *FirstHomeRow.ToString()));
	}
}

void APrologueBriefingTerminal::HandleTypingStarted(FName RowName, ETextVoice Voice, bool bRestart)
{
	if (!bRestart && !FirstHomeRow.IsNone() && RowName == FirstHomeRow)
	{
		StartRoute(*FString::Printf(TEXT("%s starts to be typed"), *FirstHomeRow.ToString()));
	}
}

void APrologueBriefingTerminal::StartRoute(const TCHAR* Why)
{
	if (RouteStartRun >= 0.0)
	{
		return;
	}
	const UTimeStateSubsystem* TimeState = GetWorld() ? GetWorld()->GetSubsystem<UTimeStateSubsystem>() : nullptr;
	RouteStartRun = TimeState ? TimeState->GetRunSeconds() : 0.0;
	UE_LOG(LogTheLastShift, Log, TEXT("%s: the hologram's route starts (%s, run clock %.3f s)."), *GetName(), Why, RouteStartRun);
}

void APrologueBriefingTerminal::HandlePaid(APawn* InstigatorPawn)
{
	bPaid = true;
	Super::HandlePaid(InstigatorPawn);
}
