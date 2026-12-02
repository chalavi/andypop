/*	polygon.h
	Copyright (C) 2005-2015 Mark Tyler and Dmitry Groshev

	This file is part of mtPaint.

	mtPaint is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.

	mtPaint is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with mtPaint in the file COPYING.
*/

#include "cspline.h"

///	STRUCTURES / GLOBALS

/* Points of a polygon: the limit of the original. The renderer and the
 * storage of the points are not made for more (the list itself grows as
 * needed, up to this) */
#define MAX_POLY 1000

int poly_points;
int (*poly_mem)[2];
int poly_cap;
		// Coords in poly_mem are raw coords as plotted over image
int poly_xy[4];
int poly_smooth;
		// The points are controls of a closed smooth curve, not corners

#define poly_min_x poly_xy[0]
#define poly_min_y poly_xy[1]
#define poly_max_x poly_xy[2]
#define poly_max_y poly_xy[3]

///	PROCEDURES

/* Dense list of the pixels of the closed curve through poly_mem; free it
 * after use. Gives the count, or 0 if the curve is not in use */
int poly_curve_pixels(int (**pts)[2]);
int poly_curve_pixels_plus(int (**pts)[2], int use_extra, int ex, int ey);
void poly_add(int x, int y);	// Add point to polygon
void poly_bounds();		// Determine polygon boundaries

void poly_draw(int filled, unsigned char *buf, int wbuf);
void poly_mask();		// Paint polygon onto clipboard mask
void poly_paint();		// Paint polygon onto image
void poly_outline();		// Paint polygon outline onto image
void poly_lasso(int poly);	// Lasso around current clipboard

/* Brush of the current size for thick spline strokes (in canvas.c) */
cs_brush *spline_brush_get();
