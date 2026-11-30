// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Time/TimeState.h"
#include "AreaExit.generated.h"

class APawn;
class UBoxComponent;
class UPrimitiveComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnAreaExitEntered, APawn*, Pawn);

/**
 * The end of an area's route. When a player-controlled pawn is inside it in Normal time, once the area is ready, it
 * fires OnPlayerEntered and calls URunSubsystem::TravelToNextArea, once. Brief 53: a pawn in its box while time is Stopped
 * (walked in, or there when the Stop begins) ends the Stop at the next tick exactly as the player's own Resume would
 * (UTimeStateSubsystem::Resume(Resumed): its graze, jump, loss and sound as on any Resume), then the travel starts, unless
 * that Resume lost the run; switched off, it does nothing. Resuming past it travels too (Brief 26): a player past it,
 * inside its section and within RunPastExit of its far face, travels at once on the return to Normal time, as if they
 * had walked into it, so no player stands past it in Normal time. It blocks nothing, is invisible and never affects
 * navigation; Volume's box extent is its size (set by the area generator).
 *
 * Brief 58: while the text channel has something still to say (IsChannelSpeaking: a message typed or held on the player's
 * channel, or one waiting in its queue, of any voice, or the entity's lines about to be pushed), the exit lets no one
 * through: HoldWall, a box across the exit's whole section just in front of its box, blocks the player's pawn and nothing
 * else (no trace channel, never drawn, so no scan's capture sees it, never in the navmesh, no point source: the entity
 * and its path know nothing of it), in both time states, and the exit asks no travel. It is down within a frame of the
 * channel having nothing left to say, once the run is lost, with UTheLastShiftSettings::bExitHold off, with the exit
 * switched off and while the tests' switch is off (URunSubsystem::AreExitHoldAndHintsOff); a player inside or past the
 * exit then travels at once, in Normal time (an exit taken while Stopped is as Brief 53 has it). A wall never rises across
 * the pawn: it waits until the pawn has left its place. When the pawn walks into it, the pawn's one place answers the
 * hold (ATestLidarCharacter::NotifyHeldByLines, Brief 60: the channel's frame blinks and the Skip line hint is asked for),
 * once for each time it walks into it. The plan, the layout hash, the validation,
 * the entity and the save know nothing of it.
 */
UCLASS(Blueprintable)
class THELASTSHIFT_API AAreaExit : public AActor
{
	GENERATED_BODY()

public:
	AAreaExit();

	UPROPERTY(BlueprintAssignable, Category = "Area|Events")
	FOnAreaExitEntered OnPlayerEntered;

	UFUNCTION(BlueprintPure, Category = "Area")
	UBoxComponent* GetVolume() const { return Volume; }

	/** True once this exit has asked for the travel. */
	UFUNCTION(BlueprintPure, Category = "Area")
	bool HasTriggered() const { return bTriggered; }

	/**
	 * Brief 31A: switches the exit on or off (on by default). Off, it never travels (the ship's exit on the way home, the
	 * corridor's exit in the home map's departure state).
	 */
	UFUNCTION(BlueprintCallable, Category = "Area")
	void SetExitEnabled(bool bEnabled);

	UFUNCTION(BlueprintPure, Category = "Area")
	bool IsExitEnabled() const { return bExitEnabled; }

	/** Checks whether the player is inside (or past it) in Normal time and travels if so (also called on overlap and on Resume). */
	UFUNCTION(BlueprintCallable, Category = "Area")
	void TryTravel();

	/**
	 * Brief 26: how far the exit corridor runs past the exit's far face. On the return to Normal time a player standing
	 * there, inside the exit's section, travels at once. Set by the area generator (the exit corridor's run past the exit);
	 * set by hand in a hand-built map (Prologue_Arrival). 0 = the exit's own box only.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Area", meta = (ClampMin = "0.0", ClampMax = "100000.0", Units = "cm"))
	float RunPastExit = 0.f;

	/** True when Pawn stands in the exit's box or past it along its forward, within RunPastExit and inside the box's section. */
	UFUNCTION(BlueprintPure, Category = "Area")
	bool IsAtOrPastExit(const APawn* Pawn) const;

	/** Brief 58: the exit is held now: the channel speaks, and the hold applies (see the class comment). */
	UFUNCTION(BlueprintPure, Category = "Area")
	bool IsHeldByLines() const;

	/** Brief 58: the player's text channel has something still to say (the one rule of the hold). */
	static bool IsChannelSpeaking(const UWorld* World);

	/** Brief 58: the hold's wall stands (blocks the pawn) now. */
	UFUNCTION(BlueprintPure, Category = "Area")
	bool IsHoldWallUp() const { return bHoldWallUp; }

	/** Brief 58: the hold's wall (collision only). */
	UBoxComponent* GetHoldWall() const { return HoldWall; }

	/** Brief 58: how many times the pawn walked into the wall and the frame's blink was asked for. */
	int32 GetHoldBlinkRequests() const { return HoldBlinkRequests; }

	/** Brief 58: half the wall's depth and its gap in front of the exit's box. */
	static constexpr float HoldWallHalfDepth = 15.f;
	static constexpr float HoldWallGap = 5.f;

#if !UE_BUILD_SHIPPING
	/** Tests only: while set, a travel the exit would start is counted in TestTravelRequests instead of started. */
	bool bTestHoldTravel = false;
	int32 TestTravelRequests = 0;
	/** Tests only: whether time was Stopped when the last held travel was asked, and that frame. */
	bool bTestLastRequestStopped = false;
	uint64 TestLastRequestFrame = 0;
#endif

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Area")
	TObjectPtr<UBoxComponent> Volume;

	/** Brief 58: the hold's wall: collision only, the player's pawn only, while the exit is held. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Area")
	TObjectPtr<UBoxComponent> HoldWall;

private:
	UFUNCTION()
	void HandleTimeStateChanged(ETimeState NewState, ETimeState OldState, EStopExitReason Reason);

	/** Brief 53: ends the Stop as the player's Resume, the pawn in the box, then asks the travel. */
	void ResumeForTravel();

	bool bTriggered = false;
	bool bExitEnabled = true;
	bool bResumePending = false;
	bool bResumingForTravel = false;

	/** Brief 58: the hold. */
	void UpdateHold();
	void PlaceHoldWall();
	bool IsPawnInWallPlace(const APawn* Pawn) const;
	bool bHoldWallUp = false;
	bool bWasHeld = false;
	bool bPawnAgainstWall = false;
	int32 HoldBlinkRequests = 0;

	UFUNCTION()
	void HandleBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex,
		bool bFromSweep, const FHitResult& SweepResult);
};
