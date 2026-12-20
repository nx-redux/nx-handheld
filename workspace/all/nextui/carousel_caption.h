#ifndef CAROUSEL_CAPTION_H
#define CAROUSEL_CAPTION_H

#include <stdbool.h>
#include <stddef.h>

#include "gameinfo_text.h" // InfoSeg

// A Carousel caption's info rows from a game's facts (and Home's reason). SDL-free, host-tested
// (common/tests/test_carousel_caption.c).

typedef enum { CARLINE_TIME,
			   CARLINE_ACH,
			   CARLINE_NEXT,
			   CARLINE_REASON,
			   CARLINE_GENRE,
			   CARLINE_RELEASE } CarLineKind; // REASON: why the game is on Home
typedef struct {
	CarLineKind kind;
	char text[160];
} CarLine;
#define CARCAP_MAX_LINES 6
#define CARCAP_MAX_ROWS 6
#define CARCAP_SEP " \xc2\xb7 " // " · " between a row's lines
typedef struct {
	CarLine line[CARCAP_MAX_LINES];
	int n;
} CarRow;
typedef struct {
	CarRow row[CARCAP_MAX_ROWS];
	int n;
} CarRows;

// The game's segments as lines (TIME / ACH / NEXT), order kept; returns the count (at most CARCAP_MAX_LINES).
int CarCap_fromSegs(const InfoSeg* segs, int n, CarLine* out);
// The caption's rows: the achievement count with its next goal on one row (in order), each other line a row of its
// own, the play time last. The column under a card is narrow, so the time beside the count would cut the count short.
void CarCap_rows(const CarLine* lines, int n, CarRows* out);
// The rows a caption with room for max keeps: none for max <= 0; line (the page title's) as the one row at max 1 or
// with no rows; all of rows where they fit; else max of them, the rows sharing a kind with line first, then the play
// time and achievements, then the rest, in their order.
void CarCap_cut(const CarRows* rows, const CarLine* line, int nline, int max, CarRows* out);
// A game list header's line under the title: the play time, else the achievement count with its next goal; returns
// the count (0: no line).
int CarCap_headerLine(const CarLine* facts, int n, CarLine* out);
// The left-anchored caption's line: the next goal dropped, so the line fits beside the card; returns the count.
int CarCap_leftLine(const CarLine* line, int n, CarLine* out);
// The row's lines joined with CARCAP_SEP, cut to size without splitting a UTF-8 sequence.
void CarCap_rowText(const CarRow* r, char* out, size_t size);
// Home's info: the reason (none when "") then the facts, the play time left out when reason_has_time (the reason
// already says it); returns the count.
int CarCap_homeInfo(const char* reason, const CarLine* facts, int n, bool reason_has_time, CarLine* out);

#endif
