// SPDX-License-Identifier: MIT

#include "Area/AreaExit.h"

#include "Area/AreaGenerator.h"
#include "Area/AreaTypes.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Debug/TestLidarCharacter.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Run/HomeAIComponent.h"
#include "Run/RunSubsystem.h"
#include "Run/TheLastShiftSettings.h"
#include "TextChannel/TextChannelComponent.h"
#include "Time/HomeStateSubsystem.h"
#include "Time/TimeStateSubsystem.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AreaExit)

AAreaExit::AAreaExit()
{
	// Brief 58: the hold follows the channel every frame, after the channel's own tick.
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	Volume = CreateDefaultSubobject<UBoxComponent>(TEXT("Volume"));
	SetRootComponent(Volume);
	Volume->SetBoxExtent(FVector(150.f, 200.f, 150.f));
	Volume->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Volume->SetCollisionResponseToAllChannels(ECR_Ignore);
	Volume->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	Volume->SetGenerateOverlapEvents(true);
	Volume->SetCanEverAffectNavigation(false);
	Volume->SetHiddenInGame(true);

	// Brief 58: the hold's wall: collision only, blocking the player's pawn and nothing else, never drawn, never in the
	// navmesh. Down (no collision) until the exit is held.
	HoldWall = CreateDefaultSubobject<UBoxComponent>(TEXT("HoldWall"));
	HoldWall->SetupAttachment(Volume);
	HoldWall->SetBoxExtent(FVector(HoldWallHalfDepth, 300.f, 250.f));
	HoldWall->SetCollisionObjectType(ECC_WorldStatic);
	HoldWall->SetCollisionResponseToAllChannels(ECR_Ignore);
	HoldWall->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
	HoldWall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	HoldWall->SetGenerateOverlapEvents(false);
	HoldWall->SetCanEverAffectNavigation(false);
	HoldWall->SetHiddenInGame(true);
	HoldWall->SetVisibility(false);
	HoldWall->CastShadow = false;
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
	// Brief 58: held while the channel speaks: nothing travels; once it has nothing left to say, the tick asks again.
	if (IsHeldByLines())
	{
		UE_LOG(LogArea, Log, TEXT("%s: the player is at the exit while the channel still speaks: held, no travel."), *GetName());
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
	if (!Time || !Time->IsStopped() || bTriggered || !bExitEnabled || IsHeldByLines())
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

// --- Brief 58: the hold while the channel speaks ---

bool AAreaExit::IsChannelSpeaking(const UWorld* World)
{
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	const UTextChannelComponent* Channel = Pawn ? Pawn->FindComponentByClass<UTextChannelComponent>() : nullptr;
	const UHomeAIComponent* HomeAI = Pawn ? Pawn->FindComponentByClass<UHomeAIComponent>() : nullptr;
	// A message typed or held, or waiting in the queue, of any voice; or the entity's lines the home AI pushes next frame.
	return (Channel && Channel->IsBusy()) || (HomeAI && HomeAI->IsEntityFoundMessagePending());
}

bool AAreaExit::IsHeldByLines() const
{
	const UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld() || bTriggered || !bExitEnabled || !UTheLastShiftSettings::Get()->bExitHold
		|| URunSubsystem::AreExitHoldAndHintsOffFor(World))
	{
		return false;
	}
	// Never for ever: a lost run says nothing more.
	if (const UHomeStateSubsystem* Home = UHomeStateSubsystem::Get(World); Home && Home->IsRunLost())
	{
		return false;
	}
	return IsChannelSpeaking(World);
}

void AAreaExit::PlaceHoldWall()
{
	// Across the exit's whole section (and past it into the corridor's walls, floor and ceiling), just in front of its box.
	const FVector Extent = Volume->GetUnscaledBoxExtent();
	HoldWall->SetRelativeLocation(FVector(-Extent.X - HoldWallGap - HoldWallHalfDepth, 0.f, 0.f));
	HoldWall->SetBoxExtent(FVector(HoldWallHalfDepth, Extent.Y + 100.f, Extent.Z + 100.f), false);
}

bool AAreaExit::IsPawnInWallPlace(const APawn* Pawn) const
{
	if (!Pawn)
	{
		return false;
	}
	const UCapsuleComponent* Capsule = Pawn->FindComponentByClass<UCapsuleComponent>();
	const float Radius = Capsule ? Capsule->GetScaledCapsuleRadius() : 40.f;
	const FVector Local = HoldWall->GetComponentTransform().InverseTransformPositionNoScale(Pawn->GetActorLocation());
	const FVector Extent = HoldWall->GetUnscaledBoxExtent();
	return FMath::Abs(Local.X) <= Extent.X + Radius && FMath::Abs(Local.Y) <= Extent.Y && FMath::Abs(Local.Z) <= Extent.Z;
}

void AAreaExit::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UpdateHold();
}

void AAreaExit::UpdateHold()
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return;
	}
	const bool bHeld = IsHeldByLines();
	const APlayerController* Controller = World->GetFirstPlayerController();
	APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	if (bHeld && !bHoldWallUp)
	{
		PlaceHoldWall();
		// Never across the pawn: up once it has left the wall's place.
		if (!IsPawnInWallPlace(Pawn))
		{
			bHoldWallUp = true;
			bPawnAgainstWall = false;
			HoldWall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			UE_LOG(LogArea, Log, TEXT("%s: the channel speaks: the exit is held (its wall is up)."), *GetName());
		}
	}
	else if (!bHeld && bHoldWallUp)
	{
		bHoldWallUp = false;
		bPawnAgainstWall = false;
		HoldWall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		UE_LOG(LogArea, Log, TEXT("%s: the channel has nothing left to say: the exit's wall is down."), *GetName());
	}
	if (bHoldWallUp && Pawn)
	{
		// The pawn walks into the wall: its front within 5 cm of the wall's near face, inside the section; it leaves it
		// beyond 30 cm. Each time it walks into it, the channel's frame blinks (not started over while it blinks).
		const UCapsuleComponent* Capsule = Pawn->FindComponentByClass<UCapsuleComponent>();
		const float Radius = Capsule ? Capsule->GetScaledCapsuleRadius() : 40.f;
		const FVector Local = HoldWall->GetComponentTransform().InverseTransformPositionNoScale(Pawn->GetActorLocation());
		const FVector Extent = HoldWall->GetUnscaledBoxExtent();
		const bool bInSection = FMath::Abs(Local.Y) <= Extent.Y && FMath::Abs(Local.Z) <= Extent.Z;
		const float Gap = static_cast<float>(-Extent.X - (Local.X + Radius));
		if (!bPawnAgainstWall && bInSection && Gap <= 5.f && Local.X < 0.f)
		{
			bPawnAgainstWall = true;
			++HoldBlinkRequests;
			// Brief 60: the pawn's one place answers the hold (the channel's frame blinks, the Skip line hint is asked for).
			UTextChannelComponent* Channel = Pawn->FindComponentByClass<UTextChannelComponent>();
			const bool bWasBlinking = Channel && Channel->IsFrameBlinking();
			ATestLidarCharacter* Character = Cast<ATestLidarCharacter>(Pawn);
			const bool bAnswered = Character ? Character->NotifyHeldByLines(GetName()) : (Channel && Channel->BlinkFrame());
			UE_LOG(LogArea, Log, TEXT("%s: the player walked into the held exit's wall: the channel's frame %s."), *GetName(),
				!bAnswered ? TEXT("does not blink (the hold was not answered)") : bWasBlinking ? TEXT("already blinks") : TEXT("blinks"));
		}
		else if (bPawnAgainstWall && (!bInSection || Gap > 30.f))
		{
			bPawnAgainstWall = false;
		}
	}
	// Released: a player who reached the exit while it was held travels now.
	if (bWasHeld && !bHeld)
	{
		TryTravel();
	}
	bWasHeld = bHeld;
}
