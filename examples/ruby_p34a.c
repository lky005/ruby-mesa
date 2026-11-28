// P3.4a: paint a 1080x2400 BGRA SweetSurface and present it through AppleCLCD.
// No GPU / Mesa: this isolates the display path (colors, orientation, stride).
#include "sweetfb_bridge.h"

#define C_RED   0xFFFF0000u
#define C_GREEN 0xFF00FF00u
#define C_BLUE  0xFF0000FFu
#define C_WHITE 0xFFFFFFFFu
#define C_BLACK 0xFF000000u

struct pattern {
	const char *name;
	uint32_t tl, tr, bl, br;
	int hold_ms;
};

static const struct pattern patterns[] = {
	{ "red",       C_RED,   C_RED,   C_RED,   C_RED,   2000 },
	{ "green",     C_GREEN, C_GREEN, C_GREEN, C_GREEN, 2000 },
	{ "blue",      C_BLUE,  C_BLUE,  C_BLUE,  C_BLUE,  2000 },
	{ "white",     C_WHITE, C_WHITE, C_WHITE, C_WHITE, 2000 },
	{ "black",     C_BLACK, C_BLACK, C_BLACK, C_BLACK, 2000 },
	{ "quadrants", C_RED,   C_GREEN, C_BLUE,  C_WHITE, 5000 },
};

static void
fill_pattern(swfb_t *s, const struct pattern *p)
{
	uint32_t half = s->width / 2;
	uint32_t top = s->height / 2;

	for (uint32_t y = 0; y < s->height; y++) {
		uint32_t *row = (uint32_t *)(s->base + (size_t)y * s->bpr);
		uint32_t left = y < top ? p->tl : p->bl;
		uint32_t right = y < top ? p->tr : p->br;

		for (uint32_t x = 0; x < half; x++) {
			row[x] = left;
		}
		for (uint32_t x = half; x < s->width; x++) {
			row[x] = right;
		}
		if (s->bpr > (size_t)s->width * 4) {
			memset((uint8_t *)row + (size_t)s->width * 4, 0,
			    s->bpr - (size_t)s->width * 4);
		}
	}
}

static uint32_t
read_px(swfb_t *s, uint32_t x, uint32_t y)
{
	const uint32_t *row = (const uint32_t *)(s->base + (size_t)y * s->bpr);
	return row[x];
}

int
main(void)
{
	swfb_t fb;
	uint32_t swap_id = 0;

	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);
	printf("P34A begin: %ux%u stride=%u fmt=0x%x\n",
	    SWFB_W, SWFB_H, SWFB_STRIDE, SWFB_FMT);

	if (swfb_open(&fb, SWFB_W, SWFB_H, SWFB_STRIDE, SWFB_FMT,
	    SWFB_OFF_X, SWFB_OFF_Y) != 0) {
		fprintf(stderr, "FAIL p34a bridge open\n");
		return 2;
	}
	if (fb.bpr != SWFB_STRIDE) {
		fprintf(stderr, "WARN p34a bpr=%zu expected=%u\n", fb.bpr, SWFB_STRIDE);
	}
	if (fb.width != SWFB_W || fb.height != SWFB_H) {
		fprintf(stderr, "FAIL p34a geometry %ux%u\n", fb.width, fb.height);
		swfb_close(&fb);
		return 2;
	}

	for (unsigned int i = 0; i < sizeof(patterns) / sizeof(patterns[0]); i++) {
		const struct pattern *p = &patterns[i];

		fill_pattern(&fb, p);
		printf("PATTERN %-9s tl=0x%08x tr=0x%08x bl=0x%08x br=0x%08x "
		    "center=0x%08x\n", p->name, read_px(&fb, 0, 0),
		    read_px(&fb, fb.width - 1, 0), read_px(&fb, 0, fb.height - 1),
		    read_px(&fb, fb.width - 1, fb.height - 1),
		    read_px(&fb, fb.width / 2, fb.height / 2));
		if (swfb_present(&fb, &swap_id) != 0) {
			fprintf(stderr, "FAIL p34a present %s\n", p->name);
			swfb_close(&fb);
			return 3;
		}
		printf("PRESENT %-9s swap=%u\n", p->name, swap_id);
		usleep((useconds_t)p->hold_ms * 1000);
	}

	swfb_close(&fb);
	printf("PASS p34a: colors + quadrants presented\n");
	return 0;
}
