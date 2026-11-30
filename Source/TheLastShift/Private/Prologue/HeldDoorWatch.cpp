// SPDX-License-Identifier: MIT

#include "Prologue/HeldDoorWatch.h"

#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Debug/TestLidarCharacter.h"
#include "Energy/DoorDevice.h"
#include "GameFramework/Pawn.h"
#include "TheLastShift.h"

void FHeldDoorWatch::Update(APawn* Pawn, bool bWaiting, bool bInAtDoor, const FString& What)
{
	if (bInAtDoor && !bAtDoor)
	{
		UE_LOG(LogTheLastShift, Verbose, TEXT("%s: the player is at the held door."), *What);
	}
	bAtDoor = bInAtDoor;
	if (!bAtDoor || !bWaiting)
	{
		// Away again (or the wait is over): the next time the player comes to the door asks again.
		bAnswered = false;
		return;
	}
	if (bAnswered)
	{
		return;
	}
	// The pawn's one place decides: only while the channel still speaks (and the tests' switch is on).
	ATestLidarCharacter* Character = Cast<ATestLidarCharacter>(Pawn);
	if (Character && Character->NotifyHeldByLines(What))
	{
		bAnswered = true;
		++Answers;
	}
}

float FHeldDoorWatch::PawnFrontDistance(const APawn* Pawn, const ADoorDevice* Door)
{
	const UBoxComponent* PanelBox = Door ? Door->GetPanelCollision() : nullptr;
	if (!Pawn || !PanelBox)
	{
		return TNumericLimits<float>::Max();
	}
	// The nearest point of the panel's box to the pawn, horizontally (the box's own height is left out), less the capsule.
	const FTransform& BoxTransform = PanelBox->GetComponentTransform();
	const FVector Local = BoxTransform.InverseTransformPositionNoScale(Pawn->GetActorLocation());
	const FVector Extent = PanelBox->GetScaledBoxExtent();
	const FVector Clamped(FMath::Clamp(Local.X, -Extent.X, Extent.X), FMath::Clamp(Local.Y, -Extent.Y, Extent.Y), Local.Z);
	const double Distance = FVector::Dist2D(BoxTransform.TransformPositionNoScale(Clamped), Pawn->GetActorLocation());
	const UCapsuleComponent* Capsule = Pawn->FindComponentByClass<UCapsuleComponent>();
	return static_cast<float>(Distance) - (Capsule ? Capsule->GetScaledCapsuleRadius() : 40.f);
}

bool FHeldDoorWatch::IsPawnAtPanel(const APawn* Pawn, const ADoorDevice* Door, float ReachCm)
{
	// A shut door only: an opening or open door holds nobody.
	return Door && !Door->IsOpen() && PawnFrontDistance(Pawn, Door) <= ReachCm;
}
