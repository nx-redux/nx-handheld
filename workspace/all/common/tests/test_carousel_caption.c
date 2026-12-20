// CarCap (nextui/carousel_caption.c): a Carousel caption's info rows, its cut to the rows that fit, the page title's
// line, the left-anchored line, a row's text and Home's reason with the facts.
#include "../../nextui/carousel_caption.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static CarLine L(CarLineKind kind, const char* text) {
	CarLine l;
	l.kind = kind;
	snprintf(l.text, sizeof(l.text), "%s", text);
	return l;
}

#define T L(CARLINE_TIME, "3h 5m")
#define A L(CARLINE_ACH, "4 of 20")
#define N L(CARLINE_NEXT, "Next: Boss")
#define R L(CARLINE_REASON, "Pinned")

static bool same_line(const CarLine* a, const CarLine* b) {
	return a->kind == b->kind && strcmp(a->text, b->text) == 0;
}

// The row r of rows holds exactly the n lines want.
static bool row_is(const CarRows* rows, int r, const CarLine* want, int n) {
	if (r >= rows->n || rows->row[r].n != n)
		return false;
	for (int i = 0; i < n; i++)
		if (!same_line(&rows->row[r].line[i], &want[i]))
			return false;
	return true;
}

static CarRows rows_of(const CarLine* lines, int n) {
	CarRows out;
	CarCap_rows(lines, n, &out);
	return out;
}

static void rows(void) {
	CarLine tan[] = {T, A, N};
	CarRows r = rows_of(tan, 3);
	assert(r.n == 2);
	assert(row_is(&r, 0, (CarLine[]){A, N}, 2)); // the stats on one row
	assert(row_is(&r, 1, (CarLine[]){T}, 1));	 // the time last
	CarLine t[] = {T};
	r = rows_of(t, 1);
	assert(r.n == 1 && row_is(&r, 0, t, 1));
	r = rows_of(NULL, 0);
	assert(r.n == 0);
	CarLine rat[] = {R, A, T};
	r = rows_of(rat, 3);
	assert(r.n == 3);
	assert(row_is(&r, 0, (CarLine[]){A}, 1));
	assert(row_is(&r, 1, (CarLine[]){R}, 1));
	assert(row_is(&r, 2, (CarLine[]){T}, 1));
}

static void cut(void) {
	CarLine tan[] = {T, A, N}, t[] = {T}, rat[] = {R, A, T}, r_[] = {R};
	CarRows full = rows_of(tan, 3), out;
	CarCap_cut(&full, t, 1, 1, &out); // one row: the line itself
	assert(out.n == 1 && row_is(&out, 0, t, 1));
	CarCap_cut(&full, t, 1, 3, &out); // the rows fit
	assert(out.n == 2 && row_is(&out, 0, (CarLine[]){A, N}, 2) && row_is(&out, 1, t, 1));
	CarRows home = rows_of(rat, 3);
	CarCap_cut(&home, r_, 1, 2, &out); // the line's kind first, then a stat; order kept
	assert(out.n == 2 && row_is(&out, 0, (CarLine[]){A}, 1) && row_is(&out, 1, r_, 1));
	CarCap_cut(&full, t, 1, 0, &out);
	assert(out.n == 0);
	CarCap_cut(&home, NULL, 0, 0, &out);
	assert(out.n == 0);
	CarRows none = rows_of(NULL, 0);
	CarCap_cut(&none, t, 1, 3, &out); // no rows: the line
	assert(out.n == 1 && row_is(&out, 0, t, 1));
	CarCap_cut(&none, NULL, 0, 3, &out);
	assert(out.n == 0);
}

static void header_line(void) {
	CarLine tan[] = {T, A, N}, an[] = {A, N}, out[CARCAP_MAX_LINES];
	CarLine g = L(CARLINE_GENRE, "RPG"), rel = L(CARLINE_RELEASE, "1994 \xc2\xb7 Square");
	CarLine d_an[] = {g, rel, A, N};
	assert(CarCap_headerLine(tan, 3, out) == 1 && same_line(&out[0], &tan[0]));
	assert(CarCap_headerLine(d_an, 4, out) == 2 && same_line(&out[0], &g) && same_line(&out[1], &rel));
	assert(CarCap_headerLine(an, 2, out) == 2 && same_line(&out[0], &an[0]) && same_line(&out[1], &an[1]));
	assert(CarCap_headerLine(NULL, 0, out) == 0);
}

static void left_line(void) {
	CarLine an[] = {A, N}, t[] = {T}, out[CARCAP_MAX_LINES];
	assert(CarCap_leftLine(an, 2, out) == 1 && same_line(&out[0], &an[0]));
	assert(CarCap_leftLine(t, 1, out) == 1 && same_line(&out[0], &t[0]));
}

static void row_text(void) {
	CarRow r = {{A, N}, 2};
	char out[160];
	CarCap_rowText(&r, out, sizeof(out));
	assert(strcmp(out, "4 of 20 \xc2\xb7 Next: Boss") == 0);
	char small[10]; // 9 bytes: the dot's second byte would not fit, so the dot goes whole and "N" takes the room
	CarCap_rowText(&r, small, sizeof(small));
	assert(strcmp(small, "4 of 20 N") == 0);
}

static void home_info(void) {
	CarLine at[] = {A, T}, t[] = {T}, out[CARCAP_MAX_LINES];
	int n = CarCap_homeInfo("Most played \xc2\xb7 3h 32m", at, 2, true, out);
	assert(n == 2 && out[0].kind == CARLINE_REASON && strcmp(out[0].text, "Most played \xc2\xb7 3h 32m") == 0);
	assert(same_line(&out[1], &at[0]));
	n = CarCap_homeInfo("Pinned", t, 1, false, out);
	assert(n == 2 && out[0].kind == CARLINE_REASON && strcmp(out[0].text, "Pinned") == 0 && same_line(&out[1], &t[0]));
	n = CarCap_homeInfo("", t, 1, false, out);
	assert(n == 1 && same_line(&out[0], &t[0]));
}

static void from_segs(void) {
	InfoSeg segs[3] = {{INFO_SEG_TIME, "Today"}, {INFO_SEG_ACH, "4 of 20"}, {INFO_SEG_NEXT, "Next: Boss"}};
	CarLine out[CARCAP_MAX_LINES];
	assert(CarCap_fromSegs(segs, 3, out) == 3);
	assert(out[0].kind == CARLINE_TIME && strcmp(out[0].text, "Today") == 0);
	assert(out[1].kind == CARLINE_ACH && strcmp(out[1].text, "4 of 20") == 0);
	assert(out[2].kind == CARLINE_NEXT && strcmp(out[2].text, "Next: Boss") == 0);
	assert(CarCap_fromSegs(segs, 0, out) == 0);
}

int main(void) {
	rows();
	cut();
	header_line();
	left_line();
	row_text();
	home_info();
	from_segs();
	printf("carousel_caption: all tests passed\n");
	return 0;
}
