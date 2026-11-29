// SPDX-License-Identifier: MIT

#include "Run/LegendScreenWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ButtonSlot.h"
#include "Components/Slider.h"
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
#include "Scan/ScanColorChoice.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LegendScreenWidget)

namespace LegendSliders
{
	static const FName Hue(TEXT("Hue"));
	static const FName Saturation(TEXT("Saturation"));
	static const FName Brightness(TEXT("Brightness"));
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


// --- ULegendRowButton ---

void ULegendRowButton::InitRow(ULegendScreenWidget* InOwner, int32 InIndex)
{
	Owner = InOwner;
	RowIndex = InIndex;
	OnClicked.AddUniqueDynamic(this, &ULegendRowButton::HandleClicked);
}

void ULegendRowButton::HandleClicked()
{
	if (ULegendScreenWidget* Screen = Owner.Get())
	{
		Screen->PickRow(RowIndex);
	}
}

// --- ULegendScreenWidget ---

ULegendScreenWidget::ULegendScreenWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Wide enough for the longest row label beside its patch inside a framed button, and for the sliders' rows.
	ColumnWidth = 560.f;
}

TArray<FName> ULegendScreenWidget::ListRows(const UObject* WorldContext)
{
	TArray<FName> Out = { UScanColorChoice::Scan, UScanColorChoice::Residue, UScanColorChoice::Interactable };
	const URunSubsystem* Run = URunSubsystem::Get(WorldContext);
	if (Run && Run->IsEntityFound())
	{
		Out.Add(UScanColorChoice::Entity);
	}
	return Out;
}

FLinearColor ULegendScreenWidget::GetRowColor(FName Row)
{
	return UScanColorChoice::GetColor(Row);
}

const TArray<FName>& ULegendScreenWidget::GetSliderNames()
{
	static const TArray<FName> Names = { LegendSliders::Hue, LegendSliders::Saturation, LegendSliders::Brightness };
	return Names;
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

UButton* ULegendScreenWidget::GetRowButton(int32 Index) const
{
	return RowButtons.IsValidIndex(Index) ? RowButtons[Index].Get() : nullptr;
}

ULegendPatchWidget* ULegendScreenWidget::GetPatch(int32 Index) const
{
	return Patches.IsValidIndex(Index) ? Patches[Index].Get() : nullptr;
}

UTextBlock* ULegendScreenWidget::GetLabel(int32 Index) const
{
	return Labels.IsValidIndex(Index) ? Labels[Index].Get() : nullptr;
}

USlider* ULegendScreenWidget::GetSlider(int32 Which) const
{
	return Sliders.IsValidIndex(Which) ? Sliders[Which].Get() : nullptr;
}

UWidget* ULegendScreenWidget::GetSliderRow(int32 Which) const
{
	return SliderRows.IsValidIndex(Which) ? SliderRows[Which].Get() : nullptr;
}

UTextBlock* ULegendScreenWidget::GetSliderLabel(int32 Which) const
{
	return SliderLabels.IsValidIndex(Which) ? SliderLabels[Which].Get() : nullptr;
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
	OnChoiceSelected.AddUniqueDynamic(this, &ULegendScreenWidget::HandleChoice);
	Rebuild();
}

void ULegendScreenWidget::NativePreConstruct()
{
	// The theme first (the screen base), then the row labels follow their buttons.
	Super::NativePreConstruct();
	FollowButtonForeground();
}

void ULegendScreenWidget::NativeOnEntriesRebuilt()
{
	Super::NativeOnEntriesRebuilt();
	FollowButtonForeground();
}

void ULegendScreenWidget::NativeDestruct()
{
	SaveIfChanged();
	Super::NativeDestruct();
}

void ULegendScreenWidget::NativeOnScreenClosing()
{
	SaveIfChanged();
	Super::NativeOnScreenClosing();
}

UWidget* ULegendScreenWidget::GetDefaultFocusWidget() const
{
	// Every row can be picked: the first row first.
	for (ULegendRowButton* Button : RowButtons)
	{
		if (Button)
		{
			return Button;
		}
	}
	return Super::GetDefaultFocusWidget();
}

void ULegendScreenWidget::FollowButtonForeground()
{
	for (UTextBlock* Label : Labels)
	{
		if (Label)
		{
			Label->SetColorAndOpacity(FSlateColor::UseForeground());
		}
	}
}

void ULegendScreenWidget::Rebuild()
{
	if (!Box_Legend || !WidgetTree)
	{
		return;
	}
	Box_Legend->ClearChildren();
	RowButtons.Reset();
	SliderHolders.Reset();
	RowBoxes.Reset();
	Patches.Reset();
	Labels.Reset();
	PickedIndex = INDEX_NONE;
	Rows = ListRows(this);
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		const FName Row = Rows[Index];
		const FString Suffix = Row.ToString();
		// A button the theme styles like every entry: the row can be reached with the keys, clicked and picked.
		ULegendRowButton* Button = WidgetTree->ConstructWidget<ULegendRowButton>(ULegendRowButton::StaticClass(), *(TEXT("Button_Legend_") + Suffix));
		Button->InitRow(this, Index);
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
		// A body text: the theme gives it the style's font; it then follows its button's state (FollowButtonForeground).
		UTextBlock* Label = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), *(TEXT("Text_Legend_") + Suffix));
		Label->SetText(URunSceneSubsystem::GetLegendLabel(Row));
		if (UHorizontalBoxSlot* LabelSlot = RowBox->AddChildToHorizontalBox(Label))
		{
			LabelSlot->SetVerticalAlignment(VAlign_Center);
			LabelSlot->SetPadding(FMargin(LabelGap, 0.f, 0.f, 0.f));
		}
		RowBox->SetVisibility(ESlateVisibility::HitTestInvisible);
		Button->SetContent(RowBox);
		if (UButtonSlot* ContentSlot = Cast<UButtonSlot>(RowBox->Slot))
		{
			ContentSlot->SetHorizontalAlignment(HAlign_Left);
			ContentSlot->SetVerticalAlignment(VAlign_Center);
		}
		Box_Legend->AddChildToVerticalBox(Button);
		// Under each row an empty box that holds the sliders once the row is picked; it carries the gap to the next row.
		UVerticalBox* Holder = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), *(TEXT("Box_Legend_SliderHolder_") + Suffix));
		if (UVerticalBoxSlot* HolderSlot = Box_Legend->AddChildToVerticalBox(Holder))
		{
			HolderSlot->SetPadding(FMargin(0.f, 0.f, 0.f, Index + 1 < Rows.Num() ? RowGap : RowsBottomGap));
		}
		SliderHolders.Add(Holder);
		RowButtons.Add(Button);
		RowBoxes.Add(RowBox);
		Patches.Add(Patch);
		Labels.Add(Label);
	}
	BuildSliders();
	SetTitle(URunSceneSubsystem::GetLegendLabel(TEXT("Title")));
	SetBody(FText::GetEmpty());
	FStdChoiceEntry Reset;
	Reset.Label = URunSceneSubsystem::GetLegendLabel(TEXT("Reset"));
	SetEntries({ Reset });
	// Rebuilds the back entry and applies the theme to the whole screen, the rows and the sliders included.
	SetBackLabel(URunSceneSubsystem::GetLegendLabel(TEXT("Back")));
}

void ULegendScreenWidget::BuildSliders()
{
	SliderRows.Reset();
	Sliders.Reset();
	SliderLabels.Reset();
	// In the tree from the start (so the theme styles them), shown under a row once it is picked.
	Box_Sliders = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Box_Legend_Sliders"));
	const float MinBrightness = UScanColorChoice::GetMinBrightness();
	const TArray<FName>& Names = GetSliderNames();
	for (int32 Which = 0; Which < Names.Num(); ++Which)
	{
		const FString Suffix = Names[Which].ToString();
		UHorizontalBox* RowBox = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), *(TEXT("Box_Legend_Slider_") + Suffix));
		USizeBox* LabelBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), *(TEXT("SizeBox_Legend_SliderLabel_") + Suffix));
		LabelBox->SetWidthOverride(SliderLabelWidth);
		UTextBlock* Label = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), *(TEXT("Text_Legend_Slider_") + Suffix));
		Label->SetText(URunSceneSubsystem::GetLegendLabel(Names[Which]));
		LabelBox->SetContent(Label);
		if (UHorizontalBoxSlot* LabelSlot = RowBox->AddChildToHorizontalBox(LabelBox))
		{
			LabelSlot->SetVerticalAlignment(VAlign_Center);
		}
		USizeBox* SliderBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), *(TEXT("SizeBox_Legend_Slider_") + Suffix));
		SliderBox->SetWidthOverride(SliderWidth);
		SliderBox->SetHeightOverride(SliderHeight);
		// The engine's slider, which StdCore's theme styles and its screens focus and highlight like the settings' volumes.
		USlider* Slider = WidgetTree->ConstructWidget<USlider>(USlider::StaticClass(), *(TEXT("Slider_Legend_") + Suffix));
		Slider->SetMinValue(Which == 2 ? MinBrightness : 0.f);
		Slider->SetMaxValue(Which == 0 ? 360.f : 1.f);
		Slider->SetStepSize(Which == 0 ? HueStepDegrees : ShareStep);
		// Left and Right change it at once (this screen steps it, NativeOnPreviewKeyDown); Up and Down leave it.
		Slider->RequiresControllerLock = false;
		SliderBox->SetContent(Slider);
		if (UHorizontalBoxSlot* SliderSlot = RowBox->AddChildToHorizontalBox(SliderBox))
		{
			SliderSlot->SetVerticalAlignment(VAlign_Center);
		}
		if (UVerticalBoxSlot* RowSlot = Box_Sliders->AddChildToVerticalBox(RowBox))
		{
			RowSlot->SetPadding(FMargin(SliderIndent, 6.f, 0.f, 0.f));
		}
		SliderRows.Add(RowBox);
		Sliders.Add(Slider);
		SliderLabels.Add(Label);
	}
	Sliders[0]->OnValueChanged.AddUniqueDynamic(this, &ULegendScreenWidget::HandleHueChanged);
	Sliders[1]->OnValueChanged.AddUniqueDynamic(this, &ULegendScreenWidget::HandleSaturationChanged);
	Sliders[2]->OnValueChanged.AddUniqueDynamic(this, &ULegendScreenWidget::HandleBrightnessChanged);
	Box_Sliders->SetVisibility(ESlateVisibility::Collapsed);
	if (SliderHolders.Num() > 0)
	{
		SliderHolders[0]->AddChild(Box_Sliders);
	}
}

void ULegendScreenWidget::PickRow(int32 Index)
{
	if (!RowButtons.IsValidIndex(Index) || !SliderHolders.IsValidIndex(Index) || !Box_Sliders)
	{
		return;
	}
	PickedIndex = Index;
	// The sliders move into the box under the picked row (AddChild reaches the live widget; InsertChildAt would not).
	if (Box_Sliders->GetParent() != SliderHolders[Index])
	{
		Box_Sliders->RemoveFromParent();
		SliderHolders[Index]->AddChild(Box_Sliders);
	}
	Box_Sliders->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	SyncSliders();
	if (Sliders.Num() > 0 && Sliders[0])
	{
		Sliders[0]->SetFocus();
	}
}

void ULegendScreenWidget::SyncSliders()
{
	if (!Rows.IsValidIndex(PickedIndex) || Sliders.Num() != 3)
	{
		return;
	}
	const FScanColorHSV HSV = UScanColorChoice::GetHSV(Rows[PickedIndex]);
	TGuardValue<bool> Guard(bSyncing, true);
	Sliders[0]->SetValue(HSV.Hue);
	Sliders[1]->SetValue(HSV.Saturation);
	Sliders[2]->SetValue(FMath::Max(HSV.Brightness, UScanColorChoice::GetMinBrightness()));
}

void ULegendScreenWidget::ApplySliders()
{
	if (bSyncing || !Rows.IsValidIndex(PickedIndex) || Sliders.Num() != 3)
	{
		return;
	}
	FScanColorHSV HSV;
	HSV.Hue = Sliders[0]->GetValue();
	HSV.Saturation = Sliders[1]->GetValue();
	HSV.Brightness = Sliders[2]->GetValue();
	// The player's choice, in memory: every patch shows it at its next paint and the scan director pushes it at once.
	UScanColorChoice::SetHSV(Rows[PickedIndex], HSV);
	bChangedSinceSave = true;
}

void ULegendScreenWidget::HandleHueChanged(float Value) { ApplySliders(); }
void ULegendScreenWidget::HandleSaturationChanged(float Value) { ApplySliders(); }
void ULegendScreenWidget::HandleBrightnessChanged(float Value) { ApplySliders(); }

void ULegendScreenWidget::HandleChoice(UStdChoiceListWidget* Screen, int32 Index)
{
	if (Index != 0)
	{
		return;
	}
	// "Reset": every colour the game's again, written at once.
	UScanColorChoice::ResetAll();
	bChangedSinceSave = false;
	SyncSliders();
}

FReply ULegendScreenWidget::NativeOnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	if (FSlateApplication::IsInitialized())
	{
		const EUINavigation Direction = FSlateApplication::Get().GetNavigationDirectionFromKey(InKeyEvent);
		if (Direction == EUINavigation::Left || Direction == EUINavigation::Right)
		{
			for (int32 Which = 0; Which < Sliders.Num(); ++Which)
			{
				USlider* Slider = Sliders[Which];
				if (Slider && Slider->IsVisible() && (Slider->HasAnyUserFocus() || Slider->HasFocusedDescendants()))
				{
					const float Step = Which == 0 ? HueStepDegrees : ShareStep;
					const float Min = Which == 2 ? UScanColorChoice::GetMinBrightness() : 0.f;
					const float Max = Which == 0 ? 360.f : 1.f;
					const float Sign = Direction == EUINavigation::Right ? 1.f : -1.f;
					Slider->SetValue(FMath::Clamp(Slider->GetValue() + Sign * Step, Min, Max));
					ApplySliders();
					// Consumed even at an end: Left and Right never move the focus off a slider.
					return FReply::Handled();
				}
			}
		}
	}
	return Super::NativeOnPreviewKeyDown(InGeometry, InKeyEvent);
}

void ULegendScreenWidget::SaveIfChanged()
{
	if (bChangedSinceSave)
	{
		bChangedSinceSave = false;
		UScanColorChoice::Save();
	}
}
