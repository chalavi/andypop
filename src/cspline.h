/* Centripetal Catmull-Rom splines through control points, and their
 * rasterisation on a pixel grid. Self-contained: no GTK, no mtPaint.
 *
 * Pixel (x, y) is the point with integer coordinates: the coordinates of
 * the control points are in the same unit. All geometry is done in doubles,
 * which hold 2^18-sized images (and much more) with a large margin. */
#ifndef CSPLINE_H
#define CSPLINE_H

/* One cubic Bezier span: control points B0..B3 */
/* How much of the curve's pull through the points is kept: 100 is the plain
 * centripetal Catmull-Rom spline, 0 makes straight lines between the points
 * (the default here is 25) */
extern int cs_tension_pct;

typedef struct { double x[4], y[4]; } cs_bez;

/* A piece of a span: between the parameters U0 and U1 (0 <= U0 < U1 <= 1) the
 * curve is monotone in x and in y, its tangent turns in one direction only,
 * and the same axis (MAJX: x, else y) is the longer one all the way */
typedef struct { double u0, u1; int majx; } cs_piece;
#define CS_MAXPIECES 16

/* The span of a centripetal Catmull-Rom spline through the control points
 * (PX[i], PY[i]), N = 3 or 4 of them, as a cubic Bezier.
 * WHICH: 0 = first span (P0 to P1), 1 = the next one (P1 to P2), 2 = the
 * last one of 4 points (P2 to P3). With 3 points there are only 0 and 1.
 * Where a neighbouring point is missing (before the first, after the last)
 * it is taken as the reflection of the next one. Returns 0 when the
 * arguments are not valid */
int cs_span(const double *px, const double *py, int n, int which, cs_bez *b);

/* Splits a span into pieces (see above); returns their number */
int cs_pieces(const cs_bez *b, cs_piece *pc);

/* Point of the span and its derivative at U */
void cs_eval(const cs_bez *b, double u, double *x, double *y);
void cs_deriv(const cs_bez *b, double u, double *dx, double *dy);

/* Thin curve: the pixels of the span, from its start to its end, each next
 * one touching the previous one (8-connected, never repeated in a row).
 * PUT is called for every pixel. Returns their number */
typedef void (*cs_put)(int x, int y, void *data);
long cs_thin(const cs_bez *b, cs_put put, void *data);

/* ---- Thick curve --------------------------------------------------------
 * The area covered by a brush moving along the span by translation (the
 * brush does not turn). The brush is a convex polygon, given relative to its
 * hot spot; a pixel is in the area when its centre is in the polygon placed
 * on some point of the curve. The result is given line by line, as runs of
 * pixels: on each line the runs are sorted, apart and never touch, so the
 * outline of the area does not cross itself. */
typedef struct {
	int nl, nr;			/* Vertices of the left and of the right side */
	double *lx, *ly, *rx, *ry;	/* Each side from the bottom (low y) up */
	double ymin, ymax;
} cs_brush;

/* The polygon (VX[i], VY[i]), N >= 1 vertices in order, either way round, and
 * convex. Returns 0 if it cannot be used */
int cs_brush_init(cs_brush *br, const double *vx, const double *vy, int n);
void cs_brush_free(cs_brush *br);

/* PUT gets, for the line Y, the run of pixels X0 to X1 (included). Lines come
 * in increasing order, runs of a line left to right. Returns the number of
 * runs */
typedef void (*cs_run_put)(int y, int x0, int x1, void *data);
long cs_thick(const cs_bez *b, const cs_brush *br, cs_run_put put, void *data);

#endif
