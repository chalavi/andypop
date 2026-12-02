/*	mainwindow.c
	Copyright (C) 2004-2025 Mark Tyler and Dmitry Groshev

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

#include <glib/gstdio.h>
#include "global.h"
#undef _
#define _(X) X

#include "mygtk.h"
#include "memory.h"
#include "vcode.h"
#include "ani.h"
#include "png.h"
#include "mainwindow.h"
#include "viewer.h"
#include "otherwindow.h"
#include "inifile.h"
#include "canvas.h"
#include "polygon.h"
#include "selpoly.h"
#include "layer.h"
#include "framewin.h"
#include "info.h"
#include "prefs.h"
#include "channels.h"
#include "toolbar.h"

extern void pattern_generator_open(void);	// toolbar.c
#include "csel.h"
#include "shifter.h"
#include "spawn.h"
#include "font.h"
#include "icons.h"
#include "thread.h"


/* main_dd is now declared in mainwindow.h, so that toolbar.c can also see
 * it (needed to merge the former Settings Toolbar controls into
 * TOOLBAR_TOOLS - see toolbar_code[] in toolbar.c) */

#define GREY_W 153
#define GREY_B 102
const unsigned char greyz[2] = {GREY_W, GREY_B}; // For opacity squares

char *channames[NUM_CHANNELS + 1], *allchannames[NUM_CHANNELS + 1];
char *cspnames[NUM_CSPACES];

char *channames_[NUM_CHANNELS + 1] =
		{ _("Image"), _("Alpha"), _("Selection"), _("Mask"), NULL };
/* The Selection channel is an internal one: the lists shown to the user
 * leave it out (an empty name hides an entry but keeps the numbering) */
char *channames_nosel_[NUM_CHANNELS + 1] =
		{ _("Image"), _("Alpha"), "", _("Mask"), NULL };
char *channames_ov_[NUM_CHANNELS] = /* Same, but without the gap */
		{ _("Image"), _("Alpha"), _("Mask"), NULL };
char *cspnames_[NUM_CSPACES] =
		{ _("RGB"), _("sRGB"), "LXN" };

///	INIFILE ENTRY LISTS

typedef struct {
	char *name;
	int *var;
	int defv;
} inilist;

static inilist ini_bool[] = {
	{ "layermainToggle",	&show_layers_main,	FALSE },
	{ "sharperReduce",	&sharper_reduce,	FALSE },
	{ "tga565",		&tga_565,		FALSE },
	{ "tgaDefdir",		&tga_defdir,		FALSE },
	{ "tgaRLE",		&tga_RLE,		FALSE },
	{ "lbmPBM",		&lbm_pbm,		FALSE },
	{ "disableTransparency", &opaque_view,		FALSE },
	{ "smudgeOpacity",	&smudge_mode,		FALSE },
	{ "shareLayerColours",	&share_colours,		FALSE },
	{ "showMenuIcons",	&show_menu_icons,	TRUE  }, // on by default
	{ "showTileGrid",	&show_tile_grid,	FALSE },
	{ "applyICC",		&apply_icc,		FALSE },
	{ "scrollwheelZOOM",	&scroll_zoom,		TRUE  },
	{ "cursorZoom",		&cursor_zoom,		TRUE  },
	{ "layerOverlay",	&layer_overlay,		FALSE },
	{ "paintGamma",		&paint_gamma,		FALSE },
	{ "patternB",		&pattern_B,		FALSE },
	{ "arrowScroll",	&arrow_scroll,		FALSE },
	{ "lineCurve",		&line_curve,		FALSE },
	{ "polySmooth",		&poly_smooth_opt,	FALSE },
	{ "polyShowCurve",	&poly_show_curve,	FALSE },
	{ "tablet_use_size",	tablet_tool_use + 0,	FALSE },
	{ "tablet_use_flow",	tablet_tool_use + 1,	FALSE },
	{ "tablet_use_opacity",	tablet_tool_use + 2,	FALSE },
	{ "pasteCommit",	&paste_commit,		TRUE  },
	{ "couple_RGBA",	&RGBA_mode,		FALSE },
	{ "gridToggle",		&mem_show_grid,		TRUE  },
	{ "optimizeChequers",	&chequers_optimize,	TRUE  },
	{ "quitToggle",		&q_quit,		TRUE  },
	{ "continuousPainting",	&mem_continuous,	TRUE  },
	{ "opacityToggle",	&mem_undo_opacity,	TRUE  },
	{ "imageCentre",	&canvas_image_centre,	TRUE  },
	{ "view_focus",		&vw_focus_on,		TRUE  },
	{ "pasteToggle",	&show_paste,		TRUE  },
	{ "cursorToggle",	&cursor_tool,		TRUE  },
	{ "autopreviewToggle",	&brcosa_auto,		TRUE  },
	{ "colorGrid",		&color_grid,		TRUE  },
	{ "defaultGamma",	&use_gamma,		TRUE  },
	{ "undoableLoad",	&undo_load,		TRUE  },
	{ "tiffPredictor",	&tiff_predictor,	TRUE  },
	{ "lbmPack",		&lbm_pack,		TRUE  },
	{ "lbmIgnoreTrans",	&lbm_untrans,		TRUE  },
#if STATUS_ITEMS != 5
#error Wrong number of "status?Toggle" inifile items defined
#endif
	{ "status0Toggle",	status_on + 0,		TRUE  },
	{ "status1Toggle",	status_on + 1,		TRUE  },
	{ "status2Toggle",	status_on + 2,		TRUE  },
	{ "status3Toggle",	status_on + 3,		TRUE  },
	{ "status4Toggle",	status_on + 4,		TRUE  },
#if TOOLBAR_MAX != 8
#error Wrong number of "toolbar?" inifile items defined
#endif
	{ "toolbar1",		toolbar_status + 1,	TRUE  },
	{ "toolbar2",		toolbar_status + 2,	TRUE  },
	{ "toolbar3",		toolbar_status + 3,	TRUE  },
	{ "toolbar4",		toolbar_status + 4,	TRUE  },
	{ "toolbar5",		toolbar_status + 5,	TRUE  },
	{ "toolbar6",		toolbar_status + 6,	FALSE }, // Modes: off by default
	{ "toolbar7",		toolbar_status + 7,	TRUE  },
	{ "fontAntialias0",	&font_aa,		TRUE  },
	{ "fontAntialias1",	&font_bk,		FALSE },
	{ "fontPreviewDark",	&font_pvdark,		FALSE },
	{ "fontAntialias2",	&font_r,		FALSE },
#ifdef U_FREETYPE
	{ "fontAntialias3",	&font_obl,		FALSE },
	{ "ftSetDPI",		&ft_setdpi,		TRUE  },
#endif
	{ "fontSetDPI",		&font_setdpi,		FALSE },
	{ NULL,			NULL }
};

static inilist ini_int[] = {
	{ "jpegQuality",	&jpeg_quality,		85  },
	{ "splineTension",	&cs_tension_pct,	25  },
	{ "pngCompression",	&png_compression,	9   },
	{ "jpeg2000Rate",	&jp2_rate,		1   },
	{ "lzmaPreset",		&lzma_preset,		9   },
	{ "zstdLevel",		&zstd_level,		9   },
	{ "webpPreset",		&webp_preset,		1   },
	{ "webpQuality",	&webp_quality,		90  },
	{ "webpCompression",	&webp_compression,	9   },
	{ "avifQuality",	&avif_quality,		80  },
	{ "avifSpeed",		&avif_speed,		6   },
	{ "jxlQuality",		&jxl_quality,		85  },
	{ "jxlEffort",		&jxl_effort,		7   },
	{ "pdfPpp",		&pdf_ppp,		90  },
	{ "pdfQuality",		&pdf_quality,		90  },
	{ "pdfType",		&pdf_type,		0   },
	{ "pdfIntent",		&pdf_intent,		0   },
	{ "pdfPages",		&pdf_pages,		0   },
	{ "videoMemoryMB",	&vid_mem_mb,		170 },
	{ "audioInApop",	&opt_audio_embed,	1 },
	{ "videoExtraLayer",	&vid_bg_pref,		0 },
	{ "autosaveMinutes",	&autosave_min,		0 },
	{ "showFlipRotate",	&show_flip_rotate,	FALSE }, // off by default
	{ "showChanButtons",	&show_channel_buttons,	TRUE },
	{ "showChanButtonsSM",	&show_channel_buttons_sm,	FALSE },
	{ "showAnimButtons",	&show_anim_buttons,	TRUE },
	{ "showPaintTools",	&show_paint_tools,	TRUE },
	{ "lbmMask",		&lbm_mask,		CHN_MASK },
	{ "silence_limit",	&silence_limit,		18  },
	{ "gridMin",		&mem_grid_min,		8   },
	{ "undoMBlimit",	&mem_undo_limit,	0   },
	{ "undoCommon",		&mem_undo_common,	25  },
	{ "maxThreads",		&maxthreads,		0   },
	{ "kpixThreads",	&kpix_threads,		256 },
	{ "backgroundGrey",	&mem_background,	180 },
	{ "newImageColour",	&new_image_colour,	0   },
	{ "toolSoftness",	&tool_soft,		0   },
	{ "patGenFamily",	&gen_family,		0   },
	{ "patGenDensity",	&gen_density,		50  },
	{ "patGenSize",	&gen_period,		1   },
	{ "patGenAngle",	&gen_angle,		0   },
	{ "patGenDisp",	&gen_disp,		0   },
	{ "patGenSeed",	&gen_seed,		1   },
	{ "patScale",	&pat_scale,		1   },
	{ "patOffsetX",	&pat_ox,		0   },
	{ "patOffsetY",	&pat_oy,		0   },
	{ "patFollowStroke",	&pat_follow,		0   },
	{ "patOpacityA",	&pat_opA,		100 },
	{ "patOpacityB",	&pat_opB,		100 },
	{ "patOpacityVar",	&pat_ojit,		0   },
	{ "lineSoftness",	&line_soft,		0   },
	{ "outlineSoftness",	&outline_soft,		0   },
	{ "fillSoftness",	&fill_soft,		0   },
	{ "initWidth",		&init_width,		DEFAULT_WIDTH   },
	{ "initHeight",		&init_height,		DEFAULT_HEIGHT  },
	{ "rectRadius",	&rect_radius,		0   },
	{ "pixelNudge",		&mem_nudge,		8   },
	{ "recentFiles",	&recent_files,		10  },
	{ "recentNameWidth",	&recent_width,		35  },
	{ "lastspalType",	&spal_mode,		2   },
	{ "posterizeMode",	&def_bcsp.pmode,	0   },
	{ "panSize",		&max_pan,		128 },
	{ "undoDepth",		&mem_undo_depth,	DEF_UNDO },
	{ "tileWidth",		&tgrid_dx,		32  },
	{ "tileHeight",		&tgrid_dy,		32  },
	{ "gridRGB",		grid_rgb + GRID_NORMAL,	RGB_2_INT( 50,  50,  50) },
	{ "gridBorder",		grid_rgb + GRID_BORDER,	RGB_2_INT(  0, 219,   0) },
	{ "gridTrans",		grid_rgb + GRID_TRANS,	RGB_2_INT(  0, 109, 109) },
	{ "gridTile",		grid_rgb + GRID_TILE,	RGB_2_INT(170, 170, 170) },
	{ "gridSegment",	grid_rgb + GRID_SEGMENT,RGB_2_INT(219, 219,   0) },
	{ "palAB",		&mem_pal_ab_c,		RGB_2_INT(53,   53, 162) },
	{ "palIndex",		&mem_pal_id_c,		RGB_2_INT(200, 200, 200) },
	{ "tablet_value_size",	tablet_tool_factor + 0,	MAX_TF },
	{ "tablet_value_flow",	tablet_tool_factor + 1,	MAX_TF },
	{ "tablet_value_opacity", tablet_tool_factor + 2,MAX_TF },
	{ "fontBackground",	&font_bkg,		0   },
	{ "fontAngle",		&font_angle,		0   },
	{ "fontAlign",		&font_align,		0   },
	{ "fontDPI",		&font_dpi,		72  },
	{ "fontSpacing",	&font_spacing,		0   },
	{ "fontLineHeight",	&font_linesp,		100 },
#ifdef U_FREETYPE
	{ "fontSizeBitmap",	&font_bmsize,		1   },
	{ "fontSize",		&font_size,		12  },
	{ "font_dirs",		&font_dirs,		0   },
	{ "fontShadowOffX",	&font_shx,		3   },
	{ "fontShadowOffY",	&font_shy,		3   },
	{ "fontShadowRadius",	&font_shblur,		2   },
	{ "fontShadowOpacity",	&font_shop,		100 },
	{ "fontOutlineWidth",	&font_olw,		2   },
	{ "fontOutlineBlur",	&font_olbl,		1   },
	{ "fontOutlineOpacity",	&font_olop,		100 },
	{ "fontTextRGB",	&font_txtrgb,		0   },
	{ "fontShadowRGB",	&font_shrgb,		0x404040 },
	{ "fontOutlineRGB",	&font_olrgb,		0xFFFFFF },
	{ "fontShadowColour",	&font_shcol,		0   },
	{ "fontOutlineColour",	&font_olcol,		0   },
#endif
	{ NULL,			NULL }
};


void **main_window_, **main_keys, **main_split,
	**drawing_canvas, **scrolledwindow_canvas,
	**menu_slots[TOTAL_MENU_IDS];
/* Status bar zoom-level display - separate from label_bar[]/STATUS_* (see
 * canvas.h, not touched here) to avoid resizing that array; kept and
 * refreshed independently instead (see toolbar_zoom_update(), toolbar.c). */
void **status_zoom_label;
void **status_mode_label;	// Colour / pattern / gradient / blend mode
void **status_layer_label;	// Layer number and name on the status bar
/* Same, for the View window's own zoom level (vw_zoom) - only shown
 * while the View window is actually active (viewer_mode), next to the
 * main zoom label above. */
void **status_vwzoom_label;

static void **dock_area, **dock_book, **main_menubar, **anim_dock_box;

int	view_image_only, viewer_mode, drag_index, q_quit, cursor_tool;
int	show_menu_icons, paste_commit, scroll_zoom, arrow_scroll;
int	drag_index_vals[2], cursor_corner, use_gamma, view_vsplit;
int	files_passed, cmd_mode, tablet_working;
char **file_args, **script_cmds;

static int show_dock;
static int mouse_left_canvas, is_tracking;
static int cvxy[2];	// canvas window position

typedef struct {
	int mode;	// (tool_type + 1) if drawn, 0 if not
	int x, y, s;	// Top left corner and size
	int cx, cy;	// Clone perimeter offset
} perim_info;

static perim_info perim_state;	// Tool perimeter
int perim_wx, perim_wy;	// Cursor position

#define perim_status	perim_state.mode
#define perim_x		perim_state.x
#define perim_y		perim_state.y
#define perim_s		perim_state.s
#define perim_cx	perim_state.cx
#define perim_cy	perim_state.cy

static void repaint_perim(rgbcontext *ctx);	// Redraw perimeter around mouse cursor
static void clear_perim(perim_info *p);		// Clear perimeter around mouse cursor
static void move_perim(int x, int y);		// Move perimeter to a new location

static void clear_perim_real(int x0, int y0, int s)
{
	int x1, y1, zoom = 1, scale = 1;


	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);

	x1 = margin_main_x + ((x0 + s - 1) * scale) / zoom + scale - 1;
	y1 = margin_main_y + ((y0 + s - 1) * scale) / zoom + scale - 1;
	x0 = margin_main_x + (x0 * scale) / zoom;
	y0 = margin_main_y + (y0 * scale) / zoom;

	repaint_canvas(x0, y0, 1, y1 - y0 + 1);
	repaint_canvas(x1, y0, 1, y1 - y0 + 1);
	repaint_canvas(x0 + 1, y0, x1 - x0 - 1, 1);
	repaint_canvas(x0 + 1, y1, x1 - x0 - 1, 1);
}

static void pressed_load_recent(int item)
{
	open_image_choice(recent_filenames[item - 1], undo_load, NULL); // Replace or add
}

static void pressed_crop()
{
	int res, rect[4];


	if ( marq_status != MARQUEE_DONE ) return;
	marquee_at(rect);
	if ((rect[0] == 0) && (rect[2] >= mem_width) &&
		(rect[1] == 0) && (rect[3] >= mem_height)) return;

	res = mem_image_resize(rect[2], rect[3], -rect[0], -rect[1], 0);

	if (!res)
	{
		pressed_select(FALSE);
		change_to_tool(DEFAULT_TOOL_ICON);
		update_stuff(UPD_GEOM);
	}
	else memory_errors(res);
}

static multi_ext *script_rect(int *rect);
static void select_poly(multi_ext *mx);

void pressed_select(int all)
{
	int i = 0;

	/* Remove old selection */
	if (marq_status != MARQUEE_NONE)
	{
		i = UPD_SEL;
		if (marq_status >= MARQUEE_PASTE) i = UPD_SEL | CF_DRAW;
		else paint_marquee(MARQ_HIDE, 0, 0, NULL);
		marq_status = MARQUEE_NONE;
	}
	if ((tool_type == TOOL_POLYGON) && (poly_status != POLY_NONE))
	{
		poly_points = 0;
		poly_status = POLY_NONE;
		i = UPD_SEL | CF_DRAW; // Have to erase polygon
	}
	/* And deal with selection persistence too */
	marq_x1 = marq_y1 = marq_x2 = marq_y2 = -1;

	while (all) /* Select entire canvas */
	{
		multi_ext *mx;
		int rxy[4];

		if ((mx = script_rect(rxy))) // Script wants a polygon
		{
			change_to_tool(TTB_POLY);
			select_poly(mx);
			free(mx);
			break;
		}
		clip(rxy, 0, 0, mem_width - 1, mem_height - 1, rxy);
		/* We are selecting an area, so block inside-out selections */
		if ((rxy[0] > rxy[2]) || (rxy[1] > rxy[3])) break;
		i |= UPD_SEL;
		copy4(marq_xy, rxy);
		if (tool_type != TOOL_SELECT)
		{
			/* Switch tool, and let that & marquee persistence
			 * do all the rest except full redraw */
			change_to_tool(TTB_SELECT);
			i &= CF_DRAW;
			break;
		}
		marq_status = MARQUEE_DONE;
		if (i & CF_DRAW) break; // Full redraw will draw marquee too
		paint_marquee(MARQ_SHOW, 0, 0, NULL);
		break;
	}
	if (i) update_stuff(i);
}

static void pressed_remove_unused()
{
	if (mem_remove_unused_check() <= 0)
	{
		if (!script_cmds) alert_box(_("Error"),
			_("There were no unused colours to remove!"), NULL);
	}
	else
	{
		spot_undo(UNDO_XPAL);

		mem_remove_unused();
		mem_undo_prepare();

		update_stuff(UPD_TPAL);
	}
}

static void pressed_default_pal()
{
	spot_undo(UNDO_PAL);
	mem_pal_copy( mem_pal, mem_pal_def );
	mem_cols = mem_pal_def_i;
	update_stuff(UPD_PAL);
}

static void pressed_remove_duplicates()
{
	char *mess;
	int dups = scan_duplicates();

	if (!dups)
	{
		if (!script_cmds) alert_box(_("Error"),
			_("The palette does not contain 2 colours that have identical RGB values"), NULL);
		return;
	}
	mess = g_strdup_printf(__("The palette contains %i colours that have identical RGB values.  Do you really want to merge them into one index and realign the canvas?"), dups);
	if (script_cmds || (alert_box(_("Warning"), mess, _("Yes"), _("No"), NULL) == 1))
	{
		spot_undo(UNDO_XPAL);

		remove_duplicates();
		mem_undo_prepare();
		update_stuff(UPD_PAL);
	}
	g_free(mess);
}

static void pressed_dither_A()
{
	mem_find_dither(mem_col_A24.red, mem_col_A24.green, mem_col_A24.blue);
	update_stuff(UPD_ABP);
}

// System clipboard import

static clipform_dd clip_formats[] = {
	{ "application/x-mtpaint-pmm", (void *)(FT_PMM | FTM_EXTEND) },
	{ "application/x-mtpaint-clipboard", (void *)(FT_PNG | FTM_EXTEND) },
	{ "image/png", (void *)(FT_PNG) },
	{ "image/bmp", (void *)(FT_BMP) },
	{ "image/x-bmp", (void *)(FT_BMP) },
	{ "image/x-MS-bmp", (void *)(FT_BMP) },
#ifdef U_TIFF
	{ "image/tiff", (void *)(FT_TIFF) },
#endif
#ifdef HAVE_PIXMAPS
	/* These two don't make sense without X */
	{ "PIXMAP", (void *)(FT_PIXMAP), sizeof(XID_type), 32 },
	{ "BITMAP", (void *)(FT_PIXMAP), sizeof(XID_type), 32 },
	/* !!! BITMAP requests are handled same as PIXMAP - because it is only
	 * done to appease buggy XPaint which requests both and crashes if
	 * receiving only one - WJ */
#endif
};
#define CLIP_TARGETS (sizeof(clip_formats) / sizeof(clip_formats[0]))

/* Seems it'll be better to prefer BMP when talking to the likes of GIMP -
 * they send PNGs really slowly (likely, compressed to the max); but not
 * everyone supports alpha in BMPs. */

static int clipboard_import_fn(main_dd *dt, void **wdata, int what, void **where,
	copy_ext *cdata)
{
	int form = (int)cdata->format->id;
	if ((dt->impmode == FS_PNG_LOAD) && undo_load) form |= FTM_UNDO;
	return (load_mem_image(cdata->data, cdata->len, dt->impmode, form) == 1);
}

int import_clipboard(int mode)
{
	main_dd *dt = GET_DDATA(main_window_);
	if (cmd_mode) return (FALSE); // !!! Needs active GTK+ to work
	dt->impmode = mode;
	return (cmd_checkv(dt->clipboard, CLIP_PROCESS));
}

static void setup_clip_save(ls_settings *settings)
{
	init_ls_settings(settings, NULL);
	memcpy(settings->img, mem_clip.img, sizeof(chanlist));
	settings->pal = mem_pal;
	settings->width = mem_clip_w;
	settings->height = mem_clip_h;
	settings->bpp = mem_clip_bpp;
	settings->colors = mem_cols;
}

static void clipboard_export_fn(main_dd *dt, void **wdata, int what, void **where,
	copy_ext *cdata)
{
	ls_settings settings;
	unsigned char *buf, *pp[2];
	int res, len, type;

	if (!cdata->format) return; // Someone else stole system clipboard
	if (!mem_clipboard) return; // Our own clipboard got emptied

	/* Prepare settings */
	setup_clip_save(&settings);
	settings.mode = FS_CLIPBOARD;
	settings.ftype = type = (int)cdata->format->id;
	settings.png_compression = 1; // Speed is of the essence

	res = save_mem_image(&buf, &len, &settings);
	if (res) return; // No luck creating in-memory image

	pp[1] = (pp[0] = buf) + len; 
	cmd_setv(where, pp, COPY_DATA);
	free(buf);
}

static int export_clipboard()
{
	main_dd *dt = GET_DDATA(main_window_);
	if (!mem_clipboard) return (FALSE);
	return (cmd_checkv(dt->clipboard, CLIP_OFFER));
}

int gui_save(char *filename, ls_settings *settings)
{
	int res = -2, fflags = file_formats[settings->ftype].flags;
	char *mess = NULL, *f8;

	/* Mismatched format - raise an error right here */
	if ((fflags & FF_NOSAVE) || !(fflags & FF_SAVE_MASK))
	{
		int maxc = 0;
		char *fform = NULL, *fname = file_formats[settings->ftype].name;

		/* RGB to indexed (or to unsaveable) */
		if (mem_img_bpp == 3) fform = __("RGB");
		/* Indexed to RGB, or to unsaveable format */
		else if (!(fflags & FF_IDX) || (fflags & FF_NOSAVE))
			fform = __("indexed");
		/* More than 16 colors */
		else if (fflags & FF_16) maxc = 16;
		/* More than 2 colors */
		else maxc = 2;
		/* Build message */
		if (fform) mess = g_strdup_printf(__("You are trying to save an %s image to an %s file which is not possible.  I would suggest you save with a PNG extension."),
			fform, fname);
		else mess = g_strdup_printf(__("You are trying to save an %s file with a palette of more than %d colours.  Either use another format or reduce the palette to %d colours."),
			fname, maxc, maxc);
	}
	else
	{
		/* Commit paste if required */
		if (!script_cmds && paste_commit && (marq_status >= MARQUEE_PASTE))
		{
			commit_paste(FALSE, NULL);
			pen_down = 0;
			mem_undo_prepare();
			pressed_select(FALSE);
		}

		/* Prepare to save image */
		memcpy(settings->img, mem_img, sizeof(chanlist));
		settings->pal = mem_pal;
		settings->width = mem_width;
		settings->height = mem_height;
		settings->bpp = mem_img_bpp;
		settings->colors = mem_cols;

		res = save_image(filename, settings);
	}
	if (res < 0)
	{
		if (res == -1)
		{
			f8 = gtkuncpy(NULL, filename, 0);
			mess = g_strdup_printf(__("Unable to save file: %s"), f8);
			g_free(f8);
		}
		if (mess)
		{
			alert_box(_("Error"), mess, NULL);
			g_free(mess);
		}
	}
	else if (settings->ftype != FT_PDF) // PDF is an export: nothing changes
	{
		notify_unchanged(filename);
		register_file(filename);
	}

	return res;
}

static void pressed_save_file()
{
	ls_settings settings;

	while (mem_filename)
	{
		init_ls_settings(&settings, NULL);
		settings.ftype = file_type_by_ext(mem_filename, FF_IMAGE);
		if (settings.ftype == FT_NONE) break;
		settings.mode = FS_PNG_SAVE;
		if (gui_save(mem_filename, &settings) < 0) break;
		return;
	}
	file_selector(FS_PNG_SAVE);
}

char mem_clip_file[PATHBUF];

static void load_clip(int item)
{
	char clip[PATHBUF];
	int i;

	if (item == -1) // System clipboard
		i = import_clipboard(FS_CLIPBOARD);
	else // Disk file
	{
		snprintf(clip, PATHBUF, "%s%i", mem_clip_file, item);
		i = load_image(clip, FS_CLIP_FILE, FT_PNG) == 1;
	}

	if (!i) alert_box(_("Error"), _("Unable to load clipboard"), NULL);

	update_stuff(UPD_XCOPY);
	if (i && (MEM_BPP >= mem_clip_bpp)) pressed_paste(TRUE);
}

static void save_clip(int item)
{
	ls_settings settings;
	char clip[PATHBUF];
	int i;

	if (item == -1) // Exporting clipboard
	{
		export_clipboard();
		return;
	}

	/* Prepare settings */
	setup_clip_save(&settings);
	settings.mode = FS_CLIP_FILE;
	settings.ftype = FT_PNG;

	snprintf(clip, PATHBUF, "%s%i", mem_clip_file, item);
	i = save_image(clip, &settings);

	if (i) alert_box(_("Error"), _("Unable to save clipboard"), NULL);
}

void pressed_opacity(int opacity)
{
	if (IS_INDEXED) opacity = 255;
	tool_opacity = opacity < 1 ? 1 : opacity > 255 ? 255 : opacity;
	update_stuff(UPD_OPAC);
}

static void toggle_view()
{
	view_image_only = !view_image_only;

	cmd_showhide(main_menubar, !view_image_only);
	if (view_image_only)
	{
		int i;

		for (i = TOOLBAR_MAIN; i < TOOLBAR_MAX; i++)
			if (toolbar_boxes[i]) cmd_showhide(toolbar_boxes[i], FALSE);
	}
	else toolbar_showhide(); // Switch toolbar/status/palette on if needed
}

static void zoom_grid(int state)
{
	mem_show_grid = state;
	update_stuff(UPD_RENDER);
}

static void delete_event(main_dd *dt, void **wdata);
void pressed_panel();
void delete_panel_window();

static void quit_all(int mode)
{
	if (mode || q_quit) delete_event(GET_DDATA(main_window_), main_window_);
}

/* Scroll canvas under cursor instead of moving the cursor */
static int try_scroll(int *dxy)
{
	int bx, by, mx[2];

	if (!arrow_scroll || mouse_left_canvas) return (TRUE); // Let cursor go

	cmd_read(scrolledwindow_canvas, NULL);
	cmd_peekv(scrolledwindow_canvas, mx, sizeof(mx), CSCROLL_LIMITS);
	dxy[0] -= (bx = bounded(cvxy[0] + dxy[0], 0, mx[0])) - cvxy[0];
	dxy[1] -= (by = bounded(cvxy[1] + dxy[1], 0, mx[1])) - cvxy[1];
	if ((bx ^ cvxy[0]) | (by ^ cvxy[1]))
	{
		cvxy[0] = bx;
		cvxy[1] = by;
		cmd_reset(scrolledwindow_canvas, NULL);
	}
	return (dxy[0] | dxy[1]);
}

/* Forward declaration */
static void mouse_event(mouse_ext *m, int mflag, int dx, int dy);

/* For "dual" mouse control */
static int unreal_move, lastdx, lastdy;

static void move_mouse(int dx, int dy, int button)
{
	static unsigned int bmasks[4] = { 0, _B1mask, _B2mask, _B3mask };
	mouse_ext m;
	int dxy[2], zoom = 1, scale = 1;

	if (!unreal_move) lastdx = lastdy = 0;
	if (!mem_img[CHN_IMAGE]) return;
	dx += lastdx; dy += lastdy;

	cmd_peekv(drawing_canvas, &m, sizeof(m), CANVAS_FIND_MOUSE);

	if (button) /* Clicks simulated without extra movements */
	{
		m.button = button;
		m.count = 1; // press
		mouse_event(&m, 1, dx, dy);
		m.state |= bmasks[button]; // Shows state _prior_ to event
		m.count = -1; // release
		mouse_event(&m, 1, dx, dy);
		return;
	}

	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);

	if (zoom > 1) /* Fine control required */
	{
		lastdx = dx; lastdy = dy;
		mouse_event(&m, 1, dx, dy); // motion
		unreal_move = 2;

		/* Nudge cursor when needed */
		if ((abs(lastdx) >= zoom) || (abs(lastdy) >= zoom))
		{
			lastdx -= (dxy[0] = lastdx * can_zoom) * zoom;
			lastdy -= (dxy[1] = lastdy * can_zoom) * zoom;
			if (try_scroll(dxy))
			{
				unreal_move = 3;
				/* Event can be delayed or lost */
				cmd_setv(drawing_canvas, dxy, CANVAS_BMOVE_MOUSE);
			}
		}
	}
	else /* Real mouse is precise enough */
	{
		unreal_move = 1;

		/* Simulate movement unless actually moved mouse */
		dxy[0] = dx * scale;
		dxy[1] = dy * scale;
		while (TRUE)
		{
			if (try_scroll(dxy))
			{
				cmd_setv(drawing_canvas, dxy, CANVAS_BMOVE_MOUSE);
				if (!(dxy[0] | dxy[1])) break; // Moved OK
				lastdx = dxy[0] / scale;
				lastdy = dxy[1] / scale;
			}
			mouse_event(&m, 1, dx, dy); // motion
			break;
		}
	}
}

void stop_line()
{
	int i = line_status == LINE_LINE;

	line_status = LINE_NONE;
	if (i) repaint_line(NULL);
	spline_clear();
}

int check_zoom_keys_real(int act_m)
{
	int action = act_m >> 16;

	if ((action == ACT_ZOOM) || (action == ACT_VIEW) || (action == ACT_VWZOOM))
	{
		action_dispatch(action, (act_m & 0xFFFF) - 0x8000, 0, TRUE);
		return (TRUE);
	}
	return (FALSE);
}

int check_zoom_keys(int act_m)
{
	int action = act_m >> 16;

	if (check_zoom_keys_real(act_m)) return (TRUE);
	if ((action == ACT_DOCK) || (action == ACT_QUIT) ||
		(action == DLG_BRCOSA) || (action == ACT_PAN) ||
		(action == ACT_CROP) || (action == ACT_SWAP_AB) ||
		(action == DLG_CHOOSER) || (action == ACT_TOOL))
		action_dispatch(action, (act_m & 0xFFFF) - 0x8000, 0, TRUE);
	else return (FALSE);

	return (TRUE);
}

static void menu_action(void *dt, void **wdata, int what, void **where);
static void open_several_images(void);

static void *keylist_code[] = {
	uMENUBAR(menu_action),
	uMENUITEM(_("Zoom in"), ACTMOD(ACT_ZOOM, 0)),
		SHORTCUT(plus, 0), SHORTCUT(KP_Add, 0),
	uMENUITEM(_("Zoom out"), ACTMOD(ACT_ZOOM, -1)),
		SHORTCUT(minus, 0), SHORTCUT(KP_Subtract, 0),
	uMENUITEM(_("10% zoom"), ACTMOD(ACT_ZOOM, -10)),
		SHORTCUT(1, 0), SHORTCUT(KP_1, 0),
	uMENUITEM(_("25% zoom"), ACTMOD(ACT_ZOOM, -4)),
		SHORTCUT(2, 0), SHORTCUT(KP_2, 0),
	uMENUITEM(_("50% zoom"), ACTMOD(ACT_ZOOM, -2)),
		SHORTCUT(3, 0), SHORTCUT(KP_3, 0),
	uMENUITEM(_("100% zoom"), ACTMOD(ACT_ZOOM, 1)),
		SHORTCUT(4, 0), SHORTCUT(KP_4, 0),
	uMENUITEM(_("400% zoom"), ACTMOD(ACT_ZOOM, 4)),
		SHORTCUT(5, 0), SHORTCUT(KP_5, 0),
	uMENUITEM(_("600% zoom"), ACTMOD(ACT_ZOOM, 6)),
		SHORTCUT0,
	uMENUITEM(_("800% zoom"), ACTMOD(ACT_ZOOM, 8)),
		SHORTCUT(6, 0), SHORTCUT(KP_6, 0),
	uMENUITEM(_("1000% zoom"), ACTMOD(ACT_ZOOM, 10)),
		SHORTCUT0,
	uMENUITEM(_("1200% zoom"), ACTMOD(ACT_ZOOM, 12)),
		SHORTCUT(7, 0), SHORTCUT(KP_7, 0),
	uMENUITEM(_("1600% zoom"), ACTMOD(ACT_ZOOM, 16)),
		SHORTCUT(8, 0), SHORTCUT(KP_8, 0),
	uMENUITEM(_("2000% zoom"), ACTMOD(ACT_ZOOM, 20)),
		SHORTCUT(9, 0), SHORTCUT(KP_9, 0),
	uMENUITEM(_("4000% zoom"), ACTMOD(ACT_ZOOM, 40)),
		SHORTCUT0,
	uMENUITEM(_("8000% zoom"), ACTMOD(ACT_ZOOM, 80)),
		SHORTCUT0,
	uMENUITEM(_("10% opacity"), ACTMOD(ACT_OPAC, 1)),
		SHORTCUT(1, C), SHORTCUT(KP_1, C),
	uMENUITEM(_("20% opacity"), ACTMOD(ACT_OPAC, 2)),
		SHORTCUT(2, C), SHORTCUT(KP_2, C),
	uMENUITEM(_("30% opacity"), ACTMOD(ACT_OPAC, 3)),
		SHORTCUT(3, C), SHORTCUT(KP_3, C),
	uMENUITEM(_("40% opacity"), ACTMOD(ACT_OPAC, 4)),
		SHORTCUT(4, C), SHORTCUT(KP_4, C),
	uMENUITEM(_("50% opacity"), ACTMOD(ACT_OPAC, 5)),
		SHORTCUT(5, C), SHORTCUT(KP_5, C),
	uMENUITEM(_("60% opacity"), ACTMOD(ACT_OPAC, 6)),
		SHORTCUT(6, C), SHORTCUT(KP_6, C),
	uMENUITEM(_("70% opacity"), ACTMOD(ACT_OPAC, 7)),
		SHORTCUT(7, C), SHORTCUT(KP_7, C),
	uMENUITEM(_("80% opacity"), ACTMOD(ACT_OPAC, 8)),
		SHORTCUT(8, C), SHORTCUT(KP_8, C),
	uMENUITEM(_("90% opacity"), ACTMOD(ACT_OPAC, 9)),
		SHORTCUT(9, C), SHORTCUT(KP_9, C),
	uMENUITEM(_("100% opacity"), ACTMOD(ACT_OPAC, 10)),
		SHORTCUT(0, C), SHORTCUT(KP_0, C),
	uMENUITEM(_("Increase opacity"), ACTMOD(ACT_OPAC, 0)),
		SHORTCUT(plus, C), SHORTCUT(KP_Add, C),
	uMENUITEM(_("Decrease opacity"), ACTMOD(ACT_OPAC, -1)),
		SHORTCUT(minus, C), SHORTCUT(KP_Subtract, C),
	uMENUITEM(_("Draw open arrow head"), ACTMOD(ACT_ARROW, 2)),
		SHORTCUT(a, 0),
	uMENUITEM(_("Draw closed arrow head"), ACTMOD(ACT_ARROW, 3)),
		SHORTCUT(s, 0),
	uMENUITEM(_("Previous colour A"), ACTMOD(ACT_A, -1)),
		SHORTCUT(bracketleft, 0),
	uMENUITEM(_("Next colour A"), ACTMOD(ACT_A, 1)),
		SHORTCUT(bracketright, 0),
	uMENUITEM(_("Previous colour B"), ACTMOD(ACT_B, -1)),
		SHORTCUT(bracketleft, S), SHORTCUT(braceleft, S),
	uMENUITEM(_("Next colour B"), ACTMOD(ACT_B, 1)),
		SHORTCUT(bracketright, S), SHORTCUT(braceright, S),
	uMENUITEM(_("Previous pattern"), ACTMOD(ACT_PAT, -1)),
		SHORTCUT0,
	uMENUITEM(_("Next pattern"), ACTMOD(ACT_PAT, 1)),
		SHORTCUT0,
	uMENUITEM(_("Larger brush"), ACTMOD(ACT_SIZE, 1)),
		SHORTCUT0,
	uMENUITEM(_("Smaller brush"), ACTMOD(ACT_SIZE, -1)),
		SHORTCUT0,
	uMENUITEM(_("View window - Zoom in"), ACTMOD(ACT_VWZOOM, 0)),
		SHORTCUT(plus, S), SHORTCUT(KP_Add, S),
	uMENUITEM(_("View window - Zoom out"), ACTMOD(ACT_VWZOOM, -1)),
		SHORTCUT(minus, S), SHORTCUT(KP_Subtract, S),
///	FIXED KEYS
	uMENUITEM(NULL, ACTMOD(ACT_QUIT, 0)),
		SHORTCUT(q, 0), SHORTCUT(q, S), SHORTCUT(q, A),
		SHORTCUT(q, CS), SHORTCUT(q, CA),
		SHORTCUT(q, SA), SHORTCUT(q, CSA),
	uMENUITEM(NULL, ACTMOD(ACT_SEL_MOVE, 5)),
		SHORTCUT(Left, S), SHORTCUT(KP_Left, S),
	uMENUITEM(NULL, ACTMOD(ACT_SEL_MOVE, 7)),
		SHORTCUT(Right, S), SHORTCUT(KP_Right, S),
	uMENUITEM(NULL, ACTMOD(ACT_SEL_MOVE, 3)),
		SHORTCUT(Down, S), SHORTCUT(KP_Down, S),
	uMENUITEM(NULL, ACTMOD(ACT_SEL_MOVE, 9)),
		SHORTCUT(Up, S), SHORTCUT(KP_Up, S),
	uMENUITEM(NULL, ACTMOD(ACT_SEL_MOVE, 4)),
		SHORTCUT(Left, 0), SHORTCUT(KP_Left, 0),
	uMENUITEM(NULL, ACTMOD(ACT_SEL_MOVE, 6)),
		SHORTCUT(Right, 0), SHORTCUT(KP_Right, 0),
	uMENUITEM(NULL, ACTMOD(ACT_SEL_MOVE, 2)),
		SHORTCUT(Down, 0), SHORTCUT(KP_Down, 0),
	uMENUITEM(NULL, ACTMOD(ACT_SEL_MOVE, 8)),
		SHORTCUT(Up, 0), SHORTCUT(KP_Up, 0),
	uMENUITEM(NULL, ACTMOD(ACT_LR_MOVE, 5)),
		SHORTCUT(Left, CS), SHORTCUT(KP_Left, CS),
	uMENUITEM(NULL, ACTMOD(ACT_LR_MOVE, 7)),
		SHORTCUT(Right, CS), SHORTCUT(KP_Right, CS),
	uMENUITEM(NULL, ACTMOD(ACT_LR_MOVE, 3)),
		SHORTCUT(Down, CS), SHORTCUT(KP_Down, CS),
	uMENUITEM(NULL, ACTMOD(ACT_LR_MOVE, 9)),
		SHORTCUT(Up, CS), SHORTCUT(KP_Up, CS),
	uMENUITEM(NULL, ACTMOD(ACT_LR_MOVE, 4)),
		SHORTCUT(Left, C), SHORTCUT(KP_Left, C),
	uMENUITEM(NULL, ACTMOD(ACT_LR_MOVE, 6)),
		SHORTCUT(Right, C), SHORTCUT(KP_Right, C),
	uMENUITEM(NULL, ACTMOD(ACT_LR_MOVE, 2)),
		SHORTCUT(Down, C), SHORTCUT(KP_Down, C),
	uMENUITEM(NULL, ACTMOD(ACT_LR_MOVE, 8)),
		SHORTCUT(Up, C), SHORTCUT(KP_Up, C),
	uMENUITEM(_("Previous layer"), ACTMOD(ACT_LR_SEL, -1)),
		SHORTCUT(Page_Down, C), SHORTCUT(KP_Page_Down, C),
	uMENUITEM(_("Next layer"), ACTMOD(ACT_LR_SEL, 1)),
		SHORTCUT(Page_Up, C), SHORTCUT(KP_Page_Up, C),
	uMENUITEM(NULL, ACTMOD(ACT_SPLDEL, 0)),
		SHORTCUT(Delete, C), SHORTCUT(KP_Delete, C),
	uMENUITEM(NULL, ACTMOD(ACT_ESC, 0)),
		SHORTCUT(Escape, 0), SHORTCUT(Escape, A),
	uMENUITEM(NULL, ACTMOD(ACT_COMMIT, 0)),
		SHORTCUT(Return, 0), SHORTCUT(Return, C),
		SHORTCUT(Return, A), SHORTCUT(Return, CA),
		SHORTCUT(KP_Enter, 0), SHORTCUT(KP_Enter, C),
		SHORTCUT(KP_Enter, A), SHORTCUT(KP_Enter, CA),
	uMENUITEM(NULL, ACTMOD(ACT_COMMIT, 1)),
		SHORTCUT(Return, S), SHORTCUT(Return, CS),
		SHORTCUT(Return, SA), SHORTCUT(Return, CSA),
		SHORTCUT(KP_Enter, S), SHORTCUT(KP_Enter, CS),
		SHORTCUT(KP_Enter, SA), SHORTCUT(KP_Enter, CSA),
	uMENUITEM(NULL, ACTMOD(ACT_RCLICK, 0)),
		SHORTCUT(BackSpace, 0), SHORTCUT(BackSpace, C),
		SHORTCUT(BackSpace, S), SHORTCUT(BackSpace, A),
		SHORTCUT(BackSpace, CS), SHORTCUT(BackSpace, CA),
		SHORTCUT(BackSpace, SA), SHORTCUT(BackSpace, CSA),
	RET
};

int key_action(key_ext *key, int toggle)
{
	main_dd *dt = GET_DDATA(main_window_);
	void *v, **slot;
	int act_m;

	cmd_setv(main_keys, key, KEYMAP_KEY);
	slot = dt->keyslot;
	// Leave unmapped key to be handled elsewhere
	if (!slot) act_m = 0;
	// Do nothing if slot is insensitive
	else if (!cmd_checkv(slot, SLOT_SENSITIVE)) act_m = ACTMOD_DUMMY;
	// Activate toggleable widget if allowed
	else if (toggle && (v = slot_data(slot, dt)))
	{
		cmd_set(slot, cmd_checkv(slot, SLOT_RADIO) || !*(int *)v);
		act_m = ACTMOD_DUMMY;
	}
	else act_m = TOOL_ID(slot);
	return (act_m);
}

int dock_focused()
{
	return (cmd_checkv(dock_book, SLOT_FOCUSED));
}

static int handle_keypress(main_dd *dt, void **wdata, int what, void **where,
	key_ext *keydata)
{
	int act_m = key_action(keydata, TRUE);

	if (!act_m) return (FALSE);

	if (act_m != ACTMOD_DUMMY)
		action_dispatch(act_m >> 16, (act_m & 0xFFFF) - 0x8000, 0, TRUE);
	return (TRUE);
}

static void draw_arrow(int mode)
{
	int i, xa1, xa2, ya1, ya2, minx, maxx, miny, maxy, w, h;
	double uvx, uvy;	// Line length & unit vector lengths
	int oldmode = mem_undo_opacity;
	grad_info svgrad;


	if (!((tool_type == TOOL_LINE) && (line_status != LINE_NONE) &&
		((line_x1 != line_x2) || (line_y1 != line_y2)))) return;
	svgrad = gradient[mem_channel];
	line_to_gradient();

	// Calculate 2 coords for arrow corners
	uvy = sqrt((line_x1 - line_x2) * (line_x1 - line_x2) +
		(line_y1 - line_y2) * (line_y1 - line_y2));
	uvx = (line_x1 - line_x2) / uvy;
	uvy = (line_y1 - line_y2) / uvy;

	xa1 = rint(line_x2 + tool_flow * (uvx - uvy * 0.5));
	xa2 = rint(line_x2 + tool_flow * (uvx + uvy * 0.5));
	ya1 = rint(line_y2 + tool_flow * (uvy + uvx * 0.5));
	ya2 = rint(line_y2 + tool_flow * (uvy - uvx * 0.5));

// !!! Call this, or let undo engine do it?
//	mem_undo_prepare();
	pen_down = 0;
	do_tool_action(TC_LINE_ARROW, line_x2, line_y2, MAX_PRESSURE);
	line_status = LINE_LINE;

	// Draw arrow lines & circles
	mem_undo_opacity = TRUE;
	f_circle(xa1, ya1, tool_size);
	f_circle(xa2, ya2, tool_size);
	tline(xa1, ya1, line_x2, line_y2, tool_size);
	tline(xa2, ya2, line_x2, line_y2, tool_size);

	if (mode == 3)
	{
		// Draw 3rd line and fill arrowhead
		tline(xa1, ya1, xa2, ya2, tool_size );
		poly_points = 0;
		poly_smooth = FALSE;
		poly_add(line_x2, line_y2);
		poly_add(xa1, ya1);
		poly_add(xa2, ya2);
		poly_paint();
		poly_points = 0;
	}
	mem_undo_opacity = oldmode;
	gradient[mem_channel] = svgrad;
	mem_undo_prepare();
	pen_down = 0;

	// Update screen areas
	minx = xa1 < xa2 ? xa1 : xa2;
	if (minx > line_x2) minx = line_x2;
	maxx = xa1 > xa2 ? xa1 : xa2;
	if (maxx < line_x2) maxx = line_x2;

	miny = ya1 < ya2 ? ya1 : ya2;
	if (miny > line_y2) miny = line_y2;
	maxy = ya1 > ya2 ? ya1 : ya2;
	if (maxy < line_y2) maxy = line_y2;

	i = (tool_size + 1) >> 1;
	minx -= i; miny -= i; maxx += i; maxy += i;

	w = maxx - minx + 1;
	h = maxy - miny + 1;

	update_stuff(UPD_IMGP);
	lr_update_area(layer_selected, minx, miny, w, h);
	frames_image_changed();	// The Animation editor shows the line too
}

int check_for_changes()			// 1=STOP, 2=IGNORE, -10=NOT CHANGED
{
	if (!mem_changed) return (-10);
	return (alert_box(_("Warning"),
		_("This canvas/palette contains changes that have not been saved.  Do you really want to lose these changes?"),
		_("Cancel Operation"), _("Lose Changes"), NULL));
}

void var_init()
{
	inilist *ilp;

	/* Load listed settings */
	for (ilp = ini_bool; ilp->name; ilp++)
		*(ilp->var) = inifile_get_gboolean(ilp->name, ilp->defv);
	for (ilp = ini_int; ilp->name; ilp++)
		*(ilp->var) = inifile_get_gint32(ilp->name, ilp->defv);
	if ((cs_tension_pct < 1) || (cs_tension_pct > 100)) cs_tension_pct = 25;

	/* Initialize undo memory space */
	if (mem_undo_limit <= 0)
	{
		unsigned mem = sys_mem_size();
		/* Limit usable space to 2 Gb on 32-bit systems */
		if ((sizeof(void *) <= 4) && (mem > 2048)) mem = 2048;
		/* Take 1/4 of memory space, rounded up to nearest 32 Mb */
		mem_undo_limit = ((mem / 4) + 31) & ~31;
		/* But no less than 32 Mb */
		if (!mem_undo_limit) mem_undo_limit = 32;
	}

#ifdef U_TIFF
	/* Load TIFF types */
	{
		int i, tr, ti, tb;
		tr = inifile_get_gint32("tiffTypeRGB", 1 /* COMPRESSION_NONE */);
		ti = inifile_get_gint32("tiffTypeI", 1 /* COMPRESSION_NONE */);
		tb = inifile_get_gint32("tiffTypeBW", 1 /* COMPRESSION_NONE */);
		init_tiff_formats();
		for (i = 0; tiff_formats[i].name; i++)
		{
			if (tiff_formats[i].id == tr) tiff_rtype = i;
			if (tiff_formats[i].id == ti) tiff_itype = i;
			if (tiff_formats[i].id == tb) tiff_btype = i;
		}
	}
#endif
}

void string_init()
{
	int i;

	for (i = 0; i < NUM_CHANNELS + 1; i++)
		allchannames[i] = channames[i] = __(channames_[i]);
	channames[CHN_IMAGE] = "";
	for (i = 0; i < NUM_CSPACES; i++)
		cspnames[i] = __(cspnames_[i]);
}

static void toggle_dock(int state);

static void delete_event(main_dd *dt, void **wdata)
{
	inilist *ilp;
	int i;

	i = layers_total ? check_layers_for_changes() : check_for_changes();
	if (i == -10)
	{
		i = 2;
		if (inifile_get_gboolean("exitToggle", FALSE))
			i = alert_box(app_title(), _("Do you really want to quit?"),
				_("NO"), _("YES"), NULL);
	}
	if (i != 2) return; // Cancel quitting

	autosave_discard(); // Normal end: no recovery file left

	/* Store listed settings */
	for (ilp = ini_bool; ilp->name; ilp++)
		inifile_set_gboolean(ilp->name, *(ilp->var));
	for (ilp = ini_int; ilp->name; ilp++)
		inifile_set_gint32(ilp->name, *(ilp->var));

#ifdef U_TIFF
	/* Store TIFF types */
	inifile_set_gint32("tiffTypeRGB", tiff_formats[tiff_rtype].id);
	inifile_set_gint32("tiffTypeI", tiff_formats[tiff_itype].id);
	inifile_set_gint32("tiffTypeBW", tiff_formats[tiff_btype].id);
#endif

	update_recent_files(TRUE); // Store the list

	if (files_passed <= 1) inifile_set_gboolean("showDock", show_dock);
	toggle_dock(FALSE); // To remember dock size

	// Get rid of extra windows + remember positions
	/* Whether the Settings & Layers panel was open when the app closes
	 * (as opposed to closed mid-session by the user, which shouldn't
	 * trigger auto-reopening it next time) - checked *before*
	 * delete_panel_window() below hides it, since after that it would
	 * always read as not-visible. panel_window_ itself is declared much
	 * further down in this file (near its construction) - not yet
	 * visible at this point without this extern. */
	{
		extern void **panel_window_;
		inifile_set_gboolean("panelShown", gtk_widget_get_visible(
			GTK_WIDGET(GET_WINDOW(panel_window_)[0])));
	}
	delete_panel_window();

	run_destroy(wdata);
}

#if GTK_MAJOR_VERSION == 2
#ifndef GDK_KEY_space
#define GDK_KEY_space GDK_space
#endif
#endif

/* Space held down: left button drag pans the image (see canvas_pan) */
static int space_held;
/* The release of Space is sometimes never seen (the log of the key shows long
 * series of repeated presses, then nothing). While the key is down the system
 * repeats it: when it has been seen repeating and the repeats stopped for a
 * while, the key is up */
static gint64 space_stamp;	// Last press of Space, microseconds
static gint64 space_rel_stamp;	// Last release of Space
static int space_repeat;	// This system repeats keys
static gint64 space_delay = 570000;	// Time before the repeats begin (learned)
static int space_first;		// The last press began a hold
static guint space_timer;

static int pan_active;
static int pan_cur; // 0 normal, 1 open hand (Space), 2 dragging

static void pan_cursor_update()
{
	int want = pan_active ? 2 :
		(space_held && !mouse_left_canvas) ? 1 : 0;

	if (want == pan_cur) return;
	pan_cur = want;
	if (want) cmd_cursor(drawing_canvas, want == 2 ? move_cursor : grab_cursor);
	else set_cursor(NULL);
	/* Sent to the screen at once, not when the main loop gets to it */
	gdk_display_flush(gdk_display_get_default());
}

/* Space held, but its repeats stopped: the release was lost. The limit comes
 * from the delay of the repeats of this system */
static int space_lost()
{
	gint64 lim = space_delay * 14 / 10;

	if (lim < 400000) lim = 400000;
	if (lim > 1000000) lim = 1000000;
	return (space_held && space_repeat && !pan_active &&
		(g_get_monotonic_time() - space_stamp > lim));
}

static gboolean space_watch(gpointer data)
{
	if (space_lost())
	{
		space_held = FALSE;
		pan_cursor_update();
	}
	if (space_held) return (TRUE);
	space_timer = 0;
	return (FALSE);
}

static void space_event_filter(GdkEvent *ev, gpointer data)
{
	if ((ev->type == GDK_KEY_PRESS) || (ev->type == GDK_KEY_RELEASE))
	{
		GdkEventKey *k = (GdkEventKey *)ev;

		if (k->keyval == GDK_KEY_space)
		{
			GtkWidget *w = gtk_get_event_widget(ev), *f = NULL;

			/* Releasing Space always ends the panning mode, whichever window
			 * (or field) gets the key: else the mode could stay on */
			if (ev->type == GDK_KEY_RELEASE)
				space_rel_stamp = g_get_monotonic_time();
			else
			{
				gint64 now = g_get_monotonic_time();

				/* A press while held, or just after a release: the key repeats */
				if (space_held || (now - space_rel_stamp < 100000))
					space_repeat = TRUE;
				/* The first repeat tells the delay of this system */
				if (space_held && space_first && (now - space_stamp > 150000) &&
					(now - space_stamp < 1500000))
					space_delay = now - space_stamp;
				space_first = !space_held;
				space_stamp = now;
			}
			if ((ev->type == GDK_KEY_RELEASE) && space_held)
			{
				space_held = FALSE;
				pan_cursor_update();
			}

			if (w) w = gtk_widget_get_toplevel(w);
			if (w && GTK_IS_WINDOW(w)) f = gtk_window_get_focus(GTK_WINDOW(w));
			/* The Animation editor, when docked here, keeps Space for
			 * itself: it plays and stops there instead of panning */
			if ((ev->type == GDK_KEY_PRESS) && frames_space_key(f)) return;
			/* Leave Space alone in text fields, and in the other windows
			 * (the animation window uses it to play and stop) */
			if (!(f && (GTK_IS_EDITABLE(f) || GTK_IS_TEXT_VIEW(f))) &&
				(!w || !main_window_ || (w == GTK_WIDGET(GET_WINDOW(main_window_)[0]))))
			{
				space_held = (ev->type == GDK_KEY_PRESS);
				if (space_held && !space_timer)
					space_timer = threads_timeout_add(100, space_watch, NULL);
				pan_cursor_update();
				/* Over the canvas, Space does nothing else */
				if (!mouse_left_canvas && (pan_cur || is_tracking)) return;
			}
		}
	}
	else if ((ev->type == GDK_FOCUS_CHANGE) && !((GdkEventFocus *)ev)->in)
		{ space_held = FALSE; pan_cursor_update(); }
	gtk_main_do_event(ev);
}

/* Panning with the middle button (see canvas_pan) */
static gint64 pan_stamp;	// Time of last press/release, in microseconds

static void canvas_scroll(main_dd *dt, void **wdata, int what, void **where,
	scroll_ext *scroll)
{
	/* Pressing the wheel often nudges it too: no zooming while panning,
	 * nor right after it */
	if (pan_active || (g_get_monotonic_time() - pan_stamp < 250000))
	{
		scroll->xscroll = scroll->yscroll = 0;
		return;
	}
	if (scroll_zoom)
	{
		action_dispatch(origin_slot(where) == drawing_canvas ?
			ACT_ZOOM : ACT_VWZOOM, scroll->yscroll > 0 ? -1 : 0,
			FALSE, TRUE);
		scroll->xscroll = scroll->yscroll = 0;
	}
	else if (scroll->state & _Cmask) /* Convert up-down into left-right */
	{
		scroll->xscroll = scroll->yscroll;
		scroll->yscroll = 0;
	}
}


void grad_stroke(int x, int y)
{
	grad_info *grad = gradient + mem_channel;
	double d, stroke;
	int i, j;

	/* No usable gradient */
	if (grad->wmode == GRAD_MODE_NONE) return;

	if (!pen_down || (tool_type > TOOL_SPRAY)) /* Begin stroke */
	{
		grad_path = grad->xv = grad->yv = 0.0;
	}
	else /* Continue stroke */
	{
		i = x - tool_ox; j = y - tool_oy;
		stroke = sqrt(i * i + j * j);
		/* First step - anchor rear end */
		if (grad_path == 0.0)
		{
			d = tool_size * 0.5 / stroke;
			grad_x0 = tool_ox - i * d;
			grad_y0 = tool_oy - j * d;
		}
		/* Scalar product */
		d = (tool_ox - grad_x0) * (x - tool_ox) +
			(tool_oy - grad_y0) * (y - tool_oy);
		if (d < 0.0) /* Going backward - flip rear */
		{
			d = tool_size * 0.5 / stroke;
			grad_x0 = x - i * d;
			grad_y0 = y - j * d;
			grad_path += tool_size + stroke;
		}
		else /* Going forward or sideways - drag rear */
		{
			stroke = sqrt((x - grad_x0) * (x - grad_x0) +
				(y - grad_y0) * (y - grad_y0));
			d = tool_size * 0.5 / stroke;
			grad_x0 = x + (grad_x0 - x) * d;
			grad_y0 = y + (grad_y0 - y) * d;
			grad_path += stroke - tool_size * 0.5;
		}
		d = 2.0 / (double)tool_size;
		grad->xv = (x - grad_x0) * d;
		grad->yv = (y - grad_y0) * d;
	}
}

#define GF_UPDATE 1
#define GF_REDRAW 2
#define GF_DRAW   4

static void do_grad_action(int cmd, int x, int y)
{
	grad_info *grad = gradient + mem_channel;
	int old[4], prev = grad->status, upd = 0;

	copy4(old, grad->xy);
	switch (cmd)
	{
	case TC_GRAD_START:
		grad->xy[0] = grad->xy[2] = x;
		grad->xy[1] = grad->xy[3] = y;
		grad->status = GRAD_END;
		upd = GF_UPDATE | GF_DRAW;
		break;
	case TC_GRAD_PICK0:
		grad->status = GRAD_START;
		// Fallthrough
	case TC_GRAD_SET0:
		grad->xy[0] = x;
		grad->xy[1] = y;
		if (cmd == TC_GRAD_SET0) prev = grad->status = GRAD_DONE;
		upd = GF_UPDATE | GF_REDRAW;
		break;
	case TC_GRAD_PICK1:
		grad->status = GRAD_END;
		// Fallthrough
	case TC_GRAD_SET1:
		grad->xy[2] = x;
		grad->xy[3] = y;
		if (cmd == TC_GRAD_SET1) prev = grad->status = GRAD_DONE;
		upd = GF_UPDATE | GF_REDRAW;
		break;
	case TC_GRAD_DRAG0: case TC_GRAD_DRAG1:
	{
		int *xy = grad->xy + (cmd == TC_GRAD_DRAG0 ? 0 : 2);
		if ((xy[0] != x) || (xy[1] != y))
		{
			xy[0] = x;
			xy[1] = y;
			upd = GF_UPDATE | GF_REDRAW;
		}
		break;
	}
	case TC_GRAD_CLEAR:
		grad->status = GRAD_NONE;
		upd = GF_UPDATE | GF_DRAW;
		break;
	}

	if (upd & GF_UPDATE) grad_update(grad);
	if (upd & (GF_REDRAW | GF_DRAW))
	{
		if ((prev == GRAD_DONE) && grad_opacity)
			cmd_repaint(drawing_canvas);
		else repaint_grad(upd & GF_REDRAW ? old : NULL);
	}
}

static int grad_action(int count, int button, int x, int y)
{
	grad_info *grad = gradient + mem_channel;
	int i, j, cmd = TC_NONE;

	/* Left click sets points and picks them up again */
	if ((count == 1) && (button == 1))
	{
		/* Start anew */
		if (grad->status == GRAD_NONE) cmd = TC_GRAD_START;
		/* Place starting point */
		else if (grad->status == GRAD_START) cmd = TC_GRAD_SET0;
		/* Place end point */
		else if (grad->status == GRAD_END) cmd = TC_GRAD_SET1;
		/* Pick up nearest end */
		else if (grad->status == GRAD_DONE)
		{
			i = (x - grad->xy[0]) * (x - grad->xy[0]) +
				(y - grad->xy[1]) * (y - grad->xy[1]);
			j = (x - grad->xy[2]) * (x - grad->xy[2]) +
				(y - grad->xy[3]) * (y - grad->xy[3]);
			cmd = i < j ? TC_GRAD_PICK0 : TC_GRAD_PICK1;
		}
	}

	/* Everything but left click is irrelevant when no gradient */
	else if (grad->status == GRAD_NONE);

	/* Right click deletes the gradient */
	else if (count == 1) cmd = TC_GRAD_CLEAR; /* button != 1 */

	/* Motion is irrelevant with gradient in place */
	else if (grad->status == GRAD_DONE);

	/* Motion drags points around */
	else if (!count)
		cmd = grad->status == GRAD_START ? TC_GRAD_DRAG0 : TC_GRAD_DRAG1;

	return (cmd);
}

/* Pick color A/B from canvas, or use one given */
static int pick_color(int ox, int oy, int ab, int area[4], int pixel)
{
	int rgba = RGBA_mode && (mem_channel == CHN_IMAGE);
	int upd = 0, alpha = 255; // opaque

	if (pixel < 0) // If no pixel value is given
	{
		/* Default alpha */
		alpha = channel_col_[ab][CHN_ALPHA];
		/* Average brush or selection area on double click */
		while (area)
		{
			int rect[4];

			/* Clip to image */
			copy4(rect, area);
			rect[2] += rect[0];
			rect[3] += rect[1];
			if (!clip(rect, 0, 0, mem_width, mem_height, rect)) break;
			/* Average utility channel */
			if (mem_channel != CHN_IMAGE) pixel = average_channel(
				mem_img[mem_channel], mem_width, rect);
			if (MEM_BPP != 3) break;
			/* Average alpha if needed */
			if (rgba && mem_img[CHN_ALPHA]) alpha = average_channel(
				mem_img[CHN_ALPHA], mem_width, rect);
			/* Average image channel as RGBA or RGB */
			pixel = average_pixels(mem_img[CHN_IMAGE],
				rgba && alpha && !channel_dis[CHN_ALPHA] ?
				mem_img[CHN_ALPHA] : NULL, mem_width, rect);
			break;
		}
		/* Failing that, just pick color from image */
		if (pixel < 0)
		{
			pixel = get_pixel(ox, oy);
			if (mem_img[CHN_ALPHA])
				alpha = mem_img[CHN_ALPHA][mem_width * oy + ox];
		}
	}

	if (rgba)
	{
		upd = channel_col_[ab][CHN_ALPHA] ^ alpha;
		channel_col_[ab][CHN_ALPHA] = alpha;
	}

	if (mem_channel != CHN_IMAGE)
	{
		upd |= channel_col_[ab][mem_channel] ^ pixel;
		channel_col_[ab][mem_channel] = pixel;
	}
	else if (mem_img_bpp == 1)
	{
		upd |= mem_col_[ab] ^ pixel;
		mem_col_[ab] = pixel;
		mem_col_24[ab] = mem_pal[pixel];
	}
	else
	{
		png_color *col = mem_col_24 + ab;

		upd |= PNG_2_INT(*col) ^ pixel;
		col->red = INT_2_R(pixel);
		col->green = INT_2_G(pixel);
		col->blue = INT_2_B(pixel);
	}
	return (upd);
}

static void tool_done()
{
	tint_mode[2] = 0; // Paranoia
	clone_status &= CLONE_ABS;
	pen_down = 0;
	if (col_reverse)
	{
		col_reverse = FALSE;
		mem_swap_cols(FALSE);
	}

	mem_undo_prepare();
}

static int get_bkg(int xc, int yc, int dclick);

static inline int xmmod(int x, int y)
{
	return (x - (x % y));
}

/* Mouse event from button/motion on the canvas */
static void mouse_event(mouse_ext *m, int mflag, int dx, int dy)
{
	static int tool_fix, tool_fixv;	// Fixate on axis
	int new_cursor;
	int i, x0, y0, ox, oy;
	int x, y, cmd;
	int zoom = 1, scale = 1;


	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);

	x0 = floor_div((m->x - margin_main_x) * zoom, scale) + dx;
	y0 = floor_div((m->y - margin_main_y) * zoom, scale) + dy;

	ox = x0 < 0 ? 0 : x0 >= mem_width ? mem_width - 1 : x0;
	oy = y0 < 0 ? 0 : y0 >= mem_height ? mem_height - 1 : y0;

	/* Rectangular selection: is the press on a handle, or inside? */
	if ((tool_type == TOOL_SELECT) && (m->button == 1) && (m->count > 0))
	{
		int vx = m->x - margin_main_x + floor_div(dx * scale, zoom),
			vy = m->y - margin_main_y + floor_div(dy * scale, zoom);

		sel_grab = marq_status == MARQUEE_DONE ? sel_handle_at(vx, vy) : -1;
	}
	if (sel_grab >= 0) sel_free = !!(m->state & _Smask);

	if (!mflag) /* Coordinate fixation */
	{
		if (!(m->state & _Smask)) tool_fix = 0;
		else if (!(m->state & _Cmask)) /* Shift */
		{
			if (tool_fix != 1) tool_fixv = x0;
			tool_fix = 1;
		}
		else /* Ctrl+Shift */
		{
			if (tool_fix != 2) tool_fixv = y0;
			tool_fix = 2;
		}
	}
	/* No use when moving cursor by keyboard */
	else if (!m->count) tool_fix = 0;

	if (!tool_fix || (sel_grab >= 0));
	/* For rectangular selection it makes sense to fix its width/height */
	else if ((tool_type == TOOL_SELECT) && (m->button == 1) &&
		((marq_status == MARQUEE_DONE) || (marq_status == MARQUEE_SELECTING)))
	{
		if (tool_fix == 1) x0 = marq_x2;
		else y0 = marq_y2;
	}
	else if (tool_fix == 1) x0 = tool_fixv;
	else /* if (tool_fix == 2) */ y0 = tool_fixv;

	x = x0; y = y0;
	if (tgrid_snap) /* Snap to grid */
	{
		int xy[2] = { x0, y0 };

		/* For everything but rectangular selection, snap with rounding
		 * feels more natural than with flooring - WJ */
		if (tool_type != TOOL_SELECT)
		{
			xy[0] += tgrid_dx >> 1;
			xy[1] += tgrid_dy >> 1;
		}
		snap_xy(xy);
		if ((x = x0 = xy[0]) < 0) x += xmmod(tgrid_dx - x - 1, tgrid_dx);
		if (x >= mem_width) x -= xmmod(tgrid_dx + x - mem_width, tgrid_dx);
		if ((y = y0 = xy[1]) < 0) y += xmmod(tgrid_dy - y - 1, tgrid_dy);
		if (y >= mem_height) y -= xmmod(tgrid_dy + y - mem_height, tgrid_dy);
	}

	x = x < 0 ? 0 : x >= mem_width ? mem_width - 1 : x;
	y = y < 0 ? 0 : y >= mem_height ? mem_height - 1 : y;

	/* The rotated rectangle selection: its handles and its inside */
	if ((tool_type == TOOL_POLYGON) && (m->button == 1))
	{
		if ((m->count < 0) && rr_grabbed())
		{
			rr_release();
			tool_done();
			update_menus();
			return;
		}
		if ((m->count > 0) && rr_press(x0, y0)) return;
		if (!m->count && rr_grabbed())
		{
			rr_drag(x0, y0, !!(m->state & _Smask));
			return;
		}
	}

	/* ****** Release-event-specific code ****** */

	if (m->count < 0)
	{
		cmd = TC_NONE;
		if ((tool_type == TOOL_LINE) && (m->button == 1) &&
			(line_status == LINE_START)) cmd = TC_LINE_NEXT;

		if (((tool_type == TOOL_SELECT) || (tool_type == TOOL_POLYGON)) &&
			(m->button == 1) && ((marq_status == MARQUEE_SELECTING) ||
			(marq_status == MARQUEE_PASTE_DRAG))) cmd = TC_SEL_STOP;

		// Finish off dragged polygon selection
		if ((tool_type == TOOL_POLYGON) && (poly_status == POLY_DRAGGING))
			cmd = TC_POLY_CLOSE;

		if (cmd != TC_NONE) do_tool_action(cmd, x, y, 0);

		tool_done();
		update_menus();

		return;
	}

	/* ****** Common click/motion handling code ****** */

	if ((m->state & _CSmask) == _Cmask)
	{
		/* Delete point from polygon */
		if ((m->button == 3) && (tool_type == TOOL_POLYGON))
		{
			if (m->count == 1) do_tool_action(TC_POLY_DEL, x, y, 0);
		}
		/* Delete last point from spline */
		else if ((m->button == 3) && (tool_type == TOOL_LINE) && line_curve)
		{
			if (m->count == 1) spline_del_last();
		}
		else if (m->button == 2) /* Auto-dither */
		{
			if ((mem_channel == CHN_IMAGE) && (mem_img_bpp == 3))
				pressed_dither_A();
		}
		/* Snap clone source to point */
		else if ((m->button == 1) && (tool_type == TOOL_CLONE))
		{
			clone_x = x;
			clone_y = y;
			clone_dx = clone_dy = 0;
			move_perim(x, y);
		}
		/* Set colour A/B */
		else if ((m->button == 1) || (m->button == 3))
		{
			int pix, rect[4];

			/* Pick color from tracing image when possible */
			pix = get_bkg(m->x + dx * scale, m->y + dy * scale,
				m->count == 2);

			/* Double click averages an area */
			rect[2] = 0;
			if (pix >= 0); // Got it from tracing image
			else if (m->count != 2); // No double click
			// Have brush square
			else if (!NO_PERIM(tool_type))
			{
				int ts2 = tool_size >> 1;
				rect[0] = ox - ts2; rect[1] = oy - ts2;
				rect[2] = rect[3] = tool_size;
			}
			// Have selection marquee
			else if ((marq_status > MARQUEE_NONE) &&
				(marq_status < MARQUEE_PASTE)) marquee_at(rect);

			if (pick_color(ox, oy,
				m->button == 3, // A for left, B for right
				rect[2] ? rect : NULL, // Area to average
				pix)) update_stuff(UPD_CAB);
		}
	}

	else if ((m->button == 2) || ((m->button == 3) && (m->state & _Smask)))
		set_zoom_centre(ox, oy);

	else if (tool_type == TOOL_GRADIENT)
	{
		cmd = grad_action(m->count, m->button, x0, y0);
		if (cmd != TC_NONE) do_grad_action(cmd, x0, y0);
	}

	/* Pure moves are handled elsewhere */
	else if (m->button)
	{
		cmd = tool_action(m->count, m->button, x, y);
		if (cmd != TC_NONE)
			do_tool_action(cmd | TCF_ONCE, x, y, m->pressure);
	}


	/* ****** Now to mouse-move-specific part ****** */

	/* A focus change caused by a click results in leave and enter events
	 * immediately followed by a click event, so the task to restore the
	 * tracking state then by necessity falls to that click - WJ */
	if (!m->count || !is_tracking)
	{
		if ((poly_status == POLY_SELECTING) && !m->button)
			stretch_poly_line(x, y);

		if ((tool_type == TOOL_SELECT) || (tool_type == TOOL_POLYGON))
		{
			if (marq_status == MARQUEE_DONE)
			{
				/* Handles of the rectangle: the cursor tells what a drag does */
				static void ***const hcur[9] = { &corner_cursor[0],
					&side_cursor[1], &corner_cursor[1], &side_cursor[0],
					&side_cursor[0], &corner_cursor[2], &side_cursor[1],
					&corner_cursor[3], &move_cursor };

				i = tool_type == TOOL_SELECT ? sel_handle_at(
					m->x - margin_main_x + floor_div(dx * scale, zoom),
					m->y - margin_main_y + floor_div(dy * scale, zoom)) : -1;
				if (i != cursor_corner) // Stops excessive CPU/flickering
				{
					cursor_corner = i;
					set_cursor(i < 0 ? NULL : *hcur[i]);
				}
			}
			if ((tool_type == TOOL_POLYGON) && rr_valid())
			{
				/* The turned rectangle: same cursors, turned with it */
				static void ***const dcur[8] = { &side_cursor[0], &corner_cursor[3],
					&side_cursor[1], &corner_cursor[2], &side_cursor[0],
					&corner_cursor[0], &side_cursor[1], &corner_cursor[1] };

				if (!rr_grabbed())
				{
					i = rr_handle_at(x, y);
					if (i != cursor_corner)
					{
						cursor_corner = i;
						set_cursor(i < 0 ? NULL : i == 8 ? *(&move_cursor) :
							*dcur[rr_handle_dir(i)]);
					}
				}
			}
			if (marq_status >= MARQUEE_PASTE)
			{
				new_cursor = (x >= marq_x1) && (x <= marq_x2) &&
					(y >= marq_y1) && (y <= marq_y2); // Normal/4way
				if (new_cursor != cursor_corner) // Stops flickering on slow hardware
					set_cursor((cursor_corner = new_cursor) ?
						move_cursor : NULL);
			}
		}
		update_xy_bar(x, y);

		/* TOOL PERIMETER BOX UPDATES */

		if ((tool_type == TOOL_CLONE) && !(clone_status & CLONE_DRAG))
		{
			if ((clone_status == CLONE_ABS) ||
				(clone_status == (CLONE_REL | CLONE_TRACK)))
			{
				/* Source stays put */
				clone_dx = clone_x - x;
				clone_dy = clone_y - y;
			}
			else
			{
				/* Source follows cursor */
				clone_x = x + clone_dx;
				clone_y = y + clone_dy;
			}
			clone_status = (!m->button && (m->state & _Cmask) ?
				CLONE_TRACK : 0) | (clone_status & CLONE_ABS);
		}

		move_perim(x, y);

		/* LINE UPDATES */

		if ((tool_type == TOOL_LINE) && (line_status == LINE_LINE) &&
			((line_x2 != x) || (line_y2 != y)))
		{
			int old[4];

			copy4(old, line_xy);
			line_x2 = x;
			line_y2 = y;
			repaint_line(old);
			if (line_curve) repaint_spline();
		}

		is_tracking = TRUE;
	}

	update_sel_bar(FALSE);
}

/* Middle button (or Space + left button) drags the zoomed image around (same as the scrollbars) */
static int pan_moved, pan_x0, pan_y0, pan_btn;

/* Returns TRUE if the event was used up by the panning */
static int canvas_pan(mouse_ext *m, int rm)
{
	/* Space held, but not repeating any more: its release was lost */
	if (space_lost())
	{
		space_held = FALSE;
		pan_cursor_update();
	}

	/* Press: start panning - with the middle button, or with the left
	 * button while Space is held - but not over a pasted area, which the
	 * middle button may drag, and not with Ctrl (auto-dither) */
	if ((m->count > 0) && !(m->state & _Cmask) &&
		(marq_status < MARQUEE_PASTE) &&
		((m->button == 2) || ((m->button == 1) && space_held)))
	{
		pan_btn = m->button;
		pan_active = TRUE;
		pan_stamp = g_get_monotonic_time();
		pan_moved = FALSE;
		pan_x0 = m->x;
		pan_y0 = m->y;
		pan_cursor_update();
		return (TRUE);
	}
	if (!pan_active) return (FALSE);

	if (m->count < 0) /* Release */
	{
		pan_active = FALSE;
		pan_stamp = g_get_monotonic_time();
		pan_cursor_update();
		if (pan_moved) return (TRUE);
		/* A plain middle click: behave as before (set zoom centre) */
		if (pan_btn == 2)
		{
			mouse_ext t = *m;
			t.count = 1;
			mouse_event(&t, rm & 1, 0, 0);
		}
		return (pan_btn == 1); // The release itself goes on as usual (middle)
	}

	if (!(m->state & (pan_btn == 1 ? _B1mask : _B2mask))) /* Button already up - release was missed */
	{
		pan_active = FALSE;
		pan_cursor_update();
		return (FALSE);
	}

	if (!m->count) /* Motion: keep the point under the cursor in place */
	{
		int d[2], mx[2];

		d[0] = pan_x0 - m->x;
		d[1] = pan_y0 - m->y;
		if (d[0] | d[1])
		{
			cmd_read(scrolledwindow_canvas, NULL);
			cmd_peekv(scrolledwindow_canvas, mx, sizeof(mx), CSCROLL_LIMITS);
			cvxy[0] = bounded(cvxy[0] + d[0], 0, mx[0]);
			cvxy[1] = bounded(cvxy[1] + d[1], 0, mx[1]);
			cmd_reset(scrolledwindow_canvas, NULL);
			pan_moved = TRUE;
		}
	}
	return (TRUE);
}

static int canvas_mouse(main_dd *dt, void **wdata, int what, void **where,
	mouse_ext *mouse)
{
	int rm = unreal_move;

	mouse_left_canvas = FALSE;

	/* Steal focus from dock window */
	if ((mouse->count > 0) && dock_focused())
		cmd_setv(main_window_, NULL, WINDOW_FOCUS);

	/* Skip synthetic mouse moves */
	if (!mouse->count)
	{
		if (unreal_move == 3)
		{
			unreal_move = 2;
			return (TRUE);
		}
		unreal_move = 0;
	}

	/* Do nothing if no image */
	if ((mouse->count >= 0) && !mem_img[CHN_IMAGE]) return (TRUE);

	/* If cursor got warped, will have another movement event to handle */
	if (!mouse->count && mouse->button && (tool_type == TOOL_SELECT) &&
		cmd_checkv(where, MOUSE_BOUND)) return (TRUE);

	pan_cursor_update();
	if (canvas_pan(mouse, rm)) return (mouse->count >= 0);

	mouse_event(mouse, rm & 1, 0, 0);

	return (mouse->count >= 0);
}

// Mouse enters/leaves the canvas
static void canvas_enter_leave(main_dd *dt, void **wdata, int what, void **where,
	void *enter)
{
	if (enter)
	{
		mouse_left_canvas = FALSE;
		pan_cursor_update();
		return;
	}
	/* If leaving canvas */
	/* Only do this if we have an image */
	if (!mem_img[CHN_IMAGE]) return;
	mouse_left_canvas = TRUE;
	pan_cursor_update();
	if (status_on[STATUS_CURSORXY])
		cmd_setv(label_bar[STATUS_CURSORXY], "", LABEL_VALUE);
	if (status_on[STATUS_PIXELRGB])
		cmd_setv(label_bar[STATUS_PIXELRGB], "", LABEL_VALUE);
	if (perim_status > 0) clear_perim(&perim_state);

	clone_status &= ~CLONE_TRACK; // No tracking w/o perimeter

	if (tool_type == TOOL_GRADIENT)
	{ 
		/* Let leave hide the dragged line */
		grad_info *grad = gradient + mem_channel;
		if ((grad->status == GRAD_START) || (grad->status == GRAD_END))
			repaint_grad(NULL);
	}

	if (((tool_type == TOOL_POLYGON) && (poly_status == POLY_SELECTING)) ||
		((tool_type == TOOL_LINE) && (line_status == LINE_LINE)))
		repaint_line(NULL);

	is_tracking = FALSE;
}

static int render_background(unsigned char *rgb, int x0, int y0, int wid, int hgt, int fwid)
{
	int i, j, k, scale, dx, dy, step, ii, jj, ii0, px, py;
	int xwid = 0, xhgt = 0, wid3 = wid * 3;

	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (!chequers_optimize) step = 8;
	else if (can_zoom < 1.0) step = 6;
	else
	{
		scale = rint(can_zoom);
		step = scale < 4 ? 6 : scale == 4 ? 8 : scale;
	}
	dx = x0 % step;
	dy = y0 % step;
	
	py = (x0 / step + y0 / step) & 1;
	if (hgt + dy > step)
	{
		jj = step - dy;
		xhgt = (hgt + dy) % step;
		if (!xhgt) xhgt = step;
		hgt -= xhgt;
		xhgt -= step;
	}
	else jj = hgt--;
	if (wid + dx > step)
	{
		ii0 = step - dx;
		xwid = (wid + dx) % step;
		if (!xwid) xwid = step;
		wid -= xwid;
		xwid -= step;
	}
	else ii0 = wid--;

	for (j = 0; ; jj += step)
	{
		if (j >= hgt)
		{
			if (j > hgt) break;
			jj += xhgt;
		}
		px = py;
		ii = ii0;
		for (i = 0; ; ii += step)
		{
			if (i >= wid)
			{
				if (i > wid) break;
				ii += xwid;
			}
			k = (ii - i) * 3;
			memset(rgb, greyz[px], k);
			rgb += k;
			px ^= 1;
			i = ii;
		}
		rgb += fwid - wid3;
		for(j++; j < jj; j++)
		{
			memcpy(rgb, rgb - fwid, wid3);
			rgb += fwid;
		}
		py ^= 1;
	}

	return (!chequers_optimize); // Request async_bk
}

/// TRACING IMAGE

unsigned char *bkg_rgb;
int bkg_x, bkg_y, bkg_w, bkg_h, bkg_scale, bkg_flag;

int config_bkg(int src)
{
	image_info *img;
	int l;

	if (!src) return (TRUE); // No change

	// Remove old
	free(bkg_rgb);
	bkg_rgb = NULL;
	bkg_w = bkg_h = 0;

	img = src == 2 ? &mem_image : src == 3 ? &mem_clip : NULL;
	if (!img || !img->img[CHN_IMAGE]) return (TRUE); // No image

	l = img->width * img->height;
	bkg_rgb = malloc(l * 3);
	if (!bkg_rgb) return (FALSE);

	if (img->bpp == 1)
		do_convert_rgb(0, 1, l, bkg_rgb, img->img[CHN_IMAGE], mem_pal);
	else memcpy(bkg_rgb, img->img[CHN_IMAGE], l * 3);
	bkg_w = img->width;
	bkg_h = img->height;
	return (TRUE);
}

static int render_bkg(rgbcontext *ctx)
{
	unsigned char *src, *dest;
	int i, x0, x, y, ty, w3, l3, d0, dd, adj, bs, rxy[4];
	int zoom = 1, scale = 1;


	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);

	bs = bkg_scale * zoom;
	adj = bs - scale > 0 ? bs - scale : 0;
	if (!clip(rxy, floor_div(bkg_x * scale + adj, bs) + margin_main_x,
		floor_div(bkg_y * scale + adj, bs) + margin_main_y,
		floor_div((bkg_x + bkg_w) * scale + adj, bs) + margin_main_x,
		floor_div((bkg_y + bkg_h) * scale + adj, bs) + margin_main_y,
		ctx->xy)) return (FALSE);

	w3 = (ctx->xy[2] - ctx->xy[0]) * 3;
	dest = ctx->rgb + (rxy[1] - ctx->xy[1]) * w3 + (rxy[0] - ctx->xy[0]) * 3;
	l3 = (rxy[2] - rxy[0]) * 3;

	d0 = (rxy[0] - margin_main_x) * bs;
	x0 = floor_div(d0, scale);
	d0 -= x0 * scale;
	x0 -= bkg_x;

	for (ty = -1 , i = rxy[1]; i < rxy[3]; i++)
	{
		y = floor_div((i - margin_main_y) * bs, scale) - bkg_y;
		if (y != ty)
		{
			src = bkg_rgb + (y * bkg_w + x0) * 3;
			for (dd = d0 , x = rxy[0]; x < rxy[2]; x++ , dest += 3)
			{
				dest[0] = src[0];
				dest[1] = src[1];
				dest[2] = src[2];
				for (dd += bs; dd >= scale; dd -= scale)
					src += 3;
			}
			ty = y;
			dest += w3 - l3;
		}
		else
		{
			memcpy(dest, dest - w3, l3);
			dest += w3;
		}
	}

	return (scale > 1); // Request async_bk
}

static int get_bkg(int xc, int yc, int dclick)
{
	int xb, yb, xi, yi, x, scale;

	/* No background / not RGB / wrong scale */
	if (!bkg_flag || (mem_channel != CHN_IMAGE) || (mem_img_bpp != 3) ||
		(can_zoom < 1.0)) return (-1);
	scale = rint(can_zoom);
	xi = floor_div(xc - margin_main_x, scale);
	yi = floor_div(yc - margin_main_y, scale);
	/* Inside image */
	if ((xi >= 0) && (xi < mem_width) && (yi >= 0) && (yi < mem_height))
	{
		/* Pixel must be transparent */
		x = mem_width * yi + xi;
		if (mem_img[CHN_ALPHA] && !channel_dis[CHN_ALPHA] &&
			!mem_img[CHN_ALPHA][x]); // Alpha transparency
		else if (mem_xpm_trans < 0) return (-1);
		else if (x *= 3 , MEM_2_INT(mem_img[CHN_IMAGE], x) !=
			PNG_2_INT(mem_pal[mem_xpm_trans])) return (-1);

		/* Double click averages background under image pixel */
		if (dclick)
		{
			int vxy[4];

			vxy[2] = (vxy[0] = xi * bkg_scale - bkg_x) + bkg_scale;
			vxy[3] = (vxy[1] = yi * bkg_scale - bkg_y) + bkg_scale;

			return (clip(vxy, 0, 0, bkg_w, bkg_h, vxy) ?
				average_pixels(bkg_rgb, NULL, bkg_w, vxy) : -1);
		}
	}
	xb = floor_div((xc - margin_main_x) * bkg_scale, scale) - bkg_x;
	yb = floor_div((yc - margin_main_y) * bkg_scale, scale) - bkg_y;
	/* Outside of background */
	if ((xb < 0) || (xb >= bkg_w) || (yb < 0) || (yb >= bkg_h)) return (-1);
	x = (bkg_w * yb + xb) * 3;
	return (MEM_2_INT(bkg_rgb, x));
}

/* This is set when background is at different scale than image */
int async_bk;

void setup_row(renderstate *r, int x0, int width, int zoom, int scale, int mw,
	int xpm, int opac, int bpp, png_color *pal)
{
	renderstate rr;

	/* Horizontal zoom */
	rr.zoom = zoom;
	rr.scale = scale;
	x0 %= rr.scale;
	if (x0 < 0) x0 += rr.scale;

	if (width + x0 > rr.scale)
	{
		rr.dx = rr.scale - x0;
		x0 = (width + x0) % rr.scale;
		if (!x0) x0 = rr.scale;
		width -= x0;
		rr.xwid = x0 - rr.scale;
	}
	else
	{
		rr.dx = width--;
		rr.xwid = 0;
	}
	rr.width = width;
	rr.mw = mw;

	if ((xpm > -1) && (bpp == 3)) xpm = PNG_2_INT(pal[xpm]);
	rr.xpm = xpm;
	rr.opac = opac;

	rr.bpp = bpp;
	rr.pal = pal;
	rr.cmask = 0;

	*r = rr;
}

void render_row(renderstate *r, unsigned char *rgb, chanlist base_img,
	int x, int y, chanlist xtra_img)
{
	renderstate rr = *r;
	int alpha_blend = !overlay_alpha;
	unsigned char *src = NULL, *dest, *alpha = NULL, px, beta = 255;
	int i, j, k, ii, ds = rr.zoom * 3, da = 0;
	int w_bpp = rr.bpp, w_xpm = rr.xpm;

	if (xtra_img)
	{
		src = xtra_img[CHN_IMAGE];
		alpha = xtra_img[CHN_ALPHA];
	}
	if (rr.cmask & CMASK_ALPHA) alpha = &beta; /* Ignore alpha if disabled */
	if (!src) src = base_img[CHN_IMAGE] + (rr.mw * y + x) * rr.bpp;
	if (!alpha) alpha = base_img[CHN_ALPHA] ? base_img[CHN_ALPHA] +
		rr.mw * y + x : &beta;
	if (alpha != &beta) da = rr.zoom;
	dest = rgb;
	ii = rr.dx;

	/* Substitute non-transparent "image overlay" colour */
	if (rr.cmask & CMASK_IMAGE)
	{
		w_bpp = 3;
		w_xpm = -1;
		ds = 0;
		src = channel_rgb[CHN_IMAGE];
	}
	if (!da && (w_xpm < 0) && (rr.opac == 255)) alpha_blend = FALSE;

	/* Indexed fully opaque */
	if ((w_bpp == 1) && !alpha_blend)
	{
		for (i = 0; ; ii += rr.scale)
		{
			if (i >= rr.width)
			{
				if (i > rr.width) break;
				ii += rr.xwid;
			}
			px = *src;
			src += rr.zoom;
			for(; i < ii; i++)
			{
				dest[0] = rr.pal[px].red;
				dest[1] = rr.pal[px].green;
				dest[2] = rr.pal[px].blue;
				dest += 3;
			}
		}
	}

	/* Indexed transparent */
	else if (w_bpp == 1)
	{
		for (i = 0; ; ii += rr.scale , alpha += da)
		{
			if (i >= rr.width)
			{
				if (i > rr.width) break;
				ii += rr.xwid;
			}
			px = *src;
			src += rr.zoom;
			if (!*alpha || (px == w_xpm))
			{
				dest += (ii - i) * 3;
				i = ii;
				continue;
			}
rr2_as:
			if (rr.opac == 255)
			{
				dest[0] = rr.pal[px].red;
				dest[1] = rr.pal[px].green;
				dest[2] = rr.pal[px].blue;
			}
			else
			{
				j = 255 * dest[0] + rr.opac * (rr.pal[px].red - dest[0]);
				dest[0] = (j + (j >> 8) + 1) >> 8;
				j = 255 * dest[1] + rr.opac * (rr.pal[px].green - dest[1]);
				dest[1] = (j + (j >> 8) + 1) >> 8;
				j = 255 * dest[2] + rr.opac * (rr.pal[px].blue - dest[2]);
				dest[2] = (j + (j >> 8) + 1) >> 8;
			}
rr2_s:
			dest += 3;
			if (++i >= ii) continue;
			if (async_bk) goto rr2_as;
			dest[0] = *(dest - 3);
			dest[1] = *(dest - 2);
			dest[2] = *(dest - 1);
			goto rr2_s;
		}
	}

	/* RGB fully opaque */
	else if (!alpha_blend)
	{
		for (i = 0; ; ii += rr.scale , src += ds)
		{
			if (i >= rr.width)
			{
				if (i > rr.width) break;
				ii += rr.xwid;
			}
			for(; i < ii; i++)
			{
				dest[0] = src[0];
				dest[1] = src[1];
				dest[2] = src[2];
				dest += 3;
			}
		}
	}

	/* RGB transparent */
	else
	{
		for (i = 0; ; ii += rr.scale , src += ds , alpha += da)
		{
			if (i >= rr.width)
			{
				if (i > rr.width) break;
				ii += rr.xwid;
			}
			if (!*alpha || (MEM_2_INT(src, 0) == w_xpm))
			{
				dest += (ii - i) * 3;
				i = ii;
				continue;
			}
			k = rr.opac * alpha[0];
			k = (k + (k >> 8) + 1) >> 8;
rr4_as:
			if (k == 255)
			{
				dest[0] = src[0];
				dest[1] = src[1];
				dest[2] = src[2];
			}
			else
			{
				j = 255 * dest[0] + k * (src[0] - dest[0]);
				dest[0] = (j + (j >> 8) + 1) >> 8;
				j = 255 * dest[1] + k * (src[1] - dest[1]);
				dest[1] = (j + (j >> 8) + 1) >> 8;
				j = 255 * dest[2] + k * (src[2] - dest[2]);
				dest[2] = (j + (j >> 8) + 1) >> 8;
			}
rr4_s:
			dest += 3;
			if (++i >= ii) continue;
			if (async_bk) goto rr4_as;
			dest[0] = *(dest - 3);
			dest[1] = *(dest - 2);
			dest[2] = *(dest - 1);
			goto rr4_s;
		}
	}
}

void overlay_row(renderstate *r, unsigned char *rgb, chanlist base_img,
	int x, int y, chanlist xtra_img)
{
	renderstate rr = *r;
	unsigned char *alpha, *sel, *mask, *dest;
	int i, j, k, ii, dw, opA, opS, opM, t0, t1, t2, t3;

	if (xtra_img)
	{
		alpha = xtra_img[CHN_ALPHA];
		sel = xtra_img[CHN_SEL];
		mask = xtra_img[CHN_MASK];
	}
	else alpha = sel = mask = NULL;
	j = rr.mw * y + x;
	if (!alpha && base_img[CHN_ALPHA]) alpha = base_img[CHN_ALPHA] + j;
	if (!sel && base_img[CHN_SEL]) sel = base_img[CHN_SEL] + j;
	if (!mask && base_img[CHN_MASK]) mask = base_img[CHN_MASK] + j;

	/* While an artistic effect or a colour transformation is previewed, the
	 * channel colours (the green of the selection, say) would hide it or falsify
	 * the colours: no overlay (the channels still limit the effect) */
	if (art_preview || mem_preview) alpha = sel = mask = NULL;

	/* Prepare channel weights (256-based) */
	k = rr.cmask & CMASK_IMAGE ? 256 : 256 - channel_opacity[CHN_IMAGE] -
		(channel_opacity[CHN_IMAGE] >> 7);
	opA = alpha && overlay_alpha && !(rr.cmask & CMASK_ALPHA) ?
		channel_opacity[CHN_ALPHA] : 0;
	opS = sel && !(rr.cmask & CMASK_SEL) ? channel_opacity[CHN_SEL] : 0;
	opM = mask && !(rr.cmask & CMASK_MASK) ? channel_opacity[CHN_MASK] : 0;

	/* Nothing to do - don't waste time then */
	j = opA + opS + opM;
	if (!k || !j) return;

	opA = (k * opA) / j;
	opS = (k * opS) / j;
	opM = (k * opM) / j;
	if (!(opA + opS + opM)) return;

	dest = rgb;
	ii = rr.dx;
	for (i = dw = 0; ; ii += rr.scale , dw += rr.zoom)
	{
		if (i >= rr.width)
		{
			if (i > rr.width) break;
			ii += rr.xwid;
		}
		t0 = t1 = t2 = t3 = 0;
		if (opA)
		{
			j = opA * (alpha[dw] ^ channel_inv[CHN_ALPHA]);
			t0 += j;
			t1 += j * channel_rgb[CHN_ALPHA][0];
			t2 += j * channel_rgb[CHN_ALPHA][1];
			t3 += j * channel_rgb[CHN_ALPHA][2];
		}
		if (opS)
		{
			j = opS * (sel[dw] ^ channel_inv[CHN_SEL]);
			t0 += j;
			t1 += j * channel_rgb[CHN_SEL][0];
			t2 += j * channel_rgb[CHN_SEL][1];
			t3 += j * channel_rgb[CHN_SEL][2];
		}
		if (opM)
		{
			j = opM * (mask[dw] ^ channel_inv[CHN_MASK]);
			t0 += j;
			t1 += j * channel_rgb[CHN_MASK][0];
			t2 += j * channel_rgb[CHN_MASK][1];
			t3 += j * channel_rgb[CHN_MASK][2];
		}
		j = (256 * 255) - t0;
or_as:
		k = t1 + j * dest[0];
		dest[0] = (k + (k >> 8) + 0x100) >> 16;
		k = t2 + j * dest[1];
		dest[1] = (k + (k >> 8) + 0x100) >> 16;
		k = t3 + j * dest[2];
		dest[2] = (k + (k >> 8) + 0x100) >> 16;
or_s:
		dest += 3;
		if (++i >= ii) continue;
		if (async_bk) goto or_as;
		dest[0] = *(dest - 3);
		dest[1] = *(dest - 2);
		dest[2] = *(dest - 1);
		goto or_s;
	}
}

/* Specialized renderer for irregular overlays */
void overlay_preview(renderstate *r, unsigned char *rgb, unsigned char *map,
	int col, int opacity)
{
	renderstate rr = *r;
	unsigned char *dest, crgb[3] = {INT_2_R(col), INT_2_G(col), INT_2_B(col)};
	int i, j, k, ii, dw;

	dest = rgb;
	ii = rr.dx;
	for (i = dw = 0; ; ii += rr.scale , dw += rr.zoom)
	{
		if (i >= rr.width)
		{
			if (i > rr.width) break;
			ii += rr.xwid;
		}
		k = opacity * map[dw];
		k = (k + (k >> 8) + 1) >> 8;
op_as:
		j = 255 * dest[0] + k * (crgb[0] - dest[0]);
		dest[0] = (j + (j >> 8) + 1) >> 8;
		j = 255 * dest[1] + k * (crgb[1] - dest[1]);
		dest[1] = (j + (j >> 8) + 1) >> 8;
		j = 255 * dest[2] + k * (crgb[2] - dest[2]);
		dest[2] = (j + (j >> 8) + 1) >> 8;
op_s:
		dest += 3;
		if (++i >= ii) continue;
		if (async_bk) goto op_as;
		dest[0] = *(dest - 3);
		dest[1] = *(dest - 2);
		dest[2] = *(dest - 1);
		goto op_s;
	}
}

typedef struct {
	int rgb_s;		// For when need RGB with 1bpp channel
	int mask_s;		// For most everything
	int overlay_s;		// For extra overlay
	int channel_s;		// For composited channel
	int alpha_s;		// For composited alpha
	int n_channel_s;	// For generated/transformed channel
	int n_alpha_s;		// For generated alpha
	int n_opacity_s;	// For generated opacity
	unsigned char *rgb,
		*mask,
		*overlay,
		*channel,
		*alpha,
		*n_channel,
		*n_alpha,
		*n_opacity;	// Pointers to same
} render_mem_req;

typedef struct {
	unsigned char *wmask, *gmask, *walpha, *galpha;
	unsigned char *wimg, *gimg, *rgb;
	int opac, len, bpp;
} grad_render_state;

static int grad_render_req(render_mem_req *mr, int len)
{
	int bpp;

// !!! Only the "slow path" for now
	if (gradient[mem_channel].status != GRAD_DONE) return (FALSE);

	bpp = MEM_BPP;
	mr->mask_s = mr->n_opacity_s = len;
	mr->channel_s = mr->n_channel_s = len * bpp;
	if ((mem_channel == CHN_IMAGE) && RGBA_mode && mem_img[CHN_ALPHA])
		mr->alpha_s = mr->n_alpha_s = len;
	if (IS_INDEXED && (grad_opacity < 255)) mr->rgb_s = len * 3;
	return (TRUE);
}

static void init_grad_render(render_mem_req *mr, grad_render_state *g, int len,
	chanlist tlist)
{
	memset(g, 0, sizeof(grad_render_state));

	g->wmask = mr->mask;		/* Mask */
	g->gmask = mr->n_opacity;	/* Gradient opacity */
	g->gimg = mr->n_channel;	/* Gradient image */
	g->wimg = mr->channel;		/* Resulting image */
	g->galpha = mr->n_alpha;	/* Gradient alpha */
	g->walpha = mr->alpha;		/* Resulting alpha */
	g->rgb = mr->rgb;		/* Indexed to RGB */

	tlist[CHN_ALPHA] = g->walpha;
	tlist[mem_channel] = g->wimg;
	if (g->rgb) tlist[CHN_IMAGE] = g->rgb;
	g->opac = IS_INDEXED ? 0 : grad_opacity;
	g->len = len;
	g->bpp = MEM_BPP;
}

static void grad_render(int start, int step, int cnt, int x, int y,
	unsigned char *mask0, grad_render_state *g)
{
	int l = mem_width * y + x, li = l * mem_img_bpp;

	prep_mask(start, step, cnt, g->wmask, mask0, mem_img[CHN_IMAGE] + li);

	grad_pixels(start, step, cnt, x, y, g->wmask, g->gmask, g->gimg, g->galpha);

	if (g->walpha) memcpy(g->walpha, mem_img[CHN_ALPHA] + l, g->len);
	process_mask(start, step, cnt, g->wmask, g->walpha, mem_img[CHN_ALPHA] + l,
		g->galpha, g->gmask, g->opac, channel_dis[CHN_ALPHA]);

	memcpy(g->wimg, mem_img[mem_channel] + l * g->bpp, g->len * g->bpp);
	process_img(start, step, cnt, g->wmask, g->wimg, g->wimg, g->gimg,
		g->gimg, g->bpp, 0);

	if (g->rgb) blend_indexed(start, step, cnt, g->rgb, mem_img[CHN_IMAGE] + l,
		g->wimg, mem_img[CHN_ALPHA] + l, g->walpha, grad_opacity);
}

typedef struct {
	chanlist tlist;		// Channel overrides
	unsigned char *mask0;	// Active mask channel
	unsigned char *pvi;	// Xform/xhold render: temp image row
	unsigned char *pvm;	// Xform/xhold render: temp mask row
	int rxy[4];		// Clipped area
	int dx;			// Image-space X offset
	int lx;			// Allocated row length
	int pww;		// Logical row length
	int zoom;		// Decimation factor
	int scale;		// Replication factor
	int lop;		// Base opacity
	int xpm;		// Transparent color
} main_render_state;

typedef struct {
	chanlist tlist;		// Channel overrides for rendering clipboard
	unsigned char *clip_alpha;	// Pasted into alpha channel
	unsigned char *t_alpha;		// Fake pasted alpha
	unsigned char *pix, *alpha;	// Destinations for the above
	unsigned char *mask, *wmask;	// Temp mask: one we use, other we init
	unsigned char *mask0;		// Image mask channel to use
	unsigned char *xbuf;	// Extra buffer for process_img()
	int opacity, bpp;	// Just that
	int pixf;		// Flag: need current channel override filled
	int dx;			// Memory-space X offset
	int lx;			// Allocated row length
	int pww;		// Logical row length
	int xform;		// Flag: do color transform
	int maskf;		// Flag: need mask filled
} paste_render_state;

/* !!! If ever combined with more than color transform, must not unconditionally
 * !!! assign potentially shorter (paste area sized) lengths to buffers */
static int paste_render_req(render_mem_req *mr, paste_render_state *p,
	main_render_state *r)
{
	int rxy[4], bpp, scale = r->scale, zoom = r->zoom;


	/* Clip paste area to update area */
	if (!clip(rxy, (marq_x1 * scale + zoom - 1) / zoom,
		(marq_y1 * scale + zoom - 1) / zoom,
		(marq_x2 * scale) / zoom + scale,
		(marq_y2 * scale) / zoom + scale, r->rxy)) return (FALSE);

	/* Setup row position and size */
	p->dx = (rxy[0] * zoom) / scale;
	p->pww = xy_span(rxy, scale, 0);
	p->lx = (p->pww - 1) * zoom + 1;

	if ((mem_channel == CHN_IMAGE) && mem_img[CHN_ALPHA] &&
		!channel_dis[CHN_ALPHA])
	{
		// Need temp alpha
		if (mem_clip_alpha || RGBA_mode) mr->alpha_s = r->lx;
		// Need fake alpha
		if (!mem_clip_alpha && RGBA_mode) mr->n_alpha_s = p->lx;
	}

	bpp = p->bpp = MEM_BPP;
	// Need temp mask
	if ((p->maskf = !mr->mask_s)) mr->mask_s = p->lx;
	// Need temp image
	p->pixf = !mr->channel_s; /* Need it prefilled if no override data incoming */
	mr->channel_s = r->lx * bpp;
	// Need xform buffer
	p->xform = mem_preview_clip && (bpp == 3) && (mem_clip_bpp == 3);
	if (p->xform || NEED_XBUF_PASTE || (blend_paste_pv >= 0))
		mr->n_channel_s = p->lx * bpp;

	/* Setup opacity mode */
	if (!IS_INDEXED) p->opacity = tool_opacity;

	return (TRUE);
}

/* !!! This function copies existing override set to build its own modified
 * !!! one, so override set must not be changed after calling it */
static void init_paste_render(render_mem_req *mr, paste_render_state *p,
	main_render_state *r)
{
	int ddx = p->dx - r->dx;


	memcpy(p->tlist, r->tlist, sizeof(chanlist));

	if ((mem_channel == CHN_IMAGE) && !channel_dis[CHN_ALPHA])
		p->clip_alpha = mem_clip_alpha;

	p->tlist[CHN_ALPHA] = mr->alpha;
	p->tlist[mem_channel] = mr->channel;
	p->mask = mr->mask;
	p->t_alpha = mr->n_alpha;
	p->xbuf = mr->n_channel;

	/* Setup "image" (current) channel override */
	p->pix = p->tlist[mem_channel] + ddx * p->bpp;

	/* Setup alpha channel override */
	if (mr->alpha) p->alpha = p->tlist[CHN_ALPHA] + ddx;

	/* Setup mask */
	if (mem_channel <= CHN_ALPHA) p->mask0 = r->mask0;
	if (p->maskf) p->wmask = p->mask;
	else
	{
		p->mask += ddx;
		if (r->mask0 != p->mask0)
		/* Mask has wrong data - reuse memory but refill values */
			p->wmask = p->mask;
	}

	/* Setup fake alpha */
	if (p->t_alpha) memset(p->t_alpha, channel_col_A[CHN_ALPHA], p->lx);
}

static void paste_render(int start, int step, int y, paste_render_state *p)
{
	int ld = mem_width * y + p->dx;
	int dc = mem_clip_w * (y - marq_y1) + p->dx - marq_x1;
	int bpp = p->bpp;
	int cnt = p->pww;
	unsigned char *clip_src = mem_clipboard + dc * mem_clip_bpp;

	if (p->wmask) prep_mask(start, step, cnt, p->wmask, p->mask0 ?
		p->mask0 + ld : NULL, mem_img[CHN_IMAGE] + ld * mem_img_bpp);
	process_mask(start, step, cnt, p->mask, p->alpha, mem_img[CHN_ALPHA] + ld,
		p->clip_alpha ? p->clip_alpha + dc : p->t_alpha,
		mem_clip_mask ? mem_clip_mask + dc : NULL, p->opacity, 0);
	if (p->xform) /* Apply color transform if preview requested */
	{
		do_transform(start, step, cnt, p->mask, p->xbuf, clip_src, 0);
		clip_src = p->xbuf;
	}
	if (mem_clip_bpp < bpp)
	{
		/* Convert paletted clipboard to RGB */
		do_convert_rgb(start, step, cnt, p->xbuf, clip_src,
			mem_clip_paletted ? mem_clip_pal : mem_pal);
		clip_src = p->xbuf;
	}
	{
		/* The blend window is open: the floating selection shows its mode */
		int bl = 0;

		if ((blend_paste_pv >= 0) && (bpp == 3) && p->xbuf)
		{
			bl = blend_paste_pv | BLENDF_SET;
			if (tint_mode[0]) bl |= tint_mode[1] ^ (tint_mode[2] < 2) ?
				BLENDF_TINTM : BLENDF_TINT;
		}
		process_img(start, step, cnt, p->mask, p->pix, p->pix, clip_src,
			p->xbuf, bpp, bl);
	}
}

typedef struct {
	main_render_state r;
	paste_render_state p;
	render_mem_req m;
	int tflag, xflag, gflag, pflag, lr;
	int pw;
	int cxy[4];
	unsigned char *rgb, *irgb;
	threaddata *tdata; // For simplicity
} u_render_state;

/* Filter preview modes */
#define XF_NONE  0
#define XF_XHOLD 1
#define XF_NOISE 2
#define XF_MAP 3

static void main_render_req(u_render_state *u)
{
	main_render_state r = u->r;


	if (!channel_dis[CHN_MASK]) r.mask0 = mem_img[CHN_MASK];

	r.xpm = mem_xpm_trans;
	r.lop = 255;
	if (u->lr && layer_selected)
		r.lop = (layer_table_p[layer_selected].opacity * 255 + 50) / 100;

	/* Setup row position and size */
	r.dx = (r.rxy[0] * r.zoom) / r.scale;
	r.pww = xy_span(r.rxy, r.scale, 0);
	r.lx = (r.pww - 1) * r.zoom + 1;

	/* ****** Memory request phase ****** */

	/* Color transform preview */
	if ((u->tflag = (mem_preview || fx_preview || art_preview || blend_preview) && (mem_img_bpp == 3)))
	{
		u->m.mask_s = r.lx;
		if (mem_channel == CHN_IMAGE) u->m.channel_s = r.lx * 3;
		else u->m.rgb_s = r.lx * 3;
	}

	/* Filter preview */
	else if ((u->xflag = xhold_preview ? XF_XHOLD : noise_preview ? XF_NOISE :
		(map_preview && (mem_img_bpp == 3) && (mem_channel == CHN_IMAGE)) ? XF_MAP : 0))
	{
		u->m.mask_s = r.lx;
		u->m.channel_s = r.lx * MEM_BPP;
	}

	/* Color selective mode preview */
	else if (csel_overlay) u->m.overlay_s = r.lx;

	/* Gradient preview */
	else if (((tool_type == TOOL_GRADIENT) || grad_live) && grad_opacity)
		u->gflag = grad_render_req(&u->m, r.lx);

	/* Paste preview - can only coexist with transform */
	if (show_paste && (marq_status >= MARQUEE_PASTE) &&
		!u->xflag && !u->m.overlay_s && !u->gflag)
		u->pflag = paste_render_req(&u->m, &u->p, &r);

	/* Pass the data */
	u->r = r;
}

static void main_render(u_render_state *u, int py, int ph)
{
	main_render_state r = u->r;
	grad_render_state grstate;
	renderstate rs;
	unsigned char *rgb, **tlist = r.tlist, *overlay = u->m.overlay;
	int j, jj, j0, l, pw2, pw;

	/* ****** Init phase ****** */

	/* Color transform preview */
	if (u->tflag)
	{
		r.pvm = u->m.mask;
		r.tlist[CHN_IMAGE] = r.pvi = u->m.rgb ? u->m.rgb : u->m.channel;
	}

	/* Threshold preview */
	if (u->xflag)
	{
		if (mem_channel > CHN_ALPHA) r.mask0 = NULL;
		r.pvm = u->m.mask;
		r.tlist[mem_channel] = r.pvi = u->m.channel;
	}

	/* Gradient preview */
	if (u->gflag)
	{
		if (mem_channel > CHN_ALPHA) r.mask0 = NULL;
		init_grad_render(&u->m, &grstate, r.lx, r.tlist);
	}

	/* Paste preview */
	if (u->pflag) init_paste_render(&u->m, &u->p, &r);

	/* Start rendering */
	pw2 = r.rxy[2] - r.rxy[0];
	setup_row(&rs, r.rxy[0], pw2, r.zoom, r.scale, mem_width, r.xpm, r.lop,
		u->gflag && grstate.rgb ? 3 : mem_img_bpp, mem_pal);
	rs.cmask = (hide_image ? CMASK_IMAGE : 0) |
		(channel_dis[CHN_ALPHA] ? CMASK_ALPHA : 0) |
		(channel_dis[CHN_SEL] ? CMASK_SEL : 0) |
		(channel_dis[CHN_MASK] ? CMASK_MASK : 0);
 	j0 = -1; pw2 *= 3;
	rgb = u->irgb + (py - r.rxy[1]) * (pw = u->pw);
	for (jj = 0; jj < ph; jj++ , rgb += pw)
	{
		j = ((py + jj) * r.zoom) / r.scale;
		if (j != j0)
		{
			j0 = j;
			l = mem_width * j + r.dx;
			tlist = r.tlist; /* Default override */

			/* Color transform/threshold preview */
			if (u->tflag | u->xflag)
			{
				unsigned char *src, *img;
				int bpp = mem_img_bpp;

				src = img = mem_img[CHN_IMAGE] + l * bpp;

				prep_mask(0, r.zoom, r.pww, r.pvm,
					r.mask0 ? r.mask0 + l : NULL, img);
				if (u->tflag && mem_preview)
					effect_sel_preview_row(r.pvm, j, r.dx, r.zoom, r.pww);
				if (u->tflag)
				{
					if (mem_preview) do_transform(0, r.zoom, r.pww,
						r.pvm, r.pvi, src, 255);
					if (fx_preview) fx_rows(r.pvi, mem_preview ? NULL : src,
						r.zoom, r.pww, r.dx, j);
					if (art_preview) art_rows(r.pvi,
						(mem_preview || fx_preview) ? NULL : src,
						r.zoom, r.pww, r.dx, j);
					if (blend_preview) blend_rows(r.pvi,
						(mem_preview || fx_preview || art_preview) ? NULL : src,
						r.zoom, r.pww, r.dx, j);
					proof_rows(r.pvi, r.zoom, r.pww);
				}
				else if (u->xflag == XF_XHOLD)
				{
					bpp = MEM_BPP;
					src = mem_img[mem_channel] + l * bpp;
					do_xhold(0, r.zoom, r.pww, r.pvm, r.pvi, src);
				}
				else if (u->xflag == XF_MAP)
					do_map_rows(0, r.zoom, r.pww, r.pvm, r.pvi, src);
				else /* if (u->xflag == XF_NOISE) */
					do_perlin(0, r.zoom, r.pww, r.pvm, r.pvi, r.dx, j);
				process_img(0, r.zoom, r.pww, r.pvm,
					r.pvi, r.pvi, src, NULL, bpp, BLENDF_SET);
			}
			/* Color selective mode preview */
			else if (overlay)
			{
				memset(overlay, 0, r.lx);
				csel_scan(0, r.zoom, r.pww, overlay,
					mem_img[CHN_IMAGE] + l * mem_img_bpp,
					csel_data);
			}
			/* Gradient preview */
			else if (u->gflag) grad_render(0, r.zoom, r.pww, r.dx, j,
				r.mask0 ? r.mask0 + l : NULL, &grstate);

			/* Paste preview - should be after transform */
			if (u->pflag && (j >= marq_y1) && (j <= marq_y2))
			{
				tlist = u->p.tlist; /* Paste-area override */
				if (u->p.alpha) memcpy(tlist[CHN_ALPHA],
					mem_img[CHN_ALPHA] + l, r.lx);
				if (u->p.pixf) memcpy(tlist[mem_channel],
					mem_img[mem_channel] + l * u->p.bpp,
					r.lx * u->p.bpp);
				paste_render(0, r.zoom, j, &u->p);
			}
		}
		else if (!async_bk)
		{
			memcpy(rgb, rgb - pw, pw2);
			continue;
		}
		render_row(&rs, rgb, mem_img, r.dx, j, tlist);
		if (!overlay) overlay_row(&rs, rgb, mem_img, r.dx, j, tlist);
		else overlay_preview(&rs, rgb, overlay, csel_preview, csel_preview_a);
	}
}

/// GRID

int grid_rgb[GRID_MAX];	// Grid colors to use
int mem_show_grid;	// Boolean show toggle
int mem_grid_min;	// Minimum zoom to show it at
int color_grid;		// If to use grid coloring
int show_tile_grid;	// Tile grid toggle
int tgrid_x0, tgrid_y0;	// Tile grid origin
int tgrid_dx, tgrid_dy;	// Tile grid spacing
int tgrid_snap;		// Coordinates snap toggle

/* Snap coordinate pair to tile grid (floored) */
void snap_xy(int *xy)
{
	int dx, dy;

	dx = (xy[0] - tgrid_x0) % tgrid_dx;
	xy[0] -= dx + (dx < 0 ? tgrid_dx : 0);
	dy = (xy[1] - tgrid_y0) % tgrid_dy;
	xy[1] -= dy + (dy < 0 ? tgrid_dy : 0);
}

/* Buffer stores interleaved transparency bits for two pixel rows; current
 * row in bits 0, 2, etc., previous one in bits 1, 3, etc. */
static void scan_trans(unsigned char *dest, int delta, int y, int x, int w)
{
	static unsigned char beta = 255;
	unsigned char *src, *srca = &beta;
	int i, ofs, bit, buf, xpm, da = 0, bpp = mem_img_bpp;


	delta += delta; dest += delta >> 3; delta &= 7;
	if (y >= mem_height) // Clear
	{
		for (i = 0; i < w; i++ , dest++) *dest = (*dest & 0x55) << 1;
		return;
	}

	xpm = mem_xpm_trans < 0 ? -1 : bpp == 1 ? mem_xpm_trans :
		PNG_2_INT(mem_pal[mem_xpm_trans]);
	ofs = y * mem_width + x;
	src = mem_img[CHN_IMAGE] + ofs * bpp;
	if (mem_img[CHN_ALPHA]) srca = mem_img[CHN_ALPHA] + ofs , da = 1;
	bit = 1 << delta;
	buf = (*dest & 0x55) << 1;
	for (i = 0; i < w; i++ , src += bpp , srca += da)
	{
		if (*srca && ((bpp == 1 ? *src : MEM_2_INT(src, 0)) != xpm))
			buf |= bit;
		if ((bit <<= 2) < 0x100) continue;
		*dest++ = buf; buf = (*dest & 0x55) << 1; bit = 1;
	}
	*dest = buf;
}

/* Draw grid on rgb memory */
static void draw_grid(unsigned char *rgb, int x, int y, int w, int h, int l)
{
/* !!! This limit IN THEORY can be violated by a sufficiently huge screen, if
 * clipping to image isn't enforced in some fashion; this code can be made to
 * detect the violation and do the clipping (on X axis) for itself - really
 * colored is only the image proper + 1 pixel to bottom & right of it */
	unsigned char lbuf[(MAX_WIDTH * 2 + 2 + 7) / 8 + 2];
	int dx, dy, step = can_zoom;
	int i, j, k, yy, wx, ww, x0, xw;


	l *= 3;
	dx = (x - margin_main_x) % step;
	if (dx <= 0) dx += step;
	dy = (y - margin_main_y) % step;
	if (dy <= 0) dy += step;

	/* Use dumb code for uncolored grid */
	if (!color_grid || (x + w <= margin_main_x) || (y + h <= margin_main_y) ||
		(x > margin_main_x + mem_width * step) ||
		(y > margin_main_y + mem_height * step))
	{
		unsigned char *tmp;
		int i, j, k, step3, tc;

		tc = grid_rgb[color_grid ? GRID_TRANS : GRID_NORMAL];
		dx = (step - dx) * 3;
		w *= 3;

		for (k = dy , i = 0; i < h; i++ , k++)
		{
			tmp = rgb + i * l;
			if (k == step) /* Filled line */
			{
				j = k = 0; step3 = 3;
			}
			else /* Spaced dots */
			{
				j = dx; step3 = step * 3;
			}
			for (tmp += j; j < w; j += step3 , tmp += step3)
			{
				tmp[0] = INT_2_R(tc);
				tmp[1] = INT_2_G(tc);
				tmp[2] = INT_2_B(tc);
			}
		}
		return;
	}

	wx = floor_div(x - margin_main_x - 1, step);
	ww = (w + dx + step - 1) / step + 1;
	memset(lbuf, 0, (ww + ww + 7 + 16) >> 3); // Init to transparent

	x0 = wx < 0 ? 0 : wx;
	xw = (wx + ww < mem_width ? wx + ww : mem_width) - x0;
	wx = x0 - wx;
	yy = floor_div(y - margin_main_y, step);

	/* Initial row fill */
	if (dy == step) yy--;
	if ((yy >= 0) && (yy < mem_height)) // Else it stays cleared
		scan_trans(lbuf, wx, yy, x0, xw);

	for (k = dy , i = 0; i < h; i++ , k++)
	{
		unsigned char *tmp = rgb + i * l, *buf = lbuf + 2;

		// Horizontal span
		if (k == step)
		{
			int nv, tc, kk;

			yy++; k = 0;
			// Fill one more row
			if ((yy >= 0) && (yy <= mem_height + 1))
				scan_trans(lbuf, wx, yy, x0, xw);
			nv = (lbuf[0] + (lbuf[1] << 8)) ^ 0x2FFFF; // Invert
			tc = grid_rgb[((nv & 3) + 1) >> 1];
			for (kk = dx , j = 0; j < w; j++ , kk++ , tmp += 3)
			{
				if (kk != step) // Span
				{
					tmp[0] = INT_2_R(tc);
					tmp[1] = INT_2_G(tc);
					tmp[2] = INT_2_B(tc);
					continue;
				}
				// Intersection
				/* 0->0, 15->2, in-between remains between */
				tc = grid_rgb[((nv & 0xF) * 9 + 0x79) >> 7];
				tmp[0] = INT_2_R(tc);
				tmp[1] = INT_2_G(tc);
				tmp[2] = INT_2_B(tc);
				nv >>= 2;
				if (nv < 0x400)
					nv ^= (*buf++ << 8) ^ 0x2FD00; // Invert
				tc = grid_rgb[((nv & 3) + 1) >> 1];
				kk = 0;
			}
		}
		// Vertical spans
		else
		{
			int nv = (lbuf[0] + (lbuf[1] << 8)) ^ 0x2FFFF; // Invert
			j = step - dx; tmp += j * 3;
			for (; j < w; j += step , tmp += step * 3)
			{
				/* 0->0, 5->2, in-between remains between */
				int tc = grid_rgb[((nv & 5) + 3) >> 2];
				tmp[0] = INT_2_R(tc);
				tmp[1] = INT_2_G(tc);
				tmp[2] = INT_2_B(tc);
				nv >>= 2;
				if (nv < 0x400)
					nv ^= (*buf++ << 8) ^ 0x2FD00; // Invert
			}
		}
	}
}

/* Draw tile grid on rgb memory */
static void draw_tgrid(unsigned char *rgb, int x, int y, int w, int h, int l)
{
	unsigned char *tmp, *tm2;
	int i, j, k, dx, dy, nx, ny, xx, yy, tc, zoom = 1, scale = 1;


	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);
	if ((tgrid_dx < zoom * 2) || (tgrid_dy < zoom * 2)) return; // Too dense

	dx = tgrid_x0 ? tgrid_dx - tgrid_x0 : 0;
	nx = (x * zoom - dx) / (tgrid_dx * scale);
	if (nx < 0) nx = 0; nx++; dx++;
	dy = tgrid_y0 ? tgrid_dy - tgrid_y0 : 0;
	ny = (y * zoom - dy) / (tgrid_dy * scale);
	if (ny < 0) ny = 0; ny++; dy++;
	xx = ((nx * tgrid_dx - dx) * scale) / zoom + scale - 1;
	yy = ((ny * tgrid_dy - dy) * scale) / zoom + scale - 1;
	if ((xx >= x + w) && (yy >= y + h)) return; // Entirely inside grid cell

	l *= 3; tc = grid_rgb[GRID_TILE];
	for (i = 0; i < h; i++)
	{
		tmp = rgb + l * i;
		if (y + i == yy) /* Filled line */
		{
			for (j = 0; j < w; j++ , tmp += 3)
			{
				tmp[0] = INT_2_R(tc);
				tmp[1] = INT_2_G(tc);
				tmp[2] = INT_2_B(tc);
			}
			yy = ((++ny * tgrid_dy - dy) * scale) / zoom + scale - 1;
			continue;
		}
		/* Spaced dots */
		for (k = xx , j = nx + 1; k < x + w; j++)
		{
			tm2 = tmp + (k - x) * 3;
			tm2[0] = INT_2_R(tc);
			tm2[1] = INT_2_G(tc);
			tm2[2] = INT_2_B(tc);
			k = ((j * tgrid_dx - dx) * scale) / zoom + scale - 1;
		}
	}
}

/* Draw segmentation contours on rgb memory */
static void draw_segments(unsigned char *rgb, int x, int y, int w, int h, int l)
{
	unsigned char lbuf[(MAX_WIDTH * 2 + 7) / 8];
	int i, j, k, j0, kk, dx, dy, wx, ww, yy, vf, tc, zoom = 1, scale = 1;


	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);

	l *= 3;
	dx = x % scale;
	wx = x / scale;
	ww = (w + dx + scale - 1) / scale;

	dy = y % scale;
	yy = y / scale;

	/* Initial row fill */
	mem_seg_scan(lbuf, yy, wx, ww, zoom, seg_preview);

	tc = grid_rgb[GRID_SEGMENT];
	j0 = !!dx;
	vf = (scale == 1) | 2; // Draw both edges in one pixel if no zoom
	for (k = dy , i = 0; i < h; i++ , k++)
	{
		unsigned char *tmp, *buf;
		int nv;

		if (k == scale)
		{
			mem_seg_scan(lbuf, ++yy, wx, ww, zoom, seg_preview);
			k = 0;
		}

		/* Horizontal lines */
		if (!k && (scale > 1))
		{
			tmp = rgb + i * l;
			buf = lbuf;
			nv = *buf++ + 0x100;
			for (kk = dx, j = 0; j < w; j++ , tmp += 3)
			{
				if (nv & 1) // Draw grid line
				{
					tmp[0] = INT_2_R(tc);
					tmp[1] = INT_2_G(tc);
					tmp[2] = INT_2_B(tc);
				}
				if (++kk == scale)
				{
					if ((nv >>= 2) == 1) nv = *buf++ + 0x100;
					kk = 0;
				}
			}
		}

		/* Vertical/mixed lines */
		tmp = rgb + i * l + (j0 * scale - dx) * 3;
		buf = lbuf;
		nv = (*buf++ + 0x100) >> (j0 * 2);
		for (j = j0; j < ww; j++ , tmp += scale * 3)
		{
			if (nv & vf)
			{
				tmp[0] = INT_2_R(tc);
				tmp[1] = INT_2_G(tc);
				tmp[2] = INT_2_B(tc);
			}
			if ((nv >>= 2) == 1) nv = *buf++ + 0x100;
		}
	}
}

/* Draw dashed line to RGB memory or straight to canvas */
void draw_dash(int c0, int c1, int ofs, int x, int y, int w, int h, rgbcontext *ctx)
{
	rgbcontext cw;
	unsigned char *dest;
	int i, k, l, ww, step, cc[2] = { c0, c1 };

	if (!ctx)
	{
		cw.xy[2] = (cw.xy[0] = x) + w;
		cw.xy[3] = (cw.xy[1] = y) + h;
		cw.rgb = NULL;
		cmd_setv(drawing_canvas, ctx = &cw, CANVAS_PAINT);
		if (!cw.rgb) return;
	}
	else if (!clip(cw.xy, x, y, x + w, y + h, ctx->xy)) return;

	ofs += cw.xy[0] + cw.xy[1] - x - y; // offset in pattern
	ww = (ctx->xy[2] - ctx->xy[0]) * 3;
	if (w == 1) // Vertical
	{
		step = ww;
		l = cw.xy[3] - cw.xy[1];
	}
	else // Horizontal
	{
		step = 3;
		l = cw.xy[2] - cw.xy[0];
	}
	dest = ctx->rgb + (cw.xy[1] - ctx->xy[1]) * ww +
		(cw.xy[0] - ctx->xy[0]) * 3;

	for (i = 0; i < l; i++)
	{
		k = cc[((i + ofs) / 3) & 1];
		dest[0] = INT_2_R(k);
		dest[1] = INT_2_G(k);
		dest[2] = INT_2_B(k);
		dest += step;
	}

	if (ctx == &cw) cmd_setv(drawing_canvas, ctx, CANVAS_PAINT);
}

/* Filled box with a 1-pixel edge, for the handles of the selection */
void draw_box(int c_in, int c_edge, int x, int y, int w, int h, rgbcontext *ctx)
{
	rgbcontext cw;
	unsigned char *dest;
	int i, j, k, ww;

	if (!ctx)
	{
		cw.xy[2] = (cw.xy[0] = x) + w;
		cw.xy[3] = (cw.xy[1] = y) + h;
		cw.rgb = NULL;
		cmd_setv(drawing_canvas, ctx = &cw, CANVAS_PAINT);
		if (!cw.rgb) return;
	}
	else if (!clip(cw.xy, x, y, x + w, y + h, ctx->xy)) return;

	ww = (ctx->xy[2] - ctx->xy[0]) * 3;
	for (j = cw.xy[1]; j < cw.xy[3]; j++)
	{
		dest = ctx->rgb + (j - ctx->xy[1]) * ww + (cw.xy[0] - ctx->xy[0]) * 3;
		for (i = cw.xy[0]; i < cw.xy[2]; i++ , dest += 3)
		{
			k = (i == x) || (i == x + w - 1) || (j == y) || (j == y + h - 1) ?
				c_edge : c_in;
			dest[0] = INT_2_R(k);
			dest[1] = INT_2_G(k);
			dest[2] = INT_2_B(k);
		}
	}

	if (ctx == &cw) cmd_setv(drawing_canvas, ctx, CANVAS_PAINT);
}

/* Polygon drawing to RGB memory */
void draw_poly(int *xy, int cnt, int shift, int x00, int y00, rgbcontext *ctx)
{
	linedata line;
	unsigned char *rgb;
	int i, x0, y0, x1, y1, dx, dy, a0, a, w, vxy[4];

	copy4(vxy, ctx->xy);
	w = vxy[2] - vxy[0];
	--vxy[2]; --vxy[3];

	x1 = x00 + *xy++; y1 = y00 + *xy++;
	a = x1 < vxy[0] ? 1 : x1 > vxy[2] ? 2:
		y1 < vxy[1] ? 3 : y1 > vxy[3] ? 4 : 5;
	for (i = 1; i < cnt; i++)
	{
		x0 = x1; y0 = y1; a0 = a;
		x1 = x00 + *xy++; y1 = y00 + *xy++;
		dx = abs(x1 - x0); dy = abs(y1 - y0);
		if (dx < dy) dx = dy; shift += dx;
		switch (a0) // Basic clipping
		{
		// Already visible - skip if same point
		case 0: if (!dx) continue; break;
		// Left of window - skip if still there
		case 1: if (x1 < vxy[0]) continue; break;
		// Right of window
		case 2: if (x1 > vxy[2]) continue; break;
		// Top of window
		case 3: if (y1 < vxy[1]) continue; break;
		// Bottom of window
		case 4: if (y1 > vxy[3]) continue; break;
		// First point - never skip
		case 5: a0 = 0; break;
		}
		// May be visible - find where the other end goes
		a = x1 < vxy[0] ? 1 : x1 > vxy[2] ? 2 :
			y1 < vxy[1] ? 3 : y1 > vxy[3] ? 4 : 0;
		line_init(line, x0, y0, x1, y1);
		if (a0 + a) // If both ends inside area, no clipping needed
		{
			if (line_clip(line, vxy, &a0) < 0) continue;
			dx -= a0;
		}
		// Draw to RGB
		for (dx = shift - dx; line[2] >= 0; line_step(line) , dx++)
		{
			rgb = ctx->rgb + ((line[1] - ctx->xy[1]) * w +
				(line[0] - ctx->xy[0])) * 3;
			rgb[0] = rgb[1] = rgb[2] = ((~dx >> 2) & 1) * 255;
		}
	}
}

/* Clip area to image & align rgb pointer with it */
static unsigned char *clip_to_image(int *rect, unsigned char *rgb, int *vxy)
{
	int rxy[4], mw, mh;

	/* Clip update area to image bounds */
	xy_origin(rxy, vxy, margin_main_x, margin_main_y);
	canvas_size(&mw, &mh);
	if (!clip(rect, 0, 0, mw, mh, rxy)) return (NULL);

	/* Align buffer with image */
	rgb += ((rxy[2] - rxy[0]) * (rect[1] - rxy[1]) + (rect[0] - rxy[0])) * 3;
	return (rgb);
}

/* Map clipping rectangle to line-space, for use with line_clip() */
void prepare_line_clip(int *lxy, int *vxy, int scale)
{
	int i;

	for (i = 0; i < 4; i++)
		lxy[i] = floor_div(vxy[i] - margin_main_xy[i & 1] - (i >> 1), scale);
}

static void canvas_render(u_render_state *u, int py, int ph)
{
	int cxy[4], rxy[4], pw = u->pw;
	unsigned char *rgb = NULL;

	/* Render underlying layers */
	if (u->lr)
	{
		copy4(cxy, u->cxy);
		rgb = u->rgb + (py - cxy[1]) * pw;
		cxy[3] = (cxy[1] = py) + ph;
		render_layers(rgb, cxy, pw, u->r.zoom, u->r.scale,
			0, layer_selected - 1, FALSE);
	}

	/* Render canvas image */
	if (u->irgb && clip(rxy, 0, py, INT_MAX, py + ph, u->r.rxy))
		main_render(u, rxy[1], rxy[3] - rxy[1]);

	/* Render overlying layers */
	if (u->lr) render_layers(rgb, cxy, pw, u->r.zoom, u->r.scale,
		layer_selected + 1, layers_total, FALSE);
}

#ifdef U_THREADS

static void do_canvas_render(tcb *thread)
{
	u_render_state *u = thread->data;
	int *rr = u->lr ? u->cxy : u->r.rxy;
	int y0 = rr[1], scale = u->r.scale, h = thread->nsteps * scale;
	int d = floor_mod(y0, scale);

	if (thread->step0) y0 += thread->step0 * scale - d;
	else h -= d;
	if (h > rr[3] - y0) h = rr[3] - y0;

	canvas_render(u, y0, h);
}

#endif

int kpix_threads;	// Min kpixels per render thread

static int paint_canvas(void *dt, void **wdata, int what, void **where,
	rgbcontext *ctx)
{
	u_render_state u;
	unsigned char *irgb, *rgb = ctx->rgb;
	int rect[4], vxy[4];
	int i, px, py, pw, ph, zoom = 1, scale = 1, paste_f = FALSE;

	pw = ctx->xy[2] - (px = ctx->xy[0]);
	ph = ctx->xy[3] - (py = ctx->xy[1]);
	memset(rgb, mem_background, pw * ph * 3);

	/* Find out which part is image */
	irgb = clip_to_image(rect, rgb, ctx->xy);

	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);

	/* Prepare data for renderer */
	memset(&u, 0, sizeof(u));
	u.r.zoom = zoom;
	u.r.scale = scale;
	u.rgb = rgb;
	u.irgb = irgb;
	u.pw = pw * 3;
	xy_origin(u.cxy, ctx->xy, margin_main_x, margin_main_y);

	u.lr = layers_total && show_layers_main;

	/* Set up image for renderer */
	if (irgb)
	{
		copy4(u.r.rxy, rect);
		main_render_req(&u);
		paste_f = u.pflag;
	}

	if (bkg_flag && bkg_rgb) async_bk = render_bkg(ctx); /* Tracing image */
	else if (!u.lr) /* Render default background if no layers shown */
	{
		if (irgb && ((mem_xpm_trans >= 0) ||
			(!overlay_alpha && mem_img[CHN_ALPHA] && !channel_dis[CHN_ALPHA])))
			async_bk = render_background(irgb, rect[0], rect[1],
				rect[2] - rect[0], rect[3] - rect[1], pw * 3);
	}

	while (irgb || u.lr)
	{
#ifdef U_THREADS
		int nt, nt2, pww = 0, wh = 0;
		size_t vpix = 0;

		/* Calculate amount of work for threads */
		if (irgb)
		{
			wh = xy_span(rect, scale, 1);
			pww = xy_span(rect, scale, 0);
			vpix = pww * wh;
		}
		if (u.lr)
		{
			size_t vp2 = render_layers(NULL, u.cxy, 0, zoom, scale,
				0, layers_total, FALSE);
			if (!vp2) break; // Nothing here, move along
			// !!! Heuristic weight; maybe 1/8 would be better?
			vpix += vp2 / 4 - vpix / 4;

			u.rgb += ((u.cxy[1] - py + margin_main_y) * pw +
				u.cxy[0] - px + margin_main_x) * 3;

			wh = xy_span(u.cxy, scale, 1);
			pww = xy_span(u.cxy, async_bk ? 1 : scale, 0);
		}

		nt = image_threads(pww, wh);
		nt2 = ceil_div(vpix, kpix_threads * 1024);
		if (nt2 > nt) nt2 = nt;

#ifndef HAVE__SFA
		/* csel_scan() takes 50%+ of per-row time, so when it cannot share
		 * its color cache, 2 threads can interleave calls to it but more
		 * than 2 only waste even more time on lock contention - WJ */
		if ((nt2 > 2) && (u.m.overlay_s || (mem_cselect &&
			(u.tflag | u.xflag | u.gflag | u.pflag)))) nt2 = 2;
#endif

		u.tdata = talloc(MA_SKIP_ZEROSIZE | MA_FLAG_NONE, nt2,
			&u, sizeof(u), NULL,
#else
		u.tdata = multialloc(MA_SKIP_ZEROSIZE | MA_FLAG_NONE,
#endif
			&u.m.rgb, u.m.rgb_s,
			&u.m.mask, u.m.mask_s,
			&u.m.overlay, u.m.overlay_s,
			&u.m.channel, u.m.channel_s,
			&u.m.alpha, u.m.alpha_s,
			&u.m.n_channel, u.m.n_channel_s,
			&u.m.n_alpha, u.m.n_alpha_s,
			&u.m.n_opacity, u.m.n_opacity_s,
			NULL);

#ifdef U_THREADS
		if (u.tdata && (u.tdata != MEM_NONE)) // Threads w/allocation
		{
			/* !!! do_transform(), and any other preview code that
			 * self-initializes global tables, should get an init
			 * call here to avoid a thread clash - WJ */
			if (u.tflag && mem_preview) do_transform(0, 0, 0, NULL, NULL, NULL, 255);

			nt /= u.tdata->count;
			if (nt > MAX_TH_STRIPS) nt = MAX_TH_STRIPS;
			u.tdata->chunks = nt;
			u.tdata->silent = TRUE;
			launch_threads(do_canvas_render, u.tdata, NULL, wh);
		}
		else
#endif
		if (u.tdata) // Single thread
		{
			int *rr = u.lr ? u.cxy : rect;
			canvas_render(&u, rr[1], rr[3] - rr[1]);
		}
		if (u.tdata != MEM_NONE) free(u.tdata);
		break;
	}

	/* No grid at all */
	if (!mem_show_grid || (scale < mem_grid_min));
	/* No paste - single area */
	else if (!paste_f) draw_grid(rgb, px, py, pw, ph, pw);
	/* With paste - zero to four areas */
	else
	{
		int n, x0, y0, w0, h0, rect04[5 * 4], *p = rect04;
		unsigned char *r;

		w0 = (marq_x2 < mem_width ? marq_x2 + 1 : mem_width) * scale;
		x0 = marq_x1 > 0 ? marq_x1 * scale : 0;
		w0 -= x0; x0 += margin_main_x;
		h0 = (marq_y2 < mem_height ? marq_y2 + 1 : mem_height) * scale;
		y0 = marq_y1 > 0 ? marq_y1 * scale : 0;
		h0 -= y0; y0 += margin_main_y;

		n = clip4(rect04, px, py, pw, ph, x0, y0, w0, h0);
		while (n--)
		{
			p += 4;
			r = rgb + ((p[1] - py) * pw + (p[0] - px)) * 3;
			draw_grid(r, p[0], p[1], p[2], p[3], pw);
		}
	}

	/* Tile grid */
	if (show_tile_grid && irgb) draw_tgrid(irgb, rect[0], rect[1],
		rect[2] - rect[0], rect[3] - rect[1], pw);

	/* Segmentation preview */
	if (seg_preview && irgb) draw_segments(irgb, rect[0], rect[1],
		rect[2] - rect[0], rect[3] - rect[1], pw);

	async_bk = FALSE;

/* !!! All other over-the-image things have to be redrawn here as well !!! */
	prepare_line_clip(vxy, ctx->xy, scale);
	/* Redraw gradient line if needed */
	i = gradient[mem_channel].status;
	if ((grad_live || (tool_type == TOOL_GRADIENT)) && !grad_pvw &&
		(mouse_left_canvas ? (i == GRAD_DONE) : (i != GRAD_NONE)))
		refresh_line(3, vxy, ctx);

	/* Draw marquee as we may have drawn over it */
	if ((marq_status != MARQUEE_NONE) && irgb)
		paint_marquee(MARQ_SHOW, 0, 0, ctx);
	if ((tool_type == TOOL_POLYGON) && poly_points)
		paint_poly_marquee(ctx);

	/* Redraw line if needed */
	if ((((tool_type == TOOL_POLYGON) && (poly_status == POLY_SELECTING) &&
		!(poly_smooth && poly_smooth_active())) ||
		((tool_type == TOOL_LINE) && (line_status == LINE_LINE) && !line_curve)) &&
		!mouse_left_canvas)
		refresh_line(tool_type == TOOL_LINE ? 1 : 2, vxy, ctx);

	if (line_curve && !mouse_left_canvas) paint_spline_preview(ctx);

	/* Redraw perimeter if needed */
	if (perim_status) repaint_perim(ctx);

	return (TRUE); // now draw this
}

void repaint_canvas(int px, int py, int pw, int ph)
{
	rgbcontext ctx = { { px, py, px + pw, py + ph }, NULL };

	cmd_setv(drawing_canvas, &ctx, CANVAS_PAINT);
	if (!ctx.rgb) return;
	paint_canvas(NULL, NULL, 0, NULL, &ctx);
	cmd_setv(drawing_canvas, &ctx, CANVAS_PAINT);
}

/* Update x,y,w,h area of current image */
void main_update_area(int x, int y, int w, int h)
{
	int zoom, scale, rxy[4];

	if (can_zoom < 1.0)
	{
		zoom = rint(1.0 / can_zoom);
		w += x;
		h += y;
		x = floor_div(x + zoom - 1, zoom);
		y = floor_div(y + zoom - 1, zoom);
		w = (w - x * zoom + zoom - 1) / zoom;
		h = (h - y * zoom + zoom - 1) / zoom;
		if ((w <= 0) || (h <= 0)) return;
	}
	else
	{
		scale = rint(can_zoom);
		x *= scale;
		y *= scale;
		w *= scale;
		h *= scale;
		if (color_grid && mem_show_grid && (scale >= mem_grid_min))
			w++ , h++; // Redraw grid lines bordering the area
	}

	rxy[2] = (rxy[0] = x + margin_main_x) + w;
	rxy[3] = (rxy[1] = y + margin_main_y) + h;
	cmd_setv(drawing_canvas, rxy, CANVAS_REPAINT);
}

/* Get zoomed canvas size */
void canvas_size(int *w, int *h)
{
	int zoom = 1, scale = 1;

	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);

	*w = (mem_width * scale + zoom - 1) / zoom;
	*h = (mem_height * scale + zoom - 1) / zoom;
}

static void clear_perim(perim_info *p)
{
	int ps = p->mode;
	p->mode = 0; /* Cleared */
	clear_perim_real(p->x, p->y, p->s);
	if (ps == TOOL_CLONE + 1)
		clear_perim_real(p->x + p->cx, p->y + p->cy, p->s);
}

static void repaint_perim_real(int c, int ox, int oy, rgbcontext *ctx)
{
	int w, h, x0, y0, x1, y1, zoom = 1, scale = 1;


	/* !!! This uses the fact that zoom factor is either N or 1/N !!! */
	if (can_zoom < 1.0) zoom = rint(1.0 / can_zoom);
	else scale = rint(can_zoom);

	ox += perim_x; oy += perim_y;
	x0 = margin_main_x + (ox * scale) / zoom;
	y0 = margin_main_y + (oy * scale) / zoom;
	x1 = margin_main_x + ((ox + perim_s - 1) * scale) / zoom + scale - 1;
	y1 = margin_main_y + ((oy + perim_s - 1) * scale) / zoom + scale - 1;

	w = x1 - x0 + 1;
	h = y1 - y0 + 1;

	draw_dash(c, RGB_2_INT(0, 0, 0), 0, x0, y0, 1, h, ctx);
	draw_dash(c, RGB_2_INT(0, 0, 0), 0, x1, y0, 1, h, ctx);

	draw_dash(c, RGB_2_INT(0, 0, 0), 0, x0 + 1, y0, w - 2, 1, ctx);
	draw_dash(c, RGB_2_INT(0, 0, 0), 0, x0 + 1, y1, w - 2, 1, ctx);
}

static void repaint_perim(rgbcontext *ctx)
{
	repaint_perim_real(RGB_2_INT(255, 255, 255), 0, 0, ctx);
	if (perim_status == TOOL_CLONE + 1)
		repaint_perim_real(RGB_2_INT(255, 0, 0), perim_cx, perim_cy, ctx);
}

static void move_perim(int x, int y)
{
	perim_info p = perim_state;

	perim_status = 0; /* Clear */
	perim_wx = x; /* Remember */
	perim_wy = y;
	if ((tool_size * can_zoom > 4) && !NO_PERIM(tool_type) && !mouse_left_canvas)
	{
		perim_x = x - (tool_size >> 1);
		perim_y = y - (tool_size >> 1);
		perim_s = tool_size;
		perim_cx = clone_dx;
		perim_cy = clone_dy;
		perim_status = tool_type + 1; /* Draw */
	}
	if (p.mode) clear_perim(&p);
	if (perim_status) repaint_perim(NULL);
}

static void configure_canvas()
{
	int new_margin_x = 0, new_margin_y = 0;

	if (canvas_image_centre)
	{
		int w, h, wh[2];
		cmd_peekv(drawing_canvas, wh, sizeof(wh), CANVAS_SIZE);
		canvas_size(&w, &h);
		if ((wh[0] -= w) > 0) new_margin_x = wh[0] >> 1;
		if ((wh[1] -= h) > 0) new_margin_y = wh[1] >> 1;
	}

	if ((new_margin_x != margin_main_x) || (new_margin_y != margin_main_y))
	{
		margin_main_x = new_margin_x;
		margin_main_y = new_margin_y;
		cmd_repaint(drawing_canvas);
			// Force redraw of whole canvas as the margin has shifted
	}
	vw_realign();	// Update the view window as needed
}

void force_main_configure()
{
	if (cmd_mode) return;
	if (drawing_canvas) configure_canvas();
	if (view_showing && vw_drawing) vw_configure();
}

void set_cursor(void **what)	// Set mouse cursor
{
	cmd_cursor(drawing_canvas, !cursor_tool ? NULL : what ? what :
		m_cursor[tool_type]);
}

void change_to_tool(int icon)
{
	grad_info *grad;
	void *var, **slot = icon_buttons[icon];
	int i, t, update = UPD_SEL;

	if (!cmd_checkv(slot, SLOT_SENSITIVE)) return; // Blocked
// !!! Unnecessarily complicated approach - better add a peek operation
	var = cmd_read(slot, NULL);
	if (*(int *)var != TOOL_ID(slot)) cmd_set(slot, TRUE);

	switch (icon)
	{
	case TTB_PAINT:
		t = brush_type; break;
	case TTB_SHUFFLE:
		t = TOOL_SHUFFLE; break;
	case TTB_FLOOD:
		t = TOOL_FLOOD; break;
	case TTB_LINE:
		t = TOOL_LINE; break;
	case TTB_SMUDGE:
		t = TOOL_SMUDGE; break;
	case TTB_CLONE:
		t = TOOL_CLONE; break;
	case TTB_SELECT:
		t = TOOL_SELECT; break;
	case TTB_POLY:
		t = TOOL_POLYGON; break;
	case TTB_GRAD:
		t = TOOL_GRADIENT; break;
	default: return;
	}

	/* Tool hasn't changed (likely, recursion changed it from under us) */
	if (t == tool_type) return;

	/* Make sure tool release actions are done */
	tool_done();

	if (perim_status) clear_perim(&perim_state);
	i = tool_type;
	tool_type = t;

	grad = gradient + mem_channel;
	if (i == TOOL_LINE) stop_line();
	if ((i == TOOL_GRADIENT) && (grad->status != GRAD_NONE))
	{
		if (grad->status != GRAD_DONE) grad->status = GRAD_NONE;
		else if (grad_opacity) update |= CF_DRAW;
		else if (!mem_gradient) repaint_grad(NULL);
	}
	if ( marq_status != MARQUEE_NONE)
	{
		if (!script_cmds && paste_commit && (marq_status >= MARQUEE_PASTE))
		{
			commit_paste(FALSE, NULL);
			pen_down = 0;
			mem_undo_prepare();
		}

		marq_status = MARQUEE_NONE;	// Marquee is on so lose it!
		update |= CF_DRAW;			// Needed to clear selection
	}
	if ( poly_status != POLY_NONE)
	{
		poly_status = POLY_NONE;	// Marquee is on so lose it!
		poly_points = 0;
		update |= CF_DRAW;			// Needed to clear selection
	}
	if (tool_type == TOOL_CLONE) init_clone();
	/* Persistent selection frame */
// !!! To NOT show selection frame while placing gradient
//	if ((tool_type == TOOL_SELECT)
	if (((tool_type == TOOL_SELECT) || (tool_type == TOOL_GRADIENT))
		&& (marq_x1 >= 0) && (marq_y1 >= 0)
		&& (marq_x2 >= 0) && (marq_y2 >= 0))
	{
		marq_status = MARQUEE_DONE;
		paint_marquee(MARQ_SHOW, 0, 0, NULL);
	}
	if ((tool_type == TOOL_GRADIENT) && (grad->status != GRAD_NONE))
	{
		if (grad_opacity) update |= CF_DRAW;
		else repaint_grad(NULL);
	}
	update_stuff(update);
	move_perim(perim_wx, perim_wy); // New perimeter in old location
}

static void pressed_view_hori(int state)
{
	view_vsplit = !!state;
	if (view_showing) view_show(); // rearrange
}

void set_image(int state)
{
	static int depth = 0;

	if (state ? --depth : depth++) return;

	cmd_showhide(main_split, state);
}

static char read_hex_dub(char *in)	// Read hex double
{
	static const char chars[] = "0123456789abcdef0123456789ABCDEF";
	const char *p1, *p2;

	p1 = strchr(chars, in[0]);
	p2 = strchr(chars, in[1]);
	return (p1 && p2 ? (((p1 - chars) & 15) << 4) + ((p2 - chars) & 15) : '?');
}

static void parse_drag(main_dd *dt, void **wdata, int what, void **where,
	drag_ext *drag)
{
#ifdef WIN32
	char fname[PATHTXT];
#else
	char fname[PATHBUF];
#endif
	char ch, *tp, *tp2, *txt = drag->data;
	int i, j, nlayer = TRUE;


	if (drag->len <= 0) return;

	set_image(FALSE);

	tp = txt;
	while ((layers_total < MAX_LAYERS) && (tp2 = strstr(tp, "file:")))
	{
		tp = tp2 + 5;
		while (*tp == '/') tp++;
#ifndef WIN32
		// If not windows keep a leading slash
		tp--;
		// If windows strip away all leading slashes
#endif
		i = 0;
		while ((ch = *tp++) > 31) // Copy filename
		{
			if (ch == '%')	// Weed out those ghastly % substitutions
			{
				ch = read_hex_dub(tp);
				tp += 2;
			}
			fname[i++] = ch;
			if (i >= sizeof(fname) - 1) break;
		}
		fname[i] = 0;
		tp--;

#ifdef WIN32
		/* !!! GTK+ uses UTF-8 encoding for URIs on Windows */
		gtkncpy(fname, fname, PATHBUF);
		reseparate(fname);
#endif
		j = detect_image_format(fname);
		if ((j > 0) && (j != FT_NONE) && (j != FT_LAYERS1))
		{
			if (!nlayer || layer_add(0, 0, 1, 0, mem_pal_def, 0))
				nlayer = load_image(fname, FS_LAYER_LOAD, j) == 1;
			if (nlayer) set_new_filename(layers_total, fname);
		}
	}
	if (!nlayer) layer_delete(layers_total);

	layer_refresh_list(layers_total);
	layers_notify_changed();
	set_image(TRUE);
}


static clipform_dd uri_list = { "text/uri-list" };


static void pressed_pal_copy();
static void pressed_pal_paste();
static void pressed_sel_ramp(int vert);

static const signed char arrow_dx[4] = { 0, -1, 1, 0 },
	arrow_dy[4] = { 1, 0, 0, -1 };

static void move_marquee(int action, int *xy, int change, int dir)
{
	int dx = tgrid_dx, dy = tgrid_dy;
	if (!tgrid_snap) dx = dy = change;
	paint_marquee(action,
		xy[0] + dx * arrow_dx[dir], xy[1] + dy * arrow_dy[dir], NULL);
	update_stuff(UPD_SGEOM);
}

///	SCRIPTING

/* Number of args is ((char **)res[0] - res - 1); res[] is NULL-terminated */
char **wj_parse_argv(char *src)
{
	char c, q, q0, *dest, *tmp, **v;
	int n = 0, l = strlen(src);

	dest = tmp = malloc(l + 1);
	q0 = q = ' '; // Start outside word
	while ((c = *src++))
	{
		/* Various quoted states */
		if (q == '#')
		{
			if (c == '\n') q = ' ';
		}
		else if (q == '\\')
		{
			q = q0;
			if (q == '"')
			{
				if ((c != '"') && (c != '\\') && (c != '`') &&
					(c != '$') && (c != '\n')) *dest++ = '\\';
				*dest++ = c;
			}
			else if (c != '\n')
			{
				*dest++ = c;
				q = 0;
			}
		}
		else if (q == '"')
		{
			if (c == '\\') q0 = q , q = c;
			else if (c == '"') q = 0;
			else *dest++ = c;
		}
		else if (q == '\'')
		{
			if (c == '\'') q = 0;
			else *dest++ = c;
		}
		/* Unquoted state - in a word or in between */
		else if ((c == '\n') || (c == ' ') || (c == '\t'))
		{
			if (!q) *dest++ = 0 , n++;
			q = ' ';
		}
		else if (c == '\\') q0 = q , q = c;
		else if ((c == '#') && q) q = c;
		else if ((c == '"') || (c == '\'')) q = c;
		else
		{
			*dest++ = c;
			q = 0;
		}
	}
	/* Final state */
	if (!q) *dest++ = 0 , n++;
	else if ((q == '\\') || (q == '"') || (q == '\'')) n = -1; // Error
	l = dest - tmp;
	if ((n > 0) && (v = realloc(tmp, sizeof(*v) * (n + 1) + l)))
	{
		tmp = (void *)(v + n + 1);
		memmove(tmp, v, l);
		for (l = 0; l < n; l++)
		{
			v[l] = tmp;
			tmp += strlen(tmp) + 1;
		}
		v[n] = NULL;
		return (v);
	}
	/* Syntax error, or empty string */
	free(tmp);
	return (NULL);
}

static void **command_slot(char *cmd)
{
	void **slot;
	int l, m;

	l = strspn(++cmd, "/");
	l += strcspn(cmd + l, "=/");
	slot = find_slot(NEXT_SLOT(main_menubar), cmd, l,
		(cmd[0] != '/') && (cmd[l] == '/'));
	m = 2;
	while (slot && (cmd[l] == '/'))
	{
		cmd += l + 1;
		l = strcspn(cmd, "=/");
		slot = find_slot(NEXT_SLOT(slot), cmd, l, m++);
	}
	return (slot);
}

#define MAX_NESTING 16 /* Defuse recursion bombs */

int run_script(char **res)
{
	static int level;
	void **slot;
	char **cur, *str = NULL, *err = NULL;
	int n;

	level++;
	if (!res || !res[0]) err = _("Empty string or broken quoting");
	else if (res[0][0] != '-') err = _("Script must begin with a command");
	else if (level > MAX_NESTING) err = _("Script nesting limit exceeded");
	else
	{
		user_break = 0;
		for (cur = res; cur[0]; cur++)
		{
			if (cur[0][0] != '-') continue; // Skip to next command
			if (!strcmp(cur[0], "--")) break; // End marker
			slot = command_slot(cur[0]);
			if (!slot) str = _("'%s' does not match any item");
			else if (!cmd_checkv(slot, SLOT_SCRIPTABLE))
				str = _("'%s' matches a non-scriptable item");
			else if (!cmd_checkv(slot, SLOT_SENSITIVE))
				str = _("'%s' matches a disabled item");
			else
			{
				char *chain[3], *tmp = strchr(cur[0], '=');

				script_cmds = cur + 1;
				/* Send default value on, if no toggle-item */
				if (tmp && !slot_data(slot, NULL))
				{
					chain[0] = tmp;
					chain[1] = (void *)&chain[1];
					chain[2] = (void *)script_cmds;
					script_cmds = chain;
				}

				/* Activate the item */
				n = cmd_setstr(slot, tmp + !!tmp); // skip "="
				script_cmds = NULL;

				if (n < 0) str = _("'%s' value does not fit item");
				else if (!user_break) continue;
			}
			break; // Terminate on error
		}
		if (str) err = str = g_strdup_printf(__(str), cur[0]);
		update_stuff(CF_NOW); // Do cumulative update
	}
	level--;
	if (err) alert_box(_("Error"), err, NULL);
	if (str) g_free(str);
	return (!err ? 1 : str ? -1 : 0); // 1 = clean, -1 = buggy, 0 = wrong
}

#define SCRIPT_ITEMS 10
#define SCRIPTS_MAX FACTION_ROWS_TOTAL
#define MAXNAMELEN 2048

#define SCRIPT1_NAME "# Resharpen image"
#define SCRIPT1_CODE "# Resharpen image after rescaling\n" \
	"-effect/unsharp r=1 am=0.4 -effect/unsharp r=30 am=0.1"

static char *script_ini[2] = { "scriptName%d", "script%d" };

static void launch_script(int n)
{
	char txt[64], **res;

	sprintf(txt, script_ini[1], n);
	res = wj_parse_argv(inifile_get(txt, ""));
	run_script(res);
	free(res);
}

static void update_script_menu()	// Populate menu
{
	int i, v, items = 0;
	char txt[64], *nm, *sm, *ns = SCRIPT1_NAME, *ss = SCRIPT1_CODE;
	void **slot;

	/* Show valid slots in menu */
	for (i = 1; i <= SCRIPT_ITEMS; i++)
	{
		sprintf(txt, script_ini[0], i);
		nm = inifile_get(txt, ns);

		sprintf(txt, script_ini[1], i);
		sm = inifile_get(txt, ss);

		slot = menu_slots[MENU_SCRIPT1 - 1 + i];

		if ((v = nm && nm[0] && (nm[0] != '#') && sm && sm[0]))
			cmd_setv(slot, nm, LABEL_VALUE);

		cmd_showhide(slot, v); // Hide by default
		cmd_sensitive(slot, v); // Make insensitive for shortcuts
		items += v;
		ns = ss = "";
	}

	/* Hide submenu if no valid slots */
	cmd_showhide(menu_slots[MENU_SCRIPT_M], items);
	cmd_showhide(menu_slots[MENU_SCRIPT], !items);
}	

typedef struct {
	char *rows[SCRIPTS_MAX][4];
	char *script, *name;
	void **list, **nm, **tx, **exec;
	int nidx, idx, cnt, lock, changed;
} script_dd;

static void update_text(script_dd *dt)
{
	if (dt->changed)
	{
		char **rp = dt->rows[dt->idx];
		cmd_read(dt->tx, dt);
		if (rp[1] != rp[3]) free(rp[1]);
		rp[1] = strdup(dt->script);
		dt->changed = FALSE;
	}
}

static void script_click(script_dd *dt, void **wdata, int what, void **where)
{
	char txt[64], **rp;
	int i, idx[SCRIPTS_MAX];

	if (what == op_EVT_DESTROY) // Finalize
	{
		cmd_sensitive(menu_slots[MENU_SCRIPT], TRUE);
		cmd_sensitive(menu_slots[MENU_SCRIPTC], TRUE);
		return;
	}

	if (what != op_EVT_CANCEL) update_text(dt);

	if (origin_slot(where) == dt->exec) // Run script
	{
		char **res = wj_parse_argv(dt->rows[dt->idx][1]);
		run_script(res);
		free(res);
		return;
	}

	cmd_showhide(wdata, FALSE);
	if (what != op_EVT_CANCEL) // Store scripts
	{
		cmd_peekv(dt->list, idx, sizeof(idx), LISTC_ORDER);
		/* Copy out reordered strings */
		for (i = 0; i < SCRIPTS_MAX; i++)
		{
			if (idx[i] == i) continue;
			rp = dt->rows[i];
			if (rp[0] == rp[2]) rp[0] = strdup(rp[0]);
			if (rp[1] == rp[3]) rp[1] = strdup(rp[1]);
		}
		/* Store into inifile */
		for (i = 0; i < SCRIPTS_MAX; i++)
		{
			rp = dt->rows[i];
			sprintf(txt, script_ini[0], idx[i] + 1);
			if (rp[0] != rp[2]) inifile_set(txt, rp[0]);
			sprintf(txt, script_ini[1], idx[i] + 1);
			if (rp[1] != rp[3]) inifile_set(txt, rp[1]);
		}
		/* Display in menu */
		update_script_menu();
	}

	for (i = 0; i < SCRIPTS_MAX; i++) // Release string memory
	{
		rp = dt->rows[i];
		if (rp[0] != rp[2]) free(rp[0]);
		if (rp[1] != rp[3]) free(rp[1]);
	}

	run_destroy(wdata);
}

static void script_changed(script_dd *dt, void **wdata, int what, void **where)
{
	char **rp;

	if (dt->lock) return;
	if (origin_slot(where) == dt->tx) // Text entry
	{
		dt->changed = TRUE; // Read it later
		return;
	}

	cmd_read(where, dt); // Name entry
	rp = dt->rows[dt->idx];
	if (rp[0] == rp[2]) rp[0] = malloc(MAXNAMELEN);
	strncpy0(rp[0], dt->name, MAXNAMELEN);
	cmd_setv(dt->list, (void *)dt->idx, LISTC_RESET_ROW);
}

static void script_select_row(script_dd *dt, void **wdata, int what, void **where)
{
	char **rp;

	cmd_read(where, dt);

	if (dt->nidx == dt->idx) return; // no change
	dt->lock = TRUE;
	
	/* Update outgoing row */
	update_text(dt);

	/* Get fields from array for incoming row */
	rp = dt->rows[dt->idx = dt->nidx];
	cmd_setv(dt->nm, rp[0], ENTRY_VALUE);
	cmd_setv(dt->tx, rp[1], TEXT_VALUE);

	dt->lock = FALSE;
}

#define WBbase script_dd
static void *script_code[] = {
	WINDOW(_("Script")), // nonmodal
//	WXYWH("script", 400, 400),
	DEFSIZE(400, 400),
	EVENT(DESTROY, script_click),
	HSEP,
	XVBOXB,
	BORDER(SCROLL, 0), BORDER(FRAME, 0), BORDER(ENTRY, 0),
	VSPLIT,
	XSCROLL(1, 1), // auto/auto; 1st page
		WLIST,
		PTXTCOLUMN(rows[0][0], WBsizeof(rows[0]), 200, 0),
		REF(list), LISTCd(nidx, cnt, script_select_row), TRIGGER,
	VBOXS, // 2nd page
		FHBOXB(_("Action")),
		REF(nm), XENTRY(name), EVENT(CHANGE, script_changed),
		WDONE, // FHBOX
		REF(tx), TEXT(script), EVENT(CHANGE, script_changed),
	WDONE, // VBOX
	WDONE, // VSPLIT
	WDONE, // XVBOX
	HSEP,
	EQBOX, CANCELBTN(_("Cancel"), script_click),
		REF(exec), BUTTON(_("Execute"), script_click),
		BUTTON(_("OK"), script_click), FOCUS,
	WSHOW
};
#undef WBbase

static void pressed_script()
{
	script_dd tdata;
	char txt[64], *ns = SCRIPT1_NAME, *ss = SCRIPT1_CODE;
	int i;

	// Make sure the user can only open 1 script window
	cmd_sensitive(menu_slots[MENU_SCRIPT], FALSE);
	cmd_sensitive(menu_slots[MENU_SCRIPTC], FALSE);

	memset(&tdata, 0, sizeof(tdata));
	for (i = 0; i < SCRIPTS_MAX; i++)
	{
		sprintf(txt, script_ini[0], i + 1);
		tdata.rows[i][0] = tdata.rows[i][2] = inifile_get(txt, ns);
		sprintf(txt, script_ini[1], i + 1);
		tdata.rows[i][1] = tdata.rows[i][3] = inifile_get(txt, ss);
		ns = ss = "";
	}

	tdata.idx = 1;
	tdata.cnt = SCRIPTS_MAX;
	run_create(script_code, &tdata, sizeof(tdata));
}

typedef struct {
	char *name;
} name_dd;

#define WBbase name_dd
static void *name_code[] = {
	TOPVBOX, uPATHSTR(name), WSHOW
};
#undef WBbase

static void load_script()
{
	name_dd *dt, tdata = { NULL };
	char *txt, *tx2 = NULL, **res = NULL;
	void **wdata;

	wdata = run_create_(name_code, &tdata, sizeof(tdata), script_cmds);
	run_query(wdata);
	dt = GET_DDATA(wdata);
	txt = slurp_file(dt->name, 0);
	run_destroy(wdata);
	if (!txt)
	{
		alert_box(_("Error"), _("Unable to load script"), NULL);
		return;
	}

	/* Stepping through arguments is done within run_create_(), so here
	 * script_cmds is done with and free for overloading - WJ */
	if (!cmd_mode) tx2 = gtkuncpy(NULL, txt, 0); // Files are in system encoding
	res = wj_parse_argv(tx2 ? tx2 : txt);
	run_script(res);
	free(res);
	free(tx2);
	free(txt);
}

/* layers_box_ (layer.c) - the actual Layers content, tracked regardless
 * of whether it's currently shown; not declared in a header we have
 * visibility into here, hence this direct extern. */
extern void **layers_box_;

static void do_script(int what)
{
	/* TOOLBAR_SETTINGS and TOOLBAR_MODES are independent toolbars again
	 * (see toolbar_code[] in toolbar.c) - each routes to its own box.
	 * TOOLBAR_LAYERS routes to layers_box_ (layer.c) - the actual Layers
	 * content, tracked regardless of whether it's currently shown (in
	 * the combined Settings & Layers window or not) - not layers_dock,
	 * which no longer exists now that Layers isn't dock-mountable any
	 * more (see the "Settings & Layers" floating window, mainwindow.c). */
	void **where = what == TOOLBAR_LAYERS ? layers_box_ :
		toolbar_boxes[what];
	cmd_run_script(where, script_cmds);
}

/* Script mode image info */
typedef struct {
	char *str;
	int dest;
} sinf_dd;

static char *info_dest[] = { "stdout", "standard output",
	"stderr", "standard error", "clipboard" };
#define DEST_STDERR 2
#define DEST_CLIP 4

#define WBbase sinf_dd
static void *sinf_code[] = {
	TOPVBOX,
	XENTRY(str),
	UNLESSv(cmd_mode), OPT(info_dest, DEST_CLIP + 1, dest),
	IFv(cmd_mode), OPT(info_dest, DEST_CLIP, dest),
		FLATTEN,
	WSHOW
};
#undef WBbase

static void interpolate_info()
{
	static sinf_dd tdata = { "", 0 };
	sinf_dd *dt;
	void **res;

	if (!script_cmds) return;
	res = run_create_(sinf_code, &tdata, sizeof(tdata), script_cmds);
	run_query(res);
	dt = GET_DDATA(res);
	if (dt->str[0]) // Do nothing for empty string
	{
		char *s = interpolate_line(dt->str, FALSE);
		if (!s); // Do nothing if could not interpolate
		else if (dt->dest < DEST_CLIP)
		{
			FILE *f = dt->dest < DEST_STDERR ? stdout : stderr;
			fputs(s, f);
			fflush(f); // In case no LF at end of line
		}
		else cmd_setv(((main_dd *)GET_DDATA(main_window_))->clipboard,
			s, CLIP_TEXT);
		free(s);
	}
	run_destroy(res);
}

/* Script mode color picker */
static int pick_pixel(multi_ext *mx, void **where, int ab)
{
	int area[4], *row = mx->rows[0] + 1;

	/* Sanity check */
	if ((mx->mincols < 2) || (mx->fractcol >= 0) || (mx->nrows > 2))
		return (0);

	/* 2 corners */
	if ((mx->nrows == 2) && (mx->ncols == 2))
	{
		area[0] = row[0];
		area[1] = row[1];
		row = mx->rows[1] + 1;
		area[2] = row[0] + 1;
		area[3] = row[1] + 1;
	}
	/* 1 point */
	else if (mx->ncols == 2)
	{
		area[2] = (area[0] = row[0]) + 1;
		area[3] = (area[1] = row[1]) + 1;
	}
	/* Area with size */
	else if (mx->ncols == 4)
	{
		area[2] = (area[0] = row[0]) + row[2];
		area[3] = (area[1] = row[1]) + row[3];
	}
	/* Error */
	else return (0);

	/* Drop previous regular value */
	cmd_set(origin_slot(where), -1);

	if (clip(area, 0, 0, mem_width, mem_height, area))
	{
		int sz = (area[2] -= area[0]) | (area[3] -= area[1]);
		pick_color(area[0], area[1], ab, sz != 1 ? area : NULL, -1);
	}
	return (1);
}

typedef struct {
	int n, mode;
} idx_dd;

static int idx_multi_evt(idx_dd *dt, void **wdata, int what, void **where,
	multi_ext *mx)
{
	/* A/B mode */
	if (dt->mode < 0x100) return (pick_pixel(mx, where, dt->mode));
	/* Unmask/mask mode */
	if ((mx->fractcol >= 0) || (mx->nrows > 1)) return (0);  // Error
	cmd_set(origin_slot(where), 256); // Drop previous regular value
	mem_mask_setv(mx->rows[0] + 1, mx->rows[0][0], dt->mode - 0x100);
	return (1);
}

#define WBbase idx_dd
static void *idx_code[] = {
	TOPVBOX, SPIN(n, -1, 256), EVENT(MULTI, idx_multi_evt), WSHOW
};
#undef WBbase

static int script_idx(int mode)
{
	idx_dd tdata;
	void **res;
	int n;

	if (!script_cmds) return (-1);
	tdata.n = -1;
	tdata.mode = mode;
	res = run_create_(idx_code, &tdata, sizeof(tdata), script_cmds);
	run_query(res);
	n = ((idx_dd *)GET_DDATA(res))->n;
	run_destroy(res);
	return (n);
}

typedef struct {
	int a, b;
} ab_dd;

static int ab_pick_pixel(ab_dd *dt, void **wdata, int what, void **where,
	multi_ext *mx)
{
	return (pick_pixel(mx, where, cmd_read(where, dt) == &dt->b));
}

#define WBbase ab_dd
static void *ab_code[] = {
	TOPVBOX,
	SPIN(a, -1, 256), ALTNAME("A"), EVENT(MULTI, ab_pick_pixel),
	SPIN(b, -1, 256), OPNAME("B"), EVENT(MULTI, ab_pick_pixel),
	WSHOW
};
#undef WBbase

static void script_ab()
{
	static ab_dd tdata = { -1, -1 };
	ab_dd *dt;
	void **res;

	res = run_create_(ab_code, &tdata, sizeof(tdata), script_cmds);
	run_query(res);
	dt = GET_DDATA(res);
	if ((dt->a >= 0) && (dt->a < mem_cols))
		mem_col_A24 = mem_pal[mem_col_A = dt->a];
	if ((dt->b >= 0) && (dt->b < mem_cols))
		mem_col_B24 = mem_pal[mem_col_B = dt->b];
	run_destroy(res);
	update_stuff(UPD_AB);
}

typedef struct {
	int x[3], y[3], n[3], b[3], brush;
	void **nspin;
} nxy_dd;

static void bp_evt(nxy_dd *dt, void **wdata, int what, void **where)
{
	void *var = cmd_read(where, dt);
	int w = dt->x[2] + 1;

	if (var == dt->n)
	{
		int n = dt->n[0];
		dt->x[0] = n % w;
		dt->y[0] = n / w;
		if (dt->brush) mem_set_brush(n);
		else mem_tool_pat = n;
	}
	else if (var == dt->b) mem_tool_pat_B = dt->b[0];
	else if ((what == op_EVT_SCRIPT) && (dt->x[0] >= 0) && (dt->y[0] >= 0))
		cmd_set(dt->nspin, dt->y[0] * w + dt->x[0]);
}

static int bp_pick(nxy_dd *dt, void **wdata, int what, void **where,
	multi_ext *mx)
{
	/* Sanity check */
	if (mx->fractcol >= 0) return (0);  // Error

	/* Grid position */
	if ((mx->nrows == 1) && (mx->ncols == 2))
	{
		int *row = mx->rows[0] + 1, x = row[0], y = row[1];
		cmd_set(where, bounded(y, 0, dt->y[2]) * (dt->x[2] + 1) +
			bounded(x, 0, dt->x[2]));
		return (1);
	}

	return (0); // Error
}

static char *brush_txt[TOOL_SPRAY + 1] = { "Square", "Circle",
	"Horizontal", "Vertical", "Slash", "Backslash", "Spray" };

#define WBbase nxy_dd
static void *bp_code[] = {
	TOPVBOX,
	REF(nspin), SPINa(n), EVENT(CHANGE, bp_evt), EVENT(MULTI, bp_pick),
	UNLESSx(brush, 1), ALTNAME("A"), IFvx(pattern_B, 1), /* && */
		SPINa(b), EVENT(CHANGE, bp_evt), EVENT(MULTI, bp_pick), OPNAME("B"),
	ENDIF(1),
	SPINa(x), EVENT(SCRIPT, bp_evt), OPNAME("X"),
	SPINa(y), EVENT(SCRIPT, bp_evt), OPNAME("Y"),
	IFx(brush, 1),
		RPACKv(brush_txt, TOOL_SPRAY + 1, 1, brush_type),
			 EVENT(SELECT, bp_evt), OPNAME("Type"),
		SPINv(tool_size, 1, 255), EVENT(CHANGE, bp_evt), OPNAME("Size"),
		SPINv(tool_flow, 1, 255), EVENT(CHANGE, bp_evt), OPNAME("Flow"),
	ENDIF(1),
	WSHOW
};
#undef WBbase

static void script_bp(int mode)
{
	nxy_dd tdata;

	memset(&tdata, 0, sizeof(tdata));
	tdata.x[1] = tdata.y[1] = -1;
	if (mode == CHOOSE_BRUSH)
	{
		tdata.x[2] = BRUSH_GRID_W - 1;
		tdata.y[2] = BRUSH_GRID_H - 1;
		tdata.x[0] = tdata.y[0] = -1;
		tdata.brush = TRUE;
	}
	else
	{
		tdata.x[2] = patterns_grid_w - 1;
		tdata.y[2] = patterns_grid_h - 1;
		tdata.n[0] = mem_tool_pat;
		tdata.b[0] = mem_tool_pat_B;
		tdata.x[0] = mem_tool_pat % patterns_grid_w;
		tdata.y[0] = mem_tool_pat / patterns_grid_w;
		tdata.n[1] = tdata.b[1] = -DEF_PATTERNS;
	}
	tdata.n[2] = tdata.b[2] = (tdata.x[2] + 1) * (tdata.y[2] + 1) - 1;
	run_destroy(run_create_(bp_code, &tdata, sizeof(tdata), script_cmds));
	if (mode == CHOOSE_BRUSH)
	{
		change_to_tool(TTB_PAINT);
		update_stuff(UPD_BRUSH);
	}
	else update_stuff(UPD_PAT);
}

typedef struct {
	int w, h, rxy[4];
	multi_ext *mx;
	void **group;
} rect_dd;

static int make_select(rect_dd *dt, void **wdata, int what, void **where,
	multi_ext *mx)
{
	/* Drop previous polygon if any */
	free(dt->mx);
	dt->mx = NULL;

	/* Sanity check */
	if ((mx->mincols < 2) || (mx->fractcol >= 0)) return (0);
	if ((mx->ncols != 2) && ((mx->nrows != 1) || (mx->ncols != 4)))
		return (0);

	/* Point/rectangle selection */
	if (mx->nrows <= 2)
	{
		int *row = mx->rows[0] + 1;
		dt->rxy[0] = row[0];
		dt->rxy[1] = row[1];
		if (mx->nrows > 1) row = mx->rows[1] + 1;
		dt->rxy[2] = row[0];
		dt->rxy[3] = row[1];
		if (mx->ncols > 2)
		{
			dt->rxy[2] += row[2] - 1;
			dt->rxy[3] += row[3] - 1;
		}
		cmd_reset(dt->group, dt); // Update widgets
		return (1);
	}

	/* Polygon selection */
	dt->mx = mx;
	return (-1); // Keep the data
}

#define WBbase rect_dd
static void *rect_code[] = {
	TOPVBOX, EVENT(MULTI, make_select), OPNAME(""),
	REF(group), GROUPR,
	SPIN(rxy[0], 0, MAX_WIDTH - 1), OPNAME("x0"),
	SPIN(rxy[1], 0, MAX_HEIGHT - 1), OPNAME("y0"),
	SPIN(rxy[2], 0, MAX_WIDTH - 1), OPNAME("x1"),
	SPIN(rxy[3], 0, MAX_HEIGHT - 1), OPNAME("y1"),
	SPIN(w, 0, MAX_WIDTH), OPNAME("width"),
	SPIN(h, 0, MAX_HEIGHT), OPNAME("height"),
	WSHOW
};
#undef WBbase

static multi_ext *script_rect(int *rect)
{
	static rect_dd tdata = { 0, 0, { 0, 0, MAX_WIDTH - 1, MAX_HEIGHT - 1 } };
	rect_dd *dt;
	multi_ext *mx;
	void **res;

	copy4(rect, tdata.rxy);
	if (!script_cmds) return (NULL);

	res = run_create_(rect_code, &tdata, sizeof(tdata), script_cmds);
	run_query(res);
	dt = GET_DDATA(res);
	mx = dt->mx;
	if (dt->w) dt->rxy[2] = dt->rxy[0] + dt->w - 1;
	if (dt->h) dt->rxy[3] = dt->rxy[1] + dt->h - 1;
	copy4(rect, dt->rxy);
	run_destroy(res);
	return (mx);
}

typedef struct {
	int swap, mx, dx, dy, align, x, y;
} paste_dd;

static char *paste_align[] = { "Left", "Right", "Top", "Bottom", "Centre" };

static void align_evt(paste_dd *dt, void **wdata, int what, void **where)
{
	cmd_read(where, dt);
	switch (dt->align)
	{
	case 0: // Left
		dt->dx = 0; break;
	case 1: // Right
		dt->dx = mem_clip_w - 1; break;
	case 2: // Top
		dt->dy = 0; break;
	case 3: // Bottom
		dt->dy = mem_clip_h - 1; break;
	case 4: // Center
		dt->dx = mem_clip_w / 2; dt->dy = mem_clip_h / 2; break;
	}
}

static int do_paste(paste_dd *dt, void **wdata, int what, void **where,
	multi_ext *mx)
{
	int i, fr, mode, rows, dx = dt->dx, dy = dt->dy, p = MAX_PRESSURE;

	/* Sanity check */
	if ((mx->ncols > 3) || (mx->mincols < 2) ||
		((mx->fractcol >= 0) && (mx->fractcol != 2))) return (0); // Error

	do_tool_action(TC_PASTE_DRAG, marq_x1, marq_y1, 0);

	mode = dt->swap ? TC_PASTE_PSWAP | TCF_PRES | TCF_ONCE :
		TC_PASTE_PAINT | TCF_PRES | TCF_ONCE;
	fr = mx->fractcol == 2;
	rows = mx->nrows;
	for (i = 0; i < rows; i++)
	{
		int *row = mx->rows[i];
		if (row[0] > 2) p = bounded(fr ? row[3] :
			(row[3] * MAX_PRESSURE) / 100, 0, MAX_PRESSURE);
		do_tool_action(mode, row[1] - dx, row[2] - dy, p);
	}

	do_tool_action(TC_SEL_STOP, marq_x1, marq_y1, 0);
	tool_done();
	dt->mx = TRUE;
	return (1);
}

#define WBbase paste_dd
static void *paste_code[] = {
	TOPVBOX,
	OPT(paste_align, 5, align), EVENT(SCRIPT, align_evt),
		ALTNAME("Align"), FLATTEN, EVENT(MULTI, do_paste),
	CHECK("swap", swap), EVENT(CHANGE, align_evt),
	SPIN(x, -MAX_WIDTH, MAX_WIDTH), OPNAME("x0"),
	SPIN(y, -MAX_HEIGHT, MAX_HEIGHT), OPNAME("y0"),
	WSHOW
};
#undef WBbase

void script_paste(int centre)
{
	paste_dd tdata, *dt;
	void **res;

	memset(&tdata, 0, sizeof(tdata));
	tdata.x = marq_x1;
	tdata.y = marq_y1;
	if (centre)
	{
		tdata.x += tdata.dx = mem_clip_w / 2;
		tdata.y += tdata.dy = mem_clip_h / 2;
		tdata.align = 4;
	}
	res = run_create_(paste_code, &tdata, sizeof(tdata), script_cmds);
	run_query(res);
	dt = GET_DDATA(res);
	if (!dt->mx) // No commits yet - paste at x & y
	{
		int x = dt->x - dt->dx, y = dt->y - dt->dy;
		if ((marq_x1 ^ x) | (marq_y1 ^ y)) // Moved
			paint_marquee(MARQ_MOVE, x, y, NULL);
		commit_paste(dt->swap, NULL);
		tool_done();
	}
	run_destroy(res);
	update_stuff(UPD_SGEOM);
}

typedef struct {
	int n[3];
} inrange_dd;

#define WBbase inrange_dd
static void *inrange_code[] = {
	TOPVBOX, SPINa(n), WSHOW
};
#undef WBbase

static int script_inrange(int n0, int nmin, int nmax)
{
	if (script_cmds)
	{
		inrange_dd tdata = { { n0, nmin, nmax } };
		void **res = run_create_(inrange_code, &tdata, sizeof(tdata), script_cmds);
		run_query(res);
		n0 = ((inrange_dd *)GET_DDATA(res))->n[0];
		run_destroy(res);
	}
	return (n0);
}

static void do_act_esc()
{
	if ((tool_type == TOOL_SELECT) || (tool_type == TOOL_POLYGON))
		pressed_select(FALSE);
	else if (tool_type == TOOL_LINE)
	{
		stop_line();
		update_sel_bar(FALSE);
	}
	else if ((tool_type == TOOL_GRADIENT) &&
		(gradient[mem_channel].status != GRAD_NONE))
	{
		do_grad_action(TC_GRAD_CLEAR, 0, 0);
		update_sel_bar(FALSE);
	}
}

static void select_poly(multi_ext *mx)
{
	int i, rows = mx->nrows;

	for (i = 0; i < rows; i++)
	{
		int *row = mx->rows[i] + 1;
		do_tool_action(i ? TC_POLY_ADD | TCF_ONCE : TC_POLY_START,
			bounded(row[0], 0, mem_width - 1),
			bounded(row[1], 0, mem_height - 1), 0);
	}
	do_tool_action(TC_POLY_CLOSE, 0, 0, 0);
}

/* Pixels of the channel that are zero and enclosed by non-zero ones (not
 * reachable from the image border): the holes of a ring-shaped area. Returns
 * a map (255 = hole) or NULL if there is none (or no memory) */
static unsigned char *channel_holes(const unsigned char *mask, int w, int h)
{
	size_t k, j = (size_t)w * h, sp = 0;
	unsigned char *hole = calloc(j, 1);
	int *stack = malloc(j * sizeof(int)), any = 0;

	if (!hole || !stack)
	{
		free(hole);
		free(stack);
		return (NULL);
	}
#define HPUSH(P) do { if (!mask[P] && !hole[P]) { hole[P] = 2; stack[sp++] = (P); } } while (0)
	for (k = 0; k < (size_t)w; k++) { HPUSH(k); HPUSH(j - 1 - k); }
	for (k = 0; k < (size_t)h; k++) { HPUSH(k * w); HPUSH(k * w + w - 1); }
	while (sp)
	{
		int p = stack[--sp], x = p % w, y = p / w;

		if (x > 0) HPUSH(p - 1);
		if (x < w - 1) HPUSH(p + 1);
		if (y > 0) HPUSH(p - w);
		if (y < h - 1) HPUSH(p + w);
	}
#undef HPUSH
	free(stack);
	for (k = 0; k < j; k++) /* 2 = outside, 0 on a zero pixel = enclosed */
	{
		if (hole[k] == 2) hole[k] = 0;
		else if (!mask[k]) hole[k] = 255, any = 1;
		else hole[k] = 0;
	}
	if (!any)
	{
		free(hole);
		return (NULL);
	}
	return (hole);
}

#define POLY_CONV_MAX 1000	/* Points allowed when converting a channel */

/* Turns a channel (Alpha / Selection / Mask) into a real, editable polygon
 * selection: the outer outline of its largest non-zero area, simplified */
static void pressed_sel_to_poly(int chan)
{
	unsigned char *mask;
	char buf[300];
	int (*pts)[2], n, i, others = 0;

	if ((chan < CHN_ALPHA) || (chan > CHN_MASK)) return;
	mask = mem_img[chan];
	if (!mask)
	{
		if (!script_cmds)
		{
			snprintf(buf, sizeof(buf), gettext("There is no %s channel"),
				channames[chan]);
			alert_box(_("Error"), buf, NULL);
		}
		return;
	}
	if (marq_status >= MARQUEE_PASTE)
	{
		if (!script_cmds) alert_box(_("Error"),
			_("Place or cancel the pasted area first"), NULL);
		return;
	}
	pts = malloc(POLY_CONV_MAX * sizeof(*pts));
	if (!pts)
	{
		memory_errors(1);
		return;
	}
	n = selmask_to_polygon(mask, mem_width, mem_height, 1, POLY_CONV_MAX - 1,
		pts, &others);
	if (n < 0)
	{
		free(pts);
		memory_errors(1);
		return;
	}
	if (n < 3)
	{
		free(pts);
		if (!script_cmds)
		{
			if (n) snprintf(buf, sizeof(buf), gettext("The %s channel has "
				"no area large enough to make a polygon"), channames[chan]);
			else snprintf(buf, sizeof(buf),
				gettext("The %s channel is empty"), channames[chan]);
			alert_box(_("Error"), buf, NULL);
		}
		return;
	}

	/* A ring (hole inside the area): the outline, a bridge, the hole, and the
	 * bridge back - the even-odd filling cancels the bridge out, as in
	 * Invert Selection. Only the largest hole is kept */
	{
		unsigned char *holes = channel_holes(mask, mem_width, mem_height);

		if (holes)
		{
			int (*hp)[2] = malloc(POLY_CONV_MAX * sizeof(*hp)), m, hothers = 0;

			m = hp ? selmask_to_polygon(holes, mem_width, mem_height, 1,
				POLY_CONV_MAX - 3 - n, hp, &hothers) : 0;
			if ((m >= 3) && (n + m + 2 <= POLY_CONV_MAX))
			{
				pts[n][0] = pts[0][0], pts[n][1] = pts[0][1];
				memcpy(pts + n + 1, hp, m * sizeof(*hp));
				pts[n + 1 + m][0] = hp[0][0], pts[n + 1 + m][1] = hp[0][1];
				n += m + 2;
				others += hothers;
			}
			free(hp);
			free(holes);
		}
	}
	{
		int save = poly_smooth_opt;

		poly_smooth_opt = FALSE; /* The corners and the bridge stay as they are */
		pressed_select(FALSE); // Drop the current selection, if any
		change_to_tool(TTB_POLY);
		for (i = 0; i < n; i++)
			do_tool_action(i ? TC_POLY_ADD | TCF_ONCE : TC_POLY_START,
				pts[i][0], pts[i][1], 0);
		do_tool_action(TC_POLY_CLOSE, 0, 0, 0);
		poly_smooth_opt = save;
	}
	free(pts);

	if (others && !script_cmds)
	{
		snprintf(buf, sizeof(buf), gettext("Only the largest area of the %s "
			"channel was converted: the other areas were ignored"),
			channames[chan]);
		alert_box(_("Warning"), buf, NULL);
	}
}

/* Alt+Up / Alt+Down on a plain rectangle selection: turns the rectangle one
 * degree, as a polygon selection of 4 corners. The turns add up on the
 * rectangle as it was, so going back is exact. The polygon made here is
 * recognised by its points: if it was touched, a new start is made from
 * what is selected */
static void pressed_rotate_rect_deg(int back)
{
	int i, save, cont, pt[4][2];

	cont = rr_valid();
	if (!cont)
	{
		if ((tool_type != TOOL_SELECT) || (marq_status != MARQUEE_DONE))
			return; // Only a plain rectangle
		rr_from_marquee();
	}
	rr_total = (rr_total + (back ? -100 : 100)) % 36000;
	rr_corners(pt, rr_cx, rr_cy, rr_hw, rr_hh, FALSE);
	if (cont)
	{
		rr_apply(pt); // The same polygon, in place
		return;
	}
	save = poly_smooth_opt;
	poly_smooth_opt = FALSE; // The corners stay corners
	pressed_select(FALSE); // Drop the current selection
	change_to_tool(TTB_POLY);
	for (i = 0; i < 4; i++)
		do_tool_action(i ? TC_POLY_ADD | TCF_ONCE : TC_POLY_START,
			pt[i][0], pt[i][1], 0);
	do_tool_action(TC_POLY_CLOSE, 0, 0, 0);
	poly_smooth_opt = save;
	rr_ok = (poly_status == POLY_DONE) && (poly_points == 4);
	if (rr_ok) memcpy(rr_pts, poly_mem, sizeof(rr_pts));
}

static int tool_command(main_dd *dt, void **wdata, int what, void **where,
	multi_ext *mx)
{
	int *row;
	int i, p, fr, rows = mx->nrows, res = 0;

	do_act_esc();
	switch (tool_type)
	{
	case TOOL_GRADIENT:
		if ((rows == 1) && (mx->ncols < 3)) res = 1; // Valid clear op
		if ((rows != 2) || (mx->ncols != 2) || (mx->mincols != 2) ||
			(mx->fractcol >= 0)) break; // Error
		row = mx->rows[0] + 1;
		do_grad_action(TC_GRAD_START,
			bounded(row[0], -MAX_WIDTH, MAX_WIDTH),
			bounded(row[1], -MAX_HEIGHT, MAX_HEIGHT));
		row = mx->rows[1] + 1;
		do_grad_action(TC_GRAD_SET1,
			bounded(row[0], -MAX_WIDTH, MAX_WIDTH),
			bounded(row[1], -MAX_HEIGHT, MAX_HEIGHT));
		res = 1;
		break;
	case TOOL_LINE:
		if ((rows < 2) || (mx->ncols != 2) || (mx->mincols != 2) ||
			(mx->fractcol >= 0)) break; // Error
		for (i = 0; i < rows; i++)
		{
			row = mx->rows[i] + 1;
			do_tool_action(TC_LINE_START,
				bounded(row[0], 0, mem_width - 1),
				bounded(row[1], 0, mem_height - 1), MAX_PRESSURE);
			line_status = LINE_LINE;
		}
		stop_line();
		res = 1;
		break;
	case TOOL_SELECT:
		if ((rows > 2) || (mx->ncols != 2) || (mx->mincols != 2) ||
			(mx->fractcol >= 0)) break; // Error
		row = mx->rows[0] + 1;
		do_tool_action(TC_SEL_START,
				bounded(row[0], 0, mem_width - 1),
				bounded(row[1], 0, mem_height - 1), 0);
		if (rows > 1) row = mx->rows[1] + 1;
		do_tool_action(TC_SEL_TO,
				bounded(row[0], 0, mem_width - 1),
				bounded(row[1], 0, mem_height - 1), 0);
		do_tool_action(TC_SEL_STOP, 0, 0, 0);
		res = 1;
		break;
	case TOOL_POLYGON:
		if ((mx->ncols != 2) || (mx->mincols != 2) ||
			(mx->fractcol >= 0)) break; // Error
		select_poly(mx);
		res = 1;
		break;
	default: /* Regular painting tools */
		if ((mx->ncols > 3) || (mx->mincols < 2) ||
			((mx->fractcol >= 0) && (mx->fractcol != 2))) break; // Error
		fr = mx->fractcol == 2;
		p = MAX_PRESSURE;
		for (i = 0; i < rows; i++)
		{
			row = mx->rows[i];
			if (row[0] > 2) p = bounded(fr ? row[3] :
				(row[3] * MAX_PRESSURE) / 100, 0, MAX_PRESSURE);
			do_tool_action(TC_PAINT | TCF_PRES | TCF_ONCE,
				bounded(row[1], 0, mem_width - 1),
				bounded(row[2], 0, mem_height - 1), p);
		}
		res = 1;
		break;
	}

	if (res) /* Do as for button release */
	{
		tool_done();
		update_menus();
	}
	return (res);
}

void *scriptbar_code[] = {
	EVENT(MULTI, tool_command), ALTNAME(""), // for tools toolbar
	RET
};

static float new_zoom(int mode, float zoom)
{
	return (!mode ? // Zoom in
		(zoom >= 1 ? zoom + 1 : 1.0 / (rint(1.0 / zoom) - 1)) :
		mode == -1 ? // Zoom out
		(zoom > 1 ? zoom - 1 : 1.0 / (rint(1.0 / zoom) + 1)) :
		mode > 0 ? mode : -1.0 / mode); // Zoom to given factor/divisor
}

/* ---- CMYK/Grayscale export via ImageMagick's "convert" - see
 * ACT_EXPORT_CMYK (mainwindow.h) and the "Export CMYK" File submenu
 * above. Acts on the file already saved to disk (mem_filename) - the
 * image must be saved first. Profile paths are set in the "Paths"
 * preferences tab (prefs.c) and stored directly in the .mtpaint inifile,
 * like every other configurable path (Default Palette, Patterns, etc.) -
 * CMYK_SRC_INI + CMYK_DEST_INI together for Perceptual/Relative (only
 * the rendering intent differs between the two), and CMYK_GREY_INI on
 * its own for Grayscale mode - that conversion doesn't go through a
 * source profile at all, see export_cmyk() below. */
#define CMYK_MODE_PERCEPTUAL 0
#define CMYK_MODE_RELATIVE   1
#define CMYK_MODE_GREY       2

static void export_cmyk(int cmode)
{
	char src_profile[PATHBUF], cmyk_profile[PATHBUF], grey_profile[PATHBUF];
	char base[PATHBUF], output_file[PATHBUF], *dot, *suffix;
	char *argv[24], *tmp_png = NULL;
	int argc = 0, res, tiff = cmode >= 3;
	gint exit_status;
	GError *err = NULL;

	cmode %= 3; /* 3..5 = the same three modes, TIFF output */
	if (!mem_filename)
	{
		alert_box(_("Error"),
			_("Please save the image to a file first"), NULL);
		return;
	}
	/* The conversion needs a file: the current image goes to a temporary PNG, so neither a
	 * composition file nor unsaved changes matter, and nothing is saved */
	{
		ls_settings st;
		int fd = g_file_open_tmp("andypop_cmykXXXXXX.png", &tmp_png, NULL);

		if (fd < 0)
		{
			alert_box(_("Error"), _("Unable to save file"), NULL);
			return;
		}
		close(fd);
		if (!script_cmds && paste_commit && (marq_status >= MARQUEE_PASTE))
		{
			commit_paste(FALSE, NULL);
			pen_down = 0;
			mem_undo_prepare();
			pressed_select(FALSE);
		}
		init_ls_settings(&st, NULL);
		st.ftype = FT_PNG;
		st.mode = FS_LAYER_SAVE; // Silent
		st.xpm_trans = -1;
		st.hot_x = st.hot_y = -1;
		st.png_compression = 1;
		/* The current image only (the current layer of a composition): whoever
		 * wants the layers merged does it before exporting */
		memcpy(st.img, mem_img, sizeof(chanlist));
		st.pal = mem_pal;
		st.width = mem_width;
		st.height = mem_height;
		st.bpp = mem_img_bpp;
		st.colors = mem_cols;
		res = save_image(tmp_png, &st);
		if (res)
		{
			g_unlink(tmp_png);
			g_free(tmp_png);
			alert_box(_("Error"), _("Unable to save file"), NULL);
			return;
		}
	}
	strncpy0(src_profile, inifile_get(CMYK_SRC_INI, ""), PATHBUF);
	strncpy0(cmyk_profile, inifile_get(CMYK_DEST_INI, ""), PATHBUF);
	strncpy0(grey_profile, inifile_get(CMYK_GREY_INI, ""), PATHBUF);
	if (cmode != CMYK_MODE_GREY ? !src_profile[0] || !cmyk_profile[0] :
		!grey_profile[0])
	{
		g_unlink(tmp_png);
		g_free(tmp_png);
		alert_box(_("Error"), _("CMYK profile paths are not configured.\n"
			"Set them in Preferences, under the \"Paths\" tab."), NULL);
		return;
	}

	strncpy0(base, mem_filename, PATHBUF);
	dot = strrchr(base, '.');
	if (dot) *dot = '\0';
	suffix = cmode == CMYK_MODE_GREY ? "g" : cmode == CMYK_MODE_RELATIVE ?
		"r" : "p";
	snprintf(output_file, PATHBUF, "%s_cmyk_%s.%s", base, suffix, tiff ? "tif" : "jpg");

	argv[argc++] = "convert";
	argv[argc++] = tmp_png;
	if (cmode == CMYK_MODE_GREY)
	{
		// No source profile for this one - straight to greyscale + profile
		argv[argc++] = "-colorspace";
		argv[argc++] = "Gray";
		argv[argc++] = "-intent";
		argv[argc++] = "relative";
		argv[argc++] = "-profile";
		argv[argc++] = grey_profile;
	}
	else
	{
		argv[argc++] = "-profile";
		argv[argc++] = src_profile;
		argv[argc++] = "-intent";
		argv[argc++] = cmode == CMYK_MODE_RELATIVE ? "relative" : "perceptual";
		/* ImageMagick ignores "-set profile:bpc": only this option applies black
		 * point compensation, which is what makes Relative differ from Perceptual */
		if (cmode == CMYK_MODE_RELATIVE) argv[argc++] = "-black-point-compensation";
		argv[argc++] = "-profile";
		argv[argc++] = cmyk_profile;
	}
	if (tiff) /* no transparency in CMYK: white; LZW keeps the ICC profile */
	{
		argv[argc++] = "-background";
		argv[argc++] = "white";
		argv[argc++] = "-alpha";
		argv[argc++] = "remove";
		argv[argc++] = "-compress";
		argv[argc++] = "LZW";
	}
	else
	{
		argv[argc++] = "-quality";
		argv[argc++] = "90";
	}
	argv[argc++] = output_file;
	argv[argc] = NULL;

	// No shell involved (argv passed directly) - safe with spaces in paths
	res = g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL,
		NULL, NULL, &exit_status, &err);
	if (res) res = g_spawn_check_wait_status(exit_status, &err);
	g_unlink(tmp_png);
	g_free(tmp_png);

	if (!res)
	{
		char mess[PATHBUF + 256];
		snprintf(mess, sizeof(mess), _("CMYK export failed: %s"),
			err ? err->message : _("unknown error"));
		alert_box(_("Error"), mess, NULL);
		if (err) g_error_free(err);
		return;
	}

	{
		char mess[PATHBUF + 64];
		snprintf(mess, sizeof(mess), _("Exported to: %s"), output_file);
		alert_box(_("Success"), mess, NULL);
	}
}

void action_dispatch(int action, int mode, int state, int kbd)
{
	int change = mode & 1 ? mem_nudge : 1, dir = (mode >> 1) - 1;

	switch (action)
	{
	case ACT_QUIT:
		quit_all(mode); break;
	case ACT_ZOOM:
		align_size(new_zoom(mode, can_zoom));
		break;
	case ACT_VIEW:
		toggle_view(); break;
	case ACT_PAN:
		pressed_pan(); break;
	case ACT_CROP:
		pressed_crop(); break;
	case ACT_SWAP_AB:
		mem_swap_cols(TRUE); break;
	case ACT_TOOL:
		if (state || kbd) change_to_tool(mode); // Ignore DEactivating buttons
		break;
	case ACT_SEL_MOVE:
		/* Gradient tool has precedence over selection */
		if ((tool_type != TOOL_GRADIENT) && (marq_status > MARQUEE_NONE))
			move_marquee(MARQ_MOVE, marq_xy, change, dir);
		else move_mouse(change * arrow_dx[dir], change * arrow_dy[dir], 0);
		break;
	case ACT_OPAC:
		/* mode == 999 is the toolbar icon's dedicated toggle sentinel -
		 * kept distinct from the 1-10 (10%-100%) menu values and 0/-1
		 * (increase/decrease) so existing callers are unaffected. */
		pressed_opacity(mode == 999 ? (tool_opacity != 255 ? 255 : 0) :
			mode > 0 ? (255 * mode) / 10 :
			tool_opacity + 1 + mode + mode);
		break;
	case ACT_LR_MOVE:
		/* User is selecting so allow CTRL+arrow keys to resize the
		 * marquee; for consistency, gradient tool blocks this */
		if ((tool_type != TOOL_GRADIENT) && (marq_status == MARQUEE_DONE))
			move_marquee(MARQ_SIZE, marq_xy + 2, change, dir);
		else if (bkg_flag && !layer_selected)
		{
			/* !!! Later, maybe localize redraw to the changed part */
			bkg_x += change * arrow_dx[dir];
			bkg_y += change * arrow_dy[dir];
			update_stuff(UPD_RENDER);
		}
		else if (layers_total) move_layer_relative(layer_selected,
			change * arrow_dx[dir], change * arrow_dy[dir]);
		break;
	case ACT_ESC: do_act_esc(); break;
	case ACT_SPLDEL: spline_del_last(); break;
	case ACT_COMMIT:
		if (marq_status >= MARQUEE_PASTE)
		{
			commit_paste(mode, NULL);
			pen_down = 0;	// Ensure each press of enter is a new undo level
			mem_undo_prepare();
		}
		else move_mouse(0, 0, 1);
		break;
	case ACT_RCLICK:
		if (marq_status < MARQUEE_PASTE) move_mouse(0, 0, 3);
		break;
	case ACT_ARROW: draw_arrow(mode); break;
	case ACT_A:
	case ACT_B:
		action = action == ACT_B;
		dir = script_idx(action);
		if (!mode && (dir < 0)); // Nothing to do
		else if (mem_channel == CHN_IMAGE)
		{
			mode = mode ? mode + mem_col_[action] : dir;
			if ((mode >= 0) && (mode < mem_cols))
				mem_col_[action] = mode;
			mem_col_24[action] = mem_pal[mem_col_[action]];
		}
		else
		{
			mode = mode ? mode + channel_col_[action][mem_channel] : dir;
			if ((mode >= 0) && (mode <= 255))
				channel_col_[action][mem_channel] = mode;
		}
		update_stuff(UPD_CAB);
		break;
	case ACT_SIZE:
		/* Ordinary keyboard/menu deltas (+1/-1 etc.) stay relative; the
		 * "Reset Size" toolbar icon passes a large sentinel mode to
		 * toggle between 40 (the practical/common upper size, well
		 * under the spinbutton's hard technical limit of 255) and 1
		 * (the minimum), based on where the value currently sits. */
		tool_size = mode > 1000 ? (tool_size != 40 ? 40 : 1) :
			bounded(tool_size + mode, 1, 255);
		update_stuff(UPD_BRUSH);
		break;
	case ACT_FLOW:
		/* Same toggle convention as ACT_SIZE above, between 255 (max)
		 * and 1 (min). */
		tool_flow = mode > 1000 ? (tool_flow != 255 ? 255 : 1) :
			bounded(tool_flow + mode, 1, 255);
		update_stuff(UPD_BRUSH);
		break;
	case ACT_TOGGLE_SUBGROUP:
		if (!mode) show_flip_rotate = state;
		else if (mode == 2) show_anim_buttons = state;
		else if (mode == 3) show_channel_buttons_sm = state;
		else if (mode >= 4) toolbar_tools_user(mode, state);
		else show_channel_buttons = state;
		toolbar_toggle_subgroup(mode);
		break;
	case ACT_EXPORT_CMYK:
		export_cmyk(mode);
		break;
	case ACT_SEL_INVERT:
		pressed_sel_invert(); break;
	case ACT_SEL_TOMASK:
		pressed_sel_to_mask(); break;
	case ACT_SEL_TOALPHA:
		pressed_sel_to_alpha(); break;
	case ACT_SEL_SOFTEN:
		pressed_sel_soften(); break;
	case ACT_EXPORT_LAYERS:
		layers_export_folder();
		break;
	case ACT_PAT:
		mem_tool_pat = bounded(mem_tool_pat + mode, -DEF_PATTERNS,
			patterns_grid_w * patterns_grid_h - 1);
		update_stuff(UPD_PAT);
		break;
	case ACT_CHANNEL:
		if (kbd) state = TRUE;
		if (mode < 0) pressed_channel_create(mode);
		else pressed_channel_edit(state, mode);
		/* Keep the toolbar's Edit Image/Alpha/Selection/Mask radio
		 * buttons in sync too - clicking the *menu* item (or its
		 * keyboard shortcut, Shift+1..4) only updates menu_chan's
		 * display within the menu's own radio group, not the separate
		 * toolbar widgets bound to the same variable (same underlying
		 * reason as layer_select() needing this in layer.c).
		 * toolbar_update_settings() too - it also swaps the Settings
		 * tab's own Channel Intensity icon (ts_channel_icon_update()),
		 * which toolbar_sync_channel_buttons() alone doesn't touch -
		 * without it, a channel *just created* via this same shortcut
		 * (e.g. Shift+2 for Alpha, when no alpha channel existed yet)
		 * left the icon stale until the *next* channel switch. */
		toolbar_sync_channel_buttons();
		toolbar_update_settings();
		break;
	case ACT_VWZOOM:
		vw_align_size(new_zoom(mode, vw_zoom));
		break;
	case ACT_SAVE:
		pressed_save_file(); break;
	case ACT_FACTION:
		pressed_file_action(mode); break;
	case ACT_LOAD_RECENT:
		pressed_load_recent(mode); break;
	case ACT_DO_UNDO:
		if (mode >= 2) /* Undo/redo the whole "all layers" batch */
		{
			if (!batch_can_undo(mode & 1)) /* The menu was out of date: say why, and fix it */
				alert_box(_("Information"), _("The batch cannot be undone any more: "
					"a layer has been modified, added or removed since."), NULL);
			else batch_undo(mode & 1);
			update_menus();
		}
		else pressed_do_undo(mode, script_inrange(1, 1,
			mode ? mem_undo_redo : mem_undo_done));
		/* Undo/redo can restore a previous active channel (or layer,
		 * or tool settings) - keep the toolbar's channel buttons and
		 * Settings tab in sync with whatever state it leaves things
		 * in, for the same reason as ACT_CHANNEL above. */
		toolbar_sync_channel_buttons();
		toolbar_update_settings();
		break;
	case ACT_COPY:
		pressed_copy(mode); break;
	case ACT_PASTE:
		pressed_paste(mode);
		if (script_cmds && (marq_status >= MARQUEE_PASTE))
			script_paste(mode); // Move and commit
		break;
	case ACT_COPY_PAL:
		pressed_pal_copy(); break;
	case ACT_PASTE_PAL:
		pressed_pal_paste(); break;
	case ACT_LOAD_CLIP:
		load_clip(mode); break;
	case ACT_SAVE_CLIP:
		save_clip(mode); break;
	case ACT_TBAR:
		pressed_toolbar_toggle(state, mode); break;
	case ACT_DOCK:
		if (!kbd) toggle_dock(show_dock = state);
		else if (cmd_checkv(menu_slots[MENU_DOCK], SLOT_SENSITIVE))
			cmd_set(menu_slots[MENU_DOCK], !show_dock);
		break;
	case ACT_CENTER:
		pressed_centralize(state); break;
	case ACT_GRID:
		zoom_grid(state); break;
	case ACT_SNAP:
		tgrid_snap = state;
		break;
	case ACT_TGRID:
		show_tile_grid = state;
		update_stuff(UPD_RENDER);
		break;
	case ACT_VWWIN:
		if (state) view_show();
		else view_hide();
		break;
	case ACT_VWSPLIT:
		pressed_view_hori(state); break;
	case ACT_VWFOCUS:
		pressed_view_focus(state); break;
	case ACT_FLIP_V:
		pressed_flip_image_v(); break;
	case ACT_FLIP_H:
		pressed_flip_image_h(); break;
	case ACT_ROTATE:
		pressed_rotate_image(mode); break;
	case ACT_SELECT:
		pressed_select(mode); break;
	case ACT_LASSO:
		pressed_lasso(mode); break;
	case ACT_SEL_TO_POLY:
		pressed_sel_to_poly(mode); break;
	/* The toolbar buttons stay enabled without a selection (their right
	 * click opens the settings), so check here */
	case ACT_OUTLINE:
		if (((marq_status != MARQUEE_NONE) && (marq_status < MARQUEE_PASTE)) ||
			(poly_status == POLY_DONE)) pressed_rectangle(mode);
		break;
	case ACT_ELLIPSE:
		if (((marq_status != MARQUEE_NONE) && (marq_status < MARQUEE_PASTE)) ||
			((tool_type == TOOL_POLYGON) && rr_valid())) // Also the turned rectangle
			pressed_ellipse(mode);
		break;
	case ACT_SEL_FLIP_V:
		pressed_flip_sel_v(); break;
	case ACT_SEL_FLIP_H:
		pressed_flip_sel_h(); break;
	case ACT_SEL_ROT:
		if (mode >= 2) /* One degree: the pasted area, or the rectangle */
		{
			if (marq_status >= MARQUEE_PASTE) pressed_rotate_clip_deg(mode == 3);
			else pressed_rotate_rect_deg(mode == 3);
		}
		else pressed_rotate_sel(mode);
		break;
	case ACT_RAMP:
		pressed_sel_ramp(mode); break;
	case ACT_SEL_ALPHA_AB:
		pressed_clip_alpha_scale(); break;
	case ACT_SEL_ALPHAMASK:
		pressed_clip_alphamask(); break;
	case ACT_SEL_MASK_AB:
		pressed_clip_mask(mode); break;
	case ACT_SEL_MASK:
		if (!mode) pressed_clip_mask_all();
		else pressed_clip_mask_clear();
		break;
	case ACT_PAL_DEF:
		pressed_default_pal(); break;
	case ACT_PAL_MASK:
		mem_mask_setv(NULL, script_idx(mode + 0x100), mode);
		update_stuff(UPD_CMASK);
		break;
	case ACT_DITHER_A:
		pressed_dither_A(); break;
	case ACT_PAL_MERGE:
		pressed_remove_duplicates(); break;
	case ACT_PAL_CLEAN:
		pressed_remove_unused(); break;
	case ACT_CHN_DIS:
		pressed_channel_disable(state, mode); break;
	case ACT_SET_RGBA:
		pressed_RGBA_toggle(state); break;
	case ACT_SET_OVERLAY:
		pressed_channel_toggle(state, mode); break;
	case ACT_LR_SAVE:
		layer_press_save(); break;
	case ACT_LR_ADD:
		if (mode == LR_NEW) generic_new_window(1);
		else if (mode == LR_DUP) layer_press_duplicate();
		else if (mode == LR_PASTE) pressed_paste_layer();
		else /* if (mode == LR_COMP) */ layer_add_composite();
		break;
	case ACT_LR_DEL:
		if (!mode) layer_press_delete();
		else layer_press_remove_all();
		break;
	case ACT_DOCS:
		show_html(inifile_get(HANDBOOK_BROWSER_INI, NULL),
			inifile_get(HANDBOOK_LOCATION_INI, NULL));
		break;
	case ACT_REBIND_KEYS:
		/* "Tool of last resort" for when shortcuts don't work */
		cmd_reset(main_keys, NULL); break;
	case ACT_MODE:
		mode_change(mode, state); break;
	case ACT_LR_SHIFT:
		shift_layer(mode); break;
	case ACT_LR_CENTER:
		layer_press_centre(); break;
	case ACT_LR_SEL: // Previous/next layer in the stack
		layer_step(mode); break;
	case ACT_LR_VIS: // Show / hide the selected layers
		layers_set_visible_sel(mode); break;
	case ACT_OPEN_MULTI: // Several image files, a layer each
		open_several_images(); break;
	case ACT_LR_SELECT: // Select all layers
		layers_select_all(!mode); break;
	case ACT_SCRIPT:
		do_script(mode); break;
	case ACT_RUN_SCRIPT:
		if (!mode) load_script();
		else launch_script(mode);
		break;
	case DLG_BRCOSA:
		pressed_brcosa(NULL); break;
	case DLG_PHOTOFX:
		pressed_photofx(); break;
	case DLG_ARTFX:
		pressed_artfx(mode); break;
	case DLG_CHOOSER:
		if (mode == CHOOSE_GENERATOR) pattern_generator_open();
		else if (!script_cmds) choose_pattern(mode);
		else if (mode == CHOOSE_COLOR) script_ab();
		else script_bp(mode);
		break;
	case DLG_SCALE:
		pressed_scale_size(TRUE); break;
	case DLG_SIZE:
		pressed_scale_size(FALSE); break;
	case DLG_NEW:
		generic_new_window(0); break;
	case DLG_FSEL:
		file_selector(mode); break;
	case DLG_FACTIONS:
		pressed_file_configure(); break;
	case DLG_TEXT:
#ifdef U_FREETYPE
		pressed_mt_text(); // One window for the text
#else
		pressed_text();
#endif
		break;
	case DLG_TEXT_FT:
		pressed_mt_text(); break;
	case DLG_PANEL:
		if (mode) cmd_set(menu_slots[MENU_PANEL], FALSE); // Closed by toolbar
		else if (state) pressed_panel();
		else delete_panel_window();
		break;
	case DLG_INDEXED:
		pressed_quantize(mode); break;
	case DLG_ROTATE:
		pressed_rotate_free(); break;
	case DLG_INFO:
		if (script_cmds) interpolate_info();
		else pressed_information();
		break;
	case DLG_PREFS:
		pressed_preferences(); break;
	case DLG_COLORS:
		colour_selector(mode); break;
	case DLG_PAL_SIZE:
		pressed_add_cols(); break;
	case DLG_PAL_SORT:
		pressed_sort_pal(); break;
	case DLG_PAL_LAYER:
		pressed_pal_from_layer(); break;
	case DLG_PAL_SHIFTER:
		pressed_shifter(); break;
	case DLG_CHN_DEL:
		pressed_channel_delete(); break;
	case DLG_FRAMES:
		pressed_frames_mode(mode ? FRAMES_SLIDE : FRAMES_STAY); break;
	case DLG_ANI:
		pressed_animate_window(); break;
	case DLG_ANI_VIEW:
		ani_but_preview(NULL); break;
	case DLG_ANI_KEY:
		pressed_set_key_frame(); break;
	case DLG_ANI_KILLKEY:
		pressed_remove_key_frames(); break;
	case DLG_ANI_HELP:
		frames_show_help(); break;
	case DLG_ABOUT:
		pressed_help(); break;
	case DLG_SKEW:
		pressed_skew(); break;
	case DLG_DISTORT:
		pressed_distort(); break;
	case DLG_FLOOD:
		flood_settings(); break;
	case DLG_SMUDGE:
		smudge_settings(); break;
	case DLG_CLONE:
		clone_settings(); break;
	case DLG_GRAD:
		gradient_setup(mode); break;
	case DLG_STEP:
		step_settings(); break;
	case DLG_FILT:
		blend_settings(); break;
	case DLG_TRACE:
		bkg_setup(); break;
	case DLG_PICK_GRAD:
		pressed_pick_gradient(); break;
	case DLG_SEGMENT:
		pressed_segment(); break;
	case DLG_SCRIPT:
		pressed_script(); break;
	case DLG_LASSO:
		lasso_settings(); break;
	case DLG_KEYS:
		keys_selector(); break;
	case DLG_XHOLD:
		pressed_xhold(); break;
	case DLG_NOISE:
		pressed_noise(); break;
	case DLG_CHANVAL:
		/* Mode 0: the channel being edited (Channels menu) */
		if (!mode && (mem_channel <= CHN_IMAGE))
		{
			alert_box(_("Information"), _("Select the Alpha, Selection "
				"or Mask channel to edit first."), NULL);
			break;
		}
		channel_value_settings(mode ? mode : mem_channel); break;
	case DLG_TOOLOPAC:
		tool_opacity_settings(); break;
	case DLG_TOOLSIZE:
		tool_size_settings(mode); break;
	case DLG_POLYSET:
		poly_settings(); break;
	case FILT_2RGB:
		if (mem_img_bpp == 1) pressed_convert_rgb();
		// Allow a noop in script mode
		else if (script_cmds) spot_undo(UNDO_PAL);
		break;
	case FILT_INVERT:
	case FILT_NORM:
		pressed_inv(action); break;
	case FILT_GREY:
		pressed_greyscale(mode); break;
	case FILT_EDGE:
		pressed_edge_detect(); break;
	case FILT_DOG:
		pressed_dog(); break;
	case FILT_SHARPEN:
		pressed_sharpen(); break;
	case FILT_UNSHARP:
		pressed_unsharp(); break;
	case FILT_SOFTEN:
		pressed_soften(); break;
	case FILT_GAUSS:
		pressed_gauss(); break;
	case FILT_FX:
		pressed_fx(mode); break;
	case FILT_BACT:
		pressed_bacteria(); break;
	case FILT_MAP:
		pressed_map(); break;
	case FILT_THRES:
		pressed_threshold(); break;
	case FILT_INTENS:
		pressed_intensity(); break;
	case FILT_UALPHA:
		pressed_unassociate(); break;
	case FILT_KUWAHARA:
		pressed_kuwahara(); break;
	case FILT_AUTOADJ:
		pressed_autoadjust(); break;
	}
}

/* "Open Image Batch": a file chooser with multiple selection; every file
 * becomes a layer named after the file */
static gint open_multi_cmp(gconstpointer a, gconstpointer b)
{
	gchar *ka = g_utf8_collate_key_for_filename(a, -1);
	gchar *kb = g_utf8_collate_key_for_filename(b, -1);
	gint r = strcmp(ka, kb);

	g_free(ka);
	g_free(kb);
	return (r);
}

/* Preview of the highlighted file, as in the "Open" dialog */
static void open_multi_preview(GtkFileChooser *chooser, gpointer img)
{
	char *fn = gtk_file_chooser_get_preview_filename(chooser);
	GdkPixbuf *pb = fn ? gdk_pixbuf_new_from_file_at_scale(fn, 256, 256, TRUE, NULL) : NULL;

	g_free(fn);
	gtk_image_set_from_pixbuf(GTK_IMAGE(img), pb);
	gtk_file_chooser_set_preview_widget_active(chooser, pb != NULL);
	if (pb) g_object_unref(pb);
}

static void open_several_images(void)
{
	GtkWidget *dlg;
	GtkFileFilter *flt;
	int i;

	i = layers_total ? check_layers_for_changes() : check_for_changes();
	if (i == 1) return;
	dlg = gtk_file_chooser_dialog_new(__("Open Image Batch"),
		GTK_WINDOW(GET_REAL_WINDOW(main_window_)), GTK_FILE_CHOOSER_ACTION_OPEN,
		__("Cancel"), GTK_RESPONSE_CANCEL, __("Open"), GTK_RESPONSE_ACCEPT, NULL);
	gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(dlg), TRUE);
	{
		GtkWidget *img = gtk_image_new();

		gtk_widget_set_size_request(img, 260, -1);
		gtk_file_chooser_set_preview_widget(GTK_FILE_CHOOSER(dlg), img);
		g_signal_connect(dlg, "update-preview", G_CALLBACK(open_multi_preview), img);
	}
	flt = gtk_file_filter_new();
	gtk_file_filter_set_name(flt, __("Images"));
	gtk_file_filter_add_pixbuf_formats(flt);
	gtk_file_filter_add_pattern(flt, "*.[Pp][Nn][Gg]");
	gtk_file_filter_add_pattern(flt, "*.[Jj][Pp][Gg]");
	gtk_file_filter_add_pattern(flt, "*.[Jj][Pp][Ee][Gg]");
	gtk_file_filter_add_pattern(flt, "*.[Gg][Ii][Ff]");
	gtk_file_filter_add_pattern(flt, "*.[Bb][Mm][Pp]");
	gtk_file_filter_add_pattern(flt, "*.[Tt][Ii][Ff]*");
	gtk_file_filter_add_pattern(flt, "*.[Ww][Ee][Bb][Pp]");
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), flt);
	if (mem_filename && mem_filename[0])
	{
		char *d = g_path_get_dirname(mem_filename);

		gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dlg), d);
		g_free(d);
	}
	if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT)
	{
		GSList *lst = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(dlg)), *p;
		char **names;
		int n = g_slist_length(lst), k = 0;

		gtk_widget_destroy(dlg);
		dlg = NULL;
		lst = g_slist_sort(lst, open_multi_cmp);
		names = calloc(n + 1, sizeof(char *));
		if (names)
		{
			for (p = lst; p; p = p->next) names[k++] = p->data;
			load_images_to_layers(names, n);
			free(names);
		}
		g_slist_free_full(lst, g_free);
	}
	if (dlg) gtk_widget_destroy(dlg);
}

static void menu_action(void *dt, void **wdata, int what, void **where)
{
	int act_m = TOOL_ID(where), res = TRUE;
	void *cause = cmd_read(where, dt);
	// Good for radioitems too, as all action codes are nonzero
	if (cause) res = *(int *)cause;

	action_dispatch(act_m >> 16, (act_m & 0xFFFF) - 0x8000, res, FALSE);
}

static int do_pal_copy(png_color *tpal, unsigned char *img,
	unsigned char *alpha, unsigned char *mask,
	unsigned char *mask2, png_color *wpal,
	int w, int h, int bpp, int step)
{
	int i, j, n;

	mem_pal_copy(tpal, mem_pal);
	for (n = i = 0; i < h; i++)
	{
		for (j = 0; j < w; j++ , img += bpp)
		{
			/* Skip empty parts */
			if ((mask2 && !mask2[j]) || (mask && !mask[j]) ||
				(alpha && !alpha[j])) continue;
			if (bpp == 1) tpal[n] = wpal[*img];
			else
			{
				tpal[n].red = img[0];
				tpal[n].green = img[1];
				tpal[n].blue = img[2];
			}
			if (++n >= 256) return (256);
		}
		img += (step - w) * bpp;
		if (alpha) alpha += step;
		if (mask) mask += step;
		if (mask2) mask2 += w;
	}
	return (n);
}

static void pressed_pal_copy()
{
	png_color tpal[256];
	int n = 0;

	/* Source is selection */
	if ((marq_status == MARQUEE_DONE) || (poly_status == POLY_DONE))
	{
		unsigned char *mask2 = NULL;
		int i, bpp, rect[4];

		marquee_at(rect);
		if ((poly_status == POLY_DONE) &&
			(mask2 = calloc(1, rect[2] * rect[3])))
			poly_draw(TRUE, mask2, rect[2]);

		i = rect[1] * mem_width + rect[0];
		bpp = MEM_BPP;
		n = do_pal_copy(tpal, mem_img[mem_channel] + i * bpp,
			(mem_channel == CHN_IMAGE) && mem_img[CHN_ALPHA] ?
			mem_img[CHN_ALPHA] + i : NULL,
			(mem_channel <= CHN_ALPHA) && mem_img[CHN_SEL] ?
			mem_img[CHN_SEL] + i : NULL,
			mask2, mem_pal,
			rect[2], rect[3], bpp, mem_width);

		if (mask2) free(mask2);
	}
	/* Source is clipboard */
	else if (mem_clipboard) n = do_pal_copy(tpal, mem_clipboard,
		mem_clip_alpha, mem_clip_mask,
		NULL, mem_clip_paletted ? mem_clip_pal : mem_pal,
		mem_clip_w, mem_clip_h, mem_clip_bpp, mem_clip_w);

	if (!n) return; // Empty set - ignore
	spot_undo(UNDO_PAL);
	mem_pal_copy(mem_pal, tpal);
	mem_cols = n;
	update_stuff(UPD_PAL);
}

static void pressed_pal_paste()
{
	unsigned char *dest;
	int i, h, w = mem_cols;

	// If selection exists, use it to set the width of the clipboard
	if ((tool_type == TOOL_SELECT) && (marq_status == MARQUEE_DONE))
	{
		w = abs(marq_x1 - marq_x2) + 1;
		if (w > mem_cols) w = mem_cols;
	}
	h = (mem_cols + w - 1) / w;

	mem_clip_new(w, h, 1, CMASK_IMAGE, NULL);
	if (!mem_clipboard)
	{
		memory_errors(1);
		return;
	}
	mem_clip_paletted = 1;
	mem_pal_copy(mem_clip_pal, mem_pal);
	memset(dest = mem_clipboard, 0, w * h);
	for (i = 0; i < mem_cols; i++) dest[i] = i;

	pressed_paste(TRUE);
}

///	DOCK AREA

static void toggle_dock(int state)
{
	cmd_set(dock_area, state);
}

static void pressed_sel_ramp(int vert)
{
	unsigned char *c0, *c1, *img, *dest, *buf, *mask;
	int i, j, k, a, b, v, w, h, ww, gcor, opacity, bpp = MEM_BPP, rect[4];

	if (marq_status != MARQUEE_DONE) return;

	marquee_at(rect);
	w = rect[2]; h = rect[3];
	k = (vert ? h : w) - 1;
	if (k < 2) return; // Nothing to do

	ww = w * bpp;
	buf = multialloc(MA_ALIGN_DEFAULT, &buf, ww, &mask, w, NULL);
	if (!buf)
	{
		memory_errors(1);
		return;
	}

	spot_undo(UNDO_FILT);

	opacity = IS_INDEXED ? 0 : tool_opacity;
	gcor = paint_gamma && (bpp == 3);
	img = mem_img[mem_channel] + (rect[1] * mem_width + rect[0]) * bpp;
	c0 = img;
	c1 = img + (h - 1) * mem_width * bpp;
	v = 0x3F; /* Vertical ramp: channel step 1, ramp step 0 */
	vert = !!vert;
	/* Horizontal ramp: for 1bpp channel step 0, ramp step 1;
	 * for 3 bpp channel step (1, 1, -2), ramp step (0, 0, 1) */
	if (!vert) ww -= bpp , v = bpp == 3 ? 0x0F : 0x2A;
	/* Render the ramp row by row */
	for (i = vert; i < h - vert; i++)
	{
		dest = img + i * mem_width * bpp;
		if (vert) j = 0 , b = i;
		else j = bpp , b = 1 , c0 = dest , c1 = dest + ww;
		for (a = 0; j < ww; j++)
		{
			buf[j] = gcor ? UNGAMMA256((gamma256[c0[a]] * (k - b) +
				gamma256[c1[a]] * b) / k) :
				(c0[a] * (k - b) + c1[a] * b) / k;
			a += (v & 3) - 2; // Step on channels
			b += 1 - (v & 1); // Step on ramp
			v = (v + ((v & 3) << 6)) >> 2; // Next step
		}
		row_protected(rect[0], rect[1] + i, w, mask);
		if (!vert) mask[0] = mask[k] = 255; // Leave source pixels alone
		process_mask(0, 1, w, mask, NULL, NULL, NULL, NULL, opacity, 0);
		process_img(0, 1, w, mask, dest, dest, buf, buf, bpp, 0);
	}

	free(buf);
	mem_undo_prepare();
	update_stuff(UPD_IMG);
}

static int menu_view, menu_panel;
int menu_chan = ACTMOD(ACT_CHANNEL, CHN_IMAGE); // initial state - not
	// static: toolbar.c's own RGB/Alpha/Selection/Mask radio buttons
	// (see toolbar_code[]) share this same variable, to stay in sync
	// with this menu's own radio group

static void *main_menu_code[] = {
	REFv(main_menubar), SMARTMENU(menu_action),
	SSUBMENU(_("/_File")),
	MENUTEAR, //
	MENUITEMis(_("//New"), ACTMOD(DLG_NEW, 0), XPM_ICON(new)),
		SHORTCUT(n, C),
	MENUITEMis(_("//Open ..."), ACTMOD(DLG_FSEL, FS_PNG_LOAD), XPM_ICON(open)),
		SHORTCUT(o, C),
	MENUITEMis(_("//Save Current Image"), ACTMOD(ACT_SAVE, 0), XPM_ICON(save)),
		SHORTCUT(s, C),
	MENUITEMis(_("//Save Current Image As ..."), ACTMOD(DLG_FSEL, FS_PNG_SAVE), XPM_ICON(save)),
	MENUITEMis(_("//Save Current Composition"), ACTMOD(ACT_LR_SAVE, 0), XPM_ICON(save)),
		SHORTCUT(s, CS),
	MENUITEMis(_("//Save Current Composition As ..."), ACTMOD(DLG_FSEL, FS_LAYER_SAVE), XPM_ICON(save)),
	MENUSEP, //
	MENUITEMis(_("//Open Image Batch ..."), ACTMOD(ACT_OPEN_MULTI, 0), XPM_ICON(open)),
	MENUITEM(_("//Export Image Batch ..."), ACTMOD(ACT_EXPORT_LAYERS, 0)),
	MENUSEP, //
	MENUITEMs(_("//Export Undo Images ..."), ACTMOD(DLG_FSEL, FS_EXPORT_UNDO)),
		ACTMAP(NEED_UNDO),
	MENUITEMs(_("//Export Undo Images (reversed) ..."), ACTMOD(DLG_FSEL, FS_EXPORT_UNDO2)),
		ACTMAP(NEED_UNDO),
	MENUITEMs(_("//Export ASCII Art ..."), ACTMOD(DLG_FSEL, FS_EXPORT_ASCII)),
		ACTMAP(NEED_IDX),
	/* Replaced by the export of the animation editor (hidden, code untouched)
	MENUITEMs(_("//Export Animated GIF ..."), ACTMOD(DLG_FSEL, FS_EXPORT_GIF)),
		ACTMAP(NEED_IDX),
	*/
	MENUITEMs(_("//Export to PDF ..."), ACTMOD(DLG_FSEL, FS_PDF_EXPORT)),
	SUBMENUi(_("//Export CMYK"), XPM_ICON(fx_cmyk)),
	MENUTEAR, ///
	MENUITEM(_("///Perceptual ..."), ACTMOD(ACT_EXPORT_CMYK, 0)),
	MENUITEM(_("///Relative ..."), ACTMOD(ACT_EXPORT_CMYK, 1)),
	MENUITEM(_("///Grayscale ..."), ACTMOD(ACT_EXPORT_CMYK, 2)),
	MENUSEP, ////
	MENUITEM(_("///TIFF Perceptual ..."), ACTMOD(ACT_EXPORT_CMYK, 3)),
	MENUITEM(_("///TIFF Relative ..."), ACTMOD(ACT_EXPORT_CMYK, 4)),
	MENUITEM(_("///TIFF Grayscale ..."), ACTMOD(ACT_EXPORT_CMYK, 5)),
	WDONE,
	MENUSEP, //
	SUBMENU(_("//Actions")),
	MENUTEAR, ///
	REFv(menu_slots[MENU_FACTION1]),
	MENUITEM("///1", ACTMOD(ACT_FACTION, 1)),
	REFv(menu_slots[MENU_FACTION2]),
	MENUITEM("///2", ACTMOD(ACT_FACTION, 2)),
	REFv(menu_slots[MENU_FACTION3]),
	MENUITEM("///3", ACTMOD(ACT_FACTION, 3)),
	REFv(menu_slots[MENU_FACTION4]),
	MENUITEM("///4", ACTMOD(ACT_FACTION, 4)),
	REFv(menu_slots[MENU_FACTION5]),
	MENUITEM("///5", ACTMOD(ACT_FACTION, 5)),
	REFv(menu_slots[MENU_FACTION6]),
	MENUITEM("///6", ACTMOD(ACT_FACTION, 6)),
	REFv(menu_slots[MENU_FACTION7]),
	MENUITEM("///7", ACTMOD(ACT_FACTION, 7)),
	REFv(menu_slots[MENU_FACTION8]),
	MENUITEM("///8", ACTMOD(ACT_FACTION, 8)),
	REFv(menu_slots[MENU_FACTION9]),
	MENUITEM("///9", ACTMOD(ACT_FACTION, 9)),
	REFv(menu_slots[MENU_FACTION10]),
	MENUITEM("///10", ACTMOD(ACT_FACTION, 10)),
	REFv(menu_slots[MENU_FACTION11]),
	MENUITEM("///11", ACTMOD(ACT_FACTION, 11)),
	REFv(menu_slots[MENU_FACTION12]),
	MENUITEM("///12", ACTMOD(ACT_FACTION, 12)),
	REFv(menu_slots[MENU_FACTION13]),
	MENUITEM("///13", ACTMOD(ACT_FACTION, 13)),
	REFv(menu_slots[MENU_FACTION14]),
	MENUITEM("///14", ACTMOD(ACT_FACTION, 14)),
	REFv(menu_slots[MENU_FACTION15]),
	MENUITEM("///15", ACTMOD(ACT_FACTION, 15)),
	REFv(menu_slots[MENU_FACTION_S]),
	MENUSEPr, ///
	MENUITEM(_("///Configure"), ACTMOD(DLG_FACTIONS, 0)),
	WDONE,
	REFv(menu_slots[MENU_RECENT_S]),
	MENUSEPr, //
	REFv(menu_slots[MENU_RECENT1]),
	MENUITEM("//1", ACTMOD(ACT_LOAD_RECENT, 1)),
		SHORTCUT(F1, CS),
	REFv(menu_slots[MENU_RECENT2]),
	MENUITEM("//2", ACTMOD(ACT_LOAD_RECENT, 2)),
		SHORTCUT(F2, CS),
	REFv(menu_slots[MENU_RECENT3]),
	MENUITEM("//3", ACTMOD(ACT_LOAD_RECENT, 3)),
		SHORTCUT(F3, CS),
	REFv(menu_slots[MENU_RECENT4]),
	MENUITEM("//4", ACTMOD(ACT_LOAD_RECENT, 4)),
		SHORTCUT(F4, CS),
	REFv(menu_slots[MENU_RECENT5]),
	MENUITEM("//5", ACTMOD(ACT_LOAD_RECENT, 5)),
		SHORTCUT(F5, CS),
	REFv(menu_slots[MENU_RECENT6]),
	MENUITEM("//6", ACTMOD(ACT_LOAD_RECENT, 6)),
		SHORTCUT(F6, CS),
	REFv(menu_slots[MENU_RECENT7]),
	MENUITEM("//7", ACTMOD(ACT_LOAD_RECENT, 7)),
		SHORTCUT(F7, CS),
	REFv(menu_slots[MENU_RECENT8]),
	MENUITEM("//8", ACTMOD(ACT_LOAD_RECENT, 8)),
		SHORTCUT(F8, CS),
	REFv(menu_slots[MENU_RECENT9]),
	MENUITEM("//9", ACTMOD(ACT_LOAD_RECENT, 9)),
		SHORTCUT(F9, CS),
	REFv(menu_slots[MENU_RECENT10]),
	MENUITEM("//10", ACTMOD(ACT_LOAD_RECENT, 10)),
		SHORTCUT(F10, CS),
	REFv(menu_slots[MENU_RECENT11]),
	MENUITEM("//11", ACTMOD(ACT_LOAD_RECENT, 11)),
	REFv(menu_slots[MENU_RECENT12]),
	MENUITEM("//12", ACTMOD(ACT_LOAD_RECENT, 12)),
	REFv(menu_slots[MENU_RECENT13]),
	MENUITEM("//13", ACTMOD(ACT_LOAD_RECENT, 13)),
	REFv(menu_slots[MENU_RECENT14]),
	MENUITEM("//14", ACTMOD(ACT_LOAD_RECENT, 14)),
	REFv(menu_slots[MENU_RECENT15]),
	MENUITEM("//15", ACTMOD(ACT_LOAD_RECENT, 15)),
	REFv(menu_slots[MENU_RECENT16]),
	MENUITEM("//16", ACTMOD(ACT_LOAD_RECENT, 16)),
	REFv(menu_slots[MENU_RECENT17]),
	MENUITEM("//17", ACTMOD(ACT_LOAD_RECENT, 17)),
	REFv(menu_slots[MENU_RECENT18]),
	MENUITEM("//18", ACTMOD(ACT_LOAD_RECENT, 18)),
	REFv(menu_slots[MENU_RECENT19]),
	MENUITEM("//19", ACTMOD(ACT_LOAD_RECENT, 19)),
	REFv(menu_slots[MENU_RECENT20]),
	MENUITEM("//20", ACTMOD(ACT_LOAD_RECENT, 20)),
	MENUSEP, //
	MENUITEMis(_("//Quit"), ACTMOD(ACT_QUIT, 1), XPM_ICON(close)),
		SHORTCUT(q, C),
	WDONE,
	SSUBMENU(_("/_Edit")),
	MENUTEAR, //
	MENUITEMis(_("//Undo"), ACTMOD(ACT_DO_UNDO, 0), XPM_ICON(undo)),
		ACTMAP(NEED_UNDO), SHORTCUT(z, C),
	MENUITEMis(_("//Redo"), ACTMOD(ACT_DO_UNDO, 1), XPM_ICON(redo)),
		ACTMAP(NEED_REDO), SHORTCUT(r, C),
	MENUITEMis(_("//Undo Batch"), ACTMOD(ACT_DO_UNDO, 2), XPM_ICON(undo)),
		ACTMAP(NEED_BUNDO), SHORTCUT(z, CS),
	MENUITEMis(_("//Redo Batch"), ACTMOD(ACT_DO_UNDO, 3), XPM_ICON(redo)),
		ACTMAP(NEED_BREDO), SHORTCUT(r, CS),
	MENUSEP, //
	MENUITEMis(_("//Cut"), ACTMOD(ACT_COPY, 1), XPM_ICON(cut)),
		ACTMAP(NEED_SEL2), SHORTCUT(x, C),
	MENUITEMis(_("//Copy"), ACTMOD(ACT_COPY, 0), XPM_ICON(copy)),
		ACTMAP(NEED_SEL2), SHORTCUT(c, C),
	/* Hidden (the code stays): "Copy To Palette" and "Paste Palette"
	MENUITEMis(_("//Copy To Palette"), ACTMOD(ACT_COPY_PAL, 0), XPM_ICON(copy)),
		ACTMAP(NEED_PSEL),
	*/
	MENUITEMis(_("//Paste To Centre"), ACTMOD(ACT_PASTE, 1), XPM_ICON(paste)),
		ACTMAP(NEED_CLIP), SHORTCUT(v, C),
	MENUITEMis(_("//Paste To New Layer"), ACTMOD(ACT_LR_ADD, LR_PASTE), XPM_ICON(paste)),
		ACTMAP(NEED_PCLIP), SHORTCUT(v, CS),
	MENUITEMis(_("//Paste"), ACTMOD(ACT_PASTE, 0), XPM_ICON(paste)),
		ACTMAP(NEED_CLIP), SHORTCUT(k, C),
#ifdef U_FREETYPE
	MENUITEMis(_("//Paste Text"), ACTMOD(DLG_TEXT_FT, 0), XPM_ICON(text)),
		SHORTCUT(t, 0),
#else
	MENUITEMis(_("//Paste Text"), ACTMOD(DLG_TEXT, 0), XPM_ICON(text)),
		SHORTCUT(t, S),
		IFvx(cmd_mode, 1), // Disable GUI-only text renderer
			UNLESSv(texteng_con), ACTMAP(NEED_SKIP),
		ENDIF(1),
#endif
	/* MENUITEMis(_("//Paste Palette"), ACTMOD(ACT_PASTE_PAL, 0), XPM_ICON(paste)), */
	MENUSEP, //
	SUBMENU(_("//Load Clipboard")),
	MENUTEAR, ///
	MENUITEMs("///1", ACTMOD(ACT_LOAD_CLIP, 1)),
		SHORTCUT(F1, S),
	MENUITEMs("///2", ACTMOD(ACT_LOAD_CLIP, 2)),
		SHORTCUT(F2, S),
	MENUITEMs("///3", ACTMOD(ACT_LOAD_CLIP, 3)),
		SHORTCUT(F3, S),
	MENUITEMs("///4", ACTMOD(ACT_LOAD_CLIP, 4)),
		SHORTCUT(F4, S),
	MENUITEMs("///5", ACTMOD(ACT_LOAD_CLIP, 5)),
		SHORTCUT(F5, S),
	MENUITEMs("///6", ACTMOD(ACT_LOAD_CLIP, 6)),
		SHORTCUT(F6, S),
	MENUITEMs("///7", ACTMOD(ACT_LOAD_CLIP, 7)),
		SHORTCUT(F7, S),
	MENUITEMs("///8", ACTMOD(ACT_LOAD_CLIP, 8)),
		SHORTCUT(F8, S),
	MENUITEMs("///9", ACTMOD(ACT_LOAD_CLIP, 9)),
		SHORTCUT(F9, S),
	MENUITEMs("///10", ACTMOD(ACT_LOAD_CLIP, 10)),
		SHORTCUT(F10, S),
	MENUITEMs("///11", ACTMOD(ACT_LOAD_CLIP, 11)),
		SHORTCUT(F11, S),
	MENUITEMs("///12", ACTMOD(ACT_LOAD_CLIP, 12)),
		SHORTCUT(F12, S),
	WDONE,
	SUBMENU(_("//Save Clipboard")),
	MENUTEAR, ///
	MENUITEMs("///1", ACTMOD(ACT_SAVE_CLIP, 1)),
		ACTMAP(NEED_PCLIP), SHORTCUT(F1, C),
	MENUITEMs("///2", ACTMOD(ACT_SAVE_CLIP, 2)),
		ACTMAP(NEED_PCLIP), SHORTCUT(F2, C),
	MENUITEMs("///3", ACTMOD(ACT_SAVE_CLIP, 3)),
		ACTMAP(NEED_PCLIP), SHORTCUT(F3, C),
	MENUITEMs("///4", ACTMOD(ACT_SAVE_CLIP, 4)),
		ACTMAP(NEED_PCLIP), SHORTCUT(F4, C),
	MENUITEMs("///5", ACTMOD(ACT_SAVE_CLIP, 5)),
		ACTMAP(NEED_PCLIP), SHORTCUT(F5, C),
	MENUITEMs("///6", ACTMOD(ACT_SAVE_CLIP, 6)),
		ACTMAP(NEED_PCLIP), SHORTCUT(F6, C),
	MENUITEMs("///7", ACTMOD(ACT_SAVE_CLIP, 7)),
		ACTMAP(NEED_PCLIP), SHORTCUT(F7, C),
	MENUITEMs("///8", ACTMOD(ACT_SAVE_CLIP, 8)),
		ACTMAP(NEED_PCLIP), SHORTCUT(F8, C),
	MENUITEMs("///9", ACTMOD(ACT_SAVE_CLIP, 9)),
		ACTMAP(NEED_PCLIP), SHORTCUT(F9, C),
	MENUITEMs("///10", ACTMOD(ACT_SAVE_CLIP, 10)),
		ACTMAP(NEED_PCLIP), SHORTCUT(F10, C),
	MENUITEMs("///11", ACTMOD(ACT_SAVE_CLIP, 11)),
		ACTMAP(NEED_PCLIP), SHORTCUT(F11, C),
	MENUITEMs("///12", ACTMOD(ACT_SAVE_CLIP, 12)),
		ACTMAP(NEED_PCLIP), SHORTCUT(F12, C),
	WDONE,
	MENUITEMi(_("//Import Clipboard from System"), ACTMOD(ACT_LOAD_CLIP, -1), XPM_ICON(open)),
	MENUITEMi(_("//Export Clipboard to System"), ACTMOD(ACT_SAVE_CLIP, -1), XPM_ICON(save)),
		ACTMAP(NEED_PCLIP),
	MENUSEP, //
	MENUITEMis(_("//Pattern Generator ..."), ACTMOD(DLG_CHOOSER, CHOOSE_GENERATOR), XPM_ICON(pattern)),
		SHORTCUT(F2, 0),
	MENUITEMis(_("//Gradient Generator ..."), ACTMOD(DLG_GRAD, 0), XPM_ICON(grad_place)),
	MENUITEMis(_("//Choose Brush ..."), ACTMOD(DLG_CHOOSER, CHOOSE_BRUSH), XPM_ICON(paint)),
		SHORTCUT(F3, 0),
	MENUITEMis(_("//Choose Colour ..."), ACTMOD(DLG_CHOOSER, CHOOSE_COLOR), XPM_ICON(rgbchan)),
		SHORTCUT(e, 0),
	// for scripting
	uMENUITEMs("//layers", ACTMOD(ACT_SCRIPT, TOOLBAR_LAYERS)),
	uMENUITEMs("//tools", ACTMOD(ACT_SCRIPT, TOOLBAR_TOOLS)),
	uMENUITEMs("//settings", ACTMOD(ACT_SCRIPT, TOOLBAR_SETTINGS)),
	uMENUITEMs("//modes", ACTMOD(ACT_SCRIPT, TOOLBAR_MODES)),
	WDONE,
	SSUBMENU(_("/_View")),
	MENUTEAR, //
	/* "Show Dock" - hidden again: now that Settings/Layers live in their
	 * own combined floating window instead (see "Show Settings & Layers"
	 * below), the only thing left in the dock is the command-line
	 * console page (cline_d), which only ever shows up in a specific
	 * scripting scenario (multiple files passed on the command line) -
	 * toggling this in the general case just shows an empty, tab-less
	 * panel, which is confusing rather than useful. Kept as a real,
	 * non-user-facing widget (not removed outright) for the same reason
	 * as before: internal code still reads/sets menu_slots[MENU_DOCK],
	 * and cmd_set()/cmd_sensitive() aren't NULL-safe. */
	REFv(menu_slots[MENU_DOCK]),
	MENUCHECKv(_("//Show Dock"), ACTMOD(ACT_DOCK, 0), show_dock),
		HIDDEN, MTRIGGER(menu_action), // to show dock initially
	MENUCHECKv(_("//Show Main Toolbar"), ACTMOD(ACT_TBAR, TOOLBAR_MAIN),
		toolbar_status[TOOLBAR_MAIN]), SHORTCUT(F5, 0),
	/* Tools and Settings toolbars are fixed/always visible - no toggle */
	MENUCHECKv(_("//Show Modes Toolbar"), ACTMOD(ACT_TBAR, TOOLBAR_MODES),
		toolbar_status[TOOLBAR_MODES]), SHORTCUT(F9, 0),
	MENUCHECKv(_("//Show Effects Bar"), ACTMOD(ACT_TBAR, TOOLBAR_EFFECTS),
		toolbar_status[TOOLBAR_EFFECTS]),
	MENUCHECKv(_("//Show Flip/Rotate Buttons"), ACTMOD(ACT_TOGGLE_SUBGROUP, 0),
		show_flip_rotate),
	MENUCHECKv(_("//Show Channel Buttons (RGB/Alpha/Mask)"), ACTMOD(ACT_TOGGLE_SUBGROUP, 1),
		show_channel_buttons),
	MENUCHECKv(_("//Show Animation Buttons"), ACTMOD(ACT_TOGGLE_SUBGROUP, 2),
		show_anim_buttons),
	REFv(tools_chk[0]),
	MENUCHECKv(_("//Show Painting Tools"), ACTMOD(ACT_TOGGLE_SUBGROUP, 4),
		tools_menu[0]),
	REFv(menu_slots[MENU_PANEL]),
	MENUCHECKv(_("//Show Settings && Layers"), ACTMOD(DLG_PANEL, 0),
		menu_panel), SHORTCUT(l, 0),
	MENUCHECKv(_("//Show Palette"), ACTMOD(ACT_TBAR, TOOLBAR_PALETTE),
		toolbar_status[TOOLBAR_PALETTE]), SHORTCUT(F8, 0),
	MENUCHECKv(_("//Show Status Bar"), ACTMOD(ACT_TBAR, TOOLBAR_STATUS),
		toolbar_status[TOOLBAR_STATUS]),
	MENUSEP, //
	MENUITEM(_("//Toggle Image View"), ACTMOD(ACT_VIEW, 0)),
		SHORTCUT(Home, 0), SHORTCUT(Home, C), SHORTCUT(Home, S),
		SHORTCUT(Home, A), SHORTCUT(Home, CS), SHORTCUT(Home, CA),
		SHORTCUT(Home, SA), SHORTCUT(Home, CSA),
	MENUCHECKv(_("//Centralize Image"), ACTMOD(ACT_CENTER, 0), canvas_image_centre),
	MENUCHECKv(_("//Show Zoom Grid"), ACTMOD(ACT_GRID, 0), mem_show_grid),
	REFv(menu_slots[MENU_TGRID]),
	MENUCHECKv(_("//Show Tile Grid"), ACTMOD(ACT_TGRID, 0), show_tile_grid),
		SHORTCUT(g, 0),
	MENUCHECKvs(_("//Snap To Tile Grid"), ACTMOD(ACT_SNAP, 0), tgrid_snap),
		SHORTCUT(b, 0),
	MENUITEM(_("//Configure Grid ..."), ACTMOD(DLG_COLORS, COLSEL_GRID)),
	MENUITEM(_("//Tracing Image ..."), ACTMOD(DLG_TRACE, 0)),
	MENUSEP, //
	REFv(menu_slots[MENU_VIEW]),
	MENUCHECKv(_("//View Window"), ACTMOD(ACT_VWWIN, 0), menu_view),
		SHORTCUT(v, 0),
	MENUCHECKv(_("//Horizontal Split"), ACTMOD(ACT_VWSPLIT, 0), view_vsplit),
		SHORTCUT(h, 0),
	MENUCHECKv(_("//Focus View Window"), ACTMOD(ACT_VWFOCUS, 0), vw_focus_on),
	MENUSEP, //
	MENUITEMi(_("//Pan Window"), ACTMOD(ACT_PAN, 0), XPM_ICON(pan)),
		SHORTCUT(End, 0),
	WDONE,
	SSUBMENU(_("/_Image")),
	MENUTEAR, //
	uMENUITEMs("//Convert To RGB", ACTMOD(FILT_2RGB, 0)), // for scripting
	MENUITEMi(_("//Convert To RGB"), ACTMOD(FILT_2RGB, 0), XPM_ICON(fx_torgb)),
		ACTMAP(NEED_IDX),
	MENUITEMis(_("//Convert To Indexed ..."), ACTMOD(DLG_INDEXED, 0), XPM_ICON(fx_toindexed)),
		ACTMAP(NEED_24),
	MENUSEP, //
	MENUITEMis(_("//Scale Canvas ..."), ACTMOD(DLG_SCALE, 0), XPM_ICON(fx_scalecanvas)),
		SHORTCUT(Page_Up, 0),
	MENUITEMis(_("//Resize Canvas ..."), ACTMOD(DLG_SIZE, 0), XPM_ICON(fx_resizecanvas)),
		SHORTCUT(Page_Down, 0),
	MENUITEMis(_("//Crop"), ACTMOD(ACT_CROP, 0), XPM_ICON(crop)),
		ACTMAP(NEED_CROP), SHORTCUT(x, CS), SHORTCUT(Delete, 0),
	MENUSEP, //
	MENUITEMis(_("//Flip Vertically"), ACTMOD(ACT_FLIP_V, 0), XPM_ICON(flip_vs)),
	MENUITEMis(_("//Flip Horizontally"), ACTMOD(ACT_FLIP_H, 0), XPM_ICON(flip_hs)),
		SHORTCUT(m, C),
	uMENUITEMs("//rotate", ACTMOD(DLG_ROTATE, 0)), // for scripting
	MENUITEMis(_("//Rotate ..."), ACTMOD(DLG_ROTATE, 0), XPM_ICON(fx_freerotate)),
	/* Quarter turns: the Rotate window has the buttons, these are the quick keys */
	uMENUITEM(NULL, ACTMOD(ACT_ROTATE, 0)),
		SHORTCUT(Right, A), SHORTCUT(KP_Right, A),
	uMENUITEM(NULL, ACTMOD(ACT_ROTATE, 1)),
		SHORTCUT(Left, A), SHORTCUT(KP_Left, A),
	MENUITEMis(_("//Skew ..."), ACTMOD(DLG_SKEW, 0), XPM_ICON(fx_skew)),
	MENUITEMis(_("//Distort ..."), ACTMOD(DLG_DISTORT, 0), XPM_ICON(fx_distort)),
	MENUSEP, //
// !!! Maybe support indexed mode too, later
	MENUITEMis(_("//Segment ..."), ACTMOD(DLG_SEGMENT, 0), XPM_ICON(fx_segment)),
		ACTMAP(NEED_24),
	uMENUITEMs("//Script ...", ACTMOD(ACT_RUN_SCRIPT, 0)), // for scripting
	REFv(menu_slots[MENU_SCRIPT]),
	MENUITEMi(_("//Script ..."), ACTMOD(DLG_SCRIPT, 0), XPM_ICON(script)),
	REFv(menu_slots[MENU_SCRIPT_M]),
	SUBMENU(_("//Scripts")),
	MENUTEAR, ///
	REFv(menu_slots[MENU_SCRIPT1]),
	MENUITEMs("///1", ACTMOD(ACT_RUN_SCRIPT, 1)),
	REFv(menu_slots[MENU_SCRIPT2]),
	MENUITEMs("///2", ACTMOD(ACT_RUN_SCRIPT, 2)),
	REFv(menu_slots[MENU_SCRIPT3]),
	MENUITEMs("///3", ACTMOD(ACT_RUN_SCRIPT, 3)),
	REFv(menu_slots[MENU_SCRIPT4]),
	MENUITEMs("///4", ACTMOD(ACT_RUN_SCRIPT, 4)),
	REFv(menu_slots[MENU_SCRIPT5]),
	MENUITEMs("///5", ACTMOD(ACT_RUN_SCRIPT, 5)),
	REFv(menu_slots[MENU_SCRIPT6]),
	MENUITEMs("///6", ACTMOD(ACT_RUN_SCRIPT, 6)),
	REFv(menu_slots[MENU_SCRIPT7]),
	MENUITEMs("///7", ACTMOD(ACT_RUN_SCRIPT, 7)),
	REFv(menu_slots[MENU_SCRIPT8]),
	MENUITEMs("///8", ACTMOD(ACT_RUN_SCRIPT, 8)),
	REFv(menu_slots[MENU_SCRIPT9]),
	MENUITEMs("///9", ACTMOD(ACT_RUN_SCRIPT, 9)),
	REFv(menu_slots[MENU_SCRIPT10]),
	MENUITEMs("///10", ACTMOD(ACT_RUN_SCRIPT, 10)),
	MENUSEP, ///
	REFv(menu_slots[MENU_SCRIPTC]),
	MENUITEM(_("///Configure"), ACTMOD(DLG_SCRIPT, 0)),
	WDONE,
	MENUSEP, //
	MENUITEMis(_("//Information ..."), ACTMOD(DLG_INFO, 0), XPM_ICON(info)),
		SHORTCUT(i, C),
	REFv(menu_slots[MENU_PREFS]),
	MENUITEMis(_("//Preferences ..."), ACTMOD(DLG_PREFS, 0), XPM_ICON(prefs)),
		SHORTCUT(p, C),
	WDONE,
	SSUBMENU(_("/_Selection")),
	MENUTEAR, //
	MENUITEMis(_("//Select All"), ACTMOD(ACT_SELECT, 1), XPM_ICON(select)),
		SHORTCUT(a, C),
	MENUITEMs(_("//Select None (Esc)"), ACTMOD(ACT_SELECT, 0)),
		ACTMAP(NEED_MARQ), SHORTCUT(a, CS),
	MENUITEMis(_("//Invert Selection"), ACTMOD(ACT_SEL_INVERT, 0), XPM_ICON(selinv)),
		SHORTCUT(i, CA),
	/* "Soften Selection" is gone from the menu: Selection to Mask, then Gaussian blur on the mask */
	MENUITEMis(_("//Selection to Mask"), ACTMOD(ACT_SEL_TOMASK, 0), XPM_ICON(selmask)),
	MENUITEMis(_("//Selection to Alpha"), ACTMOD(ACT_SEL_TOALPHA, 0), XPM_ICON(selalpha)),
	MENUITEMis(_("//Cut Out Plain Background"), ACTMOD(ACT_LASSO, 0), XPM_ICON(lasso)),
		ACTMAP(NEED_LAS2), SHORTCUT(j, 0),
	MENUITEMis(_("//Cut Out Plain Background and Cut"), ACTMOD(ACT_LASSO, 1), XPM_ICON(lasso)),
		ACTMAP(NEED_LASSO),
	MENUITEMs(_("//Cut Out Plain Background Settings ..."), ACTMOD(DLG_LASSO, 0)),
	SUBMENUi(_("//Polygon from Channel"), XPM_ICON(poly_chan)),
	MENUTEAR, ///
	REFv(menu_slots[MENU_PSEL]),
	MENUITEMs(_("///Selection"), ACTMOD(ACT_SEL_TO_POLY, CHN_SEL)),
		ACTMAP(NEED_CHAN),
	MENUITEMs(_("///Alpha"), ACTMOD(ACT_SEL_TO_POLY, CHN_ALPHA)),
		ACTMAP(NEED_CHAN),
	MENUITEMs(_("///Mask"), ACTMOD(ACT_SEL_TO_POLY, CHN_MASK)),
		ACTMAP(NEED_CHAN),
	WDONE,
	MENUSEP, //
	MENUITEMis(_("//Outline Selection"), ACTMOD(ACT_OUTLINE, 0), XPM_ICON(rect1)),
		ACTMAP(NEED_SEL2), SHORTCUT(t, C),
	MENUITEMis(_("//Fill Selection"), ACTMOD(ACT_OUTLINE, 1), XPM_ICON(rect2)),
		ACTMAP(NEED_SEL2), SHORTCUT(t, CS),
	MENUITEMis(_("//Outline Ellipse"), ACTMOD(ACT_ELLIPSE, 0), XPM_ICON(ellipse2)),
		ACTMAP(NEED_SEL2), SHORTCUT(l, C),
	MENUITEMis(_("//Fill Ellipse"), ACTMOD(ACT_ELLIPSE, 1), XPM_ICON(ellipse)),
		ACTMAP(NEED_SEL2), SHORTCUT(l, CS),
	MENUSEP, //
	MENUITEMis(_("//Flip Vertically"), ACTMOD(ACT_SEL_FLIP_V, 0), XPM_ICON(flip_vs)),
		ACTMAP(NEED_PCLIP),
	MENUITEMis(_("//Flip Horizontally"), ACTMOD(ACT_SEL_FLIP_H, 0), XPM_ICON(flip_hs)),
		ACTMAP(NEED_PCLIP),
	MENUITEMis(_("//Rotate Clockwise"), ACTMOD(ACT_SEL_ROT, 0), XPM_ICON(rotate_cs)),
		ACTMAP(NEED_PCLIP),
	MENUITEMis(_("//Rotate Anti-Clockwise"), ACTMOD(ACT_SEL_ROT, 1), XPM_ICON(rotate_as)),
		ACTMAP(NEED_PCLIP),
	/* Quick keys: one degree each way for the text or image being pasted */
	uMENUITEM(NULL, ACTMOD(ACT_SEL_ROT, 2)),
		SHORTCUT(Up, A), SHORTCUT(KP_Up, A),
	uMENUITEM(NULL, ACTMOD(ACT_SEL_ROT, 3)),
		SHORTCUT(Down, A), SHORTCUT(KP_Down, A),
	MENUSEP, //
	MENUITEMs(_("//Horizontal Ramp"), ACTMOD(ACT_RAMP, 0)),
		ACTMAP(NEED_SEL),
	MENUITEMs(_("//Vertical Ramp"), ACTMOD(ACT_RAMP, 1)),
		ACTMAP(NEED_SEL),
	MENUSEP, //
	MENUITEMs(_("//Alpha Blend A,B"), ACTMOD(ACT_SEL_ALPHA_AB, 0)),
		ACTMAP(NEED_ACLIP),
	MENUITEMs(_("//Move Alpha to Mask"), ACTMOD(ACT_SEL_ALPHAMASK, 0)),
		ACTMAP(NEED_PCLIP),
	MENUITEMs(_("//Mask Colour A,B"), ACTMOD(ACT_SEL_MASK_AB, 0)),
		ACTMAP(NEED_CLIP),
	MENUITEMs(_("//Unmask Colour A,B"), ACTMOD(ACT_SEL_MASK_AB, 255)),
		ACTMAP(NEED_CLIP),
	MENUITEMs(_("//Mask All Colours"), ACTMOD(ACT_SEL_MASK, 0)),
		ACTMAP(NEED_PCLIP),
	MENUITEMs(_("//Clear Mask"), ACTMOD(ACT_SEL_MASK, 255)),
		ACTMAP(NEED_PCLIP),
	WDONE,
	SSUBMENU(_("/_Palette")),
	uMENUITEMs("//a", ACTMOD(ACT_A, 0)), // for scripting
	uMENUITEMs("//b", ACTMOD(ACT_B, 0)), // for scripting
	MENUTEAR, //
	MENUITEMis(_("//Load ..."), ACTMOD(DLG_FSEL, FS_PALETTE_LOAD), XPM_ICON(open)),
	MENUITEMis(_("//Save As ..."), ACTMOD(DLG_FSEL, FS_PALETTE_SAVE), XPM_ICON(save)),
	MENUITEMs(_("//Load Default"), ACTMOD(ACT_PAL_DEF, 0)),
	MENUITEMs(_("//Copy Palette to Another Layer ..."), ACTMOD(DLG_PAL_LAYER, 0)),
	MENUSEP, //
	MENUITEMs(_("//Mask All"), ACTMOD(ACT_PAL_MASK, 1)),
	MENUITEMs(_("//Mask None"), ACTMOD(ACT_PAL_MASK, 0)),
	MENUSEP, //
	MENUITEMs(_("//Swap A & B"), ACTMOD(ACT_SWAP_AB, 0)),
		SHORTCUT(x, 0),
	MENUITEMs(_("//Edit Colour A & B ..."), ACTMOD(DLG_COLORS, COLSEL_EDIT_AB)),
		SHORTCUT(e, C),
	MENUITEMs(_("//Dither A"), ACTMOD(ACT_DITHER_A, 0)),
		ACTMAP(NEED_24),
	MENUITEMs(_("//Palette Editor ..."), ACTMOD(DLG_COLORS, COLSEL_EDIT_ALL)),
		SHORTCUT(w, C),
	MENUITEMs(_("//Set Palette Size ..."), ACTMOD(DLG_PAL_SIZE, 0)),
	MENUITEMs(_("//Merge Duplicate Colours"), ACTMOD(ACT_PAL_MERGE, 0)),
		ACTMAP(NEED_IDX),
	MENUITEMs(_("//Remove Unused Colours"), ACTMOD(ACT_PAL_CLEAN, 0)),
		ACTMAP(NEED_IDX),
	MENUSEP, //
	MENUITEMs(_("//Create Quantized ..."), ACTMOD(DLG_INDEXED, 1)),
		ACTMAP(NEED_24),
	MENUSEP, //
	MENUITEMs(_("//Sort Colours ..."), ACTMOD(DLG_PAL_SORT, 0)),
	MENUITEMs(_("//Palette Shifter ..."), ACTMOD(DLG_PAL_SHIFTER, 0)),
	MENUITEMs(_("//Gradient from Palette ..."), ACTMOD(DLG_PICK_GRAD, 0)),
	WDONE,
	SSUBMENU(_("/Effe_cts")),
	MENUTEAR, //
	MENUITEMis(_("//Transform Colour ..."), ACTMOD(DLG_BRCOSA, 0), XPM_ICON(brcosa)),
		SHORTCUT(c, CS), SHORTCUT(Insert, 0),
	MENUITEMis(_("//Invert"), ACTMOD(FILT_INVERT, 0), XPM_ICON(fx_invert)),
		SHORTCUT(i, CS),
	MENUITEMis(_("//Greyscale"), ACTMOD(FILT_GREY, 0), XPM_ICON(fx_grey_lin)),
		SHORTCUT(g, C),
	MENUITEMis(_("//Greyscale (Gamma corrected)"), ACTMOD(FILT_GREY, 1), XPM_ICON(fx_grey_gamma)),
		SHORTCUT(g, CS),
	MENUSEP, //
	MENUITEMs(_("//Normalize"), ACTMOD(FILT_NORM, 0)),
	MENUITEMis(_("//Black and White Threshold ..."), ACTMOD(DLG_XHOLD, 0), XPM_ICON(fx_threshold)),
	MENUITEMis(_("//Recolour by Map ..."), ACTMOD(FILT_MAP, 0), XPM_ICON(fx_map)),
		ACTMAP(NEED_24),
	MENUSEP, //
	SUBMENUi(_("//Artistic Effects"), XPM_ICON(fx_art)),
	MENUTEAR, ///
	MENUITEMs(_("///Pencil Sketch ..."), ACTMOD(DLG_ARTFX, 0)),
		ACTMAP(NEED_24),
	MENUITEMs(_("///Watercolour ..."), ACTMOD(DLG_ARTFX, 1)),
		ACTMAP(NEED_24),
	MENUITEMs(_("///Halftone ..."), ACTMOD(DLG_ARTFX, 2)),
		ACTMAP(NEED_24),
	MENUITEMs(_("///Duotone ..."), ACTMOD(DLG_ARTFX, 3)),
		ACTMAP(NEED_24),
	MENUITEMs(_("///Poster ..."), ACTMOD(DLG_ARTFX, 9)),
		ACTMAP(NEED_24),
	MENUITEMs(_("///Chromatic Aberration ..."), ACTMOD(DLG_ARTFX, 4)),
		ACTMAP(NEED_24),
	MENUSEP, ///
	MENUITEMs(_("///Oil Painting ..."), ACTMOD(DLG_ARTFX, 5)),
		ACTMAP(NEED_24),
	MENUITEMs(_("///Pointillism ..."), ACTMOD(DLG_ARTFX, 6)),
		ACTMAP(NEED_24),
	MENUITEMs(_("///Frosted Glass ..."), ACTMOD(DLG_ARTFX, 7)),
		ACTMAP(NEED_24),
	MENUITEMs(_("///Comic ..."), ACTMOD(DLG_ARTFX, 8)),
		ACTMAP(NEED_24),
	MENUSEP, ///
	MENUITEMs(_("///Halftone Gradient ..."), ACTMOD(DLG_ARTFX, 10)),
		ACTMAP(NEED_24),
	MENUITEMs(_("///Solid Noise ..."), ACTMOD(DLG_NOISE, 0)),
	MENUITEMs(_("///Bacteria ..."), ACTMOD(FILT_BACT, 0)),
		ACTMAP(NEED_IDX),
	MENUSEP, ///
	MENUITEMs(_("///Photo Effects ..."), ACTMOD(DLG_PHOTOFX, 0)),
		ACTMAP(NEED_24),
	WDONE,
	MENUITEMis(_("//Auto-Adjust (aaRGB)"), ACTMOD(FILT_AUTOADJ, 0), XPM_ICON(fx_autoadjust)),
		ACTMAP(NEED_24),
	MENUSEP, //
	MENUITEMis(_("//Edge Detect ..."), ACTMOD(FILT_EDGE, 0), XPM_ICON(fx_edge)),
		ACTMAP(NEED_NOIDX),
	MENUITEMs(_("//Difference of Gaussians ..."), ACTMOD(FILT_DOG, 0)),
		ACTMAP(NEED_NOIDX),
	MENUSEP, //
	MENUITEMis(_("//Sharpen ..."), ACTMOD(FILT_SHARPEN, 0), XPM_ICON(fx_sharpen)),
		ACTMAP(NEED_NOIDX),
	MENUITEMis(_("//Unsharp Mask ..."), ACTMOD(FILT_UNSHARP, 0), XPM_ICON(fx_unsharp)),
		ACTMAP(NEED_NOIDX),
	MENUITEMis(_("//Soften ..."), ACTMOD(FILT_SOFTEN, 0), XPM_ICON(fx_soften)),
		ACTMAP(NEED_NOIDX),
	MENUITEMis(_("//Gaussian Blur ..."), ACTMOD(FILT_GAUSS, 0), XPM_ICON(fx_gauss)),
		ACTMAP(NEED_NOIDX),
	MENUITEMis(_("//Kuwahara-Nagao Blur ..."), ACTMOD(FILT_KUWAHARA, 0), XPM_ICON(fx_kuwahara)),
		ACTMAP(NEED_24),
	MENUITEMis(_("//Emboss"), ACTMOD(FILT_FX, FX_EMBOSS), XPM_ICON(fx_emboss)),
		ACTMAP(NEED_NOIDX),
	MENUITEMis(_("//Dilate"), ACTMOD(FILT_FX, FX_DILATE), XPM_ICON(fx_dilate)),
		ACTMAP(NEED_NOIDX),
	MENUITEMis(_("//Erode"), ACTMOD(FILT_FX, FX_ERODE), XPM_ICON(fx_erode)),
		ACTMAP(NEED_NOIDX),
	WDONE,
	SSUBMENU(_("/Cha_nnels")),
	MENUTEAR, //
	MENUITEMis(_("//New ..."), ACTMOD(ACT_CHANNEL, -1), XPM_ICON(new)),
	MENUITEMis(_("//Load ..."), ACTMOD(DLG_FSEL, FS_CHANNEL_LOAD), XPM_ICON(open)),
	MENUITEMis(_("//Save As ..."), ACTMOD(DLG_FSEL, FS_CHANNEL_SAVE), XPM_ICON(save)),
	MENUITEMis(_("//Delete ..."), ACTMOD(DLG_CHN_DEL, -1), XPM_ICON(fx_chandelete)),
		ACTMAP(NEED_CHAN),
	MENUSEP, //
	REFv(menu_slots[MENU_CHAN0]),
	MENURITEMvs(_("//Edit Image"), ACTMOD(ACT_CHANNEL, CHN_IMAGE), menu_chan),
		SHORTCUT(1, S), SHORTCUT(KP_1, S),
	REFv(menu_slots[MENU_CHAN1]),
	MENURITEMvs(_("//Edit Alpha"), ACTMOD(ACT_CHANNEL, CHN_ALPHA), menu_chan),
		SHORTCUT(2, S), SHORTCUT(KP_2, S),
	REFv(menu_slots[MENU_CHAN2]),
	MENURITEMvs(_("//Edit Selection"), ACTMOD(ACT_CHANNEL, CHN_SEL), menu_chan),
		SHORTCUT(3, S), SHORTCUT(KP_3, S),
	REFv(menu_slots[MENU_CHAN3]),
	MENURITEMvs(_("//Edit Mask"), ACTMOD(ACT_CHANNEL, CHN_MASK), menu_chan),
		SHORTCUT(4, S), SHORTCUT(KP_4, S),
	MENUSEP, //
	REFv(menu_slots[MENU_DCHAN0]),
	MENUCHECKv(_("//Hide Image"), ACTMOD(ACT_SET_OVERLAY, 1), hide_image),
		SHORTCUT(h, C),
	REFv(menu_slots[MENU_DCHAN1]),
	MENUCHECKvs(_("//Disable Alpha"), ACTMOD(ACT_CHN_DIS, CHN_ALPHA),
		channel_dis[CHN_ALPHA]),
	REFv(menu_slots[MENU_DCHAN2]),
	MENUCHECKvs(_("//Disable Selection"), ACTMOD(ACT_CHN_DIS, CHN_SEL),
		channel_dis[CHN_SEL]),
	REFv(menu_slots[MENU_DCHAN3]),
	MENUCHECKvs(_("//Disable Mask"), ACTMOD(ACT_CHN_DIS, CHN_MASK),
		channel_dis[CHN_MASK]),
	MENUSEP, //
	MENUCHECKvs(_("//Couple RGBA Operations"), ACTMOD(ACT_SET_RGBA, 0), RGBA_mode),
	MENUITEMs(_("//Threshold ..."), ACTMOD(FILT_THRES, 0)),
	MENUITEMs(_("//Tool Level ..."), ACTMOD(DLG_CHANVAL, 0)),
	MENUITEMs(_("//Effect Intensity ..."), ACTMOD(FILT_INTENS, 0)),
	MENUITEMs(_("//Unassociate Alpha"), ACTMOD(FILT_UALPHA, 0)),
		ACTMAP(NEED_RGBA),
	MENUSEP, //
	REFv(menu_slots[MENU_OALPHA]),
	MENUCHECKv(_("//View Alpha as an Overlay"), ACTMOD(ACT_SET_OVERLAY, 0), overlay_alpha),
	MENUITEM(_("//Configure Overlays ..."), ACTMOD(DLG_COLORS, COLSEL_OVERLAYS)),
	WDONE,
	SSUBMENU(_("/_Layers")),
	MENUTEAR, //
	MENUITEMis(_("//New Layer"), ACTMOD(ACT_LR_ADD, LR_NEW), XPM_ICON(new)),
	MENUITEMis(_("//Save Composite Image ..."), ACTMOD(DLG_FSEL, FS_COMPOSITE_SAVE), XPM_ICON(save)),
	MENUITEMis(_("//Composite to New Layer"), ACTMOD(ACT_LR_ADD, LR_COMP), XPM_ICON(composite)),
	MENUSEP, //
	MENUITEM(_("//Show Selected Layers"), ACTMOD(ACT_LR_VIS, 0)),
	MENUITEM(_("//Hide Selected Layers"), ACTMOD(ACT_LR_VIS, 1)),
	MENUITEM(_("//Show Only Selected Layers"), ACTMOD(ACT_LR_VIS, 2)),
	/* "Remove All Layers": replaced by multiple selection in the layers list (code kept)
	MENUITEMis(_("//Remove All Layers"), ACTMOD(ACT_LR_DEL, 1), XPM_ICON(deleteall)),
	*/
	MENUSEP, //
	MENUITEMi(_("//Animation Editor: Layers Stay ..."), ACTMOD(DLG_FRAMES, 0), XPM_ICON(anim_stack)),
	/* "One layer per image" is switched off (ANIM_SLIDE_ENABLED in framewin.c); code kept
	MENUITEMi(_("//Animation Editor: One Layer per Image ..."), ACTMOD(DLG_FRAMES, 1), XPM_ICON(anim_seq)),
	*/
	/* Replaced by the animation editor. The old key-frame entries
	 * (DLG_ANI, DLG_ANI_VIEW, DLG_ANI_KEY, DLG_ANI_KILLKEY) are only hidden
	 * here, their code is untouched
	MENUITEM(_("//Configure Animation ..."), ACTMOD(DLG_ANI, 0)),
	MENUITEM(_("//Preview Animation ..."), ACTMOD(DLG_ANI_VIEW, 0)),
	MENUITEM(_("//Set Key Frame ..."), ACTMOD(DLG_ANI_KEY, 0)),
	MENUITEMi(_("//Remove All Key Frames ..."), ACTMOD(DLG_ANI_KILLKEY, 0), XPM_ICON(deleteall)),
	*/
	WDONE,
	SSUBMENU(_("/More...")),
	WDONE,
	ESUBMENU(_("/_Help")),
	MENUITEM(_("//Documentation"), ACTMOD(ACT_DOCS, 0)),
	MENUITEM(_("//Animation Help ..."), ACTMOD(DLG_ANI_HELP, 0)),
	REFv(menu_slots[MENU_HELP]),
	MENUITEM(_("//About"), ACTMOD(DLG_ABOUT, 0)),
		SHORTCUT(F1, 0),
	MENUSEP, //
	MENUITEM(_("//Keyboard Shortcuts ..."), ACTMOD(DLG_KEYS, 0)),
	MENUITEM(_("//Rebind Shortcut Keycodes"), ACTMOD(ACT_REBIND_KEYS, 0)),
	WDONE,
	WDONE, // smartmenu
	ENDSCRIPT,
	RET
};

/* dock_book (the old dockable panel, now largely superseded by the
 * floating Layers window - see the View menu) no longer has its own
 * WANTKEYS registration. WANTKEYS' single-slot-per-window limitation
 * (see toolbar.c's toolbar_wantkeys()) means only one container in the
 * whole main window can have this "let keys reach me first" protection
 * at a time - dock_book's own Escape-to-defocus convenience (previously
 * handled by a small dock_esc() handler here) has been given up in
 * favour of giving that single slot, uncontested, to the Settings
 * toolbar's spinbuttons (Size/Flow/Opacity/channel value) instead, which
 * get real day-to-day use and need it far more. A single, unified
 * WANTKEYS registration on the main window itself (which would cover
 * both at once, no trade-off needed) was tried and reverted: it caused
 * severe system instability, most likely a reentrant loop between
 * window_evt_key() and gtk_window_propagate_key_event() - the window
 * itself is what "key_press_event" fires on, so making SLOT_FOCUSED
 * unconditionally true for it (as it would be for the window, since
 * every widget is its descendant) isn't safe the way it is for an
 * ordinary sub-container. */

static int cline_keypress(main_dd *dt, void **wdata, int what, void **where,
	key_ext *keydata)
{
	return (check_zoom_keys(wtf_pressed(keydata))); // Check HOME/zoom keys
}

static void cline_select(main_dd *dt, void **wdata, int what, void **where)
{
	cmd_read(where, dt);

	if (dt->idx_c == dt->nidx_c) return; // no change
	if ((layers_total ? check_layers_for_changes() : check_for_changes()) == 1)
		cmd_set(where, dt->idx_c); // Go back
	// Load requested file
	else do_a_load(file_args[dt->idx_c = dt->nidx_c], undo_load);
}

#define REPAINT_CANVAS_COST 512

/* ---- Combined "Settings & Layers" floating window ----
 * Replaces the old dock (with its unavoidable full-height GtkPaned
 * constraint - a plain floating window doesn't have that problem, sizing
 * itself to its content instead) and the separate individual Settings/
 * Layers floating windows (now redundant - both live here together, as
 * two tabs of the same small window). Uses the simpler MOUNT() rather
 * than PMOUNT(): no detach-to-elsewhere capability is needed any more,
 * since there's no alternate (dock) location left to move content
 * between - MOUNT skips PMOUNT's extra internal vpaned-splitting
 * machinery entirely as a result, which also sidesteps a mess of
 * container-nesting issues that came up while getting the dock version
 * of this to work at all. create_settings_box() (toolbar.c) and
 * create_layers_box() (layer.c) are unchanged, just invoked differently -
 * both were already proven-safe as MOUNT-family content-builders, from
 * their previous PMOUNT (dock) use. */

typedef struct {
	int layers_m; // MOUNT's bound fields - just get forced TRUE
			// once each at construction; nothing here toggles them
			// again afterwards, since there's no dock to detach to
} panel_dd;

void **panel_window_;

static void panel_mount_noop(panel_dd *dt, void **wdata, int what, void **where)
{
}

#define WBbase panel_dd
static void *panel_code[] = {
	WPWHEREVER, WINDOW(""), EVENT(CANCEL, delete_panel_window),
	WXYWH("panel", 100, 420),
	MOUNT(layers_m, create_layers_box, panel_mount_noop),
};
#undef WBbase

/* Built once, unconditionally, at startup (see build_panel_window(),
 * called from main_init() below) - NOT lazily on first "Show Settings &
 * Layers", unlike the old individual floating windows. This is what
 * actually makes settings_box_/layers_box_ (built by the MOUNT calls
 * above, as a side effect of construction) valid from the very start,
 * matching what the many *other* functions throughout layer.c (and
 * do_script() above) all assume without checking - true before, when
 * the (now-removed) dock unconditionally built this same content, but
 * broken by an early version of this window that only built its content
 * on first open, causing a startup segfault the very first time
 * anything touched layers_box_ before the user had opened the panel. */
void pressed_panel()
{
	GtkWidget *w;
	GdkDisplay *display;
	GdkMonitor *monitor;
	GdkRectangle rect;
	int width, height, x, y;

	if (cmd_mode) return;
	w = GTK_WIDGET(GET_WINDOW(panel_window_)[0]);
	gtk_widget_show(w);
	cmd_set(menu_slots[MENU_PANEL], TRUE); // Keep the View menu checkbox
			// correct even when called programmatically (auto-reopen
			// at startup), not just from a direct menu click
	/* Position/width restored from .mtpaint if previously saved (see
	 * delete_panel_window() below) - via plain inifile_get_gint32() +
	 * gtk_window_move()/resize(), NOT cmd_showhide()/rw_pos() (vcode.c),
	 * which is the *normal* way other windows get this, but crashes for
	 * this specific window (confirmed twice now) - this sidesteps that
	 * entirely with a simpler, self-contained equivalent. -1 sentinel
	 * (inifile default) means "never saved yet" - falls back to
	 * top-right of the screen the window is currently on, as before. */
	x = inifile_get_gint32("panelX", -1);
	y = inifile_get_gint32("panelY", -1);
	width = inifile_get_gint32("panelW", -1);
	height = inifile_get_gint32("panelH", -1);
	if ((x >= 0) && (y >= 0))
	{
		if (width > 0) gtk_window_resize(GTK_WINDOW(w), width,
			height > 0 ? height : 1);
		gtk_window_move(GTK_WINDOW(w), x, y);
		return;
	}
	gtk_window_get_size(GTK_WINDOW(w), &width, &height);
	display = gtk_widget_get_display(w);
	monitor = gdk_display_get_monitor_at_window(display,
		gtk_widget_get_window(GTK_WIDGET(GET_WINDOW(main_window_)[0])));
	gdk_monitor_get_geometry(monitor, &rect);
	gtk_window_move(GTK_WINDOW(w), rect.x + rect.width - width, rect.y);
}

/* Hides, rather than destroys - the window (and its content, including
 * settings_box_/layers_box_) needs to stay alive even while closed, for
 * the same reason it needs to be built unconditionally at startup (see
 * pressed_panel()'s comment). Also saves the current position/width to
 * .mtpaint here (see pressed_panel()'s own comment on why this isn't
 * done via the usual cmd_showhide()/rw_pos() mechanism). */
void delete_panel_window()
{
	GtkWidget *w;
	int x, y, width, height;

	if (!panel_window_) return;
	w = GTK_WIDGET(GET_WINDOW(panel_window_)[0]);
	/* This gets called more than once during app close (both a direct
	 * "get rid of extra windows" pass, and separately when closing
	 * unchecks the "Show Settings && Layers" menu item) - only the
	 * *first* call, while the window is still actually visible, has a
	 * meaningful position to save; a hidden window's position/size
	 * reads back as (0,0)/stale, which would otherwise silently
	 * overwrite the real, just-saved values with garbage. */
	if (gtk_widget_get_visible(w))
	{
		gtk_window_get_position(GTK_WINDOW(w), &x, &y);
		gtk_window_get_size(GTK_WINDOW(w), &width, &height);
		inifile_set_gint32("panelX", x);
		inifile_set_gint32("panelY", y);
		inifile_set_gint32("panelW", width);
		inifile_set_gint32("panelH", height);
	}
	gtk_widget_hide(w);
	cmd_set(menu_slots[MENU_PANEL], FALSE);
}

static int anim_keys(main_dd *dt, void **wdata, int what, void **where,
	key_ext *keydata)
{
	return (FALSE); // Only there to give the focused widget the keys first
}

#define WBbase main_dd
static void *main_code[] = {
///	MAIN WINDOW
	MAINWINDOW("AndyPop", NULL, 100, 100),
	EVENT(CANCEL, delete_event),
	EVENT(KEY, handle_keypress),
	REF(drop), CLIPFORM(uri_list, 1),
	/* !!! Konqueror needs GDK_ACTION_MOVE to do a drop; we never accept
	 * move as a move, so have to do some non-default processing - WJ */
	DRAGDROPm(drop, NULL, parse_drag),
	WXYWH("window", 630, 400),
///	KEYMAP
	REFv(main_keys), KEYMAP(keyslot, "main"),
	CALL(keylist_code),
	REFv(dock_area), DOCK("dockSize"),
///	MENU
	CALL(main_menu_code),
///	TOOLBARS
	CALL(toolbar_code),
	XHBOX,
///	PALETTE
	CALL(toolbar_palette_code),
	XVBOX,
///	DRAWING AREA
	REFv(main_split), HVSPLIT,
//	MAIN WINDOW
	REFv(scrolledwindow_canvas), CSCROLLv(cvxy), EVENT(CHANGE, vw_focus_idle),
	REFv(drawing_canvas), CANVAS(48, 48, REPAINT_CANVAS_COST, paint_canvas),
	EVENT(CHANGE, configure_canvas),
	EVENT(XMOUSE, canvas_mouse), EVENT(RXMOUSE, canvas_mouse),
	EVENT(MXMOUSE, canvas_mouse), EVENT(CROSS, canvas_enter_leave),
	EVENT(SCROLL, canvas_scroll),
//	VIEW WINDOW
	CALL(init_view_code),
	EVENT(SCROLL, canvas_scroll), // for vw_drawing widget
	WDONE, // hvsplit
////	STATUS BAR
	REFv(toolbar_boxes[TOOLBAR_STATUS]),
	STATUSBAR, UNLESSv(toolbar_status[TOOLBAR_STATUS]), HIDDEN,
	/* Labels visibility is set later by init_status_bar() */
	REFv(label_bar[STATUS_GEOMETRY]), STLABEL(0, 0),
	REFv(status_zoom_label), STLABEL(50, 0),
	REFv(status_vwzoom_label), STLABEL(50, 0), HIDDEN,
	REFv(label_bar[STATUS_CURSORXY]), STLABEL(90, 1),
	REFv(label_bar[STATUS_PIXELRGB]), STLABEL(0, 0),
	REFv(status_layer_label), STLABEL(0, 0), HIDDEN,
	REFv(status_mode_label), STLABEL(0, 0),
	REFv(label_bar[STATUS_SELEGEOM]), STLABELe(0, 0),
	REFv(label_bar[STATUS_UNDOREDO]), STLABELe(70, 1),
	WDONE, // statusbar
	WDONE, // xvbox
	WDONE, // xhbox
	WDONE, // left pane
	BORDER(NBOOK, 0),
	/* Only the command-line console page lives in the dock now -
	 * Settings and Layers moved out to their own combined floating
	 * window (panel_code[], pressed_panel() - see below), since the
	 * dock's underlying GtkPaned always spans the main window's full
	 * height no matter what's inside it (unlike a plain floating
	 * window), which became a real problem once Settings/Layers were
	 * tabs (only one visible at a time) rather than stacked together
	 * (using up that height for real). Several attempts at getting the
	 * dock itself to only take up as much height as its content needed
	 * (KEEPHEIGHT, gtk_widget_set_vexpand()) didn't resolve it. cline_d
	 * only activates when multiple files are given on the command line
	 * (a rare, scripting-adjacent case), so in everyday use this
	 * notebook now stays essentially invisible - not empty, just genuinely
	 * unused - which is fine. */
	REFv(dock_book), NBOOKr, KEEPWIDTH,
	IFx(cline_d, 1),
		PAGEi(XPM_ICON(cline), 0),
		BORDER(SCROLL, 0),
		XSCROLL(1, 1), // auto/auto
		WLIST,
		RTXTCOLUMNDi(0, 0),
		COLUMNDATA(strs_c, sizeof(int)), CLEANUP(strs_c),
		LISTCu(nidx_c, cnt_c, cline_select), FOCUS,
		EVENT(KEY, cline_keypress),
		WDONE,
	ENDIF(1),
	/* The Animation editor, when docked (see dock_anim_attach()) */
	PAGEi(XPM_ICON(cline), 0),
	BORDER(SCROLL, 0),
	XSCROLL(1, 1), // auto/auto
	/* Keys go to the focused field of the editor first: typing in its spins
	 * must not reach the zoom shortcuts of the main window */
	REFv(anim_dock_box), VBOXr, WANTKEYS(anim_keys), WDONE,
	WDONE, // nbook
	WDONE, // right pane
	REF(clip), CLIPFORM(clip_formats, CLIP_TARGETS),
	REF(clipboard), CLIPBOARD(clip, 3, clipboard_export_fn, clipboard_import_fn),
	RAISED, WEND
};
#undef WBbase

/* ---- The Animation editor in the dock ----
 * The editor's content is a box that can sit in its own window or here, on
 * the right of the image, in the dock of the main window. Docking opens the
 * dock when it is closed, at the width the editor needs (or the one the user
 * gave it before); releasing closes it again if docking is what opened it. */

/* The dock's own width is worked out when the window still has its old size:
 * once the window has grown, put the separator where the width wanted is */
static gboolean dock_anim_fit(gpointer data)
{
	GtkWidget *pane;
	int want = inifile_get_gint32("dockSize", 0), aw;

	if (!show_dock || !anim_dock_box || !*anim_dock_box) return (FALSE);
	pane = gtk_widget_get_ancestor(GTK_WIDGET(*anim_dock_box), GTK_TYPE_PANED);
	if (!pane || (want <= 0)) return (FALSE);
	aw = gtk_widget_get_allocated_width(pane);
	if (aw > want + 200) gtk_paned_set_position(GTK_PANED(pane), aw - want);
	return (FALSE);
}

void dock_anim_attach(GtkWidget *content, int want_w)
{
	GtkWidget *nb = *dock_book, *pg = GTK_WIDGET(*anim_dock_box);
	GtkWidget *top = GTK_WIDGET(GET_WINDOW(main_window_)[0]);

	/* The painting tools stay as the user chose them (they used to hide here):
	 * toolbar_tools_auto(TRUE); */
	if (gtk_widget_get_parent(content) != pg)
		gtk_box_pack_start(GTK_BOX(pg), content, TRUE, TRUE, 0);
	gtk_widget_show(pg);
	/* Select its page of the notebook */
	while (pg && (gtk_widget_get_parent(pg) != nb)) pg = gtk_widget_get_parent(pg);
	if (pg) gtk_notebook_set_current_page(GTK_NOTEBOOK(nb),
		gtk_notebook_page_num(GTK_NOTEBOOK(nb), pg));
	if (!show_dock)
	{
		int w, h;

		/* Width: the user's own if any; else what the editor needs */
		if ((want_w > 0) && (inifile_get_gint32("dockSize", -1) < 300))
			inifile_set_gint32("dockSize", want_w);
		gtk_window_get_size(GTK_WINDOW(top), &w, &h);
		w = inifile_get_gint32("dockSize", want_w);
		/* Room for the image too: the window grows to the right */
		if ((w > 0) && !gtk_window_is_maximized(GTK_WINDOW(top)))
		{
			GdkRectangle r;
			GdkDisplay *dsp = gtk_widget_get_display(top);
			GdkMonitor *mon = gdk_display_get_monitor_at_window(dsp,
				gtk_widget_get_window(top));
			int need = w + 420, gx, gy;

			gdk_monitor_get_geometry(mon, &r);
			gtk_window_get_position(GTK_WINDOW(top), &gx, &gy);
			if (need > r.x + r.width - gx) need = r.x + r.width - gx;
			if (need > w) gtk_window_resize(GTK_WINDOW(top), need > w ? need : w, h);
		}
		show_dock = TRUE;
		cmd_set(menu_slots[MENU_DOCK], TRUE);
		threads_timeout_add(200, dock_anim_fit, NULL);
	}
}

void dock_anim_release(void)
{
	/* if (main_window_) toolbar_tools_auto(FALSE); */
	if (show_dock && main_window_ && (files_passed <= 1))
	{
		show_dock = FALSE;
		cmd_set(menu_slots[MENU_DOCK], FALSE);
	}
}

void main_init()
{
	main_dd tdata;
	char *tdev, txt[PATHTXT];

	memset(&tdata, 0, sizeof(tdata));
	toolbar_tools_init();
	/* Prepare commandline list */
	if ((show_dock = tdata.cline_d = files_passed > 1))
	{
		memx2 mem;
		int i, *p;

		memset(&mem, 0, sizeof(mem));
		getmemx2(&mem, 4000); // default size
		mem.here += getmemx2(&mem, files_passed * sizeof(int)); // minsize
		for (i = 0; i < files_passed; i++)
		{
			p = (int *)mem.buf + i;
			*p = mem.here - ((char *)p - mem.buf);
			/* Convert name string (to UTF-8 in GTK+2) and store it */
			gtkuncpy(txt, file_args[i], sizeof(txt));
			addstr(&mem, txt, 0);
		}
		tdata.cnt_c = files_passed;
		tdata.strs_c = (int *)mem.buf;
	}
	/* The dock only holds the Animation editor (and the command-line list):
	 * it opens with them, not just because it was open last time */
	main_window_ = run_create_(main_code, &tdata, sizeof(tdata), script_cmds);

	gdk_event_handler_set(space_event_filter, NULL, NULL);
	recent_files = bounded(recent_files, 0, MAX_RECENT);
	update_recent_files(FALSE);

	if (!tdata.cline_d) // Stops first icon in toolbar being selected
		cmd_setv(main_window_, NULL, WINDOW_FOCUS);
	/* Only the Animation editor lives in the dock otherwise: no tab */
	if (!tdata.cline_d)
		gtk_notebook_set_show_tabs(GTK_NOTEBOOK(*dock_book), FALSE);

	init_status_bar();
	init_factions();				// Initialize file action menu
	update_script_menu();

	file_in_homedir(txt, ".clipboard", PATHBUF);
	strncpy0(mem_clip_file, inifile_get("clipFilename", txt), PATHBUF);

	set_cursor(NULL);
	change_to_tool(DEFAULT_TOOL_ICON);

	/* Skip the GUI-specific updates in commandline mode */
	if (cmd_mode)
	{
		/* The layers box is read by many functions without checking: in
		 * commandline mode it has to exist too, made of simulated widgets
		 * by V-code like the rest of the GUI */
		static char *noscript;

		panel_window_ = run_create_(panel_code, panel_code, 0, &noscript);
		return;
	}

	/* Built here (unconditionally reached in normal, non-commandline
	 * use), even though the window starts hidden - see pressed_panel()'s
	 * comment. Moved to after the "if (cmd_mode) return;" above: an
	 * earlier attempt built it right after main_window_ instead, which
	 * ran even in commandline mode - constructing a real, showable
	 * window that early/in that context caused a GTK-CRITICAL
	 * (gtk_widget_show: assertion 'GTK_IS_WIDGET (widget)' failed) and
	 * the window silently failing to exist at all. */
	panel_window_ = run_create(panel_code, panel_code, 0);
	layers_list_expand();
	/* gettext() called directly here, NOT via this file's own _() (which
	 * mainwindow.c, like every other .c file in this project, redefines
	 * to a no-op right after #include "global.h" at the top - by design,
	 * since strings passed into the vcode DSL arrays like main_code[]/
	 * panel_code[] need to stay untranslated there, as vcode.c itself
	 * re-translates each one internally when it actually builds each
	 * widget). A direct, imperative call like this one, made from our
	 * OWN C code rather than from inside a DSL array, never goes through
	 * vcode.c's own translation step at all - so it needs the real
	 * gettext() call spelled out explicitly, bypassing this file's own
	 * neutralised _() macro, to actually translate at all. */
	cmd_setv(GET_WINDOW(panel_window_), gettext("Settings && Layers"), WINDOW_TITLE);
	/* Keeps this window from dropping behind the main window whenever
	 * the main window is clicked - set directly via raw GTK (not
	 * cmd_showhide(), which has its own "toplevels are special" logic
	 * that does this same thing, but crashes for this specific window -
	 * why isn't fully understood, but this sidesteps it entirely, doing
	 * just the one thing actually needed, once, up front). */
	gtk_window_set_transient_for(GTK_WINDOW(GET_WINDOW(panel_window_)[0]),
		GTK_WINDOW(GET_WINDOW(main_window_)[0]));
	/* Width and height are user-adjustable and persisted (see pressed_panel()/
	 * delete_panel_window() below, which save/restore position and size via
	 * plain inifile calls). The height can only grow from its start value:
	 * the layer list (see create_layers_box(), layer.c) takes all the
	 * extra height, to show more layers. Geometry hints, rather than
	 * gtk_window_set_resizable(FALSE) as before, to set limits per axis. */
	{
		GdkGeometry hints;
		int w, h;

		gtk_window_get_size(GTK_WINDOW(GET_WINDOW(panel_window_)[0]),
			&w, &h);
		hints.min_width = 200; hints.max_width = 800;
		hints.min_height = h; hints.max_height = 4000; // Higher: more layers in the list
		gtk_window_set_geometry_hints(GTK_WINDOW(GET_WINDOW(panel_window_)[0]),
			NULL, &hints, GDK_HINT_MIN_SIZE | GDK_HINT_MAX_SIZE);
	}

	cmd_peekv(main_window_, &tdev, sizeof(tdev), WDATA_TABLET); // Check tablet state
	tablet_working = !!tdev;

	cmd_showhide(main_window_, TRUE);

	/* Reopen the Settings & Layers panel automatically if it was still
	 * open when the app last closed (see the "panelShown" save, right
	 * before delete_panel_window() in the app's own close handler) -
	 * pressed_panel() also takes care of restoring its saved position/
	 * width. Not done for cmd_mode (commandline/scripted runs). */
	if (!cmd_mode && inifile_get_gboolean("panelShown", FALSE))
		pressed_panel();

	if (viewer_mode) toggle_view();
	else toolbar_showhide();
}

void spot_undo(int mode)
{
	mem_undo_next(mode);		// Do memory stuff for undo
	update_menus();			// Update menu undo issues
}

#ifdef U_NLS
#include <locale.h>
void setup_language()			// Change language
{
	char *txt = inifile_get( "languageSETTING", "system" );

	if (strcmp("system", txt))
	{
		/* setenv() - NOT putenv() - is required here: putenv() takes
		 * ownership of the exact pointer given to it rather than
		 * copying the string, so reusing one buffer (as this used to
		 * do) for all three calls left LANGUAGE/LANG/LC_ALL all
		 * pointing at the same, since-overwritten stack memory the
		 * moment this function returned - silently corrupting the
		 * very environment variables gettext relies on (LANGUAGE
		 * especially, which gettext prioritises over LC_ALL/LANG) even
		 * though the setlocale() call below succeeded on its own. */
		setenv( "LANGUAGE", txt, 1 );
		setenv( "LANG", txt, 1 );
		setenv( "LC_ALL", txt, 1 );
	}
	else txt = "";


	/* setlocale() must run unconditionally here, in GUI mode too - not
	 * just cmd_mode - otherwise a language selection that differs from
	 * the system's own locale (set via putenv() just above) never
	 * actually takes effect: gettext reads the *active* LC_MESSAGES
	 * category as set by setlocale(), not the environment variables
	 * directly, so without this call here, changing LANGUAGE/LANG/
	 * LC_ALL above has no observable effect at all in a normal,
	 * interactive session. */
	setlocale(LC_ALL, txt);
#if GTK_MAJOR_VERSION == 2
	/* !!! Slow or not, but NLS is *really* broken on GTK+1 without it - WJ */
	// GTK+1 hates this - it really slows things down
	if (!cmd_mode) gtk_set_locale();
#endif
}
#endif

void update_titlebar()		// Update filename in titlebar
{
	static char last[300];
	char txt[300], txt2[PATHTXT], txt3[PATHTXT];
	int changed, comp;

	if (!main_window_) return;

	/* With layers: the composition's name, then the name of the layer */
	comp = layers_total && layers_filename[0];
	changed = mem_changed || (comp && layers_changed);
	if (comp)
	{
		char *ln = layer_table[layer_selected].name;

		snprintf(txt, 290, "%s %s %s [%s %d%s%s]", app_title(),
			changed ? __("(Modified)") : "-",
			gtkuncpy(txt3, layers_filename, PATHTXT), __("Layer"),
			layer_selected, ln[0] ? " : " : "", ln);
	}
	else snprintf(txt, 290, "%s %s %s", app_title(),
		changed ? __("(Modified)") : "-",
		mem_filename ? gtkuncpy(txt2, mem_filename, PATHTXT) : __("Untitled"));

	/* Don't send needless updates */
	if (!strcmp(txt, last)) return;
	strcpy(last, txt);
	cmd_setv(main_window_, txt, WINDOW_TITLE);
}

void notify_changed()		// Image/palette has just changed - update vars as needed
{
	mem_tempfiles = NULL;
	if (!mem_changed)
	{
		mem_changed = TRUE;
		update_titlebar();
	}
}

/* Image has just been unchanged: saved to file, or loaded if "filename" is NULL */
void notify_unchanged(char *filename)
{
	if (mem_changed)
	{
		if (filename) mem_file_modified(filename);
		mem_changed = FALSE;
		update_titlebar();
	}
}

