// Host test for leds.c: which LED zones each Ambient mode lights, per device. leds.c is included whole, with what it
// uses of api.h, config.h and the platform (all of which pull in SDL) stood in for here.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define __API_H__
#define __CONFIG_H__
#define __GFX_INTERNAL_H__
#define MAX_LIGHTS 5 // tg5040's; the Smart Pro S has 4, and no zone past its third

typedef struct {
	char name[255];
	char filename[255];
	int effect;
	int speed;
	int brightness;
	uint32_t color1;
	uint32_t color2;
	int updated;
	int colorFrames[255];
	int trigger;
	int inbrightness;
	int cycles;
} LightSettings;
#define LED_EFFECT_STATIC 4
#define PWR_LOW_CHARGE 10

enum LightProfile {
	LIGHT_PROFILE_DEFAULT,
	LIGHT_PROFILE_OFF,
	LIGHT_PROFILE_LOW_BATTERY,
	LIGHT_PROFILE_CRITICAL_BATTERY,
	LIGHT_PROFILE_CHARGING,
	LIGHT_PROFILE_SLEEP,
	LIGHT_PROFILE_AMBIENT,
};

#define LOG_debug(...) ((void)0)
#define LOG_warn(...) ((void)0)
#define LOG_error(...) ((void)0)

void LEDS_setProfile(int profile);
void LEDS_applyRules(void);
void LEDS_updateLeds(void);
int LEDS_getProfileOverride(void);

static uint32_t SDL_GetTicks(void) {
	return 0;
}
static bool PWR_isInitialized(void) {
	return true;
}
static bool PWR_isCharging(void) {
	return false;
}
static int PWR_getCharge(void) {
	return 100;
}
static bool CFG_getFnLEDs(void) {
	return false;
}
int InitializedSettings(void) {
	return 1;
}
int GetFnMode(void) {
	return 0;
}

#define USER_COLOR 0x112233
#define USER_EFFECT 2
static const char* zones[MAX_LIGHTS];
static int zone_count;
static char lit[64]; // the zones last written with the game's colour, "f1 f2 "

static int PLAT_getLedCount(void) {
	return zone_count;
}
static void PLAT_initLeds(LightSettings* lights) {
	memset(lights, 0, sizeof(LightSettings) * MAX_LIGHTS);
	for (int i = 0; i < zone_count; i++) {
		strcpy(lights[i].filename, zones[i]);
		lights[i].brightness = 100;
		lights[i].color1 = USER_COLOR;
		lights[i].effect = USER_EFFECT;
	}
}
static void PLAT_setLedInbrightness(LightSettings* led) {
	(void)led;
}
static void PLAT_setLedBrightness(LightSettings* led) {
	(void)led;
}
static void PLAT_setLedEffectCycles(LightSettings* led) {
	(void)led;
}
static void PLAT_setLedEffectSpeed(LightSettings* led) {
	(void)led;
}
static void PLAT_setLedColor(LightSettings* led) {
	if (led->color1 == USER_COLOR) {
		assert(led->effect == USER_EFFECT);
		return;
	}
	assert(led->effect == LED_EFFECT_STATIC);
	strcat(lit, led->filename);
	strcat(lit, " ");
}
static void PLAT_setLedEffect(LightSettings* led) {
	(void)led;
}

#include "../leds.c"

// Every mode in a row in one game, as when the player steps through the option: a zone the new mode leaves out must
// not keep the game's colour.
static void check(const char* device, const char* const* names, int count, const char* const expected[8]) {
	zone_count = count;
	for (int i = 0; i < count; i++)
		zones[i] = names[i];
	lights = NULL;
	LEDS_initLeds();
	LEDS_pushProfileOverride(LIGHT_PROFILE_AMBIENT);
	const uint32_t frame[1] = {0xFF0000FF};
	const int order[] = {1, 2, 3, 4, 5, 6, 7, 1, 7, 6, 5, 4, 3, 2};
	for (unsigned i = 0; i < sizeof(order) / sizeof(order[0]); i++) {
		GFX_setAmbientColor(frame, 1, 1, 4, order[i]);
		lit[0] = '\0';
		LEDS_updateLeds();
		if (strcmp(lit, expected[order[i]]) != 0) {
			printf("%s, mode %d: lit \"%s\", expected \"%s\"\n", device, order[i], lit, expected[order[i]]);
			assert(0);
		}
	}
}

int main(void) {
	// Off, All, Top, FN, LR, Top/LR, Sticks, Sticks/LR (the ambient labels in minarch; only the Brick Pro is offered
	// the last two). "lr" is the Brick's triggers and the Brick Pro's stick rings.
	const char* brick[] = {"f1", "f2", "m", "lr"};
	check("Brick", brick, 4, (const char*[]){"", "f1 f2 m lr ", "m ", "f1 f2 ", "lr ", "m lr ", "", "lr "});
	const char* brickpro[] = {"f1", "f2", "m", "lr", "rear"};
	check("Brick Pro", brickpro, 5,
		  (const char*[]){"", "f1 f2 m lr rear ", "m ", "f1 f2 ", "rear ", "m rear ", "lr ", "lr rear "});
	const char* smartpro[] = {"l", "r", "m"};
	check("Smart Pro", smartpro, 3, (const char*[]){"", "l r m ", "m ", "l r ", "l r ", "l r m ", "l r ", "l r "});
	printf("test_leds_ambient: OK\n");
	return 0;
}
