// What Home's layouts share (nextui/home_layout.h): a card caption's baselines.
#include "../../nextui/home_layout.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static int near(float a, float b) {
	return fabsf(a - b) < 0.01f;
}

// The Continue caption's baselines above the card's bottom grow with its info line: the Brick's 21 px time 21 px up and
// the title 28 px over it, at 33 px 33 up and the title 44 over it (the stats lines' gap).
static void caption_baselines(void) {
	float sub, title;
	HomeLayout_captionBaselines(21, 49, 21, 21, &sub, &title);
	assert(near(sub, 21) && near(title, 49));
	HomeLayout_captionBaselines(21, 49, 21, 33, &sub, &title);
	assert(near(sub, 33) && near(title, 33 + 28 * 33.0f / 21));
	HomeLayout_captionBaselines(21, 49, 0, 33, &sub, &title); // no base size: as given
	assert(near(sub, 21) && near(title, 49));
}

int main(void) {
	caption_baselines();
	printf("test_home_layout: all passed\n");
	return 0;
}
