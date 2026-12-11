/*
 * Region and clipping regression test.
 *
 * Exercises engine/devrgn.c (union, intersect, subtract, xor, offset,
 * copy, point/rect-in-region, bitmap regions) and engine/devclip2.c
 * (GdClipPoint/GdClipArea and their clip cache) against a brute-force
 * per-pixel reference on a small grid, using randomly generated regions.
 *
 * Usage: region-test [seed [iterations]]
 * A failure prints the seed and iteration so it can be reproduced.
 */
#include "../engine/devrgn.c"
#include "../engine/devclip2.c"
#include <stdarg.h>
#include <stdio.h>
#undef NDEBUG
#include <assert.h>

/* stubs for symbols the engine files reference but we don't link */
void GdCheckCursor(PSD psd, MWCOORD x1, MWCOORD y1, MWCOORD x2, MWCOORD y2)
{
	(void)psd; (void)x1; (void)y1; (void)x2; (void)y2;
}
int GdError(const char *fmt, ...) { (void)fmt; return 0; }

/* Reference raster: covers [LO, HI) on both axes. Random rectangles are
 * generated inside [0, SPAN) so offsets of up to +/-OFF stay in range. */
#define SPAN	32
#define OFF	12
#define LO	(-OFF - 4)
#define HI	(SPAN + OFF + 4)
#define N	(HI - LO)
typedef unsigned char raster[N][N];

static unsigned long seed, iter;
static int failures;

#define CHECK(cond, ...) do { if (!(cond)) fail(__LINE__, #cond, __VA_ARGS__); } while (0)

static void fail(int line, const char *cond, const char *fmt, ...)
{
	va_list ap;
	fprintf(stderr, "FAIL line %d (seed %lu iter %lu): %s: ", line, seed, iter, cond);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	if (++failures >= 20) {
		fprintf(stderr, "too many failures\n");
		exit(1);
	}
}

/* xorshift64*, so runs are reproducible across platforms */
static unsigned long long rng_state;
static unsigned rnd(unsigned n)
{
	rng_state ^= rng_state >> 12;
	rng_state ^= rng_state << 25;
	rng_state ^= rng_state >> 27;
	return (unsigned)((rng_state * 2685821657736338717ULL) >> 33) % n;
}

static MWRECT random_rect(void)
{
	MWRECT r;
	r.left = rnd(SPAN);
	r.top = rnd(SPAN);
	r.right = r.left + 1 + rnd(SPAN - r.left);
	r.bottom = r.top + 1 + rnd(SPAN - r.top);
	return r;
}

static void paint(raster g, const MWRECT *r, int v)
{
	int x, y;
	for (y = r->top; y < r->bottom; y++)
		for (x = r->left; x < r->right; x++)
			g[y - LO][x - LO] = v;
}

/* Rasterize a region from its rectangle list and check that the list is
 * well formed: y-x banded, sorted, non-overlapping, maximally coalesced,
 * with correct extents and type. */
static void rasterize(MWCLIPREGION *rgn, raster g, const char *what)
{
	int i, x, y;
	MWRECT bbox = { 0, 0, 0, 0 };

	memset(g, 0, sizeof(raster));
	CHECK(rgn->numRects >= 0 && rgn->numRects <= rgn->size, "%s: numRects %d size %d",
		what, rgn->numRects, rgn->size);
	CHECK((rgn->numRects == 0) == (rgn->type == MWREGION_NULL), "%s: numRects %d type %d",
		what, rgn->numRects, rgn->type);

	for (i = 0; i < rgn->numRects; i++) {
		MWRECT *r = &rgn->rects[i];
		CHECK(r->left < r->right && r->top < r->bottom, "%s: degenerate rect %d (%d,%d,%d,%d)",
			what, i, r->left, r->top, r->right, r->bottom);
		CHECK(r->left >= LO && r->right <= HI && r->top >= LO && r->bottom <= HI,
			"%s: rect %d out of test range", what, i);
		if (r->left < LO || r->right > HI || r->top < LO || r->bottom > HI)
			continue;
		if (i > 0) {
			MWRECT *p = r - 1;
			if (r->top == p->top) {
				CHECK(r->bottom == p->bottom, "%s: rect %d breaks band", what, i);
				CHECK(r->left > p->right, "%s: rect %d touches/overlaps previous in band", what, i);
			} else
				CHECK(r->top >= p->bottom, "%s: rect %d overlaps previous band", what, i);
		}
		for (y = r->top; y < r->bottom; y++)
			for (x = r->left; x < r->right; x++) {
				CHECK(!g[y - LO][x - LO], "%s: rects overlap at %d,%d", what, x, y);
				g[y - LO][x - LO] = 1;
			}
		if (i == 0)
			bbox = *r;
		else {
			bbox.left = MWMIN(bbox.left, r->left);
			bbox.top = MWMIN(bbox.top, r->top);
			bbox.right = MWMAX(bbox.right, r->right);
			bbox.bottom = MWMAX(bbox.bottom, r->bottom);
		}
	}
	if (rgn->numRects)
		CHECK(EQUALRECT(&bbox, &rgn->extents), "%s: extents (%d,%d,%d,%d) != bbox (%d,%d,%d,%d)",
			what, rgn->extents.left, rgn->extents.top, rgn->extents.right, rgn->extents.bottom,
			bbox.left, bbox.top, bbox.right, bbox.bottom);

	/* coalescing: adjacent touching bands must not have identical x spans */
	for (i = 0; i < rgn->numRects; ) {
		int j = i, k, n1, n2;
		while (j < rgn->numRects && rgn->rects[j].top == rgn->rects[i].top)
			j++;
		k = j;
		while (k < rgn->numRects && rgn->rects[k].top == rgn->rects[j].top)
			k++;
		n1 = j - i;
		n2 = k - j;
		if (j < rgn->numRects && rgn->rects[j].top == rgn->rects[i].bottom && n1 == n2) {
			int m, same = 1;
			for (m = 0; m < n1; m++)
				if (rgn->rects[i + m].left != rgn->rects[j + m].left ||
				    rgn->rects[i + m].right != rgn->rects[j + m].right)
					same = 0;
			CHECK(!same, "%s: bands at y=%d and y=%d not coalesced", what,
				rgn->rects[i].top, rgn->rects[j].top);
		}
		i = j;
	}
}

static void expect_raster(MWCLIPREGION *rgn, raster want, const char *what)
{
	static raster got;
	int x, y, bad = 0;

	rasterize(rgn, got, what);
	for (y = 0; y < N && !bad; y++)
		for (x = 0; x < N; x++)
			if (got[y][x] != want[y][x]) {
				CHECK(0, "%s: pixel %d,%d is %d, want %d", what, x + LO, y + LO,
					got[y][x], want[y][x]);
				bad = 1;
				break;
			}
}

/* Build a random region from unions and subtractions of rectangles,
 * tracking the expected raster alongside. */
static MWCLIPREGION *random_region(raster g)
{
	MWCLIPREGION *rgn = GdAllocRegion();
	int i, n = rnd(7);

	memset(g, 0, sizeof(raster));
	for (i = 0; i < n; i++) {
		MWRECT r = random_rect();
		if (i > 0 && rnd(3) == 0) {
			GdSubtractRectFromRegion(&r, rgn);
			paint(g, &r, 0);
		} else {
			GdUnionRectWithRegion(&r, rgn);
			paint(g, &r, 1);
		}
	}
	expect_raster(rgn, g, "random_region");
	return rgn;
}

enum { OP_UNION, OP_INTERSECT, OP_SUBTRACT, OP_XOR, NOPS };
static const char *opname[] = { "union", "intersect", "subtract", "xor" };

static void apply(int op, MWCLIPREGION *d, MWCLIPREGION *a, MWCLIPREGION *b)
{
	switch (op) {
	case OP_UNION:		GdUnionRegion(d, a, b); break;
	case OP_INTERSECT:	GdIntersectRegion(d, a, b); break;
	case OP_SUBTRACT:	GdSubtractRegion(d, a, b); break;
	case OP_XOR:		GdXorRegion(d, a, b); break;
	}
}

static int combine(int op, int a, int b)
{
	switch (op) {
	case OP_UNION:		return a | b;
	case OP_INTERSECT:	return a & b;
	case OP_SUBTRACT:	return a & !b;
	default:		return a ^ b;
	}
}

static MWCLIPREGION *dup_region(MWCLIPREGION *src)
{
	MWCLIPREGION *r = GdAllocRegion();
	GdCopyRegion(r, src);
	return r;
}

static void test_ops(void)
{
	static raster ga, gb, want;
	MWCLIPREGION *a = random_region(ga);
	MWCLIPREGION *b;
	int op, alias, x, y;
	char what[64];

	if (rnd(8))
		b = random_region(gb);
	else {	/* identical but distinct regions */
		b = dup_region(a);
		memcpy(gb, ga, sizeof(raster));
	}

	for (op = 0; op < NOPS; op++) {
		for (y = 0; y < N; y++)
			for (x = 0; x < N; x++)
				want[y][x] = combine(op, ga[y][x], gb[y][x]);
		/* alias 0: fresh output, 1: output is a, 2: output is b, 3: a op a */
		for (alias = 0; alias < 4; alias++) {
			MWCLIPREGION *ca = dup_region(a), *cb = dup_region(b), *d;
			snprintf(what, sizeof(what), "%s alias %d", opname[op], alias);
			if (alias == 3) {
				static raster self;
				for (y = 0; y < N; y++)
					for (x = 0; x < N; x++)
						self[y][x] = combine(op, ga[y][x], ga[y][x]);
				apply(op, ca, ca, ca);
				expect_raster(ca, self, what);
			} else {
				d = alias == 0 ? GdAllocRegion() : alias == 1 ? ca : cb;
				apply(op, d, ca, cb);
				expect_raster(d, want, what);
				/* the non-output source must be untouched */
				if (alias != 1)
					expect_raster(ca, ga, "source a after op");
				if (alias != 2)
					expect_raster(cb, gb, "source b after op");
				if (alias == 0)
					GdDestroyRegion(d);
			}
			GdDestroyRegion(ca);
			GdDestroyRegion(cb);
		}
	}

	/* Regions with the same pixels must compare equal (canonical form). */
	{
		MWCLIPREGION *u1 = GdAllocRegion(), *u2 = GdAllocRegion();
		GdUnionRegion(u1, a, b);
		GdUnionRegion(u2, b, a);
		CHECK(GdEqualRegion(u1, u2), "union not commutative under GdEqualRegion");
		GdXorRegion(u2, a, b);
		GdUnionRegion(u2, u2, a);	/* (a^b)|a == a|b */
		CHECK(GdEqualRegion(u1, u2), "(a^b)|a != a|b under GdEqualRegion");
		GdDestroyRegion(u1);
		GdDestroyRegion(u2);
	}

	GdDestroyRegion(a);
	GdDestroyRegion(b);
}

static void test_queries(void)
{
	static raster g, shifted;
	MWCLIPREGION *rgn = random_region(g);
	MWCLIPREGION *copy;
	int i, x, y;

	for (y = LO; y < HI; y++)
		for (x = LO; x < HI; x++)
			CHECK(GdPtInRegion(rgn, x, y) == g[y - LO][x - LO], "GdPtInRegion(%d,%d)", x, y);

	for (i = 0; i < 20; i++) {
		MWRECT r = random_rect();
		int in = 0, out = 0, want, got;
		r.left -= rnd(4); r.top -= rnd(4);
		r.right += rnd(4); r.bottom += rnd(4);
		for (y = r.top; y < r.bottom; y++)
			for (x = r.left; x < r.right; x++) {
				if (g[y - LO][x - LO]) in++; else out++;
			}
		want = !in ? MWRECT_OUT : out ? MWRECT_PARTIN : MWRECT_ALLIN;
		got = GdRectInRegion(rgn, &r);
		CHECK(got == want, "GdRectInRegion(%d,%d,%d,%d) = %d, want %d",
			r.left, r.top, r.right, r.bottom, got, want);
	}

	/* copy into a region whose rect array is too small */
	copy = GdAllocRegion();
	GdCopyRegion(copy, rgn);
	expect_raster(copy, g, "GdCopyRegion");
	CHECK(GdEqualRegion(copy, rgn), "copy not equal to original");

	{
		int dx = (int)rnd(2 * OFF + 1) - OFF, dy = (int)rnd(2 * OFF + 1) - OFF;
		memset(shifted, 0, sizeof(raster));
		for (y = 0; y < SPAN; y++)
			for (x = 0; x < SPAN; x++)
				shifted[y - LO + dy][x - LO + dx] = g[y - LO][x - LO];
		GdOffsetRegion(copy, dx, dy);
		expect_raster(copy, shifted, "GdOffsetRegion");
	}

	GdDestroyRegion(copy);
	GdDestroyRegion(rgn);
}

static void test_bitmap_region(void)
{
	static raster want;
	MWIMAGEBITS bits[SPAN * ((SPAN + 15) / 16)];
	int w = 1 + rnd(SPAN), h = 1 + rnd(SPAN), words = (w + 15) / 16;
	int x, y, density = rnd(4);
	MWCLIPREGION *rgn;

	memset(want, 0, sizeof(raster));
	memset(bits, 0, sizeof(bits));
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			if (rnd(4) <= (unsigned)density) {
				bits[y * words + x / 16] |= 0x8000 >> (x % 16);
				want[y - LO][x - LO] = 1;
			}
	rgn = GdAllocBitmapRegion(bits, w, h);
	expect_raster(rgn, want, "GdAllocBitmapRegion");
	GdDestroyRegion(rgn);

	/* documented to return an empty region for a NULL/empty bitmap */
	rgn = GdAllocBitmapRegion(NULL, w, h);
	CHECK(rgn && GdEmptyRegion(rgn), "GdAllocBitmapRegion(NULL) not empty");
	GdDestroyRegion(rgn);
}

/* Clip cache: after GdClipPoint, the cache rectangle must contain the point
 * and every point in it must have the same visibility. GdClipArea must only
 * claim VISIBLE/INVISIBLE when the whole area really is. */
#define SCRW	(SPAN - 5)
#define SCRH	(SPAN - 9)

static int visible(raster g, int x, int y)
{
	return x >= 0 && y >= 0 && x < SCRW && y < SCRH && g[y - LO][x - LO];
}

static void test_clip(void)
{
	static raster g;
	static SCREENDEVICE scr;
	MWCLIPREGION *rgn;
	int i, x, y;

	scr.xvirtres = SCRW;
	scr.yvirtres = SCRH;
	rgn = random_region(g);
	GdSetClipRegion(&scr, rgn);	/* takes ownership */

	for (i = 0; i < 200; i++) {
		int px = LO + rnd(N), py = LO + rnd(N);
		int res = GdClipPoint(&scr, px, py);
		CHECK(res == visible(g, px, py), "GdClipPoint(%d,%d) = %d", px, py, res);
		CHECK(px >= clipminx && px <= clipmaxx && py >= clipminy && py <= clipmaxy,
			"cache (%d,%d)-(%d,%d) excludes %d,%d", clipminx, clipminy, clipmaxx, clipmaxy, px, py);
		for (y = MWMAX(clipminy, LO); y <= MWMIN(clipmaxy, HI - 1); y++)
			for (x = MWMAX(clipminx, LO); x <= MWMIN(clipmaxx, HI - 1); x++)
				if (visible(g, x, y) != res) {
					CHECK(0, "cache (%d,%d)-(%d,%d) result %d wrong at %d,%d",
						clipminx, clipminy, clipmaxx, clipmaxy, res, x, y);
					y = HI; break;
				}
	}

	for (i = 0; i < 200; i++) {
		int x1 = LO + rnd(N), y1 = LO + rnd(N);
		int x2 = x1 + rnd(HI - x1), y2 = y1 + rnd(HI - y1);
		int vis = 0, invis = 0, res = GdClipArea(&scr, x1, y1, x2, y2);
		for (y = y1; y <= y2; y++)
			for (x = x1; x <= x2; x++) {
				if (visible(g, x, y)) vis++; else invis++;
			}
		if (res == CLIP_VISIBLE)
			CHECK(!invis, "GdClipArea(%d,%d,%d,%d) VISIBLE but %d hidden", x1, y1, x2, y2, invis);
		else if (res == CLIP_INVISIBLE)
			CHECK(!vis, "GdClipArea(%d,%d,%d,%d) INVISIBLE but %d visible", x1, y1, x2, y2, vis);
		else
			CHECK(res == CLIP_PARTIAL, "GdClipArea returned %d", res);
	}

	/* a NULL clip region means nothing is drawable */
	GdSetClipRegion(&scr, NULL);
	CHECK(!GdClipPoint(&scr, 1, 1), "point visible with empty clip region");
	CHECK(GdClipArea(&scr, 0, 0, SCRW - 1, SCRH - 1) == CLIP_INVISIBLE,
		"area not invisible with empty clip region");
}

int main(int argc, char **argv)
{
	unsigned long iters = argc > 2 ? strtoul(argv[2], NULL, 0) : 2000;

	seed = argc > 1 ? strtoul(argv[1], NULL, 0) : 1;
	for (iter = 0; iter < iters; iter++) {
		rng_state = (seed * 0x9E3779B97F4A7C15ULL) ^ (iter + 1) * 0xD1B54A32D192ED03ULL;
		test_ops();
		test_queries();
		test_bitmap_region();
		test_clip();
	}
	if (failures) {
		printf("region-test: %d failure(s)\n", failures);
		return 1;
	}
	printf("Regions and clipping: %lu random cases (seed %lu) passed\n", iters, seed);
	return 0;
}
