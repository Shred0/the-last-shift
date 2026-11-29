// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "TextChannel/TextDegradation.h"
#include "TextChannel/TextMarks.h"
#include "TextChannelWidget.generated.h"

class UBorder;
class UDataTable;
class UHorizontalBox;
class USizeBox;
class UOverlay;
class URichTextBlock;
class UStdBarcodeText;
class UTextBlock;
class UTextChannelComponent;

/**
 * Shows the suit's text channel in the lower left corner of the screen, away from the Interact prompt and the
 * scan-ready ring (both bottom centre). A home AI message is the text the channel's OnTextUpdated gives it; a twin AI
 * message is drawn with StdCore's barcode text, the cells the channel's OnCellsUpdated gives it. An engineer's message is
 * a home AI's text block in the engineer's colour, with a thin bar of that colour along the left edge of the box
 * (VoiceBarWidth), so that the two read apart at a glance. Hides on
 * OnVisibilityChanged: it holds no copy of any value and decides nothing. Engine font; each voice in its colour of
 * UTheLastShiftSettings::TextColors (never a scan colour), but for its marked words: a message with a marked word
 * (UTextChannelComponent::GetCurrentMarks) is drawn by an engine rich text block with the same font, wrap and colour, each
 * marked word in the colour its legend's entry shows now (UScanColorChoice::GetColor, read when the text is drawn and
 * again when a colour changes). A message with no marked word is drawn by the plain text block, as before. The tree is built in C++, so the class is used as is; created
 * by the pawn, which owns the HUD.
 *
 * Brief 58: while the channel's frame blinks (UTextChannelComponent::OnFrameBlink: an area exit held while the channel
 * speaks), the box's frame line takes UTheLastShiftSettings::ExitHoldBlinkColor in each bright half and its own colour in
 * the other; the text is not touched. While the channel shows nothing (time Stopped: it is hidden), the blink shows the
 * box's frame alone, empty, for its time, and hides it again.
 */
UCLASS()
class THELASTSHIFT_API UTextChannelWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	/** The channel to show. Null = nothing shown. */
	UFUNCTION(BlueprintCallable, Category = "TextChannel|UI")
	void SetChannel(UTextChannelComponent* InChannel);

	/** Distance of the box from the left edge of the screen. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TextChannel|UI", meta = (ClampMin = "0.0", ClampMax = "600.0"))
	float LeftMargin = 48.f;

	/** Distance of the box's bottom edge from the bottom of the screen. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TextChannel|UI", meta = (ClampMin = "0.0", ClampMax = "600.0"))
	float BottomMargin = 48.f;

	/** The text wraps beyond this width (screen units at 1080p), so the box never reaches the bottom-centre prompt. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TextChannel|UI", meta = (ClampMin = "100.0", ClampMax = "1200.0"))
	float MaxWidth = 460.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TextChannel|UI", meta = (ClampMin = "8", ClampMax = "48"))
	int32 FontSize = 18;

	/** Width of the bar along the left edge of an engineer's message, in its colour, and the gap between it and the text. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TextChannel|UI", meta = (ClampMin = "1.0", ClampMax = "16.0"))
	float VoiceBarWidth = 3.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TextChannel|UI", meta = (ClampMin = "0.0", ClampMax = "32.0"))
	float VoiceBarGap = 10.f;


	/** Panel behind the text, so it stays readable over a lit surface. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TextChannel|UI")
	FLinearColor BackdropColor = FLinearColor(0.f, 0.f, 0.f, 0.6f);

	/** The text shown now (empty when hidden). */
	UFUNCTION(BlueprintPure, Category = "TextChannel|UI")
	FString GetShownText() const;

	/** True while the box is on screen. */
	UFUNCTION(BlueprintPure, Category = "TextChannel|UI")
	bool IsShown() const;

	/** The box's rectangle in absolute desktop pixels, after the last layout (zero size when hidden). */
	FBox2D GetShownRect() const;

	/** Brief 58: the box is drawn (a message is shown, or the frame blinks). */
	UFUNCTION(BlueprintPure, Category = "TextChannel|UI")
	bool IsFrameShown() const { return IsShown() || bFrameBlinking; }

	/** Brief 58: the frame line is in the bright half of a blink. */
	UFUNCTION(BlueprintPure, Category = "TextChannel|UI")
	bool IsFrameBright() const { return bFrameBlinking && bFrameBright; }

	/** Brief 58: the frame is shown alone, empty (it blinks while the channel shows nothing). */
	UFUNCTION(BlueprintPure, Category = "TextChannel|UI")
	bool IsShowingFrameAlone() const { return bFrameBlinking && !IsShown(); }

	/** Brief 58: the box's rectangle in absolute desktop pixels while it is drawn (zero size when not). */
	FBox2D GetFrameRect() const;

	/** True while a twin AI message is on screen (drawn as barcode text). */
	UFUNCTION(BlueprintPure, Category = "TextChannel|UI")
	bool IsShowingTwin() const;

	/** True while an engineer's message is on screen (its colour and its bar). */
	UFUNCTION(BlueprintPure, Category = "TextChannel|UI")
	bool IsShowingEngineer() const;

	/** True while a message with a marked word is on screen (drawn by the rich text block). */
	UFUNCTION(BlueprintPure, Category = "TextChannel|UI")
	bool IsShowingMarks() const;

	/** The rich text's markup of the typed part Visible of a text with the marked runs Marks (each run in its entry's style). */
	static FString BuildMarkup(const FString& Visible, const TArray<FTextMarkSpan>& Marks);

	/** The rich text block that draws a message with a marked word. */
	URichTextBlock* GetRichTextBlock() const { return Rich_Message; }

	/** The bar along the left edge of an engineer's message. */
	UBorder* GetVoiceBar() const { return Border_Voice; }

	/** The barcode text that draws twin AI messages (tests read its counts and colours). */
	UStdBarcodeText* GetTwinBarcode() const { return Barcode_Message; }

	/** The text block that draws home AI messages. */
	UTextBlock* GetHomeTextBlock() const { return Text_Message; }

	virtual bool Initialize() override;

protected:
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "TextChannel|UI")
	TObjectPtr<UBorder> Border_Text;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "TextChannel|UI")
	TObjectPtr<UTextBlock> Text_Message;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "TextChannel|UI")
	TObjectPtr<URichTextBlock> Rich_Message;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "TextChannel|UI")
	TObjectPtr<UBorder> Border_Voice;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "TextChannel|UI")
	TObjectPtr<UStdBarcodeText> Barcode_Message;

	/** Brief 58: holds the message's row; gives the empty frame a size while it blinks alone. */
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> SizeBox_Box;

	UPROPERTY(Transient)
	TObjectPtr<UHorizontalBox> Box_Message;

private:
	UFUNCTION()
	void HandleTextUpdated(const FString& VisibleText);

	UFUNCTION()
	void HandleVisibilityChanged(bool bVisible);

	UFUNCTION()
	void HandleCellsUpdated(int32 ShownCells, int32 TranslatedCells);

	UFUNCTION()
	void HandleMessageStarted(FName RowName, ETextDegradation Level);

	UFUNCTION()
	void HandleFrameBlink(bool bBlinking, bool bBright);

	void ApplyStyle();
	void Bind(UTextChannelComponent* InChannel);
	void Refresh();
	/** The rich text's styles (the voice's colour, each entry's) made again when one of their colours changed. */
	void UpdateMarkStyles(const FLinearColor& VoiceColor);

	/** The rich text's style set, made by the widget (transient). */
	UPROPERTY(Transient)
	TObjectPtr<UDataTable> MarkStyles;

	/** The colours the styles were made with (None: the voice's). */
	TMap<FName, FLinearColor> MarkStyleColors;
	FDelegateHandle ColorsChangedHandle;
	/** The current message's marked words, as the channel gave them. */
	TArray<FTextMarkSpan> Marks;

	TWeakObjectPtr<UTextChannelComponent> Channel;
	FString ShownText;
	bool bChannelVisible = false;
	/** The current message is the twin voice, its full text and its cells as the channel gave them. */
	bool bTwin = false;
	/** The current message is the engineer's. */
	bool bEngineer = false;
	/** Brief 58: the channel's frame blinks, its bright half, and the brush the box has now. */
	bool bFrameBlinking = false;
	bool bFrameBright = false;
	bool bBrushBright = false;
	FString TwinText;
	int32 TwinShown = 0;
	int32 TwinTranslated = 0;
};
