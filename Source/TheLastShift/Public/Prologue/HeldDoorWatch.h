// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"

class ADoorDevice;
class APawn;

/**
 * Brief 60: a door of the prologue's maps that waits for a group's lines (home's hangar door and its terminal, the
 * arrival's exit door, the way home's door) answers a player who walks up to it while the channel still has something
 * to say, as an area exit's wall does: the pawn's one place (ATestLidarCharacter::NotifyHeldByLines) makes the frame of
 * the channel's box blink and asks for the Skip line hint. Its owner gives it, every frame, whether the door waits for
 * lines now and whether the pawn is at it; it asks once each time the pawn comes to the door while it waits and the
 * channel speaks (away again and back asks again). Nothing of the wait itself changes.
 */
struct THELASTSHIFT_API FHeldDoorWatch
{
	/** Every frame. bWaiting: the door waits for lines now; bAtDoor: the pawn is at it. Logs with What. */
	void Update(APawn* Pawn, bool bWaiting, bool bAtDoor, const FString& What);

	/** The pawn's front (its capsule's edge) within ReachCm of Door's shut panel (its panel's box), horizontally. */
	static bool IsPawnAtPanel(const APawn* Pawn, const ADoorDevice* Door, float ReachCm);

	/** The pawn's front distance from Door's panel (cm), or a large value without one. */
	static float PawnFrontDistance(const APawn* Pawn, const ADoorDevice* Door);

	/** How many times the hold was answered (the pawn came to the door while it waited and the channel spoke). */
	int32 GetAnswers() const { return Answers; }

	/** The pawn is at the door now. */
	bool IsAtDoor() const { return bAtDoor; }

private:
	bool bAtDoor = false;
	bool bAnswered = false;
	int32 Answers = 0;
};
