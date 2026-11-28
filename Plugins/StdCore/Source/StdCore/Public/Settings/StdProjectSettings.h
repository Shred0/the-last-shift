#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "InputCoreTypes.h"
#include "Templates/SubclassOf.h"
#include "UI/StdUIStyle.h"
#include "StdProjectSettings.generated.h"

class UInputMappingContext;
class USoundClass;
class USoundMix;
class UStdCreditsWidget;
class UStdInputConfig;
class UStdKeyBindingRowWidget;
class UStdMainMenuWidget;
class UStdPauseMenuWidget;
class UStdSettingsWidget;
class UStdUITheme;
class UWorld;

/** Asset paths the plugin points to by default. They live in the plugin content (mount point /StdCore/). */
namespace StdCoreDefaults
{
	inline const TCHAR* MainMenuMap = TEXT("/StdCore/Maps/L_MainMenu.L_MainMenu");
	inline const TCHAR* GameplayMap = TEXT("/StdCore/Maps/L_TestGameplay.L_TestGameplay");

	inline const TCHAR* VolumesSoundMix = TEXT("/StdCore/Audio/SCM_Volumes.SCM_Volumes");
	inline const TCHAR* MasterSoundClass = TEXT("/StdCore/Audio/SC_Master.SC_Master");
	inline const TCHAR* MusicSoundClass = TEXT("/StdCore/Audio/SC_Music.SC_Music");
	inline const TCHAR* SfxSoundClass = TEXT("/StdCore/Audio/SC_SFX.SC_SFX");
	inline const TCHAR* UiSoundClass = TEXT("/StdCore/Audio/SC_UI.SC_UI");

	inline const TCHAR* InputConfig = TEXT("/StdCore/Input/DA_InputConfig_Core.DA_InputConfig_Core");
	inline const TCHAR* MappingContext = TEXT("/StdCore/Input/IMC_Default.IMC_Default");

	inline const TCHAR* MainMenuWidget = TEXT("/StdCore/UI/WBP_MainMenu.WBP_MainMenu_C");
	inline const TCHAR* PauseMenuWidget = TEXT("/StdCore/UI/WBP_PauseMenu.WBP_PauseMenu_C");
	inline const TCHAR* SettingsWidget = TEXT("/StdCore/UI/WBP_Settings.WBP_Settings_C");
	inline const TCHAR* KeyBindingRowWidget = TEXT("/StdCore/UI/WBP_KeyBindingRow.WBP_KeyBindingRow_C");
	inline const TCHAR* CreditsWidget = TEXT("/StdCore/UI/WBP_Credits.WBP_Credits_C");
	inline const TCHAR* UITheme = TEXT("/StdCore/UI/DA_UITheme.DA_UITheme");
}

/** An Input Mapping Context added to every local player, with its priority. */
USTRUCT(BlueprintType)
struct STDCORE_API FStdMappingContextSetting
{
	GENERATED_BODY()

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Input")
	TSoftObjectPtr<UInputMappingContext> MappingContext;

	/** Higher priority contexts win when two contexts map the same key. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Input")
	int32 Priority = 0;
};

/**
 * One row of the Controls tab named by the project: a Player Mappable Key name (set on the Input Action, or on the
 * mapping with Override Settings) and how the row is labelled. Rows are listed in the order of the setting.
 */
USTRUCT(BlueprintType)
struct STDCORE_API FStdKeyBindingRowSetting
{
	GENERATED_BODY()

	/** Player Mappable Key name of the mapping (e.g. Interact). One action may have several, one per row. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Input")
	FName MappingName;

	/** Label of the row. Empty: the display name set on the mapping or the action. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Input")
	FText DisplayName;

	/** Header shown above the row when it differs from the previous row's. Empty: no header. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Input")
	FText Category;
};

/** The video options of the settings screen, each with its own row (UStdProjectSettings::HiddenVideoOptions). */
UENUM(BlueprintType)
enum class EStdVideoOption : uint8
{
	/** The frame-rate limit, with its Unlimited box beside it. */
	FrameRateLimit,
	AntiAliasing,
	VSync
};

/**
 * Per-project settings of the Std Core plugin: Project Settings > Game > Std Core.
 * Saved in the host project's DefaultGame.ini. Every default points to an asset inside the plugin,
 * so the plugin works as soon as it is copied, and a project can replace any of them without code changes.
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Std Core"))
class STDCORE_API UStdProjectSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UStdProjectSettings();

	static const UStdProjectSettings* Get() { return GetDefault<UStdProjectSettings>(); }

	virtual FName GetCategoryName() const override { return TEXT("Game"); }

	// Maps

	/** Map opened by "Main menu" and by UStdFlowSubsystem::ReturnToMainMenu. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Maps")
	TSoftObjectPtr<UWorld> MainMenuMap;

	/** Map opened by the main menu's "Play" button. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Maps")
	TSoftObjectPtr<UWorld> GameplayMap;

	// Transitions

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions", meta = (ClampMin = "0.0", Units = "s"))
	float FadeOutDuration = 0.4f;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions", meta = (ClampMin = "0.0", Units = "s"))
	float FadeInDuration = 0.4f;

	/** Time spent fully faded after the new map is loaded, so the first frames (streaming, hitches) stay hidden. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions", meta = (ClampMin = "0.0", Units = "s"))
	float FadeInDelay = 0.15f;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions")
	FLinearColor FadeColor = FLinearColor::Black;

	/** The first map of the game appears with a fade in. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions")
	bool bFadeInOnStartup = true;

	/** If the new map has not arrived after this time, the fade is removed, input is unblocked and an error is logged. Also caps how long cover holds can keep the screen covered. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions", meta = (ClampMin = "1.0", Units = "s"))
	float TravelTimeoutSeconds = 30.f;

	/** Colour of the optional label shown in the middle of the covered screen (its alpha follows the fade). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions")
	FLinearColor TransitionLabelColor = FLinearColor(0.6f, 0.6f, 0.6f, 1.f);

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions", meta = (ClampMin = "6", ClampMax = "96"))
	int32 TransitionLabelFontSize = 20;

	/** The label wraps onto several centred lines beyond this width (Slate units). 0 = never wraps. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions", meta = (ClampMin = "0.0", ClampMax = "4000.0"))
	float TransitionLabelMaxWidth = 960.f;

	/**
	 * A thin bar along the bottom edge of the covered screen, as wide as the screen, filled to the transition's progress:
	 * the largest fraction reported so far by the transition itself and by UStdFlowSubsystem::ReportTransitionProgress.
	 * No timer moves it. Off: the covered screen has no bar.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions")
	bool bTransitionProgressBar = false;

	/** Height of the progress bar (Slate units, scaled with the UI like the menus). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions", meta = (ClampMin = "1.0", ClampMax = "64.0", EditCondition = "bTransitionProgressBar"))
	float TransitionProgressBarHeight = 4.f;

	/** Colour of the filled part of the bar (its alpha follows the fade). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions", meta = (EditCondition = "bTransitionProgressBar"))
	FLinearColor TransitionProgressBarColor = FLinearColor(0.3f, 0.3f, 0.3f, 1.f);

	/**
	 * Progress the transition reports when the new map has arrived. The project's own reports (content still being
	 * built under a cover hold) fill the rest; with no cover hold the bar is full as soon as the map has arrived.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions", meta = (ClampMin = "0.0", ClampMax = "1.0", EditCondition = "bTransitionProgressBar"))
	float TransitionMapLoadedProgress = 0.5f;

	/**
	 * A marker that sits on top of the progress bar and crosses the covered screen from the left edge to the right edge
	 * over the transition's minimum covered time (FStdTravelOptions::MinCoveredSeconds), then waits at the right edge.
	 * Shown only when that time is greater than zero. Off: the covered screen has no marker.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions")
	bool bTransitionMarker = false;

	/** Width and height of the marker (Slate units). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions", meta = (ClampMin = "1.0", ClampMax = "512.0", EditCondition = "bTransitionMarker"))
	FVector2D TransitionMarkerSize = FVector2D(12.0, 24.0);

	/** Colour of the plain marker, and the tint of the marker image (its alpha follows the fade). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions", meta = (EditCondition = "bTransitionMarker"))
	FLinearColor TransitionMarkerColor = FLinearColor(0.3f, 0.3f, 0.3f, 1.f);

	/**
	 * Optional image of the marker: a texture or a user interface material (an animated flipbook, for example), drawn
	 * at TransitionMarkerSize and tinted by TransitionMarkerColor. Empty: a plain rectangle in TransitionMarkerColor.
	 * Loaded when the overlay is created; the project makes sure it is cooked.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions", meta = (AllowedClasses = "/Script/Engine.Texture,/Script/Engine.MaterialInterface", EditCondition = "bTransitionMarker"))
	FSoftObjectPath TransitionMarkerImage;

	/**
	 * Optional animated marker: a texture holding a sheet of frames, TransitionMarkerSheetColumns wide and
	 * TransitionMarkerSheetRows high, read row after row from the top left. Its first TransitionMarkerSheetFrames frames
	 * play in order and loop at TransitionMarkerSheetFramesPerSecond, on the marker's own clock (the covered time the
	 * marker has crossed), so the frames go on while the marker moves and hold while it stands. Drawn at
	 * TransitionMarkerSheetSize, its bottom edge on the bar, its centre where the plain marker's centre is, tinted by
	 * TransitionMarkerColor, and mirrored left to right when the marker crosses against the way the sheet faces. Takes the
	 * place of TransitionMarkerImage and of the plain rectangle. Empty: the marker as without it. Added to the cook by the
	 * plugin; read again at the start of every covered period.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions|Marker Sheet", meta = (AllowedClasses = "/Script/Engine.Texture2D", EditCondition = "bTransitionMarker"))
	FSoftObjectPath TransitionMarkerSheet;

	/** Columns of frames in the sheet. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions|Marker Sheet", meta = (ClampMin = "1", ClampMax = "64", EditCondition = "bTransitionMarker"))
	int32 TransitionMarkerSheetColumns = 1;

	/** Rows of frames in the sheet. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions|Marker Sheet", meta = (ClampMin = "1", ClampMax = "64", EditCondition = "bTransitionMarker"))
	int32 TransitionMarkerSheetRows = 1;

	/** Frames the sheet holds (at most its columns times its rows; the cells after them are not played). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions|Marker Sheet", meta = (ClampMin = "1", ClampMax = "4096", EditCondition = "bTransitionMarker"))
	int32 TransitionMarkerSheetFrames = 1;

	/** Frames played in a second of the marker's clock. 0: the first frame only. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions|Marker Sheet", meta = (ClampMin = "0.0", ClampMax = "120.0", EditCondition = "bTransitionMarker"))
	float TransitionMarkerSheetFramesPerSecond = 12.f;

	/** Width and height of the sheet's marker on screen (Slate units). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions|Marker Sheet", meta = (ClampMin = "1.0", ClampMax = "512.0", EditCondition = "bTransitionMarker"))
	FVector2D TransitionMarkerSheetSize = FVector2D(64.0, 64.0);

	/** The sheet's figure faces left as drawn (off: it faces right). It is mirrored whenever it would face away from the way the marker crosses. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions|Marker Sheet", meta = (EditCondition = "bTransitionMarker"))
	bool bTransitionMarkerSheetFacesLeft = false;

	/**
	 * With the style on (bUseStyle), the label and the progress bar of the covered screen take the style's accent
	 * (StdUIStyle::GetAccentColor) instead of TransitionLabelColor and TransitionProgressBarColor; the label always takes
	 * the style's font. The marker keeps its own colour.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Transitions")
	bool bTransitionUsesStyleAccent = false;

	// Audio

	/** Sound Mix with one adjuster per Sound Class below. The volume sliders override its adjusters. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Audio")
	TSoftObjectPtr<USoundMix> VolumesSoundMix;

	/** Root of the hierarchy. Kept at 1: never assign sounds to it directly. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Audio")
	TSoftObjectPtr<USoundClass> MasterSoundClass;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Audio")
	TSoftObjectPtr<USoundClass> MusicSoundClass;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Audio")
	TSoftObjectPtr<USoundClass> SfxSoundClass;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Audio")
	TSoftObjectPtr<USoundClass> UiSoundClass;

	// Input

	/** Input Configs searched, in order, when code binds or queries an input tag. Add the game's configs next to the plugin's. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Input")
	TArray<TSoftObjectPtr<UStdInputConfig>> InputConfigs;

	/** Mapping contexts added to every local player and registered for key remapping. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Input")
	TArray<FStdMappingContextSetting> MappingContexts;

	/** Keys the player can never assign while remapping. Gamepad keys and axes are always refused as well. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Input")
	TArray<FKey> ReservedKeys;

	/**
	 * Rows the Controls tab lists first, in this order, with these labels. Remappable mappings not named here follow
	 * them, grouped by category as before. Empty: every remappable mapping, grouped by category.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Input")
	TArray<FStdKeyBindingRowSetting> KeyBindingRows;

	/**
	 * Player Mappable Key names never shown in the Controls tab and never remapped: the project's way to drop rows of
	 * mapping contexts it registers but does not use. A hidden mapping keeps its default key and takes no part in swaps.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Input")
	TArray<FName> HiddenKeyMappings;

	// Video

	/** The frame-rate limits the settings screen offers, in frames a second, in this order. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Video")
	TArray<int32> FrameRateLimits;

	/** The frame-rate limit of a player who has not chosen one, in frames a second (kept while the frame rate is unlimited). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Video", meta = (ClampMin = "10", ClampMax = "1000"))
	int32 DefaultFrameRateLimit = 60;

	/**
	 * A player who has not chosen gets no frame-rate limit. On by default, so a project that sets nothing runs as it did
	 * before the option existed.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Video")
	bool bDefaultFrameRateUnlimited = true;

	/**
	 * The anti-aliasing of a player who has not chosen one, by the number r.AntiAliasingMethod gives it (0 none, 1 FXAA,
	 * 2 TAA, 3 MSAA, 4 TSR). -1: the method the project's renderer settings set, so a player who changes nothing sees the
	 * project as it is.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Video", meta = (ClampMin = "-1", ClampMax = "4"))
	int32 DefaultAntiAliasingMethod = -1;

	/** V-Sync of a player who has not chosen. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Video")
	bool bDefaultVSync = false;

	/**
	 * Rows of the settings screen that are not shown. A hidden option stays at its default above, whatever the player's
	 * settings file holds.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Video")
	TArray<EStdVideoOption> HiddenVideoOptions;

	bool IsVideoOptionHidden(EStdVideoOption Option) const { return HiddenVideoOptions.Contains(Option); }

	// UI

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "UI")
	TSoftClassPtr<UStdMainMenuWidget> MainMenuWidgetClass;

	/** Title shown by the main menu's Text_Title. Empty: the Widget Blueprint keeps the text set in its designer. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "UI")
	FText MainMenuTitle;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "UI")
	TSoftClassPtr<UStdPauseMenuWidget> PauseMenuWidgetClass;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "UI")
	TSoftClassPtr<UStdSettingsWidget> SettingsWidgetClass;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "UI")
	TSoftClassPtr<UStdKeyBindingRowWidget> KeyBindingRowWidgetClass;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "UI")
	TSoftClassPtr<UStdCreditsWidget> CreditsWidgetClass;

	/** Colors, fonts and shapes of every menu. Empty: the Widget Blueprints keep the style set in their designer. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "UI")
	TSoftObjectPtr<UStdUITheme> Theme;

	/**
	 * Use Style (below) instead of the Theme asset for every menu, and its font and frame for the key prompts, the text
	 * scenes, the barcode text and the covered screen's label. Off: everything as before.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "UI|Style")
	bool bUseStyle = false;

	/** The look as values set as text in the project's config (see FStdUIStyle). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "UI|Style", meta = (EditCondition = "bUseStyle"))
	FStdUIStyle Style;
};

/**
 * Loading of the assets named in UStdProjectSettings. A setting that is empty, points to a package that
 * does not exist or does not load logs one warning (setting name, current and expected path) and returns null.
 * Never asserts: callers continue without the asset.
 */
namespace StdSettings
{
	STDCORE_API UObject* LoadSettingAsset(const FSoftObjectPath& Path, const FString& SettingName, const TCHAR* ExpectedPath);

	template <typename T>
	T* LoadAsset(const TSoftObjectPtr<T>& Ptr, const FString& SettingName, const TCHAR* ExpectedPath)
	{
		UObject* Object = LoadSettingAsset(Ptr.ToSoftObjectPath(), SettingName, ExpectedPath);
		return Cast<T>(Object);
	}

	template <typename T>
	TSubclassOf<T> LoadClass(const TSoftClassPtr<T>& Ptr, const FString& SettingName, const TCHAR* ExpectedPath)
	{
		UClass* Class = Cast<UClass>(LoadSettingAsset(Ptr.ToSoftObjectPath(), SettingName, ExpectedPath));
		return (Class && Class->IsChildOf(T::StaticClass())) ? Class : nullptr;
	}
}
