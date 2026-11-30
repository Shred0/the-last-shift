// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Energy/PowerTerminal.h"
#include "Prologue/HeldDoorWatch.h"
#include "TextChannel/TextChannelComponent.h"
#include "PrologueBriefingTerminal.generated.h"

class UWorld;

/**
 * The home map's terminal by the hangar's entry door: a free terminal ("Power", no cost) that works only after the home
 * AI's briefing, the rows of BriefingGroup (Hologram, said on entering the monitor room), has been said: its last row
 * typed out to its last character in the pawn's text channel (UTextChannelComponent::IsTypedOut while that row is the
 * channel's message, or once it has left it, shown or dropped). The engineer's lines before the group's rows are rows
 * of the briefing: they come before its last row, so it waits for them. With no row in the group it works as soon as the group is asked for,
 * that is as soon as the player has entered the monitor room.
 *
 * Before that it takes no payment and offers none: no Interact prompt, and an Interact does nothing. It shows in scans
 * in the interactable colour in every state, like any terminal. Once paid it offers nothing again (its door closes
 * behind the player and stays closed). Brief 31A: in the home map's return state it offers and takes nothing.
 *
 * Brief 60: while it waits for the briefing (asked for, not yet said) the hangar's door is held: a player within the
 * terminal's reach (IsInRange, where its prompt would show) while the channel still speaks gets the exit's answer, the
 * channel's frame blinks and the Skip line hint shows (FHeldDoorWatch).
 */
UCLASS(Blueprintable)
class THELASTSHIFT_API APrologueBriefingTerminal : public APowerTerminal
{
	GENERATED_BODY()

public:
	APrologueBriefingTerminal();

	/** The group of DT_Prologue that is the briefing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Terminal")
	FName BriefingGroup;

	/** The briefing has been said: the terminal works. */
	UFUNCTION(BlueprintPure, Category = "Terminal")
	bool IsBriefed() const { return bBriefed; }

	/** The briefing group has been asked for (the player has entered the monitor room). */
	UFUNCTION(BlueprintPure, Category = "Terminal")
	bool HasBriefingStarted() const { return bAsked; }

	/**
	 * Brief 63: the run's clock (UTimeStateSubsystem::GetRunSeconds) at the instant the home AI's first row of the briefing
	 * started to be typed (-1: not yet). The engineer's lines before that row are not the home AI's: the start waits for
	 * the row. A first row that leaves the queue without being typed (dropped at Silent, refused by a full queue) starts it
	 * when it would have been typed: once it is no longer queued and the channel is typed out. A group with no row starts
	 * it when the group is asked for; the briefing said by any other way (no text channel) starts it then, at the latest.
	 * The hologram draws its route from it on its own clock (Hologram.RouteDrawSeconds); the terminal's wait does not read it.
	 */
	UFUNCTION(BlueprintPure, Category = "Terminal")
	float GetRouteStartRunSeconds() const { return static_cast<float>(RouteStartRun); }

	/** Brief 63: the home AI's first row of the briefing (None before the group is asked for, or with no row). */
	UFUNCTION(BlueprintPure, Category = "Terminal")
	FName GetFirstHomeRow() const { return FirstHomeRow; }

	/** The run's clock when the terminal became usable (-1: not yet). */
	UFUNCTION(BlueprintPure, Category = "Terminal", meta = (Units = "s"))
	float GetBriefedRunSeconds() const { return static_cast<float>(BriefedRun); }

	/** The terminal has been paid (its door opened). */
	UFUNCTION(BlueprintPure, Category = "Terminal")
	bool HasBeenPaid() const { return bPaid; }

	virtual bool AcceptsPayment() const override { return bBriefed && !bPaid && !bReturnInert; }
	virtual bool OffersPayment() const override { return bBriefed && !bPaid && !bReturnInert && HasUnpoweredTarget(); }

	/** The home map began in its return state: the terminal offers and takes nothing. */
	UFUNCTION(BlueprintPure, Category = "Terminal")
	bool IsInertOnReturn() const { return bReturnInert; }

	/** Brief 60: the held door's watch (the blink and the Skip line hint while the briefing is said). */
	const FHeldDoorWatch& GetHeldDoorWatch() const { return HeldDoor; }

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void HandlePaid(APawn* InstigatorPawn) override;

private:
	void HandleLine(UWorld* World, FName Group);
	void SetBriefed(const TCHAR* Why);

	/** Brief 63: records the route's start (once) at the run's clock now. */
	void StartRoute(const TCHAR* Why);
	void UpdateRouteStart(const class UTextChannelComponent* Channel);

	/** Brief 63: the channel starts to type a message: the home AI's first row of the briefing starts the route at that instant. */
	UFUNCTION()
	void HandleTypingStarted(FName RowName, ETextVoice Voice, bool bRestart);

	TWeakObjectPtr<UTextChannelComponent> BoundChannel;

	FDelegateHandle LineHandle;
	FName LastRow;
	FName FirstHomeRow;
	double RouteStartRun = -1.0;
	bool bAsked = false;
	bool bLastRowSeen = false;
	bool bBriefed = false;
	bool bPaid = false;
	bool bReturnInert = false;
	double BriefedRun = -1.0;
	FHeldDoorWatch HeldDoor;
};
