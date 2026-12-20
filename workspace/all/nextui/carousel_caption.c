// A Carousel caption's info rows from a game's facts (and Home's reason): the rows, the cut to the rows a caption has
// room for, the header's and the left-anchored caption's one line, and a row's text. Pure, host-tested.

#include "carousel_caption.h"

#include <string.h>

static void setLine(CarLine* l, CarLineKind kind, const char* text) {
	l->kind = kind;
	size_t keep = GameInfo_utf8Cut(text, sizeof(l->text) - 1);
	memcpy(l->text, text, keep);
	l->text[keep] = '\0';
}

// The play time and the achievement count with its next goal, as against the reason.
static bool isStat(CarLineKind kind) {
	return kind == CARLINE_TIME || kind == CARLINE_ACH || kind == CARLINE_NEXT;
}

static bool isDetails(CarLineKind k) {
	return k == CARLINE_GENRE || k == CARLINE_RELEASE;
}
static bool isTime(CarLineKind k) {
	return k == CARLINE_TIME;
}
static bool isAch(CarLineKind k) {
	return k == CARLINE_ACH || k == CARLINE_NEXT;
}
static bool notNext(CarLineKind k) {
	return k != CARLINE_NEXT;
}

int CarCap_fromSegs(const InfoSeg* segs, int n, CarLine* out) {
	int count = 0;
	for (int i = 0; i < n && count < CARCAP_MAX_LINES; i++) {
		switch (segs[i].kind) {
		case INFO_SEG_TIME:
			setLine(&out[count++], CARLINE_TIME, segs[i].text);
			break;
		case INFO_SEG_ACH:
			setLine(&out[count++], CARLINE_ACH, segs[i].text);
			break;
		case INFO_SEG_NEXT:
			setLine(&out[count++], CARLINE_NEXT, segs[i].text);
			break;
		case INFO_SEG_GENRE:
			setLine(&out[count++], CARLINE_GENRE, segs[i].text);
			break;
		case INFO_SEG_RELEASE:
			setLine(&out[count++], CARLINE_RELEASE, segs[i].text);
			break;
		default:
			break;
		}
	}
	return count;
}

static CarRow* newRow(CarRows* out) {
	if (out->n == CARCAP_MAX_ROWS)
		return NULL;
	CarRow* r = &out->row[out->n++];
	r->n = 0;
	return r;
}

static void addLine(CarRow* r, const CarLine* l) {
	if (r && r->n < CARCAP_MAX_LINES)
		r->line[r->n++] = *l;
}

// The lines of the wanted kinds as one row, none when there are none.
static void addGroupRow(const CarLine* lines, int n, bool (*want)(CarLineKind), CarRows* out) {
	CarRow* r = NULL;
	for (int i = 0; i < n; i++) {
		if (!want(lines[i].kind))
			continue;
		if (!r && !(r = newRow(out)))
			return;
		addLine(r, &lines[i]);
	}
}

void CarCap_rows(const CarLine* lines, int n, CarRows* out) {
	out->n = 0;
	addGroupRow(lines, n, isAch, out);
	for (int i = 0; i < n; i++)
		if (!isStat(lines[i].kind))
			addLine(newRow(out), &lines[i]);
	addGroupRow(lines, n, isTime, out);
}

static bool rowHasKind(const CarRow* r, const CarLine* line, int nline) {
	for (int i = 0; i < r->n; i++)
		for (int j = 0; j < nline; j++)
			if (r->line[i].kind == line[j].kind)
				return true;
	return false;
}

static bool rowHasStat(const CarRow* r) {
	for (int i = 0; i < r->n; i++)
		if (isStat(r->line[i].kind))
			return true;
	return false;
}

// A row's place in the cut: sharing a kind with the title's line first, then the stats, then the rest.
static int rowRank(const CarRow* r, const CarLine* line, int nline) {
	if (rowHasKind(r, line, nline))
		return 0;
	return rowHasStat(r) ? 1 : 2;
}

void CarCap_cut(const CarRows* rows, const CarLine* line, int nline, int max, CarRows* out) {
	out->n = 0;
	if (max <= 0)
		return;
	if (nline > 0 && (max == 1 || rows->n == 0)) {
		CarRow* r = newRow(out);
		for (int i = 0; i < nline; i++)
			addLine(r, &line[i]);
		return;
	}
	if (rows->n <= max) {
		*out = *rows;
		return;
	}
	// Rank each row, then keep the max best (a stable pick: earlier rows win a tie), in their order.
	int rank[CARCAP_MAX_ROWS];
	bool keep[CARCAP_MAX_ROWS] = {false};
	for (int i = 0; i < rows->n; i++)
		rank[i] = rowRank(&rows->row[i], line, nline);
	int kept = 0;
	for (int want = 0; want <= 2 && kept < max; want++)
		for (int i = 0; i < rows->n && kept < max; i++)
			if (rank[i] == want) {
				keep[i] = true;
				kept++;
			}
	for (int i = 0; i < rows->n; i++)
		if (keep[i])
			out->row[out->n++] = rows->row[i];
}

static int copyKinds(const CarLine* lines, int n, bool (*want)(CarLineKind), CarLine* out) {
	int count = 0;
	for (int i = 0; i < n && count < CARCAP_MAX_LINES; i++)
		if (want(lines[i].kind))
			out[count++] = lines[i];
	return count;
}

int CarCap_headerLine(const CarLine* facts, int n, CarLine* out) {
	int count = copyKinds(facts, n, isTime, out);
	if (count)
		return count;
	count = copyKinds(facts, n, isDetails, out);
	return count ? count : copyKinds(facts, n, isAch, out);
}

int CarCap_leftLine(const CarLine* line, int n, CarLine* out) {
	return copyKinds(line, n, notNext, out);
}

// Appends text to out (len bytes used of size), cut without splitting a UTF-8 sequence.
static void append(char* out, size_t size, size_t* len, const char* text) {
	size_t keep = GameInfo_utf8Cut(text, size - 1 - *len);
	memcpy(out + *len, text, keep);
	*len += keep;
	out[*len] = '\0';
}

void CarCap_rowText(const CarRow* r, char* out, size_t size) {
	if (size == 0)
		return;
	size_t len = 0;
	out[0] = '\0';
	for (int i = 0; i < r->n; i++) {
		if (i > 0)
			append(out, size, &len, CARCAP_SEP);
		append(out, size, &len, r->line[i].text);
	}
}

int CarCap_homeInfo(const char* reason, const CarLine* facts, int n, bool reason_has_time, CarLine* out) {
	int count = 0;
	if (reason && reason[0])
		setLine(&out[count++], CARLINE_REASON, reason);
	for (int i = 0; i < n && count < CARCAP_MAX_LINES; i++)
		if (!(reason_has_time && facts[i].kind == CARLINE_TIME))
			out[count++] = facts[i];
	return count;
}
