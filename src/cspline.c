#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "cspline.h"

/* ---- Span -------------------------------------------------------------- */

int cs_tension_pct = 25;

#define CS_EPS 1e-9

/* Knot spacing of the centripetal parametrisation: |P - Q|^0.5 */
static double knot(double dx, double dy)
{
	double d = sqrt(sqrt(dx * dx + dy * dy));

	return (d < CS_EPS ? CS_EPS : d);
}

/* The span from Q1 to Q2, with Q0 before it and Q3 after it */
static void span4(const double *qx, const double *qy, cs_bez *b)
{
	double d1 = knot(qx[1] - qx[0], qy[1] - qy[0]);
	double d2 = knot(qx[2] - qx[1], qy[2] - qy[1]);
	double d3 = knot(qx[3] - qx[2], qy[3] - qy[2]);
	double m1[2], m2[2];
	int k;

	if ((qx[1] == qx[2]) && (qy[1] == qy[2]))	/* The span is a point */
	{
		for (k = 0; k < 4; k++) b->x[k] = qx[1] , b->y[k] = qy[1];
		return;
	}
	/* Derivatives at Q1 and Q2 by the parameter (knots t0 = 0, t1 = d1,
	 * t2 = d1 + d2, t3 = d1 + d2 + d3) */
	for (k = 0; k < 2; k++)
	{
		const double *q = k ? qy : qx;

		m1[k] = (q[1] - q[0]) / d1 - (q[2] - q[0]) / (d1 + d2) + (q[2] - q[1]) / d2;
		m2[k] = (q[2] - q[1]) / d2 - (q[3] - q[1]) / (d2 + d3) + (q[3] - q[2]) / d3;
	}
	/* To a Bezier over [0, 1]: the derivatives are multiplied by the length of
	 * the parameter interval, d2, and divided by 3 */
	b->x[0] = qx[1];  b->y[0] = qy[1];
	{
		double k = d2 / 3.0 * cs_tension_pct / 100.0;

		b->x[1] = qx[1] + m1[0] * k;  b->y[1] = qy[1] + m1[1] * k;
		b->x[2] = qx[2] - m2[0] * k;  b->y[2] = qy[2] - m2[1] * k;
	}
	b->x[3] = qx[2];  b->y[3] = qy[2];
}

int cs_span(const double *px, const double *py, int n, int which, cs_bez *b)
{
	double qx[4], qy[4];
	int i0, i1;

	if (((n != 3) && (n != 4)) || (which < 0) || (which > n - 2)) return (0);
	i0 = which;
	i1 = which + 1;
	qx[1] = px[i0];  qy[1] = py[i0];
	qx[2] = px[i1];  qy[2] = py[i1];
	/* The neighbours: the missing one is the reflection of the other side */
	if (i0 > 0) qx[0] = px[i0 - 1] , qy[0] = py[i0 - 1];
	else qx[0] = 2 * qx[1] - qx[2] , qy[0] = 2 * qy[1] - qy[2];
	if (i1 < n - 1) qx[3] = px[i1 + 1] , qy[3] = py[i1 + 1];
	else qx[3] = 2 * qx[2] - qx[1] , qy[3] = 2 * qy[2] - qy[1];
	span4(qx, qy, b);
	return (1);
}

/* ---- Evaluation -------------------------------------------------------- */

void cs_eval(const cs_bez *b, double u, double *x, double *y)
{
	double v = 1 - u, a = v * v * v, c = 3 * v * v * u, d = 3 * v * u * u, e = u * u * u;

	*x = a * b->x[0] + c * b->x[1] + d * b->x[2] + e * b->x[3];
	*y = a * b->y[0] + c * b->y[1] + d * b->y[2] + e * b->y[3];
}

void cs_deriv(const cs_bez *b, double u, double *dx, double *dy)
{
	double v = 1 - u, a = 3 * v * v, c = 6 * v * u, d = 3 * u * u;

	*dx = a * (b->x[1] - b->x[0]) + c * (b->x[2] - b->x[1]) + d * (b->x[3] - b->x[2]);
	*dy = a * (b->y[1] - b->y[0]) + c * (b->y[2] - b->y[1]) + d * (b->y[3] - b->y[2]);
}

/* ---- Pieces ------------------------------------------------------------ */

/* Polynomials in u, as arrays of coefficients (index = power) */
static void poly_of(const double *p, double *cf)	/* Bezier coordinates -> cubic */
{
	cf[0] = p[0];
	cf[1] = 3 * (p[1] - p[0]);
	cf[2] = 3 * (p[0] - 2 * p[1] + p[2]);
	cf[3] = -p[0] + 3 * p[1] - 3 * p[2] + p[3];
}

/* Roots of A + B u + C u^2 in the open interval (0, 1), appended to R */
static int quad_roots(double a, double b, double c, double *r, int n)
{
	double s = fabs(a) + fabs(b) + fabs(c), t[2];
	int i, k = 0;

	if (s == 0) return (n);
	a /= s; b /= s; c /= s;
	if (fabs(c) < 1e-12)
	{
		if (fabs(b) < 1e-12) return (n);
		t[k++] = -a / b;
	}
	else
	{
		double D = b * b - 4 * c * a;

		if (D < 0) return (n);
		D = sqrt(D);
		/* The stable way: no cancellation */
		{
			double q = -0.5 * (b + (b < 0 ? -D : D));

			t[k++] = q / c;
			if (q != 0) t[k++] = a / q;
		}
	}
	for (i = 0; i < k; i++)
		if ((t[i] > 1e-9) && (t[i] < 1 - 1e-9) && (n < CS_MAXPIECES)) r[n++] = t[i];
	return (n);
}

int cs_pieces(const cs_bez *b, cs_piece *pc)
{
	double X[4], Y[4], dX[3], dY[3], ddX[2], ddY[2], r[CS_MAXPIECES + 2], tmp;
	double cr[3];
	int i, j, n = 0, np = 0;

	poly_of(b->x, X);
	poly_of(b->y, Y);
	for (i = 0; i < 3; i++) dX[i] = (i + 1) * X[i + 1] , dY[i] = (i + 1) * Y[i + 1];
	for (i = 0; i < 2; i++) ddX[i] = (i + 1) * dX[i + 1] , ddY[i] = (i + 1) * dY[i + 1];
	/* Where the speed is zero in x, in y, or the same in both (the longer axis
	 * changes) */
	n = quad_roots(dX[0], dX[1], dX[2], r, n);
	n = quad_roots(dY[0], dY[1], dY[2], r, n);
	n = quad_roots(dX[0] - dY[0], dX[1] - dY[1], dX[2] - dY[2], r, n);
	n = quad_roots(dX[0] + dY[0], dX[1] + dY[1], dX[2] + dY[2], r, n);
	/* Inflections: x'y'' - y'x'' = 0, which is of degree 2 */
	cr[0] = dX[0] * ddY[0] - dY[0] * ddX[0];
	cr[1] = dX[0] * ddY[1] - dY[0] * ddX[1] + dX[1] * ddY[0] - dY[1] * ddX[0];
	cr[2] = dX[1] * ddY[1] - dY[1] * ddX[1] + dX[2] * ddY[0] - dY[2] * ddX[0];
	/* (the u^3 term cancels) */
	n = quad_roots(cr[0], cr[1], cr[2], r, n);
	/* Sorted, without twins */
	for (i = 1; i < n; i++)
		for (j = i; (j > 0) && (r[j - 1] > r[j]); j--)
			tmp = r[j] , r[j] = r[j - 1] , r[j - 1] = tmp;
	{
		double prev = 0;

		for (i = 0; i <= n; i++)
		{
			double nx = i < n ? r[i] : 1.0, m, ddx, ddy;

			if (nx - prev < 1e-9) continue;
			m = 0.5 * (prev + nx);
			cs_deriv(b, m, &ddx, &ddy);
			pc[np].u0 = prev;
			pc[np].u1 = nx;
			pc[np].majx = fabs(ddx) >= fabs(ddy);
			np++;
			prev = nx;
		}
	}
	return (np);
}

/* ---- Thin curve -------------------------------------------------------- */

static int rnd(double v) { return ((int)floor(v + 0.5)); }

typedef struct { cs_put put; void *data; int lx, ly; long n; int any; } thin_st;

static void emit1(thin_st *s, int x, int y)
{
	s->any = 1;
	s->lx = x;
	s->ly = y;
	s->n++;
	s->put(x, y, s->data);
}

/* The next pixel of the path. Should it not touch the last one (the ends of
 * a piece are rounded on their own), the pixels between are added */
static void emit(thin_st *s, int x, int y)
{
	if (s->any)
	{
		int dx = x - s->lx, dy = y - s->ly, n = abs(dx) > abs(dy) ? abs(dx) : abs(dy), i;

		if (!n) return;
		int x0 = s->lx, y0 = s->ly;

		for (i = 1; i < n; i++)
		{
			double f = (double)i / n;

			emit1(s, x0 + (int)floor(dx * f + 0.5), y0 + (int)floor(dy * f + 0.5));
		}
	}
	emit1(s, x, y);
}

/* The parameter at which the main coordinate (x or y) of a piece, monotone
 * there, is M: bisection between UA and UB, which hold it between them */
static double solve_main(const cs_bez *b, int majx, double ua, double ub, double m)
{
	const double *p = majx ? b->x : b->y;
	double fa, x, y, lo = ua, hi = ub;
	int it;

	cs_eval(b, ua, &x, &y);
	fa = (majx ? x : y) - m;
	(void)p;
	if (fa == 0) return (ua);
	cs_eval(b, ub, &x, &y);
	if (((majx ? x : y) - m) == 0) return (ub);
	for (it = 0; it < 64; it++)
	{
		double mid = 0.5 * (lo + hi), f;

		cs_eval(b, mid, &x, &y);
		f = (majx ? x : y) - m;
		if ((f < 0) == (fa < 0)) lo = mid;
		else hi = mid;
	}
	return (0.5 * (lo + hi));
}

static void thin_piece(const cs_bez *b, const cs_piece *pc, thin_st *s, int first, int last)
{
	double xa, ya, xb, yb, ma, mb;
	int m, m0, m1, step;

	cs_eval(b, pc->u0, &xa, &ya);
	cs_eval(b, pc->u1, &xb, &yb);
	ma = pc->majx ? xa : ya;
	mb = pc->majx ? xb : yb;
	/* The ends of the curve, as rounded */
	if (first)
	{
		if (pc->majx) emit(s, rnd(xa), rnd(ya));
		else emit(s, rnd(xa), rnd(ya));
	}
	/* Every pixel column (or row) the piece crosses, ends included: the
	 * curve is solved there and the other coordinate is rounded, so the pixel
	 * is the one the curve goes through (and never one rounded from a point
	 * of the piece's end that is not on that column) */
	if (mb >= ma)
	{
		m0 = (int)ceil(ma);
		m1 = (int)floor(mb);
		step = 1;
	}
	else
	{
		m0 = (int)floor(ma);
		m1 = (int)ceil(mb);
		step = -1;
	}
	for (m = m0; step * (m1 - m) >= 0; m += step)
	{
		double x, y, u = solve_main(b, pc->majx, pc->u0, pc->u1, m);

		cs_eval(b, u, &x, &y);
		if (pc->majx) emit(s, m, rnd(y));
		else emit(s, rnd(x), m);
	}
	if (last) emit(s, rnd(xb), rnd(yb));
}

long cs_thin(const cs_bez *b, cs_put put, void *data)
{
	cs_piece pc[CS_MAXPIECES + 1];
	thin_st s;
	int i, np = cs_pieces(b, pc);

	s.put = put;
	s.data = data;
	s.n = 0;
	s.any = 0;
	for (i = 0; i < np; i++) thin_piece(b, pc + i, &s, !i, i == np - 1);
	if (!np)	/* A point */
	{
		double x, y;

		cs_eval(b, 0, &x, &y);
		emit(&s, rnd(x), rnd(y));
	}
	return (s.n);
}

/* ---- Thick curve ------------------------------------------------------- */

#include <stdlib.h>

int cs_brush_init(cs_brush *br, const double *vx, const double *vy, int n)
{
	double *X, *Y, area = 0, ymin, ymax;
	int i, iBL = -1, iBR = -1, k;

	memset(br, 0, sizeof(*br));
	if (n < 1) return (0);
	X = malloc(n * sizeof(double));
	Y = malloc(n * sizeof(double));
	br->lx = malloc((n + 1) * sizeof(double));
	br->ly = malloc((n + 1) * sizeof(double));
	br->rx = malloc((n + 1) * sizeof(double));
	br->ry = malloc((n + 1) * sizeof(double));
	if (!X || !Y || !br->lx || !br->ly || !br->rx || !br->ry) goto fail;
	for (i = 0; i < n; i++) area += vx[i] * vy[(i + 1) % n] - vx[(i + 1) % n] * vy[i];
	for (i = 0; i < n; i++)		/* Counter-clockwise */
	{
		int j = area < 0 ? n - 1 - i : i;

		X[i] = vx[j];
		Y[i] = vy[j];
	}
	ymin = ymax = Y[0];
	for (i = 1; i < n; i++)
	{
		if (Y[i] < ymin) ymin = Y[i];
		if (Y[i] > ymax) ymax = Y[i];
	}
	for (i = 0; i < n; i++)
	{
		if (Y[i] != ymin) continue;
		if ((iBL < 0) || (X[i] < X[iBL])) iBL = i;
		if ((iBR < 0) || (X[i] > X[iBR])) iBR = i;
	}
	br->ymin = ymin;
	br->ymax = ymax;
	/* The right side goes up from the bottom right (counter-clockwise), the
	 * left side from the bottom left backwards */
	br->nl = br->nr = 0;
	for (k = 0, i = iBR; k < n; k++, i = (i + 1) % n)
	{
		if (br->nr && (Y[i] <= br->ry[br->nr - 1]) && (Y[i] != ymax)) continue;
		if (br->nr && (Y[i] <= br->ry[br->nr - 1])) break;
		br->rx[br->nr] = X[i];
		br->ry[br->nr++] = Y[i];
		if (Y[i] == ymax) break;
	}
	for (k = 0, i = iBL; k < n; k++, i = (i + n - 1) % n)
	{
		if (br->nl && (Y[i] <= br->ly[br->nl - 1]) && (Y[i] != ymax)) continue;
		if (br->nl && (Y[i] <= br->ly[br->nl - 1])) break;
		br->lx[br->nl] = X[i];
		br->ly[br->nl++] = Y[i];
		if (Y[i] == ymax) break;
	}
	free(X);
	free(Y);
	return (1);
fail:
	free(X);
	free(Y);
	cs_brush_free(br);
	return (0);
}

void cs_brush_free(cs_brush *br)
{
	free(br->lx); free(br->ly); free(br->rx); free(br->ry);
	memset(br, 0, sizeof(*br));
}

/* One side of the polygon (X, Y: from the bottom up, N vertices) at height U */
static double side_at(const double *X, const double *Y, int n, double u)
{
	int lo = 0, hi = n - 1;

	if (n == 1) return (X[0]);
	if (u <= Y[0]) return (X[0]);
	if (u >= Y[n - 1]) return (X[n - 1]);
	while (hi - lo > 1)
	{
		int m = (lo + hi) / 2;

		if (Y[m] <= u) lo = m;
		else hi = m;
	}
	return (X[lo] + (X[hi] - X[lo]) * (u - Y[lo]) / (Y[hi] - Y[lo]));
}

/* The extremes (left, or right) of the span at line Y, over the parameters
 * in one piece, with the brush at each point of the curve: the smallest
 * (LEFT) or largest x of  x(t) + side(y - y(t)) . The extreme is among: the
 * ends of the range of parameters, the places where the curve passes a vertex
 * of the brush, and the places where its tangent is parallel to an edge */
typedef struct {
	int ns[2];		/* Stationary parameters, sorted: per side */
	double *st[2];
	double pa, pb;		/* Range of y over the piece */
} piece_th;

static int cmp_dbl(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;

	return (x < y ? -1 : x > y);
}

static void piece_prepare(const cs_bez *b, const cs_piece *pc, const cs_brush *br, piece_th *pt)
{
	double X[4], Y[4], dX[3], dY[3], y0, y1, x, r[CS_MAXPIECES + 2];
	int side, i, k;

	poly_of(b->x, X);
	poly_of(b->y, Y);
	for (i = 0; i < 3; i++) dX[i] = (i + 1) * X[i + 1] , dY[i] = (i + 1) * Y[i + 1];
	cs_eval(b, pc->u0, &x, &y0);
	cs_eval(b, pc->u1, &x, &y1);
	pt->pa = y0 < y1 ? y0 : y1;
	pt->pb = y0 < y1 ? y1 : y0;
	for (side = 0; side < 2; side++)
	{
		const double *EX = side ? br->rx : br->lx, *EY = side ? br->ry : br->ly;
		int ne = (side ? br->nr : br->nl) - 1, cnt = 0;

		pt->st[side] = malloc((ne > 0 ? 2 * ne : 1) * sizeof(double));
		for (i = 0; i < ne; i++)
		{
			double ex = EX[i + 1] - EX[i], ey = EY[i + 1] - EY[i];
			int nr, q;

			nr = quad_roots(dX[0] * ey - dY[0] * ex, dX[1] * ey - dY[1] * ex,
				dX[2] * ey - dY[2] * ex, r, 0);
			for (q = 0; q < nr; q++)
				if ((r[q] > pc->u0) && (r[q] < pc->u1)) pt->st[side][cnt++] = r[q];
		}
		qsort(pt->st[side], cnt, sizeof(double), cmp_dbl);
		pt->ns[side] = cnt;
		(void)k;
	}
}

static double extreme(const cs_bez *b, const cs_piece *pc, const cs_brush *br,
	const piece_th *pt, int y, int right, double *out)
{
	const double *SX = right ? br->rx : br->lx, *SY = right ? br->ry : br->ly;
	int n = right ? br->nr : br->nl, k, i;
	double lo = y - br->ymax, hi = y - br->ymin, ta, tb, tlo, thi, best = 0;
	int have = 0;
	double cx, cy;

	if ((hi < pt->pa) || (lo > pt->pb)) return (0);
	/* Parameters where the brush starts to touch the line, and stops */
	{
		double a = lo < pt->pa ? pt->pa : lo, c = hi > pt->pb ? pt->pb : hi;

		ta = solve_main(b, 0, pc->u0, pc->u1, a);
		tb = solve_main(b, 0, pc->u0, pc->u1, c);
		if (ta > tb) { double t = ta; ta = tb; tb = t; }
		tlo = ta;
		thi = tb;
	}
#define TRY(T) do { double t_ = (T), x_, y_, v_; \
	if ((t_ >= tlo) && (t_ <= thi)) { \
		cs_eval(b, t_, &x_, &y_); \
		v_ = x_ + side_at(SX, SY, n, y - y_); \
		if (!have || (right ? v_ > best : v_ < best)) best = v_; \
		have = 1; } } while (0)
	TRY(ta);
	TRY(tb);
	/* The vertices of the brush which the curve passes */
	{
		double ylo = y - pt->pb, yhi = y - pt->pa;	/* vertex heights in play */

		for (k = 0; k < n; k++)
		{
			double vy;

			if ((SY[k] < ylo) || (SY[k] > yhi)) continue;
			vy = y - SY[k];
			if ((vy < pt->pa) || (vy > pt->pb)) continue;
			TRY(solve_main(b, 0, pc->u0, pc->u1, vy));
		}
	}
	/* The places where the tangent runs along an edge */
	{
		const double *st = pt->st[right];
		int ns = pt->ns[right], lo_i = 0, hi_i = ns;

		while (lo_i < hi_i)	/* The first one not below TLO */
		{
			int m = (lo_i + hi_i) / 2;

			if (st[m] < tlo) lo_i = m + 1;
			else hi_i = m;
		}
		for (i = lo_i; (i < ns) && (st[i] <= thi); i++) TRY(st[i]);
	}
#undef TRY
	(void)cx; (void)cy;
	if (!have) return (0);
	*out = best;
	return (1);
}

typedef struct { double a, b; } run_d;

static int cmp_run(const void *a, const void *b)
{
	double x = ((const run_d *)a)->a, y = ((const run_d *)b)->a;

	return (x < y ? -1 : x > y);
}

long cs_thick(const cs_bez *b, const cs_brush *br, cs_run_put put, void *data)
{
	cs_piece pc[CS_MAXPIECES + 1];
	piece_th pt[CS_MAXPIECES + 1];
	int np = cs_pieces(b, pc), i, y, y0, y1;
	double Ymin = 1e300, Ymax = -1e300, x, yy;
	run_d *runs;
	long nruns = 0;
	int cap = np ? np : 1;

	if (!np)	/* A point: the brush on it, as one piece */
	{
		pc[0].u0 = 0; pc[0].u1 = 1; pc[0].majx = 1;
		np = 1;
	}
	cap = np;
	for (i = 0; i < np; i++)
	{
		cs_eval(b, pc[i].u0, &x, &yy);
		if (yy < Ymin) Ymin = yy;
		if (yy > Ymax) Ymax = yy;
		cs_eval(b, pc[i].u1, &x, &yy);
		if (yy < Ymin) Ymin = yy;
		if (yy > Ymax) Ymax = yy;
		piece_prepare(b, pc + i, br, pt + i);
	}
	y0 = (int)ceil(Ymin + br->ymin - 1e-9);
	y1 = (int)floor(Ymax + br->ymax + 1e-9);
	runs = malloc(cap * sizeof(run_d));
	for (y = y0; y <= y1; y++)
	{
		int nr = 0, k;
		long cur_x0 = 0, cur_x1 = 0;

		for (i = 0; i < np; i++)
		{
			double lo, hi;

			if (!extreme(b, pc + i, br, pt + i, y, 0, &lo)) continue;
			if (!extreme(b, pc + i, br, pt + i, y, 1, &hi)) continue;
			runs[nr].a = lo;
			runs[nr].b = hi;
			nr++;
		}
		if (!nr) continue;
		qsort(runs, nr, sizeof(run_d), cmp_run);
		/* To pixels, merged where they overlap or touch */
		for (k = 0; k < nr; k++)
		{
			long x0 = (long)ceil(runs[k].a - 1e-9), x1 = (long)floor(runs[k].b + 1e-9);

			if (x1 < x0) continue;
			if (k && nr && (cur_x1 != 1L << 40) && (x0 <= cur_x1 + 1) && (cur_x0 != (1L << 40)))
			{
				if (x1 > cur_x1) cur_x1 = x1;
				continue;
			}
			if (cur_x0 != (1L << 40) && k) { put(y, (int)cur_x0, (int)cur_x1, data); nruns++; }
			cur_x0 = x0;
			cur_x1 = x1;
		}
		put(y, (int)cur_x0, (int)cur_x1, data);
		nruns++;
	}
	free(runs);
	for (i = 0; i < np; i++) { free(pt[i].st[0]); free(pt[i].st[1]); }
	return (nruns);
}
