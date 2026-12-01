#ifndef AUTOADJUST_H
#define AUTOADJUST_H

/* Automatic contrast / colour balance / gamma / saturation on packed RGB.
 * Based on aaRGB from aaphoto (GPL-3.0-or-later), (C) Andras Horvath. */
void autoadjust_rgb(unsigned char *rgb, int w, int h,
	int x1, int y1, int x2, int y2, int sel_only);

#endif
