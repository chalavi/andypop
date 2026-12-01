/*	lut.c
	Colour "looks": built-in generated 3D LUTs and .cube files (mtPaint fork)

	This file is part of mtPaint.
	mtPaint is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include <dirent.h>
#include "lut.h"

#define LUT_BUILTIN_N	17	/* grid of the generated looks */
#define LUT_MAX_N	65	/* largest .cube grid accepted */
#define LUT_MAX_FILES	200
#define LUT_MAX_NAMES	250	/* the option list holds 256 at most */

/* ---- The built-in looks: formulas on RGB in 0..1, all original ---- */

static double clamp01(double x) { return (x < 0.0 ? 0.0 : x > 1.0 ? 1.0 : x); }
static double luma(double r, double g, double b) { return (0.2126 * r + 0.7152 * g + 0.0722 * b); }

/* S curve: a = 0 nothing, 1 = full smoothstep */
static double scurve(double x, double a)
{
	x = clamp01(x);
	return (x + a * (x * x * (3.0 - 2.0 * x) - x));
}

static void saturate(double *c, double k)
{
	double l = luma(c[0], c[1], c[2]);
	int i;

	for (i = 0; i < 3; i++) c[i] = l + (c[i] - l) * k;
}

static void look_sepia(double *c)
{
	static const double sh[3] = { 0.09, 0.05, 0.02 }, hi[3] = { 1.0, 0.91, 0.72 };
	double l = scurve(luma(c[0], c[1], c[2]), 0.3);
	int i;

	for (i = 0; i < 3; i++) c[i] = sh[i] + (hi[i] - sh[i]) * l;
}

static void look_warm(double *c)
{
	c[0] *= 1.12; c[1] *= 1.03; c[2] *= 0.82;
	saturate(c, 1.1);
}

static void look_cold(double *c)
{
	c[0] *= 0.86; c[1] *= 1.0; c[2] *= 1.14;
	saturate(c, 1.05);
}

static void look_tealorange(double *c)
{
	double l = clamp01(luma(c[0], c[1], c[2])), s = 1.0 - l;
	int i;

	for (i = 0; i < 3; i++) c[i] = scurve(c[i], 0.35);
	c[0] += -0.10 * s + 0.13 * l;
	c[1] += 0.03 * s + 0.04 * l;
	c[2] += 0.10 * s - 0.13 * l;
	saturate(c, 1.15);
}

static void look_bw(double *c)
{
	double l = scurve(luma(c[0], c[1], c[2]), 0.8);

	c[0] = c[1] = c[2] = l;
}

static void look_faded(double *c)
{
	int i;

	saturate(c, 0.8);
	for (i = 0; i < 3; i++) c[i] = 0.08 + c[i] * 0.86;
}

static void look_oldfilm(double *c)
{
	double l = clamp01(luma(c[0], c[1], c[2])), s = 1.0 - l;
	int i;

	saturate(c, 0.85);
	for (i = 0; i < 3; i++) c[i] = scurve(c[i], 0.2) * 0.88 + 0.07;
	c[0] += -0.02 * s + 0.05 * l;
	c[1] += 0.04 * s + 0.03 * l;
	c[2] += 0.02 * s - 0.05 * l;
}

static void look_pop(double *c)
{
	int i;

	saturate(c, 1.6);
	for (i = 0; i < 3; i++) c[i] = scurve(c[i], 0.5);
}

static void look_golden(double *c)
{
	double l = clamp01(luma(c[0], c[1], c[2]));
	int i;

	for (i = 0; i < 3; i++) c[i] = scurve(c[i], 0.2);
	c[0] = c[0] * 1.10 + 0.04 * l;
	c[1] = c[1] * 1.00 + 0.015 * l;
	c[2] = c[2] * 0.78;
	saturate(c, 1.1);
}

static void look_night(double *c)
{
	double l = luma(c[0], c[1], c[2]);

	saturate(c, 0.55);
	c[0] = c[0] * 0.55 + 0.01;
	c[1] = c[1] * 0.68 + 0.03 * (1.0 - l);
	c[2] = c[2] * 0.95 + 0.06 * (1.0 - l);
}

static void look_cross(double *c)
{
	double r = c[0], g = c[1], b = c[2];

	/* Channels follow different curves: cyan shadows, yellow highlights */
	c[0] = scurve(r, 0.9) * 0.95 + 0.02;
	c[1] = scurve(g, 0.5) + 0.03 * (1.0 - g);
	c[2] = 0.15 + b * 0.55 - 0.1 * r;
	saturate(c, 1.2);
}

static void look_bleach(double *c)
{
	double l = luma(c[0], c[1], c[2]);
	int i;

	for (i = 0; i < 3; i++)
	{
		double x = c[i] * 0.45 + l * 0.55;	/* Half desaturated */

		c[i] = scurve(x, 0.9);
	}
}

static void look_cyano(double *c)
{
	static const double sh[3] = { 0.02, 0.07, 0.17 }, hi[3] = { 0.86, 0.96, 1.0 };
	double l = scurve(luma(c[0], c[1], c[2]), 0.25);
	int i;

	for (i = 0; i < 3; i++) c[i] = sh[i] + (hi[i] - sh[i]) * l;
}

static void look_softbw(double *c)
{
	double l = luma(c[0], c[1], c[2]);

	l = 0.06 + scurve(l, 0.25) * 0.88;
	c[0] = c[1] = c[2] = l;
}

/* Soft, pastel and warm: lifted shadows, gentle contrast, creamy skin tones */
static void look_portrait(double *c)
{
	int i;

	for (i = 0; i < 3; i++) c[i] = 0.045 + scurve(c[i], 0.12) * 0.93;
	c[0] = c[0] * 1.03 + 0.01;
	c[2] = c[2] * 0.95;
	saturate(c, 0.9);
}

/* Landscape: strong contrast and colour, greens and blues a little more */
static void look_vivid(double *c)
{
	int i;

	for (i = 0; i < 3; i++) c[i] = scurve(c[i], 0.35);
	saturate(c, 1.35);
	c[1] *= 1.04;
	c[2] *= 1.03;
}

/* Matte: blacks that never get black, highlights that never get white, pale colours */
static void look_matte(double *c)
{
	int i;

	for (i = 0; i < 3; i++) c[i] = 0.09 + scurve(c[i], 0.2) * 0.82;
	saturate(c, 0.85);
}

/* Cinema green: green-teal shadows, warm yellow highlights, muted colours */
static void look_forest(double *c)
{
	double l = clamp01(luma(c[0], c[1], c[2])), s = 1.0 - l;
	int i;

	for (i = 0; i < 3; i++) c[i] = scurve(c[i], 0.3);
	saturate(c, 0.88);
	c[0] += 0.09 * l - 0.07 * s;
	c[1] += 0.04 * l + 0.08 * s;
	c[2] += 0.07 * s - 0.09 * l;
}

/* Photographs of the seventies: faded cream highlights, brown-magenta shadows */
static void look_seventies(double *c)
{
	double l = clamp01(luma(c[0], c[1], c[2])), s = 1.0 - l;
	int i;

	for (i = 0; i < 3; i++) c[i] = 0.05 + c[i] * 0.87;
	saturate(c, 0.9);
	c[0] = c[0] * 1.05 + 0.04 * s;
	c[1] += 0.015 * l + 0.01 * s;
	c[2] = c[2] * (1.0 - 0.14 * l) + 0.04 * s;
}

/* High key: bright and airy, soft contrast, pale colours */
static void look_highkey(double *c)
{
	int i;

	for (i = 0; i < 3; i++)
	{
		double x = 1.0 - pow(1.0 - clamp01(c[i]), 1.6);	/* Lighter */

		c[i] = 0.5 + (x - 0.5) * 0.9;
	}
	saturate(c, 0.85);
}

typedef struct {
	const char *name;
	void (*fn)(double *);
} builtin_look;

/* The names are translatable: gettext() is applied by the option list */
static const builtin_look builtin[] = {
	{ "Sepia", look_sepia },
	{ "Warm", look_warm },
	{ "Cold", look_cold },
	{ "Teal and orange", look_tealorange },
	{ "Black and white (contrast)", look_bw },
	{ "Faded", look_faded },
	{ "Old film", look_oldfilm },
	{ "Pop colours", look_pop },
	{ "Golden hour", look_golden },
	{ "Day for night", look_night },
	{ "Cross process", look_cross },
	{ "Bleach bypass", look_bleach },
	{ "Cyanotype", look_cyano },
	{ "Soft black and white", look_softbw },
	{ "Soft portrait", look_portrait },
	{ "Vivid landscape", look_vivid },
	{ "Matte", look_matte },
	{ "Forest", look_forest },
	{ "Seventies", look_seventies },
	{ "High key", look_highkey },
};
#define NBUILTIN ((int)(sizeof(builtin) / sizeof(builtin[0])))

/* ---- The list ---- */

typedef struct {
	char *name;		/* shown */
	char *path;		/* .cube file, NULL for a built-in look */
	int n;			/* grid size once loaded */
	unsigned char *t;	/* table once loaded */
	int tried;
} lut_item;

static lut_item items[1 + NBUILTIN + LUT_MAX_FILES];
static int nitems;
static char *names[LUT_MAX_NAMES + 2];

static void free_items(void)
{
	int i;

	for (i = 1 + NBUILTIN; i < nitems; i++)
	{
		free(items[i].name);
		free(items[i].path);
		free(items[i].t);
	}
	nitems = 1 + NBUILTIN;
}

static void init_builtin(void)
{
	int i;

	if (nitems) return;
	items[0].name = "None";
	for (i = 0; i < NBUILTIN; i++) items[1 + i].name = (char *)builtin[i].name;
	nitems = 1 + NBUILTIN;
}

static int cmp_items(const void *a, const void *b)
{
	return (strcasecmp(((const lut_item *)a)->name, ((const lut_item *)b)->name));
}

/* Quick check that a file looks like a 3D .cube LUT, without reading it all */
static int cube_ok(const char *path)
{
	FILE *f = fopen(path, "r");
	char line[256];
	int ok = 0, i;

	if (!f) return (0);
	for (i = 0; (i < 40) && fgets(line, sizeof(line), f); i++)
	{
		if (!strncmp(line, "LUT_3D_SIZE", 11))
		{
			int n = atoi(line + 11);

			ok = (n >= 2) && (n <= LUT_MAX_N);
			break;
		}
		if (!strncmp(line, "LUT_1D_SIZE", 11)) break; /* not supported */
	}
	fclose(f);
	return (ok);
}

void lut_scan(const char *dir)
{
	DIR *d;
	struct dirent *e;
	int first;

	init_builtin();
	free_items();
	first = nitems;
	if (dir && dir[0] && (d = opendir(dir)))
	{
		while ((e = readdir(d)) && (nitems - 1 - NBUILTIN < LUT_MAX_FILES) &&
			(nitems < LUT_MAX_NAMES))
		{
			size_t l = strlen(e->d_name);
			char *p;

			if ((l < 6) || strcasecmp(e->d_name + l - 5, ".cube")) continue;
			p = malloc(strlen(dir) + l + 2);
			if (!p) continue;
			sprintf(p, "%s/%s", dir, e->d_name);
			if (!cube_ok(p)) { free(p); continue; }
			items[nitems].path = p;
			items[nitems].name = malloc(l - 4);
			if (!items[nitems].name) { free(p); continue; }
			memcpy(items[nitems].name, e->d_name, l - 5);
			items[nitems].name[l - 5] = 0;
			items[nitems].n = 0;
			items[nitems].t = NULL;
			items[nitems].tried = 0;
			nitems++;
		}
		closedir(d);
		qsort(items + first, nitems - first, sizeof(lut_item), cmp_items);
	}
}

char **lut_names(void)
{
	int i;

	init_builtin();
	for (i = 0; i < nitems; i++) names[i] = items[i].name;
	names[nitems] = NULL;
	return (names);
}

/* ---- Tables ---- */

static unsigned char to8(double x)
{
	return ((unsigned char)(clamp01(x) * 255.0 + 0.5));
}

static unsigned char *make_builtin(int k)
{
	int n = LUT_BUILTIN_N, r, g, b;
	unsigned char *t = malloc((size_t)n * n * n * 3), *p;

	if (!t) return (NULL);
	for (p = t, b = 0; b < n; b++)
	for (g = 0; g < n; g++)
	for (r = 0; r < n; r++)
	{
		double c[3] = { (double)r / (n - 1), (double)g / (n - 1), (double)b / (n - 1) };

		builtin[k].fn(c);
		*p++ = to8(c[0]); *p++ = to8(c[1]); *p++ = to8(c[2]);
	}
	return (t);
}

/* Reads a number written with a point, whatever the locale: sscanf("%lf")
 * and strtod() expect a decimal comma in a French (and other) locale, and
 * would read "0.25" as "0". Returns the end of the number, NULL if none */
static const char *scan_num(const char *s, double *v)
{
	double r = 0, sc = 1;
	int neg = 0, dig = 0, e = 0;

	while (isspace((unsigned char)*s)) s++;
	if (*s == '-') neg = 1 , s++;
	else if (*s == '+') s++;
	while (isdigit((unsigned char)*s)) r = r * 10 + (*s++ - '0') , dig = 1;
	if (*s == '.')
	{
		s++;
		while (isdigit((unsigned char)*s))
		{
			r = r * 10 + (*s++ - '0');
			sc *= 10;
			dig = 1;
		}
	}
	if (!dig) return (NULL);
	if ((*s == 'e') || (*s == 'E'))
	{
		const char *q = s + 1;
		int es = 1, ev = 0;

		if (*q == '-') es = -1 , q++;
		else if (*q == '+') q++;
		if (isdigit((unsigned char)*q))
		{
			while (isdigit((unsigned char)*q))
				if (ev < 400) ev = ev * 10 + (*q++ - '0');
				else q++;
			s = q;
			e = es * ev;
		}
	}
	r /= sc;
	for (; e > 0; e--) r *= 10;
	for (; e < 0; e++) r /= 10;
	*v = neg ? -r : r;
	return (s);
}

/* Three numbers in a row */
static int scan_3(const char *s, double *v)
{
	int i;

	for (i = 0; i < 3; i++)
		if (!(s = scan_num(s, v + i))) return (0);
	return (1);
}

/* Reads a 3D .cube file; the result has red running fastest */
static unsigned char *load_cube(const char *path, int *nn)
{
	FILE *f = fopen(path, "r");
	char line[512];
	double dmin[3] = { 0, 0, 0 }, dmax[3] = { 1, 1, 1 };
	unsigned char *t = NULL;
	int n = 0, cnt = 0, total = 0;

	if (!f) return (NULL);
	while (fgets(line, sizeof(line), f))
	{
		char *s = line;
		double v[3];

		while (isspace((unsigned char)*s)) s++;
		if (!*s || (*s == '#')) continue;
		if (!strncmp(s, "LUT_3D_SIZE", 11))
		{
			n = atoi(s + 11);
			if ((n < 2) || (n > LUT_MAX_N)) break;
			total = n * n * n;
			t = malloc((size_t)total * 3);
			if (!t) break;
		}
		else if (!strncmp(s, "LUT_1D_SIZE", 11)) break;
		else if (!strncmp(s, "DOMAIN_MIN", 10))
			scan_3(s + 10, dmin);
		else if (!strncmp(s, "DOMAIN_MAX", 10))
			scan_3(s + 10, dmax);
		else if (isdigit((unsigned char)*s) || (*s == '-') || (*s == '.') || (*s == '+'))
		{
			if (!t || (cnt >= total)) continue;
			if (!scan_3(s, v)) continue;
			/* Values are in the domain of the file: bring them to 0..1 */
			t[cnt * 3] = to8((v[0] - dmin[0]) / (dmax[0] - dmin[0]));
			t[cnt * 3 + 1] = to8((v[1] - dmin[1]) / (dmax[1] - dmin[1]));
			t[cnt * 3 + 2] = to8((v[2] - dmin[2]) / (dmax[2] - dmin[2]));
			cnt++;
		}
		/* TITLE and the rest: ignored */
	}
	fclose(f);
	if (!t || (cnt != total)) { free(t); return (NULL); }
	*nn = n;
	return (t);
}

const unsigned char *lut_table(int idx, int *n)
{
	lut_item *it;

	init_builtin();
	if ((idx <= 0) || (idx >= nitems)) return (NULL);
	it = items + idx;
	if (!it->t && !it->tried)
	{
		it->tried = 1;
		if (!it->path)
		{
			it->t = make_builtin(idx - 1);
			it->n = LUT_BUILTIN_N;
		}
		else it->t = load_cube(it->path, &it->n);
	}
	if (!it->t) return (NULL);
	*n = it->n;
	return (it->t);
}

/* ---- Application: trilinear interpolation, fixed point ---- */

void lut_pixel(const unsigned char *t, int n, int *r, int *g, int *b, int k)
{
	int in[3] = { *r, *g, *b }, i0[3], f[3], out[3], c, m = n - 1;
	int s1 = n * 3, s2 = n * n * 3;

	for (c = 0; c < 3; c++)
	{
		int p = (in[c] * m * 256) / 255;

		i0[c] = p >> 8;
		f[c] = p & 255;
		if (i0[c] >= m) { i0[c] = m - 1; f[c] = 256; }
	}
	{
		const unsigned char *q = t + i0[2] * s2 + i0[1] * s1 + i0[0] * 3;

		for (c = 0; c < 3; c++)
		{
			int c00 = (q[c] * (256 - f[0]) + q[3 + c] * f[0] + 128) >> 8;
			int c10 = (q[s1 + c] * (256 - f[0]) + q[s1 + 3 + c] * f[0] + 128) >> 8;
			int c01 = (q[s2 + c] * (256 - f[0]) + q[s2 + 3 + c] * f[0] + 128) >> 8;
			int c11 = (q[s2 + s1 + c] * (256 - f[0]) + q[s2 + s1 + 3 + c] * f[0] + 128) >> 8;
			int c0 = (c00 * (256 - f[1]) + c10 * f[1] + 128) >> 8;
			int c1 = (c01 * (256 - f[1]) + c11 * f[1] + 128) >> 8;

			out[c] = (c0 * (256 - f[2]) + c1 * f[2] + 128) >> 8;
		}
	}
	if (k < 100) /* Strength: mix with the original */
		for (c = 0; c < 3; c++)
			out[c] = in[c] + ((out[c] - in[c]) * k + (out[c] >= in[c] ? 50 : -50)) / 100;
	*r = out[0]; *g = out[1]; *b = out[2];
}
