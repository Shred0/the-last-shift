// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Run/TheLastShiftSettings.h"
#include "ScanColorChoice.generated.h"

class UStdUserSettings;

/**
 * A scan colour as the legend's three sliders give it: hue in degrees (0 to 360), saturation and brightness (0 to 1), of
 * the colour as shown on screen (sRGB).
 */
USTRUCT(BlueprintType)
struct THELASTSHIFT_API FScanColorHSV
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scan Colors", meta = (ClampMin = "0.0", ClampMax = "360.0"))
	float Hue = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scan Colors", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Saturation = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scan Colors", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Brightness = 1.f;
};

/**
 * The one owner of what colour each entry of the legend shows now: the player's choice when there is one, the game's own
 * (ScanColors of the project settings) when there is none. The entries are the legend's rows: Scan (a scan's captured
 * points), Residue, Interactable (terminals and doors) and Entity. Everything that shows one of them asks here: the scan
 * director (the scan's points, the interactables' channel), the residues' and the entity's points, the residue's collect
 * ring and the legend's patches. Nothing copies a colour. The ready cue keeps ScanColors.ReadyCue.
 *
 * The player's choices live in the player's settings (StdCore's settings store, GameUserSettings.ini, one for the whole
 * game), one named value for each entry chosen ("ScanColor.<Entry>" = "<hue> <saturation> <brightness>"); never in the
 * run's save or a snapshot. An entry is not chosen until the player changes it. Brightness never goes under
 * UTheLastShiftSettings::LegendMinBrightness. A chosen colour keeps the alpha of the game's own colour of its entry.
 * Set and Clear change the choice in memory and broadcast OnChanged; Save writes the player's settings.
 */
UCLASS()
class THELASTSHIFT_API UScanColorChoice : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	static const FName Scan;
	static const FName Residue;
	static const FName Interactable;
	static const FName Entity;

	/** The four entries, in the legend's order. */
	static const TArray<FName>& GetEntries();
	static bool IsEntry(FName Entry);

	/** The colour Entry shows now (the player's choice, else the game's). Black for an unknown entry. */
	UFUNCTION(BlueprintPure, Category = "Scan Colors")
	static FLinearColor GetColor(FName Entry);

	/** The colour Entry would show with the choices held in Store (a settings object read from a file, for tests). */
	static FLinearColor GetColorIn(const UStdUserSettings& Store, FName Entry);

	/** ScanColors of the project settings with the four entries as they show now (ReadyCue the game's). */
	static FScanColors GetShown();

	/** The game's own colour of Entry (ScanColors). Black for an unknown entry. */
	UFUNCTION(BlueprintPure, Category = "Scan Colors")
	static FLinearColor GetGameColor(FName Entry);

	/** Whether the player has chosen a colour for Entry. */
	UFUNCTION(BlueprintPure, Category = "Scan Colors")
	static bool HasChosen(FName Entry);

	/** Entry's colour as the sliders show it: the player's choice, or the game's colour in hue, saturation and brightness. */
	UFUNCTION(BlueprintPure, Category = "Scan Colors")
	static FScanColorHSV GetHSV(FName Entry);

	/** The player's choice for Entry, in memory (brightness raised to the floor, hue wrapped, saturation clamped). */
	UFUNCTION(BlueprintCallable, Category = "Scan Colors")
	static void SetHSV(FName Entry, const FScanColorHSV& Value);

	/** Entry back to the game's colour, in memory. */
	UFUNCTION(BlueprintCallable, Category = "Scan Colors")
	static void ClearChoice(FName Entry);

	/** Every entry back to the game's colour, and the player's settings written. */
	UFUNCTION(BlueprintCallable, Category = "Scan Colors")
	static void ResetAll();

	/** Writes the player's settings (StdCore's settings store). */
	UFUNCTION(BlueprintCallable, Category = "Scan Colors")
	static void Save();

	/** UTheLastShiftSettings::LegendMinBrightness. */
	UFUNCTION(BlueprintPure, Category = "Scan Colors")
	static float GetMinBrightness();

	/** The name of Entry's value in the settings store. */
	static FString GetStoreKey(FName Entry);

	/** A linear colour as shown (sRGB), in hue, saturation and brightness. */
	static FScanColorHSV ToHSV(const FLinearColor& Linear);

	/** Hue, saturation and brightness of a colour as shown, as the linear colour the renderer is given, with Alpha. */
	static FLinearColor FromHSV(const FScanColorHSV& Value, float Alpha = 1.f);

	/** The value's text in the store, and back (false when the text is not three numbers). */
	static FString Format(const FScanColorHSV& Value);
	static bool Parse(const FString& Text, FScanColorHSV& OutValue);

	/** Hue wrapped to [0, 360), saturation to [0, 1], brightness to [GetMinBrightness(), 1]. */
	static FScanColorHSV Clamped(const FScanColorHSV& Value);

	/** Broadcast after any change of a choice (set, cleared, reset). */
	static FSimpleMulticastDelegate& OnChanged();
};
