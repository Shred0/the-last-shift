// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "UI/StdChoiceListWidget.h"
#include "LegendScreenWidget.generated.h"

class UHorizontalBox;
class ULegendScreenWidget;
class UTextBlock;
class UVerticalBox;

/**
 * One patch of the legend: a small field of points in one colour of a scan on black, drawn in code (squares, as the main
 * menu's background draws its points: no mesh, texture, material or particle system). It holds no colour: at every paint
 * it reads the colour of its row from ScanColors (ULegendScreenWidget::GetRowColor), and its sizes from the screen it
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

/**
 * The colour legend, a page of the game's pause menu (URunPauseMenuWidget's "Legend" entry): StdCore's choice-list screen,
 * as the archive's, with its title, one row for each colour a scan can show and its back entry; the back key and the back
 * entry close it to the pause menu. The rows, in order: the scan's own colour (ScanColors.Scan), the residues'
 * (ScanColors.Residue), the interactables' (ScanColors.Interactable), and, only once the entity has been found
 * (URunSubsystem::IsEntityFound), the entity's (ScanColors.Entity); until then nothing says a row is missing. Each row is a
 * patch of points in its colour (ULegendPatchWidget) and its label. Every word on it (its title, the four labels, the back
 * entry) comes from URunSceneSubsystem::GetLegendLabel, their one owner. The page holds no colour and no label of its own:
 * the rows are listed when it opens, the colours read at every paint.
 */
UCLASS()
class THELASTSHIFT_API ULegendScreenWidget : public UStdChoiceListWidget
{
	GENERATED_BODY()

public:
	/** The rows the page shows now, in order: Scan, Residue, Interactable, then Entity once the entity has been found. */
	static TArray<FName> ListRows(const UObject* WorldContext);

	/** The colour of Row, read from ScanColors (UTheLastShiftSettings), its one owner. Black for an unknown row. */
	static FLinearColor GetRowColor(FName Row);

	/**
	 * The pause menu offers the legend in World: everywhere but the prologue's two maps before area 1 (Prologue_Home in
	 * its departure state, Prologue_Arrival), where the player has seen no scan yet.
	 */
	static bool IsOfferedIn(const UWorld* World);

	/** The rows as built when the page opened. */
	int32 GetRowCount() const { return Rows.Num(); }
	FName GetRowName(int32 Index) const { return Rows.IsValidIndex(Index) ? Rows[Index] : NAME_None; }
	UWidget* GetRowWidget(int32 Index) const;
	ULegendPatchWidget* GetPatch(int32 Index) const;
	UTextBlock* GetLabel(int32 Index) const;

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

	/** Space between the last row and the back entry. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Run|Legend", meta = (ClampMin = "0.0", ClampMax = "200.0"))
	float RowsBottomGap = 40.f;

protected:
	virtual void NativeOnInitialized() override;
	virtual void BuildDefaultTree() override;

private:
	void Rebuild();

	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> Box_Legend;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UHorizontalBox>> RowBoxes;

	UPROPERTY(Transient)
	TArray<TObjectPtr<ULegendPatchWidget>> Patches;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> Labels;

	TArray<FName> Rows;
};
