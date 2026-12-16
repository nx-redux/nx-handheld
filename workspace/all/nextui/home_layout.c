// What Home's layouts share (home_layout.h). Pure, host-tested by common/tests/test_home_layout.c.

#include "home_layout.h"

void HomeLayout_captionBaselines(float sub_up, float title_up, float sub_px0, float sub_px, float* sub_out,
								 float* title_out) {
	float k = sub_px0 > 0 ? sub_px / sub_px0 : 1.0f;
	*sub_out = sub_up * k;
	*title_out = *sub_out + (title_up - sub_up) * k;
}
