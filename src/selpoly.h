/*	selpoly.h
	Convert a channel mask into a polygon outline (mtPaint fork)

	This file is part of mtPaint.
	mtPaint is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.
*/

#ifndef SELPOLY_H
#define SELPOLY_H

/* Traces the outer outline of the largest connected area (8-connectivity)
 * of pixels with mask value >= thr, and simplifies it to at most maxpts
 * vertices (pixel-centre coordinates, closed polygon, last point not
 * repeated).  Holes are ignored (the outline is the outer one).
 * Returns the number of vertices written to pts[] (0 if the mask is empty,
 * or -1 if out of memory); *others receives the number of other areas
 * that could not be included. */
int selmask_to_polygon(const unsigned char *mask, int w, int h, int thr,
	int maxpts, int (*pts)[2], int *others);

#endif
