// SPDX-License-Identifier: MIT

#include "Area/AreaExit.h"

#include "Area/AreaGenerator.h"
#include "Area/AreaTypes.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Run/RunSubsystem.h"
#include "Time/HomeStateSubsystem.h"
#include "Time/TimeStateSubsystem.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AreaExit)

AAreaExit::AAreaExit()
{
	PrimaryActorTick.bCanEverTick = false;

	Volume = CreateDefaultSubobject<UBoxComponent>(TEXT("Volume"));
	SetRootComponent(Volume);
	Volume->SetBoxExtent(FVector(150.f, 200.f, 150.f));
	Volume->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Volume->SetCollisionResponseToAllChannels(ECR_Ignore);
	Volume->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	Volume->SetGenerateOverlapEvents(true);
	Volume->SetCanEverAffectNavigation(false);
	Volume->SetHiddenInGame(true);
}

void AAreaExit::BeginPlay()
{
	Super::BeginPlay();
	Volume->OnComponentBeginOverlap.AddUniqueDynamic(this, &AAreaExit::HandleBeginOverlap);
	if (UTimeStateSubsystem* Time = GetWorld()->GetSubsystem<UTimeStateSubsystem>())
	{
		Time->OnTimeStateChanged.AddUniqueDynamic(this, &AAreaExit::HandleTimeStateChanged);
	}
}

void AAreaExit::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UTimeStateSubsystem* Time = GetWorld() ? GetWorld()->GetSubsystem<UTimeStateSubsystem>() : nullptr)
	{
		Time->OnTimeStateChanged.RemoveDynamic(this, &AAreaExit::HandleTimeStateChanged);
	}
	Super::EndPlay(EndPlayReason);
}

void AAreaExit::TryTravel()
{
	UWorld* World = GetWorld();
	if (bTriggered || !bExitEnabled || !World || !World->IsGameWorld())
	{
		return;
	}
	const APlayerController* Controller = World->GetFirstPlayerController();
	APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	// Inside the box, or past it in the exit corridor (a player who walked past it while Stopped).
	if (!Pawn || (!Volume->IsOverlappingActor(Pawn) && !IsAtOrPastExit(Pawn)))
	{
		return;
	}
	const UTimeStateSubsystem* Time = World->GetSubsystem<UTimeStateSubsystem>();
	if (Time && Time->IsStopped())
	{
		// Brief 53: the player in the trigger while Stopped ends the Stop as the player's own Resume would, then travels
		// (next tick: never inside the time state's or the movement's own broadcast). Past the exit only, the Resume travels.
		if (Volume->IsOverlappingActor(Pawn) && AAreaGenerator::IsAreaReady(World))
		{
			if (!bResumePending)
			{
				UE_LOG(LogArea, Log, TEXT("%s: player inside while Stopped: the Stop ends as on a Resume, then the travel."), *GetName());
				bResumePending = true;
				World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &AAreaExit::ResumeForTravel));
			}
		}
		else
		{
			UE_LOG(LogArea, Log, TEXT("%s: player past it while Stopped: no travel until Resume."), *GetName());
		}
		return;
	}
	if (!AAreaGenerator::IsAreaReady(World))
	{
		return;
	}
	// A Resume's graze jump may have lost the run: the loss comes, no travel.
	if (const UHomeStateSubsystem* Home = UHomeStateSubsystem::Get(this); Home && Home->IsRunLost())
	{
		UE_LOG(LogArea, Log, TEXT("%s: the run is lost: no travel."), *GetName());
		return;
	}
	URunSubsystem* Run = URunSubsystem::Get(this);
	UE_LOG(LogArea, Log, TEXT("%s: player pawn %s inside or past it in Normal time: travel to the next area."), *GetName(), *Pawn->GetName());
#if !UE_BUILD_SHIPPING
	if (bTestHoldTravel)
	{
		++TestTravelRequests;
		bTestLastRequestStopped = Time && Time->IsStopped();
		TestLastRequestFrame = GFrameCounter;
		UE_LOG(LogArea, Log, TEXT("%s: the travel is held by a test (%d requests)."), *GetName(), TestTravelRequests);
		return;
	}
#endif
	OnPlayerEntered.Broadcast(Pawn);
	bTriggered = Run && Run->TravelToNextArea();
}

void AAreaExit::SetExitEnabled(bool bEnabled)
{
	if (bExitEnabled != bEnabled)
	{
		UE_LOG(LogArea, Log, TEXT("%s: switched %s."), *GetName(), bEnabled ? TEXT("on") : TEXT("off"));
	}
	bExitEnabled = bEnabled;
}

bool AAreaExit::IsAtOrPastExit(const APawn* Pawn) const
{
	if (!Pawn || !Volume)
	{
		return false;
	}
	// In the exit's own space: from its near face to RunPastExit beyond its far face, inside its section.
	const FVector Local = GetActorTransform().InverseTransformPositionNoScale(Pawn->GetActorLocation());
	const FVector Extent = Volume->GetUnscaledBoxExtent();
	const float Past = FMath::Clamp(RunPastExit, 0.f, 100000.f);
	return Local.X >= -Extent.X && Local.X <= Extent.X + Past && FMath::Abs(Local.Y) <= Extent.Y && FMath::Abs(Local.Z) <= Extent.Z;
}

void AAreaExit::ResumeForTravel()
{
	bResumePending = false;
	UWorld* World = GetWorld();
	UTimeStateSubsystem* Time = World ? World->GetSubsystem<UTimeStateSubsystem>() : nullptr;
	if (!Time || !Time->IsStopped() || bTriggered || !bExitEnabled)
	{
		return;
	}
	const APlayerController* Controller = World->GetFirstPlayerController();
	const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	if (!Pawn || !Volume->IsOverlappingActor(Pawn))
	{
		return;
	}
	if (Time->IsRunFrozen())
	{
		// Behind the pause menu the player's Resume is refused too: again once the run goes on.
		bResumePending = true;
		World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &AAreaExit::ResumeForTravel));
		return;
	}
	// The player's own Resume (UTimeStateSubsystem::Toggle while Stopped): its graze, its jump, its loss and its sound happen
	// within it, as on any Resume. The travel only after it returns, unless that jump lost the run.
	UE_LOG(LogArea, Log, TEXT("%s: the Stop ends as the player's Resume would (the pawn in the trigger)."), *GetName());
	bResumingForTravel = true;
	Time->Resume(EStopExitReason::Resumed);
	bResumingForTravel = false;
	TryTravel();
}

void AAreaExit::HandleTimeStateChanged(ETimeState NewState, ETimeState OldState, EStopExitReason Reason)
{
	// A Stop begun with the pawn in the trigger ends as on a Resume (deferred to the next tick by TryTravel).
	if ((NewState == ETimeState::Normal && !bResumingForTravel) || NewState == ETimeState::Stopped)
	{
		TryTravel();
	}
}

void AAreaExit::HandleBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex,
	bool bFromSweep, const FHitResult& SweepResult)
{
	const APawn* Pawn = Cast<APawn>(OtherActor);
	if (Pawn && Pawn->IsPlayerControlled())
	{
		TryTravel();
	}
}
