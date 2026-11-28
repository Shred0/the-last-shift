// SPDX-License-Identifier: MIT

#include "Run/LegendScreenWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/World.h"
#include "Rendering/DrawElements.h"
#include "Run/RunSceneSubsystem.h"
#include "Run/RunSubsystem.h"
#include "Run/TheLastShiftSettings.h"
#include "Styling/CoreStyle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LegendScreenWidget)

namespace LegendRows
{
	static const FName Scan(TEXT("Scan"));
	static const FName Residue(TEXT("Residue"));
	static const FName Interactable(TEXT("Interactable"));
	static const FName Entity(TEXT("Entity"));
}

// --- ULegendPatchWidget ---

void ULegendPatchWidget::Configure(ULegendScreenWidget* InOwner, FName InRow)
{
	Owner = InOwner;
	Row = InRow;
}

const TArray<FVector2f>& ULegendPatchWidget::GetPoints()
{
	// A scatter, not a grid: one point in each cell of 8 x 3, moved inside its cell by a fixed hash, so the patch reads
	// as a few points of a scan. The same for every row and every frame.
	static const TArray<FVector2f> Points = []()
	{
		TArray<FVector2f> Out;
		constexpr int32 Columns = 8;
		constexpr int32 RowsCount = 3;
		for (int32 Y = 0; Y < RowsCount; ++Y)
		{
			for (int32 X = 0; X < Columns; ++X)
			{
				uint32 Hash = static_cast<uint32>(X * 73856093) ^ static_cast<uint32>(Y * 19349663) ^ 0x9E3779B9u;
				Hash ^= Hash >> 13;
				Hash *= 0x5bd1e995u;
				Hash ^= Hash >> 15;
				const float JX = static_cast<float>(Hash & 0xFFFF) / 65535.f;
				const float JY = static_cast<float>((Hash >> 16) & 0xFFFF) / 65535.f;
				Out.Add(FVector2f((X + 0.15f + 0.7f * JX) / Columns, (Y + 0.15f + 0.7f * JY) / RowsCount));
			}
		}
		return Out;
	}();
	return Points;
}

int32 ULegendPatchWidget::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));
	const FLinearColor Tint = InWidgetStyle.GetColorAndOpacityTint();
	// The patch's ground: black, as the screen is while time is stopped.
	FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), White, ESlateDrawEffect::None, FLinearColor::Black * Tint);

	const ULegendScreenWidget* Screen = Owner.Get();
	const float PointSize = Screen ? Screen->PointSize : 4.f;
	// Read at every paint from its one owner.
	FLinearColor Color = ULegendScreenWidget::GetRowColor(Row);
	Color.A = 1.f;
	Color *= Tint;

	// Squares on whole pixels: a side of a whole number of pixels, at least 2, and each corner on a pixel.
	const float Scale = FMath::Max(AllottedGeometry.Scale, UE_KINDA_SMALL_NUMBER);
	const float SidePixels = FMath::Max(2.f, FMath::RoundToFloat(PointSize * Scale));
	const float Side = SidePixels / Scale;
	const FVector2D Size(AllottedGeometry.GetLocalSize());
	const FVector2D Room(FMath::Max(0.0, Size.X - Side), FMath::Max(0.0, Size.Y - Side));
	const int32 PointLayer = LayerId + 1;
	for (const FVector2f& Point : GetPoints())
	{
		const FVector2D Local(Point.X * Room.X, Point.Y * Room.Y);
		const FVector2D Absolute = AllottedGeometry.LocalToAbsolute(Local);
		const FVector2D Snapped(FMath::RoundToDouble(Absolute.X), FMath::RoundToDouble(Absolute.Y));
		const FVector2D At = AllottedGeometry.AbsoluteToLocal(Snapped);
		FSlateDrawElement::MakeBox(OutDrawElements, PointLayer, AllottedGeometry.ToPaintGeometry(FVector2f(Side, Side), FSlateLayoutTransform(FVector2f(At))), White,
			ESlateDrawEffect::None, Color);
	}
	return PointLayer;
}

// --- ULegendScreenWidget ---

TArray<FName> ULegendScreenWidget::ListRows(const UObject* WorldContext)
{
	TArray<FName> Out = { LegendRows::Scan, LegendRows::Residue, LegendRows::Interactable };
	const URunSubsystem* Run = URunSubsystem::Get(WorldContext);
	if (Run && Run->IsEntityFound())
	{
		Out.Add(LegendRows::Entity);
	}
	return Out;
}

FLinearColor ULegendScreenWidget::GetRowColor(FName Row)
{
	const FScanColors& Colors = UTheLastShiftSettings::GetScanColors();
	if (Row == LegendRows::Scan)
	{
		return Colors.Scan;
	}
	if (Row == LegendRows::Residue)
	{
		return Colors.Residue;
	}
	if (Row == LegendRows::Interactable)
	{
		return Colors.Interactable;
	}
	if (Row == LegendRows::Entity)
	{
		return Colors.Entity;
	}
	return FLinearColor::Black;
}

bool ULegendScreenWidget::IsOfferedIn(const UWorld* World)
{
	// The prologue's maps are stages 1 (home) and 2 (the arrival); home in its return state is on the way home.
	return World && (URunSubsystem::GetPrologueStageOf(World) == 0 || URunSubsystem::IsReturnStateOf(World));
}

UWidget* ULegendScreenWidget::GetRowWidget(int32 Index) const
{
	return RowBoxes.IsValidIndex(Index) ? RowBoxes[Index].Get() : nullptr;
}

ULegendPatchWidget* ULegendScreenWidget::GetPatch(int32 Index) const
{
	return Patches.IsValidIndex(Index) ? Patches[Index].Get() : nullptr;
}

UTextBlock* ULegendScreenWidget::GetLabel(int32 Index) const
{
	return Labels.IsValidIndex(Index) ? Labels[Index].Get() : nullptr;
}

void ULegendScreenWidget::BuildDefaultTree()
{
	// StdCore's layout (title, body, entries), with the rows between the body and the entries.
	Super::BuildDefaultTree();
	UVerticalBox* Main = Cast<UVerticalBox>(WidgetTree->FindWidget(TEXT("Box_Main")));
	Box_Legend = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Box_Legend"));
	if (Main && Box_Entries)
	{
		Main->InsertChildAt(Main->GetChildIndex(Box_Entries), Box_Legend);
	}
	else if (Main)
	{
		Main->AddChildToVerticalBox(Box_Legend);
	}
}

void ULegendScreenWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	Rebuild();
}

void ULegendScreenWidget::Rebuild()
{
	if (!Box_Legend || !WidgetTree)
	{
		return;
	}
	Box_Legend->ClearChildren();
	RowBoxes.Reset();
	Patches.Reset();
	Labels.Reset();
	Rows = ListRows(this);
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		const FName Row = Rows[Index];
		const FString Suffix = Row.ToString();
		UHorizontalBox* RowBox = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), *(TEXT("Box_Legend_") + Suffix));
		USizeBox* PatchBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), *(TEXT("SizeBox_Legend_") + Suffix));
		PatchBox->SetWidthOverride(PatchWidth);
		PatchBox->SetHeightOverride(PatchHeight);
		ULegendPatchWidget* Patch = WidgetTree->ConstructWidget<ULegendPatchWidget>(ULegendPatchWidget::StaticClass(), *(TEXT("Patch_Legend_") + Suffix));
		Patch->Configure(this, Row);
		Patch->SetVisibility(ESlateVisibility::HitTestInvisible);
		PatchBox->SetContent(Patch);
		if (UHorizontalBoxSlot* PatchSlot = RowBox->AddChildToHorizontalBox(PatchBox))
		{
			PatchSlot->SetVerticalAlignment(VAlign_Center);
		}
		// A body text: the theme gives it the style's font and text colour.
		UTextBlock* Label = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), *(TEXT("Text_Legend_") + Suffix));
		Label->SetText(URunSceneSubsystem::GetLegendLabel(Row));
		if (UHorizontalBoxSlot* LabelSlot = RowBox->AddChildToHorizontalBox(Label))
		{
			LabelSlot->SetVerticalAlignment(VAlign_Center);
			LabelSlot->SetPadding(FMargin(LabelGap, 0.f, 0.f, 0.f));
		}
		if (UVerticalBoxSlot* RowSlot = Box_Legend->AddChildToVerticalBox(RowBox))
		{
			RowSlot->SetPadding(FMargin(0.f, 0.f, 0.f, Index + 1 < Rows.Num() ? RowGap : RowsBottomGap));
		}
		RowBoxes.Add(RowBox);
		Patches.Add(Patch);
		Labels.Add(Label);
	}
	SetTitle(URunSceneSubsystem::GetLegendLabel(TEXT("Title")));
	SetBody(FText::GetEmpty());
	SetEntries({});
	// Rebuilds the back entry and applies the theme to the whole screen, the rows' labels included.
	SetBackLabel(URunSceneSubsystem::GetLegendLabel(TEXT("Back")));
}
