/*	shifter.c
	Copyright (C) 2006-2016 Mark Tyler and Dmitry Groshev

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

#include "mygtk.h"
#include "memory.h"
#include "vcode.h"
#include "png.h"
#include "mainwindow.h"
#include "canvas.h"
#include "ani.h"
#include "layer.h"
#include "framewin.h"

extern int vid_mem_mb;
#include "shifter.h"

#define NSHIFT 8

typedef struct {
	int frame[3];
	int row, sfd[3];
	png_color old_pal[256];
	void **spinpack, **label, **slider;
	void **clear, **fix, **create, **send;
	void **frl[NSHIFT];	/* Frames of each row */
} shifter_dd;


static int shift_play_state, shift_timer_state, spins[NSHIFT][3][3];


/* Shift palette between a & b shift times */
static void pal_shift_to(png_color *dst, const png_color *old_pal, int a, int b, int shift)
{
	int i, j, d, dir = 1;

	if (a == b) return;			// a=b => so nothing to do
	if (a > b) dir = a , a = b , b = dir , dir = -1;
	d = b - a + 1;

	shift %= d;
	j = a + dir * shift;
	if (j < a) j += d;

	for (i = a; i <= b; i++)
	{
		dst[i] = old_pal[j];
		if (++j > b) j = a;
	}
}

static void pal_shift(png_color *old_pal, int a, int b, int shift)
{
	pal_shift_to(mem_pal, old_pal, a, b, shift);
}

/* Palette cycle for the Animation window: PAL is turned to the position POS
 * of the cycle described by N rows (start, finish, delay) */
void pal_cycle_apply(png_color *pal, int n, const int (*rows)[3], int pos)
{
	png_color old[256];
	int i;

	if (pos <= 0) return;
	memcpy(old, pal, sizeof(old));
	for (i = 0; i < n; i++)
		pal_shift_to(pal, old, rows[i][0], rows[i][1], pos / (rows[i][2] + 1));
}

static int gcd(int a, int b);

/* Number of images after which the cycle is back to its start */
int pal_cycle_frames(int n, const int (*rows)[3])
{
	double lcm = 1.0;
	int i, j, l;

	for (i = 0; i < n; i++)
	{
		l = rows[i][0] - rows[i][1];
		if (!l) continue;
		l = (1 + abs(l)) * (rows[i][2] + 1);
		j = gcd((int)lcm, l);
		lcm = lcm / j * l;
		if (lcm > 1e9) return (1000000000);
	}
	return ((int)lcm);
}


/* Set current palette to a given position in cycle */
static void shifter_set_palette(shifter_dd *dt, int pos)
{
	int i, pos2;

	mem_pal_copy(mem_pal, dt->old_pal);
	if (!pos) return;			// pos=0 => original state

	for (i = 0; i < NSHIFT; i++)		// Implement each of the shifts
	{
		// Normalize the position shift for delay
		pos2 = pos / (spins[i][2][0] + 1);
		pal_shift(dt->old_pal, spins[i][0][0], spins[i][1][0], pos2);
	}
}

static gboolean shift_play_timer_call(gpointer data)
{
	if (!shift_play_state)
	{
		shift_timer_state = 0;
		return FALSE;			// Stop animating
	}
	else
	{
		shifter_dd *dt = data;
		int i;

		cmd_read(dt->slider, dt);
		i = dt->frame[0] + 1;
		if (i > dt->frame[2]) i = dt->frame[1];
		cmd_set(dt->slider, i);
		return TRUE;
	}
}


static void shifter_slider_moved(shifter_dd *dt, void **wdata, int what,
	void **where)
{
	cmd_read(where, dt);

	shifter_set_palette(dt, dt->frame[0]);
	update_stuff(UPD_PAL);
}


static int gcd(int a, int b)
{
	int c;

	while (b > 0)
	{
		c = b;
		b = a % b;
		a = c;
	}

	return (a);
}

/* The rows in use (start different from finish) */
static int shifter_rows(int rows[NSHIFT][3])
{
	int i, n = 0;

	for (i = 0; i < NSHIFT; i++)
	{
		if (spins[i][0][0] == spins[i][1][0]) continue;
		rows[n][0] = spins[i][0][0];
		rows[n][1] = spins[i][1][0];
		rows[n][2] = spins[i][2][0];
		n++;
	}
	return (n);
}

/* How many images the Animation editor can take: free layers, and memory */
static int cycle_cap(void)
{
	int cap = MAX_LAYERS - layers_total;
	double room = vid_mem_mb * 1048576.0 / ((double)mem_width * mem_height + 1024.0);

	return (room < cap ? (int)room : cap);
}

static void reset_frames(shifter_dd *dt)
{
	char txt[200];
	int rows[NSHIFT][3], n = shifter_rows(rows), lcm, cap = cycle_cap(), i, l;

	for (i = 0; i < NSHIFT; i++)	/* Frames of every row */
	{
		l = spins[i][0][0] - spins[i][1][0];
		if (l) snprintf(txt, sizeof(txt), "%i", (1 + abs(l)) * (spins[i][2][0] + 1));
		else strcpy(txt, "-");
		cmd_setv(dt->frl[i], txt, LABEL_VALUE);
	}
	lcm = pal_cycle_frames(n, (const int (*)[3])rows);
	dt->frame[2] = lcm - 1;
	// Re-centre the slider if its out of range on the new scale
	if (dt->frame[0] >= lcm) dt->frame[0] = 0;
	cmd_setv(dt->slider, dt->frame, SPIN_ALL); // Set min/max value of slider

	{
		char lst[100] = "";
		int q, pos = 0;

		/* The rows the total is made of, e.g. "4, 6, 8" */
		for (q = 0; (q < NSHIFT) && (pos < 80); q++)
		{
			l = spins[q][0][0] - spins[q][1][0];
			if (!l) continue;
			pos += snprintf(lst + pos, sizeof(lst) - pos, pos ? ", %i" : "%i",
				(1 + abs(l)) * (spins[q][2][0] + 1));
		}
		if ((lcm > cap) && (cap >= 2))
			snprintf(txt, sizeof(txt), _("Full cycle = %i frames  -  TOO MANY (max %i): 1 out of %i kept"),
				lcm, cap, (lcm + cap - 1) / cap);
		else if (cap < 2)
			snprintf(txt, sizeof(txt), _("Full cycle = %i frames  -  NO ROOM left in the editor"), lcm);
		else if (!n) snprintf(txt, sizeof(txt), "%s", _("No cycle yet: fill in a row"));
		else if (n > 1)
			snprintf(txt, sizeof(txt), _("Full cycle = %i frames (rows meet again: %s)"), lcm, lst);
		else snprintf(txt, sizeof(txt), _("Full cycle = %i frames"), lcm);
	}
	cmd_setv(dt->label, txt, LABEL_VALUE);
}

/* An input widget has changed in the dialog */
static void shifter_moved(shifter_dd *dt, void **wdata, int what, void **where)
{
	int i, j, *v = cmd_read(where, dt);

	/* Scriptable parts */
	if (v == &dt->row) return;
	if (v && (v != spins[0][0]))
	{
		j = v - dt->sfd;
		i = spins[dt->row][j][2];
		spins[dt->row][j][0] = *v < i ? *v : i;
	}

	reset_frames(dt);
}

static int shift_all(shifter_dd *dt, void **wdata, int what, void **where,
	multi_ext *mx)
{
	int i, j, rows = mx->nrows;

	/* Sanity check */
	if ((rows > NSHIFT) || (mx->ncols > 3) || (mx->mincols < 3) ||
		(mx->fractcol >= 0)) return (0); // Error

	for (i = 0; i < rows; i++)
	{
		int *row = mx->rows[i] + 1;
		for (j = 0; j < 3; j++)
			spins[i][j][0] = bounded(row[j], 0, spins[i][j][2]);
	}
	for (; i < NSHIFT; i++)
		spins[i][0][0] = spins[i][1][0] = spins[i][2][0] = 0;

	reset_frames(dt);

	return (1);
}

static void shift_btn(shifter_dd *dt, void **wdata, int what, void **where)
{
	int i;

	if ((what == op_EVT_OK) || (what == op_EVT_CANCEL))
	{
		shift_play_state = FALSE; // Stop

		mem_pal_copy(mem_pal, dt->old_pal);
		update_stuff(UPD_PAL);

		run_destroy(wdata);
		return;
	}

	if (what == op_EVT_CHANGE) // Play toggle
	{
		cmd_read(where, dt);
		if (shift_play_state && !shift_timer_state) // Start timer
			shift_timer_state = threads_timeout_add(100,
				shift_play_timer_call, dt);
		return;
	}

	where = origin_slot(where);

	if (where == dt->fix)	// Button to fix palette pressed
	{
		i = dt->frame[0];
		if (!i || (i > dt->frame[2])) return; // Nothing to do

		mem_pal_copy(mem_pal, dt->old_pal);
		spot_undo(UNDO_PAL);
		shifter_set_palette(dt, i);
		mem_pal_copy(dt->old_pal, mem_pal);
		cmd_set(dt->slider, 0);
		update_stuff(UPD_PAL);
	}

	else if (where == dt->clear)	// Button to clear all of the values
	{
		for (i = 0; i < NSHIFT; i++)
			spins[i][0][0] = spins[i][1][0] = spins[i][2][0] = 0;
		cmd_reset(dt->spinpack, dt);
		shifter_moved(dt, wdata, op_EVT_CHANGE, dt->spinpack);
	}

	else if (where == dt->send)	// Button to send the cycle to the Animation editor
	{
		int rows[NSHIFT][3], n, tot, step = 1, cap;

		n = shifter_rows(rows);
		if (!n)
		{
			alert_box(_("Information"), _("Nothing to send: give at least one row a start different from its finish."), NULL);
			return;
		}
		tot = pal_cycle_frames(n, (const int (*)[3])rows);
		/* One layer per image, within the layers and memory limits: when
		 * the cycle is longer, one position out of STEP is kept */
		cap = cycle_cap();
		if (cap < 2)
		{
			alert_box(_("Information"), _("Not enough room for the images of the cycle (layers or memory)."), NULL);
			return;
		}
		if (tot > cap) step = (tot + cap - 1) / cap;
		shift_play_state = FALSE;
		mem_pal_copy(mem_pal, dt->old_pal);
		update_stuff(UPD_PAL);
		n = layer_cycle_expand((tot + step - 1) / step, step, (const int (*)[3])rows, n,
			100 * step);
		if (step > 1)
			alert_box(_("Information"), _("The cycle is too long for the limits of layers and memory: one position out of several is kept, each image lasting longer."), NULL);
		run_destroy(wdata);
		pressed_frames_mode(FRAMES_SLIDE);
	}

	else if (0 && where == dt->create)	// Button (no longer offered) to create a sequence of undo images
	{
		if (!dt->frame[2]) return;	// Nothing to do

		for (i = 0; i <= dt->frame[2]; i++)
		{
			shifter_set_palette(dt, i);
			spot_undo(UNDO_PAL);
		}
		shifter_set_palette(dt, dt->frame[0]);
		update_stuff(UPD_PAL);
		/* "Create Frames" doesn't show or save anything by itself - it
		 * only fills the Undo history with one step per cycle position,
		 * then restores the palette right back to where it started, so
		 * nothing visibly happens on screen. Confirmed confusing enough
		 * in practice (a user who knew the feature well still couldn't
		 * tell it had worked) to warrant spelling out the actual next
		 * step here, rather than leaving it to be discovered/guessed. */
		alert_box(gettext("Information"),
			gettext("The frames have been created in the Undo history (not shown on screen). To save them as image files, use File -> Export Undo Images ..."),
			NULL);
	}
}


#undef _
#define _(X) X

#define WBbase shifter_dd
static void *shifter_code[] = {
	WINDOWm(_("Palette Shifter")),
	XVBOXB, // !!! Originally the main vbox was that way
	TABLE(5, 9),
	BORDER(LABEL, 0),
	uSPIN(row, 0, 7), EVENT(CHANGE, shifter_moved), EVENT(MULTI, shift_all),
	TLLABELx(_("Start index"), 1, 0, 0, 0, 5),
		uSPIN(sfd[0], 0, 255), EVENT(CHANGE, shifter_moved),
	TLLABELx(_("Finish index"), 2, 0, 0, 0, 5),
		uSPIN(sfd[1], 0, 255), EVENT(CHANGE, shifter_moved),
	TLLABELx(_("Delay (frames)"), 3, 0, 0, 0, 5),
		uSPIN(sfd[2], 0, 255), EVENT(CHANGE, shifter_moved),
	TLLABELx(_("Frames per row"), 4, 0, 8, 0, 5),
	DEFBORDER(LABEL),
	TLTEXT("0\n1\n2\n3\n4\n5\n6\n7", 0, 1),
	REF(frl[0]), TLLABELxr(_("-"), 4, 1, 8, 0, 5),
	REF(frl[1]), TLLABELxr(_("-"), 4, 2, 8, 0, 5),
	REF(frl[2]), TLLABELxr(_("-"), 4, 3, 8, 0, 5),
	REF(frl[3]), TLLABELxr(_("-"), 4, 4, 8, 0, 5),
	REF(frl[4]), TLLABELxr(_("-"), 4, 5, 8, 0, 5),
	REF(frl[5]), TLLABELxr(_("-"), 4, 6, 8, 0, 5),
	REF(frl[6]), TLLABELxr(_("-"), 4, 7, 8, 0, 5),
	REF(frl[7]), TLLABELxr(_("-"), 4, 8, 8, 0, 5),
	REF(spinpack), TLSPINPACKv(spins, 3 * NSHIFT, shifter_moved, 3, 1, 1),
	TRIGGER,
	WDONE,
	BORDER(LABEL, 0),
	REF(label), XLABELcr(""),
	HBOX,
	UTOGGLEv(_("Play"), shift_play_state, shift_btn), UNNAME,
	REF(slider), XSPINSLIDEa(frame), OPNAME("Play"),
	EVENT(CHANGE, shifter_slider_moved),
	WDONE,
	HSEP,
	HBOX,
	REF(clear), BUTTONs(_("Clear rows"), shift_btn),
	TIP(_("Set every row of the table back to zero")),
	REF(fix), BUTTONs(_("Keep this position"), shift_btn),
	TIP(_("The palette shown at the position of the slider becomes the palette of the image (it can be undone)")),
	/* "Create Frames" is no longer offered: the Animation window does it */
	REF(send), BUTTONs(_("Send to the Animation editor"), shift_btn),
	TIP(_("One layer per position of the cycle is made from this layer, and the Animation editor opens on them")),
	CANCELBTN(_("Close"), shift_btn), uOKBTN(shift_btn),
	WDONE,
// !!! Transient windows cannot be minimized; don't know if that's desirable here
	ONTOP0,
	WSHOW
};
#undef WBbase

#undef _
#define _(X) __(X)

void pressed_shifter()
{
	shifter_dd tdata;
	int i;

	memset(&tdata, 0, sizeof(tdata));
	mem_pal_copy(tdata.old_pal, mem_pal);
	for (i = 0; i < NSHIFT; i++)
	{
		spins[i][0][2] = spins[i][1][2] = mem_cols - 1;
		spins[i][2][2] = 255;
	}

	shift_play_state = FALSE; // Stopped

	run_create_(shifter_code, &tdata, sizeof(tdata), script_cmds);
}
