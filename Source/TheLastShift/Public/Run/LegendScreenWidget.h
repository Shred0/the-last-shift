// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Components/Button.h"
#include "UI/StdChoiceListWidget.h"
#include "LegendScreenWidget.generated.h"

class UHorizontalBox;
class ULegendScreenWidget;
class USlider;
class UTextBlock;
class UVerticalBox;

/**
 * One patch of the legend: a small field of points in one colour of a scan on black, drawn in code (squares, as the main
 * menu's background draws its points: no mesh, texture, material or particle system). It holds no colour: at every paint
 * it reads the colour of its row from UScanColorChoice (ULegendScreenWidget::GetRowColor), and its sizes from the screen it
 * belongs to.
 */
UCLASS()
class THELASTSHIFT_API ULegendPatchWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	void Configure(ULegendScreenWidget* InOwner, FName InRow);

	/** The row this patch shows (Scan, Residue, Interactable, Entity). */
	FName GetRow() const { return Row; }

	/** The points of every patch, in the patch's own space (0 to 1 on each axis): the same scatter for every row. */
	static const TArray<FVector2f>& GetPoints();

protected:
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

private:
	TWeakObjectPtr<ULegendScreenWidget> Owner;
	FName Row;
};

/** A row of the legend: a button (its patch and its label) that picks the row when clicked or confirmed. */
UCLASS()
class THELASTSHIFT_API ULegendRowButton : public UButton
{
	GENERATED_BODY()

public:
	void InitRow(ULegendScreenWidget* InOwner, int32 InIndex);

	int32 GetRowIndex() const { return RowIndex; }

private:
	UFUNCTION()
	void HandleClicked();

	TWeakObjectPtr<ULegendScreenWidget> Owner;
	int32 RowIndex = INDEX_NONE;
};

/**
 * The colour legend, a page of the game's pause menu (URunPauseMenuWidget's "Legend" entry): StdCore's choice-list screen,
 * as the archive's, with its title, one row for each colour a scan can show, its "Reset" entry and its back entry; the back
 * key and the back entry close it to the pause menu. The rows, in order: the scan's own colour, the residues', the
 * interactables', and, only once the entity has been found (URunSubsystem::IsEntityFound), the entity's; until then nothing
 * says a row is missing. Each row is a button holding a patch of points in its colour (ULegendPatchWidget) and its label;
 * picking a row (a click, or the confirm key on it) shows three sliders under it, hue, saturation and brightness, set to the
 * row's colour now, and moves the focus to the first. The keys move among the rows, the sliders and the entries (Up and
 * Down) and Left and Right change the focused slider; the mouse drags it. A slider moved is the player's choice of that
 * row's colour (UScanColorChoice::SetHSV), which every patch and every scan shows from then on; brightness stops at
 * UTheLastShiftSettings::LegendMinBrightness. "Reset" puts every colour back to the game's (ScanColors) and writes the
 * player's settings; the page also writes them when it closes, if a colour changed. Every word on it comes from
 * URunSceneSubsystem::GetLegendLabel, their one owner. The page holds no colour and no label of its own.
 */
UCLASS()
class THELASTSHIFT_API ULegendScreenWidget : public UStdChoiceListWidget
{
	GENERATED_BODY()

public:
	ULegendScreenWidget(const FObjectInitializer& ObjectInitializer);

	/** The rows the page shows now, in order: Scan, Residue, Interactable, then Entity once the entity has been found. */
	static TArray<FName> ListRows(const UObject* WorldContext);

	/** The colour of Row as it shows now, read from UScanColorChoice, its one owner. Black for an unknown row. */
	static FLinearColor GetRowColor(FName Row);

	/** The sliders' names, in order: Hue, Saturation, Brightness (their labels' keys in GetLegendLabel). */
	static const TArray<FName>& GetSliderNames();

	/**
	 * The pause menu offers the legend in World: everywhere but the prologue's two maps before area 1 (Prologue_Home in
	 * its departure state, Prologue_Arrival), where the player has seen no scan yet.
	 */
	static bool IsOfferedIn(const UWorld* World);

	/** The rows as built when the page opened. */
	int32 GetRowCount() const { return Rows.Num(); }
	FName GetRowName(int32 Index) const { return Rows.IsValidIndex(Index) ? Rows[Index] : NAME_None; }
	/** The row's patch and label side by side (inside its button). */
	UWidget* GetRowWidget(int32 Index) const;
	UButton* GetRowButton(int32 Index) const;
	ULegendPatchWidget* GetPatch(int32 Index) const;
	UTextBlock* GetLabel(int32 Index) const;

	/** Shows the sliders under row Index, set to its colour now, and focuses the first. */
	UFUNCTION(BlueprintCallable, Category = "Run|Legend")
	void PickRow(int32 Index);

	/** The picked row (INDEX_NONE: none yet). */
	int32 GetPickedIndex() const { return PickedIndex; }

	/** Slider Which (0 hue, 1 saturation, 2 brightness), its row and its label. */
	USlider* GetSlider(int32 Which) const;
	UWidget* GetSliderRow(int32 Which) const;
	UTextBlock* GetSliderLabel(int32 Which) const;

	/** The "Reset" entry. */
	UButton* GetResetButton() const { return GetEntryButton(0); }

	/** Size of a patch (UI units, at 1080p). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Run|Legend", meta = (ClampMin = "16.0", ClampMax = "400.0"))
	float PatchWidth = 96.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Run|Legend", meta = (ClampMin = "8.0", ClampMax = "200.0"))
	float PatchHeight = 40.f;

	/** Side of a point of a patch (UI units, at 1080p); drawn on whole pixels, at least 2. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Run|Legend", meta = (ClampMin = "1.0", ClampMax = "16.0"))
	float PointSize = 4.f;

	/** Space between a patch and its label, and between two rows. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Run|Legend", meta = (ClampMin = "0.0", ClampMax = "200.0"))
	float LabelGap = 24.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Run|Legend", meta = (ClampMin = "0.0", ClampMax = "200.0"))
	float RowGap = 16.f;

	/** Space between the last row and the entries. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Run|Legend", meta = (ClampMin = "0.0", ClampMax = "200.0"))
	float RowsBottomGap = 40.f;

	/** The sliders' rows: their indent from the column's left, their label's width, the slider's width and height. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Run|Legend", meta = (ClampMin = "0.0", ClampMax = "400.0"))
	float SliderIndent = 24.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Run|Legend", meta = (ClampMin = "40.0", ClampMax = "400.0"))
	float SliderLabelWidth = 150.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Run|Legend", meta = (ClampMin = "40.0", ClampMax = "800.0"))
	float SliderWidth = 220.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Run|Legend", meta = (ClampMin = "8.0", ClampMax = "100.0"))
	float SliderHeight = 32.f;

	/** What one press of Left or Right moves a slider by: degrees of hue, and a share for saturation and brightness. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Run|Legend", meta = (ClampMin = "0.1", ClampMax = "90.0"))
	float HueStepDegrees = 5.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Run|Legend", meta = (ClampMin = "0.001", ClampMax = "0.5"))
	float ShareStep = 0.05f;

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativePreConstruct() override;
	virtual void NativeDestruct() override;
	virtual void BuildDefaultTree() override;
	virtual void NativeOnEntriesRebuilt() override;
	virtual UWidget* GetDefaultFocusWidget() const override;
	virtual void NativeOnScreenClosing() override;
	virtual FReply NativeOnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;

private:
	void Rebuild();
	void BuildSliders();
	/** Row labels follow their button's state (on the accent fill when focused), after the theme has set them. */
	void FollowButtonForeground();
	/** The sliders' values from the picked row's colour now. */
	void SyncSliders();
	/** The sliders' values given as the picked row's colour (the player's choice). */
	void ApplySliders();
	void SaveIfChanged();

	UFUNCTION()
	void HandleHueChanged(float Value);

	UFUNCTION()
	void HandleSaturationChanged(float Value);

	UFUNCTION()
	void HandleBrightnessChanged(float Value);

	UFUNCTION()
	void HandleChoice(UStdChoiceListWidget* Screen, int32 Index);

	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> Box_Legend;

	UPROPERTY(Transient)
	TArray<TObjectPtr<ULegendRowButton>> RowButtons;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UHorizontalBox>> RowBoxes;

	UPROPERTY(Transient)
	TArray<TObjectPtr<ULegendPatchWidget>> Patches;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> Labels;

	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> Box_Sliders;

	/** One empty box under each row; the picked row's holds Box_Sliders (a panel's AddChild reaches the live widget). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UVerticalBox>> SliderHolders;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UHorizontalBox>> SliderRows;

	UPROPERTY(Transient)
	TArray<TObjectPtr<USlider>> Sliders;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> SliderLabels;

	TArray<FName> Rows;
	int32 PickedIndex = INDEX_NONE;
	bool bSyncing = false;
	bool bChangedSinceSave = false;
};
