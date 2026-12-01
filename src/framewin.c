/*	framewin.c
	Simple frame-per-layer animation editor: every layer, the first
	one (layer 0, the reference) included, is one frame, with its own delay. Preview, and export
	to animated WebP, GIF, JPEG XL and video.

	This file is part of mtPaint.

	mtPaint is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.
*/

#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <zlib.h>
#include <glib/gstdio.h>

#include "global.h"

#include "mygtk.h"
#include "memory.h"
#include "vcode.h"
#include "ani.h"
#include "png.h"
#include "mainwindow.h"
#include "otherwindow.h"
#include "canvas.h"
#include "viewer.h"
#include "layer.h"
#include "inifile.h"
#include "mtlib.h"
#include "wu.h"
#include "framewin.h"
#include "audio.h"
#include "music.h"
#include "shifter.h"

/* Marks the texts of the V-code scripts: they are translated when the window is made */
#ifndef N_
#define N_(X) X
#endif

#if defined(U_WEBP) && defined(U_WEBPMUX)
#include <webp/encode.h>
#include <webp/mux.h>
#define HAVE_WEBP_ANIM 1
#endif

#ifdef U_JXL
#include <jxl/encode.h>
#endif

#ifdef U_AVIF
#include <avif/avif.h>
#endif

#define THUMB_W 96
#define THUMB_H 72
#define PREV_W 640
#define PREV_H 420

/* Both modes are available, each from its own entry of the Layers menu (the
 * mode list in the window stays hidden). Set ANIM_SLIDE_ENABLED to 0 to switch
 * "One layer per image" off again: files are then always opened in the other
 * mode */
#define ANIM_SLIDE_ENABLED 0
#define FRAMES_MODE_DEFAULT FRAMES_STAY

int frames_bg = TRUE;
int frames_fixbg = FALSE;	/* One layer per image: layer 0 stays under every image */
int frames_mode = FRAMES_MODE_DEFAULT;	/* One layer per image / layers stay */
int frames_cn = 0;			/* "Layers stay": total images, 0 = automatic */

void frames_cn_set(int v, const char *where)
{
	frames_cn = v;
}
int frames_cdelay = STAY_DELAY_DEF;	/* "Layers stay": delay of every image, ms */

/* The two modes share the resting position, opacity and zoom of the layers.
 * Leaving a mode puts its values aside; entering the other one brings back
 * its own, or starts from neutral values if it has none yet */
typedef struct {
	int valid, n;
	int x[MAX_LAYERS + 2], y[MAX_LAYERS + 2], op[MAX_LAYERS + 2], zm[MAX_LAYERS + 2];
} mode_save;
static mode_save msv[2];
static int mode_known;	/* A mode was already in use: changing it resets */
/* Positions of the layers when the editor was first opened: the "Initial"
 * button of "one layer per image" brings a layer back there */
static int ini_x[MAX_LAYERS + 2], ini_y[MAX_LAYERS + 2], ini_ok;

/* The audio track belongs to the composition: it is saved in the layers file */
static char *comp_audio;
static void audio_comp_reset(void);

void frames_defaults(void)
{
	audio_comp_reset();
	memset(msv, 0, sizeof(msv));
	mode_known = FALSE;
	ini_ok = FALSE;
	frames_bg = TRUE;
	frames_fixbg = FALSE;
	frames_mode = FRAMES_MODE_DEFAULT;
	frames_cn_set(0, "frames_defaults");
	frames_cdelay = STAY_DELAY_DEF;
}

/* One image of the animation: layer K, sub-step J of M in-between images */
typedef struct {
	int k, j, m, delay;
} fstep;

typedef struct {
	void **dd;		/* The V-code content (a box) */
	void **host;		/* The V-code window holding it, when not docked */
	GtkWidget *content, *dockbtn;
	int docked;
	GtkWidget *win, *image, *info, *audiobtn, *play, *total, *bgchk, *loopchk,
		*alld, *status, *trlab, *trmode, *trn, *trease, *trall,
		*trbox, *arbox, *optw[4],
		*arlab, *argone, *arstart, *ardur, *ardurms, *arld, *arease, *arx, *ary, *arop, *artotal,
		*ardelay, *arend, *aex, *aey, *stw[2], *stw2, *ardurt, *fmtcmb, *fmtadd, *fmtdel, *strst, *rngbtn, *solochk, *ghostchk, *animlab,
		*rowlab[4], *wpchk[2], *wpimg[2], *wpx[2], *wpy[2], *wpop[2], *stimg, *enimg,
		*arsc, *arzm, *wpsc[2], *arrs, *arrt, *wprt[2],
		*spbox, *splab, *spx, *spy, *spo, *spz;	/* "One layer per image" panel */
	int sel;
	fstep *steps;
	int ns, first[MAX_LAYERS + 2];
	unsigned char *buf;	/* w * h * 3 colour, then w * h alpha */
	int w, h, n, cur, playing, loop, busy, lock;
	int pw, ph;		/* Size of the preview area */
	int rnglock, ww, wh;	/* wh/ww: window size, saved on exit */
	int solo;		/* Preview only: selected layer alone */
	int ghost;		/* ... with the other layers shown faded (reference only) */
	int r0, r1;		/* Playing only images r0..r1 (0 = all) */
	guint timer;
} fwin_data;

static fwin_data *fw;

///	HELPERS

/* Frame around the cell of the layer being worked on, in the strip */
static void frm_init_css(void)
{
	static int done;
	GtkCssProvider *p;

	if (done) return;
	done = 1;
	p = gtk_css_provider_new();
	gtk_css_provider_load_from_data(p,
		".frm-cell { border: 2px solid transparent; border-radius: 4px; padding: 2px; }"
		".frm-cell.frm-sel { border-color: #3584e4; background-color: rgba(53, 132, 228, 0.18); }"
		".frm-cell.frm-pick { background-color: rgba(229, 165, 10, 0.35); }",
		-1, NULL);
	gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
		GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(p);
}

/* In the strip, frame K is layer K - 1: layer 0, the reference of all the
 * others, comes first. "One layer per image": each layer alone makes an
 * image. "Layers stay": layer 0 is the background and has no animation */
static int bg_fixed(void)
{
	return ((frames_mode == FRAMES_SLIDE) && frames_fixbg && (layers_total >= 1));
}

/* With a fixed background layer 0 is no image: the strip starts at layer 1 */
static int nframes(void)
{
	return (bg_fixed() ? layers_total : layers_total + 1);
}

static int flayer(int k)
{
	return (bg_fixed() ? k : k - 1);
}

static int frame_delay(int k)
{
	int d = layer_table[flayer(k)].delay;

	return (d >= FRAME_DELAY_MIN ? d : FRAME_DELAY_DEF);
}

/* Icons of the editor (20x20): validation, validation for all, magnifier.
 * The others (opacity, centre, delete channels) are the program's own */
/* XPM */
static char *fw_xpm_apply[] = {
"20 20 10 1",
" 	c None",
"a	c #184818",
"b	c #186030",
"c	c #187848",
"d	c #189048",
"e	c #184830",
"f	c #30A848",
"g	c #30A860",
"h	c #309048",
"i	c #187830",
"                    ",
"                ab  ",
"               bcdb ",
"              ecfghe",
"             eifhfhe",
"            ebfffhb ",
"            bhfffb  ",
"  ba       bhfhfia  ",
" bcdb     bhfhfca   ",
"acgfhb   bifhfhb    ",
"acfhfhb bifffhb     ",
" bhfhfhbbhffhb      ",
"  bhfhfhhfffi       ",
"   bhfhffhfia       ",
"    bhfhhfhe        ",
"     bhffhb         ",
"      bcdb          ",
"       ee           ",
"                    ",
"                    "
};
/* XPM */
static char *fw_xpm_applyall[] = {
"20 20 25 1",
" 	c None",
"a	c #787878",
"b	c #A8A8A8",
"c	c #909090",
"d	c #F0F0F0",
"e	c #D8D8D8",
"f	c #C0C0C0",
"g	c #D8F0F0",
"h	c #184818",
"i	c #186030",
"j	c #789078",
"k	c #187830",
"l	c #30A860",
"m	c #309048",
"n	c #A8C0C0",
"o	c #30A848",
"p	c #307848",
"q	c #306030",
"r	c #189048",
"s	c #487860",
"t	c #607860",
"u	c #609060",
"v	c #78A890",
"w	c #306048",
"x	c #187848",
"                    ",
"       abbbbbbbbc   ",
"       bdeddddedb   ",
"       cffffffeeb   ",
"    abbbbbbbbcfeb   ",
"    bdeeeeeedbfdb   ",
"    cffffffeebfgbhii",
" abbbbbbbbcfebfdjklm",
" bdeeeeeedbfebfnioom",
" beeeeeeeebfebbpmook",
" beeeeefeebfebqrookh",
" beeefpisebfdtklomh ",
" beeeuklksbevklomi  ",
" beeeuklokwjkoomi   ",
" beeefqklokimooi    ",
" bdeedeproomook     ",
" cbbbbbcimoooxh     ",
"         imomi      ",
"          iii       ",
"                    "
};
/* XPM */
static char *fw_xpm_zoom[] = {
"20 20 23 1",
" 	c None",
"a	c #303030",
"b	c #607878",
"c	c #A8A8C0",
"d	c #C0D8F0",
"e	c #A8C0D8",
"f	c #787890",
"g	c #90A8A8",
"h	c #D8F0FF",
"i	c #606060",
"j	c #90A8C0",
"k	c #181818",
"l	c #C0D8FF",
"m	c #9090A8",
"n	c #301818",
"o	c #484860",
"p	c #484848",
"q	c #C0F0FF",
"r	c #789090",
"s	c #A8C0C0",
"t	c #604830",
"u	c #604818",
"v	c #603018",
"                    ",
"       a            ",
"    aaaaaaa         ",
"   aabcdefaa        ",
"  aaghdiehjaa       ",
"  abhdekjlhfa       ",
"  acdecameeeaa      ",
" aadikaaanodpa      ",
"  aeejmafjceaa      ",
"  afhlenjqhra       ",
"  aajheochsaa       ",
"   aafederaatu      ",
"    aaapaaatvuv     ",
"      aaa  vuvuv    ",
"            vuvuv   ",
"             vuvuv  ",
"              vuvuv ",
"               uuuv ",
"                uv  ",
"                    "
};

extern char *xpm_opac_xpm[], *xpm_centre_xpm[], *xpm_fx_chandelete_xpm[];

static GtkWidget *fw_image(char **xpm)
{
	GdkPixbuf *pb = gdk_pixbuf_new_from_xpm_data((const char **)xpm), *sc;
	GtkWidget *img;

	if (!pb) return (gtk_image_new());
	if ((gdk_pixbuf_get_width(pb) != 20) || (gdk_pixbuf_get_height(pb) != 20))
	{
		sc = gdk_pixbuf_scale_simple(pb, 20, 20, GDK_INTERP_BILINEAR);
		g_object_unref(pb);
		pb = sc;
	}
	img = gtk_image_new_from_pixbuf(pb);
	g_object_unref(pb);
	return (img);
}

static GtkWidget *fw_button(char **xpm, const char *tip)
{
	GtkWidget *b = gtk_button_new();

	gtk_button_set_image(GTK_BUTTON(b), fw_image(xpm));
	gtk_button_set_always_show_image(GTK_BUTTON(b), TRUE);
	gtk_widget_set_tooltip_text(b, tip);
	return (b);
}

/* Help: how the durations are worked out */
static const struct { char kind; const char *text; } help_hl[] = {
	{ 't', "How the durations are calculated" },
	{ 'p', "An animation is a series of images. Each image stays on screen for a certain time, its delay. The total duration is the sum of these delays." },
	{ 'h', "One layer per image" },
	{ 'p', "Each layer is one image. You set the delay of each image (\"All delays\" gives the same delay to all of them). Total duration = number of layers x delay. Example: 7 images x 250 ms = 1.75 s." },
	{ 'h', "Layers stay" },
	{ 'p', "The layers arrive and move over several images. You set the total number of images, the delay of each image and, for each layer, its starting image and the number of images of its travel. Total duration = total images x delay. Example: 120 images x 250 ms = 30 s." },
	{ 'p', "A layer can have a delay of its own. Where several layers move at the same time, the image takes the shortest delay, so that the quickest movement stays smooth. The images where no layer moves keep the general delay." },
	{ 'p', "Changing the total only adds or removes a margin after the last layer: the layers are not moved, unless the new total would cut into them." },
	{ 'p', "Each layer arrives and then stays on screen until the end of the animation. With \"Disappears after image\" set, it is shown up to that image included and disappears at once; it cannot disappear before the end of its movement. 0 means it stays to the end." },
	{ 'p', "Each layer has a zoom at the start of its movement and a zoom on arrival (percent, around the centre of the layer), and two optional intermediate points. The zoom of \"One layer per image\" and the one of \"Layers stay\" are independent: each mode keeps its own values when you switch." },
	{ 'p', "Space starts or stops the playback." },
	{ 'h', "Ad formats" },
	{ 'p', "A format only sets values. One layer per image: it sets the delay, and the number of images is the number of layers. Layers stay: it sets the delay and the total, and the layers are spread in proportion over this length. Changing one of these values afterwards puts the format back to Free." },
	{ 'p', "The + button next to the list keeps the present delay and length (the delay only in One layer per image) under a name of your choice; the format then appears in the list. The - button deletes the selected format of your own." },
	{ 'h', "Heavy animations" },
	{ 'p', "Once decoded, every image takes width x height x 4 bytes of memory in the viewer that plays it. A large animation (for example 1500 x 833 pixels over 125 images, about 600 MB) can be slow to load or stop some viewers. Reducing the size of the image (Image > Scale Canvas, with Proportional ticked) makes it much lighter." }
};

#define HELP_N 16
typedef struct {
	char *txt[HELP_N];
	void **res;
} help_dd;

#define WBbase help_dd
static void *help_code[] = {
	WINDOWm(N_("Help on the Animation window")),
	WXYWH(NULL, 560, 460),
	BORDER(SCROLL, 0),
	XSCROLL(1, 1), // auto/auto
	XVBOXB,
	MLABELpx(txt[0], 8, 8, 0),
	WIDTH(500), HLABELp(txt[1]),
	HSEP, MLABELpx(txt[2], 8, 4, 0),
	WIDTH(500), HLABELp(txt[3]),
	HSEP, MLABELpx(txt[4], 8, 4, 0),
	WIDTH(500), HLABELp(txt[5]),
	WIDTH(500), HLABELp(txt[6]),
	WIDTH(500), HLABELp(txt[7]),
	WIDTH(500), HLABELp(txt[8]),
	WIDTH(500), HLABELp(txt[9]),
	WIDTH(500), HLABELp(txt[10]),
	HSEP, MLABELpx(txt[11], 8, 4, 0),
	WIDTH(500), HLABELp(txt[12]),
	WIDTH(500), HLABELp(txt[13]),
	HSEP, MLABELpx(txt[14], 8, 4, 0),
	WIDTH(500), HLABELp(txt[15]),
	WDONE, // box (the scroll closes with its one child)
	HSEP,
	EQBOXB,
	CANCELBTN(N_("Close"), dialog_event), FOCUS,
	WDONE,
	RAISED, WDIALOG(res)
};
#undef WBbase

/* Help: how the durations are worked out */
void frames_show_help(void)
{
	help_dd tdata;
	void **dd;
	int i;

	memset(&tdata, 0, sizeof(tdata));
	for (i = 0; i < HELP_N; i++) tdata.txt[i] = __(help_hl[i].text);
	dd = run_create(help_code, &tdata, sizeof(tdata));
	run_destroy(dd);
}

/* Signature of the handlers of V-code events */
#define FEV void *dt, void **wdata, int what, void **where

static void help_clicked(FEV)
{
	frames_show_help();
}

static void msg_box(const char *text)
{
	alert_box(_("Error"), (char *)text, NULL);
}

typedef struct {
	char *text;
	void **yes, **res;
} ask_dd;

#define WBbase ask_dd
static void *ask_code[] = {
	WINDOWm(N_("Animation")),
	WLABELp(text),
	HSEP,
	EQBOXB,
	/* "No" is the default (Esc and Return stay with it): a question here
	 * means something is about to be undone or heavy */
	CANCELBTN(N_("No"), dialog_event), FOCUS,
	REF(yes), BUTTON(N_("Yes"), dialog_event),
	WDONE,
	RAISED, WDIALOG(res)
};
#undef WBbase

/* A question with Yes and No; TRUE for Yes */
static int fw_ask(const char *text)
{
	ask_dd tdata, *dt;
	void **dd;
	int yes;

	memset(&tdata, 0, sizeof(tdata));
	tdata.text = (char *)text;
	dd = run_create(ask_code, &tdata, sizeof(tdata));
	dt = GET_DDATA(dd);
	run_query(dd);
	yes = origin_slot(dt->res) == dt->yes;
	run_destroy(dd);
	return (yes);
}

static void get_dims(int *w, int *h)
{
	image_info *im = layer_selected ? &layer_table[0].image->image_ : &mem_image;

	*w = im->width;
	*h = im->height;
}

static double lerp_d(double a, double b, double e)
{
	return (a + (b - a) * e);
}

static int clamp_op(double v)
{
	int o = (int)(v + 0.5);

	return (o > 100 ? 100 : o);
}

/* "Layers stay": image IMG shows every layer that has arrived by then.
 * A layer travels from its start position/opacity to its own (resting)
 * position/opacity during DUR images starting at START, then stays there */
static int stay_start(int k)
{
	return (layer_table[k].ar_start > 0 ? layer_table[k].ar_start : 1);
}

static int stay_total(void)
{
	int k, e, tot = 0;

	if (frames_cn > 0)
		return (frames_cn > STAY_MAX_IMAGES ? STAY_MAX_IMAGES : frames_cn);
	for (k = 1; k <= layers_total; k++)
	{
		e = stay_start(k) + (layer_table[k].ar_dur > 0 ? layer_table[k].ar_dur : 0);
		if (e > tot) tot = e;
	}
	tot += 10; /* A short pause at the end */
	return (tot > STAY_MAX_IMAGES ? STAY_MAX_IMAGES : tot);
}

/* "Layers stay" opened on layers which were never given any timing, with the
 * total still on automatic (images put together by hand, files of an older
 * version): the automatic total is then the margin only, which makes no sense.
 * Start with the sequence the reset button gives: one image per layer */
static void stay_default_total(void)
{
	int k, timed = FALSE;

	if ((frames_mode != FRAMES_STAY) || (frames_cn > 0) || (layers_total < 1)) return;
	for (k = 1; k <= layers_total; k++)
		if ((layer_table[k].ar_dur > 0) || (layer_table[k].ar_start > 1))
			{ timed = TRUE; break; }
	if (timed) return;
	for (k = 1; k <= layers_total; k++)
	{
		layer_table[k].ar_start = k;
		layer_table[k].ar_dur = 1;
	}
	frames_cn_set(layers_total + 1 > STAY_MAX_IMAGES ? STAY_MAX_IMAGES : layers_total + 1,
		"default sequence");
	layers_changed = 1;
}

static int solo_now;	/* Set only while drawing the preview */
static int drag_on;	/* A drag in the viewer is under way: the view stays as it is */
static int shown_sim;	/* The viewer shows the simulation (picture and surroundings) */
/* Simulation: draw into this larger buffer instead of fw->buf, over an area
 * (from layer 0's origin) that reaches outside the picture */
static unsigned char *sim_buf;
static int sim_x, sim_y, sim_w, sim_h;
static int want_sim;	/* Next show_frame() draws the simulation */

static double ease_v(const layer_node *t, double v)
{
	return (t->ar_ease ? v * v * (3.0 - 2.0 * v) : v);
}

/* Zoom on arrival (percent): the layer's resting size is 100 */
static double arr_zoom(const layer_node *t)
{
	return (t->ar_zm > 0 ? t->ar_zm : 100);
}

/* Point on the straight path from the start pose to the resting data, at
 * fraction F of the travel (with the curve applied) */
static void straight_at(const layer_node *t, int rx, int ry, int ro, double f,
	double *x, double *y, double *o, double *z, double *r)
{
	double e = ease_v(t, f < 0.0 ? 0.0 : f > 1.0 ? 1.0 : f);
	double sx = t->ar_pose ? t->ar_x : rx;
	double sy = t->ar_pose ? t->ar_y : ry;
	double so = t->ar_op > 0 ? t->ar_op - 1 : ro;
	double rz = arr_zoom(t), sz = t->ar_sc > 0 ? t->ar_sc : rz;
	double sr = t->ar_rsset ? t->ar_rs : t->ar_rt;

	*r = lerp_d(sr, t->ar_rt, e);
	*x = lerp_d(sx, rx, e);
	*y = lerp_d(sy, ry, e);
	*o = lerp_d(so, ro, e);
	*z = lerp_d(sz, rz, e);
}

/* Position, opacity and zoom at fraction TT (0..1) of the travel of layer T,
 * which ends on its resting data RX, RY, RO. Goes from the start pose through
 * the intermediate points that are switched on, in time order; each point is
 * reached exactly at its image, whatever the curve */
static void layer_path(const layer_node *t, int rx, int ry, int ro, double tt,
	double *ox, double *oy, double *oo, double *oz, double *orr)
{
	double ps[4], xs[4], ys[4], os[4], zs[4], rs[4], e, span, u, rz = arr_zoom(t);
	int n = 1, i;

	ps[0] = 0.0;
	xs[0] = t->ar_pose ? t->ar_x : rx;
	ys[0] = t->ar_pose ? t->ar_y : ry;
	os[0] = t->ar_op > 0 ? t->ar_op - 1 : ro;
	zs[0] = t->ar_sc > 0 ? t->ar_sc : rz;
	rs[0] = t->ar_rsset ? t->ar_rs : t->ar_rt;
	for (i = 0; i < 2; i++)
	{
		double f;

		if (!t->wp[i][WP_ON]) continue;
		f = t->wp[i][WP_T] / 1000.0;
		f = f < 0.001 ? 0.001 : f > 0.999 ? 0.999 : f;
		ps[n] = ease_v(t, f);
		if (ps[n] < ps[n - 1]) ps[n] = ps[n - 1];
		if (t->wp[i][WP_ON] == 2) /* Automatic: stays on the straight path */
			straight_at(t, rx, ry, ro, f, xs + n, ys + n, os + n, zs + n, rs + n);
		else
		{
			xs[n] = t->wp[i][WP_X];
			ys[n] = t->wp[i][WP_Y];
			os[n] = t->wp[i][WP_O];
			zs[n] = t->wp[i][WP_S] > 0 ? t->wp[i][WP_S] : 100;
			rs[n] = t->wp[i][WP_R];
		}
		n++;
	}
	ps[n] = 1.0; xs[n] = rx; ys[n] = ry; os[n] = ro; zs[n] = rz; rs[n] = t->ar_rt;
	n++;
	e = ease_v(t, tt < 0.0 ? 0.0 : tt > 1.0 ? 1.0 : tt);
	for (i = 1; i < n - 1; i++) if (e <= ps[i]) break;
	span = ps[i] - ps[i - 1];
	u = span > 1e-9 ? (e - ps[i - 1]) / span : 1.0;
	u = u < 0.0 ? 0.0 : u > 1.0 ? 1.0 : u;
	*ox = lerp_d(xs[i - 1], xs[i], u);
	*oy = lerp_d(ys[i - 1], ys[i], u);
	*oo = lerp_d(os[i - 1], os[i], u);
	*oz = lerp_d(zs[i - 1], zs[i], u);
	*orr = lerp_d(rs[i - 1], rs[i], u);
}

/* Pose of layer K at image IMG (not meaningful before its start), from its
 * resting data RX, RY, RO and its zoom on arrival */
static void pose_calc(int k, int rx, int ry, int ro, int img,
	double *x, double *y, double *o, double *z, double *r)
{
	layer_node *t = layer_table + k;
	int st = stay_start(k), d = t->ar_dur;

	*x = rx; *y = ry; *o = ro; *z = arr_zoom(t); *r = t->ar_rt;
	if ((d > 0) && (img >= st) && (img < st + d))
		layer_path(t, rx, ry, ro, (double)(img - st) / d, x, y, o, z, r);
}

/* Where layer K is at image IMG (same rule as render_cum), from its resting
 * data: only valid while the layer table holds the real values */
static int stay_pose(int k, int img, int *x, int *y, int *o, int *zm, int *rot)
{
	layer_node *t = layer_table + k;
	double fx, fy, fo, fz, fr;

	*x = t->x; *y = t->y; *o = t->opacity; *zm = (int)floor(arr_zoom(t) + 0.5);
	*rot = t->ar_rt;
	if (img < stay_start(k)) return (FALSE);	/* Not arrived yet */
	if ((t->ar_end > 0) && (img > t->ar_end)) return (FALSE);	/* Gone */
	pose_calc(k, t->x, t->y, t->opacity, img, &fx, &fy, &fo, &fz, &fr);
	*rot = (int)floor(fr + 0.5);
	*x = (int)floor(fx + 0.5);
	*y = (int)floor(fy + 0.5);
	*o = clamp_op(fo);
	*zm = (int)floor(fz + 0.5);
	return (TRUE);
}

///	ZOOM OF A LAYER (the image of the layer is replaced by a scaled copy while rendering)

static image_info *live_image(int k)
{
	return (k == layer_selected ? &mem_image : &layer_table[k].image->image_);
}

typedef struct {
	image_info *im;
	int w, h;
	unsigned char *img[NUM_CHANNELS];
	unsigned char *ni, *na;		/* Scaled copies */
	int bpp, trans;			/* Rotated copies are always RGB with alpha */
	int rot;
} zoom_save;

typedef struct {
	int *idx;
	float *w;
	int n, stride;
} taps_t;

/* Triangle filter: bilinear when enlarging, wider when reducing */
static int make_taps(taps_t *tp, int nd, int ns, double z)
{
	double r = z < 1.0 ? 1.0 / z : 1.0;
	int j, k, stride = (int)ceil(2.0 * r) + 3;

	tp->n = nd;
	tp->stride = stride;
	tp->idx = malloc((size_t)nd * stride * sizeof(int));
	tp->w = calloc((size_t)nd * stride, sizeof(float));
	if (!tp->idx || !tp->w)
	{
		free(tp->idx);
		free(tp->w);
		return (FALSE);
	}
	for (j = 0; j < nd; j++)
	{
		double u = (j + 0.5) / z - 0.5, sum = 0.0;
		int a = (int)ceil(u - r), b = (int)floor(u + r), c = 0;
		int *ix = tp->idx + (size_t)j * stride;
		float *w = tp->w + (size_t)j * stride;

		for (k = a; (k <= b) && (c < stride); k++)
		{
			double v = 1.0 - fabs(k - u) / r;

			if (v <= 0.0) continue;
			ix[c] = k < 0 ? 0 : k >= ns ? ns - 1 : k;
			w[c++] = v;
			sum += v;
		}
		if (c == 0) { ix[0] = u < 0 ? 0 : u >= ns ? ns - 1 : (int)(u + 0.5); w[0] = 1.0; c = 1; sum = 1.0; }
		for (k = 0; k < c; k++) w[k] /= sum;
		for (; k < stride; k++) { ix[k] = ix[0]; w[k] = 0.0; }
	}
	return (TRUE);
}

static void free_taps(taps_t *tp)
{
	free(tp->idx);
	free(tp->w);
}

/* Scaled copy of the image of layer K (factor Z): the layer takes the new size,
 * centred on the same point. Returns FALSE (nothing changed) on failure */
static int zoom_apply(zoom_save *zs, int k, double z, double fx, double fy,
	int *nx, int *ny)
{
	image_info *im = live_image(k);
	int w = im->width, h = im->height, nw, nh, i, j, bpp, smooth;
	unsigned char *ni, *na = NULL, *src = im->img[CHN_IMAGE], *sa = im->img[CHN_ALPHA];
	taps_t tx, ty;

	if (!src || (w < 1) || (h < 1)) return (FALSE);
	if ((double)w * h * z * z > 2.4e7) z = sqrt(2.4e7 / ((double)w * h));
	nw = (int)floor(w * z + 0.5);
	nh = (int)floor(h * z + 0.5);
	if (nw < 1) nw = 1;
	if (nh < 1) nh = 1;
	bpp = im->bpp == 1 ? 1 : 3;
	smooth = (bpp == 3) && (im->trans < 0);	/* Else nearest: indexes, transparent colour */

	ni = malloc((size_t)nw * nh * bpp);
	if (sa) na = malloc((size_t)nw * nh);
	if (!ni || (sa && !na)) { free(ni); free(na); return (FALSE); }

	if (!smooth)
	{
		for (j = 0; j < nh; j++)
		{
			int sy = (int)floor((j + 0.5) * h / nh);

			sy = sy >= h ? h - 1 : sy;
			for (i = 0; i < nw; i++)
			{
				int sx = (int)floor((i + 0.5) * w / nw);
				size_t so, dof = (size_t)j * nw + i;

				sx = sx >= w ? w - 1 : sx;
				so = (size_t)sy * w + sx;
				if (bpp == 1) ni[dof] = src[so];
				else memcpy(ni + dof * 3, src + so * 3, 3);
				if (na) na[dof] = sa[so];
			}
		}
	}
	else
	{
		if (!make_taps(&tx, nw, w, (double)nw / w)) { free(ni); free(na); return (FALSE); }
		if (!make_taps(&ty, nh, h, (double)nh / h))
		{
			free_taps(&tx);
			free(ni);
			free(na);
			return (FALSE);
		}
		for (j = 0; j < nh; j++)
			for (i = 0; i < nw; i++)
			{
				double sr = 0, sg = 0, sb = 0, sA = 0, sW = 0;
				int a, b, v;
				size_t dof = (size_t)j * nw + i;

				for (b = 0; b < ty.stride; b++)
				{
					float wy = ty.w[(size_t)j * ty.stride + b];
					size_t row;

					if (wy == 0.0f) continue;
					row = (size_t)ty.idx[(size_t)j * ty.stride + b] * w;
					for (a = 0; a < tx.stride; a++)
					{
						float wx = tx.w[(size_t)i * tx.stride + a];
						double ww, al;
						size_t p;

						if (wx == 0.0f) continue;
						ww = (double)wx * wy;
						p = row + tx.idx[(size_t)i * tx.stride + a];
						al = sa ? sa[p] : 255.0;
						sW += ww;
						sA += ww * al;
						al *= ww;
						sr += al * src[p * 3];
						sg += al * src[p * 3 + 1];
						sb += al * src[p * 3 + 2];
					}
				}
				if (sA > 0.0) { sr /= sA; sg /= sA; sb /= sA; }
				v = (int)(sr + 0.5); ni[dof * 3] = v > 255 ? 255 : v;
				v = (int)(sg + 0.5); ni[dof * 3 + 1] = v > 255 ? 255 : v;
				v = (int)(sb + 0.5); ni[dof * 3 + 2] = v > 255 ? 255 : v;
				if (na)
				{
					v = (int)(sA / (sW > 0.0 ? sW : 1.0) + 0.5);
					na[dof] = v > 255 ? 255 : v;
				}
			}
		free_taps(&tx);
		free_taps(&ty);
	}

	zs->im = im;
	zs->w = w;
	zs->h = h;
	zs->rot = FALSE;
	memcpy(zs->img, im->img, sizeof(zs->img));
	zs->ni = ni;
	zs->na = na;
	for (i = 0; i < NUM_CHANNELS; i++) im->img[i] = NULL;
	im->img[CHN_IMAGE] = ni;
	im->img[CHN_ALPHA] = na;
	im->width = nw;
	im->height = nh;
	/* Same centre as the unscaled layer */
	*nx = (int)floor(fx + w / 2.0 - nw / 2.0 + 0.5);
	*ny = (int)floor(fy + h / 2.0 - nh / 2.0 + 0.5);
	return (TRUE);
}

/* Scaled (factor Z) and turned (ROT degrees, clockwise) copy of the image of
 * layer K, around its centre. The copy is the bounding box of the turned
 * layer: RGB with an alpha channel, whatever the layer was, so that the
 * corners are transparent. Smooth (bilinear) for RGB layers, nearest for
 * indexed ones (no new colours). Returns FALSE (nothing changed) on failure */
static int rot_apply(zoom_save *zs, int k, double z, double rot, double fx, double fy,
	int *nx, int *ny)
{
	image_info *im = live_image(k);
	int w = im->width, h = im->height, nw, nh, i, j, idx = (im->bpp == 1), smooth;
	unsigned char *ni, *na, *src = im->img[CHN_IMAGE], *sa = im->img[CHN_ALPHA];
	double a = rot * G_PI / 180.0, ca = cos(a), sa_ = sin(a), bw, bh;

	if (!src || (w < 1) || (h < 1)) return (FALSE);
	if ((double)w * h * z * z * 2.0 > 2.4e7) z = sqrt(1.2e7 / ((double)w * h));
	bw = fabs(w * z * ca) + fabs(h * z * sa_);
	bh = fabs(w * z * sa_) + fabs(h * z * ca);
	nw = (int)ceil(bw - 1e-6);
	nh = (int)ceil(bh - 1e-6);
	if (nw < 1) nw = 1;
	if (nh < 1) nh = 1;
	smooth = !idx;
	ni = malloc((size_t)nw * nh * 3);
	na = malloc((size_t)nw * nh);
	if (!ni || !na) { free(ni); free(na); return (FALSE); }

	for (j = 0; j < nh; j++)
	{
		double dy = j + 0.5 - nh / 2.0;

		for (i = 0; i < nw; i++)
		{
			double dx = i + 0.5 - nw / 2.0;
			/* Back to the layer: undo the rotation, then the scale */
			double u = (dx * ca + dy * sa_) / z + w / 2.0 - 0.5;
			double v = (-dx * sa_ + dy * ca) / z + h / 2.0 - 0.5;
			size_t dof = (size_t)j * nw + i;
			int x0 = (int)floor(u), y0 = (int)floor(v), c, v8;
			double fu = u - x0, fv = v - y0;

			if (!smooth)
			{
				int sx = (int)floor(u + 0.5), sy = (int)floor(v + 0.5);
				size_t so;

				if ((sx < 0) || (sy < 0) || (sx >= w) || (sy >= h))
				{
					ni[dof * 3] = ni[dof * 3 + 1] = ni[dof * 3 + 2] = 0;
					na[dof] = 0;
					continue;
				}
				so = (size_t)sy * w + sx;
				c = src[so];
				ni[dof * 3] = im->pal[c].red;
				ni[dof * 3 + 1] = im->pal[c].green;
				ni[dof * 3 + 2] = im->pal[c].blue;
				na[dof] = c == im->trans ? 0 : sa ? sa[so] : 255;
			}
			else
			{
				double wsum = 0.0, rs = 0.0, gs = 0.0, bs = 0.0, as = 0.0;
				int q;

				for (q = 0; q < 4; q++)
				{
					int sx = x0 + (q & 1), sy = y0 + (q >> 1);
					double wt = ((q & 1) ? fu : 1.0 - fu) * ((q >> 1) ? fv : 1.0 - fv), al;
					size_t so;

					if ((sx < 0) || (sy < 0) || (sx >= w) || (sy >= h)) continue;
					so = (size_t)sy * w + sx;
					al = (sa ? sa[so] : 255.0) * wt;
					as += al;
					wsum += wt;
					rs += al * src[so * 3];
					gs += al * src[so * 3 + 1];
					bs += al * src[so * 3 + 2];
				}
				if (as > 0.0) { rs /= as; gs /= as; bs /= as; }
				v8 = (int)(rs + 0.5); ni[dof * 3] = v8 > 255 ? 255 : v8;
				v8 = (int)(gs + 0.5); ni[dof * 3 + 1] = v8 > 255 ? 255 : v8;
				v8 = (int)(bs + 0.5); ni[dof * 3 + 2] = v8 > 255 ? 255 : v8;
				/* Samples outside the layer count as transparent */
				v8 = (int)(as + 0.5);
				na[dof] = v8 > 255 ? 255 : v8;
			}
		}
	}

	zs->im = im;
	zs->w = w;
	zs->h = h;
	zs->bpp = im->bpp;
	zs->trans = im->trans;
	zs->rot = TRUE;
	memcpy(zs->img, im->img, sizeof(zs->img));
	zs->ni = ni;
	zs->na = na;
	for (i = 0; i < NUM_CHANNELS; i++) im->img[i] = NULL;
	im->img[CHN_IMAGE] = ni;
	im->img[CHN_ALPHA] = na;
	im->width = nw;
	im->height = nh;
	im->bpp = 3;
	im->trans = -1;
	*nx = (int)floor(fx + w / 2.0 - nw / 2.0 + 0.5);
	*ny = (int)floor(fy + h / 2.0 - nh / 2.0 + 0.5);
	return (TRUE);
}

/* Angle brought to -180..180 (a whole number of turns is no rotation) */
static double norm_rot(double r)
{
	r = fmod(r, 360.0);
	return (r > 180.0 ? r - 360.0 : r < -180.0 ? r + 360.0 : r);
}

/* Zoom and rotation together: plain zoom when the layer is not turned */
static int xform_apply(zoom_save *zs, int k, double z, double rot, double fx, double fy,
	int *nx, int *ny)
{
	rot = norm_rot(rot);
	if (fabs(rot) > 0.05) return (rot_apply(zs, k, z, rot, fx, fy, nx, ny));
	return (zoom_apply(zs, k, z, fx, fy, nx, ny));
}

static void zoom_restore(zoom_save *zs)
{
	if (!zs->im) return;
	memcpy(zs->im->img, zs->img, sizeof(zs->img));
	zs->im->width = zs->w;
	zs->im->height = zs->h;
	if (zs->rot)
	{
		zs->im->bpp = zs->bpp;
		zs->im->trans = zs->trans;
		zs->rot = FALSE;
	}
	free(zs->ni);
	free(zs->na);
	zs->im = NULL;
}

/* Render layer K, J-th of M in-between images towards layer K + 1, into fw->buf.
 * Cross-fade: K fades out while K + 1 fades in. Move: K travels to the position
 * of K + 1 and takes on its opacity. Both: the pair travels together */
static int thumb_plain;	/* Drawing a thumbnail of "Layers stay": the layer as it is */

static void render_core(int k, int j, int m)
{
	unsigned char *alpha = fw->buf + fw->w * fw->h * 3;
	layer_node *a = layer_table + k, *b = layer_table + k + 1;
	int vis[MAX_LAYERS + 1], x0, y0, o0, x1 = 0, y1 = 0, o1 = 0;
	int i, need, mode = a->tr_mode, hasb = (k < layers_total);
	double e = 0.0, za = 100.0, zb = 100.0;
	zoom_save zsa, zsb;

	zsa.im = zsb.im = NULL;
	zsa.rot = zsb.rot = FALSE;
	layer_copy_from_main(layer_selected);
	/* The zoom a layer keeps is part of the picture here too; layer 0, the
	 * reference, is never scaled */
	if (k > 0) za = arr_zoom(a);
	if (hasb) zb = arr_zoom(b);
	/* Layer 0 aligns all the others: it cannot travel */
	if (k == 0) mode &= TR_FADE;
	for (i = 0; i <= layers_total; i++)
	{
		vis[i] = layer_table[i].visible;
		layer_table[i].visible = (i == k) || ((i == 0) && (k > 0) && bg_fixed());
	}
	/* Each image is its layer alone (layer 0 still gives the position and size
	 * reference, visible or not); what is not covered stays transparent */
	x0 = a->x; y0 = a->y; o0 = a->opacity;
	/* A thumbnail identifies the layer: a layer left at 1 % opacity, or
	 * zoomed out of the picture, would leave it blank */
	if (thumb_plain) { a->opacity = 100; za = zb = 100.0; }
	if (hasb) { x1 = b->x; y1 = b->y; o1 = b->opacity; }

	if (hasb && (j > 0) && (m > 0) && mode)
	{
		double t = (double)j / (m + 1);
		double oa = o0;
		int px = x0, py = y0;

		e = a->tr_ease ? t * t * (3.0 - 2.0 * t) : t;
		if (mode & TR_MOVE)
		{
			px = (int)floor(lerp_d(x0, x1, e) + 0.5);
			py = (int)floor(lerp_d(y0, y1, e) + 0.5);
			oa = lerp_d(o0, o1, e);
			if (k > 0) za = lerp_d(za, zb, e);
			zb = za;
		}
		a->x = px; a->y = py;
		if (mode & TR_FADE)
		{
			int oo = clamp_op(oa * (1.0 - e));

			a->opacity = oo < 1 ? 1 : oo;
			if (oo < 1) a->visible = FALSE;
			oo = clamp_op(o1 * e);
			b->opacity = oo < 1 ? 1 : oo;
			b->visible = (oo >= 1);
			if (mode & TR_MOVE) { b->x = px; b->y = py; }
		}
		else a->opacity = clamp_op(oa) < 1 ? 1 : clamp_op(oa);
	}

	/* Zoom about the centre of each visible layer */
	{
		int nx, ny;

		if ((k > 0) && a->visible && (fabs(za - 100.0) > 0.05) &&
			zoom_apply(&zsa, k, za / 100.0, a->x, a->y, &nx, &ny))
		{
			a->x = nx;
			a->y = ny;
		}
		if (hasb && b->visible && (fabs(zb - 100.0) > 0.05) &&
			zoom_apply(&zsb, k + 1, zb / 100.0, b->x, b->y, &nx, &ny))
		{
			b->x = nx;
			b->y = ny;
		}
	}

	memset(fw->buf, 0, fw->w * fw->h * 4);
	need = comp_need_alpha(FT_PNG);
	view_render_rgb(fw->buf, 0, 0, fw->w, fw->h, 1);
	if (need)
	{
		collect_alpha(alpha, fw->w, fw->h);
		mem_demultiply(fw->buf, alpha, fw->w * fw->h, 3);
	}
	else memset(alpha, 255, fw->w * fw->h);

	/* Restore everything that was touched */
	zoom_restore(&zsa);
	zoom_restore(&zsb);
	a->x = x0; a->y = y0; a->opacity = o0;
	if (hasb) { b->x = x1; b->y = y1; b->opacity = o1; }
	for (i = 0; i <= layers_total; i++) layer_table[i].visible = vis[i];
}

#define render_frame(K) render_core(flayer(K), 0, 0)

static void render_cum(int img)
{
	unsigned char *dst = sim_buf ? sim_buf : fw->buf;
	int ow = sim_buf ? sim_w : fw->w, oh = sim_buf ? sim_h : fw->h;
	int ox = sim_buf ? sim_x : 0, oy = sim_buf ? sim_y : 0;
	unsigned char *alpha = dst + ow * oh * 3;
	int vis[MAX_LAYERS + 1], px[MAX_LAYERS + 1], py[MAX_LAYERS + 1],
		po[MAX_LAYERS + 1];
	zoom_save zs[MAX_LAYERS + 1];
	int i, k, need;

	layer_copy_from_main(layer_selected);
	for (i = 0; i <= layers_total; i++)
	{
		vis[i] = layer_table[i].visible;
		px[i] = layer_table[i].x;
		py[i] = layer_table[i].y;
		po[i] = layer_table[i].opacity;
		zs[i].im = NULL;
		zs[i].rot = FALSE;
	}
	layer_table[0].visible = TRUE; /* The background is always there */
	for (k = 1; k <= layers_total; k++)
	{
		layer_node *t = layer_table + k;
		int st = stay_start(k), d = t->ar_dur;
		double fx, fy, fo, fz, fr;

		int gh = solo_now && fw->ghost && (k != fw->sel), im = img, late = FALSE;

		/* A layer hidden in the layers window stays out of the animation */
		if (!vis[k]) { t->visible = FALSE; continue; }
		/* Gone: it disappears after its last image (0 = stays to the end) */
		if ((t->ar_end > 0) && (img > t->ar_end)) { t->visible = FALSE; continue; }
		if (img < st)
		{
			/* Not there yet: only a reference layer is shown, very faded, where it will stay */
			if (!gh) { t->visible = FALSE; continue; }
			im = st + (d > 0 ? d : 0);
			late = TRUE;
		}
		if (solo_now && (k != fw->sel) && !fw->ghost) { t->visible = FALSE; continue; }
		t->visible = TRUE;
		pose_calc(k, px[k], py[k], po[k], im, &fx, &fy, &fo, &fz, &fr);
		if ((d > 0) && (im < st + d))
		{
			int o;

			t->x = (int)floor(fx + 0.5);
			t->y = (int)floor(fy + 0.5);
			o = clamp_op(fo);
			if (o < 1) t->visible = FALSE; /* Fully transparent */
			else t->opacity = o;
		}
		if (t->visible && ((fabs(fz - 100.0) > 0.05) || (fabs(norm_rot(fr)) > 0.05)))
		{
			int nx, ny;

			if (xform_apply(zs + k, k, fz / 100.0, fr, fx, fy, &nx, &ny))
			{
				t->x = nx;
				t->y = ny;
			}
		}
		/* Reference layers, only there to help placing the selected one */
		if (t->visible && solo_now && fw->ghost && (k != fw->sel))
			t->opacity = t->opacity > 1 ? (t->opacity + 1) * (late ? 30 : 55) / 100 : 1;
	}

	if (sim_buf) memset(dst, 150, ow * oh * 3); /* Grey outside the picture */
	else memset(dst, 0, ow * oh * 4);
	need = sim_buf ? FALSE : comp_need_alpha(FT_PNG);
	view_render_rgb(dst, ox, oy, ow, oh, 1);
	if (need)
	{
		collect_alpha(alpha, ow, oh);
		mem_demultiply(dst, alpha, ow * oh, 3);
	}
	else memset(alpha, 255, ow * oh);

	for (i = 0; i <= layers_total; i++)
	{
		zoom_restore(zs + i);
		layer_table[i].visible = vis[i];
		layer_table[i].x = px[i];
		layer_table[i].y = py[i];
		layer_table[i].opacity = po[i];
	}
}

static int vid_white;	/* Video export: every image is put over white */

static void render_step(int s)
{
	fstep *st = fw->steps + s;

	if (frames_mode == FRAMES_STAY) render_cum(s);
	else render_core(flayer(st->k), st->j, st->m);
	if (vid_white)
	{
		int i, j, wh = fw->w * fw->h;
		unsigned char *a = fw->buf + (size_t)wh * 3;

		for (i = 0; i < wh; i++)
		{
			int al = a[i];

			if (al == 255) continue;
			for (j = 0; j < 3; j++)
				fw->buf[i * 3 + j] = (fw->buf[i * 3 + j] * al + 255 * (255 - al) + 127) / 255;
			a[i] = 255;
		}
	}
}

/* Pixbuf from fw->buf, scaled down to fit */
/* Preview only: small pictures are enlarged to fill the preview box */
static int prev_up;

static GdkPixbuf *buf_pixbuf_from(unsigned char *buf, int bw, int bh, int mw, int mh)
{
	GdkPixbuf *pb, *sc;
	unsigned char *dst, *src = buf, *a = buf + bw * bh * 3;
	double f, f2;
	int x, y, rs, nw, nh;

	pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, bw, bh);
	if (!pb) return (NULL);
	dst = gdk_pixbuf_get_pixels(pb);
	rs = gdk_pixbuf_get_rowstride(pb);
	for (y = 0; y < bh; y++)
	{
		unsigned char *d = dst + y * rs;

		for (x = 0; x < bw; x++ , src += 3 , d += 4)
		{
			d[0] = src[0]; d[1] = src[1]; d[2] = src[2];
			d[3] = *a++;
		}
	}
	f = (double)mw / bw;
	f2 = (double)mh / bh;
	if (f2 < f) f = f2;
	if ((f >= 1.0) && (!prev_up || (f < 1.001))) return (pb);
	nw = (int)(bw * f); if (nw < 1) nw = 1;
	nh = (int)(bh * f); if (nh < 1) nh = 1;
	sc = gdk_pixbuf_scale_simple(pb, nw, nh, GDK_INTERP_BILINEAR);
	g_object_unref(pb);
	return (sc);
}

static GdkPixbuf *buf_pixbuf(int mw, int mh)
{
	return (buf_pixbuf_from(fw->buf, fw->w, fw->h, mw, mh));
}

static layer_node *sel_layer(void);

/* Start simulation: the picture and its surroundings, so that a layer waiting
 * outside the picture can be seen; the animation itself is framed in orange */
static int sim_prepare(void)
{
	layer_node *t = sel_layer();
	image_info *im;
	int px, py, po, pz, pr, rx, ry, x0, y0, x1, y1, m = 8, iw, ih;

	if (!t || (frames_mode != FRAMES_STAY)) return (FALSE);
	im = fw->sel == layer_selected ? &mem_image : &t->image->image_;
	stay_pose(fw->sel, fw->cur, &px, &py, &po, &pz, &pr);
	/* The zoomed layer keeps the centre of the unscaled one */
	iw = (int)floor(im->width * pz / 100.0 + 0.5);
	ih = (int)floor(im->height * pz / 100.0 + 0.5);
	if (pr % 360)
	{
		/* A turned layer takes the room of its bounding box */
		double a = pr * G_PI / 180.0, c = fabs(cos(a)), sn = fabs(sin(a));
		int bw = (int)ceil(iw * c + ih * sn), bh = (int)ceil(iw * sn + ih * c);

		iw = bw; ih = bh;
	}
	rx = px - layer_table[0].x + im->width / 2 - iw / 2;
	ry = py - layer_table[0].y + im->height / 2 - ih / 2;
	x0 = rx < 0 ? rx : 0;
	y0 = ry < 0 ? ry : 0;
	x1 = rx + iw > fw->w ? rx + iw : fw->w;
	y1 = ry + ih > fw->h ? ry + ih : fw->h;
	if (x0 < -2 * fw->w) x0 = -2 * fw->w;
	if (y0 < -2 * fw->h) y0 = -2 * fw->h;
	if (x1 > 3 * fw->w) x1 = 3 * fw->w;
	if (y1 > 3 * fw->h) y1 = 3 * fw->h;
	sim_x = x0 - m; sim_y = y0 - m;
	sim_w = x1 - x0 + 2 * m; sim_h = y1 - y0 + 2 * m;
	sim_buf = malloc((size_t)sim_w * sim_h * 4);
	return (sim_buf != NULL);
}

static void sim_pix(int x, int y)
{
	unsigned char *p;

	if ((x < 0) || (y < 0) || (x >= sim_w) || (y >= sim_h)) return;
	p = sim_buf + ((size_t)y * sim_w + x) * 3;
	p[0] = 255; p[1] = 140; p[2] = 0;
}

static void sim_frame_lines(void)
{
	int bx0 = -sim_x, by0 = -sim_y, bx1 = bx0 + fw->w, by1 = by0 + fw->h;
	int i, t;

	for (t = 1; t <= 5; t++)
	{
		for (i = bx0 - 5; i < bx1 + 5; i++)
		{
			sim_pix(i, by0 - t);
			sim_pix(i, by1 + t - 1);
		}
		for (i = by0 - 5; i < by1 + 5; i++)
		{
			sim_pix(bx0 - t, i);
			sim_pix(bx1 + t - 1, i);
		}
	}
}

/* The slots of the window's widgets (the tape is further down) */
typedef struct {
	void **prevS, **ctlS, **playS, **audioS, **rngS, **soloS, **ghostS, **loopS, **frameS,
		**optS, **fmtS, **fmtaddS, **fmtdelS, **strstS, **stw0S, **stw1S, **stw2S, **ardurtS,
		**artotalS, **ardelayS, **rstS, **allbtnS, **alldS, **alllblS, **bgS,
		**stripS, **trboxS, **treaseS, **trlabS, **trmodeS, **trnS, **trallS,
		**spfS, **spctlS, **spxS, **spyS, **spoS, **spzS, **spimoS, **spimzS,
		**arfS, **arvbS, **argS, **arxS, **aryS, **aropS, **arscS, **arrsS, **aexS, **aeyS,
		**arendS, **arzmS, **arrtS, **stimgS, **enimgS, **hdrenS, **rl0S, **rl3S, **sidS,
		**wpS[2][7], **arstS, **ardurS, **arlb1S, **arlb2S, **arlb3S,
		**arldS, **ardmsS, **argoneS, **arlb4S,
		**botS, **statusS, **dockS, **res;
	int rng, solo, ghost, loop, bg;		/* Not read: the widgets are */
	int total, delay, alld, trn, durt;
	int spxv, spyv, spov, spzv;
	int cstart, cdur, cld, cdms, cgone;
	int cv[34];
	int ease, trm, fmt;
} fw_dd;
#define FWD ((fw_dd *)GET_DDATA(fw->dd))

static void update_panel(void);
static void update_cpanel(void);
static void fmt_free(void);
static void refresh_info(void);
static void stay_apply_total(int newn);
static void stay_apply_from(int oldn, int newn);
static void update_spanel(void);
static void layer_put_neutral(int i);
static void play_stop(void);
static layer_node *sel_layer(void);

/* Expand layers into the list of images, in-betweens included. The delay of
 * a frame is shared among its images, so the total duration is unchanged */
/* Delay of image j ("layers stay"): the general delay, or - when a layer
 * with a delay of its own is travelling on this image (the arrival image
 * included) - the shortest of those delays, so that the quickest movement
 * stays smooth, with no pause between two layers */
static int stay_delay_at(int j)
{
	int k, best = 0, dl = frames_cdelay < FRAME_DELAY_MIN ? FRAME_DELAY_MIN : frames_cdelay;

	for (k = 1; k <= layers_total; k++)
	{
		const layer_node *t = layer_table + k;
		int s = stay_start(k);

		if ((t->ar_delay > 0) && (t->ar_dur > 0) && (j >= s) && (j <= s + t->ar_dur) &&
			(!best || (t->ar_delay < best))) best = t->ar_delay;
	}
	if (!best) return (dl);
	return (best < FRAME_DELAY_MIN ? FRAME_DELAY_MIN : best > FRAME_DELAY_MAX ? FRAME_DELAY_MAX : best);
}

/* Duration of the travel of layer k, in ms (the images it covers) */
static int stay_layer_ms(int k)
{
	int j, s = stay_start(k), d = layer_table[k].ar_dur, ms = 0;

	for (j = s; j < s + d; j++) ms += stay_delay_at(j);
	return (ms);
}

static void build_steps(void)
{
	int k, j, m, d, base, rem, ns = 0, total = 0;

	if (frames_mode == FRAMES_STAY)
	{
		int n = stay_total();

		free(fw->steps);
		fw->steps = calloc(n + 2, sizeof(fstep));
		if (!fw->steps) { fw->ns = 0; return; }
		for (k = 1; k <= n; k++)
		{
			fw->steps[k].k = k;
			fw->steps[k].delay = stay_delay_at(k);
		}
		fw->ns = n;
		return;
	}
	for (k = 1; k <= fw->n; k++)
	{
		m = (k < fw->n) && layer_table[flayer(k)].tr_mode ? layer_table[flayer(k)].tr_n : 0;
		total += (m < 0 ? 0 : m > TR_MAX ? TR_MAX : m) + 1;
	}
	free(fw->steps);
	fw->steps = calloc(total + 2, sizeof(fstep));
	if (!fw->steps) { fw->ns = 0; return; }
	for (k = 1; k <= fw->n; k++)
	{
		m = (k < fw->n) && layer_table[flayer(k)].tr_mode ? layer_table[flayer(k)].tr_n : 0;
		m = m < 0 ? 0 : m > TR_MAX ? TR_MAX : m;
		d = frame_delay(k);
		base = d / (m + 1);
		rem = d - base * (m + 1);
		fw->first[k] = ns + 1;
		for (j = 0; j <= m; j++)
		{
			fstep *st = fw->steps + ++ns;

			st->k = k; st->j = j; st->m = m;
			st->delay = base + (j < rem ? 1 : 0);
			if (st->delay < FRAME_DELAY_MIN) st->delay = FRAME_DELAY_MIN;
		}
	}
	fw->ns = ns;
}

/* Summary line: where we are, delay of this image, size of the whole */
/* Common ad formats: delay of every image, number of images ("Layers stay"),
 * longest duration allowed, ms */
#define FMT_BUILTIN 8
#define FMT_CUSTOM 1	/* "Images x duration": the user gives both */
#define FMT_USER_MAX 12
#define FMT_NAME_LEN 48

static const struct { const char *name; int delay, total, maxms; } fmt_bi[FMT_BUILTIN] = {
	{ "Free", 0, 0, 0 },
	{ "Number of images x duration", 0, 0, 0 },
	{ "Google Ads GIF", 250, 120, 30000 },
	{ "IAB 15 s max", 100, 150, 15000 },
	{ "Smooth (25 fps)", 40, 0, 0 },	/* The rate only: the number of images follows the layers */
	{ "Short 3 s (10 fps)", 100, 30, 3000 },
	{ "Light (12 fps)", 83, 0, 0 },
	{ "Slideshow (1 s per image)", 1000, 10, 0 }
};

/* The formats of the list: the built-in ones, then the user's own (total 0 =
 * only the delay is set, as when saved from "One layer per image") */
static struct { char name[FMT_NAME_LEN * 4]; int delay, total, maxms, user; } ad_fmt[FMT_BUILTIN + FMT_USER_MAX];
static int ad_nfmt;

static int fmt_sel;	/* Format chosen in the list, 0 = free */
static int fmt_lock;	/* The format itself is changing the settings */

/* "Images x duration": the duration box is shown for that format only (layers stay) */
static void fmt_custom_ui(void)
{
	int on;

	if (!fw || !fw->stw2) return;
	on = (frames_mode == FRAMES_STAY) && (fmt_sel == FMT_CUSTOM);
	gtk_widget_set_visible(fw->stw2, on);
	if (on)
	{
		fw->lock++;
		cmd_set(FWD->ardurtS, stay_total() * frames_cdelay);
		fw->lock--;
	}
}

/* A setting the format had fixed was changed by hand: back to "Free" */
static void fmt_free(void)
{
	if (!fmt_sel || fmt_lock || !fw || !fw->fmtcmb) return;
	fmt_sel = 0;
	fmt_custom_ui();
	fmt_lock++;
	cmd_set(FWD->fmtS, 0);
	fmt_lock--;
	if (fw->fmtdel) cmd_sensitive(FWD->fmtdelS, FALSE);
	refresh_info();
}

static void refresh_info(void)
{
	char txt[200];
	fstep *st;
	double t = 0;
	int s;

	if ((fw->ns < 1) || (fw->cur < 1) || (fw->cur > fw->ns)) return;
	for (s = 1; s <= fw->ns; s++) t += fw->steps[s].delay;
	st = fw->steps + fw->cur;
	if (frames_mode == FRAMES_STAY)
		snprintf(txt, sizeof(txt), __("Image %i / %i  -  %i ms (%.1f fps)  -  total %.2f s"),
			fw->cur, fw->ns, st->delay, 1000.0 / st->delay, t / 1000.0);
	else if (st->j)
	{
		/* Progress of the transition towards the next layer */
		double u = (double)st->j / (st->m + 1);
		int pc;

		if (layer_table[flayer(st->k)].tr_ease) u = u * u * (3.0 - 2.0 * u);
		pc = (int)floor(u * 100.0 + 0.5);
		snprintf(txt, sizeof(txt), __("Layer %i / %i (+%i/%i, %i %%)  -  image %i / %i  -  %i ms (%.1f fps)  -  total %.2f s"),
			flayer(st->k), layers_total, st->j, st->m, pc, fw->cur, fw->ns,
			st->delay, 1000.0 / st->delay, t / 1000.0);
	}
	else snprintf(txt, sizeof(txt), __("Layer %i / %i  -  image %i / %i  -  %i ms (%.1f fps)  -  total %.2f s"),
		flayer(st->k), layers_total, fw->cur, fw->ns,
		st->delay, 1000.0 / st->delay, t / 1000.0);
	{
		char *e = g_strdup_printf(__("%s  -  %i x %i px"), txt, fw->w, fw->h), *e2;

		if (ad_fmt[fmt_sel].maxms && (t > ad_fmt[fmt_sel].maxms + 0.5))
		{
			e2 = g_strdup_printf(__("%s  -  more than the %i s of the format"), e,
				ad_fmt[fmt_sel].maxms / 1000);
			g_free(e);
			e = e2;
		}
		gtk_label_set_text(GTK_LABEL(fw->info), e);
		g_free(e);
	}
}

static void update_total(void)
{
	refresh_info();
}

static void strip_labels(void);
static void strip_show(int k);

static void show_frame(int s)
{
	GdkPixbuf *pb;
	fstep *st;
	int sim = want_sim;

	want_sim = FALSE;
	if (fw->ns < 1) return;
	if (s < 1) s = 1;
	if (s > fw->ns) s = fw->ns;
	fw->cur = s;
	st = fw->steps + s;

	solo_now = fw->solo && (frames_mode == FRAMES_STAY);
	sim = sim && sim_prepare();
	shown_sim = sim;
	render_step(s);
	solo_now = FALSE;
	if (sim)
	{
		sim_frame_lines();
		pb = buf_pixbuf_from(sim_buf, sim_w, sim_h, fw->pw, fw->ph);
		free(sim_buf);
		sim_buf = NULL;
	}
	else
	{
		prev_up = TRUE;
		pb = buf_pixbuf(PREV_W, PREV_H);
		prev_up = FALSE;
	}
	if (pb)
	{
		gtk_image_set_from_pixbuf(GTK_IMAGE(fw->image), pb);
		g_object_unref(pb);
	}
	refresh_info();
	if (sim)
	{
		char *e = g_strdup_printf("%s  -  %s", gtk_label_get_text(GTK_LABEL(fw->info)),
			__("start simulation, the orange frame is the animation"));

		gtk_label_set_text(GTK_LABEL(fw->info), e);
		g_free(e);
	}

	/* The frame shown stays in view (unless the user is moving about the strip
	 * while it plays) */
	if (!fw->playing) strip_show(frames_mode == FRAMES_STAY ? fw->sel + 1 : st->k);
	strip_labels();
	update_panel();
	if (frames_mode == FRAMES_STAY) update_cpanel();
	else update_spanel();
}

///	STRIP OF FRAMES

/* The layers window only shows the selected layer: select the one this
 * window works on, so that its position and opacity are seen there */
static void select_main_layer(int l)
{
	if ((l >= 0) && (l <= layers_total) && (l != layer_selected)) layer_choose(l);
}

static void thumb_go(int k)
{
	if (frames_mode == FRAMES_STAY)
	{
		layer_node *t;
		int img;

		play_stop();
		fw->sel = k - 1;	/* The layer of that cell */
		select_main_layer(fw->sel);
		t = sel_layer();
		/* The image where the layer starts (layer 0: stay where we are) */
		img = t ? stay_start(fw->sel) : fw->cur;
		show_frame(img);
		return;
	}
	play_stop();
	select_main_layer(flayer(k));
	show_frame(fw->first[k]);
}

/* The model behind the strip: frames, which are carried by items (layers).
 * The strip below knows nothing else about the animation: this is the whole
 * of what it asks, and what it tells. A frame has an item, or none (item 0:
 * the reference, which is neither picked nor moved) */
typedef struct {
	int (*count)(void);			/* Number of frames */
	int (*items)(void);			/* Number of items (1..items) */
	int (*item)(int k);			/* The item of frame K, 0 = none */
	int (*current)(void);			/* The item to work on when none is picked */
	int (*ready)(void);			/* The window exists and has frames */
	int (*busy)(void);			/* Not now: a change is under way */
	void (*stop)(void);			/* Stop the playback before a change */
	GdkPixbuf *(*thumb)(int k);		/* A new thumbnail of frame K */
	const char *(*tip)(int k);		/* Its tooltip */
	char *(*label)(int k, int *shown);	/* Its number and images (markup, to free); shown: it is the one on display */
	int (*delay)(int k);			/* Its delay, -1 = the delay is not shown */
	void (*set_delay)(int k, int ms);	/* The delay was edited */
	void (*go)(int k);			/* Frame K was clicked: show it */
	void (*picks)(const int *it, int n);	/* The picked items changed */
	int (*move)(const int *perm, int item);	/* The items go to this order (PERM[1..items]); returns the frame to show */
	void (*remove)(const int *it, int n);	/* Delete these items */
} strip_ops;

static const strip_ops *sops;
#define SOPS sops

static int strip_first;	/* The frame shown by the first cell of the strip */
static int strip_quiet;	/* The strip itself sets the delays: no editing */

/* Images picked in the strip (Ctrl + click, Shift + click), by layer: they can
 * be moved or deleted together. None picked: the current one */
static char msel[MAX_LAYERS + 2];
static int msel_anchor;
static int strip_keep;		/* Layers are being moved from the strip: keep the picks */

/* No image picked */
static void strip_reset_picks(void)
{
	memset(msel, 0, sizeof(msel));
	msel_anchor = 0;
}

static void strip_labels(void);

static void strip_pick(int l)
{
	GdkModifierType st = 0;
	int i, a, b;

	gtk_get_current_event_state(&st);
	if ((st & GDK_CONTROL_MASK) && (l >= 1))
	{
		msel[l] ^= 1;
		msel_anchor = l;
	}
	else if ((st & GDK_SHIFT_MASK) && (l >= 1) && (msel_anchor >= 1))
	{
		a = l < msel_anchor ? l : msel_anchor;
		b = l < msel_anchor ? msel_anchor : l;
		memset(msel, 0, sizeof(msel));
		for (i = a; i <= b; i++) msel[i] = 1;
	}
	else
	{
		memset(msel, 0, sizeof(msel));
		if (l >= 1) msel[l] = 1;
		msel_anchor = l;
	}
}

/* The layers to work on, ascending: the picked ones, or else the current one.
 * Layer 0, the reference, is never one of them */
static int strip_sel_list(int *sel)
{
	int i, n = 0;
	int cur = SOPS->current();

	for (i = 1; i <= SOPS->items(); i++) if (msel[i]) sel[n++] = i;
	if (!n && (cur >= 1) && (cur <= SOPS->items())) sel[n++] = cur;
	return (n);
}

static void thumb_clicked(GtkWidget *w, gpointer data)
{
	int k = strip_first + GPOINTER_TO_INT(data);	/* The data is the cell */

	if (SOPS->busy()) return;
	strip_pick(SOPS->item(k));
	SOPS->go(k);
	strip_labels();
	{
		int sel[MAX_LAYERS + 1], n = strip_sel_list(sel);

		SOPS->picks(sel, n);	/* The layers window shows them too */
	}
}

static void delay_changed(GtkSpinButton *sp, gpointer data)
{
	int k = strip_first + GPOINTER_TO_INT(data);

	if (strip_quiet || SOPS->busy()) return;
	SOPS->set_delay(k, gtk_spin_button_get_value_as_int(sp));
}

/* The strip is a fixed pool of cells, each showing the frame in view at its
 * place: the cells are re-used when the strip scrolls, and the thumbnails are
 * drawn when first needed and kept. A scrollbar below moves over the frames.
 * (Self-contained: it is the part which could become a token of V-code.) */
#define STRIP_POOL 48
#define STRIP_CELL_W 128
#define STRIP_GAP 8

typedef struct {
	GtkWidget *cell, *btn, *img, *lab, *spin, *row;
} scell;

static scell pc[STRIP_POOL];
static int strip_vis;			/* Cells in use: what the width allows */
static GtkAdjustment *strip_adj;
static GtkWidget *strip_scr, *strip_bar, *strip_box;
static GdkPixbuf *strip_thumbs[MAX_LAYERS + 2];

static void strip_free_thumbs(void)
{
	int k;

	for (k = 0; k < MAX_LAYERS + 2; k++)
	{
		if (strip_thumbs[k]) g_object_unref(strip_thumbs[k]);
		strip_thumbs[k] = NULL;
	}
}

/* The thumbnail of frame K: drawn the first time and kept */
static GdkPixbuf *strip_thumb(int k)
{
	if (!strip_thumbs[k])
	{
		strip_thumbs[k] = SOPS->thumb(k);
	}
	return (strip_thumbs[k]);
}

/* Number, images and selection of the frame in cell I */
static void strip_label(int i)
{
	scell *c = pc + i;
	char *e;
	int k = strip_first + i, on = FALSE;

	if ((i >= strip_vis) || (k < 1) || (k > SOPS->count()) || !SOPS->ready()) return;
	e = SOPS->label(k, &on);
	if (!e) return;
	gtk_label_set_markup(GTK_LABEL(c->lab), e);
	g_free(e);
	if (on) gtk_style_context_add_class(
		gtk_widget_get_style_context(c->cell), "frm-sel");
	else gtk_style_context_remove_class(
		gtk_widget_get_style_context(c->cell), "frm-sel");
	{
		int sel[MAX_LAYERS + 1], l = SOPS->item(k);
		int pick = (strip_sel_list(sel) > 1) && (l >= 1) && msel[l];

		if (pick) gtk_style_context_add_class(
			gtk_widget_get_style_context(c->cell), "frm-pick");
		else gtk_style_context_remove_class(
			gtk_widget_get_style_context(c->cell), "frm-pick");
	}
}

static void strip_labels(void)
{
	int i;

	for (i = 0; i < strip_vis; i++) strip_label(i);
}

static void dnd_grey(int i);

/* Show frame K = strip_first + I in cell I (or hide the cell: no such frame) */
static void strip_bind(int i)
{
	scell *c = pc + i;
	int k = strip_first + i;

	if (!c->cell) return;
	if ((i >= strip_vis) || (k < 1) || (k > SOPS->count()))
	{
		gtk_widget_hide(c->cell);
		return;
	}
	gtk_widget_show(c->cell);
	gtk_widget_set_tooltip_text(c->btn, SOPS->tip(k));
	{
		GdkPixbuf *pb = strip_thumb(k);

		if (pb) gtk_image_set_from_pixbuf(GTK_IMAGE(c->img), pb);
		else gtk_image_clear(GTK_IMAGE(c->img));
	}
	{
		int d = SOPS->delay(k);

		strip_quiet++;
		if (d >= 0) gtk_spin_button_set_value(GTK_SPIN_BUTTON(c->spin), d);
		strip_quiet--;
		gtk_widget_set_visible(c->row, d >= 0);
	}
	strip_label(i);
	dnd_grey(i);
}

static void strip_rebind(void)
{
	int i;

	for (i = 0; i < STRIP_POOL; i++) strip_bind(i);
}

/* The scrollbar follows the number of frames and of cells in use */
static void strip_range(void)
{
	int page = strip_vis < SOPS->count() ? strip_vis : SOPS->count(), v;

	if (page < 1) page = 1;
	v = strip_first - 1;
	if (v > SOPS->count() - page) v = SOPS->count() - page;
	if (v < 0) v = 0;
	strip_first = v + 1;
	gtk_adjustment_configure(strip_adj, v, 0, SOPS->count() > 0 ? SOPS->count() : 1, 1, page, page);
	gtk_widget_set_visible(strip_bar, SOPS->count() > strip_vis);
}

/* The width decides how many cells are shown */
static void strip_resize(GtkWidget *w, GdkRectangle *a, gpointer data)
{
	int cnt = a->width / (STRIP_CELL_W + STRIP_GAP);

	if (cnt < 1) cnt = 1;
	if (cnt > STRIP_POOL) cnt = STRIP_POOL;
	if (cnt == strip_vis) return;
	strip_vis = cnt;
	if (!SOPS->ready()) return;
	strip_range();
	strip_rebind();
}

static void strip_scrolled(GtkAdjustment *adj, gpointer data)
{
	int f = (int)(gtk_adjustment_get_value(adj) + 0.5) + 1;

	if (!SOPS->ready() || (f == strip_first)) return;
	strip_first = f;
	strip_rebind();
}

static gboolean strip_wheel(GtkWidget *w, GdkEventScroll *ev, gpointer data)
{
	double v = gtk_adjustment_get_value(strip_adj), d;

	if (!SOPS->ready() || (SOPS->count() <= strip_vis)) return (FALSE);
	d = (ev->direction == GDK_SCROLL_UP) || (ev->direction == GDK_SCROLL_LEFT) ? -1 :
		(ev->direction == GDK_SCROLL_DOWN) || (ev->direction == GDK_SCROLL_RIGHT) ? 1 : 0;
	if (ev->direction == GDK_SCROLL_SMOOTH) d = ev->delta_y + ev->delta_x > 0 ? 1 : -1;
	if (ev->state & GDK_SHIFT_MASK) d *= strip_vis;
	gtk_adjustment_set_value(strip_adj, v + d);
	return (TRUE);
}

/* Scroll just enough to have frame K in view */
static void strip_show(int k)
{
	if ((k < 1) || (k > SOPS->count())) return;
	if (k < strip_first) gtk_adjustment_set_value(strip_adj, k - 1);
	else if (k >= strip_first + strip_vis)
		gtk_adjustment_set_value(strip_adj, k - strip_vis);
}

/* The thumbnail of frame K has to be drawn again */
static void strip_invalidate(int k)
{
	int i = k - strip_first;

	if ((k < 1) || (k > MAX_LAYERS + 1)) return;
	if (strip_thumbs[k]) g_object_unref(strip_thumbs[k]);
	strip_thumbs[k] = NULL;
	if ((i >= 0) && (i < strip_vis)) strip_bind(i);
}

static void strip_dnd_cell(int i);

static void strip_cell_new(int i)
{
	scell *c = pc + i;
	GtkWidget *ms;

	c->cell = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	gtk_style_context_add_class(gtk_widget_get_style_context(c->cell), "frm-cell");
	gtk_widget_set_valign(c->cell, GTK_ALIGN_START);
	gtk_widget_set_size_request(c->cell, STRIP_CELL_W, -1);
	c->btn = gtk_button_new();
	c->img = gtk_image_new();
	gtk_container_add(GTK_CONTAINER(c->btn), c->img);
	g_signal_connect(c->btn, "clicked", G_CALLBACK(thumb_clicked), GINT_TO_POINTER(i));
	gtk_box_pack_start(GTK_BOX(c->cell), c->btn, FALSE, FALSE, 0);
	c->lab = gtk_label_new("");
	gtk_label_set_ellipsize(GTK_LABEL(c->lab), PANGO_ELLIPSIZE_END);
	gtk_box_pack_start(GTK_BOX(c->cell), c->lab, FALSE, FALSE, 0);
	c->row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
	c->spin = gtk_spin_button_new_with_range(FRAME_DELAY_MIN, FRAME_DELAY_MAX, 10);
	gtk_entry_set_width_chars(GTK_ENTRY(c->spin), 5);
	gtk_widget_set_tooltip_text(c->spin, __("Delay (ms)"));
	g_signal_connect(c->spin, "value-changed", G_CALLBACK(delay_changed), GINT_TO_POINTER(i));
	ms = gtk_label_new("ms");
	gtk_box_pack_start(GTK_BOX(c->row), c->spin, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(c->row), ms, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(c->cell), c->row, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(strip_box), c->cell, FALSE, FALSE, STRIP_GAP / 2);
	gtk_widget_show_all(c->cell);
	gtk_widget_hide(c->cell);
	strip_dnd_cell(i);
}

/* The strip and its scrollbar, packed in a V-code box */
static void build_strip(void);

/* DRAG AND DROP of a thumbnail: the image (its layer) is carried to another
 * place of the strip. A thick bar with a triangle at each end shows where it
 * would be inserted; the strip scrolls by itself near its edges */
static int dnd_src = -1;	/* Layer being dragged, or -1 */
static int dnd_sel[MAX_LAYERS + 1], dnd_n;	/* The layers which go with it (ascending) */
static int dnd_gap;		/* Frame before which it would go (0: nowhere) */
static int dnd_ok;		/* The drop was accepted */
static int dnd_scroll;		/* -1, 0, +1: automatic scrolling */
static int dnd_x;		/* Last pointer position in the strip */
static guint dnd_tmo;

static const GtkTargetEntry dnd_targets[] = {
	{ "application/x-mtpaint-frame", GTK_TARGET_SAME_APP, 0 }
};

/* The new order of the layers when the dragged ones go before layer T (T =
 * SOPS->items() + 1: at the end): they come together, in their order. Returns
 * FALSE when nothing would change */
static int dnd_perm(int t, int *perm)
{
	char in[MAX_LAYERS + 2] = { 0 };
	int i, k, n = 0, same = TRUE;

	for (i = 0; i < dnd_n; i++) in[dnd_sel[i]] = 1;
	perm[n++] = 0;
	for (i = 1; i <= SOPS->items() + 1; i++)
	{
		if (i == t) for (k = 0; k < dnd_n; k++) perm[n++] = dnd_sel[k];
		if ((i <= SOPS->items()) && !in[i]) perm[n++] = i;
	}
	for (i = 1; i <= SOPS->items(); i++) if (perm[i] != i) { same = FALSE; break; }
	return (!same);
}

/* The place in the strip where a drop at X would insert: the frame it goes
 * before (the one after the last frame is allowed too), or 0 when it would
 * change nothing */
static int dnd_gap_at(int x)
{
	int i, g, t, perm[MAX_LAYERS + 2], last = 0;

	g = 0;
	for (i = 0; i < strip_vis; i++)
	{
		scell *c = pc + i;
		int cx, cy;

		if (strip_first + i > SOPS->count()) break;
		last = i + 1;
		if (!gtk_widget_translate_coordinates(c->cell, strip_scr, 0, 0, &cx, &cy)) continue;
		if (x < cx + gtk_widget_get_allocated_width(c->cell) / 2)
			{ g = strip_first + i; break; }
	}
	if (!g) g = strip_first + last;
	t = g <= SOPS->count() ? SOPS->item(g) : SOPS->items() + 1;
	if ((t < 1) || (dnd_src < 1) || !dnd_n) return (0);
	return (dnd_perm(t, perm) ? g : 0);
}

/* The bar */
static gboolean dnd_draw(GtkWidget *w, cairo_t *cr, gpointer data)
{
	GtkStyleContext *sc = gtk_widget_get_style_context(w);
	GdkRGBA col;
	int i, g = dnd_gap, bx = -1, y0 = 0, h = 0;

	if ((dnd_src < 0) || !g) return (FALSE);
	i = g - strip_first;
	if (i > strip_vis) return (FALSE);
	if (i >= 0)
	{
		scell *c = pc + (i < strip_vis ? i : strip_vis - 1);
		int cx, cy;

		if (!gtk_widget_translate_coordinates(c->cell, w, 0, 0, &cx, &cy)) return (FALSE);
		bx = i < strip_vis ? cx - STRIP_GAP / 2 :
			cx + gtk_widget_get_allocated_width(c->cell) + STRIP_GAP / 2;
		y0 = cy;
		h = gtk_widget_get_allocated_height(c->cell);
	}
	else return (FALSE);
	if (!gtk_style_context_lookup_color(sc, "theme_selected_bg_color", &col))
		{ col.red = 0.9; col.green = 0.45; col.blue = 0.0; col.alpha = 1.0; }
	gdk_cairo_set_source_rgba(cr, &col);
	cairo_rectangle(cr, bx - 2, y0, 4, h);
	cairo_fill(cr);
	cairo_move_to(cr, bx - 7, y0);			/* Down-pointing, at the top */
	cairo_line_to(cr, bx + 7, y0);
	cairo_line_to(cr, bx, y0 + 9);
	cairo_close_path(cr);
	cairo_fill(cr);
	cairo_move_to(cr, bx - 7, y0 + h);		/* Up-pointing, at the bottom */
	cairo_line_to(cr, bx + 7, y0 + h);
	cairo_line_to(cr, bx, y0 + h - 9);
	cairo_close_path(cr);
	cairo_fill(cr);
	return (FALSE);
}

static gboolean dnd_scroll_tmo(gpointer data)
{
	double v;

	if (!dnd_scroll || (dnd_src < 0)) { dnd_tmo = 0; return (FALSE); }
	v = gtk_adjustment_get_value(strip_adj);
	gtk_adjustment_set_value(strip_adj, v + dnd_scroll);
	dnd_gap = dnd_gap_at(dnd_x);	/* The frames moved under the pointer */
	gtk_widget_queue_draw(strip_scr);
	return (TRUE);
}

static void dnd_set_scroll(int d)
{
	dnd_scroll = d;
	if (d && !dnd_tmo) dnd_tmo = threads_timeout_add(90, dnd_scroll_tmo, NULL);
}

/* The dragged items go before item T (T = items + 1: at the end) */
static void strip_drop_move(int t)
{
	int perm[MAX_LAYERS + 2], i, np = 0, cur;

	if (SOPS->busy() || (dnd_src < 1)) return;
	if ((t < 1) || !dnd_perm(t, perm)) return;
	SOPS->stop();
	memset(msel, 0, sizeof(msel));
	for (i = 1; i <= SOPS->items(); i++)
	{
		int j, mine = FALSE;

		for (j = 0; j < dnd_n; j++) if (dnd_sel[j] == perm[i]) mine = TRUE;
		if (mine) msel[i] = 1;
		if (perm[i] == dnd_src) np = i;
	}
	strip_keep++;
	cur = SOPS->move(perm, np);	/* The model reorders, and shows the carried image */
	strip_keep--;
	msel_anchor = np;
	if (cur > 0) strip_show(cur);	/* It stays in view */
	strip_labels();
}

/* What is carried: the thumbnail, or a pile of them with the number of images */
static GdkPixbuf *dnd_icon(int k, int n)
{
	GdkPixbuf *src = strip_thumb(k), *ic;
	int pw = gdk_pixbuf_get_width(src), ph = gdk_pixbuf_get_height(src);

	if (n < 2)
	{
		ic = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, pw, ph);
		gdk_pixbuf_fill(ic, 0);
		gdk_pixbuf_composite(src, ic, 0, 0, pw, ph, 0, 0, 1, 1,
			GDK_INTERP_NEAREST, 170);	/* Half see-through */
		return (ic);
	}
	{
		int shown = n > 3 ? 3 : n, off = 8, i, W = pw + off * (shown - 1) + 14, H = ph + off * (shown - 1) + 14;
		cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, W, H);
		cairo_t *cr = cairo_create(sf);
		char num[16];
		cairo_text_extents_t te;

		for (i = shown - 1; i >= 0; i--)
		{
			gdk_cairo_set_source_pixbuf(cr, src, off * i, off * i);
			cairo_paint_with_alpha(cr, 0.75);
			cairo_set_source_rgba(cr, 0, 0, 0, 0.6);
			cairo_set_line_width(cr, 1);
			cairo_rectangle(cr, off * i + 0.5, off * i + 0.5, pw - 1, ph - 1);
			cairo_stroke(cr);
		}
		/* Badge with the number of images */
		snprintf(num, sizeof(num), "\xc3\x97%i", n);
		cairo_select_font_face(cr, "sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
		cairo_set_font_size(cr, 14);
		cairo_text_extents(cr, num, &te);
		cairo_set_source_rgba(cr, 0.9, 0.45, 0.0, 0.95);
		cairo_rectangle(cr, W - te.width - 14, H - 24, te.width + 12, 22);
		cairo_fill(cr);
		cairo_set_source_rgb(cr, 1, 1, 1);
		cairo_move_to(cr, W - te.width - 8, H - 8);
		cairo_show_text(cr, num);
		cairo_destroy(cr);
		ic = gdk_pixbuf_get_from_surface(sf, 0, 0, W, H);
		cairo_surface_destroy(sf);
		return (ic);
	}
}

/* The cell I is greyed while the image it shows is being carried */
static void dnd_grey(int i)
{
	int j, on = FALSE, l;

	if (!pc[i].cell) return;
	l = SOPS->item(strip_first + i);
	if (dnd_src >= 0)
		for (j = 0; j < dnd_n; j++) if (dnd_sel[j] == l) on = TRUE;
	gtk_widget_set_opacity(pc[i].cell, on ? 0.45 : 1.0);
}

static void dnd_begin(GtkWidget *w, GdkDragContext *ctx, gpointer data)
{
	int k = strip_first + GPOINTER_TO_INT(data), i;

	dnd_src = SOPS->item(k);
	dnd_gap = 0;
	dnd_ok = FALSE;
	if (SOPS->busy() || (dnd_src < 1) || (k > SOPS->count()))
	{
		dnd_src = -1;
		gtk_drag_cancel(ctx);
		return;
	}
	/* One of the picked images: all of them go; any other: only this one */
	dnd_n = 0;
	if (msel[dnd_src])
		for (i = 1; i <= SOPS->items(); i++) if (msel[i]) dnd_sel[dnd_n++] = i;
	if (dnd_n < 2) { dnd_n = 1; dnd_sel[0] = dnd_src; }
	{
		GdkPixbuf *ic = dnd_icon(k, dnd_n);

		gtk_drag_set_icon_pixbuf(ctx, ic, gdk_pixbuf_get_width(ic) / 2,
			gdk_pixbuf_get_height(ic) / 2);
		g_object_unref(ic);
	}
	for (i = 0; i < strip_vis; i++) dnd_grey(i);	/* The origins, greyed */
}

static void dnd_get(GtkWidget *w, GdkDragContext *ctx, GtkSelectionData *sd,
	guint info, guint time, gpointer data)
{
	guchar one = 1;

	gtk_selection_data_set(sd, gtk_selection_data_get_target(sd), 8, &one, 1);
}

static void dnd_end(GtkWidget *w, GdkDragContext *ctx, gpointer data)
{
	int g = dnd_gap, ok = dnd_ok, i;

	dnd_gap = 0;
	dnd_ok = FALSE;
	dnd_set_scroll(0);
	for (i = 0; i < STRIP_POOL; i++)
		if (pc[i].cell)
		{
			gtk_widget_set_opacity(pc[i].cell, 1.0);
			gtk_widget_unset_state_flags(pc[i].btn,
				GTK_STATE_FLAG_ACTIVE | GTK_STATE_FLAG_PRELIGHT);
		}
	gtk_widget_queue_draw(strip_scr);
	if (ok && (dnd_src >= 1) && g)
		strip_drop_move(g <= SOPS->count() ? SOPS->item(g) : SOPS->items() + 1);
	for (i = 0; i < STRIP_POOL; i++) if (pc[i].cell) gtk_widget_queue_draw(pc[i].cell);
	dnd_src = -1;
	dnd_n = 0;
}

static gboolean dnd_motion(GtkWidget *w, GdkDragContext *ctx, int x, int y,
	guint time, gpointer data)
{
	int g, W = gtk_widget_get_allocated_width(w);

	if (dnd_src < 0) return (FALSE);
	dnd_x = x;
	g = dnd_gap_at(x);
	if (g != dnd_gap)
	{
		dnd_gap = g;
		gtk_widget_queue_draw(w);
	}
	dnd_set_scroll(x < 50 ? -1 : x > W - 50 ? 1 : 0);
	gdk_drag_status(ctx, g ? GDK_ACTION_MOVE : 0, time);
	return (TRUE);
}

static void dnd_leave(GtkWidget *w, GdkDragContext *ctx, guint time, gpointer data)
{
	dnd_gap = 0;
	dnd_set_scroll(0);
	gtk_widget_queue_draw(w);
}

static gboolean dnd_drop(GtkWidget *w, GdkDragContext *ctx, int x, int y,
	guint time, gpointer data)
{
	dnd_gap = dnd_gap_at(x);
	dnd_ok = (dnd_gap != 0);
	dnd_set_scroll(0);
	gtk_drag_finish(ctx, dnd_ok, FALSE, time);	/* The move itself is done when it ends */
	return (TRUE);
}

static void strip_dnd_cell(int i)
{
	scell *c = pc + i;

	gtk_drag_source_set(c->btn, GDK_BUTTON1_MASK, dnd_targets, 1, GDK_ACTION_MOVE);
	g_signal_connect(c->btn, "drag-begin", G_CALLBACK(dnd_begin), GINT_TO_POINTER(i));
	g_signal_connect(c->btn, "drag-data-get", G_CALLBACK(dnd_get), NULL);
	g_signal_connect(c->btn, "drag-end", G_CALLBACK(dnd_end), NULL);
	/* The delay boxes take text drops: not a place to drop an image */
	gtk_drag_dest_unset(c->spin);
}

static void strip_dnd_scr(GtkWidget *scr)
{
	gtk_drag_dest_set(scr, 0, dnd_targets, 1, GDK_ACTION_MOVE);
	g_signal_connect(scr, "drag-motion", G_CALLBACK(dnd_motion), NULL);
	g_signal_connect(scr, "drag-leave", G_CALLBACK(dnd_leave), NULL);
	g_signal_connect(scr, "drag-drop", G_CALLBACK(dnd_drop), NULL);
	g_signal_connect_after(scr, "draw", G_CALLBACK(dnd_draw), NULL);
}

static void strip_delete_cb(GtkWidget *w, gpointer data)
{
	int sel[MAX_LAYERS + 1], n;

	if (SOPS->busy()) return;
	SOPS->stop();
	n = strip_sel_list(sel);
	SOPS->remove(sel, n);	/* Asks first; the editor follows the change */
}

/* The Delete key on the strip (not in a delay box, where it edits the number) */
static gboolean strip_key(GtkWidget *w, GdkEventKey *ev, gpointer data)
{
	GtkWidget *top, *foc;

	if ((ev->keyval != GDK_KEY_Delete) && (ev->keyval != GDK_KEY_KP_Delete)) return (FALSE);
	if (ev->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK | GDK_SHIFT_MASK)) return (FALSE);
	top = gtk_widget_get_toplevel(w);
	foc = GTK_IS_WINDOW(top) ? gtk_window_get_focus(GTK_WINDOW(top)) : NULL;
	if (!foc || !GTK_IS_BUTTON(foc) || !gtk_widget_is_ancestor(foc, w)) return (FALSE);
	strip_delete_cb(NULL, NULL);
	return (TRUE);
}

static void strip_create(void **slot, const strip_ops *ops)
{
	GtkWidget *scr = gtk_scrolled_window_new(NULL, NULL), *row, *left;
	int i;

	sops = ops;
	memset(pc, 0, sizeof(pc));
	strip_vis = 1;
	strip_first = 1;
	strip_free_thumbs();
	/* The strip does not ask for its length: the window decides how many cells */
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scr),
		GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
	gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scr), TRUE);
	strip_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_container_add(GTK_CONTAINER(scr), strip_box);
	strip_scr = scr;
	strip_adj = gtk_adjustment_new(0, 0, 1, 1, 1, 1);
	strip_bar = gtk_scrollbar_new(GTK_ORIENTATION_HORIZONTAL, strip_adj);
	g_signal_connect(strip_adj, "value-changed", G_CALLBACK(strip_scrolled), NULL);
	g_signal_connect(scr, "size-allocate", G_CALLBACK(strip_resize), NULL);
	gtk_widget_add_events(scr, GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK);
	g_signal_connect(scr, "scroll-event", G_CALLBACK(strip_wheel), NULL);
	g_signal_connect(strip_bar, "scroll-event", G_CALLBACK(strip_wheel), NULL);
	for (i = 0; i < STRIP_POOL; i++) strip_cell_new(i);
	strip_dnd_scr(scr);
	/* The strip and its scrollbar. Picking and moving images: see the tip */
	row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_box_pack_start(GTK_BOX(left), scr, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(left), strip_bar, FALSE, FALSE, 0);
	gtk_widget_set_tooltip_text(strip_bar, __("Ctrl + click or Shift + click on the thumbnails selects several images; drag them to move them; the Delete key deletes them (it asks first)"));
	gtk_box_pack_start(GTK_BOX(row), left, TRUE, TRUE, 0);
	g_signal_connect(row, "key-press-event", G_CALLBACK(strip_key), NULL);
	gtk_box_pack_start(GTK_BOX(*slot), row, FALSE, FALSE, 0);
	gtk_widget_show_all(row);
}

/* The strip, as the animation window uses it: the frames are the layers */
static int fs_count(void) { return (fw ? fw->n : 0); }
static int fs_items(void) { return (layers_total); }
static int fs_item(int k) { return (flayer(k)); }
static int fs_current(void) { return (fw->sel); }
static int fs_ready(void) { return (fw && fw->buf); }
static int fs_busy(void) { return (!fw || fw->busy || fw->lock); }
static void fs_stop(void) { play_stop(); }

static GdkPixbuf *fs_thumb(int k)
{
	GdkPixbuf *pb;

	thumb_plain = (frames_mode == FRAMES_STAY);
	render_frame(k);
	thumb_plain = FALSE;
	pb = buf_pixbuf(THUMB_W, THUMB_H);
	return (pb);
}

static const char *fs_tip(int k) { return (layer_table[flayer(k)].name); }

/* Number, images and selection of frame K */
static char *fs_label(int k, int *shown)
{
	fstep *st;
	char txt[160];
	int on, num;

	if ((fw->cur < 1) || (fw->cur > fw->ns)) return (NULL);
	st = fw->steps + fw->cur;
	on = (frames_mode == FRAMES_STAY) ? (k - 1 == fw->sel) : (k == st->k);
	num = frames_mode == FRAMES_STAY ? k - 1 : flayer(k);
	snprintf(txt, sizeof(txt), on ? "<b>%i</b>" : "%i", num);
	*shown = on;
	if (frames_mode != FRAMES_STAY)
	{
		/* Images of this frame: itself and its in-between images */
		int first = fw->first[k], cnt = (k < fw->n ? fw->first[k + 1] : fw->ns + 1) - first;
		char *e, *cc = g_strdup_printf("%i i", cnt);	/* Same in every language */

		e = g_strdup_printf("%s / <small>%s / %i-%i</small>", txt, cc,
			first, first + cnt - 1);
		g_free(cc);
		return (e);
	}
	if (k > 1)
	{
		/* First and last image of the layer: overlaps show up here */
		int st0 = stay_start(k - 1), d = layer_table[k - 1].ar_dur;
		int ge = layer_table[k - 1].ar_end;

		return (ge > 0 ? g_strdup_printf("%s / <small>%i-%i \xe2\x86\x92 %i</small>", txt, st0,
			st0 + (d > 0 ? d : 0), ge) :
			g_strdup_printf("%s / <small>%i-%i</small>", txt, st0, st0 + (d > 0 ? d : 0)));
	}
	return (g_strdup(txt));
}

static int fs_delay(int k) { return (frames_mode == FRAMES_STAY ? -1 : frame_delay(k)); }

static void fs_set_delay(int k, int ms)
{
	fmt_free();
	layer_table[flayer(k)].delay = ms;
	layers_changed = 1;
	build_steps();
	update_total();
	show_frame(fw->cur);
}

static void fs_go(int k) { thumb_go(k); }
static void fs_picks(const int *it, int n) { layers_select_these((int *)it, n); }

static int fs_move(const int *perm, int np)
{
	int cur = bg_fixed() ? np : np + 1;		/* Its frame */

	layers_reorder(perm);
	build_strip();
	if (fw->ns > 0)
	{
		thumb_go(cur);		/* The image which was carried becomes the current one */
		return (cur);
	}
	return (0);
}

static void fs_remove(const int *it, int n) { layers_delete_these((int *)it, n); }

static const strip_ops fw_strip_ops = {
	fs_count, fs_items, fs_item, fs_current, fs_ready, fs_busy, fs_stop,
	fs_thumb, fs_tip, fs_label, fs_delay, fs_set_delay, fs_go, fs_picks,
	fs_move, fs_remove
};

static void build_strip(void)
{
	fw->lock = TRUE;
	strip_free_thumbs();
	get_dims(&fw->w, &fw->h);
	free(fw->buf);
	fw->buf = malloc(fw->w * fw->h * 4);
	fw->n = nframes();
	{
		double f = (double)PREV_W / fw->w, f2 = (double)PREV_H / fw->h;
		int nw = fw->w, nh = fw->h;

		if (f2 < f) f = f2;
		if (f != 1.0)
		{
			nw = (int)(fw->w * f); if (nw < 1) nw = 1;
			nh = (int)(fw->h * f); if (nh < 1) nh = 1;
		}
		gtk_widget_set_size_request(fw->image, nw, nh);
		fw->pw = nw;
		fw->ph = nh;
	}
	if (fw->buf)
	{
		strip_range();
		strip_rebind();
	}
	if ((fw->sel < 0) || (fw->sel > layers_total)) fw->sel = layers_total > 0 ? 1 : 0;
	fw->lock = FALSE;
	build_steps();
	if (fw->cur > fw->ns) fw->cur = fw->ns;
	update_total();
}

/* Layers may have been added or removed while the window is open */
static void frames_sync(void)
{
	int w, h;

	get_dims(&w, &h);
	if ((w != fw->w) || (h != fw->h) || (nframes() != fw->n))
	{
		build_strip();
		if (fw->cur > fw->ns) fw->cur = fw->ns;
	}
}

///	PLAYBACK

static void set_play_icon(void)
{
	GtkWidget *img = gtk_image_new_from_icon_name(fw->playing ?
		"media-playback-pause" : "media-playback-start", GTK_ICON_SIZE_BUTTON);

	gtk_button_set_label(GTK_BUTTON(fw->play), "");
	gtk_button_set_image(GTK_BUTTON(fw->play), img);
	gtk_button_set_always_show_image(GTK_BUTTON(fw->play), TRUE);
}

/* The audio track, if any, follows the preview: it starts with the first
 * image played and starts again with every round of the loop */
static void audio_ensure(void)
{
	char *p;

	if (audio_loaded()) return;
	p = comp_audio;
	if (p && p[0]) audio_load(p);
}

/* Time of the beginning of the image K (1 = first), in seconds */
static double audio_offset(int k)
{
	double ms = 0;
	int i;

	for (i = 1; (i < k) && (i <= fw->ns); i++) ms += fw->steps[i].delay;
	return (ms / 1000.0);
}

/* A sound as long as the whole animation (generated music) loops by itself:
 * stopping and restarting it at every cycle leaves a small gap */
static int audio_fits_anim(void)
{
	double d = audio_length() - audio_offset(fw->ns + 1);

	return ((fw->ns > 0) && (d > -0.03) && (d < 0.03));
}

static void audio_start(int k)
{
	audio_ensure();
	if (!audio_loaded()) return;
	audio_set_loop((k == 1) && (fw->r0 == 0) && fw->loop && audio_fits_anim());
	audio_play_from(audio_offset(k));
}

static void play_stop(void)
{
	audio_stop();
	if (fw->timer) g_source_remove(fw->timer);
	fw->timer = 0;
	fw->playing = FALSE;
	fw->r0 = fw->r1 = 0;
	if (fw->rngbtn)
	{
		fw->rnglock++;
		cmd_set(FWD->rngS, FALSE);
		fw->rnglock--;
	}
	set_play_icon();
}

static gboolean play_tick(gpointer data);
static gint64 play_due;	/* When the image now shown should have appeared (monotonic clock, microseconds) */

/* Waits for the delay of the image just shown, counted from the moment it
 * was due and not from the end of its drawing: drawing an image takes time
 * too, and adding it to every delay made the preview slower than the file */
static guint play_schedule(int delay)
{
	gint64 now = g_get_monotonic_time(), wait;

	play_due += (gint64)delay * 1000;
	wait = (play_due - now + 500) / 1000;
	if (wait < 1)
	{
		/* The drawing alone is longer than the delay: no catching up */
		wait = 1;
		play_due = now;
	}
	return (threads_timeout_add((guint)wait, play_tick, NULL));
}

static gboolean play_tick(gpointer data)
{
	int next, lo = 1, hi;

	fw->timer = 0;
	if (!fw->playing) return (FALSE);
	frames_sync();
	if (fw->ns < 1) { play_stop(); return (FALSE); }
	hi = fw->ns;
	if (fw->r0 > 0)
	{
		lo = fw->r0 > fw->ns ? fw->ns : fw->r0;
		if ((fw->r1 >= lo) && (fw->r1 < hi)) hi = fw->r1;
	}
	next = fw->cur + 1;
	if (next > hi)
	{
		if (!fw->loop) { play_stop(); return (FALSE); }
		next = lo;
		if (!audio_is_looping()) audio_start(lo);
	}
	show_frame(next);
	fw->timer = play_schedule(fw->steps[next].delay);
	return (FALSE);
}

/* Play always starts from the first image; the button is a pause while playing */
static void play_clicked(FEV)
{
	if (fw->busy) return;
	if (fw->playing) { play_stop(); return; }
	play_stop();
	frames_sync();
	if (fw->ns < 1) return;
	fw->r0 = fw->r1 = 0;
	play_due = g_get_monotonic_time();
	show_frame(1);
	fw->playing = TRUE;
	set_play_icon();
	audio_start(1);
	fw->timer = play_schedule(fw->steps[1].delay);
}

/* Images belonging to the selected frame (one layer per image) or layer
 * (layers stay): its transition, or its travel up to the arrival */
static int sel_range(int *lo, int *hi)
{
	if (frames_mode == FRAMES_STAY)
	{
		layer_node *t = sel_layer();
		int a, b;

		if (!t) return (FALSE);
		a = stay_start(fw->sel);
		b = a + (t->ar_dur > 0 ? t->ar_dur : 0);
		if (a > fw->ns) a = fw->ns;
		if (b > fw->ns) b = fw->ns;
		*lo = a; *hi = b;
		return (TRUE);
	}
	else
	{
		int k = fw->steps[fw->cur].k;

		*lo = fw->first[k];
		*hi = k < fw->n ? fw->first[k + 1] - 1 : fw->ns;
		return (*hi >= *lo);
	}
}

static void range_toggled(FEV)
{
	GtkToggleButton *b = GTK_TOGGLE_BUTTON(fw->rngbtn);
	int lo, hi, on;

	if (fw->rnglock || fw->busy) return;
	on = gtk_toggle_button_get_active(b);
	play_stop(); /* Stops any playback; OFF ends here */
	if (!on) return;
	frames_sync();
	if ((fw->ns < 1) || !sel_range(&lo, &hi)) return;
	fw->rnglock++;
	gtk_toggle_button_set_active(b, TRUE);
	fw->rnglock--;
	fw->r0 = lo;
	fw->r1 = hi;
	play_due = g_get_monotonic_time();
	show_frame(lo);
	fw->playing = TRUE;
	set_play_icon();
	audio_start(lo);
	fw->timer = play_schedule(fw->steps[lo].delay);
}

static void step_by(int d)
{
	if (fw->busy) return;
	play_stop();
	frames_sync();
	show_frame(fw->cur + d);
}

static void step_prev(FEV) { step_by(-1); }
static void step_next(FEV) { step_by(1); }

/* ---- Music generator: the soundtrack of a small animation ---- */

typedef struct {
	int style, mood, bpm, secs, loop, choir, key, melody, pad, drums;	/* secs: seconds x 100 */
	int seedh, seedm, seedr;	/* Draws: harmony, melody, rhythm */
	int hist[32][3], nh;	/* The previous draws */
	void **bpmS, **seedhS, **seedmS, **seedrS, **secsS, **ok, **res;
	char *tmpf;		/* Temporary file of the preview */
	char *expl;		/* The explanation under the settings (wraps) */
} mus_dlg;

static char *mus_style_txt[] = { N_("Cartoon"), N_("Pop"), N_("Jazz"), N_("Country"), N_("Waltz"), N_("Reggae"), N_("Blues"), N_("Sci-fi") };
static char *mus_key_txt[] = { N_("Auto"), "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
static char *mus_mel_txt[] = { N_("Auto"), N_("Lead"), N_("Synth"), N_("Bell"), N_("Organ"), N_("Harmonica"),
	N_("Accordion"), N_("Saxophone"), N_("Trumpet"), N_("Guitar"), N_("Banjo"), N_("Electric piano") };
static char *mus_pad_txt[] = { N_("Auto"), N_("Pad"), N_("Strings"), N_("None") };
static char *mus_drums_txt[] = { N_("Auto"), N_("None") };
static char *mus_choir_txt[] = { N_("None"), N_("Light"), N_("Marked"), N_("Full") };
static char *mus_mood_txt[] = { N_("Happy"), N_("Sad"), N_("Calm"), N_("Dynamic") };

static void mus_changed(FEV)
{
	mus_dlg *d = dt;

	run_query(wdata);
	cmd_set(d->bpmS, music_default_bpm(d->style, d->mood));
}

static void mus_choir_changed(FEV)
{
	run_query(wdata);
}

/* Calculates the music of the dialog, in a WAV file */
static int mus_make(mus_dlg *d, const char *path)
{
	music_set_choir(d->choir);
	music_set_voices(d->melody, d->pad, d->drums);
	return (music_write_wav3(path, d->style, d->mood, d->bpm, d->secs / 100.0,
		(unsigned)d->seedh, (unsigned)d->seedm, (unsigned)d->seedr, d->key, d->loop));
}

static void mus_preview(FEV)
{
	mus_dlg *d = dt;
	int s;

	run_query(wdata);
	audio_stop();
	if (!d->tmpf) d->tmpf = g_build_filename(g_get_tmp_dir(), "andypop-music-preview.wav", NULL);
	/* The preview is limited to 2 minutes: it is quick to calculate */
	{
		int full = d->secs;

		if (d->secs > 12000) d->secs = 12000;
		s = mus_make(d, d->tmpf);
		d->secs = full;
	}
	if (s || audio_load(d->tmpf))
	{
		alert_box(_("Error"), _("The music cannot be made or played"), NULL);
		return;
	}
	audio_play_from(0.0);
}

/* Takes the total duration of the animation */
static void mus_anim_dur(FEV)
{
	mus_dlg *d = dt;
	double t = 0;
	int s, v;

	for (s = 1; s <= fw->ns; s++) t += fw->steps[s].delay;
	v = (int)floor(t / 10.0 + 0.5);
	if (v < 100) v = 100;
	if (v > 360000) v = 360000;
	cmd_set(d->secsS, v);
}

/* New draws (which of the three: bits 1, 2, 4), then the music is played */
static void mus_redraw(mus_dlg *d, void **wdata, int what, void **where, int mask)
{
	run_query(wdata);
	if (d->nh == 32)
	{
		memmove(d->hist[0], d->hist[1], 31 * sizeof(d->hist[0]));
		d->nh--;
	}
	d->hist[d->nh][0] = d->seedh;
	d->hist[d->nh][1] = d->seedm;
	d->hist[d->nh][2] = d->seedr;
	d->nh++;
	if (mask & 1) d->seedh = (int)(g_random_int() % 999999) + 1;
	if (mask & 2) d->seedm = (int)(g_random_int() % 999999) + 1;
	if (mask & 4) d->seedr = (int)(g_random_int() % 999999) + 1;
	cmd_set(d->seedhS, d->seedh);
	cmd_set(d->seedmS, d->seedm);
	cmd_set(d->seedrS, d->seedr);
	mus_preview(d, wdata, what, where);
}

static void mus_again(FEV) { mus_redraw(dt, wdata, what, where, 7); }
static void mus_again_h(FEV) { mus_redraw(dt, wdata, what, where, 1); }
static void mus_again_m(FEV) { mus_redraw(dt, wdata, what, where, 2); }
static void mus_again_r(FEV) { mus_redraw(dt, wdata, what, where, 4); }

/* Back to the previous draws */
static void mus_back(FEV)
{
	mus_dlg *d = dt;

	run_query(wdata);
	if (d->nh <= 0) return;
	d->nh--;
	d->seedh = d->hist[d->nh][0];
	d->seedm = d->hist[d->nh][1];
	d->seedr = d->hist[d->nh][2];
	cmd_set(d->seedhS, d->seedh);
	cmd_set(d->seedmS, d->seedm);
	cmd_set(d->seedrS, d->seedr);
	mus_preview(dt, wdata, what, where);
}

#define WBbase mus_dlg
static void *mus_code[] = {
	WINDOWm(N_("Music generator")),
	TABLE(3, 13),
	TLLABEL(N_("Style"), 0, 0),
	TLOPTle(mus_style_txt, MUS_STYLES, style, mus_changed, 1, 0, 1),
	TLLABEL(N_("Mood"), 0, 1),
	TLOPTle(mus_mood_txt, MUS_MOODS, mood, mus_changed, 1, 1, 1),
	TLLABEL(N_("Tempo (beats per minute)"), 0, 2),
	REF(bpmS), TLSPIN(bpm, MUS_BPM_MIN, MUS_BPM_MAX, 1, 2),
	TLLABEL(N_("Duration (s)"), 0, 3),
	REF(secsS), TLFSPIN(secs, 100, 360000, 1, 3),
	TLLABEL(N_("Key"), 0, 4),
	TLOPTle(mus_key_txt, 13, key, mus_choir_changed, 1, 4, 1),
	TLLABEL(N_("Harmony draw (key, chords)"), 0, 5),
	REF(seedhS), TLSPIN(seedh, 1, 999999, 1, 5),
	TLBUTTON(" ", mus_again_h, 2, 5), ICON("view-refresh"), TIP(N_("Other harmony")),
	TLLABEL(N_("Melody draw"), 0, 6),
	REF(seedmS), TLSPIN(seedm, 1, 999999, 1, 6),
	TLBUTTON(" ", mus_again_m, 2, 6), ICON("view-refresh"), TIP(N_("Other melody")),
	TLLABEL(N_("Rhythm draw"), 0, 7),
	REF(seedrS), TLSPIN(seedr, 1, 999999, 1, 7),
	TLBUTTON(" ", mus_again_r, 2, 7), ICON("view-refresh"), TIP(N_("Other rhythm")),
	TLLABEL(N_("Choir"), 0, 8),
	TLOPTle(mus_choir_txt, 4, choir, mus_choir_changed, 1, 8, 1),
	TLLABEL(N_("Melody instrument"), 0, 9),
	TLOPTle(mus_mel_txt, 12, melody, mus_choir_changed, 1, 9, 1),
	TLLABEL(N_("Pad"), 0, 10),
	TLOPTle(mus_pad_txt, 4, pad, mus_choir_changed, 1, 10, 1),
	TLLABEL(N_("Drums"), 0, 11),
	TLOPTle(mus_drums_txt, 2, drums, mus_choir_changed, 1, 11, 1),
	TLCHECKl(N_("Loop (no ending: the end joins the beginning)"), loop, 0, 12, 2),
	WDONE,
	WLABELp(expl),
	HSEP,
	HBOXP,
	BUTTON(N_("Duration of the animation"), mus_anim_dur),
	BUTTON(N_("Preview"), mus_preview),
	BUTTON(N_("Another draw"), mus_again),
	BUTTON(" ", mus_back), ICON("go-previous"), TIP(N_("Previous draw")),
	WDONE,
	EQBOXB,
	CANCELBTN(N_("Cancel"), dialog_event),
	REF(ok), OKBTN(N_("Use this music ..."), dialog_event),
	WDONE,
	WDIALOG(res)
};
#undef WBbase

/* Dialog, then the music is kept in a WAV file of the person's choice and
 * becomes the audio track. TRUE if the audio track has changed */
static int music_dialog(void)
{
	mus_dlg v, *dt;
	void **dd;
	double t = 0;
	int s, ok, changed = FALSE;

	memset(&v, 0, sizeof(v));
	v.expl = __("The same settings and the same draws always give the same music. Each draw changes one part only");
	for (s = 1; s <= fw->ns; s++) t += fw->steps[s].delay;
	v.secs = (int)floor(t / 10.0 + 0.5);	/* The exact duration of the animation */
	if (v.secs < 500) v.secs = 500;
	v.loop = inifile_get_gint32("musicLoop", 1) ? 1 : 0;
	v.style = inifile_get_gint32("musicStyle", 0);
	v.mood = inifile_get_gint32("musicMood", 0);
	v.choir = inifile_get_gint32("musicChoir", 2);
	if ((v.choir < 0) || (v.choir > 3)) v.choir = 2;
	if ((v.style < 0) || (v.style >= MUS_STYLES)) v.style = 0;
	if ((v.mood < 0) || (v.mood >= MUS_MOODS)) v.mood = 0;
	v.bpm = music_default_bpm(v.style, v.mood);
	v.seedh = (int)(g_random_int() % 999999) + 1;
	v.seedm = (int)(g_random_int() % 999999) + 1;
	v.seedr = (int)(g_random_int() % 999999) + 1;
	v.melody = inifile_get_gint32("musicMelody", 0);
	v.pad = inifile_get_gint32("musicPad", 0);
	v.drums = inifile_get_gint32("musicDrums", 0);
	if ((v.melody < 0) || (v.melody > 11)) v.melody = 0;
	if ((v.pad < 0) || (v.pad > 3)) v.pad = 0;
	if ((v.drums < 0) || (v.drums > 1)) v.drums = 0;
	v.key = inifile_get_gint32("musicKey", 0);
	if ((v.key < 0) || (v.key > 12)) v.key = 0;
	dd = run_create(mus_code, &v, sizeof(v));
	dt = GET_DDATA(dd);
	run_query(dd);
	ok = origin_slot(dt->res) == dt->ok;
	audio_stop();
	if (ok)
	{
		GtkWidget *dlg = gtk_file_chooser_dialog_new(_("Save the music"),
			GTK_WINDOW(fw->win), GTK_FILE_CHOOSER_ACTION_SAVE,
			_("Cancel"), GTK_RESPONSE_CANCEL, _("Save"), GTK_RESPONSE_ACCEPT, NULL);
		char *last = inifile_get("animAudioLast", ""), *dir = last && last[0] ?
			g_path_get_dirname(last) : NULL, *name;

		name = g_strdup_printf("music-%s-%s-%d-%d-%d.wav", (const char *[]){ "cartoon", "pop", "jazz", "country", "waltz", "reggae", "blues", "scifi" }[dt->style],
			dt->mood == MUS_MOOD_SAD ? "sad" : dt->mood == MUS_MOOD_CALM ? "calm" : dt->mood == MUS_MOOD_DYNAMIC ? "dynamic" : "happy", dt->seedh, dt->seedm, dt->seedr);
		gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dlg), TRUE);
		if (dir && g_file_test(dir, G_FILE_TEST_IS_DIR))
			gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dlg), dir);
		gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dlg), name);
		if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT)
		{
			char *fn = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));

			if (fn && (mus_make(dt, fn) || audio_load(fn)))
				alert_box(_("Error"), _("The music cannot be made or played"), NULL);
			else if (fn)
			{
				g_free(comp_audio);
				comp_audio = g_strdup(fn);
				layers_changed = 1;
				changed = TRUE;
				inifile_set("animAudioLast", fn);
				inifile_set_gint32("musicStyle", dt->style);
				inifile_set_gint32("musicMood", dt->mood);
				inifile_set_gint32("musicLoop", dt->loop);
				inifile_set_gint32("musicChoir", dt->choir);
				inifile_set_gint32("musicKey", dt->key);
				inifile_set_gint32("musicMelody", dt->melody);
				inifile_set_gint32("musicPad", dt->pad);
				inifile_set_gint32("musicDrums", dt->drums);
			}
			g_free(fn);
		}
		gtk_widget_destroy(dlg);
		g_free(dir);
		g_free(name);
	}
	if (dt->tmpf)
	{
		g_unlink(dt->tmpf);
		g_free(dt->tmpf);
	}
	run_destroy(dd);
	if (!changed)	/* The preview is gone: the previous audio track comes back */
	{
		audio_unload();
		if (comp_audio && comp_audio[0]) audio_load(comp_audio);
	}
	return (changed);
}

/* Choose the audio track (WAV, MP3, FLAC) or remove it */
/* Tooltip of the audio button: what the track is */
static void audio_tip_update(void)
{
	char tip[256];
	double len = audio_length();
	char *p = comp_audio;

	if (!fw->audiobtn) return;
	if (audio_loaded() && p && p[0])
		snprintf(tip, sizeof(tip), "%s (%.1f s)", p, len);
	else snprintf(tip, sizeof(tip), "%s", _("Audio track for the preview: none"));
	gtk_widget_set_tooltip_text(fw->audiobtn, tip);
}

static void audio_pick_file(GtkWidget *item, gpointer user)
{
	GtkWidget *dlg = gtk_file_chooser_dialog_new(_("Audio track"),
		GTK_WINDOW(fw->win), GTK_FILE_CHOOSER_ACTION_OPEN,
		_("Cancel"), GTK_RESPONSE_CANCEL, _("Open"), GTK_RESPONSE_ACCEPT, NULL);
	GtkFileFilter *flt = gtk_file_filter_new();
	char *cur = comp_audio && comp_audio[0] ? comp_audio : inifile_get("animAudioLast", "");

	gtk_file_filter_set_name(flt, _("Audio files (WAV, MP3, FLAC, OGG)"));
	gtk_file_filter_add_pattern(flt, "*.wav");
	gtk_file_filter_add_pattern(flt, "*.WAV");
	gtk_file_filter_add_pattern(flt, "*.mp3");
	gtk_file_filter_add_pattern(flt, "*.MP3");
	gtk_file_filter_add_pattern(flt, "*.flac");
	gtk_file_filter_add_pattern(flt, "*.FLAC");
	gtk_file_filter_add_pattern(flt, "*.ogg");
	gtk_file_filter_add_pattern(flt, "*.OGG");
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), flt);
	if (cur && cur[0]) gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(dlg), cur);
	if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT)
	{
		char *fn = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));

		if (fn)
		{
			if (audio_load(fn)) alert_box(_("Error"),
				_("This audio file cannot be played"), NULL);
			else
			{
				g_free(comp_audio);
				comp_audio = g_strdup(fn);
				layers_changed = 1;
				inifile_set("animAudioLast", fn);	/* Only where the chooser opens */
			}
			g_free(fn);
		}
	}
	gtk_widget_destroy(dlg);
	audio_tip_update();
}

static void audio_generate(GtkWidget *item, gpointer user)
{
	music_dialog();
	audio_tip_update();
}

static void audio_remove(GtkWidget *item, gpointer user)
{
	audio_unload();
	if (comp_audio) layers_changed = 1;
	g_free(comp_audio);
	comp_audio = NULL;
	audio_tip_update();
}

/* The Audio button: a small menu, choose a file, generate a music or remove */
static void audio_clicked(FEV)
{
	GtkWidget *menu = gtk_menu_new(), *it;

	it = gtk_menu_item_new_with_label(_("Select an existing audio file ..."));
	g_signal_connect(it, "activate", G_CALLBACK(audio_pick_file), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
	it = gtk_menu_item_new_with_label(_("Generate music ..."));
	g_signal_connect(it, "activate", G_CALLBACK(audio_generate), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
	if (comp_audio && comp_audio[0])
	{
		it = gtk_menu_item_new_with_label(_("Remove the audio"));
		g_signal_connect(it, "activate", G_CALLBACK(audio_remove), NULL);
		gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
	}
	gtk_widget_show_all(menu);
	g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
	if (fw->audiobtn) gtk_menu_popup_at_widget(GTK_MENU(menu), fw->audiobtn,
		GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, NULL);
	else gtk_menu_popup_at_pointer(GTK_MENU(menu), NULL);
}

static void loop_toggled(FEV)
{
	fw->loop = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(fw->loopchk));
}

static void ghost_toggled(FEV);

static void solo_toggled(FEV)
{
	if (fw->busy) return;
	fw->solo = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(fw->solochk));
	if (fw->ghostchk)
	{
		/* "Others faded" only means something with "Selected layer only":
		 * switching that off also clears it (it used to stay ticked, greyed) */
		if (!fw->solo && fw->ghost)
		{
			fw->ghost = FALSE;
			g_signal_handlers_block_matched(fw->ghostchk, G_SIGNAL_MATCH_FUNC,
				0, 0, NULL, (gpointer)ghost_toggled, NULL);
			cmd_set(FWD->ghostS, FALSE);
			g_signal_handlers_unblock_matched(fw->ghostchk, G_SIGNAL_MATCH_FUNC,
				0, 0, NULL, (gpointer)ghost_toggled, NULL);
		}
		cmd_sensitive(FWD->ghostS, fw->solo);
	}
	show_frame(fw->cur ? fw->cur : 1);
}

static void ghost_toggled(FEV)
{
	if (fw->busy) return;
	fw->ghost = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(fw->ghostchk));
	show_frame(fw->cur ? fw->cur : 1);
}

static void all_clicked(FEV)
{
	int k, d = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->alld));

	if (fw->busy) return;
	if (frames_mode == FRAMES_STAY) return; /* Own delay field there */
	fmt_free();
	fw->lock = TRUE;
	for (k = 1; k <= fw->n; k++)
	{
		layer_table[flayer(k)].delay = d;
	}
	strip_rebind();
	fw->lock = FALSE;
	layers_changed = 1;
	build_steps();
	update_total();
	show_frame(fw->cur);
}

///	TRANSITIONS

static int cur_layer(void)
{
	return ((fw->cur >= 1) && (fw->cur <= fw->ns) ? fw->steps[fw->cur].k : 0);
}

/* Show the transition settings of the frame being displayed */
static void update_panel(void)
{
	char txt[LAYER_NAMELEN + 160];
	int k = cur_layer(), ok = (k > 0) && (k < fw->n);

	fw->lock++;
	if (k > 0)
	{
		snprintf(txt, sizeof(txt), __("after frame %i:"), k);
		cmd_setv(FWD->trlabS, txt, LABEL_VALUE);
		cmd_set(FWD->trmodeS, layer_table[flayer(k)].tr_mode);
		cmd_set(FWD->trnS, layer_table[flayer(k)].tr_n);
		cmd_set(FWD->treaseS, layer_table[flayer(k)].tr_ease);
	}
	cmd_sensitive(FWD->trmodeS, ok);
	cmd_sensitive(FWD->trnS, ok);
	cmd_sensitive(FWD->treaseS, ok);
	cmd_sensitive(FWD->trallS, ok);
	fw->lock--;
}

static void trans_changed(FEV)
{
	int k = cur_layer(), first;

	if (fw->lock || fw->busy || (k < 1) || (k >= fw->n)) return;
	play_stop();
	/* "None": no in-between image either */
	if (where && (*origin_slot(where) == fw->trmode) && !gtk_combo_box_get_active(GTK_COMBO_BOX(fw->trmode)))
	{
		fw->lock++;
		cmd_set(FWD->trnS, 0);
		fw->lock--;
	}
	layer_table[flayer(k)].tr_mode = gtk_combo_box_get_active(GTK_COMBO_BOX(fw->trmode));
	layer_table[flayer(k)].tr_n = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->trn));
	layer_table[flayer(k)].tr_ease = gtk_combo_box_get_active(GTK_COMBO_BOX(fw->trease));
	layers_changed = 1;
	build_steps();
	update_total();
	/* Show the first in-between if there is one, else the frame itself */
	first = fw->first[k];
	show_frame(first + (layer_table[flayer(k)].tr_mode && layer_table[flayer(k)].tr_n ? 1 : 0));
}

static void trans_all_clicked(FEV)
{
	int k = cur_layer(), i;

	if (fw->busy || (k < 1) || (k >= fw->n)) return;
	play_stop();
	for (i = 1; i < fw->n; i++)
	{
		layer_table[flayer(i)].tr_mode = layer_table[flayer(k)].tr_mode;
		layer_table[flayer(i)].tr_n = layer_table[flayer(k)].tr_n;
		layer_table[flayer(i)].tr_ease = layer_table[flayer(k)].tr_ease;
	}
	layers_changed = 1;
	build_steps();
	update_total();
	if (fw->cur > fw->ns) fw->cur = fw->ns;
	show_frame(fw->cur);
}

///	"LAYERS STAY" MODE

static layer_node *sel_layer(void)
{
	/* Layer 0 is the background: nothing to animate */
	return ((fw->sel >= 1) && (fw->sel <= layers_total) ? layer_table + fw->sel : NULL);
}

static void restart_view(void)
{
	build_steps();
	update_total();
	if (fw->cur > fw->ns) fw->cur = fw->ns;
	show_frame(fw->cur ? fw->cur : 1);
}

/* X and Y shown in the panel are those of the CENTRE of the layer, stored
 * positions stay those of its top-left corner (as in the layers window). To
 * show the corner instead, make these two return 0 */
static int hw_of(int k)
{
	return (live_image(k)->width / 2);
}

static int hh_of(int k)
{
	return (live_image(k)->height / 2);
}

/* After editing a layer, show the image where the change can be seen:
 * its start (WHERE 0), the middle of its travel (1) or its end (2) */
static void restart_view_layer(int where)
{
	layer_node *t = sel_layer();
	int img = 1;

	build_steps();
	update_total();
	if (t)
	{
		int d = t->ar_dur > 0 ? t->ar_dur : 0;

		img = stay_start(fw->sel) + (where == 2 ? d : where == 1 ? d / 2 : 0);
		if (where >= 10) img = where - 10;
	}
	if (img > fw->ns) img = fw->ns;
	want_sim = !drag_on && ((where == 0) || (where >= 10));
	show_frame(img);
}

/* Ranges of the panel: a layer to animate needs real values, while the panel
 * of layer 0 shows nothing but zeros */
static void cpanel_ranges(int zero)
{
	int img = zero ? 0 : 1, zm = zero ? 0 : 10, i;

	gtk_spin_button_set_range(GTK_SPIN_BUTTON(fw->arstart), img, STAY_MAX_IMAGES);
	gtk_spin_button_set_range(GTK_SPIN_BUTTON(fw->arsc), zm, 400);
	gtk_spin_button_set_range(GTK_SPIN_BUTTON(fw->arzm), zm, 400);
	gtk_spin_button_set_range(GTK_SPIN_BUTTON(fw->arend), zero ? 0 : 1, 100);
	for (i = 0; i < 2; i++)
	{
		gtk_spin_button_set_range(GTK_SPIN_BUTTON(fw->wpsc[i]), zm, 400);
		if (zero) gtk_spin_button_set_range(GTK_SPIN_BUTTON(fw->wpimg[i]), 0, STAY_MAX_IMAGES);
	}
}

/* Layer 0 is the reference and background: every setting is blocked and zero */
static void mark_row(GtkWidget *w, int on);

static void cpanel_layer0(void)
{
	GtkWidget **all[] = { &fw->arstart, &fw->ardur, &fw->ardurms, &fw->arx, &fw->ary, &fw->arop,
		&fw->arsc, &fw->arzm, &fw->arrs, &fw->arrt, &fw->arend, &fw->aex, &fw->aey, &fw->argone, NULL };
	int i;

	fw->lock++;
	cpanel_ranges(TRUE);
	for (i = 0; all[i]; i++)
		gtk_spin_button_set_value(GTK_SPIN_BUTTON(*all[i]), 0);
	for (i = 0; i < 2; i++)
	{
		cmd_set(FWD->wpS[i][0], FALSE);
		cmd_set(FWD->wpS[i][1], 0);
		cmd_set(FWD->wpS[i][2], 0);
		cmd_set(FWD->wpS[i][3], 0);
		cmd_set(FWD->wpS[i][4], 0);
		cmd_set(FWD->wpS[i][5], 0);
		cmd_set(FWD->wpS[i][6], 0);
	}
	gtk_combo_box_set_active(GTK_COMBO_BOX(fw->arease), 0);
	cmd_setv(FWD->stimgS, "0", LABEL_VALUE);
	cmd_setv(FWD->enimgS, "0", LABEL_VALUE);
	gtk_label_set_text(GTK_LABEL(fw->arlab),
		__("Layer 0  -  the background of the animation: nothing to animate here"));
	for (i = 0; i < 4; i++) mark_row(fw->rowlab[i], FALSE);
	gtk_widget_set_sensitive(fw->arbox, FALSE);
	fw->lock--;
}

/* Highlight of a row of the table while the viewer shows its image */
static void mark_row(GtkWidget *w, int on)
{
	GtkStyleContext *c;

	if (!w) return;
	c = gtk_widget_get_style_context(w);
	if (on) gtk_style_context_add_class(c, "cp-row");
	else gtk_style_context_remove_class(c, "cp-row");
}

static void update_cpanel(void)
{
	layer_node *t = sel_layer();
	char txt[96];

	if (!t)
	{
		if (fw->sel == 0) cpanel_layer0();
		return;
	}
	gtk_widget_set_sensitive(fw->arbox, TRUE);
	fw->lock++;
	cpanel_ranges(FALSE);
	{
		/* Start and duration stay inside the animation (total fixed by the user) */
		int n = frames_cn > 0 ? stay_total() : STAY_MAX_IMAGES;

		gtk_spin_button_set_range(GTK_SPIN_BUTTON(fw->arstart), 1, n);
		/* "Stop" cannot go beyond the last image (also after the total was reduced) */
		if (frames_cn > 0)
		{
			int k;

			for (k = 1; k <= layers_total; k++)
				if (layer_table[k].ar_end > n) layer_table[k].ar_end = n;
		}
		gtk_spin_button_set_range(GTK_SPIN_BUTTON(fw->argone), 0, n);
		gtk_spin_button_set_range(GTK_SPIN_BUTTON(fw->ardur), 0,
			n > stay_start(fw->sel) ? n - stay_start(fw->sel) : 0);
		gtk_spin_button_set_range(GTK_SPIN_BUTTON(fw->ardurms), 0,
			(n > stay_start(fw->sel) ? n - stay_start(fw->sel) : 0) * FRAME_DELAY_MAX);
	}
	{
		int px, py, po, pz, pr;
		char nm[LAYER_NAMELEN + 8];

		/* The name given by the user follows the number */
		if (t->name[0]) snprintf(nm, sizeof(nm), " (%s)", t->name);
		else nm[0] = '\0';
		if (stay_pose(fw->sel, fw->cur, &px, &py, &po, &pz, &pr))
			snprintf(txt, sizeof(txt), __("Layer %i%s  -  image %i: X %i, Y %i, opacity %i %%, zoom %i %%, rotation %i °  -  %.1f fps"),
				fw->sel, nm, fw->cur, px + hw_of(fw->sel), py + hh_of(fw->sel), po, pz, pr,
				1000.0 / fw->steps[fw->cur].delay);
		else if ((t->ar_end > 0) && (fw->cur > t->ar_end))
			snprintf(txt, sizeof(txt), __("Layer %i%s  -  image %i: gone"),
				fw->sel, nm, fw->cur);
		else snprintf(txt, sizeof(txt), __("Layer %i%s  -  image %i: not there yet"),
			fw->sel, nm, fw->cur);
	}
	gtk_label_set_text(GTK_LABEL(fw->arlab), txt);
	cmd_set(FWD->arstS, stay_start(fw->sel));
	cmd_set(FWD->ardurS, t->ar_dur);
	gtk_spin_button_set_increments(GTK_SPIN_BUTTON(fw->ardurms), frames_cdelay, frames_cdelay * 10);
	cmd_set(FWD->ardmsS, stay_layer_ms(fw->sel));
	cmd_set(FWD->argoneS, t->ar_end > 0 ? t->ar_end : 0);
	cmd_set(FWD->arldS, t->ar_delay > 0 ? t->ar_delay : frames_cdelay);
	gtk_combo_box_set_active(GTK_COMBO_BOX(fw->arease), t->ar_ease);
	cmd_set(FWD->arxS, (t->ar_pose ? t->ar_x : t->x) + hw_of(fw->sel));
	cmd_set(FWD->aryS, (t->ar_pose ? t->ar_y : t->y) + hh_of(fw->sel));
	cmd_set(FWD->arscS, t->ar_sc > 0 ? t->ar_sc : arr_zoom(t));
	cmd_set(FWD->arzmS, arr_zoom(t));
	cmd_set(FWD->arrsS, t->ar_rsset ? t->ar_rs : t->ar_rt);
	cmd_set(FWD->arrtS, t->ar_rt);
	cmd_set(FWD->aropS, t->ar_op > 0 ? t->ar_op - 1 : t->opacity);
	cmd_set(FWD->arendS, t->opacity);
	cmd_set(FWD->aexS, t->x + hw_of(fw->sel));
	cmd_set(FWD->aeyS, t->y + hh_of(fw->sel));
	{
		int st = stay_start(fw->sel), d = t->ar_dur > 0 ? t->ar_dur : 0, i;
		char num[16];

		snprintf(num, sizeof(num), "%i", st);
		cmd_setv(FWD->stimgS, num, LABEL_VALUE);
		snprintf(num, sizeof(num), "%i", st + d);
		cmd_setv(FWD->enimgS, num, LABEL_VALUE);
		for (i = 0; i < 2; i++)
		{
			int on = t->wp[i][WP_ON] && (d >= 2);
			double f = on ? t->wp[i][WP_T] / 1000.0 : (i + 1) / 3.0, fx, fy, fo, fz, fr;

			if (on && (t->wp[i][WP_ON] == 1))
			{
				fx = t->wp[i][WP_X]; fy = t->wp[i][WP_Y]; fo = t->wp[i][WP_O];
				fz = t->wp[i][WP_S] > 0 ? t->wp[i][WP_S] : 100;
				fr = t->wp[i][WP_R];
			}
			else straight_at(t, t->x, t->y, t->opacity, f, &fx, &fy, &fo, &fz, &fr);
			cmd_set(FWD->wpS[i][0], on);
			cmd_sensitive(FWD->wpS[i][0], d >= 2);
			gtk_spin_button_set_range(GTK_SPIN_BUTTON(fw->wpimg[i]), st + 1,
				st + (d >= 2 ? d - 1 : 1));
			cmd_set(FWD->wpS[i][1], st + (int)floor(f * d + 0.5));
			cmd_set(FWD->wpS[i][2], (int)floor(fx + 0.5) + hw_of(fw->sel));
			cmd_set(FWD->wpS[i][3], (int)floor(fy + 0.5) + hh_of(fw->sel));
			cmd_set(FWD->wpS[i][4], clamp_op(fo));
			cmd_set(FWD->wpS[i][5], (int)floor(fz + 0.5) < 10 ? 10 : (int)floor(fz + 0.5));
			cmd_set(FWD->wpS[i][6], (int)floor(fr + 0.5));
			cmd_sensitive(FWD->wpS[i][6], on);
			cmd_sensitive(FWD->wpS[i][1], on);
			cmd_sensitive(FWD->wpS[i][2], on);
			cmd_sensitive(FWD->wpS[i][3], on);
			cmd_sensitive(FWD->wpS[i][4], on);
			cmd_sensitive(FWD->wpS[i][5], on);
		}
	}
	{
		/* The row (start, points, arrival) whose image is the one displayed */
		int st = stay_start(fw->sel), d = t->ar_dur > 0 ? t->ar_dur : 0, i;

		mark_row(fw->rowlab[0], st == fw->cur);
		mark_row(fw->rowlab[3], st + d == fw->cur);
		for (i = 0; i < 2; i++)
			mark_row(fw->rowlab[1 + i],
				gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(fw->wpchk[i])) &&
				(gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->wpimg[i])) == fw->cur));
	}
	cmd_set(FWD->artotalS, fw->ns);
	cmd_set(FWD->ardelayS, frames_cdelay);
	fw->lock--;
}

/* With a total fixed by the user, no layer may end after the last image: its
 * start stays in the animation and its duration is shortened if needed (in
 * automatic mode the total follows the layers, so nothing can exceed) */
static void fit_layer(layer_node *t, int k)
{
	int n = frames_cn > 0 ? stay_total() : 0, s = stay_start(k), d;

	if (n >= 1)
	{
		if (s > n) s = n;
		d = t->ar_dur > 0 ? t->ar_dur : 0;
		if (s + d > n) d = n - s;
		if (s != stay_start(k)) t->ar_start = s;
		t->ar_dur = d;
	}
	/* It cannot disappear before it has arrived */
	d = t->ar_dur > 0 ? t->ar_dur : 0;
	if ((t->ar_end > 0) && (t->ar_end < stay_start(k) + d)) t->ar_end = stay_start(k) + d;
}

/* Last image of the layer (0 = it stays until the end of the animation) */
static void cpanel_gone(GtkWidget *w, gpointer data)
{
	layer_node *t = sel_layer();
	int v;

	if (fw->lock || fw->busy || !t) return;
	play_stop();
	v = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->argone));
	t->ar_end = v < 0 ? 0 : v;
	fit_layer(t, fw->sel);
	fmt_free();
	layers_changed = 1;
	update_cpanel();
	restart_view_layer(1);
}

/* Delay of the images of this layer's travel (the general delay when equal) */
static void cpanel_ldelay(GtkWidget *w, gpointer data)
{
	layer_node *t = sel_layer();
	int v;

	if (fw->lock || fw->busy || !t) return;
	play_stop();
	v = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->arld));
	t->ar_delay = v == frames_cdelay ? 0 : v;
	fmt_free();
	layers_changed = 1;
	update_cpanel();
	restart_view_layer(1);
}

static void cpanel_timing(GtkWidget *w, gpointer data)
{
	layer_node *t = sel_layer();

	if (fw->lock || fw->busy || !t) return;
	play_stop();
	t->ar_start = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->arstart));
	if (w == fw->ardurms)	/* Entered in ms: rounded to whole images of the delay */
	{
		int ms = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->ardurms));
		int dl = t->ar_delay > 0 ? t->ar_delay : frames_cdelay > 0 ? frames_cdelay : 1;

		t->ar_dur = (ms + dl / 2) / dl;
		if ((ms > 0) && (t->ar_dur < 1)) t->ar_dur = 1;
	}
	else t->ar_dur = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->ardur));
	t->ar_ease = gtk_combo_box_get_active(GTK_COMBO_BOX(fw->arease));
	fit_layer(t, fw->sel);
	layers_changed = 1;
	update_cpanel();	/* Shows the corrected values and ranges */
	restart_view_layer(1);
}

static void cpanel_pos(GtkWidget *w, gpointer data)
{
	layer_node *t = sel_layer();

	if (fw->lock || fw->busy || !t) return;
	play_stop();
	t->ar_x = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->arx)) - hw_of(fw->sel);
	t->ar_y = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->ary)) - hh_of(fw->sel);
	t->ar_pose = TRUE;
	if (!t->ar_dur) { t->ar_dur = 10; fit_layer(t, fw->sel); } /* A start position needs a travel time */
	layers_changed = 1;
	restart_view_layer(0);
}

static void cpanel_opacity(GtkWidget *w, gpointer data)
{
	layer_node *t = sel_layer();

	if (fw->lock || fw->busy || !t) return;
	play_stop();
	{
		int v = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->arop));

		/* Always explicit once the user sets it (stored as value + 1 so
		 * that 0 is a valid start); otherwise the start would follow the
		 * arrival opacity whenever the two happened to be equal */
		t->ar_op = v + 1;
	}
	if (!t->ar_dur) { t->ar_dur = 10; fit_layer(t, fw->sel); }
	layers_changed = 1;
	restart_view_layer(0);
}

/* Zoom at the start of the movement (percent; 100 = layer size) */
static void cpanel_zoom(GtkWidget *w, gpointer data)
{
	layer_node *t = sel_layer();

	if (fw->lock || fw->busy || !t) return;
	play_stop();
	t->ar_sc = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->arsc));
	if (!t->ar_dur) { t->ar_dur = 10; fit_layer(t, fw->sel); }
	layers_changed = 1;
	restart_view_layer(0);
}

/* Rotation at the start of the movement (degrees) */
static void cpanel_rot(GtkWidget *w, gpointer data)
{
	layer_node *t = sel_layer();

	if (fw->lock || fw->busy || !t) return;
	play_stop();
	t->ar_rs = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->arrs));
	t->ar_rsset = TRUE;
	if (!t->ar_dur) { t->ar_dur = 10; fit_layer(t, fw->sel); }
	layers_changed = 1;
	restart_view_layer(0);
}

/* The start values (position, opacity, zoom) follow the arrival ones for as
 * long as they were never set. Before an arrival value is changed they are
 * fixed at their present value, so that changing the arrival leaves the
 * start alone */
static void fix_start_values(layer_node *t)
{
	if (!t->ar_pose)
	{
		t->ar_pose = TRUE;
		t->ar_x = t->x;
		t->ar_y = t->y;
	}
	if (t->ar_op <= 0) t->ar_op = t->opacity + 1;
	if (t->ar_sc <= 0) t->ar_sc = arr_zoom(t);
	if (!t->ar_rsset) { t->ar_rsset = TRUE; t->ar_rs = t->ar_rt; }
}

/* Rotation on arrival: the angle the layer keeps afterwards */
static void cpanel_rot_arr(GtkWidget *w, gpointer data)
{
	layer_node *t = sel_layer();

	if (fw->lock || fw->busy || !t) return;
	play_stop();
	fix_start_values(t);
	t->ar_rt = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->arrt));
	layers_changed = 1;
	restart_view_layer(2);
}

/* Zoom on arrival: the size the layer keeps afterwards */
static void cpanel_zoom_arr(GtkWidget *w, gpointer data)
{
	layer_node *t = sel_layer();

	if (fw->lock || fw->busy || !t) return;
	play_stop();
	fix_start_values(t);
	t->ar_zm = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->arzm));
	layers_changed = 1;
	restart_view_layer(2);
}

/* Opacity on arrival is the layer's own opacity: written back to the layer
 * (and its window) so both always agree */
static void cpanel_arrival(GtkWidget *w, gpointer data)
{
	layer_node *t = sel_layer();
	int v = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->arend));

	if (fw->lock || fw->busy || !t || (v == t->opacity)) return;
	play_stop();
	fix_start_values(t);
	select_main_layer(fw->sel);
	layer_set_opacity(fw->sel, v);
	restart_view_layer(2);
}

/* Position on arrival is the layer's own position: moved through the layers
 * code so that the layers window follows */
static void cpanel_arrpos(GtkWidget *w, gpointer data)
{
	layer_node *t = sel_layer();
	int x, y;

	if (fw->lock || fw->busy || !t) return;
	x = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->aex)) - hw_of(fw->sel);
	y = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->aey)) - hh_of(fw->sel);
	if ((x == t->x) && (y == t->y)) return;
	play_stop();
	fix_start_values(t);
	select_main_layer(fw->sel);
	move_layer_relative(fw->sel, x - t->x, y - t->y);
	layers_changed = 1;
	restart_view_layer(2);
}

/* Intermediate point I (0 or 1): switched on, or one of its values changed */
static void cpanel_wp(GtkWidget *w, gpointer data)
{
	layer_node *t = sel_layer();
	int i = GPOINTER_TO_INT(data), st, d, on, img;

	if (fw->lock || fw->busy || !t) return;
	play_stop();
	st = stay_start(fw->sel);
	d = t->ar_dur;
	on = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(fw->wpchk[i]));
	if (on && (d < 2)) on = FALSE;
	if (on && !t->wp[i][WP_ON])
	{
		/* Just switched on: starts exactly on the straight-line path, so
		 * nothing moves until a value is changed */
		double fx, fy, fo, fz, fr;

		t->wp[i][WP_T] = i ? 667 : 333;
		straight_at(t, t->x, t->y, t->opacity, t->wp[i][WP_T] / 1000.0, &fx, &fy, &fo, &fz, &fr);
		t->wp[i][WP_R] = (int)floor(fr + 0.5);
		t->wp[i][WP_X] = (int)floor(fx + 0.5);
		t->wp[i][WP_Y] = (int)floor(fy + 0.5);
		t->wp[i][WP_O] = clamp_op(fo);
		t->wp[i][WP_S] = (int)floor(fz + 0.5);
		t->wp[i][WP_ON] = 2;	/* Automatic until X, Y or opacity is edited */
	}
	else if (on)
	{
		if (w == fw->wpimg[i])	/* Moment only: the values are kept */
		{
			int v = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->wpimg[i]));

			v = (v - st) * 1000 / d;
			t->wp[i][WP_T] = v < 1 ? 1 : v > 999 ? 999 : v;
		}
		else
		{
			t->wp[i][WP_X] = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->wpx[i])) - hw_of(fw->sel);
			t->wp[i][WP_Y] = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->wpy[i])) - hh_of(fw->sel);
			t->wp[i][WP_O] = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->wpop[i]));
			t->wp[i][WP_S] = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->wpsc[i]));
			t->wp[i][WP_R] = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->wprt[i]));
			t->wp[i][WP_ON] = 1;	/* Now fixed */
		}
	}
	else t->wp[i][WP_ON] = FALSE;
	layers_changed = 1;
	update_cpanel();
	img = st + (t->wp[i][WP_ON] ? (t->wp[i][WP_T] * d + 500) / 1000 : d / 2);
	restart_view_layer(10 + img);
}

/* Start just outside the picture: 0 left, 1 right, 2 top, 3 bottom */
static void cpanel_side(GtkWidget *w, gpointer data)
{
	layer_node *t = sel_layer();
	image_info *im;
	int side = GPOINTER_TO_INT(data);

	if (fw->busy || !t) return;
	play_stop();
	layer_copy_from_main(layer_selected);
	im = &t->image->image_;
	t->ar_x = t->x;
	t->ar_y = t->y;
	if (side == 0) t->ar_x = layer_table[0].x - im->width;
	else if (side == 1) t->ar_x = layer_table[0].x + fw->w;
	else if (side == 2) t->ar_y = layer_table[0].y - im->height;
	else t->ar_y = layer_table[0].y + fw->h;
	t->ar_pose = TRUE;
	if (!t->ar_dur) { t->ar_dur = 10; fit_layer(t, fw->sel); }
	layers_changed = 1;
	update_cpanel();
	restart_view_layer(0);
}

static void cpanel_nomove(GtkWidget *w, gpointer data)
{
	layer_node *t = sel_layer();

	if (fw->busy || !t) return;
	play_stop();
	t->ar_pose = FALSE;
	t->wp[0][WP_ON] = t->wp[1][WP_ON] = FALSE;
	/* Back to the nominal state: centred on layer 0, opacity and size 100 % */
	t->ar_sc = 0;
	t->ar_rs = t->ar_rsset = t->ar_rt = 0;
	if (fw->sel >= 1)
	{
		select_main_layer(fw->sel);
		layer_put_neutral(fw->sel);
	}
	layers_changed = 1;
	update_cpanel();
	restart_view_layer(2);
}

/* The length of the animation changes: the start and duration of the layers
 * (in images) follow the new length proportionally, so that the timing of
 * the whole is kept. Positions of intermediate points are fractions of the
 * travel, they follow by themselves */
/* The proportion is always computed from the layers as the user left them,
 * not from the previous rescaling: otherwise the rounding of small steps
 * (one image at a time) would cancel every change. The reference is taken
 * again whenever the layers differ from what the last rescaling wrote */
static int rs_ok, rs_n, rs_total;
static int rs_bs[MAX_LAYERS + 2], rs_bd[MAX_LAYERS + 2];	/* Reference */
static int rs_os[MAX_LAYERS + 2], rs_od[MAX_LAYERS + 2];	/* Last result */

static void rescale_layers(int oldn, int newn)
{
	double r;
	int k;

	if (rs_ok && (rs_n == layers_total))
		for (k = 1; k <= layers_total; k++)
			if ((layer_table[k].ar_start != rs_os[k]) || (layer_table[k].ar_dur != rs_od[k]))
				{ rs_ok = FALSE; break; }
	if (!rs_ok || (rs_n != layers_total))
	{
		for (k = 1; k <= layers_total; k++)
		{
			rs_bs[k] = stay_start(k);
			rs_bd[k] = layer_table[k].ar_dur > 0 ? layer_table[k].ar_dur : 0;
		}
		rs_n = layers_total;
		rs_total = oldn;
		rs_ok = TRUE;
	}
	r = (double)newn / rs_total;
	for (k = 1; k <= layers_total; k++)
	{
		layer_node *t = layer_table + k;
		int d = rs_bd[k];
		int ns = (int)floor((rs_bs[k] - 1) * r + 0.5) + 1;
		int nd = (int)floor(d * r + 0.5);

		if (d && (nd < 1)) nd = 1;
		if (ns > newn) ns = newn;
		if (ns + nd > newn) nd = newn - ns;
		t->ar_start = rs_os[k] = ns;
		t->ar_dur = rs_od[k] = nd;
	}
}

static void cpanel_total(FEV)
{
	int oldn, newn, k, last = 0;

	if (fw->lock || fw->busy) return;
	if ((fmt_sel == FMT_CUSTOM) && (frames_mode == FRAMES_STAY))
	{
		/* Images x duration: the layers are spread over the new number of
		 * images, the delay follows to keep the duration */
		int d, n = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->artotal));
		double dur = gtk_spin_button_get_value(GTK_SPIN_BUTTON(fw->ardurt));

		play_stop();
		for (k = 1; k <= layers_total; k++) layer_table[k].ar_delay = 0;
		stay_apply_total(n);
		d = (int)floor(dur / n + 0.5);
		frames_cdelay = d < FRAME_DELAY_MIN ? FRAME_DELAY_MIN : d > FRAME_DELAY_MAX ? FRAME_DELAY_MAX : d;
		fw->lock++;
		cmd_set(FWD->ardelayS, frames_cdelay);
		fw->lock--;
		layers_changed = 1;
		restart_view();
		update_cpanel();
		refresh_info();
		return;
	}
	fmt_free();
	play_stop();
	oldn = stay_total();
	newn = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->artotal));
	for (k = 1; k <= layers_total; k++)
	{
		int e = stay_start(k) + (layer_table[k].ar_dur > 0 ? layer_table[k].ar_dur : 0);

		if (e > last) last = e;
	}
	/* The timing of the layers is left alone: the length only adds or removes
	 * a margin after the last layer. Only when the new length cuts into the
	 * layers are they all scaled down to end with the animation. (The
	 * formats do spread the layers proportionally.) */
	if ((oldn > 0) && (newn < last) && (last > 0)) rescale_layers(last, newn);
	frames_cn_set(newn, "cpanel_total");
	layers_changed = 1;
	restart_view();
	update_cpanel();
}

static void cpanel_delay(FEV)
{
	if (fw->lock || fw->busy) return;
	if (fmt_sel != FMT_CUSTOM) fmt_free();
	play_stop();
	frames_cdelay = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->ardelay));
	layers_changed = 1;
	restart_view();
	update_cpanel();	/* The durations in ms follow the delay */
	fmt_custom_ui();
	refresh_info();
}

/* "Images x duration": the total duration was typed, the delay of every image follows */
static void cpanel_durt(FEV)
{
	int k, d, n;

	if (fw->lock || fw->busy || (frames_mode != FRAMES_STAY)) return;
	play_stop();
	n = stay_total();
	d = (int)floor(gtk_spin_button_get_value(GTK_SPIN_BUTTON(fw->ardurt)) / n + 0.5);
	for (k = 1; k <= layers_total; k++) layer_table[k].ar_delay = 0;
	frames_cdelay = d < FRAME_DELAY_MIN ? FRAME_DELAY_MIN : d > FRAME_DELAY_MAX ? FRAME_DELAY_MAX : d;
	fw->lock++;
	cmd_set(FWD->ardelayS, frames_cdelay);
	fw->lock--;
	layers_changed = 1;
	restart_view();
	update_cpanel();
	refresh_info();
}

///	"ONE LAYER PER IMAGE": the resting position, opacity and zoom of the frame's layer

/* Redraw the thumbnail of frame K after its layer was changed */
static void refresh_thumb(int k)
{
	if ((k < 1) || (k > fw->n)) return;
	strip_invalidate(k);
}

/* Values of the layer of frame K in its J-th in-between image of M, as
 * render_core() draws them (same rules): position, opacity and zoom change
 * from one image to the next during a transition */
static void trans_values(int k, int j, int m, int *x, int *y, int *o, int *z)
{
	layer_node *a = layer_table + k, *b = layer_table + (k < layers_total ? k + 1 : k);
	int mode = a->tr_mode, oo;
	double t = (double)j / (m + 1), e = a->tr_ease ? t * t * (3.0 - 2.0 * t) : t;
	double px = a->x, py = a->y, oa = a->opacity, za = arr_zoom(a), zb = arr_zoom(b);

	if (k == 0) mode &= TR_FADE;
	if (mode & TR_MOVE)
	{
		px = lerp_d(a->x, b->x, e);
		py = lerp_d(a->y, b->y, e);
		oa = lerp_d(a->opacity, b->opacity, e);
		if (k > 0) za = lerp_d(za, zb, e);
	}
	if (mode & TR_FADE) oo = clamp_op(oa * (1.0 - e));
	else oo = clamp_op(oa);
	*x = (int)floor(px + 0.5);
	*y = (int)floor(py + 0.5);
	*o = oo < 1 ? 1 : oo;
	*z = (int)floor(za + 0.5);
}

static GtkWidget *sp_ini, *sp_ctl;
static int moving_now;	/* The panel shows an in-between image */

static void update_spanel(void)
{
	int k = cur_layer(), l = flayer(k), zero = (l < 1);
	layer_node *t;
	char txt[160];

	if ((frames_mode == FRAMES_STAY) || (k < 1) || (l < 0) || (l > layers_total)) return;
	t = layer_table + l;
	fw->lock++;
	moving_now = FALSE;
	gtk_spin_button_set_range(GTK_SPIN_BUTTON(fw->spo), zero ? 0 : 1, 100);
	gtk_spin_button_set_range(GTK_SPIN_BUTTON(fw->spz), zero ? 0 : 10, 400);
	if (zero)
	{
		cmd_set(FWD->spxS, 0);
		cmd_set(FWD->spyS, 0);
		cmd_set(FWD->spoS, 0);
		cmd_set(FWD->spzS, 0);
		gtk_label_set_text(GTK_LABEL(fw->splab),
			__("Frame 1 is layer 0, the reference of the animation: nothing to set here"));
	}
	else
	{
		fstep *st = fw->steps + fw->cur;
		int moving = (fw->cur >= 1) && (fw->cur <= fw->ns) && (st->k == k) && (st->j > 0) && (st->m > 0);

		if (moving)
		{
			/* An in-between image: the values are computed, not settable */
			int x, y, o, z;

			trans_values(l, st->j, st->m, &x, &y, &o, &z);
			cmd_set(FWD->spxS, x + hw_of(l));
			cmd_set(FWD->spyS, y + hh_of(l));
			cmd_set(FWD->spoS, o);
			cmd_set(FWD->spzS, z);
			snprintf(txt, sizeof(txt), __("Frame %i  -  transition image %i / %i (values of this image)"),
				k, st->j, st->m);
		}
		else
		{
			cmd_set(FWD->spxS, t->x + hw_of(l));
			cmd_set(FWD->spyS, t->y + hh_of(l));
			cmd_set(FWD->spoS, t->opacity);
			cmd_set(FWD->spzS, (int)floor(arr_zoom(t) + 0.5));
			snprintf(txt, sizeof(txt), __("Frame %i  -  position, opacity and zoom of its layer"), k);
		}
		gtk_label_set_text(GTK_LABEL(fw->splab), txt);
		moving_now = moving;
	}
	if (sp_ctl) gtk_widget_set_sensitive(sp_ctl, !zero && !moving_now);
	if (sp_ini) gtk_widget_set_sensitive(sp_ini, !zero && !moving_now && ini_ok);
	fw->lock--;
}

/* A value of the frame's layer changed: its thumbnail and the preview follow */
static void spanel_done(int k)
{
	layers_changed = 1;
	refresh_thumb(k);
	show_frame(fw->cur);
}

static void spanel_pos(GtkWidget *w, gpointer data)
{
	int k = cur_layer(), l = flayer(k), x, y;
	layer_node *t;

	if (fw->lock || fw->busy || (frames_mode == FRAMES_STAY) || (l < 1)) return;
	t = layer_table + l;
	x = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->spx)) - hw_of(l);
	y = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->spy)) - hh_of(l);
	if ((x == t->x) && (y == t->y)) return;
	play_stop();
	select_main_layer(l);
	move_layer_relative(l, x - t->x, y - t->y);
	spanel_done(k);
}

static void spanel_opacity(GtkWidget *w, gpointer data)
{
	int k = cur_layer(), l = flayer(k), v;

	if (fw->lock || fw->busy || (frames_mode == FRAMES_STAY) || (l < 1)) return;
	v = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->spo));
	if (v == layer_table[l].opacity) return;
	play_stop();
	select_main_layer(l);
	layer_set_opacity(l, v);
	spanel_done(k);
}

static void spanel_zoom(GtkWidget *w, gpointer data)
{
	int k = cur_layer(), l = flayer(k), v;

	if (fw->lock || fw->busy || (frames_mode == FRAMES_STAY) || (l < 1)) return;
	v = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->spz));
	if (v == (int)floor(arr_zoom(layer_table + l) + 0.5)) return;
	play_stop();
	select_main_layer(l);
	layer_table[l].ar_zm = v;
	spanel_done(k);
}

static void ini_capture(void)
{
	int i;

	if (ini_ok) return;
	for (i = 0; i <= layers_total; i++)
	{
		ini_x[i] = layer_table[i].x;
		ini_y[i] = layer_table[i].y;
	}
	ini_ok = TRUE;
}

/* Centre the layer of the displayed frame on layer 0, or put it back where it
 * was when the editor was opened */
static void spanel_place(GtkWidget *w, gpointer data)
{
	int k = cur_layer(), l = flayer(k), x, y;
	layer_node *t;

	if (fw->lock || fw->busy || (frames_mode == FRAMES_STAY) || (l < 1)) return;
	t = layer_table + l;
	if (GPOINTER_TO_INT(data))
	{
		if (!ini_ok) return;
		x = ini_x[l];
		y = ini_y[l];
	}
	else
	{
		x = layer_table[0].x + live_image(0)->width / 2 - live_image(l)->width / 2;
		y = layer_table[0].y + live_image(0)->height / 2 - live_image(l)->height / 2;
	}
	if ((x == t->x) && (y == t->y)) return;
	play_stop();
	select_main_layer(l);
	move_layer_relative(l, x - t->x, y - t->y);
	update_spanel();
	spanel_done(k);
}

/* Every layer except layer 0 back to the neutral values, as at the start of
 * the setting: centred, opacity 100, zoom 100 */
/* "Layers stay": every layer back to nominal - no movement, timing left to
 * the default, centred on layer 0, opacity and size 100 - and a free format */
static void cpanel_reset_all(FEV)
{
	int i, l;

	if (fw->lock || fw->busy || (frames_mode != FRAMES_STAY)) return;
	if (!fw_ask(__("Put every layer back to its starting values (no movement, one image each, centred, opacity 100, zoom 100)?"))) return;
	play_stop();
	l = fw->sel;
	for (i = 1; i <= layers_total; i++)
	{
		layer_node *t = layer_table + i;

		/* One image per layer, one after the other: layer k appears on image k */
		t->ar_start = i;
		t->ar_dur = 1;
		t->ar_delay = 0;
		t->ar_end = 0;
		t->ar_pose = FALSE;
		t->wp[0][WP_ON] = t->wp[1][WP_ON] = FALSE;
		t->ar_sc = 0;
		select_main_layer(i);
		layer_put_neutral(i);
	}
	if ((l >= 1) && (l <= layers_total)) select_main_layer(l);
	/* One image for each layer, the last one included, which arrives on the image after it */
	frames_cn_set(layers_total + 1 > STAY_MAX_IMAGES ? STAY_MAX_IMAGES : layers_total + 1, "cpanel_reset_all");
	for (i = 1; i <= layers_total; i++) fit_layer(layer_table + i, i);
	rs_ok = FALSE;
	fmt_free();
	layers_changed = 1;
	restart_view();
	update_cpanel();
}

static void spanel_reset_all(FEV)
{
	int i, k = cur_layer(), l = flayer(k);

	if (fw->lock || fw->busy || (frames_mode == FRAMES_STAY)) return;
	if (!fw_ask(__("Put every layer back to its starting values (centred, opacity 100, zoom 100, no transition)?"))) return;
	play_stop();
	for (i = 1; i <= layers_total; i++)
	{
		select_main_layer(i);
		layer_put_neutral(i);
	}
	if ((l >= 0) && (l <= layers_total)) select_main_layer(l);
	for (i = 0; i <= layers_total; i++)
	{
		layer_table[i].tr_mode = 0;
		layer_table[i].tr_n = 0;
		layer_table[i].tr_ease = 0;
	}
	layers_changed = 1;
	build_steps();
	update_total();
	if (fw->cur > fw->ns) fw->cur = fw->ns;
	for (i = 1; i <= fw->n; i++) refresh_thumb(i);
	update_panel();
	update_spanel();
	show_frame(fw->cur);
}

/* A format of the list: delay and length of the animation */
/* A format gives a new length: the layers follow it. Layers with timing are
 * scaled in proportion; if none has any (all at the default: start 1, no
 * duration) they are spread evenly over the whole animation, one after the
 * other, each lasting until the next one starts */
static void stay_apply_from(int oldn, int newn)
{
	int k, timed = FALSE, seq1;

	for (k = 1; k <= layers_total; k++)
		if ((layer_table[k].ar_dur > 0) || (layer_table[k].ar_start > 1))
			{ timed = TRUE; break; }
	seq1 = timed && (frames_seq_state() == 1);
	if (timed)
	{
		if ((oldn > 0) && (newn != oldn))
		{
			rescale_layers(oldn, newn);
			/* A plain sequence stays one: each layer lasts until the next
			 * one arrives (the rounding leaves no overlap or hole) */
			if (seq1)
				for (k = 1; k < layers_total; k++)
				{
					int d = stay_start(k + 1) - stay_start(k);

					layer_table[k].ar_dur = rs_od[k] = d > 0 ? d : 0;
				}
			for (k = 1; k <= layers_total; k++)	/* Last image shown follows too */
				if (layer_table[k].ar_end > 0)
				{
					int e = (int)floor(layer_table[k].ar_end * (double)newn / oldn + 0.5);

					layer_table[k].ar_end = e < 1 ? 1 : e > newn ? newn : e;
				}
		}
	}
	else if (layers_total > 0)
	{
		for (k = 1; k <= layers_total; k++)
		{
			int s0 = 1 + (int)floor((double)(k - 1) * newn / layers_total);
			int s1 = k < layers_total ?
				1 + (int)floor((double)k * newn / layers_total) : newn + 1;

			if (s0 > newn) s0 = newn;
			layer_table[k].ar_start = s0;
			layer_table[k].ar_dur = s1 - s0 > 0 ? s1 - s0 : 0;
			if (s0 + layer_table[k].ar_dur > newn)
				layer_table[k].ar_dur = newn - s0;
		}
		rs_ok = FALSE;
	}
	frames_cn_set(newn, "stay_apply_total");
}

static void stay_apply_total(int newn)
{
	stay_apply_from(stay_total(), newn);
}

/* Formats of the user: "animFmt0" ... in the settings file, "total|delay|name" */
static void fmt_load(void)
{
	int i, n = 0;

	for (i = 0; i < FMT_BUILTIN; i++)
	{
		snprintf(ad_fmt[i].name, sizeof(ad_fmt[i].name), "%s", fmt_bi[i].name);
		ad_fmt[i].delay = fmt_bi[i].delay;
		ad_fmt[i].total = fmt_bi[i].total;
		ad_fmt[i].maxms = fmt_bi[i].maxms;
		ad_fmt[i].user = FALSE;
	}
	ad_nfmt = FMT_BUILTIN;
	for (i = 0; i < FMT_USER_MAX; i++)
	{
		char key[24], *v;
		int tot, del, p = 0;

		snprintf(key, sizeof(key), "animFmt%i", i);
		v = inifile_get(key, "");
		if (!v || !v[0] || (sscanf(v, "%i|%i|%n", &tot, &del, &p) < 2) || (p <= 0)) continue;
		if ((tot < 0) || (tot > STAY_MAX_IMAGES) || (del < FRAME_DELAY_MIN) ||
			(del > FRAME_DELAY_MAX) || !v[p]) continue;
		snprintf(ad_fmt[ad_nfmt].name, sizeof(ad_fmt[ad_nfmt].name), "%s", v + p);
		ad_fmt[ad_nfmt].delay = del;
		ad_fmt[ad_nfmt].total = tot;
		ad_fmt[ad_nfmt].maxms = 0;
		ad_fmt[ad_nfmt].user = TRUE;
		ad_nfmt++;
		n++;
	}
}

static void fmt_store(void)
{
	int i, n = 0;
	char key[24], val[FMT_NAME_LEN * 4 + 32];

	for (i = FMT_BUILTIN; i < ad_nfmt; i++ , n++)
	{
		snprintf(key, sizeof(key), "animFmt%i", n);
		snprintf(val, sizeof(val), "%i|%i|%s", ad_fmt[i].total, ad_fmt[i].delay, ad_fmt[i].name);
		inifile_set(key, val);
	}
	for (; n < FMT_USER_MAX; n++)
	{
		snprintf(key, sizeof(key), "animFmt%i", n);
		inifile_set(key, "");
	}
}

static void fmt_fill(int sel)
{
	int i;

	fmt_lock++;
	gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(fw->fmtcmb));
	for (i = 0; i < ad_nfmt; i++)
		gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(fw->fmtcmb),
			ad_fmt[i].user ? ad_fmt[i].name : __(ad_fmt[i].name));
	cmd_set(FWD->fmtS, sel);
	fmt_lock--;
	fmt_sel = sel;
	if (fw->fmtdel) cmd_sensitive(FWD->fmtdelS, ad_fmt[sel].user);
}

typedef struct {
	char *name;
	void **ok, **res;
} fmtn_dd;

#define WBbase fmtn_dd
static void *fmtn_code[] = {
	WINDOWm(N_("Save as format")),
	MLABEL(N_("Name of the format")),
	XLENTRY(name, FMT_NAME_LEN),
	HSEP,
	EQBOXB,
	CANCELBTN(N_("Cancel"), dialog_event),
	REF(ok), OKBTN(N_("Save"), dialog_event),
	WDONE,
	RAISED, WDIALOG(res)
};
#undef WBbase

/* Keep the present delay and length as a format of the user's own */
static void fmt_add_clicked(FEV)
{
	char *def, nm[FMT_NAME_LEN * 4], *t;
	int stay = (frames_mode == FRAMES_STAY), i, tot, del;

	if (fw->busy) return;
	frames_sync();
	tot = stay ? stay_total() : 0;
	del = stay ? frames_cdelay : gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->alld));
	if (ad_nfmt >= FMT_BUILTIN + FMT_USER_MAX)
	{
		char *m = g_strdup_printf(__("You can keep up to %i formats of your own: delete one first"), FMT_USER_MAX);

		msg_box(m);
		g_free(m);
		return;
	}
	def = stay ? g_strdup_printf(__("%i images x %i ms"), tot, del) :
		g_strdup_printf(__("%i ms per image"), del);
	{
		fmtn_dd fd;
		void **dd;
		int accepted;

		memset(&fd, 0, sizeof(fd));
		fd.name = def;
		dd = run_create(fmtn_code, &fd, sizeof(fd));
		run_query(dd);
		accepted = origin_slot(((fmtn_dd *)GET_DDATA(dd))->res) == ((fmtn_dd *)GET_DDATA(dd))->ok;
		snprintf(nm, sizeof(nm), "%s", ((fmtn_dd *)GET_DDATA(dd))->name ? ((fmtn_dd *)GET_DDATA(dd))->name : "");
		run_destroy(dd);
		g_free(def);
		if (!accepted) return;
	}
	for (t = nm; *t; t++) if ((*t == '|') || ((unsigned char)*t < 32)) *t = ' ';
	g_strstrip(nm);
	if (!nm[0]) return;
	for (i = 0; i < FMT_BUILTIN; i++)
		if (!g_ascii_strcasecmp(nm, fmt_bi[i].name) || !g_ascii_strcasecmp(nm, __(fmt_bi[i].name)))
		{
			msg_box(__("This name is already used by a built-in format"));
			return;
		}
	for (i = FMT_BUILTIN; i < ad_nfmt; i++)	/* Same name: replaced */
		if (!strcmp(nm, ad_fmt[i].name)) break;
	if (i == ad_nfmt) ad_nfmt++;
	snprintf(ad_fmt[i].name, sizeof(ad_fmt[i].name), "%s", nm);
	ad_fmt[i].delay = del;
	ad_fmt[i].total = tot;
	ad_fmt[i].maxms = 0;
	ad_fmt[i].user = TRUE;
	fmt_store();
	fmt_fill(i);
	refresh_info();
}

static void fmt_del_clicked(FEV)
{
	int i = fmt_sel;

	if (fw->busy || (i < FMT_BUILTIN) || (i >= ad_nfmt)) return;
	for (; i < ad_nfmt - 1; i++) ad_fmt[i] = ad_fmt[i + 1];
	ad_nfmt--;
	fmt_store();
	fmt_fill(0);
	refresh_info();
}

static void format_changed(FEV)
{
	int i = gtk_combo_box_get_active(GTK_COMBO_BOX(fw->fmtcmb));

	if (fw->lock || fw->busy || fmt_lock || (i < 0) || (i >= ad_nfmt)) return;
	fmt_sel = i;
	cmd_sensitive(FWD->fmtdelS, ad_fmt[i].user);
	fmt_custom_ui();
	if ((i == FMT_CUSTOM) && (frames_mode == FRAMES_STAY))
	{
		/* The layers are spread over the whole length now: what they take
		 * up at present (up to the arrival of the last) becomes all of it */
		int k, last = 0, n = stay_total();

		play_stop();
		for (k = 1; k <= layers_total; k++)
		{
			int e = stay_start(k) + (layer_table[k].ar_dur > 0 ? layer_table[k].ar_dur : 0);

			if (e > last) last = e;
			layer_table[k].ar_delay = 0;
		}
		if ((last > 0) && (last != n) && (last != n + 1))
		{
			rs_ok = FALSE;
			stay_apply_from(last, n);
		}
		layers_changed = 1;
		restart_view();
		update_cpanel();
		fmt_custom_ui();
		refresh_info();
		return;
	}
	if (!i) { refresh_info(); return; }
	play_stop();
	fmt_lock++;
	if (frames_mode == FRAMES_STAY)
	{
		/* The spin buttons are only displays here: the layers are
		 * redistributed explicitly */
		{
			int q;

			for (q = 1; q <= layers_total; q++) layer_table[q].ar_delay = 0;
		}
		if (ad_fmt[i].total > 0) stay_apply_total(ad_fmt[i].total);
		frames_cdelay = ad_fmt[i].delay;
		fw->lock++;
		cmd_set(FWD->artotalS, stay_total());
		cmd_set(FWD->ardelayS, ad_fmt[i].delay);
		fw->lock--;
		layers_changed = 1;
		restart_view();
		update_cpanel();
	}
	else	/* One layer per image: the delay only, the total is a result */
	{
		cmd_set(FWD->alldS, ad_fmt[i].delay);
		all_clicked(NULL, NULL, 0, NULL);
	}
	fmt_lock--;
	refresh_info();
}

static void apply_mode_ui(void)
{
	int stay = (frames_mode == FRAMES_STAY), i;

	gtk_widget_set_visible(fw->trbox, !stay);
	gtk_widget_set_visible(fw->spbox, !stay);
	gtk_widget_set_visible(fw->arbox, stay);
	gtk_widget_set_visible(fw->solochk, stay);
	gtk_widget_set_visible(fw->ghostchk, stay);
	gtk_widget_set_tooltip_text(fw->rngbtn, stay ?
		__("ON: play only the movement of the selected layer, over the images assigned to it (repeated if Loop is checked). OFF: stop") :
		__("ON: play only the selected frame and its transition, for its own duration (repeated if Loop is checked). OFF: stop"));
	for (i = 0; i < 4; i++) gtk_widget_set_visible(fw->optw[i], !stay);
	gtk_widget_set_visible(fw->bgchk, !stay);
	for (i = 0; i < 2; i++) gtk_widget_set_visible(fw->stw[i], stay);
	gtk_widget_set_visible(fw->strst, stay);
	fmt_custom_ui();
	strip_rebind();	/* The delays are shown in one mode only */
}

static void mode_switch(int m);

static void bg_toggled(FEV)
{
	if (fw->lock || fw->busy) return;
	play_stop();
	frames_fixbg = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(fw->bgchk));
	layers_changed = 1;
	build_strip();	/* Layer 0 is no longer one of the images */
	fw->cur = 1;
	restart_view();
}

/* Table row -> viewer: touching a row (start 0, points 1 and 2, arrival 3)
 * shows the image of that row */
static void go_row(int row)
{
	layer_node *t = sel_layer();
	int img, d;

	if (!t || fw->lock || fw->busy || (frames_mode != FRAMES_STAY)) return;
	d = t->ar_dur > 0 ? t->ar_dur : 0;
	if (row == 0) img = stay_start(fw->sel);
	else if (row == 3) img = stay_start(fw->sel) + d;
	else
	{
		if (!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(fw->wpchk[row - 1]))) return;
		img = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->wpimg[row - 1]));
	}
	if (img > fw->ns) img = fw->ns;
	if (img < 1) img = 1;
	if (img == fw->cur) return;
	play_stop();
	show_frame(img);
}

static gboolean row_event(GtkWidget *w, GdkEvent *ev, gpointer data)
{
	go_row(GPOINTER_TO_INT(data));
	return (FALSE);
}

/* Focus or click on a widget of a row shows the image of the row */
static void row_hook(GtkWidget *w, int row)
{
	g_signal_connect(w, "focus-in-event", G_CALLBACK(row_event), GINT_TO_POINTER(row));
}

static GtkWidget *row_label(const char *text, int row)
{
	GtkWidget *eb = gtk_event_box_new(), *l = gtk_label_new(text);

	gtk_widget_set_halign(l, GTK_ALIGN_START);
	gtk_widget_set_margin_start(l, 3);
	gtk_widget_set_margin_end(l, 3);
	gtk_container_add(GTK_CONTAINER(eb), l);
	gtk_widget_add_events(eb, GDK_BUTTON_PRESS_MASK);
	g_signal_connect(eb, "button-press-event", G_CALLBACK(row_event), GINT_TO_POINTER(row));
	gtk_widget_set_tooltip_text(eb, __("Show the image of this row in the viewer"));
	fw->rowlab[row] = eb;
	return (eb);
}

/* Viewer -> table: with "Selected layer only" ticked, a drag in the viewer moves
 * the layer when the image shown is one of the table (start, points 1 and 2,
 * arrival); the new position goes into that row */
static double drag_x0, drag_y0;
static int drag_bx, drag_by, drag_n;

static int drag_row(void)
{
	layer_node *t = sel_layer();
	int st, d, i;

	if (!t || fw->lock || fw->busy || !fw->solo || (frames_mode != FRAMES_STAY) ||
		(fw->pw < 1) || (fw->ph < 1)) return (-1);
	st = stay_start(fw->sel);
	d = t->ar_dur > 0 ? t->ar_dur : 0;
	if (fw->cur == st + d) return (3);
	if (d < 1) return (-1);
	for (i = 0; i < 2; i++)
		if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(fw->wpchk[i])) &&
			(gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(fw->wpimg[i])) == fw->cur))
			return (1 + i);
	return (fw->cur == st ? 0 : -1);
}

static GtkWidget *row_spin(int row, int y)
{
	if (row == 0) return (y ? fw->ary : fw->arx);
	if (row == 3) return (y ? fw->aey : fw->aex);
	return (y ? fw->wpy[row - 1] : fw->wpx[row - 1]);
}

static gboolean view_press(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
	int row = drag_row();

	if ((ev->button != 1) || (row < 0)) return (FALSE);
	play_stop();
	if (shown_sim) show_frame(fw->cur);	/* The plain picture: the scale below is its own */
	drag_n = row;
	drag_x0 = ev->x;
	drag_y0 = ev->y;
	drag_bx = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(row_spin(row, FALSE)));
	drag_by = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(row_spin(row, TRUE)));
	drag_on = TRUE;
	return (TRUE);
}

static gboolean view_motion(GtkWidget *w, GdkEventMotion *ev, gpointer data)
{
	static GdkCursor *hand;
	GdkWindow *gw = gtk_widget_get_window(w);

	if (!drag_on)
	{
		if (!hand) hand = gdk_cursor_new_from_name(gdk_display_get_default(), "move");
		if (gw) gdk_window_set_cursor(gw, drag_row() >= 0 ? hand : NULL);
		return (FALSE);
	}
	if (drag_row() != drag_n) return (TRUE);
	{
		int nx = drag_bx + (int)floor((ev->x - drag_x0) * fw->w / fw->pw + 0.5);
		int ny = drag_by + (int)floor((ev->y - drag_y0) * fw->h / fw->ph + 0.5);
		GtkSpinButton *sx = GTK_SPIN_BUTTON(row_spin(drag_n, FALSE)),
			*sy = GTK_SPIN_BUTTON(row_spin(drag_n, TRUE));

		if (nx != gtk_spin_button_get_value_as_int(sx)) gtk_spin_button_set_value(sx, nx);
		if (ny != gtk_spin_button_get_value_as_int(sy)) gtk_spin_button_set_value(sy, ny);
	}
	return (TRUE);
}

static gboolean view_release(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
	if (!drag_on) return (FALSE);
	drag_on = FALSE;
	return (TRUE);
}

static GtkWidget *side_button(GtkWidget *box, const char *icon, const char *tip,
	int side)
{
	GtkWidget *b = gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_BUTTON);

	gtk_widget_set_tooltip_text(b, tip);
	g_signal_connect(b, "clicked", G_CALLBACK(cpanel_side), GINT_TO_POINTER(side));
	gtk_box_pack_start(GTK_BOX(box), b, FALSE, FALSE, 0);
	return (b);
}


/* Everything that belongs to the selected layer, in a frame of its own:
 * timing on top, then a table (start / arrival) x (X, Y, opacity) */
///	EXPORT

/* Export options, remembered in the ini file */
static int opt_webp_lossless, opt_webp_q = 75, opt_gif_cols = 256;
static int opt_dtype;	/* Dithering: 0 none, 1 ordered, 2 print, 3 Floyd-Steinberg, 4 Stucki, 5 Atkinson, 6 Burkes, 7 Sierra Lite */
static int opt_quant;		/* Palette algorithm: 0 Wu, 1 PNN, 2 Max-Min */
static int opt_vid_q = 80, opt_vid_rep = 1, opt_vid_cols;	/* MP4 / WebM: quality, repeats */
static int opt_loop;	/* GIF, WebP, JPEG XL: number of plays, 0 = forever */
/* Sound track of a video: file (NULL = none), offset in ms (negative: skip the
 * start of the sound), fade-out in ms, loop. Kept for the session only */
static char *opt_snd;
static int opt_snd_ofs, opt_snd_fin, opt_snd_fade, opt_snd_loop;

static void audio_comp_reset(void)
{
	audio_unload();
	g_free(comp_audio);
	comp_audio = NULL;
	g_free(opt_snd);
	opt_snd = NULL;
	opt_snd_ofs = opt_snd_fin = opt_snd_fade = opt_snd_loop = 0;
}
static int bits_for(int n)
{
	int k = 1;

	while ((1 << k) < n) k++;
	return (k);
}

/* Video export: a small window with the progress and a Cancel button */
static int vid_cancel;

typedef struct {
	void **msgS, **res;
} exp_dd;

static void exp_cancel(FEV)
{
	vid_cancel = TRUE;
}

#define WBbase exp_dd
static void *exp_code[] = {
	WINDOWm(N_("Export animation")),
	VBOXbp(8, 12, 0),
	MLABEL(N_("Exporting the video ...")),
	REF(msgS), MLABELr(" "),
	HSEP,
	EQBOXB,
	CANCELBTN(N_("Cancel"), exp_cancel),
	WDONE,
	WDONE,
	WSHOW
};
#undef WBbase

static void **exp_win;

static void export_progress(int k)
{
	char txt[96];

	snprintf(txt, sizeof(txt), __("Exporting frame %i / %i"), k, fw->ns);
	cmd_setv(FWD->statusS, txt, LABEL_VALUE);
	if (exp_win) cmd_setv(((exp_dd *)GET_DDATA(exp_win))->msgS, txt, LABEL_VALUE);
	while (gtk_events_pending()) gtk_main_iteration();
}

#ifdef HAVE_WEBP_ANIM
static void diff_box(int *bx, int *by, int *bw, int *bh, const unsigned char *c,
	const unsigned char *p, const unsigned char *ca, const unsigned char *pa);
static void dither_reset(void);
static int build_palette(png_color *pal, int ncol, int *cols, int *hasa, int reserve);
static void quant_frame(unsigned char *idx, png_color *pal, int cols, int dither);

/* Lossy WebP: libwebp's animation encoder freezes blocks that change by less
 * than a tolerance derived from the quality, which makes slow fades and zooms
 * look pixelated. So each image is encoded here from the true source, limited
 * to the rectangle that differs from the previous one, and assembled by mux */
static int export_webp_lossy(const char *fname, WebPConfig *conf)
{
	WebPMux *mux;
	WebPMuxAnimParams ap;
	WebPData out;
	unsigned char *rgba, *cur, *prev, *sub;
	size_t wh = (size_t)fw->w * fw->h;
	int k, i, res = -1;

	WebPDataInit(&out);
	mux = WebPMuxNew();
	rgba = malloc(wh * 4 * 3);
	if (!mux || !rgba) goto fail;
	cur = rgba + wh * 4;	/* RGB + alpha plane, as in fw->buf */
	prev = cur + wh * 4;
	sub = rgba;

	for (k = 1; k <= fw->ns; k++)
	{
		WebPPicture pic;
		WebPMemoryWriter wr;
		WebPMuxFrameInfo fi;
		unsigned char *s, *a;
		int bx = 0, by = 0, bw = fw->w, bh = fw->h, st;

		export_progress(k);
		render_step(k);
		memcpy(cur, fw->buf, wh * 4);
		s = cur;
		a = cur + wh * 3;
		if (k > 1)
		{
			diff_box(&bx, &by, &bw, &bh, cur, prev, a, prev + wh * 3);
			/* Offsets must be even */
			bw += bx & 1; bx &= ~1;
			bh += by & 1; by &= ~1;
		}
		/* Cropped RGBA */
		for (i = 0; i < bh; i++)
		{
			int x;
			for (x = 0; x < bw; x++)
			{
				size_t j = (size_t)(by + i) * fw->w + bx + x;
				unsigned char *d = sub + ((size_t)i * bw + x) * 4;
				d[0] = s[j * 3];
				d[1] = s[j * 3 + 1];
				d[2] = s[j * 3 + 2];
				d[3] = a[j];
			}
		}

		if (!WebPPictureInit(&pic)) goto fail;
		pic.use_argb = TRUE;
		pic.width = bw;
		pic.height = bh;
		WebPMemoryWriterInit(&wr);
		pic.writer = WebPMemoryWrite;
		pic.custom_ptr = &wr;
		st = WebPPictureImportRGBA(&pic, sub, bw * 4);
		if (st) st = WebPEncode(conf, &pic);
		WebPPictureFree(&pic);
		if (st)
		{
			memset(&fi, 0, sizeof(fi));
			fi.bitstream.bytes = wr.mem;
			fi.bitstream.size = wr.size;
			fi.id = WEBP_CHUNK_ANMF;
			fi.x_offset = bx;
			fi.y_offset = by;
			fi.duration = fw->steps[k].delay;
			fi.dispose_method = WEBP_MUX_DISPOSE_NONE;
			fi.blend_method = WEBP_MUX_NO_BLEND;
			st = WebPMuxPushFrame(mux, &fi, 1) == WEBP_MUX_OK;
		}
		WebPMemoryWriterClear(&wr);
		if (!st) goto fail;
		memcpy(prev, cur, wh * 4);
	}

	ap.bgcolor = 0;
	ap.loop_count = opt_loop;
	if (WebPMuxSetAnimationParams(mux, &ap) != WEBP_MUX_OK) goto fail;
	if (WebPMuxAssemble(mux, &out) == WEBP_MUX_OK)
	{
		FILE *fp = fopen(fname, "wb");

		if (fp)
		{
			res = fwrite(out.bytes, 1, out.size, fp) == out.size ? 0 : -1;
			if (fclose(fp)) res = -1;
		}
	}
fail:
	WebPDataClear(&out);
	if (mux) WebPMuxDelete(mux);
	free(rgba);
	return (res);
}

static int export_webp(const char *fname)
{
	static const signed char presets[] = {
		WEBP_PRESET_DEFAULT, /* Lossless */
		WEBP_PRESET_DEFAULT,
		WEBP_PRESET_PICTURE,
		WEBP_PRESET_PHOTO,
		WEBP_PRESET_DRAWING,
		WEBP_PRESET_ICON,
		WEBP_PRESET_TEXT };
	WebPAnimEncoderOptions ao;
	WebPAnimEncoder *enc = NULL;
	WebPConfig conf;
	WebPData out;
	unsigned char *rgba = NULL;
	FILE *fp;
	int k, i, wh, ts = 0, res = -1;

	wh = fw->w * fw->h;
	if (opt_webp_lossless)
	{
		if (!WebPConfigPreset(&conf, WEBP_PRESET_DEFAULT, 75)) return (-1);
		/* Levels 7 to 9 take minutes for a whole animation (130 s against
		 * 1 s for 80 images of 500 x 500) and gain less than 1 % */
		WebPConfigLosslessPreset(&conf, webp_compression > 6 ? 6 : webp_compression);
		/* Preserve invisible parts */
		conf.exact = TRUE;
	}
	else
	{
		/* Lossy: the preset of the program settings, with the quality chosen here */
		if (!WebPConfigPreset(&conf, webp_preset > 0 ? presets[webp_preset] :
			WEBP_PRESET_DEFAULT, opt_webp_q)) return (-1);
		conf.exact = FALSE;
	}
	if (!WebPValidateConfig(&conf)) return (-1);

	if (!opt_webp_lossless) return (export_webp_lossy(fname, &conf));

	if (!WebPAnimEncoderOptionsInit(&ao)) return (-1);
	ao.anim_params.loop_count = opt_loop;
	ao.anim_params.bgcolor = 0; /* Transparent */

	WebPDataInit(&out);
	rgba = malloc(wh * 4);
	if (!rgba) return (-1);
	enc = WebPAnimEncoderNew(fw->w, fw->h, &ao);
	if (!enc) goto fail;

	for (k = 1; k <= fw->ns; k++)
	{
		WebPPicture pic;
		unsigned char *s, *a;
		int st;

		export_progress(k);
		render_step(k);
		s = fw->buf;
		a = fw->buf + wh * 3;
		for (i = 0; i < wh; i++)
		{
			rgba[i * 4] = s[i * 3];
			rgba[i * 4 + 1] = s[i * 3 + 1];
			rgba[i * 4 + 2] = s[i * 3 + 2];
			rgba[i * 4 + 3] = a[i];
		}

		if (!WebPPictureInit(&pic)) goto fail;
		pic.use_argb = TRUE;
		pic.width = fw->w;
		pic.height = fw->h;
		st = WebPPictureImportRGBA(&pic, rgba, fw->w * 4);
		if (st) st = WebPAnimEncoderAdd(enc, &pic, ts, &conf);
		WebPPictureFree(&pic);
		if (!st) goto fail;
		ts += fw->steps[k].delay;
	}
	if (!WebPAnimEncoderAdd(enc, NULL, ts, NULL)) goto fail;
	if (!WebPAnimEncoderAssemble(enc, &out)) goto fail;

	if ((fp = fopen(fname, "wb")))
	{
		res = fwrite(out.bytes, 1, out.size, fp) == out.size ? 0 : -1;
		if (fclose(fp)) res = -1;
	}
fail:
	WebPDataClear(&out);
	if (enc) WebPAnimEncoderDelete(enc);
	free(rgba);
	return (res);
}
#endif

///	GIF (own encoder: local palettes, per-frame delays, transparency)

typedef struct {
	FILE *fp;
	unsigned int acc;
	int nacc, nblk;
	unsigned char blk[255];
} lzw_out;

static void lzw_byte(lzw_out *o, int b)
{
	o->blk[o->nblk++] = b;
	if (o->nblk == 255)
	{
		fputc(255, o->fp);
		fwrite(o->blk, 1, 255, o->fp);
		o->nblk = 0;
	}
}

static void lzw_put(lzw_out *o, int code, int size)
{
	o->acc |= (unsigned int)code << o->nacc;
	o->nacc += size;
	while (o->nacc >= 8)
	{
		lzw_byte(o, o->acc & 0xFF);
		o->acc >>= 8;
		o->nacc -= 8;
	}
}

#define LZW_HSIZE 8209

/* GIF LZW with a minimum code size of MCS bits (2..8). Entries are added
 * AFTER a code is written; the code size grows when the highest assigned
 * code reaches a power of two */
static void gif_lzw(FILE *fp, const unsigned char *px, int cnt, int mcs)
{
	static int key[LZW_HSIZE], val[LZW_HSIZE];
	lzw_out o = { fp, 0, 0, 0 };
	int clear = 1 << mcs, eoi = clear + 1;
	int i, cur, size = mcs + 1, maxc = eoi;

	fputc(mcs, fp); /* Minimum code size */
	memset(key, 0xFF, sizeof(key));
	lzw_put(&o, clear, size);
	cur = px[0];
	for (i = 1; i < cnt; i++)
	{
		int c = px[i], k = (cur << 8) | c, h = k % LZW_HSIZE;

		while ((key[h] >= 0) && (key[h] != k)) h = (h + 1) % LZW_HSIZE;
		if (key[h] == k) { cur = val[h]; continue; }

		lzw_put(&o, cur, size);
		if (maxc == 4095)
		{
			lzw_put(&o, clear, size);
			memset(key, 0xFF, sizeof(key));
			size = mcs + 1;
			maxc = eoi;
		}
		else
		{
			key[h] = k;
			val[h] = ++maxc;
			if (maxc == (1 << size)) size++;
		}
		cur = c;
	}
	lzw_put(&o, cur, size);
	if ((maxc < 4095) && (maxc + 1 == (1 << size))) size++;
	lzw_put(&o, eoi, size);
	if (o.nacc > 0) lzw_byte(&o, o.acc & 0xFF);
	if (o.nblk)
	{
		fputc(o.nblk, fp);
		fwrite(o.blk, 1, o.nblk, fp);
	}
	fputc(0, fp);
}

static void put16le(FILE *fp, int v)
{
	fputc(v & 0xFF, fp);
	fputc((v >> 8) & 0xFF, fp);
}

static int build_palette(png_color *pal, int ncol, int *cols, int *hasa, int reserve);

/* Ordered dithering with a fixed 4x4 pattern: a pixel depends only on its own
 * colour and position, so unchanged areas stay identical from image to image
 * (error diffusion would not). Same palette for the whole export */
static short dith_cache[32768];
static png_color *dith_pal;
static int dith_cols;

static void dither_reset(void)
{
	memset(dith_cache, 0xFF, sizeof(dith_cache));
}

static void quant_ordered(unsigned char *idx, png_color *pal, int cols, int dither)
{
	static const unsigned char bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6,
		3, 11, 1, 9, 15, 7, 13, 5 };
	int x, y, w = fw->w, h = fw->h, spread;
	const unsigned char *s = fw->buf;

	if (!dither)
	{
		mem_dumb_dither(fw->buf, idx, pal, w, h, cols, FALSE);
		return;
	}
	spread = (int)(153.0 / cbrt((double)(cols < 2 ? 2 : cols)));
	if (spread > 110) spread = 110;
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			int j = y * w + x, c, key, bias, best, i, bd = 1 << 30;
			int v[3];

			bias = ((bayer[(y & 3) * 4 + (x & 3)] * 2 + 1 - 16) * spread) / 32;
			for (c = 0; c < 3; c++)
			{
				v[c] = s[j * 3 + c] + bias;
				v[c] = v[c] < 0 ? 0 : v[c] > 255 ? 255 : v[c];
			}
			key = ((v[0] >> 3) << 10) | ((v[1] >> 3) << 5) | (v[2] >> 3);
			if (dith_cache[key] < 0)
			{
				int r = (v[0] & ~7) | 4, g = (v[1] & ~7) | 4, b = (v[2] & ~7) | 4;

				best = 0;
				for (i = 0; i < cols; i++)
				{
					int d = (pal[i].red - r) * (pal[i].red - r) +
						(pal[i].green - g) * (pal[i].green - g) +
						(pal[i].blue - b) * (pal[i].blue - b);

					if (d < bd) { bd = d; best = i; }
				}
				dith_cache[key] = best;
			}
			idx[j] = dith_cache[key];
		}
}


/* Palette entry nearest to a colour, through the same cache as the ordered
 * dither (cells of 5 bits per channel) */
static int nearest_cached(int r, int g, int b)
{
	int key = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);

	if (dith_cache[key] < 0)
	{
		int cr = (r & ~7) | 4, cg = (g & ~7) | 4, cb = (b & ~7) | 4, i, best = 0;
		int bd = 1 << 30;

		for (i = 0; i < dith_cols; i++)
		{
			int d = (dith_pal[i].red - cr) * (dith_pal[i].red - cr) +
				(dith_pal[i].green - cg) * (dith_pal[i].green - cg) +
				(dith_pal[i].blue - cb) * (dith_pal[i].blue - cb);

			if (d < bd) { bd = d; best = i; }
		}
		dith_cache[key] = best;
	}
	return (dith_cache[key]);
}

/* Error diffusion in RGB, one row out of two read backwards. A kernel is the
 * divisor, then the weights of 3 rows of 5 columns (the pixel being at the
 * third column of the first row), as in the Convert to Indexed window. The
 * error of a pixel is limited as in the Floyd-Steinberg of mtPaint's own
 * "dumb" dither */
static void quant_diffuse(unsigned char *idx, png_color *pal, int cols, const short *kern)
{
	int w = fw->w, h = fw->h, x, y, c, i, rl = (w + 4) * 3, div = kern[0], r, q5;
	int *e[3], *t, *base;
	const unsigned char *s = fw->buf;

	dith_pal = pal;
	dith_cols = cols;
	e[0] = base = calloc(rl * 3, sizeof(int));
	if (!e[0]) { mem_dumb_dither(fw->buf, idx, pal, w, h, cols, FALSE); return; }
	e[1] = e[0] + rl;
	e[2] = e[1] + rl;
	for (y = 0; y < h; y++)
	{
		int dj = (y & 1) ? -1 : 1, x0 = (y & 1) ? w - 1 : 0;

		for (i = 0, x = x0; i < w; i++ , x += dj)
		{
			int v[3], k, er[3], j = y * w + x, o = (x + 2) * 3;

			for (c = 0; c < 3; c++)
			{
				int q = e[0][o + c];

				q = q >= 0 ? (q + div / 2) / div : -((-q + div / 2) / div);
				v[c] = s[j * 3 + c] + q;
				v[c] = v[c] < 0 ? 0 : v[c] > 255 ? 255 : v[c];
			}
			k = nearest_cached(v[0], v[1], v[2]);
			idx[j] = k;
			er[0] = v[0] - pal[k].red;
			er[1] = v[1] - pal[k].green;
			er[2] = v[2] - pal[k].blue;
			for (c = 0; c < 3; c++)
			{
				int q = er[c] < -20 ? -20 : er[c] > 20 ? 20 : er[c];

				for (r = 0; r < 3; r++)
					for (q5 = 0; q5 < 5; q5++)
					{
						int wt = kern[1 + r * 5 + q5];

						if (wt) e[r][o + dj * 3 * (q5 - 2) + c] += q * wt;
					}
			}
		}
		t = e[0]; e[0] = e[1]; e[1] = e[2]; e[2] = t;
		memset(e[2], 0, rl * sizeof(int));
	}
	free(base);
}

static const short diff_stucki[16] = { 42, 0, 0, 0, 8, 4, 2, 4, 8, 4, 2, 1, 2, 4, 2, 1 };
static const short diff_atkinson[16] = { 8, 0, 0, 0, 1, 1, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0 };
static const short diff_burkes[16] = { 32, 0, 0, 0, 8, 4, 2, 4, 8, 4, 2, 0, 0, 0, 0, 0 };
static const short diff_sierralite[16] = { 4, 0, 0, 0, 2, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0 };

/* The "print effect" of Convert To Indexed: a pixel between two palette
 * colours alternates them in a fixed chequerboard */
static void quant_print(unsigned char *idx, png_color *pal, int cols)
{
	int x, y, w = fw->w, h = fw->h;
	const unsigned char *s = fw->buf;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			const unsigned char *p = s + ((size_t)y * w + x) * 3;
			int i, i1 = 0, i2 = 0, d1 = 100000000, d2 = 100000000, k;

			for (i = 0; i < cols; i++)
			{
				int d = abs(p[0] - pal[i].red) + abs(p[1] - pal[i].green) +
					abs(p[2] - pal[i].blue);

				if (d < d1) { i2 = i1; d2 = d1; i1 = i; d1 = d; }
				else if (d < d2) { i2 = i; d2 = d; }
			}
			if (d2 == 100000000) d1 = 0;
			if (!d1) k = i1;
			else if (d2 * 0.67 < d2 - d1) k = i1;
			else if (i1 > i2) k = ((x + y) % 2) ? i2 : i1;
			else k = ((x + y + 1) % 2) ? i2 : i1;
			idx[(size_t)y * w + x] = k;
		}
}

/* Dithering chosen in the export options: 0 none, 1 ordered (fixed pattern),
 * 2 print effect (fixed chequerboard), 3 Floyd-Steinberg, 4 Stucki, 5 Atkinson, 6 Burkes, 7 Sierra Lite. The last
 * two are error diffusion: where the image changes, the dots move around */
static void quant_frame(unsigned char *idx, png_color *pal, int cols, int dither)
{
	switch (opt_dtype)
	{
	case 1: quant_ordered(idx, pal, cols, TRUE); break;
	case 2: quant_print(idx, pal, cols); break;
	case 3: mem_dumb_dither(fw->buf, idx, pal, fw->w, fw->h, cols, TRUE); break;
	case 4: quant_diffuse(idx, pal, cols, diff_stucki); break;
	case 5: quant_diffuse(idx, pal, cols, diff_atkinson); break;
	case 6: quant_diffuse(idx, pal, cols, diff_burkes); break;
	case 7: quant_diffuse(idx, pal, cols, diff_sierralite); break;
	default: mem_dumb_dither(fw->buf, idx, pal, fw->w, fw->h, cols, FALSE);
	}
}

/* Bounding box of the pixels that differ from the previous image. Indexed
 * images: C/P are 1 byte per pixel (CA NULL); otherwise RGB + alpha plane.
 * No difference at all gives a 1x1 box */
static void diff_box(int *bx, int *by, int *bw, int *bh, const unsigned char *c,
	const unsigned char *p, const unsigned char *ca, const unsigned char *pa)
{
	int x, y, w = fw->w, h = fw->h, x0 = w, y0 = h, x1 = -1, y1 = -1;

	for (y = 0; y < h; y++)
	{
		for (x = 0; x < w; x++)
		{
			size_t i = (size_t)y * w + x;
			int d;

			if (ca) d = (ca[i] != pa[i]) ||
				(ca[i] && memcmp(c + i * 3, p + i * 3, 3));
			else d = c[i] != p[i];
			if (!d) continue;
			if (x < x0) x0 = x;
			if (x > x1) x1 = x;
			if (y < y0) y0 = y;
			y1 = y;
		}
	}
	if (x1 < 0) x0 = y0 = x1 = y1 = 0;
	*bx = x0; *by = y0;
	*bw = x1 - x0 + 1; *bh = y1 - y0 + 1;
}

/* One palette for the whole animation; each image after the first one only
 * stores the rectangle that changed, unchanged pixels being transparent */
static int export_gif(const char *fname)
{
	png_color pal[256];
	unsigned char *idx = NULL, *prev = NULL, *crop = NULL;
	FILE *fp = NULL;
	int k, i, cols = 0, hasa = FALSE, pb, T, res = -1, wh = fw->w * fw->h;
	int ncol = opt_gif_cols < 4 ? 4 : opt_gif_cols > 256 ? 256 : opt_gif_cols;

	idx = malloc(wh);
	prev = malloc(wh);
	crop = malloc(wh);
	if (!idx || !prev || !crop) goto fail;
	if (build_palette(pal, ncol, &cols, &hasa, TRUE) < 0) goto fail;
	dither_reset();
	T = cols; /* Transparent index, just after the real colours */
	pb = bits_for(cols + 1);
	if (pb < 2) pb = 2;
	if (!(fp = fopen(fname, "wb"))) goto fail;

	fwrite("GIF89a", 1, 6, fp);
	put16le(fp, fw->w);
	put16le(fp, fw->h);
	fputc(0x70, fp); fputc(0, fp); fputc(0, fp); /* No global palette */
	if (opt_loop != 1) /* Netscape loop extension: the number of repeats after the
		first play, 0 = forever. Without it a GIF plays once */
	{
		int rpt = opt_loop > 0 ? opt_loop - 1 : 0;

		fwrite("\x21\xFF\x0B" "NETSCAPE2.0" "\x03\x01", 1, 16, fp);
		fputc(rpt & 0xFF, fp);
		fputc((rpt >> 8) & 0xFF, fp);
		fputc(0, fp);
	}

	for (k = 1; k <= fw->ns; k++)
	{
		unsigned char *alpha, *pix = idx;
		int bx = 0, by = 0, bw = fw->w, bh = fw->h, disp = 2, tr = hasa, cs;

		export_progress(k);
		render_step(k);
		alpha = fw->buf + (size_t)wh * 3;
		quant_frame(idx, pal, cols, opt_dtype);
		if (hasa) /* Real transparency: whole images, background restored */
		{
			for (i = 0; i < wh; i++)
				if (alpha[i] < 128) idx[i] = T;
		}
		else
		{
			disp = 1; /* Keep the previous image underneath */
			if (k > 1)
			{
				int x, y;

				diff_box(&bx, &by, &bw, &bh, idx, prev, NULL, NULL);
				for (y = 0; y < bh; y++)
					for (x = 0; x < bw; x++)
					{
						size_t j = (size_t)(by + y) * fw->w + bx + x;

						crop[(size_t)y * bw + x] = idx[j] == prev[j] ? T : idx[j];
					}
				pix = crop;
				tr = TRUE;
			}
		}
		memcpy(prev, idx, wh);

		cs = (fw->steps[k].delay + 5) / 10;
		if (cs < 2) cs = 2; /* Most viewers treat less as "slow" */
		fputc(0x21, fp); fputc(0xF9, fp); fputc(4, fp);
		fputc((disp << 2) | (tr ? 1 : 0), fp);
		put16le(fp, cs);
		fputc(T, fp);
		fputc(0, fp);

		fputc(0x2C, fp);
		put16le(fp, bx); put16le(fp, by);
		put16le(fp, bw); put16le(fp, bh);
		fputc(0x80 | (pb - 1), fp); /* Local palette of 2^pb entries */
		for (i = 0; i < (1 << pb); i++)
		{
			fputc(pal[i].red, fp);
			fputc(pal[i].green, fp);
			fputc(pal[i].blue, fp);
		}
		gif_lzw(fp, pix, bw * bh, pb);
	}
	fputc(0x3B, fp);
	res = 0;
fail:
	if (fp && fclose(fp)) res = -1;
	free(idx);
	free(prev);
	free(crop);
	return (res);
}

/* One palette for the whole animation, from
 * a sample of up to 16 images, reduced to NCOL entries, one of which is kept
 * for transparency when needed */
static int build_palette(png_color *pal, int ncol, int *cols, int *hasa, int reserve)
{
	int nf = fw->ns < 16 ? fw->ns : 16, sw = (fw->w + 1) / 2, sh = (fw->h + 1) / 2;
	int f, k, x, y, target, res = -1;
	unsigned char *big = malloc((size_t)sw * sh * nf * 3);

	if (!big) return (-1);
	*hasa = comp_need_alpha(FT_PNG);
	target = (*hasa || reserve) ? ncol - 1 : ncol;
	for (f = 0; f < nf; f++)
	{
		k = nf > 1 ? 1 + (int)((double)f * (fw->ns - 1) / (nf - 1)) : 1;
		render_step(k);
		for (y = 0; y < sh; y++)
			for (x = 0; x < sw; x++)
			{
				unsigned char *s = fw->buf + ((size_t)(y * 2) * fw->w + x * 2) * 3;
				unsigned char *d = big + (((size_t)f * sh + y) * sw + x) * 3;

				d[0] = s[0]; d[1] = s[1]; d[2] = s[2];
			}
	}
	memset(pal, 0, 256 * sizeof(png_color));
	*cols = mem_cols_used_real(big, sw, sh * nf, pal);
	if (*cols > target)
	{
		int err;

		*cols = target;
		if (opt_quant == 1) err = pnnquan(big, sw, sh * nf, target, pal);
		else if (opt_quant == 2) err = maxminquan(big, sw, sh * nf, target, pal);
		else err = wu_quant(big, sw, sh * nf, target, pal);
		if (err) goto fail;
	}
	res = 0;
fail:
	free(big);
	return (res);
}

#ifdef U_JXL
/* Animated JPEG XL, durations in milliseconds, one rectangle per image. Uses the
 * Lossless / Quality options of WebP. The effort is capped at 3: many images
 * to encode make higher efforts far too slow */
static int export_jxl(const char *fname)
{
	JxlEncoder *enc;
	JxlEncoderFrameSettings *fs;
	JxlBasicInfo info;
	JxlColorEncoding color;
	JxlPixelFormat format;
	JxlEncoderStatus st = JXL_ENC_ERROR;
	unsigned char *rgba = NULL, *out = NULL, *p, *prev = NULL;
	size_t osz = 1 << 20, offs = 0;
	FILE *fp;
	int k, wh = fw->w * fw->h, hasa, bpp, res = -1;
	float dist = opt_webp_q >= 100 ? 0.0f : (100 - opt_webp_q) * 0.15f;

	hasa = comp_need_alpha(FT_PNG);
	bpp = hasa ? 4 : 3;
	rgba = malloc((size_t)wh * 4); /* Cropped image */
	prev = malloc((size_t)wh * 4);
	if (!rgba || !prev || !(enc = JxlEncoderCreate(NULL)))
	{
		free(rgba);
		free(prev);
		return (-1);
	}
	if (!(fs = JxlEncoderFrameSettingsCreate(enc, NULL))) goto fail;

	JxlEncoderInitBasicInfo(&info);
	info.xsize = fw->w;
	info.ysize = fw->h;
	info.bits_per_sample = 8;
	info.num_color_channels = 3;
	if (hasa)
	{
		info.alpha_bits = 8;
		info.num_extra_channels = 1;
	}
	info.uses_original_profile = opt_webp_lossless ? JXL_TRUE : JXL_FALSE;
	info.have_animation = JXL_TRUE;
	info.animation.tps_numerator = 1000; /* Ticks are milliseconds */
	info.animation.tps_denominator = 1;
	info.animation.num_loops = opt_loop;
	info.animation.have_timecodes = JXL_FALSE;
	if (JxlEncoderSetBasicInfo(enc, &info) != JXL_ENC_SUCCESS) goto fail;
	JxlColorEncodingSetToSRGB(&color, JXL_FALSE);
	if (JxlEncoderSetColorEncoding(enc, &color) != JXL_ENC_SUCCESS) goto fail;

	if (opt_webp_lossless)
	{
		if (JxlEncoderSetFrameLossless(fs, JXL_TRUE) != JXL_ENC_SUCCESS) goto fail;
	}
	else if (JxlEncoderSetFrameDistance(fs, dist) != JXL_ENC_SUCCESS) goto fail;
	if (JxlEncoderFrameSettingsSetOption(fs, JXL_ENC_FRAME_SETTING_EFFORT,
		jxl_effort < 1 ? 1 : jxl_effort > 3 ? 3 : jxl_effort) != JXL_ENC_SUCCESS)
		goto fail;

	format.num_channels = bpp;
	format.data_type = JXL_TYPE_UINT8;
	format.endianness = JXL_NATIVE_ENDIAN;
	format.align = 0;

	for (k = 1; k <= fw->ns; k++)
	{
		JxlFrameHeader fh;
		int bx = 0, by = 0, bw = fw->w, bh = fw->h, x, y;

		export_progress(k);
		render_step(k);
		/* Without transparency the alpha plane is not meaningful: make it constant */
		if (!hasa) memset(fw->buf + (size_t)wh * 3, 255, wh);
		/* After the first image, only the rectangle that changed is stored,
		 * replacing that area of the previous image (kept as reference 1) */
		if (k > 1)
			diff_box(&bx, &by, &bw, &bh, fw->buf, prev, fw->buf + (size_t)wh * 3,
				prev + (size_t)wh * 3);
		for (y = 0; y < bh; y++)
			for (x = 0; x < bw; x++)
			{
				size_t j = (size_t)(by + y) * fw->w + bx + x;
				unsigned char *d = rgba + ((size_t)y * bw + x) * bpp;

				d[0] = fw->buf[j * 3];
				d[1] = fw->buf[j * 3 + 1];
				d[2] = fw->buf[j * 3 + 2];
				if (hasa) d[3] = fw->buf[(size_t)wh * 3 + j];
			}
		memcpy(prev, fw->buf, (size_t)wh * 4);
		JxlEncoderInitFrameHeader(&fh);
		fh.duration = fw->steps[k].delay;
		fh.layer_info.save_as_reference = 1;
		if (k > 1)
		{
			fh.layer_info.have_crop = JXL_TRUE;
			fh.layer_info.crop_x0 = bx;
			fh.layer_info.crop_y0 = by;
			fh.layer_info.xsize = bw;
			fh.layer_info.ysize = bh;
			fh.layer_info.blend_info.blendmode = JXL_BLEND_REPLACE;
			fh.layer_info.blend_info.source = 1;
		}
		if (JxlEncoderSetFrameHeader(fs, &fh) != JXL_ENC_SUCCESS) goto fail;
		if (JxlEncoderAddImageFrame(fs, &format, rgba, (size_t)bw * bh * bpp) !=
			JXL_ENC_SUCCESS) goto fail;
	}
	JxlEncoderCloseInput(enc);

	if (!(out = malloc(osz))) goto fail;
	do
	{
		unsigned char *next = out + offs;
		size_t avail = osz - offs;

		st = JxlEncoderProcessOutput(enc, &next, &avail);
		offs = next - out;
		if (st == JXL_ENC_NEED_MORE_OUTPUT)
		{
			if (!(p = realloc(out, osz * 2))) goto fail;
			out = p;
			osz *= 2;
		}
	}
	while (st == JXL_ENC_NEED_MORE_OUTPUT);
	if (st != JXL_ENC_SUCCESS) goto fail;

	if ((fp = fopen(fname, "wb")))
	{
		res = fwrite(out, 1, offs, fp) == offs ? 0 : -1;
		if (fclose(fp)) res = -1;
	}
fail:
	JxlEncoderDestroy(enc);
	free(out);
	free(rgba);
	free(prev);
	return (res);
}
#endif

#ifdef U_AVIF
/* Animated AVIF (AV1), durations in milliseconds. Uses the Lossless / Quality
 * options of WebP; in colours at full resolution (4:4:4), so that flat
 * areas and text keep clean edges. The encoder speed is at least 7: many
 * images at a slower setting take far too long */
static int export_avif(const char *fname)
{
	avifImage *image = NULL;
	avifRGBImage rgb;
	avifEncoder *enc = NULL;
	avifRWData out = AVIF_DATA_EMPTY;
	FILE *fp;
	int k, wh = fw->w * fw->h, hasa, bpp, ok = 1, res = -1, rgb_ok = 0;
	int nth = (int)g_get_num_processors();

	hasa = comp_need_alpha(FT_PNG);
	bpp = hasa ? 4 : 3;
	if (!(image = avifImageCreate(fw->w, fw->h, 8, AVIF_PIXEL_FORMAT_YUV444))) return (-1);
	image->yuvRange = AVIF_RANGE_FULL;
	image->colorPrimaries = AVIF_COLOR_PRIMARIES_BT709;	/* sRGB */
	image->transferCharacteristics = AVIF_TRANSFER_CHARACTERISTICS_SRGB;
	image->matrixCoefficients = opt_webp_lossless ? AVIF_MATRIX_COEFFICIENTS_IDENTITY :
		AVIF_MATRIX_COEFFICIENTS_BT601;
	avifRGBImageSetDefaults(&rgb, image);
	rgb.format = hasa ? AVIF_RGB_FORMAT_RGBA : AVIF_RGB_FORMAT_RGB;
	rgb.depth = 8;
	if (avifRGBImageAllocatePixels(&rgb) != AVIF_RESULT_OK) goto fail;
	rgb_ok = 1;
	if (!(enc = avifEncoderCreate())) goto fail;
	enc->quality = opt_webp_lossless ? AVIF_QUALITY_LOSSLESS : opt_webp_q;
	enc->qualityAlpha = enc->quality;
	enc->speed = avif_speed < 7 ? 7 : avif_speed > 10 ? 10 : avif_speed;
	enc->maxThreads = nth < 1 ? 1 : nth > 16 ? 16 : nth;
	enc->timescale = 1000;	/* Ticks are milliseconds */
	enc->repetitionCount = opt_loop > 0 ? opt_loop - 1 : AVIF_REPETITION_COUNT_INFINITE;

	for (k = 1; ok && (k <= fw->ns); k++)
	{
		int j;
		uint32_t dur = fw->steps[k].delay;

		export_progress(k);
		render_step(k);
		if (hasa)
			for (j = 0; j < wh; j++)
			{
				unsigned char *d = rgb.pixels + (size_t)j * 4;

				d[0] = fw->buf[(size_t)j * 3];
				d[1] = fw->buf[(size_t)j * 3 + 1];
				d[2] = fw->buf[(size_t)j * 3 + 2];
				d[3] = fw->buf[(size_t)wh * 3 + j];
			}
		else memcpy(rgb.pixels, fw->buf, (size_t)wh * 3);
		if (avifImageRGBToYUV(image, &rgb) != AVIF_RESULT_OK) goto fail;
		if (avifEncoderAddImage(enc, image, dur < 1 ? 1 : dur, AVIF_ADD_IMAGE_FLAG_NONE) !=
			AVIF_RESULT_OK) ok = 0;
	}
	if (!ok) goto fail;
	if (avifEncoderFinish(enc, &out) != AVIF_RESULT_OK) goto fail;
	if ((fp = fopen(fname, "wb")))
	{
		res = fwrite(out.data, 1, out.size, fp) == out.size ? 0 : -1;
		if (fclose(fp)) res = -1;
	}
fail:
	if (enc) avifEncoderDestroy(enc);
	avifRWDataFree(&out);
	if (rgb_ok) avifRGBImageFreePixels(&rgb);
	avifImageDestroy(image);
	(void)bpp;
	return (res);
}
#endif

/* Video (MP4 or WebM) through ffmpeg, which receives the images on its
 * standard input. A video has a fixed frame rate: it is chosen so that every
 * delay is a whole number of its images, and the images are repeated. The
 * background is white (a video has no transparency) */
static int gcd_int(int a, int b)
{
	while (b) { int t = a % b; a = b; b = t; }
	return (a);
}

/* The pipe to ffmpeg is not blocking: while ffmpeg is busy (or stuck) the window
 * goes on answering, and the Cancel button of the export window works. What
 * ffmpeg says on its error output (only errors: -loglevel error) is kept to be
 * shown if the export fails */
static GString *vid_err;

static void vid_pump(int efd)
{
	char buf[256];

	while (gtk_events_pending()) gtk_main_iteration();
	if (efd < 0) return;
	while (TRUE)
	{
		ssize_t l = read(efd, buf, sizeof(buf));

		if (l <= 0) break;
		if (vid_err && (vid_err->len < 1500)) g_string_append_len(vid_err, buf, l);
	}
}

/* 0 = written, -1 = ffmpeg is gone, -2 = cancelled */
static int write_pump(int fd, int efd, const unsigned char *p, size_t n)
{
	while (n)
	{
		ssize_t w = write(fd, p, n);

		if (w < 0)
		{
			struct pollfd pf;

			if (errno == EINTR) continue;
			if ((errno != EAGAIN) && (errno != EWOULDBLOCK)) return (-1);
			pf.fd = fd; pf.events = POLLOUT; pf.revents = 0;
			poll(&pf, 1, 30);
		}
		else
		{
			p += w;
			n -= w;
		}
		vid_pump(efd);
		if (vid_cancel) return (-2);
	}
	return (0);
}

/* Numbers given to ffmpeg must use a decimal point whatever the locale
 * (a comma, as in French, makes its options fail) */
static char *dot_num(char *buf, size_t n, const char *fmt, double v)
{
	return (g_ascii_formatd(buf, n, fmt, v));
}

static int export_video(const char *fname, int webm)
{
	char *ff = g_find_program_in_path("ffmpeg");
	char *argv[64], size[32], rate[48], crf[16], ss[32], tt[32], af[480];
	unsigned char *out = NULL;
	GPid pid;
	GError *err = NULL;
	void (*oldsig)(int);
	int k, i, rep, na = 0, in_fd = -1, err_fd = -1, g = 0, m, res = -1, st = 0, ok;
	int wh = fw->w * fw->h, q = opt_vid_q < 1 ? 1 : opt_vid_q > 100 ? 100 : opt_vid_q;
	int ncol = 0; /* No palette for a video: always full colour (see the export options) */
	int cols = 0, hasa = FALSE;
	png_color pal[256];
	unsigned char *idx = NULL;
	int snd = opt_snd && *opt_snd;

	if (!ff) return (-1);
	vid_cancel = FALSE;
	if (vid_err) g_string_free(vid_err, TRUE);
	vid_err = g_string_new("");
	for (k = 1; k <= fw->ns; k++)
	{
		int d = fw->steps[k].delay;

		g = gcd_int(g, d < 1 ? 1 : d);
	}
	if (g < 10) g = 10;
	m = (24 * g + 999) / 1000;	/* At least 24 images per second */
	if (m < 1) m = 1;
	snprintf(size, sizeof(size), "%ix%i", fw->w, fw->h);
	snprintf(rate, sizeof(rate), "%i/%i", 1000 * m, g);
	snprintf(crf, sizeof(crf), "%i", (webm ? 46 : 40) - (int)(q * 0.3));

	argv[na++] = ff; argv[na++] = "-y";
	argv[na++] = "-loglevel"; argv[na++] = "error";
	argv[na++] = "-f"; argv[na++] = "rawvideo";
	argv[na++] = "-pix_fmt"; argv[na++] = "rgb24";
	argv[na++] = "-s"; argv[na++] = size;
	argv[na++] = "-framerate"; argv[na++] = rate;
	argv[na++] = "-i"; argv[na++] = "-";
	if (snd)
	{
		/* Sound: delayed (or its start skipped), padded with silence and cut
		 * at the end of the video, with an optional fade-out */
		double len = 0, f = opt_snd_fade / 1000.0;
		int rp = opt_vid_rep < 1 ? 1 : opt_vid_rep, frames = 0;

		for (k = 1; k <= fw->ns; k++)
		{
			int d = fw->steps[k].delay, n = ((d < 1 ? 1 : d) + g / 2) / g * m;

			frames += n < 1 ? 1 : n;
		}
		len = (double)frames * rp * g / (1000.0 * m);
		dot_num(tt, sizeof(tt), "%.3f", len);
		if (opt_snd_loop) { argv[na++] = "-stream_loop"; argv[na++] = "-1"; }
		if (opt_snd_ofs < 0)
		{
			dot_num(ss, sizeof(ss), "%.3f", -opt_snd_ofs / 1000.0);
			argv[na++] = "-ss"; argv[na++] = ss;
		}
		argv[na++] = "-i"; argv[na++] = opt_snd;
		af[0] = '\0';
		if (opt_snd_ofs > 0)
			snprintf(af, sizeof(af), "adelay=%i:all=1,", opt_snd_ofs);
		if (opt_snd_fin > 0)
		{
			size_t l = strlen(af);
			char a2[32];

			dot_num(a2, sizeof(a2), "%.3f", opt_snd_fin / 1000.0);
			snprintf(af + l, sizeof(af) - l, "afade=t=in:st=0:d=%s,", a2);
		}
		/* The track of the montage starts again with every round, as in the
		 * preview, and is cut at the end of the round */
		if ((rp > 1) && (opt_snd_ofs == 0) && !opt_snd_loop &&
			comp_audio && comp_audio[0] && !strcmp(opt_snd, comp_audio))
		{
			char d1[32];
			size_t l = strlen(af);

			dot_num(d1, sizeof(d1), "%.3f", len / rp);
			snprintf(af + l, sizeof(af) - l,
				"aresample=48000,atrim=duration=%s,apad=whole_dur=%s,aloop=loop=%i:size=%i,",
				d1, d1, rp - 1, (int)(len / rp * 48000.0) + 1);
		}
		strcat(af, "apad");
		if (opt_snd_fade > 0)
		{
			size_t l = strlen(af);
			char a1[32], a2[32];

			dot_num(a1, sizeof(a1), "%.3f", len > f ? len - f : 0.0);
			dot_num(a2, sizeof(a2), "%.3f", f);
			snprintf(af + l, sizeof(af) - l, ",afade=t=out:st=%s:d=%s", a1, a2);
		}
		argv[na++] = "-map"; argv[na++] = "0:v";
		argv[na++] = "-map"; argv[na++] = "1:a";
		argv[na++] = "-af"; argv[na++] = af;
		argv[na++] = "-c:a"; argv[na++] = webm ? "libopus" : "aac";
		argv[na++] = "-b:a"; argv[na++] = webm ? "128k" : "192k";
		argv[na++] = "-t"; argv[na++] = tt;
	}
	/* H.264 and VP9 in yuv420p need even sizes: an odd last row or column is
	 * dropped (padding it would leave a white line on the border) */
	argv[na++] = "-vf"; argv[na++] = "crop=floor(iw/2)*2:floor(ih/2)*2:0:0";
	if (webm)
	{
		argv[na++] = "-c:v"; argv[na++] = "libvpx-vp9";
		argv[na++] = "-pix_fmt"; argv[na++] = "yuv420p";
		argv[na++] = "-crf"; argv[na++] = crf;
		argv[na++] = "-b:v"; argv[na++] = "0";
	}
	else
	{
		argv[na++] = "-c:v"; argv[na++] = "libx264";
		argv[na++] = "-pix_fmt"; argv[na++] = "yuv420p";
		argv[na++] = "-crf"; argv[na++] = crf;
		argv[na++] = "-movflags"; argv[na++] = "+faststart";
	}
	argv[na++] = (char *)fname;
	argv[na] = NULL;

	if (!(out = malloc((size_t)wh * 3))) goto done;
	vid_white = TRUE;
	if (ncol)	/* One palette for the whole video */
	{
		if (!(idx = malloc(wh))) goto done;
		if (build_palette(pal, ncol, &cols, &hasa, FALSE) < 0) goto done;
		dither_reset();
	}
	if (!g_spawn_async_with_pipes(NULL, argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD |
		G_SPAWN_STDOUT_TO_DEV_NULL, NULL, NULL,
		&pid, &in_fd, NULL, &err_fd, &err))
	{
		if (err)
		{
			g_string_append(vid_err, err->message);
			g_error_free(err);
		}
		goto done;
	}
	fcntl(in_fd, F_SETFL, fcntl(in_fd, F_GETFL) | O_NONBLOCK);
	fcntl(err_fd, F_SETFL, fcntl(err_fd, F_GETFL) | O_NONBLOCK);
	oldsig = signal(SIGPIPE, SIG_IGN);	/* ffmpeg may stop early */

	/* Small window with a Cancel button (the main window is insensitive) */
	{
		exp_dd tdata;

		memset(&tdata, 0, sizeof(tdata));
		exp_win = run_create(exp_code, &tdata, sizeof(tdata));
		gtk_window_set_transient_for(GTK_WINDOW(GET_REAL_WINDOW(exp_win)),
			GTK_WINDOW(fw->win));
	}

	ok = TRUE;
	for (rep = 0; ok && (rep < (opt_vid_rep < 1 ? 1 : opt_vid_rep)); rep++)
	for (k = 1; ok && (k <= fw->ns); k++)
	{
		int n, d = fw->steps[k].delay;

		export_progress(k);
		if (vid_cancel) { ok = FALSE; break; }
		render_step(k);
		if (ncol)
		{
			quant_frame(idx, pal, cols, opt_dtype);
			for (i = 0; i < wh; i++)
			{
				out[i * 3] = pal[idx[i]].red;
				out[i * 3 + 1] = pal[idx[i]].green;
				out[i * 3 + 2] = pal[idx[i]].blue;
			}
		}
		else memcpy(out, fw->buf, (size_t)wh * 3);
		n = ((d < 1 ? 1 : d) + g / 2) / g * m;
		if (n < 1) n = 1;
		while (n-- > 0)
			if (write_pump(in_fd, err_fd, out, (size_t)wh * 3) < 0) { ok = FALSE; break; }
	}
	close(in_fd);
	in_fd = -1;
	if (ok)	/* ffmpeg is still finishing the last images */
	{
		cmd_setv(((exp_dd *)GET_DDATA(exp_win))->msgS, __("Finishing the video ..."),
			LABEL_VALUE);
		while (!waitpid(pid, &st, WNOHANG))
		{
			vid_pump(err_fd);
			if (vid_cancel) { ok = FALSE; break; }
			g_usleep(30000);
		}
	}
	if (!ok)
	{
		int w;

		if (vid_cancel) kill(pid, SIGTERM);
		/* Do not wait for ever for a stuck ffmpeg */
		for (i = 0; i < 100; i++)
		{
			w = waitpid(pid, &st, WNOHANG);
			if (w) break;
			if (i == 50) kill(pid, SIGKILL);
			g_usleep(30000);
		}
		vid_pump(err_fd);
	}
	g_spawn_close_pid(pid);
	signal(SIGPIPE, oldsig);
	run_destroy(exp_win);
	exp_win = NULL;
	if (vid_cancel) { g_unlink(fname); res = -2; }
	else res = (ok && WIFEXITED(st) && !WEXITSTATUS(st)) ? 0 : -1;
done:
	vid_white = FALSE;
	if (in_fd >= 0) close(in_fd);
	if (err_fd >= 0) close(err_fd);
	free(out);
	free(idx);
	g_free(ff);
	return (res);
}

///	EXPORT DIALOG

enum { FMT_NONE = 0, FMT_WEBP, FMT_GIF, FMT_JXL, FMT_MP4, FMT_WEBM, FMT_AVIF };

static const char *fmt_ext[] = { "", "webp", "gif", "jxl", "mp4", "webm", "avif" }; /* Same order as the enum */

static char *default_export_name(const char *ext)
{
	char *base, *dot, *res;

	if (!layers_filename[0]) return (g_strdup_printf("animation.%s", ext));
	base = g_path_get_basename(layers_filename);
	dot = strrchr(base, '.');
	if (dot) *dot = '\0';
	res = g_strdup_printf("%s.%s", base, ext);
	g_free(base);
	return (res);
}

static int fmt_from_name(const char *fname)
{
	char *low = g_ascii_strdown(fname, -1);
	int fmt = FMT_NONE;

	if (g_str_has_suffix(low, ".webp")) fmt = FMT_WEBP;
	else if (g_str_has_suffix(low, ".gif")) fmt = FMT_GIF;
	else if (g_str_has_suffix(low, ".jxl")) fmt = FMT_JXL;
	else if (g_str_has_suffix(low, ".mp4")) fmt = FMT_MP4;
	else if (g_str_has_suffix(low, ".webm")) fmt = FMT_WEBM;
	else if (g_str_has_suffix(low, ".avif")) fmt = FMT_AVIF;
	g_free(low);
	return (fmt);
}

static void export_clicked(FEV);

/* Space: start or stop the playback (it would otherwise press the button
 * which has the focus) */
static gboolean win_key(GtkWidget *w, GdkEventKey *ev, gpointer data)
{
	if ((ev->keyval != GDK_KEY_space) || (ev->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK))) return (FALSE);
	if (!fw || fw->busy || (layers_total < 1)) return (TRUE);
	play_clicked(NULL, NULL, 0, NULL);
	return (TRUE);
}

/* The export itself, once the file and the format are known */
static void export_file(char *fname, int fmt)
{
	int res = -1;
	char *keep = NULL;	/* Status text: show_frame() would overwrite it */

	fw->busy = TRUE;
	gtk_widget_set_sensitive(fw->win, FALSE);
	if (fmt == FMT_GIF) res = export_gif(fname);
	else if ((fmt == FMT_MP4) || (fmt == FMT_WEBM)) res = export_video(fname, fmt == FMT_WEBM);
#ifdef U_JXL
	else if (fmt == FMT_JXL) res = export_jxl(fname);
#endif
#ifdef U_AVIF
	else if (fmt == FMT_AVIF) res = export_avif(fname);
#endif
#ifdef HAVE_WEBP_ANIM
	else if (fmt == FMT_WEBP) res = export_webp(fname);
#endif
	else
	{
		gtk_widget_set_sensitive(fw->win, TRUE);
		fw->busy = FALSE;
		msg_box(__("This build has no animated WebP support (libwebpmux is missing)"));
		return;
	}
	if (res == -2) keep = g_strdup(__("Export cancelled"));
	else if (res < 0)
	{
		if (vid_err && vid_err->len && ((fmt == FMT_MP4) || (fmt == FMT_WEBM)))
		{
			char *m = g_strdup_printf("%s\n\n%s", __("Unable to save file"), vid_err->str);

			msg_box(m);
			g_free(m);
		}
		else msg_box(__("Unable to save file"));
	}
	else
	{
		GStatBuf sb;

		/* Ad banners: the usual limit for a GIF is 150 KB */
		if ((fmt == FMT_GIF) && fmt_sel && !g_stat(fname, &sb) && (sb.st_size > 150 * 1024))
		{
			char *m = g_strdup_printf(__("Animation saved  -  %i KB: above the 150 KB usually asked for ad banners"),
				(int)((sb.st_size + 1023) / 1024));

			keep = m;
		}
		else
		{
			char *m, *sz = NULL;

			if (!g_stat(fname, &sb))
			{
				if (sb.st_size >= 1024 * 1024)
					sz = g_strdup_printf("%.1f MB", sb.st_size / 1048576.0);
				else sz = g_strdup_printf("%i KB", (int)((sb.st_size + 1023) / 1024));
			}
			if (sz)
			{
				m = g_strdup_printf(__("Animation saved  -  %s"), sz);
				keep = m;
				g_free(sz);
			}
			else keep = g_strdup(__("Animation saved"));
		}
	}
	gtk_widget_set_sensitive(fw->win, TRUE);
	fw->busy = FALSE;
	show_frame(fw->cur);
	if (keep) cmd_setv(FWD->statusS, keep, LABEL_VALUE);
	g_free(keep);
}

/* The file selector of mtPaint, with the options of each format below it.
 * (Same pattern as the "Save Image File" window: a format list, and rows
 * of options which show only for the formats they belong to) */
extern int check_file(char *fname);

/* What each format shows */
#define XO_LOSSY	0x01	/* Lossless / quality: WebP, JPEG XL */
#define XO_GCOL		0x04	/* Colours of GIF */
#define XO_DITH		0x10	/* Dithering and palette: GIF */
#define XO_VID		0x20	/* Video: quality, repeat, sound */

typedef struct {
	char *title, **ftnames;
	int fpmode;
	int fmt, nfmt, fmts[7];
	int ll, wq, gcols, dtype, quant;
	int vq, vrep, sfin, sfade, sloop, lp;
	void **llS, **wqS, **dtS, **qaS;
	void **rLossy, **rGcol, **rDith, **rVid, **rSnd, **rSnd2, **rLoop;
	char snd[PATHBUF];
	/* Note: filename is in system encoding */
	char filename[PATHBUF];
} xsel_dd;

static void **xsel_win;
static int xsel_busy;

static const char *xsel_dither[] = { N_("None"), N_("Ordered (stable)"),
	N_("Print effect (stable)"), N_("Floyd-Steinberg (may shimmer)"),
	N_("Stucki (may shimmer)"), N_("Atkinson (may shimmer)"),
	N_("Burkes (may shimmer)"), N_("Sierra Lite (may shimmer)") };
static const char *xsel_quant[] = { "Wu", "PNN", "Max-Min" };

/* Show what belongs to the format. The quality only counts for a lossy
 * WebP; dithering and the palette algorithm only for GIF */
static void xsel_update(xsel_dd *dt, void **wdata)
{
	int fmt = dt->fmts[dt->fmt];

	if (xsel_busy) return;
	xsel_busy++;
	cmd_sensitive(dt->wqS, !dt->ll);
	cmd_showhide(dt->rLossy, (fmt == FMT_WEBP) || (fmt == FMT_JXL) || (fmt == FMT_AVIF));
	cmd_showhide(dt->rGcol, fmt == FMT_GIF);
	cmd_showhide(dt->rDith, fmt == FMT_GIF);
	cmd_showhide(dt->rVid, (fmt == FMT_MP4) || (fmt == FMT_WEBM));
	cmd_showhide(dt->rLoop, (fmt == FMT_WEBP) || (fmt == FMT_GIF) || (fmt == FMT_JXL) || (fmt == FMT_AVIF));
	cmd_showhide(dt->rSnd, (fmt == FMT_MP4) || (fmt == FMT_WEBM));
	cmd_showhide(dt->rSnd2, (fmt == FMT_MP4) || (fmt == FMT_WEBM));
	xsel_busy--;
}

static void xsel_changed(xsel_dd *dt, void **wdata, int what, void **where)
{
	run_query(wdata);
	xsel_update(dt, wdata);
}

/* Another format: the file name gets its extension */
static void xsel_format(xsel_dd *dt, void **wdata, int what, void **where)
{
	char fname[PATHTXT], *dot;
	int fmt;

	run_query(wdata);
	fmt = dt->fmts[dt->fmt];
	xsel_update(dt, wdata);
	cmd_peekv(GET_WINDOW(wdata), fname, PATHTXT, FPICK_RAW);
	if (!fname[0]) return;
	/* A known extension of an animation is replaced, any other name is kept */
	dot = strrchr(fname, '.');
	if (dot && fmt_from_name(fname)) *dot = '\0';
	if (strlen(fname) + strlen(fmt_ext[fmt]) + 2 >= PATHTXT) return;
	strcat(fname, ".");
	strcat(fname, fmt_ext[fmt]);
	cmd_setv(GET_WINDOW(wdata), fname, FPICK_RAW);
}

static void xsel_ok(xsel_dd *dt, void **wdata)
{
	char *fname, *t;
	int fmt;

	run_query(wdata);
	if (!fw || fw->busy) return;
	fmt = dt->fmts[dt->fmt];
	if (!dt->filename[0] || g_file_test(dt->filename, G_FILE_TEST_IS_DIR)) return;

	opt_webp_lossless = dt->ll;
	opt_webp_q = dt->wq;
	opt_gif_cols = dt->gcols;
	opt_quant = dt->quant;
	opt_vid_q = dt->vq;
	opt_vid_rep = 1;	/* No more option: the player loops a video by itself */
	opt_loop = dt->lp < 0 ? 0 : dt->lp > 65535 ? 65535 : dt->lp;
	g_free(opt_snd);
	opt_snd = dt->snd[0] ? g_strdup(dt->snd) : NULL;
	opt_snd_ofs = 0;
	opt_snd_fin = dt->sfin;
	opt_snd_fade = dt->sfade;
	opt_snd_loop = dt->sloop;
	opt_vid_cols = 0;
	opt_dtype = dt->dtype;
	inifile_set_gint32("animVideoQuality", opt_vid_q);
	inifile_set_gint32("animVideoColors", opt_vid_cols);
	inifile_set_gint32("animDitherType", opt_dtype);
	inifile_set_gint32("animQuant", opt_quant);
	inifile_set_gint32("animWebpLossless", opt_webp_lossless);
	inifile_set_gint32("animWebpQuality", opt_webp_q);
	inifile_set_gint32("animGifColors", opt_gif_cols);

	/* A typed extension wins over the selected format */
	fname = g_strdup(dt->filename);
	if (fmt_from_name(fname)) fmt = fmt_from_name(fname);
	else
	{
		t = g_strconcat(fname, ".", fmt_ext[fmt], NULL);
		g_free(fname);
		fname = t;
	}
	/* A big animation is decoded whole by many viewers (not a video: it is
	 * decoded image after image) */
	if ((fmt == FMT_WEBP) || (fmt == FMT_GIF) || (fmt == FMT_JXL) || (fmt == FMT_AVIF))
	{
		double mb = (double)fw->w * fw->h * 4.0 * fw->ns / 1048576.0;

		if (mb > 400.0)
		{
			char *m = g_strdup_printf(__("This animation is heavy: %i images of %i x %i px take about %i MB once decoded. Some viewers will be slow or stop. Reducing the size of the image first (Image > Scale Canvas, Proportional) makes it much lighter. Export anyway?"),
				fw->ns, fw->w, fw->h, (int)mb);
			int yes;

			yes = fw_ask(m);
			g_free(m);
			if (!yes) { g_free(fname); return; }
		}
	}
	if (check_file(fname)) { g_free(fname); return; }	/* Not to overwrite */

	cmd_showhide(GET_WINDOW(wdata), FALSE);		/* Nothing under the progress bar */
	export_file(fname, fmt);
	g_free(fname);
	run_destroy(wdata);
}

static void xsel_evt(xsel_dd *dt, void **wdata, int what)
{
	if (what == op_EVT_DESTROY) xsel_win = NULL;
}

#define XPATH(T,M,V) WBrhf_(PATH, 3), WBfield(V), (T), (void *)(M)
#define WBbase xsel_dd
static void *xsel_code[] = {
	FPICKpm(title, fpmode, filename, xsel_ok, NULL),
	VBOX,
	HBOX,
		MLABEL(N_("File Format")),
		OPTDe(ftnames, fmt, xsel_format), TRIGGER,
	WDONE,
	/* Only the rows of the chosen format are shown; in each row the
	 * input comes first and its label after it */
	REF(rLossy), HBOXPr,
		REF(wqS), SPIN(wq, 1, 100),
		MLABEL(N_("Quality")),
		REF(llS), CHECK(N_("Lossless"), ll), EVENT(CHANGE, xsel_changed),
		TIP(N_("Perfect image, heavier file. Unchecked: smaller file, with some loss")),
	WDONE,
	REF(rGcol), HBOXPr,
		SPIN(gcols, 4, 256),
		TIP(N_("Fewer colours give a smaller file")),
		MLABEL(N_("Colours (4 to 256)")),
	WDONE,
	REF(rDith), HBOXPr,
		REF(dtS), OPT(xsel_dither, 8, dtype),
		TIP(N_("Dithering imitates missing colours with dots. Ordered and print effect keep a fixed pattern. Floyd-Steinberg, Stucki, Atkinson, Burkes and Sierra Lite spread the error: where the image changes, the dots move around and the animation may shimmer. Dithering makes the files heavier, a video up to three times")),
		MLABEL(N_("Dithering")),
		REF(qaS), OPT(xsel_quant, 3, quant),
		TIP(N_("Algorithm of the palette. Wu: fast. PNN: slow, better quality. Max-Min: best for small palettes and dithering")),
		MLABEL(N_("Palette")),
	WDONE,
	REF(rLoop), HBOXPr,
		SPIN(lp, 0, 1000),
		TIP(N_("0 = the animation loops forever. Otherwise it plays this number of times")),
		MLABEL(N_("Loops (0 = forever)")),
	WDONE,
	REF(rVid), HBOXPr,
		SPIN(vq, 1, 100),
		TIP(N_("Higher quality gives a heavier file")),
		MLABEL(N_("Quality")),
	WDONE,
	REF(rSnd), HBOXPr,
		XPATH(N_("Select Sound File"), FS_SELECT_FILE, snd),
		TIP(N_("Sound added to the video (mp3, ogg, wav, flac, m4a ...); by default the audio track of the montage, if any")),
		MLABEL(N_("Sound")),
	WDONE,
	REF(rSnd2), HBOXPr,
		SPIN(sfin, 0, 30000),
		TIP(N_("The sound fades in at the start of the video")),
		MLABEL(N_("Fade-in (ms)")),
		SPIN(sfade, 0, 30000),
		TIP(N_("The sound fades out at the end of the video")),
		MLABEL(N_("Fade-out")),
		CHECK(N_("Loop the sound"), sloop),
		TIP(N_("If the sound is shorter than the video, it starts again. Otherwise it is followed by silence; a longer sound is always cut")),
	WDONE,
	WDONE,	/* VBOX */
	WDONE,	/* FPICKpm */
	WXYWH("anim_export_window", 640, 540),
	EVENT(DESTROY, xsel_evt),
	RAISED, WSHOW
};
#undef WBbase

static void export_clicked(FEV)
{
	xsel_dd tdata;
	char *name, *dir, *e;
	int i;

	if (fw->busy) return;
	if (xsel_win) { cmd_showhide(GET_WINDOW(xsel_win), TRUE); return; }
	play_stop();
	frames_sync();
	if (fw->n < 1) return;
	/* The options as they were last time */
	opt_webp_lossless = inifile_get_gint32("animWebpLossless", webp_preset == 0);
	opt_webp_q = inifile_get_gint32("animWebpQuality", webp_quality > 0 ? webp_quality : 75);
	opt_gif_cols = inifile_get_gint32("animGifColors", 256);
	opt_quant = inifile_get_gint32("animQuant", 0);
	opt_vid_q = inifile_get_gint32("animVideoQuality", 80);
	opt_dtype = inifile_get_gint32("animDitherType", -1);
	if (opt_dtype < 0)	/* Older settings: a box, checked or not */
		opt_dtype = (inifile_get_gint32("animGifDither", 0) ||
			inifile_get_gint32("animApngDither", 0) ||
			inifile_get_gint32("animWebpDither", 0) ||
			inifile_get_gint32("animVideoDither", 0)) ? 1 : 0;
	if (opt_dtype > 7) opt_dtype = 0;
	if ((opt_vid_q < 1) || (opt_vid_q > 100)) opt_vid_q = 80;
	if ((opt_quant < 0) || (opt_quant > 2)) opt_quant = 0;

	static char *ftn[8];

	memset(&tdata, 0, sizeof(tdata));
	memset(ftn, 0, sizeof(ftn));
	tdata.ftnames = ftn;
	tdata.title = __("Export animation");
	tdata.fpmode = FPICK_ENTRY;
	/* The formats this build can write */
#ifdef HAVE_WEBP_ANIM
	tdata.fmts[tdata.nfmt] = FMT_WEBP; ftn[tdata.nfmt++] = "WebP";
#endif
	tdata.fmts[tdata.nfmt] = FMT_GIF; ftn[tdata.nfmt++] = "GIF";
#ifdef U_JXL
	tdata.fmts[tdata.nfmt] = FMT_JXL; ftn[tdata.nfmt++] = "JPEG XL";
#endif
#ifdef U_AVIF
	tdata.fmts[tdata.nfmt] = FMT_AVIF; ftn[tdata.nfmt++] = "AVIF";
#endif
	if (g_find_program_in_path("ffmpeg"))
	{
		tdata.fmts[tdata.nfmt] = FMT_MP4; ftn[tdata.nfmt++] = "MP4 (H.264)";
		tdata.fmts[tdata.nfmt] = FMT_WEBM; ftn[tdata.nfmt++] = "WebM (VP9)";
	}
	tdata.fmt = 0;
	tdata.ll = opt_webp_lossless;
	tdata.wq = opt_webp_q < 1 ? 1 : opt_webp_q > 100 ? 100 : opt_webp_q;
	tdata.gcols = opt_gif_cols < 4 ? 4 : opt_gif_cols > 256 ? 256 : opt_gif_cols;
	tdata.dtype = opt_dtype;
	tdata.quant = opt_quant;
	tdata.vq = opt_vid_q;
	tdata.vrep = opt_vid_rep;
	tdata.lp = fw->loop ? 0 : 1;	/* From the Loop box of the window */
	tdata.sfin = opt_snd_fin;
	tdata.sfade = opt_snd_fade;
	tdata.sloop = opt_snd_loop;
	/* The sound of the montage is the one offered, unless another was
	 * chosen here: the same track as in the preview */
	{
		static char *from_montage;
		char *am = comp_audio;

		if (am && am[0] && g_file_test(am, G_FILE_TEST_IS_REGULAR) &&
			(!opt_snd || !*opt_snd || (from_montage && !strcmp(opt_snd, from_montage))))
		{
			g_free(opt_snd);
			opt_snd = g_strdup(am);
			g_free(from_montage);
			from_montage = g_strdup(am);
		}
	}
	if (opt_snd) strncpy0(tdata.snd, opt_snd, PATHBUF);

	name = default_export_name(fmt_ext[tdata.fmts[0]]);
	dir = layers_filename[0] ? g_path_get_dirname(layers_filename) :
		g_strdup(inifile_get("last_dir", get_home_directory()));
	e = file_in_dir(NULL, dir, name, PATHBUF);
	if (e) { strncpy0(tdata.filename, e, PATHBUF); free(e); }
	g_free(dir);
	g_free(name);
	(void)i;

	xsel_win = run_create_(xsel_code, &tdata, sizeof(tdata), NULL);
	xsel_update(GET_DDATA(xsel_win), xsel_win);
	gtk_window_set_transient_for(GTK_WINDOW(GET_REAL_WINDOW(xsel_win)), GTK_WINDOW(fw->win));
}

///	WINDOW

/* Size as GTK wants it for set_default_size(): the configure event includes the
 * invisible shadow of the client-side decorations, which made the saved size
 * grow a little at every restart */
/* The window first opens large enough for all the widgets, some of which are
 * hidden afterwards: the saved size is applied once the layout is settled, and
 * nothing is saved before that */
static int size_settled;
static guint size_tmo, imgchg_tmo;

static gboolean win_apply_size(gpointer data)
{
	int ww = inifile_get_gint32("animWinW", 0), wh = inifile_get_gint32("animWinH", 0);

	size_tmo = 0;
	if (!fw) return (FALSE);
	if ((ww > 100) && (wh > 100))
		gtk_window_resize(GTK_WINDOW(fw->win), ww, wh);
	size_settled = TRUE;
	return (FALSE);
}

static void win_save_size(void)
{
	int ww, wh;

	if (!fw || !size_settled || gtk_window_is_maximized(GTK_WINDOW(fw->win))) return;
	gtk_window_get_size(GTK_WINDOW(fw->win), &ww, &wh);
	fw->ww = ww;
	fw->wh = wh;
	if ((ww > 100) && (wh > 100))
	{
		inifile_set_gint32("animWinW", ww);
		inifile_set_gint32("animWinH", wh);
	}
}

static gboolean win_config(GtkWidget *w, GdkEventConfigure *ev, gpointer data)
{
	win_save_size();
	return (FALSE);
}

/* Closing: the window goes first, with the handlers disarmed, then the data */
static void fw_close(void)
{
	if (!fw || fw->busy) return;
	drag_on = FALSE;
	if (size_tmo) g_source_remove(size_tmo);
	size_tmo = 0;
	if (imgchg_tmo) g_source_remove(imgchg_tmo);
	imgchg_tmo = 0;
	play_stop();
	fw->busy = TRUE;	/* Handlers do nothing while the window goes */
	/* The content is a part, not a toplevel: it goes with its widget */
	gtk_widget_destroy(fw->content);
	if (fw->host) run_destroy(fw->host);
	if (fw->docked) dock_anim_release();
	free(fw->buf);
	free(fw);
	fw = NULL;
}

static void close_clicked(FEV)
{
	fw_close();
}

/* Closing from the window frame (nothing happens in the middle of an export) */
static gboolean win_delete(GtkWidget *w, GdkEvent *ev, gpointer data)
{
	fw_close();
	return (TRUE);
}

void frames_refresh(void)
{
	if (!fw || fw->busy || fw->lock) return;
	if (frames_mode == FRAMES_STAY) update_cpanel();
	if (fw->ns > 0) show_frame(fw->cur ? fw->cur : 1);
}

/* Layers were added, duplicated, deleted or moved in the layers window: when
 * the Animation window is open, rebuild its strip and follow the selected
 * layer. Timings travel with their layer, so nothing else changes */
/* Deleting layers: the timing of the "Layers stay" animation follows. When
 * every layer is just one step of a plain sequence (no movement, nothing
 * overlapping, no hole), the images of the layers after a deleted one move up
 * by its length and the total shrinks, so no hole appears. Returns 1 for such
 * a sequence, -1 when the layers have a timing of their own that the deletion
 * may leave with a hole, 0 when there is no timing at all */
int frames_seq_state(void)
{
	int k, timed = FALSE, simple = TRUE;

	for (k = 1; k <= layers_total; k++)
	{
		layer_node *t = layer_table + k;

		if ((t->ar_dur > 0) || (t->ar_start > 1)) timed = TRUE;
		if (t->ar_pose || t->ar_x || t->ar_y || t->ar_op || t->ar_ease || t->ar_sc ||
			t->ar_zm || t->ar_delay || t->ar_end || t->ar_rs || t->ar_rsset || t->ar_rt ||
			t->wp[0][WP_ON] || t->wp[1][WP_ON]) simple = FALSE;
		if ((k > 1) && (stay_start(k) != stay_start(k - 1) +
			(layer_table[k - 1].ar_dur > 0 ? layer_table[k - 1].ar_dur : 1)))
			simple = FALSE;
	}
	if (!timed) return (0);
	return (simple ? 1 : -1);
}

/* To be called just before layer ITEM is deleted, for a plain sequence */
void frames_seq_close(int item)
{
	int k, w = layer_table[item].ar_dur > 0 ? layer_table[item].ar_dur : 1;

	for (k = item + 1; k <= layers_total; k++)
		if (layer_table[k].ar_start > w) layer_table[k].ar_start -= w;
	if (frames_cn > w) frames_cn_set(frames_cn - w, "frames_seq_close");
	rs_ok = FALSE;
}

/* A layer was chosen in the layers window (or elsewhere): the Animation window
 * follows, so that the strip, the preview and the settings are those of that
 * layer. Choosing from the Animation window itself changes nothing here */
void frames_layer_selected(int l)
{
	if (!fw || fw->busy || fw->lock || (l < 0) || (l > layers_total) || (fw->ns < 1)) return;
	if (frames_mode == FRAMES_STAY)
	{
		if (l == fw->sel) return;
		play_stop();
		fw->sel = l;
		show_frame(l ? stay_start(l) : fw->cur);
	}
	else
	{
		int k = bg_fixed() ? l : l + 1;

		if (l == 0 && !bg_fixed()) return;	/* The background is not an image here */
		if ((k < 1) || (k > fw->n) || (fw->steps[fw->cur].k == k)) return;
		play_stop();
		show_frame(fw->first[k]);
	}
}

void frames_layers_changed(void)
{
	/* Layer numbers moved: the values put aside no longer match */
	msv[0].valid = msv[1].valid = FALSE;
	ini_ok = FALSE;
	if (!fw || fw->busy || fw->lock) return;
	play_stop();
	rs_ok = FALSE;	/* The reference of the proportional rescaling is outdated */
	if (!strip_keep) strip_reset_picks();	/* The layers are not the same */
	ini_capture();
	fw->sel = layer_selected;
	build_strip();
	if (frames_mode == FRAMES_STAY) update_cpanel();
	if (fw->ns > 0) show_frame(fw->cur ? fw->cur : 1);
}

/* An image was edited in the main window: the Animation editor shows it again
 * (preview and thumbnails). Painting calls this often, so the redrawing is
 * delayed a little and done once */
static int imgchg_ms = 150;	/* Wait before redrawing: grows with the cost of a redraw */

static gboolean imgchg_cb(gpointer data)
{
	int k;
	gint64 t0 = g_get_monotonic_time();

	imgchg_tmo = 0;
	if (!fw || fw->busy || fw->lock) return (FALSE);
	for (k = 1; k <= fw->n; k++) strip_invalidate(k);
	if (fw->ns > 0) show_frame(fw->cur ? fw->cur : 1);
	/* Redrawing takes at most about a fifth of the time while painting */
	imgchg_ms = (int)((g_get_monotonic_time() - t0) / 1000) * 4;
	if (imgchg_ms < 150) imgchg_ms = 150;
	if (imgchg_ms > 1500) imgchg_ms = 1500;
	return (FALSE);
}

void frames_image_changed(void)
{
	if (!fw || fw->busy || fw->lock || imgchg_tmo) return;
	imgchg_tmo = threads_timeout_add(imgchg_ms, imgchg_cb, NULL);
}

void frames_close_window(void)
{
	fw_close();
}

/* The slots of the window's widgets; the callbacks reach the widgets through
 * fw, filled from them once the window exists */

static char *ease_txt[] = { N_("Linear"), N_("Smooth"), NULL },
	*trmode_txt[] = { N_("None"), N_("Cross-fade"), N_("Move"), N_("Move + fade"), NULL },
	*fmt_txt[] = { N_("Free"), NULL };

/* Variants of the V-code macros: packed without expanding */
#define FHBOXr(S,B,P) WBrh_(HBOX, 1), WBpbs(P, B, S)
#define FFRAMEr(NM) WBrh_(FRAME, 1), (NM)
#define FBTN(NM,H) WBr2h_(BUTTON, 1 + 2), (NM), EVENT(CLICK, H)
#define FBTNe(NM,H) WBr2h_e(BUTTON, 1 + 2), (NM), EVENT(CLICK, H)
#define FTOG(NM,V,H) WBr2hf_(TOGGLE, 2 + 2), WBfield(V), (NM), EVENT(CHANGE, H)

/* "One layer per image" panel: its handlers read the spins through fw */
static void spanel_pos_e(FEV) { spanel_pos(NULL, NULL); }
static void spanel_opacity_e(FEV) { spanel_opacity(NULL, NULL); }
static void spanel_zoom_e(FEV) { spanel_zoom(NULL, NULL); }
static void spanel_centre_e(FEV) { spanel_place(NULL, GINT_TO_POINTER(0)); }

/* "Layers stay" panel: timing line */
static void cpanel_timing_e(FEV) { cpanel_timing(fw->arstart, NULL); }
static void cpanel_timingms_e(FEV) { cpanel_timing(fw->ardurms, NULL); }
static void cpanel_ldelay_e(FEV) { cpanel_ldelay(NULL, NULL); }
static void cpanel_gone_e(FEV) { cpanel_gone(NULL, NULL); }

/* "Layers stay" panel: the table */
static void cpanel_pos_e(FEV) { cpanel_pos(NULL, NULL); }
static void cpanel_opacity_e(FEV) { cpanel_opacity(NULL, NULL); }
static void cpanel_zoom_e(FEV) { cpanel_zoom(NULL, NULL); }
static void cpanel_rot_e(FEV) { cpanel_rot(NULL, NULL); }
static void cpanel_arrpos_e(FEV) { cpanel_arrpos(NULL, NULL); }
static void cpanel_arrival_e(FEV) { cpanel_arrival(NULL, NULL); }
static void cpanel_zoom_arr_e(FEV) { cpanel_zoom_arr(NULL, NULL); }
static void cpanel_rot_arr_e(FEV) { cpanel_rot_arr(NULL, NULL); }
static void cpanel_wp0_e(FEV) { cpanel_wp(NULL, GINT_TO_POINTER(0)); }
static void cpanel_wp1_e(FEV) { cpanel_wp(NULL, GINT_TO_POINTER(1)); }
static void cpanel_wpimg0_e(FEV) { cpanel_wp(fw->wpimg[0], GINT_TO_POINTER(0)); }
static void cpanel_wpimg1_e(FEV) { cpanel_wp(fw->wpimg[1], GINT_TO_POINTER(1)); }

static void dock_clicked(FEV);

#define WBbase fw_dd
static void *fw_code[] = {
	BORDER(TOPVBOX, 0), TOPVBOX,
	/* Tight, as before */
	BORDER(BUTTON, 0), BORDER(CHECK, 0), BORDER(OPT, 0), BORDER(SPIN, 0),
	BORDER(LABEL, 0), BORDER(FRAME, 0),
	VBOXbp(6, 8, 0),
	/* The viewer is packed in here */
	REF(prevS), VBOXr, WDONE,
	/* Transport */
	REF(ctlS), FHBOXr(4, 0, 0),
	FBTN(" ", step_prev), ICON("media-skip-backward"), TIP(N_("Previous frame")),
	REF(playS), FBTN(" ", play_clicked), TIP(N_("Play from the first image / Pause")),
	FBTN(" ", step_next), ICON("media-skip-forward"), TIP(N_("Next frame")),
	REF(rngS), FTOG(" ", rng, range_toggled), ICON("media-playlist-repeat"),
	REF(soloS), CHECK(N_("Selected layer only"), solo), EVENT(CHANGE, solo_toggled),
	TIP(N_("Preview only: hide the other layers, except the background. Exports are not affected")),
	REF(ghostS), CHECK(N_("Show the others, faded"), ghost), EVENT(CHANGE, ghost_toggled),
	TIP(N_("Shows the other layers, faded, to help placing the selected layer. They cannot be selected or moved here")),
	INSENS,
	REF(loopS), CHECK(N_("Loop"), loop), EVENT(CHANGE, loop_toggled),
	REF(audioS), FBTN(N_("Audio ..."), audio_clicked),
	TIP(N_("Audio track played with the preview (WAV, MP3, FLAC or OGG); the preview always starts it with the first image")),
	REF(dockS), FBTN(" ", dock_clicked), TIP(" "),
	FBTN("?", help_clicked), TIP(N_("Help on the Animation window")),
	/* Always in sight, whatever the height of the window or of the dock */
	VSEP,
	FBTNe(N_("Export ..."), export_clicked),
	FBTNe(N_("Close"), close_clicked),
	WDONE,
	HSEP,
	/* Options of the animation itself, all on one line */
	REF(frameS), FFRAMEr(N_("Animation")),
	REF(optS), FHBOXr(8, 6, 0),
	MLABEL(N_("Format")),
	REF(fmtS), OPTe(fmt_txt, 1, fmt, format_changed),
	TIP(N_("Delay and length of the animation for a common ad format. The info line tells when the animation is longer than the format allows")),
	REF(fmtaddS), FBTN(" ", fmt_add_clicked), ICON("list-add"),
	TIP(N_("Keep the present delay and length as a format of your own, added to the list")),
	REF(fmtdelS), FBTN(" ", fmt_del_clicked), ICON("list-remove"),
	TIP(N_("Delete the selected format of your own (the built-in ones cannot be deleted)")),
	INSENS,
	REF(strstS), FBTN(" ", cpanel_reset_all), XPMICON(xpm_fx_chandelete_xpm),
	TIP(N_("Every layer back to its starting values: no movement, one image each, centred, opacity 100, zoom 100. The format goes back to Free")),
	/* "Layers stay": total number of images and delay of each */
	REF(stw0S), FHBOXr(6, 0, 0),
	MLABEL(N_("Total images")),
	REF(artotalS), SPIN(total, 1, STAY_MAX_IMAGES), EVENT(CHANGE, cpanel_total),
	TIP(N_("Length of the animation")),
	WDONE,
	REF(stw1S), FHBOXr(6, 0, 0),
	MLABEL(N_("Delay (ms)")),
	REF(ardelayS), SPIN(delay, FRAME_DELAY_MIN, FRAME_DELAY_MAX), EVENT(CHANGE, cpanel_delay),
	TIP(N_("Duration of every image, in milliseconds")),
	WDONE,
	REF(stw2S), FHBOXr(6, 0, 0),
	MLABEL(N_("Total duration (ms)")),
	REF(ardurtS), SPIN(durt, FRAME_DELAY_MIN, 7200000), EVENT(CHANGE, cpanel_durt),
	TIP(N_("Duration of the whole animation: the delay of every image follows. Changing the total images spreads the layers over the new length and keeps this duration")),
	WDONE,
	/* "One layer per image": same delay for every image; the four are packed
	 * from the end, afterwards */
	REF(rstS), FBTN(" ", spanel_reset_all), XPMICON(xpm_fx_chandelete_xpm),
	TIP(N_("Every layer back to its starting values: centred, opacity 100, zoom 100, no transition")),
	REF(allbtnS), FBTN(" ", all_clicked), XPMICON(fw_xpm_apply),
	TIP(N_("Give this delay to every frame")),
	REF(alldS), SPIN(alld, FRAME_DELAY_MIN, FRAME_DELAY_MAX),
	REF(alllblS), MLABELr(N_("All delays (ms)")),
	/* Fixed background: layer 0 under every image */
	REF(bgS), CHECK(N_("Fixed background"), bg), EVENT(CHANGE, bg_toggled),
	TIP(N_("Layer 0 stays under every image, for the whole animation. The animation then starts with layer 1")),
	WDONE,	// options (the frame closes with its one child)
	/* Strip of frames */
	REF(stripS), VBOXr, WDONE,
	HSEP,
	/* Transition of the displayed frame towards the next one */
	REF(trboxS), FHBOXr(6, 0, 0),
	MLABEL(N_("Transition")),
	REF(treaseS), OPTe(ease_txt, 2, ease, trans_changed),
	REF(trlabS), MLABELr(" "),
	REF(trmodeS), OPTe(trmode_txt, 4, trm, trans_changed),
	TIP(N_("Fade: this frame fades out as the next fades in. Move: this frame travels to the position and opacity of the next one")),
	REF(trnS), SPIN(trn, 0, TR_MAX), EVENT(CHANGE, trans_changed),
	TIP(N_("Number of in-between images")),
	MLABEL(N_("images")),
	REF(trallS), FBTNe(" ", trans_all_clicked), XPMICON(fw_xpm_applyall),
	TIP(N_("Apply to all")),
	WDONE,
	REF(spfS), FFRAMEr(" "),
	REF(spctlS), FHBOXr(6, 6, 0),
	MLABEL(N_("X (centre)")),
	REF(spxS), SPIN(spxv, -30000, 30000), EVENT(CHANGE, spanel_pos_e),
	TIP(N_("Position (centre of the layer); the layers window shows its top-left corner")),
	MLABEL(N_("Y (centre)")),
	REF(spyS), SPIN(spyv, -30000, 30000), EVENT(CHANGE, spanel_pos_e),
	TIP(N_("Position (centre of the layer); the layers window shows its top-left corner")),
	FBTN(" ", spanel_centre_e), XPMICON(xpm_centre_xpm),
	TIP(N_("Centre the layer on layer 0")),
	REF(spimoS), FHBOXr(0, 0, 0), WDONE,
	REF(spoS), SPIN(spov, 1, 100), EVENT(CHANGE, spanel_opacity_e),
	TIP(N_("Opacity of the layer, also shown in the layers window")),
	REF(spimzS), FHBOXr(0, 0, 0), WDONE,
	REF(spzS), SPIN(spzv, 10, 400), EVENT(CHANGE, spanel_zoom_e),
	TIP(N_("Zoom around the centre of the layer (100 = its size)")),
	WDONE,
	REF(arfS), FFRAMEr(" "),
	VBOXbp(6, 6, 0),
	FHBOXr(6, 0, 0),
	MLABEL(N_("Starts at image")),
	REF(arstS), SPIN(cstart, 1, STAY_MAX_IMAGES), EVENT(CHANGE, cpanel_timing_e),
	TIP(N_("Image where this layer starts to move")),
	REF(arlb1S), MLABELr(N_("No. of images")),
	REF(ardurS), SPIN(cdur, 0, STAY_MAX_IMAGES), EVENT(CHANGE, cpanel_timing_e),
	TIP(N_("Number of images the movement lasts; 0 = appears at once")),
	REF(arlb2S), MLABELr(N_("Image delay")),
	REF(arldS), SPIN(cld, FRAME_DELAY_MIN, FRAME_DELAY_MAX), EVENT(CHANGE, cpanel_ldelay_e),
	TIP(N_("Delay of each image of this travel, in milliseconds. Where several travels overlap, the shortest delay is used")),
	REF(arlb3S), MLABELr("="),
	REF(ardmsS), SPIN(cdms, 0, STAY_MAX_IMAGES * FRAME_DELAY_MAX), EVENT(CHANGE, cpanel_timingms_e),
	TIP(N_("The same travel in milliseconds (images x delay); rounded to a whole number of images")),
	MLABEL(N_("ms")),
	REF(arlb4S), MLABELr(N_("Disappears after image")),
	REF(argoneS), SPIN(cgone, 0, STAY_MAX_IMAGES), EVENT(CHANGE, cpanel_gone_e),
	TIP(N_("Last image where the layer is shown, then it disappears at once; 0 = it stays until the end. Cannot be before the end of its movement")),
	WDONE,
	HSEP,
	FHBOXr(8, 0, 0),
	TABLEs(7, 5, 5),
	TLLABELx(N_("Image"), 1, 0, 0, 0, 5),
	TLLABELx(N_("X (centre)"), 2, 0, 0, 0, 5),
	TLLABELx(N_("Y (centre)"), 3, 0, 0, 0, 5),
	TLLABELx(N_("Opacity %"), 4, 0, 0, 0, 5),
	TLLABELx(N_("Zoom %"), 5, 0, 0, 0, 5),
	TLLABELx(N_("Rotation °"), 6, 0, 0, 0, 5),
	/* Start */
	REF(rl0S), TLLABELxr(" ", 0, 1, 0, 0, 0),
	REF(stimgS), TLLABELxr(" ", 1, 1, 0, 0, 5),
	REF(arxS), TLSPIN(cv[0], -30000, 30000, 2, 1), EVENT(CHANGE, cpanel_pos_e),
	TIP(N_("Start position (centre of the layer)")),
	REF(aryS), TLSPIN(cv[1], -30000, 30000, 3, 1), EVENT(CHANGE, cpanel_pos_e),
	TIP(N_("Start position (centre of the layer)")),
	REF(aropS), TLSPIN(cv[2], 0, 100, 4, 1), EVENT(CHANGE, cpanel_opacity_e),
	TIP(N_("Opacity at the start of the movement")),
	REF(arscS), TLSPIN(cv[3], 10, 400, 5, 1), EVENT(CHANGE, cpanel_zoom_e),
	TIP(N_("Zoom at the start of the movement, around the centre of the layer (100 = its size)")),
	REF(arrsS), TLSPIN(cv[4], -3600, 3600, 6, 1), EVENT(CHANGE, cpanel_rot_e),
	TIP(N_("Rotation at the start of the movement, in degrees clockwise, around the centre of the layer (360 = one turn)")),
	REF(wpS[0][0]), TLCHECK(N_("Point 1"), cv[22], 0, 2), EVENT(CHANGE, cpanel_wp0_e),
	REF(wpS[0][1]), TLSPIN(cv[10], 1, STAY_MAX_IMAGES, 1, 2), EVENT(CHANGE, cpanel_wpimg0_e),
	REF(wpS[0][2]), TLSPIN(cv[11], -30000, 30000, 2, 2), EVENT(CHANGE, cpanel_wp0_e),
	REF(wpS[0][3]), TLSPIN(cv[12], -30000, 30000, 3, 2), EVENT(CHANGE, cpanel_wp0_e),
	REF(wpS[0][4]), TLSPIN(cv[13], 0, 100, 4, 2), EVENT(CHANGE, cpanel_wp0_e),
	REF(wpS[0][5]), TLSPIN(cv[14], 10, 400, 5, 2), EVENT(CHANGE, cpanel_wp0_e),
	REF(wpS[0][6]), TLSPIN(cv[15], -3600, 3600, 6, 2), EVENT(CHANGE, cpanel_wp0_e),
	REF(wpS[1][0]), TLCHECK(N_("Point 2"), cv[23], 0, 3), EVENT(CHANGE, cpanel_wp1_e),
	REF(wpS[1][1]), TLSPIN(cv[16], 1, STAY_MAX_IMAGES, 1, 3), EVENT(CHANGE, cpanel_wpimg1_e),
	REF(wpS[1][2]), TLSPIN(cv[17], -30000, 30000, 2, 3), EVENT(CHANGE, cpanel_wp1_e),
	REF(wpS[1][3]), TLSPIN(cv[18], -30000, 30000, 3, 3), EVENT(CHANGE, cpanel_wp1_e),
	REF(wpS[1][4]), TLSPIN(cv[19], 0, 100, 4, 3), EVENT(CHANGE, cpanel_wp1_e),
	REF(wpS[1][5]), TLSPIN(cv[20], 10, 400, 5, 3), EVENT(CHANGE, cpanel_wp1_e),
	REF(wpS[1][6]), TLSPIN(cv[21], -3600, 3600, 6, 3), EVENT(CHANGE, cpanel_wp1_e),
	/* Arrival */
	REF(rl3S), TLLABELxr(" ", 0, 4, 0, 0, 0),
	REF(enimgS), TLLABELxr(" ", 1, 4, 0, 0, 5),
	REF(aexS), TLSPIN(cv[5], -30000, 30000, 2, 4), EVENT(CHANGE, cpanel_arrpos_e),
	TIP(N_("Position on arrival (centre of the layer): it is the layer's own position, the layers window shows its top-left corner")),
	REF(aeyS), TLSPIN(cv[6], -30000, 30000, 3, 4), EVENT(CHANGE, cpanel_arrpos_e),
	TIP(N_("Position on arrival (centre of the layer): it is the layer's own position, the layers window shows its top-left corner")),
	REF(arendS), TLSPIN(cv[7], 1, 100, 4, 4), EVENT(CHANGE, cpanel_arrival_e),
	TIP(N_("Opacity on arrival: the layer's own opacity, also shown in the layers window")),
	REF(arzmS), TLSPIN(cv[8], 10, 400, 5, 4), EVENT(CHANGE, cpanel_zoom_arr_e),
	TIP(N_("Zoom on arrival, around the centre of the layer; the layer keeps this size afterwards (100 = its size)")),
	REF(arrtS), TLSPIN(cv[9], -3600, 3600, 6, 4), EVENT(CHANGE, cpanel_rot_arr_e),
	TIP(N_("Rotation on arrival, in degrees clockwise, around the centre of the layer; the layer keeps this angle afterwards")),
	WDONE,
	/* Beside the table: the sides, the curve */
	VBOXbp(2, 0, 0),
	REF(hdrenS), MLABELr(N_("Enters from")),
	REF(sidS), VBOXr, WDONE,
	WDONE,
	WDONE,
	WDONE,
	/* Bottom row */
	REF(botS), FHBOXr(6, 0, 0),
	REF(statusS), MLABELr(" "),
	WDONE,
	WDONE,
	WEND
};
#undef WBbase

/* Spin buttons just wide enough for the largest value (4 characters at least,
 * 5 at most) */
static void fw_spin_width(void **slot, int lo, int hi)
{
	int w = snprintf(NULL, 0, "%i", hi), w2 = snprintf(NULL, 0, "%i", lo);

	if (w2 > w) w = w2;
	gtk_entry_set_width_chars(GTK_ENTRY(*slot), w < 4 ? 4 : w > 5 ? 5 : w);
}

/* The table of the movement (start, two optional intermediate points,
 * arrival) is in the tape of the window; what is not a plain widget of the
 * tape (row labels, the buttons of the sides, the curve) is added here */
static void setup_cgrid(void *dt_)
{
	fw_dd *dt = dt_;
	GtkWidget *sd, *b, *side;
	int i;

	/* Spin buttons and the check boxes, reached through fw as before */
	fw->arx = *dt->arxS;  fw->ary = *dt->aryS;  fw->arop = *dt->aropS;
	fw->arsc = *dt->arscS;  fw->arrs = *dt->arrsS;
	fw->aex = *dt->aexS;  fw->aey = *dt->aeyS;  fw->arend = *dt->arendS;
	fw->arzm = *dt->arzmS;  fw->arrt = *dt->arrtS;
	fw->stimg = *dt->stimgS;
	fw->enimg = *dt->enimgS;
	for (i = 0; i < 2; i++)
	{
		fw->wpchk[i] = *dt->wpS[i][0];
		fw->wpimg[i] = *dt->wpS[i][1];
		fw->wpx[i] = *dt->wpS[i][2];
		fw->wpy[i] = *dt->wpS[i][3];
		fw->wpop[i] = *dt->wpS[i][4];
		fw->wpsc[i] = *dt->wpS[i][5];
		fw->wprt[i] = *dt->wpS[i][6];
	}
	{
		void ***w[] = { &dt->arxS, &dt->aryS, &dt->aexS, &dt->aeyS, NULL };
		int j;

		for (j = 0; w[j]; j++) fw_spin_width(*w[j], -30000, 30000);
		fw_spin_width(dt->aropS, 0, 100);
		fw_spin_width(dt->arendS, 1, 100);
		fw_spin_width(dt->arscS, 10, 400);
		fw_spin_width(dt->arzmS, 10, 400);
		fw_spin_width(dt->arrsS, -3600, 3600);
		fw_spin_width(dt->arrtS, -3600, 3600);
		for (i = 0; i < 2; i++)
		{
			fw_spin_width(dt->wpS[i][1], 1, STAY_MAX_IMAGES);
			fw_spin_width(dt->wpS[i][2], -30000, 30000);
			fw_spin_width(dt->wpS[i][3], -30000, 30000);
			fw_spin_width(dt->wpS[i][4], 0, 100);
			fw_spin_width(dt->wpS[i][5], 10, 400);
			fw_spin_width(dt->wpS[i][6], -3600, 3600);
		}
	}
	/* The images of the rows are labels */
	gtk_widget_set_halign(fw->stimg, GTK_ALIGN_CENTER);
	gtk_widget_set_halign(fw->enimg, GTK_ALIGN_CENTER);
	gtk_widget_set_halign(*dt->hdrenS, GTK_ALIGN_START);
	gtk_widget_set_margin_start(*dt->hdrenS, 12);
	/* Labels of the rows: they show the image of their row when clicked */
	{
		GtkWidget *ph[2] = { *dt->rl0S, *dt->rl3S }, *eb;
		int rows[2] = { 0, 3 }, ty[2] = { 1, 4 }, j;

		for (j = 0; j < 2; j++)
		{
			GtkWidget *tb = gtk_widget_get_parent(ph[j]);

			eb = row_label(j ? __("Arrival") : __("Start"), rows[j]);
			gtk_container_remove(GTK_CONTAINER(tb), ph[j]);
			G_GNUC_BEGIN_IGNORE_DEPRECATIONS
			gtk_table_attach(GTK_TABLE(tb), eb, 0, 1, ty[j], ty[j] + 1,
				GTK_FILL, GTK_FILL, 0, 0);
			G_GNUC_END_IGNORE_DEPRECATIONS
			gtk_widget_show_all(eb);
		}
	}
	for (i = 0; i < 2; i++)
	{
		gtk_widget_set_tooltip_text(fw->wpchk[i],
			__("Intermediate point: the layer goes through it at the given image"));
		gtk_widget_set_tooltip_text(fw->wpimg[i], __("Image where the layer is on this point"));
	}

	/* The movements from outside the picture: left and right on one line, top
	 * and bottom under it, and under them the button which takes it all back */
	side = *dt->sidS;
	sd = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	gtk_widget_set_valign(sd, GTK_ALIGN_START);
	{
		GtkWidget *r1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4),
			*r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4),
			*r3 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);

		side_button(r1, "go-previous", __("From the left, outside the picture"), 0);
		side_button(r1, "go-next", __("From the right, outside the picture"), 1);
		side_button(r2, "go-up", __("From the top, outside the picture"), 2);
		side_button(r2, "go-down", __("From the bottom, outside the picture"), 3);
		b = fw_button(xpm_fx_chandelete_xpm,
			__("Remove the start position and the intermediate points, centre the layer on layer 0, put the opacity and the zoom back to 100 and the rotation to 0"));
		g_signal_connect(b, "clicked", G_CALLBACK(cpanel_nomove), NULL);
		gtk_box_pack_start(GTK_BOX(r3), b, FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(sd), r1, FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(sd), r2, FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(sd), r3, FALSE, FALSE, 0);
	}
	gtk_box_pack_start(GTK_BOX(side), sd, FALSE, FALSE, 0);
	/* The curve of the movement, under the buttons of the predefined movements */
	fw->arease = gtk_combo_box_text_new();
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(fw->arease), __("Linear"));
	gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(fw->arease), __("Smooth"));
	g_signal_connect(fw->arease, "changed", G_CALLBACK(cpanel_timing), NULL);
	{
		GtkWidget *cb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

		gtk_box_pack_start(GTK_BOX(cb), gtk_label_new(__("Curve")), FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(cb), fw->arease, FALSE, FALSE, 0);
		gtk_box_pack_end(GTK_BOX(side), cb, FALSE, FALSE, 0);
	}
	gtk_widget_show_all(side);

	/* Table <-> viewer: rows follow the viewer and drive it */
	{
		GtkWidget *r0[] = { fw->arx, fw->ary, fw->arop, fw->arsc, fw->arrs, NULL };
		GtkWidget *r3[] = { fw->aex, fw->aey, fw->arend, fw->arzm, fw->arrt, NULL };
		GtkCssProvider *prov = gtk_css_provider_new();
		int i, j;

		for (i = 0; r0[i]; i++) row_hook(r0[i], 0);
		for (i = 0; r3[i]; i++) row_hook(r3[i], 3);
		for (i = 0; i < 2; i++)
		{
			GtkWidget *rp[] = { fw->wpimg[i], fw->wpx[i], fw->wpy[i], fw->wpop[i],
				fw->wpsc[i], fw->wprt[i], NULL };

			for (j = 0; rp[j]; j++) row_hook(rp[j], 1 + i);
			fw->rowlab[1 + i] = fw->wpchk[i];
		}
		gtk_css_provider_load_from_data(prov,
			".cp-row { background-color: rgba(61,139,230,0.35); border-radius: 3px; }",
			-1, NULL);
		gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
			GTK_STYLE_PROVIDER(prov), GTK_STYLE_PROVIDER_PRIORITY_USER);
		g_object_unref(prov);
	}

}

/* Pack a widget of the viewer, the strip or the panels into a V-code box */
static void fw_pack(void **slot, GtkWidget *w)
{
	gtk_box_pack_start(GTK_BOX(*slot), w, FALSE, FALSE, 0);
	gtk_widget_show_all(w);
}

/* The floating window: just a frame for the content */
typedef struct {
	void **boxS, **res;
} fh_dd;

#define WBbase fh_dd
static void *fh_code[] = {
	WINDOW(N_("Animation")),
	WXYWH(NULL, 500, 0), WPWHEREVER,
	REF(boxS), VBOXr, WDONE,
	WEND
};
#undef WBbase

static void fw_dock_icon(void)
{
	GtkWidget *img = gtk_image_new_from_icon_name(fw->docked ?
		"window-new" : "go-last", GTK_ICON_SIZE_BUTTON);

	gtk_button_set_label(GTK_BUTTON(fw->dockbtn), "");
	gtk_button_set_image(GTK_BUTTON(fw->dockbtn), img);
	gtk_button_set_always_show_image(GTK_BUTTON(fw->dockbtn), TRUE);
	gtk_widget_set_tooltip_text(fw->dockbtn, fw->docked ?
		__("Put the animation editor in a window of its own") :
		__("Dock the animation editor in the main window, next to the image"));
}

/* Put the content into its host: the dock of the main window, or a window of
 * its own. The content moves, nothing is rebuilt */
static void fw_attach(int docked)
{
	GtkWidget *c = fw->content, *par = gtk_widget_get_parent(c);

	g_object_ref(c);
	if (par) gtk_container_remove(GTK_CONTAINER(par), c);
	if (fw->host)
	{
		run_destroy(fw->host);
		fw->host = NULL;
	}
	if (fw->docked) dock_anim_release();
	fw->docked = docked;
	gtk_widget_show(c);
	if (docked)
	{
		int w = 0;

		gtk_widget_get_preferred_width(c, &w, NULL);
		dock_anim_attach(c, w + 40);
		fw->win = gtk_widget_get_toplevel(c);
	}
	else
	{
		fh_dd t0;

		memset(&t0, 0, sizeof(t0));
		fw->host = run_create(fh_code, &t0, sizeof(t0));
		gtk_box_pack_start(GTK_BOX(*((fh_dd *)GET_DDATA(fw->host))->boxS), c,
			TRUE, TRUE, 0);
		fw->win = GET_REAL_WINDOW(fw->host);
		g_signal_connect(fw->win, "key-press-event", G_CALLBACK(win_key), NULL);
		g_signal_connect(fw->win, "configure-event", G_CALLBACK(win_config), NULL);
		g_signal_connect(fw->win, "delete-event", G_CALLBACK(win_delete), NULL);
		cmd_showhide(GET_WINDOW(fw->host), TRUE);
	}
	g_object_unref(c);
	if (fw->dockbtn) fw_dock_icon();
}

static void dock_clicked(FEV)
{
	if (fw->busy) return;
	size_settled = FALSE;
	if (size_tmo) g_source_remove(size_tmo);
	size_tmo = 0;
	fw_attach(!fw->docked);
	inifile_set_gboolean("animDocked", fw->docked);
	if (!fw->docked)
	{
		gtk_window_resize(GTK_WINDOW(fw->win), 1, 1);
		size_tmo = threads_timeout_add(300, win_apply_size, NULL);
	}
}

/* Space, when the editor is docked: plays and stops it instead of panning the
 * image (the main window gives the key to this) */
int frames_space_key(GtkWidget *focus)
{
	if (!fw || !fw->docked || fw->busy || !focus ||
		!gtk_widget_is_ancestor(focus, fw->content)) return (FALSE);
	if (layers_total >= 1) play_clicked(NULL, NULL, 0, NULL);
	return (TRUE);
}

void pressed_frames_window(void)
{
	fw_dd d0, *dt;
	GtkWidget *eb, *th;

	view_hide();	// The split view shows nothing useful beside the animation editor

	if (fw)
	{
		if (fw->docked) dock_anim_attach(fw->content, 0);	/* Dock shown again */
		gtk_window_present(GTK_WINDOW(fw->win));
		return;
	}
	if (layers_total < 1)
	{
		msg_box(__("You need at least 2 layers to build an animation"));
		return;
	}

	strip_reset_picks();
	stay_default_total();
	fw = calloc(1, sizeof(fwin_data));
	if (!fw) return;
	/* The window opens on the layer selected in the layers window */
	fw->sel = (layer_selected > 0) && (layer_selected <= layers_total) ? layer_selected : 1;
	sp_ini = NULL;
	sp_ctl = NULL;
	ini_capture();
	frm_init_css();
	fw->loop = TRUE;

	memset(&d0, 0, sizeof(d0));
	d0.loop = TRUE;
	d0.bg = frames_fixbg;
	d0.total = 1;
	d0.delay = FRAME_DELAY_MIN;
	d0.alld = FRAME_DELAY_DEF;
	fmt_sel = 0;
	fmt_load();
	fw->dd = run_create(fw_code, &d0, sizeof(d0));
	dt = GET_DDATA(fw->dd);
	fw->content = GET_REAL_WINDOW(fw->dd);
	fw->dockbtn = *dt->dockS;

	/* The widgets the rest of the code works on */
	fw->play = *dt->playS;
	fw->audiobtn = *dt->audioS;
	fw->rngbtn = *dt->rngS;
	fw->solochk = *dt->soloS;
	fw->ghostchk = *dt->ghostS;
	fw->loopchk = *dt->loopS;
	fw->fmtcmb = *dt->fmtS;
	fw->fmtadd = *dt->fmtaddS;
	fw->fmtdel = *dt->fmtdelS;
	fw->strst = *dt->strstS;
	fw->stw[0] = *dt->stw0S;
	fw->stw[1] = *dt->stw1S;
	fw->stw2 = *dt->stw2S;
	fw->ardurt = *dt->ardurtS;
	fw->artotal = *dt->artotalS;
	fw->ardelay = *dt->ardelayS;
	fw->optw[0] = *dt->allbtnS;
	fw->optw[1] = *dt->alldS;
	fw->optw[2] = *dt->alllblS;
	fw->optw[3] = *dt->rstS;
	fw->alld = *dt->alldS;
	fw->bgchk = *dt->bgS;
	strip_box = NULL;
	fw->trbox = *dt->trboxS;
	fw->trease = *dt->treaseS;
	fw->trlab = *dt->trlabS;
	fw->trmode = *dt->trmodeS;
	fw->trn = *dt->trnS;
	fw->trall = *dt->trallS;
	fw->status = *dt->statusS;

	/* Preview: exactly the size of the (scaled) picture, no spare room */
	fw->image = gtk_image_new();
	gtk_widget_set_halign(fw->image, GTK_ALIGN_CENTER);
	gtk_widget_set_valign(fw->image, GTK_ALIGN_START);
	eb = gtk_event_box_new();
	gtk_event_box_set_visible_window(GTK_EVENT_BOX(eb), FALSE);
	gtk_widget_set_halign(eb, GTK_ALIGN_CENTER);
	gtk_widget_set_valign(eb, GTK_ALIGN_START);
	gtk_widget_add_events(eb, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
		GDK_POINTER_MOTION_MASK);
	g_signal_connect(eb, "button-press-event", G_CALLBACK(view_press), NULL);
	g_signal_connect(eb, "motion-notify-event", G_CALLBACK(view_motion), NULL);
	g_signal_connect(eb, "button-release-event", G_CALLBACK(view_release), NULL);
	gtk_widget_set_tooltip_text(eb,
		__("With \"Selected layer only\" ticked, drag the layer here when the image shown is a row of the table (start, points, arrival)"));
	gtk_container_add(GTK_CONTAINER(eb), fw->image);
	fw_pack(dt->prevS, eb);

	/* Transport */
	gtk_widget_set_halign(*dt->ctlS, GTK_ALIGN_CENTER);
	set_play_icon();
	gtk_box_set_child_packing(GTK_BOX(*dt->ctlS), fw->rngbtn, FALSE, FALSE, 8,
		GTK_PACK_START);
	gtk_box_set_child_packing(GTK_BOX(*dt->ctlS), fw->loopchk, FALSE, FALSE, 8,
		GTK_PACK_START);
	cmd_set(FWD->loopS, TRUE);

	/* The summary line sits in the title of the "Animation" frame */
	fw->animlab = gtk_label_new(__("Animation"));
	fw->info = gtk_label_new("");
	gtk_label_set_ellipsize(GTK_LABEL(fw->info), PANGO_ELLIPSIZE_END);
	gtk_label_set_width_chars(GTK_LABEL(fw->info), 12);
	gtk_widget_set_halign(fw->info, GTK_ALIGN_START);
	th = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	gtk_box_pack_start(GTK_BOX(th), fw->animlab, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(th), fw->info, TRUE, TRUE, 0);
	gtk_widget_show_all(th);
	gtk_frame_set_label_widget(GTK_FRAME(*dt->frameS), th);

	/* Spins as before: width and steps */
	fw_spin_width(dt->artotalS, 1, STAY_MAX_IMAGES);
	fw_spin_width(dt->ardurtS, 10, 7200000);
	fw_spin_width(dt->ardelayS, FRAME_DELAY_MIN, FRAME_DELAY_MAX);
	fw_spin_width(dt->alldS, FRAME_DELAY_MIN, FRAME_DELAY_MAX);
	gtk_spin_button_set_increments(GTK_SPIN_BUTTON(fw->ardelay), 10, 100);
	gtk_spin_button_set_increments(GTK_SPIN_BUTTON(fw->alld), 10, 100);
	/* "One layer per image": these four go to the right */
	{
		GtkWidget *ob = *dt->optS, *ew[4] = { *dt->rstS, *dt->allbtnS, *dt->alldS, *dt->alllblS };
		int i;

		for (i = 0; i < 4; i++)
			gtk_box_set_child_packing(GTK_BOX(ob), ew[i], FALSE, FALSE, 0, GTK_PACK_END);
	}
	/* The formats: the built-in ones and the user's own */
	fmt_fill(0);

	/* The bottom row: the state takes the space, the buttons keep theirs */
	gtk_widget_set_halign(fw->status, GTK_ALIGN_START);
	gtk_box_set_child_packing(GTK_BOX(*dt->botS), fw->status, TRUE, TRUE, 0, GTK_PACK_START);

	/* Strip of frames */
	strip_create(dt->stripS, &fw_strip_ops);
	/* The "One layer per image" panel is in the tape: the widgets are
	 * reached through fw, as before */
	fw->spbox = *dt->spfS;
	fw->splab = gtk_frame_get_label_widget(GTK_FRAME(fw->spbox));
	sp_ctl = *dt->spctlS;
	fw->spx = *dt->spxS;
	fw->spy = *dt->spyS;
	fw->spo = *dt->spoS;
	fw->spz = *dt->spzS;
	fw_spin_width(dt->spxS, -30000, 30000);
	fw_spin_width(dt->spyS, -30000, 30000);
	fw_spin_width(dt->spoS, 1, 100);
	fw_spin_width(dt->spzS, 10, 400);
	fw_pack(dt->spimoS, fw_image(xpm_opac_xpm));
	gtk_widget_set_margin_start(*dt->spimoS, 12);
	fw_pack(dt->spimzS, fw_image(fw_xpm_zoom));
	gtk_widget_set_margin_start(*dt->spimzS, 12);
	fw->arbox = *dt->arfS;
	fw->arlab = gtk_frame_get_label_widget(GTK_FRAME(fw->arbox));
	fw->arstart = *dt->arstS;
	fw->ardur = *dt->ardurS;
	fw->arld = *dt->arldS;
	fw->ardurms = *dt->ardmsS;
	fw->argone = *dt->argoneS;
	fw_spin_width(dt->arstS, 1, STAY_MAX_IMAGES);
	fw_spin_width(dt->ardurS, 0, STAY_MAX_IMAGES);
	gtk_entry_set_width_chars(GTK_ENTRY(fw->arld), 4);
	gtk_entry_set_width_chars(GTK_ENTRY(fw->ardurms), 5);
	fw_spin_width(dt->argoneS, 0, STAY_MAX_IMAGES);
	gtk_spin_button_set_increments(GTK_SPIN_BUTTON(fw->arld), 10, 100);
	gtk_spin_button_set_increments(GTK_SPIN_BUTTON(fw->ardurms), 100, 1000);
	gtk_widget_set_margin_start(*dt->arlb1S, 8);
	gtk_widget_set_margin_start(*dt->arlb2S, 8);
	gtk_widget_set_margin_start(*dt->arlb3S, 6);
	gtk_widget_set_margin_start(*dt->arlb4S, 12);
	setup_cgrid(dt);

	/* The settings sit in the middle under the strip, not against the left
	 * edge: each row is centred (separators keep the full width) */
	{
		GtkWidget *rows[3] = { *dt->optS, *dt->trboxS, *dt->spctlS };
		GtkWidget *arc = gtk_bin_get_child(GTK_BIN(*dt->arfS));
		GList *l, *ch;
		int i;

		for (i = 0; i < 3; i++) gtk_widget_set_halign(rows[i], GTK_ALIGN_CENTER);
		ch = gtk_container_get_children(GTK_CONTAINER(arc));
		for (l = ch; l; l = l->next)
			if (!GTK_IS_SEPARATOR(l->data))
				gtk_widget_set_halign(GTK_WIDGET(l->data), GTK_ALIGN_CENTER);
		g_list_free(ch);
	}

	/* Floating first (sized for every widget of both modes, shown for a
	 * moment); the dock takes it afterwards, once the mode in use has made
	 * the content as narrow as it gets */
	fw_attach(FALSE);
	build_strip();
	if (!fw->buf)
	{
		fw_close();
		return;
	}
	apply_mode_ui();
	if (inifile_get_gboolean("animDocked", FALSE)) fw_attach(TRUE);
	else
	{
		/* Back to what the mode in use needs (a saved size is applied
		 * afterwards) */
		gtk_window_resize(GTK_WINDOW(fw->win), 1, 1);
		size_settled = FALSE;
		size_tmo = threads_timeout_add(300, win_apply_size, NULL);
	}
	show_frame((frames_mode == FRAMES_STAY) && (fw->sel > 0) && sel_layer() ? stay_start(fw->sel) : 1);
}

/// MODE CHANGE

static void mode_store(int m)
{
	mode_save *sv = msv + m;
	int i;

	sv->n = layers_total + 1;
	for (i = 0; i <= layers_total; i++)
	{
		layer_node *t = layer_table + i;

		sv->x[i] = t->x; sv->y[i] = t->y; sv->op[i] = t->opacity; sv->zm[i] = t->ar_zm;
	}
	sv->valid = TRUE;
}

/* Put a layer's resting values back, updating the layers window */
static void layer_put_rest(int i, int x, int y, int op, int zm)
{
	layer_node *t = layer_table + i;

	if ((x != t->x) || (y != t->y)) move_layer_relative(i, x - t->x, y - t->y);
	if (op != t->opacity) layer_set_opacity(i, op);
	t->ar_zm = zm;
}

/* Neutral values: opacity 100, zoom 100, centred on layer 0 */
static void layer_put_neutral(int i)
{
	int x = layer_table[0].x + live_image(0)->width / 2 - live_image(i)->width / 2;
	int y = layer_table[0].y + live_image(0)->height / 2 - live_image(i)->height / 2;

	layer_put_rest(i, x, y, 100, 0);
}

static void mode_switch(int m)
{
	int i;

	if (m == frames_mode) return;
	fmt_free();
	if (mode_known)
	{
		mode_store(frames_mode);
		for (i = 1; i <= layers_total; i++)
		{
			if (msv[m].valid && (msv[m].n == layers_total + 1))
				layer_put_rest(i, msv[m].x[i], msv[m].y[i], msv[m].op[i], msv[m].zm[i]);
			else layer_put_neutral(i);
		}
		layers_changed = 1;
	}
	frames_mode = m;
}

/* Entry of the menu for one mode, FRAMES_STAY or FRAMES_SLIDE */
void pressed_frames_mode(int m)
{
	if (!ANIM_SLIDE_ENABLED) m = FRAMES_STAY;
	if (layers_total < 1)
	{
		msg_box(__("You need at least 2 layers to build an animation"));
		return;
	}
	if (fw && fw->busy) return;
	if (m != frames_mode)
	{
		if (fw) play_stop();
		mode_switch(m);
		stay_default_total();
		memset(msel, 0, sizeof(msel));
		if (fw)
		{
			fw->sel = layer_selected > 0 ? layer_selected : 1;
			build_strip();	/* The frames are not the same layers */
			apply_mode_ui();
			fw->cur = 1;
			restart_view();
		}
	}
	mode_known = TRUE;
	pressed_frames_window();
}

///	FILE HANDLING

void frames_write_file(FILE *fp)
{
	int i, j;

	if (layers_total < 1) return;
	fprintf(fp, "%s\n%i\n%i\n%i\n%i\n%i\n%i\n", FRMDATA_HEADER, FRMDATA_VERSION,
		frames_bg ? 1 : 0, layers_total + 1, frames_mode, frames_cn, frames_cdelay);
	for (i = 0; i <= layers_total; i++)
	{
		layer_node *t = layer_table + i;

		fprintf(fp, "%i\n%i\n%i\n%i\n", t->delay, t->tr_n, t->tr_mode, t->tr_ease);
		fprintf(fp, "%i\n%i\n%i\n%i\n%i\n%i\n%i\n", t->ar_start, t->ar_dur,
			t->ar_pose, t->ar_x, t->ar_y, t->ar_op, t->ar_ease);
		for (j = 0; j < 2; j++)
			fprintf(fp, "%i\n%i\n%i\n%i\n%i\n", t->wp[j][WP_ON], t->wp[j][WP_T],
				t->wp[j][WP_X], t->wp[j][WP_Y], t->wp[j][WP_O]);
		fprintf(fp, "%i\n%i\n%i\n%i\n", t->ar_sc, t->ar_zm, t->wp[0][WP_S],
			t->wp[1][WP_S]);
		fprintf(fp, "%i\n%i\n", t->ar_delay, t->ar_end);
		fprintf(fp, "%i\n%i\n%i\n%i\n%i\n", t->ar_rsset, t->ar_rs, t->ar_rt,
			t->wp[0][WP_R], t->wp[1][WP_R]);
	}
	/* Values put aside for the mode which is not in use */
	for (j = 0; j < 2; j++)
	{
		mode_save *sv = msv + j;
		int ok = (j != frames_mode) && sv->valid && (sv->n == layers_total + 1);

		fprintf(fp, "%i\n", ok);
		for (i = 0; ok && (i < sv->n); i++)
			fprintf(fp, "%i\n%i\n%i\n%i\n", sv->x[i], sv->y[i], sv->op[i], sv->zm[i]);
	}
	fprintf(fp, "%i\n", frames_fixbg ? 1 : 0);
}

/* Older files have no such block: the position is restored in that case */
void frames_read_file(FILE *fp)
{
	char tin[300];
	long pos = ftell(fp);
	int i, j, ver, bg, n, d, mode = 0, cn = 0, cd = STAY_DELAY_DEF;

	frames_defaults();
	if (!fgets(tin, 200, fp)) goto rewind;
	string_chop(tin);
	if (strcmp(tin, FRMDATA_HEADER)) goto rewind;

	ver = read_file_num(fp, tin);
	if ((ver < 1) || (ver > FRMDATA_VERSION)) goto rewind;
	bg = read_file_num(fp, tin);
	n = read_file_num(fp, tin);
	if ((bg < 0) || (n < 0) || (n > MAX_LAYERS + 1)) goto rewind;
	if (ver >= 3)
	{
		mode = read_file_num(fp, tin);
		cn = read_file_num(fp, tin);
		cd = read_file_num(fp, tin);
	}
	frames_bg = TRUE; /* Layer 0 is always there: the old setting is ignored */
	frames_mode = (mode == FRAMES_STAY) || !ANIM_SLIDE_ENABLED ? FRAMES_STAY : FRAMES_SLIDE;
	frames_cn_set((cn < 0) || (cn > STAY_MAX_IMAGES) ? 0 : cn, "frames_read_file");
	frames_cdelay = (cd < FRAME_DELAY_MIN) || (cd > FRAME_DELAY_MAX) ?
		STAY_DELAY_DEF : cd;
	for (i = 0; i < n; i++)
	{
		int tn = 0, tm = 0, te = 0;
		int as = 0, ad = 0, ap = 0, ax = 0, ay = 0, ao = 0, ae = 0;
		int w[2][5] = {{0}}, sc = 0, zm = 0, ws[2] = { 0, 0 }, ld = 0, le = 0;
		int rsset = 0, rs = 0, rt = 0, wr[2] = { 0, 0 };

		d = read_file_num(fp, tin);
		if (ver >= 2)
		{
			tn = read_file_num(fp, tin);
			tm = read_file_num(fp, tin);
			te = read_file_num(fp, tin);
		}
		if (ver >= 3)
		{
			as = read_file_num(fp, tin);
			ad = read_file_num(fp, tin);
			ap = read_file_num(fp, tin);
			ax = read_file_num(fp, tin);
			ay = read_file_num(fp, tin);
			ao = read_file_num(fp, tin);
			ae = read_file_num(fp, tin);
		}
		if (ver >= 4)
			for (j = 0; j < 2; j++)
			{
				int q;

				for (q = 0; q < 5; q++) w[j][q] = read_file_num(fp, tin);
			}
		if (ver >= 5)
		{
			sc = read_file_num(fp, tin);
			zm = read_file_num(fp, tin);
			ws[0] = read_file_num(fp, tin);
			ws[1] = read_file_num(fp, tin);
		}
		if (ver >= 8) ld = read_file_num(fp, tin);
		if (ver >= 9) le = read_file_num(fp, tin);
		if (ver >= 10)
		{
			rsset = read_file_num(fp, tin);
			rs = read_file_num(fp, tin);
			rt = read_file_num(fp, tin);
			wr[0] = read_file_num(fp, tin);
			wr[1] = read_file_num(fp, tin);
		}
		if (i > layers_total) continue;
		layer_table[i].ar_end = (le < 0) || (le > STAY_MAX_IMAGES) ? 0 : le;
		layer_table[i].ar_delay = (ld < FRAME_DELAY_MIN) || (ld > FRAME_DELAY_MAX) ? 0 : ld;
		layer_table[i].delay = d < FRAME_DELAY_MIN ? 0 :
			d > FRAME_DELAY_MAX ? FRAME_DELAY_MAX : d;
		layer_table[i].tr_n = tn < 0 ? 0 : tn > TR_MAX ? TR_MAX : tn;
		layer_table[i].tr_mode = (tm < 0) || (tm > (TR_FADE | TR_MOVE)) ? 0 : tm;
		layer_table[i].tr_ease = te == 1;
		layer_table[i].ar_start = (as < 0) || (as > STAY_MAX_IMAGES) ? 0 : as;
		layer_table[i].ar_dur = (ad < 0) || (ad > STAY_MAX_IMAGES) ? 0 : ad;
		layer_table[i].ar_pose = ap == 1;
		layer_table[i].ar_x = ax < -30000 ? -30000 : ax > 30000 ? 30000 : ax;
		layer_table[i].ar_y = ay < -30000 ? -30000 : ay > 30000 ? 30000 : ay;
		layer_table[i].ar_op = (ao < 0) || (ao > 101) ? 0 : ao;
		layer_table[i].ar_ease = ae == 1;
		layer_table[i].ar_sc = (sc < 10) || (sc > 400) ? 0 : sc;
		layer_table[i].ar_zm = (zm < 10) || (zm > 400) ? 0 : zm;
		layer_table[i].ar_rsset = rsset == 1;
		layer_table[i].ar_rs = rs < -3600 ? -3600 : rs > 3600 ? 3600 : rs;
		layer_table[i].ar_rt = rt < -3600 ? -3600 : rt > 3600 ? 3600 : rt;
		for (j = 0; j < 2; j++)
		{
			int *p = layer_table[i].wp[j];

			p[WP_ON] = (w[j][WP_ON] == 1) || (w[j][WP_ON] == 2) ? w[j][WP_ON] : 0;
			p[WP_T] = w[j][WP_T] < 1 ? 1 : w[j][WP_T] > 999 ? 999 : w[j][WP_T];
			p[WP_X] = w[j][WP_X] < -30000 ? -30000 : w[j][WP_X] > 30000 ? 30000 : w[j][WP_X];
			p[WP_Y] = w[j][WP_Y] < -30000 ? -30000 : w[j][WP_Y] > 30000 ? 30000 : w[j][WP_Y];
			p[WP_O] = w[j][WP_O] < 0 ? 0 : w[j][WP_O] > 100 ? 100 : w[j][WP_O];
			p[WP_S] = (ws[j] < 10) || (ws[j] > 400) ? 100 : ws[j];
			p[WP_R] = wr[j] < -3600 ? -3600 : wr[j] > 3600 ? 3600 : wr[j];
		}
	}
	if (ver >= 6)
		for (j = 0; j < 2; j++)
		{
			int ok = read_file_num(fp, tin), q;
			mode_save tmp;

			memset(&tmp, 0, sizeof(tmp));
			for (q = 0; ok && (q < n); q++)
			{
				tmp.x[q] = read_file_num(fp, tin);
				tmp.y[q] = read_file_num(fp, tin);
				tmp.op[q] = read_file_num(fp, tin);
				tmp.zm[q] = read_file_num(fp, tin);
			}
			tmp.n = n;
			tmp.valid = ok && (n == layers_total + 1);
			if (j != frames_mode) msv[j] = tmp;
		}
	if (ver >= 7) frames_fixbg = read_file_num(fp, tin) == 1;
	mode_known = TRUE;
	for (i = 1; i <= layers_total; i++) fit_layer(layer_table + i, i);
	return;
rewind:
	fseek(fp, pos, SEEK_SET);
}


///	VIDEO IMPORT (MP4, WebM ...) THROUGH ffmpeg

/* A video becomes layers: each image is a layer, so
 * at most VID_MAX_LAYERS images are kept. When the excerpt has more, one
 * image out of "step" is taken and the delay of each layer is made longer so
 * that the animation keeps its duration. ffmpeg writes the chosen images as a
 * temporary APNG, which is then loaded like any animated file */
#define VID_MAX_LAYERS (MAX_LAYERS - 1)	/* Safety margin of one */

/* Memory given to the layers of an imported video: the preference "Video
 * import memory" (MB). The width of the images and their number adjust each
 * other to stay under it */
#define VID_MIN_W 16

int video_file_name(const char *fname)
{
	static const char *ext[] = { ".mp4", ".m4v", ".webm", ".mkv", ".mov", ".avi", NULL };
	char *low = g_ascii_strdown(fname, -1);
	int i, res = FALSE;

	for (i = 0; ext[i]; i++)
		if (g_str_has_suffix(low, ext[i])) res = TRUE;
	g_free(low);
	return (res);
}

int vid_bg_pref;	/* Preference: extra layer at the import of a video */

typedef struct {
	char *head, *note;	/* Texts of the dialog */
	int st, en, wd, sp;	/* Start and end (s x 100), width, step */
	void **stS, **enS, **wdS, **spS, **infoS, **memS, **ok, **res;
	double fps, dur, lim;	/* lim: memory the import may use, bytes */
	int w, h, lock;
	int bg;			/* Extra layer: 0 none, 1 layer 0, 2 on top */
} vid_dlg;

/* Memory taken by the layers: 3 bytes per pixel. ew and eh get the size of
 * the images */
static double vid_mem(vid_dlg *v, int kept, int wmax, int *ew, int *eh)
{
	int w = (wmax > 0) && (wmax < v->w) ? wmax : v->w;
	int h = (int)floor((double)v->h * w / v->w + 0.5);

	if (h < 1) h = 1;
	if (ew) *ew = w;
	if (eh) *eh = h;
	return ((double)w * h * 3.0 * kept);
}

static char *vid_size_txt(double bytes)
{
	if (bytes >= 1073741824.0) return (g_strdup_printf(__("%.1f GB"), bytes / 1073741824.0));
	return (g_strdup_printf(__("%i MB"), (int)(bytes / 1048576.0 + 0.5)));
}

/* Values of ffprobe's "key=value" lines */
static int vid_probe(const char *fname, vid_dlg *v)
{
	char *ffp = g_find_program_in_path("ffprobe"), *out = NULL, *p;
	char *argv[] = { ffp, "-v", "error", "-select_streams", "v:0", "-show_entries",
		"stream=width,height,avg_frame_rate,r_frame_rate,duration:format=duration",
		"-of", "default=noprint_wrappers=1", (char *)fname, NULL };
	double sd = 0, fd = 0, num, den;
	int ok = FALSE;

	v->w = v->h = 0;
	v->fps = 0;
	if (!ffp) return (FALSE);
	if (g_spawn_sync(NULL, argv, NULL, 0, NULL, NULL, &out, NULL, NULL, NULL) && out)
	{
		char **ln = g_strsplit(out, "\n", -1);
		int i;

		for (i = 0; ln[i]; i++)
		{
			p = ln[i];
			if (!strncmp(p, "width=", 6)) v->w = atoi(p + 6);
			else if (!strncmp(p, "height=", 7)) v->h = atoi(p + 7);
			else if (!strncmp(p, "avg_frame_rate=", 15) || !strncmp(p, "r_frame_rate=", 13))
			{
				p = strchr(p, '=') + 1;
				num = g_ascii_strtod(p, &p);
				den = *p == '/' ? g_ascii_strtod(p + 1, NULL) : 1;
				if ((num > 0) && (den > 0) && (v->fps <= 0)) v->fps = num / den;
			}
			else if (!strncmp(p, "duration=", 9))
			{
				double d = g_ascii_strtod(p + 9, NULL);

				if (d > 0) { if (sd <= 0) sd = d; else fd = d; }
			}
		}
		g_strfreev(ln);
	}
	g_free(out);
	g_free(ffp);
	v->dur = sd > 0 ? sd : fd;
	if ((v->dur <= 0) && (fd > 0)) v->dur = fd;
	ok = (v->w > 0) && (v->h > 0) && (v->fps > 0) && (v->dur > 0);
	return (ok);
}

/* Step needed for the excerpt, and the number of images then kept */
static int vid_step(vid_dlg *v, int *kept, double *len)
{
	double a = v->st / 100.0, b = v->en / 100.0;
	int n, step;

	*len = b > a ? b - a : 0;
	n = (int)floor(*len * v->fps + 0.5);
	if (n < 1) n = *len > 0 ? 1 : 0;
	step = n > 0 ? (n + VID_MAX_LAYERS - 1) / VID_MAX_LAYERS : 1;
	if (step < 1) step = 1;
	if (v->sp > step) step = v->sp;
	*kept = n > 0 ? (n + step - 1) / step : 0;
	if (*kept > VID_MAX_LAYERS) *kept = VID_MAX_LAYERS;
	return (step);
}

/* Widest width (multiple of 10, at least VID_MIN_W) that keeps "kept" images
 * under the memory limit */
static int vid_fit_width(vid_dlg *v, int kept)
{
	double px = v->lim / (3.0 * kept), ww;
	int w;

	ww = sqrt(px * v->w / v->h);
	w = (int)floor(ww / 10.0) * 10;
	if (w > v->w) w = v->w;
	while ((w > VID_MIN_W) && (vid_mem(v, kept, w, NULL, NULL) > v->lim)) w -= 10;
	if (w < VID_MIN_W) w = VID_MIN_W;
	return (w);
}

/* Smallest step, from "step" up, for which the images fit under the limit at
 * the width wmax */
static int vid_fit_step(vid_dlg *v, int n, int step, int wmax)
{
	while ((step < n) && (vid_mem(v, (n + step - 1) / step, wmax, NULL, NULL) > v->lim))
		step++;
	return (step);
}

/* Any change of the dialog comes here. The memory is limited: when the width
 * is what changed, the number of images adapts; otherwise (and when the
 * dialog opens) it is the width that adapts, so that the animation stays as
 * smooth as possible */
static void vid_update(vid_dlg *v, void **where)
{
	char *t;
	double a, b, len;
	int kept, step, n, wmax, mn, vv[3];

	if (v->lock) return;
	v->lock++;
	if (where)
	{
		cmd_read(v->stS, v);
		cmd_read(v->enS, v);
		cmd_read(v->wdS, v);
		cmd_read(v->spS, v);
	}
	/* The excerpt stays inside the video */
	if (v->st < 0) cmd_set(v->stS, v->st = 0);
	if (v->st > rint(v->dur * 100)) cmd_set(v->stS, v->st = (int)rint(v->dur * 100));
	if (v->en > rint(v->dur * 100)) cmd_set(v->enS, v->en = (int)rint(v->dur * 100));
	if (v->en < 0) cmd_set(v->enS, v->en = 0);
	/* The step can't be lower than what the layers allow */
	a = v->st / 100.0;
	b = v->en / 100.0;
	n = (int)floor((b > a ? b - a : 0) * v->fps + 0.5);
	if ((n < 1) && (b > a)) n = 1;
	mn = n > 0 ? (n + VID_MAX_LAYERS - 1) / VID_MAX_LAYERS : 1;
	if (mn < 1) mn = 1;
	vv[0] = v->sp < mn ? mn : v->sp;
	vv[1] = mn;
	vv[2] = n > 1000 ? n : 1000;
	cmd_setv(v->spS, vv, SPIN_ALL);
	v->sp = vv[0];
	step = vid_step(v, &kept, &len);
	wmax = v->wd <= 0 ? v->w : v->wd;
	if ((kept > 0) && (vid_mem(v, kept, wmax, NULL, NULL) > v->lim))
	{
		if (where && (origin_slot(where) == v->wdS))
		{
			step = vid_fit_step(v, n, step, wmax);
			cmd_set(v->spS, v->sp = step);
		}
		else
		{
			wmax = vid_fit_width(v, kept);
			cmd_set(v->wdS, v->wd = wmax);
		}
		/* Not enough with the smallest width: fewer images too */
		if (vid_mem(v, kept, wmax, NULL, NULL) > v->lim)
		{
			step = vid_fit_step(v, n, step, wmax);
			cmd_set(v->spS, v->sp = step);
		}
		step = vid_step(v, &kept, &len);
	}
	n = (int)floor(len * v->fps + 0.5);
	if (kept > 0)
		t = g_strdup_printf(_("Excerpt: %.2f s at %.2f images/s = %i images. One image out of %i is kept: %i layers, delay %i ms per layer"),
			len, v->fps, n, step, kept, (int)floor(step * 1000.0 / v->fps + 0.5));
	else t = g_strdup(_("The end must be after the start"));
	cmd_setv(v->infoS, t, LABEL_VALUE);
	g_free(t);
	if (kept > 0)
	{
		int ew, eh;
		double est = vid_mem(v, kept, v->wd, &ew, &eh);
		char *sz = vid_size_txt(est), *lm = vid_size_txt(v->lim), *m;

		m = g_strdup_printf(_("Memory: about %s out of %s (%i layers of %i x %i px)"),
			sz, lm, kept, ew, eh);
		cmd_setv(v->memS, m, LABEL_VALUE);
		g_free(m);
		g_free(sz);
		g_free(lm);
	}
	else cmd_setv(v->memS, "", LABEL_VALUE);
	cmd_sensitive(v->ok, kept > 0);
	v->lock--;
}

static void vid_changed(vid_dlg *v, void **wdata, int what, void **where)
{
	vid_update(v, where);
}

/* A wrapping label whose text is set later (cmd_setv): like WLABELp, but
 * with a slot of its own */
#define VID_WLABELr WBrh_x(WLABEL, 2), (" "), WBppa(0, 0, 5)
static char *vid_bg_txt[] = { N_("None"), N_("At position 0 (under the images)"),
	N_("On top (last position)") };

#define WBbase vid_dlg
static void *vid_code[] = {
	WINDOWm(N_("Open a video")),
	WLABELp(head),
	TABLE(4, 3),
	TLLABEL(N_("Start (s)"), 0, 0),
	REF(stS), TLFSPIN(st, 0, 36000000, 1, 0), EVENT(CHANGE, vid_changed),
	TLLABEL(N_("End (s)"), 2, 0),
	REF(enS), TLFSPIN(en, 0, 36000000, 3, 0), EVENT(CHANGE, vid_changed),
	TLLABEL(N_("Maximum width (0 = original)"), 0, 1),
	REF(wdS), TLSPIN(wd, 0, 16384, 1, 1), EVENT(CHANGE, vid_changed),
	TLLABEL(N_("One image out of"), 2, 1),
	REF(spS), TLSPIN(sp, 1, 100000, 3, 1), EVENT(CHANGE, vid_changed), TRIGGER,
	TLLABEL(N_("Extra empty layer"), 0, 2),
	TLOPTle(vid_bg_txt, 3, bg, vid_changed, 1, 2, 3),
	WDONE,
	REF(infoS), VID_WLABELr,
	REF(memS), VID_WLABELr,
	WLABELp(note),
	HSEP,
	EQBOXB,
	CANCELBTN(N_("Cancel"), dialog_event),
	REF(ok), OKBTN(N_("OK"), dialog_event),
	WDONE,
	WDIALOG(res)
};
#undef WBbase

/* Dialog and extraction. Returns the name of a temporary APNG (to remove with
 * video_import_cleanup) or NULL if cancelled or failed */
char *video_import(const char *fname)
{
	vid_dlg v;
	char *ff, *ffp, *tmpdir, *tmpf = NULL, *base, *bn = NULL, *res = NULL;
	char tdir[] = "/tmp/mtpvid-XXXXXX", errtxt[600] = "";
	int step, kept, wmax, ok = FALSE;
	double len, start;

	memset(&v, 0, sizeof(v));
	ff = g_find_program_in_path("ffmpeg");
	ffp = g_find_program_in_path("ffprobe");
	if (!ff || !ffp)
	{
		alert_box(_("Error"), __("ffmpeg and ffprobe are needed to open a video"), NULL);
		goto end;
	}
	g_free(ffp);
	ffp = NULL;
	if (!vid_probe(fname, &v))
	{
		alert_box(_("Error"), __("Cannot read this video"), NULL);
		goto end;
	}

	bn = g_path_get_basename(fname);
	if (vid_mem_mb < 32) vid_mem_mb = 32;
	v.lim = vid_mem_mb * 1048576.0;
	v.head = g_strdup_printf(_("%s  -  %i x %i, %.2f images/s, %.2f s"),
		bn, v.w, v.h, v.fps, v.dur);
	v.note = g_strdup_printf(_("Memory limit: %i MB. The width and the number of images adjust each other."),
		vid_mem_mb);
	v.en = (int)rint(v.dur * 100);
	v.wd = v.w;
	v.sp = 1;
	v.bg = vid_bg_pref < 0 || vid_bg_pref > 2 ? 0 : vid_bg_pref;
	{
		void **dd = run_create(vid_code, &v, sizeof(v));
		vid_dlg *dt = GET_DDATA(dd);

		run_query(dd);
		ok = origin_slot(dt->res) == dt->ok;
		if (ok)
		{
			step = vid_step(dt, &kept, &len);
			start = dt->st / 100.0;
			wmax = dt->wd;
			ok = kept > 0;
			vid_bg_pref = dt->bg;
			layers_video_bg = dt->bg;
		}
		run_destroy(dd);
	}
	g_free(v.head);
	g_free(v.note);

	if (!ok) goto end;

	/* Extraction */
	tmpdir = mkdtemp(tdir);
	if (!tmpdir) goto end;
	/* The name of the video is kept, as the base of the names of the layers */
	base = g_strdup_printf("%s.png", bn);
	tmpf = g_build_filename(tmpdir, base, NULL);
	g_free(base);
	{
		char *argv[32], ss[32], tt[32], vf[160], nf[16];
		GPid pid;
		int na = 0, st = 0, i, done = FALSE, efd = -1, ofd = -1, cancelled = FALSE, nl = 0;
		float lastf = 0.0f;
		char line[96];
		double ofps = v.fps / step;

		char fp[32];

		dot_num(ss, sizeof(ss), "%.3f", start);
		dot_num(tt, sizeof(tt), "%.3f", len);
		dot_num(fp, sizeof(fp), "%.6f", ofps);
		snprintf(nf, sizeof(nf), "%i", kept);
		if ((wmax > 0) && (wmax < v.w))
			snprintf(vf, sizeof(vf), "fps=%s,scale=%i:-1:flags=lanczos", fp, wmax);
		else snprintf(vf, sizeof(vf), "fps=%s", fp);
		argv[na++] = ff; argv[na++] = "-y";
		argv[na++] = "-loglevel"; argv[na++] = "error";
		argv[na++] = "-nostats";
		argv[na++] = "-progress"; argv[na++] = "pipe:1";
		argv[na++] = "-ss"; argv[na++] = ss;
		argv[na++] = "-t"; argv[na++] = tt;
		argv[na++] = "-i"; argv[na++] = (char *)fname;
		argv[na++] = "-an";
		argv[na++] = "-vf"; argv[na++] = vf;
		argv[na++] = "-frames:v"; argv[na++] = nf;
		argv[na++] = "-pix_fmt"; argv[na++] = "rgb24";
		argv[na++] = "-plays"; argv[na++] = "0";
		argv[na++] = "-f"; argv[na++] = "apng";
		argv[na++] = tmpf;
		argv[na] = NULL;
		if (!g_spawn_async_with_pipes(NULL, argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD,
			NULL, NULL, &pid, NULL, &ofd, &efd, NULL)) goto fail;
		/* ffmpeg tells "frame=N" on its progress output: that is the counter */
		if (ofd >= 0) fcntl(ofd, F_SETFL, fcntl(ofd, F_GETFL) | O_NONBLOCK);
		progress_init(_("Extracting images"), 1);
		line[0] = '\0';
		/* Wait for it, keeping the interface alive */
		while (!done)
		{
			if (waitpid(pid, &st, WNOHANG) == pid) done = TRUE;
			else
			{
				char buf[256];
				ssize_t r;

				while ((ofd >= 0) && ((r = read(ofd, buf, sizeof(buf))) > 0))
				{
					for (i = 0; i < r; i++)
					{
						if (buf[i] != '\n')
						{
							if (nl < (int)sizeof(line) - 1) line[nl++] = buf[i];
							continue;
						}
						line[nl] = '\0'; nl = 0;
						if (!strncmp(line, "frame=", 6))
						{
							int fr = atoi(line + 6);
							char *cnt;

							if (fr > kept) fr = kept;
							cnt = g_strdup_printf(__("Extracting images: %i / %i"), fr, kept);
							progress_text(cnt);
							g_free(cnt);
							lastf = (float)fr / kept;
							if (progress_update(lastf) && !cancelled)
							{
								cancelled = TRUE;
								kill(pid, SIGTERM);
							}
						}
					}
				}
				/* No news from ffmpeg: still serve the window and STOP */
				if (!cancelled && progress_update(lastf))
				{
					cancelled = TRUE;
					kill(pid, SIGTERM);
				}
				g_usleep(20000);
			}
		}
		progress_end();
		g_spawn_close_pid(pid);
		if (ofd >= 0) close(ofd);
		if (cancelled)
		{
			if (efd >= 0) close(efd);
			goto cancel;
		}
		if (efd >= 0)	/* What ffmpeg complained about, for the error message */
		{
			ssize_t r = read(efd, errtxt, sizeof(errtxt) - 1);

			errtxt[r > 0 ? r : 0] = '\0';
			close(efd);
		}
		if (!WIFEXITED(st) || WEXITSTATUS(st) ||
			!g_file_test(tmpf, G_FILE_TEST_EXISTS)) goto fail;
	}
	res = tmpf;
	tmpf = NULL;
	goto end;
cancel:		/* STOP pressed: nothing to report, nothing to keep */
	if (tmpf) { g_remove(tmpf); rmdir(tdir); }
	goto end;
fail:
	{
		char *e = g_strstrip(errtxt), *msg;

		msg = *e ? g_strdup_printf("%s\n\n%s", __("ffmpeg could not extract the images"), e) :
			g_strdup(__("ffmpeg could not extract the images"));
		alert_box(_("Error"), msg, NULL);
		g_free(msg);
	}
	if (tmpf) { g_remove(tmpf); rmdir(tdir); }
end:
	g_free(tmpf);
	g_free(ff);
	g_free(ffp);
	g_free(bn);
	return (res);
}

/* Remove the temporary file and its directory */
void video_import_cleanup(char *tmpf)
{
	char *dir;

	if (!tmpf) return;
	g_remove(tmpf);
	dir = g_path_get_dirname(tmpf);
	rmdir(dir);
	g_free(dir);
	g_free(tmpf);
}

/* The audio track of the composition, in the layers file: the path (relative
 * to the folder of the composition when the track is in it or below it),
 * then the fade-in, the fade-out and the loop of the sound, then (version 2)
 * the name of the copy of the track kept inside the .apop file, if any */
#define AUDDATA_HEADER "AndyPop audio"
#define AUDDATA_VERSION 2

int opt_audio_embed = 1;	// Preference: keep the audio track inside the .apop file
static char *snd_tmp;		// The copy extracted from an .apop file
static char *snd_tmpdir;

static void audio_tmp_clean(void)
{
	if (snd_tmp) g_remove(snd_tmp);
	if (snd_tmpdir) rmdir(snd_tmpdir);
	g_free(snd_tmp);
	g_free(snd_tmpdir);
	snd_tmp = snd_tmpdir = NULL;
}

static int audio_copy_file(const char *src, const char *dst)
{
	char buf[65536];
	size_t n;
	int ok = TRUE;
	FILE *in = fopen(src, "rb"), *out = in ? fopen(dst, "wb") : NULL;

	if (!in || !out)
	{
		if (in) fclose(in);
		return (FALSE);
	}
	while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
		if (fwrite(buf, 1, n, out) != n) { ok = FALSE; break; }
	fclose(in);
	if (fclose(out)) ok = FALSE;
	if (!ok) g_remove(dst);
	return (ok);
}

/* Copy the audio track into dir (the folder the .apop file is packed from).
 * Returns the name of the copy, or NULL when the track stays outside. A recovery
 * copy never embeds it: it only serves on this computer */
char *audio_embed_copy(const char *dir, int silent)
{
	char *name, *dst, *e, ext[8];
	int from_tmp, i;
	goffset size = 0;
	GStatBuf st;

	if (silent || !comp_audio || !comp_audio[0]) return (NULL);
	from_tmp = snd_tmp && !strcmp(comp_audio, snd_tmp);
	if (!opt_audio_embed && !from_tmp) return (NULL);
	if (g_stat(comp_audio, &st)) return (NULL); /* Missing: only the path is kept */
	size = st.st_size;
	if (!from_tmp && (size > 30 * 1048576))
	{
		char *m = g_strdup_printf(__("The audio track is %i MB. Keep it inside the file?"),
			(int)(size / 1048576));
		int r = alert_box(_("Audio"), m, _("No"), _("Yes"), NULL);

		g_free(m);
		if (r != 2) return (NULL);
	}
	e = strrchr(comp_audio, '.');
	ext[0] = 0;
	if (e && (strlen(e) < 7))
	{
		for (i = 0; e[i]; i++)
			ext[i] = g_ascii_isalnum(e[i]) || (e[i] == '.') ? g_ascii_tolower(e[i]) : '_';
		ext[i] = 0;
	}
	name = g_strconcat("audio", ext, NULL);
	dst = g_build_filename(dir, name, NULL);
	if (!audio_copy_file(comp_audio, dst))
	{
		g_free(name);
		name = NULL;
	}
	g_free(dst);
	return (name);
}

void audio_write_file(FILE *fp, const char *origin, const char *embedded)
{
	char *dir, *rel;

	if (!comp_audio || !comp_audio[0]) return;
	dir = g_path_get_dirname(origin);
	rel = g_strconcat(dir, G_DIR_SEPARATOR_S, NULL);
	/* The path is of no use when the track is inside the file */
	fprintf(fp, "%s\n%i\n%s\n%i\n%i\n%i\n%s\n", AUDDATA_HEADER, AUDDATA_VERSION,
		embedded ? "" : g_str_has_prefix(comp_audio, rel) ? comp_audio + strlen(rel) :
		comp_audio, opt_snd_fin, opt_snd_fade, opt_snd_loop, embedded ? embedded : "");
	g_free(rel);
	g_free(dir);
}

/* Older files have no such block: no audio then */
void audio_read_file(FILE *fp, const char *origin, const char *srcdir)
{
	char tin[PATHBUF + 8], path[PATHBUF + 8], emb[128];
	int ver, fin, fade, lp;

	do
	{
		if (!fgets(tin, sizeof(tin) - 1, fp)) return;
		string_chop(tin);
	} while (strcmp(tin, AUDDATA_HEADER));
	ver = read_file_num(fp, tin);
	if ((ver < 1) || (ver > AUDDATA_VERSION)) return;
	if (!fgets(path, sizeof(path) - 1, fp)) return;
	string_chop(path);
	fin = read_file_num(fp, tin);
	fade = read_file_num(fp, tin);
	lp = read_file_num(fp, tin);
	emb[0] = 0;
	if (ver >= 2)
	{
		if (!fgets(emb, sizeof(emb) - 1, fp)) emb[0] = 0;
		string_chop(emb);
	}
	if (emb[0] && srcdir && !strchr(emb, '/') && !strchr(emb, '\\') && strcmp(emb, ".."))
	{
		char *src = g_build_filename(srcdir, emb, NULL), *dst;

		audio_tmp_clean();
		snd_tmpdir = g_dir_make_tmp("andypop-snd-XXXXXX", NULL);
		dst = snd_tmpdir ? g_build_filename(snd_tmpdir, emb, NULL) : NULL;
		if (dst && audio_copy_file(src, dst))
		{
			static int registered;

			if (!registered) { atexit(audio_tmp_clean); registered = 1; }
			snd_tmp = dst;
			g_free(comp_audio);
			comp_audio = g_strdup(dst);
			opt_snd_fin = fin < 0 ? 0 : fin;
			opt_snd_fade = fade < 0 ? 0 : fade;
			opt_snd_loop = lp ? 1 : 0;
			g_free(src);
			return;
		}
		g_free(dst);
		g_free(src);
		audio_tmp_clean();
	}
	if (!path[0]) return;
	if (g_path_is_absolute(path)) comp_audio = g_strdup(path);
	else
	{
		char *dir = g_path_get_dirname(origin);

		comp_audio = g_build_filename(dir, path, NULL);
		g_free(dir);
	}
	opt_snd_fin = fin < 0 ? 0 : fin;
	opt_snd_fade = fade < 0 ? 0 : fade;
	opt_snd_loop = lp ? 1 : 0;
	if (!g_file_test(comp_audio, G_FILE_TEST_IS_REGULAR))
	{
		char *m = g_strdup_printf(__("The audio track of this composition was not found: %s"),
			comp_audio);

		msg_box(m);
		g_free(m);
	}
}
