// SPDX-License-Identifier: MIT

#include "Run/TextChannelWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/RichTextBlock.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Engine/DataTable.h"
#include "Run/TheLastShiftSettings.h"
#include "Scan/ScanColorChoice.h"
#include "Styling/CoreStyle.h"
#include "TextChannel/TextChannelComponent.h"
#include "UI/StdBarcodeText.h"
#include "UI/StdUIStyle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TextChannelWidget)

namespace TextChannelWidgetImpl
{
	/** The rich text's style of a legend's entry: "Mark" and the entry's name. */
	static FName StyleName(FName Entry)
	{
		return FName(*(TEXT("Mark") + Entry.ToString()));
	}

	/** Text for the rich text's markup: its four escapes (the engine's default markup parser reads them back). */
	static FString Escape(const FString& Text)
	{
		FString Out = Text;
		Out.ReplaceInline(TEXT("&"), TEXT("&amp;"), ESearchCase::CaseSensitive);
		Out.ReplaceInline(TEXT("\""), TEXT("&quot;"), ESearchCase::CaseSensitive);
		Out.ReplaceInline(TEXT("<"), TEXT("&lt;"), ESearchCase::CaseSensitive);
		Out.ReplaceInline(TEXT(">"), TEXT("&gt;"), ESearchCase::CaseSensitive);
		return Out;
	}
}

bool UTextChannelWidget::Initialize()
{
	const bool bSuperInitialized = Super::Initialize();
	if (WidgetTree && !WidgetTree->RootWidget)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("Canvas"));
		WidgetTree->RootWidget = Canvas;

		Border_Text = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("Border_Text"));
		Border_Text->SetPadding(FMargin(14.f, 8.f));
		Canvas->AddChildToCanvas(Border_Text);

		// The bar of an engineer's message (collapsed for the other voices, so their box is as before), then the message.
		UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("Box_Message"));
		Box_Message = Row;
		// Brief 58: a size box with no bound but while the frame blinks alone (then it gives the empty box a size).
		SizeBox_Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("SizeBox_Box"));
		Border_Text->SetContent(SizeBox_Box);
		SizeBox_Box->SetContent(Row);
		Border_Voice = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("Border_Voice"));
		Border_Voice->SetVisibility(ESlateVisibility::Collapsed);
		if (UHorizontalBoxSlot* BarSlot = Row->AddChildToHorizontalBox(Border_Voice))
		{
			BarSlot->SetVerticalAlignment(VAlign_Fill);
		}

		UOverlay* Content = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("Overlay_Message"));
		if (UHorizontalBoxSlot* ContentSlot = Row->AddChildToHorizontalBox(Content))
		{
			ContentSlot->SetVerticalAlignment(VAlign_Center);
		}

		Text_Message = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("Text_Message"));
		Content->AddChildToOverlay(Text_Message);

		// A message with a marked word: the same text, font and wrap, the marked words in their entries' colours. The rich
		// text reports a size a pixel off the plain block's; held in a size box capped at the plain block's, the box round
		// the message is the plain text's to the pixel.
		USizeBox* RichSize = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("SizeBox_RichMessage"));
		Content->AddChildToOverlay(RichSize);
		Rich_Message = WidgetTree->ConstructWidget<URichTextBlock>(URichTextBlock::StaticClass(), TEXT("Rich_Message"));
		Rich_Message->SetVisibility(ESlateVisibility::Collapsed);
		RichSize->SetContent(Rich_Message);
		MarkStyles = NewObject<UDataTable>(this, TEXT("DT_TextChannelMarkStyles"), RF_Transient);
		MarkStyles->RowStruct = FRichTextStyleRow::StaticStruct();

		// The twin AI's messages: barcode characters with the translation over them, in cells of the home text's size.
		Barcode_Message = WidgetTree->ConstructWidget<UStdBarcodeText>(UStdBarcodeText::StaticClass(), TEXT("Barcode_Message"));
		Barcode_Message->SetSizeToShown(true);
		Barcode_Message->SetVisibility(ESlateVisibility::Collapsed);
		Content->AddChildToOverlay(Barcode_Message);
	}
	return bSuperInitialized;
}

void UTextChannelWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SetVisibility(ESlateVisibility::HitTestInvisible);
	// A colour changed in the legend shows at once on a marked word that is on screen.
	if (!ColorsChangedHandle.IsValid())
	{
		ColorsChangedHandle = UScanColorChoice::OnChanged().AddUObject(this, &UTextChannelWidget::Refresh);
	}
	ApplyStyle();
	Refresh();
}

void UTextChannelWidget::NativeDestruct()
{
	Bind(nullptr);
	if (ColorsChangedHandle.IsValid())
	{
		UScanColorChoice::OnChanged().Remove(ColorsChangedHandle);
		ColorsChangedHandle.Reset();
	}
	Super::NativeDestruct();
}

void UTextChannelWidget::ApplyStyle()
{
	const float Width = FMath::Clamp(MaxWidth, 100.f, 1200.f);
	if (Text_Message)
	{
		// The one font of the game's text (StdCore's style, the engine's own monospace font): no imported font.
		Text_Message->SetFont(StdUIStyle::MakeFont(FMath::Clamp(FontSize, 8, 48)));
		Text_Message->SetColorAndOpacity(FSlateColor(UTheLastShiftSettings::GetTextColors().HomeAI));
		Text_Message->SetAutoWrapText(false);
		Text_Message->SetWrapTextAt(Width);
		Text_Message->SetJustification(ETextJustify::Left);
	}
	if (Rich_Message)
	{
		Rich_Message->SetAutoWrapText(false);
		Rich_Message->SetWrapTextAt(Width);
		Rich_Message->SetJustification(ETextJustify::Left);
		// The styles are made again from the font now.
		MarkStyleColors.Reset();
	}
	if (Barcode_Message)
	{
		// One cell per character at the home text's size: wider than the monospace font's advance (0.6 of its size).
		const int32 Size = FMath::Clamp(FontSize, 8, 48);
		const FVector2D Cell(FMath::RoundToDouble(Size * 0.72), FMath::RoundToDouble(Size * 1.6));
		Barcode_Message->SetCellSize(Cell);
		Barcode_Message->SetFontScale(static_cast<float>(Size / Cell.Y));
		Barcode_Message->SetLineSpacing(0.f);
		Barcode_Message->SetColumns(FMath::Max(1, FMath::FloorToInt(Width / Cell.X)));
	}
	if (Border_Text)
	{
		// The box keeps its fill and takes the panel's frame line and cut corner (StdCore's style).
		Border_Text->SetBrush(StdUIStyle::MakeBoxBrush(BackdropColor));
		bBrushBright = false;
	}
	if (Border_Voice)
	{
		// An empty border as wide as its padding, as tall as the text: the engineer's bar.
		Border_Voice->SetPadding(FMargin(FMath::Clamp(VoiceBarWidth, 1.f, 16.f) * 0.5f, 0.f));
		Border_Voice->SetBrushColor(UTheLastShiftSettings::GetTextColors().Engineer);
		if (UHorizontalBoxSlot* BarSlot = Cast<UHorizontalBoxSlot>(Border_Voice->Slot))
		{
			BarSlot->SetPadding(FMargin(0.f, 0.f, FMath::Clamp(VoiceBarGap, 0.f, 32.f), 0.f));
		}
	}
	if (UCanvasPanelSlot* CanvasSlot = Border_Text ? Cast<UCanvasPanelSlot>(Border_Text->Slot) : nullptr)
	{
		CanvasSlot->SetAnchors(FAnchors(0.f, 1.f));
		CanvasSlot->SetAlignment(FVector2D(0.f, 1.f));
		CanvasSlot->SetAutoSize(true);
		CanvasSlot->SetPosition(FVector2D(FMath::Clamp(LeftMargin, 0.f, 600.f), -FMath::Clamp(BottomMargin, 0.f, 600.f)));
	}
}

void UTextChannelWidget::SetChannel(UTextChannelComponent* InChannel)
{
	Bind(InChannel);
	if (UTextChannelComponent* Bound = Channel.Get())
	{
		ShownText = Bound->GetVisibleText();
		bChannelVisible = Bound->IsVisible();
		bTwin = Bound->GetCurrentVoice() == ETextVoice::Twin;
		bEngineer = Bound->GetCurrentVoice() == ETextVoice::Engineer;
		TwinText = bTwin ? Bound->GetCurrentText() : FString();
		TwinShown = bTwin ? Bound->GetShownCells() : 0;
		TwinTranslated = bTwin ? Bound->GetTranslatedCells() : 0;
		Marks = bTwin ? TArray<FTextMarkSpan>() : Bound->GetCurrentMarks();
		bFrameBlinking = Bound->IsFrameBlinking();
		bFrameBright = Bound->IsFrameBright();
	}
	else
	{
		bFrameBlinking = bFrameBright = false;
		ShownText.Reset();
		bChannelVisible = false;
		bTwin = false;
		bEngineer = false;
		TwinText.Reset();
		TwinShown = TwinTranslated = 0;
		Marks.Reset();
	}
	Refresh();
}

void UTextChannelWidget::Bind(UTextChannelComponent* InChannel)
{
	if (UTextChannelComponent* Old = Channel.Get())
	{
		Old->OnTextUpdated.RemoveDynamic(this, &UTextChannelWidget::HandleTextUpdated);
		Old->OnVisibilityChanged.RemoveDynamic(this, &UTextChannelWidget::HandleVisibilityChanged);
		Old->OnCellsUpdated.RemoveDynamic(this, &UTextChannelWidget::HandleCellsUpdated);
		Old->OnMessageStarted.RemoveDynamic(this, &UTextChannelWidget::HandleMessageStarted);
		Old->OnFrameBlink.RemoveDynamic(this, &UTextChannelWidget::HandleFrameBlink);
	}
	Channel = InChannel;
	if (InChannel)
	{
		InChannel->OnTextUpdated.AddUniqueDynamic(this, &UTextChannelWidget::HandleTextUpdated);
		InChannel->OnVisibilityChanged.AddUniqueDynamic(this, &UTextChannelWidget::HandleVisibilityChanged);
		InChannel->OnCellsUpdated.AddUniqueDynamic(this, &UTextChannelWidget::HandleCellsUpdated);
		InChannel->OnMessageStarted.AddUniqueDynamic(this, &UTextChannelWidget::HandleMessageStarted);
		InChannel->OnFrameBlink.AddUniqueDynamic(this, &UTextChannelWidget::HandleFrameBlink);
	}
}

void UTextChannelWidget::HandleTextUpdated(const FString& VisibleText)
{
	ShownText = VisibleText;
	Refresh();
}

void UTextChannelWidget::HandleVisibilityChanged(bool bVisible)
{
	bChannelVisible = bVisible;
	Refresh();
}

void UTextChannelWidget::HandleFrameBlink(bool bBlinking, bool bBright)
{
	bFrameBlinking = bBlinking;
	bFrameBright = bBlinking && bBright;
	Refresh();
}

void UTextChannelWidget::HandleMessageStarted(FName RowName, ETextDegradation Level)
{
	const UTextChannelComponent* Bound = Channel.Get();
	bTwin = Bound && Bound->GetCurrentVoice() == ETextVoice::Twin;
	bEngineer = Bound && Bound->GetCurrentVoice() == ETextVoice::Engineer;
	TwinText = bTwin ? Bound->GetCurrentText() : FString();
	TwinShown = bTwin ? Bound->GetShownCells() : 0;
	TwinTranslated = bTwin ? Bound->GetTranslatedCells() : 0;
	Marks = Bound && !bTwin ? Bound->GetCurrentMarks() : TArray<FTextMarkSpan>();
	Refresh();
}

void UTextChannelWidget::HandleCellsUpdated(int32 ShownCells, int32 TranslatedCells)
{
	TwinShown = ShownCells;
	TwinTranslated = TranslatedCells;
	Refresh();
}

bool UTextChannelWidget::IsShowingTwin() const
{
	return bTwin && IsShown();
}

bool UTextChannelWidget::IsShowingEngineer() const
{
	return bEngineer && IsShown();
}

bool UTextChannelWidget::IsShowingMarks() const
{
	return !bTwin && !Marks.IsEmpty() && IsShown();
}

FString UTextChannelWidget::BuildMarkup(const FString& Visible, const TArray<FTextMarkSpan>& InMarks)
{
	// The typed part of the text, each marked word (or the part of it typed so far) in its entry's style: the marks
	// themselves were never text, so no brace can show at any moment of the typing.
	TArray<FTextMarkSpan> Sorted = InMarks;
	Sorted.Sort([](const FTextMarkSpan& A, const FTextMarkSpan& B) { return A.Start < B.Start; });
	const int32 N = Visible.Len();
	FString Out;
	int32 Pos = 0;
	for (const FTextMarkSpan& Mark : Sorted)
	{
		const int32 Start = FMath::Clamp(Mark.Start, Pos, N);
		const int32 End = FMath::Clamp(Mark.Start + Mark.Length, Start, N);
		Out += TextChannelWidgetImpl::Escape(Visible.Mid(Pos, Start - Pos));
		if (End > Start && UScanColorChoice::IsEntry(Mark.Entry))
		{
			Out += FString::Printf(TEXT("<%s>%s</>"), *TextChannelWidgetImpl::StyleName(Mark.Entry).ToString(), *TextChannelWidgetImpl::Escape(Visible.Mid(Start, End - Start)));
		}
		else
		{
			Out += TextChannelWidgetImpl::Escape(Visible.Mid(Start, End - Start));
		}
		Pos = End;
	}
	Out += TextChannelWidgetImpl::Escape(Visible.Mid(Pos));
	return Out;
}

void UTextChannelWidget::UpdateMarkStyles(const FLinearColor& VoiceColor)
{
	if (!Rich_Message || !MarkStyles || !Text_Message)
	{
		return;
	}
	// The colours are read from their one owner each time the text is drawn; the styles are made again only when one changed.
	TMap<FName, FLinearColor> Now;
	Now.Add(NAME_None, VoiceColor);
	for (const FName& Entry : UScanColorChoice::GetEntries())
	{
		Now.Add(Entry, UScanColorChoice::GetColor(Entry));
	}
	if (Now.OrderIndependentCompareEqual(MarkStyleColors))
	{
		return;
	}
	MarkStyleColors = Now;
	// The plain text block's own look (the style's font, its shadow), so that the two draw the same glyphs at the same places.
	FTextBlockStyle Base;
	Base.SetFont(Text_Message->GetFont());
	Base.SetShadowOffset(Text_Message->GetShadowOffset());
	Base.SetShadowColorAndOpacity(Text_Message->GetShadowColorAndOpacity());
	FRichTextStyleRow Default;
	Default.TextStyle = Base;
	Default.TextStyle.SetColorAndOpacity(FSlateColor(VoiceColor));
	MarkStyles->EmptyTable();
	MarkStyles->AddRow(TEXT("Default"), Default);
	for (const FName& Entry : UScanColorChoice::GetEntries())
	{
		FRichTextStyleRow Row;
		Row.TextStyle = Base;
		Row.TextStyle.SetColorAndOpacity(FSlateColor(Now.FindRef(Entry)));
		MarkStyles->AddRow(TextChannelWidgetImpl::StyleName(Entry), Row);
	}
	// The rich text reads its style set when it is given one: given again, it takes the new colours.
	Rich_Message->SetTextStyleSet(nullptr);
	Rich_Message->SetTextStyleSet(MarkStyles);
	Rich_Message->SetDefaultTextStyle(Default.TextStyle);
}

void UTextChannelWidget::Refresh()
{
	const FSuitTextColors& Colors = UTheLastShiftSettings::GetTextColors();
	const FLinearColor VoiceColor = bEngineer ? Colors.Engineer : Colors.HomeAI;
	// A message with no marked word is drawn as it always was, by the plain text block.
	const bool bRich = !bTwin && !Marks.IsEmpty();
	if (Text_Message)
	{
		// With marks the plain block still lays the same characters out, drawn transparent: it sizes the box as before.
		Text_Message->SetText(FText::FromString(bTwin ? FString() : ShownText));
		Text_Message->SetColorAndOpacity(FSlateColor(bRich ? FLinearColor::Transparent : VoiceColor));
		Text_Message->SetVisibility(bTwin ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	}
	if (Rich_Message)
	{
		if (bRich)
		{
			UpdateMarkStyles(VoiceColor);
			Rich_Message->SetText(FText::FromString(BuildMarkup(ShownText, Marks)));
			if (USizeBox* RichSize = Cast<USizeBox>(Rich_Message->GetParent()); RichSize && Text_Message)
			{
				Text_Message->ForceLayoutPrepass();
				const FVector2D Plain = Text_Message->GetDesiredSize();
				RichSize->SetMaxDesiredWidth(static_cast<float>(Plain.X));
				RichSize->SetMaxDesiredHeight(static_cast<float>(Plain.Y));
			}
		}
		else if (!Rich_Message->GetText().IsEmpty())
		{
			Rich_Message->SetText(FText::GetEmpty());
		}
		Rich_Message->SetVisibility(bRich ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
	if (Border_Voice)
	{
		Border_Voice->SetBrushColor(Colors.Engineer);
		Border_Voice->SetVisibility(bEngineer ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
	if (Barcode_Message)
	{
		if (bTwin)
		{
			Barcode_Message->SetText(FText::FromString(TwinText));
			Barcode_Message->SetBarColor(Colors.TwinAI);
			Barcode_Message->SetTextColor(Colors.TwinAI);
			Barcode_Message->SetCounts(TwinShown, TwinTranslated);
		}
		Barcode_Message->SetVisibility(bTwin ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
	if (Border_Text)
	{
		// The empty box is not drawn in the instant between a message's start and its first character. Brief 58: a blink of
		// the frame draws it, alone and empty when no message is shown (its row hidden, the size box giving it a size).
		Border_Text->SetVisibility(IsFrameShown() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Hidden);
		const bool bBright = IsFrameBright();
		if (bBright != bBrushBright)
		{
			bBrushBright = bBright;
			const FStdUIStyle& Style = StdUIStyle::Get();
			Border_Text->SetBrush(bBright ? StdUIStyle::MakeFrameBrush(BackdropColor, UTheLastShiftSettings::Get()->ExitHoldBlinkColor, Style.FrameThickness, Style.CornerCut)
										  : StdUIStyle::MakeBoxBrush(BackdropColor));
		}
	}
	const bool bAlone = IsShowingFrameAlone();
	if (Box_Message)
	{
		Box_Message->SetVisibility(bAlone ? ESlateVisibility::Hidden : ESlateVisibility::Visible);
	}
	if (SizeBox_Box)
	{
		if (bAlone)
		{
			SizeBox_Box->SetMinDesiredWidth(FMath::Clamp(MaxWidth, 100.f, 1200.f) * 0.5f);
			SizeBox_Box->SetMinDesiredHeight(FMath::RoundToFloat(FMath::Clamp(FontSize, 8, 48) * 1.4f));
		}
		else
		{
			SizeBox_Box->ClearMinDesiredWidth();
			SizeBox_Box->ClearMinDesiredHeight();
		}
	}
}

FBox2D UTextChannelWidget::GetFrameRect() const
{
	if (!Border_Text || !IsFrameShown())
	{
		return FBox2D(ForceInit);
	}
	const FGeometry& Geometry = Border_Text->GetCachedGeometry();
	const FVector2D TopLeft = Geometry.GetAbsolutePosition();
	return FBox2D(TopLeft, TopLeft + Geometry.GetAbsoluteSize());
}

bool UTextChannelWidget::IsShown() const
{
	return bChannelVisible && (bTwin ? TwinShown > 0 : !ShownText.IsEmpty());
}

FString UTextChannelWidget::GetShownText() const
{
	// A twin message: the cells shown so far (barcodes and translated characters alike).
	return IsShown() ? (bTwin ? TwinText.Left(TwinShown) : ShownText) : FString();
}

FBox2D UTextChannelWidget::GetShownRect() const
{
	if (!Border_Text || !IsShown())
	{
		return FBox2D(ForceInit);
	}
	const FGeometry& Geometry = Border_Text->GetCachedGeometry();
	const FVector2D TopLeft = Geometry.GetAbsolutePosition();
	return FBox2D(TopLeft, TopLeft + Geometry.GetAbsoluteSize());
}
