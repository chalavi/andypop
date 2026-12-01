/*	canvas.c
	Copyright (C) 2004-2024 Mark Tyler and Dmitry Groshev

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

#include "global.h"
#undef _
#define _(X) X

#include "mygtk.h"
#include "memory.h"
#include "vcode.h"
#include "ani.h"
#include "png.h"
#include "mainwindow.h"
#include "otherwindow.h"
#include "inifile.h"
#include "canvas.h"
#include "viewer.h"
#include "framewin.h"
#include "layer.h"
#include "polygon.h"
#include "wu.h"
#include "prefs.h"
#include "spawn.h"
#include "channels.h"
#include "toolbar.h"
#include "font.h"
#include "autoadjust.h"
#include "cspline.h"

/* Set (in fpick.c) right before opening the file picker for the "Load
 * Image File" dialog, to restrict its file list to recognised image
 * files - see filter_dir() in fpick.c for the actual filtering. */
extern int fpick_images_only;

float can_zoom = 1;				// Zoom factor 1..MAX_ZOOM
int margin_main_xy[2];				// Top left of image from top left of canvas
int margin_view_xy[2];
int marq_status = MARQUEE_NONE, marq_xy[4] = { -1, -1, -1, -1 };	// Selection marquee
int marq_drag_x, marq_drag_y;						// Marquee dragging offset
int line_status = LINE_NONE, line_xy[4];
int line_curve;
int poly_smooth_opt;
int poly_show_curve;
int poly_status = POLY_NONE;						// Polygon selection tool
int clone_status, clone_x, clone_y, clone_dx, clone_dy;			// Clone tool state
int clone_mode = TRUE, clone_x0 = -1, clone_y0 = -1,			// Clone settings
	clone_dx0, clone_dy0;

int recent_files;					// Current recent files setting
char *recent_filenames[MAX_RECENT];			// Recent filenames themselves

int	show_paste,					// Show contents of clipboard while pasting
	col_reverse,					// Painting with right button
	status_on[STATUS_ITEMS],			// Show status bar items?
	text_paste,					// Are we pasting text?
	canvas_image_centre,				// Are we centering the image?
	chequers_optimize,				// Are we optimizing the chequers for speed?
	cursor_zoom					// Are we zooming at cursor position?
	;

int brush_spacing;	// Step in non-continuous mode; 0 means use event coords
int lasso_sel;		// Lasso by selection channel (just trim it) if present

int preserved_gif_delay = 10, undo_load;

static int update_later;


///	STATUS BAR

void **label_bar[STATUS_ITEMS];

extern void **status_layer_label, **status_mode_label;
extern const char *current_mode_text(void);	// toolbar.c

static void update_image_bar()
{
	char txt[192], txt2[16], *tmp = cspnames[CSPACE_RGB];


	/* Layer number and name: own label, after the cursor and pixel info */
	if (status_layer_label)
	{
		if (layers_total > 0)
		{
			const char *nm = layer_table[layer_selected].name;

			if (nm && *nm) snprintf(txt, sizeof(txt), "    (%i/%i: %.40s)",
				layer_selected, layers_total, nm);
			else snprintf(txt, sizeof(txt), "    (%i/%i)",
				layer_selected, layers_total);
			cmd_setv(status_layer_label, txt, LABEL_VALUE);
		}
		cmd_showhide(status_layer_label, layers_total > 0);
	}

	if (!status_on[STATUS_GEOMETRY]) return;

	if (mem_img_bpp == 1) sprintf(tmp = txt2, "%i", mem_cols);

	tmp = txt + snprintf(txt, 80, "%s %i x %i x %s",
		channames[mem_channel], mem_width, mem_height, tmp);

	if ( mem_img[CHN_ALPHA] || mem_img[CHN_SEL] || mem_img[CHN_MASK] )
	{
		strcpy(tmp, " + "); tmp += 3;
		if (mem_img[CHN_ALPHA]) *tmp++ = 'A';
		if (mem_img[CHN_SEL])   *tmp++ = 'S';
		if (mem_img[CHN_MASK])  *tmp++ = 'M';
	// !!! String not NUL-terminated at this point
	}

	if ( mem_xpm_trans>=0 )
		tmp += sprintf(tmp, "  (T=%i)", mem_xpm_trans);
	strcpy(tmp, "  ");
	cmd_setv(label_bar[STATUS_GEOMETRY], txt, LABEL_VALUE);
}

void update_sel_bar(int now)		// Update selection stats on status bar
{
	char txt[64] = "";
	int rect[4];
	float lang, llen;
	grad_info *grad = gradient + mem_channel;


	if (!status_on[STATUS_SELEGEOM]) return;
	update_later |= CF_SELBAR;
	if (script_cmds && !now) return;
	update_later &= ~CF_SELBAR;

	if ((((tool_type == TOOL_SELECT) || (tool_type == TOOL_POLYGON)) &&
		(marq_status > MARQUEE_NONE)) ||
		((tool_type == TOOL_GRADIENT) && (grad->status != GRAD_NONE)) ||
		((tool_type == TOOL_LINE) && (line_status != LINE_NONE)))
	{
		if (tool_type == TOOL_GRADIENT)
		{
			copy4(rect, grad->xy);
			rect[2] -= rect[0];
			rect[3] -= rect[1];
			lang = (180.0 / M_PI) * atan2(rect[2], -rect[3]);
		}
		else if (tool_type == TOOL_LINE)
		{
			copy4(rect, line_xy);
			rect[2] -= rect[0];
			rect[3] -= rect[1];
			lang = (180.0 / M_PI) * atan2(rect[2], -rect[3]);
		}
		else
		{
			marquee_at(rect);
			lang = (180.0 / M_PI) * atan2(marq_x2 - marq_x1,
				marq_y1 - marq_y2);
		}
		llen = sqrt(rect[2] * rect[2] + rect[3] * rect[3]);
		snprintf(txt, 60, "  %i,%i : %i x %i   %.1f' %.1f\"",
			rect[0], rect[1], rect[2], rect[3], lang, llen);
	}

	else if (tool_type == TOOL_POLYGON)
	{
		snprintf(txt, 60, "  (%i)%c", poly_points,
			poly_status != POLY_DONE ? '+' : '\0');
	}

	cmd_setv(label_bar[STATUS_SELEGEOM], txt, LABEL_VALUE);
}

static char *chan_txt_cat(char *txt, int chan, int x, int y)
{
	static const char lab[] = { 0, 'A', 'S', 'M' };	// Alpha, Selection, Mask

	if (!mem_img[chan]) return (txt);
	return (txt + sprintf(txt, "%s%c:%i", txt[-1] == '{' ? "" : " ",
		lab[chan], mem_img[chan][x + mem_width*y]));
}

void update_xy_bar(int x, int y)
{
	char txt[96], *tmp = txt;
	int pixel;

	if (status_on[STATUS_CURSORXY])
	{
		snprintf(txt, 60, "%i,%i", x, y);
		cmd_setv(label_bar[STATUS_CURSORXY], txt, LABEL_VALUE);
	}

	if (!status_on[STATUS_PIXELRGB]) return;
	*tmp = '\0';
	if ((x >= 0) && (x < mem_width) && (y >= 0) && (y < mem_height))
	{
		pixel = get_pixel_img(x, y);
		if (mem_img_bpp == 1)
			tmp += sprintf(tmp, "[%u] = {%i,%i,%i}", pixel,
				mem_pal[pixel].red, mem_pal[pixel].green,
				mem_pal[pixel].blue);
		else
			tmp += sprintf(tmp, "{%i,%i,%i}", INT_2_R(pixel),
				INT_2_G(pixel), INT_2_B(pixel));
		if (mem_img[CHN_ALPHA] || mem_img[CHN_SEL] || mem_img[CHN_MASK])
		{
			strcpy(tmp, " + {"); tmp += 4;
			tmp = chan_txt_cat(tmp, CHN_ALPHA, x, y);
			tmp = chan_txt_cat(tmp, CHN_SEL, x, y);
			tmp = chan_txt_cat(tmp, CHN_MASK, x, y);
			strcpy(tmp, "}");
		}
	}
	cmd_setv(label_bar[STATUS_PIXELRGB], txt, LABEL_VALUE);
}

static void update_undo_bar()
{
	char txt[32];

	if (status_on[STATUS_UNDOREDO])
	{
		sprintf(txt, "%i+%i", mem_undo_done, mem_undo_redo);
		cmd_setv(label_bar[STATUS_UNDOREDO], txt, LABEL_VALUE);
	}
}

/* The mode of painting, always on the status bar */
static gboolean mode_poll(gpointer data)
{
	static char last[160];
	const char *m = current_mode_text();

	if (status_mode_label && strcmp(m, last))
	{
		strncpy(last, m, sizeof(last) - 1);
		cmd_setv(status_mode_label, (char *)m, LABEL_VALUE);
	}
	return (TRUE);
}

/* Blocks of fixed width: the items next to each other do not move when
 * the text of one of them changes. When the bar is too narrow for them (the
 * Animation editor docked takes the right of the window), they give up the
 * fixed width and are cut with "..." instead of being drawn over each other */
typedef struct { void **lab; int chars; } fixlab_t;
static fixlab_t fixlab[8];
static int nfixlab, status_compact;

static void status_apply_width(void)
{
	int i;

	for (i = 0; i < nfixlab; i++)
	{
		GtkWidget *w;

		if (!fixlab[i].lab || !fixlab[i].lab[0]) continue;
		w = GTK_WIDGET(fixlab[i].lab[0]);
		gtk_label_set_width_chars(GTK_LABEL(w), status_compact ? -1 :
			fixlab[i].chars);
		gtk_label_set_max_width_chars(GTK_LABEL(w), fixlab[i].chars);
		gtk_label_set_ellipsize(GTK_LABEL(w), PANGO_ELLIPSIZE_END);
	}
}

static void status_bar_alloc(GtkWidget *box, GdkRectangle *r, gpointer data)
{
	PangoFontMetrics *fm;
	int i, need = 160, cw, compact;

	if (!nfixlab) return;
	fm = pango_context_get_metrics(gtk_widget_get_pango_context(box), NULL, NULL);
	cw = (pango_font_metrics_get_approximate_char_width(fm) + PANGO_SCALE - 1) /
		PANGO_SCALE;
	pango_font_metrics_unref(fm);
	for (i = 0; i < nfixlab; i++)
		if (fixlab[i].lab && fixlab[i].lab[0] &&
			gtk_widget_get_visible(GTK_WIDGET(fixlab[i].lab[0])))
			need += fixlab[i].chars * cw + 12;
	/* Some room between the two states, so that it does not flicker */
	compact = status_compact ? r->width < need + 40 : r->width < need;
	if (compact == status_compact) return;
	status_compact = compact;
	status_apply_width();
}

static void status_fix_width(void **lab, int chars, int ellipsize)
{
	GtkWidget *w;

	if (!lab || !lab[0]) return;
	w = GTK_WIDGET(lab[0]);
	gtk_label_set_xalign(GTK_LABEL(w), 0.0);
	if (nfixlab < 8)
	{
		fixlab[nfixlab].lab = lab;
		fixlab[nfixlab++].chars = chars;
	}
	gtk_label_set_width_chars(GTK_LABEL(w), status_compact ? -1 : chars);
	gtk_label_set_max_width_chars(GTK_LABEL(w), chars);
	gtk_label_set_ellipsize(GTK_LABEL(w), PANGO_ELLIPSIZE_END);
}

/* A short message in the statusbar (until the next pixel info) */
void status_message(const char *txt)
{
	if (label_bar[STATUS_PIXELRGB])
		cmd_setv(label_bar[STATUS_PIXELRGB], (char *)txt, LABEL_VALUE);
}

void init_status_bar()
{
	int i;
	static guint tmo;

	nfixlab = 0;
	status_fix_width(label_bar[STATUS_GEOMETRY], 22, FALSE);
	status_fix_width(label_bar[STATUS_CURSORXY], 11, FALSE);
	status_fix_width(label_bar[STATUS_PIXELRGB], 36, FALSE);
	status_fix_width(status_layer_label, 28, TRUE);
	status_fix_width(status_mode_label, 24, TRUE);
	status_fix_width(label_bar[STATUS_SELEGEOM], 34, FALSE);
	{
		static int connected;

		if (!connected && toolbar_boxes[TOOLBAR_STATUS] &&
			toolbar_boxes[TOOLBAR_STATUS][0])
		{
			connected = TRUE;
			g_signal_connect(toolbar_boxes[TOOLBAR_STATUS][0],
				"size-allocate", G_CALLBACK(status_bar_alloc), NULL);
		}
	}

	if (!tmo) tmo = threads_timeout_add(300, mode_poll, NULL);
	for (i = 0; i < STATUS_ITEMS; i++)
		cmd_showhide(label_bar[i], status_on[i]);
	update_image_bar();
	update_undo_bar();
}


void commit_paste(int swap, int *update)
{
	image_info ti;
	unsigned char *image, *xbuf, *mask, *alpha = NULL;
	unsigned char *old_image, *old_alpha;
	int op = 255, opacity = tool_opacity, bpp = MEM_BPP;
	int fx, fy, fw, fh, fx2, fy2;		// Screen coords
	int i, ua, cmask, ofs, iofs, upd = UPD_IMGP, fail = TRUE;


	fx = marq_x1 > 0 ? marq_x1 : 0;
	fy = marq_y1 > 0 ? marq_y1 : 0;
	fx2 = marq_x2 < mem_width ? marq_x2 : mem_width - 1;
	fy2 = marq_y2 < mem_height ? marq_y2 : mem_height - 1;

	fw = fx2 - fx + 1;
	fh = fy2 - fy + 1;

	mask = multialloc(MA_SKIP_ZEROSIZE, &mask, fw, &alpha,
		((mem_channel == CHN_IMAGE) && RGBA_mode && mem_img[CHN_ALPHA] &&
		!mem_clip_alpha && !channel_dis[CHN_ALPHA]) * fw,
		&xbuf, NEED_XBUF_PASTE * fw * bpp, NULL);
	if (!mask) goto quit; // Not enough memory
	if (alpha) memset(alpha, channel_col_A[CHN_ALPHA], fw);

	/* Ignore clipboard alpha if disabled */
	ua = channel_dis[CHN_ALPHA] | !mem_clip_alpha;

	if (swap) /* Prepare to convert image contents into new clipboard */
	{
		cmask = CMASK_IMAGE | CMASK_SEL;
		if ((mem_channel == CHN_IMAGE) && mem_img[CHN_ALPHA] &&
			 !channel_dis[CHN_ALPHA]) cmask |= CMASK_ALPHA;
		if (!mem_alloc_image(AI_CLEAR | AI_NOINIT, &ti, fw, fh, MEM_BPP,
			cmask, NULL)) goto quit;
		copy_area(&ti, &mem_image, fx, fy);
	}

	/* Offset in memory */
	ofs = (fy - marq_y1) * mem_clip_w + (fx - marq_x1);
	image = mem_clipboard + ofs * mem_clip_bpp;
	iofs = fy * mem_width + fx;

	mem_undo_next(UNDO_PASTE);	// Do memory stuff for undo

	old_image = mem_img[mem_channel];
	old_alpha = mem_img[CHN_ALPHA];
	if (mem_undo_opacity)
	{
		old_image = mem_undo_previous(mem_channel);
		old_alpha = mem_undo_previous(CHN_ALPHA);
	}
	if (IS_INDEXED) op = opacity = 0;

	for (i = 0; i < fh; i++)
	{
		unsigned char *wa = ua ? alpha : mem_clip_alpha + ofs;
		unsigned char *wm = mem_clip_mask ? mem_clip_mask + ofs : NULL;
		unsigned char *img = image;

		row_protected(fx, fy + i, fw, mask);
		if (swap)
		{
			unsigned char *ws = ti.img[CHN_SEL] + i * fw;

			memcpy(ws, mask, fw);
			process_mask(0, 1, fw, ws, NULL, NULL,
				ti.img[CHN_ALPHA] ? NULL : wa, wm, op, 0);
		}

		process_mask(0, 1, fw, mask, mem_img[CHN_ALPHA] && wa ?
			mem_img[CHN_ALPHA] + iofs : NULL, old_alpha + iofs,
			wa, wm, opacity, 0);

		if (mem_clip_bpp < bpp)
		{
			/* Convert paletted clipboard to RGB */
			do_convert_rgb(0, 1, fw, xbuf, img,
				mem_clip_paletted ? mem_clip_pal : mem_pal);
			img = xbuf;
		}

		process_img(0, 1, fw, mask, mem_img[mem_channel] + iofs * bpp,
			old_image + iofs * bpp, img, xbuf, bpp, 0);

		image += mem_clip_w * mem_clip_bpp;
		ofs += mem_clip_w;
		iofs += mem_width;
	}

	if (swap)
	{
		if ((fw - mem_clip_w) | (fh - mem_clip_h))
			upd |= UPD_CGEOM & ~UPD_IMGMASK;
		/* Remove new mask if it's all 255 */
		if (is_filled(ti.img[CHN_SEL], 255, fw * fh))
		{
			free(ti.img[CHN_SEL]);
			ti.img[CHN_SEL] = NULL;
		}
		mem_clip_new(fw, fh, MEM_BPP, 0, NULL);
		memcpy(mem_clip.img, ti.img, sizeof(chanlist));
		// !!! marq_x2, marq_y2 will be set by update_stuff()
		mem_clip_x = marq_x1 = fx;
		mem_clip_y = marq_y1 = fy;
	}

	fail = FALSE;
quit:	free(mask);

	if (fail) memory_errors(1); /* Warn and not update */
	else if (!update) /* Update right now */
	{
		update_stuff(upd);
		lr_update_area(layer_selected, fx, fy, fw, fh);
	}
	else /* Accumulate update area for later */
	{
	/* !!! Swap does not use this branch, and isn't supported here */
		fw += fx; fh += fy;
		if (fx < update[0]) update[0] = fx;
		if (fy < update[1]) update[1] = fy;
		if (fw > update[2]) update[2] = fw;
		if (fh > update[3]) update[3] = fh;
	}
}

void iso_trans(int mode)
{
	int i = mem_isometrics(mode);

	if (!i) update_stuff(UPD_GEOM);
	else if (i == -5) alert_box(_("Error"),
		_("The image is too large to transform."), NULL);
	else memory_errors(i);
}

/* The selection rectangle which limits the effects: returns TRUE and the
 * corners (inclusive, in the image) when there is one, and it is smaller than
 * the image */
int effect_sel_rect(int *r)
{
	int x1, y1, x2, y2;

	if ((marq_status <= MARQUEE_NONE) || (marq_status >= MARQUEE_PASTE))
		return (FALSE);
	/* A simple click with the selection tool leaves a one-pixel marquee, which is
	 * hardly visible: it must not silently limit the effects to that pixel */
	if ((marq_x1 == marq_x2) && (marq_y1 == marq_y2)) return (FALSE);
	x1 = marq_x1 < marq_x2 ? marq_x1 : marq_x2;
	x2 = marq_x1 < marq_x2 ? marq_x2 : marq_x1;
	y1 = marq_y1 < marq_y2 ? marq_y1 : marq_y2;
	y2 = marq_y1 < marq_y2 ? marq_y2 : marq_y1;
	if (x1 < 0) x1 = 0;
	if (y1 < 0) y1 = 0;
	if (x2 > mem_width - 1) x2 = mem_width - 1;
	if (y2 > mem_height - 1) y2 = mem_height - 1;
	if ((x1 <= 0) && (y1 <= 0) && (x2 >= mem_width - 1) && (y2 >= mem_height - 1))
		return (FALSE);
	if ((x2 < x1) || (y2 < y1)) x1 = y1 = 0 , x2 = y2 = -1; // Empty: nothing changes
	r[0] = x1; r[1] = y1; r[2] = x2; r[3] = y2;
	return (TRUE);
}

/* Is there a rectangle or a closed polygon which limits the effects? */
int effect_sel_exists(void)
{
	int r[4];

	return (effect_sel_rect(r) || ((poly_status == POLY_DONE) && (poly_points >= 3)));
}

/* Map of what the selection allows an effect to change: one byte per pixel,
 * 255 = fully, 0 = not at all. It combines the selection rectangle, the
 * polygon (polygon tool, once closed) and the selection channel, if any.
 * Returns NULL when nothing limits the effect (the caller then does nothing);
 * free() the result */
/* During a batch over all the layers, the selection of the layer the batch was
 * started from limits the effect on every layer, by pixel position (a larger
 * layer is not selected beyond that layer's size) */
static unsigned char *batch_selmap;
static int batch_sw, batch_sh;

void effect_sel_batch_begin(void)
{
	free(batch_selmap);
	batch_selmap = effect_sel_map();
	batch_sw = mem_width;
	batch_sh = mem_height;
}

void effect_sel_batch_end(void)
{
	free(batch_selmap);
	batch_selmap = NULL;
}

/* Selection kept while the colour transformation preview is on, so that the
 * preview shows the change inside the selection only */
static unsigned char *prevsel;
static int prevsel_w, prevsel_h;

void effect_sel_preview_set(int on)
{
	free(prevsel);
	prevsel = NULL;
	if (!on || (mem_img_bpp != 3)) return;
	prevsel = effect_sel_map_nomask();
	prevsel_w = mem_width;
	prevsel_h = mem_height;
}

void effect_sel_preview_row(unsigned char *pvm, int y, int x0, int step, int cnt)
{
	int i, j = step * (cnt - 1) + 1;

	if (!prevsel || (prevsel_w != mem_width) || (prevsel_h != mem_height) ||
		(y < 0) || (y >= mem_height)) return;
	for (i = 0; i < j; i += step)
	{
		int x = x0 + i, v;

		if ((x < 0) || (x >= mem_width)) continue;
		v = 255 - prevsel[(size_t)y * mem_width + x];
		if (v > pvm[i]) pvm[i] = v;
	}
}

/* What limits the effects. With use_mask, the mask channel (what it does not
 * protect) is part of it; without, only the rectangle / polygon count: the
 * native filters apply the mask themselves, so it must not be applied twice */
static unsigned char *sel_map_core(int use_mask)
{
	unsigned char *map = NULL;

	if (batch_selmap)
	{
		int y, cw = batch_sw < mem_width ? batch_sw : mem_width;
		int ch = batch_sh < mem_height ? batch_sh : mem_height;

		map = calloc((size_t)mem_width * mem_height, 1);
		if (!map) return (NULL);
		for (y = 0; y < ch; y++)
			memcpy(map + (size_t)y * mem_width, batch_selmap + (size_t)y * batch_sw, cw);
		return (map);
	}

	int r[4], y, w = mem_width, h = mem_height;
	int rect = effect_sel_rect(r);
	int poly = (poly_status == POLY_DONE) && (poly_points >= 3);
	/* The mask limits the effects on the image and alpha only: when it is
	 * itself the channel being edited, it must stay free */
	int chan = use_mask && mem_img[CHN_MASK] && !channel_dis[CHN_MASK] && (mem_channel <= CHN_ALPHA);

	/* One system for painting and effects: the mask channel. What is selected is
	 * what the mask does not protect; an empty mask limits nothing */
	if (chan)
	{
		size_t k, n = (size_t)w * h;

		for (k = 0; (k < n) && !mem_img[CHN_MASK][k]; k++);
		chan = k < n;
	}

	if (!rect && !poly && !chan) return (NULL);
	map = malloc((size_t)w * h);
	if (!map) return (NULL);
	memset(map, 255, (size_t)w * h);

	if (chan)
	{
		size_t k, n = (size_t)w * h;

		for (k = 0; k < n; k++) map[k] = mem_img[CHN_MASK][k] ^ 255;
	}
	if (poly)
	{
		int px[4], bw, bh;
		unsigned char *pb;

		poly_bounds();
		clip(px, 0, 0, w - 1, h - 1, poly_xy);
		bw = px[2] - px[0] + 1;
		bh = px[3] - px[1] + 1;
		pb = (bw > 0) && (bh > 0) ? calloc((size_t)bw * bh, 1) : NULL;
		if (pb) poly_draw(TRUE, pb, bw);
		for (y = 0; y < h; y++)
		{
			int x;
			unsigned char *row = map + (size_t)y * w;

			for (x = 0; x < w; x++)
			{
				int in = pb && (x >= px[0]) && (x <= px[2]) &&
					(y >= px[1]) && (y <= px[3]) &&
					pb[(size_t)(y - px[1]) * bw + (x - px[0])];
				if (!in) row[x] = 0;
			}
		}
		free(pb);
	}
	if (rect)
		for (y = 0; y < h; y++)
		{
			unsigned char *row = map + (size_t)y * w;

			if ((y < r[1]) || (y > r[3])) memset(row, 0, w);
			else
			{
				if (r[0] > 0) memset(row, 0, r[0]);
				if (r[2] < w - 1) memset(row + r[2] + 1, 0, w - 1 - r[2]);
			}
		}
	return (map);
}

unsigned char *effect_sel_map(void)
{
	return (sel_map_core(TRUE));
}

/* Rectangle / polygon only: for the effects which apply the mask themselves */
unsigned char *effect_sel_map_nomask(void)
{
	return (sel_map_core(FALSE));
}

/* Called by an effect just before mem_undo_prepare(): what the effect did
 * outside the selection is undone (in proportion, for a partial selection
 * channel), using the undo copy of every channel it saved. Does nothing
 * without a selection */
void effect_sel_restore(void)
{
	unsigned char *map = effect_sel_map_nomask();
	int ch, y, x, w = mem_width;

	if (!map) return;
	for (ch = 0; ch < NUM_CHANNELS; ch++)
	{
		int bpp = BPP(ch);
		unsigned char *cur = mem_img[ch], *old;

		if (!cur) continue;
		old = mem_undo_previous(ch);
		if (old == cur) continue;	// Not saved: not changed
		for (y = 0; y < mem_height; y++)
		{
			unsigned char *m = map + (size_t)y * w;
			size_t o = (size_t)y * w * bpp;

			for (x = 0; x < w; x++)
			{
				int k, v = m[x];

				if (v == 255) continue;
				for (k = 0; k < bpp; k++)
				{
					size_t i = o + (size_t)x * bpp + k;

					cur[i] = !v ? old[i] :
						(old[i] * (255 - v) + cur[i] * v + 127) / 255;
				}
			}
		}
	}
	free(map);
}

/* A rectangle / polygon has just been drawn while a selection channel already
 * exists: the new selection is the one just drawn, and the channel gives way.
 * Returns the selection map of the new selection (NULL if none) with the old
 * channel neutralized. The caller has asked the user before (sel_channel_asks) */
static unsigned char *sel_new_map(void)
{
	unsigned char *map;
	int dis = channel_dis[CHN_MASK], chn = mem_channel;
	int marq = (poly_status == POLY_DONE) && (poly_points >= 3);
	int r[4];

	if (!marq) marq = effect_sel_rect(r);
	if (marq) channel_dis[CHN_MASK] = TRUE; /* Not part of the new selection */
	mem_channel = CHN_IMAGE; /* The mask counts even while it is being edited */
	map = effect_sel_map();
	mem_channel = chn;
	channel_dis[CHN_MASK] = dis;
	return (map);
}

/* Warn, and let the user cancel, when a rectangle / polygon is about to
 * replace an existing selection channel: TRUE to go on */
static int sel_channel_asks(void)
{
	int r[4];
	int marq = ((poly_status == POLY_DONE) && (poly_points >= 3)) || effect_sel_rect(r);
	size_t k, n = (size_t)mem_width * mem_height;

	if (!marq || !mem_img[CHN_MASK] || channel_dis[CHN_MASK] || (mem_channel > CHN_ALPHA))
		return (TRUE);
	for (k = 0; (k < n) && !mem_img[CHN_MASK][k]; k++);
	if (k >= n) return (TRUE); /* An empty mask: nothing to lose */
	return (alert_box(_("Warning"), _("A mask already exists. The "
		"rectangle / polygon you drew replaces it. Continue?"),
		_("No"), _("Yes"), NULL) == 2);
}

/* Invert the selection. A rectangle or a polygon becomes a polygon again: the
 * outline of the image, joined by a bridge (walked in both directions, so it
 * cancels out in the filling) to the old shape. It stays a plain selection,
 * with sharp edges, which every tool understands, and the mask channel is not
 * touched. Inverting that polygon again gives the old shape back. With only a
 * mask (no rectangle / polygon), the mask itself is inverted */
static int (*inv_from)[2], (*inv_to)[2];
static int inv_from_n, inv_to_n;

static void inv_forget(void)
{
	free(inv_from);
	free(inv_to);
	inv_from = inv_to = NULL;
	inv_from_n = inv_to_n = 0;
}

/* Make this closed polygon the selection, as is (no smoothing) */
static void sel_set_polygon(int (*pts)[2], int n)
{
	int i, save = poly_smooth_opt;

	poly_smooth_opt = FALSE;
	pressed_select(FALSE);
	change_to_tool(TTB_POLY);
	for (i = 0; i < n; i++)
		do_tool_action(i ? TC_POLY_ADD | TCF_ONCE : TC_POLY_START,
			pts[i][0], pts[i][1], 0);
	do_tool_action(TC_POLY_CLOSE, 0, 0, 0);
	poly_smooth_opt = save;
}

void pressed_sel_invert(void)
{
	int w = mem_width, h = mem_height, i, n = 0, r[4];
	int poly = (poly_status == POLY_DONE) && (poly_points >= 3);
	int rect = !poly && effect_sel_rect(r);
	int (*src)[2] = NULL, (*dense)[2] = NULL, (*pts)[2];

	if (!poly && !rect)
	{
		unsigned char *tmp, *mk = mem_img[CHN_MASK];
		size_t k, j = (size_t)w * h;

		if (mk && !channel_dis[CHN_MASK])
			for (k = 0; (k < j) && !mk[k]; k++);
		else k = j;
		if (k >= j) /* No rectangle, no polygon, no mask */
		{
			alert_box(_("Information"), _("There is no selection to invert."), NULL);
			return;
		}
		tmp = malloc(j);
		if (!tmp)
		{
			memory_errors(1);
			return;
		}
		memcpy(tmp, mk, j);
		if (undo_next_core(UC_CREATE, w, h, mem_img_bpp, CMASK_FOR(CHN_MASK)))
		{
			free(tmp);
			memory_errors(1);
			return;
		}
		for (k = 0; k < j; k++) mem_img[CHN_MASK][k] = tmp[k] ^ 255;
		free(tmp);
		mem_undo_prepare();
		update_stuff(UPD_ALL);
		return;
	}

	if (poly)
	{
		n = poly_points;
		src = poly_mem;
		if (poly_smooth) /* What is selected is the curve */
		{
			n = poly_curve_pixels(&dense);
			src = dense;
		}
		if ((n < 3) || (n > MAX_POLY - 8))
		{
			free(dense);
			alert_box(_("Information"), _("The selection is too complex to invert."), NULL);
			return;
		}
		/* The polygon made by the last inversion: back to the old shape */
		if (inv_to && (n == inv_to_n) && !memcmp(src, inv_to, n * sizeof(*src)))
		{
			pts = inv_from;
			n = inv_from_n;
			inv_from = NULL; /* Taken */
			free(dense);
			sel_set_polygon(pts, n);
			free(pts);
			inv_forget();
			return;
		}
	}
	else
	{
		n = 4;
		dense = malloc(4 * sizeof(*dense));
		if (!dense)
		{
			memory_errors(1);
			return;
		}
		/* The outline of a polygon is part of what it selects: the hole is one
		 * pixel wider, so that the rectangle itself is left out */
		dense[0][0] = r[0] - 1; dense[0][1] = r[1] - 1;
		dense[1][0] = r[2] + 1; dense[1][1] = r[1] - 1;
		dense[2][0] = r[2] + 1; dense[2][1] = r[3] + 1;
		dense[3][0] = r[0] - 1; dense[3][1] = r[3] + 1;
		src = dense;
	}

	pts = malloc((n + 6) * sizeof(*pts));
	if (!pts)
	{
		free(dense);
		memory_errors(1);
		return;
	}
	inv_forget();
	inv_from = malloc(n * sizeof(*src));
	if (inv_from)
	{
		inv_from_n = n;
		memcpy(inv_from, src, n * sizeof(*src));
		if (rect) /* The rectangle itself, not the wider hole */
		{
			inv_from[0][0] = r[0]; inv_from[0][1] = r[1];
			inv_from[1][0] = r[2]; inv_from[1][1] = r[1];
			inv_from[2][0] = r[2]; inv_from[2][1] = r[3];
			inv_from[3][0] = r[0]; inv_from[3][1] = r[3];
		}
	}
	/* The outline of the image, its first corner again, the bridge, the shape,
	 * its first point again (the closing edge is the bridge back) */
	pts[0][0] = 0;     pts[0][1] = 0;
	pts[1][0] = w - 1; pts[1][1] = 0;
	pts[2][0] = w - 1; pts[2][1] = h - 1;
	pts[3][0] = 0;     pts[3][1] = h - 1;
	pts[4][0] = 0;     pts[4][1] = 0;
	for (i = 0; i < n; i++) pts[5 + i][0] = src[i][0], pts[5 + i][1] = src[i][1];
	pts[5 + n][0] = src[0][0]; pts[5 + n][1] = src[0][1];
	free(dense);
	sel_set_polygon(pts, n + 6);
	free(pts);
	if ((poly_status == POLY_DONE) && (poly_points >= 3))
	{
		inv_to = malloc(poly_points * sizeof(*inv_to));
		if (inv_to) memcpy(inv_to, poly_mem, poly_points * sizeof(*inv_to)),
			inv_to_n = poly_points;
	}
}

/* Selection to mask / alpha. Mask: everything outside the selection (rectangle,
 * polygon, selection channel - the same rule as the effects) becomes protected,
 * so that the painting tools, which know the mask channel only, paint inside it.
 * Alpha: the selection becomes opaque, the rest transparent. In both cases the
 * new channel is then the one being edited, and the rectangle / polygon is dropped */
static void sel_to_channel(int chan)
{
	unsigned char *map;
	size_t i, j = (size_t)mem_width * mem_height;

	if (chan == CHN_MASK)
	{
		if (!sel_channel_asks()) return;
	}
	else if (mem_img[CHN_ALPHA])
	{
		for (i = 0; (i < j) && (mem_img[CHN_ALPHA][i] == 255); i++);
		if ((i < j) && (alert_box(_("Warning"), _("An alpha channel already "
			"exists. The selection replaces it. Continue?"),
			_("No"), _("Yes"), NULL) != 2)) return;
	}
	map = sel_new_map();
	if (!map)
	{
		alert_box(_("Information"), chan == CHN_MASK ?
			_("There is no selection to put in the mask.") :
			_("There is no selection to put in the alpha channel."), NULL);
		return;
	}
	if (undo_next_core(UC_CREATE, mem_width, mem_height, mem_img_bpp,
		CMASK_FOR(chan)))
	{
		free(map);
		memory_errors(1);
		return;
	}
	if (chan == CHN_MASK) for (i = 0; i < j; i++) mem_img[chan][i] = map[i] ^ 255;
	else memcpy(mem_img[chan], map, j);
	free(map);
	mem_undo_prepare();
	if (chan == CHN_MASK) channel_dis[CHN_MASK] = FALSE; /* It has to protect */
	else channel_dis[CHN_ALPHA] = FALSE;
	pressed_select(0);
	mem_channel = chan;
	update_stuff(UPD_ALL | UPD_NEWCH);
	{
		extern void toolbar_sync_channel_buttons(void);

		toolbar_sync_channel_buttons();
	}
}

void pressed_sel_to_mask(void) { sel_to_channel(CHN_MASK); }
void pressed_sel_to_alpha(void) { sel_to_channel(CHN_ALPHA); }

/* Soften the selection: it becomes the mask (what the mask does not protect is
 * the selection; the rectangle / polygon are dropped) which is blurred, so that
 * painting and effects fade in and out at its edge */
typedef struct {
	filterwindow_dd fw;
	int r;
} softsel_dd;

static int do_soften_sel(softsel_dd *dt, void **wdata)
{
	unsigned char *map = sel_new_map();
	size_t j = (size_t)mem_width * mem_height;
	int had = mem_img[CHN_MASK] != NULL, save = mem_channel;

	run_query(wdata);
	if (!map) return (TRUE);
	pressed_select(0); /* The blur must not be limited by the rectangle */
	if (undo_next_core(UC_CREATE, mem_width, mem_height, mem_img_bpp,
		CMASK_FOR(CHN_MASK)))
	{
		free(map);
		memory_errors(1);
		return (TRUE);
	}
	{
		size_t k;

		for (k = 0; k < j; k++) mem_img[CHN_MASK][k] = map[k] ^ 255; /* The mask protects the rest */
	}
	free(map);
	channel_dis[CHN_MASK] = FALSE;
	if (had)
	{
		/* The blur reads the previous undo frame, which holds the old channel:
		 * the new content has to be committed first, as a step of its own */
		mem_undo_prepare();
		if (undo_next_core(UC_CREATE, mem_width, mem_height, mem_img_bpp,
			CMASK_FOR(CHN_MASK)))
		{
			memory_errors(1);
			return (TRUE);
		}
	}
	mem_channel = CHN_MASK;
	mem_gauss(dt->r * 0.01, dt->r * 0.01, FALSE);
	mem_channel = save;
	mem_undo_prepare();
	update_stuff(had ? UPD_ALL : UPD_ADDCH);
	return (TRUE);
}

#define WBbase softsel_dd
static void *softsel_code[] = {
	VBOXPS,
	BORDER(SPIN, 0),
	MLABEL(_("Radius")),
	FSPIN(r, 0, 20000),
	WDONE, RET
};
#undef WBbase

void pressed_sel_soften(void)
{
	softsel_dd tdata = { { _("Soften Selection"), softsel_code,
		FW_FN(do_soften_sel) }, 500 };
	unsigned char *map = sel_new_map();

	if (!map)
	{
		alert_box(_("Information"), _("There is no selection to soften."), NULL);
		return;
	}
	free(map);
	if (!sel_channel_asks()) return;
	run_create_(filterwindow_code, &tdata, sizeof(tdata), script_cmds);
}

void pressed_inv(int what)
{
	spot_undo(UNDO_INV);

	if (what == FILT_INVERT) mem_invert();
	else mem_normalize();

	effect_sel_restore();	/* Only the selection changes */
	mem_undo_prepare();
	update_stuff(UPD_COL);
}

/* Automatic contrast / colour balance / gamma / saturation (aaRGB engine
 * from aaphoto). Works on RGB images only; analyses and modifies the
 * marquee rectangle if there is one, else the whole image. Pixels covered
 * by masks / protected colours are left as they were. */
/* Auto-adjust (aaRGB): analysis and correction always cover the whole
 * image - any selection is ignored, so the result does not depend on it.
 * Mask channel and colour protection are still honoured. */
static void autoadjust_core(void *p)
{
	unsigned char *img, *old, *prot;
	int x, y, k, w = mem_width, h = mem_height, any = FALSE;
	size_t sz = (size_t)w * h;

	if (mem_img_bpp != 3) return;

	prot = calloc(sz, 1);
	old = malloc(sz * 3);
	if (!prot || !old)
	{
		free(prot);
		free(old);
		memory_errors(1);
		return;
	}

	// Protection must be read before the image changes (colour protection)
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			if ((prot[y * w + x] = pixel_protected(x, y))) any = TRUE;

	// Undo first: it may hand out a new buffer for the image, so only
	// take the image pointer afterwards
	spot_undo(UNDO_COL);
	img = mem_img[CHN_IMAGE];
	memcpy(old, img, sz * 3);

	autoadjust_rgb(img, w, h, 0, 0, w - 1, h - 1, FALSE);

	// Give back whatever the masks / protected colours do not allow to change
	if (any) for (y = 0; y < h; y++)
	{
		for (x = 0; x < w; x++)
		{
			int p = prot[y * w + x];
			unsigned char *d = img + (y * w + x) * 3;
			unsigned char *o = old + (y * w + x) * 3;

			if (!p) continue;
			for (k = 0; k < 3; k++)
				d[k] = p == 255 ? o[k] :
					(o[k] * p + d[k] * (255 - p) + 127) / 255;
		}
	}
	free(prot);
	free(old);

	mem_undo_prepare();
}

static int do_autoadjust(filterwindow_dd *dt, void **wdata)
{
	run_query(wdata);
	layers_batch_run(autoadjust_core, NULL, batch_all, BATCH_RGB | BATCH_NOCH);
	return (TRUE);
}

#define WBbase filterwindow_dd
static void *autoadjust_code[] = {
	VBOXPS,
	MLABEL(_("Auto-Adjust (aaRGB)")),
	WDONE, RET
};
#undef WBbase

void pressed_autoadjust()
{
	static filterwindow_dd tdata = {
		_("Auto-Adjust (aaRGB)"), autoadjust_code, FW_FN(do_autoadjust) };

	/* With layers, offer to correct all the selected ones together */
	if ((layers_total > 0) && !script_cmds)
	{
		batch_dialog_begin(), batch_mask_hide();
		run_create_(filterwindow_code, &tdata, sizeof(tdata), script_cmds);
		batch_dialog_end();
		return;
	}
	autoadjust_core(NULL);
	update_stuff(UPD_IMG);
}

static int map_from, map_to;

typedef struct {
	int noclip, preview;
	void **pbutton;
} map_dd;

int map_preview;

static void map_prep()
{
	mem_prepare_map(map_pv_table, map_from + MAP_GRAD);
	map_pv_what = map_to;
}

static void map_changed(map_dd *dt, void **wdata, int what, void **where)
{
	run_query(wdata);
	map_prep();
	if (map_preview) update_stuff(UPD_RENDER);
}

static void map_evt(map_dd *dt, void **wdata, int what, void **where)
{
	int update = 0;

	if (what == op_EVT_CHANGE) // Toggle preview
	{
		cmd_read(where, dt);
		if (dt->preview ^ !map_preview) return; // Nothing to do
		map_preview = dt->preview;
		if (map_preview) map_prep();
		update_stuff(UPD_RENDER);
		return;
	}

	/* First, disable preview */
	if (map_preview) update = UPD_RENDER;
	map_preview = FALSE;

	if (what == op_EVT_OK)
	{
		unsigned char map[768];

		run_query(wdata);
		spot_undo(UNDO_FILT);
		mem_prepare_map(map, map_from + MAP_GRAD);
		mem_remap_rgb(map, map_to);
		effect_sel_restore();	/* Only the selection changes */
		mem_undo_prepare();
		update |= UPD_IMG;
	}

	run_destroy(wdata); // Finished
	update_stuff(update);
}

static char *map_from_txt[3] = { _("Gradient"), _("Palette"), _("Clipboard") };
static char *map_to_txt[4] = { _("Value"), _("Red"), _("Green"), _("Blue") };

#define WBbase map_dd
static void *map_code[] = {
	WINDOWm(_("Map")), DEFW(300),
	TABLE2(2),
	TLABEL(_("From ")),
	UNLESS(noclip), TLOPTve(map_from_txt, 3, map_from, map_changed, 1, 0),
	IF(noclip), TLOPTve(map_from_txt, 2, map_from, map_changed, 1, 0),
		ALTNAME(""), // default
	TOPTve(_("To "), map_to_txt, 4, map_to, map_changed),
	WDONE,
	HSEP,
	EQBOX,
	CANCELBTN(_("Cancel"), map_evt),
	REF(pbutton), TOGGLE(_("Preview"), preview, map_evt),
	OKBTN(_("Apply"), map_evt),
	WSHOW
};
#undef WBbase

void pressed_map()
{
	map_dd tdata;

	memset(&tdata, 0, sizeof(tdata));
	tdata.noclip = !mem_clipboard;
	if (tdata.noclip && (map_from > 1)) map_from = 0;
	if (!script_cmds && (mem_img_bpp == 3))
	{
		tdata.preview = TRUE;
		map_prep();
		map_preview = TRUE;
	}
	run_create_(map_code, &tdata, sizeof(tdata), script_cmds);
	if (map_preview) update_stuff(UPD_RENDER);
}

static int edge_mode;

static void edge_core(void *p)
{
	static const unsigned char fxmap[] = { FX_EDGE, FX_SOBEL, FX_PREWITT,
		FX_KIRSCH, FX_GRADIENT, FX_ROBERTS, FX_LAPLACE, FX_MORPHEDGE };

	spot_undo(UNDO_FILT);
	do_effect(fxmap[edge_mode], 0);
	effect_sel_restore();	/* Only the selection changes */
	mem_undo_prepare();
}

static int do_edge(filterwindow_dd *dt, void **wdata)
{
	run_query(wdata);
	layers_batch_run(edge_core, NULL, batch_all, BATCH_RGB);

	return TRUE;
}

static char *fnames_txt[] = { _("MT"), _("Sobel"), _("Prewitt"), _("Kirsch"),
	_("Gradient"), _("Roberts"), _("Laplace"), _("Morphological"), NULL };

#define WBbase filterwindow_dd
static void *edge_code[] = {
	BORDER(RPACK, 0),
	RPACKv(fnames_txt, 0, 4, edge_mode), RET
};
#undef WBbase

void pressed_edge_detect()
{
	static filterwindow_dd tdata = {
		_("Edge Detect"), edge_code, FW_FN(do_edge) };
	batch_dialog_begin(), batch_mask_hide();
	run_create_(filterwindow_code, &tdata, sizeof(tdata), script_cmds);
	batch_dialog_end();
}

typedef struct {
	spin1_dd s1;
	int fx;
} spin1f_dd;

static void fx_core(void *p)
{
	spin1f_dd *dt = p;

	spot_undo(UNDO_FILT);
	do_effect(dt->fx, dt->s1.n[0]);
	effect_sel_restore();	/* Only the selection changes */
	mem_undo_prepare();
}

static int do_fx(spin1f_dd *dt, void **wdata)
{
	run_query(wdata);
	layers_batch_run(fx_core, dt, batch_all, BATCH_RGB);

	return TRUE;
}

void pressed_sharpen()
{
	static spin1f_dd tdata = { {
		{ _("Edge Sharpen"), spin1_code, FW_FN(do_fx) },
		{ 50, 1, 100 } }, FX_SHARPEN };
	batch_dialog_begin(), batch_mask_hide();
	run_create_(filterwindow_code, &tdata, sizeof(tdata), script_cmds);
	batch_dialog_end();
}

void pressed_soften()
{
	static spin1f_dd tdata = { {
		{ _("Edge Soften"), spin1_code, FW_FN(do_fx) },
		{ 50, 1, 100 } }, FX_SOFTEN };
	batch_dialog_begin(), batch_mask_hide();
	run_create_(filterwindow_code, &tdata, sizeof(tdata), script_cmds);
	batch_dialog_end();
}

void pressed_fx(int what)
{
	spot_undo(UNDO_FILT);
	do_effect(what, 0);
	effect_sel_restore();	/* Only the selection changes */
	mem_undo_prepare();
	update_stuff(UPD_IMG);
}

typedef struct {
	filterwindow_dd fw;
	int rgb;
	int x, y, xy, gamma;
	void **yspin;
} gauss_dd;

static void gauss_core(void *p)
{
	gauss_dd *dt = p;
	int radiusX, radiusY, gcor = FALSE;

	if (mem_channel == CHN_IMAGE) gcor = dt->gamma;

	radiusX = radiusY = dt->x;
	if (dt->xy) radiusY = dt->y;

	spot_undo(UNDO_DRAW);
	mem_gauss(radiusX * 0.01, radiusY * 0.01, gcor);
	effect_sel_restore();	/* Only the selection changes */
	mem_undo_prepare();
}

static int do_gauss(gauss_dd *dt, void **wdata)
{
	run_query(wdata);
	layers_batch_run(gauss_core, dt, batch_all, BATCH_RGB);

	return TRUE;
}

static void gauss_xy_click(gauss_dd *dt, void **wdata, int what, void **where)
{
	cmd_read(where, dt);
	cmd_sensitive(dt->yspin, dt->xy);
}

#define WBbase gauss_dd
static void *gauss_code[] = {
	VBOXPS,
	BORDER(SPIN, 0),
	FSPIN(x, 0, 20000), ALTNAME("X"),
	REF(yspin), FSPIN(y, 0, 20000), INSENS, OPNAME("Y"),
	CHECK(_("Different X/Y"), xy), EVENT(CHANGE, gauss_xy_click),
	IF(rgb), CHECK(_("Gamma corrected"), gamma),
	WDONE, RET
};
#undef WBbase

void pressed_gauss()
{
	gauss_dd tdata = {
		{ _("Gaussian Blur"), gauss_code, FW_FN(do_gauss) },
		mem_channel == CHN_IMAGE, 100, 100, FALSE, use_gamma };
	batch_dialog_begin(), batch_mask_hide();
	run_create_(filterwindow_code, &tdata, sizeof(tdata), script_cmds);
	batch_dialog_end();
}

typedef struct {
	filterwindow_dd fw;
	int rgb;
	int radius, amount, threshold, gamma;
} unsharp_dd;

static void unsharp_core(void *p)
{
	unsharp_dd *dt = p;

	// !!! No RGBA mode for now, so UNDO_DRAW isn't needed
	spot_undo(UNDO_FILT);
	mem_unsharp(dt->radius * 0.01, dt->amount * 0.01, dt->threshold,
		(mem_channel == CHN_IMAGE) && dt->gamma);
	effect_sel_restore();	/* Only the selection changes */
	mem_undo_prepare();
}

static int do_unsharp(unsharp_dd *dt, void **wdata)
{
	run_query(wdata);
	layers_batch_run(unsharp_core, dt, batch_all, BATCH_RGB);

	return TRUE;
}

#define WBbase unsharp_dd
static void *unsharp_code[] = {
	VBOXPS,
	BORDER(TABLE, 0),
	TABLE2(3), OPNAME0,
	TFSPIN(_("Radius"), radius, 0, 20000),
	TFSPIN(_("Amount"), amount, 0, 1000),
	TSPIN(_("Threshold "), threshold, 0, 255),
	WDONE,
	IF(rgb), CHECK(_("Gamma corrected"), gamma),
	WDONE, RET
};
#undef WBbase

void pressed_unsharp()
{
	unsharp_dd tdata = {
		{ _("Unsharp Mask"), unsharp_code, FW_FN(do_unsharp) },
		mem_channel == CHN_IMAGE, 500, 50, 0, use_gamma };
	batch_dialog_begin(), batch_mask_hide();
	run_create_(filterwindow_code, &tdata, sizeof(tdata), script_cmds);
	batch_dialog_end();
}

typedef struct {
	filterwindow_dd fw;
	int rgb;
	int outer, inner, norm, gamma;
} dog_dd;

static void dog_core(void *p)
{
	dog_dd *dt = p;

	spot_undo(UNDO_FILT);
	mem_dog(dt->outer * 0.01, dt->inner * 0.01, dt->norm,
		(mem_channel == CHN_IMAGE) && dt->gamma);
	effect_sel_restore();	/* Only the selection changes */
	mem_undo_prepare();
}

static int do_dog(dog_dd *dt, void **wdata)
{
	run_query(wdata);
	if (dt->outer <= dt->inner) return (FALSE); /* Invalid parameters */

	layers_batch_run(dog_core, dt, batch_all, BATCH_RGB);

	return TRUE;
}

#define WBbase dog_dd
static void *dog_code[] = {
	VBOXPS,
	BORDER(TABLE, 0),
	TABLE2(2), OPNAME0,
	TFSPIN(_("Outer radius"), outer, 0, 20000),
	TFSPIN(_("Inner radius"), inner, 0, 20000),
	WDONE,
	CHECK(_("Normalize"), norm),
	IF(rgb), CHECK(_("Gamma corrected"), gamma),
	WDONE, RET
};
#undef WBbase

void pressed_dog()
{
	dog_dd tdata = {
		{ _("Difference of Gaussians"), dog_code, FW_FN(do_dog) },
		mem_channel == CHN_IMAGE, 300, 100, TRUE, use_gamma };
	batch_dialog_begin(), batch_mask_hide();
	run_create_(filterwindow_code, &tdata, sizeof(tdata), script_cmds);
	batch_dialog_end();
}

typedef struct {
	filterwindow_dd fw;
	int r, detail, gamma;
} kuw_dd;

static void kuwahara_core(void *p)
{
	kuw_dd *dt = p;

	spot_undo(UNDO_COL); // Always processes RGB image channel
	mem_kuwahara(dt->r, dt->gamma, dt->detail);
	effect_sel_restore();	/* Only the selection changes */
	mem_undo_prepare();
}

static int do_kuwahara(kuw_dd *dt, void **wdata)
{
	run_query(wdata);
	layers_batch_run(kuwahara_core, dt, batch_all, BATCH_RGB | BATCH_NOCH);

	return (TRUE);
}

#define WBbase kuw_dd
static void *kuw_code[] = {
	VBOXPS,
	BORDER(SPIN, 0),
	SPIN(r, 1, 127),
	CHECK(_("Protect details"), detail),
	CHECK(_("Gamma corrected"), gamma),
	WDONE, RET
};
#undef WBbase

void pressed_kuwahara()
{
	kuw_dd tdata = {
		{ _("Kuwahara-Nagao Blur"), kuw_code, FW_FN(do_kuwahara) },
		1, FALSE, use_gamma };
	batch_dialog_begin(), batch_mask_hide();
	run_create_(filterwindow_code, &tdata, sizeof(tdata), script_cmds);
	batch_dialog_end();
}

static void convert_rgb_core(void *p)
{
	unsigned char *old_img = mem_img[CHN_IMAGE];
	int res = undo_next_core(UC_NOCOPY, mem_width, mem_height, 3, CMASK_IMAGE);
	if (res) memory_errors(res);
	else
	{
		do_convert_rgb(0, 1, mem_width * mem_height, mem_img[CHN_IMAGE],
			old_img, mem_pal);
	}
}

static int do_convert_rgb_layers(filterwindow_dd *dt, void **wdata)
{
	run_query(wdata);
	layers_batch_run(convert_rgb_core, NULL, batch_all,
		BATCH_IDX | BATCH_NOCH | BATCH_QUIET);
	update_stuff(UPD_2RGB);
	return (TRUE);
}

#define WBbase filterwindow_dd
static void *convert_rgb_code[] = {
	VBOXPS,
	MLABEL(_("Convert to RGB")),
	WDONE, RET
};
#undef WBbase

void pressed_convert_rgb()
{
	static filterwindow_dd tdata = {
		_("Convert To RGB"), convert_rgb_code, FW_FN(do_convert_rgb_layers) };

	/* With layers, offer to convert the selected ones together */
	if ((layers_total > 0) && !script_cmds)
	{
		batch_dialog_begin_sel();
		run_create_(filterwindow_code, &tdata, sizeof(tdata), script_cmds);
		batch_dialog_end();
		return;
	}
	convert_rgb_core(NULL);
	update_stuff(UPD_2RGB);
}

void pressed_greyscale(int mode)
{
	spot_undo(UNDO_COL);

	mem_greyscale(mode);
	effect_sel_restore();	/* Only the selection changes */
	mem_undo_prepare();

	update_stuff(UPD_COL);
}

void pressed_rotate_image(int dir)
{
	int i = mem_image_rot(dir);
	if (i) memory_errors(i);
	else update_stuff(UPD_GEOM);
}

void pressed_rotate_sel(int dir)
{
	if (mem_sel_rot(dir)) memory_errors(1);
	else update_stuff(UPD_CGEOM);
}

/* One degree at a time for the pasted clipboard (text...): quick keys. The
 * turns add up on the clipboard as it was before the first one, so the
 * picture is not blurred more and more, and going back is exact */
static unsigned char *rc_orig[NUM_CHANNELS];	/* Copy of the clipboard before the first turn */
static int rc_w, rc_h, rc_bpp, rc_cmask, rc_total;	/* Its size, and the total turn (1/100 degree) */
static unsigned char *rc_ptr;			/* The clipboard our last turn made */
static int rc_cw, rc_ch;				/* Size of the clipboard our last turn made */
static int rc_gen;				/* Its generation number */
static unsigned rc_sum;				/* Its checksum: any other change forgets the turns */

static unsigned rc_checksum(void)
{
	unsigned h = 2166136261u;
	int i, k, n;

	for (i = 0; i < NUM_CHANNELS; i++)
	{
		if (!mem_clip.img[i]) continue;
		n = mem_clip_w * mem_clip_h * (i == CHN_IMAGE ? mem_clip_bpp : 1);
		for (k = 0; k < n; k++) h = (h ^ mem_clip.img[i][k]) * 16777619u;
	}
	return (h);
}

static void rc_forget(void)
{
	int i;

	for (i = 0; i < NUM_CHANNELS; i++) { free(rc_orig[i]); rc_orig[i] = NULL; }
	rc_ptr = NULL;
	rc_total = 0;
}

static int rc_chan_size(int i) { return (rc_w * rc_h * (i == CHN_IMAGE ? rc_bpp : 1)); }

void pressed_rotate_clip_deg(int back)
{
	int i, j;

	if (!mem_clipboard || (marq_status < MARQUEE_PASTE)) return;
	if (!rc_ptr || (mem_clipboard != rc_ptr) || (rc_gen != mem_clip_gen) ||
		(rc_cw != mem_clip_w) || (rc_ch != mem_clip_h) || (rc_bpp != mem_clip_bpp) ||
		(rc_sum != rc_checksum()))	/* Another clipboard, or changed: start again from it */
	{
		rc_forget();
		rc_w = mem_clip_w;
		rc_h = mem_clip_h;
		rc_bpp = mem_clip_bpp;
		rc_cmask = cmask_from(mem_clip.img);
		for (i = 0; i < NUM_CHANNELS; i++)
		{
			if (!mem_clip.img[i]) continue;
			rc_orig[i] = malloc(rc_chan_size(i));
			if (!rc_orig[i]) { rc_forget(); memory_errors(1); return; }
			memcpy(rc_orig[i], mem_clip.img[i], rc_chan_size(i));
		}
	}
	rc_total += back ? -100 : 100;
	rc_total %= 36000;

	/* Back to the original, then one turn of the total */
	if (mem_clip_new(rc_w, rc_h, rc_bpp, rc_cmask, NULL)) { rc_forget(); memory_errors(1); return; }
	for (i = 0; i < NUM_CHANNELS; i++)
		if (rc_orig[i] && mem_clip.img[i]) memcpy(mem_clip.img[i], rc_orig[i], rc_chan_size(i));
	j = 0;
	if (rc_total)
		j = mem_rotate_free(rc_total * 0.01, rc_bpp == 3, rc_bpp == 3 ? use_gamma : 0, TRUE);
	if (j) { rc_forget(); memory_errors(j); return; }
	rc_ptr = mem_clipboard;
	rc_gen = mem_clip_gen;
	rc_cw = mem_clip_w;
	rc_ch = mem_clip_h;
	rc_sum = rc_checksum();
	update_stuff(UPD_CGEOM);
}

/* ---- Free rotation, with a live preview ----------------------------------
 * The preview is a small copy of the image, turned with the same formula as
 * the real rotation (mem_rotate_free_real), so what is shown is what comes */

#define RP_W 440
#define RP_H 440
#define RP_SRC 310
#define RP_GRID 20		/* Grid lines each way */		/* The small copy fits in a square of this size */

typedef struct {
	char *wname;
	int ang;		/* In hundredths of a degree */
	int ang2, skew;		/* Skew: the vertical angle; 0 = rotation, 1 = skew */
	int rgb, smooth, gamma, grid, alpha;
	int iso;		/* Skew: isometric preset in use, 1..4, 0 = none */
	int clip;		/* Rotation of the pasted clipboard (text, pasted image) */
	void **view, **spin, **bt[9], **spin2, **bt2[7], **bt3[4];
	int sw, sh;
	unsigned char src[RP_SRC * RP_SRC * 3], sa[RP_SRC * RP_SRC];
	unsigned char pv[RP_W * RP_H * 3];
} rot_dd;

static const int rot_steps[9] = { -9000, -500, -100, -10, 0, 10, 100, 500, 9000 };

/* The small copy of the image */
/* A small copy of the image now in memory (RGB, and its alpha), fitting in a
 * square of MAXSZ pixels; its size is returned in SW, SH */
void geo_thumb(unsigned char *src, unsigned char *sa, int maxsz, int *swp, int *shp)
{
	int i, j, w = mem_width, h = mem_height, sw, sh;
	unsigned char *img = mem_img[CHN_IMAGE];

	if (w >= h) sw = w < maxsz ? w : maxsz , sh = (int)((double)h * sw / w + 0.5);
	else sh = h < maxsz ? h : maxsz , sw = (int)((double)w * sh / h + 0.5);
	if (sw < 1) sw = 1;
	if (sh < 1) sh = 1;
	*swp = sw;
	*shp = sh;
	for (j = 0; j < sh; j++)
	{
		int y = (int)((j + 0.5) * h / sh);

		if (y >= h) y = h - 1;
		for (i = 0; i < sw; i++)
		{
			int x = (int)((i + 0.5) * w / sw);
			unsigned char *d = src + (j * sw + i) * 3;

			if (x >= w) x = w - 1;
			sa[j * sw + i] = mem_img[CHN_ALPHA] && !channel_dis[CHN_ALPHA] ?
				mem_img[CHN_ALPHA][y * w + x] : 255;
			if (mem_img_bpp == 3) memcpy(d, img + (y * w + x) * 3, 3);
			else
			{
				png_color *c = mem_pal + img[y * w + x];

				d[0] = c->red;
				d[1] = c->green;
				d[2] = c->blue;
			}
		}
	}
}

/* Where the image goes in a W x H preview: fitted, centred, aspect kept */
void geo_fit(int W, int H, int *sw, int *sh, int *ox, int *oy)
{
	int w = mem_width, h = mem_height, a, b;

	if ((double)w * H >= (double)h * W) a = W , b = (int)((double)h * W / w + 0.5);
	else b = H , a = (int)((double)w * H / h + 0.5);
	if (a < 1) a = 1;
	if (b < 1) b = 1;
	*sw = a; *sh = b;
	*ox = (W - a) / 2; *oy = (H - b) / 2;
}

/* Grey chequerboard to fill a preview with */
void geo_checker(unsigned char *pv, int W, int H)
{
	int x, y;

	for (y = 0; y < H; y++) for (x = 0; x < W; x++)
		memset(pv + (y * W + x) * 3, ((x ^ y) & 8) ? 150 : 170, 3);
}

/* The colour at (FX, FY) of such a small copy, bilinear, over a grey BG
 * where it is transparent; D gets 3 bytes. FX and FY must be in the copy */
void geo_sample(const unsigned char *src, const unsigned char *a, int sw, int sh,
	double fx, double fy, double bg, unsigned char *d)
{
	int ox = (int)floor(fx), oy = (int)floor(fy), k;
	double kx = fx - ox, ky = fy - oy, al;
	int x1 = ox < 0 ? 0 : ox, y1 = oy < 0 ? 0 : oy;
	int x2 = ox + 1 >= sw ? sw - 1 : ox + 1;
	int y2 = oy + 1 >= sh ? sh - 1 : oy + 1;
	const unsigned char *p1 = src + (y1 * sw + x1) * 3, *p2 = src + (y1 * sw + x2) * 3,
		*p3 = src + (y2 * sw + x1) * 3, *p4 = src + (y2 * sw + x2) * 3;

	if (ox < 0) kx = 1;
	if (oy < 0) ky = 1;
	al = ((a[y1 * sw + x1] * (1 - kx) + a[y1 * sw + x2] * kx) * (1 - ky) +
		(a[y2 * sw + x1] * (1 - kx) + a[y2 * sw + x2] * kx) * ky) / 255.0;
	for (k = 0; k < 3; k++)
		d[k] = (unsigned char)(((p1[k] * (1 - kx) + p2[k] * kx) * (1 - ky) +
			(p3[k] * (1 - kx) + p4[k] * kx) * ky) * al + bg * (1 - al) + 0.5);
}

/* The same small copy, of the clipboard being pasted */
static void clip_thumb(unsigned char *src, unsigned char *sa, int maxsz, int *swp, int *shp)
{
	int i, j, w = mem_clip_w, h = mem_clip.height, sw, sh;
	unsigned char *img = mem_clipboard;

	if (w >= h) sw = w < maxsz ? w : maxsz , sh = (int)((double)h * sw / w + 0.5);
	else sh = h < maxsz ? h : maxsz , sw = (int)((double)w * sh / h + 0.5);
	if (sw < 1) sw = 1;
	if (sh < 1) sh = 1;
	*swp = sw;
	*shp = sh;
	for (j = 0; j < sh; j++)
	{
		int y = (int)((j + 0.5) * h / sh);

		if (y >= h) y = h - 1;
		for (i = 0; i < sw; i++)
		{
			int x = (int)((i + 0.5) * w / sw), a = 255;
			unsigned char *d = src + (j * sw + i) * 3;

			if (x >= w) x = w - 1;
			if (mem_clip_alpha) a = mem_clip_alpha[y * w + x];
			if (mem_clip_mask) a = a * mem_clip_mask[y * w + x] / 255;
			sa[j * sw + i] = a;
			if (mem_clip_bpp == 3) memcpy(d, img + (y * w + x) * 3, 3);
			else
			{
				png_color *c = mem_pal + img[y * w + x];

				d[0] = c->red;
				d[1] = c->green;
				d[2] = c->blue;
			}
		}
	}
}

static void rot_make_src(rot_dd *dt)
{
	if (dt->clip) clip_thumb(dt->src, dt->sa, RP_SRC, &dt->sw, &dt->sh);
	else geo_thumb(dt->src, dt->sa, RP_SRC, &dt->sw, &dt->sh);
}

/* Where a pixel of the preview comes from in the small copy of the image:
 * the same mapping as the real rotation, or as the real skew (X, Y are
 * relative to the centre of the preview, K is the zoom of the preview) */
static void rot_source(rot_dd *dt, double X, double Y, double *fx, double *fy)
{
	double cxs = (dt->sw - 1) / 2.0, cys = (dt->sh - 1) / 2.0;

	if (!dt->skew)
	{
		double a = dt->ang * 0.01 * (M_PI / 180.0), ca = cos(a), sa = sin(a);

		*fx = X * ca + Y * sa + cxs;
		*fy = -X * sa + Y * ca + cys;
	}
	else
	{
		double xs = tan(dt->ang * 0.01 * (M_PI / 180.0));
		double ys = tan(dt->ang2 * 0.01 * (M_PI / 180.0));

		*fx = X * (1.0 + xs * ys) - Y * xs + cxs;
		*fy = Y - X * ys + cys;
	}
}

/* The zoom that fits the skewed copy in the preview */
static double rot_zoom(rot_dd *dt)
{
	double xs, ys, hx = 0, hy = 0, k;
	int i;

	if (!dt->skew) return (1.0);
	xs = tan(dt->ang * 0.01 * (M_PI / 180.0));
	ys = tan(dt->ang2 * 0.01 * (M_PI / 180.0));
	for (i = 0; i < 4; i++)
	{
		double x = (i & 1 ? 0.5 : -0.5) * dt->sw, y = (i & 2 ? 0.5 : -0.5) * dt->sh;
		double X = x + y * xs, Y = y + X * ys;

		if (fabs(X) > hx) hx = fabs(X);
		if (fabs(Y) > hy) hy = fabs(Y);
	}
	k = 1.0;
	if (hx > RP_W * 0.48) k = RP_W * 0.48 / hx;
	if (hy > RP_H * 0.48) k = k < RP_H * 0.48 / hy ? k : RP_H * 0.48 / hy;
	return (k);
}

static void rot_render(rot_dd *dt)
{
	double cxd = (RP_W - 1) / 2.0, cyd = (RP_H - 1) / 2.0, zoom = rot_zoom(dt);
	int x, y, k;

	for (y = 0; y < RP_H; y++)
	{
		unsigned char *d = dt->pv + y * RP_W * 3;

		for (x = 0; x < RP_W; x++, d += 3)
		{
			double fx, fy;
			int ox, oy;

			rot_source(dt, (x - cxd) / zoom, (y - cyd) / zoom, &fx, &fy);
			ox = (int)floor(fx);
			oy = (int)floor(fy);

			if ((fx < -0.5) || (fy < -0.5) || (fx > dt->sw - 0.5) ||
				(fy > dt->sh - 0.5))
			{
				d[0] = d[1] = d[2] = ((x ^ y) & 8) ? 100 : 112;	/* Outside */
				continue;
			}
			{
				double kx = fx - ox, ky = fy - oy;
				int x1 = ox < 0 ? 0 : ox, y1 = oy < 0 ? 0 : oy;
				int x2 = ox + 1 >= dt->sw ? dt->sw - 1 : ox + 1;
				int y2 = oy + 1 >= dt->sh ? dt->sh - 1 : oy + 1;
				unsigned char *p1 = dt->src + (y1 * dt->sw + x1) * 3,
					*p2 = dt->src + (y1 * dt->sw + x2) * 3,
					*p3 = dt->src + (y2 * dt->sw + x1) * 3,
					*p4 = dt->src + (y2 * dt->sw + x2) * 3;
				unsigned char *a = dt->sa;
				double al, bg = ((x ^ y) & 8) ? 100 : 112;

				if (ox < 0) kx = 1;
				if (oy < 0) ky = 1;
				al = ((a[y1 * dt->sw + x1] * (1 - kx) + a[y1 * dt->sw + x2] * kx) * (1 - ky) +
					(a[y2 * dt->sw + x1] * (1 - kx) + a[y2 * dt->sw + x2] * kx) * ky) / 255.0;
				for (k = 0; k < 3; k++)
					d[k] = (unsigned char)(((p1[k] * (1 - kx) + p2[k] * kx) * (1 - ky) +
						(p3[k] * (1 - kx) + p4[k] * kx) * ky) * al + bg * (1 - al) + 0.5);
			}
		}
	}
	if (dt->grid)	/* A light grid, to judge horizontals and verticals */
	{
		for (k = 1; k < RP_GRID; k++)
		{
			int c = k * RP_W / RP_GRID, r = k * RP_H / RP_GRID;

			for (y = 0; y < RP_H; y++)
			{
				unsigned char *d = dt->pv + (y * RP_W + c) * 3;

				d[0] = (d[0] * 3 + 255) / 4; d[1] = (d[1] * 3 + 255) / 4; d[2] = (d[2] * 3 + 255) / 4;
			}
			for (x = 0; x < RP_W; x++)
			{
				unsigned char *d = dt->pv + (r * RP_W + x) * 3;

				d[0] = (d[0] * 3 + 255) / 4; d[1] = (d[1] * 3 + 255) / 4; d[2] = (d[2] * 3 + 255) / 4;
			}
		}
	}
}

static void rot_changed(rot_dd *dt, void **wdata, int what, void **where)
{
	cmd_read(where, dt);
	rot_render(dt);
	cmd_reset(dt->view, dt);
}

static void rot_step(rot_dd *dt, void **wdata, int what, void **where)
{
	int i, v;

	where = origin_slot(where);
	run_query(wdata);	/* A value typed in but not yet confirmed counts */
	for (i = 0; i < 9; i++) if (where == dt->bt[i]) break;
	if (i >= 9) return;
	if (!rot_steps[i]) v = 0;
	else
	{
		v = dt->ang + rot_steps[i];
		while (v > 18000) v -= 36000;
		while (v < -18000) v += 36000;
	}
	dt->ang = v;
	cmd_set(dt->spin, v);
	rot_render(dt);
	cmd_reset(dt->view, dt);
}

typedef struct {
	double ang;
	int smooth, gamma, alpha, err;
} rot_job;

/* The rotation of the layer now in main memory */
static void rot_core(void *p)
{
	rot_job *job = p;
	int j, ow = mem_width, oh = mem_height;

	if (job->err) return;
	/* The corners left empty by the turn become transparent: an alpha channel
	 * (all opaque) is made first when the layer has none */
	if (job->alpha && !mem_img[CHN_ALPHA])
	{
		if ((j = undo_next_core(UC_CREATE, mem_width, mem_height, mem_img_bpp,
			CMASK_FOR(CHN_ALPHA)))) { job->err = j; return; }
		memset(mem_img[CHN_ALPHA], 255, mem_width * mem_height);
		mem_undo_prepare();
		update_stuff(UPD_ADDCH);
	}
	j = mem_rotate_free(job->ang, mem_img_bpp == 3 ? job->smooth : 0,
		mem_img_bpp == 3 ? job->gamma : 0, FALSE);
	if (j) { job->err = j; return; }
	/* A layer other than the background turns around its own centre */
	if ((layers_total > 0) && (layer_selected > 0))
	{
		layer_table[layer_selected].x += (ow - mem_width) / 2;
		layer_table[layer_selected].y += (oh - mem_height) / 2;
	}
}

static void rot_apply(rot_dd *dt, void **wdata, int what, void **where)
{
	rot_job job;
	int ang, all, clip;

	run_query(wdata);
	ang = dt->ang;
	all = batch_all;
	clip = dt->clip;
	job.ang = ang * 0.01;
	job.smooth = dt->smooth;
	job.gamma = dt->gamma;
	job.alpha = dt->alpha;
	job.err = 0;
	run_destroy(wdata);
	batch_dialog_end();

	if (!ang) return;	/* Nothing to turn */
	if (clip)	/* The pasted clipboard, before it is put down */
	{
		int j = mem_rotate_free(job.ang, mem_clip_bpp == 3 ? job.smooth : 0,
			mem_clip_bpp == 3 ? job.gamma : 0, TRUE);

		if (j == -5) alert_box(_("Error"), _("The image is too large for this rotation."), NULL);
		else if (j) memory_errors(j);
		update_stuff(UPD_CGEOM);
		return;
	}
	layers_batch_run(rot_core, &job, all, BATCH_NOCH);
	if (job.err == -5) alert_box(_("Error"),
		_("The image is too large for this rotation."), NULL);
	else if (job.err) memory_errors(job.err);
	update_stuff(UPD_GEOM);
}

#define WBbase rot_dd
static void *rot_code[] = {
	WINDOWpm(wname), // modal
	XVBOXB,
	REF(view), RGBIMAGEP(pv, RP_W, RP_H),
	HBOX,
	MLABEL(_("Angle (degrees)")),
	REF(spin), FSPIN(ang, -18000, 18000), EVENT(CHANGE, rot_changed),
	WDONE,
	HBOX,
	REF(bt[0]), BUTTON("-90", rot_step),
	REF(bt[1]), BUTTON("-5", rot_step),
	REF(bt[2]), BUTTON("-1", rot_step),
	REF(bt[3]), BUTTON("-0.1", rot_step),
	REF(bt[4]), BUTTON("0", rot_step),
	REF(bt[5]), BUTTON("+0.1", rot_step),
	REF(bt[6]), BUTTON("+1", rot_step),
	REF(bt[7]), BUTTON("+5", rot_step),
	REF(bt[8]), BUTTON("+90", rot_step),
	WDONE,
	TABLE2(2),
	TLCHECK(_("Grid"), grid, 0, 0), EVENT(CHANGE, rot_changed),
	TLCHECK(_("Transparent corners (alpha channel)"), alpha, 1, 0),
	IFx(rgb, 1),
		TLCHECK(_("Gamma corrected"), gamma, 0, 1),
		TLCHECK(_("Smooth"), smooth, 1, 1),
	ENDIF(1),
	WDONE,
	IFv(batch_show), CHECKv(_("All visible layers"), batch_all),
	IFv(batch_sel), CHECKv(_("Selected layers"), batch_all),
	HSEP,
	OKBOX(_("Apply"), rot_apply, _("Cancel"), NULL),
	WSHOW
};
#undef WBbase

void pressed_rotate_free()
{
	static rot_dd tdata;

	memset(&tdata, 0, sizeof(tdata));
	tdata.wname = _("Free Rotate");
	tdata.rgb = mem_img_bpp == 3;
	tdata.smooth = TRUE;
	tdata.gamma = use_gamma;
	tdata.grid = TRUE;
	tdata.alpha = TRUE;
	/* While a paste is under way (text, clipboard), the turn is for it */
	tdata.clip = mem_clipboard && (marq_status >= MARQUEE_PASTE);
	if (tdata.clip) tdata.rgb = mem_clip_bpp == 3;
	rot_make_src(&tdata);
	rot_render(&tdata);
	/* With layers, the turn can be offered to the visible or selected ones */
	if ((layers_total > 0) && !script_cmds && !tdata.clip) batch_dialog_begin();
	run_create_(rot_code, &tdata, sizeof(tdata), script_cmds);
	batch_dialog_end();
}


/* ---- Skew, with the same preview ------------------------------------------ */

static const int skw_steps[7] = { -500, -100, -10, 0, 10, 100, 500 };

/* The four isometric presets: horizontal and vertical angles (hundredths of a
 * degree) that give the same slope as mem_isometrics(): 1 pixel in 2 for the
 * sides, 1 in 1 for the top and bottom. Same order as mem_isometrics() modes */
static const int iso_ang[4][2] = {
	{ 0, -2657 },	/* Left side down */
	{ 0, 2657 },	/* Right side down */
	{ -4500, 0 },	/* Top side right */
	{ 4500, 0 }	/* Bottom side right */
};

typedef struct {
	double xs, ys;
	int smooth, gamma, alpha, err;
	int iso;	/* >= 0: the exact isometric transform, no interpolation */
} skw_job;

static void skw_core(void *p)
{
	skw_job *job = p;
	int j, ow = mem_width, oh = mem_height;

	if (job->err) return;
	if (job->alpha && !mem_img[CHN_ALPHA])
	{
		if ((j = undo_next_core(UC_CREATE, mem_width, mem_height, mem_img_bpp,
			CMASK_FOR(CHN_ALPHA)))) { job->err = j; return; }
		memset(mem_img[CHN_ALPHA], 255, mem_width * mem_height);
		mem_undo_prepare();
		update_stuff(UPD_ADDCH);
	}
	/* Nearest pixel, or the best filter; the isometric presets keep the
	 * pixels crisp */
	if (job->iso >= 0) j = mem_isometrics(job->iso);
	else j = mem_skew(job->xs, job->ys, mem_img_bpp == 3 && job->smooth ? 6 : 0,
		mem_img_bpp == 3 ? job->gamma : 0);
	if (j) { job->err = j; return; }
	if ((layers_total > 0) && (layer_selected > 0))
	{
		layer_table[layer_selected].x += (ow - mem_width) / 2;
		layer_table[layer_selected].y += (oh - mem_height) / 2;
	}
}

static void skw_step(rot_dd *dt, void **wdata, int what, void **where)
{
	int i, v, *val = NULL;
	void **sp = NULL;

	where = origin_slot(where);
	run_query(wdata);	/* A value typed in but not yet confirmed counts */
	for (i = 0; i < 7; i++)
	{
		if (where == dt->bt[i]) val = &dt->ang , sp = dt->spin;
		else if (where == dt->bt2[i]) val = &dt->ang2 , sp = dt->spin2;
		if (val) break;
	}
	if (!val) return;
	v = skw_steps[i] ? *val + skw_steps[i] : 0;
	if (v > 8999) v = 8999;
	if (v < -8999) v = -8999;
	*val = v;
	cmd_set(sp, v);
	rot_render(dt);
	cmd_reset(dt->view, dt);
}

static void skw_iso(rot_dd *dt, void **wdata, int what, void **where)
{
	int i;

	where = origin_slot(where);
	run_query(wdata);
	for (i = 0; i < 4; i++) if (where == dt->bt3[i]) break;
	if (i >= 4) return;
	dt->iso = i + 1;
	dt->ang = iso_ang[i][0];
	dt->ang2 = iso_ang[i][1];
	cmd_set(dt->spin, dt->ang);
	cmd_set(dt->spin2, dt->ang2);
	rot_render(dt);
	cmd_reset(dt->view, dt);
}

static void skw_reset(rot_dd *dt, void **wdata, int what, void **where)
{
	dt->iso = dt->ang = dt->ang2 = 0;
	cmd_set(dt->spin, 0);
	cmd_set(dt->spin2, 0);
	rot_render(dt);
	cmd_reset(dt->view, dt);
}

static void skw_apply(rot_dd *dt, void **wdata, int what, void **where)
{
	skw_job job;
	int all;

	run_query(wdata);
	all = batch_all;
	job.xs = tan(dt->ang * 0.01 * (M_PI / 180.0));
	job.ys = tan(dt->ang2 * 0.01 * (M_PI / 180.0));
	job.smooth = dt->smooth;
	job.gamma = dt->gamma;
	job.alpha = dt->alpha;
	job.err = 0;
	/* A preset whose angles were not touched is the exact transform */
	job.iso = -1;
	if (dt->iso && (dt->ang == iso_ang[dt->iso - 1][0]) &&
		(dt->ang2 == iso_ang[dt->iso - 1][1])) job.iso = dt->iso - 1;
	run_destroy(wdata);
	batch_dialog_end();

	if (!job.xs && !job.ys) return;	/* Nothing to skew */
	layers_batch_run(skw_core, &job, all, BATCH_NOCH);
	if (job.err == -5) alert_box(_("Error"),
		_("The image is too large for this skew."), NULL);
	else if (job.err) memory_errors(job.err);
	update_stuff(UPD_GEOM);
}

#define WBbase rot_dd
static void *skw_code[] = {
	WINDOWpm(wname), // modal
	XVBOXB,
	REF(view), RGBIMAGEP(pv, RP_W, RP_H),
	TABLE(9, 2),
	TLLABEL(_("Horizontal angle"), 0, 0),
	REF(spin), TLFSPIN(ang, -8999, 8999, 1, 0), EVENT(CHANGE, rot_changed),
	REF(bt[0]), TLBUTTON("-5", skw_step, 2, 0),
	REF(bt[1]), TLBUTTON("-1", skw_step, 3, 0),
	REF(bt[2]), TLBUTTON("-0.1", skw_step, 4, 0),
	REF(bt[3]), TLBUTTON("0", skw_step, 5, 0),
	REF(bt[4]), TLBUTTON("+0.1", skw_step, 6, 0),
	REF(bt[5]), TLBUTTON("+1", skw_step, 7, 0),
	REF(bt[6]), TLBUTTON("+5", skw_step, 8, 0),
	TLLABEL(_("Vertical angle"), 0, 1),
	REF(spin2), TLFSPIN(ang2, -8999, 8999, 1, 1), EVENT(CHANGE, rot_changed),
	REF(bt2[0]), TLBUTTON("-5", skw_step, 2, 1),
	REF(bt2[1]), TLBUTTON("-1", skw_step, 3, 1),
	REF(bt2[2]), TLBUTTON("-0.1", skw_step, 4, 1),
	REF(bt2[3]), TLBUTTON("0", skw_step, 5, 1),
	REF(bt2[4]), TLBUTTON("+0.1", skw_step, 6, 1),
	REF(bt2[5]), TLBUTTON("+1", skw_step, 7, 1),
	REF(bt2[6]), TLBUTTON("+5", skw_step, 8, 1),
	WDONE,
	TABLE(5, 1),
	TLLABEL(_("Isometric"), 0, 0),
	REF(bt3[0]), TLBUTTON(_("Left side down"), skw_iso, 1, 0),
	REF(bt3[1]), TLBUTTON(_("Right side down"), skw_iso, 2, 0),
	REF(bt3[2]), TLBUTTON(_("Top side right"), skw_iso, 3, 0),
	REF(bt3[3]), TLBUTTON(_("Bottom side right"), skw_iso, 4, 0),
	WDONE,
	TABLE2(2),
	TLCHECK(_("Grid"), grid, 0, 0), EVENT(CHANGE, rot_changed),
	TLCHECK(_("Transparent corners (alpha channel)"), alpha, 1, 0),
	IFx(rgb, 1),
		TLCHECK(_("Gamma corrected"), gamma, 0, 1),
		TLCHECK(_("Smooth"), smooth, 1, 1),
	ENDIF(1),
	WDONE,
	IFv(batch_show), CHECKv(_("All visible layers"), batch_all),
	IFv(batch_sel), CHECKv(_("Selected layers"), batch_all),
	HSEP,
	OKBOX3(_("Apply"), skw_apply, _("Cancel"), NULL, _("Reset"), skw_reset),
	WSHOW
};
#undef WBbase

void pressed_skew()
{
	static rot_dd tdata;

	memset(&tdata, 0, sizeof(tdata));
	tdata.wname = _("Skew");
	tdata.skew = TRUE;
	tdata.rgb = mem_img_bpp == 3;
	tdata.smooth = TRUE;
	tdata.gamma = use_gamma;
	tdata.grid = TRUE;
	tdata.alpha = TRUE;
	rot_make_src(&tdata);
	rot_render(&tdata);
	if ((layers_total > 0) && !script_cmds) batch_dialog_begin();
	run_create_(skw_code, &tdata, sizeof(tdata), script_cmds);
	batch_dialog_end();
}


/* ---- Distort: perspective and arc, with the same preview ------------------- */

typedef struct {
	char *wname;
	int mode;		/* 0 = perspective, 1 = arc */
	int pph, ppv;		/* Perspective, percent (-95..95) */
	int arc;		/* Arc, degrees (-360..360) */
	int vert;		/* Arc: 0 = horizontal, 1 = vertical */
	int ss;			/* Supersampling: 0 = off, 1 = 2x2, 2 = 3x3 */
	int alpha;
	int clip;		/* The pasted clipboard (text, pasted image) */
	int ins_arc;		/* Perspective at first: the arc controls are greyed */
	void **view, **sp_ph, **sp_pv, **sp_arc, **rb_vert;
	int sw, sh;
	unsigned char src[RP_SRC * RP_SRC * 3], sa[RP_SRC * RP_SRC];
	unsigned char pv[RP_W * RP_H * 3];
} wp_dd;

static void wp_fill_par(wp_dd *dt, warp_par *par)
{
	memset(par, 0, sizeof(*par));
	par->mode = dt->mode;
	par->vert = dt->vert;
	par->ss = dt->ss + 1;
	par->ph = dt->pph / 100.0;
	par->pv = dt->ppv / 100.0;
	par->arc = dt->arc * (M_PI / 180.0);
}

static void wp_render(wp_dd *dt)
{
	warp_par par;
	chanlist so, sn;
	int nw, nh, x, y;
	double z;

	geo_checker(dt->pv, RP_W, RP_H);
	wp_fill_par(dt, &par);
	memset(so, 0, sizeof(so));
	memset(sn, 0, sizeof(sn));
	so[CHN_IMAGE] = dt->src;
	so[CHN_ALPHA] = dt->sa;
	if (!mem_warp_geometry(&par, dt->sw, dt->sh, &nw, &nh) ||
		((double)nw * nh > 6000000.0)) return;
	sn[CHN_IMAGE] = malloc(nw * nh * 3);
	sn[CHN_ALPHA] = malloc(nw * nh);
	if (!sn[CHN_IMAGE] || !sn[CHN_ALPHA]) goto fail;
	mem_warp_real(so, sn, dt->sw, dt->sh, nw, nh, 3, &par, FALSE, FALSE, TRUE);

	z = 0.96 * RP_W / nw;
	if (0.96 * RP_H / nh < z) z = 0.96 * RP_H / nh;
	if (z > 2.0) z = 2.0;
	for (y = 0; y < RP_H; y++)
	{
		unsigned char *d = dt->pv + y * RP_W * 3;

		for (x = 0; x < RP_W; x++, d += 3)
		{
			double fx = (x - (RP_W - 1) / 2.0) / z + (nw - 1) / 2.0;
			double fy = (y - (RP_H - 1) / 2.0) / z + (nh - 1) / 2.0;

			if ((fx < -0.5) || (fy < -0.5) || (fx > nw - 0.5) || (fy > nh - 0.5))
				continue;	/* Outside: the chequerboard stays */
			geo_sample(sn[CHN_IMAGE], sn[CHN_ALPHA], nw, nh, fx, fy,
				((x ^ y) & 8) ? 150 : 170, d);
		}
	}
fail:
	free(sn[CHN_IMAGE]);
	free(sn[CHN_ALPHA]);
}

static void wp_sens(wp_dd *dt)
{
	cmd_sensitive(dt->sp_ph, !dt->mode);
	cmd_sensitive(dt->sp_pv, !dt->mode);
	cmd_sensitive(dt->sp_arc, !!dt->mode);
	cmd_sensitive(dt->rb_vert, !!dt->mode);
}

static void wp_changed(wp_dd *dt, void **wdata, int what, void **where)
{
	cmd_read(where, dt);
	wp_sens(dt);
	wp_render(dt);
	cmd_reset(dt->view, dt);
}

static void wp_reset(wp_dd *dt, void **wdata, int what, void **where)
{
	dt->pph = dt->ppv = dt->arc = 0;
	cmd_set(dt->sp_ph, 0);
	cmd_set(dt->sp_pv, 0);
	cmd_set(dt->sp_arc, 0);
	wp_render(dt);
	cmd_reset(dt->view, dt);
}

typedef struct {
	warp_par par;
	int alpha, err;
} wp_job;

static void wp_core(void *p)
{
	wp_job *job = p;
	int j, ow = mem_width, oh = mem_height;

	if (job->err) return;
	/* The empty corners become transparent: an alpha channel (all opaque)
	 * is made first when the layer has none */
	if (job->alpha && !mem_img[CHN_ALPHA])
	{
		if ((j = undo_next_core(UC_CREATE, mem_width, mem_height, mem_img_bpp,
			CMASK_FOR(CHN_ALPHA)))) { job->err = j; return; }
		memset(mem_img[CHN_ALPHA], 255, mem_width * mem_height);
		mem_undo_prepare();
		update_stuff(UPD_ADDCH);
	}
	j = mem_warp(&job->par, FALSE);
	if (j) { job->err = j; return; }
	if ((layers_total > 0) && (layer_selected > 0))
	{
		layer_table[layer_selected].x += (ow - mem_width) / 2;
		layer_table[layer_selected].y += (oh - mem_height) / 2;
	}
}

static void wp_apply(wp_dd *dt, void **wdata, int what, void **where)
{
	wp_job job;
	int all, clip, none;

	run_query(wdata);
	all = batch_all;
	clip = dt->clip;
	wp_fill_par(dt, &job.par);
	none = dt->mode ? !dt->arc : (!dt->pph && !dt->ppv);
	job.alpha = dt->alpha;
	job.err = 0;
	run_destroy(wdata);
	batch_dialog_end();

	if (none) return;	/* Nothing to distort */
	if (clip)	/* The pasted clipboard, before it is put down */
	{
		int j = mem_warp(&job.par, TRUE);

		if (j == -5) alert_box(_("Error"), _("The image is too large for this distortion."), NULL);
		else if (j) memory_errors(j);
		update_stuff(UPD_CGEOM);
		return;
	}
	layers_batch_run(wp_core, &job, all, BATCH_NOCH);
	if (job.err == -5) alert_box(_("Error"),
		_("The image is too large for this distortion."), NULL);
	else if (job.err) memory_errors(job.err);
	update_stuff(UPD_GEOM);
}

static char *wp_modes[] = { _("Perspective"), _("Arc") };
static char *wp_dirs[] = { _("Horizontal"), _("Vertical") };
static char *wp_sss[] = { _("Off"), "2x2", "3x3" };

#define WBbase wp_dd
static void *wp_code[] = {
	WINDOWpm(wname), // modal
	XVBOXB,
	REF(view), RGBIMAGEP(pv, RP_W, RP_H),
	FRPACK(_("Mode"), wp_modes, 2, 1, mode), EVENT(CHANGE, wp_changed),
	TABLE(3, 3),
	TLLABEL(_("Horizontal perspective (%)"), 0, 0),
	REF(sp_ph), TLSPINSLIDEx(pph, -95, 95, 1, 0), EVENT(CHANGE, wp_changed),
	TLLABEL(_("Vertical perspective (%)"), 0, 1),
	REF(sp_pv), TLSPINSLIDEx(ppv, -95, 95, 1, 1), EVENT(CHANGE, wp_changed),
	TLLABEL(_("Arc angle (degrees)"), 0, 2),
	REF(sp_arc), TLSPINSLIDEx(arc, -360, 360, 1, 2), IF(ins_arc), INSENS, EVENT(CHANGE, wp_changed),
	WDONE,
	HBOX,
	REF(rb_vert), FRPACK(_("Arc direction"), wp_dirs, 2, 1, vert), IF(ins_arc), INSENS, EVENT(CHANGE, wp_changed),
	FRPACK(_("Supersampling"), wp_sss, 3, 1, ss), EVENT(CHANGE, wp_changed),
	WDONE,
	CHECK(_("Transparent corners (alpha channel)"), alpha),
	IFv(batch_show), CHECKv(_("All visible layers"), batch_all),
	IFv(batch_sel), CHECKv(_("Selected layers"), batch_all),
	HSEP,
	OKBOX3(_("Apply"), wp_apply, _("Cancel"), NULL, _("Reset"), wp_reset),
	WSHOW
};
#undef WBbase

void pressed_distort()
{
	static wp_dd tdata;

	memset(&tdata, 0, sizeof(tdata));
	tdata.wname = _("Distort");
	tdata.ss = 1;
	tdata.alpha = TRUE;
	tdata.ins_arc = TRUE;
	/* While a paste is under way (text, clipboard), the distortion is for it */
	tdata.clip = mem_clipboard && (marq_status >= MARQUEE_PASTE);
	if (tdata.clip) clip_thumb(tdata.src, tdata.sa, RP_SRC, &tdata.sw, &tdata.sh);
	else geo_thumb(tdata.src, tdata.sa, RP_SRC, &tdata.sw, &tdata.sh);
	wp_render(&tdata);
	if ((layers_total > 0) && !script_cmds && !tdata.clip) batch_dialog_begin();
	run_create_(wp_code, &tdata, sizeof(tdata), script_cmds);
	batch_dialog_end();
}


void pressed_clip_mask(int val)
{
	int i;

	if ( mem_clip_mask == NULL )
	{
		i = mem_clip_mask_init(val ^ 255);
		if (i)
		{
			memory_errors(1);	// Not enough memory
			return;
		}
	}
	mem_clip_mask_set(val);
	update_stuff(UPD_CLIP);
}

static int do_clip_alphamask()
{
	unsigned char *old_mask = mem_clip_mask;
	int i, j = mem_clip_w * mem_clip_h, k;

	if (!mem_clipboard || !mem_clip_alpha) return FALSE;

	mem_clip_mask = mem_clip_alpha;
	mem_clip_alpha = NULL;

	if (old_mask)
	{
		for (i = 0; i < j; i++)
		{
			k = old_mask[i] * mem_clip_mask[i];
			mem_clip_mask[i] = (k + (k >> 8) + 1) >> 8;
		}
		free(old_mask);
	}

	return TRUE;
}

void pressed_clip_alphamask()
{
	if (do_clip_alphamask()) update_stuff(UPD_CLIP);
}

void pressed_clip_alpha_scale()
{
	if (!mem_clipboard || (mem_clip_bpp != 3)) return;
	if (!mem_clip_mask) mem_clip_mask_init(255);
	if (!mem_clip_mask) return;

	mem_scale_alpha(mem_clipboard, mem_clip_mask, mem_clip_w, mem_clip_h, TRUE);

	update_stuff(UPD_CLIP);
}

void pressed_clip_mask_all()
{
	if (mem_clip_mask_init(0))
		memory_errors(1);	// Not enough memory
	else update_stuff(UPD_CLIP);
}

void pressed_clip_mask_clear()
{
	if (!mem_clip_mask) return;
	mem_clip_mask_clear();
	update_stuff(UPD_CLIP);
}

void pressed_flip_image_v()
{
	int i;
	unsigned char *temp;

	temp = malloc(mem_width * mem_img_bpp);
	if (!temp) return; /* Not enough memory for temp buffer */
	spot_undo(UNDO_XFORM);
	for (i = 0; i < NUM_CHANNELS; i++)
	{
		if (!mem_img[i]) continue;
		mem_flip_v(mem_img[i], temp, mem_width, mem_height, BPP(i));
	}
	free(temp);
	mem_undo_prepare();
	update_stuff(UPD_IMG);
}

void pressed_flip_image_h()
{
	int i;

	spot_undo(UNDO_XFORM);
	for (i = 0; i < NUM_CHANNELS; i++)
	{
		if (!mem_img[i]) continue;
		mem_flip_h(mem_img[i], mem_width, mem_height, BPP(i));
	}
	mem_undo_prepare();
	update_stuff(UPD_IMG);
}

void pressed_flip_sel_v()
{
	unsigned char *temp;
	int i, bpp = mem_clip_bpp;

	temp = malloc(mem_clip_w * mem_clip_bpp);
	if (!temp) return; /* Not enough memory for temp buffer */
	for (i = 0; i < NUM_CHANNELS; i++ , bpp = 1)
	{
		if (!mem_clip.img[i]) continue;
		mem_flip_v(mem_clip.img[i], temp, mem_clip_w, mem_clip_h, bpp);
	}
	update_stuff(UPD_CLIP);
}

void pressed_flip_sel_h()
{
	int i, bpp = mem_clip_bpp;
	for (i = 0; i < NUM_CHANNELS; i++ , bpp = 1)
	{
		if (!mem_clip.img[i]) continue;
		mem_flip_h(mem_clip.img[i], mem_clip_w, mem_clip_h, bpp);
	}
	update_stuff(UPD_CLIP);
}

static void locate_marquee(int *xy, int snap);
static int sel_boxes(const int xy[4], int bx[8][2]);
static void sel_drag(int x, int y);
static int sel_orig[4], sel_new[4], sel_gx, sel_gy;

#define MIN_VISIBLE 16 /* No less than a square this large must be visible */

void pressed_paste(int centre)
{
	if (!mem_clipboard) return;

	pressed_select(FALSE);
	change_to_tool(TTB_SELECT);

	marq_status = MARQUEE_PASTE;
	cursor_corner = -1;
	marq_x1 = mem_clip_x;
	marq_y1 = mem_clip_y;
	while (centre)
	{
		int marq0[4], mxy[4], vxy[4];

		canvas_center(mem_ic);
		marq_x1 = mem_width * mem_icx - mem_clip_w * 0.5;
		marq_y1 = mem_height * mem_icy - mem_clip_h * 0.5;
		if (!tgrid_snap) break;
		/* Snap to grid */
		copy4(marq0, marq_xy);
		locate_marquee(mxy, TRUE);
		if (script_cmds) break; // Scripting must behave consistently
		/* Undo snap if not enough of paste area is left visible */
		// !!! Could use CSCROLL_XYSIZE here instead
		cmd_peekv(drawing_canvas, vxy, sizeof(vxy), CANVAS_VPORT);
		if (!clip(vxy, vxy[0] - margin_main_x, vxy[1] - margin_main_y,
			vxy[2] - margin_main_x, vxy[3] - margin_main_y, mxy) ||
			((vxy[2] - vxy[0] < MIN_VISIBLE) &&
			 (vxy[2] - vxy[0] < mxy[2] - mxy[0])) ||
			((vxy[3] - vxy[1] < MIN_VISIBLE) &&
			 (vxy[3] - vxy[1] < mxy[3] - mxy[1])))
			copy4(marq_xy, marq0);
		break;
	}
	// !!! marq_x2, marq_y2 will be set by update_stuff()
	update_stuff(UPD_PASTE);
}

#undef MIN_VISIBLE

/* Outlines with soft edges (defined with the soft brush, further down) */
static int soft_outline_ok(int amount, int t);
static void soft_rect_ring(const int *rect, int t, int amount);
static void sc_reset(void);
static void sc_put(int X, int Y, double w, int op);
static double ring_w(double d, double F);
static void soft_ellipse_ring(int xs, int ys, int xl, int yl, int t, int amount);
static void round_rect(const int *rect, int t, int radius);

/* A gradient that is not placed (follows the stroke) has no direction for a
 * shape: place it on the shape instead, for the time of the drawing */
static int shape_grad_begin(const int *rect, grad_info *sv)
{
	grad_info *g = gradient + mem_channel;
	double len;
	int w = rect[2] > 0 ? rect[2] : 1;

	if (!STROKE_GRADIENT || (g->wmode == GRAD_MODE_NONE)) return (FALSE);
	*sv = *g;
	len = g->len > 0 ? g->len : g->rep + g->ofs;
	if (len < 1.0) len = w;
	g->status = GRAD_DONE;
	g->xy[0] = rect[0] + (g->gmode == GRAD_MODE_LINEAR ?
		(w - (int)len) / 2 : w / 2);
	g->xy[1] = rect[1] + rect[3] / 2;
	g->xy[2] = g->xy[0] + (int)len;
	g->xy[3] = g->xy[1];
	grad_update(g);
	return (TRUE);
}

static void shape_grad_end(int on, const grad_info *sv)
{
	if (!on) return;
	gradient[mem_channel] = *sv;
	grad_update(gradient + mem_channel);
}

/* The rotated rectangle with round corners, as a closed polygon of pixels:
 * the corner arcs are made flat and turned with the rectangle. Gives the count
 * (0 if it cannot be made), the points are to be freed */
static int rr_ellipse;	// The ellipse in the rectangle, not the round corners

static int rr_round_points(int (**pts)[2])
{
	double r = rect_radius, a = rr_total * 0.01 * G_PI / 180.0, ca = cos(a), sa = sin(a);
	int i, j, n = 0, steps, (*p)[2];

	if (rr_ellipse) /* A point every pixel or so around */
	{
		/* Only used for the bounds: painting is done from the equation */
		double sp = 1.2;
		int cnt;

		cnt = (int)(G_PI * (rr_hw + rr_hh) / sp) + 16;

		if (cnt > 2000) cnt = 2000;
		p = malloc(cnt * sizeof(*p));
		if (!p) return (0);
		for (i = 0; i < cnt; i++)
		{
			double b = 2 * G_PI * i / cnt, lx = rr_hw * cos(b), ly = rr_hh * sin(b);
			int x = bounded((int)floor(rr_cx + lx * ca - ly * sa + 0.5), 0, mem_width - 1);
			int y = bounded((int)floor(rr_cy + lx * sa + ly * ca + 0.5), 0, mem_height - 1);

			if (n && (p[n - 1][0] == x) && (p[n - 1][1] == y)) continue;
			p[n][0] = x;
			p[n][1] = y;
			n++;
		}
		*pts = p;
		return (n);
	}

	if (r > rr_hw) r = rr_hw;
	if (r > rr_hh) r = rr_hh;
	steps = (int)(r * 1.6 / (tool_size > 12 ? tool_size / 12.0 : 1.0)) + 2;	// A point every pixel or so, less for a thick pen
	if (steps > 100) steps = 100;
	p = malloc(4 * (steps + 1) * sizeof(*p));
	if (!p) return (0);
	for (i = 0; i < 4; i++)	// Corners in turn: top-left first, clockwise
	{
		static const signed char cs[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
		double ccx = cs[i][0] * (rr_hw - r), ccy = cs[i][1] * (rr_hh - r);
		/* The arc turns a quarter, starting from the previous side */
		double a0 = (i + 2) * G_PI / 2;

		for (j = 0; j <= steps; j++)
		{
			double b = a0 + j * (G_PI / 2) / steps;
			double lx = ccx + r * cos(b), ly = ccy + r * sin(b);
			int x = bounded((int)floor(rr_cx + lx * ca - ly * sa + 0.5), 0, mem_width - 1);
			int y = bounded((int)floor(rr_cy + lx * sa + ly * ca + 0.5), 0, mem_height - 1);

			if (n && (p[n - 1][0] == x) && (p[n - 1][1] == y)) continue;
			p[n][0] = x;
			p[n][1] = y;
			n++;
		}
	}
	*pts = p;
	return (n);
}

/* A rectangle (with round corners) or an ellipse, turned by ang (1/100 degree) */
typedef struct {
	double cx, cy, hw, hh, rad;
	int ang, ell;
} shp_t;

/* Signed distance (negative inside) from the point (u, v), in the frame of the
 * shape, to its edge: exact for the rectangle with round corners, first order
 * for the ellipse */
static double shp_sd(const shp_t *s, double u, double v)
{
	if (s->ell)
	{
		double ia = 1.0 / (s->hw * s->hw), ib = 1.0 / (s->hh * s->hh);
		double q = u * u * ia + v * v * ib, g;

		if (q < 1e-9) return (-(s->hw < s->hh ? s->hw : s->hh));
		g = sqrt(u * u * ia * ia + v * v * ib * ib) / sqrt(q);
		return ((sqrt(q) - 1.0) / g);
	}
	else
	{
		double qx = fabs(u) - (s->hw - s->rad), qy = fabs(v) - (s->hh - s->rad);
		double mx = qx > 0 ? qx : 0, my = qy > 0 ? qy : 0;

		return (sqrt(mx * mx + my * my) + (qx > qy ? (qx < 0 ? qx : 0) : (qy < 0 ? qy : 0)) - s->rad);
	}
}

/* Paint the shape (ring of the pen width, or the whole surface) pixel by
 * pixel, from its equation: no stamping, so edges are as clean as the pixel
 * grid allows and the cost is one test per pixel. soft: soft edges, from the
 * outline or the fill softness */
static void shp_paint(const shp_t *s, int filled, int *lim, int soft)
{
	double a = s->ang * 0.01 * G_PI / 180.0, ca = cos(a), sa = sin(a);
	double t = tool_size * 0.5;
	int x, y, xs, oldmode = mem_undo_opacity;
	int x0 = lim[0], y0 = lim[1], x1 = lim[0] + lim[2], y1 = lim[1] + lim[3];

	if ((s->hw < 0.5) || (s->hh < 0.5)) return;
	if (soft && (filled || (t >= 1.0))) /* Soft edges */
	{
		double mn = s->hw < s->hh ? s->hw : s->hh;
		double F = filled ? fill_soft / 100.0 * mn * 0.5 : outline_soft / 100.0 * tool_size / 2.0;

		sc_reset();
		for (y = y0; y < y1; y++)
			for (x = x0; x < x1; x++)
			{
				double dx = x - s->cx, dy = y - s->cy, w, e;

				e = shp_sd(s, dx * ca + dy * sa, -dx * sa + dy * ca);
				e = filled ? -e : t - fabs(e); /* Inside the shape or the ring */
				if (e < -0.5) continue;
				w = ring_w(e, F);
				if (w > 0.0) sc_put(x, y, w, tool_opacity);
			}
		return;
	}
	mem_undo_opacity = TRUE;
	for (y = y0; y < y1; y++)
	{
		xs = -1;
		for (x = x0; x <= x1; x++)
		{
			int in = FALSE;

			if (x < x1)
			{
				double dx = x - s->cx, dy = y - s->cy;
				double d = shp_sd(s, dx * ca + dy * sa, -dx * sa + dy * ca);

				in = filled ? d <= 0.0 : fabs(d) <= t;
			}
			if (in) { if (xs < 0) xs = x; }
			else if (xs >= 0)
			{
				put_pixel_row(xs, y, x - xs, NULL);
				xs = -1;
			}
		}
	}
	mem_undo_opacity = oldmode;
}

/* Soft edges are possible: not for indexed colours, not with a gradient */
static int shp_soft_ok(int filled, int sb)
{
	return (!sb && (filled ? fill_soft : outline_soft) &&
		((mem_img_bpp == 3) || (mem_channel != CHN_IMAGE)));
}

/* Distance to the nearest zero of D (chamfer, two passes) */
static void dt_chamfer(float *d, int w, int h)
{
	const float c1 = 1.0f, c2 = 1.4142f;
	int x, y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			float *p = d + (size_t)y * w + x, v = *p, u;

			if (x > 0 && (u = p[-1] + c1) < v) v = u;
			if (y > 0)
			{
				if ((u = p[-w] + c1) < v) v = u;
				if (x > 0 && (u = p[-w - 1] + c2) < v) v = u;
				if (x < w - 1 && (u = p[-w + 1] + c2) < v) v = u;
			}
			*p = v;
		}
	for (y = h - 1; y >= 0; y--)
		for (x = w - 1; x >= 0; x--)
		{
			float *p = d + (size_t)y * w + x, v = *p, u;

			if (x < w - 1 && (u = p[1] + c1) < v) v = u;
			if (y < h - 1)
			{
				if ((u = p[w] + c1) < v) v = u;
				if (x < w - 1 && (u = p[w + 1] + c2) < v) v = u;
				if (x > 0 && (u = p[w - 1] + c2) < v) v = u;
			}
			*p = v;
		}
}

/* Outline or fill of the polygon with soft edges: the polygon is drawn into a
 * mask, whose distance to the edge (inside and outside) gives the weights */
static void poly_soft_paint(int filled)
{
	int rxy[4], mw, mh, m, X0, Y0, X1, Y1, W, H, x, y;
	unsigned char *mask, *in;
	float *din = NULL, *dout = NULL;
	double t = tool_size * 0.5, F;

	clip(rxy, 0, 0, mem_width - 1, mem_height - 1, poly_xy);
	if ((rxy[0] > rxy[2]) || (rxy[1] > rxy[3])) return;
	mw = rxy[2] - rxy[0] + 1;
	mh = rxy[3] - rxy[1] + 1;
	mask = calloc((size_t)mw * mh, 1);
	if (!mask) return;
	poly_draw(TRUE, mask, mw);

	m = filled ? 2 : (int)ceil(t) + 2;
	X0 = rxy[0] - m < 0 ? 0 : rxy[0] - m;
	Y0 = rxy[1] - m < 0 ? 0 : rxy[1] - m;
	X1 = rxy[2] + 1 + m > mem_width ? mem_width : rxy[2] + 1 + m;
	Y1 = rxy[3] + 1 + m > mem_height ? mem_height : rxy[3] + 1 + m;
	W = X1 - X0; H = Y1 - Y0;
	in = calloc((size_t)W * H, 1);
	din = malloc((size_t)W * H * sizeof(float));
	if (!filled) dout = malloc((size_t)W * H * sizeof(float));
	if (!in || !din || (!filled && !dout)) goto fail;

	for (y = 0; y < mh; y++)
		for (x = 0; x < mw; x++)
			if (mask[(size_t)y * mw + x])
				in[(size_t)(y + rxy[1] - Y0) * W + x + rxy[0] - X0] = 1;
	for (x = 0; x < W * H; x++)
	{
		din[x] = in[x] ? 1e9f : 0.0f;
		if (dout) dout[x] = in[x] ? 0.0f : 1e9f;
	}
	dt_chamfer(din, W, H);
	if (dout) dt_chamfer(dout, W, H);

	if (filled)
	{
		double mn = (mw < mh ? mw : mh) / 2.0;

		F = fill_soft / 100.0 * mn * 0.5;
	}
	else F = outline_soft / 100.0 * tool_size / 2.0;

	sc_reset();
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++)
		{
			size_t k = (size_t)y * W + x;
			double e, w;

			if (filled)
			{
				if (!in[k]) continue;
				e = din[k] - 0.5;
			}
			else
			{
				double sd = in[k] ? 0.5 - din[k] : dout[k] - 0.5;

				e = t - fabs(sd);
			}
			if (e < -0.5) continue;
			w = ring_w(e, F);
			if (w > 0.0) sc_put(x + X0, y + Y0, w, tool_opacity);
		}
fail:
	free(mask);
	free(in);
	free(din);
	free(dout);
}

void pressed_rectangle(int filled)
{
	int sb, sg, brect[4];
	grad_info svg;
	int (*rmem)[2] = NULL, (*omem)[2] = poly_mem, opoints = poly_points, rn = 0;
	int rr_shape = (tool_type == TOOL_POLYGON) && rr_valid();

	spot_undo(UNDO_DRAW);

	/* The rotated rectangle with round corners: its outline is drawn as the polygon */
	if ((tool_type == TOOL_POLYGON) && ((rect_radius > 0) || rr_ellipse) && rr_valid() &&
		((rn = rr_round_points(&rmem)) >= 3))
	{
		poly_mem = rmem;
		poly_points = rn;
		poly_bounds();
	}

	if (tool_type == TOOL_POLYGON)
	{
		brect[0] = poly_min_x; brect[1] = poly_min_y;
		brect[2] = poly_max_x - poly_min_x + 1;
		brect[3] = poly_max_y - poly_min_y + 1;
	}
	else marquee_at(brect);
	sg = shape_grad_begin(brect, &svg);

	/* Shapeburst mode */
	sb = STROKE_GRADIENT;

	if ( tool_type == TOOL_POLYGON )
	{
		if (sb)
		{
			int l2, l3, ixy[4] = { 0, 0, mem_width, mem_height };

			l2 = l3 = filled ? 1 : tool_size;
			l2 >>= 1; l3 -= l2;
			clip(sb_rect, poly_min_x - l2, poly_min_y - l2,
				poly_max_x + l3, poly_max_y + l3, ixy);
			sb_rect[2] -= sb_rect[0];
			sb_rect[3] -= sb_rect[1];
			sb = init_sb();
		}
		if (rr_shape)
		{
			int lim[4] = { 0, 0, mem_width, mem_height };

			if (sb) copy4(lim, sb_rect);
			else
			{
				int l = filled ? 1 : tool_size, ixy[4] = { 0, 0, mem_width, mem_height };

				clip(lim, poly_min_x - l, poly_min_y - l, poly_max_x + l + 1,
					poly_max_y + l + 1, ixy);
				lim[2] -= lim[0];
				lim[3] -= lim[1];
			}
			shp_t sh;

			sh.cx = rr_cx; sh.cy = rr_cy; sh.hw = rr_hw; sh.hh = rr_hh;
			sh.ang = rr_total; sh.ell = rr_ellipse;
			sh.rad = rect_radius > rr_hw ? rr_hw : rect_radius;
			if (sh.rad > rr_hh) sh.rad = rr_hh;
			shp_paint(&sh, filled, lim, shp_soft_ok(filled, sb) && (filled || (tool_size > 2)));
		}
		else if (shp_soft_ok(filled, sb) && (filled || (tool_size > 2)) && (poly_points >= 3))
			poly_soft_paint(filled);
		else if (!filled) poly_outline();
		else poly_paint();
	}
	else
	{
		int l2 = 2 * tool_size, rect[4];

		marquee_at(rect);
		if (sb)
		{
			copy4(sb_rect, rect);
			sb = init_sb();
		}

		int rr = rect_radius;

		if (rr > rect[2] / 2) rr = rect[2] / 2;
		if (rr > rect[3] / 2) rr = rect[3] / 2;

		if (filled && shp_soft_ok(TRUE, sb)) /* Soft edge */
		{
			shp_t sh;

			sh.cx = rect[0] + (rect[2] - 1) / 2.0;
			sh.cy = rect[1] + (rect[3] - 1) / 2.0;
			sh.hw = rect[2] / 2.0; sh.hh = rect[3] / 2.0;
			sh.rad = rr; sh.ang = 0; sh.ell = FALSE;
			shp_paint(&sh, TRUE, rect, TRUE);
		}
		else if (!sb && (rr > 0)) /* Rounded corners */
			round_rect(rect, filled || (l2 >= rect[2]) || (l2 >= rect[3]) ?
				0 : tool_size, rr);
		else if (filled || (l2 >= rect[2]) || (l2 >= rect[3]))
			f_rectangle(rect[0], rect[1], rect[2], rect[3]);
		else if (!sb && soft_outline_ok(outline_soft, tool_size))
			soft_rect_ring(rect, tool_size, outline_soft);
		else
		{
			f_rectangle(rect[0], rect[1],
				rect[2], tool_size);
			f_rectangle(rect[0], rect[1] + rect[3] - tool_size,
				rect[2], tool_size);
			f_rectangle(rect[0], rect[1] + tool_size,
				tool_size, rect[3] - l2);
			f_rectangle(rect[0] + rect[2] - tool_size, rect[1] + tool_size,
				tool_size, rect[3] - l2);
		}
	}

	if (sb) render_sb(NULL);
	shape_grad_end(sg, &svg);

	if (rmem) /* Back to the 4 corners */
	{
		poly_mem = omem;
		poly_points = opoints;
		poly_bounds();
		free(rmem);
	}

	mem_undo_prepare();
	update_stuff(UPD_IMG);
}

/* Fill the whole of every visible layer with colour A, using the current
 * opacity and blend mode */
static void fill_layer_core(void *p)
{
	spot_undo(UNDO_DRAW);
	f_rectangle(0, 0, mem_width, mem_height);
	mem_undo_prepare();
}

void pressed_fill_layers()
{
	if (layers_total < 1) return;
	/* A blend mode drawing from another layer or from the image cannot be
	 * repeated on every layer */
	if (mem_blend && (blend_src != SRC_NORMAL))
	{
		alert_box(_("Error"), _("The blend mode source must be Normal to fill all layers."), NULL);
		return;
	}
	layers_batch_run(fill_layer_core, NULL, TRUE, BATCH_QUIET);
}

void pressed_ellipse(int filled)
{
	grad_info svg;
	int sg = FALSE;

	/* The turned rectangle: the ellipse in it, as a polygon */
	if ((tool_type == TOOL_POLYGON) && rr_valid())
	{
		rr_ellipse = TRUE;
		pressed_rectangle(filled);
		rr_ellipse = FALSE;
		return;
	}

	spot_undo(UNDO_DRAW);
	{
		int xs = marq_x1 < marq_x2 ? marq_x1 : marq_x2, ys = marq_y1 < marq_y2 ? marq_y1 : marq_y2;
		int xl = abs(marq_x2 - marq_x1) + 1, yl = abs(marq_y2 - marq_y1) + 1;
		int erect[4] = { xs, ys, xl, yl };

		sg = shape_grad_begin(erect, &svg);

		if (filled && !STROKE_GRADIENT && shp_soft_ok(TRUE, FALSE))
		{
			shp_t sh;

			sh.cx = xs + (xl - 1) / 2.0; sh.cy = ys + (yl - 1) / 2.0;
			sh.hw = xl / 2.0; sh.hh = yl / 2.0;
			sh.rad = 0; sh.ang = 0; sh.ell = TRUE;
			shp_paint(&sh, TRUE, erect, TRUE);
		}
		else if (!filled && !STROKE_GRADIENT && (xl > 2) && (yl > 2) &&
			(tool_size * 2 < xl) && (tool_size * 2 < yl) &&
			soft_outline_ok(outline_soft, tool_size))
			soft_ellipse_ring(xs, ys, xl, yl, tool_size, outline_soft);
		else mem_ellipse(marq_x1, marq_y1, marq_x2, marq_y2, filled ? 0 : tool_size);
	}
	shape_grad_end(sg, &svg);
	mem_undo_prepare();
	update_stuff(UPD_IMG);
}

static int copy_clip()
{
	int rect[4], bpp = MEM_BPP, cmask = CMASK_IMAGE;


	if ((mem_channel == CHN_IMAGE) && mem_img[CHN_ALPHA] &&
		 !channel_dis[CHN_ALPHA]) cmask = CMASK_RGBA;
	marquee_at(rect);
	mem_clip_new(rect[2], rect[3], bpp, cmask, NULL);

	if (!mem_clipboard)
	{
		alert_box(_("Error"), _("Not enough memory to create clipboard"), NULL);
		return (FALSE);
	}

	mem_clip_x = rect[0];
	mem_clip_y = rect[1];

	copy_area(&mem_clip, &mem_image, mem_clip_x, mem_clip_y);

	return (TRUE);
}

static int channel_mask()
{
	int i, j, ofs, delta;

	if (!mem_img[CHN_SEL] || channel_dis[CHN_SEL]) return (FALSE);
	if (mem_channel > CHN_ALPHA) return (FALSE);

	if (!mem_clip_mask) mem_clip_mask_init(255);
	if (!mem_clip_mask) return (FALSE);

	ofs = mem_clip_y * mem_width + mem_clip_x;
	delta = 0;
	for (i = 0; i < mem_clip_h; i++)
	{
		for (j = 0; j < mem_clip_w; j++)
			mem_clip_mask[delta + j] &= mem_img[CHN_SEL][ofs + j];
		ofs += mem_width;
		delta += mem_clip_w;
	}
	return (TRUE);
}

static void cut_clip()
{
	int i, sb = 0;

	spot_undo(UNDO_DRAW);
	/* Shapeburst mode */
	if (STROKE_GRADIENT)
	{
		sb_rect[0] = mem_clip_x;
		sb_rect[1] = mem_clip_y;
		sb_rect[2] = mem_clip_w;
		sb_rect[3] = mem_clip_h;
		sb = init_sb();
	}
	for (i = 0; i < mem_clip_h; i++)
	{
		put_pixel_row(mem_clip_x, mem_clip_y + i, mem_clip_w,
			mem_clip_mask ? mem_clip_mask + i * mem_clip_w : NULL);
	}
	if (sb) render_sb(mem_clip_mask);
	mem_undo_prepare();
}

static void trim_clip()
{
	chanlist old_img;
	unsigned char *tmp;
	int i, j, k, offs, offd, maxx, maxy, minx, miny, nw, nh;

	minx = MAX_WIDTH; miny = MAX_HEIGHT; maxx = maxy = 0;

	/* Find max & min values for shrink wrapping */
	for (j = 0; j < mem_clip_h; j++)
	{
		offs = mem_clip_w * j;
		for (i = 0; i < mem_clip_w; i++)
		{
			if (!mem_clip_mask[offs + i]) continue;
			if (i < minx) minx = i;
			if (i > maxx) maxx = i;
			if (j < miny) miny = j;
			if (j > maxy) maxy = j;
		}
	}

	/* No live pixels found */
	if (minx > maxx) return;

	nw = maxx - minx + 1;
	nh = maxy - miny + 1;

	/* No decrease so no resize either */
	if ((nw == mem_clip_w) && (nh == mem_clip_h)) return;

	/* Pack data to front */
	for (j = miny; j <= maxy; j++)
	{
		offs = j * mem_clip_w + minx;
		offd = (j - miny) * nw;
		memmove(mem_clipboard + offd * mem_clip_bpp,
			mem_clipboard + offs * mem_clip_bpp, nw * mem_clip_bpp);
		for (k = 1; k < NUM_CHANNELS; k++)
		{
			if (!(tmp = mem_clip.img[k])) continue;
			memmove(tmp + offd, tmp + offs, nw);
		}
	}

	/* Try to realloc memory for smaller clipboard */
	tmp = realloc(mem_clipboard, nw * nh * mem_clip_bpp);
	if (tmp) mem_clipboard = tmp;
	for (k = 1; k < NUM_CHANNELS; k++)
	{
		if (!(tmp = mem_clip.img[k])) continue;
		tmp = realloc(tmp, nw * nh);
		if (tmp) mem_clip.img[k] = tmp;
	}

	/* Reset clipboard to new size */
	mem_clip_new(nw, nh, mem_clip_bpp, 0, old_img);
	memcpy(mem_clip.img, old_img, sizeof(chanlist));
	mem_clip_x += minx;
	mem_clip_y += miny;

	if (marq_status >= MARQUEE_PASTE) // We're trimming live paste area
	{
		marq_x2 = (marq_x1 += minx) + nw - 1;
		marq_y2 = (marq_y1 += miny) + nh - 1;
	}
}

void pressed_copy(int cut)
{
	if (!copy_clip()) return;
	if (tool_type == TOOL_POLYGON) poly_mask();
	channel_mask();
	if (cut) cut_clip();
	update_stuff(cut ? UPD_CUT : UPD_COPY);
}

void pressed_lasso(int cut)
{
	/* Lasso a new selection */
	if (((marq_status > MARQUEE_NONE) && (marq_status < MARQUEE_PASTE)) ||
		(poly_status == POLY_DONE))
	{
		if (!copy_clip()) return;
		if (tool_type == TOOL_POLYGON) poly_mask();
		else mem_clip_mask_init(255);
		if (!lasso_sel || !channel_mask())
		{
			poly_lasso(poly_status == POLY_DONE);
			channel_mask();
		}
		trim_clip();
		if (cut) cut_clip();
		pressed_paste(TRUE);
	}
	/* Trim an existing clipboard */
	else
	{
		if (!lasso_sel || !mem_clip_mask)
		{
			unsigned char *oldmask = mem_clip_mask;

			mem_clip_mask = NULL;
			mem_clip_mask_init(255);
			poly_lasso(FALSE);
			if (mem_clip_mask && oldmask)
			{
				int i, j = mem_clip_w * mem_clip_h;
				for (i = 0; i < j; i++)
					oldmask[i] &= mem_clip_mask[i];
				mem_clip_mask_clear();
			}
			if (!mem_clip_mask) mem_clip_mask = oldmask;
		}
		trim_clip();
		update_stuff(UPD_CGEOM);
	}
}

void update_menus()			// Update edit/undo menu
{
	static int memwarn;
	unsigned int statemap;
	int i, j;

	if (mem_undo_fail && !memwarn) memwarn = alert_box(_("Warning"),
		_("You have not allocated enough memory in the Preferences window to undo this action."),
		"", NULL); // Not an error
	update_undo_bar();

	statemap = mem_img_bpp == 3 ? NEED_24 | NEED_NOIDX : NEED_IDX;
	if (mem_channel != CHN_IMAGE) statemap |= NEED_NOIDX;
	if ((mem_img_bpp == 3) && mem_img[CHN_ALPHA]) statemap |= NEED_RGBA;

	if (mem_clipboard) statemap |= NEED_PCLIP;
	if (mem_clipboard && (mem_clip_bpp == 3)) statemap |= NEED_ACLIP;

	if ( marq_status == MARQUEE_NONE )
	{
//		statemap &= ~(NEED_SEL | NEED_CROP);
		if (poly_status == POLY_DONE) statemap |= NEED_MARQ | NEED_LASSO;
	}
	else
	{
		statemap |= NEED_MARQ;

		/* If we are pasting disallow copy/cut/crop */
		if (marq_status < MARQUEE_PASTE)
			statemap |= NEED_SEL | NEED_CROP | NEED_LASSO;

		/* Only offer the crop option if the user hasn't selected everything */
		if (!((abs(marq_x1 - marq_x2) < mem_width - 1) ||
			(abs(marq_y1 - marq_y2) < mem_height - 1)))
			statemap &= ~NEED_CROP;
	}

	/* Forbid RGB-to-indexed paste, but allow indexed-to-RGB */
	if (mem_clipboard && (mem_clip_bpp <= MEM_BPP)) statemap |= NEED_CLIP;

	if (mem_undo_done) statemap |= NEED_UNDO;
	if (mem_undo_redo) statemap |= NEED_REDO;
	if (batch_can_undo(FALSE)) statemap |= NEED_BUNDO;
	if (batch_can_undo(TRUE)) statemap |= NEED_BREDO;

	cmd_set(menu_slots[MENU_CHAN0 + mem_channel], TRUE);
	cmd_set(menu_slots[MENU_DCHAN0], hide_image);
	cmd_set(menu_slots[MENU_OALPHA], overlay_alpha);

	for (i = j = 0; i < NUM_CHANNELS; i++)	// Enable/disable channel enable/disable
	{
		if (mem_img[i]) j++;
		cmd_sensitive(menu_slots[MENU_DCHAN0 + i], !!mem_img[i]);
		if (i > CHN_IMAGE) cmd_set(menu_slots[MENU_DCHAN0 + i], channel_dis[i]); /* In step with the variable */
	}
	/* The selection channel is not used by the effects any more: its menu
	 * entries (and the shortcut) only exist for an image which has one */
	i = !!mem_img[CHN_SEL];
	cmd_showhide(menu_slots[MENU_CHAN2], i);
	cmd_sensitive(menu_slots[MENU_CHAN2], i);
	cmd_showhide(menu_slots[MENU_DCHAN2], i);
	cmd_showhide(menu_slots[MENU_PSEL], i);
	if (j > 1) statemap |= NEED_CHAN;

	cmd_setv(main_window_, (void *)statemap, WDATA_ACTMAP);

	/* Switch to default tool if active smudge tool got disabled */
	if ((tool_type == TOOL_SMUDGE) &&
		!cmd_checkv(icon_buttons[SMUDGE_TOOL_ICON], SLOT_SENSITIVE))
		change_to_tool(DEFAULT_TOOL_ICON);
}

/* The text being pasted is made again (colours, pattern or gradient changed) */
static int text_repaste(void)
{
	if (!text_paste || (marq_status < MARQUEE_PASTE)) return (FALSE);
	if (text_paste == TEXT_PASTE_FT) ft_render_text();
	else /* if ( text_paste == TEXT_PASTE_GTK ) */
		render_text();
	check_marquee();
	return (TRUE);
}

/* After a change of the fill mode (colours, patterns, gradient) */
void text_paste_refresh(void)
{
	mem_pat_update();
	if (text_repaste()) update_stuff(CF_PMODE);
}

void update_stuff(int flags)
{
	/* Always check current channel first */
	if (!mem_img[mem_channel])
	{
		mem_channel = CHN_IMAGE;
		flags |= UPD_CHAN;
	}

	/* And check paste validity too */
	if ((marq_status >= MARQUEE_PASTE) &&
		(!mem_clipboard || (mem_clip_bpp > MEM_BPP)))
		pressed_select(FALSE);

	if (flags & CF_CAB)
		flags |= mem_channel == CHN_IMAGE ? UPD_AB : UPD_GRAD;
	if (flags & CF_GEOM)
	{
		int wh[2];
		canvas_size(wh + 0, wh + 1);
		cmd_setv(drawing_canvas, wh, CANVAS_SIZE);
	}
	if (flags & CF_CGEOM)
		if (marq_status >= MARQUEE_PASTE) flags |= CF_DRAW;
	if (flags & (CF_GEOM | CF_CGEOM))
		check_marquee();
	if (flags & CF_PAL)
	{
		int wh[2] = { PALETTE_WIDTH,
			mem_cols * PALETTE_SWATCH_H + PALETTE_SWATCH_Y * 2 };

		if (mem_col_A >= mem_cols) mem_col_A = 0;
		if (mem_col_B >= mem_cols) mem_col_B = 0;
		mem_mask_init();	// Reinit RGB masks
		cmd_setv(drawing_palette, wh, CANVAS_SIZE);
	}
	if (flags & CF_AB)
	{
		mem_pat_update();
		/* The gradient takes its end colours from the defaults: bring them
		 * up to date BEFORE the text is made again, or the text gets the
		 * gradient of the previous colours */
		if (mem_gradient) grad_def_update(-1);
		if (text_repaste()) flags |= CF_PMODE;
	}
	if (flags & CF_GRAD)
	{
		grad_def_update(-1);
		/* The text takes the gradient: redo it */
		if (!(flags & CF_AB) && mem_gradient && text_repaste())
			flags |= CF_PMODE;
	}
	if (flags & CF_PREFS)
	{
		update_undo_depth();	// If undo depth was changed
		update_recent_files(FALSE);
		init_status_bar();	// Takes care of all statusbar parts
	}
	if (flags & CF_MENU)
		update_menus();
	if (flags & CF_SET)
	{
		extern void toolbar_sync_channel_buttons(void);

		toolbar_update_settings();
		/* New / loaded image, added or deleted channel: mem_channel may
		 * have changed, the channel icons must follow */
		if (flags & CF_IMGBAR) toolbar_sync_channel_buttons();
	}
#if 0
// !!! Too risky for now - need a safe path which only calls update_xy_bar()
	if (flags & CF_PIXEL)
		move_mouse(0, 0, 0);	// To cause update of XY bar
#endif
	if (flags & CF_PMODE)
		if ((marq_status >= MARQUEE_PASTE) && show_paste) flags |= CF_DRAW;
	if (flags & CF_GMODE)
		if (((tool_type == TOOL_GRADIENT) || grad_live) && grad_opacity) flags |= CF_DRAW;

	/* The next parts can be done later in a cumulative update */
	flags |= update_later;
	if (script_cmds && !(flags & CF_NOW)) flags ^= update_later = flags &
		(CF_NAME | CF_IMGBAR | CF_SELBAR | CF_TRANS | CF_CURSOR |
		 CF_DRAW | CF_VDRAW | CF_PDRAW | CF_TDRAW |
		 CF_ALIGN | CF_VALIGN);
	update_later &= ~flags;

	if (flags & CF_NAME)
		update_titlebar();
	if (flags & CF_IMGBAR)
	{
		update_image_bar();
		layers_refresh_kinds(); // The type of the current layer may have changed
	}
	if (flags & CF_SELBAR)
		update_sel_bar(TRUE);
	if (flags & CF_CURSOR)
		set_cursor(NULL);
	if (flags & CF_DRAW)
	{
		if (drawing_canvas) cmd_repaint(drawing_canvas);
		frames_image_changed(); // The Animation editor shows it too
	}
	if (flags & CF_VDRAW)
		if (view_showing && vw_drawing) cmd_repaint(vw_drawing);
	if (flags & CF_PDRAW)
	{
		mem_pal_init();		// Update palette RGB on screen
		cmd_repaint(drawing_palette);
	}
	if (flags & CF_TDRAW)
	{
		update_top_swatch();
		cmd_repaint(drawing_col_prev);
	}
	if (flags & CF_ALIGN)
		realign_size();
	if (flags & CF_VALIGN)
		vw_realign();
	if (flags & CF_TRANS)
		layer_show_trans();
}

void pressed_do_undo(int redo, int cnt)
{
	while (cnt--) mem_do_undo(redo);
	update_stuff(UPD_ALL | CF_NAME);
}

static int load_pal(char *filename)		// Load palette file
{
	int ftype, res = -1;

	ftype = detect_palette_format(filename);
	if (ftype < 0) return (-1); /* Silently fail if no file */

	if (ftype != FT_NONE) res = load_image(filename, FS_PALETTE_LOAD, ftype);

	/* Successful... */
	if (res == 1) update_stuff(UPD_UPAL);
	/* ...or not */
	else alert_box(_("Error"), _("Invalid palette file"), NULL);

	return (res == 1 ? 0 : -1);
}


void set_new_filename(int layer, char *fname)
{
	mem_replace_filename(layer, fname);
	if (layer == layer_selected) update_stuff(UPD_NAME);
}

static int populate_channel(char *filename)
{
	int ftype, res = -1;

	ftype = detect_image_format(filename);
	if (ftype < 0) return (-1); /* Silently fail if no file */

	/* Don't bother with mismatched formats */
	if (file_formats[ftype].flags & (MEM_BPP == 1 ? FF_IDX : FF_RGB))
		res = load_image(filename, FS_CHANNEL_LOAD, ftype);

	/* Successful */
	if (res == 1) update_stuff(UPD_UIMG);

	/* Not enough memory available */
	else if (res == FILE_MEM_ERROR) memory_errors(1);

	/* Unspecified error */
	else alert_box(_("Error"), _("Invalid channel file."), NULL);

	return (res == 1 ? 0 : -1);
}



///	FILE SELECTION WINDOW

static int anim_mode = ANM_COMP - ANM_RAW;

typedef struct {
	int is_anim;
	char *what;
	void **lload, **load1, **explode;
	void **res;
} animfile_dd;

static char *modes_txt[] = { _("Raw frames"), _("Composited frames"),
		_("Composited frames with nonzero delay") };

#define WBbase animfile_dd
static void *animfile_code[] = {
	WINDOWm(_("Load Frames")),
	MLABELcp(what),
	EQBOXB, // !!! why not HBOXB ?
	REF(lload), BUTTON(_("Load into Layers"), dialog_event), FOCUS,
	WDONE,
	BORDER(RPACK, 0),
	IF(is_anim), RPACKv(modes_txt, 3, 0, anim_mode),
	HSEP,
	EQBOXB,
	REF(load1), CANCELBTN(_("Load First Frame"), dialog_event),
	REF(explode), BUTTON(_("Explode Frames"), dialog_event),
#ifndef WIN32
	IF(is_anim), BUTTON(_("View Animation"), dialog_event),
#endif
	WDONE,
	RAISED, WDIALOG(res)
};
#undef WBbase

static int anim_file_dialog(int ftype, int is_anim)
{
	animfile_dd tdata, *dt;
	void **res, **where;
	char *tmp;
	int i;


	tdata.is_anim = is_anim;
	tmp = g_strdup_printf(is_anim ? __("This is an animated %s file.") :
		__("This is a multipage %s file."),
		file_formats[ftype & FTM_FTYPE].name);
	tdata.what = tmp;
	res = run_create(animfile_code, &tdata, sizeof(tdata)); // run dialog
	g_free(tmp);

	/* Retrieve results */
	run_query(res);
	dt = GET_DDATA(res);
	where = origin_slot(dt->res);
	i = where == dt->lload ? 3 : where == dt->load1 ? 0 :
		where == dt->explode ? 1 : 2;
	run_destroy(res);

	return (i);
}

/* A PSD with layers: flattened image, or the layers */
typedef struct {
	char *what;
	void **lload, **flat;
	void **res;
} psdfile_dd;

#define WBbase psdfile_dd
static void *psdfile_code[] = {
	WINDOWm(_("Layered file")),
	MLABELcp(what),
	HSEP,
	EQBOXB,
	REF(lload), BUTTON(_("Load into Layers"), dialog_event), FOCUS,
	REF(flat), CANCELBTN(_("Load Flattened Image"), dialog_event),
	WDONE,
	RAISED, WDIALOG(res)
};
#undef WBbase

static int psd_forced; // Set when the question was already asked: 0, 1 flat, 3 layers

static int psd_file_dialog(int ftype)
{
	if (psd_forced) /* Already answered by the open-file choice */
	{
		int r = psd_forced;

		psd_forced = 0;
		return (r == 3 ? 3 : 0); // 1 (flat image) must not mean "explode"
	}
	psdfile_dd tdata, *dt;
	void **res, **where;
	char *tmp;
	int i;


	tdata.what = tmp = g_strdup_printf(__("This is a layered %s file."),
		file_formats[ftype & FTM_FTYPE].name);
	res = run_create(psdfile_code, &tdata, sizeof(tdata)); // run dialog
	g_free(tmp);

	run_query(res);
	dt = GET_DDATA(res);
	where = origin_slot(dt->res);
	i = where == dt->lload ? 3 : 0;
	run_destroy(res);

	return (i);
}

static void handle_file_error(int res)
{
	char mess[256], *txt = NULL;

	/* Image was too large for OS */
	if (res == FILE_MEM_ERROR) memory_errors(1);
	else if (res == TOO_BIG)
		snprintf(txt = mess, 250, __("File is too big, must be <= to width=%i height=%i"), MAX_WIDTH, MAX_HEIGHT);
	else if (res == EXPLODE_FAILED)
		txt = _("Unable to explode frames");
	else if (res <= 0)
		txt = _("Unable to load file");
	else if (res == FILE_LIB_ERROR)
		txt = _("The file import library had to terminate due to a problem with the file (possibly corrupt image data or a truncated file). I have managed to load some data as the header seemed fine, but I would suggest you save this image to a new file to ensure this does not happen again.");
	else if (res == FILE_TOO_LONG)
		txt = _("The animation is too long to load all of it into layers.");
	else if (res == FILE_EXP_BREAK)
		txt = _("Could not explode all the frames in the animation.");
	if (txt) alert_box(_("Error"), txt, NULL);
}

typedef struct {
	char *what;
	void **ok, **res;
	int w, h;
} scale_dd;

#define WBbase scale_dd
static void *scale_code[] = {
	WINDOWm(_("Size")),
	MLABELpx(what, 5, 5, 4),
	TABLE2(2),
	TSPIN(_("Width"), w, 0, MAX_WIDTH),
	TSPIN(_("Height"), h, 0, MAX_HEIGHT),
	WDONE,
	HSEP,
	EQBOXB,
	CANCELBTN(_("Cancel"), dialog_event),
	REF(ok), OKBTN(_("OK"), dialog_event),
	WDONE,
	RAISED, WDIALOG(res)
};
#undef WBbase

static void scale_file_dialog(int ftype, int *w, int *h)
{
	scale_dd tdata, *dt;
	void **res;
	char *tmp;


	memset(&tdata, 0, sizeof(tdata));
	tdata.what = tmp = g_strdup_printf(__("This is a scalable %s file."),
		file_formats[ftype & FTM_FTYPE].name);
	res = run_create(scale_code, &tdata, sizeof(tdata)); // run dialog
	g_free(tmp);

	/* Retrieve results */
	run_query(res);
	dt = GET_DDATA(res);
	if (origin_slot(dt->res) == dt->ok) *w = dt->w , *h = dt->h;
	run_destroy(res);
}

typedef struct {
	void **pathbox;
	char *title, **ftnames, **tiffnames;
	char *frames_name, *ex_path;
	int frames_ftype, frames_anim, load_lr;
	int mode, fpmode;
	int fmask, ftype, ftypes[NUM_FTYPES];
	int need_save, need_anim, need_undo, need_icc, script;
	int jpeg_c, png_c, tga_c, jp2_c, xtrans[3], xx[3], xy[3];
	int tiff_m, lzma_c, zstd_c;
	int webp_p, webp_q, webp_c;
	int avif_q, avif_s;
	int jxl_q, jxl_e;
	int pdf_p, pdf_q, pdf_t, pdf_i, pdf_g, pdf_l0, show_ft, has_layers;
	char **pdfnames, **pdfinames, **pdfpnames;
	int lbm_c, lbm_p;
	int gif_delay, undo, icc;
	int w, h;
	/* Note: filename is in system encoding */
	char filename[PATHBUF];
} fselector_dd;

/* Name a layer after a file: its name without the extension */
static void layer_name_from_file(int l, const char *fname)
{
	char nm[LAYER_NAMELEN], *dot, *base = strrchr(fname, DIR_SEP);

	base = base ? base + 1 : (char *)fname;
	strncpy0(nm, base, LAYER_NAMELEN);
	dot = strrchr(nm, '.');
	if (dot && (dot != nm)) *dot = 0;
	strncpy0(layer_table[l].name, nm, LAYER_NAMELEN);
}

int do_a_load_x(char *fname, int undo, void *v)
{
	char real_fname[PATHBUF];
	int res, ftype, mult = 0, w = 0, h = 0, got_frame1 = FALSE;
	char *vtmp = NULL;


	resolve_path(real_fname, PATHBUF, fname);

	/* A video (MP4, WebM ...): the chosen excerpt becomes the layers,
	 * replacing everything. ffmpeg writes it as a temporary APNG which is
	 * then loaded as an animation (a layer per image) */
	if (!script_cmds && video_file_name(real_fname))
	{
		vtmp = video_import(real_fname);
		if (!vtmp) return (1);	/* Cancelled or failed: nothing changed */
		ftype = FT_PNG;
	}
	else ftype = layers_is_zip_name(real_fname) ? FT_LAYERS1 :
		detect_image_format(real_fname);

	if ((ftype < 0) || (ftype == FT_NONE))
	{
		alert_box(_("Error"), ftype < 0 ? _("Cannot open file") :
			_("Unsupported file format"), NULL);
		return (1);
	}

	set_image(FALSE);

	if (vtmp)
	{
		layers_video_load = TRUE;
		mult = res = load_to_layers(vtmp, FT_PNG, ANM_COMP);
		video_import_cleanup(vtmp);
	}
	else if (ftype == FT_LAYERS1) mult = res = load_layers_any(real_fname);
	else
	{
		if (script_cmds && v)
		{
			fselector_dd *dt = v;
			w = dt->w;
			h = dt->h;
		}
		else if (!script_cmds && (file_formats[ftype].flags & FF_SCALE))
			scale_file_dialog(ftype, &w, &h);
		res = load_image_scale(real_fname, FS_PNG_LOAD,
			ftype | (undo ? FTM_UNDO : 0), w, h);
	}

	/* Multiframe file was loaded so tell user */
	if ((res == FILE_HAS_FRAMES) || (res == FILE_HAS_ANIM))
	{
		int i, is_anim = res == FILE_HAS_ANIM;

		/* First frame was loaded OK */
		got_frame1 = ((ftype & FTM_FTYPE) != FT_PSD) && ((ftype & FTM_FTYPE) != FT_XCF); // PSD: whole image is there
		res = 1;

		/* Don't ask user in viewer mode */
// !!! When implemented, load as frameset & run animation in that case instead
		if (viewer_mode && view_image_only) i = 0;
		/* Don't ask in script mode too */
		else if (script_cmds && v)
		{
			fselector_dd *dt = v;
			i = dt->ex_path ? -1 : dt->load_lr ? 3 : 0;
		}
		else if (script_cmds) i = 0;
		else if (((ftype & FTM_FTYPE) == FT_PSD) || ((ftype & FTM_FTYPE) == FT_XCF))
			i = psd_file_dialog(ftype);
		else i = anim_file_dialog(ftype, is_anim);
		is_anim = is_anim ? anim_mode + ANM_RAW : ANM_PAGE;

		if (i == 3)
		{
			/* Make current layer, with first frame in it, background */
			if (layer_selected)
			{
				/* Simply swap layer data pointers */
				layer_image *tip = layer_table[layer_selected].image;
				layer_table[layer_selected].image = layer_table[0].image;
				layer_table[0].image = tip;
				layer_selected = 0;
			}
			mult = res = load_to_layers(real_fname, ftype, is_anim);
		}
		else if (i == -1) /* Explode frames into preset directory */
		{
			fselector_dd *dt = v;
			i = dt->ftypes[dt->ftype];
			res = explode_frames(dt->ex_path, is_anim, real_fname,
				ftype, i == FT_NONE ? ftype : i);
		}
		else if (i == 1) /* Ask for directory to explode frames to */
		{
			void *xdata[3];

			/* Needed when starting new mtpaint process later */
			xdata[0] = real_fname;
			xdata[1] = (void *)ftype;
			xdata[2] = (void *)is_anim;
			file_selector_x(FS_EXPLODE_FRAMES, xdata);
		}
		else if (i == 2) run_def_action(ftype == FT_WEBP ? DA_WEBP_PLAY :
			ftype == FT_PNG ? DA_APNG_PLAY : DA_GIF_PLAY, real_fname, NULL, 0);
	}

	/* An error happened */
	if (res != 1)
	{
		handle_file_error(res);
		if ((res <= 0) && !got_frame1) // Hard error
		{
			set_image(TRUE);
			return (1);
		}
	}

	/* Whether we loaded something or failed to, old image is gone anyway */
	if (!script_cmds) register_file(real_fname); // Ignore what scripts do
	if (mult <= 0) /* A single image */
	{
		char *nm = NULL;
		/* To prevent 1st frame overwriting a multiframe file */
		if (got_frame1) nm = tailed_name(NULL, real_fname, ".000", PATHBUF);
		set_new_filename(layer_selected, nm ? nm : real_fname);
		free(nm);
		layer_name_from_file(layer_selected, real_fname);
		layer_refresh_list(layer_selected);

		if ( layers_total>0 )
			layers_notify_changed(); // We loaded an image into the layers, so notify change
	}
	else /* A whole bunch of layers */
	{
//		pressed_layers();
		// A layers file (.mtpz) opens in the main editor alone: the split
		// view is shown only on request ("V" key, View menu)
	}

	/* Show new image */
	if (!undo) reset_tools();
	else // No reason to reset tools in undoable mode
	{
		notify_unchanged(NULL);
		update_stuff(UPD_ALL);
	}

	set_image(TRUE);
	return (0);
}

int check_file( char *fname )		// Does file already exist?  Ask if OK to overwrite
{
	char *msg, *f8;
	int res = 0;

	if ( valid_file(fname) == 0 )
	{
		f8 = gtkuncpy(NULL, fname, 0);
		msg = g_strdup_printf(__("File: %s already exists. Do you want to overwrite it?"), f8);
		res = alert_box(_("File Found"), msg, _("NO"), _("YES"), NULL) != 2;
		g_free(msg);
		g_free(f8);
	}

	return (res);
}

/* Load an image as a new layer, on top */
static int add_image_as_layer(char *fname, int ftype)
{
	char real_fname[PATHBUF];

	if (layers_total >= MAX_LAYERS)
	{
		alert_box(_("Error"), _("Too many layers"), NULL);
		return (1);
	}
	resolve_path(real_fname, PATHBUF, fname);
	set_image(FALSE);
	if (!layer_add(0, 0, 1, 0, mem_pal_def, 0))
	{
		set_image(TRUE);
		return (1);
	}
	if (load_image(real_fname, FS_LAYER_LOAD, ftype) != 1)
	{
		layer_delete(layers_total);
		layer_refresh_list(layers_total);
		layers_notify_changed();
		set_image(TRUE);
		return (1);
	}
	register_file(real_fname);
	set_new_filename(layers_total, real_fname);
	layer_name_from_file(layers_total, real_fname);
	layer_refresh_list(layers_total);
	layers_notify_changed();
	set_image(TRUE);
	return (0);
}

static void choice_clicked(GtkWidget *btn, gpointer data)
{
	gtk_dialog_response(GTK_DIALOG(g_object_get_data(G_OBJECT(btn), "dlg")),
		GPOINTER_TO_INT(data));
}

/* Opening a file when an image or composition is already there. The choices
 * are a column of buttons (the alert box has only two):
 * 1 = cancel, 2 = add as layer, 4 = add its layers (layered file),
 * 3 = replace the current layer (or the image if there is only one),
 * 6 = replace the whole composition, 5 = replace by the layers of the file */
static int open_choice_dialog(int layered, int changed)
{
	GtkWidget *dlg, *lab, *box, *btn;
	char txt[600], *labels[6];
	int ids[6], i, n = 0, res;

	snprintf(txt, sizeof(txt), "%s\n\n%s", gettext("An image is already open. What do you want to do with the new one?"),
		changed ? gettext("The current image is NOT saved: replacing it loses its changes.") :
		gettext("The current image is already saved."));

	labels[n] = gettext("Add as layer"); ids[n++] = 2;
	if (layered) { labels[n] = gettext("Add its layers"); ids[n++] = 4; }
	if (!layers_total)
	{
		if (layered)
		{
			labels[n] = gettext("Replace with flattened image"); ids[n++] = 3;
			labels[n] = gettext("Replace with its layers"); ids[n++] = 5;
		}
		else
		{
			labels[n] = changed ? gettext("Replace (lose changes)") :
				gettext("Replace the current image");
			ids[n++] = 3;
		}
	}
	else
	{
		labels[n] = gettext("Replace the current layer"); ids[n++] = 3;
		if (layered)
		{
			labels[n] = gettext("Replace the whole composition with the flattened image");
			ids[n++] = 6;
			labels[n] = gettext("Replace the whole composition with its layers");
			ids[n++] = 5;
		}
		else
		{
			labels[n] = gettext("Replace the whole composition"); ids[n++] = 6;
		}
	}

	dlg = gtk_dialog_new_with_buttons(gettext("Open image"), NULL,
		GTK_DIALOG_MODAL, gettext("Cancel"), 1, NULL);
	lab = gtk_label_new(txt);
	gtk_label_set_line_wrap(GTK_LABEL(lab), TRUE);
	gtk_widget_set_margin_start(lab, 12);
	gtk_widget_set_margin_end(lab, 12);
	gtk_widget_set_margin_top(lab, 12);
	gtk_widget_set_margin_bottom(lab, 8);
	box = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
	gtk_box_pack_start(GTK_BOX(box), lab, TRUE, TRUE, 0);
	for (i = 0; i < n; i++)
	{
		btn = gtk_button_new_with_label(labels[i]);
		gtk_widget_set_margin_start(btn, 12);
		gtk_widget_set_margin_end(btn, 12);
		gtk_widget_set_margin_bottom(btn, 4);
		g_object_set_data(G_OBJECT(btn), "dlg", dlg);
		g_signal_connect(btn, "clicked", G_CALLBACK(choice_clicked),
			GINT_TO_POINTER(ids[i]));
		gtk_box_pack_start(GTK_BOX(box), btn, FALSE, FALSE, 0);
		if (!i) gtk_widget_grab_focus(btn);
	}
	gtk_widget_show_all(dlg);
	res = gtk_dialog_run(GTK_DIALOG(dlg));
	gtk_widget_destroy(dlg);
	for (i = 0; i < n; i++) if (ids[i] == res) return (res);
	return (1);
}

/* Layers of a file on top of the current ones */
static int add_file_layers(char *fname, int ftype)
{
	char real_fname[PATHBUF];
	int res;

	resolve_path(real_fname, PATHBUF, fname);
	set_image(FALSE);
	res = layers_add_file(real_fname, ftype);
	if (!res) register_file(real_fname);
	set_image(TRUE);
	return (res);
}

/* Opening an image when one is already there: replace it, or add a layer?
 * Returns 1 if nothing was done (cancelled), 0 if loaded */
int open_image_choice(char *fname, int undo, void *v)
{
	char real_fname[PATHBUF];
	int ftype, busy = mem_filename || (layers_total > 0) || mem_changed;

	if (!script_cmds && busy)
	{
		resolve_path(real_fname, PATHBUF, fname);
		ftype = video_file_name(real_fname) || layers_is_zip_name(real_fname) ?
			FT_NONE : detect_image_format(real_fname);
		if ((ftype > 0) && (ftype != FT_NONE) && (ftype != FT_LAYERS1))
		{
			if (((ftype == FT_PSD) || (ftype == FT_XCF)) &&
				(image_file_layers(real_fname, ftype) > 1))
			{
				int r = open_choice_dialog(1, layers_total ?
					layers_any_changed() : mem_changed);

				switch (r)
				{
				case 2: return (add_image_as_layer(fname, ftype));
				case 4: return (add_file_layers(fname, ftype));
				case 6: layers_close_all(); // Warned of the loss
					/* Fallthrough */
				case 3: case 5:
					psd_forced = r == 5 ? 3 : 1;
					r = do_a_load_x(fname, undo, v);
					psd_forced = 0;
					return (r);
				default: return (1);
				}
			}
			switch (open_choice_dialog(0, layers_total ?
				layers_any_changed() : mem_changed))
			{
			case 2: return (add_image_as_layer(fname, ftype));
			case 6: layers_close_all(); // Warned of the loss
				/* Fallthrough */
			case 3: return (do_a_load_x(fname, undo, v)); // Warned of the loss
			default: return (1);
			}
		}
		/* Not a plain image (layers file, video): the usual warning */
		if ((layers_total ? check_layers_for_changes() :
			check_for_changes()) == 1) return (1);
	}
	return (do_a_load_x(fname, undo, v));
}

static char *pdf_names[4], *pdf_inames[4], *pdf_pnames[3];

static void change_image_format(fselector_dd *dt, void **wdata, int what,
	void **where)
{
	int ftype;
	unsigned int xflags;

	if (!dt->need_save) return; // no use
	cmd_read(where, dt);
	ftype = dt->ftypes[dt->ftype];
	xflags = ftype != FT_TIFF ? file_formats[ftype].xflags :
		tiff_formats[dt->tiff_m].xflags;
	if (ftype == FT_WEBP) xflags |= dt->webp_p ? XF_COMPV8 : XF_COMPV8L;
	if ((ftype == FT_LBM) && (dt->fmask & FF_IDX)) xflags |= XF_PBM;

	/* Hide/show name/value widget pairs */
	cmd_setv(wdata, (void *)xflags, WDATA_ACTMAP);
}

/* The layer 0 option only matters with one page per layer */
static void pdf_pages_changed(fselector_dd *dt, void **wdata, int what,
	void **where)
{
	cmd_read(where, dt);
	cmd_setv(wdata, (void *)(XF_COMPPDF | (dt->pdf_g ? XF_PDFL0 : 0)), WDATA_ACTMAP);
}

int ftype_selector(int mask, char *ext, int def, char **names, int *ftypes)
{
	fformat *ff;
	int i, j, k, l, ft_sort[NUM_FTYPES], ft_key[NUM_FTYPES];

	ft_key[0] = ft_sort[0] = 0;
	k = def == FT_NONE;	// Include FT_NONE if default
	for (i = 0; i < NUM_FTYPES; i++)	// Populate sorted filetype list
	{
		ff = file_formats + i;
		if (ff->flags & FF_NOSAVE) continue;
		if (!(ff->flags & mask)) continue;
		/* Old formats stay out of the list, unless it is the current one */
		if ((ff->flags & FF_OLD) && (i != def)) continue;
		/* Write-only formats (PDF) only on request, and then alone */
		if (!(ff->flags & FF_WONLY) != !(mask & FF_WONLY)) continue;
		l = (ff->name[0] << 16) + (ff->name[1] << 8) + ff->name[2];
		for (j = k; j > 0; j--)
		{
			if (ft_key[j - 1] < l) break;
			ft_sort[j] = ft_sort[j - 1];
			ft_key[j] = ft_key[j - 1];
		}
		ft_key[j] = l;
		ft_sort[j] = i;
		k++;
	}
	j = -1;
	for (l = 0; l < k; l++)		// Prepare to generate option menu
	{
		i = ft_sort[l];
		if ((j < 0) && (i == def)) j = l;	// Default type if not saved yet
		ff = file_formats + i;
		if (!strncasecmp(ext, ff->ext, LONGEST_EXT) || (ff->ext2[0] &&
			!strncasecmp(ext, ff->ext2, LONGEST_EXT))) j = l;
		names[l] = ff->name;
	}

	names[k] = NULL;
	memcpy(ftypes, ft_sort, sizeof(int) * k);
	return (j);
}

int tiff_type_selector(int mask, int def, char **names)
{
	int i, n;

	for (n = i = 0; tiff_formats[i].name; i++)
	{
		names[i] = "";
		if (tiff_formats[i].flags & mask)
		{
			names[i] = tiff_formats[i].name;
			if (i == def) n = i;
		}
	}
	names[i] = NULL;
	return (n);
}

void init_ls_settings(ls_settings *settings, void **wdata)
{
	png_color *pal = mem_pal;

	/* Set defaults */
	memset(settings, 0, sizeof(ls_settings));
	settings->ftype = FT_NONE;
	settings->xpm_trans = mem_xpm_trans;
	settings->hot_x = mem_xbm_hot_x;
	settings->hot_y = mem_xbm_hot_y;
	settings->req_w = settings->req_h = 0;
	settings->jpeg_quality = jpeg_quality;
	settings->png_compression = png_compression;
	settings->lzma_preset = lzma_preset;
	settings->zstd_level = zstd_level;
	settings->tiff_type = -1; /* Use default */
	settings->tga_RLE = tga_RLE;
	settings->jp2_rate = jp2_rate;
	settings->webp_preset = webp_preset;
	settings->webp_quality = webp_quality;
	settings->webp_compression = webp_compression;
	settings->avif_quality = avif_quality;
	settings->avif_speed = avif_speed;
	settings->jxl_quality = jxl_quality;
	settings->jxl_effort = jxl_effort;
	settings->pdf_ppp = pdf_ppp;
	settings->pdf_quality = pdf_quality;
	settings->pdf_type = pdf_type;
	settings->pdf_intent = pdf_intent;
	settings->pdf_pages = pdf_pages;
	settings->pdf_layer0 = TRUE;	/* Never remembered: a choice made at each export */
	settings->lbm_pack = lbm_pack;
	settings->lbm_pbm = lbm_pbm;
	settings->gif_delay = preserved_gif_delay;

	/* Read in settings */
	if (wdata)
	{
		fselector_dd *dt = GET_DDATA(wdata);
		settings->xpm_trans = dt->xtrans[0];
		settings->hot_x = dt->xx[0];
		settings->hot_y = dt->xy[0];
		settings->jpeg_quality = dt->jpeg_c;
		settings->png_compression = dt->png_c;
		settings->lzma_preset = dt->lzma_c;
		settings->zstd_level = dt->zstd_c;
		settings->tiff_type = dt->tiff_m;
		settings->tga_RLE = dt->tga_c;
		settings->jp2_rate = dt->jp2_c;
		settings->webp_preset = dt->webp_p;
		settings->webp_quality = dt->webp_q;
		settings->webp_compression = dt->webp_c;
		settings->avif_quality = dt->avif_q;
		settings->avif_speed = dt->avif_s;
		settings->jxl_quality = dt->jxl_q;
		settings->jxl_effort = dt->jxl_e;
		settings->pdf_ppp = dt->pdf_p;
		settings->pdf_quality = dt->pdf_q;
		settings->pdf_type = dt->pdf_t;
		settings->pdf_intent = dt->pdf_i;
		settings->pdf_pages = dt->pdf_g;
		settings->pdf_layer0 = dt->pdf_l0;
		settings->lbm_pack = dt->lbm_c;
		settings->lbm_pbm = dt->lbm_p;
		settings->gif_delay = dt->gif_delay;

		settings->mode = dt->mode;
		settings->ftype = dt->fmask ? dt->ftypes[dt->ftype] :
			/* For animation, hardcoded GIF format for now */
			dt->mode == FS_EXPORT_GIF ? FT_GIF : FT_NONE;

		undo_load = dt->undo;
#ifdef U_LCMS
		apply_icc = dt->icc;
#endif
		// Use background's palette
		if ((dt->mode == FS_COMPOSITE_SAVE) && layer_selected)
			pal = layer_table[0].image->image_.pal;
	}

	/* Default expansion of xpm_trans */
	settings->rgb_trans = settings->xpm_trans < 0 ? -1 :
		PNG_2_INT(pal[settings->xpm_trans]);
}

static void store_ls_settings(ls_settings *settings)
{
	int ftype = settings->ftype, ttype = settings->tiff_type;
	unsigned int xflags = (ftype == FT_TIFF) && (ttype >= 0) ?
		tiff_formats[ttype].xflags : file_formats[ftype].xflags;

	switch (settings->mode)
	{
	case FS_PNG_SAVE:
	case FS_PDF_EXPORT:
		if (xflags & XF_TRANS)
			mem_set_trans(settings->xpm_trans);
		if (xflags & XF_SPOT)
		{
			mem_xbm_hot_x = settings->hot_x;
			mem_xbm_hot_y = settings->hot_y;
		}
		// Fallthrough
	case FS_CHANNEL_SAVE:
	case FS_COMPOSITE_SAVE:
		if (xflags & XF_COMPJ)
			jpeg_quality = settings->jpeg_quality;
		if (xflags & (XF_COMPZ | XF_COMPZT))
			png_compression = settings->png_compression;
		if (xflags & XF_COMPLZ)
			lzma_preset = settings->lzma_preset;
		if (xflags & XF_COMPZS)
			zstd_level = settings->zstd_level;
		if (xflags & XF_COMPR)
			tga_RLE = settings->tga_RLE;
		if (xflags & XF_COMPJ2)
			jp2_rate = settings->jp2_rate;
		if (xflags & XF_COMPW)
		{
			webp_preset = settings->webp_preset;
			if (webp_preset) webp_quality = settings->webp_quality;
			else webp_compression = settings->webp_compression;
		}
		if (xflags & XF_COMPWT) webp_quality = settings->webp_quality;
		if (xflags & XF_COMPAV)
		{
			avif_quality = settings->avif_quality;
			avif_speed = settings->avif_speed;
		}
		if (xflags & XF_COMPJXL)
		{
			jxl_quality = settings->jxl_quality;
			jxl_effort = settings->jxl_effort;
		}
		if (xflags & XF_COMPPDF)
		{
			pdf_ppp = settings->pdf_ppp;
			pdf_quality = settings->pdf_quality;
			pdf_type = settings->pdf_type;
			pdf_intent = settings->pdf_intent;
			pdf_pages = settings->pdf_pages;
		}
		if ((xflags & XF_COMPT) && (ttype >= 0))
		{
			/* Remember selection for incompatible types separately;
			 * image is not set up yet, so use the mode instead */
			*(settings->mode == FS_COMPOSITE_SAVE ? &tiff_rtype :
				(settings->mode == FS_CHANNEL_SAVE) &&
				(mem_channel != CHN_IMAGE) ? &tiff_itype :
				mem_img_bpp == 3 ? &tiff_rtype :
				mem_cols > 2 ? &tiff_itype : &tiff_btype) = ttype;
		}
		if (xflags & XF_COMPRL) lbm_pack = settings->lbm_pack;
		/* !!! XF_PBM is only for indexed LBMs, but a complicated check
		 * for that like for TIFFs above would add nothing of value here */
		if (ftype == FT_LBM) lbm_pbm = settings->lbm_pbm;
		break;
	case FS_EXPORT_GIF:
		preserved_gif_delay = settings->gif_delay;
		break;
	}
}

static void fs_ok(fselector_dd *dt, void **wdata)
{
	ls_settings settings;
	char fname[PATHTXT], *msg, *f8;
	char *c, *ext, *ext2, *gif, *gif2;
	int i, j, res, redo = 1;

	run_query(wdata);
	/* Pick up extra info */
	init_ls_settings(&settings, wdata);

	/* Looks better if no dialog under progressbar */
	cmd_showhide(GET_WINDOW(wdata), FALSE);

	/* File extension */
	cmd_peekv(GET_WINDOW(wdata), fname, PATHTXT, FPICK_RAW); // raw filename
	c = strrchr(fname, '.');
	while (TRUE)
	{
		/* Cut the extension off */
		if ((settings.mode == FS_CLIP_FILE) ||
			(settings.mode == FS_EXPLODE_FRAMES) ||
			(settings.mode == FS_EXPORT_UNDO) ||
			(settings.mode == FS_EXPORT_UNDO2))
		{
			if (!c) break;
			*c = '\0';
		}
		/* Modify the file extension if needed */
		else if (settings.mode == FS_PNG_LOAD) break;
		else
		{
			ext = file_formats[settings.ftype].ext;
			if (!ext[0]) break;
		
			if (c) /* There is an extension */
			{
				/* Same extension? */
				if (!strncasecmp(c + 1, ext, 256)) break;
				/* Alternate extension? */
				ext2 = file_formats[settings.ftype].ext2;
				if (ext2[0] && !strncasecmp(c + 1, ext2, 256))
					break;
				/* Another file type? */
				for (i = 0; i < NUM_FTYPES; i++)
				{
					if (strncasecmp(c + 1, file_formats[i].ext, 256) &&
						strncasecmp(c + 1, file_formats[i].ext2, 256))
						continue;
					/* Truncate */
					*c = '\0';
					break;
				}
			}
			i = strlen(fname);
			j = strlen(ext);
			if (i + j >= PATHTXT - 1) break; /* Too long */
			fname[i] = '.';
			strncpy(fname + i + 1, ext, j + 1);
		}
		cmd_setv(GET_WINDOW(wdata), fname, FPICK_RAW); // raw filename
		break;
	}

	/* Get filename the proper way, in system filename encoding */
	cmd_read(GET_WINDOW(wdata), dt);

	switch (settings.mode)
	{
	case FS_PNG_LOAD:
		if (open_image_choice(dt->filename, undo_load, dt) == 1) break;
		redo = 0;
		break;
	case FS_PDF_EXPORT:
		if (check_file(dt->filename)) break;
		if (settings.pdf_pages && (layers_total > 0))
		{
			int k, vis = 0;

			for (k = !settings.pdf_layer0; k <= layers_total; k++) vis += !!layer_table[k].visible;
			if (!vis)
			{
				alert_box(_("Error"), _("No visible layer to export."), NULL);
				break;
			}
		}
		if ((settings.pdf_type > 0) && pdf_check_profiles(settings.pdf_type, settings.pdf_intent))
		{
			alert_box(_("Error"), _("CMYK profile paths are not configured.\nSet them in Preferences, under the \"Paths\" tab."), NULL);
			break;
		}
		store_ls_settings(&settings);	// Update data in memory
		if (gui_save(dt->filename, &settings) < 0) break;
		if (settings.pdf_type > 0)
		{
			char pname[PATHBUF], *m, *m2;

			pdf_profile_name(pname, PATHBUF, settings.pdf_type, settings.pdf_intent);
			m = g_strdup_printf(_("%s - output intent: %s"),
				settings.pdf_type == 1 ? "PDF/X-4" : "PDF/X-1a:2003", pname);
			if (pdf_info_pages == 1)
				m2 = g_strdup_printf(_("%d ppp - %.1f x %.1f cm"),
					settings.pdf_ppp, pdf_info_w, pdf_info_h);
			else if (pdf_info_same)
				m2 = g_strdup_printf(_("%d pages - %d ppp - %.1f x %.1f cm each"),
					pdf_info_pages, settings.pdf_ppp, pdf_info_w, pdf_info_h);
			else m2 = g_strdup_printf(_("%d pages - %d ppp - various sizes (first page: %.1f x %.1f cm)"),
					pdf_info_pages, settings.pdf_ppp, pdf_info_w, pdf_info_h);
			{
				char *all = g_strconcat(m, "\n", m2, NULL);

				alert_box(_("Success"), all, NULL);
				g_free(all);
			}
			g_free(m2);
			g_free(m);
		}
		redo = 0;
		break;
	case FS_PNG_SAVE:
		if (check_file(dt->filename)) break;
		store_ls_settings(&settings);	// Update data in memory
		if (gui_save(dt->filename, &settings) < 0) break;
		if (layers_total > 0)
		{
			/* Filename has changed so layers file needs re-saving to be correct */
			if (!mem_filename || strcmp(dt->filename, mem_filename))
				layers_notify_changed();
		}
		set_new_filename(layer_selected, dt->filename);
		redo = 0;
		break;
	case FS_PALETTE_LOAD:
		if (load_pal(dt->filename)) break;
		notify_changed();
		redo = 0;
		break;
	case FS_PALETTE_SAVE:
		if (check_file(dt->filename)) break;
		settings.pal = mem_pal;
		settings.colors = mem_cols;
		redo = 2;
		if (save_image(dt->filename, &settings)) break;
		redo = 0;
		break;
	case FS_CLIP_FILE:
	case FS_SELECT_FILE:
	case FS_SELECT_DIR:
		if (dt->pathbox) cmd_setv(dt->pathbox, dt->filename, PATH_VALUE);
		redo = 0;
		break;
	case FS_EXPORT_UNDO:
	case FS_EXPORT_UNDO2:
		if (export_undo(dt->filename, &settings))
			alert_box(_("Error"), _("Unable to export undo images"), NULL);
		redo = 0;
		break;
	case FS_EXPORT_ASCII:
		if (check_file(dt->filename)) break;
		if (export_ascii(dt->filename))
			alert_box(_("Error"), _("Unable to export ASCII file"), NULL);
		redo = 0;
		break;
	case FS_LAYER_SAVE:
	{
		/* Always an .apop file: add the extension if it is missing */
		char fn[PATHBUF];
		size_t l = strlen(dt->filename);

		if ((l > 4) && !g_ascii_strcasecmp(dt->filename + l - 4, ".txt"))
			l -= 4;
		snprintf(fn, PATHBUF, "%.*s%s", (int)l, dt->filename,
			layers_is_zip_name(dt->filename) ? "" : ".apop");
		if (check_file(fn)) break;
		if (save_layers(fn) != 1) break;
		redo = 0;
		break;
	}
	case FS_LUT_SAVE:
	{
		char fn[PATHBUF];
		size_t l = strlen(dt->filename);

		snprintf(fn, PATHBUF, "%s%s", dt->filename,
			(l > 5) && !g_ascii_strcasecmp(dt->filename + l - 5, ".cube") ? "" : ".cube");
		if (check_file(fn)) break;
		if (brcosa_save_look(fn))
		{
			char *msg = g_strdup_printf(__("Unable to save file: %s"), fn);

			alert_box(_("Error"), msg, NULL);
			g_free(msg);
			break;
		}
		redo = 0;
		break;
	}
	case FS_EXPLODE_FRAMES:
		gif = dt->frames_name;
		res = dt->frames_ftype;
		i = dt->frames_anim;
		res = explode_frames(dt->filename, i, gif, res, settings.ftype);
		if (res != 1) handle_file_error(res);
		if (res > 0) // Success or nonfatal error
		{
			c = strrchr(gif, DIR_SEP);
			if (!c) c = gif;
			else c++;
			c = file_in_dir(NULL, dt->filename, c, PATHBUF);
			run_def_action(DA_GIF_EDIT, c, NULL, preserved_gif_delay);
			free(c);
			redo = 0;
		}
		break;
	case FS_EXPORT_GIF:
		if (check_file(dt->filename)) break;
		store_ls_settings(&settings);	// Update data in memory
		gif2 = g_strdup(mem_filename);	// Guaranteed to be non-NULL
		for (i = strlen(gif2) - 1; i >= 0; i--)
		{
			if (gif2[i] == DIR_SEP) break;
			if ((unsigned char)(gif2[i] - '0') <= 9) gif2[i] = '?';
		}
		if (!run_def_action(DA_GIF_CREATE, gif2, dt->filename, settings.gif_delay) &&
			!cmd_mode) /* Don't launch GUI from commandline */
			run_def_action(DA_GIF_PLAY, dt->filename, NULL, 0);
		g_free(gif2);
		redo = 0;
		break;
	case FS_CHANNEL_LOAD:
		if (populate_channel(dt->filename)) break;
		redo = 0;
		break;
	case FS_CHANNEL_SAVE:
		if (check_file(dt->filename)) break;
		store_ls_settings(&settings);	// Update data in memory
		settings.img[CHN_IMAGE] = mem_img[mem_channel];
		settings.width = mem_width;
		settings.height = mem_height;
		if (mem_channel == CHN_IMAGE)
		{
			settings.pal = mem_pal;
			settings.bpp = mem_img_bpp;
			settings.colors = mem_cols;
		}
		else
		{
			settings.pal = NULL; /* Greyscale one 'll be created */
			settings.bpp = 1;
			settings.colors = 256;
			settings.xpm_trans = -1;
		}
		redo = 2;
		if (save_image(dt->filename, &settings)) break;
		redo = 0;
		break;
	case FS_COMPOSITE_SAVE:
		if (check_file(dt->filename)) break;
		store_ls_settings(&settings);	// Update data in memory
		redo = 2;
		if (layer_save_composite(dt->filename, &settings)) break;
		redo = 0;
		break;
	default: // Paranoia
		redo = 0;
		break;
	}

	if (redo > 1) /* Report error */
	{
		f8 = gtkuncpy(NULL, dt->filename, 0);
		msg = g_strdup_printf(__("Unable to save file: %s"), f8);
		alert_box(_("Error"), msg, NULL);
		g_free(msg);
		g_free(f8);
	}
	if (redo && !script_cmds) /* Redo */
	{
		cmd_showhide(GET_WINDOW(wdata), TRUE);
		return;
	}
	/* Done */
	user_break |= redo; // Paranoia
	update_menus();
	run_destroy(wdata);
}

#define WBbase fselector_dd
static void *fselector_code[] = {
	FPICKpm(title, fpmode, filename, fs_ok, NULL),
	IFx(show_ft, 1),
		MLABEL(_("File Format")),
		OPTDe(ftnames, ftype, change_image_format), TRIGGER,
	ENDIF(1),
	IFx(need_save, 1),
		VISMASK(~0), HEIGHTBAR,
		MLABELr(_("Transparency index")), ACTMAP(XF_TRANS),
			SPINa(xtrans), ACTMAP(XF_TRANS),
		MLABELr(_("TIFF Compression")), ACTMAP(XF_COMPT),
		OPTDe(tiffnames, tiff_m, change_image_format), ACTMAP(XF_COMPT),
		MLABELr(_("JPEG Save Quality (100=High)")), ACTMAP(XF_COMPJ),
			SPIN(jpeg_c, 0, 100), ACTMAP(XF_COMPJ),
		MLABELr(_("ZIP Compression (0=None)")), ACTMAP(XF_COMPZT),
		MLABELr(_("PNG Compression (0=None)")), ACTMAP(XF_COMPZ),
			SPIN(png_c, 0, 9), ACTMAP(XF_COMPZ | XF_COMPZT),
			ALTNAME("ZIP Compression (0=None)"),
		MLABELr(_("LZMA2 Compression (0=None)")), ACTMAP(XF_COMPLZ),
			SPIN(lzma_c, 0, 9), ACTMAP(XF_COMPLZ),
		MLABELr(_("ZSTD Compression Level")), ACTMAP(XF_COMPZS),
			SPIN(zstd_c, ZSTD_MIN, ZSTD_MAX), ACTMAP(XF_COMPZS),
		CHECK(_("TGA RLE Compression"), tga_c), ACTMAP(XF_COMPR),
		CHECK("PBM", lbm_p), ACTMAP(XF_PBM),
		CHECK(_("LBM PackBits Compression"), lbm_c), ACTMAP(XF_COMPRL),
		MLABELr(_("JPEG2000 Compression (0=Lossless)")), ACTMAP(XF_COMPJ2),
			SPIN(jp2_c, 0, 100), ACTMAP(XF_COMPJ2),
		MLABELr(_("WebP Compression")), ACTMAP(XF_COMPW),
		OPTe(webp_presets, 0, webp_p, change_image_format), ACTMAP(XF_COMPW),
		MLABELr(_("WebP Save Quality (100=High)")), ACTMAP(XF_COMPWT),
		MLABELr(_("V8 Save Quality (100=High)")), ACTMAP(XF_COMPV8),
			SPIN(webp_q, 0, 100), ACTMAP(XF_COMPV8 | XF_COMPWT),
		MLABELr(_("V8L Compression (0=None)")), ACTMAP(XF_COMPV8L),
			SPIN(webp_c, 0, 9), ACTMAP(XF_COMPV8L),
		MLABELr(_("AVIF Save Quality (100=High)")), ACTMAP(XF_COMPAV),
			SPIN(avif_q, 0, 100), ACTMAP(XF_COMPAV),
		MLABELr(_("AVIF Speed (0=Slow/Best)")), ACTMAP(XF_COMPAV),
			SPIN(avif_s, 0, 10), ACTMAP(XF_COMPAV),
		MLABELr(_("JPEG XL Save Quality (100=High)")), ACTMAP(XF_COMPJXL),
			SPIN(jxl_q, 0, 100), ACTMAP(XF_COMPJXL),
		MLABELr(_("JPEG XL Effort (1=Fast, 9=Best)")),
			ACTMAP(XF_COMPJXL),
			SPIN(jxl_e, 1, 9), ACTMAP(XF_COMPJXL),
		MLABELr(_("Type")), ACTMAP(XF_COMPPDF),
			OPTD(pdfnames, pdf_t), ACTMAP(XF_COMPPDF),
		MLABELr(_("Intent")), ACTMAP(XF_COMPPDF),
			OPTD(pdfinames, pdf_i), ACTMAP(XF_COMPPDF),
		MLABELr(_("Resol. (dpi)")), ACTMAP(XF_COMPPDF),
			SPIN(pdf_p, 10, 1200), ACTMAP(XF_COMPPDF),
		MLABELr(_("JPEG quality (0=lossless)")), ACTMAP(XF_COMPPDF),
			SPIN(pdf_q, 0, 100), ACTMAP(XF_COMPPDF),
		IFx(has_layers, 1),
			MLABELr(_("Pages")), ACTMAP(XF_COMPPDF),
				OPTDe(pdfpnames, pdf_g, pdf_pages_changed), ACTMAP(XF_COMPPDF),
			CHECK(_("With layer 0"), pdf_l0), ACTMAP(XF_PDFL0),
				TIP(_("Untick it to leave the layer 0 (often the blank layer that sets the dimensions) out of the PDF")),
		ENDIF(1),
		MLABELr(_("Hotspot at X =")), ACTMAP(XF_SPOT),
			SPINa(xx), ACTMAP(XF_SPOT),
		MLABELr(_("Y =")), ACTMAP(XF_SPOT),
			SPINa(xy), ACTMAP(XF_SPOT),
	ENDIF(1),
	IFx(need_anim, 1),
		MLABEL(_("Animation delay")),
		SPIN(gif_delay, 1, MAX_DELAY),
	ENDIF(1),
	IF(need_undo), CHECK(_("Undoable"), undo),
#ifdef U_LCMS
	IF(need_icc), CHECK(_("Apply colour profile"), icc),
#endif
	WDONE,
	IFx(script, 1),
		/* For loading multiframe files */
		CHECK("Load into Layers", load_lr),
		uPATHSTR(ex_path), OPNAME("Explode Frames"),
		OPTv(modes_txt, 3, anim_mode), OPNAME("Frames"),
		/* For loading scalable images */
		SPIN(w, 0, MAX_WIDTH), OPNAME("Width"),
		SPIN(h, 0, MAX_HEIGHT), OPNAME("Height"),
	ENDIF(1),
	WXYWH("fs_window", 550, 500),
	CLEANUP(frames_name),
	RAISED, WSHOW
};
#undef WBbase

void file_selector_x(int action_type, void **xdata)
{
	fselector_dd tdata;
	char *names[NUM_FTYPES + 1], *tiffnames[TIFF_MAX_TYPES], *ext = NULL;
	int def = FT_PNG;


	memset(&tdata, 0, sizeof(tdata));
	tdata.script = !!script_cmds;
	tdata.mode = action_type;
	tdata.fpmode = FPICK_ENTRY;
	tdata.xtrans[0] = mem_xpm_trans;
	tdata.xtrans[1] = -1;
	tdata.xtrans[2] = mem_cols - 1;
	/* Reset by default; only "Load Image File" turns it on below - every
	 * other dialog (palettes, scripts, etc.) keeps showing all files. */
	fpick_images_only = FALSE;
	switch (action_type)
	{
	case FS_PNG_LOAD:
		/* Unsaved changes are checked after the choice (replace/add) */
		if (script_cmds && !undo_load && ((layers_total ?
			check_layers_for_changes() : check_for_changes()) == 1))
			return;
		tdata.title = _("Load Image File");
		tdata.fpmode = FPICK_LOAD;
		tdata.need_undo = TRUE;
		fpick_images_only = TRUE;
#ifdef U_LCMS
		tdata.need_icc = TRUE;
#endif
		if (script_cmds)
		{
			tdata.fmask = FF_IMAGE;
			ext = "";
			def = FT_NONE;
		}
		break;
	case FS_PDF_EXPORT:
		tdata.fmask = FF_SAVE_MASK | FF_WONLY;
		tdata.title = _("Export to PDF");
		def = FT_PDF;
		if (mem_filename)
		{
			char *dot;

			strncpy(tdata.filename, mem_filename, PATHBUF - 5);
			dot = strrchr(tdata.filename, '.');
			if (dot && !strchr(dot, DIR_SEP)) *dot = '\0';
			strcat(tdata.filename, ".pdf");
		}
		tdata.need_save = TRUE;
		break;
	case FS_PNG_SAVE:
		tdata.fmask = FF_SAVE_MASK;
		tdata.title = _("Save Image File");
		if (mem_filename) strncpy(tdata.filename, mem_filename, PATHBUF);
		tdata.need_save = TRUE;
		break;
	case FS_PALETTE_LOAD:
		tdata.title = _("Load Palette File");
		tdata.fpmode = FPICK_LOAD;
		break;
	case FS_PALETTE_SAVE:
		tdata.fmask = FF_PALETTE;
		def = FT_GPL;
		tdata.title = _("Save Palette File");
		break;
	case FS_EXPORT_UNDO:
		if (!mem_undo_done) return;
		tdata.fmask = FF_IMAGE;
		tdata.title = _("Export Undo Images");
		break;
	case FS_EXPORT_UNDO2:
		if (!mem_undo_done) return;
		tdata.fmask = FF_IMAGE;
		tdata.title = _("Export Undo Images (reversed)");
		break;
	case FS_EXPORT_ASCII:
		if (mem_cols > 16)
		{
			alert_box( _("Error"), _("You must have 16 or fewer palette colours to export ASCII art."), NULL);
			return;
		}
		tdata.title = _("Export ASCII Art");
		break;
	case FS_LUT_SAVE: /* A look, as a .cube file, in the folder of the looks */
	{
		char *d = inifile_get("lutDir", "");

		tdata.title = _("Save as LUT");
		file_in_dir(tdata.filename, d[0] ? d : inifile_get("last_dir", get_home_directory()),
			"look.cube", PATHBUF);
		break;
	}
	case FS_LAYER_SAVE: /* Always .apop */
		tdata.title = _("Save Composition");
		strncpy(tdata.filename, layers_filename, PATHBUF);
		if (tdata.filename[0] && !layers_is_apop_name(tdata.filename))
		{
			/* Same name, .apop extension */
			char *e = strrchr(tdata.filename, '.'), *s = strrchr(tdata.filename, DIR_SEP);
			if (!e || (s && (e < s))) e = tdata.filename + strlen(tdata.filename);
			if (e - tdata.filename + 6 > PATHBUF) tdata.filename[0] = 0;
			else strcpy(e, ".apop");
		}
		break;
	case FS_EXPLODE_FRAMES:
		tdata.frames_name = strdup(xdata[0]);
		tdata.frames_ftype = (int)xdata[1];
		tdata.frames_anim = (int)xdata[2];

		ext = file_formats[tdata.frames_ftype].ext;
		tdata.fmask = FF_IMAGE;
		tdata.title = _("Choose frames directory");
		tdata.fpmode = FPICK_DIRS_ONLY;
		break;
	case FS_EXPORT_GIF: /* !!! No selectable formats yet */
		if (!mem_filename)
		{
			alert_box(_("Error"), _("You must save at least one frame to create an animated GIF."), NULL);
			return;
		}
		tdata.title = _("Export GIF animation");
		tdata.need_anim = TRUE;
		break;
	case FS_CHANNEL_LOAD:
		tdata.title = _("Load Channel");
		tdata.fpmode = FPICK_LOAD;
#ifdef U_LCMS
		tdata.need_icc = MEM_BPP == 3;
#endif
		break;
	case FS_CHANNEL_SAVE:
		tdata.fmask = mem_channel != CHN_IMAGE ? FF_256 : FF_SAVE_MASK;
		tdata.title = _("Save Channel");
		tdata.need_save = TRUE;
		break;
	case FS_COMPOSITE_SAVE:
		tdata.fmask = FF_RGB;
		tdata.title = _("Save Composite Image");
		tdata.need_save = TRUE;
		if (layer_selected) // Use background's transparency
		{
			image_info *image = &layer_table[0].image->image_;
			tdata.xtrans[0] = image->trans;
			tdata.xtrans[2] = image->cols - 1;
		}
		break;
	case FS_CLIP_FILE:
	case FS_SELECT_FILE:
	case FS_SELECT_DIR:
		tdata.fpmode = action_type == FS_SELECT_DIR ?
			FPICK_LOAD | FPICK_DIRS_ONLY : FPICK_LOAD;
		tdata.title = xdata[0];
		tdata.pathbox = xdata[1]; // pathbox slot
		cmd_peekv(xdata[1], tdata.filename, PATHBUF, PATH_VALUE);
		break;
	default: /*
	FS_LAYER_LOAD,
	FS_PATTERN_LOAD,
	FS_CLIPBOARD,
	FS_PALETTE_DEF */
		return;	/* These are not for here */
	}

	/* Default filename */
	if (!tdata.filename[0]) file_in_dir(tdata.filename,
		inifile_get("last_dir", get_home_directory()),
		action_type == FS_LAYER_SAVE ? "layers.apop" : "", PATHBUF);
	if (!ext)
	{
		ext = strrchr(tdata.filename, '.');
		ext = ext ? ext + 1 : "";
	}

	/* Filetype selectors */
	if (tdata.fmask)
	{
		tdata.ftype = ftype_selector(tdata.fmask, ext, def,
			tdata.ftnames = names, tdata.ftypes);
		tdata.tiff_m = tiff_type_selector(tdata.fmask,
			tdata.fmask & FF_RGB ? tiff_rtype :
			tdata.fmask & FF_BW ? tiff_btype : tiff_itype,
			tdata.tiffnames = tiffnames);
	}

	tdata.xx[0] = mem_xbm_hot_x;
	tdata.xx[1] = -1;
	tdata.xx[2] = mem_width - 1;
	tdata.xy[0] = mem_xbm_hot_y;
	tdata.xy[1] = -1;
	tdata.xy[2] = mem_height - 1;

	tdata.jpeg_c = jpeg_quality;
	tdata.png_c = png_compression;
	tdata.tga_c = tga_RLE;
	tdata.jp2_c = jp2_rate;
	tdata.lzma_c = lzma_preset;
	tdata.zstd_c = zstd_level;
	tdata.webp_p = webp_preset;
	tdata.webp_q = webp_quality;
	tdata.webp_c = webp_compression;
	tdata.avif_q = avif_quality;
	tdata.avif_s = avif_speed;
	tdata.jxl_q = jxl_quality;
	tdata.jxl_e = jxl_effort;
	tdata.pdf_p = pdf_ppp;
	tdata.pdf_q = pdf_quality;
	tdata.pdf_t = pdf_type;
	tdata.pdf_i = pdf_intent;
	tdata.pdf_g = pdf_pages;
	tdata.pdf_l0 = TRUE;
	tdata.has_layers = layers_total > 0;
	tdata.pdfpnames = pdf_pnames;
	pdf_pnames[0] = _("Current image");
	pdf_pnames[1] = _("One page per layer");
	pdf_pnames[2] = NULL;
	tdata.show_ft = tdata.fmask && (action_type != FS_PDF_EXPORT);
	tdata.pdfinames = pdf_inames;
	tdata.pdfnames = pdf_names;
	pdf_names[0] = _("Screen (RGB)");
	pdf_names[1] = _("PDF/X-4 (print, ICC profiles)");
	pdf_names[2] = _("PDF/X-1a (print, CMYK)");
	pdf_names[3] = NULL;
	pdf_inames[0] = _("Perceptual");
	pdf_inames[1] = _("Relative");
	pdf_inames[2] = _("Grayscale");
	pdf_inames[3] = NULL;

	tdata.gif_delay = preserved_gif_delay;
	tdata.undo = undo_load;
#ifdef U_LCMS
	tdata.icc = apply_icc;
#endif

	{
		void **wd = run_create_(fselector_code, &tdata, sizeof(tdata), script_cmds);

		/* No format selector for the PDF export: show its options here */
		if (wd && (action_type == FS_PDF_EXPORT))
			cmd_setv(wd, (void *)(XF_COMPPDF | (pdf_pages && tdata.has_layers ? XF_PDFL0 : 0)), WDATA_ACTMAP);
	}
}

void file_selector(int action_type)
{
	file_selector_x(action_type, NULL);
}

void canvas_center(float ic[2])		// Center of viewable area
{
	int w, h, xyhv[4];

	ic[0] = ic[1] = 0.5;
	if (script_cmds) return;
	cmd_peekv(scrolledwindow_canvas, xyhv, sizeof(xyhv), CSCROLL_XYSIZE);
	canvas_size(&w, &h);
	if (xyhv[2] < w) ic[0] = (xyhv[0] + xyhv[2] * 0.5) / w;
	if (xyhv[3] < h) ic[1] = (xyhv[1] + xyhv[3] * 0.5) / h;
}

void align_size(float new_zoom)		// Set new zoom level
{
	static int zoom_flag;

	if (zoom_flag) return;		// Needed as we could be called twice per iteration

	if (new_zoom < MIN_ZOOM) new_zoom = MIN_ZOOM;
	if (new_zoom > MAX_ZOOM) new_zoom = MAX_ZOOM;
	if (new_zoom == can_zoom) return;

	zoom_flag = 1;
	if (!mem_ics && !cmd_mode)
	{
		int xc, yc, dx, dy, w, h, x, y, xyhv[4];

		cmd_peekv(scrolledwindow_canvas, xyhv, sizeof(xyhv), CSCROLL_XYSIZE);
		xc = xyhv[0] * 2 + (w = xyhv[2]);
		yc = xyhv[1] * 2 + (h = xyhv[3]);
		dx = dy = 0;

		if (cursor_zoom)
		{
			mouse_ext m;
			cmd_peekv(drawing_canvas, &m, sizeof(m), CANVAS_FIND_MOUSE);
			x = m.x - xyhv[0];
			y = m.y - xyhv[1];
			if ((x >= 0) && (x < w) && (y >= 0) && (y < h))
				dx = x * 2 - w , dy = y * 2 - h;
		}

		mem_icx = ((xc + dx - margin_main_x * 2) / can_zoom -
			dx / new_zoom) / (mem_width * 2);
		mem_icy = ((yc + dy - margin_main_y * 2) / can_zoom -
			dy / new_zoom) / (mem_height * 2);
	}
	mem_ics = 0;

	can_zoom = new_zoom;
	realign_size();
	zoom_flag = 0;
}

void realign_size()		// Reapply old zoom
{
	int xyhv[4], xywh[4];

	if (cmd_mode) return;
	cmd_peekv(scrolledwindow_canvas, xyhv, sizeof(xyhv), CSCROLL_XYSIZE);
	canvas_size(xywh + 2, xywh + 3);
	xywh[0] = xywh[1] = 0;	// New positions of scrollbar
	if (xyhv[2] < xywh[2]) xywh[0] = rint(xywh[2] * mem_icx - xyhv[2] * 0.5);
	if (xyhv[3] < xywh[3]) xywh[1] = rint(xywh[3] * mem_icy - xyhv[3] * 0.5);

	/* !!! CSCROLL's self-updating for CANVAS resize is delayed in GTK+, as
	 * is the actual resize; so to communicate new position to that latter
	 * resize, I preset both position and range of CSCROLL here - WJ */
	cmd_setv(scrolledwindow_canvas, xywh, CSCROLL_XYRANGE);
 
	cmd_setv(drawing_canvas, xywh + 2, CANVAS_SIZE);
	vw_focus_view();	// View window position may need updating
	toolbar_zoom_update();	// Zoom factor may have been reset
}

/* This tool is seamless: doesn't draw pixels twice if not requested to - WJ */
// !!! With GCC inlining this, weird size fluctuations can happen
void rec_continuous(int nx, int ny, int w, int h)
{
	linedata line1, line2, line3, line4;
	int ws2 = w >> 1, hs2 = h >> 1;
	int i, j, i2, j2, *xv;
	int dx[3] = {-ws2, w - ws2 - 1, -ws2};
	int dy[3] = {-hs2, h - hs2 - 1, -hs2};

	i = nx < tool_ox;
	j = ny < tool_oy;

	/* Redraw starting square only if need to fill in possible gap when
	 * size changes, or to draw stroke gradient in the proper direction */
	if (!tablet_working && !script_cmds &&
		((tool_type == TOOL_CLONE) || !STROKE_GRADIENT))
	{
		i2 = tool_ox + dx[i + 1] + 1 - i * 2;
		j2 = tool_oy + dy[j + 1] + 1 - j * 2;
		xv = &line3[0];
	}
	else
	{
		i2 = tool_ox + dx[i];
		j2 = tool_oy + dy[j];
		xv = &i2;
	}

	if (tool_ox == nx)
	{
		line_init(line1, tool_ox + dx[i], j2,
			tool_ox + dx[i], ny + dy[j + 1]);
		line_init(line3, tool_ox + dx[i + 1], j2,
			tool_ox + dx[i + 1], ny + dy[j + 1]);
		line2[2] = line4[2] = -1;
	}
	else
	{
		line_init(line2, tool_ox + dx[i], tool_oy + dy[j + 1],
			nx + dx[i], ny + dy[j + 1]);
		line_nudge(line2, i2, j2);
		line_init(line3, tool_ox + dx[i + 1], tool_oy + dy[j],
			nx + dx[i + 1], ny + dy[j]);
		line_nudge(line3, i2, j2);
		line_init(line1, *xv, line3[1], *xv, line2[1]);
		line_init(line4, nx + dx[i + 1], ny + dy[j],
			nx + dx[i + 1], ny + dy[j + 1]);
	}

	/* Prevent overwriting clone source */
	while (tool_type == TOOL_CLONE)
	{
		if ((j * 2 - 1) * clone_dy <= 0) break; // Ahead of dest
		if (mem_undo_opacity && (mem_undo_previous(mem_channel) !=
			mem_img[mem_channel])) break; // In another frame
#if 0 /* No real reason to spend code on avoiding the flip */
		i = abs(ny - tool_oy) + h - 1;
		if ((clone_dy < -i) || (clone_dy > i)) break; // Out Y range
		i = abs(nx - tool_ox) + w - 1;
		if ((clone_dx < -i) || (clone_dx > i)) break; // Out X range
#endif
		line_flip(line1);
		line_flip(line3);
		if (tool_ox == nx) break; // Only 2 lines
		line_flip(line2);
		line_flip(line4);
		draw_quad(line2, line1, line4, line3);
		return;
	}

	draw_quad(line1, line2, line3, line4);
}


static struct {
	float c_zoom;
	int points;
	int *xy, cap;
	int smooth, valid, box_ok, box[4];	// Smooth curve in cache, up to date, its area
} poly_cache;

static void repaint_xy(int xy[4], int scale);


/* The cursor as the last point of the preview of a smooth polygon */
static int poly_preview_extra(int *ex, int *ey)
{
	if ((poly_status != POLY_SELECTING) || !poly_points) return (0);
	if ((line_x2 == poly_mem[poly_points - 1][0]) &&
		(line_y2 == poly_mem[poly_points - 1][1])) return (0);
	*ex = line_x2;
	*ey = line_y2;
	return (1);
}

/* Cache the closed smooth curve, if there are points enough for it; the
 * result is whether it is in the cache */
static int poly_update_smooth_cache()
{
	int (*pts)[2], n, ex = 0, ey = 0, ue, i, zoom = 1, scale = 1, ds, *pxy;

	if (!poly_smooth || !poly_show_curve) return (FALSE);
	ue = poly_preview_extra(&ex, &ey);
	if (poly_points + ue < 3) return (FALSE);
	if (poly_cache.smooth && poly_cache.valid && (poly_cache.c_zoom == can_zoom))
		return (TRUE);
	n = poly_curve_pixels_plus(&pts, ue, ex, ey);
	if (n < 3)
	{
		free(pts);
		return (FALSE);
	}
	if ((n + 2) * 2 > poly_cache.cap)
	{
		int cap = (n + 2) * 4;
		int *tmp = realloc(poly_cache.xy, cap * sizeof(int));

		if (!tmp)
		{
			free(pts);
			return (FALSE);
		}
		poly_cache.xy = tmp;
		poly_cache.cap = cap;
	}
	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);
	ds = scale >> 1;
	pxy = poly_cache.xy;
	poly_cache.box[0] = poly_cache.box[2] = pts[0][0];
	poly_cache.box[1] = poly_cache.box[3] = pts[0][1];
	for (i = 0; i < n; i++)
	{
		*pxy++ = floor_div(pts[i][0] * scale, zoom) + ds;
		*pxy++ = floor_div(pts[i][1] * scale, zoom) + ds;
		if (pts[i][0] < poly_cache.box[0]) poly_cache.box[0] = pts[i][0];
		if (pts[i][1] < poly_cache.box[1]) poly_cache.box[1] = pts[i][1];
		if (pts[i][0] > poly_cache.box[2]) poly_cache.box[2] = pts[i][0];
		if (pts[i][1] > poly_cache.box[3]) poly_cache.box[3] = pts[i][1];
	}
	/* Close it */
	*pxy++ = poly_cache.xy[0];
	*pxy++ = poly_cache.xy[1];
	free(pts);
	poly_cache.points = n + 1;
	poly_cache.c_zoom = can_zoom;
	poly_cache.smooth = poly_cache.valid = poly_cache.box_ok = TRUE;
	return (TRUE);
}

static void poly_update_cache();

/* Repaint the area of the smooth polygon, as it was and as it is now */
static void repaint_poly_smooth()
{
	int old[4], had, box[4], zoom = 1, scale = 1, i;

	had = poly_cache.smooth && poly_cache.valid && poly_cache.box_ok;
	copy4(old, poly_cache.box);
	poly_cache.valid = FALSE;
	if (poly_update_smooth_cache())
	{
		copy4(box, poly_cache.box);
		if (had)
		{
			if (old[0] < box[0]) box[0] = old[0];
			if (old[1] < box[1]) box[1] = old[1];
			if (old[2] > box[2]) box[2] = old[2];
			if (old[3] > box[3]) box[3] = old[3];
		}
	}
	else
	{
		poly_cache.smooth = FALSE;
		poly_cache.c_zoom = 0; // Plain cache has to be redone
		if (!had) return;
		copy4(box, old);
	}
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);
	for (i = 0; i < 4; i++) box[i] = floor_div(box[i], zoom);
	if (box[0] < 0) box[0] = 0;
	if (box[1] < 0) box[1] = 0;
	if (box[2] >= mem_width) box[2] = mem_width - 1;
	if (box[3] >= mem_height) box[3] = mem_height - 1;
	if ((box[0] <= box[2]) && (box[1] <= box[3])) repaint_xy(box, scale);
}

/* For the painting code: does the polygon show as a smooth curve now? */
int poly_smooth_active()
{
	return (poly_update_smooth_cache());
}

static void poly_update_cache()
{
//	int dx, dy, *ps;
	int i, i0, last, *pxy, ds, zoom = 1, scale = 1;

	if (poly_update_smooth_cache()) return;
	if (poly_cache.smooth)
	{
		poly_cache.smooth = FALSE;
		poly_cache.c_zoom = 0; // Redo it all
	}
	i0 = poly_cache.c_zoom == can_zoom ? poly_cache.points : 0;
	last = poly_points + (poly_status == POLY_DONE);
	if (i0 >= last) return; // Up to date
	if ((last + 1) * 2 > poly_cache.cap)
	{
		int cap = (last + 1) * 4;
		int *tmp = realloc(poly_cache.xy, cap * sizeof(int));

		if (!tmp) return;
		poly_cache.xy = tmp;
		poly_cache.cap = cap;
	}

	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);
	ds = scale >> 1;

	poly_cache.c_zoom = can_zoom;
	poly_cache.points = last;
	/* Get locations */
	pxy = poly_cache.xy + i0 * 2;
	for (i = i0; i < poly_points; i++)
	{
		*pxy++ = floor_div(poly_mem[i][0] * scale, zoom) + ds;
		*pxy++ = floor_div(poly_mem[i][1] * scale, zoom) + ds;
	}
	/* Join 1st & last point if finished */
	if (poly_status == POLY_DONE)
	{
		*pxy++ = poly_cache.xy[0];
		*pxy++ = poly_cache.xy[1];
	}
#if 0 /* No need for now */
	/* Get distances */
	poly_cache.step[0] = 0;
	if (!i0) i0 = 1;
	ps = poly_cache.step + i0 - 1;
	pxy = poly_cache.xy + i0 * 2 - 2;
	for (i = i0; i < last; i++ , pxy += 2 , ps++)
	{
		dx = abs(pxy[2] - pxy[0]);
		dy = abs(pxy[3] - pxy[1]);
		ps[1] = ps[0] + (dx > dy ? dx : dy);
	}
#endif
}

void stretch_poly_line(int x, int y)			// Clear old temp line, draw next temp line
{
	int old[4];

	if (!poly_points || (poly_points >= MAX_POLY)) return;
	if ((line_x2 == x) && (line_y2 == y)) return;	// This check reduces flicker

	copy4(old, line_xy);
	line_x2 = x;
	line_y2 = y;
	line_x1 = poly_mem[poly_points - 1][0];
	line_y1 = poly_mem[poly_points - 1][1];
	if (poly_smooth && poly_show_curve && (poly_points >= 2)) repaint_poly_smooth();
	else repaint_line(old);
}

static void refresh_lines(const int xy0[4], const int xy1[4]);

static void poly_conclude()
{
	if (!poly_points) poly_status = POLY_NONE;
	else
	{
		int n = poly_points - 1, edge[4] = {
			poly_mem[0][0], poly_mem[0][1],
			poly_mem[n][0], poly_mem[n][1] };

		poly_status = POLY_DONE;
		poly_bounds();
		check_marquee();
		poly_update_cache();
		/* Combine erasing old line with drawing final segment:
		 * there is no new line to be drawn */
		if (poly_smooth && poly_show_curve)
		{
			poly_cache.valid = FALSE;
			repaint_poly_smooth();
		}
		else refresh_lines(line_xy, edge);
	}
	update_stuff(UPD_PSEL);
}

static void poly_add_po(int x, int y)
{
	if (!poly_points) poly_cache.c_zoom = 0 , poly_cache.valid = FALSE; // Invalidate
	else if (!((x - poly_mem[poly_points - 1][0]) |
		(y - poly_mem[poly_points - 1][1]))) return; // Never stack
	poly_add(x, y);
	if (poly_points >= MAX_POLY) poly_conclude();
	else
	{
		int n = poly_points > 1 ? poly_points - 2 : 0;
		int old[4], edge[4] = {	poly_mem[n][0], poly_mem[n][1], x, y };

		poly_update_cache();
		copy4(old, line_xy);
		line_x1 = line_x2 = x;
		line_y1 = line_y2 = y;
		/* Combine erasing old line with redrawing new segment:
		 * the 1-point new line will be drawn as part of it */
		refresh_lines(old, edge);
		if (poly_smooth && poly_show_curve) repaint_poly_smooth();
		update_sel_bar(FALSE);
	}
}

static void poly_delete_po(int x, int y)
{
	if ((poly_status != POLY_SELECTING) && (poly_status != POLY_DONE))
		return; // Do nothing
	if (poly_points < 2) // Remove the only point
	{
		pressed_select(FALSE);
		return;
	}
	if (poly_status == POLY_SELECTING) // Delete last
	{
		poly_points--;
		/* New place for line */
		line_x2 = x;
		line_y2 = y;
		line_x1 = poly_mem[poly_points - 1][0];
		line_y1 = poly_mem[poly_points - 1][1];
	}
	else // Delete nearest
	{
		int i, ll, idx = 0, l = INT_MAX;

		for (i = 0; i < poly_points; i++)
		{
			ll = (poly_mem[i][0] - x) * (poly_mem[i][0] - x) +
				(poly_mem[i][1] - y) * (poly_mem[i][1] - y);
			if (ll < l) idx = i , l = ll;
		}
		memmove(poly_mem[idx], poly_mem[idx + 1], sizeof(poly_mem[0]) *
			(--poly_points - idx));
		poly_bounds();
		check_marquee();
	}
	poly_cache.c_zoom = 0; // Invalidate
	poly_cache.valid = FALSE;
	update_stuff(UPD_PSEL | UPD_RENDER);
}

/* The round brush with a soft edge: the footprint of f_circle, but from the
 * hard radius outwards each pixel gets less of the opacity. A map of what the
 * stroke has already given to each pixel keeps only the strongest, so the
 * stamps (or the sweeps between them) do not pile up into a hard edge */
static int sc_amount;	/* Softness in use: that of the tool being drawn with */
static unsigned char *sc_buf;
static size_t sc_size;
static int sc_box[4] = { 1 << 30, 1 << 30, -1, -1 };

static void sc_reset(void)
{
	size_t n = (size_t)mem_width * mem_height;
	int y;

	if (sc_size != n)
	{
		free(sc_buf);
		sc_buf = calloc(n, 1);
		sc_size = sc_buf ? n : 0;
	}
	else if (sc_box[2] >= sc_box[0])
		for (y = sc_box[1]; y <= sc_box[3]; y++)
			memset(sc_buf + (size_t)y * mem_width + sc_box[0], 0, sc_box[2] - sc_box[0] + 1);
	sc_box[0] = sc_box[1] = 1 << 30;
	sc_box[2] = sc_box[3] = -1;
}

static double soft_w(double d, double R, double hard)
{
	double w = (R + 0.25 - d) / (R + 0.25 - hard);

	return (w > 1.0 ? 1.0 : w);
}

/* One pixel with the weight W (0..1) of the brush opacity */
static void sc_put(int X, int Y, double w, int op)
{
	int v = (int)(w * 255 + 0.5);

	if ((w <= 0) || (X < 0) || (Y < 0) || (X >= mem_width) || (Y >= mem_height)) return;
	if (sc_buf)
	{
		unsigned char *p = sc_buf + (size_t)Y * mem_width + X;

		if (v <= *p) return;	/* This pixel already had as much */
		*p = v;
		if (X < sc_box[0]) sc_box[0] = X;
		if (X > sc_box[2]) sc_box[2] = X;
		if (Y < sc_box[1]) sc_box[1] = Y;
		if (Y > sc_box[3]) sc_box[3] = Y;
	}
	tool_opacity = (int)(op * w + 0.5);
	soft_weight = v;	/* Gradient mode takes its own opacity: needs the weight */
	if (tool_opacity >= 1) put_pixel(X, Y);
	soft_weight = 255;
	tool_opacity = op;
}

/* Where the middle of the disc is, relative to the point (x, y) of f_circle */
static void soft_centre(double *cx, double *cy)
{
	int ry[256], xa[256], xb[256], n = circle_rows(tool_size, ry, xa, xb);

	*cx = *cy = 0;
	if (n < 1) return;
	*cx = (xa[n / 2] + xb[n / 2]) / 2.0;
	*cy = (ry[0] + ry[n - 1]) / 2.0;
}

static void soft_circle(int x, int y)
{
	int ry[256], xa[256], xb[256], n, i, px, op = tool_opacity;
	double R = tool_size / 2.0, hard = R * (1.0 - sc_amount / 100.0), cx, cy;

	n = circle_rows(tool_size, ry, xa, xb);
	if (n < 1) return;
	soft_centre(&cx, &cy);
	for (i = 0; i < n; i++)
		for (px = xa[i]; px <= xb[i]; px++)
		{
			double d = hypot(px - cx, ry[i] - cy);

			sc_put(x + px, y + ry[i], d > hard ? soft_w(d, R, hard) : 1.0, op);
		}
}

/* The brush swept from (x0, y0) to (x1, y1): each pixel by its distance to
 * the line between the two middles */
static void soft_sweep(int x0, int y0, int x1, int y1)
{
	double R = tool_size / 2.0, hard = R * (1.0 - sc_amount / 100.0), cx, cy;
	double ax, ay, bx, by, dx, dy, l2;
	int op = tool_opacity, px, py, mnx, mxx, mny, mxy, r = tool_size / 2 + 2;

	soft_centre(&cx, &cy);
	ax = x0 + cx; ay = y0 + cy; bx = x1 + cx; by = y1 + cy;
	dx = bx - ax; dy = by - ay;
	l2 = dx * dx + dy * dy;
	mnx = (x0 < x1 ? x0 : x1) - r; mxx = (x0 > x1 ? x0 : x1) + r;
	mny = (y0 < y1 ? y0 : y1) - r; mxy = (y0 > y1 ? y0 : y1) + r;
	if (mnx < 0) mnx = 0;
	if (mny < 0) mny = 0;
	if (mxx >= mem_width) mxx = mem_width - 1;
	if (mxy >= mem_height) mxy = mem_height - 1;
	for (py = mny; py <= mxy; py++)
		for (px = mnx; px <= mxx; px++)
		{
			double t = l2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / l2 : 0, ex, ey, d;

			t = t < 0 ? 0 : t > 1 ? 1 : t;
			ex = px - (ax + t * dx);
			ey = py - (ay + t * dy);
			d = sqrt(ex * ex + ey * ey);
			if (d > R) continue;
			sc_put(px, py, d > hard ? soft_w(d, R, hard) : 1.0, op);
		}
}

/* Not for indexed colours: no partial opacity there */
#define SOFT_OK(V) ((V) && (tool_size > 2) && ((mem_img_bpp == 3) || (mem_channel != CHN_IMAGE)))
#define SOFT_BRUSH ((tool_type == TOOL_CIRCLE) && SOFT_OK(tool_soft) && ((sc_amount = tool_soft) | 1))
#define SOFT_LINE (SOFT_OK(line_soft) && ((sc_amount = line_soft) | 1))

/* Soft outlines: the weight of a pixel comes from its distance to the outer
 * edge and to the inner edge of the ring, over a band that is as wide as the
 * softness says, up to half of the thickness */
static int soft_outline_ok(int amount, int t)
{
	return (amount && (t > 2) && ((mem_img_bpp == 3) || (mem_channel != CHN_IMAGE)));
}

static double ring_w(double d, double F)
{
	double w = (d + 0.5) / (F + 0.5);

	return (w > 1.0 ? 1.0 : w);
}

static void soft_rect_ring(const int *rect, int t, int amount)
{
	double F = amount / 100.0 * t / 2.0;
	int x, y, op = tool_opacity, x0 = rect[0], y0 = rect[1], x1 = x0 + rect[2], y1 = y0 + rect[3];

	sc_reset();
	for (y = y0; y < y1; y++)
		for (x = x0; x < x1; x++)
		{
			double px = x + 0.5, py = y + 0.5, dout, din, dx, dy, w;

			dout = px - x0;
			if (x1 - px < dout) dout = x1 - px;
			if (py - y0 < dout) dout = py - y0;
			if (y1 - py < dout) dout = y1 - py;
			/* Distance from the hole (the inner rectangle) */
			dx = px < x0 + t ? x0 + t - px : px > x1 - t ? px - (x1 - t) : 0;
			dy = py < y0 + t ? y0 + t - py : py > y1 - t ? py - (y1 - t) : 0;
			if ((dx <= 0) && (dy <= 0)) continue;	/* In the hole */
			din = sqrt(dx * dx + dy * dy);
			/* Pixels of the ring are within t of the outside */
			w = ring_w(dout - 0.5, F);
			{
				double wi = ring_w(din - 0.5, F);

				if (wi < w) w = wi;
			}
			sc_put(x, y, w, op);
		}
}

/* Coverage (0..1) of a rectangle with rounded corners at a pixel centre:
 * centre (cx, cy), half sizes (hx, hy), corner radius R */
static double rr_cover(double px, double py, double cx, double cy,
	double hx, double hy, double R)
{
	double qx = fabs(px - cx) - (hx - R), qy = fabs(py - cy) - (hy - R);
	double ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
	double m = qx > qy ? qx : qy, d;

	if (m > 0) m = 0;
	d = sqrt(ox * ox + oy * oy) + m - R;
	d = 0.5 - d;
	return (d < 0 ? 0 : d > 1 ? 1 : d);
}

/* One pixel of a rounded rectangle; edges are smooth, except for indexed
 * colours where there is no partial opacity: a pixel is in or out */
static void rr_put(int x, int y, double w, int op)
{
	if (!((mem_img_bpp == 3) || (mem_channel != CHN_IMAGE))) w = w >= 0.5;
	sc_put(x, y, w, op);
}

/* A rectangle with rounded corners, filled (t = 0) or as a frame of the
 * thickness t. The straight parts are painted as plain rectangles, only the
 * corners (and the ends of a frame) pixel by pixel */
static void round_rect(const int *rect, int t, int radius)
{
	int x0 = rect[0], y0 = rect[1], w = rect[2], h = rect[3];
	int x1 = x0 + w, y1 = y0 + h, op = tool_opacity, x, y, R = radius;
	double cx = x0 + w / 2.0, cy = y0 + h / 2.0, hx = w / 2.0, hy = h / 2.0;

	sc_reset();
	if (!t) /* Filled */
	{
		if (w - 2 * R > 0) f_rectangle(x0 + R, y0, w - 2 * R, h);
		if (h - 2 * R > 0)
		{
			f_rectangle(x0, y0 + R, R, h - 2 * R);
			f_rectangle(x1 - R, y0 + R, R, h - 2 * R);
		}
		for (y = 0; y < R; y++)
			for (x = 0; x < R; x++)
			{
				int xs[2] = { x0 + x, x1 - 1 - x }, ys[2] = { y0 + y, y1 - 1 - y };
				int i, j;

				for (i = 0; i < 2; i++)
					for (j = 0; j < 2; j++)
						rr_put(xs[i], ys[j], rr_cover(xs[i] + 0.5, ys[j] + 0.5,
							cx, cy, hx, hy, R), op);
			}
		return;
	}

	{
		double ihx = hx - t, ihy = hy - t, iR = R > t ? R - t : 0;
		int hole = (ihx > 0) && (ihy > 0);
		/* Rows where the hole goes straight through: only the sides matter */
		int ys0 = y0 + t + (int)ceil(iR), ys1 = y1 - t - (int)ceil(iR);

		for (y = y0; y < y1; y++)
		{
			int straight = hole && (y >= ys0) && (y < ys1);

			for (x = x0; x < x1; x++)
			{
				double px = x + 0.5, py = y + 0.5, w1, w2 = 0;

				if (straight && (x >= x0 + t + 1) && (x < x1 - t - 1))
				{
					x = x1 - t - 2; /* Jump over the hole */
					continue;
				}
				w1 = rr_cover(px, py, cx, cy, hx, hy, R);
				if (w1 <= 0) continue;
				if (hole) w2 = rr_cover(px, py, cx, cy, ihx, ihy, iR);
				w1 *= 1.0 - w2;
				if (w1 > 0) rr_put(x, y, w1, op);
			}
		}
	}
}

static void soft_ellipse_ring(int xs, int ys, int xl, int yl, int t, int amount)
{
	double F = amount / 100.0 * t / 2.0;
	double a = xl / 2.0, b = yl / 2.0, a2 = a - t, b2 = b - t;
	double cx = xs + (xl - 1) / 2.0, cy = ys + (yl - 1) / 2.0;
	int x, y, op = tool_opacity;

	sc_reset();
	for (y = ys; y < ys + yl; y++)
		for (x = xs; x < xs + xl; x++)
		{
			double dx = x - cx, dy = y - cy, f, g, gf, gg, dout, din, w;

			f = sqrt(dx * dx / (a * a) + dy * dy / (b * b));
			if (f >= 1.0) continue;	/* Outside */
			g = sqrt(dx * dx / (a2 * a2) + dy * dy / (b2 * b2));
			if (g <= 1.0) continue;	/* In the hole */
			gf = sqrt(dx * dx / (a * a * a * a) + dy * dy / (b * b * b * b)) / f;
			gg = sqrt(dx * dx / (a2 * a2 * a2 * a2) + dy * dy / (b2 * b2 * b2 * b2)) / g;
			dout = (1.0 - f) / gf;	/* About the distance to the outer edge */
			din = (g - 1.0) / gg;	/* ... and to the hole */
			w = ring_w(dout, F);
			{
				double wi = ring_w(din, F);

				if (wi < w) w = wi;
			}
			sc_put(x, y, w, op);
		}
}

static int tool_draw(int x, int y, int first_point, int *update)
{
	static int ncx, ncy;
	int minx, miny, xw, yh, ts2, tr2;
	int i, j, k, ox, oy, px, py, rx, ry, sx, sy, off1, off2;

	ts2 = tool_size >> 1;
	tr2 = tool_size - ts2 - 1;
	minx = x - ts2;
	miny = y - ts2;
	xw = yh = tool_size;

	/* Save the brush coordinates for next step */
	ox = ncx; oy = ncy;
	ncx = x; ncy = y;

	switch (tool_type)
	{
	case TOOL_SQUARE: case TOOL_CLONE:
		f_rectangle(x - ts2, y - ts2, tool_size, tool_size);
		break;
	case TOOL_CIRCLE:
		if (SOFT_BRUSH)
		{
			if (first_point) sc_reset();
			soft_circle(x, y);
		}
		else f_circle(x, y, tool_size);
		break;
	case TOOL_HORIZONTAL:
		miny = y; yh = 1;
		sline(x - ts2, y, x + tr2, y);
		break;
	case TOOL_VERTICAL:
		minx = x; xw = 1;
		sline(x, y - ts2, x, y + tr2);
		break;
	case TOOL_SLASH:
		sline(x + tr2, y - ts2, x - ts2, y + tr2);
		break;
	case TOOL_BACKSLASH:
		sline(x - ts2, y - ts2, x + tr2, y + tr2);
		break;
	case TOOL_SPRAY:
		for (j = 0; j < tool_flow; j++)
		{
			rx = x - ts2 + rand() % tool_size;
			ry = y - ts2 + rand() % tool_size;
			IF_IN_RANGE(rx, ry) put_pixel(rx, ry);
		}
		break;
	case TOOL_SHUFFLE:
		for (j = 0; j < tool_flow; j++)
		{
			rx = x - ts2 + rand() % tool_size;
			ry = y - ts2 + rand() % tool_size;
			sx = x - ts2 + rand() % tool_size;
			sy = y - ts2 + rand() % tool_size;
			IF_IN_RANGE(rx, ry) IF_IN_RANGE(sx, sy)
			{
		/* !!! Or do something for partial mask too? !!! */
				if (pixel_protected(rx, ry) ||
					pixel_protected(sx, sy))
					continue;
				off1 = rx + ry * mem_width;
				off2 = sx + sy * mem_width;
				if ((mem_channel == CHN_IMAGE) &&
					RGBA_mode && mem_img[CHN_ALPHA])
				{
					px = mem_img[CHN_ALPHA][off1];
					py = mem_img[CHN_ALPHA][off2];
					mem_img[CHN_ALPHA][off1] = py;
					mem_img[CHN_ALPHA][off2] = px;
				}
				k = MEM_BPP;
				off1 *= k; off2 *= k;
				for (i = 0; i < k; i++)
				{
					px = mem_img[mem_channel][off1];
					py = mem_img[mem_channel][off2];
					mem_img[mem_channel][off1++] = py;
					mem_img[mem_channel][off2++] = px;
				}
			}
		}
		break;
	case TOOL_SMUDGE:
		if (first_point) return (FALSE);
		mem_smudge(ox, oy, x, y);
		break;
	default: return (FALSE); /* Stop this nonsense now! */
	}

	/* Accumulate update info */
	if (minx < update[0]) update[0] = minx;
	if (miny < update[1]) update[1] = miny;
	xw += minx; yh += miny;
	if (xw > update[2]) update[2] = xw;
	if (yh > update[3]) update[3] = yh;

	return (TRUE);
}

void line_to_gradient()
{
	if (STROKE_GRADIENT)
	{
		grad_info *grad = gradient + mem_channel;
		grad->gmode = GRAD_MODE_LINEAR;
		grad->status = GRAD_DONE;
		copy4(grad->xy, line_xy);
		grad_update(grad);
	}
}


/* Spline through the points clicked with the Line tool in curve mode */
#define CV_LIMIT 100000	// Sanity limit only; the list grows as needed
static void repaint_xy(int xy[4], int scale);
static int cv_n, cv_cap, *cv_xy;
static int cv_box[4];


/* Convex hull (monotone chain) of N points; returns the count */
static int cv_hull(double *x, double *y, int n)
{
	int i, k = 0, t, *idx = malloc(sizeof(int) * 2 * (n + 1));
	double *hx, *hy;

	/* Sort by x, then y (insertion: N is small) */
	for (i = 0; i < n; i++) idx[i] = i;
	for (i = 1; i < n; i++)
	{
		int j = i, v = idx[i];

		while ((j > 0) && ((x[idx[j - 1]] > x[v]) ||
			((x[idx[j - 1]] == x[v]) && (y[idx[j - 1]] > y[v]))))
			idx[j] = idx[j - 1] , j--;
		idx[j] = v;
	}
	hx = malloc(sizeof(double) * 2 * (n + 1));
	hy = malloc(sizeof(double) * 2 * (n + 1));
#define CROSS(a, b, c) ((x[b] - x[a]) * (y[c] - y[a]) - (y[b] - y[a]) * (x[c] - x[a]))
	{
		int *h = idx + n;	/* Hull indices, the second half of the array */

		for (i = 0; i < n; i++)
		{
			while ((k >= 2) && (CROSS(h[k - 2], h[k - 1], idx[i]) <= 0)) k--;
			h[k++] = idx[i];
		}
		for (i = n - 2 , t = k + 1; i >= 0; i--)
		{
			while ((k >= t) && (CROSS(h[k - 2], h[k - 1], idx[i]) <= 0)) k--;
			h[k++] = idx[i];
		}
		k--;
		for (i = 0; i < k; i++) hx[i] = x[h[i]] , hy[i] = y[h[i]];
	}
#undef CROSS
	for (i = 0; i < k; i++) x[i] = hx[i] , y[i] = hy[i];
	free(hx); free(hy); free(idx);
	return (k);
}

/* Brush of the current size: the convex hull of the centres of the pixels
 * of the circle f_circle draws */
static cs_brush cv_brush;
static int cv_brush_size;

static int cv_brush_get()
{
	int y[256], xa[256], xb[256], n, i;
	double px[512], py[512];

	if (cv_brush_size == tool_size) return (TRUE);
	if (cv_brush_size) cs_brush_free(&cv_brush);
	cv_brush_size = 0;
	n = circle_rows(tool_size, y, xa, xb);
	for (i = 0; i < n; i++)
	{
		px[i * 2] = xa[i]; py[i * 2] = y[i];
		px[i * 2 + 1] = xb[i]; py[i * 2 + 1] = y[i];
	}
	n = cv_hull(px, py, n * 2);
	if (!cs_brush_init(&cv_brush, px, py, n)) return (FALSE);
	cv_brush_size = tool_size;
	return (TRUE);
}

/* The brush of the current size, for the polygon code */
cs_brush *spline_brush_get()
{
	return (cv_brush_get() ? &cv_brush : NULL);
}

static void cv_run(int y, int x0, int x1, void *data)
{
	if ((y < 0) || (y >= mem_height) || (x1 < 0) || (x0 >= mem_width)) return;
	if (x0 < 0) x0 = 0;
	if (x1 >= mem_width) x1 = mem_width - 1;
	put_pixel_row(x0, y, x1 - x0 + 1, NULL);
	cv_box[0] = x0 < cv_box[0] ? x0 : cv_box[0];
	cv_box[1] = y < cv_box[1] ? y : cv_box[1];
	cv_box[2] = x1 > cv_box[2] ? x1 : cv_box[2];
	cv_box[3] = y > cv_box[3] ? y : cv_box[3];
}

static void cv_thick_put(const cs_bez *b, void *data)
{
	if (cv_brush_get()) cs_thick(b, &cv_brush, cv_run, data);
}

/* Walk along the curve through the N points XY (pairs x, y), giving every
 * pixel of its thin line to PUT. Two points make a straight line, which is
 * walked as a spline with the same end points */
typedef void (*cv_span_fn)(const cs_bez *b, void *data);
static void cv_walk(const int *xy, int n, cs_put put, void *data, cv_span_fn span)
{
	double *px, *py, qx[4], qy[4];
	int i, j;
	cs_bez b;

	px = malloc((n + 1) * 2 * sizeof(double));
	if (!px) return;
	py = px + n + 1;

	for (i = 0; i < n; i++)
	{
		px[i] = xy[i * 2];
		py[i] = xy[i * 2 + 1];
	}
	for (i = 0; i < n - 1; i++)
	{
		int k, m;

		if (n == 2)
		{
			qx[0] = px[0]; qy[0] = py[0]; qx[1] = px[1]; qy[1] = py[1];
			/* A straight line: 3 points on it make the same span */
			qx[2] = qx[1]; qy[2] = qy[1];
			qx[1] = (qx[0] + qx[2]) * 0.5; qy[1] = (qy[0] + qy[2]) * 0.5;
			k = 3; m = 0;
		}
		else if (i == 0)
		{
			for (j = 0; j < 3; j++) qx[j] = px[j] , qy[j] = py[j];
			k = 3; m = 0;
		}
		else if (i == n - 2)
		{
			for (j = 0; j < 3; j++) qx[j] = px[n - 3 + j] , qy[j] = py[n - 3 + j];
			k = 3; m = 1;
		}
		else
		{
			for (j = 0; j < 4; j++) qx[j] = px[i - 1 + j] , qy[j] = py[i - 1 + j];
			k = 4; m = 1;
		}
		if (cs_span(qx, qy, k, m, &b))
		{
			if (span) span(&b, data);
			else cs_thin(&b, put, data);
		}
	}
	free(px);
}

static void cv_put(int x, int y, void *data)
{
	if (tool_size > 1) f_circle(x, y, tool_size);
	else sline(x, y, x, y);
	cv_box[0] = x < cv_box[0] ? x : cv_box[0];
	cv_box[1] = y < cv_box[1] ? y : cv_box[1];
	cv_box[2] = x > cv_box[2] ? x : cv_box[2];
	cv_box[3] = y > cv_box[3] ? y : cv_box[3];
}

static void cv_put_soft(int x, int y, void *data)
{
	soft_circle(x, y);
	cv_box[0] = x < cv_box[0] ? x : cv_box[0];
	cv_box[1] = y < cv_box[1] ? y : cv_box[1];
	cv_box[2] = x > cv_box[2] ? x : cv_box[2];
	cv_box[3] = y > cv_box[3] ? y : cv_box[3];
}

/* Draw the curve through the points; returns update area in BOX (x0, y0, x1, y1
 * with the brush not included), or FALSE if there is nothing to draw */
static int cv_draw(int *box)
{
	int oldmode;

	if (cv_n < 2) return (FALSE);
	cv_box[0] = cv_box[1] = 1 << 30;
	cv_box[2] = cv_box[3] = -(1 << 30);
	mem_undo_next(UNDO_TOOL);
	oldmode = mem_undo_opacity;
	mem_undo_opacity = TRUE;
	if (SOFT_LINE)
	{
		sc_reset();
		cv_walk(cv_xy, cv_n, cv_put_soft, NULL, NULL);
	}
	else if (tool_size > 1) cv_walk(cv_xy, cv_n, NULL, NULL, cv_thick_put);
	else cv_walk(cv_xy, cv_n, cv_put, NULL, NULL);
	mem_undo_opacity = oldmode;
	copy4(box, cv_box);
	return (box[0] <= box[2]);
}

/* Preview of the curve while the points are being set: the points so far and
 * the cursor */
/* The buffer *XY has to be freed after use */
static int cv_preview_points(int **xyp)
{
	int n = cv_n, *xy;

	*xyp = NULL;

	if ((tool_type != TOOL_LINE) || !line_curve || (line_status == LINE_NONE) ||
		(cv_n < 1)) return (0);
	*xyp = xy = malloc((cv_n + 1) * 2 * sizeof(int));
	if (!xy) return (0);
	memcpy(xy, cv_xy, cv_n * 2 * sizeof(int));
	if ((line_x2 != cv_xy[n * 2 - 2]) || (line_y2 != cv_xy[n * 2 - 1]))
	{
		xy[n * 2] = line_x2;
		xy[n * 2 + 1] = line_y2;
		n++;
	}
	return (n >= 2 ? n : 0);
}

static void cv_box_put(int x, int y, void *data)
{
	int *box = data;

	box[0] = x < box[0] ? x : box[0];
	box[1] = y < box[1] ? y : box[1];
	box[2] = x > box[2] ? x : box[2];
	box[3] = y > box[3] ? y : box[3];
}

static int cv_pbox[4], cv_pbox_ok;	// Area where the preview was last shown

/* Repaint the area of the preview, old and new. Called when the points or the
 * cursor moved, or if the preview has to go away (after the points are gone) */
void repaint_spline()
{
	int *xy, box[4], n, zoom = 1, scale = 1, i;

	if (cmd_mode) return;
	box[0] = box[1] = 1 << 30;
	box[2] = box[3] = -(1 << 30);
	n = cv_preview_points(&xy);
	if (n) cv_walk(xy, n, cv_box_put, box, NULL);
	free(xy);
	{
		int old[4], had = cv_pbox_ok;

		copy4(old, cv_pbox);
		/* Remember only the new one */
		cv_pbox_ok = box[0] <= box[2];
		if (cv_pbox_ok) copy4(cv_pbox, box);
		if (had)
		{
			if (old[0] < box[0]) box[0] = old[0];
			if (old[1] < box[1]) box[1] = old[1];
			if (old[2] > box[2]) box[2] = old[2];
			if (old[3] > box[3]) box[3] = old[3];
		}
	}
	if (box[0] > box[2]) return;

	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);
	for (i = 0; i < 4; i++) box[i] = floor_div(box[i], zoom);
	if (box[0] < 0) box[0] = 0;
	if (box[1] < 0) box[1] = 0;
	if (box[2] >= mem_width) box[2] = mem_width - 1;
	if (box[3] >= mem_height) box[3] = mem_height - 1;
	if ((box[0] <= box[2]) && (box[1] <= box[3])) repaint_xy(box, scale);
}

/* Remove the last point set; the line continues from the one before */
void spline_del_last()
{
	if ((tool_type != TOOL_LINE) || !line_curve || (line_status == LINE_NONE) ||
		(cv_n < 1)) return;
	cv_n--;
	if (!cv_n)
	{
		stop_line();
		return;
	}
	line_x1 = cv_xy[cv_n * 2 - 2];
	line_y1 = cv_xy[cv_n * 2 - 1];
	repaint_spline();
}

/* The button is held and the mouse moves: the point just set follows it */
void spline_drag(int x, int y)
{
	if ((cv_n < 1) || (line_status == LINE_NONE)) return;
	if ((cv_xy[cv_n * 2 - 2] == x) && (cv_xy[cv_n * 2 - 1] == y)) return;
	cv_xy[cv_n * 2 - 2] = line_x1 = line_x2 = x;
	cv_xy[cv_n * 2 - 1] = line_y1 = line_y2 = y;
	repaint_spline();
}

/* Forget the points */
void spline_clear()
{
	cv_n = 0;
	repaint_spline();
}

/* Dashed overlay of the preview, drawn at the end of repainting */
typedef struct { rgbcontext *ctx; int i, scale, zoom, w3, cxy[4]; } cv_pv;

static void cv_pv_put(int x, int y, void *data)
{
	cv_pv *st = data;
	int rxy[4], sx, sy, rgb = ((st->i++ >> 2) & 1) * 0xFFFFFF;

	x = floor_div(x, st->zoom);
	y = floor_div(y, st->zoom);
	sx = x * st->scale + margin_main_x;
	sy = y * st->scale + margin_main_y;
	if (!clip(rxy, sx, sy, sx + st->scale, sy + st->scale, st->cxy)) return;
	for (y = rxy[1]; y < rxy[3]; y++)
	{
		unsigned char *tmp = st->ctx->rgb + (y - st->cxy[1]) * st->w3 +
			(rxy[0] - st->cxy[0]) * 3;

		for (x = rxy[0]; x < rxy[2]; x++)
		{
			*tmp++ = INT_2_R(rgb);
			*tmp++ = INT_2_G(rgb);
			*tmp++ = INT_2_B(rgb);
		}
	}
}

void paint_spline_preview(rgbcontext *ctx)
{
	int *xy, n;
	cv_pv st;

	n = cv_preview_points(&xy);
	if (!n)
	{
		free(xy);
		return;
	}
	st.ctx = ctx;
	st.i = 0;
	st.zoom = st.scale = 1;
	if (can_zoom < 1.0) st.zoom = rint(1.0 / can_zoom);
	else st.scale = rint(can_zoom);
	copy4(st.cxy, ctx->xy);
	st.w3 = (st.cxy[2] - st.cxy[0]) * 3;
	cv_walk(xy, n, cv_pv_put, &st, NULL);
	free(xy);
}

void do_tool_action(int cmd, int x, int y, int pressure)
{
	static double lstep;
	linedata ncline;
	double len1;
	int update_area[4];
	int minx = -1, miny = -1, xw = -1, yh = -1;
	tool_info o_tool = tool_state;
	int i, j, ts2, tr2, ox, oy;
	int oox, ooy;	// Continuous smudge stuff
	int first_point, pswap = FALSE;

	// Only do something with a new point
	if (!(first_point = !pen_down) && (cmd & TCF_ONCE) &&
		(tool_ox == x) && (tool_oy == y)) return;

	// The pattern may start where the stroke does (brushes only)
	if (tool_type > TOOL_SPRAY) pat_sx = pat_sy = 0;
	else if (first_point) pat_sx = x , pat_sy = y;

	// Apply pressure
	if ((cmd & TCF_PRES) && (tablet_working || script_cmds))
	{
// !!! Later maybe switch the calculations to integer
		double p = pressure <= (MAX_PRESSURE * 2 / 10) ? -1.0 :
			(pressure - MAX_PRESSURE) * (10.0 / (8 * MAX_PRESSURE));
		p /= MAX_TF;

		for (i = 0; i < 3; i++)
		{
			if (!tablet_tool_use[i]) continue;
			tool_state.var[i] *= (tablet_tool_factor[i] > 0) +
				tablet_tool_factor[i] * p;
			if (tool_state.var[i] < 1) tool_state.var[i] = 1;
		}
	}

	ts2 = tool_size >> 1;
	tr2 = tool_size - ts2 - 1;

	switch (cmd &= TC_OPMASK)
	{
	case TC_LINE_START: case TC_LINE_ARROW:
		line_x2 = x;
		line_y2 = y;
		if (line_status == LINE_NONE)
		{
			line_x1 = x;
			line_y1 = y;
		}

		/* Curve mode: only collect the points */
		if (line_curve && (cmd == TC_LINE_START))
		{
			if (line_status == LINE_NONE) cv_n = 0;
			if ((cv_n < CV_LIMIT) && (cv_n >= cv_cap))
			{
				int *tmp = realloc(cv_xy, (cv_cap ? cv_cap * 2 : 64) * 2 * sizeof(int));

				if (tmp)
				{
					cv_xy = tmp;
					cv_cap = cv_cap ? cv_cap * 2 : 64;
				}
			}
			if ((cv_n < CV_LIMIT) && (cv_n < cv_cap))
			{
				cv_xy[cv_n * 2] = x;
				cv_xy[cv_n * 2 + 1] = y;
				cv_n++;
			}
			if (line_status == LINE_LINE)
			{
				line_x1 = line_x2;
				line_y1 = line_y2;
			}
			line_status = LINE_START;
			repaint_spline();
			break;
		}

		// Draw circle at x, y
		if (line_status == LINE_LINE)
		{
			grad_info svgrad = gradient[mem_channel];

			/* If not called from draw_arrow() */
			if (cmd != TC_LINE_ARROW) line_to_gradient();

			mem_undo_next(UNDO_TOOL);
			if (SOFT_LINE)
			{
				int oldmode = mem_undo_opacity;

				mem_undo_opacity = TRUE;
				sc_reset();
				soft_sweep(line_x1, line_y1, line_x2, line_y2);
				mem_undo_opacity = oldmode;
			}
			else if (tool_size > 1)
			{
				int oldmode = mem_undo_opacity;
				mem_undo_opacity = TRUE;
				f_circle(line_x1, line_y1, tool_size);
				f_circle(line_x2, line_y2, tool_size);
				// Draw tool_size thickness line from 1-2
				tline(line_x1, line_y1, line_x2, line_y2, tool_size);
				mem_undo_opacity = oldmode;
			}
			else sline(line_x1, line_y1, line_x2, line_y2);

			minx = (line_x1 < line_x2 ? line_x1 : line_x2) - ts2;
			miny = (line_y1 < line_y2 ? line_y1 : line_y2) - ts2;
			xw = abs( line_x2 - line_x1 ) + 1 + tool_size;
			yh = abs( line_y2 - line_y1 ) + 1 + tool_size;

			line_x1 = line_x2;
			line_y1 = line_y2;

			gradient[mem_channel] = svgrad;
		}
		line_status = LINE_START;
		break;
	case TC_LINE_NEXT:
		line_status = LINE_LINE;
		repaint_line(NULL);
		break;
	case TC_LINE_STOP:
		if (line_curve && (line_status != LINE_NONE) && (cv_n >= 2))
		{
			int box[4];

			if (cv_draw(box))
			{
				minx = box[0] - ts2;
				miny = box[1] - ts2;
				xw = box[2] - box[0] + 1 + tool_size;
				yh = box[3] - box[1] + 1 + tool_size;
			}
		}
		stop_line();
		spline_clear();
		break;
	case TC_SEL_CLEAR:
		pressed_select(FALSE);
		break;
	case TC_SEL_START:
	case TC_SEL_SET_0: case TC_SEL_SET_1:
	case TC_SEL_SET_2: case TC_SEL_SET_3:
		if (cmd == TC_SEL_START)
		{
			if (marq_status == MARQUEE_DONE) // A new one replaces the old
				paint_marquee(MARQ_HIDE, 0, 0, NULL);
			marq_x1 = x;
			marq_y1 = y;
		}
		else
		{
			paint_marquee(MARQ_HIDE, 0, 0, NULL);
			i = cmd - TC_SEL_SET_0;
			if (!(i & 1) ^ (marq_x1 > marq_x2))
				marq_x1 = marq_x2;
			if (!(i & 2) ^ (marq_y1 > marq_y2))
				marq_y1 = marq_y2;
			set_cursor(NULL);
		}
		marq_x2 = x;
		marq_y2 = y;
		marq_status = MARQUEE_SELECTING;
		paint_marquee(MARQ_SNAP, 0, 0, NULL);
		break;
	case TC_SEL_GRAB: // Take a handle of the selection, or its inside
	{
		int t;

		paint_marquee(MARQ_HIDE, 0, 0, NULL); // Handles go while dragging
		if (marq_x1 > marq_x2) t = marq_x1 , marq_x1 = marq_x2 , marq_x2 = t;
		if (marq_y1 > marq_y2) t = marq_y1 , marq_y1 = marq_y2 , marq_y2 = t;
		copy4(sel_orig, marq_xy);
		sel_gx = x;
		sel_gy = y;
		marq_status = MARQUEE_SELECTING;
		paint_marquee(MARQ_SHOW, 0, 0, NULL);
		break;
	}
	case TC_SEL_TO:
		if (sel_grab >= 0) sel_drag(x, y);
		else paint_marquee(MARQ_SIZE, x, y, NULL);
		break;
	case TC_SEL_STOP:
		marq_status = marq_status == MARQUEE_PASTE_DRAG ? MARQUEE_PASTE :
			MARQUEE_DONE;
		sel_grab = -1;
		cursor_corner = -1;
		if (marq_status == MARQUEE_DONE) paint_marquee(MARQ_SHOW, 0, 0, NULL); // Handles back
// !!! Here fallthrough to setting cursor
		break;
	case TC_POLY_START: case TC_POLY_START_D:
		poly_status = cmd == TC_POLY_START ? POLY_SELECTING : POLY_DRAGGING;
		/* Smoothing is for polygons set by clicks, not for freehand ones */
		if (!poly_points)
		{
			poly_smooth = poly_smooth_opt && (cmd == TC_POLY_START);
			poly_show_curve = poly_smooth; // The outline shows what is selected
		}
		// Fallthrough
	case TC_POLY_ADD:
		poly_add_po(x, y);
		break;
	case TC_POLY_DEL:
		poly_delete_po(x, y);
		break;
	case TC_POLY_CLOSE:
		poly_conclude();
		break;
	case TC_PASTE_PSWAP:
		pswap = TRUE;
		// Fallthrough
	case TC_PASTE_DRAG:
	case TC_PASTE_PAINT:
		if (marq_status != MARQUEE_PASTE_DRAG)
		{
			marq_status = MARQUEE_PASTE_DRAG;
			marq_drag_x = x - marq_x1;
			marq_drag_y = y - marq_y1;
		}
		else paint_marquee(MARQ_MOVE, x - marq_drag_x, y - marq_drag_y, NULL);
		if (cmd == TC_PASTE_DRAG) break;
		cmd = TC_PASTE_COMMIT;
		// Fallthrough
	case TC_PAINT_B:
		if (cmd == TC_PAINT_B)
		{
			tint_mode[2] = 3; /* Swap tint +/- */
			if (first_point && !tint_mode[0])
			{
				col_reverse = TRUE;
				mem_swap_cols(FALSE);
			}
		}
		// Fallthrough
	case TC_PAINT: case TC_PASTE_COMMIT:
		// Update stroke gradient
		if (STROKE_GRADIENT) grad_stroke(x, y);

		/* Handle floodfill here, as too irregular a non-continuous tool */
		if (tool_type == TOOL_FLOOD)
		{
			/* Non-masked start point, and working fill */
			if ((pixel_protected(x, y) < 255) &&
				flood_fill(x, y, get_pixel(x, y)))
			{
				// All pixels could change
				minx = miny = 0;
				xw = mem_width;
				yh = mem_height;
			}
			/* Undo the color swap if fill failed */
			if (!pen_down && col_reverse)
			{
				col_reverse = FALSE;
				mem_swap_cols(FALSE);
			}
			break;
		}

		// Relativize source coords if that isn't yet done
		if (tool_type == TOOL_CLONE)
		{
			if ((clone_status == CLONE_ABS) ||
				(clone_status == (CLONE_REL | CLONE_TRACK)))
				clone_dx = clone_x - x , clone_dy = clone_y - y;
			clone_status = (clone_status & CLONE_ABS) | CLONE_DRAG;
		}

		// Do memory stuff for undo
		mem_undo_next(UNDO_TOOL);	

		/* Handle continuous mode */
		if (mem_continuous && !first_point)
		{
			minx = tool_ox < x ? tool_ox : x;
			xw = (tool_ox > x ? tool_ox : x) - minx + tool_size;
			minx -= ts2;

			miny = tool_oy < y ? tool_oy : y;
			yh = (tool_oy > y ? tool_oy : y) - miny + tool_size;
			miny -= ts2;

			if ((tool_type == TOOL_CLONE) ||
				(ts2 ? tool_type == TOOL_SQUARE : tool_type < TOOL_SPRAY))
			{
				rec_continuous(x, y, tool_size, tool_size);
				break;
			}
			if (SOFT_BRUSH)
			{
				soft_sweep(tool_ox, tool_oy, x, y);
				break;
			}
			if (tool_type == TOOL_CIRCLE)
			{
				/* Redraw stroke gradient in proper direction */
				if (STROKE_GRADIENT)
					f_circle(tool_ox, tool_oy, tool_size);
				tline(tool_ox, tool_oy, x, y, tool_size);
				f_circle(x, y, tool_size);
				break;
			}
			if (tool_type == TOOL_HORIZONTAL)
			{
				miny += ts2; yh -= tool_size - 1;
				rec_continuous(x, y, tool_size, 1);
				break;
			}
			if (tool_type == TOOL_VERTICAL)
			{
				minx += ts2; xw -= tool_size - 1;
				rec_continuous(x, y, 1, tool_size);
				break;
			}
			if (tool_type == TOOL_SLASH)
			{
				g_para(x + tr2, y - ts2, x - ts2, y + tr2,
					tool_ox - x, tool_oy - y);
				break;
			}
			if (tool_type == TOOL_BACKSLASH)
			{
				g_para(x - ts2, y - ts2, x + tr2, y + tr2,
					tool_ox - x, tool_oy - y);
				break;
			}
			if (tool_type == TOOL_SMUDGE)
			{
				linedata line;

				line_init(line, tool_ox, tool_oy, x, y);
				while (TRUE)
				{
					oox = line[0];
					ooy = line[1];
					if (line_step(line) < 0) break;
					mem_smudge(oox, ooy, line[0], line[1]);
				}
				break;
			}
			xw = yh = -1; /* Nothing was done */
		}

		/* Handle non-continuous mode & tools */
		update_area[0] = MAX_WIDTH;
		update_area[1] = MAX_HEIGHT;
		update_area[2] = update_area[3] = 0;

		if (first_point) lstep = 0.0;

		if (first_point || !brush_spacing) /* Single point */
		{
			if (cmd == TC_PASTE_COMMIT)
				commit_paste(pswap, update_area); // At marquee
			else tool_draw(x, y, first_point, update_area);
		}
		else /* Multiple points */
		{
			/* Use marquee coords for paste */
			i = j = 0;
			ox = marq_x1;
			oy = marq_y1;
			if (cmd == TC_PASTE_COMMIT)
			{
				i = marq_x1 - x;
				j = marq_y1 - y;
			}

			line_init(ncline, tool_ox + i, tool_oy + j, x + i, y + j);
			i = abs(x - tool_ox);
			j = abs(y - tool_oy);
			len1 = sqrt(i * i + j * j) / (i > j ? i : j);
			
			while (TRUE)
			{
				if (lstep + (1.0 / 65536.0) >= brush_spacing)
				{
					/* Drop error for 1-pixel step */
					lstep = brush_spacing == 1 ? 0.0 :
						lstep - brush_spacing;
					if (cmd == TC_PASTE_COMMIT)
					{
						/* Adjust paste location */
						marq_x2 += ncline[0] - marq_x1;
						marq_y2 += ncline[1] - marq_y1;
						marq_x1 = ncline[0];
						marq_y1 = ncline[1];
						commit_paste(pswap, update_area);
					}
					else if (!tool_draw(ncline[0], ncline[1],
						first_point, update_area)) break;
				}
				if (line_step(ncline) < 0) break;
				lstep += len1;
			}
			marq_x2 += ox - marq_x1;
			marq_y2 += oy - marq_y1;
			marq_x1 = ox;
			marq_y1 = oy;
		}

		/* Convert update limits */
		minx = update_area[0];
		miny = update_area[1];
		xw = update_area[2] - minx;
		yh = update_area[3] - miny;
		break;
	}

	if ((xw > 0) && (yh > 0)) /* Some drawing action */
	{
		if (xw + minx > mem_width) xw = mem_width - minx;
		if (yh + miny > mem_height) yh = mem_height - miny;
		if (minx < 0) xw += minx , minx = 0;
		if (miny < 0) yh += miny , miny = 0;

		if ((xw > 0) && (yh > 0))
		{
			lr_update_area(layer_selected, minx, miny, xw, yh);
			frames_image_changed(); // The Animation editor shows the stroke too
		}
	}
	tool_ox = x;	// Remember the coords just used as they are needed in continuous mode
	tool_oy = y;

	tint_mode[2] = 0; /* Default */
	if (tablet_working || script_cmds) tool_state = o_tool;
}

int tool_action(int count, int button, int x, int y)
{
	int cmd = TC_NONE;

	/* Handle "exceptional" tools */
	if (tool_type == TOOL_LINE)
// !!! Is pressure sensitivity even useful here, or is it a misfeature?
	{
		// Curve: pressing sets a point, and dragging only moves it
		if (line_curve && (button == 1) && (count != 1))
		{
			spline_drag(x, y);
			return (TC_NONE);
		}
		cmd = button == 1 ? TC_LINE_START | TCF_PRES : TC_LINE_STOP;
	}
	else if ((tool_type == TOOL_SELECT) || (tool_type == TOOL_POLYGON))
	{
		// User wants to drag the paste box
		if ((button == 1) || (button == 13) || (button == 2))
		{
			if ((marq_status == MARQUEE_PASTE_DRAG) ||
				((marq_status == MARQUEE_PASTE) &&
				(x >= marq_x1) && (x <= marq_x2) &&
				(y >= marq_y1) && (y <= marq_y2)))
				cmd = TC_PASTE_DRAG;
		}
		// User wants to commit the paste
		if (((marq_status == MARQUEE_PASTE_DRAG) || (marq_status == MARQUEE_PASTE)) &&
			(((button == 3) && (count == 1)) || ((button == 13) && !count)))
			cmd = cmd == TC_PASTE_DRAG ? TC_PASTE_PAINT | TCF_PRES :
				TC_PASTE_COMMIT | TCF_PRES;

		if ((tool_type == TOOL_SELECT) && (button == 3) && (marq_status == MARQUEE_DONE))
			cmd = TC_SEL_CLEAR;
		if ((tool_type == TOOL_SELECT) && (button == 1) &&
			((marq_status == MARQUEE_NONE) || (marq_status == MARQUEE_DONE)))
			// Starting a selection
		{
			if ((marq_status == MARQUEE_DONE) && (sel_grab >= 0))
				cmd = TC_SEL_GRAB; // On a handle, or inside
			else cmd = TC_SEL_START; // Elsewhere: a new selection
		}
		else
		{
			if (marq_status == MARQUEE_SELECTING)
				cmd = TC_SEL_TO; // Continuing to make a selection
		}

		if (tool_type == TOOL_POLYGON)
		{
			if ((poly_status == POLY_NONE) && (marq_status == MARQUEE_NONE))
			{
				// Start doing something
				if (button == 1) cmd = TC_POLY_START;
				else if (button) cmd = TC_POLY_START_D;
			}
			if (poly_status == POLY_SELECTING)
			{
				/* Add another point to polygon */
				if (button == 1) cmd = TC_POLY_ADD;
				/* Stop adding points */
				else if (button == 3) cmd = TC_POLY_CLOSE;
			}
			// Add point to polygon
			if (poly_status == POLY_DRAGGING) cmd = TC_POLY_ADD;
		}
	}
	else /* Some other kind of tool */
	{
		if (button == 1) cmd = TC_PAINT | TCF_PRES;
		/* Does tool draw with color B when right button pressed? */
		else if ((button == 3) && ((tool_type <= TOOL_SPRAY) ||
			(tool_type == TOOL_FLOOD))) cmd = TC_PAINT_B | TCF_PRES;
	}
	return (cmd);
}

void check_marquee()	// Check marquee boundaries are OK - may be outside limits via arrow keys
{
	if (marq_status >= MARQUEE_PASTE)
	{
		marq_x1 = marq_x1 < 1 - mem_clip_w ? 1 - mem_clip_w :
			marq_x1 > mem_width - 1 ? mem_width - 1 : marq_x1;
		marq_y1 = marq_y1 < 1 - mem_clip_h ? 1 - mem_clip_h :
			marq_y1 > mem_height - 1 ? mem_height - 1 : marq_y1;
		marq_x2 = marq_x1 + mem_clip_w - 1;
		marq_y2 = marq_y1 + mem_clip_h - 1;
		return;
	}
	/* Reinit marquee from polygon bounds */
	if (poly_status == POLY_DONE)
		copy4(marq_xy, poly_xy);
	else if (marq_status == MARQUEE_NONE) return;
	/* Selection mode in operation */
	marq_x1 = marq_x1 < 0 ? 0 : marq_x1 >= mem_width ? mem_width - 1 : marq_x1;
	marq_x2 = marq_x2 < 0 ? 0 : marq_x2 >= mem_width ? mem_width - 1 : marq_x2;
	marq_y1 = marq_y1 < 0 ? 0 : marq_y1 >= mem_height ? mem_height - 1 : marq_y1;
	marq_y2 = marq_y2 < 0 ? 0 : marq_y2 >= mem_height ? mem_height - 1 : marq_y2;
}


static void repaint_clipped(int x0, int y0, int x1, int y1, const int *vxy);

/* ---- Rotated rectangle selection --------------------------------------------
 * A rectangle selection turned with Alt+Up/Down is a polygon of 4 corners. Its
 * centre, half sizes and angle are kept here, so it can be moved, resized by
 * its handles and turned again. It is recognised by its 4 points: if they were
 * changed another way, it is a plain polygon again */
double rr_cx, rr_cy, rr_hw, rr_hh;
int rr_total, rr_ok, rr_pts[4][2], rr_grab = -1;
static double rr_o[4], rr_gx, rr_gy;	// At the start of a drag: centre, half sizes, pointer

int rr_valid()
{
	return (rr_ok && (tool_type == TOOL_POLYGON) && (poly_status == POLY_DONE) &&
		(poly_points == 4) && !memcmp(poly_mem, rr_pts, sizeof(rr_pts)));
}

void rr_from_marquee()
{
	int x1 = MIN(marq_x1, marq_x2), x2 = MAX(marq_x1, marq_x2);
	int y1 = MIN(marq_y1, marq_y2), y2 = MAX(marq_y1, marq_y2);

	rr_cx = (x1 + x2) / 2.0; rr_cy = (y1 + y2) / 2.0;
	rr_hw = (x2 - x1) / 2.0; rr_hh = (y2 - y1) / 2.0;
	rr_total = 0;
}

/* The point of the rectangle at (sx, sy) in -1..1 of its half sizes */
static void rr_point(double cx, double cy, double hw, double hh, double sx, double sy,
	double *px, double *py)
{
	double a = rr_total * 0.01 * G_PI / 180.0, ca = cos(a), sa = sin(a);
	double dx = sx * hw, dy = sy * hh;

	*px = cx + dx * ca - dy * sa;
	*py = cy + dx * sa + dy * ca;
}

/* The 4 corners, in pixels; with STRICT, 0 if one is out of the image */
int rr_corners(int pt[4][2], double cx, double cy, double hw, double hh, int strict)
{
	int i;

	for (i = 0; i < 4; i++)
	{
		double x, y;
		int ix, iy;

		rr_point(cx, cy, hw, hh, (i == 1) || (i == 2) ? 1 : -1, i >= 2 ? 1 : -1, &x, &y);
		ix = (int)floor(x + 0.5);
		iy = (int)floor(y + 0.5);
		if (strict && ((ix < 0) || (iy < 0) || (ix >= mem_width) || (iy >= mem_height)))
			return (0);
		pt[i][0] = bounded(ix, 0, mem_width - 1);
		pt[i][1] = bounded(iy, 0, mem_height - 1);
	}
	return (1);
}

static void rr_repaint_area(const int xy[4])
{
	int vxy[4] = { 0, 0, 0, 0 }, zoom = 1, scale = 1, pad = 7;

	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);
	canvas_size(vxy + 2, vxy + 3);
	repaint_clipped(floor_div(xy[0] * scale, zoom) - pad, floor_div(xy[1] * scale, zoom) - pad,
		floor_div((xy[2] + 1) * scale, zoom) + pad, floor_div((xy[3] + 1) * scale, zoom) + pad, vxy);
}

/* Set the corners of the polygon in place (it must be the rectangle polygon) */
void rr_apply(int pt[4][2])
{
	int old[4];

	copy4(old, poly_xy);
	memcpy(poly_mem, pt, sizeof(rr_pts));
	memcpy(rr_pts, pt, sizeof(rr_pts));
	poly_bounds();
	check_marquee();
	poly_cache.valid = FALSE;
	poly_cache.c_zoom = 0;
	poly_cache.points = 0;
	rr_repaint_area(old);
	rr_repaint_area(poly_xy);
}

/* Handles: 0..7 as for the rectangle selection (corners and sides), 8 inside */
#define RR_HANDLE_PX 9
static const signed char rr_hs[8][2] = { { -1, -1 }, { 0, -1 }, { 1, -1 }, { -1, 0 },
	{ 1, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 } };

static int rr_hit(int x, int y)
{
	double best = RR_HANDLE_PX * 0.8 / can_zoom, d, px, py, a, ca, sa, lx, ly;
	int i, k = -1;

	for (i = 0; i < 8; i++)
	{
		rr_point(rr_cx, rr_cy, rr_hw, rr_hh, rr_hs[i][0], rr_hs[i][1], &px, &py);
		d = hypot(px - x, py - y);
		if (d < best) best = d , k = i;
	}
	if (k >= 0) return (k);
	a = -rr_total * 0.01 * G_PI / 180.0;
	ca = cos(a); sa = sin(a);
	lx = (x - rr_cx) * ca - (y - rr_cy) * sa;
	ly = (x - rr_cx) * sa + (y - rr_cy) * ca;
	return ((fabs(lx) <= rr_hw + 0.5) && (fabs(ly) <= rr_hh + 0.5) ? 8 : -1);
}

int rr_grabbed() { return (rr_grab >= 0); }

/* What is under the pointer: the handle (0..7), 8 inside, -1 nothing */
int rr_handle_at(int x, int y)
{
	return (rr_valid() ? rr_hit(x, y) : -1);
}

/* The direction of a handle on the screen, turned with the rectangle:
 * 0 east, 1 south-east, 2 south ... 7 north-east */
int rr_handle_dir(int h)
{
	double a = atan2(rr_hs[h][1], rr_hs[h][0]) + rr_total * 0.01 * G_PI / 180.0;
	int k = (int)floor(a / (G_PI / 4) + 0.5);

	return (((k % 8) + 8) % 8);
}

/* A press: on a handle, or inside, takes it */
int rr_press(int x, int y)
{
	if (!rr_valid()) return (FALSE);
	if ((rr_grab = rr_hit(x, y)) < 0) return (FALSE);
	rr_o[0] = rr_cx; rr_o[1] = rr_cy; rr_o[2] = rr_hw; rr_o[3] = rr_hh;
	rr_gx = x; rr_gy = y;
	return (TRUE);
}

void rr_release()
{
	rr_grab = -1;
	update_stuff(UPD_PSEL);
}

void rr_drag(int x, int y, int freeform)
{
	double cx = rr_o[0], cy = rr_o[1], hw = rr_o[2], hh = rr_o[3];
	double a = rr_total * 0.01 * G_PI / 180.0, ca = cos(a), sa = sin(a);
	double lx, ly, ox = 0, oy = 0;
	int pt[4][2], h = rr_grab;

	if (h < 0) return;
	if (h == 8) // Move: as far as the corners stay in the image
	{
		double dx = x - rr_gx, dy = y - rr_gy;
		double minx = 1e9, maxx = -1e9, miny = 1e9, maxy = -1e9, px, py;
		int k;

		for (k = 0; k < 4; k++)
		{
			rr_point(cx, cy, hw, hh, (k == 1) || (k == 2) ? 1 : -1, k >= 2 ? 1 : -1, &px, &py);
			if (px < minx) minx = px;
			if (px > maxx) maxx = px;
			if (py < miny) miny = py;
			if (py > maxy) maxy = py;
		}
		if (dx < -0.5 - minx) dx = -0.5 - minx;
		if (dx > mem_width - 1 - maxx) dx = mem_width - 1 - maxx;
		if (dy < -0.5 - miny) dy = -0.5 - miny;
		if (dy > mem_height - 1 - maxy) dy = mem_height - 1 - maxy;
		if (!rr_corners(pt, cx + dx, cy + dy, hw, hh, TRUE)) return;
		rr_cx = cx + dx; rr_cy = cy + dy;
		rr_apply(pt);
		return;
	}
	/* The pointer in the frame of the rectangle at the start */
	lx = (x - cx) * ca + (y - cy) * sa;
	ly = -(x - cx) * sa + (y - cy) * ca;
	{
		int sx = rr_hs[h][0], sy = rr_hs[h][1];
		double nw = hw * 2, nh = hh * 2, w = nw, hgt = nh;

		if (sx) nw = sx * lx + hw;
		if (sy) nh = sy * ly + hh;
		if (nw < 1) nw = 1;
		if (nh < 1) nh = 1;
		if (sx && sy && !freeform && (w > 0) && (hgt > 0)) // Proportional
		{
			double s = nw / w, t = nh / hgt;

			if (t > s) s = t;
			nw = w * s; nh = hgt * s;
		}
		if (sx) ox = -sx * hw + sx * nw / 2;
		if (sy) oy = -sy * hh + sy * nh / 2;
		if (!sx) nw = w;
		if (!sy) nh = hgt;
		hw = nw / 2; hh = nh / 2;
	}
	cx += ox * ca - oy * sa;
	cy += ox * sa + oy * ca;
	if (!rr_corners(pt, cx, cy, hw, hh, TRUE)) return; // Out of the image: as it was
	rr_cx = cx; rr_cy = cy; rr_hw = hw; rr_hh = hh;
	rr_apply(pt);
}

/* The handles, on the polygon */
static void rr_paint_handles(rgbcontext *ctx)
{
	int i, zoom = 1, scale = 1, ds, vxy[4];

	if (!rr_valid() || !ctx) return;
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);
	ds = scale >> 1;
	vxy[0] = ctx->xy[0] - margin_main_x - RR_HANDLE_PX; vxy[1] = ctx->xy[1] - margin_main_y - RR_HANDLE_PX;
	vxy[2] = ctx->xy[2] - margin_main_x + RR_HANDLE_PX; vxy[3] = ctx->xy[3] - margin_main_y + RR_HANDLE_PX;
	for (i = 0; i < 8; i++)
	{
		double px, py;
		int sx, sy;

		rr_point(rr_cx, rr_cy, rr_hw, rr_hh, rr_hs[i][0], rr_hs[i][1], &px, &py);
		sx = floor_div((int)floor(px + 0.5) * scale, zoom) + ds - RR_HANDLE_PX / 2;
		sy = floor_div((int)floor(py + 0.5) * scale, zoom) + ds - RR_HANDLE_PX / 2;
		if ((sx + RR_HANDLE_PX < vxy[0]) || (sx > vxy[2]) ||
			(sy + RR_HANDLE_PX < vxy[1]) || (sy > vxy[3])) continue;
		draw_box(RGB_2_INT(255, 255, 255), RGB_2_INT(0, 0, 0),
			margin_main_x + sx, margin_main_y + sy, RR_HANDLE_PX, RR_HANDLE_PX, ctx);
	}
}

void paint_poly_marquee(rgbcontext *ctx)	// Paint polygon marquee
{
	if ((tool_type != TOOL_POLYGON) || !poly_points) return;
// !!! Maybe check boundary clipping too
	poly_update_cache();
	draw_poly(poly_cache.xy, poly_cache.points, 0, margin_main_x, margin_main_y, ctx);
	rr_paint_handles(ctx);
}


static void repaint_clipped(int x0, int y0, int x1, int y1, const int *vxy)
{
	int rxy[4];

	if (clip(rxy, x0, y0, x1, y1, vxy))
		repaint_canvas(margin_main_x + rxy[0], margin_main_y + rxy[1],
			rxy[2] - rxy[0], rxy[3] - rxy[1]);
}

void marquee_at(int *rect)			// Read marquee location & size
{
	rect[0] = marq_x1 < marq_x2 ? marq_x1 : marq_x2;
	rect[1] = marq_y1 < marq_y2 ? marq_y1 : marq_y2;
	rect[2] = abs(marq_x2 - marq_x1) + 1;
	rect[3] = abs(marq_y2 - marq_y1) + 1;
}

/* Selection handles: 8 small boxes inside the rectangle (corners and middle of
 * the sides), of constant size on the screen. Order: top-left, top, top-right,
 * left, right, bottom-left, bottom, bottom-right. Gives the size of the boxes,
 * or 0 when the selection is too small to show them. */
#define SEL_HANDLE_MAX 9
#define SEL_HANDLE_TOL 2

int sel_grab = -1, sel_free;

static int sel_boxes(const int xy[4], int bx[8][2])
{
	int w = xy[2] - xy[0], h = xy[3] - xy[1], hs = SEL_HANDLE_MAX;
	int c[3], r[3], i;

	if (hs > w / 3) hs = w / 3;
	if (hs > h / 3) hs = h / 3;
	if (hs < 4) return (0);
	c[0] = xy[0]; c[1] = (xy[0] + xy[2] - hs) / 2; c[2] = xy[2] - hs;
	r[0] = xy[1]; r[1] = (xy[1] + xy[3] - hs) / 2; r[2] = xy[3] - hs;
	for (i = 0; i < 9; i++)
	{
		int k = i < 4 ? i : i - 1;

		if (i == 4) continue; // The middle of the rectangle is not a handle
		bx[k][0] = c[i % 3];
		bx[k][1] = r[i / 3];
	}
	return (hs);
}

int sel_handle_at(int sx, int sy)
{
	int xy[4], bx[8][2], hs, i;

	if ((marq_status != MARQUEE_DONE) || (tool_type != TOOL_SELECT)) return (-1);
	locate_marquee(xy, FALSE);
	hs = sel_boxes(xy, bx);
	/* Corners first, then the sides */
	for (i = 0; i < 8 && hs; i++)
	{
		static const unsigned char order[8] = { 0, 2, 5, 7, 1, 3, 4, 6 };
		int k = order[i];

		if ((sx >= bx[k][0] - SEL_HANDLE_TOL) &&
			(sx < bx[k][0] + hs + SEL_HANDLE_TOL) &&
			(sy >= bx[k][1] - SEL_HANDLE_TOL) &&
			(sy < bx[k][1] + hs + SEL_HANDLE_TOL)) return (k);
	}
	if ((sx >= xy[0]) && (sx < xy[2]) && (sy >= xy[1]) && (sy < xy[3])) return (8);
	return (-1);
}

/* Drag of a handle (or of the inside): new sides from the pointer position */
static void sel_drag(int x, int y)
{
	int *o = sel_orig, *n = sel_new;
	int h = sel_grab, left = (h == 0) || (h == 3) || (h == 5),
		right = (h == 2) || (h == 4) || (h == 7),
		top = (h == 0) || (h == 1) || (h == 2),
		bot = (h == 5) || (h == 6) || (h == 7);

	copy4(n, o);
	if (h == 8) // Move
	{
		int dx = x - sel_gx, dy = y - sel_gy;

		if (dx < -o[0]) dx = -o[0];
		if (dx > mem_width - 1 - o[2]) dx = mem_width - 1 - o[2];
		if (dy < -o[1]) dy = -o[1];
		if (dy > mem_height - 1 - o[3]) dy = mem_height - 1 - o[3];
		n[0] += dx; n[2] += dx; n[1] += dy; n[3] += dy;
	}
	else if ((h == 0) || (h == 2) || (h == 5) || (h == 7)) // Corner
	{
		int ax = left ? o[2] : o[0], ay = top ? o[3] : o[1];
		int ow = o[2] - o[0] + 1, oh = o[3] - o[1] + 1;
		int nw = left ? ax - x + 1 : x - ax + 1;
		int nh = top ? ay - y + 1 : y - ay + 1;
		int wmax = left ? ax + 1 : mem_width - ax;
		int hmax = top ? ay + 1 : mem_height - ay;

		if (!sel_free) // Proportional: the larger of the two wins
		{
			double s = (double)nw / ow, t = (double)nh / oh;

			if (t > s) s = t;
			t = (double)wmax / ow;
			if (s > t) s = t;
			t = (double)hmax / oh;
			if (s > t) s = t;
			nw = (int)(ow * s + 0.5);
			nh = (int)(oh * s + 0.5);
		}
		nw = nw < 1 ? 1 : nw > wmax ? wmax : nw;
		nh = nh < 1 ? 1 : nh > hmax ? hmax : nh;
		if (left) n[0] = ax - nw + 1; else n[2] = ax + nw - 1;
		if (top) n[1] = ay - nh + 1; else n[3] = ay + nh - 1;
		if (left) n[2] = ax;
		else n[0] = ax;
		if (top) n[3] = ay;
		else n[1] = ay;
	}
	else // Side: only one dimension changes
	{
		if (left) n[0] = x > o[2] ? o[2] : x;
		if (right) n[2] = x < o[0] ? o[0] : x;
		if (top) n[1] = y > o[3] ? o[3] : y;
		if (bot) n[3] = y < o[1] ? o[1] : y;
	}
	paint_marquee(MARQ_RECT, 0, 0, NULL);
}

static void locate_marquee(int *xy, int snap)
{
	int rxy[4];
	int x1, y1, x2, y2, w, h, zoom = 1, scale = 1;

	if (snap && tgrid_snap)
	{
		copy4(rxy, marq_xy);
		snap_xy(marq_xy);
		if (marq_status < MARQUEE_PASTE)
		{
			snap_xy(marq_xy + 2);
			marq_xy[(rxy[2] >= rxy[0]) * 2 + 0] += tgrid_dx - 1;
			marq_xy[(rxy[3] >= rxy[1]) * 2 + 1] += tgrid_dy - 1;
		}
	}
	check_marquee();

	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);

	/* Get onscreen coords */
	x1 = floor_div(marq_x1 * scale, zoom);
	y1 = floor_div(marq_y1 * scale, zoom);
	x2 = floor_div(marq_x2 * scale, zoom);
	y2 = floor_div(marq_y2 * scale, zoom);
	w = abs(x2 - x1) + scale;
	h = abs(y2 - y1) + scale;
	xy[2] = (xy[0] = x1 < x2 ? x1 : x2) + w;
	xy[3] = (xy[1] = y1 < y2 ? y1 : y2) + h;
}


void paint_marquee(int action, int new_x, int new_y, rgbcontext *ctx)
{
	int xy[4], vxy[4], nxy[4], rxy[4], clips[4 * 3];
	int i, nc, rgb, rw, rh, offx, offy, wx, wy, mst = marq_status;


	vxy[0] = vxy[1] = 0;
	canvas_size(vxy + 2, vxy + 3);

	locate_marquee(xy, action == MARQ_SNAP);
	copy4(nxy, xy);
	copy4(clips, xy);
	nc = action < MARQ_HIDE ? 0 : 4; // No clear if showing anew

	/* Determine which parts moved outside */
	while (action >= MARQ_MOVE)
	{
		if (action == MARQ_MOVE) // Move
		{
			marq_x2 += new_x - marq_x1;
			marq_x1 = new_x;
			marq_y2 += new_y - marq_y1;
			marq_y1 = new_y;
		}
		else if (action == MARQ_RECT) // New position of all four sides
			copy4(marq_xy, sel_new);
		else marq_x2 = new_x , marq_y2 = new_y; // Resize
		locate_marquee(nxy, TRUE);

		/* No intersection? */
		if (!clip(rxy, xy[0], xy[1], xy[2], xy[3], nxy)) break;

		/* Horizontal slab */
		if (rxy[1] > xy[1]) clips[3] = rxy[1]; // Top
		else if (rxy[3] < xy[3]) clips[1] = rxy[3]; // Bottom
		else nc = 0; // None

		/* Inside area, if left unfilled */
		if (!(show_paste && (mst >= MARQUEE_PASTE)))
		{
			clips[nc + 0] = nxy[0] + 1;
			clips[nc + 1] = nxy[1] + 1;
			clips[nc + 2] = nxy[2] - 1;
			clips[nc + 3] = nxy[3] - 1;
			nc += 4;
		}

		/* Vertical block */
		if (rxy[0] > xy[0]) // Left
			clips[nc + 0] = xy[0] , clips[nc + 2] = rxy[0];
		else if (rxy[2] < xy[2]) // Right
			clips[nc + 0] = rxy[2] , clips[nc + 2] = xy[2];
		else break; // None
		clips[nc + 1] = rxy[1]; clips[nc + 3] = rxy[3];
		nc += 4;
		break;
	}

	/* Clear - only happens in void context */
	marq_status = 0;
	for (i = 0; i < nc; i += 4)
	{
		/* Clip to visible portion */
		if (!clip(rxy, clips[i + 0], clips[i + 1],
			clips[i + 2], clips[i + 3], vxy)) continue;
		/* Redraw entire area */
		if (show_paste && (mst >= MARQUEE_PASTE))
			repaint_clipped(xy[0], xy[1], xy[2], xy[3], rxy);
		/* Redraw only borders themselves */
		else
		{
			repaint_clipped(xy[0], xy[1] + 1, xy[0] + 1, xy[3] - 1, rxy);
			repaint_clipped(xy[2] - 1, xy[1] + 1, xy[2], xy[3] - 1, rxy);
			repaint_clipped(xy[0], xy[1], xy[2], xy[1] + 1, rxy);
			repaint_clipped(xy[0], xy[3] - 1, xy[2], xy[3], rxy);
		}
	}
	/* The handles of the old position go too */
	if ((action >= MARQ_HIDE) && (mst == MARQUEE_DONE) && (tool_type == TOOL_SELECT))
	{
		int bx[8][2], hs = sel_boxes(xy, bx);

		for (i = 0; i < 8 && hs; i++)
			repaint_clipped(bx[i][0], bx[i][1],
				bx[i][0] + hs, bx[i][1] + hs, vxy);
	}
	marq_status = mst;
	if (action == MARQ_HIDE) return; // All done for clear

	/* Determine visible area */
	if (ctx) clip(vxy, ctx->xy[0] - margin_main_x, ctx->xy[1] - margin_main_y,
		ctx->xy[2] - margin_main_x, ctx->xy[3] - margin_main_y, vxy);
	if (!clip(rxy, nxy[0], nxy[1], nxy[2], nxy[3], vxy)) return;

	/* Draw */
	rgb = RGB_2_INT(255, 0, 0); /* Draw in red */
	if (marq_status >= MARQUEE_PASTE)
	{
		/* Display paste RGB, only if not being called from repaint_canvas */
		if (show_paste && !ctx) repaint_clipped(nxy[0] + 1, nxy[1] + 1,
			nxy[2] - 1, nxy[3] - 1, vxy);
		rgb = RGB_2_INT(0, 0, 255); /* Draw in blue */
	}

	rw = rxy[2] - rxy[0];
	rh = rxy[3] - rxy[1];
	wx = margin_main_x + rxy[0];
	wy = margin_main_y + rxy[1];
	offx = rxy[0] - nxy[0];
	offy = rxy[1] - nxy[1];

	if ((nxy[0] >= rxy[0]) && (marq_x1 >= 0) && (marq_x2 >= 0))
		draw_dash(rgb, RGB_2_INT(255, 255, 255), offy,
			wx, wy, 1, rh, ctx);

	if ((nxy[2] <= rxy[2]) && (marq_x1 < mem_width) && (marq_x2 < mem_width))
		draw_dash(rgb, RGB_2_INT(255, 255, 255), offy,
			wx + rw - 1, wy, 1, rh, ctx);

	if ((nxy[1] >= rxy[1]) && (marq_y1 >= 0) && (marq_y2 >= 0))
		draw_dash(rgb, RGB_2_INT(255, 255, 255), offx,
			wx, wy, rw, 1, ctx);

	if ((nxy[3] <= rxy[3]) && (marq_y1 < mem_height) && (marq_y2 < mem_height))
		draw_dash(rgb, RGB_2_INT(255, 255, 255), offx,
			wx, wy + rh - 1, rw, 1, ctx);

	/* Handles: finished rectangular selection only */
	if ((marq_status == MARQUEE_DONE) && (tool_type == TOOL_SELECT))
	{
		int bx[8][2], hs = sel_boxes(nxy, bx), cxy[4];

		for (i = 0; i < 8 && hs; i++)
		{
			if (!clip(cxy, bx[i][0], bx[i][1],
				bx[i][0] + hs, bx[i][1] + hs, vxy)) continue;
			draw_box(RGB_2_INT(255, 255, 255), RGB_2_INT(0, 0, 0),
				margin_main_x + bx[i][0], margin_main_y + bx[i][1],
				hs, hs, ctx);
		}
	}
}


int close_to( int x1, int y1 )		// Which corner of selection is coordinate closest to?
{
	return ((x1 + x1 <= marq_x1 + marq_x2 ? 0 : 1) +
		(y1 + y1 <= marq_y1 + marq_y2 ? 0 : 2));
}


static void line_get_xy(int xy[4], linedata line, int y1)
{
	int k, x0, x1, y;

	xy[1] = y = line[1];
	x0 = x1 = line[0];
	while ((line[1] < y1) && (line_step(line) >= 0))
		x1 = line[0] , y = line[1];
	xy[3] = y;
	k = (x0 > x1) * 2; xy[k] = x0; xy[k ^ 2] = x1;
}

static void repaint_xy(int xy[4], int scale)
{
	repaint_canvas(margin_main_x + xy[0] * scale, margin_main_y + xy[1] * scale,
		(xy[2] - xy[0] + 1) * scale, (xy[3] - xy[1] + 1) * scale);
}

// !!! For now, this function is hardcoded to merge 2 areas
static int merge_xy(int cnt, int *xy, int step)
{
	if ((xy[0 + 0] > xy[4 + 2] + step + 1) ||
		(xy[4 + 0] > xy[0 + 2] + step + 1)) return (2);
	if (xy[0 + 0] > xy[4 + 0]) xy[0 + 0] = xy[4 + 0];
	if (xy[0 + 1] > xy[4 + 1]) xy[0 + 1] = xy[4 + 1];
	if (xy[0 + 2] < xy[4 + 2]) xy[0 + 2] = xy[4 + 2];
	if (xy[0 + 3] < xy[4 + 3]) xy[0 + 3] = xy[4 + 3];
	return (1);
}

/* Only 2 line-quads for now, but will be extended to 4 for line-join drag */
static void refresh_lines(const int xy0[4], const int xy1[4])
{
	linedata ll1, ll2;
	int ixy[4], getxy[8], *lines[2] = { ll1, ll2 };
	int i, j, y, y1, y2, cnt, step, zoom = 1, scale = 1;

	if (cmd_mode) return;
	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);

	// !!! Could use CSCROLL_XYSIZE here instead
	cmd_peekv(drawing_canvas, ixy, sizeof(ixy), CANVAS_VPORT);
	prepare_line_clip(ixy, ixy, scale);

	for (i = j = 0; j < 2; j++)
	{
		const int *xy;
		int tmp;

		xy = j ? xy1 : xy0;
		if (!xy) continue;
		line_init(lines[i],
			floor_div(xy[0], zoom), floor_div(xy[1], zoom),
			floor_div(xy[2], zoom), floor_div(xy[3], zoom));
		if (line_clip(lines[i], ixy, &tmp) < 0) continue;
		if (lines[i][9] < 0) line_flip(lines[i]);
		i++;
	}

	step = scale < 8 ? (16 + scale - 1) / scale : 2;
	for (cnt = i , y1 = ixy[1]; cnt; y1 += step)
	{
		y2 = ixy[3] + 1;
		for (j = i = 0; i < cnt; i++)
		{
			y = lines[i][1];
			if (lines[i][2] < 0) // Remove used-up line
			{
				lines[i--] = lines[--cnt];
			}
			else if (y >= y1) // Remember not-yet-started line
			{
				if (y2 > y) y2 = y;
			}
			else line_get_xy(getxy + j++ * 4, lines[i], y1);
		}
		if (j)
		{
			if (j > 1) j = merge_xy(j, getxy, step);
			for (i = 0; i < j; i++)
				repaint_xy(getxy + i * 4, scale);
		}
		else y1 = y2;
	}
}

static void render_line(int mode, linedata line, int ofs, rgbcontext *ctx)
{
	int rxy[4], cxy[4];
	int i, j, x, y, tx, ty, w3, rgb = 0, scale = 1;

	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom > 1.0) scale = rint(can_zoom);

	copy4(cxy, ctx->xy);
	w3 = (cxy[2] - cxy[0]) * 3;
	for (i = ofs; line[2] >= 0; line_step(line) , i++)
	{
		x = (tx = line[0]) * scale + margin_main_x;
		y = (ty = line[1]) * scale + margin_main_y;

		if (mode == 1) /* Drawing */
		{
			j = (pat_py(ty) * 8 + pat_px(tx)) * 3;
			rgb = MEM_2_INT(mem_col_pat24, j);
		}
		else if (mode == 2) /* Tracking */
		{
			rgb = ((i >> 2) & 1) * 0xFFFFFF;
		}
		else if (mode == 3) /* Gradient */
		{
			rgb = ((i >> 2) & 1) * 0xFFFFFF ^
				((i >> 1) & 1) * 0x00FF00;
		}
		if (clip(rxy, x, y, x + scale, y + scale, cxy))
		{
			unsigned char *dest, *tmp;
			int i, h, l;

			tmp = dest = ctx->rgb + (rxy[1] - cxy[1]) * w3 +
				(rxy[0] - cxy[0]) * 3;
			*tmp++ = INT_2_R(rgb);
			*tmp++ = INT_2_G(rgb);
			*tmp++ = INT_2_B(rgb);
			l = (rxy[2] - rxy[0]) * 3;
			for (i = l - 3; i; i-- , tmp++)
				*tmp = *(tmp - 3);
			tmp = dest;
			for (h = rxy[3] - rxy[1] - 1; h; h--)
			{
				tmp += w3;
				memcpy(tmp, dest, l);
			}
		}
	}
}

void repaint_grad(const int *old)
{
	refresh_lines(gradient[mem_channel].xy, old);
}

void repaint_line(const int *old)
{
	refresh_lines(line_xy, old);
}

/* lxy is ctx's bounds scaled to "line space" (unchanged for zoom < 0, image
 * coordinates otherwise) */
void refresh_line(int mode, const int *lxy, rgbcontext *ctx)
{
	linedata line;
	int j, zoom = 1, *xy;

	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);

	xy = mode == 3 ? gradient[mem_channel].xy : line_xy;
	line_init(line, floor_div(xy[0], zoom), floor_div(xy[1], zoom),
		floor_div(xy[2], zoom), floor_div(xy[3], zoom));
	if (line_clip(line, lxy, &j) >= 0) render_line(mode, line, j, ctx);
}

/* A long path for the menu: the beginning and the end are kept, the middle is
 * replaced by an ellipsis. The file name is kept whole when it fits */
static void shorten_path(char *dst, const char *src, int max)
{
	const char *sl;
	glong len = g_utf8_strlen(src, -1), tail, head, b;

	if ((max < 12) || (len <= max))
	{
		strcpy(dst, src);
		return;
	}
	sl = strrchr(src, DIR_SEP);
	b = sl ? g_utf8_strlen(sl, -1) : len;	// The name, with its separator
	tail = b > max - 9 ? max - 9 : b;	// At least 8 characters from the start
	head = max - 1 - tail;
	{
		const char *hp = g_utf8_offset_to_pointer(src, head);
		const char *tp = g_utf8_offset_to_pointer(src, len - tail);

		memcpy(dst, src, hp - src);
		strcpy(dst + (hp - src), "\xE2\x80\xA6");	// Ellipsis
		strcat(dst, tp);
	}
}

void update_recent_files(int save)		// Update the menu items
{
	char txt[64], *t, txt2[PATHTXT], txt3[PATHTXT];
	int i, j;

	/* Init from inifile, skipping empty lines */
	if (!recent_filenames[0])
	{
		for (i = j = 0; i < MAX_RECENT; i++)
		{
			sprintf(txt, "file%i", i + 1);
			t = inifile_get(txt, "");
			if (t[0]) recent_filenames[j++] = strdup(t);
		}
		while (j < MAX_RECENT) recent_filenames[j++] = "";
	}

	if (save) /* Store to inifile */
	{
// !!! Or maybe set everything from recent_files to ""?
		for (i = 0; i < MAX_RECENT; i++)
		{
			sprintf(txt, "file%i", i + 1);
			inifile_set(txt, recent_filenames[i]);
		}
		return;
	}

	/* Display recent filenames */
	for (i = 0; i < recent_files; i++)
	{
		if (!recent_filenames[i][0]) break; // Should only be at end
		gtkuncpy(txt2, recent_filenames[i], PATHTXT);
		shorten_path(txt3, txt2, recent_width);
		cmd_setv(menu_slots[MENU_RECENT1 + i], txt3, LABEL_VALUE);
		/* The whole path stays available when the pointer rests on the item */
		if (menu_slots[MENU_RECENT1 + i] && menu_slots[MENU_RECENT1 + i][0])
			gtk_widget_set_tooltip_text(GTK_WIDGET(menu_slots[MENU_RECENT1 + i][0]), txt2);
		cmd_showhide(menu_slots[MENU_RECENT1 + i], TRUE); // Show
	}
	/* Hide separator if not needed */
	cmd_showhide(menu_slots[MENU_RECENT_S], i);
	/* Hide extra items */
	for (; i < MAX_RECENT; i++) cmd_showhide(menu_slots[MENU_RECENT1 + i], FALSE);
}

void register_file(char *filename)	// Called after successful load/save
{
	char *c;
	int i;

	if (!filename[0]) return;	// Paranoia
	if (autosave_is_backup(filename)) return;	// The recovery file is not a work file
	c = strrchr(filename, DIR_SEP);
	if (c)
	{
		i = *c;
		*c = '\0';		// Strip off filename
		inifile_set("last_dir", filename);
		*c = i;
	}

	/* Is it already in used file list? */
	for (i = 0; i < MAX_RECENT; i++)
		if (!strcmp(recent_filenames[i], filename)) break;
	/* Copy it into LAST slot if not */
	if (i >= MAX_RECENT)
	{
		i = MAX_RECENT - 1;
		if (recent_filenames[i][0]) free(recent_filenames[i]);
		recent_filenames[i] = strdup(filename);
	}
	/* Now rotate it to the top if not already there */
	if (i > 0)
	{
		filename = recent_filenames[i];
		memmove(recent_filenames + 1, recent_filenames,
			i * sizeof(recent_filenames[0]));
		recent_filenames[0] = filename;
		update_recent_files(FALSE);
	}
}

void create_default_image()			// Create default new image
{
	int	nw = bounded(init_width, 1, MAX_WIDTH),
		nh = bounded(init_height, 1, MAX_HEIGHT),
		nc = inifile_get_gint32("lastnewCols", 256 ),
		nt = inifile_get_gint32("lastnewType", 2 );

	if (!do_new_one(nw, nh, nc, nt == 1 ? NULL : mem_pal_def,
		(nt == 0) || (nt > 2) ? 3 : 1, FALSE)) new_image_fill();
}
