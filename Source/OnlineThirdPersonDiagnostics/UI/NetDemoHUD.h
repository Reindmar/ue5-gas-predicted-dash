#pragma once

#include "GameFramework/HUD.h"
#include "NetDemoHUD.generated.h"

class FNetDemoHudCanvas;
class UFont;
class UNetDemoFilmingControls;

/**
 * Lays out what the project shows on screen: the story of the dash for somebody who has never worked on networking, and the
 * state of the local character beside it.
 * Exists on each client for its own player only. Every frame it reads the ability system and the measurement subsystems
 * and changes nothing; no gameplay class knows it exists.
 */
UCLASS()
class ANetDemoHUD : public AHUD
{
	GENERATED_BODY()

public:
	ANetDemoHUD();

	virtual void DrawHUD() override;

private:
	/** Which of the two dashes is played, what that means, and how bad the network is. */
	void DrawHeader(FNetDemoHudCanvas& HudCanvas) const;
	FString DescribeNetwork() const;

	/** The corrections of the last moment, newest first, in one place of the screen. */
	void DrawCorrections(FNetDemoHudCanvas& HudCanvas) const;

	/** A warning with a running counter while nothing arrives from the server. */
	void DrawConnectionLost(FNetDemoHudCanvas& HudCanvas) const;

	/** How many dashes of each mode the server has pulled back since the session began. */
	void DrawTally(FNetDemoHudCanvas& HudCanvas) const;

	/** The keys that matter for the demonstration. */
	void DrawKeys(FNetDemoHudCanvas& HudCanvas) const;

	void DrawTimeline(FNetDemoHudCanvas& HudCanvas) const;
	void DrawOwnCharacter(FNetDemoHudCanvas& HudCanvas) const;
	void DrawOtherCharacters(FNetDemoHudCanvas& HudCanvas);
	void DrawCrosshair();

	UPROPERTY()
	TObjectPtr<const UFont> Typeface;

	/** The HUD is the one actor that exists on each client for its own player only, so the demonstration's keys live on it. */
	UPROPERTY(VisibleAnywhere, Category = "Filming")
	TObjectPtr<UNetDemoFilmingControls> FilmingControls;
};
