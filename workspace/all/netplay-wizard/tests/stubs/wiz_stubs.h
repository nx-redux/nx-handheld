// The screen, input and helper calls the wizard's network code makes, for a
// host build without SDL (wiz_peer.c implements them).
#ifndef WIZ_STUBS_H
#define WIZ_STUBS_H

#include <stdbool.h>
#include <stdint.h>

typedef struct SDL_Surface SDL_Surface;
typedef struct TTF_Font TTF_Font;
extern struct Fonts {
	TTF_Font* large;
} font;
extern volatile bool app_quit;

enum { BTN_A = 1,
	   BTN_B = 2 };
enum { LAYER_SCROLLTEXT = 1 };

uint32_t SDL_GetTicks(void);
void GFX_startFrame(void);
void GFX_sync(void);
void GFX_flip(SDL_Surface* s);
void GFX_clear(SDL_Surface* s);
void GFX_clearLayers(int layer);
void PAD_poll(void);
bool PAD_justPressed(int btn);
void PWR_update(bool* dirty, void* setting, void* before, void* after);
void mkdir_p(const char* path);

void UI_renderWaitingScreen(SDL_Surface* s, const char* title, const char* big, const char* instruction, const char* status, char** hints);
void UI_renderCenteredMessage(SDL_Surface* s, const char* message);
int UI_renderButtonHintBar(SDL_Surface* s, char** hints);
void UI_noticeModal(SDL_Surface* s, const char* title, const char* message, char** hints, uint32_t ms, const volatile bool* quit);
bool UI_confirmModalHints(SDL_Surface* s, const char* title, const char* subtitle, char** hints, const volatile bool* quit, bool clear, bool reset);

typedef struct {
	const char* label;
} ListViewRow;
typedef enum { LISTVIEW_NONE,
			   LISTVIEW_ACTIVATED,
			   LISTVIEW_BACK } ListViewActionType;
typedef struct {
	ListViewActionType type;
	int index;
} ListViewAction;
typedef struct {
	const char* title;
	TTF_Font* font;
	int count;
	void (*get_row)(void* ctx, int i, bool selected, ListViewRow* out);
	void* ctx;
	const void* list_id;
	const char* empty_title;
	char** hint_pairs;
	int selected;
} ListView;
ListViewAction UI_listViewHandleInput(ListView* v);
void UI_listViewReset(ListView* v, int count, const void* id);
void UI_listViewRender(ListView* v, SDL_Surface* s);
bool UI_listViewBusy(ListView* v);
void UI_listViewTickIdle(ListView* v);

#endif
