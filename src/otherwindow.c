/*	otherwindow.c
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

#include <libintl.h>
#include "global.h"
#include <math.h>
#if U_LCMS == 2
#include <lcms2.h>
#endif
#undef _
#define _(X) X

#include "mygtk.h"
#include "thread.h"
#include "memory.h"
#include "lut.h"
#include "vcode.h"
#include "otherwindow.h"
#include "ani.h"
#include "png.h"
#include "mainwindow.h"
#include "viewer.h"
#include "inifile.h"
#include "canvas.h"
#include "polygon.h"
#include "layer.h"
#include "wu.h"
#include "channels.h"
#include "toolbar.h"
#include "csel.h"
#include "font.h"
#include "icons.h"

///	NEW IMAGE WINDOW

void reset_tools()
{
	if (!mem_img[mem_channel]) mem_channel = CHN_IMAGE; // Safety first
	pressed_select(FALSE); // To prevent automatic paste
	change_to_tool(DEFAULT_TOOL_ICON);

	init_istate(&mem_state, &mem_image);
	/* Nothing of the previous work stays: channels back to active, image shown,
	 * colour protection and "unmask" off */
	memset(channel_dis, 0, sizeof(channel_dis));
	hide_image = FALSE;
	mem_unmask = FALSE;
	memset(channel_col_A, 255, NUM_CHANNELS);
	memset(channel_col_B, 0, NUM_CHANNELS);
	tool_opacity = 255;		// Set opacity to 100% to start with
	toolbar_channel_context_reset();

	if (inifile_get_gboolean("zoomToggle", FALSE))
		can_zoom = 1;		// Always start at 100%

	update_stuff(UPD_RESET | UPD_ALL);
}

void do_new_chores(int undo)
{
	set_new_filename(layer_selected, NULL);
	if (layers_total) layers_notify_changed();
	colour_mode_set();	// A new image starts in Colour mode, undoable or not

	// No reason to reset tools in undoable mode
	if (!undo) reset_tools();
	else update_stuff(UPD_ALL);
}

/* Paint a new image with the colour chosen in the Preferences (black stays
 * as it was: nothing to do); an indexed image gets the nearest palette colour */
void new_image_fill()
{
	unsigned char *img = mem_img[CHN_IMAGE];
	int r = (new_image_colour >> 16) & 255, g = (new_image_colour >> 8) & 255,
		b = new_image_colour & 255;
	size_t i, n = (size_t)mem_width * mem_height;

	if (!img || !(r | g | b)) return;
	if (mem_img_bpp == 3)
	{
		for (i = 0; i < n; i++ , img += 3)
		{
			img[0] = r; img[1] = g; img[2] = b;
		}
	}
	else
	{
		int j, best = 0, bd = 1 << 30;

		for (j = 0; j < mem_cols; j++)
		{
			int d, dr = mem_pal[j].red - r, dg = mem_pal[j].green - g,
				db = mem_pal[j].blue - b;

			d = dr * dr + dg * dg + db * db;
			if (d < bd) bd = d , best = j;
		}
		memset(img, best, n);
	}
	update_stuff(UPD_IMG);
}

int do_new_one(int nw, int nh, int nc, png_color *pal, int bpp, int undo)
{
	int res = 0;

	nw = nw < MIN_WIDTH ? MIN_WIDTH : nw > MAX_WIDTH ? MAX_WIDTH : nw;
	nh = nh < MIN_HEIGHT ? MIN_HEIGHT : nh > MAX_HEIGHT ? MAX_HEIGHT : nh;
	mem_cols = nc < 2 ? 2 : nc > 256 ? 256 : nc;

	/* Check memory for undo */
	if (undo) undo = !undo_next_core(UC_CREATE | UC_GETMEM, nw, nh, bpp, CMASK_IMAGE);
	/* Create undo frame if requested */
	if (undo)
	{
		undo_next_core(UC_DELETE, nw, nh, bpp, CMASK_ALL);
		undo = !!(mem_img[CHN_IMAGE] = calloc(1, nw * nh * bpp));
	}
	/* Create image anew if all else fails */
	if (!undo)
	{
		res = mem_new( nw, nh, bpp, CMASK_IMAGE );
		if (res) memory_errors(1);	// Not enough memory!
	}
	/* *Now* prepare and update palette */
	if (pal) mem_pal_copy(mem_pal, pal);
	else mem_bw_pal(mem_pal, 0, nc - 1);
	update_undo(&mem_image);

	do_new_chores(undo);

	return (res);
}

static int clip_to_layer(int layer)
{
	image_info *img;
	image_state *state;
	int cmask, undo = undo_load;

	cmask = cmask_from(mem_clip.img);
	if (layer == layer_selected)
	{
		if (undo) undo = !undo_next_core(UC_CREATE | UC_GETMEM,
			mem_clip_w, mem_clip_h, mem_clip_bpp, cmask);
		if (undo) undo_next_core(UC_DELETE, mem_clip_w, mem_clip_h,
			mem_clip_bpp, CMASK_ALL);
		else mem_free_image(&mem_image, FREE_IMAGE);
		img = &mem_image;
		state = &mem_state;
	}
	else
	{
		img = &layer_table[layer].image->image_;
		state = &layer_table[layer].image->state_;
		*state = mem_state;
		mem_free_image(img, FREE_IMAGE);
		mem_pal_copy(img->pal, mem_pal);
		img->cols = mem_cols;
		img->trans = mem_xpm_trans;
	}
	if (!mem_alloc_image(AI_COPY, img, 0, 0, 0, 0, &mem_clip)) return (0);
	update_undo(img);
	state->channel = CHN_IMAGE;
	return (1);
}

typedef struct {
	int type, w, h, c, undo, delay, im_type;
} newwin_dd;

/* "New composition" was chosen: the layers go when the image is created */
static int new_close_layers;

static void create_new(newwin_dd *dt, void **wdata)
{
	png_color *pal;
	int im_type, new_window_type = dt->type;
	int nw, nh, nc, err = 1, bpp;


	run_query(wdata);
	im_type = dt->im_type;
	pal = im_type == 1 ? NULL : mem_pal_def;

	nw = dt->w; nh = dt->h; nc = dt->c;
	if (!new_window_type) undo_load = dt->undo;
	if (!new_window_type && new_close_layers)
	{
		new_close_layers = FALSE;
		layers_close_all();	// The caller has asked and warned
	}

	if (im_type == 4) /* Screenshot */
	{
		// Ensure that both this window and the main one are offscreen
		cmd_setv(wdata, (void *)(TRUE), WINDOW_DISAPPEAR);

		if (dt->delay) sleep(dt->delay);

		// Use current layer
		if (!new_window_type)
		{
			err = load_image(NULL, FS_PNG_LOAD, undo_load ?
				FT_PIXMAP | FTM_UNDO : FT_PIXMAP);
			if (err == 1)
			{
				do_new_chores(undo_load);
				notify_changed();
			}
		}
		// Add new layer
		else if (layer_add(0, 0, 1, 0, mem_pal_def, 0))
		{
			err = load_image(NULL, FS_LAYER_LOAD, FT_PIXMAP);
			if (err == 1) layer_show_new();
			else layer_delete(layers_total);
		}

		// Let main window onscreen again
		cmd_setv(main_window_, (void *)(FALSE), WINDOW_DISAPPEAR);
	}

	if (im_type == 3) /* Clipboard */
	{
		// Use current layer
		if (!new_window_type)
		{
			err = import_clipboard(FS_PNG_LOAD);
			if ((err != 1) && mem_clipboard)
				err = clip_to_layer(layer_selected);
			if (err == 1)
			{
				do_new_chores(undo_load);
				notify_changed();
			}
		}
		// Add new layer
		else if (layer_add(0, 0, 1, 0, mem_pal_def, 0))
		{
			err = import_clipboard(FS_LAYER_LOAD);
			if ((err != 1) && mem_clipboard)
				err = clip_to_layer(layers_total);
			if (err == 1) layer_show_new();
			else layer_delete(layers_total);
		}
	}

	/* Fallthrough if error */
	if (err != 1) im_type = 0;

	/* RGB / Greyscale / Indexed */
	bpp = im_type == 0 ? 3 : 1;
	if (im_type > 2); // Successfully done above
	else if (new_window_type == 1) // Layer
	{
		layer_new(nw, nh, bpp, nc, pal, CMASK_IMAGE);
		new_image_fill(); // The colour chosen for new images
	}
	else // Image
	{
		/* Nothing to undo if image got deleted already */
		err = do_new_one(nw, nh, nc, pal, bpp, undo_load && mem_img[CHN_IMAGE]);
		if (!err) new_image_fill();
		if (err > 0)
		{
			/* System was unable to allocate memory for
			 * image, using 8x8 instead */
			nw = mem_width;
			nh = mem_height;  
		}

		inifile_set_gint32("lastnewWidth", nw );
		inifile_set_gint32("lastnewHeight", nh );
		inifile_set_gint32("lastnewCols", nc );
		inifile_set_gint32("lastnewType", im_type );
	}

	run_destroy(wdata);
}

static char *newwin_txt[] = { _("24 bit RGB"), _("Greyscale"),
	_("Indexed Palette"), _("From Clipboard"), _("Grab Screenshot") };

#define WBbase newwin_dd
static void *newwin_code[] = {
	IF(type), WINDOWm(_("New Layer")), // modal
	UNLESS(type), WINDOWm(_("New Image")), // modal
	TABLE2(3), OPNAME0,
	TSPIN(_("Width"), w, MIN_WIDTH, MAX_WIDTH),
	TSPIN(_("Height"), h, MIN_HEIGHT, MAX_HEIGHT),
	TSPIN(_("Colours"), c, 2, 256),
	WDONE,
	BORDER(RPACK, 0),
	// !!! Commandline mode leaves GDK uninitialized, but screenshot needs it
	UNLESSv(cmd_mode), RPACK(newwin_txt, 5, 0, im_type),
	IFv(cmd_mode), RPACK(newwin_txt, 4, 0, im_type),
	OPNAME(""),
	uSPIN(delay, 0, 100), OPNAME("Delay"), // For screenshots from scripts
	UNLESS(type), CHECK(_("Undoable"), undo),
	HSEPl(200),
	OKBOXB(_("Create"), create_new, _("Cancel"), NULL),
	WSHOW
};
#undef WBbase

void generic_new_window(int type)	// 0=New image, 1=New layer
{
	newwin_dd tdata = { type, mem_width, mem_height, mem_cols, undo_load, 0 };
	int im_type = 3 - mem_img_bpp;

	new_close_layers = FALSE;
	if (!type && layers_total && !script_cmds)
	{
		/* A composition is open: a new composition, or one more layer? */
		int r = alert_box(_("New"),
			_("A composition with layers is open. What do you want to create?"),
			_("Cancel"), _("New Composition"), _("New Layer"), NULL);

		if (r == 3)
		{
			generic_new_window(1);
			return;
		}
		if (r != 2) return;
		if (check_layers_for_changes() == 1) return;
		new_close_layers = TRUE;
	}
	if (!type)
	{
		if (!new_close_layers && (!script_cmds || !undo_load) &&
			(check_for_changes() == 1)) return;

		tdata.w = bounded(init_width, 1, MAX_WIDTH);
		tdata.h = bounded(init_height, 1, MAX_HEIGHT);
		tdata.c = inifile_get_gint32("lastnewCols", 256);
		im_type = inifile_get_gint32("lastnewType", 2);
		if ((im_type < 0) || (im_type > 2)) im_type = 0;
	}
	tdata.im_type = im_type;

	run_create_(newwin_code, &tdata, sizeof(tdata), script_cmds);
}


///	PATTERN & BRUSH CHOOSER WINDOW

static void **pat_window;
static int chooser_B;			// Chooser opened to pick pattern B
void (*pat_chosen_hook)(void);		// Called after a pattern was picked

typedef struct {
	int mode;
	int wh[3];
	int xs, ys, xw, max;
	unsigned char *rgb;
} pattern_dd;

#define PAL_SLOT_SIZE 10

static void make_crgb(unsigned char *tmp, int channel)
{
	int col, k, r, g, b;

	if (channel <= CHN_IMAGE) /* Palette as such */
	{
		pal2rgb(tmp, mem_pal, mem_cols, 256);
		return;
	}

	if (channel < NUM_CHANNELS) /* Utility */
	{
		r = channel_rgb[channel][0];
		g = channel_rgb[channel][1];
		b = channel_rgb[channel][2];
	}
	else r = g = b = 255; /* Opacity */

	for (col = 0; col < 256; col++)
	{
		k = r * col;
		*tmp++ = (k + (k >> 8) + 1) >> 8;
		k = g * col;
		*tmp++ = (k + (k >> 8) + 1) >> 8;
		k = b * col;
		*tmp++ = (k + (k >> 8) + 1) >> 8;
	}
}

static void render_color_grid(unsigned char *rgb, int w, int h, int cellsize,
	unsigned char *pp)
{
	unsigned char *tmp;
	int i, j, k, row = w * 3;


	for (i = 0; i < h; i += cellsize)
	{
		tmp = rgb + i * row;
		for (j = 0; j < row; j += cellsize * 3 , pp += 3)
		{
			tmp[j + 0] = pp[0];
			tmp[j + 1] = pp[1];
			tmp[j + 2] = pp[2];
			for (k = j + 3; k < j + cellsize * 3 - 3; k++)
				tmp[k] = tmp[k - 3];
		}
		for (j = i + 1; j < i + cellsize - 1; j++)
			memcpy(rgb + j * row, tmp, row);
	}
}

static int delete_pat(pattern_dd *dt, void **wdata)
{
	run_destroy(wdata);
	pat_window = NULL;
	chooser_B = FALSE;

	return (FALSE);
}

static int key_pat(pattern_dd *dt, void **wdata, int what, void **where,
	key_ext *key)
{
	/* xine-ui sends bogus keypresses so don't delete on this */
	if (!XINE_FAKERY(key->key)) delete_pat(dt, wdata);

	return (TRUE);
}

static int click_pat(pattern_dd *dt, void **wdata, int what, void **where,
	mouse_ext *mouse)
{
	int pat_no, mx = mouse->x, my = mouse->y;

	pat_no = mx / dt->xs + dt->xw * (my / dt->ys);
	pat_no = pat_no < 0 ? 0 : pat_no > dt->max ? dt->max : pat_no;

//	if (mouse->count != 1) return (FALSE); // only single click
	if (dt->mode == CHOOSE_COLOR)
	{
		int ab;

		if (!(ab = mouse->button == 3) && (mouse->button != 1))
			return (FALSE); // Only left or right click
		mem_col_[ab] = pat_no;
		mem_col_24[ab] = mem_pal[pat_no];
		update_stuff(UPD_AB);
	}
	else if (dt->mode == CHOOSE_PATTERN)
	{
		if (mouse->button == 1) // Left
		{
			if (chooser_B) mem_tool_pat_B = pat_no;
			else mem_tool_pat = pat_no;
		}
		else if (pattern_B && (mouse->button == 3)) // Right
			mem_tool_pat_B = pat_no;
		else return (FALSE);
		update_stuff(UPD_PAT);
		if (pat_chosen_hook) pat_chosen_hook();
	}
	else if (mouse->button != 1) return (FALSE); // Left click only
	else /* if (dt->mode == CHOOSE_BRUSH) */
	{
		mem_set_brush(pat_no);
		change_to_tool(TTB_PAINT);
		update_stuff(UPD_BRUSH);
	}

	return (TRUE);
}

#define WBbase pattern_dd
void *pattern_code[] = {
	BORDER(POPUP, 4),
	WPMOUSE, POPUP(_("Pattern Chooser")),
	EVENT(KEY, key_pat),
	/* !!! Given the window is modal, this makes it closeable by button
	 * release anywhere over mtPaint's main window - WJ */
	EVENT(RMOUSE, delete_pat),
	TALLOC(rgb, wh[2]),
	RGBIMAGE(rgb, wh), EVENT(MOUSE, click_pat),
	WEND
};
#undef WBbase

void choose_pattern_B(void)	// Pattern chooser, for pattern B
{
	if (pat_window) return;
	chooser_B = TRUE;
	choose_pattern(CHOOSE_PATTERN);
}

void choose_pattern(int typ)	// Bring up pattern chooser (0) or brush (1)
{
	unsigned char pp[768];
	pattern_dd tdata, *dt;

	if (pat_window) return; // Already displayed

	tdata.mode = typ;
	tdata.wh[2] = 3; // bpp
	if (typ == CHOOSE_PATTERN)
	{
		tdata.wh[0] = patterns_grid_w * PATTERN_CELL;
		tdata.wh[1] = patterns_grid_h * PATTERN_CELL;
		tdata.xs = tdata.ys = PATTERN_CELL;
		tdata.xw = patterns_grid_w;
		tdata.max = patterns_grid_w * patterns_grid_h - 1;
	}
	else if (typ == CHOOSE_BRUSH)
	{
		tdata.rgb = mem_brushes;
		tdata.wh[0] = PATCH_WIDTH;
		tdata.wh[1] = PATCH_HEIGHT;
		tdata.wh[2] = 0; // no allocation
		tdata.xs = tdata.ys = BRUSH_CELL;
		tdata.xw = BRUSH_GRID_W;
		tdata.max = NUM_BRUSHES - 1;
	}
	else /* if (typ == CHOOSE_COLOR) */
	{
		tdata.wh[0] = tdata.wh[1] = 16 * PAL_SLOT_SIZE - 1;
		tdata.xs = tdata.ys = PAL_SLOT_SIZE;
		tdata.xw = 16;
		tdata.max = mem_cols - 1;
	}

	tdata.wh[2] *= tdata.wh[0] * tdata.wh[1]; // alloc size

	pat_window = run_create(pattern_code, &tdata, sizeof(tdata));

	/* Prepare image */
	dt = GET_DDATA(pat_window);
	if (typ == CHOOSE_PATTERN) render_patterns(dt->rgb);
	else if (typ == CHOOSE_COLOR)
	{
		make_crgb(pp, CHN_IMAGE);
		render_color_grid(dt->rgb, dt->wh[0], dt->wh[1],
			PAL_SLOT_SIZE, pp);
	}

	cmd_showhide(pat_window, TRUE);
}


///	ADD COLOURS TO PALETTE WINDOW

static int do_add_cols(spin1_dd *dt, void **wdata)
{
	int i;

	run_query(wdata);
	i = dt->n[0];
	if (i != mem_cols)
	{
		spot_undo(UNDO_PAL);

		if (i > mem_cols) memset(mem_pal + mem_cols, 0,
			(i - mem_cols) * sizeof(png_color));

		mem_cols = i;
		update_stuff(UPD_PAL);
	}
	return (TRUE);
}

void pressed_add_cols()
{
	static spin1_dd tdata = {
		{ _("Set Palette Size"), spin1_code, FW_FN(do_add_cols) },
		{ 256, 2, 256 } };
	run_create_(filterwindow_code, &tdata, sizeof(tdata), script_cmds);
}

/* Generic code to handle UI needs of common image transform tasks */

static void do_filterwindow(filterwindow_dd *dt, void **wdata)
{
	if (dt->evt(dt, wdata) || script_cmds) run_destroy(wdata);
	update_stuff(UPD_IMG);
}

#define WBbase filterwindow_dd
void *filterwindow_code[] = {
	WINDOWpm(name), // modal
	DEFW(300),
	HSEP,
	CALLp(code),
	IFv(batch_show), CHECKv(_("All visible layers"), batch_all),
	IFv(batch_sel), CHECKv(_("Selected layers"), batch_all),
	HSEP,
	OKBOX(_("Apply"), do_filterwindow, _("Cancel"), NULL),
	WSHOW
};
#undef WBbase

#define WBbase spin1_dd
void *spin1_code[] = { SPINa(n), RET };
#undef WBbase

///	BACTERIA EFFECT

static int do_bacteria(spin1_dd *dt, void **wdata)
{
	run_query(wdata);
	spot_undo(UNDO_FILT);
	mem_bacteria(dt->n[0]);
	mem_undo_prepare();
	return (FALSE);
}

void pressed_bacteria()
{
	static spin1_dd tdata = {
		{ _("Bacteria Effect"), spin1_code, FW_FN(do_bacteria) },
		{ 10, 1, 100 } };
	run_create_(filterwindow_code, &tdata, sizeof(tdata), script_cmds);
}


///	SORT PALETTE COLOURS

int spal_mode;

typedef struct {
	int rgb, rev, start[3], end[3];
} spal_dd;

static void spal_evt(spal_dd *dt, void **wdata, int what)
{
	int index1, index2;

	run_query(wdata);
	index1 = dt->start[0];
	index2 = dt->end[0];

	if (index1 != index2)
	{
		spot_undo(UNDO_XPAL);
		mem_pal_sort(spal_mode, index1, index2, dt->rev);
		mem_undo_prepare();
		update_stuff(UPD_TPAL);
	}
	if (what == op_EVT_OK) run_destroy(wdata);
}

static char *spal_txt[] = {
	_("Hue"), _("Saturation"), _("Luminance"), _("Brightness"),
		_("Distance to A"),
	_("Red"), _("Green"), _("Blue"), _("Projection to A->B"),
		_("Frequency") };

#define WBbase spal_dd
static void *spal_code[] = {
	WINDOWm(_("Sort Palette Colours")), // modal
	TABLE2(2), OPNAME0,
	TSPINa(_("Start Index"), start),
	TSPINa(_("End Index"), end),
	WDONE,
	BORDER(RPACK, 0),
	IF(rgb), RPACKv(spal_txt, 9, 5, spal_mode),
	UNLESS(rgb), RPACKv(spal_txt, 10, 5, spal_mode),
	OPNAME(""), // default
	CHECKb(_("Reverse Order"), rev, "palrevSort"),
	HSEPl(200),
	OKBOX3B(_("OK"), spal_evt, _("Cancel"), NULL, _("Apply"), spal_evt),
	WSHOW
};
#undef WBbase

void pressed_sort_pal()
{
	spal_dd tdata = { mem_img_bpp == 3, FALSE, { 0, 0, mem_cols - 1 },
		{ mem_cols - 1, 0, mem_cols - 1 } };
	run_create_(spal_code, &tdata, sizeof(tdata), script_cmds);
}


///	BRIGHTNESS-CONTRAST-SATURATION WINDOW

transform_state def_bcsp = { { 0, 0, 0, 8, 100, 0 }, { TRUE, TRUE, TRUE }, 0, 0, 100 };

int mem_preview, mem_preview_clip, brcosa_auto;

/* Colours the printer cannot do, brought into its gamut: a 3D table where each
 * colour outside loses chroma, at the same lightness and hue, just far enough
 * to get inside; the others stay where they are. Only those colours change,
 * and the more they are outside, the more they lose */
#define GAMUT_N 49

#ifdef U_LCMS
#if U_LCMS == 2
/* The printer's black is not as dark as the screen's, and the gamut check
 * flags every colour darker than it, though the black point compensation
 * takes care of that. This is the darkest grey that is not flagged: darker
 * colours are not counted as outside because of their darkness alone */
static int gamut_greymin(cmsHTRANSFORM xf)
{
	unsigned char g[256 * 3], o[256 * 3];
	int v;

	for (v = 0; v < 256; v++) g[v * 3] = g[v * 3 + 1] = g[v * 3 + 2] = v;
	cmsDoTransform(xf, g, o, 256);
	for (v = 0; v < 255; v++)
		if (!(o[v * 3] == 255 && o[v * 3 + 1] == 0 && o[v * 3 + 2] == 255)) break;
	return (v);
}

static unsigned char lift8(float v, float d)
{
	v += d;
	return (v < 0.0f ? 0 : v > 255.0f ? 255 : (unsigned char)(v + 0.5f));
}

static int gamut_build(void)
{
	cmsHPROFILE src, cmyk, labp;
	cmsHTRANSFORM xf = NULL, to_lab = NULL, from_lab = NULL;
	cmsUInt16Number alarm[cmsMAXCHANNELS] = { 0xFFFF, 0, 0xFFFF };
	const int n = GAMUT_N, N = GAMUT_N * GAMUT_N * GAMUT_N;
	unsigned char *c0, *tst, *res, *oog;
	float *lo, *hi, *dl;
	double *lab0, *labt;
	int i, j, it, lmin;

	src = cmsOpenProfileFromFile(inifile_get(CMYK_SRC_INI, ""), "r");
	cmyk = cmsOpenProfileFromFile(inifile_get(CMYK_DEST_INI, ""), "r");
	labp = cmsCreateLab4Profile(NULL);
	if (src && cmyk && labp)
	{
		cmsSetAlarmCodes(alarm);
		xf = cmsCreateProofingTransform(src, TYPE_RGB_8, src, TYPE_RGB_8, cmyk,
			INTENT_RELATIVE_COLORIMETRIC, INTENT_RELATIVE_COLORIMETRIC,
			cmsFLAGS_SOFTPROOFING | cmsFLAGS_BLACKPOINTCOMPENSATION | cmsFLAGS_GAMUTCHECK);
		to_lab = cmsCreateTransform(src, TYPE_RGB_8, labp, TYPE_Lab_DBL,
			INTENT_RELATIVE_COLORIMETRIC, 0);
		from_lab = cmsCreateTransform(labp, TYPE_Lab_DBL, src, TYPE_RGB_8,
			INTENT_RELATIVE_COLORIMETRIC, 0);
	}
	if (src) cmsCloseProfile(src);
	if (cmyk) cmsCloseProfile(cmyk);
	if (labp) cmsCloseProfile(labp);
	if (!xf || !to_lab || !from_lab)
	{
		if (xf) cmsDeleteTransform(xf);
		if (to_lab) cmsDeleteTransform(to_lab);
		if (from_lab) cmsDeleteTransform(from_lab);
		return (FALSE);
	}

	c0 = malloc(N * 3 * 3 + N);
	lo = malloc(N * 3 * sizeof(float));
	lab0 = malloc(N * 6 * sizeof(double));
	if (!c0 || !lo || !lab0)
	{
		free(c0); free(lo); free(lab0);
		cmsDeleteTransform(xf); cmsDeleteTransform(to_lab); cmsDeleteTransform(from_lab);
		return (FALSE);
	}
	labt = lab0 + N * 3;
	tst = c0 + N * 3; res = tst + N * 3; oog = res + N * 3;
	hi = lo + N; dl = hi + N;
	lmin = gamut_greymin(xf);
	for (i = 0; i < N; i++)	// Red runs fastest
	{
		float lum;

		c0[i * 3] = (i % n) * 255 / (n - 1);
		c0[i * 3 + 1] = ((i / n) % n) * 255 / (n - 1);
		c0[i * 3 + 2] = (i / (n * n)) * 255 / (n - 1);
		lum = 0.2126f * c0[i * 3] + 0.7152f * c0[i * 3 + 1] + 0.0722f * c0[i * 3 + 2];
		dl[i] = lum < lmin ? lmin - lum : 0.0f;	// Darkness is not a reason to move
		for (j = 0; j < 3; j++) tst[i * 3 + j] = lift8(c0[i * 3 + j], dl[i]);
	}
	cmsDoTransform(xf, tst, res, N);
	cmsDoTransform(to_lab, c0, lab0, N);
	for (i = 0; i < N; i++)
	{
		oog[i] = res[i * 3] == 255 && res[i * 3 + 1] == 0 && res[i * 3 + 2] == 255 &&
			!(tst[i * 3] == 255 && tst[i * 3 + 1] == 0 && tst[i * 3 + 2] == 255);
		lo[i] = 0.0f; hi[i] = 1.0f;
	}
	/* A colour outside loses only chroma: its lightness and hue stay, so it
	 * does not turn brown or dull. The bisection finds how much of the chroma
	 * can be kept before the printer's limit */
	for (it = 0; it < 10; it++)
	{
		for (i = 0; i < N; i++)
		{
			double s = (lo[i] + hi[i]) * 0.5;

			labt[i * 3] = lab0[i * 3];
			labt[i * 3 + 1] = lab0[i * 3 + 1] * s;
			labt[i * 3 + 2] = lab0[i * 3 + 2] * s;
		}
		cmsDoTransform(from_lab, labt, res, N);
		for (i = 0; i < N; i++)
			for (j = 0; j < 3; j++)
				tst[i * 3 + j] = oog[i] ? lift8(res[i * 3 + j], dl[i]) : c0[i * 3 + j];
		cmsDoTransform(xf, tst, res, N);
		for (i = 0; i < N; i++)
		{
			float s = (lo[i] + hi[i]) * 0.5f;
			int out = res[i * 3] == 255 && res[i * 3 + 1] == 0 && res[i * 3 + 2] == 255;

			if (!oog[i]) continue;
			if (out) hi[i] = s;
			else lo[i] = s;
		}
	}
	for (i = 0; i < N; i++)
	{
		labt[i * 3] = lab0[i * 3];
		labt[i * 3 + 1] = lab0[i * 3 + 1] * lo[i];
		labt[i * 3 + 2] = lab0[i * 3 + 2] * lo[i];
	}
	cmsDoTransform(from_lab, labt, res, N);
	free(gamut_tab);
	gamut_tab = malloc(N * 3);
	if (gamut_tab)
	{
		for (i = 0; i < N; i++)
			for (j = 0; j < 3; j++)
				gamut_tab[i * 3 + j] = oog[i] ? res[i * 3 + j] : c0[i * 3 + j];
		gamut_n = n;
	}
	free(c0); free(lo); free(lab0);
	cmsDeleteTransform(xf); cmsDeleteTransform(to_lab); cmsDeleteTransform(from_lab);
	return (gamut_tab != NULL);
}
#endif
#endif
#if !defined(U_LCMS) || (U_LCMS != 2)
static int gamut_build(void) { return (FALSE); }
#endif


/// PRINT PROOF: what the preview would look like printed with the CMYK profile
/// (display only: the image itself is not touched). Uses the same ICC paths as
/// the CMYK export (Preferences, "Paths" tab); the screen is taken as being in
/// the source profile (sRGB, usually)

#ifdef U_LCMS
#if U_LCMS == 2
static cmsHTRANSFORM proof_xf;
static int proof_lmin;	// Gamut warning: darker colours are lifted to this first

void proof_rows(unsigned char *buf, int step, int cnt)
{
	unsigned char in[3 * 512], out[3 * 512];
	int n, i, j;

	if (!proof_xf) return;
	buf += 0;
	while (cnt > 0)
	{
		unsigned char *p = buf;

		n = cnt > 512 ? 512 : cnt;
		for (i = 0; i < n; i++ , p += step * 3)
		{
			memcpy(in + i * 3, p, 3);
			if (proof_lmin)
			{
				int l = (54 * p[0] + 183 * p[1] + 19 * p[2]) >> 8;

				if (l < proof_lmin)
					for (l = proof_lmin - l , j = 0; j < 3; j++)
						in[i * 3 + j] = p[j] + l > 255 ? 255 : p[j] + l;
			}
		}
		cmsDoTransform(proof_xf, in, out, n);
		for (i = 0 , p = buf; i < n; i++ , p += step * 3) memcpy(p, out + i * 3, 3);
		buf = p;
		cnt -= n;
	}
}

/* mode: 0 off, 1 relative, 2 perceptual, 3 gamut warning, 4 grayscale;
 * FALSE if profiles fail */
static int proof_set(int mode)
{
	cmsHPROFILE src, cmyk;
	cmsUInt16Number alarm[cmsMAXCHANNELS] = { 0xFFFF, 0, 0xFFFF };
	int intent, flags;

	if (proof_xf) cmsDeleteTransform(proof_xf);
	proof_xf = NULL;
	proof_lmin = 0;
	if (!mode) return (TRUE);
	if (mode == 4) /* Grayscale: the screen, seen through the grayscale printing profile */
	{
		char *sp = inifile_get(CMYK_SRC_INI, "");

		cmyk = cmsOpenProfileFromFile(inifile_get(CMYK_GREY_INI, ""), "r");
		src = sp[0] ? cmsOpenProfileFromFile(sp, "r") : cmsCreate_sRGBProfile();
		if (src && cmyk)
			proof_xf = cmsCreateProofingTransform(src, TYPE_RGB_8, src,
				TYPE_RGB_8, cmyk, INTENT_RELATIVE_COLORIMETRIC,
				INTENT_RELATIVE_COLORIMETRIC,
				cmsFLAGS_SOFTPROOFING | cmsFLAGS_BLACKPOINTCOMPENSATION);
		if (src) cmsCloseProfile(src);
		if (cmyk) cmsCloseProfile(cmyk);
		return (proof_xf != NULL);
	}
	src = cmsOpenProfileFromFile(inifile_get(CMYK_SRC_INI, ""), "r");
	cmyk = cmsOpenProfileFromFile(inifile_get(CMYK_DEST_INI, ""), "r");
	if (src && cmyk)
	{
		intent = mode == 2 ? INTENT_PERCEPTUAL : INTENT_RELATIVE_COLORIMETRIC;
		flags = cmsFLAGS_SOFTPROOFING | cmsFLAGS_BLACKPOINTCOMPENSATION;
		if (mode == 3)
		{
			flags |= cmsFLAGS_GAMUTCHECK;
			cmsSetAlarmCodes(alarm);
		}
		proof_xf = cmsCreateProofingTransform(src, TYPE_RGB_8, src, TYPE_RGB_8,
			cmyk, intent, intent, flags);
		if (proof_xf && (mode == 3)) proof_lmin = gamut_greymin(proof_xf);
	}
	if (src) cmsCloseProfile(src);
	if (cmyk) cmsCloseProfile(cmyk);
	return (proof_xf != NULL);
}
#endif
#endif
#if !defined(U_LCMS) || (U_LCMS != 2)
void proof_rows(unsigned char *buf, int step, int cnt) {}
static int proof_set(int mode) { return (!mode); }
#endif


typedef struct {
	transform_state t;
	int rgb, show, tmode;
	int rgbclip, pflag;
	int c01[3 * 2];
	void **xb; // Transform mode toggle
	void **sss[BRCOSA_ITEMS]; // Spinsliders
	void **buttons[4]; // Preview/Reset/Apply/OK
	void **xtra; // (unused)
	void **c01w[2]; // Spins of the palette range
	png_color pal[256];
	int batch; // "All layers" box is present
	char **lutnames; // Looks (LUT): names for the list
	void **lutsel, **lutks; // Look list and strength
	/* Curves */
	void **cvimg;		// Graph
	unsigned char *cvrgb;	// Its pixels
	int cvwh[3];		// Width, height, bytes
	void **cvsel;		// Channel selector
	void **cvmsel;		// Mode selector
	int cvmode;		// 0: curves, 1: levels
	int lvv[5];		// Levels of the channel: in black, gamma, in white, out black, out white
	void **lvs[5];		// Their spin buttons
	int lvdv[3];		// Values of the eyedroppers (black, white, curve point), unused
	void **lvd[3];		// The eyedropper buttons
	int cvproof;		// Print proof: none, relative, perceptual, gamut warning, grayscale
	int gamfit;		// Bring the colours into the gamut
	void **gamchk;		// Its check box
	void **cvpsel;		// Its selector
	int lvbusy;		// Spins are being loaded: ignore their events
	void **cvnote;		// "Channel switched off" warning
	void **cvapx;		// Button "Approximate settings"
	int cvch;		// Channel being edited: RGB, R, G, B
	int cvdrag;		// Point being dragged (-1: none)
	int cvhist[4][256];	// Histogram of the image, per channel
	int cvhmax[4];
	int usesel, usemask;	// The selection / the mask limit the change
	int hassel, hasmask;	// There is a selection / a mask channel
} brcosa_dd;

static void cv_lv_load(brcosa_dd *dt);

#define CV_W 480	/* Size of the graph, in pixels: most of the window */
#define CV_H 256
#define CV_V2X(v) (((v) * (CV_W - 1) + 127) / 255)	/* Value 0..255 -> pixel */
#define CV_V2Y(v) (CV_H - 1 - ((v) * (CV_H - 1) + 127) / 255)
#define CV_X2V(p) (((p) * 255 + (CV_W - 1) / 2) / (CV_W - 1))
#define CV_Y2V(p) ((((CV_H - 1 - (p)) * 255) + (CV_H - 1) / 2) / (CV_H - 1))

static void cv_hist(brcosa_dd *dt)
{
	int i, n = mem_width * mem_height, step = n / 300000 + 1;
	unsigned char *im = mem_img[CHN_IMAGE];

	memset(dt->cvhist, 0, sizeof(dt->cvhist));
	if (im) for (i = 0; i < n; i += step)
	{
		int r, g, b;

		if (mem_img_bpp == 3) r = im[i * 3] , g = im[i * 3 + 1] , b = im[i * 3 + 2];
		else r = mem_pal[im[i]].red , g = mem_pal[im[i]].green , b = mem_pal[im[i]].blue;
		dt->cvhist[0][(299 * r + 587 * g + 114 * b) / 1000]++;
		dt->cvhist[1][r]++;
		dt->cvhist[2][g]++;
		dt->cvhist[3][b]++;
	}
	for (i = 0; i < 4; i++)
	{
		int x, m = 1;

		for (x = 0; x < 256; x++) if (dt->cvhist[i][x] > m) m = dt->cvhist[i][x];
		dt->cvhmax[i] = m;
	}
}

static void cv_pix(brcosa_dd *dt, int x, int y, int r, int g, int b)
{
	unsigned char *p;

	if ((x < 0) || (y < 0) || (x >= CV_W) || (y >= CV_H)) return;
	p = dt->cvrgb + ((size_t)y * CV_W + x) * 3;
	p[0] = r; p[1] = g; p[2] = b;
}

/* A curve as a line, from its table; THICK: two pixels wide */
static void cv_line(brcosa_dd *dt, const unsigned char *tab, const int *col, int thick, int dotted)
{
	int x, py = -1;

	for (x = 0; x < CV_W; x++)
	{
		int y = CV_V2Y(tab[CV_X2V(x)]), y0, y1, k;

		if (dotted && (x & 2)) { py = y; continue; }
		/* Join with the previous column when the line is steep */
		y0 = py < 0 ? y : py < y ? py : y;
		y1 = py < 0 ? y : py < y ? y : py;
		for (k = y0; k <= y1; k++)
		{
			cv_pix(dt, x, k, col[0], col[1], col[2]);
			if (thick) cv_pix(dt, x + 1, k, col[0], col[1], col[2]);
		}
		py = y;
	}
}

/* Gamma, brightness and contrast alone, as the grey ramp comes out of them */
static void cv_tone(const transform_state *t, int gam, int br, int co, unsigned char *tab)
{
	transform_state keep = mem_bcsp[0];
	unsigned char ramp[256 * 3];
	int v;

	mem_bcsp[0] = *t;
	mem_bcsp[0].lut = 0;
	mem_bcsp[0].gam = 0;
	mem_bcsp[0].curve_on = 0;
	mem_bcsp[0].bcsp[BRCOSA_POSTERIZE] = DEF_POSTERIZE(t->pmode);
	mem_bcsp[0].bcsp[2] = def_bcsp.bcsp[2];	// Saturation
	mem_bcsp[0].bcsp[5] = def_bcsp.bcsp[5];	// Hue
	mem_bcsp[0].bcsp[4] = gam;
	mem_bcsp[0].bcsp[0] = br;
	mem_bcsp[0].bcsp[1] = co;
	for (v = 0; v < 256; v++) ramp[v * 3] = ramp[v * 3 + 1] = ramp[v * 3 + 2] = v;
	do_transform(0, 1, 256, NULL, ramp, ramp, 0);
	mem_bcsp[0] = keep;
	for (v = 0; v < 256; v++) tab[v] = ramp[v * 3 + 1];
}

static void cv_draw(brcosa_dd *dt)
{
	static const int ccol[4][3] = { { 60, 60, 60 }, { 220, 40, 40 }, { 30, 170, 50 }, { 40, 80, 230 } };
	static const int hcol[4][3] = { { 205, 205, 205 }, { 245, 200, 200 }, { 200, 235, 205 }, { 200, 210, 245 } };
	transform_state *t = &dt->t;
	int x, y, c, ch = dt->cvch;
	int off = (ch > 0) && !t->allow[ch - 1];	// The curve of a channel that is not changed

	if (!dt->cvrgb) return;
	if (dt->cvnote) cmd_setv(dt->cvnote, off ? _("Channel off") : " ", 0);
	for (y = 0; y < CV_H; y++)
		for (x = 0; x < CV_W; x++) cv_pix(dt, x, y, off ? 228 : 248, off ? 228 : 248, off ? 228 : 248);
	/* Histogram of the active channel */
	for (x = 0; x < CV_W; x++)
	{
		int v0 = CV_X2V(x), v1 = CV_X2V(x + 1) > 255 ? 255 : CV_X2V(x + 1), v, m = 0, h;

		for (v = v0; v <= v1; v++) if (dt->cvhist[ch][v] > m) m = dt->cvhist[ch][v];
		h = (int)(sqrt((double)m / dt->cvhmax[ch]) * (CV_H - 1));
		for (y = CV_H - 1 - h; y < CV_H; y++)
			cv_pix(dt, x, y, off ? 215 : hcol[ch][0], off ? 215 : hcol[ch][1], off ? 215 : hcol[ch][2]);
	}
	/* Grid and diagonal */
	for (c = 1; c < 4; c++)
	{
		for (x = 0; x < CV_W; x++) cv_pix(dt, x, c * (CV_H - 1) / 4, 175, 175, 175);
		for (y = 0; y < CV_H; y++) cv_pix(dt, c * (CV_W - 1) / 4, y, 175, 175, 175);
	}
	for (x = 0; x < CV_W; x++) cv_pix(dt, x, CV_H - 1 - x * (CV_H - 1) / (CV_W - 1), 150, 150, 150);
	/* What the look (LUT) does to a grey ramp, per channel: dotted */
	if ((t->lut > 0) && (t->lutk > 0))
	{
		int n, v;
		const unsigned char *lt = lut_table(t->lut, &n);

		if (lt)
		{
			unsigned char tab[3][256];

			for (v = 0; v < 256; v++)
			{
				int r = v, g = v, b = v;

				lut_pixel(lt, n, &r, &g, &b, t->lutk > 100 ? 100 : t->lutk);
				tab[0][v] = r; tab[1][v] = g; tab[2][v] = b;
			}
			for (c = 0; c < 3; c++) cv_line(dt, tab[c], ccol[c + 1], 0, TRUE);
		}
	}
	/* What gamma, brightness and contrast do to a grey ramp: dotted, in one
	 * colour as they act the same on every channel. Saturation and hue do
	 * nothing to greys, and the rest is drawn on its own */
	{
		unsigned char tab[256];
		int v, same = TRUE;

		cv_tone(t, t->bcsp[4], t->bcsp[0], t->bcsp[1], tab);
		for (v = 0; v < 256; v++) if (tab[v] != v) same = FALSE;
		if (!same)
		{
			static const int gcol[3] = { 130, 70, 160 };

			cv_line(dt, tab, gcol, 0, TRUE);
		}
	}
	if (dt->cvmode)
	{
		/* Levels: the result of the active channel, the others thin, and the three
		 * markers under the graph: black point, middle (gamma), white point */
		static const int mcol[3] = { 25, 128, 255 };
		int mx[3], k;

		for (c = 0; c < 4; c++)
		{
			int x2, same = TRUE;

			if (c == ch) continue;
			for (x2 = 0; x2 < 256; x2++) if (t->lvtab[c][x2] != x2) same = FALSE;
			if (!same) cv_line(dt, t->lvtab[c], ccol[c], 0, FALSE);
		}
		{
			static const int gry[3] = { 150, 150, 150 };

			cv_line(dt, t->lvtab[ch], off ? gry : ccol[ch], 1, FALSE);
		}
		mx[0] = CV_V2X(t->lvlo[ch]);
		mx[2] = CV_V2X(t->lvhi[ch]);
		mx[1] = CV_V2X(t->lvlo[ch] + (int)floor((t->lvhi[ch] - t->lvlo[ch]) *
			pow(0.5, t->lvgam[ch] / 100.0) + 0.5));
		for (k = 0; k < 3; k++)
		{
			for (y = 0; y < 12; y++)
				for (x = -y / 2 - 1; x <= y / 2 + 1; x++)
				{
					int edge = (x == -y / 2 - 1) || (x == y / 2 + 1) || (y == 11);

					if (edge) cv_pix(dt, mx[k] + x, CV_H - 12 + y, 0, 0, 0);
					else cv_pix(dt, mx[k] + x, CV_H - 12 + y, mcol[k], mcol[k], mcol[k]);
				}
		}
		cmd_repaint(dt->cvimg);
		return;
	}
	/* The levels, when there are some: dotted */
	{
		int x2, same = TRUE;
		static const int tcol[3] = { 0, 140, 140 };

		for (x2 = 0; x2 < 256; x2++) if (t->lvtab[ch][x2] != x2) same = FALSE;
		if (!same) cv_line(dt, t->lvtab[ch], tcol, 0, TRUE);
	}
	/* The curves: the other channels thin, the active one thick */
	for (c = 0; c < 4; c++)
	{
		int x2, same = TRUE;

		if (c == ch) continue;
		for (x2 = 0; x2 < 256; x2++) if (t->ctab[c][x2] != x2) same = FALSE;
		if (!same) cv_line(dt, t->ctab[c], ccol[c], 0, FALSE);	// Straight ones need no drawing
	}
	if (off)
	{
		static const int gry[3] = { 150, 150, 150 };

		cv_line(dt, t->ctab[ch], gry, 1, FALSE);
	}
	else cv_line(dt, t->ctab[ch], ccol[ch], 1, FALSE);
	/* Control points of the active channel */
	for (c = 0; c < t->cpn[ch]; c++)
	{
		int px = CV_V2X(t->cpx[ch][c]), py = CV_V2Y(t->cpy[ch][c]);

		for (y = -2; y <= 2; y++)
			for (x = -2; x <= 2; x++)
			{
				int edge = (x == -2) || (x == 2) || (y == -2) || (y == 2);

				if (edge) cv_pix(dt, px + x, py + y, 0, 0, 0);
				else cv_pix(dt, px + x, py + y, 255, 255, 255);
			}
	}
	cmd_repaint(dt->cvimg);
}

static int check_transform_defaults(transform_state *t)
{
	int i;

	if (t->lut > 0) return (TRUE); // A look is chosen
	if (t->curve_on) return (TRUE); // A curve is not straight
	if (t->gam) return (TRUE); // Bringing colours into the gamut

	for (i = 0; i < BRCOSA_ITEMS; i++)
		if (t->bcsp[i] != (i != BRCOSA_POSTERIZE ? def_bcsp.bcsp[i] :
			DEF_POSTERIZE(t->pmode))) return (TRUE);
	return (FALSE);
}

/* The buttons that act on settings wake up with them */
static void brcosa_btnstate(brcosa_dd *dt, int state)
{
	int i;

	for (i = 1; i < 4; i++)
		if (dt->buttons[i]) cmd_sensitive(dt->buttons[i], state);
}

static void brcosa_preview(brcosa_dd *dt, void *cause)
{
	int j, update = UPD_PAL;
	int do_pal = TRUE;	// palette processing

	mem_pal_copy(mem_pal, dt->pal);	// Get back normal palette

	mem_bcsp[0] = dt->t;
	effect_sel_preview_set(!dt->tmode && dt->usesel); /* Preview inside the selection only */

	if (mem_img_bpp == 3)
	{
		update = UPD_RENDER | UPD_PAL;
		do_pal = dt->pflag;
		// Unless user has just cleared toggle
		if (!do_pal && (cause != &dt->pflag)) update = UPD_RENDER;
	}
	if (do_pal)
	{
		j = dt->c01[0] > dt->c01[3] ? 3 : 0;
		transform_pal(mem_pal, dt->pal, dt->c01[j], dt->c01[j ^ 3]);
	}
	update_stuff(update);
}

static void brcosa_changed(brcosa_dd *dt, void **wdata, int what, void **where)
{
	brcosa_preview(dt, cmd_read(where, dt)); // Update everything
	if (dt->cvimg) cv_draw(dt);	// A channel may have been switched off
}

/* The curves or the look changed */
static void brcosa_touch(brcosa_dd *dt)
{
	int state;

	if (brcosa_auto) brcosa_preview(dt, NULL);
	state = check_transform_defaults(&dt->t);
	brcosa_btnstate(dt, state);
}

static void brcosa_moved(brcosa_dd *dt, void **wdata, int what, void **where)
{
	int state;
	void *cause = cmd_read(where, dt);

	if (script_cmds) return; // Useless in scripted mode
	/* They are drawn in the graph of the curves */
	if (dt->cvapx) cmd_sensitive(dt->cvapx, dt->t.lut > 0);
	if (dt->cvimg) cv_draw(dt);	// The look, gamma, brightness and contrast too
	if (brcosa_auto) brcosa_preview(dt, NULL);
	if (cause == &brcosa_auto) cmd_showhide(dt->buttons[0], !brcosa_auto);

	// Set 3 brcosa button as sensitive if the user has assigned changes
	state = check_transform_defaults(&dt->t);
	brcosa_btnstate(dt, state);
}

/* The "Mask" box: the same as "Disable Mask" of the Channels menu */
static void brcosa_mask_changed(brcosa_dd *dt, void **wdata, int what, void **where)
{
	extern void toolbar_update_settings();

	run_query(wdata);
	channel_dis[CHN_MASK] = !dt->usemask;
	update_menus();
	toolbar_update_settings();
	update_stuff(UPD_RENDER);
	brcosa_changed(dt, wdata, what, where);
}

/* Transform the layer now in main memory, with its own palette: used when the
 * transformation goes to all visible layers */
static void brcosa_core(void *p)
{
	brcosa_dd *dt = p;
	png_color orig[256];
	unsigned char *mask, *mask0, *tmp, *xbuf;
	int i, j;

	mem_pal_copy(orig, mem_pal);
	spot_undo(UNDO_COL);
	if ((mem_img_bpp != 3) || dt->pflag)
	{
		j = dt->c01[0] > dt->c01[3] ? 3 : 0;
		transform_pal(mem_pal, orig, dt->c01[j], dt->c01[j ^ 3]);
	}
	if ((mem_img_bpp == 3) && mem_preview && (mask = malloc(mem_width * 4)))
	{
		xbuf = mask + mem_width;
		mask0 = NULL;
		if (!channel_dis[CHN_MASK]) mask0 = mem_img[CHN_MASK];
		tmp = mem_img[CHN_IMAGE];
		for (i = 0; i < mem_height; i++)
		{
			prep_mask(0, 1, mem_width, mask, mask0, tmp);
			do_transform(0, 1, mem_width, mask, xbuf, tmp, 255);
			process_img(0, 1, mem_width, mask, tmp, tmp, xbuf,
				NULL, 3, BLENDF_SET | BLENDF_INVM);
			if (mask0) mask0 += mem_width;
			tmp += mem_width * 3;
		}
		free(mask);
	}
	if ((mem_img_bpp == 3) && dt->usesel) effect_sel_restore(); /* Only the selection changes */
	mem_undo_prepare();
}

/* Is the "All visible layers" / "Selected layers" box shown and ticked? */
static void click_brcosa_reset(brcosa_dd *dt);

static int brcosa_all(brcosa_dd *dt, void **wdata)
{
	if (dt->tmode || !dt->batch) return (FALSE);
	run_query(wdata); // May modify palette, through preview
	mem_pal_copy(mem_pal, dt->pal);
	return (batch_all);
}

static void brcosa_btn(brcosa_dd *dt, void **wdata, int what)
{
	unsigned char *mask, *mask0, *tmp, *xbuf;
	int i;

	mem_pal_copy(mem_pal, dt->pal);

	if (what == op_EVT_CANCEL); 
	else if (brcosa_all(dt, wdata))
	{
		/* Apply to all visible layers (the current one included) */
		mem_bcsp[0] = dt->t;
		layers_batch_run(brcosa_core, dt, TRUE, BATCH_NOCH);
		if (mem_preview_clip && (mem_img_bpp == 3) && (mem_clip_bpp == 3))
			do_transform(0, 1, mem_clip_w * mem_clip_h, NULL,
				mem_clipboard, mem_clipboard, 0);
	}
	else if (!dt->tmode) // OK/Apply
	{
		// !!! Buttons disabled for default values
		spot_undo(UNDO_COL);

		run_query(wdata); // This may modify palette if preview active

		brcosa_preview(dt, NULL); // This definitely modifies it
		while (mem_preview && (mem_img_bpp == 3)) // This modifies image
		{
			mask = malloc(mem_width * 4);
			if (!mask) break;
			xbuf = mask + mem_width;
			mask0 = NULL;
			if (!channel_dis[CHN_MASK]) mask0 = mem_img[CHN_MASK];
			tmp = mem_img[CHN_IMAGE];
			for (i = 0; i < mem_height; i++)
			{
				prep_mask(0, 1, mem_width, mask, mask0, tmp);
				do_transform(0, 1, mem_width, mask, xbuf, tmp, 255);
				process_img(0, 1, mem_width, mask, tmp, tmp, xbuf,
					NULL, 3, BLENDF_SET | BLENDF_INVM);
				if (mask0) mask0 += mem_width;
				tmp += mem_width * 3;
			}
			free(mask);
			break;
		}
		if ((mem_img_bpp == 3) && dt->usesel) effect_sel_restore(); /* Only the selection changes */
		if ((mem_img_bpp == 1) && !dt->tmode)
		{
			unsigned char *sm = effect_sel_map();

			if (sm)
			{
				free(sm);
				alert_box(_("Information"), _("The colours of an indexed image are in its "
					"palette: the change applies to the whole image, not to the selection."), NULL);
			}
		}
		if (mem_preview_clip && (mem_img_bpp == 3) && (mem_clip_bpp == 3))
		{
			// This modifies clipboard
			do_transform(0, 1, mem_clip_w * mem_clip_h, NULL,
				mem_clipboard, mem_clipboard, 0);
		}
		mem_undo_prepare();
	}
	else // OK/Apply for transform mode
	{
		run_query(wdata); // May modify palette, through preview
		mem_bcsp[1] = dt->t; // Safe: buttons disabled for default values
		mem_pal_copy(mem_pal, dt->pal); // Restore palette
		if (mem_blend) update_stuff(UPD_MODE);
	}

	// Disable preview for final update
	if (what != op_EVT_CLICK) effect_sel_preview_set(FALSE);
	if (what != op_EVT_CLICK) mem_preview = mem_preview_clip = FALSE , proof_set(0);

	update_stuff(UPD_PAL);

	if (what != op_EVT_CLICK) // OK/Cancel
	{
		void **xb = dt->xb;

		run_destroy(wdata);
		if (xb) // Transform mode
		{
			// Toggle transform off if still uninitialized
			if (!mem_bcsp[1].bcsp[BRCOSA_POSTERIZE])
				cmd_set(xb, FALSE);
			// Show its dialog
			cmd_showhide(GET_WINDOW(wdata_slot(xb)), TRUE);
		}
	}
	else if (!dt->tmode) // Apply
	{
		/* The image now holds the changes: reload the palette, make the
		 * histogram again and start over from default settings (this
		 * does the preview too) */
		mem_pal_copy(dt->pal, mem_pal);
		cv_hist(dt);
		click_brcosa_reset(dt);
	}
}

static void click_brcosa_reset(brcosa_dd *dt)
{
	int i;

	mem_pal_copy(mem_pal, dt->pal);

	for (i = 0; i < BRCOSA_ITEMS; i++)
		cmd_set(dt->sss[i], i != BRCOSA_POSTERIZE ? def_bcsp.bcsp[i] :
			DEF_POSTERIZE(dt->t.pmode));
	cmd_set(dt->lutsel, 0);
	cmd_set(dt->lutks, 100);
	dt->t.gam = dt->gamfit = 0;
	dt->lvbusy = TRUE;
	cmd_set(dt->gamchk, 0);
	dt->cvproof = 0;	// The print proof too
	cmd_set(dt->cvpsel, 0);
	proof_set(0);
	dt->lvbusy = FALSE;
	/* The curves are not widgets: straight again, then the preview is made
	 * again whatever Auto-Preview says, so that the image really goes back */
	curve_reset(&dt->t, -1);
	dt->cvch = 0;
	cmd_set(dt->cvsel, 0);	// Back on RGB
	cv_lv_load(dt);
	cv_draw(dt);
	brcosa_preview(dt, NULL);
	{
		int state = check_transform_defaults(&dt->t);

		brcosa_btnstate(dt, state);
	}
}

/// Curves: the graph answers the mouse

static void cv_changed(brcosa_dd *dt)
{
	curve_build(&dt->t);
	cv_draw(dt);
	brcosa_touch(dt);
}

/* The levels of the active channel, into the spin buttons */
static void cv_lv_load(brcosa_dd *dt)
{
	transform_state *t = &dt->t;
	int ch = dt->cvch, i;

	dt->lvv[0] = t->lvlo[ch];
	dt->lvv[1] = t->lvgam[ch];
	dt->lvv[2] = t->lvhi[ch];
	dt->lvv[3] = t->lvolo[ch];
	dt->lvv[4] = t->lvohi[ch];
	if (!dt->lvs[0]) return;
	dt->lvbusy = TRUE;
	for (i = 0; i < 5; i++) cmd_set(dt->lvs[i], dt->lvv[i]);
	dt->lvbusy = FALSE;
}

static void cv_lv_spin(brcosa_dd *dt, void **wdata, int what, void **where)
{
	transform_state *t = &dt->t;
	int ch = dt->cvch;

	if (dt->lvbusy) return;
	cmd_read(where, dt);
	t->lvlo[ch] = dt->lvv[0];
	t->lvgam[ch] = dt->lvv[1];
	t->lvhi[ch] = dt->lvv[2];
	t->lvolo[ch] = dt->lvv[3];
	t->lvohi[ch] = dt->lvv[4];
	cv_changed(dt);
}

/* Automatic correction, into the levels: each colour channel gets the black
 * and white points where its histogram really begins and ends (this removes a
 * colour cast and stretches the contrast), then the common gamma brings the
 * average brightness near the middle. The curves and the rest stay as they are */
static void cv_lv_auto(brcosa_dd *dt)
{
	static const double wgt[3] = { 0.299, 0.587, 0.114 };
	transform_state *t = &dt->t;
	double mean = 0.0, gam;
	int c, x;

	for (c = 1; c < 4; c++)
	{
		double tot = 0.0, cum = 0.0, sum = 0.0;
		int lo = 0, hi = 255;

		for (x = 0; x < 256; x++) tot += dt->cvhist[c][x];
		if (tot < 1.0) return;
		for (x = 0; x < 256; x++)
		{
			cum += dt->cvhist[c][x];
			if (cum >= tot * 0.001) { lo = x; break; }
		}
		for (cum = 0.0 , x = 255; x >= 0; x--)
		{
			cum += dt->cvhist[c][x];
			if (cum >= tot * 0.001) { hi = x; break; }
		}
		if (hi <= lo) { lo = 0; hi = 255; }
		t->lvlo[c] = lo;
		t->lvhi[c] = hi;
		t->lvgam[c] = 100;
		for (x = 0; x < 256; x++)
		{
			double v = (double)(x - lo) / (hi - lo);

			sum += dt->cvhist[c][x] * (v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v);
		}
		mean += wgt[c - 1] * sum / tot;
	}
	/* Common levels: the white and black ones are left alone, the gamma moves the mean to the middle */
	t->lvlo[0] = 0;
	t->lvhi[0] = 255;
	gam = 100.0;
	if ((mean > 0.02) && (mean < 0.98))
		gam = 100.0 * log(mean) / log(0.5);
	t->lvgam[0] = (int)floor((gam < 60.0 ? 60.0 : gam > 180.0 ? 180.0 : gam) + 0.5);
	cv_lv_load(dt);
	cv_changed(dt);
}

/* Eyedroppers of the levels. The button grabs the pointer and fires this when
 * the image is clicked; the colour is taken from the original image (not from
 * the screen, where the preview is already applied) around the pointer.
 * Black / white: the black / white point of the channel. With the common (RGB)
 * channel the three colour channels are corrected, which also removes a colour cast */
/* Colour of the original image under the pointer (mean of 3x3 pixels);
 * FALSE when the pointer is not on the image */
static int cv_sample(int *v)
{
	mouse_ext m;
	double sum[3] = { 0, 0, 0 };
	int zoom = 1, scale = 1, x0, y0, x, y, n = 0, c;

	if (!mem_img[CHN_IMAGE]) return (FALSE);
	cmd_peekv(drawing_canvas, &m, sizeof(m), CANVAS_FIND_MOUSE);
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);
	x0 = floor_div((m.x - margin_main_x) * zoom, scale);
	y0 = floor_div((m.y - margin_main_y) * zoom, scale);
	if ((x0 < 0) || (y0 < 0) || (x0 >= mem_width) || (y0 >= mem_height))
		return (FALSE);	// Not on the image
	for (y = y0 - 1; y <= y0 + 1; y++)
	for (x = x0 - 1; x <= x0 + 1; x++)
	{
		unsigned char *p;

		if ((x < 0) || (y < 0) || (x >= mem_width) || (y >= mem_height))
			continue;
		if (mem_img_bpp == 1)
		{
			png_color *pc = mem_pal + mem_img[CHN_IMAGE][y * mem_width + x];
			sum[0] += pc->red; sum[1] += pc->green; sum[2] += pc->blue;
		}
		else
		{
			p = mem_img[CHN_IMAGE] + (y * mem_width + x) * 3;
			sum[0] += p[0]; sum[1] += p[1]; sum[2] += p[2];
		}
		n++;
	}
	if (!n) return (FALSE);
	for (c = 0; c < 3; c++) v[c] = (int)floor(sum[c] / n + 0.5);
	return (TRUE);
}

static void cv_pick(brcosa_dd *dt, void **wdata, int what, void **where)
{
	transform_state *t = &dt->t;
	void **orig = origin_slot(where);
	int c, i, v[3], mode = 0, ch = dt->cvch;

	for (i = 0; i < 3; i++) if (orig == dt->lvd[i]) mode = i;
	if (!cv_sample(v)) return;
	if (mode == 2)	// Curves: a new control point where the pixel is, on the curve (nothing moves yet)
	{
		int n = t->cpn[ch], val = ch ? v[ch - 1] :
			(int)floor(0.299 * v[0] + 0.587 * v[1] + 0.114 * v[2] + 0.5);

		if (n >= CURVE_MAXPT) return;
		for (i = 1; (i < n) && (t->cpx[ch][i] < val); i++);
		if ((val <= t->cpx[ch][i - 1]) || (val >= t->cpx[ch][i])) return;	// There is a point already
		memmove(t->cpx[ch] + i + 1, t->cpx[ch] + i, n - i);
		memmove(t->cpy[ch] + i + 1, t->cpy[ch] + i, n - i);
		t->cpx[ch][i] = val;
		t->cpy[ch][i] = t->ctab[ch][val];
		t->cpn[ch]++;
		cv_changed(dt);
		return;
	}

	for (c = 1; c < 4; c++)
	{
		int val = v[c - 1];

		if ((ch > 0) && (ch != c)) continue;
		if (mode == 0) t->lvlo[c] = val < t->lvhi[c] ? val : t->lvhi[c] - 1;
		else t->lvhi[c] = val > t->lvlo[c] ? val : t->lvlo[c] + 1;
	}
	cv_lv_load(dt);
	cv_changed(dt);
}

/* Tips and a mark beside the icon of each eyedropper: black and white
 * point, and a curve point; the buttons are made small */
static void cv_drop_style(brcosa_dd *dt)
{
	const char *tip[3] = { _("Pick the black point in the image"),
		_("Pick the white point in the image"),
		_("Add a curve point from a pixel of the image") };
	const char *mark[3] = { "<span foreground=\"#000000\">\342\227\217</span>",
		"<span foreground=\"#000000\">\342\227\213</span>",
		"<b>+</b>" };
	int i;

	GtkCssProvider *css = gtk_css_provider_new();

	gtk_css_provider_load_from_data(css, "button { padding: 1px 3px; min-width: 0; min-height: 0; }", -1, NULL);
	for (i = 0; i < 3; i++)
	{
		GtkWidget *btn = (GtkWidget *)dt->lvd[i][0], *child, *box, *lab;

		if (!btn) continue;
		gtk_widget_set_tooltip_text(btn, tip[i]);
		gtk_style_context_add_provider(gtk_widget_get_style_context(btn),
			GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
		child = gtk_bin_get_child(GTK_BIN(btn));
		if (!child) continue;
		box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
		lab = gtk_label_new(NULL);
		gtk_label_set_markup(GTK_LABEL(lab), mark[i]);
		g_object_ref(child);
		gtk_container_remove(GTK_CONTAINER(btn), child);
		gtk_box_pack_start(GTK_BOX(box), child, FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(box), lab, FALSE, FALSE, 0);
		g_object_unref(child);
		gtk_container_add(GTK_CONTAINER(btn), box);
		gtk_widget_show_all(box);
	}
	g_object_unref(css);
}

static void cv_proof_changed(brcosa_dd *dt, void **wdata, int what, void **where)
{
	if (dt->lvbusy) return;
	cmd_read(where, dt);
	if (dt->cvproof)
	{
		int ok = TRUE;

		if (dt->cvproof == 4 ? !inifile_get(CMYK_GREY_INI, "")[0] :
			(!inifile_get(CMYK_SRC_INI, "")[0] || !inifile_get(CMYK_DEST_INI, "")[0]))
		{
			alert_box(_("Error"), dt->cvproof == 4 ?
				_("The grayscale ICC profile is not configured.\n"
				"Set it in Preferences, under the \"Paths\" tab.") :
				_("CMYK profile paths are not configured.\n"
				"Set them in Preferences, under the \"Paths\" tab."), NULL);
			ok = FALSE;
		}
		else if (!proof_set(dt->cvproof))
		{
			alert_box(_("Error"), _("The ICC profiles cannot be used.\n"
				"Check them in Preferences, under the \"Paths\" tab."), NULL);
			ok = FALSE;
		}
		if (!ok)
		{
			dt->cvproof = 0;
			dt->lvbusy = TRUE;
			cmd_set(dt->cvpsel, 0);
			dt->lvbusy = FALSE;
		}
	}
	else proof_set(0);
	brcosa_preview(dt, NULL);
}

static void cv_gam_changed(brcosa_dd *dt, void **wdata, int what, void **where)
{
	int state;

	if (dt->lvbusy) return;
	cmd_read(where, dt);
	if (dt->gamfit)
	{
		if (!inifile_get(CMYK_SRC_INI, "")[0] || !inifile_get(CMYK_DEST_INI, "")[0])
		{
			alert_box(_("Error"), _("CMYK profile paths are not configured.\n"
				"Set them in Preferences, under the \"Paths\" tab."), NULL);
			dt->gamfit = 0;
		}
		else if (!gamut_build())
		{
			alert_box(_("Error"), _("The ICC profiles cannot be used.\n"
				"Check them in Preferences, under the \"Paths\" tab."), NULL);
			dt->gamfit = 0;
		}
		if (!dt->gamfit)
		{
			dt->lvbusy = TRUE;
			cmd_set(dt->gamchk, 0);
			dt->lvbusy = FALSE;
		}
	}
	dt->t.gam = dt->gamfit ? 100 : 0;
	brcosa_preview(dt, NULL);
	state = check_transform_defaults(&dt->t);
	brcosa_btnstate(dt, state);
}

static void cv_mode_changed(brcosa_dd *dt, void **wdata, int what, void **where)
{
	cmd_read(where, dt);
	cmd_sensitive(dt->lvd[2], !dt->cvmode);	// Curve point: in Curves only
	dt->cvdrag = -1;
	cv_draw(dt);
}

static int cv_mouse(brcosa_dd *dt, void **wdata, int what, void **where,
	mouse_ext *mouse)
{
	transform_state *t = &dt->t;
	int ch = dt->cvch, n = t->cpn[ch], i, near = -1, best = 8 * 8 + 1;
	int vx = mouse->x < 0 ? 0 : mouse->x > CV_W - 1 ? 255 : CV_X2V(mouse->x);
	int vy = mouse->y < 0 ? 255 : mouse->y > CV_H - 1 ? 0 : CV_Y2V(mouse->y);

	if (what == op_EVT_RMOUSE)	// Button released
	{
		dt->cvdrag = -1;
		return (TRUE);
	}
	if (dt->cvmode)		// Levels: the three markers
	{
		int k, v, bx[3];

		bx[0] = CV_V2X(t->lvlo[ch]);
		bx[2] = CV_V2X(t->lvhi[ch]);
		bx[1] = CV_V2X(t->lvlo[ch] + (int)floor((t->lvhi[ch] - t->lvlo[ch]) *
			pow(0.5, t->lvgam[ch] / 100.0) + 0.5));
		if (what == op_EVT_MMOUSE)
		{
			k = dt->cvdrag;
			if ((k < 0) || (k > 2)) return (TRUE);
			if (k == 0) t->lvlo[ch] = vx > t->lvhi[ch] - 1 ? t->lvhi[ch] - 1 : vx;
			else if (k == 2) t->lvhi[ch] = vx < t->lvlo[ch] + 1 ? t->lvlo[ch] + 1 : vx;
			else
			{
				double m = (double)(vx - t->lvlo[ch]) / (t->lvhi[ch] - t->lvlo[ch]);

				m = m < 0.01 ? 0.01 : m > 0.99 ? 0.99 : m;
				v = (int)floor(100.0 * log(m) / log(0.5) + 0.5);
				t->lvgam[ch] = v < 10 ? 10 : v > 999 ? 999 : v;
			}
			cv_lv_load(dt);
			cv_changed(dt);
			return (TRUE);
		}
		if (mouse->button == 0) return (TRUE);
		for (k = 0 , near = -1 , best = 14; k < 3; k++)
		{
			int d = abs(bx[k] - mouse->x);

			if (d < best) best = d , near = k;
		}
		if (near < 0) return (TRUE);
		if (mouse->count == 2)	// Back to the start value
		{
			if (near == 0) t->lvlo[ch] = 0;
			else if (near == 2) t->lvhi[ch] = 255;
			else t->lvgam[ch] = 100;
			cv_lv_load(dt);
			cv_changed(dt);
			return (TRUE);
		}
		dt->cvdrag = near;
		return (TRUE);
	}
	if (what == op_EVT_MMOUSE)	// Moving
	{
		int k = dt->cvdrag, lo, hi;

		if ((k < 0) || (k >= n)) return (TRUE);
		lo = k > 0 ? t->cpx[ch][k - 1] + 1 : 0;
		hi = k < n - 1 ? t->cpx[ch][k + 1] - 1 : 255;
		if ((k == 0) || (k == n - 1)) lo = hi = t->cpx[ch][k];	// Ends stay at the edges
		t->cpx[ch][k] = vx < lo ? lo : vx > hi ? hi : vx;
		t->cpy[ch][k] = vy;
		cv_changed(dt);
		return (TRUE);
	}
	if (mouse->button == 0) return (TRUE);
	/* Pressed: on a point (take it), or on the curve (add one) */
	for (i = 0; i < n; i++)
	{
		int dx = CV_V2X(t->cpx[ch][i]) - mouse->x;
		int dy = CV_V2Y(t->cpy[ch][i]) - mouse->y, d = dx * dx + dy * dy;

		if (d < best) best = d , near = i;
	}
	if ((mouse->button == 3) || (mouse->count == 2))	// Remove the point
	{
		if ((near > 0) && (near < n - 1))
		{
			memmove(t->cpx[ch] + near, t->cpx[ch] + near + 1, n - near - 1);
			memmove(t->cpy[ch] + near, t->cpy[ch] + near + 1, n - near - 1);
			t->cpn[ch]--;
			dt->cvdrag = -1;
			cv_changed(dt);
		}
		return (TRUE);
	}
	if (near >= 0) dt->cvdrag = near;
	else if (n < CURVE_MAXPT)
	{
		for (i = 1; (i < n) && (t->cpx[ch][i] < vx); i++);
		if ((vx <= t->cpx[ch][i - 1]) || (vx >= t->cpx[ch][i])) return (TRUE);	// No room
		memmove(t->cpx[ch] + i + 1, t->cpx[ch] + i, n - i);
		memmove(t->cpy[ch] + i + 1, t->cpy[ch] + i, n - i);
		t->cpx[ch][i] = vx;
		t->cpy[ch][i] = vy;
		t->cpn[ch]++;
		dt->cvdrag = i;
		cv_changed(dt);
	}
	return (TRUE);
}

/// The settings as a new look: a grid of colours goes through the whole
/// transformation (but the posterization) and is written as a .cube file

#define BAKE_N 33

static transform_state bake_t;	// Settings when the button was pressed

static void bake_num(char *out, int v)	// 0..255 -> 0.000000 .. 1.000000, always with a dot
{
	int m = (v * 1000000 + 127) / 255;

	sprintf(out, "%d.%06d", m / 1000000, m % 1000000);
}

int brcosa_save_look(char *path)
{
	transform_state keep = mem_bcsp[0];
	unsigned char *buf;
	const char *nm;
	char a[16], b[16], c[16], title[256];
	size_t i, n = (size_t)BAKE_N * BAKE_N * BAKE_N, l;
	int r, g, bl, res = -1;
	FILE *fp;

	buf = malloc(n * 3);
	if (!buf) return (-1);
	for (i = 0 , bl = 0; bl < BAKE_N; bl++)
		for (g = 0; g < BAKE_N; g++)
			for (r = 0; r < BAKE_N; r++ , i++)	// Red runs fastest
			{
				buf[i * 3] = (r * 255 + (BAKE_N - 1) / 2) / (BAKE_N - 1);
				buf[i * 3 + 1] = (g * 255 + (BAKE_N - 1) / 2) / (BAKE_N - 1);
				buf[i * 3 + 2] = (bl * 255 + (BAKE_N - 1) / 2) / (BAKE_N - 1);
			}
	mem_bcsp[0] = bake_t;
	mem_bcsp[0].bcsp[BRCOSA_POSTERIZE] = DEF_POSTERIZE(bake_t.pmode);	// Not baked
	do_transform(0, 1, n, NULL, buf, buf, 0);
	mem_bcsp[0] = keep;

	fp = fopen(path, "w");
	if (fp)
	{
		nm = strrchr(path, DIR_SEP);
		nm = nm ? nm + 1 : path;
		l = strlen(nm);
		if ((l > 5) && !g_ascii_strcasecmp(nm + l - 5, ".cube")) l -= 5;
		snprintf(title, sizeof(title), "%.*s", (int)(l > 200 ? 200 : l), nm);
		fprintf(fp, "# Made by mtPaint from the settings of Transform Colour\n");
		fprintf(fp, "TITLE \"%s\"\nLUT_3D_SIZE %d\nDOMAIN_MIN 0.0 0.0 0.0\nDOMAIN_MAX 1.0 1.0 1.0\n",
			title, BAKE_N);
		for (i = 0; i < n; i++)
		{
			bake_num(a, buf[i * 3]);
			bake_num(b, buf[i * 3 + 1]);
			bake_num(c, buf[i * 3 + 2]);
			fprintf(fp, "%s %s %s\n", a, b, c);
		}
		res = fclose(fp) ? -1 : 0;
	}
	free(buf);
	return (res);
}

/// The look as settings: the gamma, brightness, contrast and saturation that
/// come closest to what the look does, found by trying; the look is then off

static double ap_err(const transform_state *t, const unsigned char *want, int gam, int br, int co)
{
	unsigned char tab[256];
	double e = 0.0;
	int v;

	cv_tone(t, gam, br, co, tab);
	for (v = 0; v < 256; v++) e += (double)(tab[v] - want[v]) * (tab[v] - want[v]);
	return (e);
}

static void cv_approx(brcosa_dd *dt)
{
	static const int step[5] = { 64, 24, 8, 3, 1 };
	transform_state *t = &dt->t;
	unsigned char want[256], tab[256];
	const unsigned char *lt;
	double best, e, num = 0.0, den = 0.0;
	int p[3] = { 100, 0, 0 };		// Gamma, brightness, contrast
	const int lo[3] = { 20, -255, -100 }, hi[3] = { 500, 255, 100 };
	int n, v, i, j, k, dir, moved, sat, r, g, b;

	if (!dt->cvimg || (t->lut <= 0) || (t->lutk <= 0)) return;
	lt = lut_table(t->lut, &n);
	if (!lt) return;
	/* What the look does to greys */
	for (v = 0; v < 256; v++)
	{
		r = g = b = v;
		lut_pixel(lt, n, &r, &g, &b, t->lutk > 100 ? 100 : t->lutk);
		want[v] = (r + g + b + 1) / 3;
	}
	/* Tone: from big steps to small ones, one setting at a time */
	best = ap_err(t, want, p[0], p[1], p[2]);
	for (k = 0; k < 5; k++)
		for (moved = TRUE , j = 0; moved && (j < 40); j++)
		{
			moved = FALSE;
			for (i = 0; i < 3; i++)
				for (dir = -1; dir <= 1; dir += 2)
				{
					int q[3] = { p[0], p[1], p[2] };
					int st = i == 1 ? step[k] * 2 : step[k];

					q[i] += dir * st;
					if ((q[i] < lo[i]) || (q[i] > hi[i])) continue;
					e = ap_err(t, want, q[0], q[1], q[2]);
					if (e < best) { best = e; p[0] = q[0]; p[1] = q[1]; p[2] = q[2]; moved = TRUE; }
				}
		}
	/* Saturation: on a grid of colours, how much more the look pulls the
	 * colours away from their grey than the tone alone does */
	cv_tone(t, p[0], p[1], p[2], tab);
	for (r = 0; r < 256; r += 51)
		for (g = 0; g < 256; g += 51)
			for (b = 0; b < 256; b += 51)
			{
				int c[3] = { r, g, b }, m[3], l[3], k2;
				double lm;

				for (k2 = 0; k2 < 3; k2++) m[k2] = tab[c[k2]];
				l[0] = r; l[1] = g; l[2] = b;
				lut_pixel(lt, n, l, l + 1, l + 2, t->lutk > 100 ? 100 : t->lutk);
				lm = (299.0 * m[0] + 587.0 * m[1] + 114.0 * m[2]) / 1000.0;
				for (k2 = 0; k2 < 3; k2++)
				{
					num += (l[k2] - m[k2]) * (m[k2] - lm);
					den += (m[k2] - lm) * (m[k2] - lm);
				}
			}
	sat = den > 1.0 ? (int)floor(100.0 * num / den + 0.5) : 0;
	sat = sat < -100 ? -100 : sat > 100 ? 100 : sat;
	cmd_set(dt->sss[4], p[0]);
	cmd_set(dt->sss[0], p[1]);
	cmd_set(dt->sss[1], p[2]);
	cmd_set(dt->sss[2], sat);
	cmd_set(dt->lutsel, 0);
	cv_draw(dt);
	brcosa_preview(dt, NULL);
}

static void cv_save_look(brcosa_dd *dt)
{
	bake_t = dt->t;
	file_selector(FS_LUT_SAVE);
}

static void cv_chan_changed(brcosa_dd *dt, void **wdata, int what, void **where)
{
	cmd_read(where, dt);
	dt->cvdrag = -1;
	cv_lv_load(dt);
	cv_draw(dt);
}

static char *cv_txt[] = { _("RGB"), _("Red"), _("Green"), _("Blue") };
static char *lv_txt[] = { _("Curves"), _("Levels") };
static char *proof_txt[] = { _("None"), _("Relative"), _("Perceptual"), _("Gamut warning"), _("Grayscale") };

/* Spinslider and option list placed in a table cell, with the room of the
 * slider given (the spin has the room of 5 characters, set once the window exists) */
#define TLSPINSLIDEfw(V,V0,V1,W,X,Y) WBrhf_t(SPINSLIDE, 5), WBfield(V), \
	(void *)(V0), (void *)(V1), WBwh(W, 0), WBxyl(X, Y, 1)
#define TLOPTDe_(SP,V,HS,X,Y) WBr2hf_t(OPTD, 3 + 2), WBfield(V), WBfield(SP), \
	EVENT(SELECT, HS), WBxyl(X, Y, 1)

/* An empty label that takes the free room of a row */
#define XSPACER WBh_x(LABEL, 1), (" ")

#define WBbase brcosa_dd
static void *brcosa_code[] = {
	WPMOUSE, WINDOWm(_("Transform Colour")), NORESIZE,
	BORDER(TABLE, 10), BORDER(SPINSLIDE, 0),
	TABLE(4, 4), OPNAME0,
	TLLABEL(_("Gamma"), 0, 0),
	REF(sss[4]), TLSPINSLIDEfw(t.bcsp[4], 20, 500, 110, 1, 0),
	EVENT(CHANGE, brcosa_moved),
	TLLABEL(_("Brightness"), 2, 0),
	REF(sss[0]), TLSPINSLIDEfw(t.bcsp[0], -255, 255, 110, 3, 0),
	EVENT(CHANGE, brcosa_moved),
	TLLABEL(_("Contrast"), 0, 1),
	REF(sss[1]), TLSPINSLIDEfw(t.bcsp[1], -100, 100, 110, 1, 1),
	EVENT(CHANGE, brcosa_moved),
	TLLABEL(_("Saturation"), 2, 1),
	REF(sss[2]), TLSPINSLIDEfw(t.bcsp[2], -100, 100, 110, 3, 1),
	EVENT(CHANGE, brcosa_moved),
	TLLABEL(_("Hue"), 0, 2),
	REF(sss[5]), TLSPINSLIDEfw(t.bcsp[5], -1529, 1529, 110, 1, 2),
	EVENT(CHANGE, brcosa_moved),
	TLLABEL(_("Posterize"), 2, 2),
	REF(sss[3]),
	TLSPINSLIDEfw(t.bcsp[3], 1, 8, 110, 3, 2),	// Posterize: bits per channel
	EVENT(CHANGE, brcosa_moved),
	/* Channels changed: right under the sliders */
	TLLABEL(_("Affected channels"), 0, 3),
	TLHBOXl(1, 3, 3),
	CHECK(_("Red"), t.allow[0]), EVENT(CHANGE, brcosa_changed),
	CHECK(_("Green"), t.allow[1]), EVENT(CHANGE, brcosa_changed),
	CHECK(_("Blue"), t.allow[2]), EVENT(CHANGE, brcosa_changed),
	WDONE,
	WDONE,
	HSEP,
	/* Look: a 3D LUT (built-in or from the user's folder) with its strength */
	BORDER(TABLE, 10), BORDER(SPINSLIDE, 0),
	TABLE(4, 1), OPNAME0,
	TLLABEL(_("Look (LUT)"), 0, 0),
	REF(lutsel), TLOPTDe_(lutnames, t.lut, brcosa_moved, 1, 0),
	TLLABEL(_("Intensity"), 2, 0),
	REF(lutks), TLSPINSLIDEfw(t.lutk, 0, 100, 110, 3, 0),
	EVENT(CHANGE, brcosa_moved),
	WDONE,
	HSEP,
	/* Curves, under the look: one line of controls, then the graph */
	HBOXbp(10, 6, 0),
	REF(cvmsel), OPTe(lv_txt, 2, cvmode, cv_mode_changed),
	REF(cvsel), OPTe(cv_txt, 4, cvch, cv_chan_changed),
	REF(cvapx), UBUTTON(_("Approximate settings"), cv_approx),
	UBUTTON(_("Save as LUT ..."), cv_save_look),
	WDONE,
	HBOXbp(10, 6, 0),
	TALLOC(cvrgb, cvwh[2]),
	XSPACER,	// Empty and stretching on both sides: the graph is centred
	REF(cvimg), RGBIMAGE(cvrgb, cvwh),
		EVENT(MOUSE, cv_mouse), EVENT(MMOUSE, cv_mouse), EVENT(RMOUSE, cv_mouse),
	XSPACER,
	WDONE,
	/* Levels of the active channel: input black, gamma and white, output black and white */
	BORDER(TABLE, 6),
	TABLE(8, 2),
	TLLABEL(_("Input"), 0, 0),
	REF(lvs[0]), TLSPIN(lvv[0], 0, 254, 1, 0), EVENT(CHANGE, cv_lv_spin),
	REF(lvs[1]), TLSPIN(lvv[1], 10, 999, 2, 0), EVENT(CHANGE, cv_lv_spin),
	REF(lvs[2]), TLSPIN(lvv[2], 1, 255, 3, 0), EVENT(CHANGE, cv_lv_spin),
	TLBUTTON(_("Auto"), cv_lv_auto, 4, 0),
	REF(lvd[0]), EYEDROPPER(lvdv[0], cv_pick, 5, 0),
	REF(lvd[1]), EYEDROPPER(lvdv[1], cv_pick, 6, 0),
	REF(lvd[2]), EYEDROPPER(lvdv[2], cv_pick, 7, 0),
	TLLABEL(_("Output"), 0, 1),
	REF(lvs[3]), TLSPIN(lvv[3], 0, 254, 1, 1), EVENT(CHANGE, cv_lv_spin),
	REF(lvs[4]), TLSPIN(lvv[4], 1, 255, 2, 1), EVENT(CHANGE, cv_lv_spin),
	WDONE,
///	MIDDLE SECTION
	HSEP,
	HBOXbp(10, 0, 0),
	MLABEL(_("Print proof")),
	REF(cvpsel), OPTe(proof_txt, 5, cvproof, cv_proof_changed),
	VSEP,
	REF(gamchk), CHECK(_("Bring into gamut"), gamfit), EVENT(CHANGE, cv_gam_changed),
	REF(cvnote), MLABELr(" "),	// "Channel off" when the channel is not changed
	WDONE,
	HSEP,
	/* What the changes apply to: image, clipboard, palette, and the range of the palette */
	UNLESSx(tmode, 1),
		HBOXbp(10, 6, 0),
		IFx(rgb, 2),
			CHECKv(_("Image"), mem_preview),
			EVENT(CHANGE, brcosa_changed),
			IFx(rgbclip, 3),
				CHECKv(_("Selected area"), mem_preview_clip),
				EVENT(CHANGE, brcosa_changed),
			ENDIF(3),
			IFx(hassel, 5),
				CHECK(_("Selection"), usesel),
				TIP(_("The change applies inside the selection (rectangle or polygon) only")),
				EVENT(CHANGE, brcosa_changed),
			ENDIF(5),
			IFx(hasmask, 6),
				CHECK(_("Mask"), usemask),
				TIP(_("The mask protects part of the image: the change does not apply where it protects, and fades along its soft edges")),
				EVENT(CHANGE, brcosa_mask_changed),
			ENDIF(6),
			CHECK(_("Palette"), pflag),
			EVENT(CHANGE, brcosa_changed),
		ENDIF(2),
		MLABEL(_("Palette range")),
		BORDER(SPIN, 0),
		REF(c01w[0]), XSPINa(c01[0]), EVENT(CHANGE, brcosa_changed), OPNAME("from"),
		REF(c01w[1]), XSPINa(c01[3]), EVENT(CHANGE, brcosa_changed), OPNAME("to"),
		WDONE,
	ENDIF(1),
	IFv(batch_show), CHECKv(_("All visible layers"), batch_all),
	IFv(batch_sel), CHECKv(_("Selected layers"), batch_all),
///	BOTTOM AREA
	HSEP,
	EQBOXB,
	BORDER(BUTTON, 4),
	CANCELBTN(_("Close"), brcosa_btn),
	REF(buttons[0]), BUTTON(_("Preview"), brcosa_changed),
	REF(buttons[1]), BUTTON(_("Reset"), click_brcosa_reset),
	REF(buttons[2]), BUTTON(_("Apply"), brcosa_btn),
	IFx(tmode, 4),
		REF(buttons[3]), OKBTN(_("OK"), brcosa_btn),
	ENDIF(4),
	WSHOW
};
#undef WBbase

void pressed_brcosa(void **xb)
{
	brcosa_dd tdata = { def_bcsp, mem_img_bpp == 3, FALSE, !!xb,
		mem_clipboard && (mem_clip_bpp == 3), FALSE,
		{ 0, 0, mem_cols - 1, mem_cols - 1, 0, mem_cols - 1 }, xb };

	/* Posterize is always by bits, and the preview always follows the changes
	 * (what older settings may say is ignored) */
	def_bcsp.pmode = tdata.t.pmode = 0;
	brcosa_auto = TRUE;
	tdata.t.bcsp[BRCOSA_POSTERIZE] = DEF_POSTERIZE(0);
	/* Remember settings for transform mode if initialized */
	if (xb && mem_bcsp[1].bcsp[BRCOSA_POSTERIZE])
	{
		tdata.t = mem_bcsp[1];
		if (tdata.t.pmode) /* Saved by an older version */
		{
			tdata.t.pmode = 0;
			tdata.t.bcsp[BRCOSA_POSTERIZE] = DEF_POSTERIZE(0);
		}
	}
	tdata.hassel = effect_sel_exists();
	tdata.hasmask = mem_img[CHN_MASK] != NULL;
	tdata.usesel = tdata.hassel;
	tdata.usemask = tdata.hasmask && !channel_dis[CHN_MASK];
	mem_pal_copy(tdata.pal, mem_pal);	// Remember original palette
	/* The looks start from "None", and the list is read again each time */
	lut_scan(inifile_get("lutDir", ""));
	tdata.lutnames = lut_names();
	if (!xb || !mem_bcsp[1].bcsp[BRCOSA_POSTERIZE]) tdata.t.lut = 0 , tdata.t.lutk = 100;
	tdata.t.gam = 0;
	if (!tdata.t.cpn[0]) curve_reset(&tdata.t, -1);	// Straight curves
	tdata.cvwh[0] = CV_W;
	tdata.cvwh[1] = CV_H;
	tdata.cvwh[2] = CV_W * CV_H * 3;
	tdata.cvdrag = -1;
	cv_hist(&tdata);
	mem_bcsp[0] = tdata.t; // !!! In case a redraw happens inside run_create()

	mem_preview = TRUE;	// Enable live preview in RGB mode
	proof_set(0);

	batch_dialog_begin();
	if (xb) batch_show = batch_sel = batch_any = FALSE; // Transform mode: nothing to apply
	/* A mask belongs to its layer: on the others, the change would apply to
	 * everything */
	if (mem_img[CHN_MASK] && !channel_dis[CHN_MASK])
		batch_show = batch_sel = batch_any = FALSE;
	tdata.batch = batch_any;
	{
		void **wd = run_create_(brcosa_code, &tdata, sizeof(tdata), script_cmds);

		if (wd)
		{
			brcosa_dd *d = GET_DDATA(wd);

			cv_lv_load(d);
			cv_draw(d);
			cmd_sensitive(d->cvapx, d->t.lut > 0);
			cmd_sensitive(d->lvd[2], !d->cvmode);
			cmd_sensitive(d->cvpsel, mem_img_bpp == 3);	// Proof of RGB images only
			{	/* Numbers of 4 digits at most: narrow spins */
				int i;

				for (i = 0; i < BRCOSA_ITEMS; i++)
					if (d->sss[i] && d->sss[i][0])
						gtk_entry_set_width_chars(GTK_ENTRY(d->sss[i][0]), 5);
				if (d->lutks && d->lutks[0])
					gtk_entry_set_width_chars(GTK_ENTRY(d->lutks[0]), 5);
				for (i = 0; i < 2; i++)
					if (d->c01w[i] && d->c01w[i][0])
						gtk_entry_set_width_chars(GTK_ENTRY(d->c01w[i][0]), 4);
			}
			/* Simulation or real change: said on the controls */
			if (d->cvpsel && d->cvpsel[0])
				gtk_widget_set_tooltip_text(GTK_WIDGET(d->cvpsel[0]),
					gettext("Simulation on the screen only: shows how the image would look printed. The image itself is not modified."));
			if (d->gamchk && d->gamchk[0])
				gtk_widget_set_tooltip_text(GTK_WIDGET(d->gamchk[0]),
					gettext("Really changes the colours of the image when you click Apply: the colours that the printer cannot reproduce are brought into its range. Use the print proof (Gamut warning) to check the result."));
			/* The preview follows every change: no button to ask for it */
			cmd_showhide(d->buttons[0], FALSE);
			cv_drop_style(d);
		}
	}
	batch_dialog_end();
}


///	PHOTO EFFECTS: vignette and glow. The preview is made in the
///	rendering of the canvas (the image is not touched until Apply), by fx_rows(),
///	which is also what Apply runs on each row.

typedef struct {
	int v_on, v_amt, v_size, v_soft, v_round;
	int gl_on, gl_rad, gl_str, gl_thr, gl_mode;
	/* Made from them */
	double vcx, vcy, vax, vay, vr0, vwd;
	int gw, gh, gs;
	float *glow;			/* Blurred highlights, at 1/gs of the size */
	int glow_rad, glow_thr, glow_w, glow_h;	/* What it was made for */
} fx_state;

static fx_state fxs;

static unsigned int fx_hash(unsigned int x, unsigned int y, unsigned int s)
{
	unsigned int h = x * 374761393u + y * 668265263u + s * 2246822519u;

	h = (h ^ (h >> 13)) * 1274126177u;
	return (h ^ (h >> 16));
}

static double fx_rnd(int x, int y, unsigned int s)	// -1 .. 1
{
	return ((fx_hash(x, y, s) & 0xFFFF) / 32767.5 - 1.0);
}

/* Grain: single pixels (triangular noise), or smooth blobs of "size" pixels */
static double fx_noise(int x, int y, unsigned int s, int size)
{
	double fx, fy, tx, ty, a, b, c, d;
	int ix, iy;

	if (size <= 1) return ((fx_rnd(x, y, s) + fx_rnd(x, y, s + 77)) * 0.5);
	fx = (double)x / size; fy = (double)y / size;
	ix = (int)floor(fx); iy = (int)floor(fy);
	tx = fx - ix; ty = fy - iy;
	tx = tx * tx * (3.0 - 2.0 * tx);
	ty = ty * ty * (3.0 - 2.0 * ty);
	a = fx_rnd(ix, iy, s); b = fx_rnd(ix + 1, iy, s);
	c = fx_rnd(ix, iy + 1, s); d = fx_rnd(ix + 1, iy + 1, s);
	return (((a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty) * 1.5);
}

/* One pass of box blur on one line of floats with step "st", edges repeated */
static void fx_box(float *p, int n, int st, int r, float *tmp)
{
	double sum = 0.0, inv = 1.0 / (2 * r + 1);
	int i, j;

	if (n < 2) return;
	for (i = -r; i <= r; i++)
	{
		j = i < 0 ? 0 : i >= n ? n - 1 : i;
		sum += p[j * st];
	}
	for (i = 0; i < n; i++)
	{
		tmp[i] = sum * inv;
		j = i + r + 1; j = j >= n ? n - 1 : j;
		sum += p[j * st];
		j = i - r; j = j < 0 ? 0 : j;
		sum -= p[j * st];
	}
	for (i = 0; i < n; i++) p[i * st] = tmp[i];
}

static void fx_glow_free(void)
{
	free(fxs.glow);
	fxs.glow = NULL;
}

/* The highlights of the image, blurred, at a size that makes the blur fast */
static void fx_glow_make(void)
{
	int w = mem_width, h = mem_height, gs, gw, gh, x, y, k, r, pass;
	float *g, *tmp;
	double thr = fxs.gl_thr;
	unsigned char *img = mem_img[CHN_IMAGE];

	if (!img || (mem_img_bpp != 3)) return;
	if (fxs.glow && (fxs.glow_rad == fxs.gl_rad) && (fxs.glow_thr == fxs.gl_thr) &&
		(fxs.glow_w == w) && (fxs.glow_h == h)) return;	// Already there
	fx_glow_free();
	gs = (w > h ? w : h) / 1600 + 1;
	gw = (w + gs - 1) / gs; gh = (h + gs - 1) / gs;
	g = malloc((size_t)gw * gh * 3 * sizeof(float));
	tmp = malloc((gw > gh ? gw : gh) * sizeof(float));
	if (!g || !tmp)
	{
		free(g); free(tmp);
		return;
	}
	for (y = 0; y < gh; y++)
	for (x = 0; x < gw; x++)
	{
		double s[3] = { 0, 0, 0 }, l, t, wt;
		int n = 0, xx, yy;

		for (yy = y * gs; (yy < (y + 1) * gs) && (yy < h); yy++)
		for (xx = x * gs; (xx < (x + 1) * gs) && (xx < w); xx++)
		{
			unsigned char *p = img + ((size_t)yy * w + xx) * 3;

			s[0] += p[0]; s[1] += p[1]; s[2] += p[2];
			n++;
		}
		for (k = 0; k < 3; k++) s[k] /= n;
		l = 0.2126 * s[0] + 0.7152 * s[1] + 0.0722 * s[2];
		t = (l - thr) / (255.0 - thr + 1.0);
		wt = t <= 0.0 ? 0.0 : t >= 1.0 ? 1.0 : t * t * (3.0 - 2.0 * t);
		for (k = 0; k < 3; k++) g[((size_t)y * gw + x) * 3 + k] = s[k] * wt;
	}
	r = fxs.gl_rad / gs / 2;
	if (r < 1) r = 1;
	for (pass = 0; pass < 3; pass++)
		for (k = 0; k < 3; k++)
		{
			for (y = 0; y < gh; y++) fx_box(g + (size_t)y * gw * 3 + k, gw, 3, r, tmp);
			for (x = 0; x < gw; x++) fx_box(g + x * 3 + k, gh, gw * 3, r, tmp);
		}
	free(tmp);
	fxs.glow = g;
	fxs.gw = gw; fxs.gh = gh; fxs.gs = gs;
	fxs.glow_rad = fxs.gl_rad; fxs.glow_thr = fxs.gl_thr;
	fxs.glow_w = w; fxs.glow_h = h;
}

/* Bilinear reading of the glow at a pixel of the image */
static void fx_glow_at(int x, int y, double *out)
{
	double fx = ((double)x + 0.5) / fxs.gs - 0.5, fy = ((double)y + 0.5) / fxs.gs - 0.5;
	int ix = (int)floor(fx), iy = (int)floor(fy), k, x1, y1, x0, y0;
	double tx = fx - ix, ty = fy - iy;

	x0 = ix < 0 ? 0 : ix >= fxs.gw ? fxs.gw - 1 : ix;
	x1 = ix + 1 < 0 ? 0 : ix + 1 >= fxs.gw ? fxs.gw - 1 : ix + 1;
	y0 = iy < 0 ? 0 : iy >= fxs.gh ? fxs.gh - 1 : iy;
	y1 = iy + 1 < 0 ? 0 : iy + 1 >= fxs.gh ? fxs.gh - 1 : iy + 1;
	for (k = 0; k < 3; k++)
	{
		double a = fxs.glow[((size_t)y0 * fxs.gw + x0) * 3 + k];
		double b = fxs.glow[((size_t)y0 * fxs.gw + x1) * 3 + k];
		double c = fxs.glow[((size_t)y1 * fxs.gw + x0) * 3 + k];
		double d = fxs.glow[((size_t)y1 * fxs.gw + x1) * 3 + k];

		out[k] = (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
	}
}

/* Effects on a row of pixels of the image: "dst" is the row (every "step"-th
 * pixel), copied from "src" first if there is one; x0 is the column of the
 * first pixel and y the row. Order: glow, vignette */
void fx_rows(unsigned char *dst, const unsigned char *src, int step, int cnt, int x0, int y)
{
	int i, k;

	for (i = 0; i < cnt; i++)
	{
		unsigned char *p = dst + (size_t)i * step * 3;
		int x = x0 + i * step;
		double c[3];

		if (src) memcpy(p, src + (size_t)i * step * 3, 3);
		c[0] = p[0]; c[1] = p[1]; c[2] = p[2];

		if (fxs.gl_on && fxs.glow)
		{
			double g[3], st = fxs.gl_str * 0.01;

			fx_glow_at(x, y, g);
			for (k = 0; k < 3; k++)
			{
				g[k] *= st;
				if (g[k] > 255.0) g[k] = 255.0;
				c[k] = fxs.gl_mode ? c[k] + g[k] :
					255.0 - (255.0 - c[k]) * (255.0 - g[k]) / 255.0;
			}
		}
		if (fxs.v_on)
		{
			double dx = (x - fxs.vcx) / fxs.vax, dy = (y - fxs.vcy) / fxs.vay;
			double t = (sqrt(dx * dx + dy * dy) - fxs.vr0) / fxs.vwd, a = fxs.v_amt * 0.01;

			t = t <= 0.0 ? 0.0 : t >= 1.0 ? 1.0 : t * t * (3.0 - 2.0 * t);
			for (k = 0; k < 3; k++)
				c[k] = a >= 0.0 ? c[k] * (1.0 - a * t) :
					c[k] + (255.0 - c[k]) * (-a) * t;
		}
		for (k = 0; k < 3; k++)
			p[k] = c[k] < 0.0 ? 0 : c[k] > 255.0 ? 255 : (unsigned char)(c[k] + 0.5);
	}
}

typedef struct {
	int vig, v_amt, v_size, v_soft, v_round;
	int glow, gl_rad, gl_str, gl_thr, gl_mode;
	int batch, busy;
	void **w[10];		// The controls, to set them again
	void **buttons[2];	// Reset, Apply
} photofx_dd;

#define FX_NW 10
static const int fx_defaults[FX_NW] = {
	FALSE, 40, 50, 60, 0,	// vignette: on, amount, size, softness, roundness
	FALSE, 20, 40, 128, 0,	// glow: on, radius, strength, threshold, mode
};
static char *fxmode_txt[] = { _("Screen"), _("Add") };

/* The state of the effects for the image now in memory, from the settings */
static void fx_setup(const photofx_dd *dt)
{
	double x1 = 0, y1 = 0, x2 = mem_width, y2 = mem_height, hw, hh, m, rd;

	fxs.v_on = dt->vig; fxs.v_amt = dt->v_amt; fxs.v_size = dt->v_size;
	fxs.v_soft = dt->v_soft; fxs.v_round = dt->v_round;
	fxs.gl_on = dt->glow; fxs.gl_rad = dt->gl_rad; fxs.gl_str = dt->gl_str;
	fxs.gl_thr = dt->gl_thr; fxs.gl_mode = dt->gl_mode;

	/* The vignette follows the selection, if there is one */
	if ((marq_status > MARQUEE_NONE) && (marq_status < MARQUEE_PASTE))
	{
		x1 = marq_x1 < marq_x2 ? marq_x1 : marq_x2;
		x2 = (marq_x1 < marq_x2 ? marq_x2 : marq_x1) + 1;
		y1 = marq_y1 < marq_y2 ? marq_y1 : marq_y2;
		y2 = (marq_y1 < marq_y2 ? marq_y2 : marq_y1) + 1;
	}
	hw = (x2 - x1) * 0.5; hh = (y2 - y1) * 0.5;
	m = hw > hh ? hw : hh;
	rd = dt->v_round * 0.01;
	fxs.vcx = (x1 + x2) * 0.5 - 0.5; fxs.vcy = (y1 + y2) * 0.5 - 0.5;
	fxs.vax = (hw + (m - hw) * rd); fxs.vay = (hh + (m - hh) * rd);
	if (fxs.vax < 1.0) fxs.vax = 1.0;
	if (fxs.vay < 1.0) fxs.vay = 1.0;
	fxs.vr0 = 0.1 + 0.9 * dt->v_size * 0.01;
	fxs.vwd = 0.05 + 1.2 * dt->v_soft * 0.01;

	if (fxs.gl_on) fx_glow_make();
	else fx_glow_free();
}

static void fx_end(void)
{
	fx_preview = FALSE;
	fxs.v_on = fxs.gl_on = FALSE;
	fx_glow_free();
	update_stuff(UPD_RENDER);
}

static void fx_refresh(photofx_dd *dt)
{
	int any = dt->vig || dt->glow, i;

	/* What does not apply is greyed out */
	for (i = 1; i <= 4; i++) cmd_sensitive(dt->w[i], dt->vig);
	for (i = 6; i <= 9; i++) cmd_sensitive(dt->w[i], dt->glow);
	for (i = 0; i < 2; i++) cmd_sensitive(dt->buttons[i], any);
	fx_setup(dt);
	fx_preview = any;
	update_stuff(UPD_RENDER);
}

static void fx_changed(photofx_dd *dt, void **wdata, int what, void **where)
{
	if (dt->busy) return;
	cmd_read(where, dt);
	fx_refresh(dt);
}

/* Everything back to the start values */
static void fx_reset(photofx_dd *dt)
{
	int i;

	dt->busy = TRUE;
	dt->vig = fx_defaults[0]; dt->v_amt = fx_defaults[1]; dt->v_size = fx_defaults[2];
	dt->v_soft = fx_defaults[3]; dt->v_round = fx_defaults[4];
	dt->glow = fx_defaults[5]; dt->gl_rad = fx_defaults[6]; dt->gl_str = fx_defaults[7];
	dt->gl_thr = fx_defaults[8]; dt->gl_mode = fx_defaults[9];
	for (i = 0; i < FX_NW; i++) cmd_set(dt->w[i], fx_defaults[i]);
	dt->busy = FALSE;
	fx_refresh(dt);
}

static void fx_core(void *p)
{
	photofx_dd *dt = p;
	unsigned char *mask, *mask0, *tmp, *xbuf;
	int i;

	spot_undo(UNDO_COL);
	fx_glow_free();	// Made again, for this layer
	fx_setup(dt);
	if ((mem_img_bpp == 3) && (mask = malloc(mem_width * 4)))
	{
		xbuf = mask + mem_width;
		mask0 = NULL;
		if (!channel_dis[CHN_MASK]) mask0 = mem_img[CHN_MASK];
		tmp = mem_img[CHN_IMAGE];
		for (i = 0; i < mem_height; i++)
		{
			prep_mask(0, 1, mem_width, mask, mask0, tmp);
			memcpy(xbuf, tmp, mem_width * 3);
			fx_rows(xbuf, NULL, 1, mem_width, 0, i);
			process_img(0, 1, mem_width, mask, tmp, tmp, xbuf,
				NULL, 3, BLENDF_SET | BLENDF_INVM);
			if (mask0) mask0 += mem_width;
			tmp += mem_width * 3;
		}
		free(mask);
	}
	mem_undo_prepare();
}

static void fx_btn(photofx_dd *dt, void **wdata, int what)
{
	if (what != op_EVT_CANCEL)
	{
		run_query(wdata);
		fx_preview = FALSE;	// The image changes now
		layers_batch_run(fx_core, dt, dt->batch && batch_all, BATCH_RGB);
	}
	if (what == op_EVT_CLICK) // Apply: the window stays, from the start again
	{
		update_stuff(UPD_IMG);
		fx_reset(dt);
		return;
	}
	fx_end();
	update_stuff(UPD_IMG);
	run_destroy(wdata);
}

/* A slider with a spin button in a table, with a width of its own */
#define FXSLIDE(V,V0,V1,X,Y) WBrhf_t(SPINSLIDE, 5), WBfield(V), \
	(void *)(V0), (void *)(V1), WBwh(230, 0), WBxyl(X, Y, 1)

#define WBbase photofx_dd
static void *photofx_code[] = {
	WPMOUSE, WINDOWm(_("Photo Effects")), NORESIZE,
	/* One table for the two, so that the sliders line up */
	BORDER(TABLE, 10), BORDER(SPINSLIDE, 0),
	TABLE(2, 11),
	REF(w[0]), TLCHECKl(_("Vignette"), vig, 0, 0, 2), EVENT(CHANGE, fx_changed),
	TLLABEL(_("Amount"), 0, 1),
	REF(w[1]), FXSLIDE(v_amt, -100, 100, 1, 1), EVENT(CHANGE, fx_changed),
	TLLABEL(_("Size"), 0, 2),
	REF(w[2]), FXSLIDE(v_size, 0, 100, 1, 2), EVENT(CHANGE, fx_changed),
	TLLABEL(_("Softness"), 0, 3),
	REF(w[3]), FXSLIDE(v_soft, 0, 100, 1, 3), EVENT(CHANGE, fx_changed),
	TLLABEL(_("Roundness"), 0, 4),
	REF(w[4]), FXSLIDE(v_round, 0, 100, 1, 4), EVENT(CHANGE, fx_changed),
	TLLABEL(" ", 0, 5),
	REF(w[5]), TLCHECKl(_("Glow"), glow, 0, 6, 2), EVENT(CHANGE, fx_changed),
	TLLABEL(_("Radius"), 0, 7),
	REF(w[6]), FXSLIDE(gl_rad, 1, 200, 1, 7), EVENT(CHANGE, fx_changed),
	TLLABEL(_("Strength"), 0, 8),
	REF(w[7]), FXSLIDE(gl_str, 0, 100, 1, 8), EVENT(CHANGE, fx_changed),
	TLLABEL(_("Threshold"), 0, 9),
	REF(w[8]), FXSLIDE(gl_thr, 0, 254, 1, 9), EVENT(CHANGE, fx_changed),
	TLLABEL(_("Mode"), 0, 10),
	REF(w[9]), TLOPTle(fxmode_txt, 2, gl_mode, fx_changed, 1, 10, 1),
	WDONE,
	IFv(batch_show), CHECKv(_("All visible layers"), batch_all),
	IFv(batch_sel), CHECKv(_("Selected layers"), batch_all),
	HSEP,
	EQBOXB,
	BORDER(BUTTON, 4),
	CANCELBTN(_("Close"), fx_btn),
	REF(buttons[0]), BUTTON(_("Reset"), fx_reset),
	REF(buttons[1]), BUTTON(_("Apply"), fx_btn),
	WSHOW
};
#undef WBbase

void pressed_photofx(void)
{
	photofx_dd tdata;
	void **wd;

	memset(&tdata, 0, sizeof(tdata));
	tdata.vig = fx_defaults[0]; tdata.v_amt = fx_defaults[1]; tdata.v_size = fx_defaults[2];
	tdata.v_soft = fx_defaults[3]; tdata.v_round = fx_defaults[4];
	tdata.glow = fx_defaults[5]; tdata.gl_rad = fx_defaults[6]; tdata.gl_str = fx_defaults[7];
	tdata.gl_thr = fx_defaults[8]; tdata.gl_mode = fx_defaults[9];
	fx_glow_free();
	batch_dialog_begin(), batch_mask_hide();
	tdata.batch = batch_any;
	wd = run_create_(photofx_code, &tdata, sizeof(tdata), script_cmds);
	if (wd) fx_refresh(GET_DDATA(wd));
	batch_dialog_end();
}


///	ARTISTIC EFFECTS: pencil sketch, watercolour, halftone, duotone and chromatic
///	aberration. The effect is made for the whole image in a buffer (art_make), the
///	preview of the canvas takes its pixels from there (art_rows) and Apply writes it
///	to the image, so the two are always the same.

enum { ART_PENCIL, ART_WATER, ART_HALF, ART_DUO, ART_ABERR,
	ART_OIL, ART_POINT, ART_FROST, ART_COMIC, ART_POSTER, ART_HGRAD, ART_N };

int art_preview;
static unsigned char *art_buf;
static int art_bw, art_bh;
static struct { int kind, p[3], mode, transp; } art_cur;
static unsigned char *art_alpha;	// Opacity of the dots, when the paper is transparent
static unsigned char *art_selmap;	// What the selection allows, for the preview (NULL: all)

static void art_free(void)
{
	free(art_buf);
	art_buf = NULL;
	free(art_alpha);
	art_alpha = NULL;
	free(art_selmap);
	art_selmap = NULL;
}

#define ART_CL8(V) ((V) < 0.0 ? 0 : (V) > 255.0 ? 255 : (unsigned char)((V) + 0.5))

static double art_lum(const unsigned char *p)
{
	return (0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2]);
}

/* Colours A and B, taken once for the whole batch: every layer has its own */
static unsigned char art_ab[6];

static void art_grab_ab()
{
	art_ab[0] = mem_col_A24.red; art_ab[1] = mem_col_A24.green; art_ab[2] = mem_col_A24.blue;
	art_ab[3] = mem_col_B24.red; art_ab[4] = mem_col_B24.green; art_ab[5] = mem_col_B24.blue;
}

/* Pencil: the grey image divided by its blurred negative (colour dodge) */
static void art_pencil(unsigned char *out, const unsigned char *in, int w, int h)
{
	size_t i, n = (size_t)w * h;
	int x, y, k, r = art_cur.p[0];
	double gam = 1.0 + art_cur.p[1] * 0.02, col = art_cur.p[2] * 0.01;
	float *g, *b, *tmp;

	g = malloc(n * 2 * sizeof(float));
	tmp = malloc((w > h ? w : h) * sizeof(float));
	if (!g || !tmp) { free(g); free(tmp); memcpy(out, in, n * 3); return; }
	b = g + n;
	for (i = 0; i < n; i++) b[i] = g[i] = art_lum(in + i * 3);
	for (k = 0; k < 3; k++)
	{
		for (y = 0; y < h; y++) fx_box(b + (size_t)y * w, w, 1, r, tmp);
		for (x = 0; x < w; x++) fx_box(b + x, h, w, r, tmp);
	}
	for (i = 0; i < n; i++)
	{
		double d = g[i] * 280.0 / (b[i] + 24.0), v;

		if (d > 255.0) d = 255.0;
		v = 255.0 * pow(d / 255.0, gam);
		for (k = 0; k < 3; k++)
		{
			double c = v + (in[i * 3 + k] * v / 255.0 - v) * col;

			if (art_cur.mode == 1)	// Ink A, paper B
				c = art_ab[k] + (art_ab[k + 3] - art_ab[k]) * (v / 255.0);
			out[i * 3 + k] = ART_CL8(c);
		}
	}
	free(g); free(tmp);
}

/* Runs fn over the rows (or columns) 0 .. total - 1 on several threads; the
   parts are independent, each one writes only its own rows */
typedef void (*art_rowfn)(void *d, int s0, int n);
typedef struct { art_rowfn fn; void *d; } art_pd;

#ifdef U_THREADS
static void art_par_thread(tcb *thread)
{
	art_pd *pd = thread->data;

	pd->fn(pd->d, thread->step0, thread->nsteps);
	thread_done(thread);
}
#endif

static void art_par(art_rowfn fn, void *d, int total, int w)
{
#ifdef U_THREADS
	art_pd pd;
	threaddata *td;

	pd.fn = fn; pd.d = d;
	td = talloc(MA_ALIGN_DEFAULT, image_threads(w, total), &pd, sizeof(pd), NULL, NULL);
	if (td)
	{
		td->silent = TRUE;
		launch_threads(art_par_thread, td, NULL, total);
		free(td);
		return;
	}
#endif
	fn(d, 0, total);
}

/* Watercolour: Kuwahara smoothing, darker edges, and the grain of the paper */
typedef struct {
	const unsigned char *in;
	unsigned char *out, *sm;
	unsigned long long *S[5];
	size_t W;
	int w, h, r;
	double edge, paper;
} water_d;

/* Kuwahara pass: the mean colour of the quadrant of least variance */
static void water_kuw(void *p, int s0, int n)
{
	water_d *d = p;
	int x, y, k, w = d->w, h = d->h, r = d->r;
	size_t W = d->W;
	unsigned long long **S = d->S;

	for (y = s0; y < s0 + n; y++) for (x = 0; x < w; x++)
	{
		double best = 1e30, m[3] = { 0, 0, 0 };
		int q;

		for (q = 0; q < 4; q++)
		{
			int x0 = (q & 1) ? x : x - r, x1 = (q & 1) ? x + r : x;
			int y0 = (q & 2) ? y : y - r, y1 = (q & 2) ? y + r : y;
			double cnt, mean, var, s[5];

			if (x0 < 0) x0 = 0;
			if (y0 < 0) y0 = 0;
			if (x1 >= w) x1 = w - 1;
			if (y1 >= h) y1 = h - 1;
			cnt = (double)(x1 - x0 + 1) * (y1 - y0 + 1);
			for (k = 0; k < 5; k++)
				s[k] = (double)(S[k][(y1 + 1) * W + x1 + 1] - S[k][y0 * W + x1 + 1] -
					S[k][(y1 + 1) * W + x0] + S[k][y0 * W + x0]);
			mean = s[3] / cnt;
			var = s[4] / cnt - mean * mean;
			if (var < best)
			{
				best = var;
				m[0] = s[0] / cnt; m[1] = s[1] / cnt; m[2] = s[2] / cnt;
			}
		}
		for (k = 0; k < 3; k++)
			d->sm[((size_t)y * w + x) * 3 + k] = ART_CL8(m[k]);
	}
}

/* Edges darkened and the paper grain */
static void water_fin(void *p, int y0, int cnt)
{
	water_d *d = p;
	int x, y, k, w = d->w, h = d->h;
	const unsigned char *sm = d->sm;

	for (y = y0; y < y0 + cnt; y++) for (x = 0; x < w; x++)
	{
		int xa = x > 0 ? x - 1 : x, xb = x < w - 1 ? x + 1 : x;
		int ya = y > 0 ? y - 1 : y, yb = y < h - 1 ? y + 1 : y;
		double gx = art_lum(sm + ((size_t)y * w + xb) * 3) -
			art_lum(sm + ((size_t)y * w + xa) * 3);
		double gy = art_lum(sm + ((size_t)yb * w + x) * 3) -
			art_lum(sm + ((size_t)ya * w + x) * 3);
		double mag = sqrt(gx * gx + gy * gy) / 60.0, f, nz;

		if (mag > 1.0) mag = 1.0;
		f = 1.0 - 0.6 * d->edge * mag;
		nz = 1.0 + d->paper * (0.7 * fx_noise(x, y, 7, 3) + 0.3 * fx_noise(x, y, 11, 1));
		for (k = 0; k < 3; k++)
		{
			double c = sm[((size_t)y * w + x) * 3 + k] * f * nz;
			d->out[((size_t)y * w + x) * 3 + k] = ART_CL8(c);
		}
	}
}

static void art_water(unsigned char *out, const unsigned char *in, int w, int h)
{
	size_t W = w + 1, n = W * (h + 1);
	int x, y, k;
	water_d d;
	unsigned long long *mem = calloc(n * 5, sizeof(*mem));
	unsigned char *sm = malloc((size_t)w * h * 3);

	if (!mem || !sm) { free(mem); free(sm); memcpy(out, in, (size_t)w * h * 3); return; }
	d.in = in; d.out = out; d.sm = sm; d.W = W; d.w = w; d.h = h;
	d.r = art_cur.p[0];
	d.edge = art_cur.p[1] * 0.01; d.paper = art_cur.p[2] * 0.0012;
	for (k = 0; k < 5; k++) d.S[k] = mem + n * k;
	for (y = 0; y < h; y++)
	{
		unsigned long long row[5] = { 0, 0, 0, 0, 0 };

		for (x = 0; x < w; x++)
		{
			const unsigned char *p = in + ((size_t)y * w + x) * 3;
			unsigned long long l = (unsigned long long)(art_lum(p) + 0.5);

			row[0] += p[0]; row[1] += p[1]; row[2] += p[2];
			row[3] += l; row[4] += l * l;
			for (k = 0; k < 5; k++)
				d.S[k][(y + 1) * W + x + 1] = d.S[k][y * W + x + 1] + row[k];
		}
	}
	art_par(water_kuw, &d, h, w);
	art_par(water_fin, &d, h, w);
	free(mem); free(sm);
}

/* Halftone: dots (black or coloured) of a screen with an angle, or big pixels */
static void art_half(unsigned char *out, const unsigned char *in, int w, int h)
{
	double S = art_cur.p[0], ang = art_cur.mode == 2 ? 0.0 : art_cur.p[1] * M_PI / 180.0;
	double cs = cos(ang), sn = sin(ang), ct = 1.0 + art_cur.p[2] * 0.03;
	double umin, umax, vmin, vmax, cu[4], cv[4];
	int x, y, k, i0, j0, nu, nv;
	size_t nc;
	float *acc;
	unsigned char *al = NULL;
	int transp = art_cur.transp && (art_cur.mode != 2);

	if (transp && (al = malloc((size_t)w * h))) { free(art_alpha); art_alpha = al; }
	else transp = FALSE;

	cu[0] = 0; cv[0] = 0;
	cu[1] = w * cs; cv[1] = -w * sn;
	cu[2] = h * sn; cv[2] = h * cs;
	cu[3] = w * cs + h * sn; cv[3] = -w * sn + h * cs;
	umin = umax = cu[0]; vmin = vmax = cv[0];
	for (k = 1; k < 4; k++)
	{
		if (cu[k] < umin) umin = cu[k];
		if (cu[k] > umax) umax = cu[k];
		if (cv[k] < vmin) vmin = cv[k];
		if (cv[k] > vmax) vmax = cv[k];
	}
	i0 = (int)floor(umin / S); j0 = (int)floor(vmin / S);
	nu = (int)floor(umax / S) - i0 + 1; nv = (int)floor(vmax / S) - j0 + 1;
	nc = (size_t)nu * nv;
	acc = calloc(nc * 4, sizeof(float));
	if (!acc) { memcpy(out, in, (size_t)w * h * 3); return; }

	for (y = 0; y < h; y++) for (x = 0; x < w; x++)
	{
		double u = x * cs + y * sn, v = -x * sn + y * cs;
		size_t c = ((size_t)((int)floor(v / S) - j0) * nu + (int)floor(u / S) - i0) * 4;
		const unsigned char *p = in + ((size_t)y * w + x) * 3;

		acc[c] += p[0]; acc[c + 1] += p[1]; acc[c + 2] += p[2]; acc[c + 3] += 1.0f;
	}
	for (y = 0; y < h; y++) for (x = 0; x < w; x++)
	{
		double u = x * cs + y * sn, v = -x * sn + y * cs, m[3], l, cov, rad, d, a;
		int ci = (int)floor(u / S), cj = (int)floor(v / S);
		size_t c = ((size_t)(cj - j0) * nu + ci - i0) * 4;
		unsigned char *o = out + ((size_t)y * w + x) * 3;

		for (k = 0; k < 3; k++) m[k] = acc[c + k] / acc[c + 3];
		if (art_cur.mode == 2)	// Pixels
		{
			for (k = 0; k < 3; k++) o[k] = ART_CL8(m[k]);
			continue;
		}
		l = (0.299 * m[0] + 0.587 * m[1] + 0.114 * m[2]) / 255.0;
		cov = (1.0 - l - 0.5) * ct + 0.5;
		cov = cov < 0.0 ? 0.0 : cov > 1.0 ? 1.0 : cov;
		rad = S * 0.7071 * sqrt(cov);
		d = hypot(u - (ci + 0.5) * S, v - (cj + 0.5) * S);
		a = rad - d + 0.5;
		a = a < 0.0 ? 0.0 : a > 1.0 ? 1.0 : a;
		for (k = 0; k < 3; k++)
		{
			double dot = art_cur.mode == 1 ? m[k] * 0.85 : 25.0;
			double bg = 252.0, c2;

			if (art_cur.mode == 3) { dot = art_ab[k]; bg = art_ab[k + 3]; }	// Ink A on paper B
			c2 = transp ? dot : bg + (dot - bg) * a;	// Transparent paper: the dots only
			o[k] = ART_CL8(c2);
		}
		if (transp) al[(size_t)y * w + x] = ART_CL8(a * 255.0);
	}
	free(acc);
}

/* Halftone of a gradient: a grey ramp, then the same screen of dots as the
 * Halftone of an image (ink A on paper B). The dots grow with the tone, and
 * overlap in the darkest part, leaving small diamonds of paper */
static void art_hgrad(unsigned char *out, int w, int h)
{
	unsigned char *g = malloc((size_t)w * h * 3);
	int mode = art_cur.mode, x, y;
	double cx = (w - 1) / 2.0, cy = (h - 1) / 2.0, rmax = hypot(cx, cy);

	if (!g) { memset(out, 255, (size_t)w * h * 3); return; }
	for (y = 0; y < h; y++) for (x = 0; x < w; x++)
	{
		double t, l;
		unsigned char *p = g + ((size_t)y * w + x) * 3;

		switch (mode)
		{
		case 1: t = 1.0 - x / (double)(w > 1 ? w - 1 : 1); break;
		case 2: t = y / (double)(h > 1 ? h - 1 : 1); break;
		case 3: t = 1.0 - y / (double)(h > 1 ? h - 1 : 1); break;
		case 4: t = (x / (double)(w > 1 ? w - 1 : 1) + y / (double)(h > 1 ? h - 1 : 1)) / 2.0; break;
		case 5: t = 1.0 - hypot(x - cx, y - cy) / (rmax > 0 ? rmax : 1); break;
		case 6: t = hypot(x - cx, y - cy) / (rmax > 0 ? rmax : 1); break;
		default: t = x / (double)(w > 1 ? w - 1 : 1); break;
		}
		l = 255.0 * (1.0 - t);	/* Dark = big dots */
		p[0] = p[1] = p[2] = ART_CL8(l);
	}
	art_cur.mode = 3;	/* Ink A on paper B */
	art_half(out, g, w, h);
	art_cur.mode = mode;
	free(g);
}

static const unsigned char art_duo[][6] = {	// Shadows, highlights
	{ 0x2B, 0x1A, 0x0E, 0xF1, 0xDF, 0xC0 },	// Sepia
	{ 0x0B, 0x1F, 0x4D, 0xF6, 0xD6, 0x8A },	// Blue and gold
	{ 0x0A, 0x25, 0x40, 0xE8, 0xF4, 0xFF },	// Cyanotype
	{ 0x3A, 0x0C, 0x6B, 0xFF, 0xE6, 0x6D },	// Purple and yellow
	{ 0x5C, 0x0A, 0x14, 0xFF, 0xF1, 0xDC },	// Red and cream
	{ 0x0D, 0x3B, 0x4A, 0xFF, 0xB3, 0x6B },	// Teal and orange
	{ 0x0F, 0x3D, 0x2E, 0xFF, 0xC4, 0xD6 },	// Green and pink
};
#define ART_NDUO ((int)(sizeof(art_duo) / sizeof(art_duo[0])))

static void art_duotone(unsigned char *out, const unsigned char *in, int w, int h)
{
	size_t i, n = (size_t)w * h;
	double st = art_cur.p[0] * 0.01, ex = pow(2.0, -art_cur.p[1] / 50.0);
	double ct = art_cur.p[2] * 0.01;
	const unsigned char *pal = art_duo[art_cur.mode < ART_NDUO ? art_cur.mode : 0];
	int k;

	if (art_cur.mode == ART_NDUO) pal = art_ab;	// Colours A and B: shadows and highlights
	for (i = 0; i < n; i++)
	{
		double l = art_lum(in + i * 3) / 255.0, s;

		l = pow(l, ex);
		s = l * l * (3.0 - 2.0 * l);	// An S curve
		l += (s - l) * ct;
		for (k = 0; k < 3; k++)
		{
			double d = pal[k] + (pal[k + 3] - pal[k]) * l;
			d = in[i * 3 + k] + (d - in[i * 3 + k]) * st;
			out[i * 3 + k] = ART_CL8(d);
		}
	}
}

static double art_samp(const unsigned char *in, int w, int h, double x, double y, int k)
{
	int ix, iy, ix2, iy2;
	double tx, ty, a, b;

	x = x < 0.0 ? 0.0 : x > w - 1 ? w - 1 : x;
	y = y < 0.0 ? 0.0 : y > h - 1 ? h - 1 : y;
	ix = (int)x; iy = (int)y; tx = x - ix; ty = y - iy;
	ix2 = ix + 1 < w ? ix + 1 : ix; iy2 = iy + 1 < h ? iy + 1 : iy;
	a = in[((size_t)iy * w + ix) * 3 + k] * (1.0 - tx) + in[((size_t)iy * w + ix2) * 3 + k] * tx;
	b = in[((size_t)iy2 * w + ix) * 3 + k] * (1.0 - tx) + in[((size_t)iy2 * w + ix2) * 3 + k] * tx;
	return (a + (b - a) * ty);
}

/* Red and blue are shifted in opposite ways, more and more towards the borders */
static void art_aberr(unsigned char *out, const unsigned char *in, int w, int h)
{
	double amt = art_cur.p[0], clr = art_cur.p[1] * 0.01;
	double cx = (w - 1) * 0.5, cy = (h - 1) * 0.5, hd = hypot(cx, cy), hw = cx > 1 ? cx : 1;
	int x, y;

	for (y = 0; y < h; y++) for (x = 0; x < w; x++)
	{
		double dx = x - cx, dy = y - cy, d, f, ux, uy, s;
		unsigned char *o = out + ((size_t)y * w + x) * 3;

		if (art_cur.mode == 1)	// Horizontal
		{
			d = fabs(dx) / hw; ux = dx < 0 ? -1.0 : 1.0; uy = 0.0;
		}
		else
		{
			d = hypot(dx, dy) / hd;
			ux = d > 0 ? dx / (d * hd) : 0.0; uy = d > 0 ? dy / (d * hd) : 0.0;
		}
		f = (d - clr) / (1.0 - clr + 1e-6);
		f = f < 0.0 ? 0.0 : f > 1.0 ? 1.0 : f;
		s = amt * f;
		{
			double r = art_samp(in, w, h, x - ux * s, y - uy * s, 0);
			double g = in[((size_t)y * w + x) * 3 + 1];
			double b = art_samp(in, w, h, x + ux * s, y + uy * s, 2);
			o[0] = ART_CL8(r); o[1] = ART_CL8(g); o[2] = ART_CL8(b);
		}
	}
}

/* Oil painting: each pixel takes the average colour of the most common
   brightness level around it, then a little light on the relief */
typedef struct {
	unsigned char *out;
	const unsigned char *in, *bin;	/* bin: brightness level of each pixel */
	int w, h, r, nb;
} oil_data;

/* Rows [y0, y0 + cnt) of the first pass; every row is independent */
static void art_oil_rows(oil_data *od, int y0, int cnt)
{
	int x, y, k, dx, dy, w = od->w, h = od->h, r = od->r, nb = od->nb;

	for (y = y0; y < y0 + cnt; y++) for (x = 0; x < w; x++)
	{
		int cn[65], sum[65][3], best = 0, b;

		memset(cn, 0, sizeof(cn));
		memset(sum, 0, sizeof(sum));
		for (dy = -r; dy <= r; dy++)
		{
			int yy = y + dy, x0 = x - r, x1 = x + r;
			const unsigned char *p, *q;

			if ((yy < 0) || (yy >= h)) continue;
			if (x0 < 0) x0 = 0;
			if (x1 >= w) x1 = w - 1;
			p = od->in + ((size_t)yy * w + x0) * 3;
			q = od->bin + (size_t)yy * w + x0;
			for (dx = x0; dx <= x1; dx++ , p += 3 , q++)
			{
				b = *q;
				cn[b]++;
				sum[b][0] += p[0]; sum[b][1] += p[1]; sum[b][2] += p[2];
			}
		}
		for (b = 1; b < nb; b++) if (cn[b] > cn[best]) best = b;
		for (k = 0; k < 3; k++)
			od->out[((size_t)y * w + x) * 3 + k] = sum[best][k] / cn[best];
	}
}

#ifdef U_THREADS
static void art_oil_thread(tcb *thread)
{
	art_oil_rows(thread->data, thread->step0, thread->nsteps);
	thread_done(thread);
}
#endif

static void art_oil(unsigned char *out, const unsigned char *in, int w, int h)
{
	int x, y, k, r = art_cur.p[0], nb = art_cur.p[1];
	double rel = art_cur.p[2] * 0.01 * 0.9;
	unsigned char *cp, *bin;
	oil_data od;
	int done = FALSE;

	/* Brightness level of every pixel, computed once */
	bin = malloc((size_t)w * h);
	if (!bin) return;
	for (y = 0; y < w * h; y++)
		bin[y] = (int)(art_lum(in + (size_t)y * 3) * nb / 256.0);
	od.out = out; od.in = in; od.bin = bin;
	od.w = w; od.h = h; od.r = r; od.nb = nb;

#ifdef U_THREADS
	{
		threaddata *td = talloc(MA_ALIGN_DEFAULT, image_threads(w, h),
			&od, sizeof(od), NULL, NULL);

		if (td)
		{
			td->silent = TRUE;
			launch_threads(art_oil_thread, td, NULL, h);
			free(td);
			done = TRUE;
		}
	}
#endif
	if (!done) art_oil_rows(&od, 0, h);
	free(bin);
	if (rel <= 0.0) return;
	cp = malloc((size_t)w * h * 3);
	if (!cp) return;
	memcpy(cp, out, (size_t)w * h * 3);
	for (y = 0; y < h; y++) for (x = 0; x < w; x++)
	{
		int xa = x > 0 ? x - 1 : x, xb = x < w - 1 ? x + 1 : x;
		int ya = y > 0 ? y - 1 : y, yb = y < h - 1 ? y + 1 : y;
		double sh = (art_lum(cp + ((size_t)ya * w + xa) * 3) -
			art_lum(cp + ((size_t)yb * w + xb) * 3)) * rel;

		for (k = 0; k < 3; k++)
		{
			double c = cp[((size_t)y * w + x) * 3 + k] + sh;
			out[((size_t)y * w + x) * 3 + k] = ART_CL8(c);
		}
	}
	free(cp);
}

/* Pointillism: dots of the colour of the image, on a paper */
static void art_point(unsigned char *out, const unsigned char *in, int w, int h)
{
	static const unsigned char paper[3][3] = { { 250, 247, 238 }, { 14, 14, 16 }, { 238, 224, 196 } };
	double S = art_cur.p[0], R = S * (0.4 + 0.5 * art_cur.p[1] * 0.01);
	double var = art_cur.p[2] * 0.01 * 45.0;
	int pass, ci, cj, x, y, k, nci = (int)(w / S) + 2, ncj = (int)(h / S) + 2;
	const unsigned char *pp = paper[art_cur.mode < 3 ? art_cur.mode : 0];

	for (y = 0; y < h; y++) for (x = 0; x < w; x++)
		memcpy(out + ((size_t)y * w + x) * 3, pp, 3);
	for (pass = 0; pass < 4; pass++)
		for (cj = -1; cj < ncj; cj++) for (ci = -1; ci < nci; ci++)
		{
			double cx, cy, col[3];
			int sx, sy, x0, x1, y0, y1;

			if (((ci & 1) != (pass & 1)) || ((cj & 1) != (pass >> 1))) continue;
			cx = (ci + 0.5 + 0.35 * fx_rnd(ci, cj, 21)) * S;
			cy = (cj + 0.5 + 0.35 * fx_rnd(ci, cj, 22)) * S;
			sx = (int)cx; sy = (int)cy;
			sx = sx < 0 ? 0 : sx >= w ? w - 1 : sx;
			sy = sy < 0 ? 0 : sy >= h ? h - 1 : sy;
			for (k = 0; k < 3; k++)
				col[k] = in[((size_t)sy * w + sx) * 3 + k] + fx_rnd(ci, cj, 30 + k) * var;
			x0 = (int)floor(cx - R - 1); x1 = (int)ceil(cx + R + 1);
			y0 = (int)floor(cy - R - 1); y1 = (int)ceil(cy + R + 1);
			if (x0 < 0) x0 = 0;
			if (y0 < 0) y0 = 0;
			if (x1 >= w) x1 = w - 1;
			if (y1 >= h) y1 = h - 1;
			for (y = y0; y <= y1; y++) for (x = x0; x <= x1; x++)
			{
				double a = R - hypot(x - cx, y - cy) + 0.5;
				unsigned char *o = out + ((size_t)y * w + x) * 3;

				if (a <= 0.0) continue;
				if (a > 1.0) a = 1.0;
				for (k = 0; k < 3; k++)
				{
					double c = o[k] + (col[k] - o[k]) * a;
					o[k] = ART_CL8(c);
				}
			}
		}
}

/* Frosted glass: every pixel is taken from a place nearby, at random */
static void art_frost(unsigned char *out, const unsigned char *in, int w, int h)
{
	double A = art_cur.p[0];
	int sz = 1 + art_cur.p[1] / 12, x, y;

	for (y = 0; y < h; y++) for (x = 0; x < w; x++)
	{
		int sx = x + (int)floor(fx_noise(x, y, 5, sz) * A + 0.5);
		int sy = y + (int)floor(fx_noise(x, y, 9, sz) * A + 0.5);

		sx = sx < 0 ? 0 : sx >= w ? w - 1 : sx;
		sy = sy < 0 ? 0 : sy >= h ? h - 1 : sy;
		memcpy(out + ((size_t)y * w + x) * 3, in + ((size_t)sy * w + sx) * 3, 3);
	}
}

/* Comic: flat colours, in a few levels, and dark outlines */
typedef struct {
	const unsigned char *in;
	unsigned char *out, *ql;
	float *b, *ea;
	int w, h, r, mode;
	double outl, thr, step;
} comic_d;

/* Box blur of the rows, all three channels */
static void comic_blur_rows(void *p, int y0, int cnt)
{
	comic_d *d = p;
	int y, c;
	float *tmp = malloc((d->w > d->h ? d->w : d->h) * sizeof(float));

	if (!tmp) return;
	for (y = y0; y < y0 + cnt; y++) for (c = 0; c < 3; c++)
		/* Channel c, line y: the box blur works with a step of 3 */
		fx_box(d->b + (size_t)y * d->w * 3 + c, d->w, 3, d->r, tmp);
	free(tmp);
}

/* Box blur of the columns x0 .. x0 + cnt - 1 */
static void comic_blur_cols(void *p, int x0, int cnt)
{
	comic_d *d = p;
	int x, c;
	float *tmp = malloc((d->w > d->h ? d->w : d->h) * sizeof(float));

	if (!tmp) return;
	for (x = x0; x < x0 + cnt; x++) for (c = 0; c < 3; c++)
		fx_box(d->b + (size_t)x * 3 + c, d->h, d->w * 3, d->r, tmp);
	free(tmp);
}

/* Edge strength and tone levels */
static void comic_edges(void *p, int y0, int cnt)
{
	comic_d *d = p;
	int x, y, w = d->w, h = d->h;
	float *b = d->b;
	double outl = d->outl, thr = d->thr, step = d->step;

	for (y = y0; y < y0 + cnt; y++) for (x = 0; x < w; x++)
	{
		int xa = x > 0 ? x - 1 : x, xb = x < w - 1 ? x + 1 : x;
		int ya = y > 0 ? y - 1 : y, yb = y < h - 1 ? y + 1 : y;
		double gx, gy, a = 0.0;
		float *q;

#define BL(X,Y) ((q = b + ((size_t)(Y) * w + (X)) * 3), 0.299 * q[0] + 0.587 * q[1] + 0.114 * q[2])
		gx = BL(xb, y) - BL(xa, y);
		gy = BL(x, yb) - BL(x, ya);
#undef BL
		if (outl > 0.0)
		{
			a = (sqrt(gx * gx + gy * gy) * 3.0 - thr) / 25.0;
			a = a < 0.0 ? 0.0 : a > 1.0 ? 1.0 : a;
		}
		d->ea[(size_t)y * w + x] = a;
		if (d->ql)
		{
			q = b + ((size_t)y * w + x) * 3;
			d->ql[(size_t)y * w + x] = (unsigned char)floor((0.299 * q[0] + 0.587 * q[1] + 0.114 * q[2]) / step + 0.5);
		}
	}
}

/* Outlines also along the limits between the tones */
static void comic_limits(void *p, int y0, int cnt)
{
	comic_d *d = p;
	int x, y, w = d->w, h = d->h;
	unsigned char *ql = d->ql;
	float *ea = d->ea;
	double fb = d->outl >= 50.0 ? 1.0 : d->outl / 50.0;

	for (y = y0; y < y0 + cnt; y++) for (x = 0; x < w; x++)
	{
		size_t j = (size_t)y * w + x;

		if (((x < w - 1) && (ql[j] != ql[j + 1])) || ((y < h - 1) && (ql[j] != ql[j + w])))
			if (ea[j] < fb) ea[j] = fb;
	}
}

static void comic_final(void *p, int y0, int cnt)
{
	comic_d *d = p;
	int x, y, k, w = d->w, h = d->h, mode = d->mode;
	double outl = d->outl, step = d->step;
	float *ea = d->ea;

	for (y = y0; y < y0 + cnt; y++) for (x = 0; x < w; x++)
	{
		float *p = d->b + ((size_t)y * w + x) * 3;
		double l, a = ea[(size_t)y * w + x];
		unsigned char *o = d->out + ((size_t)y * w + x) * 3;

		if (mode && (outl > 0.0))	// With colours A and B: outlines 3 pixels wide
		{
			int dx, dy;

			for (dy = -1; dy <= 1; dy++) for (dx = -1; dx <= 1; dx++)
			{
				int xx = x + dx, yy = y + dy;

				if ((xx < 0) || (xx >= w) || (yy < 0) || (yy >= h)) continue;
				if (ea[(size_t)yy * w + xx] > a) a = ea[(size_t)yy * w + xx];
			}
		}
		l = 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2];
		{
			/* The brightness in a few levels, the colours kept */
			double lq = floor(l / step + 0.5) * step;

			for (k = 0; k < 3; k++)
			{
				double v, ink = 14.0;

				if (mode == 2)	// Colours A and B: from dark to light
					v = art_ab[k] + (art_ab[k + 3] - art_ab[k]) * (0.25 + 0.75 * lq / 255.0);	// A is kept for the outlines
				else
				{
					v = lq + (p[k] - l) * 1.3;
					v = v < 0.0 ? 0.0 : v > 255.0 ? 255.0 : v;
				}
				if (mode == 1) ink = art_ab[k];	// Outlines in colour A
				else if (mode == 2) ink = art_ab[k] * 0.3;	// A, darker: it must stand out from the tones
				v += (ink - v) * a;
				o[k] = ART_CL8(v);
			}
		}
	}
}

static void art_comic(unsigned char *out, const unsigned char *in, int w, int h)
{
	size_t i, n = (size_t)w * h;
	int k, lv = art_cur.p[0];
	comic_d d;

	d.in = in; d.out = out; d.w = w; d.h = h;
	d.r = art_cur.p[2]; d.mode = art_cur.mode;
	d.outl = art_cur.p[1]; d.thr = 110.0 - d.outl * 1.0; d.step = 255.0 / (lv - 1);
	d.b = malloc(n * 3 * sizeof(float));
	d.ea = malloc(n * sizeof(float));
	d.ql = art_cur.mode ? malloc(n) : NULL;
	if (!d.b || !d.ea || (art_cur.mode && !d.ql))
	{
		free(d.b); free(d.ea); free(d.ql);
		memcpy(out, in, n * 3);
		return;
	}
	for (i = 0; i < n * 3; i++) d.b[i] = in[i];
	if (d.r > 0) for (k = 0; k < 2; k++)
	{
		art_par(comic_blur_rows, &d, h, w);
		art_par(comic_blur_cols, &d, w, h);
	}
	art_par(comic_edges, &d, h, w);
	/* With colours A and B the outlines also follow the limits between the tones */
	if (d.ql && (d.outl > 0.0)) art_par(comic_limits, &d, h, w);
	art_par(comic_final, &d, h, w);
	free(d.b); free(d.ea); free(d.ql);
}

static const unsigned char art_post[][12] = {	// Dark to light, 4 inks
	{ 0x00, 0x33, 0x4D, 0xD9, 0x24, 0x1C, 0x71, 0x9C, 0xAA, 0xFC, 0xE3, 0xB0 },
	{ 0x1A, 0x1A, 0x1A, 0xC4, 0x1E, 0x24, 0xE0, 0x8A, 0x3C, 0xF4, 0xE9, 0xD0 },
	{ 0x2B, 0x1B, 0x5A, 0xB0, 0x2A, 0x8A, 0xF2, 0x6B, 0x38, 0xFF, 0xE8, 0x4D },
	{ 0x14, 0x2B, 0x22, 0x2E, 0x6B, 0x4F, 0xC9, 0xA2, 0x4C, 0xF2, 0xE8, 0xC8 },
	{ 0x08, 0x1F, 0x3F, 0x1F, 0x5A, 0x9A, 0x7F, 0xB3, 0xDD, 0xF3, 0xF8, 0xFC },
	{ 0x00, 0x00, 0x00, 0x55, 0x55, 0x55, 0xAA, 0xAA, 0xAA, 0xFF, 0xFF, 0xFF },
	{ 0x2B, 0x1A, 0x0E, 0x7A, 0x4A, 0x2A, 0xC2, 0x9A, 0x6A, 0xF3, 0xE5, 0xC8 },
};
#define ART_NPOST ((int)(sizeof(art_post) / sizeof(art_post[0])))

/* Poster: the brightness in 2 to 4 flat tones, with the limits taken from the
   histogram so that each tone gets its share, and a clean-up of the small spots */
static void art_poster(unsigned char *out, const unsigned char *in, int w, int h)
{
	size_t i, n = (size_t)w * h;
	int x, y, k, t, nt = art_cur.p[0], r = art_cur.p[1];
	double bal = art_cur.p[2] * 0.003;
	long hist[256], acc = 0;
	int lim[3] = { 0, 0, 0 }, ink[4], pass;
	unsigned char *band, *bb;
	const unsigned char *pal = art_post[art_cur.mode < ART_NPOST ? art_cur.mode : 0];
	unsigned char own[12];
	float *g, *tmp;

	if (art_cur.mode == ART_NPOST)	// Colours A and B: the tones in between are mixed from both
	{
		double f1 = nt == 3 ? 0.5 : 1.0 / 3.0;

		for (k = 0; k < 3; k++)
		{
			double a = art_ab[k], b = art_ab[k + 3];

			own[k] = art_ab[k]; own[9 + k] = art_ab[k + 3];
			own[3 + k] = ART_CL8(a + (b - a) * f1);
			own[6 + k] = ART_CL8(a + (b - a) * 2.0 / 3.0);
		}
		pal = own;
	}

	g = malloc(n * sizeof(float));
	tmp = malloc((w > h ? w : h) * sizeof(float));
	band = malloc(n * 2);
	if (!g || !tmp || !band) { free(g); free(tmp); free(band); memcpy(out, in, n * 3); return; }
	bb = band + n;
	for (i = 0; i < n; i++) g[i] = art_lum(in + i * 3);
	if (r > 0) for (k = 0; k < 2; k++)
	{
		for (y = 0; y < h; y++) fx_box(g + (size_t)y * w, w, 1, r, tmp);
		for (x = 0; x < w; x++) fx_box(g + x, h, w, r, tmp);
	}
	memset(hist, 0, sizeof(hist));
	for (i = 0; i < n; i++)
	{
		int v = (int)(g[i] + 0.5);
		hist[v < 0 ? 0 : v > 255 ? 255 : v]++;
	}
	/* The limits: the brightness below which a share of the pixels falls */
	for (t = 1, x = 0; (t < nt) && (x < 256); x++)
	{
		double q = (double)t / nt - bal;

		q = q < 0.03 ? 0.03 : q > 0.97 ? 0.97 : q;
		acc += hist[x];
		while ((t < nt) && (acc >= q * n))
		{
			lim[t - 1] = x;
			t++;
			q = (double)t / nt - bal;
			q = q < 0.03 ? 0.03 : q > 0.97 ? 0.97 : q;
		}
	}
	for (; t < nt; t++) lim[t - 1] = 255;
	for (i = 0; i < n; i++)
	{
		int b = 0;

		for (t = 0; t < nt - 1; t++) if (g[i] > lim[t]) b = t + 1;
		band[i] = b;
	}
	/* Small spots go: each pixel takes the most common tone around it */
	for (pass = 0; pass < (r > 0 ? 1 + r / 3 : 0); pass++)
	{
		for (y = 0; y < h; y++) for (x = 0; x < w; x++)
		{
			int cnt[4] = { 0, 0, 0, 0 }, dx, dy, best = band[(size_t)y * w + x];

			for (dy = -1; dy <= 1; dy++) for (dx = -1; dx <= 1; dx++)
			{
				int xx = x + dx, yy = y + dy;

				if ((xx < 0) || (xx >= w) || (yy < 0) || (yy >= h)) continue;
				cnt[band[(size_t)yy * w + xx]]++;
			}
			for (k = 0; k < nt; k++) if (cnt[k] > cnt[best]) best = k;
			bb[(size_t)y * w + x] = best;
		}
		memcpy(band, bb, n);
	}
	/* The inks, from dark to light: 2 tones take the ends, 3 skip the second light */
	if (nt == 2) { ink[0] = 0; ink[1] = 3; }
	else if (nt == 3) { ink[0] = 0; ink[1] = 1; ink[2] = 3; }
	else { ink[0] = 0; ink[1] = 1; ink[2] = 2; ink[3] = 3; }
	for (i = 0; i < n; i++)
		memcpy(out + i * 3, pal + ink[band[i]] * 3, 3);
	free(g); free(tmp); free(band);
}

/* The effect for the image in memory, in "out" (w * h * 3) */
static void art_make(unsigned char *out)
{
	const unsigned char *in = mem_img[CHN_IMAGE];

	free(art_alpha);
	art_alpha = NULL;
	free(art_selmap);
	art_selmap = effect_sel_map_nomask();

	switch (art_cur.kind)
	{
	case ART_PENCIL: art_pencil(out, in, mem_width, mem_height); break;
	case ART_WATER: art_water(out, in, mem_width, mem_height); break;
	case ART_HALF: art_half(out, in, mem_width, mem_height); break;
	case ART_DUO: art_duotone(out, in, mem_width, mem_height); break;
	case ART_OIL: art_oil(out, in, mem_width, mem_height); break;
	case ART_POINT: art_point(out, in, mem_width, mem_height); break;
	case ART_FROST: art_frost(out, in, mem_width, mem_height); break;
	case ART_COMIC: art_comic(out, in, mem_width, mem_height); break;
	case ART_POSTER: art_poster(out, in, mem_width, mem_height); break;
	case ART_HGRAD: art_hgrad(out, mem_width, mem_height); break;
	default: art_aberr(out, in, mem_width, mem_height); break;
	}
}

/* Preview: the pixels of the row from the buffer (or the image, if none) */
void art_rows(unsigned char *dst, const unsigned char *src, int step, int cnt, int x0, int y)
{
	int i;

	for (i = 0; i < cnt; i++)
	{
		unsigned char *p = dst + (size_t)i * step * 3;
		int x = x0 + i * step;

		if (art_buf && (art_bw == mem_width) && (art_bh == mem_height) &&
			(x >= 0) && (x < art_bw) && (y >= 0) && (y < art_bh))
		{
			size_t ix = (size_t)y * art_bw + x;
			const unsigned char *o = src ? src + (size_t)i * step * 3 :
				mem_img[CHN_IMAGE] + ix * 3;
			int m = 0, k;

			/* The mask protects: there the image stays as it is */
			if (mem_img[CHN_MASK] && !channel_dis[CHN_MASK] && !mem_unmask)
				m = mem_img[CHN_MASK][ix];
			if (art_selmap)	/* Outside the selection: as it was */
				m = 255 - (255 - m) * art_selmap[ix] / 255;
			for (k = 0; k < 3; k++)
				p[k] = m ? (art_buf[ix * 3 + k] * (255 - m) + o[k] * m + 127) / 255 :
					art_buf[ix * 3 + k];
			if (art_alpha)	// Transparent: over a chequerboard
			{
				int oa = mem_img[CHN_ALPHA] && !channel_dis[CHN_ALPHA] ?
					mem_img[CHN_ALPHA][ix] : 255;
				int a = (art_alpha[ix] * (255 - m) + oa * m + 127) / 255;
				int bg = ((x >> 3) + (y >> 3)) & 1 ? 200 : 255;

				for (k = 0; k < 3; k++)
					p[k] = (p[k] * a + bg * (255 - a) + 127) / 255;
			}
		}
		else if (src) memcpy(p, src + (size_t)i * step * 3, 3);
	}
}

typedef struct {
	int p[3], mode;
	int batch, busy, kind;
	int transp;
	void **w[5];		// The controls, to set them again
	void **buttons[2];	// Reset, Apply
} art_dd;

static const int art_def[ART_N][4] = {
	{ 8, 50, 0, 0 },	// Pencil: radius, contrast, colour
	{ 4, 40, 30, 0 },	// Watercolour: radius, edges, paper
	{ 8, 45, 50, 0 },	// Halftone: size, angle, contrast; mode
	{ 100, 0, 0, 0 },	// Duotone: strength, balance, contrast; style
	{ 6, 30, 0, 0 },	// Aberration: amount, clear centre; mode
	{ 3, 24, 30, 0 },	// Oil: radius, levels, relief
	{ 6, 70, 30, 0 },	// Pointillism: size, coverage, variation; paper
	{ 6, 20, 0, 0 },	// Frosted glass: amount, grain
	{ 4, 50, 2, 0 },	// Comic: colours, outlines, smoothing
	{ 4, 3, 0, 0 },	// Poster: tones, smoothing, balance; colours
	{ 20, 0, 0, 0 },	// Halftone gradient: size, angle, contrast; direction
};
static char *artpencil_txt[] = { _("Grey pencil"), _("Ink A, paper B") };
static char *arthalf_txt[] = { _("Black dots"), _("Colour dots"), _("Pixels"), _("Ink A, paper B") };
static char *arthgrad_txt[] = { _("Light to dark, left to right"), _("Light to dark, right to left"),
	_("Light to dark, top to bottom"), _("Light to dark, bottom to top"),
	_("Light to dark, diagonal"), _("Dark in the centre"), _("Light in the centre") };
static char *artduo_txt[] = { _("Sepia"), _("Blue and gold"), _("Cyanotype"),
	_("Purple and yellow"), _("Red and cream"), _("Teal and orange"), _("Green and pink"),
	_("Colours A and B") };
static char *artab_txt[] = { _("Radial"), _("Horizontal") };
static char *artpost_txt[] = { _("Red, cream and blue"), _("Black, red and cream"),
	_("Pop yellow and violet"), _("Green and sand"), _("Shades of blue"),
	_("Black and white"), _("Sepia"), _("Colours A and B") };
static char *artcomic_txt[] = { _("Image colours"), _("Outlines in A"), _("Colours A and B") };
static char *artpaper_txt[] = { _("White paper"), _("Black paper"), _("Cream paper") };

static void art_end(void)
{
	art_preview = FALSE;
	art_free();
	update_stuff(UPD_RENDER);
}

static void art_refresh(art_dd *dt)
{
	/* Pencil with colours A and B: the colour of the image is not used */
	if ((dt->kind == ART_PENCIL) && dt->w[2]) cmd_sensitive(dt->w[2], dt->mode != 1);
	art_cur.kind = dt->kind;
	memcpy(art_cur.p, dt->p, sizeof(art_cur.p));
	art_cur.mode = dt->mode;
	art_cur.transp = dt->transp;
	if (((dt->kind == ART_HALF) || (dt->kind == ART_HGRAD)) && dt->w[4])
		cmd_sensitive(dt->w[4], (dt->kind == ART_HGRAD) || (dt->mode != 2));
	art_grab_ab();
	art_free();
	if ((mem_img_bpp == 3) && (art_buf = malloc((size_t)mem_width * mem_height * 3)))
	{
		art_bw = mem_width; art_bh = mem_height;
		art_make(art_buf);
	}
	art_preview = art_buf != NULL;
	update_stuff(UPD_RENDER);
}

static void art_changed(art_dd *dt, void **wdata, int what, void **where)
{
	if (dt->busy) return;
	cmd_read(where, dt);
	art_refresh(dt);
}

static void art_reset(art_dd *dt)
{
	int i;

	dt->busy = TRUE;
	for (i = 0; i < 3; i++)
	{
		dt->p[i] = art_def[dt->kind][i];
		if (dt->w[i]) cmd_set(dt->w[i], dt->p[i]);
	}
	dt->mode = art_def[dt->kind][3];
	if (dt->w[3]) cmd_set(dt->w[3], dt->mode);
	dt->transp = FALSE;
	if (dt->w[4]) cmd_set(dt->w[4], FALSE);
	dt->busy = FALSE;
	art_refresh(dt);
}

static void art_core(void *p)
{
	unsigned char *mask, *mask0, *tmp, *xbuf, *res, *alp = NULL;
	int i, x, had_alpha = !!mem_img[CHN_ALPHA], tr = art_cur.transp && (art_cur.kind == ART_HALF ||
		art_cur.kind == ART_HGRAD) && (art_cur.mode != 2 || art_cur.kind == ART_HGRAD) &&
		(mem_img_bpp == 3);

	if (tr)	// The dots go in the alpha channel, which is made if needed
	{
		if (undo_next_core(mem_img[CHN_ALPHA] ? 0 : UC_CREATE, mem_width,
			mem_height, mem_img_bpp, CMASK_RGBA)) return;
		mem_undo_serial++;
		update_menus();
		/* A new alpha channel starts opaque: what the mask protects stays
		 * as it is, and only the dots make holes */
		if (!had_alpha && mem_img[CHN_ALPHA])
			memset(mem_img[CHN_ALPHA], 255, (size_t)mem_width * mem_height);
	}
	else spot_undo(UNDO_COL);
	if ((mem_img_bpp == 3) && (mask = malloc(mem_width * 4)) &&
		(res = malloc((size_t)mem_width * mem_height * 3)))
	{
		art_make(res);
		if (tr && art_alpha) alp = mem_img[CHN_ALPHA];
		xbuf = mask + mem_width;
		mask0 = NULL;
		if (!channel_dis[CHN_MASK]) mask0 = mem_img[CHN_MASK];
		tmp = mem_img[CHN_IMAGE];
		for (i = 0; i < mem_height; i++)
		{
			prep_mask(0, 1, mem_width, mask, mask0, tmp);
			memcpy(xbuf, res + (size_t)i * mem_width * 3, mem_width * 3);
			process_img(0, 1, mem_width, mask, tmp, tmp, xbuf,
				NULL, 3, BLENDF_SET | BLENDF_INVM);
			if (alp) for (x = 0; x < mem_width; x++)
			{
				/* Like the colours: the mask lets the new value through
				 * in proportion (0 = all of it, 255 = none) */
				int j = 255 - mask[x];
				size_t ix = (size_t)i * mem_width + x;

				if (j) alp[ix] = (alp[ix] * (255 - j) + art_alpha[ix] * j + 127) / 255;
			}
			if (mask0) mask0 += mem_width;
			tmp += mem_width * 3;
		}
		free(res);
		free(mask);
	}
	effect_sel_restore();	/* Only the selection changes, if there is one */
	mem_undo_prepare();
}

static void art_btn(art_dd *dt, void **wdata, int what)
{
	if (what != op_EVT_CANCEL)
	{
		run_query(wdata);
		art_preview = FALSE;	// The image changes now
		art_cur.kind = dt->kind;
		memcpy(art_cur.p, dt->p, sizeof(art_cur.p));
		art_cur.mode = dt->mode;
		art_cur.transp = dt->transp;
		art_grab_ab();	// Before the batch moves from layer to layer
		layers_batch_run(art_core, dt, dt->batch && batch_all, BATCH_RGB);
	}
	if (what == op_EVT_CLICK) // Apply: the window stays, from the start again
	{
		update_stuff(UPD_IMG);
		art_reset(dt);
		art_end();	// No preview until a setting changes, so Undo shows the image
		return;
	}
	art_end();
	update_stuff(UPD_IMG);
	run_destroy(wdata);
}

#define ARTROW(I,L,V,LO,HI) TLLABEL(L, 0, I), REF(w[I]), FXSLIDE(V, LO, HI, 1, I), \
	EVENT(CHANGE, art_changed)
#define ARTOPT(I,L,TXT,N) TLLABEL(L, 0, I), REF(w[3]), \
	TLOPTle(TXT, N, mode, art_changed, 1, I, 1)
#define ARTTRANSP REF(w[4]), TLCHECKl(_("Transparent background"), transp, 0, 4, 2), \
	EVENT(CHANGE, art_changed)
#define ARTTAIL \
	IFv(batch_show), CHECKv(_("All visible layers"), batch_all), \
	IFv(batch_sel), CHECKv(_("Selected layers"), batch_all), \
	HSEP, EQBOXB, BORDER(BUTTON, 4), CANCELBTN(_("Close"), art_btn), \
	REF(buttons[0]), BUTTON(_("Reset"), art_reset), \
	REF(buttons[1]), BUTTON(_("Apply"), art_btn), \
	WSHOW

#define WBbase art_dd
static void *artpencil_code[] = {
	WPMOUSE, WINDOWm(_("Pencil Sketch")), NORESIZE,
	BORDER(TABLE, 10), BORDER(SPINSLIDE, 0), TABLE(2, 4),
	ARTROW(0, _("Radius"), p[0], 1, 60),
	ARTROW(1, _("Contrast"), p[1], 0, 100),
	ARTROW(2, _("Colour"), p[2], 0, 100),
	ARTOPT(3, _("Mode"), artpencil_txt, 2),
	WDONE, ARTTAIL
};
static void *artwater_code[] = {
	WPMOUSE, WINDOWm(_("Watercolour")), NORESIZE,
	BORDER(TABLE, 10), BORDER(SPINSLIDE, 0), TABLE(2, 3),
	ARTROW(0, _("Radius"), p[0], 1, 12),
	ARTROW(1, _("Edges"), p[1], 0, 100),
	ARTROW(2, _("Paper"), p[2], 0, 100),
	WDONE, ARTTAIL
};
static void *arthalf_code[] = {
	WPMOUSE, WINDOWm(_("Halftone")), NORESIZE,
	BORDER(TABLE, 10), BORDER(SPINSLIDE, 0), TABLE(2, 5),
	ARTROW(0, _("Size"), p[0], 3, 40),
	ARTROW(1, _("Angle"), p[1], 0, 90),
	ARTROW(2, _("Contrast"), p[2], 0, 100),
	ARTOPT(3, _("Mode"), arthalf_txt, 4),
	ARTTRANSP,
	WDONE, ARTTAIL
};
static void *artduo_code[] = {
	WPMOUSE, WINDOWm(_("Duotone")), NORESIZE,
	BORDER(TABLE, 10), BORDER(SPINSLIDE, 0), TABLE(2, 4),
	ARTROW(0, _("Strength"), p[0], 0, 100),
	ARTROW(1, _("Balance"), p[1], -100, 100),
	ARTROW(2, _("Contrast"), p[2], 0, 100),
	ARTOPT(3, _("Style"), artduo_txt, 8),
	WDONE, ARTTAIL
};
static void *artab_code[] = {
	WPMOUSE, WINDOWm(_("Chromatic Aberration")), NORESIZE,
	BORDER(TABLE, 10), BORDER(SPINSLIDE, 0), TABLE(2, 3),
	ARTROW(0, _("Amount"), p[0], 1, 50),
	ARTROW(1, _("Clear centre"), p[1], 0, 90),
	ARTOPT(2, _("Mode"), artab_txt, 2),
	WDONE, ARTTAIL
};
static void *artoil_code[] = {
	WPMOUSE, WINDOWm(_("Oil Painting")), NORESIZE,
	BORDER(TABLE, 10), BORDER(SPINSLIDE, 0), TABLE(2, 3),
	ARTROW(0, _("Radius"), p[0], 1, 6),
	ARTROW(1, _("Levels"), p[1], 4, 64),
	ARTROW(2, _("Relief"), p[2], 0, 100),
	WDONE, ARTTAIL
};
static void *artpoint_code[] = {
	WPMOUSE, WINDOWm(_("Pointillism")), NORESIZE,
	BORDER(TABLE, 10), BORDER(SPINSLIDE, 0), TABLE(2, 4),
	ARTROW(0, _("Size"), p[0], 2, 30),
	ARTROW(1, _("Coverage"), p[1], 0, 100),
	ARTROW(2, _("Variation"), p[2], 0, 100),
	ARTOPT(3, _("Paper"), artpaper_txt, 3),
	WDONE, ARTTAIL
};
static void *artfrost_code[] = {
	WPMOUSE, WINDOWm(_("Frosted Glass")), NORESIZE,
	BORDER(TABLE, 10), BORDER(SPINSLIDE, 0), TABLE(2, 2),
	ARTROW(0, _("Amount"), p[0], 1, 30),
	ARTROW(1, _("Grain"), p[1], 0, 100),
	WDONE, ARTTAIL
};
static void *artcomic_code[] = {
	WPMOUSE, WINDOWm(_("Comic")), NORESIZE,
	BORDER(TABLE, 10), BORDER(SPINSLIDE, 0), TABLE(2, 4),
	ARTROW(0, _("Levels"), p[0], 2, 8),
	ARTROW(1, _("Outlines"), p[1], 0, 100),
	ARTROW(2, _("Smoothing"), p[2], 0, 6),
	ARTOPT(3, _("Colours"), artcomic_txt, 3),
	WDONE, ARTTAIL
};
static void *artpost_code[] = {
	WPMOUSE, WINDOWm(_("Poster")), NORESIZE,
	BORDER(TABLE, 10), BORDER(SPINSLIDE, 0), TABLE(2, 4),
	ARTROW(0, _("Tones"), p[0], 2, 4),
	ARTROW(1, _("Smoothing"), p[1], 0, 10),
	ARTROW(2, _("Balance"), p[2], -100, 100),
	ARTOPT(3, _("Colours"), artpost_txt, 8),
	WDONE, ARTTAIL
};
static void *arthgrad_code[] = {
	WPMOUSE, WINDOWm(_("Halftone Gradient")), NORESIZE,
	BORDER(TABLE, 10), BORDER(SPINSLIDE, 0), TABLE(2, 5),
	ARTROW(0, _("Size"), p[0], 3, 64),
	ARTROW(1, _("Angle"), p[1], 0, 90),
	ARTROW(2, _("Contrast"), p[2], 0, 100),
	ARTOPT(3, _("Gradient"), arthgrad_txt, 7),
	ARTTRANSP,
	WDONE, ARTTAIL
};
#undef WBbase

void pressed_artfx(int kind)
{
	static void **codes[ART_N] = { artpencil_code, artwater_code, arthalf_code,
		artduo_code, artab_code, artoil_code, artpoint_code, artfrost_code,
		artcomic_code, artpost_code, arthgrad_code };
	art_dd tdata;
	void **wd;

	if ((kind < 0) || (kind >= ART_N)) return;
	memset(&tdata, 0, sizeof(tdata));
	tdata.kind = kind;
	memcpy(tdata.p, art_def[kind], sizeof(tdata.p));
	tdata.mode = art_def[kind][3];
	if (kind == ART_ABERR) tdata.p[2] = 0;
	art_free();
	batch_dialog_begin(), batch_mask_hide();
	tdata.batch = batch_any;
	wd = run_create_(codes[kind], &tdata, sizeof(tdata), script_cmds);
	if (wd) art_refresh(GET_DDATA(wd));
	batch_dialog_end();
}


///	RESIZE/RESCALE WINDOWS

#define SV_W 400
#define SV_H 300
#define SV_SRC 220

typedef struct {
	int script, mode, rgb;
	int fix, gamma;
	int w, h, x, y;
	void **spin[4]; // w, h, x, y
	void **book;
	void **view, **pct[6], **anc[9];
	int rmode;		// Resize: how the new area is filled
	int sw, sh;
	unsigned char src[SV_SRC * SV_SRC * 3], sa[SV_SRC * SV_SRC];
	unsigned char pv[SV_W * SV_H * 3];
} sisca_dd;

static int resize_mode;	// Defined below: Clear, Tile, Mirror tile

/* Preview of the scaling (the old size drawn around the new image) or of the
 * resizing (the new canvas, with the image where it will be) */
static void sisca_render(sisca_dd *dt)
{
	int ow = mem_width, oh = mem_height, nw = dt->w, nh = dt->h, px, py;
	double k, bx0, bx1, by0, by1, bcx, bcy, ix0 = 0, iy0 = 0;

	if (nw < 1) nw = 1;
	if (nh < 1) nh = 1;
	if (dt->mode)	/* Scale: both centred */
	{
		bx1 = (ow > nw ? ow : nw) * 0.5; bx0 = -bx1;
		by1 = (oh > nh ? oh : nh) * 0.5; by0 = -by1;
	}
	else	/* Resize: the canvas and the image in it */
	{
		ix0 = -nw * 0.5 + dt->x;
		iy0 = -nh * 0.5 + dt->y;
		bx0 = -nw * 0.5 < ix0 ? -nw * 0.5 : ix0;
		bx1 = nw * 0.5 > ix0 + ow ? nw * 0.5 : ix0 + ow;
		by0 = -nh * 0.5 < iy0 ? -nh * 0.5 : iy0;
		by1 = nh * 0.5 > iy0 + oh ? nh * 0.5 : iy0 + oh;
	}
	bcx = 0.5 * (bx0 + bx1);
	bcy = 0.5 * (by0 + by1);
	k = 0.94 * SV_W / (bx1 - bx0);
	if (0.94 * SV_H / (by1 - by0) < k) k = 0.94 * SV_H / (by1 - by0);

	for (py = 0; py < SV_H; py++)
	{
		unsigned char *d = dt->pv + py * SV_W * 3;
		double gy = (py - SV_H * 0.5 + 0.5) / k + bcy;

		for (px = 0; px < SV_W; px++, d += 3)
		{
			double gx = (px - SV_W * 0.5 + 0.5) / k + bcx, fx, fy;
			double bg = ((px ^ py) & 8) ? 100 : 112;
			int inside;

			d[0] = d[1] = d[2] = bg;	/* Outside everything */
			if (dt->mode)
			{
				inside = (fabs(gx) < nw * 0.5) && (fabs(gy) < nh * 0.5);
				if (inside)
				{
					fx = (gx + nw * 0.5) * dt->sw / nw - 0.5;
					fy = (gy + nh * 0.5) * dt->sh / nh - 0.5;
					geo_sample(dt->src, dt->sa, dt->sw, dt->sh,
						fx < -0.5 ? -0.5 : fx, fy < -0.5 ? -0.5 : fy, bg, d);
				}
				/* The old size, as a thin frame */
				if (((fabs(fabs(gx) - ow * 0.5) < 0.6 / k) && (fabs(gy) <= oh * 0.5 + 0.6 / k)) ||
					((fabs(fabs(gy) - oh * 0.5) < 0.6 / k) && (fabs(gx) <= ow * 0.5 + 0.6 / k)))
					d[0] = d[1] = d[2] = 255;
			}
			else
			{
				double cx = gx + nw * 0.5, cy = gy + nh * 0.5;	/* In the canvas */
				double ix = cx - dt->x, iy = cy - dt->y;	/* In the image */
				int in_img;

				if ((cx < 0) || (cy < 0) || (cx >= nw) || (cy >= nh)) continue;
				in_img = (ix >= 0) && (iy >= 0) && (ix < ow) && (iy < oh);
				if (dt->rmode == 3) d[0] = d[1] = d[2] = ((px ^ py) & 8) ? 150 : 170;	/* Transparent */
				else if (mem_img_bpp == 3)	/* Colour A */
				{
					d[0] = mem_col_A24.red; d[1] = mem_col_A24.green; d[2] = mem_col_A24.blue;
				}
				else
				{
					d[0] = mem_pal[mem_col_A].red; d[1] = mem_pal[mem_col_A].green;
					d[2] = mem_pal[mem_col_A].blue;
				}
				if (!in_img && (dt->rmode == 1 || dt->rmode == 2))
				{
					if (dt->rmode == 1)	/* Tile */
					{
						ix -= ow * floor(ix / ow);
						iy -= oh * floor(iy / oh);
					}
					else	/* Mirror tile */
					{
						ix -= 2 * ow * floor(ix / (2 * ow));
						iy -= 2 * oh * floor(iy / (2 * oh));
						if (ix >= ow) ix = 2 * ow - 1 - ix;
						if (iy >= oh) iy = 2 * oh - 1 - iy;
					}
					in_img = TRUE;
				}
				if (in_img)
				{
					fx = ix * dt->sw / ow - 0.5;
					fy = iy * dt->sh / oh - 0.5;
					geo_sample(dt->src, dt->sa, dt->sw, dt->sh,
						fx < -0.5 ? -0.5 : fx > dt->sw - 0.5 ? dt->sw - 0.5 : fx,
						fy < -0.5 ? -0.5 : fy > dt->sh - 0.5 ? dt->sh - 0.5 : fy,
						(d[0] + d[1] + d[2]) / 3.0, d);
				}
			}
		}
	}
}

static void sisca_view(sisca_dd *dt, void **wdata, int what, void **where)
{
	cmd_read(where, dt);
	sisca_render(dt);
	cmd_reset(dt->view, dt);
}

/* Buttons of percent (scaling) */
static void sisca_pct(sisca_dd *dt, void **wdata, int what, void **where)
{
	static const int pc[6] = { 25, 50, 75, 100, 150, 200 };
	int i, nw, nh, keep = dt->fix;

	where = origin_slot(where);
	for (i = 0; i < 6; i++) if (where == dt->pct[i]) break;
	if (i >= 6) return;
	/* 100% always gives back the original size; without proportion the other
	 * buttons take the sizes typed in; otherwise it is the original size */
	if (!keep && (pc[i] != 100))
	{
		run_query(wdata);	// Typed values count
		nw = (int)((double)dt->w * pc[i] / 100 + 0.5);
		nh = (int)((double)dt->h * pc[i] / 100 + 0.5);
	}
	else
	{
		nw = (int)((double)mem_width * pc[i] / 100 + 0.5);
		nh = (int)((double)mem_height * pc[i] / 100 + 0.5);
	}
	nw = nw < 1 ? 1 : nw > MAX_WIDTH ? MAX_WIDTH : nw;
	nh = nh < 1 ? 1 : nh > MAX_HEIGHT ? MAX_HEIGHT : nh;
	dt->w = nw;
	dt->h = nh;
	dt->fix = FALSE;	// Both are set: no readjusting
	cmd_set(dt->spin[0], nw);
	cmd_set(dt->spin[1], nh);
	dt->fix = keep;	// The state of the check box stays as the user left it
	sisca_render(dt);
	cmd_reset(dt->view, dt);
}

/* The nine places of the image in the new canvas (resizing) */
static void sisca_anchor(sisca_dd *dt, void **wdata, int what, void **where)
{
	int i, x, y;

	where = origin_slot(where);
	run_query(wdata);	// Typed values count
	for (i = 0; i < 9; i++) if (where == dt->anc[i]) break;
	if (i >= 9) return;
	x = (dt->w - mem_width) * (i % 3) / 2;
	y = (dt->h - mem_height) * (i / 3) / 2;
	dt->x = x;
	dt->y = y;
	cmd_set(dt->spin[2], x);
	cmd_set(dt->spin[3], y);
	sisca_render(dt);
	cmd_reset(dt->view, dt);
}


static void sisca_moved(sisca_dd *dt, void **wdata, int what, void **where)
{
	int w, h, nw, idx;

	idx = cmd_read(where, dt) != &dt->h; // _other_ spin index: w/h
	if (!dt->script)
	{
		sisca_render(dt);
		cmd_reset(dt->view, dt);
	}
	if (!dt->fix) return;
	w = dt->w; h = dt->h;
	if (!idx)
	{
		nw = (h * mem_width * 2 + mem_height) / (mem_height * 2);
		nw = nw < 1 ? 1 : nw > MAX_WIDTH ? MAX_WIDTH : nw;
		if (nw == w) return;
	}
	else
	{
		nw = (w * mem_height * 2 + mem_width) / (mem_width * 2);
		nw = nw < 1 ? 1 : nw > MAX_HEIGHT ? MAX_HEIGHT : nw;
		if (nw == h) return;
	}
	dt->fix = FALSE; // Prevent readjusting the original
	cmd_set(dt->spin[idx], nw); /* Other coordinate */
	dt->fix = TRUE;
}

static void alert_same_geometry()
{
	alert_box(_("Error"), _("New geometry is the same as now - nothing to do."), NULL);
}

static int scale_mode = 6;
static int scale_prop;	/* Selected layers: same ratio for each, positions follow */
static int boundary_mode = BOUND_MIRROR;
int sharper_reduce;

typedef struct {
	int mode, nw, nh, ox, oy, gamma, err;
	int ax, ay;	/* Anchor of the offset on each axis (0, 1, 2) or -1: typed by hand */
} sisca_ctx;

/* Which anchor (start, centre, end) gives this offset on the layer shown? */
static int sisca_anchor_of(int delta, int off)
{
	int a;

	if (!delta) return (off ? -1 : 0);
	for (a = 1; a <= 2; a++) if (delta * a / 2 == off) return (a);
	return (off ? -1 : 0);
}

/* Resize the layer now in main memory the way the window says */
static int resize_core(int nw, int nh, int ox, int oy)
{
	int res, mode = resize_mode;

	if (mode == 3)	/* Transparent: the layer needs an alpha channel */
	{
		if (!mem_img[CHN_ALPHA])
		{
			res = undo_next_core(UC_CREATE, mem_width, mem_height, mem_img_bpp,
				CMASK_FOR(CHN_ALPHA));
			if (res) return (res);
			memset(mem_img[CHN_ALPHA], 255, mem_width * mem_height);
			mem_undo_prepare();
			update_stuff(UPD_ADDCH);
		}
		mode = 0;
		resize_clear_alpha = 0;
	}
	else resize_clear_alpha = 255;	/* Colour A, opaque */
	res = mem_image_resize(nw, nh, ox, oy, mode);
	resize_clear_alpha = 0;
	return (res);
}

/* Scale or resize the layer now in main memory */
static void sisca_core(void *p)
{
	sisca_ctx *c = p;
	int res, scale_type = 0, gcor = FALSE;

	int ox = c->ox, oy = c->oy;

	if (!((c->nw ^ mem_width) | (c->nh ^ mem_height) | c->ox | c->oy))
		return; // Already that size
	/* Canvas resize: a layer already of the new size must not move, and the
	 * others keep the same anchor (centre, say) as the layer shown, not its
	 * number of pixels */
	if (!c->mode)
	{
		if (!((c->nw ^ mem_width) | (c->nh ^ mem_height))) return;
		if (c->ax >= 0) ox = (c->nw - mem_width) * c->ax / 2;
		if (c->ay >= 0) oy = (c->nh - mem_height) * c->ay / 2;
	}
	if (c->mode)
	{
		if (mem_img_bpp == 3)
		{
			scale_type = scale_mode;
			gcor = c->gamma;
		}
		res = mem_image_scale(c->nw, c->nh, scale_type, gcor,
			sharper_reduce, boundary_mode);
	}
	else res = resize_core(c->nw, c->nh, ox, oy);
	if (res && !c->err) c->err = res;
}

typedef struct {
	double rx, ry;
	int gamma, err;
} sprop_ctx;

static int scale_pos(int v, double f)
{
	return ((int)floor(v * f + 0.5));
}

/* Scale the layer now in main memory by the common ratio, and move it and the
 * points of its animation with it, so that the composition stays the same */
static void sprop_core(void *p)
{
	sprop_ctx *c = p;
	int nw = scale_pos(mem_width, c->rx), nh = scale_pos(mem_height, c->ry);
	int v[BATCH_POSN], i;

	if (nw < 1) nw = 1;
	if (nh < 1) nh = 1;
	if (nw > MAX_WIDTH) nw = MAX_WIDTH;
	if (nh > MAX_HEIGHT) nh = MAX_HEIGHT;
	if ((nw != mem_width) || (nh != mem_height))
	{
		int res = mem_image_scale(nw, nh, mem_img_bpp == 3 ? scale_mode : 0,
			mem_img_bpp == 3 ? c->gamma : FALSE, sharper_reduce, boundary_mode);

		if (res && !c->err) c->err = res;
	}
	layer_pose_get(layer_selected, v);
	for (i = 0; i < BATCH_POSN; i++) v[i] = scale_pos(v[i], i & 1 ? c->ry : c->rx);
	layer_pose_set(layer_selected, v);
	layers_notify_changed();
}

static void click_sisca_ok(sisca_dd *dt, void **wdata)
{
	int nw, nh, ox, oy, res, scale_type = 0, gcor = FALSE;

	run_query(wdata);
	resize_mode = dt->rmode;
	nw = dt->w; nh = dt->h; ox = dt->x; oy = dt->y;

	/* Selected layers, proportional: every layer (hidden ones too) is scaled
	 * by the ratio of the layer shown, and its position follows */
	if (batch_all && scale_prop && dt->mode && (layers_total > 0) && !script_cmds)
	{
		sprop_ctx c = { (double)nw / mem_width, (double)nh / mem_height, dt->gamma, 0 };

		if (!((nw ^ mem_width) | (nh ^ mem_height)))
		{
			alert_same_geometry();
			return;
		}
		run_destroy(wdata);
		layers_batch_run(sprop_core, &c, TRUE, BATCH_NOCH | BATCH_QUIET | BATCH_HIDDEN);
		if (c.err) memory_errors(c.err);
		update_stuff(UPD_GEOM);
		return;
	}

	/* Selected layers: same geometry for all of them */
	if (batch_all && (layers_total > 0) && !script_cmds)
	{
		sisca_ctx c = { dt->mode, nw, nh, ox, oy, dt->gamma, 0,
			sisca_anchor_of(nw - mem_width, ox), sisca_anchor_of(nh - mem_height, oy) };

		run_destroy(wdata);
		layers_batch_run(sisca_core, &c, TRUE, BATCH_NOCH | BATCH_QUIET);
		if (c.err) memory_errors(c.err);
		update_stuff(UPD_GEOM);
		return;
	}

	if (!((nw ^ mem_width) | (nh ^ mem_height) | ox | oy))
	{
		if (!script_cmds) alert_same_geometry();
		else // Allow a noop in script mode
		{
			spot_undo(UNDO_PAL);
			run_destroy(wdata);
		}
		return;
	}

	if (dt->mode)
	{
		if (mem_img_bpp == 3)
		{
			scale_type = scale_mode;
			gcor = dt->gamma;
		}
		res = mem_image_scale(nw, nh, scale_type, gcor, sharper_reduce,
			boundary_mode);
	}
	else res = resize_core(nw, nh, ox, oy);

	if (!res)
	{
		update_stuff(UPD_GEOM);
		run_destroy(wdata);
	}
	else memory_errors(res);
}

void memory_errors(int type)
{
	if ( type == 1 )
		alert_box(_("Error"), _("The operating system cannot allocate the memory for this operation."), NULL);
	if ( type == 2 )
		alert_box(_("Error"), _("You have not allocated enough memory in the Preferences window for this operation."), NULL);
}

static char *bound_modes[] = { _("Mirror"), _("Tile"), _("Void") };
static char *resize_modes[] = { _("Fill with colour A"), _("Tiles"), _("Mirrored tiles"),
	_("Transparent (alpha channel)"), NULL };
static char *scale_modes[] = { 
	_("Nearest Neighbour"),
	_("Bilinear / Area Mapping"),
	_("Bicubic"),
	_("Bicubic edged"),
	_("Bicubic better"),
	_("Bicubic sharper"),
	_("Blackman-Harris"),
	NULL
};

#define WBbase sisca_dd
static void *sisca_code[] = {
	IF(mode), WINDOWm(_("Scale Canvas")),
	UNLESS(mode), WINDOWm(_("Resize Canvas")),
	REF(view), UNLESS(script), RGBIMAGEP(pv, SV_W, SV_H),
	TABLE(4, 3), // !!! in fact 5 rows in resize mode
	BORDER(LABEL, 0),
	TLLABEL(_("Original      "), 0, 1), TLNOSPIN(w, 1, 1), TLNOSPIN(h, 2, 1),
	TLABEL(_("New")),
	TLLABEL(_("Width     "), 1, 0),
	REF(spin[0]), UNLESS(script), TLSPIN(w, 1, MAX_WIDTH, 1, 2),
		IF(script), uSCALE(w, 1, MAX_WIDTH),
		EVENT(CHANGE, sisca_moved),
	TLLABEL(_("Height    "), 2, 0),
	REF(spin[1]), UNLESS(script), TLSPIN(h, 1, MAX_HEIGHT, 2, 2),
		IF(script), uSCALE(h, 1, MAX_HEIGHT),
		EVENT(CHANGE, sisca_moved),
	UNLESSx(mode, 1),
		TLCHECK(_("Proportion"), fix, 3, 2),
			EVENT(CHANGE, sisca_moved),
	ENDIF(1),
	UNLESSx(mode, 1),
		TLABEL(_("Offset")),
		REF(spin[2]), TLSPIN(x, -MAX_WIDTH, MAX_WIDTH, 1, 3),
			EVENT(CHANGE, sisca_view), OPNAME("X"),
		REF(spin[3]), TLSPIN(y, -MAX_HEIGHT, MAX_HEIGHT, 2, 3),
			EVENT(CHANGE, sisca_view), OPNAME("Y"),
	ENDIF(1),
	WDONE,
	IFx(mode, 1),
		UNLESS(script), HBOX,
		REF(pct[0]), BUTTON("25%", sisca_pct),
		REF(pct[1]), BUTTON("50%", sisca_pct),
		REF(pct[2]), BUTTON("75%", sisca_pct),
		REF(pct[3]), BUTTON("100%", sisca_pct),
		REF(pct[4]), BUTTON("150%", sisca_pct),
		REF(pct[5]), BUTTON("200%", sisca_pct),
		WDONE,
	ENDIF(1),
	UNLESSx(mode, 1),
		UNLESS(script), HBOX,
		REF(anc[0]), BUTTON("\xe2\x86\x96", sisca_anchor),
		REF(anc[1]), BUTTON("\xe2\x86\x91", sisca_anchor),
		REF(anc[2]), BUTTON("\xe2\x86\x97", sisca_anchor),
		REF(anc[3]), BUTTON("\xe2\x86\x90", sisca_anchor),
		REF(anc[4]), BUTTON("\xe2\x80\xa2", sisca_anchor),
		REF(anc[5]), BUTTON("\xe2\x86\x92", sisca_anchor),
		REF(anc[6]), BUTTON("\xe2\x86\x99", sisca_anchor),
		REF(anc[7]), BUTTON("\xe2\x86\x93", sisca_anchor),
		REF(anc[8]), BUTTON("\xe2\x86\x98", sisca_anchor),
		WDONE,
	ENDIF(1),
	HSEP,
	BORDER(RPACK, 0),
	IF(rgb), HBOX, IF(rgb), VBOX,
	IFx(mode, 1),
		CHECKb(_("Keep proportions"), fix, "scaleAspect"),
			EVENT(CHANGE, sisca_moved),
	ENDIF(1),
	IFx(rgb, 1),
		CHECK(_("Gamma corrected"), gamma),
		WDONE, EVBOX,
		BOOKBTN(_("Settings"), book),
		WDONE, WDONE,
		HSEP,
		REF(book), PLAINBOOK, // pages 0 and 1 are both stacked
		RPACKv(scale_modes, 0, 4, scale_mode), OPNAME(""),
		HSEP,
		WDONE, // page 0
		CHECKv(_("Sharper image reduction"), sharper_reduce),
		FRPACKv(_("Boundary extension"), bound_modes, 3, 0,
			boundary_mode),
		WDONE, // page 1
	ENDIF(1),
	UNLESSx(mode, 1),
		RPACKe(resize_modes, 0, 2, rmode, sisca_view), OPNAME(""),
	ENDIF(1),
	IFv(batch_show), CHECKv(_("All visible layers"), batch_all),
	IFv(batch_sel), CHECKv(_("Selected layers"), batch_all),
	IFx(mode, 1),
		IFv(batch_any), CHECKv(_("Proportional (sizes and positions)"), scale_prop),
	ENDIF(1),
	UNLESS(rgb), HSEP,
	OKBOXB(_("OK"), click_sisca_ok, _("Cancel"), NULL),
	WSHOW
};
#undef WBbase

void pressed_scale_size(int mode)
{
	static sisca_dd tdata;
	void **wdata;

	memset(&tdata, 0, sizeof(tdata));
	tdata.script = !!script_cmds;
	tdata.mode = mode;
	tdata.rgb = mode && (mem_img_bpp == 3);
	tdata.fix = TRUE;
	tdata.rmode = resize_mode;
	tdata.gamma = use_gamma;
	tdata.w = mem_width;
	tdata.h = mem_height;
	if (!script_cmds)
	{
		geo_thumb(tdata.src, tdata.sa, SV_SRC, &tdata.sw, &tdata.sh);
		sisca_render(&tdata);
	}
	batch_dialog_begin();
	wdata = run_create_(sisca_code, &tdata, sizeof(tdata), script_cmds);
	if (!script_cmds && !mode)	// Centre the group of arrows in the window
	{
		sisca_dd *dd = GET_DDATA(wdata);
		GtkWidget *w = gtk_widget_get_parent((GtkWidget *)*dd->anc[4]);

		if (w) gtk_widget_set_halign(w, GTK_ALIGN_CENTER);
	}
	batch_dialog_end();
}


///	PALETTE EDITOR WINDOW

enum {
	CHOOK_CANCEL = 0,
	CHOOK_PREVIEW,
	CHOOK_OK,
	CHOOK_SELECT,
	CHOOK_SET,
	CHOOK_UNVIEW,
	CHOOK_CHANGE
};

typedef struct {
	unsigned char rgb[768]; // everything needs it
	unsigned char opac[256]; // only EDIT_OVERLAYS uses it
	int AB[4][NUM_CHANNELS]; // for EDIT_AB
	int csrange, csinv, csmode; // for EDIT_CSEL
	int cgrid, tgrid, grid_min, tgrid_dx, tgrid_dy; // for GRID
} csdata_dd;

typedef struct colsel_dd colsel_dd;
typedef void (*colsel_fn)(colsel_dd *dt, int what);

struct colsel_dd {
	colsel_fn select;
	char *name, **cnames;
	int opflag, mpflag;
	int cnt, idx;

	int preview;
	int rflag; // recursion

	int color[2];
	void **clist, **csel;

	int is_pal;
	int n0, n1, scale;
	void **fbutton, **fspin, **tspin;

	int is_AB;
	int pos_AB, v_AB[NUM_CHANNELS];
	void **xtbox, **pspin_AB, **spin_AB[NUM_CHANNELS];

	int is_csel;
	void **fspin_csel;

	int is_grid;

	csdata_dd v, v0; // primary and backup
};


/* Put current color in list into selector */
static void colsel_show_idx(colsel_dd *dt)
{
	unsigned char *c = dt->v.rgb + dt->idx * 3;
	int color[4];

	color[2] = color[0] = MEM_2_INT(c, 0);
	color[3] = color[1] = dt->v.opac[dt->idx];
	dt->rflag = TRUE; // prevent recursion
	cmd_setv(dt->csel, color, COLOR_ALL);
	dt->rflag = FALSE;
}

static void color_refresh(colsel_dd *dt)
{
	colsel_show_idx(dt);
	cmd_reset(dt->clist, dt);
}


static void do_allcol(csdata_dd *v)
{
	rgb2pal(mem_pal, v->rgb, mem_cols);
	update_stuff(UPD_PAL);
}

static void do_allover(csdata_dd *v)
{
	unsigned char *rgb = v->rgb;
	int i;

	int n = 0;

	for (i = 0; i < NUM_CHANNELS; i++) /* No entry for the Selection channel */
	{
		if (i == CHN_SEL) continue;
		channel_rgb[i][0] = rgb[0];
		channel_rgb[i][1] = rgb[1];
		channel_rgb[i][2] = rgb[2];
		channel_opacity[i] = v->opac[n++];
		rgb += 3;
	}
	update_stuff(UPD_RENDER);
}

static void do_AB(csdata_dd *v)
{
	png_color *A0, *B0;
	A0 = mem_img_bpp == 1 ? &mem_pal[mem_col_A] : &mem_col_A24;
	B0 = mem_img_bpp == 1 ? &mem_pal[mem_col_B] : &mem_col_B24;

	A0->red = v->rgb[0]; A0->green = v->rgb[1]; A0->blue = v->rgb[2];
	B0->red = v->rgb[3]; B0->green = v->rgb[4]; B0->blue = v->rgb[5];
	mem_pal_ab_c = MEM_2_INT(v->rgb, 6);
	mem_pal_id_c = MEM_2_INT(v->rgb, 9);
	update_stuff(mem_img_bpp == 1 ? UPD_PAL : UPD_AB);
}

static void set_csel(csdata_dd *v)
{
	unsigned char *rgb = v->rgb;
	csel_data->center = MEM_2_INT(rgb, 0);
	csel_data->limit = MEM_2_INT(rgb, 3);
	csel_preview = MEM_2_INT(rgb, 6);
/* !!! Disabled for now - later will be opacity */
//	csel_preview_a = v->opac[2];
	csel_data->mode = v->csmode;
	csel_data->range = v->csrange / 100.0;
	csel_data->invert = v->csinv;
}

static void set_grid(csdata_dd *v)
{
	unsigned char *rgb = v->rgb;
	int i;

	for (i = 0; i < GRID_MAX; i++)
	{
		grid_rgb[i] = MEM_2_INT(rgb, 0);
		rgb += 3;
	}
	color_grid = v->cgrid;
	show_tile_grid = v->tgrid;
	/* Keep the View menu check in step */
	if (menu_slots[MENU_TGRID]) cmd_set(menu_slots[MENU_TGRID], show_tile_grid);
	mem_grid_min = v->grid_min;
	tgrid_dx = v->tgrid_dx;
	tgrid_dy = v->tgrid_dy;
}

static void select_colour(colsel_dd *dt, int what)
{
	switch (what)
	{
	case CHOOK_UNVIEW: /* Disable preview */
	case CHOOK_CANCEL: /* Cancel */
		do_allcol(&dt->v0);
		break;
	case CHOOK_SET: /* Set */
		if (!dt->preview) break;
	case CHOOK_PREVIEW: /* Preview */
		do_allcol(&dt->v);
		break;
	case CHOOK_OK: /* OK */
		do_allcol(&dt->v0);
		spot_undo(UNDO_PAL);
		do_allcol(&dt->v);
		break;
	}
}

static void click_colour(colsel_dd *dt, void **wdata, int what, void **where,
	colorlist_ext *xdata)
{
	/* Middle click sets "from" */
	if (xdata->button == 2) cmd_set(dt->fspin, xdata->idx);

	/* Right click sets "to" */
	if (xdata->button == 3) cmd_set(dt->tspin, xdata->idx);
}

static void set_range_spin(colsel_dd *dt, void **wdata, int what, void **where)
{
	cmd_set(origin_slot(where) == dt->fbutton ? dt->fspin : dt->tspin, dt->idx);
}

static void make_cscale(colsel_dd *dt, void **wdata)
{
	int i, n, start, stop, start0, mode;
	unsigned char *c0, *c1, *lc;
	double d;

	run_query(wdata);
	mode = dt->scale;
	start = start0 = dt->n0;
	stop = dt->n1;

	if (mode <= 2) /* RGB/sRGB/HSV */
	{
		if (start > stop) { i = start; start = stop; stop = i; }
		if (stop < start + 2) return;
	}
	else if (stop == start) return; /* Gradient */

	c0 = lc = dt->v.rgb + start * 3;
	c1 = dt->v.rgb + stop * 3;
	d = n = stop - start;

	switch (mode)
	{
	case 0: /* RGB */
	{
		double r0, g0, b0, dr, dg, db;

		dr = ((int)c1[0] - c0[0]) / d;
		r0 = c0[0];
		dg = ((int)c1[1] - c0[1]) / d;
		g0 = c0[1];
		db = ((int)c1[2] - c0[2]) / d;
		b0 = c0[2];

		for (i = 1; i < n; i++)
		{
			lc += 3;
			lc[0] = rint(r0 + dr * i);
			lc[1] = rint(g0 + dg * i);
			lc[2] = rint(b0 + db * i);
		}
		break;
	}
	case 1: /* sRGB */
	{
		double r0, g0, b0, dr, dg, db, rr, gg, bb;

		dr = (gamma256[c1[0]] - (r0 = gamma256[c0[0]])) / d;
		dg = (gamma256[c1[1]] - (g0 = gamma256[c0[1]])) / d;
		db = (gamma256[c1[2]] - (b0 = gamma256[c0[2]])) / d;

		for (i = 1; i < n; i++)
		{
			lc += 3;
			rr = r0 + dr * i;
			lc[0] = UNGAMMA256(rr);
			gg = g0 + dg * i;
			lc[1] = UNGAMMA256(gg);
			bb = b0 + db * i;
			lc[2] = UNGAMMA256(bb);
		}
		break;
	}
	case 2: /* HSV */
	{
		int t;
		double h0, dh, s0, ds, v0, dv, hsv[6], hh, ss, vv;

		rgb2hsv(c0, hsv + 0);
		rgb2hsv(c1, hsv + 3);
		/* Grey has no hue */
		if (hsv[1] == 0.0) hsv[0] = hsv[3];
		if (hsv[4] == 0.0) hsv[3] = hsv[0];

		/* Always go from 1st to 2nd hue in ascending order */
		t = start == start0 ? 0 : 3;
		if (hsv[t] > hsv[t ^ 3]) hsv[t] -= 6.0;

		dh = (hsv[3] - hsv[0]) / d;
		h0 = hsv[0];
		ds = (hsv[4] - hsv[1]) / d;
		s0 = hsv[1];
		dv = (hsv[5] - hsv[2]) / d;
		v0 = hsv[2];

		for (i = 1; i < n; i++)
		{
			vv = v0 + dv * i;
			ss = vv - vv * (s0 + ds * i);
			hh = h0 + dh * i;
			if (hh < 0.0) hh += 6.0;
			t = hh;
			hh = (hh - t) * (vv - ss);
			if (t & 1) { vv -= hh; hh += vv; }
			else hh += ss;
			t >>= 1;
			lc += 3;
			lc[t] = rint(vv);
			lc[(t + 1) % 3] = rint(hh);
			lc[(t + 2) % 3] = rint(ss);
		}
		break;
	}
	default: /* Gradient */
	{
		int j, op, c[NUM_CHANNELS + 3];

		j = start < stop ? 1 : -1;
		for (i = 0; i != n + j; i += j , lc += j * 3)
		{
			op = grad_value(c, 0, i / d);
			/* Zero opacity - empty slot */
			if (!op) lc[0] = lc[1] = lc[2] = 0;
			else
			{
				lc[0] = (c[0] + 128) >> 8;
				lc[1] = (c[1] + 128) >> 8;
				lc[2] = (c[2] + 128) >> 8;
			}
		}
		break;
	}
	}
	color_refresh(dt);
	select_colour(dt, CHOOK_SET);
}

static void select_overlay(colsel_dd *dt, int what)
{
	char txt[64];
	int i, j;

	switch (what)
	{
	case CHOOK_UNVIEW: /* Disable preview */
	case CHOOK_CANCEL: /* Cancel */
		do_allover(&dt->v0);	// Restore original values
		break;
	case CHOOK_SET: /* Set */
		if (!dt->preview) break;
	case CHOOK_PREVIEW: /* Preview */
		do_allover(&dt->v);
		break;
	case CHOOK_OK: /* OK */
		do_allover(&dt->v);
		for (i = 0; i < NUM_CHANNELS; i++)	// Save all settings to ini file
		{
			for (j = 0; j < 4; j++)
			{
				sprintf(txt, "overlay%i%i", i, j);
				inifile_set_gint32(txt, j < 3 ? channel_rgb[i][j] :
					channel_opacity[i]);
			}
		}
		break;
	}
}

static void select_AB(colsel_dd *dt, int what)
{
	int i, *v;

	switch (what)
	{
	case CHOOK_UNVIEW: /* Disable preview */
	case CHOOK_CANCEL: /* Cancel */
		do_AB(&dt->v0);
		break;
	case CHOOK_OK: /* OK */
		do_AB(&dt->v0);
		/* Palette gets modified in indexed mode */
		if (mem_img_bpp == 1) spot_undo(UNDO_PAL);
		for (i = CHN_ALPHA; i < NUM_CHANNELS; i++)
		{
			channel_col_A[i] = dt->v.AB[0][i];
			channel_col_B[i] = dt->v.AB[1][i];
		}
		do_AB(&dt->v);
		break;
	case CHOOK_SET: /* Set */
		if (!dt->preview) break;
	case CHOOK_PREVIEW: /* Preview */
		do_AB(&dt->v);
		break;
	case CHOOK_SELECT: /* Select */
		v = dt->v.AB[dt->idx];
		for (i = CHN_ALPHA; i < NUM_CHANNELS; i++)
			if (i != CHN_SEL) cmd_set(dt->spin_AB[i], v[i]);
		cmd_sensitive(dt->xtbox, dt->idx < 2);
		break;
	}
}

static void AB_spin_moved(colsel_dd *dt, void **wdata, int what, void **where)
{
	int *w = cmd_read(where, dt);
	dt->v.AB[dt->idx][w - dt->v_AB] = *w;
}

static void posterize_AB(colsel_dd *dt, void **wdata)
{
	static const int posm[8] = {0, 0xFF00, 0x5500, 0x2480, 0x1100,
				 0x0840, 0x0410, 0x0204};
	unsigned char *lc = dt->v.rgb;
	int i, pm, ps;

	cmd_read(dt->pspin_AB, dt);
	inifile_set_gint32("posterizeInt", ps = dt->pos_AB);
	if (ps >= 8) return;
	pm = posm[ps]; ps = 8 - ps;

	for (i = 0; i < 6; i++) lc[i] = ((lc[i] >> ps) * pm) >> 8;
	color_refresh(dt);
	select_AB(dt, CHOOK_SET);
}

static void select_csel(colsel_dd *dt, int what)
{
	int old_over = csel_overlay;

	switch (what)
	{
	case CHOOK_CANCEL: /* Cancel */
		set_csel(&dt->v0);
		csel_reset(csel_data);
	case CHOOK_UNVIEW: /* Disable preview */
		csel_overlay = 0;
		if (old_over) update_stuff(UPD_RENDER);
		break;
	case CHOOK_PREVIEW: /* Preview */
		csel_overlay = 1;
	case CHOOK_CHANGE: /* Range/mode/invert controls changed */
		if (!csel_overlay) break; // No preview
	case CHOOK_OK: /* OK */
		set_csel(&dt->v);
		csel_reset(csel_data);
		if (what == CHOOK_OK)
		{
			csel_overlay = 0;
			update_stuff(UPD_RENDER | UPD_MODE);
		}
		else update_stuff(UPD_RENDER);
		break;
	case CHOOK_SET: /* Set */
		set_csel(&dt->v);
		if (dt->idx == 1) /* Limit color changed */
		{
			// This triggers CHOOK_CHANGE which will redraw
			cmd_set(dt->fspin_csel, rint(csel_eval(csel_data->mode,
				csel_data->center, csel_data->limit) * 100));
		}
		else if (csel_overlay)
		{
			/* Center color changed */
			if (!dt->idx) csel_reset(csel_data);
			/* Else, overlay color changed */
			update_stuff(UPD_RENDER);
		}
		break;
	}
}

static void csel_controls_changed(colsel_dd *dt, void **wdata, int what, void **where)
{
	if (cmd_read(where, dt) == &dt->v.csmode)
	{
		set_csel(&dt->v);
		// This triggers CHOOK_CHANGE which will redraw
		cmd_set(dt->fspin_csel, rint(csel_eval(csel_data->mode,
			csel_data->center, csel_data->limit) * 100));
	}
	else select_csel(dt, CHOOK_CHANGE);
}

static void select_grid(colsel_dd *dt, int what)
{
	switch (what)
	{
	case CHOOK_UNVIEW: /* Disable preview */
	case CHOOK_CANCEL: /* Cancel */
		// Restore original values
		set_grid(&dt->v0);
		break;
	case CHOOK_CHANGE: /* Grid controls changed */
	case CHOOK_SET: /* Set */
		if (!dt->preview) return;
	case CHOOK_PREVIEW: /* Preview */
	case CHOOK_OK: /* OK */
		set_grid(&dt->v);
		break;
	default: return;
	}
	update_stuff(UPD_RENDER);
}

static void grid_controls_changed(colsel_dd *dt, void **wdata, int what, void **where)
{
	cmd_read(where, dt);
	select_grid(dt, CHOOK_CHANGE);
}


static void colsel_evt(colsel_dd *dt, void **wdata, int what, void **where)
{
	void *cause;

	if (dt->rflag) return; // skip recursive calls
	cause = cmd_read(where, dt);

	if (cause == &dt->idx)
	{
		colsel_show_idx(dt); // Set selected color
		dt->select(dt, CHOOK_SELECT);
	}
	else if (cause == &dt->color)
	{
		unsigned char *c = dt->v.rgb + dt->idx * 3;
		int col = dt->color[0];
		/* Opacity */
		dt->v.opac[dt->idx] = dt->color[1];
		/* Color */
		c[0] = INT_2_R(col);
		c[1] = INT_2_G(col);
		c[2] = INT_2_B(col);
		cmd_setv(dt->clist, (void *)dt->idx, COLORLIST_RESET_ROW);
		dt->select(dt, CHOOK_SET);
	}
	else if (cause == &dt->preview)
		dt->select(dt, dt->preview ? CHOOK_PREVIEW : CHOOK_UNVIEW);
	else if (what == op_EVT_OK)
	{
		run_query(wdata); // for final updating, and for extra part
		dt->select(dt, CHOOK_OK);
		run_destroy(wdata);
	}
	else if (what == op_EVT_CANCEL)
	{
		dt->select(dt, CHOOK_CANCEL);
		run_destroy(wdata);
	}
}

static int colsel_pick_pixel(colsel_dd *dt, void **wdata, int what, void **where,
	multi_ext *mx)
{
	int pix, *row = mx->rows[0] + 1;

	/* Sanity check */
	if ((mx->ncols != 2) || (mx->nrows != 1) || (mx->fractcol >= 0))
		return (0);

	if ((row[0] < 0) || (row[1] < 0) ||
		(row[0] >= mem_width) || (row[1] >= mem_height))
		pix = mem_background * 0x010101; // Grey outside image
	else pix = get_pixel_RGB(row[0], row[1]);
	cmd_set(origin_slot(where), pix);
	return (1);
}

static char *scales_txt[] = { _("RGB"), _("sRGB"), _("HSV"), _("Gradient") };
static char *AB_txt[] = { "A", "B", _("Highlight"), _("Index"), NULL };
static char *csel_txt[] = { _("Centre"), _("Limit"), _("Preview"), NULL };
static char *csel_modes[] = { _("Sphere"), _("Angle"), _("Cube"), NULL };
static char *grid_txt[GRID_MAX + 1] = { _("Opaque"), _("Border"),
	_("Transparent"), _("Tile "), _("Segment"), NULL };
/* !!! "Tile " has a trailing space to be distinct from "Tile" in "Resize Canvas" */

#if NUM_CHANNELS > CHN_MASK + 1
#error "Not all channels listed in dialog"
#endif

#define WBbase colsel_dd
static void *colsel_code[] = {
	IF(mpflag), WPMOUSE,
	WINDOWpm(name),
	BORDER(SCROLL, 0), BORDER(BUTTON, 4),
	REF(clist),
	IFx(is_pal, 1), // long-list form - for now only palette needs it
		XHBOXS,
		SCROLL(0, 1), // never/auto
		COLORLISTN(cnt, idx, v.rgb, colsel_evt, click_colour),
		XVBOXBS,
	ENDIF(1),
	UNLESSx(is_pal, 1), // short-list form (6 items or less)
		XVBOXBS,
		XHBOXbp(10, 0, 0),
		SCROLL(0, 1), // never/auto
		COLORLIST(cnames, idx, v.rgb, colsel_evt, NULL),
	ENDIF(1),
	TRIGGER, // colorlist SELECT
	REF(csel),
	IF(opflag), TCOLOR(color), // with opacity
	UNLESS(opflag), COLOR(color), // solid colors
	EVENT(CHANGE, colsel_evt), OPNAME("Colour"),
	EVENT(MULTI, colsel_pick_pixel),
	UNLESS(is_pal), WDONE,
	/* Task-specific part */
	BORDER(TABLE, 0),
	IFx(is_pal, 1),
		BORDER(SPIN, 0),
		BORDER(LABEL, 0),
		HBOX,
		MLABEL(_("Scale")),
		REF(fbutton), BUTTON(_("From"), set_range_spin),
		REF(fspin), SPIN(n0, 0, 255),
		BUTTON(_("To"), set_range_spin),
		REF(tspin), SPIN(n1, 0, 255),
		BORDER(OPT, 0),
		XVBOXbp(0, 4, 0),
		OPT(scales_txt, 4, scale),
		EVENT(SCRIPT, make_cscale), OPNAME("Scale"),
		WDONE,
		BUTTON(_("Create"), make_cscale),
		WDONE,
	ENDIF(1),
	IFx(is_AB, 1),
		BORDER(SPINSLIDE, 0),
		BORDER(LABEL, 0),
		REF(xtbox), VBOXr,
		HBOX,
		BUTTON(_("Posterize"), posterize_AB),
		REF(pspin_AB), SPIN(pos_AB, 1, 8),
		EVENT(SCRIPT, posterize_AB),
		WDONE,
		TABLE(2, 2),
		TXLABEL(_("Alpha"), 0, 0),
		REF(spin_AB[CHN_ALPHA]),
		TLSPINSLIDEx(v_AB[CHN_ALPHA], 0, 255, 0, 1),
		EVENT(CHANGE, AB_spin_moved),
		TXLABEL(_("Mask"), 1, 0),
		REF(spin_AB[CHN_MASK]),
		TLSPINSLIDEx(v_AB[CHN_MASK], 0, 255, 1, 1),
		EVENT(CHANGE, AB_spin_moved),
		WDONE,
		WDONE, // VBOXr
	ENDIF(1),
	IFx(is_csel, 1),
		BORDER(SPIN, 0),
		BORDER(LABEL, 0),
		BORDER(RPACK, 0),
		HBOX,
		MLABEL(_("Range")),
		REF(fspin_csel),
		FSPIN(v.csrange, 0, 76500), EVENT(CHANGE, csel_controls_changed),
		CHECK(_("Inverse"), v.csinv), EVENT(CHANGE, csel_controls_changed),
		RPACKe(csel_modes, 0, 1, v.csmode, csel_controls_changed), FLATTEN,
		OPNAME("Mode"),
		WDONE,
	ENDIF(1),
	IFx(is_grid, 1),
		BORDER(SPIN, 0),
		TABLE(6, 2),
		TLCHECK(_("Smart grid"), v.cgrid, 0, 0),
		EVENT(CHANGE, grid_controls_changed),
		TLCHECKl(_("Show tile grid"), v.tgrid, 1, 0, 2),
		EVENT(CHANGE, grid_controls_changed),
		TLLABEL(_("Minimum grid zoom"), 0, 1),
		TLXSPIN(v.grid_min, 2, 12, 1, 1),
		EVENT(CHANGE, grid_controls_changed),
		TLLABEL(_("Tile width"), 2, 1),
		TLXSPIN(v.tgrid_dx, 2, MAX_WIDTH, 3, 1),
		EVENT(CHANGE, grid_controls_changed),
		TLLABEL(_("Tile height"), 4, 1),
		TLXSPIN(v.tgrid_dy, 2, MAX_HEIGHT, 5, 1),
		EVENT(CHANGE, grid_controls_changed),
		WDONE,
	ENDIF(1),
	HBOX, MINWIDTH(260), EEQBOX,
	DEFBORDER(BUTTON),
	CANCELBTN(_("Cancel"), colsel_evt),
	TOGGLE(_("Preview"), preview, colsel_evt),
	OKBTN(_("OK"), colsel_evt),
	WSHOW
};
#undef WBbase

static int colsel_ab_start;	// Row to start on in the A & B editor: 0 = A, 1 = B

/* A free colour chosen with the colour editor: A and B are left as they were */
static colpick_fn pick_fn;
static int pick_which;
static png_color pick_A, pick_B;

static void pick_closed(GtkWidget *w, gpointer data)
{
	colpick_fn fn = pick_fn;
	int rgb = (mem_col_A24.red << 16) | (mem_col_A24.green << 8) | mem_col_A24.blue;

	pick_fn = NULL;
	mem_col_A24 = pick_A;
	mem_col_B24 = pick_B;
	update_stuff(UPD_AB);
	if (fn) fn(rgb, pick_which);
}

void colour_selector(int cs_type)
{
	colsel_dd tdata;
	unsigned char *rgb = tdata.v.rgb;
	int i, j;

	memset(&tdata, 0, sizeof(tdata));
	if (cs_type >= COLSEL_EDIT_ALL)
	{
		tdata.select = select_colour;
		tdata.name = _("Palette Editor");
		tdata.mpflag = TRUE;
		tdata.cnt = mem_cols;
		tdata.idx = cs_type - COLSEL_EDIT_ALL;
		tdata.is_pal = TRUE;

		pal2rgb(rgb, mem_pal, mem_cols, 0);
		// Opacity (unused)
//		memset(tdata.v.opac, 255, mem_cols);
	}
	else if (cs_type == COLSEL_OVERLAYS)
	{
		tdata.select = select_overlay;
		tdata.name = _("Configure Overlays");
		tdata.cnames = channames_ov_;
		tdata.opflag = TRUE;
		tdata.cnt = NUM_CHANNELS - 1; /* No Selection channel in the list */

		for (i = j = 0; i < NUM_CHANNELS; i++)
		{
			if (i == CHN_SEL) continue;
			tdata.v.opac[j++] = channel_opacity[i];
			rgb[0] = channel_rgb[i][0];
			rgb[1] = channel_rgb[i][1];
			rgb[2] = channel_rgb[i][2];
			rgb += 3;
		}
	}
	else if (cs_type == COLSEL_EDIT_AB)
	{
		png_color *A0 = &mem_col_A24, *B0 = &mem_col_B24;

		tdata.select = select_AB;
		tdata.name = _("Colour Editor");
		tdata.cnames = AB_txt;
		tdata.mpflag = TRUE; // at cursor
		tdata.cnt = 4;
		tdata.is_AB = TRUE;
		tdata.idx = colsel_ab_start ? 1 : 0;

		tdata.pos_AB = inifile_get_gint32("posterizeInt", 1);

		if (mem_img_bpp == 1)
			A0 = &mem_pal[mem_col_A] , B0 = &mem_pal[mem_col_B];

		rgb[0] = A0->red; rgb[1] = A0->green; rgb[2] = A0->blue;
		rgb[3] = B0->red; rgb[4] = B0->green; rgb[5] = B0->blue;
		rgb[6] = INT_2_R(mem_pal_ab_c);
		rgb[7] = INT_2_G(mem_pal_ab_c);
		rgb[8] = INT_2_B(mem_pal_ab_c);
		rgb[9] = INT_2_R(mem_pal_id_c);
		rgb[10] = INT_2_G(mem_pal_id_c);
		rgb[11] = INT_2_B(mem_pal_id_c);
		for (i = CHN_ALPHA; i < NUM_CHANNELS; i++)
		{
			tdata.v.AB[0][i] = tdata.v_AB[i] = channel_col_A[i];
			tdata.v.AB[1][i] = channel_col_B[i];
		}
		// Opacity (unused)
//		tdata.v.opac[0] = tdata.v.opac[1] = 255;
	}
	else if (cs_type == COLSEL_EDIT_CSEL)
	{
		if (!csel_data)
		{
			csel_init();
			if (!csel_data) return;
		}

		tdata.select = select_csel;
		tdata.name = _("Colour-Selective Mode");
		tdata.cnames = csel_txt;
		tdata.cnt = 3;
		tdata.is_csel = TRUE;

		tdata.v.csrange = rint(csel_data->range * 100);
		tdata.v.csinv = csel_data->invert;
		tdata.v.csmode = csel_data->mode;

		rgb[0] = INT_2_R(csel_data->center);
		rgb[1] = INT_2_G(csel_data->center);
		rgb[2] = INT_2_B(csel_data->center);
		rgb[3] = INT_2_R(csel_data->limit);
		rgb[4] = INT_2_G(csel_data->limit);
		rgb[5] = INT_2_B(csel_data->limit);
		rgb[6] = INT_2_R(csel_preview);
		rgb[7] = INT_2_G(csel_preview);
		rgb[8] = INT_2_B(csel_preview);
		// Opacity (unused)
//		tdata.v.opac[0] = tdata.v.opac[1] = 255;
//		tdata.v.opac[2] = csel_preview_a;
	}
	else if (cs_type == COLSEL_GRID)
	{
		tdata.select = select_grid;
		tdata.name = _("Configure Grid");
		tdata.cnames = grid_txt;
		tdata.cnt = GRID_MAX;
		tdata.is_grid = TRUE;

		tdata.v.cgrid = color_grid;
		tdata.v.tgrid = show_tile_grid;
		tdata.v.grid_min = mem_grid_min;
		tdata.v.tgrid_dx = tgrid_dx;
		tdata.v.tgrid_dy = tgrid_dy;

		for (i = 0; i < GRID_MAX; i++)
		{
			rgb[0] = INT_2_R(grid_rgb[i]);
			rgb[1] = INT_2_G(grid_rgb[i]);
			rgb[2] = INT_2_B(grid_rgb[i]);
			// Opacity (unused)
//			tdata.v.opac[i] = 255;
			rgb += 3;
		}
	}

	tdata.v0 = tdata.v; // Save original values
	{
		void **wd = run_create_(colsel_code, &tdata, sizeof(tdata), script_cmds);

		if (pick_fn)
		{
			if (wd) g_signal_connect(GET_REAL_WINDOW(wd), "destroy",
				G_CALLBACK(pick_closed), NULL);
			else pick_closed(NULL, NULL);
		}
	}
}

/* Colour editor opened on colour A (0) or B (1): the tool windows use it */
void colour_pick(int rgb, colpick_fn fn, int which)
{
	if (pick_fn || (mem_img_bpp == 1) || !fn) return;
	pick_A = mem_col_A24;
	pick_B = mem_col_B24;
	pick_fn = fn;
	pick_which = which;
	mem_col_A24.red = (rgb >> 16) & 255;
	mem_col_A24.green = (rgb >> 8) & 255;
	mem_col_A24.blue = rgb & 255;
	colour_selector(COLSEL_EDIT_AB);
}

void colour_selector_ab(int which)
{
	colsel_ab_start = which;
	colour_selector(COLSEL_EDIT_AB);
	colsel_ab_start = 0;
}

///	QUANTIZE WINDOW

#define QUAN_EXACT   0
#define QUAN_CURRENT 1
#define QUAN_PNN     2
#define QUAN_WU      3
#define QUAN_MAXMIN  4
#define QUAN_MAX     5

#define DITH_NONE	0
#define DITH_FS		1
#define DITH_STUCKI	2
#define DITH_ORDERED	3
#define DITH_DUMBFS	4
#define DITH_OLDDITHER	5
#define DITH_OLDSCATTER	6
#define DITH_ATKINSON	7
#define DITH_BURKES	8
#define DITH_SIERRALITE	9
#define DITH_MAX	10

typedef struct {
	int pflag;
	int selok; // "Selection only" possible: RGB image and a marquee
	int cols, cols0;
	int err;
	png_color newpal[256];
	char **qtxt;
	void **dith, **colspin, **errspin;
	void **book, **qbook;
} quantize_dd;

/* Quantization & dither settings - persistent */
static int quantize_mode = -1, dither_mode = -1;
static int quantize_tp;
static int quantize_sel; // "Selection only" - not persistent, reset on open
static int dither_cspace = CSPACE_SRGB, dither_dist = DIST_L2, dither_limit;
static int dither_scan = TRUE, dither_8b, dither_sel;
static int dither_pfract[2] = { 100, 85 };

/* "Selection only": reduce the marquee area to a palette of N colours,
 * calculated from that area alone, and write it back as RGB - the image
 * itself stays RGB (an image is either indexed or RGB, never both).
 * Dithering is done here (none / Floyd-Steinberg / Stucki) rather than by
 * mem_dither(), which only works on whole images converted to indexed. */
typedef struct { int dx, dy, w; } dither_kern;

/* Ordered dithering with a 4x4 Bayer matrix: each pixel is shifted by a
 * fixed amount depending only on its position, then takes the nearest colour
 * of the palette. The pattern never moves, so it is stable (see animations).
 * The amplitude follows the palette size: the fewer the colours, the wider
 * the steps to be bridged */
static float bayer_bias(int x, int y, int ncols)
{
	static const unsigned char bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6,
		3, 11, 1, 9, 15, 7, 13, 5 };
	float spread = 153.0f / cbrtf((float)(ncols < 2 ? 2 : ncols));

	if (spread > 110.0f) spread = 110.0f;
	return (((bayer[(y & 3) * 4 + (x & 3)] * 2 + 1 - 16) * spread) / 32.0f);
}

/* RGB image "old" to indexed "dest" with the current palette */
static int dither_bayer(const unsigned char *old, unsigned char *dest, int ncols)
{
	short *cache = malloc(32768 * sizeof(short));
	int x, y, i, c;

	if (!cache) return (1);
	for (i = 0; i < 32768; i++) cache[i] = -1;
	if (ncols < 1) ncols = 1;
	for (y = 0; y < mem_height; y++)
		for (x = 0; x < mem_width; x++)
		{
			size_t j = (size_t)y * mem_width + x;
			int v[3], key;
			float bias = bayer_bias(x, y, ncols);

			for (c = 0; c < 3; c++)
			{
				float f = old[j * 3 + c] + bias;

				v[c] = f < 0 ? 0 : f > 255 ? 255 : (int)(f + 0.5f);
			}
			key = ((v[0] >> 3) << 10) | ((v[1] >> 3) << 5) | (v[2] >> 3);
			if (cache[key] < 0)
			{
				int r = (v[0] & ~7) | 4, g = (v[1] & ~7) | 4, b = (v[2] & ~7) | 4;
				int best = 0, bd = 1 << 30;

				for (i = 0; i < ncols; i++)
				{
					int d = (mem_pal[i].red - r) * (mem_pal[i].red - r) +
						(mem_pal[i].green - g) * (mem_pal[i].green - g) +
						(mem_pal[i].blue - b) * (mem_pal[i].blue - b);

					if (d < bd) { bd = d; best = i; }
				}
				cache[key] = best;
			}
			dest[j] = cache[key];
		}
	free(cache);
	return (0);
}

static void posterize_selection(int mode, int dither, int ncols)
{
	static const dither_kern fs_k[] = {
		{ 1, 0, 7 }, { -1, 1, 3 }, { 0, 1, 5 }, { 1, 1, 1 } };
	static const dither_kern at_k[] = {
		{ 1, 0, 1 }, { 2, 0, 1 }, { -1, 1, 1 }, { 0, 1, 1 }, { 1, 1, 1 },
		{ 0, 2, 1 } };
	static const dither_kern bu_k[] = {
		{ 1, 0, 8 }, { 2, 0, 4 },
		{ -2, 1, 2 }, { -1, 1, 4 }, { 0, 1, 8 }, { 1, 1, 4 }, { 2, 1, 2 } };
	static const dither_kern sl_k[] = {
		{ 1, 0, 2 }, { -1, 1, 1 }, { 0, 1, 1 } };
	static const dither_kern st_k[] = {
		{ 1, 0, 8 }, { 2, 0, 4 },
		{ -2, 1, 2 }, { -1, 1, 4 }, { 0, 1, 8 }, { 1, 1, 4 }, { 2, 1, 2 },
		{ -2, 2, 1 }, { -1, 2, 2 }, { 0, 2, 4 }, { 1, 2, 2 }, { 2, 2, 1 } };
	int rect[4], x, y, k, i, j, rw, rh, x0, y0, nk = 0, div = 1, err = 0;
	int poly = (poly_status == POLY_DONE);
	unsigned char *sub = NULL, *prot = NULL, *out = NULL, *img;
	unsigned char *pmask = NULL, *list = NULL;
	float *acc = NULL;
	png_color pal[256];
	const dither_kern *kern = NULL;

	if (mem_img_bpp != 3) return;
	if (!poly && ((marq_status <= MARQUEE_NONE) ||
		(marq_status >= MARQUEE_PASTE))) return;

	if (poly) // Polygon selection: its bounds clipped to the image
	{
		x0 = poly_min_x < 0 ? 0 : poly_min_x;
		y0 = poly_min_y < 0 ? 0 : poly_min_y;
		rw = (poly_max_x >= mem_width ? mem_width - 1 : poly_max_x) - x0 + 1;
		rh = (poly_max_y >= mem_height ? mem_height - 1 : poly_max_y) - y0 + 1;
	}
	else
	{
		marquee_at(rect);
		x0 = rect[0]; y0 = rect[1];
		rw = rect[2]; rh = rect[3];
		if (x0 < 0) rw += x0 , x0 = 0;
		if (y0 < 0) rh += y0 , y0 = 0;
		if (x0 + rw > mem_width) rw = mem_width - x0;
		if (y0 + rh > mem_height) rh = mem_height - y0;
	}
	if ((rw < 1) || (rh < 1)) return;

	sub = malloc((size_t)rw * rh * 3);
	prot = calloc((size_t)rw * rh, 1);
	out = malloc((size_t)rw * rh * 3);
	if (!sub || !prot || !out) goto fail;
	if (poly)
	{
		pmask = calloc((size_t)rw * rh, 1);
		list = malloc((size_t)rw * rh * 3);
		if (!pmask || !list) goto fail;
		poly_draw(TRUE, pmask, rw);
	}

	for (y = 0; y < rh; y++)
		memcpy(sub + (size_t)y * rw * 3,
			mem_img[CHN_IMAGE] + ((size_t)(y0 + y) * mem_width + x0) * 3,
			rw * 3);

	// Protection must be read before the image changes
	for (y = 0; y < rh; y++)
		for (x = 0; x < rw; x++)
			prot[y * rw + x] = pmask && !pmask[y * rw + x] ? 255 :
				pixel_protected(x0 + x, y0 + y);

	if (ncols < 1) ncols = 1;
	if (ncols > 256) ncols = 256;
	/* The palette comes from the selected pixels only; for a polygon,
	 * they are gathered in a single row */
	if (pmask)
	{
		size_t n = 0;

		for (i = 0; i < rw * rh; i++)
		{
			if (!pmask[i]) continue;
			memcpy(list + n * 3, sub + (size_t)i * 3, 3);
			n++;
		}
		if (!n) goto done; // Nothing inside
		rect[2] = n;
	}
	switch (mode)
	{
	case QUAN_PNN:
		err = pnnquan(pmask ? list : sub, pmask ? rect[2] : rw,
			pmask ? 1 : rh, ncols, pal); break;
	case QUAN_MAXMIN:
		err = maxminquan(pmask ? list : sub, pmask ? rect[2] : rw,
			pmask ? 1 : rh, ncols, pal); break;
	default:
		err = wu_quant(pmask ? list : sub, pmask ? rect[2] : rw,
			pmask ? 1 : rh, ncols, pal); break;
	}
	if (err) goto fail;

	if (dither == DITH_FS) kern = fs_k , nk = 4 , div = 16;
	else if (dither == DITH_STUCKI) kern = st_k , nk = 12 , div = 42;
	else if (dither == DITH_ATKINSON) kern = at_k , nk = 6 , div = 8;
	else if (dither == DITH_BURKES) kern = bu_k , nk = 7 , div = 32;
	else if (dither == DITH_SIERRALITE) kern = sl_k , nk = 3 , div = 4;
	if (kern)
	{
		acc = calloc((size_t)rw * rh * 3, sizeof(float));
		if (!acc) goto fail;
	}

	for (y = 0; y < rh; y++)
	{
		for (x = 0; x < rw; x++)
		{
			size_t o = ((size_t)y * rw + x) * 3;
			float v[3], e[3];
			int best = 0, bd = 0x7FFFFFFF;

			for (k = 0; k < 3; k++)
			{
				v[k] = sub[o + k] + (acc ? acc[o + k] : 0.0f) +
					(dither == DITH_ORDERED ? bayer_bias(x0 + x, y0 + y, ncols) : 0.0f);
				if (v[k] < 0) v[k] = 0;
				if (v[k] > 255) v[k] = 255;
			}
			for (i = 0; i < ncols; i++)
			{
				int dr = (int)(v[0] + 0.5f) - pal[i].red;
				int dg = (int)(v[1] + 0.5f) - pal[i].green;
				int db = (int)(v[2] + 0.5f) - pal[i].blue;
				int d = dr * dr + dg * dg + db * db;
				if (d < bd) bd = d , best = i;
			}
			out[o + 0] = pal[best].red;
			out[o + 1] = pal[best].green;
			out[o + 2] = pal[best].blue;

			if (!acc) continue;
			e[0] = v[0] - pal[best].red;
			e[1] = v[1] - pal[best].green;
			e[2] = v[2] - pal[best].blue;
			for (j = 0; j < nk; j++)
			{
				int xx = x + kern[j].dx, yy = y + kern[j].dy;
				size_t o2;

				if ((xx < 0) || (xx >= rw) || (yy >= rh)) continue;
				o2 = ((size_t)yy * rw + xx) * 3;
				for (k = 0; k < 3; k++)
					acc[o2 + k] += e[k] * kern[j].w / div;
			}
		}
	}
	free(acc);
	acc = NULL;

	// Undo first: it may hand out a new buffer for the image, so only
	// take the image pointer afterwards
	spot_undo(UNDO_COL);
	img = mem_img[CHN_IMAGE];
	for (y = 0; y < rh; y++)
	{
		for (x = 0; x < rw; x++)
		{
			size_t o = ((size_t)y * rw + x) * 3;
			unsigned char *d = img + ((size_t)(y0 + y) * mem_width + x0 + x) * 3;
			int p = prot[y * rw + x];

			for (k = 0; k < 3; k++)
				d[k] = !p ? out[o + k] : p == 255 ? sub[o + k] :
					(sub[o + k] * p + out[o + k] * (255 - p) + 127) / 255;
		}
	}
	mem_undo_prepare();
	update_stuff(UPD_IMG);

done:
	free(sub);
	free(prot);
	free(out);
	free(pmask);
	free(list);
	return;

fail:
	free(sub);
	free(prot);
	free(out);
	free(acc);
	free(pmask);
	free(list);
	if (err < 0 || !err) memory_errors(1);
}

/* Conversion of all visible RGB layers to indexed */

typedef struct {
	int mode, dither, cols, efrac, common, pcols, err;
	png_color pal[256]; // Common palette, or the current one
} qbatch;

static const short qb_fs[16] =
	{ 16,  0, 0, 0, 7, 0,  0, 3, 5, 1, 0,  0, 0, 0, 0, 0 };
static const short qb_stucki[16] =
	{ 42,  0, 0, 0, 8, 4,  2, 4, 8, 4, 2,  1, 2, 4, 2, 1 };
static const short qb_atkinson[16] =
	{ 8,  0, 0, 0, 1, 1,  0, 1, 1, 1, 0,  0, 0, 1, 0, 0 };
static const short qb_burkes[16] =
	{ 32,  0, 0, 0, 8, 4,  2, 4, 8, 4, 2,  0, 0, 0, 0, 0 };
static const short qb_sierralite[16] =
	{ 4,  0, 0, 0, 2, 0,  0, 1, 1, 0, 0,  0, 0, 0, 0, 0 };

static void quantize_layer_core(void *p)
{
	qbatch *c = p;
	png_color newpal[256];
	unsigned char *old_image = mem_img[CHN_IMAGE];
	int i, err = 0, dither = c->dither, new_cols = c->cols, mode = c->mode;
	const short *kern = NULL;

	if (c->common) /* Everything goes to the same palette */
	{
		mem_pal_copy(newpal, c->pal);
		new_cols = c->pcols;
		mode = QUAN_CURRENT;
	}
	else if (mode == QUAN_EXACT)
	{
		new_cols = mem_cols_used(newpal);
		if ((new_cols < 1) || (new_cols > 256)) /* Too many colours */
		{
			mode = QUAN_WU;
			new_cols = c->cols;
		}
	}
	else if (mode == QUAN_CURRENT)
	{
		mem_pal_copy(newpal, c->pal);
		new_cols = c->pcols < c->cols ? c->pcols : c->cols;
	}

	i = undo_next_core(UC_NOCOPY, mem_width, mem_height, 1, CMASK_IMAGE);
	if (i)
	{
		c->err = i;
		return;
	}

	switch (mode)
	{
	case QUAN_EXACT:
		err = mem_convert_indexed(mem_img[CHN_IMAGE], old_image,
			mem_width * mem_height, new_cols, newpal);
		dither = DITH_MAX;
		break;
	case QUAN_PNN:
		err = pnnquan(old_image, mem_width, mem_height, new_cols, newpal);
		break;
	case QUAN_MAXMIN:
		err = maxminquan(old_image, mem_width, mem_height, new_cols, newpal);
		break;
	case QUAN_WU:
		err = wu_quant(old_image, mem_width, mem_height, new_cols, newpal);
		break;
	default: /* Palette is ready */
		break;
	}
	if (err) dither = DITH_MAX;
	else
	{
		memcpy(mem_pal, newpal, new_cols * sizeof(*mem_pal));
		mem_cols = new_cols;
	}

	switch (dither)
	{
	case DITH_NONE:
	case DITH_FS:
	case DITH_STUCKI:
	case DITH_ATKINSON:
	case DITH_BURKES:
	case DITH_SIERRALITE:
		kern = dither == DITH_FS ? qb_fs : dither == DITH_STUCKI ? qb_stucki :
			dither == DITH_ATKINSON ? qb_atkinson :
			dither == DITH_BURKES ? qb_burkes :
			dither == DITH_SIERRALITE ? qb_sierralite : NULL;
		err = mem_dither(old_image, new_cols, (short *)kern,
			dither_cspace, dither_dist, dither_limit, dither_sel,
			dither_scan, dither_8b, c->efrac * 0.01);
		break;
	case DITH_ORDERED:
		err = dither_bayer(old_image, mem_img[CHN_IMAGE], new_cols);
		break;
	case DITH_DUMBFS:
		err = mem_dumb_dither(old_image, mem_img[CHN_IMAGE], mem_pal,
			mem_width, mem_height, new_cols, TRUE);
		break;
	case DITH_OLDDITHER:
		err = mem_quantize(old_image, new_cols, 2);
		break;
	case DITH_OLDSCATTER:
		err = mem_quantize(old_image, new_cols, 3);
		break;
	case DITH_MAX:
		err = err < 0;
		break;
	}
	if (err) c->err = 1;
	mem_col_A = mem_cols > 1 ? 1 : 0;
	mem_col_B = 0;
}

/* Build one palette out of all visible RGB layers; FALSE if impossible */
static int quantize_common_palette(qbatch *c)
{
	enum { MAXPIX = 4000000 };
	unsigned char *buf, *d;
	size_t total = 0, n;
	int i, stride, exact = c->mode == QUAN_EXACT, res = 0;

	layer_copy_from_main(layer_selected); // Bring current layer up to date
	for (i = 0; i <= layers_total; i++)
	{
		image_info *im = &layer_table[i].image->image_;

		if (batch_picks(i, 0) && im->img[CHN_IMAGE] && (im->bpp == 3))
			total += (size_t)im->width * im->height;
	}
	if (!total) return (FALSE);
	stride = exact ? 1 : (int)(total / MAXPIX) + 1;
	/* Each layer is sampled separately, so its share rounds up: count the
	 * samples layer by layer, a global total / stride would be too small */
	for (i = 0 , total = 0; i <= layers_total; i++)
	{
		image_info *im = &layer_table[i].image->image_;

		if (batch_picks(i, 0) && im->img[CHN_IMAGE] && (im->bpp == 3))
			total += ((size_t)im->width * im->height + stride - 1) / stride;
	}
	if (!(buf = malloc(total * 3))) return (FALSE);

	for (i = 0 , d = buf; i <= layers_total; i++)
	{
		image_info *im = &layer_table[i].image->image_;
		size_t j, cnt = (size_t)im->width * im->height;
		unsigned char *s = im->img[CHN_IMAGE];

		if (!batch_picks(i, 0) || !s || (im->bpp != 3)) continue;
		for (j = 0; j < cnt; j += stride , d += 3)
		{
			d[0] = s[j * 3];
			d[1] = s[j * 3 + 1];
			d[2] = s[j * 3 + 2];
		}
	}
	n = (d - buf) / 3;

	switch (c->mode)
	{
	case QUAN_EXACT:
		c->pcols = mem_cols_used_real(buf, n, 1, c->pal);
		res = (c->pcols >= 1) && (c->pcols <= 256);
		break;
	case QUAN_PNN:
		pnnquan(buf, n, 1, c->cols, c->pal);
		res = TRUE;
		c->pcols = c->cols;
		break;
	case QUAN_MAXMIN:
		maxminquan(buf, n, 1, c->cols, c->pal);
		res = TRUE;
		c->pcols = c->cols;
		break;
	default: /* Wu */
		wu_quant(buf, n, 1, c->cols, c->pal);
		res = TRUE;
		c->pcols = c->cols;
		break;
	}
	free(buf);
	return (res);
}

static void quantize_batch(int mode, int dither, int cols, int efrac)
{
	qbatch c;

	memset(&c, 0, sizeof(c));
	c.mode = mode;
	c.dither = mode == QUAN_EXACT ? DITH_NONE : dither;
	c.cols = cols;
	c.efrac = efrac;
	mem_pal_copy(c.pal, mem_pal); // The current palette, for "Use Current"
	c.pcols = mem_cols;
	if (mode == QUAN_CURRENT)
	{
		c.common = TRUE;
		if (cols < c.pcols) c.pcols = cols; // Truncated palette
	}
	else if (!batch_pal)
	{
		if (!quantize_common_palette(&c))
		{
			alert_box(_("Error"), _("Cannot build a common palette: too many colours for an exact conversion."), NULL);
			return;
		}
		c.common = TRUE;
		if (mode == QUAN_EXACT) c.dither = DITH_NONE;
	}
	layers_batch_run(quantize_layer_core, &c, TRUE, BATCH_RGB | BATCH_NOCH | BATCH_QUIET);
	if (c.err) memory_errors(1);
}

static void click_quantize_radio(quantize_dd *dt, void **wdata, int what, void **where)
{
	int vvv[3] = { 1, 1, 256 }, n;

	cmd_read(where, dt);
	n = quantize_mode;
	cmd_set(dt->qbook, (n == QUAN_PNN) || (n == QUAN_WU) ? 2 :
		n == QUAN_CURRENT ? 1 : 0);

	if (n == QUAN_EXACT) vvv[1] = vvv[2] = dt->cols0;
	else if (n == QUAN_CURRENT) vvv[2] = mem_cols;
	cmd_read(dt->colspin, dt);
	vvv[0] = dt->cols; // !!! gets bounded when setting
	cmd_setv(dt->colspin, vvv, SPIN_ALL);

	/* No dither for exact conversion */
	if (!dt->pflag) cmd_sensitive(dt->dith, n != QUAN_EXACT);
}

static void click_quantize_ok(quantize_dd *dt, void **wdata)
{
	int i, dither, new_cols, have_image = !dt->pflag, err = 0;
	int quantize_cols = dt->cols0, efrac = 0, sel_only, batch;
	png_color newpal[256];
	unsigned char *old_image = mem_img[CHN_IMAGE];

	/* Dithering filters */
	/* Floyd-Steinberg dither */
	static short fs_dither[16] =
		{ 16,  0, 0, 0, 7, 0,  0, 3, 5, 1, 0,  0, 0, 0, 0, 0 };
	/* Stucki dither */
	static short s_dither[16] =
		{ 42,  0, 0, 0, 8, 4,  2, 4, 8, 4, 2,  1, 2, 4, 2, 1 };
	/* Atkinson (a quarter of the error is dropped), Burkes, Sierra Lite */
	static short a_dither[16] =
		{ 8,  0, 0, 0, 1, 1,  0, 1, 1, 1, 0,  0, 0, 1, 0, 0 };
	static short b_dither[16] =
		{ 32,  0, 0, 0, 8, 4,  2, 4, 8, 4, 2,  0, 0, 0, 0, 0 };
	static short sl_dither[16] =
		{ 4,  0, 0, 0, 2, 0,  0, 1, 1, 0, 0,  0, 0, 0, 0, 0 };

	run_query(wdata);
	dither = quantize_mode != QUAN_EXACT ? dither_mode : DITH_NONE;
	new_cols = dt->cols;
	sel_only = !dt->pflag && dt->selok && quantize_sel;
	mem_pal_copy(newpal, dt->newpal);
	if (have_image) /* Work on image */
		dither_pfract[dither_sel ? 1 : 0] = efrac = dt->err;

	batch = have_image && !sel_only && batch_all && (layers_total > 0);

	/* !!! No touching dt past this point */
	run_destroy(wdata);

	/* Paranoia */
	if ((quantize_mode >= QUAN_MAX) || (dither >= DITH_MAX)) return;

	/* All visible layers: selection is ignored */
	if (batch)
	{
		quantize_batch(quantize_mode, dither, new_cols, efrac);
		return;
	}

	/* "Selection only": the image stays RGB; "Exact" and "Current
	 * palette" make no sense there, Wu is used instead */
	if (sel_only)
	{
		posterize_selection((quantize_mode == QUAN_PNN) ||
			(quantize_mode == QUAN_MAXMIN) ? quantize_mode : QUAN_WU,
			dither, new_cols);
		return;
	}
	if (!have_image && (quantize_mode == QUAN_CURRENT)) return;

	i = undo_next_core(UC_NOCOPY, mem_width, mem_height,
		have_image ? 1 : mem_img_bpp, have_image ? CMASK_IMAGE : CMASK_NONE);
	if (i)
	{
		memory_errors(i);
		return;
	}

	switch (quantize_mode)
	{
	case QUAN_EXACT: /* Use image colours */
		new_cols = quantize_cols;
		if (have_image) err = mem_convert_indexed(mem_img[CHN_IMAGE],
			old_image, mem_width * mem_height, new_cols, newpal);
		dither = DITH_MAX;
		break;
	default:
	case QUAN_CURRENT: /* Use current palette */
		break;
	case QUAN_PNN: /* PNN quantizer */
		err = pnnquan(old_image, mem_width, mem_height, new_cols, newpal);
		break;
	case QUAN_WU: /* Wu quantizer */
		err = wu_quant(old_image, mem_width, mem_height, new_cols, newpal);
		break;
	case QUAN_MAXMIN: /* Max-Min quantizer */
		err = maxminquan(old_image, mem_width, mem_height, new_cols, newpal);
		break;
	}

	if (err) dither = DITH_MAX;
	else if (quantize_mode != QUAN_CURRENT)
	{
		memcpy(mem_pal, newpal, new_cols * sizeof(*mem_pal));
		mem_cols = new_cols;
	}
	else if (quantize_tp) mem_cols = new_cols; // Truncate palette

	if (!have_image) /* Palette only */
	{
		if (err < 0) memory_errors(1);
		update_stuff(UPD_PAL | CF_MENU);
		return;
	}

	switch (dither)
	{
	case DITH_NONE:
	case DITH_FS:
	case DITH_STUCKI:
	case DITH_ATKINSON:
	case DITH_BURKES:
	case DITH_SIERRALITE:
		err = mem_dither(old_image, new_cols, dither == DITH_NONE ?
			NULL : dither == DITH_FS ? fs_dither :
			dither == DITH_STUCKI ? s_dither :
			dither == DITH_ATKINSON ? a_dither :
			dither == DITH_BURKES ? b_dither : sl_dither,
			dither_cspace, dither_dist, dither_limit, dither_sel,
			dither_scan, dither_8b, efrac * 0.01);
		break;

	case DITH_ORDERED:
		err = dither_bayer(old_image, mem_img[CHN_IMAGE], new_cols);
		break;

	case DITH_DUMBFS:
		err = mem_dumb_dither(old_image, mem_img[CHN_IMAGE],
			mem_pal, mem_width, mem_height, new_cols, TRUE);
		break;
	case DITH_OLDDITHER:
		err = mem_quantize(old_image, new_cols, 2);
		break;
	case DITH_OLDSCATTER:
		err = mem_quantize(old_image, new_cols, 3);
		break;
	case DITH_MAX: /* Stay silent unless a memory error happened */
		err = err < 0;
		break;
	}
	if (err) memory_errors(1);

	/* Image was converted */
	mem_col_A = mem_cols > 1 ? 1 : 0;
	mem_col_B = 0;
	update_stuff(UPD_2IDX);
}

static void choose_selective(quantize_dd *dt, void **wdata, int what, void **where)
{
	int i = dither_sel;

	cmd_read(where, dt);

	/* Selectivity state toggled */
	if ((i = !i) ^ !dither_sel)
	{
		cmd_read(dt->errspin, dt);
		dither_pfract[i ^ 1] = dt->err;
		cmd_set(dt->errspin, dither_pfract[i]);
	}
}

static char *quan_txt[] = { _("Exact Conversion"), _("Use Current Palette"),
	_("PNN Quantize (slow, better quality)"),
	_("Wu Quantize (fast)"),
	_("Max-Min Quantize (best for small palettes and dithering)"), NULL };
static char *dith_txt[] = { _("None"), _("Floyd-Steinberg"), _("Stucki"),
	_("Ordered (Bayer)"),
	_("Floyd-Steinberg (quick)"), _("Dithered (effect)"),
	_("Scattered (effect)"),
	_("Atkinson"), _("Burkes"), _("Sierra Lite"), NULL };
static char *batchpal_txt[] = { _("Common palette"), _("Individual palette"), NULL };
static char *clamp_txt[] = { _("Gamut"), _("Weakly"), _("Strongly") };
static char *err_txt[] = { _("Off"), _("Separate/Sum"), _("Separate/Split"),
	_("Length/Sum"), _("Length/Split"), NULL };
static char *dist_txt[] = { _("Max (L∞)"), _("Sum (L1)"), _("Eucl. (L2)") };

#define WBbase quantize_dd
static void *quantize_code[] = {
	IF(pflag), WINDOWm(_("Create Quantized")),
	UNLESS(pflag), WINDOWm(_("Convert To Indexed")),
	BORDER(RPACK, 0),
	BORDER(LABEL, 0),
	HBOXbp(5, 10, 0), MLABEL(_("Indexed Colours To Use")),
	DEFBORDER(LABEL),
	BORDER(SPIN, 0),
	REF(colspin), XSPIN(cols, 1, 256),
	DEFBORDER(SPIN),
	UNLESS(pflag), BOOKBTN(_("Settings"), book),
	WDONE,
	REF(book), UNLESS(pflag), PLAINBOOK,
	/* Main page - Palette frame */
	FVBOX(_("Palette")),
	RPACKDve(qtxt, 0, quantize_mode, click_quantize_radio), TRIGGER,
	REF(qbook), PLAINBOOKn(3),
	WDONE, // empty page 0
	CHECKv(_("Truncate palette"), quantize_tp), WDONE, // page 1
	CHECKv(_("Diameter based weighting"), quan_sqrt), WDONE, // page 2
	WDONE,
	UNLESSx(pflag, 1),
		IFx(selok, 2),
			CHECKv(_("Selection only (image stays RGB)"), quantize_sel),
		ENDIF(2),
		/* Main page - Dither frame */
		REF(dith),
		FRPACKv(_("Dither"), dith_txt, 0, DITH_MAX / 2, dither_mode),
		WDONE,
		/* Settings page */
		FRPACKv(_("Colour space"), cspnames_, NUM_CSPACES, 1, dither_cspace),
		FRPACKv(_("Difference measure"), dist_txt, 3, 1, dither_dist),
		FRPACKv(_("Reduce colour bleed"), clamp_txt, 3, 1, dither_limit),
		CHECKv(_("Serpentine scan"), dither_scan),
		TABLE2(2),
		REF(errspin), TSPIN(_("Error propagation, %"), err, 0, 100),
		TLABEL(_("Selective error propagation")),
		BORDER(OPT, 0),
		TLOPTve(err_txt, 0, dither_sel, choose_selective, 1, 1),
		WDONE,
		CHECKv(_("Full error precision"), dither_8b),
		WDONE,
	ENDIF(1),
	/* Selected layers */
	IFv(batch_show), CHECKv(_("All visible layers"), batch_all),
	IFv(batch_sel), CHECKv(_("Selected layers"), batch_all),
	IFv(batch_any), FRPACKv(_("Palette of selected layers"), batchpal_txt, 2, 1, batch_pal),
	/* OK / Cancel */
	OKBOX(_("OK"), click_quantize_ok, _("Cancel"), NULL),
	WSHOW
};
#undef WBbase

void pressed_quantize(int palette)
{
	char *qnames[sizeof(quan_txt) / sizeof(quan_txt[0])];
	quantize_dd tdata;

	tdata.pflag = palette;
	tdata.selok = !palette && (mem_img_bpp == 3) &&
		(((marq_status > MARQUEE_NONE) && (marq_status < MARQUEE_PASTE)) ||
		(poly_status == POLY_DONE));
	quantize_sel = FALSE;
	tdata.cols = tdata.cols0 = mem_cols_used(tdata.newpal);
	tdata.qtxt = qnames;

	memcpy(qnames, quan_txt, sizeof(qnames));
	/* No exact transfer if too many colours */
	if (tdata.cols > 256) qnames[QUAN_EXACT] = "";
	if (palette) qnames[QUAN_CURRENT] = "";
	if ((quantize_mode < 0) || !qnames[quantize_mode][0]) // Use default mode
	{
		quantize_mode = palette || (tdata.cols > 256) ? QUAN_WU : QUAN_EXACT;
		if (!palette) dither_mode = -1; // Reset dither too
	}

	if (!palette)
	{
		if (dither_mode < 0) dither_mode = tdata.cols > 256 ?
			DITH_DUMBFS : DITH_NONE;
		tdata.err = dither_pfract[dither_sel ? 1 : 0];
	}

	batch_dialog_begin();
	batch_pal = 0; // Common palette by default
	if (palette || (mem_img_bpp != 3)) batch_show = batch_sel = batch_any = FALSE;
	run_create_(quantize_code, &tdata, sizeof(tdata), script_cmds);
	batch_dialog_end();
}

///	PALETTE TO ANOTHER LAYER

/* Gives the palette of the current layer to another layer, or to all the
 * selected / visible ones: only the palette is copied, the pixels are not
 * touched, and the current layer does not change */
typedef struct {
	png_color pal[256];
	int cols;
} palsrc_t;

typedef struct { char **names; int sel; } palsrc_dd;

static char *palsrc_names[MAX_LAYERS + 2];

static void palsrc_layer_core(void *p)
{
	palsrc_t *c = p;

	/* Same palette already: nothing to do (and nothing to undo) */
	if ((mem_cols == c->cols) &&
		!memcmp(mem_pal, c->pal, c->cols * sizeof(png_color))) return;
	spot_undo(UNDO_PAL);
	mem_pal_copy(mem_pal, c->pal);
	mem_cols = c->cols;
	if (mem_cols > 0)
	{
		if (mem_col_A >= mem_cols) mem_col_A = mem_cols - 1;
		if (mem_col_B >= mem_cols) mem_col_B = mem_cols - 1;
	}
}

static void palsrc_ok(palsrc_dd *dt, void **wdata)
{
	palsrc_t c;
	int sel, batch, cur = layer_selected;

	run_query(wdata);
	sel = dt->sel;
	batch = batch_all && (layers_total > 0);
	run_destroy(wdata);

	/* The palette to give: the one of the current layer */
	memset(&c, 0, sizeof(c));
	mem_pal_copy(c.pal, mem_pal);
	c.cols = mem_cols;
	if (batch)
	{
		layers_batch_run(palsrc_layer_core, &c, TRUE,
			BATCH_NOCH | BATCH_QUIET | BATCH_HIDDEN);
		return;
	}
	if ((sel < 0) || (sel > layers_total) || (sel == cur)) return;

	/* One other layer: bring it to the main memory, then back */
	layer_copy_from_main(cur);
	layer_copy_to_main(sel);
	layer_selected = sel;
	palsrc_layer_core(&c);
	layer_copy_from_main(sel);
	layer_selected = cur;
	layer_copy_to_main(cur);
	update_stuff(UPD_ALL);
}

#define WBbase palsrc_dd
static void *palsrc_code[] = {
	WINDOWm(_("Palette to Another Layer")),
	MLABEL(_("Give the palette of the current layer to:")),
	OPTD(names, sel),
	IFv(batch_show), CHECKv(_("All visible layers"), batch_all),
	IFv(batch_sel), CHECKv(_("Selected layers"), batch_all),
	OKBOX(_("OK"), palsrc_ok, _("Cancel"), NULL),
	WSHOW
};
#undef WBbase

void pressed_pal_from_layer()
{
	palsrc_dd tdata = { palsrc_names, 0 };
	int i;

	if (layers_total < 1)
	{
		alert_box(_("Error"), _("There is only one layer."), NULL);
		return;
	}
	for (i = 0; i <= layers_total; i++)
	{
		g_free(palsrc_names[i]);
		palsrc_names[i] = g_strdup_printf("%d: %s", i, layer_table[i].name);
	}
	palsrc_names[i] = NULL;
	tdata.sel = layer_selected ? 0 : 1; // Another layer than the current one

	batch_dialog_begin();
	run_create_(palsrc_code, &tdata, sizeof(tdata), script_cmds);
	batch_dialog_end();
}

///	GRADIENT WINDOW

#define PPAD_SLOT 11
#define PPAD_XSZ 32
#define PPAD_YSZ 8
#define PPAD_WIDTH (PPAD_XSZ * PPAD_SLOT - 1)
#define PPAD_HEIGHT (PPAD_YSZ * PPAD_SLOT - 1)
#define PPAD_C ((PPAD_SLOT >> 1) - 1)

#define NUM_GTYPES 7
#define NUM_OTYPES 3
#define GP_LIB 32 /* Gradient presets */

typedef struct {
	int pmouse;
	int channel, nchan;
	int len, rep, ofs;
	int type, bound, opac, op0, op1, o0, o1;
	int fix, fx, fy, fang, sfix, sfx, sfy, sfang, slen; // Fixed placement
	void **wlen, **wrep, **wofs, **wfx, **wfy, **wfa; // Sliders
	int elen, erep; // Length and band width as shown
	int lock; // No live update while the fields are being filled in
	int touched; // something was changed in the window
	grad_info osv_grad[NUM_CHANNELS]; // As it was when the window opened
	grad_map osv_map[NUM_CHANNELS + 1];
	grad_store osv_bytes;
	int gtype, grev;
	int otype, orev;
	void **opt, **gbut, **obut, **cbut, **cfix, **group;
	int psel; /* Gradient presets: chosen one (0 = none) */
	void **popt, **psave, **pdel;
	char **ppp, *pp[GP_LIB + 2];
	char pn[GP_LIB][96];
	char **gpp, *gp[NUM_GTYPES + 1];
	grad_info temps[NUM_CHANNELS];
	grad_map tmaps[NUM_CHANNELS + 1];
	grad_store tbytes;
} grad_dd;

typedef struct {
	void **xw; // parent widget-map
	int lock; // prevent nested calls
	int interp, crgb[4], cidx[3];
	int cnt, slot, mode;
	int gsize[3], gxy[2];
	void **ppad;
	void **col, **opt;
	void **spin, **chk;
	void **pspin, **gbar;
	unsigned char *pgrid;
	unsigned char rgb[768];
	unsigned char pad[GRAD_POINTS * 3], mpad[GRAD_POINTS];
} ged_dd;

static void grad_apply(grad_dd *dt);

static void ged_event(ged_dd *dt, void **wdata, int what, void **where)
{
	int slot, *cause;

	if (what == op_EVT_OK)
	{
		grad_dd *gdt = GET_DDATA(dt->xw);
		int idx = (gdt->channel == CHN_IMAGE) && (mem_img_bpp == 3) ? 0 :
			gdt->channel + 1;

		run_query(wdata);
		if (dt->mode > NUM_CHANNELS) /* Opacity */
		{
			memcpy(gdt->tbytes + GRAD_CUSTOM_OPAC(idx), dt->pad,
				GRAD_POINTS);
			memcpy(gdt->tbytes + GRAD_CUSTOM_OMAP(idx), dt->mpad,
				GRAD_POINTS);
			gdt->tmaps[idx].coplen = dt->cnt;
		}
		else /* Gradient */
		{
			memcpy(gdt->tbytes + GRAD_CUSTOM_DATA(idx), dt->pad,
				idx ? GRAD_POINTS : GRAD_POINTS * 3);
			memcpy(gdt->tbytes + GRAD_CUSTOM_DMAP(idx), dt->mpad,
				GRAD_POINTS);
			gdt->tmaps[idx].cvslen = dt->cnt;
		}
		gdt->touched = TRUE;
		grad_apply(gdt); // The image follows at once
		run_destroy(wdata);
		return;
	}

	cause = cmd_read(where, dt);
	if (dt->lock) return;
	dt->lock = TRUE; /* Block circular signal calls */

	slot = dt->slot;
	if (cause == &dt->slot)	/* Select slot */
	{
		if (slot >= dt->cnt) goto done; /* Empty slot */
		if (!dt->mode) /* RGB */
		{
			unsigned char *gp = dt->pad + slot * 3;

			dt->crgb[0] = dt->crgb[2] = MEM_2_INT(gp, 0);
			cmd_setv(dt->col, dt->crgb, COLOR_ALL);
			cmd_set(dt->opt, dt->mpad[slot]);
		}
		else /* Indexed / utility / opacity */
		{
			cmd_set(dt->chk, dt->mpad[slot] == GRAD_TYPE_CONST);
			dt->lock = FALSE;
			cmd_set(dt->spin, dt->pad[slot]);
		}
	}
	else if (cause == &dt->cnt) /* Set length */
		cmd_repaint(dt->gbar);
	else
	{
		int n = *cause;
		if (cause == &dt->interp) /* Select mode */
		{
			if (dt->mode) n = n ? GRAD_TYPE_CONST : GRAD_TYPE_RGB;
			dt->mpad[slot] = n;
		}
		else if (cause == dt->cidx)
		{
			int xy[2];
			xy[0] = (n % PPAD_XSZ) * PPAD_SLOT + PPAD_C;
			xy[1] = (n / PPAD_XSZ) * PPAD_SLOT + PPAD_C;
			cmd_setv(dt->ppad, xy, FCIMAGE_XY);
			if (!dt->mode) /* RGB */
			{
				dt->crgb[0] = MEM_2_INT(dt->rgb, n * 3);
				cmd_setv(dt->col, dt->crgb, COLOR_RGBA);
			}
			else dt->pad[slot] = n; /* Indexed / utility / opacity */
		}

		if (!dt->mode) /* RGB */
		{
			unsigned char *gp = dt->pad + slot * 3;
			int rgb = dt->crgb[0];
			gp[0] = INT_2_R(rgb);
			gp[1] = INT_2_G(rgb);
			gp[2] = INT_2_B(rgb);
		}

		if (dt->cnt <= slot) // Extend as needed
			cmd_set(dt->pspin, dt->cnt = slot + 1);

		cmd_repaint(dt->gbar);
	}
done:	dt->lock = FALSE;
}

static int ged_pkey(ged_dd *dt, void **wdata, int what, void **where,
	key_ext *key)
{
	int x, y;

	if (!arrow_key_(key->key, key->state, &x, &y, 0)) return (FALSE);
	x += dt->gxy[0] / PPAD_SLOT;
	y += dt->gxy[1] / PPAD_SLOT;
	y = y < 0 ? 0 : y >= PPAD_YSZ ? PPAD_YSZ - 1 : y;
	y = y * PPAD_XSZ + x;
	y = y < 0 ? 0 : y > 255 ? 255 : y;
	cmd_set(dt->spin, y);

	return (TRUE);
}

static int ged_pclick(ged_dd *dt, void **wdata, int what, void **where,
	mouse_ext *mouse)
{
	int x, y;

	/* Only single clicks */
	if (mouse->count != 1) return (TRUE);
	x = mouse->x / PPAD_SLOT;
	y = mouse->y / PPAD_SLOT;
	y = y * PPAD_XSZ + x;
	cmd_set(dt->spin, y);

	return (TRUE);
}

static char *interp_txt[] = { _("RGB"), _("sRGB"), _("HSV"), _("Backward HSV"),
	_("Constant") };

#define WBbase ged_dd
static void *ged_code[] = {
	ONTOP(xw), WINDOWm(_("Edit Gradient")),
	XVBOXBS, // !!! Originally the main vbox was that way
	/* Palette pad */
	TALLOC(pgrid, gsize[2]),
	REF(ppad), FCIMAGEP(pgrid, gxy, gsize),
	EVENT(KEY, ged_pkey), EVENT(MOUSE, ged_pclick),
	HSEP,
	/* Editor widgets */
	BORDER(SPINSLIDE, 0),
	REF(spin), IF(mode), SPINSLIDEa(cidx), UNLESS(mode), uSPINa(cidx),
		EVENT(CHANGE, ged_event), OPNAME("Value"),
	UNLESSx(mode, 1), /* RGB */
		REF(col), COLOR(crgb), EVENT(CHANGE, ged_event), OPNAME("Colour"),
		EVENT(MULTI, colsel_pick_pixel),
		EQBOXS, BORDER(OPT, 0),
		REF(opt), XOPTe(interp_txt, 5, interp, ged_event), OPNAME("Type"),
	ENDIF(1),
	IFx(mode, 1), /* Indexed / utility / opacity */
		EQBOXS,
		REF(chk), XCHECK(_("Constant"), interp), EVENT(CHANGE, ged_event),
	ENDIF(1),
	BORDER(LABEL, 0),
	XHBOXS, MLABEL(_("Points:")),
	REF(pspin), SPIN(cnt, 2, GRAD_POINTS), EVENT(CHANGE, ged_event),
	WDONE, WDONE,
	/* Gradient bar */
	uSPIN(slot, 0, GRAD_POINTS - 1), EVENT(CHANGE, ged_event), TRIGGER,
		OPNAME(""),
	REF(gbar), GRADBAR(mode, slot, cnt, GRAD_POINTS, pad, rgb, ged_event),
	OKBOX(_("OK"), ged_event, _("Cancel"), NULL),
	WEND
};
#undef WBbase

static void grad_edit(void **wdata, int opac)
{
	ged_dd tdata, *ddt;
	grad_dd *dt = GET_DDATA(wdata);
	void **dd;
	int idx;

	memset(&tdata, 0, sizeof(tdata));
	tdata.xw = wdata;
	idx = (dt->channel == CHN_IMAGE) && (mem_img_bpp == 3) ? 0 :
		dt->channel + 1;

	/* Copy to temp */
	if (opac)
	{
		memcpy(tdata.pad, dt->tbytes + GRAD_CUSTOM_OPAC(idx), GRAD_POINTS);
		memcpy(tdata.mpad, dt->tbytes + GRAD_CUSTOM_OMAP(idx), GRAD_POINTS);
		tdata.cnt = dt->tmaps[idx].coplen;
		tdata.mode = NUM_CHANNELS + 1;
	}
	else
	{
		memcpy(tdata.pad, dt->tbytes + GRAD_CUSTOM_DATA(idx),
			idx ? GRAD_POINTS : GRAD_POINTS * 3);
		memcpy(tdata.mpad, dt->tbytes + GRAD_CUSTOM_DMAP(idx), GRAD_POINTS);
		tdata.cnt = dt->tmaps[idx].cvslen;
		tdata.mode = idx;
	}
	if (tdata.cnt < 2) tdata.cnt = 2;
	tdata.crgb[1] = tdata.crgb[3] = 255;
	tdata.cidx[2] = tdata.mode <= CHN_IMAGE + 1 ? mem_cols - 1 : 255;

	make_crgb(tdata.rgb, tdata.mode - 1);

	if (!script_cmds)
	{
		tdata.gsize[2] = (tdata.gsize[0] = PPAD_WIDTH) *
			(tdata.gsize[1] = PPAD_HEIGHT) * 3;
		tdata.gxy[0] = tdata.gxy[1] = PPAD_C;
	}

	dd = run_create_(ged_code, &tdata, sizeof(tdata), script_cmds);
	if (!script_cmds)
	{
		ddt = GET_DDATA(dd);
		render_color_grid(ddt->pgrid, PPAD_WIDTH, PPAD_HEIGHT,
			PPAD_SLOT, ddt->rgb);
	}

	cmd_showhide(dd, TRUE);
}

static const char gtmap[NUM_GTYPES * 2] = { GRAD_TYPE_RGB, 1, GRAD_TYPE_RGB, 2,
	GRAD_TYPE_SRGB, 2, GRAD_TYPE_HSV, 2, GRAD_TYPE_BK_HSV, 2,
	GRAD_TYPE_CONST, 3, GRAD_TYPE_CUSTOM, 3 };

/* The fixed placement is on by default, until the user switches it off
 * (per channel, for this session) */
static char grad_nofix[NUM_CHANNELS];

static void store_channel_gradient(grad_dd *dt)
{
	int channel = dt->channel;
	grad_info *grad = dt->temps + channel;
	grad_map *gmap = dt->tmaps + channel + 1;

	if ((channel == CHN_IMAGE) && (mem_img_bpp == 3)) gmap = dt->tmaps;

	grad->gmode = dt->type + GRAD_MODE_LINEAR;
	grad->rmode = dt->bound;
	grad->ofs = dt->ofs;

	gmap->gtype = gtmap[2 * dt->gtype];
	gmap->grev = dt->grev;
	/* Fixed placement (start point, angle, length): only when changed, so that
	 * a placement made with the handles is not rounded for nothing */
	if ((dt->fix != dt->sfix) || (dt->fix && ((dt->fx != dt->sfx) ||
		(dt->fy != dt->sfy) || (dt->fang != dt->sfang) ||
		(dt->len != dt->slen))))
	{
		if (dt->fix)
		{
			double L = dt->len, a = dt->fang * (3.14159265358979 / 180.0);
			int angular = (grad->gmode == GRAD_MODE_ANGULAR) ||
				(grad->gmode == GRAD_MODE_CONICAL);

			if (angular) L = 100.0; /* Only the direction counts */
			else if (L <= 0.0)
			{
				L = hypot(grad->xy[2] - grad->xy[0], grad->xy[3] - grad->xy[1]);
				if (L < 1.0) L = 100.0;
			}
			grad->xy[0] = dt->fx;
			grad->xy[1] = dt->fy;
			grad->xy[2] = dt->fx + (int)floor(L * cos(a) + 0.5);
			grad->xy[3] = dt->fy + (int)floor(L * sin(a) + 0.5);
			grad->status = GRAD_DONE;
		}
		else grad->status = GRAD_NONE;
		dt->sfix = dt->fix;
		dt->sfx = dt->fx;
		dt->sfy = dt->fy;
		dt->sfang = dt->fang;
		dt->slen = dt->len;
	}
	grad_nofix[channel] = !dt->fix;
	/* Length and band width: the automatic ones (0) are kept when not
	 * touched, except for a gradient following the stroke, which needs a
	 * real length to exist at all */
	if ((grad->status == GRAD_NONE) || (dt->len != dt->elen))
		grad->len = dt->len;
	if (dt->rep != dt->erep) grad->rep = dt->rep;
	dt->elen = dt->len;
	dt->erep = dt->rep;
	/* Opacity: start and end values. Left alone when not changed, so that a
	 * gradient never touched keeps following the tool opacity */
	if ((dt->op0 != dt->o0) || (dt->op1 != dt->o1))
	{
		int idx = gmap - dt->tmaps;
		unsigned char *op = dt->tbytes + GRAD_CUSTOM_OPAC(idx);
		unsigned char *om = dt->tbytes + GRAD_CUSTOM_OMAP(idx);

		op[0] = dt->op0;
		op[1] = dt->op1;
		om[0] = GRAD_TYPE_RGB;
		gmap->coplen = 2;
		gmap->otype = GRAD_TYPE_CUSTOM;
		gmap->orev = 0;
		dt->o0 = dt->op0;
		dt->o1 = dt->op1;
	}
}

static char *gradtypes_txt[NUM_GTYPES];
static void grad_grey(grad_dd *dt);

/* The length the gradient really has (as in grad_update), or a sensible one
 * when there is none yet, so that the window never shows empty fields */
static int grad_eff_len(grad_info *g)
{
	double len = g->len;

	if (g->status == GRAD_NONE)
	{
		if (!len) len = g->rep + g->ofs;
	}
	else if (!len)
	{
		double dx = g->xy[2] - g->xy[0], dy = g->xy[3] - g->xy[1];

		len = g->gmode == GRAD_MODE_ANGULAR ? 360.0 :
			g->gmode == GRAD_MODE_CONICAL ? 180.0 : sqrt(dx * dx + dy * dy);
	}
	if (len < 1.0)
	{
		len = (g->gmode == GRAD_MODE_ANGULAR) ? 360.0 :
			(g->gmode == GRAD_MODE_CONICAL) ? 180.0 :
			(mem_width < mem_height ? mem_width : mem_height) / 2;
		if (len < 50.0) len = 50.0;
	}
	return ((int)(len + 0.5));
}

static void show_channel_gradient(grad_dd *dt, void **wdata)
{
	int channel = dt->channel;
	grad_info *grad = dt->temps + channel;
	grad_map *gmap;
	int i, j, k, idx = channel + 1, bpp = BPP(channel);

	if (bpp == 3) --idx;
	gmap = dt->tmaps + idx;

	/* Reconfigure gradient selector */
	dt->gpp = dt->gp;
	i = bpp == 1 ? 1 : 2;
	for (k = -1 , j = 0; j < NUM_GTYPES; j++)
	{
		dt->gp[j] = ""; // hide
		if (!(gtmap[j * 2 + 1] & i)) continue;
		dt->gp[j] = gradtypes_txt[j]; // show
		if ((gtmap[j * 2] == gmap->gtype) || (k < 0)) k = j; // select
	}
	dt->gtype = k;

	/* Opacity gradient */
	{
		unsigned char *op = dt->tbytes + GRAD_CUSTOM_OPAC(idx);

		if ((gmap->otype == GRAD_TYPE_CUSTOM) && (gmap->coplen > 1))
		{
			dt->op0 = op[0];
			dt->op1 = op[gmap->coplen - 1];
		}
		/* Values are relative to the tool opacity: 255 = the tool opacity */
		else if (gmap->otype == GRAD_TYPE_CONST)
			dt->op0 = dt->op1 = 255;
		else
		{
			dt->op0 = 255;
			dt->op1 = 0;
		}
		if (gmap->orev)
		{
			int t = dt->op0;
			dt->op0 = dt->op1;
			dt->op1 = t;
		}
		dt->o0 = dt->op0;
		dt->o1 = dt->op1;
	}

	/* Parameters */
	dt->len = grad_eff_len(grad);
	dt->ofs = grad->ofs;
	dt->rep = grad->rep > 0 ? grad->rep : dt->len - dt->ofs;
	if (dt->rep < 1) dt->rep = 1;
	dt->elen = dt->len;
	dt->erep = dt->rep;
	dt->type = grad->gmode - GRAD_MODE_LINEAR;
	dt->bound = grad->rmode;
	dt->grev = gmap->grev;
	dt->orev = gmap->orev;

	/* Placement: shown as start point and angle */
	dt->fix = (grad->status == GRAD_DONE) || !grad_nofix[channel];
	if (grad->xy[0] | grad->xy[1] | grad->xy[2] | grad->xy[3])
	{
		dt->fx = grad->xy[0];
		dt->fy = grad->xy[1];
		dt->fang = ((int)(atan360(grad->xy[2] - grad->xy[0],
			grad->xy[3] - grad->xy[1]) + 0.5)) % 360;
	}
	else
	{
		dt->fx = mem_width / 2;
		dt->fy = mem_height / 2;
		dt->fang = 0;
	}
	dt->sfix = grad->status == GRAD_DONE; /* What really is */
	dt->sfx = dt->fx;
	dt->sfy = dt->fy;
	dt->sfang = dt->fang;
	dt->slen = dt->len;

	/* Display all that */
	dt->lock = TRUE;
	cmd_reset(dt->group, dt);
	grad_grey(dt);
	dt->lock = FALSE;
}

/* Position, angle: only meaningful with a fixed placement */
static void grad_grey(grad_dd *dt)
{
	cmd_sensitive(dt->wfx, dt->fix);
	cmd_sensitive(dt->wfy, dt->fix);
	cmd_sensitive(dt->wfa, dt->fix);
}


/* The slider of a spin-slider gets its own, more sensible, range, while the
 * spin button keeps the full one: typing 50000 works, the slider just stops
 * at its end */
static void ss_slider_cb(GtkAdjustment *a, gpointer sp)
{
	double v = gtk_adjustment_get_value(a), c = gtk_adjustment_get_value(sp);
	double lo = gtk_adjustment_get_lower(a), hi = gtk_adjustment_get_upper(a);

	c = c < lo ? lo : c > hi ? hi : c;
	if (v != c) gtk_adjustment_set_value(sp, v);
}

static void ss_spin_cb(GtkAdjustment *sp, gpointer a)
{
	gtk_adjustment_set_value(a, gtk_adjustment_get_value(sp)); // Clamps
}

static void ss_range(void **slot, int lo, int hi, char *tip)
{
	GtkWidget *spin, *box, *slider = NULL;
	GtkAdjustment *sp, *a;
	GList *l, *n;

	if (!slot || !slot[0]) return;
	spin = GTK_WIDGET(slot[0]);
	if (tip) gtk_widget_set_tooltip_text(spin, tip);
	if (!(box = gtk_widget_get_parent(spin)) || !GTK_IS_BOX(box)) return;
	l = gtk_container_get_children(GTK_CONTAINER(box));
	for (n = l; n; n = n->next)
		if (GTK_IS_RANGE(n->data)) slider = n->data;
	g_list_free(l);
	if (!slider) return;
	sp = gtk_spin_button_get_adjustment(GTK_SPIN_BUTTON(spin));
	a = gtk_adjustment_new(0, lo, hi, 1, 10, 0);
	gtk_range_set_adjustment(GTK_RANGE(slider), a);
	gtk_adjustment_set_value(a, gtk_adjustment_get_value(sp));
	g_signal_connect_object(a, "value-changed", G_CALLBACK(ss_slider_cb), sp, 0);
	g_signal_connect_object(sp, "value-changed", G_CALLBACK(ss_spin_cb), a, 0);
}

/* Sliders for an image of this size (2 to a few thousand pixels): lengths up
 * to the diagonal, at least 360 for the angular gradients (degrees) */
static void grad_sliders(grad_dd *dt)
{
	int smax = (int)ceil(sqrt((double)mem_width * mem_width +
		(double)mem_height * mem_height));

	if (smax < 360) smax = 360;
	ss_range(dt->wlen, 0, smax, _("Length of the gradient (degrees for the angular shapes)"));
	ss_range(dt->wrep, 0, smax, _("Width of a band that repeats, when the fill repeats or mirrors"));
	ss_range(dt->wofs, -smax, smax, _("Length of plain colour A before the gradient starts"));
	ss_range(dt->wfx, 0, mem_width > 1 ? mem_width - 1 : 1, NULL);
	ss_range(dt->wfy, 0, mem_height > 1 ? mem_height - 1 : 1, NULL);
}

/* The window's gradient becomes the real one (grad_live: seen over the image) */
static void grad_publish(void)
{
	int i;

	for (i = 0; i < NUM_CHANNELS; i++) grad_update(gradient + i);
	for (i = 0; i <= NUM_CHANNELS; i++)
		gmap_setup(graddata + i, gradbytes, i);
	update_stuff(UPD_GRAD);
}

static int grad_win_open; // Gradient window is displayed

/* No fixed position: to show something anyway, the gradient is placed in
 * the middle of the image - for the display only, nothing is stored */
static void grad_preview_place(grad_info *g)
{
	int len = (int)(grad_eff_len(g) + 0.5), cx = mem_width / 2, cy = mem_height / 2;

	if (len < 1) len = 1;
	g->status = GRAD_DONE;
	g->xy[0] = g->gmode == GRAD_MODE_LINEAR ? cx - len / 2 : cx;
	g->xy[1] = cy;
	g->xy[2] = g->xy[0] + len;
	g->xy[3] = cy;
	grad_pvw = TRUE;
}

static void grad_apply(grad_dd *dt)
{
	/* Over the image only while the Gradient mode button is down */
	grad_live = grad_win_open && mem_gradient;
	store_channel_gradient(dt);
	memcpy(gradient, dt->temps, sizeof(dt->temps));
	memcpy(graddata, dt->tmaps, sizeof(dt->tmaps));
	memcpy(gradbytes, dt->tbytes, sizeof(dt->tbytes));
	grad_pvw = FALSE;
	if (grad_live && (gradient[mem_channel].status == GRAD_NONE))
		grad_preview_place(gradient + mem_channel);
	grad_publish();
}

/* Any change in the window: the image follows */
static void grad_live_evt(grad_dd *dt, void **wdata, int what, void **where)
{
	if (dt->lock) return;
	dt->touched = TRUE;
	run_query(wdata);
	grad_grey(dt);
	grad_apply(dt);
}

static void grad_colours(grad_dd *dt, void **wdata, int what, void **where)
{
	colour_selector(COLSEL_EDIT_AB);
}

static void grad_evt(grad_dd *dt, void **wdata, int what, void **where)
{
	run_query(wdata);
	if (what == op_EVT_SELECT) // channel
	{
		/* If same channel, it means doing a reset */
		if (dt->nchan != dt->channel) store_channel_gradient(dt);
		dt->channel = dt->nchan;
		show_channel_gradient(dt, wdata);
		return;
	}
	if (what == op_EVT_CANCEL) // Back to what it was
	{
		memcpy(gradient, dt->osv_grad, sizeof(dt->osv_grad));
		memcpy(graddata, dt->osv_map, sizeof(dt->osv_map));
		memcpy(gradbytes, dt->osv_bytes, sizeof(dt->osv_bytes));
		grad_live = grad_win_open = FALSE;
		grad_pvw = FALSE;
		grad_publish();
		update_stuff(UPD_GMODE); // Wipe the line/preview from the image
		run_destroy(wdata);
		return;
	}
	if (what == op_EVT_OK) grad_win_open = FALSE; // Real placement only
	where = origin_slot(where); // button
	if ((where == dt->gbut) || (where == dt->obut))
		dt->touched = TRUE , grad_edit(wdata, where == dt->obut); // value / opacity
	else grad_apply(dt); // OK
	if (what == op_EVT_OK)
	{
		grad_live = grad_win_open = FALSE;
		grad_publish();
		update_stuff(UPD_GMODE); // Wipe the line/preview from the image
		run_destroy(wdata);
	}
}

static char *gtypes_txt[] = {_("Linear"), _("Bilinear"), _("Radial"),
	_("Square"), _("Angular"), _("Conical")};
static char *rtypes_txt[] = {_("None"), _("Level "), _("Repeat"), _("Mirror")};
static char *gradtypes_txt[NUM_GTYPES] = {_("A to B"), _("A to B (RGB)"),
	_("A to B (sRGB)"), _("A to B (HSV)"), _("A to B (backward HSV)"),
	_("A only"), _("Custom")};


/* Gradient presets: kept in the settings file as text (numbers, then the
 * custom colours in hexadecimal). The colours A and B are not part of them */
static char gpre[GP_LIB][2300];
static int gpre_n, gpre_loaded;

static void gpre_load(void)
{
	char key[32];
	int i;

	if (gpre_loaded) return;
	gpre_loaded = TRUE;
	for (i = gpre_n = 0; i < GP_LIB; i++)
	{
		const char *s;

		sprintf(key, "gradPreset%d", i);
		s = inifile_get(key, "");
		if (!s || !s[0] || (strlen(s) >= sizeof(gpre[0]))) break;
		strcpy(gpre[gpre_n++], s);
	}
}

static void gpre_store(void)
{
	char key[32];
	int i;

	for (i = 0; i < GP_LIB; i++)
	{
		sprintf(key, "gradPreset%d", i);
		inifile_set(key, i < gpre_n ? gpre[i] : "");
	}
}

/* Index of the colours' data of a channel in the gradient storage */
static int gpre_idx(grad_dd *dt)
{
	int idx = dt->channel + 1;

	if (BPP(dt->channel) == 3) --idx;
	return (idx);
}

/* The window's current settings as text */
static void gpre_make(grad_dd *dt, char *out)
{
	int idx = gpre_idx(dt), gtv = gtmap[2 * dt->gtype], clen = 0, bp = idx ? 1 : 3;
	int i, fx = 0, fy = 0, fa = 0;
	char *p;

	if (gtv == GRAD_TYPE_CUSTOM)
	{
		clen = dt->tmaps[idx].cvslen;
		if (clen < 0) clen = 0;
		if (clen > GRAD_POINTS) clen = GRAD_POINTS;
	}
	if (dt->fix) fx = dt->fx , fy = dt->fy , fa = dt->fang;
	p = out + sprintf(out, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d ",
		dt->type, dt->bound, sb_dist, dt->len, dt->ofs, dt->rep, dt->fix,
		fx, fy, fa, dt->grev, dt->op0, dt->op1, gtv, clen, bp);
	for (i = 0; i < clen * bp; i++)
		p += sprintf(p, "%02x", dt->tbytes[GRAD_CUSTOM_DATA(idx) + i]);
	for (i = 0; i < clen; i++)
		p += sprintf(p, "%02x", dt->tbytes[GRAD_CUSTOM_DMAP(idx) + i]);
	*p = '\0';
}

/* A short name for the list */
static void gpre_name(const char *s, char *out, int n)
{
	int v[16], used = 0;

	memset(v, 0, sizeof(v));
	if (sscanf(s, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d%n",
		v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7, v + 8, v + 9,
		v + 10, v + 11, v + 12, v + 13, v + 14, v + 15, &used) < 16)
	{
		snprintf(out, 96, "%d. ?", n + 1);
		return;
	}
	snprintf(out, 96, "%d. %s, %s, %d%s", n + 1,
		gettext(gtypes_txt[v[0] < 0 || v[0] > 5 ? 0 : v[0]]),
		gettext(rtypes_txt[v[1] < 0 || v[1] > 3 ? 0 : v[1]]), v[3],
		v[6] ? ", +" : "");
}

/* Fill the drop-down list */
static void gpre_list(grad_dd *dt)
{
	int i;

	gpre_load();
	dt->ppp = dt->pp;
	dt->pp[0] = _("Presets");
	for (i = 0; i < GP_LIB; i++)
	{
		if (i < gpre_n)
		{
			gpre_name(gpre[i], dt->pn[i], i);
			dt->pp[i + 1] = dt->pn[i];
		}
		else dt->pp[i + 1] = "";
	}
	dt->pp[GP_LIB + 1] = NULL;
}

static void gpre_apply(grad_dd *dt, void **wdata, const char *s)
{
	int v[16], used = 0, idx = gpre_idx(dt), bpp = BPP(dt->channel), i, j, k;
	const char *h;

	if (sscanf(s, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d%n",
		v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7, v + 8, v + 9,
		v + 10, v + 11, v + 12, v + 13, v + 14, v + 15, &used) < 16) return;
	if ((v[0] < 0) || (v[0] > 5) || (v[1] < 0) || (v[1] > 3) ||
		(v[2] < 0) || (v[2] > 2)) return;

	dt->type = v[0];
	dt->bound = v[1];
	sb_dist = v[2];
	dt->len = v[3] < 0 ? 0 : v[3];
	dt->ofs = v[4];
	dt->rep = v[5] < 1 ? 1 : v[5];
	dt->fix = !!v[6];
	if (dt->fix) /* Without fixed position, the current one stays */
	{
		dt->fx = v[7];
		dt->fy = v[8];
		dt->fang = ((v[9] % 360) + 360) % 360;
	}
	dt->grev = !!v[10];
	dt->op0 = v[11] < 0 ? 0 : v[11] > 255 ? 255 : v[11];
	dt->op1 = v[12] < 0 ? 0 : v[12] > 255 ? 255 : v[12];

	/* Colours: custom data only if they fit this channel */
	i = v[13];
	h = s + used;
	if (i == GRAD_TYPE_CUSTOM)
	{
		int clen = v[14], bp = v[15], ok = (bp == (idx ? 1 : 3)) &&
			(clen > 0) && (clen <= GRAD_POINTS) &&
			(strlen(h) >= (size_t)(1 + (clen * bp + clen) * 2));
		if (ok)
		{
			unsigned char *d = dt->tbytes + GRAD_CUSTOM_DATA(idx),
				*m = dt->tbytes + GRAD_CUSTOM_DMAP(idx);

			h++; /* The space */
			for (j = 0; j < clen * bp; j++ , h += 2)
			{
				char t[3] = { h[0], h[1], 0 };
				d[j] = strtoul(t, NULL, 16);
			}
			for (j = 0; j < clen; j++ , h += 2)
			{
				char t[3] = { h[0], h[1], 0 };
				m[j] = strtoul(t, NULL, 16);
			}
			dt->tmaps[idx].cvslen = clen;
		}
		else i = GRAD_TYPE_RGB;
	}
	/* Select it in the list of this channel's gradient types */
	k = -1;
	for (j = 0; j < NUM_GTYPES; j++)
	{
		if (!(gtmap[j * 2 + 1] & (bpp == 1 ? 1 : 2))) continue;
		if ((gtmap[j * 2] == i) || (k < 0)) k = j;
		if (gtmap[j * 2] == i) break;
	}
	if (k >= 0) dt->gtype = k;

	dt->lock = TRUE;
	cmd_reset(dt->group, dt);
	grad_grey(dt);
	dt->lock = FALSE;
	dt->touched = TRUE;
	grad_apply(dt);
}

static void grad_pre_evt(grad_dd *dt, void **wdata, int what, void **where)
{
	if (dt->lock) return;
	run_query(wdata);
	where = origin_slot(where);
	if (where == dt->psave)
	{
		char buf[2300];
		int i;

		gpre_make(dt, buf);
		for (i = 0; i < gpre_n; i++) /* Already there */
			if (!strcmp(gpre[i], buf)) break;
		if (i >= gpre_n)
		{
			if (gpre_n >= GP_LIB)
			{
				alert_box(_("Error"), _("The list of presets is full."), NULL);
				return;
			}
			strcpy(gpre[gpre_n++], buf);
			gpre_store();
		}
		dt->psel = i + 1;
	}
	else if (where == dt->pdel)
	{
		int i = dt->psel - 1;

		if ((i < 0) || (i >= gpre_n))
		{
			alert_box(_("Error"), _("Choose a preset first."), NULL);
			return;
		}
		for (; i < gpre_n - 1; i++) strcpy(gpre[i], gpre[i + 1]);
		gpre_n--;
		gpre_store();
		dt->psel = 0;
	}
	else /* A preset is chosen */
	{
		if ((dt->psel > 0) && (dt->psel <= gpre_n))
			gpre_apply(dt, wdata, gpre[dt->psel - 1]);
		return;
	}
	gpre_list(dt);
	dt->lock = TRUE;
	cmd_reset(dt->popt, dt);
	dt->lock = FALSE;
}

#define WBbase grad_dd
static void *grad_code[] = {
	IF(pmouse), WPMOUSE, WINDOWm(_("Configure Gradient")),
	/* Channel box */
	BORDER(RPACK, 0),
	FRPACKe(_("Channel"), channames_nosel_, NUM_CHANNELS, 1, nchan, grad_evt),
	TRIGGER,
	REF(group), GROUPR,
	/* Shape, fill, distance */
	TABLE(6, 1),
	TLLABEL(_("Gradient shape"), 0, 0), TLOPTle(gtypes_txt, 6, type, grad_live_evt, 1, 0, 1),
	TLLABEL(_("Gradient fill"), 2, 0), TLOPTle(rtypes_txt, 4, bound, grad_live_evt, 3, 0, 1),
	TLLABEL(_("Distance type"), 4, 0), TLOPTvle(dist_txt, 3, sb_dist, grad_live_evt, 5, 0, 1),
	WDONE,
	HSEP,
	/* One grid for everything with a slider: same widths everywhere */
	TABLE(4, 5),
	TLLABEL(_("Gradient length"), 0, 0),
		MINWIDTH(260), REF(wlen), TLSPINSLIDExl(len, 0, MAX_GRAD, 1, 0, 1), EVENT(CHANGE, grad_live_evt), UNNAME,
	TLLABEL(_("Angle"), 2, 0),
		MINWIDTH(260), REF(wfa), TLSPINSLIDExl(fang, 0, 359, 3, 0, 1), EVENT(CHANGE, grad_live_evt), UNNAME,
	TLLABEL(_("Gradient flat zone"), 0, 1),
		MINWIDTH(260), REF(wofs), TLSPINSLIDExl(ofs, -MAX_GRAD, MAX_GRAD, 1, 1, 1), EVENT(CHANGE, grad_live_evt), UNNAME,
	TLLABEL(_("Gradient band width"), 2, 1),
		MINWIDTH(260), REF(wrep), TLSPINSLIDExl(rep, 0, MAX_GRAD, 3, 1, 1), EVENT(CHANGE, grad_live_evt), UNNAME,
	REF(cfix), TLCHECKl(_("Fixed position"), fix, 0, 2, 2), EVENT(CHANGE, grad_live_evt),
	TLLABEL(_("X"), 0, 3),
		MINWIDTH(260), REF(wfx), TLSPINSLIDExl(fx, 0, MAX_GRAD, 1, 3, 1), EVENT(CHANGE, grad_live_evt), UNNAME,
	TLLABEL(_("Y"), 2, 3),
		MINWIDTH(260), REF(wfy), TLSPINSLIDExl(fy, 0, MAX_GRAD, 3, 3, 1), EVENT(CHANGE, grad_live_evt), UNNAME,
	TLLABEL(_("Opacity start"), 0, 4),
		MINWIDTH(260), TLSPINSLIDExl(op0, 0, 255, 1, 4, 1), EVENT(CHANGE, grad_live_evt), UNNAME,
	TLLABEL(_("Opacity end"), 2, 4),
		MINWIDTH(260), TLSPINSLIDExl(op1, 0, 255, 3, 4, 1), EVENT(CHANGE, grad_live_evt), UNNAME,
	WDONE,
	HSEP,
	/* Colours */
	BORDER(OPT, 0),
	HBOXbp(5, 5, 0),
	MLABEL(_("Gradient colours")),
	REF(opt), OPTDe(gpp, gtype, grad_live_evt),
	GROUPN,
	CHECK(_("Reverse"), grev), EVENT(CHANGE, grad_live_evt),
	REF(gbut), BUTTONs(_("Adapt"), grad_evt),
	GROUP0,
	REF(cbut), BUTTONs(_("Colours"), grad_colours), // A/B selector, without leaving
	WDONE,
	HSEP,
	/* Presets */
	BORDER(OPT, 0),
	HBOXbp(5, 5, 0),
	MLABEL(_("Presets")),
	REF(popt), OPTDe(ppp, psel, grad_pre_evt),
	REF(psave), BUTTONs(_("Save"), grad_pre_evt),
	REF(pdel), BUTTONs(_("Delete"), grad_pre_evt),
	WDONE,
	HSEP,
	/* Cancel / Apply / OK */
	OKBOX(_("OK"), grad_evt, _("Cancel"), grad_evt),
	WSHOW
};
#undef WBbase

extern void patterns_all_off(void);	// toolbar.c

extern void mode_pure_opacity(void);	// toolbar.c

void gradient_setup(int mode)
{
	grad_dd tdata;
	void **wdata;

	mode_pure_opacity(); // The settings start from the pure mode
	/* Setting up the gradient means using it: press the mode button, and
	 * set the patterns aside, which would prevent it from acting */
	if (!mem_gradient) mode_change(SETB_GRAD, TRUE);
	patterns_all_off();

	memset(&tdata, 0, sizeof(tdata));
	tdata.pmouse = !mode && !inifile_get_gboolean("centerSettings", TRUE);
	tdata.channel = tdata.nchan = mem_channel;
	tdata.gpp = tdata.gp; // Gradient menu is empty initially
	gpre_list(&tdata);
	tdata.lock = TRUE; // No live update while the window is being built
	memcpy(tdata.temps, gradient, sizeof(tdata.temps));
	memcpy(tdata.tmaps, graddata, sizeof(tdata.tmaps));
	memcpy(tdata.tbytes, gradbytes, sizeof(tdata.tbytes));
	memcpy(tdata.osv_grad, gradient, sizeof(tdata.osv_grad));
	memcpy(tdata.osv_map, graddata, sizeof(tdata.osv_map));
	memcpy(tdata.osv_bytes, gradbytes, sizeof(tdata.osv_bytes));
	wdata = run_create_(grad_code, &tdata, sizeof(tdata), script_cmds);
	if (wdata && !script_cmds)
	{
		grad_dd *dt = GET_DDATA(wdata);

		/* Colour editor button: icon instead of text (the text is the
		 * tooltip), as done for the layers window */
		if (dt->cbut && dt->cbut[0])
		{
			GdkPixbuf *pb = gdk_pixbuf_new_from_xpm_data(
				(const char **)XPM_ICON(coledit)[1]);

			if (pb)
			{
				gtk_button_set_image(GTK_BUTTON(dt->cbut[0]),
					gtk_image_new_from_pixbuf(pb));
				gtk_button_set_label(GTK_BUTTON(dt->cbut[0]), "");
				gtk_widget_set_tooltip_text(GTK_WIDGET(dt->cbut[0]),
					gettext("Colour Editor"));
				g_object_unref(pb);
			}
		}
		if (dt->cfix && dt->cfix[0])
			gtk_widget_set_tooltip_text(GTK_WIDGET(dt->cfix[0]),
				gettext("Unchecked: the gradient follows the stroke you paint. The middle of the image is only used for the preview."));
		/* The list of presets must point into the window's own data */
		gpre_list(dt);
		dt->lock = TRUE;
		cmd_reset(dt->popt, dt);
		dt->lock = FALSE;
		grad_sliders(dt);
		grad_win_open = TRUE;
		grad_apply(dt); // Show it at once (undone by Cancel)
	}
}

/// GRADIENT PICKER

static int pickg_grad = GRAD_TYPE_RGB, pickg_cspace = CSPACE_LXN;

static int do_pick_gradient(filterwindow_dd *dt, void **wdata)
{
	unsigned char buf[256];
	int len;

	run_query(wdata);

	len = mem_pick_gradient(buf, pickg_cspace, pickg_grad);

	mem_clip_new(len, 1, 1, CMASK_IMAGE, NULL);
	if (mem_clipboard) memcpy(mem_clipboard, buf, len);

	update_stuff(UPD_XCOPY);
	pressed_paste(TRUE);

	return TRUE;
}

#define WBbase filterwindow_dd
static void *gp_code[] = {
	TABLE2(2), OPNAME0,
	TOPTv(_("Gradient"), interp_txt, 4, pickg_grad),
	TOPTv(_("Colour space"), cspnames_, NUM_CSPACES, pickg_cspace),
	WDONE, RET
};
#undef WBbase

void pressed_pick_gradient()
{
	static filterwindow_dd tdata = {
		_("Gradient from Palette"), gp_code, FW_FN(do_pick_gradient) };
	run_create_(filterwindow_code, &tdata, sizeof(tdata), script_cmds);
}


/// TRACING IMAGE WINDOW

typedef struct {
	int src;
	int w, h;
	int x, y;
	int scale, state;
	void **wspin, **hspin;
} bkg_dd;

static void bkg_evt(bkg_dd *dt, void **wdata, int what)
{
	run_query(wdata);
	if (what == op_EVT_SELECT) // set source
	{
		int w = 0, h = 0;

		switch (dt->src)
		{
		case 0: w = bkg_w; h = bkg_h; break;
		case 1: break;
		case 2: w = mem_width; h = mem_height; break;
		case 3: if (mem_clipboard) w = mem_clip_w , h = mem_clip_h;
		break;
		}

		cmd_set(dt->wspin, w);
		cmd_set(dt->hspin, h);
	}
	else // OK/Apply
	{
		bkg_x = dt->x;
		bkg_y = dt->y;
		bkg_scale = dt->scale;
		bkg_flag = dt->state;
		if (!config_bkg(dt->src)) memory_errors(1);
		update_stuff(UPD_RENDER);
	}
	if (what == op_EVT_OK) run_destroy(wdata);
}

static char *srcs_txt[4] = { _("Unchanged"), _("None"), _("Image"),
	_("Clipboard") };

#define WBbase bkg_dd
static void *bkg_code[] = {
	WINDOWm(_("Tracing Image")),
	TABLE(3, 4),
	TLABEL(_("Source")),
	TLOPTle(srcs_txt, 4, src, bkg_evt, 1, 0, 2), TRIGGER,
	TLABEL(_("Size")),
	REF(wspin), TLNOSPINr(w, 1, 1),
	REF(hspin), TLNOSPINr(h, 2, 1),
	TLABEL(_("Origin")),
	TLSPIN(x, -MAX_WIDTH, MAX_WIDTH, 1, 2),
	TLSPIN(y, -MAX_HEIGHT, MAX_HEIGHT, 2, 2),
	TLABEL(_("Relative scale")),
	TLSPIN(scale, 1, MAX_ZOOM, 1, 3),
	WDONE,
	CHECK(_("Display"), state),
	HSEP,
	OKBOX3B(_("OK"), bkg_evt, _("Cancel"), NULL, _("Apply"), bkg_evt),
	WSHOW
};
#undef WBbase

void bkg_setup()
{
	bkg_dd tdata = { 0, 0, 0, bkg_x, bkg_y, bkg_scale, bkg_flag };
	run_create(bkg_code, &tdata, sizeof(tdata));
}

/// SEGMENTATION WINDOW

seg_state *seg_preview;

typedef struct {
	int cspace, dist;
	int threshold, rank, size[3];
	int preview, progress;
	int step;
	void **tspin, **pbutton;
	seg_state *s;
} seg_dd;

static int seg_cspace = CSPACE_LXN, seg_dist = DIST_LINF;
static int seg_rank = 4, seg_minsize = 1;
static guint seg_idle;

/* Change colorspace or distance measure, causing full recalculation */
static void seg_mode_toggled(seg_dd *dt, void **wdata, int what, void **where)
{
	cmd_read(where, dt);
	mem_seg_prepare(dt->s, mem_img[CHN_IMAGE], mem_width, mem_height,
		dt->progress, dt->cspace, dt->dist);
	/* Disable preview if cancelled, change threshold if not */
	if (!dt->s->phase) cmd_set(dt->pbutton, FALSE);
	else cmd_set(dt->tspin, rint(mem_seg_threshold(dt->s) * 100));
}

/* Do phase 2 (segmentation) in the background */
static gboolean seg_process_idle(void **wdata)
{
	seg_dd *dt = GET_DDATA(wdata);

	if (seg_preview && (dt->s->phase == 1))
	{
#define SEG_STEP 100000
		dt->step = mem_seg_process_chunk(dt->step, SEG_STEP, dt->s);
#undef SEG_STEP
		if (!(dt->s->phase & 2)) return (TRUE); // Not yet completed
		cmd_cursor(GET_WINDOW(wdata), NULL);
		seg_idle = 0; // In case update_stuff() ever calls main loop
		update_stuff(UPD_RENDER);
	}
	seg_idle = 0;
	return (FALSE);
}

/* Change segmentation limits, causing phase 2 restart */
static void seg_spin_changed(seg_dd *dt, void **wdata, int what, void **where)
{
	void *cause = cmd_read(where, dt);
	seg_state *s = dt->s;

	if (cause == &dt->threshold) s->threshold = dt->threshold * 0.01;
	else if (cause == &dt->rank) s->minrank = dt->rank;
	else s->minsize = dt->size[0];
	s->phase &= 1; // Need phase 2 rerun
	dt->step = 0; // Restart phase 2 afresh
	if (seg_preview)
	{
		if (dt->progress) cmd_cursor(GET_WINDOW(wdata), busy_cursor);
		if (!seg_idle) seg_idle = threads_idle_add_priority(
			GTK_PRIORITY_REDRAW + 5, (GtkFunction)seg_process_idle, wdata);
	}
}

/* Finish all calculations (preparation and segmentation) */
static int seg_process(seg_dd *dt)
{
	/* Run phase 1 if necessary */
	if (!dt->s->phase) mem_seg_prepare(dt->s, mem_img[CHN_IMAGE],
		mem_width, mem_height, dt->progress, dt->cspace, dt->dist);
	/* Run phase 2 if possible & necessary */
	if (dt->s->phase == 1) mem_seg_process(dt->s);
	/* Return whether job is done */
	return (dt->s->phase > 1);
}

static void seg_evt(seg_dd *dt, void **wdata, int what, void **where)
{
	seg_state *oldp = seg_preview;
	int update = 0;

	if (what == op_EVT_CHANGE) // Toggle preview
	{
		cmd_read(where, dt);
		if (dt->preview ^ !oldp) return; // Nothing to do
		if (!oldp) // Enable
		{
			/* Do segmentation conspicuously at first */
			if (!seg_process(dt)) cmd_set(dt->pbutton, FALSE);
			else seg_preview = dt->s;
			if (seg_preview) update_stuff(UPD_RENDER);
			return;
		}
	}

	/* First, disable preview */
	if (oldp)
	{
		if (seg_idle) gtk_idle_remove(seg_idle);
		seg_idle = 0;
		seg_preview = NULL;
		update = UPD_RENDER;
	}

	if (what == op_EVT_OK)
	{
		/* Update parameters */
		run_query(wdata);
		seg_cspace = dt->cspace;
		seg_dist = dt->dist;
		seg_rank = dt->rank;
		seg_minsize = dt->size[0];

		/* Now, finish segmentation & render results */
		if (seg_process(dt))
		{
			spot_undo(UNDO_FILT);
			mem_seg_render(mem_img[CHN_IMAGE], dt->s);
			effect_sel_restore();
			mem_undo_prepare();
			update |= UPD_IMG;
		}
	}

	if (what != op_EVT_CHANGE) // Finished
	{
		oldp = dt->s;
		run_destroy(wdata);
		free(oldp);
	}
// !!! Maybe better to add & use an integrated progressbar?
	else cmd_cursor(GET_WINDOW(wdata), NULL);

	update_stuff(update);
}

#define WBbase seg_dd
static void *seg_code[] = {
	WINDOWm(_("Segment Image")),
	BORDER(RPACK, 0),
	FRPACKe(_("Colour space"), cspnames_, NUM_CSPACES, 1, cspace, seg_mode_toggled),
	FRPACKe(_("Difference measure"), dist_txt, 3, 1, dist, seg_mode_toggled),
	TABLE2(3),
	REF(tspin), TFSPIN(_("Threshold"), threshold, 0, 500000),
	EVENT(CHANGE, seg_spin_changed),
	TSPIN(_("Level"), rank, 0, 30), EVENT(CHANGE, seg_spin_changed),
	TSPINa(_("Minimum size"), size), EVENT(CHANGE, seg_spin_changed),
	WDONE,
	EQBOX,
	CANCELBTN(_("Cancel"), seg_evt),
	REF(pbutton), TOGGLE(_("Preview"), preview, seg_evt),
	OKBTN(_("Apply"), seg_evt),
	WSHOW
};
#undef WBbase

void pressed_segment()
{
	seg_dd tdata;
	seg_state *s;
	int progress = 0, sz = mem_width * mem_height;


	if (sz == 1) return; /* 1 pixel in image is trivial - do nothing */
	if (sz >= 1024 * 1024) progress = SEG_PROGRESS;

	s = mem_seg_prepare(NULL, mem_img[CHN_IMAGE], mem_width, mem_height,
		progress, seg_cspace, seg_dist);
	if (!s)
	{
		memory_errors(1);
		return;
	}
	if (!s->phase) return; // Terminated by user
	s->threshold = mem_seg_threshold(s);

	tdata.s = s;
	tdata.progress = progress;

	tdata.cspace = seg_cspace;
	tdata.dist = seg_dist;
	tdata.threshold = rint(s->threshold * 100);
	tdata.rank = s->minrank = seg_rank;
	tdata.size[0] = s->minsize = seg_minsize;
	tdata.size[1] = 1;
	tdata.size[2] = sz;
	tdata.preview = FALSE;
	tdata.step = 0;

	run_create_(seg_code, &tdata, sizeof(tdata), script_cmds);
}

/// THRESHOLDING WINDOW

int xhold_preview;

typedef struct {
	int lo[3], hi[3], mode, preview;
	int rgb;
	void **lspin, **hspin, **pbutton;
} xhold_dd;

static void xhold_changed(xhold_dd *dt, void **wdata, int what, void **where)
{
	void *cause = cmd_read(where, dt);

	if (dt->lo[0] > dt->hi[0]) // Inversion tried to happen
	{
		if (cause == dt->hspin) cmd_set(dt->lspin, dt->hi[0]);
		else cmd_set(dt->hspin, dt->lo[0]);
		return; // Changed slider did the update
	}
	mem_ts.lo = dt->lo[0];
	mem_ts.hi = dt->hi[0];
	mem_ts.mode = dt->mode;
	if (xhold_preview) update_stuff(UPD_RENDER);
}

static void xhold_evt(xhold_dd *dt, void **wdata, int what, void **where)
{
	int update = 0;

	if (what == op_EVT_CHANGE) // Toggle preview
	{
		cmd_read(where, dt);
		if (dt->preview ^ !xhold_preview) return; // Nothing to do
		xhold_preview = dt->preview;
		update_stuff(UPD_RENDER);
		return;
	}

	/* First, disable preview */
	if (xhold_preview) update = UPD_RENDER;
	xhold_preview = FALSE;

	while (what == op_EVT_OK)
	{
		unsigned char *dest, *xbuf, *mask;
		int i, bpp = MEM_BPP;

		run_query(wdata); // Update parameters
		mask = malloc(mem_width * (bpp + 1));
		if (!mask) break;
		spot_undo(UNDO_FILT);
		xbuf = mask + mem_width;

		for (i = 0; i < mem_height; i++)
		{
			row_protected(0, i, mem_width, mask);
			dest = mem_img[mem_channel] + i * mem_width * bpp;
			do_xhold(0, 1, mem_width, mask, xbuf, dest);
			process_img(0, 1, mem_width, mask, dest, dest, xbuf,
				NULL, bpp, BLENDF_SET | BLENDF_INVM);
		}

		free(mask);
		effect_sel_restore();
		mem_undo_prepare();
		update |= UPD_IMG;
		break;
	}

	run_destroy(wdata); // Finished
	update_stuff(update);
}

static char *xh_txt[] = {_("Max"), _("Min"), _("Red"), _("Green"), _("Blue")};

#define WBbase xhold_dd
static void *xhold_code[] = {
	WINDOWm(_("Threshold Image")), DEFW(300),
	TABLE2(2), OPNAME0,
	REF(lspin), TSPINSLIDEa(_("From"), lo),
		EVENT(CHANGE, xhold_changed), TRIGGER,
	REF(hspin), TSPINSLIDEa(_("To"), hi), EVENT(CHANGE, xhold_changed),
	WDONE,
	IFx(rgb, 1),
		BORDER(RPACK, 0),
		RPACKe(xh_txt, XHOLD_NMODES, 0, mode, xhold_changed),
		OPNAME(""), // default
	ENDIF(1),
	HSEP,
	EQBOX,
	CANCELBTN(_("Cancel"), xhold_evt),
	REF(pbutton), TOGGLE(_("Preview"), preview, xhold_evt),
	OKBTN(_("OK"), xhold_evt),
	WSHOW
};
#undef WBbase

void pressed_xhold()
{
	static xhold_dd tdata;

	memset(&tdata, 0, sizeof(tdata));
	tdata.lo[0] = 128; tdata.hi[0] = 255;
	tdata.hi[2] = tdata.lo[2] = 255;
	tdata.rgb = MEM_BPP == 3;
	/* The effect shows on the image itself at once, as with the colour effects */
	tdata.preview = !script_cmds;

	if (IS_INDEXED)
	{
		tdata.lo[0] = mem_cols / 2;
		tdata.hi[0] = tdata.hi[2] = tdata.lo[2] = mem_cols - 1;
	}
	if (tdata.preview)
	{
		mem_ts.lo = tdata.lo[0];
		mem_ts.hi = tdata.hi[0];
		mem_ts.mode = tdata.mode;
		xhold_preview = TRUE;
	}
	run_create_(xhold_code, &tdata, sizeof(tdata), script_cmds);
}

/// NOISE WINDOW

int noise_preview;
static int noise_seed, noise_map;
static int noise_xs = 256, noise_ys = 256, noise_lvl = 1;

typedef struct {
	int xs, ys, lvl, seed, map, preview;
	int rgb;
	char **ncp, *nc[5];
	void **sspin, **xspin, **yspin, **lspin, **copt, **pbutton;
} noise_dd;

static void noise_changed(noise_dd *dt, void **wdata, int what, void **where)
{
	cmd_read(where, dt);
	if (!noise_preview) return;
	init_perlin(dt->seed, dt->xs, dt->ys, dt->lvl, dt->map);
	update_stuff(UPD_RENDER);
}

static void noise_evt(noise_dd *dt, void **wdata, int what, void **where)
{
	int update = 0;

	if (what == op_EVT_OK)
	{
		/* Update parameters */
		run_query(wdata);
		noise_seed = dt->seed;
		noise_map = dt->map;
		noise_xs = dt->xs;
		noise_ys = dt->ys;
		noise_lvl = dt->lvl;
	}

	if (what != op_EVT_CANCEL)
		init_perlin(dt->seed, dt->xs, dt->ys, dt->lvl, dt->map);

	if (what == op_EVT_CHANGE) // Toggle preview
	{
		cmd_read(where, dt);
		if (dt->preview ^ !noise_preview) return; // Nothing to do
		noise_preview = dt->preview;
		update_stuff(UPD_RENDER);
		return;
	}

	/* First, disable preview */
	if (noise_preview) update = UPD_RENDER;
	noise_preview = FALSE;

	while (what == op_EVT_OK)
	{
		spot_undo(UNDO_FILT);
		mem_perlin();
		effect_sel_restore();
		mem_undo_prepare();
		update |= UPD_IMG;
		break;
	}

	run_destroy(wdata); // Finished
	update_stuff(update);
}

#define WBbase noise_dd
static void *noise_code[] = {
	WINDOWm(_("Solid Noise")), DEFW(300),
	TABLE2(5),
	REF(sspin), TSPIN(_("Seed"), seed, 0, INT_MAX),
		EVENT(CHANGE, noise_changed), TRIGGER,
	REF(xspin), TSPIN(_("X span"), xs, 1, MAX_WIDTH), EVENT(CHANGE, noise_changed),
	REF(yspin), TSPIN(_("Y span"), ys, 1, MAX_HEIGHT), EVENT(CHANGE, noise_changed),
	REF(lspin), TSPIN(_("Octaves"), lvl, 1, 8), EVENT(CHANGE, noise_changed),
	IFx(rgb, 1),
		REF(copt), TOPTDe(_("Colours"), ncp, map, noise_changed),
	ENDIF(1),
	WDONE,
	HSEP,
	EQBOX,
	CANCELBTN(_("Cancel"), noise_evt),
	REF(pbutton), TOGGLE(_("Preview"), preview, noise_evt),
	OKBTN(_("OK"), noise_evt),
	WSHOW
};
#undef WBbase

void pressed_noise()
{
	noise_dd tdata = { noise_xs, noise_ys, noise_lvl, noise_seed, noise_map,
		FALSE, MEM_BPP == 3, tdata.nc, { _("Greyscale"), _("Gradient"),
		_("Palette"), mem_clipboard ? _("Clipboard") : "", NULL } };

	run_create_(noise_code, &tdata, sizeof(tdata), script_cmds);
}
