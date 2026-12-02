/*	selpoly.c
	Convert a channel mask into a polygon outline (mtPaint fork)

	This file is part of mtPaint.
	mtPaint is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.
*/

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "selpoly.h"

/* Clockwise (y grows downwards): E, SE, S, SW, W, NW, N, NE */
static const int dxs[8] = { 1, 1, 0, -1, -1, -1, 0, 1 };
static const int dys[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };

static int dir_of(int dx, int dy)
{
	int d;

	for (d = 0; d < 8; d++) if ((dxs[d] == dx) && (dys[d] == dy)) return (d);
	return (-1);
}

/* Largest 8-connected component: fills comp[] with 1 for its pixels */
static int largest_area(const unsigned char *mask, int w, int h, int thr,
	unsigned char *comp, int *others)
{
	size_t sz = (size_t)w * h, i, best = 0, bestn = 0;
	int *stack, *lab, ncomp = 0;
	size_t n;

	lab = calloc(sz, sizeof(int));
	stack = malloc(sz * sizeof(int));
	if (!lab || !stack)
	{
		free(lab);
		free(stack);
		return (-1);
	}
	for (i = 0; i < sz; i++)
	{
		int sp = 0, k;

		if ((mask[i] < thr) || lab[i]) continue;
		ncomp++;
		n = 0;
		lab[i] = ncomp;
		stack[sp++] = i;
		while (sp)
		{
			int c = stack[--sp], cx = c % w, cy = c / w;

			n++;
			for (k = 0; k < 8; k++)
			{
				int nx = cx + dxs[k], ny = cy + dys[k], q;

				if ((nx < 0) || (ny < 0) || (nx >= w) || (ny >= h))
					continue;
				q = ny * w + nx;
				if ((mask[q] < thr) || lab[q]) continue;
				lab[q] = ncomp;
				stack[sp++] = q;
			}
		}
		if (n > bestn) bestn = n , best = ncomp;
	}
	if (!bestn)
	{
		free(lab);
		free(stack);
		*others = 0;
		return (0);
	}
	for (i = 0; i < sz; i++) comp[i] = lab[i] == (int)best;
	*others = ncomp - 1;
	free(lab);
	free(stack);
	return (1);
}

/* Moore-neighbour tracing of the outer boundary; returns number of points */
static int trace_outline(const unsigned char *comp, int w, int h,
	int **outx, int **outy)
{
	size_t sz = (size_t)w * h, i, cap = 1024, n = 0, steps = 0;
	int sx, sy, cx, cy, bk, fx = -1, fy = -1, first = 1, *px, *py;

	for (i = 0; i < sz; i++) if (comp[i]) break;
	sx = i % w; sy = i / w;

	px = malloc(cap * sizeof(int));
	py = malloc(cap * sizeof(int));
	if (!px || !py) goto fail;

	cx = sx; cy = sy;
	bk = 4; /* West of the first pixel is background */
	while (1)
	{
		int k, nx = 0, ny = 0, found = 0, bx = 0, by = 0;

		if (n >= cap)
		{
			int *t;

			cap *= 2;
			if (!(t = realloc(px, cap * sizeof(int)))) goto fail;
			px = t;
			if (!(t = realloc(py, cap * sizeof(int)))) goto fail;
			py = t;
		}
		px[n] = cx; py[n] = cy; n++;

		for (k = 1; k <= 8; k++)
		{
			int d = (bk + k) & 7;
			int x = cx + dxs[d], y = cy + dys[d];

			if ((x >= 0) && (y >= 0) && (x < w) && (y < h) &&
				comp[(size_t)y * w + x])
			{
				int pd = (bk + k - 1) & 7;

				nx = x; ny = y;
				bx = cx + dxs[pd]; by = cy + dys[pd];
				found = 1;
				break;
			}
		}
		if (!found) break; /* Isolated pixel */

		/* Stop on return to the start, about to repeat the first move */
		if (first) fx = nx , fy = ny , first = 0;
		else if ((cx == sx) && (cy == sy) && (nx == fx) && (ny == fy))
		{
			n--; /* Do not repeat the start point */
			break;
		}
		if (++steps > sz * 4 + 8) goto fail;

		bk = dir_of(bx - nx, by - ny);
		if (bk < 0) goto fail;
		cx = nx; cy = ny;
	}
	*outx = px; *outy = py;
	return ((int)n);
fail:
	free(px);
	free(py);
	return (-1);
}

/* Distance from point p to segment a-b */
static double seg_dist(double px, double py, double ax, double ay,
	double bx, double by)
{
	double dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy, t;

	if (l2 <= 0.0) return (hypot(px - ax, py - ay));
	t = ((px - ax) * dx + (py - ay) * dy) / l2;
	if (t < 0.0) t = 0.0;
	else if (t > 1.0) t = 1.0;
	return (hypot(px - (ax + t * dx), py - (ay + t * dy)));
}

/* Douglas-Peucker on the chain i0..i1 (indices modulo n); marks kept[] */
static int dp_chain(const int *x, const int *y, int n, int i0, int i1,
	double eps, unsigned char *kept, int *stack)
{
	int sp = 0;

	stack[sp++] = i0;
	stack[sp++] = i1;
	while (sp)
	{
		int b = stack[--sp], a = stack[--sp], k, bi = -1;
		double bd = eps;

		for (k = a + 1; k < b; k++)
		{
			int kk = k % n, aa = a % n, bb = b % n;
			double d = seg_dist(x[kk], y[kk], x[aa], y[aa], x[bb], y[bb]);

			if (d > bd) bd = d , bi = k;
		}
		if (bi >= 0)
		{
			kept[bi % n] = 1;
			stack[sp++] = a;
			stack[sp++] = bi;
			stack[sp++] = bi;
			stack[sp++] = b;
		}
	}
	return (0);
}

/* Simplifies the closed outline; returns the number of kept points */
static int simplify(const int *x, const int *y, int n, double eps,
	int (*pts)[2], int maxpts)
{
	unsigned char *kept;
	int *stack, i, far = 0, cnt = 0;
	double fd = -1.0;

	if (n <= 3)
	{
		for (i = 0; i < n; i++) pts[i][0] = x[i] , pts[i][1] = y[i];
		return (n);
	}
	kept = calloc(n, 1);
	stack = malloc((size_t)(4 * n + 8) * sizeof(int));
	if (!kept || !stack)
	{
		free(kept);
		free(stack);
		return (-1);
	}
	/* Split the loop in two chains at the point farthest from point 0 */
	for (i = 1; i < n; i++)
	{
		double d = hypot(x[i] - x[0], y[i] - y[0]);

		if (d > fd) fd = d , far = i;
	}
	kept[0] = kept[far] = 1;
	dp_chain(x, y, n, 0, far, eps, kept, stack);
	dp_chain(x, y, n, far, n, eps, kept, stack);
	for (i = 0; i < n; i++)
	{
		if (!kept[i]) continue;
		if (cnt >= maxpts) break; /* Caller retries with larger eps */
		pts[cnt][0] = x[i];
		pts[cnt][1] = y[i];
		cnt++;
	}
	if (i < n) cnt = maxpts + 1; /* Too many */
	free(kept);
	free(stack);
	return (cnt);
}

int selmask_to_polygon(const unsigned char *mask, int w, int h, int thr,
	int maxpts, int (*pts)[2], int *others)
{
	unsigned char *comp;
	int *ox = NULL, *oy = NULL, n, res, iter;
	double eps = 0.8;

	*others = 0;
	if ((w < 1) || (h < 1) || (maxpts < 3)) return (0);
	comp = calloc((size_t)w * h, 1);
	if (!comp) return (-1);
	res = largest_area(mask, w, h, thr, comp, others);
	if (res <= 0)
	{
		free(comp);
		return (res);
	}
	n = trace_outline(comp, w, h, &ox, &oy);
	free(comp);
	if (n < 0) return (-1);

	for (iter = 0; iter < 40; iter++, eps *= 1.4)
	{
		res = simplify(ox, oy, n, eps, pts, maxpts);
		if (res < 0) break;
		if (res <= maxpts) break;
	}
	free(ox);
	free(oy);
	if (res > maxpts) return (-1);
	return (res);
}
