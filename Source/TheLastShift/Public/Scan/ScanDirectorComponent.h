// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/TimerHandle.h"
#include "LidarPointSource.h"
#include "Time/TimeState.h"
#include "ScanDirectorComponent.generated.h"

class UGameInstance;
class ULidarScanComponent;
class UTimeStateSubsystem;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnDirectedScanStarted, int32, ScanIndex, float, Timestamp);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnDirectedScanCompleted, int32, ScanIndex, float, Timestamp);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnDirectedScanReady);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnDirectedBeat, int32, BeatIndex);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnStopExited, EStopExitReason, Reason, float, StoppedSeconds);

/** Native, global: a director began or is ending play. */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnScanDirectorLifecycle, UScanDirectorComponent* /*Director*/);

/**
 * Drives the owner's ULidarScanComponent from the time state and owns the two clocks of a stop:
 *
 * - Scans: FirstScanDelay after Stop the first scan fires by itself; every later scan comes from RequestScan(),
 *   which only succeeds once ScanCooldown has elapsed since the last scan (requests during the cooldown are
 *   dropped, not queued).
 * - Beat: every BeatInterval from the Stop, OnBeat is broadcast, whether or not the player scans.
 *
 * The two clocks are independent. On Resume every timer is cleared and the scans fade out over ResumeFadeOut.
 * On every Stop the owner's transform (and its controller's view rotation) is recorded as the Stop anchor; Rewind()
 * puts the owner back there and ends the Stop with reason Rewound; ForceExit() ends it with any reason, teleporting only
 * for the rewind reasons.
 * This is the only game object that talks to the lidar plugin, point-source registration included; game systems
 * subscribe to the events here.
 * All clocks use UTimeStateSubsystem::GetRunSeconds (world time, never dilated): while the pause menu freezes the run
 * they and the timer manager stand still, so every timer continues from where it was when the menu closes.
 */
UCLASS(ClassGroup = (TheLastShift), meta = (BlueprintSpawnableComponent))
class THELASTSHIFT_API UScanDirectorComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UScanDirectorComponent();

	// --- Tuning ---

	/** Delay between Stop and the automatic first scan. Read at each Stop. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scan|Tuning", meta = (ClampMin = "0.2", ClampMax = "3.0", Units = "s"))
	float FirstScanDelay = 1.0f;

	/** Minimum time between two scans, measured from the last scan (automatic or requested). Read at each scan. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scan|Tuning", meta = (ClampMin = "0.5", ClampMax = "15.0", Units = "s"))
	float ScanCooldown = 4.5f;

	/** Period of OnBeat, measured from the Stop. Read when each beat is armed, so a live edit applies from the beat after the pending one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scan|Tuning", meta = (ClampMin = "0.5", ClampMax = "15.0", Units = "s"))
	float BeatInterval = 4.5f;

	/** Fade-out applied to all scans on Resume. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scan|Tuning", meta = (ClampMin = "0.0", ClampMax = "2.0", Units = "s"))
	float ResumeFadeOut = 0.4f;

	// --- Actions ---

	/**
	 * Scans now if time is Stopped and the cooldown has elapsed, then restarts the cooldown. Returns true if a scan
	 * was issued. Returns false (and does nothing) during the cooldown, before the automatic first scan, in
	 * Normal time, and while the run is frozen by the pause menu.
	 */
	UFUNCTION(BlueprintCallable, Category = "Scan")
	bool RequestScan();

	/**
	 * Sends the owner back to the Stop anchor (location, rotation and controller view rotation, velocity cleared) and
	 * resumes time with reason Rewound. Whatever listens to the time state restores itself as on any Resume (the
	 * flashlight returns to its pre-Stop state). Returns false and does nothing in Normal time.
	 */
	UFUNCTION(BlueprintCallable, Category = "Scan")
	bool Rewind();

	/**
	 * Ends the Stop with the given reason. Rewound and RewoundAndJumped send the owner back to the Stop anchor first,
	 * as Rewind(); Resumed and Jumped resume where the owner stands. Every reason restores what a Resume restores
	 * (flashlight, scans cleared with ResumeFadeOut, timers cleared). Returns false and does nothing in Normal time.
	 */
	UFUNCTION(BlueprintCallable, Category = "Scan")
	bool ForceExit(EStopExitReason Reason);

	/**
	 * Adds a point source to the owner's lidar scans (see ULidarScanComponent::RegisterPointSource), at the priority
	 * GetPointSourcePriority gives it: when a scan holds more injected points than the lidar accepts, the lowest
	 * priorities are cut.
	 */
	UFUNCTION(BlueprintCallable, Category = "Scan")
	void RegisterPointSource(TScriptInterface<ILidarPointSource> Source);

	/**
	 * Priority of a point source, the one place where priorities are set: the entity first, then residues, then
	 * anything else (0).
	 */
	UFUNCTION(BlueprintPure, Category = "Scan")
	static int32 GetPointSourcePriority(const UObject* Source);

#if !UE_BUILD_SHIPPING
	/** Debug only (tls.SourcePriorityTest): registers Source at an explicit priority, bypassing GetPointSourcePriority. */
	void RegisterPointSourceAtPriorityForTest(TScriptInterface<ILidarPointSource> Source, int32 Priority);

	/** Debug only (tls.Lidar.Channels): every director leaves the lidar's colour channels off while this is set. */
	static bool bChannelsOffForTest;

	/**
	 * Debug only, the one place that switches the scan's wave off for the tests: while it is set for a game instance, every
	 * director of its worlds pushes the wave off (0, 0) to its lidar, at once and before every scan, instead of ScanReveal;
	 * cleared, they push ScanReveal again. Set by the tls.* command hook (ScanRevealDebugCommands.cpp).
	 */
	static void SetRevealOffForTests(const UGameInstance* GameInstance, bool bOff);
	static bool IsRevealOffForTests(const UWorld* World);
#endif

	UFUNCTION(BlueprintCallable, Category = "Scan")
	void UnregisterPointSource(TScriptInterface<ILidarPointSource> Source);

	// --- State ---

	/** True between a Stop and the following Resume. */
	UFUNCTION(BlueprintPure, Category = "Scan|State")
	bool IsScanCycleActive() const { return bCycleActive; }

	/** True when RequestScan() would issue a scan right now. */
	UFUNCTION(BlueprintPure, Category = "Scan|State")
	bool IsScanReady() const;

	/** Seconds until a scan can be requested; 0 when ready or in Normal time. Before the automatic first scan: time until that scan plus the cooldown after it. */
	UFUNCTION(BlueprintPure, Category = "Scan|State", meta = (Units = "s"))
	float GetCooldownRemaining() const;

	/** Cooldown progress: 0 = just scanned (or first scan pending), 1 = ready. 0 in Normal time. */
	UFUNCTION(BlueprintPure, Category = "Scan|State")
	float GetCooldownFraction() const;

	/** Beats broadcast since the current Stop; 0 in Normal time. */
	UFUNCTION(BlueprintPure, Category = "Scan|State")
	int32 GetBeatCount() const { return BeatCount; }

	/** Seconds until the next OnBeat; 0 in Normal time. */
	UFUNCTION(BlueprintPure, Category = "Scan|State", meta = (Units = "s"))
	float GetTimeToNextBeat() const;

	/** Scans issued since the current Stop (automatic and requested); 0 in Normal time. */
	UFUNCTION(BlueprintPure, Category = "Scan|State")
	int32 GetScansThisStop() const { return ScansThisStop; }

	/** True while any of the director's timers (first scan, cooldown, beat) is pending. False after Resume. */
	UFUNCTION(BlueprintPure, Category = "Scan|State")
	bool HasPendingTimers() const;

	UFUNCTION(BlueprintPure, Category = "Scan|State")
	ULidarScanComponent* GetLidarScan() const { return LidarScan; }

	/**
	 * Pushes ScanOcclusion of the project settings (its one owner: occluded intensity, link time, fade time) to the lidar,
	 * applied to every alive scan at once. Also done at BeginPlay and before every scan.
	 */
	UFUNCTION(BlueprintCallable, Category = "Scan")
	void ApplyScanOcclusion();

	/**
	 * Pushes ScanLinks of the project settings (its one owner) to the lidar: mode, neighbours, the longest link of that mode
	 * and angle from the next scan, width and intensity at once. Also done at BeginPlay and before every scan.
	 */
	UFUNCTION(BlueprintCallable, Category = "Scan")
	void ApplyScanLinks();

	/**
	 * Pushes ScanMemory of the project settings (its one owner: ratio and tolerance) to the lidar, from the next scan. Also
	 * done at BeginPlay and before every scan.
	 */
	UFUNCTION(BlueprintCallable, Category = "Scan")
	void ApplyScanMemory();

	/**
	 * Pushes the scan's wave to the lidar, from the next scan: one front from the scan's origin to the scanner's limit
	 * (GetRevealRange) in ScanReveal.Seconds of the project settings (its one owner), as RevealSpeed = Range / Seconds and
	 * RevealMaxSeconds = Seconds. Also done at BeginPlay and before every scan.
	 */
	UFUNCTION(BlueprintCallable, Category = "Scan")
	void ApplyScanReveal();

	/** The scanner's limit the wave runs to, cm: the lidar's MaxRange (its one owner); 0 without a lidar. */
	UFUNCTION(BlueprintPure, Category = "Scan", meta = (Units = "cm"))
	float GetRevealRange() const;

	/** The wave's speed pushed when it is on, cm a second: GetRevealRange() / ScanReveal.Seconds (0 when Seconds is 0). */
	UFUNCTION(BlueprintPure, Category = "Scan")
	float GetRevealSpeed() const;

	/** Owner transform recorded at the last Stop (identity before the first Stop). */
	UFUNCTION(BlueprintPure, Category = "Scan|State")
	FTransform GetStopAnchor() const { return StopAnchor; }

	/** Controller view rotation recorded at the last Stop (the owner's rotation if it has no controller). */
	UFUNCTION(BlueprintPure, Category = "Scan|State")
	FRotator GetStopAnchorViewRotation() const { return StopAnchorViewRotation; }

	/** True once a Stop anchor has been recorded. */
	UFUNCTION(BlueprintPure, Category = "Scan|State")
	bool HasStopAnchor() const { return bHasStopAnchor; }

	/** Capture origin, forward and coverage of every alive scan, oldest first; empty in Normal time. */
	UFUNCTION(BlueprintPure, Category = "Scan|State")
	TArray<FLidarScanContext> GetRecentScanOrigins() const;

	// --- Events ---

	/** Re-broadcast of the lidar component's OnScanStarted (every scan, automatic or requested), the frame it is issued. */
	UPROPERTY(BlueprintAssignable, Category = "Scan|Events")
	FOnDirectedScanStarted OnScanStarted;

	/** Re-broadcast of the lidar component's OnScanCompleted (every scan, automatic or requested). */
	UPROPERTY(BlueprintAssignable, Category = "Scan|Events")
	FOnDirectedScanCompleted OnScanCompleted;

	/** Fires once per cooldown, when a scan becomes available. Never fires in Normal time. */
	UPROPERTY(BlueprintAssignable, Category = "Scan|Events")
	FOnDirectedScanReady OnScanReady;

	/** Fires every BeatInterval from the Stop while Stopped. BeatIndex starts at 1 and equals GetBeatCount(). */
	UPROPERTY(BlueprintAssignable, Category = "Scan|Events")
	FOnDirectedBeat OnBeat;

	/** Fires when a Stop ends, after the director has cleared its timers: why, and how long the Stop lasted. */
	UPROPERTY(BlueprintAssignable, Category = "Scan|Events")
	FOnStopExited OnStopExited;

	/**
	 * Every director's BeginPlay (after its own setup) and EndPlay (before its teardown), in any world. For systems that
	 * outlive a world (game-instance subsystems) and must follow the director of the current one; actors bind to the
	 * player's director directly.
	 */
	static FOnScanDirectorLifecycle OnDirectorBeganPlay;
	static FOnScanDirectorLifecycle OnDirectorEndingPlay;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	UFUNCTION()
	void HandleTimeStateChanged(ETimeState NewState, ETimeState OldState, EStopExitReason Reason);

	UFUNCTION()
	void HandleLidarScanStarted(int32 ScanIndex, float Timestamp);

	UFUNCTION()
	void HandleLidarScanCompleted(int32 ScanIndex, float Timestamp);

	ULidarScanComponent* ResolveLidarScan();
	void RecordStopAnchor();
	void StartCycle();
	void StopCycle();

	void HandleFirstScanTimer();
	void HandleReadyTimer();
	void HandleBeatTimer();

	/**
	 * Pushes the scan colour (the Scan entry of UScanColorChoice, the one owner of the colours a scan shows: the player's
	 * choice over ScanColors) to the lidar, turns its colour channels on and gives the Interactable entry's colour to
	 * channel InteractableScanChannel (the stencil value of terminals and doors), then the occlusion values
	 * (ApplyScanOcclusion), the line values (ApplyScanLinks) and the memory values (ApplyScanMemory).
	 */
	void ApplyScanColor();

	/**
	 * A choice of the legend changed (UScanColorChoice::OnChanged): the two colours pushed again at once, to the lidar's
	 * alive scans too (their captured points and their interactables' channel). Injected points keep the colour they
	 * were uploaded with until the next scan.
	 */
	void HandleScanColorsChanged();

	FDelegateHandle ScanColorsChangedHandle;

	/** Issues the scan and restarts the cooldown from ScanTime. */
	void IssueScan(double ScanTime, bool bAutomatic);

	/** Broadcasts OnScanReady if it has not fired for the current cooldown yet. */
	void MarkReady();

	/** Arms a one-shot timer to fire at an absolute world time (next tick if already past). */
	void SetTimerAt(FTimerHandle& Handle, void (UScanDirectorComponent::*Callback)(), double TargetTime);

	double GetNow() const;
	float GetStopElapsed(double Time) const { return static_cast<float>(Time - StopStartTime); }

	UPROPERTY(Transient)
	TObjectPtr<ULidarScanComponent> LidarScan;

	UPROPERTY(Transient)
	TObjectPtr<UTimeStateSubsystem> TimeState;

	FTimerHandle FirstScanTimer;
	FTimerHandle ReadyTimer;
	FTimerHandle BeatTimer;

	bool bCycleActive = false;

	/** A scan has been issued in this stop, so ReadyTime is meaningful. */
	bool bHasScanned = false;

	/** OnScanReady already fired for the current cooldown. */
	bool bReadyBroadcast = false;

	/** World time of the current Stop. */
	double StopStartTime = 0.0;

	/** World time of the last scan and the duration of the cooldown that started with it. */
	double LastScanTime = 0.0;
	double CurrentCooldown = 0.0;

	/** Scheduled world time of the automatic first scan. */
	double FirstScanTime = 0.0;

	/** Scheduled world time of the next beat. Advanced from its own target, not from the late firing time, so beats don't drift. */
	double NextBeatTime = 0.0;

	int32 BeatCount = 0;
	int32 ScansThisStop = 0;

	FTransform StopAnchor = FTransform::Identity;
	FRotator StopAnchorViewRotation = FRotator::ZeroRotator;
	bool bHasStopAnchor = false;
};
