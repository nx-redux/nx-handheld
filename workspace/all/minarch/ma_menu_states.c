// The in-game menu's save-state slots: their previews, saving, loading, and the save made on quit.

#include "ma_internal.h"
#include "ma_menu_states.h"
#include "ma_menu_internal.h"
#include "ma_menu.h"
#include "ma_screenshot.h"
#include "ma_game.h"
#include "ma_rewind.h"
#include "ma_saves.h"
#include "config.h"
#include "netplay_helper.h"
#include "notification.h"
#include "ra_integration.h"
#include "utils.h"

void Menu_initState(void) {
	if (exists(menu.slot_path))
		menu.slot = getInt(menu.slot_path);
	// The slot file may point at a hidden slot: RESUME_SLOT_DEFAULT (8) or the
	// AUTO_RESUME_SLOT (9) that a plain quit writes to. Neither is user-visible
	// in the Save/Load menu, so snap back to a regular slot (0-7) for the UI.
	// A corrupt slot file can also yield a negative value.
	if (menu.slot < 0 || menu.slot >= MENU_SLOT_COUNT)
		menu.slot = 0;

	menu.save_exists = 0;
	menu.preview_exists = 0;
}
void Menu_updateState(void) {
	char save_path[MAX_PATH];
	State_getSlotPath(menu.slot, save_path);

	// always sanitized/outer name, to keep main UI from having to inspect archives
	snprintf(menu.bmp_path, sizeof(menu.bmp_path), "%s/%s.%d.bmp", menu.minui_dir, game.name, menu.slot);
	snprintf(menu.txt_path, sizeof(menu.txt_path), "%s/%s.%d.txt", menu.minui_dir, game.name, menu.slot);

	menu.save_exists = exists(save_path);
	menu.preview_exists = menu.save_exists && exists(menu.bmp_path);
}

// X on Quit skips the autosave below, so it is only offered when there is one to skip.
bool Menu_canAutosaveQuit(void) {
	// Block save states during multiplayer - causes connection breaks
	if (Multiplayer_isActive())
		return false;
	return core.serialize_size && core.serialize_size(); // core cannot save states otherwise
}
int Menu_saveAutoState(void) {
	if (State_autosave())
		return 1;
	char state_path[MAX_PATH]; // truncated, it cannot be checked: assume a state is there
	int old_state = State_getSlotPath(AUTO_RESUME_SLOT, state_path) != 0 || exists(state_path);
	return SavePaths_markersAfterSave(0, core.serialize_size() != 0, old_state);
}
const char* Menu_autoSlotPreviewPath(void) {
	static char path[MAX_PATH];
	snprintf(path, sizeof(path), "%s/%s.%d.bmp", menu.minui_dir, game.name, AUTO_RESUME_SLOT);
	return path;
}
// Leaving a game saves to the hidden auto-resume slot, with a switcher
// screenshot, and repoints the .minui slot file at it, so RESUME always returns
// to the exact quit moment and no manual slot is replaced. Returns whether the
// markers were written.
static int Menu_writeAutoSlot(SDL_Surface* picture) {
	if (!Menu_saveAutoState())
		return 0;

	// disc path marker for multi-disc games, matching Menu_saveState
	if (menu.total_discs && menu.disc >= 0) {
		char txt_path[MAX_PATH];
		snprintf(txt_path, sizeof(txt_path), "%s/%s.%d.txt", menu.minui_dir, game.name, AUTO_RESUME_SLOT);
		char* disc_path = menu.disc_paths[menu.disc];
		putFile(txt_path, disc_path + strlen(menu.base_path));
	}

	// encoded in the background (~0.3 s) while minarch winds down; main waits
	// for it before exiting
	if (picture)
		Menu_queueSurfaceSave(picture, Menu_autoSlotPreviewPath());

	putInt(menu.slot_path, AUTO_RESUME_SLOT);
	sync(); // State_write's own flush came before the markers
	return 1;
}
void Menu_autosaveQuit(void) {
	if (!Menu_canAutosaveQuit())
		return;
	// leaving: the menu's low clock would only slow the save and the teardown
	PWR_setCPUSpeed(CPU_SPEED_PERFORMANCE);
	Menu_writeAutoSlot(menu.bitmap); // the menu is open: the frame the user quit on
}
int Menu_autosaveShortcut(void) {
	// Block save states during multiplayer - causes connection breaks
	if (Multiplayer_isActive())
		return 0;
	// the game's save first, as the menu and sleep do: a resume state always
	// holds the save that is on the card, so one that differs is an older one
	SRAM_write();
	RTC_write();
	// the frame the player left on, before the save moves on from it
	SDL_Surface* shot = Menu_captureScreenSurface(SDL_PIXELFORMAT_ARGB8888);
	// without a picture the launcher would open on an older one
	int pictured = Menu_writeAutoSlot(shot) && shot;
	SDL_FreeSurface(shot);
	return pictured;
}

void Menu_saveState(void) {
	// Block save states during multiplayer - causes connection breaks
	if (Multiplayer_isActive())
		return;

	Menu_updateState();

	// the game's save first (see Menu_autosaveShortcut); already on the card from the menu
	SRAM_write();
	RTC_write();

	// if already in menu use menu.bitmap for the picture, otherwise capture one now, before the
	// save takes its time
	SDL_Surface* shot = NULL;
	if (newScreenshot) {
		shot = Menu_captureScreenSurface(SDL_PIXELFORMAT_ARGB8888);
		newScreenshot = 0;
	}
	SDL_Surface* picture = shot ? shot : menu.bitmap;

	state_slot = menu.slot;
	int success = State_write();

	// on a failure the slot keeps its older state, so also that one's marker and picture
	int marked = success || SavePaths_markersAfterSave(0, core.serialize_size() != 0, menu.save_exists);
	if (marked) {
		if (menu.total_discs && menu.disc >= 0) {
			char* disc_path = menu.disc_paths[menu.disc];
			putFile(menu.txt_path, disc_path + strlen(menu.base_path));
		}
		if (picture)
			Menu_queueSurfaceSave(picture, menu.bmp_path);
		putInt(menu.slot_path, menu.slot);
		sync(); // State_write's own flush came before the markers
	}
	SDL_FreeSurface(shot);

	// Show notification if enabled
	if (CFG_getNotifyManualSave()) {
		char msg[NOTIFICATION_MAX_MESSAGE];
		// User-facing slots are 1-8 (internal 0-7)
		snprintf(msg, sizeof(msg), success ? "State Saved - Slot %d" : "Save Failed - Slot %d", menu.slot + 1);
		Notification_push(NOTIFICATION_SAVE_STATE, msg, NULL);
	}
}
void Menu_loadState(void) {
	// Block load states during multiplayer - causes connection breaks
	if (Multiplayer_isActive())
		return;

	Menu_updateState();

	if (menu.save_exists) {
		int disc_changed = 0;
		if (menu.total_discs && menu.disc >= 0) {
			char slot_disc_name[MAX_PATH];
			slot_disc_name[0] = '\0'; // getFile writes nothing if the .txt is missing
			getFile(menu.txt_path, slot_disc_name, MAX_PATH);

			char slot_disc_path[MAX_PATH];
			if (slot_disc_name[0] == '/')
				snprintf(slot_disc_path, sizeof(slot_disc_path), "%s", slot_disc_name);
			else
				snprintf(slot_disc_path, sizeof(slot_disc_path), "%s%s", menu.base_path, slot_disc_name);

			char* disc_path = menu.disc_paths[menu.disc];
			if (!exactMatch(slot_disc_path, disc_path)) {
				int changed = Game_changeDisc(slot_disc_path);
				Menu_syncDiscIndex();
				if (!changed) {
					// wrong disc and no way to swap it - loading the state
					// anyway would silently mix disc and save
					Notification_push(NOTIFICATION_NOTICE, "Load Failed - Wrong Disc", NULL);
					return;
				}
				disc_changed = 1;
			}
		}

		state_slot = menu.slot;
		putInt(menu.slot_path, menu.slot);
		int success;
		if (disc_changed) {
			// The pre-load state belongs to the disc that was just ejected.
			State_invalidateUndo();
			success = State_read();
		} else {
			success = State_readWithUndo();
		}
		// after a failed load the game plays on from where it was, unless its disc changed
		if (success || disc_changed) {
			Rewind_on_state_change();
			State_cancelPendingResume(); // it would land on top of this state
		}

		// Show notification if enabled
		if (CFG_getNotifyLoad()) {
			char msg[NOTIFICATION_MAX_MESSAGE];
			const char* reason = success ? NULL : State_refusalReason();
			if (reason)
				snprintf(msg, sizeof(msg), "Load Failed - %s", reason);
			else // user-facing slots are 1-8 (internal 0-7)
				snprintf(msg, sizeof(msg), success ? "State Loaded - Slot %d" : "Load Failed - Slot %d", menu.slot + 1);
			Notification_push(success ? NOTIFICATION_LOAD_STATE : NOTIFICATION_NOTICE, msg, NULL);
		}
	}
}

void Menu_undoLoadState(void) {
	// Deserializing state during multiplayer breaks the active connection.
	if (Multiplayer_isActive())
		return;

	int success = State_undoLoad();

	// Hardcore mode emits its own achievement notification.
	if (CFG_getNotifyLoad() && !RA_isHardcoreModeActive()) {
		Notification_push(NOTIFICATION_LOAD_STATE,
						  success ? "Load State Undone" : "Nothing To Undo", NULL);
	}
}
