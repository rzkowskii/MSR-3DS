/* menus_credits.c: see menus_credits.h. */
#include "menus_credits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t crc32Bytes(const uint8_t *d, size_t n)
{
	uint32_t c = 0xffffffffu;
	for (size_t i = 0; i < n; i++) {
		c ^= d[i];
		for (int b = 0; b < 8; b++) c = (c & 1u) ? (c >> 1) ^ 0xedb88320u : (c >> 1);
	}
	return ~c;
}

static const char *strAt(const char *pool, size_t poolSize, uint32_t off)
{
	if (off == 0xffffffffu) return NULL;
	if ((size_t)off >= poolSize) return NULL;
	return pool + off;
}

bool menusCreditsParse(MenusCreditsPack *out, const uint8_t *data, size_t size)
{
	memset(out, 0, sizeof *out);
	/* Header (24 bytes): "MSCR" u32 version(1), u32 cardCount, u32 scrollCount, u32 strBytes, u32 crc32(rest) */
	if (!data || size < 24 || memcmp(data, "MSCR", 4) != 0) return false;
	uint32_t ver = rd32(data + 4);
	uint32_t nc = rd32(data + 8);
	uint32_t ns = rd32(data + 12);
	uint32_t sb = rd32(data + 16);
	uint32_t wantCrc = rd32(data + 20);
	if (ver != 1 || nc > 256 || ns > 2048 || sb == 0 || sb > (256u << 10)) return false;
	size_t body = (size_t)nc * 12u + (size_t)ns * 8u + (size_t)sb;
	if (24u + body != size) return false;
	if (crc32Bytes(data + 24, body) != wantCrc) return false;
	/* Pool must end with a NUL byte so every in-bounds string pointer is NUL-terminated. */
	size_t poolOff = 24u + (size_t)nc * 12u + (size_t)ns * 8u;
	if (data[poolOff + sb - 1] != 0) return false;

	uint8_t *buf = malloc(sb);
	MenusCreditCard *cards = nc ? calloc(nc, sizeof *cards) : NULL;
	MenusCreditLine *lines = ns ? calloc(ns, sizeof *lines) : NULL;
	if (!buf || (nc && !cards) || (ns && !lines)) {
		free(buf); free(cards); free(lines);
		return false;
	}
	memcpy(buf, data + poolOff, sb);
	const char *pool = (const char *)buf;
	for (uint32_t i = 0; i < nc; i++) {
		const uint8_t *p = data + 24u + (size_t)i * 12u;
		uint32_t o0 = rd32(p), o1 = rd32(p + 4), o2 = rd32(p + 8);
		if ((o0 != 0xffffffffu && o0 >= sb) || (o1 != 0xffffffffu && o1 >= sb) ||
		    (o2 != 0xffffffffu && o2 >= sb)) {
			free(buf); free(cards); free(lines);
			return false;
		}
		cards[i].first = strAt(pool, sb, o0);
		cards[i].last = strAt(pool, sb, o1);
		cards[i].role = strAt(pool, sb, o2);
	}
	size_t scrollOff = 24u + (size_t)nc * 12u;
	for (uint32_t i = 0; i < ns; i++) {
		const uint8_t *p = data + scrollOff + (size_t)i * 8u;
		uint32_t o0 = rd32(p), o1 = rd32(p + 4);
		if ((o0 != 0xffffffffu && o0 >= sb) || (o1 != 0xffffffffu && o1 >= sb)) {
			free(buf); free(cards); free(lines);
			return false;
		}
		lines[i].left = strAt(pool, sb, o0);
		lines[i].right = strAt(pool, sb, o1);
	}
	out->buf = buf;
	out->cardCount = nc;
	out->scrollCount = ns;
	out->cards = cards;
	out->lines = lines;
	return true;
}

bool menusCreditsLoadFile(MenusCreditsPack *out, const char *path)
{
	memset(out, 0, sizeof *out);
	if (!path || !*path) return false;
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
	long n = ftell(f);
	if (n < 24 || n > (512 << 10) || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return false; }
	uint8_t *raw = malloc((size_t)n);
	if (!raw) { fclose(f); return false; }
	bool ok = fread(raw, 1, (size_t)n, f) == (size_t)n && menusCreditsParse(out, raw, (size_t)n);
	free(raw);
	fclose(f);
	return ok;
}

void menusCreditsFree(MenusCreditsPack *pack)
{
	if (!pack) return;
	free(pack->buf);
	free(pack->cards);
	free(pack->lines);
	memset(pack, 0, sizeof *pack);
}

void menusCreditsStart(MenusCreditsState *st, const MenusCreditsPack *pack)
{
	memset(st, 0, sizeof *st);
	st->pack = pack;
	st->scrollY = MENUS_CREDITS_SCROLL_Y0;
	if (!pack || (pack->cardCount == 0 && pack->scrollCount == 0)) {
		st->phase = MENUS_CREDITS_PHASE_DONE;
	} else if (pack->cardCount > 0) {
		st->phase = MENUS_CREDITS_PHASE_CARDS;
	} else {
		st->phase = MENUS_CREDITS_PHASE_SCROLL;
	}
}

/* Retail envelope tables: 0x8c119af4 (role), 0x8c119b08 (first), 0x8c119b1c (last).
 * Each has 5 frame durations: [delay, fadeIn, hold, fadeOut, tail]. */
float menusCreditsPartAlpha(int part, int age)
{
	static const int ENV[3][5] = {
		{10, 50, 90, 110, 10},   /* 0x8c119af4 */
		{70, 50, 30, 110, 10},   /* 0x8c119b08 */
		{100, 30, 30, 100, 10},  /* 0x8c119b1c */
	};
	if (part < 0 || part > 2 || age < 0) return 0.0f;
	const int d = ENV[part][0], fi = ENV[part][1], h = ENV[part][2], fo = ENV[part][3];
	if (age < d) return 0.0f;
	age -= d;
	if (age < fi) return (float)age / (float)fi;
	age -= fi;
	if (age < h) return 1.0f;
	age -= h;
	if (age < fo) return 1.0f - (float)age / (float)fo;
	return 0.0f;
}

int menusCreditsActiveCard(const MenusCreditsState *st, int *outAge)
{
	if (!st || !st->pack || st->phase != MENUS_CREDITS_PHASE_CARDS || st->pack->cardCount == 0)
		return -1;
	uint32_t latest = st->frame / MENUS_CREDITS_CARD_STEP;
	if (latest >= st->pack->cardCount) latest = st->pack->cardCount - 1;
	uint32_t spawn = latest * MENUS_CREDITS_CARD_STEP;
	if (st->frame < spawn || st->frame - spawn >= MENUS_CREDITS_CARD_LIFE) return -1;
	if (outAge) *outAge = (int)(st->frame - spawn);
	return (int)latest;
}

bool menusCreditsStep(MenusCreditsState *st)
{
	if (!st || st->phase == MENUS_CREDITS_PHASE_DONE) return true;
	st->frame++;
	st->totalFrames++;
	if (st->phase == MENUS_CREDITS_PHASE_CARDS) {
		uint32_t totalCardFrames = (st->pack->cardCount - 1u) * MENUS_CREDITS_CARD_STEP + MENUS_CREDITS_CARD_LIFE;
		if (st->frame >= totalCardFrames) {
			st->frame = 0;
			st->scrollY = MENUS_CREDITS_SCROLL_Y0;
			st->phase = st->pack->scrollCount > 0 ? MENUS_CREDITS_PHASE_SCROLL : MENUS_CREDITS_PHASE_DONE;
		}
	} else if (st->phase == MENUS_CREDITS_PHASE_SCROLL) {
		/* 0x8c0e1e68: decrement y by 1 px every 2 frames (0.5 px/f). */
		if ((st->frame & 1u) == 0u) st->scrollY -= 1.0f;
		float lastY = st->scrollY + (float)(st->pack->scrollCount - 1u) * MENUS_CREDITS_LINE_STEP;
		if (lastY < -MENUS_CREDITS_LINE_STEP) st->phase = MENUS_CREDITS_PHASE_DONE;
	}
	return st->phase == MENUS_CREDITS_PHASE_DONE;
}

int menusCreditsFormatView(const MenusCreditsState *st, char (*outLines)[65], int maxLines)
{
	if (!st || !outLines || maxLines <= 0) return 0;
	int n = 0;
	if (!st->pack) {
		snprintf(outLines[n++], 65, "Credits pack not installed (fe/credits.bin)");
		return n;
	}
	if (st->phase == MENUS_CREDITS_PHASE_CARDS) {
		int age = 0;
		int idx = menusCreditsActiveCard(st, &age);
		if (idx >= 0) {
			const MenusCreditCard *c = &st->pack->cards[idx];
			if (n < maxLines && c->role && *c->role) snprintf(outLines[n++], 65, "%s", c->role);
			if (n < maxLines && ((c->first && *c->first) || (c->last && *c->last)))
				snprintf(outLines[n++], 65, "%s%s%s", c->first ? c->first : "",
				         (c->first && *c->first && c->last && *c->last) ? " " : "",
				         c->last ? c->last : "");
		}
		return n;
	}
	if (st->phase == MENUS_CREDITS_PHASE_SCROLL) {
		for (uint32_t i = 0; i < st->pack->scrollCount && n < maxLines; i++) {
			float y = st->scrollY + (float)i * MENUS_CREDITS_LINE_STEP;
			if (y < 0.0f || y > 480.0f) continue;
			const MenusCreditLine *l = &st->pack->lines[i];
			if (l->left && l->right) snprintf(outLines[n++], 65, "%-24.24s %s", l->left, l->right);
			else if (l->right && *l->right) snprintf(outLines[n++], 65, "%s", l->right);
			else if (l->left && *l->left) snprintf(outLines[n++], 65, "%s", l->left);
		}
	}
	return n;
}
