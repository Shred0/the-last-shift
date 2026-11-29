// SPDX-License-Identifier: MIT

#include "Scan/ScanColorChoice.h"

#include "Settings/StdUserSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ScanColorChoice)

const FName UScanColorChoice::Scan(TEXT("Scan"));
const FName UScanColorChoice::Residue(TEXT("Residue"));
const FName UScanColorChoice::Interactable(TEXT("Interactable"));
const FName UScanColorChoice::Entity(TEXT("Entity"));

namespace ScanColorChoiceDetail
{
	float ToLinear(float C)
	{
		C = FMath::Clamp(C, 0.f, 1.f);
		return C <= 0.04045f ? C / 12.92f : FMath::Pow((C + 0.055f) / 1.055f, 2.4f);
	}

	float ToShown(float C)
	{
		C = FMath::Clamp(C, 0.f, 1.f);
		return C <= 0.0031308f ? C * 12.92f : 1.055f * FMath::Pow(C, 1.f / 2.4f) - 0.055f;
	}

	bool ChosenIn(const UStdUserSettings& Store, FName Entry, FScanColorHSV& Out)
	{
		FString Text;
		return UScanColorChoice::IsEntry(Entry) && Store.GetProjectValue(UScanColorChoice::GetStoreKey(Entry), Text) && UScanColorChoice::Parse(Text, Out);
	}
}

const TArray<FName>& UScanColorChoice::GetEntries()
{
	static const TArray<FName> Entries = { Scan, Residue, Interactable, Entity };
	return Entries;
}

bool UScanColorChoice::IsEntry(FName Entry)
{
	return GetEntries().Contains(Entry);
}

FLinearColor UScanColorChoice::GetGameColor(FName Entry)
{
	const FScanColors& Colors = UTheLastShiftSettings::GetScanColors();
	if (Entry == Scan) { return Colors.Scan; }
	if (Entry == Residue) { return Colors.Residue; }
	if (Entry == Interactable) { return Colors.Interactable; }
	if (Entry == Entity) { return Colors.Entity; }
	return FLinearColor::Black;
}

FLinearColor UScanColorChoice::GetColorIn(const UStdUserSettings& Store, FName Entry)
{
	FScanColorHSV Chosen;
	if (ScanColorChoiceDetail::ChosenIn(Store, Entry, Chosen))
	{
		return FromHSV(Clamped(Chosen), GetGameColor(Entry).A);
	}
	return GetGameColor(Entry);
}

FLinearColor UScanColorChoice::GetColor(FName Entry)
{
	const UStdUserSettings* Store = UStdUserSettings::Get();
	return Store ? GetColorIn(*Store, Entry) : GetGameColor(Entry);
}

FScanColors UScanColorChoice::GetShown()
{
	FScanColors Out = UTheLastShiftSettings::GetScanColors();
	Out.Scan = GetColor(Scan);
	Out.Residue = GetColor(Residue);
	Out.Interactable = GetColor(Interactable);
	Out.Entity = GetColor(Entity);
	return Out;
}

bool UScanColorChoice::HasChosen(FName Entry)
{
	FScanColorHSV Unused;
	const UStdUserSettings* Store = UStdUserSettings::Get();
	return Store && ScanColorChoiceDetail::ChosenIn(*Store, Entry, Unused);
}

FScanColorHSV UScanColorChoice::GetHSV(FName Entry)
{
	FScanColorHSV Chosen;
	const UStdUserSettings* Store = UStdUserSettings::Get();
	if (Store && ScanColorChoiceDetail::ChosenIn(*Store, Entry, Chosen))
	{
		return Clamped(Chosen);
	}
	return ToHSV(GetGameColor(Entry));
}

void UScanColorChoice::SetHSV(FName Entry, const FScanColorHSV& Value)
{
	UStdUserSettings* Store = UStdUserSettings::Get();
	if (!Store || !IsEntry(Entry))
	{
		return;
	}
	Store->SetProjectValue(GetStoreKey(Entry), Format(Clamped(Value)));
	OnChanged().Broadcast();
}

void UScanColorChoice::ClearChoice(FName Entry)
{
	UStdUserSettings* Store = UStdUserSettings::Get();
	if (Store && Store->ClearProjectValue(GetStoreKey(Entry)))
	{
		OnChanged().Broadcast();
	}
}

void UScanColorChoice::ResetAll()
{
	if (UStdUserSettings* Store = UStdUserSettings::Get())
	{
		for (const FName& Entry : GetEntries())
		{
			Store->ClearProjectValue(GetStoreKey(Entry));
		}
		Store->Save();
	}
	OnChanged().Broadcast();
}

void UScanColorChoice::Save()
{
	if (UStdUserSettings* Store = UStdUserSettings::Get())
	{
		Store->Save();
	}
}

float UScanColorChoice::GetMinBrightness()
{
	return UTheLastShiftSettings::GetLegendMinBrightness();
}

FString UScanColorChoice::GetStoreKey(FName Entry)
{
	return TEXT("ScanColor.") + Entry.ToString();
}

FScanColorHSV UScanColorChoice::ToHSV(const FLinearColor& Linear)
{
	using namespace ScanColorChoiceDetail;
	const FLinearColor Shown(ToShown(Linear.R), ToShown(Linear.G), ToShown(Linear.B), 1.f);
	// LinearRGBToHSV works on the numbers it is given: here the colour as shown. R = hue in degrees, G = saturation, B = value.
	const FLinearColor HSV = Shown.LinearRGBToHSV();
	FScanColorHSV Out;
	Out.Hue = FMath::Fmod(FMath::Max(HSV.R, 0.f), 360.f);
	Out.Saturation = FMath::Clamp(HSV.G, 0.f, 1.f);
	Out.Brightness = FMath::Clamp(HSV.B, 0.f, 1.f);
	return Out;
}

FLinearColor UScanColorChoice::FromHSV(const FScanColorHSV& Value, float Alpha)
{
	using namespace ScanColorChoiceDetail;
	const FLinearColor Shown = FLinearColor(Value.Hue, Value.Saturation, Value.Brightness, 1.f).HSVToLinearRGB();
	return FLinearColor(ToLinear(Shown.R), ToLinear(Shown.G), ToLinear(Shown.B), Alpha);
}

FString UScanColorChoice::Format(const FScanColorHSV& Value)
{
	return FString::Printf(TEXT("%.2f %.4f %.4f"), Value.Hue, Value.Saturation, Value.Brightness);
}

bool UScanColorChoice::Parse(const FString& Text, FScanColorHSV& OutValue)
{
	TArray<FString> Parts;
	Text.ParseIntoArrayWS(Parts);
	if (Parts.Num() != 3 || !Parts[0].IsNumeric() || !Parts[1].IsNumeric() || !Parts[2].IsNumeric())
	{
		return false;
	}
	OutValue.Hue = FCString::Atof(*Parts[0]);
	OutValue.Saturation = FCString::Atof(*Parts[1]);
	OutValue.Brightness = FCString::Atof(*Parts[2]);
	return true;
}

FScanColorHSV UScanColorChoice::Clamped(const FScanColorHSV& Value)
{
	FScanColorHSV Out;
	Out.Hue = FMath::Fmod(Value.Hue, 360.f);
	if (Out.Hue < 0.f)
	{
		Out.Hue += 360.f;
	}
	Out.Saturation = FMath::Clamp(Value.Saturation, 0.f, 1.f);
	Out.Brightness = FMath::Clamp(Value.Brightness, GetMinBrightness(), 1.f);
	return Out;
}

FSimpleMulticastDelegate& UScanColorChoice::OnChanged()
{
	static FSimpleMulticastDelegate Delegate;
	return Delegate;
}
