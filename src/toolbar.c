/*	toolbar.c
	Copyright (C) 2006-2021 Mark Tyler and Dmitry Groshev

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

#include <ctype.h>
#include "global.h"
#undef _
#define _(X) X

#include "mygtk.h"
#include "memory.h"
#include "vcode.h"
#include "inifile.h"
#include "ani.h"
#include "png.h"
#include "mainwindow.h"
#include "otherwindow.h"
#include "canvas.h"
#include "cspline.h"
#include "toolbar.h"
#include "layer.h"
#include "viewer.h"
#include "channels.h"
#include "csel.h"
#include "font.h"
#include "icons.h"



void **icon_buttons[TOTAL_TOOLS];

int toolbar_status[TOOLBAR_MAX];			// True=show
void **drawing_col_prev, **drawing_palette;
void **toolbar_boxes[TOOLBAR_MAX],		// Used for showing/hiding
	**toolbar_zoom_view;

void **m_cursor[TOTAL_CURSORS];			// My mouse cursors
void **move_cursor, **grab_cursor, **busy_cursor, **corner_cursor[4], **side_cursor[2]; // System cursors

int patterns_grid_w, patterns_grid_h;



static int v_zoom_main = 100, v_zoom_view = 100;

static void **toolbar_zoom_main;
static void **anim_bar,		// Animation editor buttons (View menu)
		**flip_rotate_btn[4],		// Flip V/H, Rotate CW/ACW - shown/hidden
						// together (see "Show Flip/Rotate" in the
						// View menu, mainwindow.c)
	**channel_btn[4],		// Edit Image/Alpha/Selection/Mask radio
					// group - shown/hidden together (see "Show
					// Channel Buttons" in the View menu,
					// mainwindow.c)
	**channel_dis_btn[4];		// Hide Image/Disable Alpha/Selection/
					// Mask - independent toggles, shown/hidden
					// alongside channel_btn[] above

/* Shared with the Channels menu's own "Edit Image/Alpha/Selection/Mask"
 * radio group (mainwindow.c) - not static there, so these toolbar
 * buttons and that menu always agree on which channel is active. */
extern int menu_chan;

/* Independent per-channel "neutralize" toggles (Channels menu's own
 * "Hide Image"/"Disable Alpha"/"Disable Selection"/"Disable Mask") -
 * declared in mainwindow.c, shared here for the toolbar equivalents
 * (see channel_dis_btn[] below). */
/* hide_image itself is a macro (memory.h: "#define hide_image
 * mem_state.iover"), not a plain variable - no extern needed for it,
 * already usable directly since memory.h is included below. */
extern int channel_dis[NUM_CHANNELS];

/* Status bar zoom-level display - declared in mainwindow.c, refreshed
 * from toolbar_zoom_update() below whenever the zoom level changes. */
extern void **status_zoom_label;
/* Same, for the View window's own zoom (vw_zoom) - only shown while
 * the View window is active. */
extern void **status_vwzoom_label;
extern int view_showing; // 0=hidden, else horizontal/vertical split - see
			// viewer.h; *not* viewer_mode (a separate, startup-only
			// flag in mainwindow.c, unrelated to the View window's
			// actual current shown/hidden state)

/* Persisted (see mainwindow.c's ini_int[]), user-toggleable visibility for
 * the two groups above - independent of the 4 main toolbars' own
 * visibility, so each can be shown/hidden on its own to save space. */
int show_flip_rotate = TRUE, show_channel_buttons = TRUE, show_channel_buttons_sm = FALSE, show_anim_buttons = TRUE,
	chan_btn_never = FALSE;	/* Buttons kept out of the toolbar: Selection, Hide Image */
/* The painting tools and the gradient: what the user chose (View menu, saved),
 * and what is shown now (the docked Animation editor hides them, unless the
 * user brings them back by hand) */
int show_paint_tools = TRUE;
int tools_sync;					// Menu checks set by the program, not by the user
void **tools_chk[1];				// Their View menu checks
int tools_menu[1] = { TRUE };		// What the checks show (not the choice itself)
static int tb_paint_vis = TRUE;
static int tb_auto_paint;		// Hidden by the docked editor

/* Raw XPM data for the three channel icons, for building a fresh GtkImage
 * to swap onto the channel-value row's icon (create_settings_box() above)
 * - XPM_ICON()/DEF_XPM_ICON() only expose the name-wrapped xpm_icon_desc
 * struct (opaque here), not this array directly, so these are declared
 * separately (the underlying array itself is still a plain, non-static
 * global, populated by the same #include in icons.c that
 * DEF_XPM_ICON(alpha/selection/mask) uses). */
extern char *xpm_alpha_xpm[], *xpm_selection_xpm[], *xpm_mask_xpm[];
extern char *xpm_pattern_xpm[];
extern char *xpm_size_xpm[], *xpm_flow_xpm[], *xpm_opac_xpm[], *xpm_tolerance_xpm[];
extern char *xpm_curve_xpm[], *xpm_fx_gauss_xpm[];
extern char *xpm_mode_cont_xpm[], *xpm_mode_opac_xpm[], *xpm_mode_tint_xpm[],
	*xpm_mode_tint2_xpm[];

/* Thickness of the frame round the active paint mode (colour, pattern, gradient) */
#define MODE_FRAME 3

static unsigned char col_prev[GP_WIDTH * GP_HEIGHT * 3];	/* Colour A band */
static unsigned char pat_prev[GP_WIDTH * GP_HEIGHT * 3];	/* Pattern band */
static unsigned char bld_prev[GP_WIDTH * GP_HEIGHT * 3];	/* Blend mode band */
static void **pat_view, **bld_view;
					// RGB colours, tool, pattern preview

static unsigned char grad_prev[GP_WIDTH * GP_HEIGHT * 3]; // gradient strip

/* Left button: gradient mode on / off. Right button: its settings */
static int click_gradstrip(void *dt, void **wdata, int what, void **where,
	mouse_ext *mouse)
{
	if (!mem_img[CHN_IMAGE]) return (FALSE);
	if (mouse->button == 3) gradient_setup(0);
	else mode_change(SETB_GRAD, !mem_gradient);
	return (FALSE);
}

void pattern_generator_open(void);
static void pattern_mode_toggle(void);

/* The settings of the gradient, pattern and blend modes start from a "pure"
 * mode: the general opacity goes back to the maximum */
void mode_pure_opacity(void)
{
	if (script_cmds || IS_INDEXED || (tool_opacity == 255)) return;
	pressed_opacity(255);
	status_message(_("Opacity reset to 255"));
}
void patterns_all_off(void);
void blend_settings(void);

/* The four bands of the palette bar: colour, pattern, gradient, blend mode.
 * Left click: the mode on (or on / off). Right click: its settings */
static void palette_bands_update(void);
static void ts_update_blend(void);

/* Colour mode: no pattern, no gradient, no blend */
void colour_mode_set(void)
{
	patterns_all_off();
	mode_change(SETB_GRAD, FALSE);
	mode_change(SETB_FILT, FALSE);
	palette_bands_update();
}

static int click_colours(void *dt, void **wdata, int what, void **where,
	mouse_ext *mouse)
{
	if (!mem_img[CHN_IMAGE]) return (FALSE);
	if (mouse->button == 3) colour_selector(COLSEL_EDIT_AB);
	else colour_mode_set();
	return (FALSE);
}

static int click_patstrip(void *dt, void **wdata, int what, void **where,
	mouse_ext *mouse)
{
	if (!mem_img[CHN_IMAGE]) return (FALSE);
	if (mouse->button == 3) pattern_generator_open();
	else pattern_mode_toggle();
	return (FALSE);
}

static int click_blendstrip(void *dt, void **wdata, int what, void **where,
	mouse_ext *mouse)
{
	if (!mem_img[CHN_IMAGE]) return (FALSE);
	if (mouse->button == 3) blend_settings();
	else mode_change(SETB_FILT, !mem_blend);
	return (FALSE);
}

void toolbar_zoom_update()	// Update the zoom combos to reflect current zoom
{
	char txt[16];

	if (toolbar_zoom_main) cmd_set(toolbar_zoom_main, (int)(can_zoom * 100));
	if (toolbar_zoom_view) cmd_set(toolbar_zoom_view, (int)(vw_zoom * 100));
	if (status_zoom_label)
	{
		sprintf(txt, "%d%%", (int)(can_zoom * 100));
		cmd_setv(status_zoom_label, txt, LABEL_VALUE);
	}
	if (status_vwzoom_label)
	{
		cmd_showhide(status_vwzoom_label, view_showing);
		if (view_showing)
		{
			sprintf(txt, _("View: %d%%"), (int)(vw_zoom * 100));
			cmd_setv(status_vwzoom_label, txt, LABEL_VALUE);
		}
	}
}

static void toolbar_zoom_change(void *dt, void **wdata, int what, void **where)
{
	int *cause = cmd_read(where, dt);
	float new = *cause < 100 ? 1.0 / (100 / *cause) : *cause / 100.0;

	if (cause == &v_zoom_main)
	{
		int z = cursor_zoom;
		cursor_zoom = FALSE; // !!! Cursor in dropdown - don't zoom on it
		align_size(new);
		cursor_zoom = z;
	}
	else vw_align_size(new);
}

static void **settings_buttons[TOTAL_SETTINGS];
static int v_settings[TOTAL_SETTINGS];
static int *vars_settings[TOTAL_SETTINGS] = {
	&mem_continuous, &mem_undo_opacity,
	&tint_mode[0], &tint_mode[1],
	&mem_cselect, &mem_blend,
	&mem_unmask, &mem_gradient
};

void patterns_all_off(void);
void ts_update_gradient();

void mode_change(int setting, int state)
{
	if (!*(int *)cmd_read(settings_buttons[setting], NULL) != !state)
		cmd_set(settings_buttons[setting], state); // Toggle the button

	if (!state == !*vars_settings[setting]) return; // No change, or changed already
	*(vars_settings[setting]) = state;
	/* Colours, patterns, gradient and blend modes exclude one another */
	if ((setting == SETB_GRAD) && state)
	{
		patterns_all_off();
		if (mem_blend) mode_change(SETB_FILT, FALSE);
	}
	if ((setting == SETB_FILT) && state)
	{
		patterns_all_off();
		if (mem_gradient) mode_change(SETB_GRAD, FALSE);
	}
	if ((setting == SETB_CSEL) && mem_cselect && !csel_data)
	{
		csel_init();
		mem_cselect = !!csel_data;
	}
	update_stuff(setting == SETB_GRAD ? UPD_GMODE : UPD_MODE);
	if (setting == SETB_GRAD) ts_update_gradient(); // Strip of the palette bar
	else if (setting == SETB_FILT) palette_bands_update();
	if (setting == SETB_GRAD) text_paste_refresh(); // The text being pasted
}

/* Same cell for every icon of the tool windows: 16x16 ones centred in
 * 20x20, 22x22 ones scaled down (as for the toolbars, see vcode.c) */
#define ICON_CELL 20
static GtkWidget *icon20(char **xpm)
{
	GdkPixbuf *pb = gdk_pixbuf_new_from_xpm_data((const char **)xpm);
	GdkPixbuf *sm = NULL, *res;
	GtkWidget *img;
	int w, h;

	if (!pb) return (gtk_image_new());
	w = gdk_pixbuf_get_width(pb);
	h = gdk_pixbuf_get_height(pb);
	if ((w != ICON_CELL) || (h != ICON_CELL))
	{
		if ((w > ICON_CELL) || (h > ICON_CELL))
		{
			sm = gdk_pixbuf_scale_simple(pb, ICON_CELL, ICON_CELL,
				GDK_INTERP_HYPER);
			if (sm) w = h = ICON_CELL;
		}
		res = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, ICON_CELL,
			ICON_CELL);
		if (res)
		{
			gdk_pixbuf_fill(res, 0);
			gdk_pixbuf_copy_area(sm ? sm : pb, 0, 0, w, h, res,
				(ICON_CELL - w) / 2, (ICON_CELL - h) / 2);
			g_object_unref(pb);
			pb = res;
		}
		if (sm) g_object_unref(sm);
	}
	img = gtk_image_new_from_pixbuf(pb);
	g_object_unref(pb);
	return (img);
}

/* ---- Size / Flow / Opacity rows, at the top of every tool's right-click
 * window (the former "tool options" tab of the Layers window is gone).
 * Sliders bound straight to the globals: nothing changes unless OK. */
static void **tp_ic[3]; // Icon buttons: size, flow, opacity
static void **tp_sl_o;	// The opacity slider
static void **ft_ic; // Flood fill tolerance icon

static void tp_noop(void *dt, void **wdata, int what, void **where)
{
}

/* Pattern rows (A, and B when "Separate patterns for A & B" is on) for the
 * tool windows: a button showing the current pattern in colours A and B,
 * which opens the pattern chooser. The pattern is the global one (the same
 * as with F2), so it is not subject to Apply / Cancel. */
static void **pt_ic[2], **pt_b[2];
static void pt_click_gen(void *dt, void **wdata, int what, void **where);
static void pt_icons(void);
extern void choose_pattern_B(void);		// otherwindow.c
extern void (*pat_chosen_hook)(void);

/* Colour A and B swatches: a click opens the Colour Editor on that colour.
 * Like the patterns, the colours are global: not subject to Apply / Cancel */
static void **pc_b[2];
static void pc_click_a(void *dt, void **wdata, int what, void **where);
static void pc_click_b(void *dt, void **wdata, int what, void **where);
static void pc_icons(void);
extern void colour_selector_ab(int which);	// otherwindow.c

#define PC_A REFv(pc_b[0]), BUTTON(" ", pc_click_a)
#define PC_B REFv(pc_b[1]), BUTTON(" ", pc_click_b)

/* Colours alone (gradient), then the same with the patterns */
#define PC_LINE HBOX, PC_A, PC_B, WDONE



#define TP_SIZE(Y) REFv(tp_ic[0]), TLBUTTON(_("Tool size"), tp_noop, 0, Y), \
	TLSPINSLIDEvs(tool_size, 1, 255, 1, Y)
#define TP_OPAC(Y) REFv(tp_ic[2]), TLBUTTON(_("Tool opacity"), tp_noop, 0, Y), \
	REFv(tp_sl_o), TLSPINSLIDEvs(tool_opacity, 0, 255, 1, Y)

static void tp_icon(void **btn, char **xpm, char *tip)
{
	if (!btn || !btn[0]) return;
	gtk_button_set_image(GTK_BUTTON(btn[0]),
		icon20(xpm));
	gtk_button_set_label(GTK_BUTTON(btn[0]), "");
	gtk_button_set_relief(GTK_BUTTON(btn[0]), GTK_RELIEF_NONE);
	gtk_widget_set_tooltip_text(GTK_WIDGET(btn[0]), tip);
}

static void tp_icons()
{
	tp_icon(tp_ic[0], xpm_size_xpm, gettext("Tool size"));
	tp_icon(tp_ic[1], xpm_flow_xpm, gettext("Tool flow"));
	tp_icon(tp_ic[2], xpm_opac_xpm, gettext("Tool opacity"));
	/* No partial opacity in an indexed image; only the smudge tool has some */
	if (IS_INDEXED && (tool_type != TOOL_SMUDGE))
	{
		if (tp_ic[2]) cmd_sensitive(tp_ic[2], FALSE);
		if (tp_sl_o) cmd_sensitive(tp_sl_o, FALSE);
	}
}

/* The four painting modes (Continuous, Opacity, Tint, Tint+-) as toggle
 * icons in the same windows: A = all four, B = without Continuous, C =
 * Continuous only. Applied through mode_change() once the window is
 * validated, so the toolbar buttons follow. Index = SETB_CONT..SETB_TSUB. */
static int tm_v[4];
static void **tm_b[4];

#define TM_BTN(I) REFv(tm_b[I]), UTOGGLEv(" ", tm_v[I], tp_noop)
#define TM_A EQBOX, TM_BTN(0), TM_BTN(1), TM_BTN(2), TM_BTN(3), WDONE

/* Tool windows: the Colour Editor icon (colours A and B) comes first in the
 * row of the mode buttons, which saves the line of the colour swatches */
static void **tm_ce;
static void tm_coledit(void *dt, void **wdata, int what, void **where);
#define TM_CE REFv(tm_ce), BUTTON(" ", tm_coledit)
#define TM_AC EQBOX, TM_CE, TM_BTN(0), TM_BTN(1), TM_BTN(2), TM_BTN(3), WDONE
#define TM_BC EQBOX, TM_CE, TM_BTN(1), TM_BTN(2), TM_BTN(3), WDONE
#define TM_EC EQBOX, TM_CE, WDONE
#define TM_B EQBOX, TM_BTN(1), TM_BTN(2), TM_BTN(3), WDONE
#define TM_C EQBOX, TM_BTN(0), WDONE

static void tm_init()
{
	int i;

	memset(tm_b, 0, sizeof(tm_b));
	tm_ce = NULL;
	for (i = 0; i < 4; i++) tm_v[i] = !!*vars_settings[i];
}

static void tm_apply()
{
	int i;

	for (i = 0; i < 4; i++) mode_change(i, !!tm_v[i]);
}

static void tm_icons()
{
	static char **xpm[4] = { xpm_mode_cont_xpm, xpm_mode_opac_xpm,
		xpm_mode_tint_xpm, xpm_mode_tint2_xpm };
	char *tip[4] = { gettext("Continuous Mode"), gettext("Opacity Mode"),
		gettext("Tint Mode"), gettext("Tint +-") };
	int i;

	for (i = 0; i < 4; i++)
	{
		if (!tm_b[i] || !tm_b[i][0]) continue;
		/* Show the current state (not left to the creation code) */
		cmd_set(tm_b[i], tm_v[i]);
		gtk_button_set_image(GTK_BUTTON(tm_b[i][0]),
			icon20(xpm[i]));
		gtk_button_set_label(GTK_BUTTON(tm_b[i][0]), "");
		gtk_widget_set_tooltip_text(GTK_WIDGET(tm_b[i][0]), tip[i]);
	}
}

/* What to do once the values were read back */
static void tp_apply()
{
	tm_apply();
	update_stuff(UPD_BRUSH);
	toolbar_update_settings();
}

typedef struct {
	filterwindow_dd fw;
	int fstep;
} flood_dd;

static int set_flood(flood_dd *dt, void **wdata)
{
	run_query(wdata);
	flood_step = dt->fstep;
	tp_apply();
	return TRUE;
}

static void *toolwindow_code[] = {
	UNLESSbt("centerSettings"), WPMOUSE, GOTO(filterwindow_code) };

#define WBbase flood_dd
static void *flood_code[] = {
	TABLE2(2),
	TP_OPAC(0),
	REFv(ft_ic), TLBUTTON(_("Tolerance"), tp_noop, 0, 1),
	TLSPINSLIDEx(fstep, 0, 200, 1, 1),
	WDONE,
	TM_BC,
	HSEP,
	VBOXPS,
	CHECKv(_("RGB Cube"), flood_cube),
	CHECKv(_("By image channel"), flood_img),
	CHECKv(_("Progressive tolerance"), flood_slide),
	WDONE, RET
};
#undef WBbase

void flood_settings() /* Flood fill step */
{
	flood_dd tdata = {
		{ _("Fill settings"), flood_code, FW_FN(set_flood) },
		rint(flood_step) };
	memset(tp_ic, 0, sizeof(tp_ic));
	tp_sl_o = NULL;
	memset(pt_ic, 0, sizeof(pt_ic));
	memset(pt_b, 0, sizeof(pt_b));
	memset(pc_b, 0, sizeof(pc_b));
	ft_ic = NULL;
	tm_init();
	run_create_(toolwindow_code, &tdata, sizeof(tdata), script_cmds);
	tp_icons();
	tp_icon(ft_ic, xpm_tolerance_xpm, gettext("Tolerance"));
	tm_icons();
	pt_icons();
}

static int set_settings(filterwindow_dd *dt, void **wdata)
{
	run_query(wdata);
	return TRUE;
}

static int set_settings_tp(filterwindow_dd *dt, void **wdata)
{
	run_query(wdata);
	tp_apply();
	return TRUE;
}

#define WBbase filterwindow_dd
static void *smudge_code[] = {
	TABLE2(2),
	TP_SIZE(0),
	TP_OPAC(1),
	WDONE,
	TM_C,
	HSEP,
	CHECKv(_("Respect opacity mode"), smudge_mode), RET };
#undef WBbase

void smudge_settings() /* Smudge opacity mode */
{
	static filterwindow_dd tdata = {
		_("Smudge settings"), smudge_code, FW_FN(set_settings_tp) };
	memset(tp_ic, 0, sizeof(tp_ic));
	tp_sl_o = NULL;
	tm_init();
	run_create_(toolwindow_code, &tdata, sizeof(tdata), script_cmds);
	tp_icons();
	tm_icons();
}

/* Quick editor for the 0-255 value of the Alpha / Selection / Mask channel
 * (the "Channel Value" slider of the Settings tab), opened by right-click
 * on that channel's "Edit" button. Only for a channel which exists and
 * is the one currently edited. Closing the window, by whatever means,
 * validates the value shown. */
typedef struct {
	char *wname;
	int v;
	int chan;
	void **icon;
	char title[128];
} chanval_dd;

static void chanval_noop(chanval_dd *dt, void **wdata, int what, void **where)
{
}

static void chanval_evt(chanval_dd *dt, void **wdata, int what, void **where)
{
	int n = dt->chan;

	run_query(wdata);
	if (mem_img[n] && (dt->v != channel_col_A[n]))
	{
		channel_col_A[n] = dt->v;
		update_stuff(UPD_CAB);
	}
	run_destroy(wdata);
}

#define WBbase chanval_dd
static void *chanval_code[] = {
	WINDOWpm(wname), // modal
	DEFW(240),
	TABLE2(1),
	REF(icon), TLBUTTON(_("Channel Value"), chanval_noop, 0, 0),
	TLSPINSLIDEx(v, 0, 255, 1, 0),
	WDONE,
	HSEP,
	EQBOX,
	CANCELBTN(_("Close"), chanval_evt),
	WSHOW
};
#undef WBbase

static void *chanval_win_code[] = {
	UNLESSbt("centerSettings"), WPMOUSE, GOTO(chanval_code) };

void channel_value_settings(int chan)
{
	chanval_dd tdata, *dt;
	char **xpm;
	void **wdata;

	if ((chan < CHN_ALPHA) || (chan > CHN_MASK)) return;
	if ((chan != mem_channel) || !mem_img[chan]) return;

	memset(&tdata, 0, sizeof(tdata));
	snprintf(tdata.title, sizeof(tdata.title), "%s - %s",
		gettext("Channel Value"), channames[chan]);
	tdata.wname = tdata.title;
	tdata.v = channel_col_A[chan];
	tdata.chan = chan;
	wdata = run_create_(chanval_win_code, &tdata, sizeof(tdata), script_cmds);
	if (!wdata) return;

	// Same small icon as in the Settings tab's "Channel Value" row
	xpm = chan == CHN_ALPHA ? xpm_alpha_xpm :
		chan == CHN_SEL ? xpm_selection_xpm : xpm_mask_xpm;
	dt = GET_DDATA(wdata);
	if (dt->icon && dt->icon[0])
	{
		gtk_button_set_image(GTK_BUTTON(dt->icon[0]),
			gtk_image_new_from_pixbuf(gdk_pixbuf_new_from_xpm_data(
			(const char **)xpm)));
		gtk_button_set_label(GTK_BUTTON(dt->icon[0]), "");
		gtk_button_set_relief(GTK_BUTTON(dt->icon[0]), GTK_RELIEF_NONE);
	}
}

/* Quick editor for the tool Opacity (the very same value as the "Opacity"
 * slider of the Settings window, which stays there for all the other
 * tools), opened by right-click on the "Gradient Mode" button: in gradient
 * mode this value sets the opacity of the gradient painting. Only when
 * gradient mode is on and the image is not indexed. Closing the window,
 * by whatever means, validates the value shown. */
typedef struct {
	char *wname;
	int v;
	void **icon;
} toolopac_dd;

static void toolopac_noop(toolopac_dd *dt, void **wdata, int what, void **where)
{
}

static void toolopac_evt(toolopac_dd *dt, void **wdata, int what, void **where)
{
	int v;

	run_query(wdata);
	v = dt->v;
	run_destroy(wdata);
	// After closing: this refreshes the Settings window, and the gradient
	if (v != tool_opacity) pressed_opacity(v);
}

#define WBbase toolopac_dd
static void *toolopac_code[] = {
	WINDOWpm(wname), // modal
	DEFW(240),
	TABLE2(1),
	REF(icon), TLBUTTON(_("Tool opacity"), toolopac_noop, 0, 0),
	TLSPINSLIDEx(v, 1, 255, 1, 0),
	WDONE,
	PC_LINE,	// The gradient goes from colour A to colour B
	HSEP,
	EQBOX,
	CANCELBTN(_("Close"), toolopac_evt),
	WSHOW
};
#undef WBbase

static void *toolopac_win_code[] = {
	UNLESSbt("centerSettings"), WPMOUSE, GOTO(toolopac_code) };

void tool_opacity_settings()
{
	toolopac_dd tdata, *dt;
	void **wdata;

	if (!mem_gradient || IS_INDEXED) return;

	memset(&tdata, 0, sizeof(tdata));
	tdata.wname = gettext("Tool opacity");
	tdata.v = tool_opacity;
	memset(pc_b, 0, sizeof(pc_b));
	wdata = run_create_(toolopac_win_code, &tdata, sizeof(tdata), script_cmds);
	if (!wdata) return;

	pc_icons();
	// Same small icon as the Opacity row of the Settings window
	dt = GET_DDATA(wdata);
	if (dt->icon && dt->icon[0])
	{
		gtk_button_set_image(GTK_BUTTON(dt->icon[0]),
			gtk_image_new_from_pixbuf(gdk_pixbuf_new_from_xpm_data(
			(const char **)xpm_opac_xpm)));
		gtk_button_set_label(GTK_BUTTON(dt->icon[0]), "");
		gtk_button_set_relief(GTK_BUTTON(dt->icon[0]), GTK_RELIEF_NONE);
	}
}

/* Brush shape icons of the Size window (20x20) */
static char *xpm_brush_square_xpm[] = {
"20 20 5 1",
" 	c None",
"*	c #020202",
"o	c #446B8C",
"O	c #4F89BA",
"+	c #71A5D0",
"                    ",
"                    ",
"                    ",
"                    ",
"    ************    ",
"    *OOOOOOOOOO*    ",
"    *OOOOOOOOOO*    ",
"    *OOOOOOOOOO*    ",
"    *OOOOOOOOOO*    ",
"    *OOOOOOOOOO*    ",
"    *OOOOOOOOOO*    ",
"    *OOOOOOOOOO*    ",
"    *OOOOOOOOOO*    ",
"    *OOOOOOOOOO*    ",
"    *OOOOOOOOOO*    ",
"    ************    ",
"                    ",
"                    ",
"                    ",
"                    "
};
static char *xpm_brush_round_xpm[] = {
"20 20 5 1",
" 	c None",
"*	c #020202",
"o	c #446B8C",
"O	c #4F89BA",
"+	c #71A5D0",
"                    ",
"                    ",
"                    ",
"       ******       ",
"     **+OOOOO**     ",
"    *+OOOOOOOOO*    ",
"    *OOOOOOOOOO*    ",
"   *+OOOOOOOOOOO*   ",
"   *OOOOOOOOOOOO*   ",
"   *OOOOOOOOOOOO*   ",
"   *OOOOOOOOOOOO*   ",
"   *OOOOOOOOOOOO*   ",
"   *OOOOOOOOOOOO*   ",
"    *OOOOOOOOOO*    ",
"    *OOOOOOOOOO*    ",
"     **OOOOOO**     ",
"       ******       ",
"                    ",
"                    ",
"                    "
};
static char *xpm_brush_spray_xpm[] = {
"20 20 5 1",
" 	c None",
"*	c #020202",
"o	c #446B8C",
"O	c #4F89BA",
"+	c #71A5D0",
"                    ",
"                    ",
"                    ",
"        +o          ",
"        o*  +o      ",
"            o*      ",
"     +o             ",
"     o*   +o        ",
"          o*  +o    ",
"        +o    o*    ",
"   +o   o*          ",
"   o*  +o   +o      ",
"       o*   o*      ",
"                    ",
"     +o  +o  +o     ",
"     o*  o*  o*     ",
"                    ",
"                    ",
"                    ",
"                    "
};
static char *xpm_brush_slash_xpm[] = {
"20 20 5 1",
" 	c None",
"*	c #020202",
"o	c #446B8C",
"O	c #4F89BA",
"+	c #71A5D0",
"                    ",
"                    ",
"               ***  ",
"              *+O*  ",
"             *+OO*  ",
"            *+OO*   ",
"           *+OO*    ",
"          *+OO*     ",
"         *+OO*      ",
"        *+OO*       ",
"       *+OO*        ",
"      *+OO*         ",
"     *+OO*          ",
"    *+OO*           ",
"   *+OO*            ",
"  *+OO*             ",
"  *OO*              ",
"  ***               ",
"                    ",
"                    "
};

static char *xpm_brush_horiz_xpm[] = {
"20 20 5 1",
" 	c None",
"*	c #020202",
"o	c #446B8C",
"O	c #4F89BA",
"+	c #71A5D0",
"                    ",
"                    ",
"                    ",
"                    ",
"                    ",
"                    ",
"                    ",
"  ****************  ",
"  *++++++++++++++*  ",
"  *OOOOOOOOOOOOOO*  ",
"  *OOOOOOOOOOOOOO*  ",
"  *OOOOOOOOOOOOOO*  ",
"  ****************  ",
"                    ",
"                    ",
"                    ",
"                    ",
"                    ",
"                    ",
"                    "
};
static char *xpm_brush_vert_xpm[] = {
"20 20 5 1",
" 	c None",
"*	c #020202",
"o	c #446B8C",
"O	c #4F89BA",
"+	c #71A5D0",
"                    ",
"                    ",
"       ******       ",
"       *+OOO*       ",
"       *+OOO*       ",
"       *+OOO*       ",
"       *+OOO*       ",
"       *+OOO*       ",
"       *+OOO*       ",
"       *+OOO*       ",
"       *+OOO*       ",
"       *+OOO*       ",
"       *+OOO*       ",
"       *+OOO*       ",
"       *+OOO*       ",
"       *+OOO*       ",
"       *+OOO*       ",
"       ******       ",
"                    ",
"                    "
};
static char *xpm_brush_backslash_xpm[] = {
"20 20 5 1",
" 	c None",
"*	c #020202",
"o	c #446B8C",
"O	c #4F89BA",
"+	c #71A5D0",
"                    ",
"                    ",
"  ***               ",
"  *O+*              ",
"  *OO+*             ",
"   *OO+*            ",
"    *OO+*           ",
"     *OO+*          ",
"      *OO+*         ",
"       *OO+*        ",
"        *OO+*       ",
"         *OO+*      ",
"          *OO+*     ",
"           *OO+*    ",
"            *OO+*   ",
"             *OO+*  ",
"              *OO*  ",
"               ***  ",
"                    ",
"                    "
};

/* Quick editor for Size / Flow / Opacity (the very same values as the
 * former "tool options" tab), opened by right-click on the Paint, Shuffle
 * and Straight Line buttons. Paint also gets, under the sliders, 4 of the
 * 9 brush shapes of the brush chooser: square, round, spray (the densest
 * one) and the "/" hatching. Closing the window, by whatever means,
 * applies what it shows (Apply / Cancel, like the other tool windows).
 * kind: 0 = Paint, 1 = Straight Line, 2 = Shuffle, 3 = ellipse / rectangle
 * outline (size + opacity), 4 = filled ellipse / rectangle (opacity only) */
typedef struct {
	char *wname;
	int v, flow, opac, curve, kind, soft, rad, ell;
	void **icon, **icon_f, **icon_o, **sl_o, **icon_c, **sl_c, **icon_s, **sl_s, **sl_f, **icon_r, **sl_r;
	int sq, ci, sp, sl;		// Shape buttons
	void **b_sq, **b_ci, **b_sp, **b_sl;
	int shape, busy;
	int hatch;			// Hatching type shown on the 4th button
	GtkWidget *hmenu;		// Right-click palette of hatchings
} toolsize_dd;

static void toolsize_noop(toolsize_dd *dt, void **wdata, int what, void **where)
{
}

/* The 4 shape buttons act as radio buttons */
static void toolsize_shape(toolsize_dd *dt, void **wdata, int what, void **where)
{
	const int types[4] = { TOOL_SQUARE, TOOL_CIRCLE, TOOL_SPRAY, dt->hatch };
	void **btn[4] = { dt->b_sq, dt->b_ci, dt->b_sp, dt->b_sl };
	void *var;
	int i, n = -1;

	if (dt->busy) return;
	var = cmd_read(where, dt);
	if (var == &dt->sq) n = 0;
	else if (var == &dt->ci) n = 1;
	else if (var == &dt->sp) n = 2;
	else if (var == &dt->sl) n = 3;
	if (n < 0) return;

	dt->busy = TRUE;
	for (i = 0; i < 4; i++) cmd_set(btn[i], i == n);
	dt->busy = FALSE;
	dt->shape = types[n];
	/* The softness only exists for the round brush */
	if (dt->icon_s) cmd_sensitive(dt->icon_s, (n == 1) && !IS_INDEXED);
	if (dt->sl_s) cmd_sensitive(dt->sl_s, (n == 1) && !IS_INDEXED);
	/* The flow is the number of dots of the spray brush */
	if (dt->icon_f) cmd_sensitive(dt->icon_f, n == 2);
	if (dt->sl_f) cmd_sensitive(dt->sl_f, n == 2);
}

static void toolsize_evt(toolsize_dd *dt, void **wdata, int what, void **where)
{
	int v, flow, opac, shape, tool_follows, curve, kind, soft, rad, ell;

	run_query(wdata);
	soft = dt->soft;
	rad = dt->rad;
	ell = dt->ell;
	v = dt->v;
	flow = dt->flow;
	opac = dt->opac;
	curve = dt->curve;
	kind = dt->kind;
	shape = dt->shape;
	run_destroy(wdata);

	tm_apply();
	tool_size = v;
	tool_flow = flow;
	tool_opacity = IS_INDEXED ? 255 : opac;
	if (kind == 0) tool_soft = bounded(soft, 0, 100);
	if (kind == 1) line_soft = bounded(soft, 0, 100);
	if (kind == 3) outline_soft = bounded(soft, 0, 100);
	if (kind == 4) fill_soft = bounded(soft, 0, 100);
	if ((kind >= 3) && !ell) rect_radius = bounded(rad, 0, 500);
	if (kind == 1) /* The line: the curve is on if its tension is not 0 */
	{
		if (curve > 0) cs_tension_pct = curve;
		if ((curve > 0) != !!line_curve)
		{
			line_curve = curve > 0;
			stop_line(); // Drop points of the other mode
		}
	}
	if (shape != brush_type)
	{
		/* A brush tool is in use: it has to follow the new shape */
		tool_follows = tool_type <= TOOL_SPRAY;
		brush_type = shape;
		/* Same density as the strongest presets of the brush chooser */
		if (shape == TOOL_SPRAY) tool_flow = bounded(tool_size * 3 / 2, 1, 255);
		if (tool_follows) change_to_tool(TTB_PAINT);
	}
	update_stuff(UPD_BRUSH);
	toolbar_update_settings();
}

#define WBbase toolsize_dd
static void *toolsize_code[] = {
	WINDOWpm(wname), // modal
	DEFW(240),
	TABLE2(4),
	REF(icon), TLBUTTON(_("Tool size"), toolsize_noop, 0, 0),
	TLSPINSLIDEx(v, 1, 255, 1, 0),
	REF(icon_f), TLBUTTON(_("Tool flow"), toolsize_noop, 0, 1),
	REF(sl_f), TLSPINSLIDEx(flow, 1, 255, 1, 1),
	REF(icon_o), TLBUTTON(_("Tool opacity"), toolsize_noop, 0, 2),
	REF(sl_o), TLSPINSLIDEx(opac, 0, 255, 1, 2),
	REF(icon_s), TLBUTTON(_("Brush softness"), toolsize_noop, 0, 3),
	REF(sl_s), TLSPINSLIDEx(soft, 0, 100, 1, 3),
	WDONE,
	TM_AC,
	EQBOX,
	REF(b_sq), TOGGLE(" ", sq, toolsize_shape),
	REF(b_ci), TOGGLE(" ", ci, toolsize_shape),
	REF(b_sp), TOGGLE(" ", sp, toolsize_shape),
	REF(b_sl), TOGGLE(" ", sl, toolsize_shape),
	WDONE,
	HSEP,
	OKBOX(_("Apply"), toolsize_evt, _("Cancel"), NULL),
	WSHOW
};
#undef WBbase

static void *toolsize_win_code[] = {
	UNLESSbt("centerSettings"), WPMOUSE, GOTO(toolsize_code) };

/* Straight Line and Shuffle: no brush shapes for them */
#define WBbase toolsize_dd
static void *toolsize_line_code[] = {
	WINDOWpm(wname), // modal
	DEFW(240),
	TABLE2(5),
	REF(icon), TLBUTTON(_("Tool size"), toolsize_noop, 0, 0),
	TLSPINSLIDEx(v, 1, 255, 1, 0),
	REF(icon_f), TLBUTTON(_("Tool flow"), toolsize_noop, 0, 1),
	TLSPINSLIDEx(flow, 1, 255, 1, 1),
	REF(icon_c), TLBUTTON(_("Curve"), toolsize_noop, 0, 2),
	REF(sl_c), TLSPINSLIDEx(curve, 0, 100, 1, 2),
	REF(icon_o), TLBUTTON(_("Tool opacity"), toolsize_noop, 0, 3),
	REF(sl_o), TLSPINSLIDEx(opac, 0, 255, 1, 3),
	REF(icon_s), TLBUTTON(_("Brush softness"), toolsize_noop, 0, 4),
	REF(sl_s), TLSPINSLIDEx(soft, 0, 100, 1, 4),
	WDONE,
	TM_BC,
	HSEP,
	OKBOX(_("Apply"), toolsize_evt, _("Cancel"), NULL),
	WSHOW
};
#undef WBbase

static void *toolsize_line_win_code[] = {
	UNLESSbt("centerSettings"), WPMOUSE, GOTO(toolsize_line_code) };

/* Ellipse / rectangle outline: size and opacity only */
#define WBbase toolsize_dd
static void *toolsize_so_code[] = {
	WINDOWpm(wname), // modal
	DEFW(240),
	TABLE2(4),
	REF(icon), TLBUTTON(_("Tool size"), toolsize_noop, 0, 0),
	TLSPINSLIDEx(v, 1, 255, 1, 0),
	REF(icon_o), TLBUTTON(_("Tool opacity"), toolsize_noop, 0, 1),
	REF(sl_o), TLSPINSLIDEx(opac, 0, 255, 1, 1),
	REF(icon_s), TLBUTTON(_("Brush softness"), toolsize_noop, 0, 2),
	REF(sl_s), TLSPINSLIDEx(soft, 0, 100, 1, 2),
	REF(icon_r), TLBUTTON(_("Corner radius"), toolsize_noop, 0, 3),
	REF(sl_r), TLSPINSLIDEx(rad, 0, 500, 1, 3),
	WDONE,
	TM_EC,
	HSEP,
	OKBOX(_("Apply"), toolsize_evt, _("Cancel"), NULL),
	WSHOW
};

/* Filled ellipse / rectangle: opacity only */
static void *toolsize_o_code[] = {
	WINDOWpm(wname), // modal
	DEFW(240),
	TABLE2(3),
	REF(icon_o), TLBUTTON(_("Tool opacity"), toolsize_noop, 0, 0),
	REF(sl_o), TLSPINSLIDEx(opac, 0, 255, 1, 0),
	REF(icon_s), TLBUTTON(_("Brush softness"), toolsize_noop, 0, 1),
	REF(sl_s), TLSPINSLIDEx(soft, 0, 100, 1, 1),
	REF(icon_r), TLBUTTON(_("Corner radius"), toolsize_noop, 0, 2),
	REF(sl_r), TLSPINSLIDEx(rad, 0, 500, 1, 2),
	WDONE,
	TM_EC,
	HSEP,
	OKBOX(_("Apply"), toolsize_evt, _("Cancel"), NULL),
	WSHOW
};
#undef WBbase

static void *toolsize_so_win_code[] = {
	UNLESSbt("centerSettings"), WPMOUSE, GOTO(toolsize_so_code) };
static void *toolsize_o_win_code[] = {
	UNLESSbt("centerSettings"), WPMOUSE, GOTO(toolsize_o_code) };

/* Icon and tooltip for a shape button */
static void toolsize_shape_icon(void **btn, char **xpm, char *tip)
{
	if (!btn || !btn[0]) return;
	gtk_button_set_image(GTK_BUTTON(btn[0]),
		icon20(xpm));
	gtk_button_set_label(GTK_BUTTON(btn[0]), "");
	gtk_widget_set_tooltip_text(GTK_WIDGET(btn[0]), tip);
}

/* Corner radius of the rectangles: a rounded frame */
static void toolsize_row_icon(void **btn, char **xpm, char *tip)
{
	if (!btn || !btn[0]) return;
	gtk_button_set_image(GTK_BUTTON(btn[0]),
		icon20(xpm));
	gtk_button_set_label(GTK_BUTTON(btn[0]), "");
	gtk_button_set_relief(GTK_BUTTON(btn[0]), GTK_RELIEF_NONE);
	gtk_widget_set_tooltip_text(GTK_WIDGET(btn[0]), tip);
}

/* Hatching brushes: the 4th shape button shows one of 4 directions, the
 * others are chosen in a palette opened by right-click on that button */
static const struct { int type; char **xpm; const char *name; } hatch_tab[4] = {
	{ TOOL_SLASH, xpm_brush_slash_xpm, "Diagonal lines brush" },
	{ TOOL_BACKSLASH, xpm_brush_backslash_xpm, "Backward diagonal lines brush" },
	{ TOOL_HORIZONTAL, xpm_brush_horiz_xpm, "Horizontal lines brush" },
	{ TOOL_VERTICAL, xpm_brush_vert_xpm, "Vertical lines brush" } };
static int last_hatch = TOOL_SLASH; // Kept from one opening to the next

static int hatch_index(int type)
{
	int i;

	for (i = 0; i < 4; i++)
		if (hatch_tab[i].type == type) return (i);
	return (-1);
}

static void hatch_show(toolsize_dd *dt)
{
	char tip[256];
	int i = hatch_index(dt->hatch);

	if (i < 0) i = 0;
	snprintf(tip, sizeof(tip), "%s\n%s", gettext(hatch_tab[i].name),
		gettext("Right-click for other directions"));
	toolsize_shape_icon(dt->b_sl, hatch_tab[i].xpm, tip);
}

static void hatch_pick(GtkWidget *item, gpointer data)
{
	toolsize_dd *dt = data;
	int i = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(item), "hatch"));

	dt->hatch = last_hatch = hatch_tab[i].type;
	dt->shape = dt->hatch;
	hatch_show(dt);
	/* The 4th button becomes the selected one */
	dt->busy = TRUE;
	cmd_set(dt->b_sq, FALSE);
	cmd_set(dt->b_ci, FALSE);
	cmd_set(dt->b_sp, FALSE);
	cmd_set(dt->b_sl, TRUE);
	dt->busy = FALSE;
}

static gboolean hatch_press(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
	toolsize_dd *dt = data;

	if (ev->button != 3) return (FALSE);
	if (!dt->hmenu)
	{
		int i;

		/* Owned by the button: goes away with the window */
		dt->hmenu = gtk_menu_new();
		gtk_menu_attach_to_widget(GTK_MENU(dt->hmenu), w, NULL);
		for (i = 0; i < 4; i++)
		{
			GtkWidget *item = gtk_menu_item_new();

			gtk_container_add(GTK_CONTAINER(item),
				icon20(hatch_tab[i].xpm));
			gtk_widget_set_tooltip_text(item, gettext(hatch_tab[i].name));
			g_object_set_data(G_OBJECT(item), "hatch", GINT_TO_POINTER(i));
			g_signal_connect(item, "activate", G_CALLBACK(hatch_pick), dt);
			gtk_menu_shell_append(GTK_MENU_SHELL(dt->hmenu), item);
		}
		gtk_widget_show_all(dt->hmenu);
	}
	gtk_menu_popup_at_pointer(GTK_MENU(dt->hmenu), (GdkEvent *)ev);
	return (TRUE);
}

/* kind: see toolsize_dd; 8 is added for the ellipses (no corner radius) */
void tool_size_settings(int kind)
{
	toolsize_dd tdata, *dt;
	void **wdata;
	int ell = kind & 8;

	kind &= ~8;
	memset(&tdata, 0, sizeof(tdata));
	tdata.ell = ell;
	tdata.wname = gettext(kind == 1 ? "Straight Line" :
		kind == 2 ? "Shuffle" :
		kind == 3 ? (ell ? "Ellipse Outline" : "Outline Selection") :
		kind == 4 ? (ell ? "Filled Ellipse" : "Fill Selection") : "Paint");
	tdata.v = tool_size;
	tdata.flow = tool_flow;
	tdata.opac = tool_opacity;
	tdata.kind = kind;
	tdata.curve = line_curve ? cs_tension_pct : 0;
	tdata.rad = rect_radius;
	tdata.soft = kind == 1 ? line_soft : kind == 3 ? outline_soft : kind == 4 ? fill_soft : tool_soft;
	tdata.shape = brush_type;
	/* Only 4 of the 7 brush types have a button here: any other leaves
	 * all of them off, and stays as it is unless one is picked */
	tdata.sq = brush_type == TOOL_SQUARE;
	tdata.ci = brush_type == TOOL_CIRCLE;
	tdata.sp = brush_type == TOOL_SPRAY;
	if (hatch_index(brush_type) >= 0) last_hatch = brush_type;
	tdata.hatch = last_hatch;
	tdata.sl = hatch_index(brush_type) >= 0;
	memset(pt_ic, 0, sizeof(pt_ic));
	memset(pt_b, 0, sizeof(pt_b));
	memset(pc_b, 0, sizeof(pc_b));
	tm_init();
	wdata = run_create_(kind == 3 ? toolsize_so_win_code :
		kind == 4 ? toolsize_o_win_code :
		kind ? toolsize_line_win_code : toolsize_win_code,
		&tdata, sizeof(tdata), script_cmds);
	if (!wdata) return;

	dt = GET_DDATA(wdata);
	if (kind < 3) tm_icons();
	pt_icons();
	toolsize_row_icon(dt->icon, xpm_size_xpm, gettext("Tool size"));
	/* For the line, the flow only sets the size of the arrow heads */
	toolsize_row_icon(dt->icon_f, xpm_flow_xpm, kind == 1 ?
		gettext("Arrow head size") : gettext("Tool flow"));
	if (dt->icon_r) toolsize_row_icon(dt->icon_r, (char **)XPM_ICON(fx_distort)[1],
		gettext("Corner radius of rectangles, in pixels: 0 = square corners. Not used for ellipses"));
	if (ell) /* Nothing to round: no corner radius for ellipses */
	{
		if (dt->icon_r) cmd_showhide(dt->icon_r, FALSE);
		if (dt->sl_r) cmd_showhide(dt->sl_r, FALSE);
	}
	/* A polygon or lasso has no corners to round (the turned rectangle has) */
	if ((kind >= 3) && !ell && (tool_type == TOOL_POLYGON) && !rr_valid())
	{
		if (dt->icon_r) cmd_sensitive(dt->icon_r, FALSE);
		if (dt->sl_r) cmd_sensitive(dt->sl_r, FALSE);
	}
	if (dt->icon_c && (kind == 2)) // Shuffle has no curve: hide the row
	{
		cmd_showhide(dt->icon_c, FALSE);
		cmd_showhide(dt->sl_c, FALSE);
	}
	else if (dt->icon_c) toolsize_row_icon(dt->icon_c, xpm_curve_xpm, gettext("Curve: tension in %, 0 for a straight line"));
	toolsize_row_icon(dt->icon_o, xpm_opac_xpm, gettext("Tool opacity"));
	if (dt->icon_s) toolsize_row_icon(dt->icon_s, xpm_fx_gauss_xpm, kind >= 3 ?
		gettext("Softness of the edge of the shape: 0 = hard edge, as for pixel art. Not used with a gradient") :
		kind == 1 ? gettext("Softness of the edge of the line: 0 = hard edge, as for pixel art. Only for a size above 2, in an RGB image") :
		gettext("Softness of the round brush edge: 0 = hard edge, as for pixel art. Only available with the round brush"));
	/* No partial opacity, nor soft edges, in an indexed image */
	if (IS_INDEXED)
	{
		if (dt->icon_o) cmd_sensitive(dt->icon_o, FALSE);
		if (dt->sl_o) cmd_sensitive(dt->sl_o, FALSE);
		if (dt->icon_s) cmd_sensitive(dt->icon_s, FALSE);
		if (dt->sl_s) cmd_sensitive(dt->sl_s, FALSE);
	}
	/* The softness of the brush only exists for the round brush (the line is soft whatever the brush) */
	if ((kind == 0) && (brush_type != TOOL_CIRCLE))
	{
		if (dt->icon_s) cmd_sensitive(dt->icon_s, FALSE);
		if (dt->sl_s) cmd_sensitive(dt->sl_s, FALSE);
	}
	if (!kind && (brush_type != TOOL_SPRAY))
	{
		if (dt->icon_f) cmd_sensitive(dt->icon_f, FALSE);
		if (dt->sl_f) cmd_sensitive(dt->sl_f, FALSE);
	}
	if (kind) return; // Only Paint has the shapes
	/* Show the current shape explicitly (the creation code alone leaves
	 * the buttons off); busy keeps the callback from reacting */
	dt->busy = TRUE;
	cmd_set(dt->b_sq, dt->sq);
	cmd_set(dt->b_ci, dt->ci);
	cmd_set(dt->b_sp, dt->sp);
	cmd_set(dt->b_sl, dt->sl);
	dt->busy = FALSE;
	toolsize_shape_icon(dt->b_sq, xpm_brush_square_xpm, gettext("Square brush"));
	toolsize_shape_icon(dt->b_ci, xpm_brush_round_xpm, gettext("Round brush"));
	toolsize_shape_icon(dt->b_sp, xpm_brush_spray_xpm, gettext("Spray brush"));
	hatch_show(dt);
	g_signal_connect(dt->b_sl[0], "button-press-event",
		G_CALLBACK(hatch_press), dt);
}

/* Polygon selection settings: opened by right-click on its button */
typedef struct {
	char *wname;
	int smooth, tens, curve;
} polyset_dd;

static void polyset_evt(polyset_dd *dt, void **wdata, int what, void **where)
{
	int smooth, tens, curve;

	run_query(wdata);
	smooth = dt->smooth;
	tens = dt->tens;
	curve = dt->curve;
	run_destroy(wdata);

	poly_smooth_opt = smooth;
	cs_tension_pct = tens;
	(void)curve;
}

#define WBbase polyset_dd
static void *polyset_code[] = {
	WINDOWpm(wname), // modal
	DEFW(240),
	/* "Show the curve as outline" (curve) is hidden for now */
	TABLE2(2),
	TLCHECKl(_("Smooth outline"), smooth, 0, 0, 2),
	TLLABEL(_("Tension (%)"), 0, 1),
	TLSPINSLIDEx(tens, 1, 100, 1, 1),
	WDONE,
	HSEP,
	OKBOX(_("Apply"), polyset_evt, _("Cancel"), NULL),
	WSHOW
};
#undef WBbase

static void *polyset_win_code[] = {
	UNLESSbt("centerSettings"), WPMOUSE, GOTO(polyset_code) };

void poly_settings()
{
	polyset_dd tdata;
	void **wdata;

	memset(&tdata, 0, sizeof(tdata));
	tdata.wname = gettext("Polygon Selection");
	tdata.smooth = poly_smooth_opt;
	tdata.tens = cs_tension_pct;
	tdata.curve = 0;
	wdata = run_create_(polyset_win_code, &tdata, sizeof(tdata), script_cmds);
	(void)wdata;
}

void init_clone()
{
	if (clone_mode) // Aligned aka relative
	{
		clone_status = CLONE_REL;
		clone_dx = clone_dx0;
		clone_dy = clone_dy0;
		if (!(clone_dx0 | clone_dy0)) // Both 0 for default values
			clone_dx = -tool_size , clone_dy = tool_size;
	}
	else // Absolute
	{
		clone_status = CLONE_ABS;
		if (clone_x0 >= 0) clone_x = clone_x0; // -1 for no change
		if (clone_y0 >= 0) clone_y = clone_y0;
	}
}

static int set_clone(filterwindow_dd *dt, void **wdata)
{
	run_query(wdata);
	tp_apply();
	if (tool_type == TOOL_CLONE) init_clone();
	return (TRUE);
}

#define WBbase filterwindow_dd
static void *clone_code[] = {
	TABLE2(2),
	TP_SIZE(0),
	TP_OPAC(1),
	WDONE,
	TM_A,
	HSEP,
	TABLE(3, 3),
	BORDER(LABEL, 0),
	TLABEL(_("Position")), GROUPN,
	TLXSPINv(clone_x0, -1, MAX_WIDTH - 1, 1, 0), OPNAME("X"),
	TLXSPINv(clone_y0, -1, MAX_HEIGHT - 1, 2, 0), OPNAME("Y"),
	TLABEL(_("Offset")), GROUPN,
	TLXSPINv(clone_dx0, -MAX_WIDTH, MAX_WIDTH, 1, 1), OPNAME("X"),
	TLXSPINv(clone_dy0, -MAX_HEIGHT, MAX_HEIGHT, 2, 1), OPNAME("Y"),
	TLCHECKv(_("Aligned"), clone_mode, 0, 2),
	WDONE, RET };
#undef WBbase

void clone_settings()
{
	static filterwindow_dd tdata = {
		_("Clone settings"), clone_code, FW_FN(set_clone) };
	memset(tp_ic, 0, sizeof(tp_ic));
	tp_sl_o = NULL;
	tm_init();
	run_create_(toolwindow_code, &tdata, sizeof(tdata), script_cmds);
	tp_icons();
	tm_icons();
}

/* Like set_settings_tp(), then the preview of a floating selection (and the
 * opacity widgets elsewhere) follow the new opacity */
static int set_lasso(filterwindow_dd *dt, void **wdata)
{
	run_query(wdata);
	tp_apply();
	update_stuff(UPD_OPAC);
	return TRUE;
}

#define WBbase filterwindow_dd
static void **lasso_opac_row;	// The opacity row, unused for indexed images
static int lasso_has_sel;	// Only an image that has a selection channel
static void *lasso_code[] = {
	REFv(lasso_opac_row), TABLE2(1),
	TP_OPAC(0),	// Opacity of the floating selection (paste)
	WDONE,
	IFv(lasso_has_sel), HSEP,
	IFv(lasso_has_sel), CHECKv(_("By selection channel"), lasso_sel), RET };
#undef WBbase

void lasso_settings() /* Lasso selection channel */
{
	static filterwindow_dd tdata = {
		_("Cut Out Plain Background settings"), lasso_code, FW_FN(set_lasso) };
	memset(tp_ic, 0, sizeof(tp_ic));
	tp_sl_o = NULL;
	lasso_opac_row = NULL;
	lasso_has_sel = !!mem_img[CHN_SEL];
	tm_init(); // So that the unchanged tool modes are written back
	run_create_(toolwindow_code, &tdata, sizeof(tdata), script_cmds);
	tp_icons();
	// Indexed images have no opacity: the paste ignores it
	if (IS_INDEXED && lasso_opac_row) cmd_sensitive(lasso_opac_row, FALSE);
}

#define WBbase filterwindow_dd
static void *step_code[] = {
	VBOXPS,
	BORDER(SPIN, 0),
	SPINv(brush_spacing, 0, MAX_WIDTH),
// !!! Not implemented yet
//	CHECKv(_("Flat gradient strokes"), ???),
	WDONE, RET
};
#undef WBbase

void step_settings() /* Brush spacing */
{
	static filterwindow_dd tdata = {
		_("Brush spacing"), step_code, FW_FN(set_settings) };
	run_create_(toolwindow_code, &tdata, sizeof(tdata), script_cmds);
}

typedef struct {
	filterwindow_dd fw;
	int mode, reverse, xform, src;
	int red, green, blue;
	char **lnames;
	void **srcsel; // Source selector
	int batch; // "All layers" box is present
	void **cbut; // Icon: colour editor
	void **okbtn; // Apply
	int lx, ly, opac; // Position of the source layer, tool opacity
	void **pxs[2], **ops, **bchk; // Their controls, and the "all layers" box
} blend_dd;

static int set_blend(blend_dd *dt, void **wdata)
{
	int i, j;

	run_query(wdata);
	i = dt->mode < 0 ? BLEND_NORMAL : dt->mode; // Paranoia
	j = !dt->red + (!dt->green << 1) + (!dt->blue << 2);

	/* Don't accept stop-all or do-nothing */
	if ((j == 7) || !(i | j | dt->xform | dt->src)) return (FALSE);

	/* Painting all layers cannot draw from another layer or from the image */
	if (dt->batch && batch_all && dt->src)
	{
		alert_box(_("Error"), _("The blend mode source must be Normal to fill all layers."), NULL);
		return (FALSE);
	}

	blend_mode = i | (dt->reverse ? BLEND_REVERSE : 0) | (j << BLEND_RGBSHIFT);
	blend_src = dt->src ? dt->src + 1 : SRC_NORMAL; // The list has no "Image"

	/* "All layers": paint the whole image of every visible layer with
	 * these settings */
	if (dt->batch && batch_all) pressed_fill_layers();

	palette_bands_update();
	return (TRUE);
}

/* Preview of the blend mode: the whole image, painted with colour A in this
 * mode as the Fill tool would, on the screen only. The window is polled for
 * its settings while it is open (a handful of times per second) */
int blend_preview;
int blend_paste_pv = -1;
static int blend_pv_flags, blend_pv_col, blend_pv_src, blend_pv_opac;
static int blend_pos_l = -1, blend_pos_x0, blend_pos_y0; // Source layer moved
static int blend_last_src = -1, blend_last_mov = -1, blend_opac_seen;
static void **blend_wd;
static guint blend_tmo;

/* Can this source be shown: colour, or a layer with an image */
static int blend_src_ok(int sv)
{
	layer_node *t;

	if (sv < SRC_LAYER) return (TRUE);
	if (sv - SRC_LAYER > layers_total) return (FALSE);
	if (sv == SRC_LAYER + layer_selected) return (TRUE); // The image itself
	t = layer_table + sv - SRC_LAYER;
	return (t->image && t->image->image_.img[CHN_IMAGE] &&
		(t->image->image_.bpp <= 3));
}

/* Pixels of the source layer for a run of preview samples: the same place
 * in it as the painting would take (offset of the layer, repeated tiles) */
static void blend_fetch(unsigned char *fg, const unsigned char *bg, unsigned char *mk,
	int base, int n, int step, int x0, int y)
{
	layer_node *t;
	image_info *img;
	const unsigned char *sp;
	int i, w, yy;

	if (blend_pv_src == SRC_LAYER + layer_selected)
	{
		memcpy(fg, bg, n * 3);
		return;
	}
	t = layer_table + blend_pv_src - SRC_LAYER;
	img = &t->image->image_;
	sp = img->img[CHN_IMAGE];
	w = img->width;
	yy = y - t->y;
	for (i = 0; i < n; i++)
	{
		int xx = x0 + (base + i) * step - t->x, u;

		/* No tiling: outside of the source layer nothing is changed */
		if ((yy < 0) || (yy >= img->height) || (xx < 0) || (xx >= w))
		{
			mk[i] = 0;
			continue;
		}
		u = yy * w + xx;
		/* Its alpha is its transparency */
		if (img->img[CHN_ALPHA])
			mk[i] = (mk[i] * img->img[CHN_ALPHA][u] + 127) / 255;

		if (img->bpp == 3) memcpy(fg + i * 3, sp + (size_t)u * 3, 3);
		else
		{
			png_color *p = img->pal + sp[u];

			fg[i * 3 + 0] = p->red;
			fg[i * 3 + 1] = p->green;
			fg[i * 3 + 2] = p->blue;
		}
	}
}

static void blend_pv_set(blend_dd *dt)
{
	int i = dt->mode < 0 ? BLEND_NORMAL : dt->mode;
	int j = !dt->red + (!dt->green << 1) + (!dt->blue << 2);
	/* The paint colour, or the pixels of another layer */
	int sv = dt->src ? dt->src + 1 : SRC_NORMAL;
	/* No whole-image preview while a selection floats: the mode is meant for
	 * it, and it is the floating selection which shows the mode */
	int on = (mem_img_bpp == 3) && (j != 7) && blend_src_ok(sv) &&
		(marq_status < MARQUEE_PASTE);
	int fl = i | (dt->reverse ? BLEND_REVERSE : 0) | (j << BLEND_RGBSHIFT);
	int col = (mem_col_A24.red << 16) + (mem_col_A24.green << 8) + mem_col_A24.blue;
	int pv = (mem_img_bpp == 3) && (j != 7) && (marq_status >= MARQUEE_PASTE) ?
		fl : -1;

	if ((on == blend_preview) && (!on || ((fl == blend_pv_flags) &&
		(col == blend_pv_col) && (sv == blend_pv_src) &&
		(tool_opacity == blend_pv_opac))) && (pv == blend_paste_pv)) return;
	blend_preview = on;
	blend_paste_pv = pv;
	blend_pv_flags = fl;
	blend_pv_col = col;
	blend_pv_src = sv;
	blend_pv_opac = tool_opacity;
	update_stuff(UPD_RENDER);
}

static void blend_pos_restore(void)
{
	if (blend_pos_l >= 0)
	{
		if (blend_pos_l <= layers_total)
			layer_move_to(blend_pos_l, blend_pos_x0, blend_pos_y0);
		blend_pos_l = -1;
	}
}

/* What the source and the tool opacity ask of the rest of the window */
static void blend_sync(blend_dd *dt)
{
	int sv = dt->src ? dt->src + 1 : SRC_NORMAL;
	int li = sv >= SRC_LAYER ? sv - SRC_LAYER : -1;
	int mov = (li >= 0) && (li <= layers_total) && (li != layer_selected);

	/* A layer as the source: no painting of all the layers */
	if (dt->src != blend_last_src)
	{
		blend_last_src = dt->src;
		if (dt->batch && dt->bchk && dt->bchk[0])
		{
			cmd_sensitive(dt->bchk, !dt->src);
			if (dt->src) cmd_set(dt->bchk, FALSE);
		}
	}
	/* Position of that layer: shown, and moved at once */
	if ((mov ? li : -1) != blend_pos_l)
	{
		blend_pos_restore();
		if (mov)
		{
			blend_pos_l = li;
			blend_pos_x0 = dt->lx = layer_table[li].x;
			blend_pos_y0 = dt->ly = layer_table[li].y;
			cmd_set(dt->pxs[0], dt->lx);
			cmd_set(dt->pxs[1], dt->ly);
		}
	}
	else if (mov && ((dt->lx != layer_table[li].x) || (dt->ly != layer_table[li].y)))
	{
		layer_move_to(li, dt->lx, dt->ly);
		update_stuff(UPD_RENDER);
	}
	if (mov != blend_last_mov)
	{
		blend_last_mov = mov;
		cmd_sensitive(dt->pxs[0], mov);
		cmd_sensitive(dt->pxs[1], mov);
	}
	/* The opacity of the tool, as in the toolbar */
	if (!IS_INDEXED)
	{
		if (dt->opac != blend_opac_seen) pressed_opacity(dt->opac);
		else if (tool_opacity != dt->opac) cmd_set(dt->ops, tool_opacity);
		dt->opac = blend_opac_seen = tool_opacity;
	}
	cmd_sensitive(dt->ops, !IS_INDEXED);
}

static void blend_stop(int keep)
{
	if (keep) blend_pos_l = -1; // The layer stays where it was put
	else blend_pos_restore();
	blend_wd = NULL;
	if (blend_preview || (blend_paste_pv >= 0))
	{
		blend_preview = FALSE;
		blend_paste_pv = -1;
		update_stuff(UPD_RENDER);
	}
}

static gboolean blend_poll(gpointer data)
{
	if (!blend_wd)
	{
		blend_tmo = 0;
		return (FALSE);
	}
	if (!gtk_widget_get_visible(GTK_WIDGET(GET_REAL_WINDOW(blend_wd))))
	{	/* Hidden for the colour transform settings: no preview now */
		if (blend_preview || (blend_paste_pv >= 0))
		{
			blend_preview = FALSE;
			blend_paste_pv = -1;
			update_stuff(UPD_RENDER);
		}
		return (TRUE);
	}
	run_query(blend_wd);
	blend_sync(GET_DDATA(blend_wd));
	blend_pv_set(GET_DDATA(blend_wd));
	return (TRUE);
}

/* Rows of the preview: colour A over the image, in the mode of the window */
void blend_rows(unsigned char *dst, const unsigned char *src, int step, int cnt, int x0, int y)
{
	unsigned char bg[512 * 3], fg[512 * 3], xb[512 * 3], mk[512];
	int i, n, base = 0;

	if (!blend_preview) return;
	for (i = 0; i < 512; i++)
	{
		fg[i * 3 + 0] = mem_col_A24.red;
		fg[i * 3 + 1] = mem_col_A24.green;
		fg[i * 3 + 2] = mem_col_A24.blue;
		mk[i] = tool_opacity;
	}
	while (cnt > 0)
	{
		n = cnt > 512 ? 512 : cnt;
		memset(mk, tool_opacity, n);
		for (i = 0; i < n; i++)
		{
			unsigned char *p = dst + (size_t)(base + i) * step * 3;

			if (src) memcpy(p, src + (size_t)(base + i) * step * 3, 3);
			memcpy(bg + i * 3, p, 3);
		}
		/* What the image protects: mask channel, protected colours */
		{
			unsigned char m0[512], pm[512];
			unsigned char *mc = mem_img[CHN_MASK];
			int use = mc && !channel_dis[CHN_MASK];

			for (i = 0; i < n; i++)
			{
				int xx = x0 + (base + i) * step;

				m0[i] = use && (xx >= 0) && (xx < mem_width) &&
					(y >= 0) && (y < mem_height) ?
					mc[(size_t)y * mem_width + xx] : 0;
			}
			prep_mask(0, 1, n, pm, m0, bg);
			for (i = 0; i < n; i++)
				mk[i] = mk[i] * (255 - pm[i]) / 255;
		}
		if (blend_pv_src >= SRC_LAYER) blend_fetch(fg, bg, mk, base, n, step, x0, y);
		process_img(0, 1, n, mk, bg, bg, fg, xb, 3, blend_pv_flags | BLENDF_SET);
		for (i = 0; i < n; i++)
			memcpy(dst + (size_t)(base + i) * step * 3, bg + i * 3, 3);
		base += n;
		cnt -= n;
	}
}

static void blend_btn(blend_dd *dt, void **wdata, int what)
{
	if (what == op_EVT_CANCEL)
	{
		blend_stop(FALSE);
		run_destroy(wdata);
		return;
	}
	blend_preview = FALSE; // Back on below if the settings are not accepted
	blend_paste_pv = -1;
	if (set_blend(dt, wdata) || script_cmds)
	{
		blend_stop(TRUE);
		run_destroy(wdata);
		/* Applying means painting with it: press the button of the mode,
		 * and set aside what would prevent it from acting */
		if (!script_cmds)
		{
			patterns_all_off();
			if (mem_gradient) mode_change(SETB_GRAD, FALSE);
			if (!mem_blend) mode_change(SETB_FILT, TRUE);
		}
	}
	update_stuff(UPD_IMG);
}

/* A button of the tool windows becomes the Colour Editor one */
void button_coledit_icon(void **slot, const char *tip)
{
	GtkWidget *b;

	if (!slot || !slot[0]) return;
	b = GTK_WIDGET(slot[0]);
	gtk_button_set_image(GTK_BUTTON(b), icon20((char **)XPM_ICON(coledit)[1]));
	gtk_button_set_label(GTK_BUTTON(b), "");
	gtk_widget_set_tooltip_text(b, tip);
}

static void blend_colours(blend_dd *dt, void **wdata, int what, void **where)
{
	colour_selector(COLSEL_EDIT_AB); // A / B, without leaving
}

static char *blends[BLEND_NMODES] = {
	_("Normal"), _("Hue"), _("Saturation"), _("Value"),
	_("Colour"), _("Saturate More"),
	_("Multiply"), _("Divide"), _("Screen"), _("Dodge"),
	_("Burn"), _("Hard Light"), _("Soft Light"), _("Difference"),
	_("Darken"), _("Lighten"), _("Grain Extract"),
	_("Grain Merge"), _("Threshold") };

#define WBbase blend_dd
static void *blend_code[] = {
	COMBO(blends, BLEND_NMODES, mode),
	HBOX,
	CHECK(_("Reverse"), reverse),
	REF(cbut), UBUTTON(" ", blend_colours),
	WDONE, // HBOX
	BORDER(OPT, 0),
	FHBOXB(_("Source")), REF(srcsel), XOPTD(lnames, src), WDONE,
	TABLE(3, 2),
	TLLABEL(_("Position"), 0, 0),
	REF(pxs[0]), TLSPIN(lx, -MAX_WIDTH, MAX_WIDTH, 1, 0),
	REF(pxs[1]), TLSPIN(ly, -MAX_WIDTH, MAX_WIDTH, 2, 0),
	TLLABEL(_("Opacity"), 0, 1),
	REF(ops), TLSPINSLIDExl(opac, 1, 255, 1, 1, 2),
	WDONE,
	HSEP,
	EQBOXS,
	CHECK(_("Red"), red),
	CHECK(_("Green"), green),
	CHECK(_("Blue"), blue),
	WDONE,
	RET
};

/* The window of the blend mode: as the generic one, but ending the preview */
static void *blend_window_code[] = {
	UNLESSbt("centerSettings"), WPMOUSE,
	WINDOWpm(fw.name),
	DEFW(300),
	HSEP,
	CALLp(fw.code),
	REF(bchk), IFv(batch_show), CHECKv(_("All visible layers"), batch_all),
	IFv(batch_sel), CHECKv(_("Selected layers"), batch_all),
	HSEP,
	EQBOX, CANCELBTN(_("Cancel"), blend_btn), REF(okbtn), OKBTN(_("Apply"), blend_btn),
	WSHOW
};
#undef WBbase

void blend_settings() /* Blend mode */
{
	char *names[SRC_LAYER + MAX_LAYERS + 2];
	char ns[MAX_LAYERS + 1][LAYER_NAMELEN + 5];
	blend_dd tdata = {
		{ _("Blend mode"), blend_code, FW_FN(set_blend) },
		blend_mode & BLEND_MMASK,
		blend_mode & BLEND_REVERSE,
		0, // The colour transform is not offered any more
		blend_src >= SRC_LAYER ? blend_src - 1 : 0, // Without "Image" in the list
		~blend_mode & (1 << BLEND_RGBSHIFT),
		~blend_mode & (2 << BLEND_RGBSHIFT),
		~blend_mode & (4 << BLEND_RGBSHIFT),
		names };
	int i;

	names[0] = _("Paint colour");
	for (i = 0; i <= layers_total; i++)
	{
		snprintf(ns[i], sizeof(ns[i]), "%d %s", i, layer_table[i].name);
		names[1 + i] = ns[i];
	}
	names[1 + i] = NULL;

	batch_dialog_begin();
	// A floating selection: the mode is for it, not for all the layers
	if (marq_status >= MARQUEE_PASTE) batch_show = batch_sel = batch_any = FALSE;
	tdata.batch = batch_any;
	blend_pos_l = -1;
	blend_last_src = blend_last_mov = -1;
	if (!blend_wd) mode_pure_opacity(); // Starts from the pure mode
	blend_opac_seen = tdata.opac = tool_opacity;
	/* The preview paints with colour A only: the patterns and the gradient
	 * would prevent it from acting, so they are set aside */
	if (!script_cmds && !blend_wd)
	{
		patterns_all_off();
		if (mem_gradient) mode_change(SETB_GRAD, FALSE);
	}
	{
		void **wd = run_create_(blend_window_code, &tdata, sizeof(tdata), script_cmds);

		if (wd && !script_cmds && !blend_wd)
		{
			blend_dd *d = GET_DDATA(wd);

			/* Icons for the two buttons (the text is the tooltip) */
			if (d->cbut && d->cbut[0])
			{
				GtkWidget *b = GTK_WIDGET(d->cbut[0]);

				gtk_button_set_image(GTK_BUTTON(b), icon20((char **)XPM_ICON(coledit)[1]));
				gtk_button_set_label(GTK_BUTTON(b), "");
				gtk_widget_set_tooltip_text(b, gettext("Colour Editor"));
			}
			if (d->srcsel && d->srcsel[0])
				gtk_widget_set_tooltip_text(GTK_WIDGET(d->srcsel[0]),
					gettext("Where the paint comes from. Paint colour: colour A (or colour B with the right button); the mode combines it with the image. A layer: the pixels of that layer at the same place."));
			if (d->okbtn && d->okbtn[0])
				gtk_widget_set_tooltip_text(GTK_WIDGET(d->okbtn[0]),
					gettext("Keeps these settings and turns the Blend Mode on: you can now paint, fill rectangles and ellipses, or draw lines with it."));
			if (d->pxs[0] && d->pxs[0][0])
				gtk_widget_set_tooltip_text(GTK_WIDGET(d->pxs[0][0]),
					gettext("Position of the source layer (it is moved for real, in the layers too); Cancel puts it back."));
			if (d->ops && d->ops[0])
				gtk_widget_set_tooltip_text(GTK_WIDGET(d->ops[0]),
					gettext("Opacity of the tool: the same setting as in the toolbar."));
			blend_wd = wd;
			blend_sync(d);
			blend_pv_set(d);
			if (!blend_tmo) blend_tmo = threads_timeout_add(200, blend_poll, NULL);
		}
	}
	batch_dialog_end();
}

/* GP_WIDTH / GP_HEIGHT now live in mainwindow.h (main_dd needs them too) */
static void **grad_view;

/* Tool settings (size/flow/opac/chan/rgb) live directly in main_dd
 * (mainwindow.h), since these controls are part of toolbar_code[],
 * which is spliced into the main window via CALL(toolbar_code) */
/* Only the channel-value spinbutton (Alpha/Selection/Mask) still lives in
 * the toolbar - Size/Flow/Opacity moved out to the standalone "Settings"
 * dock/window (settings_spin_moved(), create_settings_box(), below) -
 * see the comment above create_settings_box() for why. */
static void ts_spinslide_moved(main_dd *dt, void **wdata, int what, void **where)
{
	int n, *cause = cmd_read(where, dt);

	/* Somewhere in dt->chan[] - the only thing bound here any more */
	n = cause - dt->chan;
	if (n == CHN_IMAGE) n = mem_channel;
	if ((n != CHN_IMAGE) && (*cause != channel_col_A[n]))
	{
		channel_col_A[n] = *cause;
		update_stuff(UPD_CAB);
	}
}




/* The standalone Settings dock/window (Size/Flow/Opacity) is gone: these
 * are now at the top of each tool's right-click window. */

/* toolbar_wantkeys() used to live here, registering the Parameters
 * toolbar's HBOX as the window's single WANTKEYS "priority key" slot, so
 * the Size/Flow/Opacity/channel-value spinbuttons' own typed keystrokes
 * wouldn't fall through to the global keyboard shortcuts (zoom). It's
 * gone now: Size/Flow/Opacity moved out entirely, into their own
 * standalone Settings dock/window (create_settings_box() above) - a
 * genuinely separate top-level GTK window (when floating) or dock panel
 * doesn't compete for the main window's keyboard handling at all, which
 * is what actually solved this, after several WANTKEYS-based attempts in
 * the main window itself repeatedly failed or (in one case) caused
 * severe system instability. Only the channel-value spinbutton still
 * lives in this toolbar; it doesn't need WANTKEYS protection specifically
 * because in practice it's rarely typed into directly (Alpha/Selection/
 * Mask values are more commonly set via the arrows, the mouse wheel, or
 * the max/min toggle icon). */

static void toolbar_click(void *dt, void **wdata, int what, void **where)
{
	int act_m, res = TRUE;

	if (what == op_EVT_CHANGE)
	{
		void *cause = cmd_read(where, dt);
		// Good for radiobuttons too, as all action codes are nonzero
		if (cause) res = *(int *)cause;
		act_m = TOOL_ID(where);
	}
	else act_m = TOOL_IR(where); // op_EVT_CLICK

	action_dispatch(act_m >> 16, (act_m & 0xFFFF) - 0x8000, res, FALSE);
}

/* The tool-settings widgets (mode toggle buttons + size/flow/opacity/
 * channel sliders) formerly lived in their own settings_code[] array,
 * created standalone by create_settings_box() and either docked in the
 * right-hand notebook or floated in their own "Settings Toolbar" window
 * (sbar_code[], toolbar_settings_init()/_exit()). All of that is gone now:
 * the widgets are spliced directly into toolbar_code[] below, as part of
 * the single TOOLBAR_TOOLS row. */

static int zooms[] = {
	10, 20, 25, 33, 50, 100, 200, 300, 400, 600, 800, 1000, 1200, 1600, 2000,
	4000, 8000, 0 };

/* !!! For later change_to_tool(DEFAULT_TOOL_ICON) to go through, this need be
 * set to something different initially */
static int tool_id = TTB_PAINT;

/* Needed here now, because the tool-settings sliders below (size/flow/opac/
 * chan) bind directly to fields of main_dd - see mainwindow.h */
#define WBbase main_dd
void *toolbar_code[] = {
	REFv(m_cursor[TOOL_SQUARE]), XBMCURSOR(square, 0, 0),
	REFv(m_cursor[TOOL_CIRCLE]), XBMCURSOR(circle, 0, 0),
	REFv(m_cursor[TOOL_HORIZONTAL]), XBMCURSOR(horizontal, 0, 0),
	REFv(m_cursor[TOOL_VERTICAL]), XBMCURSOR(vertical, 0, 0),
	REFv(m_cursor[TOOL_SLASH]), XBMCURSOR(slash, 0, 0),
	REFv(m_cursor[TOOL_BACKSLASH]), XBMCURSOR(backslash, 0, 0),
	REFv(m_cursor[TOOL_SPRAY]), XBMCURSOR(spray, 0, 0),
	REFv(m_cursor[TOOL_SHUFFLE]), XBMCURSOR(shuffle, 0, 0),
	REFv(m_cursor[TOOL_FLOOD]), XBMCURSOR(flood, 2, 19),
	REFv(m_cursor[TOOL_SELECT]), XBMCURSOR(select, 10, 10),
	REFv(m_cursor[TOOL_LINE]), XBMCURSOR(line, 0, 0),
	REFv(m_cursor[TOOL_SMUDGE]), XBMCURSOR(smudge, 0, 0),
	REFv(m_cursor[TOOL_POLYGON]), XBMCURSOR(polygon, 10, 10),
	REFv(m_cursor[TOOL_CLONE]), XBMCURSOR(clone, 0, 0),
	REFv(m_cursor[TOOL_GRADIENT]), XBMCURSOR(grad, 0, 0),
	REFv(move_cursor), SYSCURSOR(FLEUR),
	REFv(grab_cursor), SYSCURSOR(HAND2),
	REFv(busy_cursor), SYSCURSOR(WATCH),
	REFv(corner_cursor[0]), SYSCURSOR(TOP_LEFT_CORNER),
	REFv(corner_cursor[1]), SYSCURSOR(TOP_RIGHT_CORNER),
	REFv(corner_cursor[2]), SYSCURSOR(BOTTOM_LEFT_CORNER),
	REFv(corner_cursor[3]), SYSCURSOR(BOTTOM_RIGHT_CORNER),
	REFv(side_cursor[0]), SYSCURSOR(SB_H_DOUBLE_ARROW),
	REFv(side_cursor[1]), SYSCURSOR(SB_V_DOUBLE_ARROW),
	HBOX,
	/* Flexible, empty, expanding spacers on both sides of the actual
	 * toolbar content - when some sections/sub-groups are hidden (via
	 * the various "Show ..." View menu checkboxes), GTK distributes the
	 * freed-up horizontal space equally between these two spacers,
	 * visually centering whatever remains visible instead of leaving it
	 * bunched up on the left with empty space on the right. */
	XHBOX, WDONE,
///	MAIN TOOLBAR ("File management")
	REFv(toolbar_boxes[TOOLBAR_MAIN]),
	SMARTTBAR(toolbar_click),
	UNLESSv(toolbar_status[TOOLBAR_MAIN]), HIDDEN, // Only show if user wants
	TBBUTTON(_("New Image"), XPM_ICON(new), ACTMOD(DLG_NEW, 0)),
	TBBUTTON(_("Load Image File"), XPM_ICON(open), ACTMOD(DLG_FSEL, FS_PNG_LOAD)),
	TBBUTTON(_("Save Current Image"), XPM_ICON(save), ACTMOD(ACT_SAVE, 0)),
	TBBUTTON(_("Cut"),XPM_ICON(cut), ACTMOD(ACT_COPY, 1)),
		ACTMAP(NEED_SEL2),
	TBBUTTON(_("Copy"), XPM_ICON(copy), ACTMOD(ACT_COPY, 0)),
		ACTMAP(NEED_SEL2),
	TBBUTTON(_("Paste"), XPM_ICON(paste), ACTMOD(ACT_PASTE, 0)),
		ACTMAP(NEED_CLIP),
	TBSPACE,
	TBBUTTON(_("Undo"), XPM_ICON(undo), ACTMOD(ACT_DO_UNDO, 0)),
		ACTMAP(NEED_UNDO),
	TBBUTTON(_("Redo"), XPM_ICON(redo), ACTMOD(ACT_DO_UNDO, 1)),
		ACTMAP(NEED_REDO),
	TBSPACE,
	SMARTTBMORE(_("More...")),
	REFv(toolbar_zoom_view),
	PCTCOMBOv(v_zoom_view, zooms, toolbar_zoom_change), HIDDEN,
	WDONE,
///	TOOLS TOOLBAR ("Paint tools")
	REFv(toolbar_boxes[TOOLBAR_TOOLS]),
	SMARTTBARx(toolbar_click, toolbar_click),
	// Always visible - Tools is a fixed toolbar, no menu toggle
	/* The "Pan Window" button was removed from here: the function stays in
	 * the menu (and on the End key) */
	SCRIPTED,
	/* !!! scriptbar_code[] adds ALTNAME and event to SMARTTBARx */
	CALL(scriptbar_code),
	REFv(icon_buttons[TTB_PAINT]),
	TBRBUTTONxv(_("Paint"), XPM_ICON(paint),
		ACTMOD(ACT_TOOL, TTB_PAINT), ACTMOD(DLG_TOOLSIZE, 0), tool_id),
		SHORTCUT(F4, 0), UNLESSv(tb_paint_vis), HIDDEN,
	/* !!! This, with matching tool_id, would set default tool - which is
	 * exactly the wrong thing to do in here */
//		EVENT(CHANGE, toolbar_click), TRIGGER,
	REFv(icon_buttons[TTB_SHUFFLE]),
	TBRBUTTONxv(_("Shuffle"), XPM_ICON(shuffle),
		ACTMOD(ACT_TOOL, TTB_SHUFFLE), ACTMOD(DLG_TOOLSIZE, 2), tool_id),
		UNLESSv(tb_paint_vis), HIDDEN,
	REFv(icon_buttons[TTB_FLOOD]),
	TBRBUTTONxv(_("Flood Fill"), XPM_ICON(flood),
		ACTMOD(ACT_TOOL, TTB_FLOOD), ACTMOD(DLG_FLOOD, 0), tool_id),
		SHORTCUT(f, 0), UNLESSv(tb_paint_vis), HIDDEN,
	REFv(icon_buttons[TTB_LINE]),
	TBRBUTTONxv(_("Straight Line"), XPM_ICON(line),
		ACTMOD(ACT_TOOL, TTB_LINE), ACTMOD(DLG_TOOLSIZE, 1), tool_id),
		SHORTCUT(d, 0), UNLESSv(tb_paint_vis), HIDDEN,
	REFv(icon_buttons[TTB_SMUDGE]),
	TBRBUTTONxv(_("Smudge"), XPM_ICON(smudge),
		ACTMOD(ACT_TOOL, TTB_SMUDGE), ACTMOD(DLG_SMUDGE, 0), tool_id),
		ACTMAP(NEED_24), UNLESSv(tb_paint_vis), HIDDEN,
	REFv(icon_buttons[TTB_CLONE]),
	TBRBUTTONxv(_("Clone"), XPM_ICON(clone),
		ACTMOD(ACT_TOOL, TTB_CLONE), ACTMOD(DLG_CLONE, 0), tool_id),
		UNLESSv(tb_paint_vis), HIDDEN,
	TBSPACE,
	REFv(icon_buttons[TTB_SELECT]),
	TBRBUTTONv(_("Make Selection"), XPM_ICON(select),
		ACTMOD(ACT_TOOL, TTB_SELECT), tool_id), SHORTCUT(F9, 0),
	REFv(icon_buttons[TTB_POLY]),
	TBRBUTTONxv(_("Polygon Selection"), XPM_ICON(polygon),
		ACTMOD(ACT_TOOL, TTB_POLY), ACTMOD(DLG_POLYSET, 0), tool_id),
	TBBUTTON(_("Invert Selection (the area, not the content)"), XPM_ICON(selinv),
		ACTMOD(ACT_SEL_INVERT, 0)),
	TBSPACE,
	/* Icon removed from the toolbar (confusing); the function stays in the Selection menu
	TBBUTTONx(_("Cut Out Plain Background: makes transparent the colour of the selection corner"), XPM_ICON(lasso),
		ACTMOD(ACT_LASSO, 0), ACTMOD(DLG_LASSO, 0)),
		ACTMAP(NEED_LAS2), */
	TBBUTTONx(_("Paste Text"), XPM_ICON(text),
		ACTMOD(DLG_TEXT, 0), ACTMOD(DLG_TEXT_FT, 0)), UNNAME,
	/* Not a good access point for scripting the text tools: cannot disable
	 * only one of the two, here. Better to remove the temptation */
	TBSPACE,
	TBBUTTONx(_("Ellipse Outline"), XPM_ICON(ellipse2),
		ACTMOD(ACT_ELLIPSE, 0), ACTMOD(DLG_TOOLSIZE, 3 + 8)),
	TBBUTTONx(_("Filled Ellipse"), XPM_ICON(ellipse),
		ACTMOD(ACT_ELLIPSE, 1), ACTMOD(DLG_TOOLSIZE, 4 + 8)),
	TBBUTTONx(_("Outline Selection"), XPM_ICON(rect1),
		ACTMOD(ACT_OUTLINE, 0), ACTMOD(DLG_TOOLSIZE, 3)),
	TBBUTTONx(_("Fill Selection"), XPM_ICON(rect2),
		ACTMOD(ACT_OUTLINE, 1), ACTMOD(DLG_TOOLSIZE, 4)),
	TBSPACE,
	REFv(flip_rotate_btn[0]),
	TBBUTTON(_("Flip Selection Vertically"), XPM_ICON(flip_vs),
		ACTMOD(ACT_SEL_FLIP_V, 0)),
		ACTMAP(NEED_PCLIP), UNLESSv(show_flip_rotate), HIDDEN,
	REFv(flip_rotate_btn[1]),
	TBBUTTON(_("Flip Selection Horizontally"), XPM_ICON(flip_hs),
		ACTMOD(ACT_SEL_FLIP_H, 0)),
		ACTMAP(NEED_PCLIP), UNLESSv(show_flip_rotate), HIDDEN,
	REFv(flip_rotate_btn[2]),
	TBBUTTON(_("Rotate Selection Clockwise"), XPM_ICON(rotate_cs),
		ACTMOD(ACT_SEL_ROT, 0)),
		ACTMAP(NEED_PCLIP), UNLESSv(show_flip_rotate), HIDDEN,
	REFv(flip_rotate_btn[3]),
	TBBUTTON(_("Rotate Selection Anti-Clockwise"), XPM_ICON(rotate_as),
		ACTMOD(ACT_SEL_ROT, 1)),
		ACTMAP(NEED_PCLIP), UNLESSv(show_flip_rotate), HIDDEN,
	TBSPACE,
	/* Grouped in pairs, each channel's "Edit X" (radio - which channel
	 * is being worked on) right next to its own "neutralize" toggle
	 * (independent - any combination can be on at once), rather than
	 * all 4 "Edit" buttons together followed by all 4 "neutralize"
	 * buttons - easier to relate each pair to its own channel at a
	 * glance. Mirrors the Channels menu's "Edit Image/Alpha/Selection/
	 * Mask" and "Hide Image"/"Disable Alpha/Selection/Mask". */
	REFv(channel_btn[0]),
	TBRBUTTONv(_("Edit Image"), XPM_ICON(rgbchan),
		ACTMOD(ACT_CHANNEL, CHN_IMAGE), menu_chan),
		UNLESSv(show_channel_buttons), HIDDEN,
	REFv(channel_dis_btn[0]),
	TBTOGGLEv(_("Hide Image"), XPM_ICON(rgbchan_dis),
		ACTMOD(ACT_SET_OVERLAY, 1), hide_image),
		UNLESSv(chan_btn_never), HIDDEN,	/* Menu only */
	REFv(channel_btn[1]),
	TBRBUTTONxv(_("Edit Alpha"), XPM_ICON(alpha),
		ACTMOD(ACT_CHANNEL, CHN_ALPHA), ACTMOD(DLG_CHANVAL, CHN_ALPHA), menu_chan),
		UNLESSv(show_channel_buttons), HIDDEN,
	REFv(channel_dis_btn[1]),
	TBTOGGLEv(_("Disable Alpha"), XPM_ICON(alpha_dis),
		ACTMOD(ACT_CHN_DIS, CHN_ALPHA), channel_dis[CHN_ALPHA]),
		UNLESSv(show_channel_buttons), HIDDEN,
	REFv(channel_btn[2]),
	TBRBUTTONxv(_("Edit Selection"), XPM_ICON(selection),
		ACTMOD(ACT_CHANNEL, CHN_SEL), ACTMOD(DLG_CHANVAL, CHN_SEL), menu_chan),
		UNLESSv(chan_btn_never), HIDDEN,	/* Menu only */
	REFv(channel_dis_btn[2]),
	TBTOGGLEv(_("Disable Selection"), XPM_ICON(selection_dis),
		ACTMOD(ACT_CHN_DIS, CHN_SEL), channel_dis[CHN_SEL]),
		UNLESSv(chan_btn_never), HIDDEN,	/* Menu only */
	REFv(channel_btn[3]),
	TBRBUTTONxv(_("Edit Mask"), XPM_ICON(mask),
		ACTMOD(ACT_CHANNEL, CHN_MASK), ACTMOD(DLG_CHANVAL, CHN_MASK), menu_chan),
		UNLESSv(show_channel_buttons), HIDDEN,
	REFv(channel_dis_btn[3]),
	TBTOGGLEv(_("Disable Mask"), XPM_ICON(mask_dis),
		ACTMOD(ACT_CHN_DIS, CHN_MASK), channel_dis[CHN_MASK]),
		UNLESSv(show_channel_buttons), HIDDEN,
	ENDSCRIPT,
	SMARTTBMORE(_("More...")),
	WDONE, // closes TOOLBAR_TOOLS
///	SETTINGS TOOLBAR ("Parameters") - plain HBOX again: RGBIMAGEP/SPIN/
///	MLABELr are plain-box widgets (they use gtk_box_pack internally),
///	which fails with a GTK_IS_BOX assertion if packed directly inside a
///	real GtkToolbar (SMARTTBARx/TOOLBARx aren't GtkBox). Only genuine
///	TB*-prefixed macros (TBTOGGLExv etc.) are safe inside a real toolbar.
///	So: plain HBOX for the icon/spinbutton, with a small nested TOOLBARx
///	just for the toggle buttons (Gradient/Blend Mode) - a real
///	GtkToolbar can itself be packed as a single child of a plain GtkBox,
///	that's normal container nesting; it's only "plain widgets directly
///	inside a real toolbar" that breaks. Fixed/always visible, like Tools -
///	no menu toggle. No WANTKEYS here any more - Size/Flow/Opacity (the
///	only thing that ever needed it) moved out to their own standalone
///	Settings dock/window - see the comment above toolbar_click() below.
	REFv(toolbar_boxes[TOOLBAR_SETTINGS]),
	HBOX,
	// Always visible - Settings is a fixed toolbar, no menu toggle
	VSPACE, // blank gap marking the start of this group, before "Size"
	BORDER(SPIN, 0),
	/* Transform Colour moved here, right at the start - this way it stays
	 * at a fixed position, instead of being pushed further right whenever
	 * the channel icon+spinbutton (below) shows up for Alpha/Selection/Mask. */
	TOOLBARx(toolbar_click, toolbar_click),
	TBBUTTON(_("Transform Colour"), XPM_ICON(brcosa), ACTMOD(DLG_BRCOSA, 0)),
	/* Image size and canvas size, next to the colour transforms */
	TBBUTTON(_("Scale Canvas"), XPM_ICON(fx_scalecanvas), ACTMOD(DLG_SCALE, 0)),
	TBBUTTON(_("Resize Canvas"), XPM_ICON(fx_resizecanvas), ACTMOD(DLG_SIZE, 0)),
	/* Blend mode: no longer shown on the toolbar (the blend band of the
	 * palette bar replaces it). The widget stays, hidden, like the gradient
	 * one: mode_change() uses the mode button to keep its state. */
	REFv(settings_buttons[SETB_FILT]),
	TBTOGGLExv(_("Blend Mode"), XPM_ICON(mode_blend),
		ACTMOD(ACT_MODE, SETB_FILT), ACTMOD(DLG_FILT, 0),
		v_settings[SETB_FILT]),
		HIDDEN,
	/* Gradient tool and mode: no longer shown on the toolbar (the gradient
	 * strip of the palette bar and the Edit menu replace them). The widgets
	 * stay, hidden: mode_change() uses the mode button to keep its state. */
	REFv(icon_buttons[TTB_GRAD]),
	TBRBUTTONxv(_("Place Gradient"), XPM_ICON(grad_place),
		ACTMOD(ACT_TOOL, TTB_GRAD), ACTMOD(DLG_GRAD, 0), tool_id),
		HIDDEN, /* The placement tool is gone: the window places the gradient */
	REFv(settings_buttons[SETB_GRAD]),
	TBTOGGLExv(_("Gradient Mode: paint and fill tools use the gradient (right-click: settings)"), XPM_ICON(grad_place),
		ACTMOD(ACT_MODE, SETB_GRAD), ACTMOD(DLG_GRAD, 0),
		v_settings[SETB_GRAD]),
		HIDDEN,
	WDONE,
	uSPIN(chan[CHN_ALPHA], 0, 255), EVENT(SCRIPT, ts_spinslide_moved),
	OPNAME("Alpha"),
	uSPIN(chan[CHN_SEL], 0, 255), EVENT(SCRIPT, ts_spinslide_moved),
	OPNAME("Selection"),
	uSPIN(chan[CHN_MASK], 0, 255), EVENT(SCRIPT, ts_spinslide_moved),
	OPNAME("Mask"),
	VSPACE,
	WDONE, // closes TOOLBAR_SETTINGS (the plain HBOX)
///	MODES TOOLBAR ("Modes")
	REFv(toolbar_boxes[TOOLBAR_MODES]),
	SMARTTBARx(toolbar_click, toolbar_click),
	UNLESSv(toolbar_status[TOOLBAR_MODES]), HIDDEN, // Only show if wanted
	REFv(settings_buttons[SETB_CONT]),
	TBTOGGLExv(_("Continuous Mode"), XPM_ICON(mode_cont),
		ACTMOD(ACT_MODE, SETB_CONT), ACTMOD(DLG_STEP, 0),
		v_settings[SETB_CONT]),
	REFv(settings_buttons[SETB_OPAC]),
	TBTOGGLEv(_("Opacity Mode"), XPM_ICON(mode_opac),
		ACTMOD(ACT_MODE, SETB_OPAC), v_settings[SETB_OPAC]),
	REFv(settings_buttons[SETB_TINT]),
	TBTOGGLEv(_("Tint Mode"), XPM_ICON(mode_tint),
		ACTMOD(ACT_MODE, SETB_TINT), v_settings[SETB_TINT]),
	REFv(settings_buttons[SETB_TSUB]),
	TBTOGGLEv(_("Tint +-"), XPM_ICON(mode_tint2),
		ACTMOD(ACT_MODE, SETB_TSUB), v_settings[SETB_TSUB]),
	REFv(settings_buttons[SETB_CSEL]),
	TBTOGGLExv(_("Colour-Selective Mode"), XPM_ICON(mode_csel),
		ACTMOD(ACT_MODE, SETB_CSEL), ACTMOD(DLG_COLORS, COLSEL_EDIT_CSEL),
		v_settings[SETB_CSEL]),
	REFv(settings_buttons[SETB_MASK]),
	TBTOGGLEv(_("Disable All Masks"), XPM_ICON(mode_mask),
		ACTMOD(ACT_MODE, SETB_MASK), v_settings[SETB_MASK]),
	TBSPACE,
	SMARTTBMORE(_("More...")),
	WDONE, // closes TOOLBAR_MODES
///	EFFECTS TOOLBAR ("Effects") - quick access to the most commonly reused
///	Effects menu items, without opening the menu each time
	REFv(toolbar_boxes[TOOLBAR_EFFECTS]),
	SMARTTBARx(toolbar_click, toolbar_click),
	UNLESSv(toolbar_status[TOOLBAR_EFFECTS]), HIDDEN, // Only show if wanted
	TBBUTTON(_("Auto-Adjust (aaRGB)"), XPM_ICON(fx_autoadjust), ACTMOD(FILT_AUTOADJ, 0)),
	TBBUTTON(_("Invert"), XPM_ICON(fx_invert), ACTMOD(FILT_INVERT, 0)),
	TBBUTTON(_("Greyscale (Gamma corrected)"), XPM_ICON(fx_grey_gamma),
		ACTMOD(FILT_GREY, 1)),
	TBBUTTON(_("Unsharp Mask ..."), XPM_ICON(fx_unsharp), ACTMOD(FILT_UNSHARP, 0)),
	TBBUTTON(_("Gaussian Blur ..."), XPM_ICON(fx_gauss), ACTMOD(FILT_GAUSS, 0)),
	TBBUTTON(_("Dilate"), XPM_ICON(fx_dilate), ACTMOD(FILT_FX, FX_DILATE)),
	TBBUTTON(_("Erode"), XPM_ICON(fx_erode), ACTMOD(FILT_FX, FX_ERODE)),
	SMARTTBMORE(_("More...")),
	WDONE, // closes TOOLBAR_EFFECTS
///	ANIMATION BUTTONS - own small bar after Effects, set apart by a gap
	REFv(anim_bar),
	SMARTTBARx(toolbar_click, toolbar_click),
	UNLESSv(show_anim_buttons), HIDDEN,
	TBSPACE,
	/* "One layer per image" is switched off (framewin.c); code kept
	TBBUTTON(_("Animation Editor: One Layer per Image"), XPM_ICON(anim_seq),
		ACTMOD(DLG_FRAMES, 1)),
	*/
	TBBUTTON(_("Animation Editor: Layers Stay"), XPM_ICON(anim_stack),
		ACTMOD(DLG_FRAMES, 0)),
	WDONE, // closes the animation bar
	XHBOX, WDONE, // matching spacer on the right - see the one on the left
	WDONE, // closes the single wrapper HBOX
	RET
};
#undef WBbase

/* The name of the mode, centred on the band: white letters with a dark
 * outline, readable on any background */
static void band_text(unsigned char *rgb, int w, int h, const char *label)
{
	cairo_surface_t *sf;
	cairo_t *cr;
	PangoLayout *lay;
	PangoFontDescription *fd;
	unsigned char *px;
	int i, tw, th, stride;

	if (!label || !*label) return;
	sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
	if (cairo_surface_status(sf) != CAIRO_STATUS_SUCCESS)
	{
		cairo_surface_destroy(sf);
		return;
	}
	px = cairo_image_surface_get_data(sf);
	stride = cairo_image_surface_get_stride(sf);
	for (i = 0; i < w * h; i++) /* RGB -> native 32 bit */
	{
		unsigned char *s = rgb + i * 3;
		*(guint32 *)(px + (i / w) * stride + (i % w) * 4) =
			(s[0] << 16) | (s[1] << 8) | s[2];
	}
	cairo_surface_mark_dirty(sf);
	cr = cairo_create(sf);
	lay = pango_cairo_create_layout(cr);
	fd = pango_font_description_from_string("Sans Bold 9");
	pango_layout_set_font_description(lay, fd);
	pango_font_description_free(fd);
	pango_layout_set_text(lay, label, -1);
	pango_layout_get_pixel_size(lay, &tw, &th);
	cairo_move_to(cr, (w - tw) / 2.0, (h - th) / 2.0);
	pango_cairo_layout_path(cr, lay);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	cairo_set_line_width(cr, 2.5);
	cairo_set_source_rgb(cr, 0.05, 0.05, 0.05);
	cairo_stroke_preserve(cr);
	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_fill(cr);
	cairo_surface_flush(sf);
	for (i = 0; i < w * h; i++) /* and back */
	{
		guint32 v = *(guint32 *)(px + (i / w) * stride + (i % w) * 4);

		rgb[i * 3] = (v >> 16) & 255;
		rgb[i * 3 + 1] = (v >> 8) & 255;
		rgb[i * 3 + 2] = v & 255;
	}
	g_object_unref(lay);
	cairo_destroy(cr);
	cairo_surface_destroy(sf);
}

/* Mode off: faded. Mode on: framed (orange for the base modes, blue for
 * the blend mode, which is applied on top of them) */
static void band_finish_col(unsigned char *rgb, int w, int h, int on, int r, int g, int b,
	const char *label)
{
	int i, j;

	band_text(rgb, w, h, label);

	if (!on)
	{
		for (i = 0; i < w * h * 3; i++) rgb[i] = (rgb[i] + 2 * 128) / 3;
		return;
	}
	for (j = 0; j < h; j++)
	for (i = 0; i < w; i++)
	{
		unsigned char *dest;

		if ((i >= MODE_FRAME) && (i < w - MODE_FRAME) &&
			(j >= MODE_FRAME) && (j < h - MODE_FRAME)) continue;
		dest = rgb + (j * w + i) * 3;
		dest[0] = r; dest[1] = g; dest[2] = b;
	}
}

static void band_finish(unsigned char *rgb, int w, int h, int on, const char *label)
{
	band_finish_col(rgb, w, h, on, 255, 150, 0, label);
}

void ts_update_gradient()
{
	unsigned char pal[256 * 3], cset[3], *dest, *rgb, *tmp = NULL;
	int i, j, k, op, op2, frac, slot, idx = 255, wrk[NUM_CHANNELS + 3];

	if (!grad_view) return; // Paranoia

	slot = mem_channel + 1;
	if (mem_channel != CHN_IMAGE) /* Create pseudo palette */
	{
		for (j = 0; j < 3; j++)
		for (i = 0; i < 256; i++)
		{
			k = mem_background * 255 + (channel_rgb[mem_channel][j] -
				mem_background) * i + 127;
			pal[i * 3 + j] = (k + (k >> 8) + 1) >> 8;
		}
	}
	else if (mem_img_bpp == 1) /* Read in current palette */
		pal2rgb(pal, mem_pal, 256, 256);
	else tmp = cset , --slot; /* Use gradient colors */
	if (!IS_INDEXED) idx = 0; /* Allow intermediate opacities */

	/* Draw the preview, ignoring RGBA coupling */
	memset(rgb = grad_prev, mem_background, GP_WIDTH * GP_HEIGHT * 3);
	for (i = 0; i < GP_WIDTH; i++)
	{
		dest = rgb + i * 3;
		wrk[CHN_IMAGE + 3] = 0;
		op = grad_value(wrk, slot, i * (1.0 / (double)(GP_WIDTH - 1)));
		if (!op) continue;
		for (j = 0; j < GP_HEIGHT; j++ , dest += GP_WIDTH * 3)
		{
			frac = BAYER(i, j);
			op2 = (op + frac) >> 8;
			if (!op2) continue;
			op2 |= idx;
			if (tmp == cset)
			{
				cset[0] = (wrk[0] + frac) >> 8;
				cset[1] = (wrk[1] + frac) >> 8;
				cset[2] = (wrk[2] + frac) >> 8;
			}
			else
			{
				k = (wrk[mem_channel + 3] + frac) >> 8;
				if (mem_channel == CHN_IMAGE) k = wrk[k];
				tmp = pal + 3 * k;
			}
			k = dest[0] * 255 + (tmp[0] - dest[0]) * op2;
			dest[0] = (k + (k >> 8) + 1) >> 8;
			k = dest[1] * 255 + (tmp[1] - dest[1]) * op2;
			dest[1] = (k + (k >> 8) + 1) >> 8;
			k = dest[2] * 255 + (tmp[2] - dest[2]) * op2;
			dest[2] = (k + (k >> 8) + 1) >> 8;
		}
	}

	band_finish(rgb, GP_WIDTH, GP_HEIGHT, mem_gradient, gettext("Gradient"));

	palette_bands_update();	/* The other bands follow the active mode */

	/* Set each time, so that they always follow the current language */
	if (grad_view && grad_view[0])
		gtk_widget_set_tooltip_text(GTK_WIDGET(grad_view[0]),
			gettext("Gradient. Left click: gradient mode on / off. Right click: gradient settings"));
	if (drawing_col_prev && drawing_col_prev[0])
		gtk_widget_set_tooltip_text(GTK_WIDGET(drawing_col_prev[0]),
			gettext("Colour. Left click: colour mode (no pattern, no gradient). Right click: colours A and B"));
	if (pat_view && pat_view[0])
		gtk_widget_set_tooltip_text(GTK_WIDGET(pat_view[0]),
			gettext("Pattern. Left click: pattern mode on / off. Right click: pattern generator"));
	if (bld_view && bld_view[0])
		gtk_widget_set_tooltip_text(GTK_WIDGET(bld_view[0]),
			gettext("Blend mode. Left click: blend mode on / off. Right click: blend mode settings"));

	/* Show it */
	cmd_repaint(grad_view);
}

/* One-time setup that used to happen in create_settings_box() (removed
 * when the settings buttons were merged into toolbar_code[]):
 * - sync each mode button's bound display variable (v_settings[]) with
 *   the real underlying state (vars_settings[]), and push that to the
 *   widget. Without this, a button whose real variable starts non-zero
 *   (e.g. mem_gradient) looks "off" but mode_change() sees no change to
 *   apply on the first click, since it compares against the real var -
 *   so the click silently does nothing.
 * - copy the static Gradient-mode icon pixels into main_dd, then push
 *   them to their widgets (same push mechanism as grad_view, just for
 *   constant, never-updated-again images). */
static void ts_init_icons(void)
{
	static int done = FALSE;
	int i;

	if (done) return;
	done = TRUE;

	for (i = 0; i < TOTAL_SETTINGS; i++)
	{
		v_settings[i] = *vars_settings[i];
		cmd_set(settings_buttons[i], v_settings[i]);
	}
}

/* The painting tools and the gradient follow the user's choice, unless the
 * docked Animation editor has hidden them */
static void tools_vis_calc(void)
{
	tb_paint_vis = show_paint_tools && !tb_auto_paint;
}

void toolbar_tools_init(void)
{
	tb_auto_paint = FALSE;
	tools_vis_calc();
	tools_menu[0] = tb_paint_vis;
}

void toolbar_tools_show(void)
{
	static const int tools[] = { TTB_PAINT, TTB_SHUFFLE, TTB_FLOOD, TTB_LINE,
		TTB_SMUDGE, TTB_CLONE };
	int i, old;

	tools_vis_calc();
	for (i = 0; i < 6; i++) cmd_showhide(icon_buttons[tools[i]], tb_paint_vis);
	cmd_showhide(icon_buttons[TTB_GRAD], FALSE);
	/* The View menu shows what is on the toolbar */
	old = tools_sync;
	tools_sync = TRUE;
	if (tools_chk[0]) cmd_set(tools_chk[0], tb_paint_vis);
	tools_sync = old;
}

/* The Animation editor is docked (ON) or not (!ON): the groups go away and
 * come back, without changing what the user chose */
void toolbar_tools_auto(int on)
{
	tb_auto_paint = on;
	toolbar_tools_show();
}

/* The user switched one group by hand (which: 4 painting tools, 5 gradient):
 * from then on it stays as asked, even with the editor docked */
void toolbar_tools_user(int which, int state)
{
	if (tools_sync) return;
	if (which == 4) { show_paint_tools = state; tb_auto_paint = FALSE; }
}

/* Shows/hides the Flip/Rotate button group (0) or the Edit Image/Alpha/
 * Selection/Mask radio group (1), per the corresponding "Show ..." View
 * menu checkbox - see ACT_TOGGLE_SUBGROUP in mainwindow.c, which updates
 * show_flip_rotate/show_channel_buttons themselves before calling this to
 * refresh the display. */
void toolbar_toggle_subgroup(int which)
{
	int i;

	if (which >= 4)
	{
		if (!tools_sync) toolbar_tools_show();
		return;
	}

	if (which == 2)
	{
		cmd_showhide(anim_bar, show_anim_buttons);
		return;
	}
	if (!which) for (i = 0; i < 4; i++)
		cmd_showhide(flip_rotate_btn[i], show_flip_rotate);
	else if (which == 1)
	{
		/* Image (Edit only), Alpha and Mask; "Hide Image" and the
		 * Selection channel are in the menus only */
		cmd_showhide(channel_btn[0], show_channel_buttons);
		for (i = 1; i < 4; i++)
		{
			if (i == CHN_SEL) continue; /* Menu only: the mask replaces it */
			cmd_showhide(channel_btn[i], show_channel_buttons);
			cmd_showhide(channel_dis_btn[i], show_channel_buttons);
		}
	}
}

/* Painting on Alpha / Selection / Mask is weakened by the tool Opacity, which
 * is one global setting, so a value left over from painting the image
 * silently gave a weaker channel than its value says. So: whenever a channel
 * becomes the one edited, the tool opacity is put at 255; the image's own
 * opacity is remembered, and put back as soon as the image itself is edited
 * again. The value of each channel is left alone: it is kept from one
 * channel switch to the next. Called after each channel change (it does
 * nothing while the channel stays the same). */
static int ctx_chan = CHN_IMAGE, ctx_saved_opac = 255;

static void ts_channel_context(void)
{
	int ch = mem_channel;

	if (ch == ctx_chan) return;
	if (ctx_chan == CHN_IMAGE) // Entering a channel
	{
		ctx_saved_opac = tool_opacity;
		tool_opacity = 255;
	}
	else if (ch == CHN_IMAGE) tool_opacity = ctx_saved_opac; // Back to image
	ctx_chan = ch;
}

/* New or loaded image: tools were just reset, forget what was remembered */
void toolbar_channel_context_reset()
{
	ctx_chan = mem_channel;
	ctx_saved_opac = 255;
}

/* Re-syncs the toolbar's Edit Image/Alpha/Selection/Mask radio buttons
 * (and, since they share the same bound variable, the Channels menu's
 * own radio group too) to match mem_channel, *and* the four independent
 * "neutralize" toggles (Hide Image/Disable Alpha/Selection/Mask) to
 * match hide_image/channel_dis[] - needed after anything that changes
 * these *without* the user directly clicking one of the buttons
 * themselves (their own click handling keeps the bound variables in
 * sync automatically, but nothing else does). See layer_select() in
 * layer.c, the first known case of this actually being needed (switching
 * layers doesn't otherwise touch any of these buttons at all). */
void toolbar_sync_channel_buttons(void)
{
	ts_channel_context();
	cmd_set(channel_btn[mem_channel], ACTMOD(ACT_CHANNEL, mem_channel));
	cmd_set(channel_dis_btn[0], hide_image);
	cmd_set(channel_dis_btn[1], channel_dis[CHN_ALPHA]);
	cmd_set(channel_dis_btn[2], channel_dis[CHN_SEL]);
	cmd_set(channel_dis_btn[3], channel_dis[CHN_MASK]);
}

void toolbar_update_settings()
{
	ts_channel_context();
	ts_init_icons();

	ts_update_gradient();
}

static png_color brcosa_palette[256];

static int motion_palette(void *dt, void **wdata, int what, void **where,
	mouse_ext *mouse)
{
	int pindex;

	/* If cursor got warped, will have another movement event to handle */
	if (drag_index && cmd_checkv(where, MOUSE_BOUND)) return (TRUE);

	pindex = (mouse->y - PALETTE_SWATCH_Y) / PALETTE_SWATCH_H;
	pindex = pindex < 0 ? 0 : pindex >= mem_cols ? mem_cols - 1 : pindex;

	if (drag_index && (drag_index_vals[1] != pindex))
	{
		mem_pal_index_move(drag_index_vals[1], pindex);
		update_stuff(UPD_MVPAL);
		drag_index_vals[1] = pindex;
	}

	return (TRUE);
}

static int release_palette(void *dt, void **wdata, int what, void **where,
	mouse_ext *mouse)
{
	if (drag_index)
	{
		drag_index = FALSE;
		cmd_cursor(drawing_palette, NULL);
		if ( drag_index_vals[0] != drag_index_vals[1] )
		{
			mem_pal_copy(mem_pal, brcosa_palette);	// Get old values back
			mem_undo_next(UNDO_XPAL);		// Do undo stuff
			mem_pal_index_move( drag_index_vals[0], drag_index_vals[1] );

			mem_canvas_index_move( drag_index_vals[0], drag_index_vals[1] );

			mem_undo_prepare();
			update_stuff(UPD_TPAL | CF_MENU);
		}
	}

	return FALSE;
}

static int click_palette(void *dt, void **wdata, int what, void **where,
	mouse_ext *mouse)
{
	int pindex, px = mouse->x, py = mouse->y;


	/* Filter out multiple clicks */
	if (mouse->count > 1) return (TRUE);

	if (py < PALETTE_SWATCH_Y) return (TRUE);
	pindex = (py - PALETTE_SWATCH_Y) / PALETTE_SWATCH_H;
	if (pindex >= mem_cols) return (TRUE);

	if (px < PALETTE_SWATCH_X) colour_selector(COLSEL_EDIT_ALL + pindex);
	else if (px < PALETTE_CROSS_X)		// Colour A or B changed
	{
		if ((mouse->button == 1) && (mouse->state & _Smask))
		{
			mem_pal_copy(brcosa_palette, mem_pal);
			drag_index = TRUE;
			drag_index_vals[0] = drag_index_vals[1] = pindex;
			cmd_cursor(drawing_palette, move_cursor);
		}
		else if ((mouse->button == 1) || (mouse->button == 3))
		{
			int ab = (mouse->button == 3) || (mouse->state & _Cmask);

			mem_col_[ab] = pindex;
			mem_col_24[ab] = mem_pal[pindex];
			update_stuff(UPD_AB);
		}
	}
	else /* if (px >= PALETTE_CROSS_X) */		// Mask changed
	{
		mem_mask_setv(NULL, pindex, !mem_prot_mask[pindex]);
		update_stuff(UPD_CMASK);
	}

	return (TRUE);
}

void *toolbar_palette_code[] = {
	REFv(toolbar_boxes[TOOLBAR_PALETTE]), VBOXr,
	UNLESSv(toolbar_status[TOOLBAR_PALETTE]), HIDDEN,
	HSEP,
	HBOXP,
	REFv(drawing_col_prev),
	CCANVASIMGv(col_prev, GP_WIDTH, GP_HEIGHT),
	EVENT(RMOUSE, click_colours),
	WDONE, // HBOXP
	HBOXP,
	REFv(pat_view),
	CCANVASIMGv(pat_prev, GP_WIDTH, GP_HEIGHT),
	EVENT(RMOUSE, click_patstrip),
	WDONE, // HBOXP
	HBOXP,
	REFv(grad_view),
	CCANVASIMGv(grad_prev, GP_WIDTH, GP_HEIGHT), // always visible
	EVENT(RMOUSE, click_gradstrip),
	WDONE, // HBOXP
	HSEP,	/* The blend mode is applied on top of the three modes above */
	HBOXP,
	REFv(bld_view),
	CCANVASIMGv(bld_prev, GP_WIDTH, GP_HEIGHT),
	EVENT(RMOUSE, click_blendstrip),
	WDONE, // HBOXP
	BORDER(SCROLL, 0),
	XSCROLL(0, 2), // never/always
	REFv(drawing_palette),
	CANVASIMGv(mem_pals, PALETTE_WIDTH, 64), // initial size
	EVENT(MOUSE, click_palette),
	EVENT(MMOUSE, motion_palette),
	EVENT(RMOUSE, release_palette),
	WDONE,
	RET
};

void toolbar_showhide()				// Show/Hide all 7 toolbars
{
	static const unsigned char bar[7] =
		{ TOOLBAR_MAIN, TOOLBAR_TOOLS, TOOLBAR_SETTINGS, TOOLBAR_MODES,
		TOOLBAR_PALETTE, TOOLBAR_STATUS, TOOLBAR_EFFECTS };
	int i, n, show;

	// Don't touch regular toolbars in view mode
	if (!view_image_only) for (i = 0; i < 7; i++)
	{
		n = bar[i];
		/* Tools and Settings are fixed/always-visible toolbars (no menu
		 * toggle) - force them shown regardless of toolbar_status[],
		 * which may still hold a stale FALSE value saved to the inifile
		 * from back when they used to be individually toggleable. */
		show = (n == TOOLBAR_TOOLS) || (n == TOOLBAR_SETTINGS) ?
			TRUE : toolbar_status[n];
		if (toolbar_boxes[n]) cmd_showhide(toolbar_boxes[n], show);
	}
}


void pressed_toolbar_toggle(int state, int which)
{						// Menu toggle for toolbars
	toolbar_status[which] = state;
	toolbar_showhide();
}



///	PATTERNS/TOOL PREVIEW AREA


#define EXT_PATTERNS 256

static unsigned char patterns[8 * 8 * (DEF_PATTERNS + EXT_PATTERNS)];
#define pattern0 (patterns + 8 * 8 * DEF_PATTERNS)

void mem_set_brush(int val)			// Set brush, update size/flow
{

	brush_type = mem_brush_list[val][0];
	/* Preset sizes are doubled (1 stays 1: the single-pixel brush is kept);
	 * the preview picture in the chooser still shows the original glyph,
	 * since it has to fit its fixed-size cell */
	tool_size = mem_brush_list[val][1];
	if (tool_size > 1) tool_size *= 2;
	if (tool_size > 255) tool_size = 255;
	if (mem_brush_list[val][2] > 0) tool_flow = mem_brush_list[val][2];

}

#include "graphics/xbm_patterns.xbm"
#if (xbm_patterns_width % 8) || (xbm_patterns_width < 8 * 2) || \
	(xbm_patterns_width > 8 * 16) || (xbm_patterns_height % 8) || \
	(xbm_patterns_height < 8 * 2) || (xbm_patterns_height > 8 * 16)
#error "Unacceptable width/height of patterns bitmap"
#endif

int set_master_pattern(char *m)
{
	static const unsigned char bayer_map[16] = {
		 0,  8,  2, 10,
		12,  4, 14,  6,
		 3, 11,  1,  9,
		15,  7, 13,  5};
	char *tail, buf[16 * 3];
	unsigned char map[16], mk[16];
	int i, n;

	buf[0] = '\0';
	if (!m) m = inifile_get("masterPattern", "");
	if (*m) /* Have string to parse */
	{
		memset(mk, 0, 16);
		for (i = 0; i < 16; i++)
		{
			n = strtol(m, &tail, 10);
			if ((tail == m) || (n < 0) || (n > 15) || mk[n]++) break;
			map[i] = n;
			m = tail + ((i < 15) && (*tail == ','));
		}
		/* Canonicalize string if good */
		if ((i >= 16) && !m[strspn(m, "\t ")]) sprintf(buf,
			"%d,%d,%d,%d %d,%d,%d,%d %d,%d,%d,%d %d,%d,%d,%d",
			 map[0],  map[1],  map[2],  map[3],
			 map[4],  map[5],  map[6],  map[7],
			 map[8],  map[9], map[10], map[11],
			map[12], map[13], map[14], map[15]);
		inifile_set("masterPattern", buf);
	}
	if (!buf[0]) memcpy(map, bayer_map, 16);

	/* Expand map into a set of 16 8x8 patterns */
	for (i = 0; i < DEF_PATTERNS * 8 * 8; i++)
		patterns[i] = map[(i & 3) + ((i >> 1) & 0xC)] >= (i >> 6);

	return (!!buf[0]);
}

/* Zones of the pattern grid: basic patterns, then the saved ones, then those
 * of the session */
static int lib_first, lib_cells, hist_first, hist_cells;

/* Create RGB dump of patterns to display: arranged as in their source file,
 * each 8x8 pattern repeated 4x4 with 2 pixels border and 4 pixels separation */
void render_patterns(unsigned char *buf)
{
	png_color *p;
	unsigned char *dest, *src = pattern0;
	int j, x, y, h, rowl = patterns_grid_w * PATTERN_CELL * 3;

	dest = buf + rowl * 2 + 2 * 3;
	for (y = 0; y < patterns_grid_h; y++)
	{
		for (h = 0; h < 8; h++)
		{
			for (x = 0; x < patterns_grid_w; x++)
			{
				for (j = 0; j < 8; j++)
				{
					p = mem_col_24 + *src++;
					*dest++ = p->red;
					*dest++ = p->green;
					*dest++ = p->blue;
				}
				memcpy(dest, dest - 8 * 3, 8 * 3);
				memcpy(dest + 8 * 3, dest - 8 * 3, 8 * 3 * 2);
				src += 8 * 8 - 8;
				dest += (PATTERN_CELL - 8) * 3;
			}
			src -= patterns_grid_w * 8 * 8 - 8;
		}
		memcpy(dest, dest - rowl * 8, rowl * 8);
		memcpy(dest + rowl * 8 , dest - rowl * 8, rowl * 8 * 2);
		src += (patterns_grid_w - 1) * 8 * 8;
		dest += rowl * (PATTERN_CELL - 8);
	}

	/* Frames: outer line = origin of the pattern (saved: green, session:
	 * orange); inner line = pattern A (red) and B (blue) */
	for (y = 0; y < patterns_grid_h * patterns_grid_w; y++)
	{
		unsigned char zc[3] = { 0, 0, 0 }, sc[3] = { 0, 0, 0 };
		int ring, k, cx = (y % patterns_grid_w) * PATTERN_CELL, cy = (y / patterns_grid_w) * PATTERN_CELL;
		int zone = 0, sel = 0;

		if ((y >= lib_first) && (y < lib_first + lib_cells)) zone = 1;
		else if ((y >= hist_first) && (y < hist_first + hist_cells)) zone = 2;
		if (y == mem_tool_pat) sel = 1;
		else if (pattern_B && (y == mem_tool_pat_B)) sel = 2;
		if (!zone && !sel) continue;
		if (zone == 1) zc[1] = 176;
		else if (zone == 2) zc[0] = 255 , zc[1] = 150;
		if (sel == 1) sc[0] = 255 , sc[1] = 40 , sc[2] = 40;
		else if (sel == 2) sc[0] = 60 , sc[1] = 120 , sc[2] = 255;
		for (ring = 0; ring < 2; ring++)
		{
			unsigned char *c = ring ? sc : zc;
			int l = PATTERN_CELL - 1 - ring;

			if (!(ring ? sel : zone)) continue;
			for (k = ring; k <= l; k++)
			{
				unsigned char *p;

				p = buf + ((cy + ring) * rowl) + (cx + k) * 3; /* top */
				p[0] = c[0]; p[1] = c[1]; p[2] = c[2];
				p = buf + ((cy + l) * rowl) + (cx + k) * 3; /* bottom */
				p[0] = c[0]; p[1] = c[1]; p[2] = c[2];
				p = buf + ((cy + k) * rowl) + (cx + ring) * 3; /* left */
				p[0] = c[0]; p[1] = c[1]; p[2] = c[2];
				p = buf + ((cy + k) * rowl) + (cx + l) * 3; /* right */
				p[0] = c[0]; p[1] = c[1]; p[2] = c[2];
			}
		}
	}
}

/* Library of custom patterns: kept in the settings file (16 hex digits each),
 * and shown after the basic patterns in the chooser */
#define LIB_MAX 32
#define HIST_MAX 16
static unsigned char lib_pat[LIB_MAX][64], hist_pat[HIST_MAX][64];
static int lib_n, lib_loaded, lib_shown, patterns_base_h;
static int hist_n, hist_live, hist_off, hist_shown;

static void lib_load(void)
{
	char key[32];
	int i, j, b;

	lib_n = 0;
	for (i = 0; i < LIB_MAX; i++)
	{
		const char *s;
		unsigned char by[8];

		sprintf(key, "customPattern%d", i);
		s = inifile_get(key, "");
		if (!s || (strlen(s) != 16)) break;
		for (j = 0; j < 16; j++)
			if (!isxdigit((unsigned char)s[j])) break;
		if (j < 16) break;
		for (j = 0; j < 8; j++)
		{
			char t[3] = { s[2 * j], s[2 * j + 1], 0 };

			by[j] = strtoul(t, NULL, 16);
		}
		for (j = 0; j < 8; j++)
			for (b = 0; b < 8; b++)
				lib_pat[i][j * 8 + b] = (by[j] >> b) & 1;
		lib_n++;
	}
}

static void lib_save(void)
{
	char key[32], val[20];
	int i, j, b;

	for (i = 0; i < LIB_MAX; i++)
	{
		sprintf(key, "customPattern%d", i);
		val[0] = '\0';
		if (i < lib_n)
		{
			for (j = 0; j < 8; j++)
			{
				int v = 0;

				for (b = 0; b < 8; b++) v |= (lib_pat[i][j * 8 + b] & 1) << b;
				sprintf(val + 2 * j, "%02x", v);
			}
		}
		inifile_set(key, val);
	}
}

/* Put the saved patterns, then those of the session, after the basic ones,
 * and make the grid larger */
static void lib_apply(void)
{
	int i, gw = patterns_grid_w, base, rows_s, rows_h, avail;
	int old_first = hist_first, old_cells = hist_cells, maxc = EXT_PATTERNS - 1;

	if (!gw) return;
	if (!lib_loaded) lib_load() , lib_loaded = TRUE;
	base = gw * patterns_base_h;
	avail = base < maxc ? (maxc - base) / gw : 0;
	rows_s = (lib_n + gw - 1) / gw;
	if (rows_s > avail) rows_s = avail;
	lib_shown = lib_n < rows_s * gw ? lib_n : rows_s * gw;
	rows_h = (hist_n + gw - 1) / gw;
	if (rows_h > avail - rows_s) rows_h = avail - rows_s;
	hist_shown = hist_n < rows_h * gw ? hist_n : rows_h * gw;
	hist_off = hist_n - hist_shown; /* The latest ones are shown */

	lib_first = base;
	lib_cells = rows_s * gw;
	hist_first = base + lib_cells;
	hist_cells = rows_h * gw;
	for (i = 0; i < lib_cells; i++)
	{
		unsigned char *dest = pattern0 + (lib_first + i) * 64;

		if (i < lib_shown) memcpy(dest, lib_pat[i], 64);
		else memset(dest, 0, 64);
	}
	for (i = 0; i < hist_cells; i++)
	{
		unsigned char *dest = pattern0 + (hist_first + i) * 64;

		if (i < hist_shown) memcpy(dest, hist_pat[hist_off + i], 64);
		else memset(dest, 0, 64);
	}
	patterns_grid_h = patterns_base_h + rows_s + rows_h;

	/* The patterns of the session moved: follow them */
	if (old_cells && (hist_first != old_first))
	{
		if ((mem_tool_pat >= old_first) && (mem_tool_pat < old_first + old_cells))
			mem_tool_pat += hist_first - old_first;
		if ((mem_tool_pat_B >= old_first) && (mem_tool_pat_B < old_first + old_cells))
			mem_tool_pat_B += hist_first - old_first;
	}
}

/* Remove entry k from the session patterns */
static void hist_remove(int k)
{
	int i;

	for (i = k; i < hist_n - 1; i++) memcpy(hist_pat[i], hist_pat[i + 1], 64);
	if (hist_n > 0) hist_n--;
}

/* Test/set 0-1 indexed image as new patterns */
int set_patterns(ls_settings *settings)
{
	unsigned char *dest = pattern0, *src = settings->img[CHN_IMAGE];
	int j, l, ll, w = settings->width, h = settings->height;

	/* Check dimensions (2x2..16x16 of 8x8 cells) and depth */
	if ((w % 8) || (w < 8 * 2) || (w > 8 * 16) ||
		(h % 8) || (h < 8 * 2) || (h > 8 * 16) || (settings->bpp != 1))
		return (0); // Forget it
	if (!src) return (-1); // Can try
	if (settings->colors != 2) return (0); // 0-1 it must be

	ll = l = (patterns_grid_w = w / 8) * (patterns_grid_h = h / 8);
	while (l-- > 0)
	{
		for (j = 8; j-- > 0; src += w , dest += 8) memcpy(dest, src, 8);
		src -= ((dest - pattern0) % (w * 8) ? w * 8 : w) - 8;
	}
	patterns_base_h = patterns_grid_h;
	lib_apply();
	return (ll);
}

static int patterns_active(int i);

void mem_pat_update()			// Update indexed and then RGB pattern preview
{
	int i, j, l;

	if (!patterns_grid_w) /* Unpack the XBM */
	{
		unsigned char *src = xbm_patterns_bits, *dest = pattern0;
		int w;

		patterns_grid_w = w = xbm_patterns_width / 8;
		l = w * (patterns_grid_h = xbm_patterns_height / 8);
		while (l-- > 0)
		{
			for (j = 8; j-- > 0; src += w)
				for (i = *src + 0x100; i > 1; i >>= 1) *dest++ = i & 1;
			src -= ((dest - pattern0) % (w * 8 * 8) ? w * 8 : w) - 1;
		}
		patterns_base_h = patterns_grid_h;
		lib_apply();
	}

	/* Set up default Bayer 4x4 patterns */
	if (!mem_pattern) set_master_pattern(NULL);

	if ( mem_img_bpp == 1 )
	{
		mem_col_A24 = mem_pal[mem_col_A];
		mem_col_B24 = mem_pal[mem_col_B];
	}

	/* Set up pattern maps */
	mem_pattern = pattern0 + mem_tool_pat * 8 * 8;
	for (i = 0; i < 8 * 8; i++)
	{
		j = mem_pattern[i];
		mem_col_pat[i] = mem_col_[j];
		mem_col_pat24[i * 3 + 0] = mem_col_24[j].red;
		mem_col_pat24[i * 3 + 1] = mem_col_24[j].green;
		mem_col_pat24[i * 3 + 2] = mem_col_24[j].blue;
	}

	palette_bands_update();

}

/* Pattern rows of the tool windows (see PT_LINE) */
static GtkWidget *pt_w[2];	// The two preview buttons; NULL once destroyed
static GtkWidget *pt_iw[2];	// The two icon buttons (on / off switches); NULL once destroyed

/* Pattern A / B is active when a pattern other than the plain colour is
 * chosen for it, or when an opacity variation is set. Without separate
 * patterns, A stands for the whole pattern, B included */
static int patterns_active(int i)
{
	if (i) return (mem_tool_pat_B || pat_opB < 100);
	return (mem_tool_pat || pat_opA < 100 || pat_ojit > 0 ||
		(!pattern_B && pat_opB < 100));
}

static struct { int pat, op, jit, opB; } pat_saved[2];
static int pat_saved_valid[2];

static int excl_busy;

static void patterns_off(int i)
{
	if (!patterns_active(i)) return;
	if (i)
	{
		pat_saved[1].pat = mem_tool_pat_B; pat_saved[1].op = pat_opB;
		mem_tool_pat_B = 0; pat_opB = 100;
	}
	else
	{
		pat_saved[0].pat = mem_tool_pat; pat_saved[0].op = pat_opA;
		pat_saved[0].jit = pat_ojit; pat_saved[0].opB = pat_opB;
		mem_tool_pat = 0; pat_opA = 100; pat_ojit = 0;
		if (!pattern_B) pat_opB = 100;
	}
	pat_saved_valid[i] = 1;
	mem_pat_update();
	if (!excl_busy) text_paste_refresh(); // The text being pasted
	if (pat_chosen_hook) pat_chosen_hook();
}

static void pattern_generate(void);
static void pat_exclude_gradient(void);
static void patterns_on(int i)
{
	if (!pat_saved_valid[i])
	{
		if (i) choose_pattern_B();
		else pattern_generate();
		return;
	}
	if (i)
	{
		mem_tool_pat_B = pat_saved[1].pat; pat_opB = pat_saved[1].op;
	}
	else
	{
		mem_tool_pat = pat_saved[0].pat; pat_opA = pat_saved[0].op;
		pat_ojit = pat_saved[0].jit;
		if (!pattern_B) pat_opB = pat_saved[0].opB;
	}
	mem_pat_update();
	pat_exclude_gradient(); // The gradient and blend modes are set aside
	text_paste_refresh(); // The text being pasted
	if (pat_chosen_hook) pat_chosen_hook();
}

/* The gradient takes over: the patterns are set aside (they come back with
 * their toggle buttons) */
static int excl_busy;

/* "Colours", "Patterns" or "Gradients" mode, and the blend mode if on */
const char *current_mode_text(void)
{
	static char buf[160];
	const char *base = mem_gradient ? gettext("Gradient mode") :
		(patterns_active(0) || patterns_active(1)) ? gettext("Pattern mode") :
		gettext("Colour mode");

	if (mem_blend) snprintf(buf, sizeof(buf), "%s + %s", base, gettext("Blend"));
	else snprintf(buf, sizeof(buf), "%s", base);
	return (buf);
}

void patterns_all_off(void)
{
	excl_busy = TRUE;
	patterns_off(0);
	patterns_off(1);
	excl_busy = FALSE;
}

/* A pattern is in use: the gradient mode would prevent it from acting */
static void pat_exclude_gradient(void)
{
	if (excl_busy || !(mem_tool_pat || mem_tool_pat_B)) return;
	if (mem_gradient) mode_change(SETB_GRAD, FALSE);
	if (mem_blend) mode_change(SETB_FILT, FALSE);
}

static void pt_refresh(void);

/* Called after a pattern was picked, with the tool windows */
static void pt_picked(void)
{
	pt_refresh();
	pat_exclude_gradient();
	text_paste_refresh(); // The text being pasted takes the new pattern
}

/* Click on the pattern strip of the palette bar */
static void pattern_mode_toggle(void)
{
	if (patterns_active(0) || patterns_active(1)) patterns_all_off();
	else if (pat_saved_valid[0] || pat_saved_valid[1])
	{
		if (pat_saved_valid[0]) patterns_on(0);
		if (pat_saved_valid[1]) patterns_on(1);
	}
	else pattern_generator_open(); // Nothing to turn on yet: make one
}

/* Pattern N drawn W x H pixels, each pattern pixel CELL x CELL, with the
 * colours and opacities, over a light chequered background. The preview of
 * the tool windows and that of the pattern window both use this */
static GdkPixbuf *pt_render(int n, int w, int h, int cell, int ox, int oy)
{
	GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, w, h);
	unsigned char *dest, *pat = pattern0 + n * 8 * 8;
	int x, y, rs, per = 8 * cell;

	if (!pb) return (NULL);
	dest = gdk_pixbuf_get_pixels(pb);
	rs = gdk_pixbuf_get_rowstride(pb);
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			int yy = (((y - oy) % per) + per) % per, xx = (((x - ox) % per) + per) % per;
			int c = pat[((yy / cell) << 3) + (xx / cell)];
			int op = c ? pat_opB : pat_opA;
			int bg = (((x >> 2) + (y >> 2)) & 1) ? 235 : 255;

			dest[y * rs + x * 3 + 0] = (mem_col_24[c].red * op + bg * (100 - op)) / 100;
			dest[y * rs + x * 3 + 1] = (mem_col_24[c].green * op + bg * (100 - op)) / 100;
			dest[y * rs + x * 3 + 2] = (mem_col_24[c].blue * op + bg * (100 - op)) / 100;
		}
	return (pb);
}

static GdkPixbuf *pt_pixbuf(int n)
{
	return (pt_render(n, 56, 20, 2, 0, 0));
}

static void pt_refresh(void)
{
	int i, n[2] = { mem_tool_pat, mem_tool_pat_B };

	for (i = 0; i < 2; i++)
	{
		int on;

		if (!pt_iw[i]) continue;
		on = patterns_active(i);
		/* Pressed = active, raised = inactive */
		gtk_button_set_relief(GTK_BUTTON(pt_iw[i]), on ?
			GTK_RELIEF_NORMAL : GTK_RELIEF_NONE);
		if (on) gtk_widget_set_state_flags(pt_iw[i], GTK_STATE_FLAG_CHECKED, FALSE);
		else gtk_widget_unset_state_flags(pt_iw[i], GTK_STATE_FLAG_CHECKED);
		gtk_widget_set_tooltip_text(pt_iw[i], i ?
			(on ? gettext("Pattern B active: click to switch it off") :
				gettext("Pattern B inactive: click to switch it on")) :
			(on ? gettext("Pattern A active: click to switch it off") :
				gettext("Pattern A inactive: click to switch it on")));
	}

	for (i = 0; i < 2; i++)
	{
		GdkPixbuf *pb;
		GtkWidget *img;

		if (!pt_w[i]) continue;
		if (!(pb = pt_pixbuf(pattern_B ? n[i] : mem_tool_pat))) continue;
		img = gtk_image_new_from_pixbuf(pb);
		g_object_unref(pb);
		gtk_button_set_image(GTK_BUTTON(pt_w[i]), img);
		gtk_button_set_label(GTK_BUTTON(pt_w[i]), "");
		gtk_widget_set_tooltip_text(pt_w[i],
			gettext("Click: choose a pattern. To create one: Edit > Pattern Generator (F2)"));
	}
}

/* Click on a pattern of a tool window: choose among the existing patterns */

/* Pattern generator: builds an 8x8 pattern from a family and a density, then
 * selects it as pattern A. The opacity variations (pat_opA, pat_opB, pat_ojit)
 * are applied by the painting code (memory.c) */
int gen_family, gen_density = 50, gen_period = 1, gen_angle, gen_disp, gen_seed = 1;

static char *gen_fam_txt[] = { _("Ordered dither (Bayer)"), _("Halftone dots"),
	_("Lines"), _("Random noise"), _("Checkerboard"), _("Grid"), _("Bricks"),
	_("Diamonds and squares"), _("Zigzag") };
#define GEN_FAMS 9
static char *gen_per_txt[] = { _("2 pixels (fine)"), _("4 pixels (medium)"), _("8 pixels (coarse)") };
static char *gen_ang_txt[] = { _("Horizontal"), _("Vertical"), _("Diagonal /"), _("Diagonal \\"),
	_("Slope 1:2 /"), _("Slope 1:2 \\"), _("Slope 2:1 /"), _("Slope 2:1 \\") };
#define GEN_ANGS 8
/* The families other than Lines use only two directions, named as fits them */
static char *gen_two_txt[4][2] = {
	{ _("Straight lines"), _("Diagonal lines") },	/* Grid */
	{ _("Horizontal rows"), _("Vertical rows") },	/* Bricks */
	{ _("Diamonds"), _("Squares") },		/* Diamonds and squares */
	{ _("Horizontal"), _("Vertical") } };		/* Zigzag */

static int gen_bayer(int x, int y, int n)	/* Bayer matrix value, n = 2, 4, 8 */
{
	int v = 0, s;

	for (s = 1; s < n; s <<= 1)
	{
		int bx = (x & s) != 0, by = (y & s) != 0;
		v = v * 4 + ((bx << 1) ^ (by * 3));
	}
	return (v);
}

static unsigned gen_hash(int x, int y, int seed)
{
	unsigned h = x * 73856093u ^ y * 19349663u ^ seed * 83492791u;

	h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
	return (h);
}

static void pattern_generate(void)
{
	unsigned char tmp[64], *dest = tmp;
	int x, y, n = 2 << gen_period, dens = gen_density;
	double thr[64];

	for (y = 0; y < 8; y++) for (x = 0; x < 8; x++)
	{
		int cx = x % n, cy = y % n;
		double t;

		switch (gen_family)
		{
		default: /* Bayer */
			t = (gen_bayer(cx, cy, n) + 0.5) / (n * n);
			break;
		case 1: /* Dots: rank by distance to the cell centre */
		{
			double d = (cx - (n - 1) / 2.0) * (cx - (n - 1) / 2.0) +
				(cy - (n - 1) / 2.0) * (cy - (n - 1) / 2.0), r = 0;
			int i, j;

			for (j = 0; j < n; j++) for (i = 0; i < n; i++)
			{
				double e = (i - (n - 1) / 2.0) * (i - (n - 1) / 2.0) +
					(j - (n - 1) / 2.0) * (j - (n - 1) / 2.0);
				if (e < d - 1e-9) r += 1;
				else if (e < d + 1e-9) r += 0.5;
			}
			t = (r + 0.25) / (n * n);
			break;
		}
		case 2: /* Lines */
		{
			int c = gen_angle == 0 ? y : gen_angle == 1 ? x :
				gen_angle == 2 ? x + y : gen_angle == 3 ? x - y + 64 :
				gen_angle == 4 ? x + 2 * y : gen_angle == 5 ? x - 2 * y + 64 :
				gen_angle == 6 ? 2 * x + y : 2 * x - y + 64;
			t = ((c % n) + 0.5) / n;
			break;
		}
		case 3: /* Noise */
			t = ((gen_hash(x, y, gen_seed) & 0xFFFF) + 0.5) / 65536.0;
			break;
		case 4: /* Checkerboard: squares growing from the centre of each block */
		{
			int b = n > 2 ? n / 2 : 1, ux = cx % b, uy = cy % b;
			int p = ((cx / b) + (cy / b)) & 1;
			double r = fabs(ux - (b - 1) / 2.0), r2 = fabs(uy - (b - 1) / 2.0);

			if (r2 > r) r = r2;
			t = 0.5 * p + 0.5 * (2 * r + 0.5) / b;
			break;
		}
		case 5: /* Grid: lines both ways (or both diagonals) */
		{
			int m;

			if (!(gen_angle & 1)) m = cx < cy ? cx : cy;
			else
			{
				int c1 = (x + y) % n, c2 = (x - y + 64) % n;

				m = c1 < c2 ? c1 : c2;
			}
			t = (m + 0.5) / n;
			break;
		}
		case 6: /* Bricks: mortar lines, joints shifted from row to row */
		{
			int b = n > 2 ? n / 2 : 1, m;

			if (!(gen_angle & 1)) m = (y % b) < ((x + (y / b) * b) % n) ?
				(y % b) : ((x + (y / b) * b) % n);
			else m = (x % b) < ((y + (x / b) * b) % n) ?
				(x % b) : ((y + (x / b) * b) % n);
			t = (m + 0.5) / b;
			if (t > 0.9999) t = 0.9999;
			break;
		}
		case 7: /* Diamonds (L1 distance) or concentric squares (max) */
		{
			double c = (n - 1) / 2.0, d, r = 0;
			int i, j, sq = gen_angle & 1;

			d = sq ? fmax(fabs(cx - c), fabs(cy - c)) : fabs(cx - c) + fabs(cy - c);
			for (j = 0; j < n; j++) for (i = 0; i < n; i++)
			{
				double e = sq ? fmax(fabs(i - c), fabs(j - c)) :
					fabs(i - c) + fabs(j - c);

				if (e < d - 1e-9) r += 1;
				else if (e < d + 1e-9) r += 0.5;
			}
			t = (r + 0.25) / (n * n);
			break;
		}
		case 8: /* Zigzag: lines bent by a triangle wave */
		{
			int h = n / 2, c;

			if (!(gen_angle & 1)) c = y + abs((x % n) - h);
			else c = x + abs((y % n) - h);
			t = ((c % n) + 0.5) / n;
			break;
		}
		}
		thr[y * 8 + x] = t;
	}
	for (x = 0; x < 64; x++)
	{
		/* Colour A where the threshold is below the density, else B */
		int v = thr[x] < dens / 100.0 ? 0 : 1;

		if (gen_disp && (int)(gen_hash(x & 7, x >> 3, gen_seed + 977) % 100) < gen_disp)
			v ^= 1;
		dest[x] = v;
	}
	/* The pattern joins those of the session: the one being adjusted is
	 * modified in place, a new one starts after an explicit step */
	if (!hist_live || !hist_n)
	{
		if (hist_n >= HIST_MAX) hist_remove(0);
		hist_n++;
		hist_live = TRUE;
	}
	memcpy(hist_pat[hist_n - 1], tmp, 64);
	lib_apply();
	if (hist_shown > 0) mem_tool_pat = hist_first + hist_shown - 1;
	else /* No room in the grid: spare slot */
	{
		memcpy(pattern0 + (EXT_PATTERNS - 1) * 64, tmp, 64);
		mem_tool_pat = EXT_PATTERNS - 1;
	}
	mem_pat_update();
	if (pat_chosen_hook) pat_chosen_hook();
}

typedef struct {
	char *wname;
	void **pv, **w_fam, **w_den, **w_per, **w_ang, **w_follow;
	void **b_choA, **b_choB, **b_del, **b_col;
} gen_dd;

static gen_dd *gen_cur;		// The open window, if any

static void gen_noop(gen_dd *dt, void **wdata, int what, void **where)
{
}

/* Preview: the pattern A with its colours and opacities, repeated */
static void gen_preview(gen_dd *dt)
{
	GdkPixbuf *pb;

	if (!dt || !dt->pv || !dt->pv[0]) return;
	/* Delete is for the patterns of the user only (saved, or of the session) */
	if (dt->b_del && dt->b_del[0])
	{
		int k = mem_tool_pat - lib_first;

		gtk_widget_set_sensitive(GTK_WIDGET(dt->b_del[0]),
			((mem_tool_pat >= hist_first) && (mem_tool_pat < hist_first + hist_shown)) ||
			((k >= 0) && (k < lib_shown)));
	}
	/* Each pixel of the pattern is as large as set by the pattern size */
	if (!(pb = pt_render(mem_tool_pat, 192, 96, 3 * (pat_scale > 0 ? pat_scale : 1),
		3 * pat_ox, 3 * pat_oy))) return;
	gtk_button_set_image(GTK_BUTTON(dt->pv[0]), gtk_image_new_from_pixbuf(pb));
	gtk_button_set_always_show_image(GTK_BUTTON(dt->pv[0]), TRUE);
	g_object_unref(pb);
	gtk_button_set_label(GTK_BUTTON(dt->pv[0]), "");
	gtk_button_set_relief(GTK_BUTTON(dt->pv[0]), GTK_RELIEF_NONE);
}

static void gen_hook(void)
{
	pat_exclude_gradient();
	if (hist_live && (!hist_shown || (mem_tool_pat != hist_first + hist_shown - 1)))
		hist_live = FALSE; /* Another pattern was picked */
	pt_refresh();
	gen_preview(gen_cur);
	text_paste_refresh();
}

static int gen_busy;	// Values being set by the program, not by the user

/* The Direction list follows the family: Lines uses the 8 directions, four
 * families only two (named for them), the other four ignore it (greyed) */
static int gen_shown_fam = -1;

static void gen_ang_update(gen_dd *dt)
{
	GtkComboBoxText *cb;
	int i, two = gen_family >= 5 && gen_family <= 8, n = two ? 2 : GEN_ANGS;

	if (!dt || !dt->w_ang || !dt->w_ang[0]) return;
	cb = GTK_COMBO_BOX_TEXT(dt->w_ang[0]);
	if (two) gen_angle &= 1;
	gen_busy = TRUE;
	gtk_combo_box_text_remove_all(cb);
	for (i = 0; i < n; i++)
	{	/* The id carries the index: it is what the dialog reads back */
		char id[2] = { i, 0 };

		gtk_combo_box_text_append(cb, id, gettext(two ?
			gen_two_txt[gen_family - 5][i] : gen_ang_txt[i]));
	}
	gtk_combo_box_set_active(GTK_COMBO_BOX(cb), gen_angle);
	gtk_widget_set_sensitive(GTK_WIDGET(cb), two || gen_family == 2);
	gen_busy = FALSE;
	gen_shown_fam = gen_family;
}

/* The look of the pattern changes (size, offsets, opacities) */
static void gen_live_view(gen_dd *dt, void **wdata, int what, void **where)
{
	if (gen_busy) return;
	run_query(wdata);
	pt_refresh();
	gen_preview(dt);
	text_paste_refresh();
}

/* The pattern itself changes (family, density, structure, direction...) */
static void gen_live_shape(gen_dd *dt, void **wdata, int what, void **where)
{
	if (gen_busy) return;
	run_query(wdata);
	if (gen_family != gen_shown_fam) gen_ang_update(dt);
	pattern_generate();	// Selects it and refreshes the preview
}

static void gen_choose_a(gen_dd *dt, void **wdata, int what, void **where)
{
	choose_pattern(0);
}

static void gen_choose_b(gen_dd *dt, void **wdata, int what, void **where)
{
	choose_pattern_B();
}

/* Select pattern A and show it everywhere */
static void gen_select(int n)
{
	mem_tool_pat = n;
	update_stuff(UPD_PAT);
	mem_pat_update();
	if (pat_chosen_hook) pat_chosen_hook();
}

static void gen_save(gen_dd *dt, void **wdata, int what, void **where)
{
	unsigned char cur[64];
	int i;

	memcpy(cur, pattern0 + mem_tool_pat * 64, 64);
	for (i = 0; i < lib_n; i++) /* Already there */
		if (!memcmp(lib_pat[i], cur, 64))
		{
			if (i < lib_shown) gen_select(lib_first + i);
			return;
		}
	if (lib_n >= LIB_MAX)
	{
		alert_box(_("Error"), _("The pattern library is full."), NULL);
		return;
	}
	if ((mem_tool_pat >= hist_first) && (mem_tool_pat < hist_first + hist_shown))
		hist_remove(hist_off + mem_tool_pat - hist_first); /* Now saved */
	hist_live = FALSE;
	memcpy(lib_pat[lib_n++], cur, 64);
	lib_save();
	lib_apply();
	if (lib_n <= lib_shown) gen_select(lib_first + lib_n - 1);
	else alert_box(_("Error"), _("No more room in the pattern grid: the pattern is saved but not shown."), NULL);
}

static void gen_delete(gen_dd *dt, void **wdata, int what, void **where)
{
	int i, k = mem_tool_pat - lib_first;

	if ((mem_tool_pat >= hist_first) && (mem_tool_pat < hist_first + hist_shown))
	{
		/* A pattern of the session: just forget it */
		hist_remove(hist_off + mem_tool_pat - hist_first);
		hist_live = FALSE;
		lib_apply();
		if (mem_tool_pat_B >= patterns_grid_w * patterns_grid_h) mem_tool_pat_B = 0;
		gen_select(0);
		return;
	}
	if ((k < 0) || (k >= lib_shown))
	{
		alert_box(_("Error"), _("The pattern A is not one of your saved patterns."), NULL);
		return;
	}
	int old_shown = lib_shown;

	for (i = k; i < lib_n - 1; i++) memcpy(lib_pat[i], lib_pat[i + 1], 64);
	lib_n--;
	lib_save();
	/* The saved patterns after the deleted one move down */
	if (mem_tool_pat_B == lib_first + k) mem_tool_pat_B = 0;
	else if ((mem_tool_pat_B > lib_first + k) && (mem_tool_pat_B < lib_first + old_shown))
		mem_tool_pat_B--;
	lib_apply();
	if (mem_tool_pat_B >= patterns_grid_w * patterns_grid_h) mem_tool_pat_B = 0;
	gen_select(0);
}

static void gen_none(gen_dd *dt, void **wdata, int what, void **where)
{
	patterns_off(0);
	patterns_off(1);
}

static void gen_close(gen_dd *dt, void **wdata, int what, void **where)
{
	gen_cur = NULL;
	hist_live = FALSE;
	run_query(wdata);
	pt_refresh();	// The opacities may have changed
	text_paste_refresh();
	run_destroy(wdata);
}

static void gen_mix(gen_dd *dt, void **wdata, int what, void **where)
{
	/* A whole new random pattern: family, density, size, direction;
	 * the dispersion and the opacities stay as set */
	run_query(wdata);
	hist_live = FALSE; /* A new pattern of the session */
	gen_seed = (gen_seed * 1103515245u + 12345) & 0x7FFFFFFF;
	gen_family = gen_hash(1, 2, gen_seed) % GEN_FAMS;
	gen_density = 10 + gen_hash(3, 4, gen_seed) % 81;
	gen_period = gen_hash(5, 6, gen_seed) % 3;
	gen_angle = gen_hash(7, 8, gen_seed) % GEN_ANGS;
	/* Show the new values in place: the window does not move */
	gen_busy = TRUE;
	cmd_set(dt->w_fam, gen_family);
	cmd_set(dt->w_den, gen_density);
	cmd_set(dt->w_per, gen_period);
	cmd_set(dt->w_ang, gen_angle);
	gen_busy = FALSE;
	gen_ang_update(dt);
	pattern_generate();
	gen_preview(dt);
}

static unsigned gen_col_key(void)
{
	return (((mem_col_24[0].red << 16) | (mem_col_24[0].green << 8) | mem_col_24[0].blue) ^
		(((mem_col_24[1].red << 16) | (mem_col_24[1].green << 8) | mem_col_24[1].blue) * 31u));
}

static unsigned gen_col_seen;
static guint gen_col_tmo;

/* The Colour Editor changes A / B while the generator stays open */
static gboolean gen_col_poll(gpointer data)
{
	if (!gen_cur)
	{
		gen_col_tmo = 0;
		return (FALSE);
	}
	if (gen_col_key() != gen_col_seen)
	{
		gen_col_seen = gen_col_key();
		pt_refresh();
		gen_preview(gen_cur);
	}
	return (TRUE);
}

static void gen_colours(gen_dd *dt, void **wdata, int what, void **where)
{
	if (!mem_img[CHN_IMAGE]) return;
	gen_col_seen = gen_col_key();
	if (!gen_col_tmo) gen_col_tmo = threads_timeout_add(250, gen_col_poll, NULL);
	colour_selector(COLSEL_EDIT_AB);
}

#define WBbase gen_dd
static void *gen_code[] = {
	WINDOWpm(wname),
	REF(pv), BUTTON(" ", gen_noop),
	TABLE(2, 11),
	TLLABEL(_("Pattern size"), 0, 0),
	TLSPINSLIDEvs(pat_scale, 1, 8, 1, 0), EVENT(CHANGE, gen_live_view),
	TLLABEL(_("Pattern offset X"), 0, 1),
	TLSPINSLIDEvs(pat_ox, 0, 63, 1, 1), EVENT(CHANGE, gen_live_view),
	TLLABEL(_("Pattern offset Y"), 0, 2),
	TLSPINSLIDEvs(pat_oy, 0, 63, 1, 2), EVENT(CHANGE, gen_live_view),
	TLLABEL(_("Family"), 0, 3),
	REF(w_fam), TLOPTvle(gen_fam_txt, GEN_FAMS, gen_family, gen_live_shape, 1, 3, 1),
	TLLABEL(_("Density of colour A (%)"), 0, 4),
	REF(w_den), TLSPINSLIDEvs(gen_density, 10, 90, 1, 4), EVENT(CHANGE, gen_live_shape),
	TLLABEL(_("Structure size"), 0, 5),
	REF(w_per), TLOPTvle(gen_per_txt, 3, gen_period, gen_live_shape, 1, 5, 1),
	TLLABEL(_("Direction"), 0, 6),
	REF(w_ang), TLOPTvle(gen_ang_txt, GEN_ANGS, gen_angle, gen_live_shape, 1, 6, 1),
	TLLABEL(_("Dispersion (%)"), 0, 7),
	TLSPINSLIDEvs(gen_disp, 0, 100, 1, 7), EVENT(CHANGE, gen_live_shape),
	TLLABEL(_("Opacity of colour A (%)"), 0, 8),
	TLSPINSLIDEvs(pat_opA, 0, 100, 1, 8), EVENT(CHANGE, gen_live_view),
	TLLABEL(_("Opacity of colour B (%)"), 0, 9),
	TLSPINSLIDEvs(pat_opB, 0, 100, 1, 9), EVENT(CHANGE, gen_live_view),
	TLLABEL(_("Random opacity variation (%)"), 0, 10),
	TLSPINSLIDEvs(pat_ojit, 0, 100, 1, 10), EVENT(CHANGE, gen_live_view),
	WDONE,
	REF(w_follow), CHECKv(_("Pattern starts with the stroke"), pat_follow),
	HSEP,
	EQBOX,
	REF(b_choA), BUTTON(_("Choose pattern A..."), gen_choose_a),
	REF(b_choB), BUTTON(_("Choose pattern B..."), gen_choose_b),
	BUTTON(_("Random draw"), gen_mix),
	REF(b_col), BUTTON(" ", gen_colours),
	WDONE,
	EQBOX,
	BUTTON(_("Save pattern"), gen_save),
	REF(b_del), BUTTON(_("Delete pattern"), gen_delete),
	WDONE,
	EQBOX,
	BUTTON(_("No pattern (plain colours)"), gen_none),
	CANCELBTN(_("Validate"), gen_close),
	WSHOW
};
#undef WBbase

void pattern_generator_open(void)
{
	if (gen_cur) return; // Already open
	mode_pure_opacity();
	pt_click_gen(NULL, NULL, 0, NULL);
}

static void pt_click_gen(void *dt, void **wdata, int what, void **where)
{
	gen_dd tdata;
	void **gw;

	memset(&tdata, 0, sizeof(tdata));
	if (gen_density < 10) gen_density = 10;
	if (gen_density > 90) gen_density = 90;
	tdata.wname = gettext("Pattern generator");
	gw = run_create_(gen_code, &tdata, sizeof(tdata), script_cmds);
	if (!gw) return;
	gen_cur = GET_DDATA(gw);
	hist_live = FALSE;
	button_coledit_icon(gen_cur->b_col, gettext("Colour Editor: colours A and B"));
	if (gen_cur->b_col && gen_cur->b_col[0])
		gtk_button_set_always_show_image(GTK_BUTTON(gen_cur->b_col[0]), TRUE);

	/* One pattern for A and B, or one for each (preferences) */
	if (!pattern_B)
	{
		if (gen_cur->b_choB && gen_cur->b_choB[0])
			gtk_widget_set_no_show_all(GTK_WIDGET(gen_cur->b_choB[0]), TRUE),
			gtk_widget_hide(GTK_WIDGET(gen_cur->b_choB[0]));
		if (gen_cur->b_choA && gen_cur->b_choA[0])
			gtk_button_set_label(GTK_BUTTON(gen_cur->b_choA[0]),
				gettext("Choose pattern..."));
	}
	if (gen_cur->w_follow && gen_cur->w_follow[0])
		gtk_widget_set_tooltip_text(GTK_WIDGET(gen_cur->w_follow[0]),
			gettext("Unchecked: the pattern is fixed to the image, so that strokes join up. Checked: the pattern starts again at the beginning of each stroke. Only seen when painting."));
	gen_ang_update(gen_cur);
	pat_chosen_hook = gen_hook;
	/* No pattern in use: the window shows a real one, not the plain colour */
	if (!patterns_active(0) && !patterns_active(1))
	{
		if (pat_saved_valid[0]) patterns_on(0);
		else pattern_generate();
	}
	gen_preview(gen_cur);
}

/* Colour swatches of the tool windows */
static GtkWidget *pc_w[2];	// The two swatch buttons; NULL once destroyed
static unsigned pc_seen[2];
static guint pc_tmo;

static unsigned pc_key(int i)
{
	return ((mem_col_24[i].red << 16) | (mem_col_24[i].green << 8) | mem_col_24[i].blue);
}

static void pc_refresh(void)
{
	int i;

	for (i = 0; i < 2; i++)
	{
		GdkPixbuf *pb;
		unsigned char *dest;
		int x, y, rs;

		pc_seen[i] = pc_key(i);
		if (!pc_w[i]) continue;
		if (!(pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 24, 20))) continue;
		dest = gdk_pixbuf_get_pixels(pb);
		rs = gdk_pixbuf_get_rowstride(pb);
		for (y = 0; y < 20; y++)
			for (x = 0; x < 24; x++)
			{
				int edge = (x == 0) || (y == 0) || (x == 23) || (y == 19);

				dest[y * rs + x * 3 + 0] = edge ? 64 : mem_col_24[i].red;
				dest[y * rs + x * 3 + 1] = edge ? 64 : mem_col_24[i].green;
				dest[y * rs + x * 3 + 2] = edge ? 64 : mem_col_24[i].blue;
			}
		gtk_button_set_image(GTK_BUTTON(pc_w[i]), gtk_image_new_from_pixbuf(pb));
		g_object_unref(pb);
		gtk_button_set_label(GTK_BUTTON(pc_w[i]), "");
		gtk_button_set_always_show_image(GTK_BUTTON(pc_w[i]), TRUE);
	}
}

/* The Colour Editor changes the colours while this window stays open */
static gboolean pc_poll(gpointer data)
{
	if (!pc_w[0] && !pc_w[1])
	{
		pc_tmo = 0;
		return (FALSE);
	}
	if ((pc_key(0) != pc_seen[0]) || (pc_key(1) != pc_seen[1]))
	{
		pc_refresh();
		pt_refresh();
	}
	return (TRUE);
}

static void pc_click_a(void *dt, void **wdata, int what, void **where)
{
	if (mem_img[CHN_IMAGE]) colour_selector_ab(0);
}

static void pc_click_b(void *dt, void **wdata, int what, void **where)
{
	if (mem_img[CHN_IMAGE]) colour_selector_ab(1);
}

static void pc_icons(void)
{
	int i;

	for (i = 0; i < 2; i++)
	{
		pc_w[i] = (pc_b[i] && pc_b[i][0]) ? GTK_WIDGET(pc_b[i][0]) : NULL;
		if (!pc_w[i]) continue;
		g_object_add_weak_pointer(G_OBJECT(pc_w[i]), (gpointer *)(pc_w + i));
		gtk_widget_set_tooltip_text(pc_w[i], gettext(i ? "Colour B: click to edit" : "Colour A: click to edit"));
		gtk_widget_set_can_focus(pc_w[i], FALSE);
	}
	pc_refresh();
	if (!pc_tmo) pc_tmo = threads_timeout_add(250, pc_poll, NULL);
}

static void tm_coledit(void *dt, void **wdata, int what, void **where)
{
	colour_selector(COLSEL_EDIT_AB); // A / B, without leaving
}

static void pt_icons(void)
{
	pc_icons();
	button_coledit_icon(tm_ce, gettext("Colour Editor"));
	int i;


	for (i = 0; i < 2; i++)
	{
		pt_w[i] = (pt_b[i] && pt_b[i][0]) ? GTK_WIDGET(pt_b[i][0]) : NULL;
		if (pt_w[i]) g_object_add_weak_pointer(G_OBJECT(pt_w[i]),
			(gpointer *)(pt_w + i));
		tp_icon(pt_ic[i], xpm_pattern_xpm, gettext(i ? "Pattern B" : "Pattern A"));
		pt_iw[i] = (pt_ic[i] && pt_ic[i][0]) ? GTK_WIDGET(pt_ic[i][0]) : NULL;
		if (pt_iw[i]) g_object_add_weak_pointer(G_OBJECT(pt_iw[i]),
			(gpointer *)(pt_iw + i));
		if (pt_ic[i] && pt_ic[i][0])
		{	/* same look as the size/flow/opacity icons: no stretching */
			GtkWidget *w = GTK_WIDGET(pt_ic[i][0]);
			GtkWidget *par = gtk_widget_get_parent(w);
			if (GTK_IS_BOX(par)) gtk_box_set_child_packing(GTK_BOX(par),
				w, FALSE, FALSE, 0, GTK_PACK_START);
			gtk_widget_set_halign(w, GTK_ALIGN_START);
			gtk_widget_set_can_focus(w, FALSE);
		}
		if (pt_w[i]) gtk_widget_set_tooltip_text(pt_w[i],
			gettext(i ? "Pattern B" : "Pattern A"));
		/* B only exists with "Separate patterns for A & B" */
		if (i && !pattern_B)
		{
			if (pt_ic[i] && pt_ic[i][0]) gtk_widget_hide(GTK_WIDGET(pt_ic[i][0]));
			if (pt_w[i]) gtk_widget_hide(pt_w[i]);
		}
	}
	pat_chosen_hook = pt_picked;
	pt_refresh();
}

static void colour_band_update(void)
{
	int i;

	/* Left half: colour A, right half: colour B */
	for (i = 0; i < GP_WIDTH * GP_HEIGHT; i++)
	{
		png_color *c = (i % GP_WIDTH) < GP_WIDTH / 2 ? &mem_col_A24 : &mem_col_B24;

		col_prev[i * 3 + 0] = c->red;
		col_prev[i * 3 + 1] = c->green;
		col_prev[i * 3 + 2] = c->blue;
	}
	band_finish(col_prev, GP_WIDTH, GP_HEIGHT,
		!mem_gradient && !mem_blend && !patterns_active(0) && !patterns_active(1),
		gettext("Colour"));
}

static void pattern_band_update(void)
{
	int i, j, l;

	for (i = 0; i < GP_HEIGHT; i++)
	for (j = 0; j < GP_WIDTH; j++)
	{
		unsigned char *d = pat_prev + (i * GP_WIDTH + j) * 3;

		l = ((i & 7) * 8 + (j & 7)) * 3;
		d[0] = mem_col_pat24[l + 0];
		d[1] = mem_col_pat24[l + 1];
		d[2] = mem_col_pat24[l + 2];
	}
	band_finish(pat_prev, GP_WIDTH, GP_HEIGHT, patterns_active(0) || patterns_active(1), gettext("Pattern"));
}

/* Colour A blended over a ramp from black to white, with the blend mode */
static void ts_update_blend(void)
{
	unsigned char bg[GP_WIDTH * 3], fg[GP_WIDTH * 3], res[GP_WIDTH * 3];
	int i, j;

	for (i = 0; i < GP_WIDTH; i++)
	{
		bg[i * 3] = bg[i * 3 + 1] = bg[i * 3 + 2] = i * 255 / (GP_WIDTH - 1);
		fg[i * 3 + 0] = mem_col_A24.red;
		fg[i * 3 + 1] = mem_col_A24.green;
		fg[i * 3 + 2] = mem_col_A24.blue;
	}
	memcpy(res, fg, sizeof(res));
	if (blend_mode & BLEND_MMASK) /* Normal: the plain colour */
		blend_preview_row(res, bg, fg, GP_WIDTH, blend_mode & (BLEND_MMASK | BLEND_REVERSE));
	for (j = 0; j < GP_HEIGHT; j++) memcpy(bld_prev + j * GP_WIDTH * 3, res, sizeof(res));
	band_finish_col(bld_prev, GP_WIDTH, GP_HEIGHT, mem_blend, 0, 120, 255, gettext("Blend"));
}

static void palette_bands_update(void)
{
	colour_band_update();
	pattern_band_update();
	ts_update_blend();
	if (drawing_col_prev && drawing_col_prev[0]) cmd_repaint(drawing_col_prev);
	if (pat_view && pat_view[0]) cmd_repaint(pat_view);
	if (bld_view && bld_view[0]) cmd_repaint(bld_view);
}

void update_top_swatch()			// Colour A, and the bands that depend on it
{
	palette_bands_update();
}
