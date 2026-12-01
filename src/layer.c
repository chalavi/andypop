/*	layer.c
	Copyright (C) 2005-2024 Mark Tyler and Dmitry Groshev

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
#include "layer.h"
#include "shifter.h"
#include "framewin.h"
#include "mainwindow.h"
#include "otherwindow.h"
#include "canvas.h"
#include "inifile.h"
#include "viewer.h"
#include "channels.h"
#include "icons.h"
#include "zipfile.h"
#include <glib/gstdio.h>


int	layers_total,		// Layers currently being used
	layer_selected,		// Layer currently selected in the layers window
	layers_changed;		// 0=Unchanged

char layers_filename[PATHBUF];		// Current filename for layers file
int	show_layers_main,		// Show all layers in main window
	layer_overlay;			// Toggle overlays per layer


// !!! Always follow adding/changing layer's image_info by update_undo()
layer_node layer_table[(MAX_LAYERS + 1) * 2];	// Table of layer info & its backup
layer_node *layer_table_p = layer_table;	// Unmodified layer table


static void layer_clear_slot(int l, int visible)
{
	memset(layer_table + l, 0, sizeof(layer_node));
	layer_table[l].opacity = 100;
	layer_table[l].visible = visible;
}

void layers_init()
{
	layer_clear_slot(0, TRUE);
	strncpy0(layer_table[0].name, __("Background"), LAYER_NAMELEN);
	layer_table[0].image = calloc(1, sizeof(layer_image));
}

/* Allocate layer image, its channels and undo stack
 * !!! Must be followed by update_undo() after setting up image is done */
layer_image *alloc_layer(int w, int h, int bpp, int cmask, image_info *src)
{
	layer_image *lim;

	lim = calloc(1, sizeof(layer_image));
	if (!lim) return (NULL);
	memset(lim->chan_col_[0], 255, NUM_CHANNELS);	/* Fresh channel values */
	memset(lim->chan_col_[1], 0, NUM_CHANNELS);
	if (init_undo(&lim->image_.undo_, mem_undo_depth) &&
		mem_alloc_image(src ? AI_COPY : 0, &lim->image_, w, h, bpp, cmask, src))
		return (lim);
	mem_free_image(&lim->image_, FREE_UNDO);
	free(lim);
	return (NULL);
}

/* Repaint layer in view/main window */
static void repaint_layer(int l)
{
	image_info *image = l == layer_selected ? &mem_image :
		&layer_table[l].image->image_;
	lr_update_area(l, 0, 0, image->width, image->height);
}

static void repaint_layers()
{
	update_stuff(show_layers_main ? UPD_ALLV : UPD_VIEW);
}


///	LAYERS WINDOW

/* Raw XPM data for the decorative field-label icons - XPM_ICON()/
 * DEF_XPM_ICON() only expose the name-wrapped xpm_icon_desc struct
 * (opaque here), not these arrays directly (same as toolbar.c's
 * equivalent declarations for its own icon-swapping code). */
extern char *xpm_layername_xpm[], *xpm_position_xpm[], *xpm_opac_xpm[],
	*xpm_transcol_xpm[];

typedef struct {
	int lock;
	int x, y, opacity, trans;
	int nlayer, lnum;
	int vis;
	char *lname;
	void **llist, **nmentry, **xspin, **yspin, **opslider, **trspin, **ctrlbl;
	void **ltb_new, **ltb_raise, **ltb_lower, **ltb_dup, **ltb_center,
		**ltb_del, **ltb_comp, **ltb_savecomp, **ltb_delall;
	/* Purely decorative icon buttons, replacing the old text labels -
	 * see layer_label_noop() and create_layers_box() */
	void **lbl_name, **lbl_pos, **lbl_opac, **lbl_trans;
} layers_dd;

void **layers_box_;

/* Compatibility shim - ani.c still calls delete_layers_window() directly
 * (to make sure it's out of the way before/during animation preview);
 * with Layers no longer having its own separate floating window (see the
 * combined "Settings & Layers" window, mainwindow.c), the closest
 * equivalent is just closing that combined window outright. */
extern void delete_panel_window(), pressed_panel();
void delete_layers_window()
{
	delete_panel_window();
}
void pressed_layers() // Same idea, in case anything still calls this too
{
	pressed_panel();
}
static void **layers_window_;


static void layers_update_titlebar()		// Update filename in titlebar
{
	char txt[300], txt2[PATHTXT];

	update_titlebar();
	if (!layers_window_) return;	// Don't bother if window is not showing

	gtkuncpy(txt2, layers_filename, PATHTXT);
	snprintf(txt, 290, "%s %s %s", __("Layers"),
		layers_changed ? __("(Modified)") : "-",
		txt2[0] ? txt2 : __("Untitled"));
	cmd_setv(GET_WINDOW(layers_window_), txt, WINDOW_TITLE);
}


void layers_notify_changed()			// Layers have just changed - update vars as needed
{
	if ( layers_changed != 1 )
	{
		layers_changed = 1;
		layers_update_titlebar();
	}
}

static void layers_notify_unchanged()		// Layers have just been unchanged (saved) - update vars as needed
{
	if ( layers_changed != 0 )
	{
		layers_changed = 0;
		layers_update_titlebar();
	}
}


void layer_copy_from_main( int l )	// Copy info from main image to layer
{
	layer_image *lp = layer_table[l].image;

	lp->image_ = mem_image;
	lp->state_ = mem_state;
	memcpy(lp->chan_col_, channel_col_, sizeof(lp->chan_col_));
	lp->image_.undo_.size = 0; // Invalidate
	update_undo(&lp->image_); // Safety net
}

void layer_copy_to_main( int l )		// Copy info from layer to main image
{
	layer_image *lp = layer_table[l].image;

	if (!layer_overlay)
	{
		lp->state_.iover = mem_state.iover;
		lp->state_.aover = mem_state.aover;
	}
	mem_image = lp->image_;
	mem_state = lp->state_;
	memcpy(channel_col_, lp->chan_col_, sizeof(lp->chan_col_));
}

static int layers_fill_kinds(int rows);

void shift_layer(int val)
{
	layers_dd *dt = GET_DDATA(layers_box_);
	layer_node temp;
	int newbkg, lv = layer_selected + val, lo, seq, s_lo;

	if ((lv < 0) || (lv > layers_total)) return; // Cannot move

	/* Update source layer */
	if ((blend_src == SRC_LAYER + layer_selected) || (blend_src == SRC_LAYER + lv))
		blend_src ^= (SRC_LAYER + layer_selected) ^ (SRC_LAYER + lv);

	layer_copy_from_main(layer_selected);
	/* "Layers stay": in a plain sequence the images follow the places of the
	 * layers, not the layers themselves */
	lo = layer_selected < lv ? layer_selected : lv;
	seq = ((val == 1) || (val == -1)) && (lo >= 1) ? frames_seq_state() : 0;
	s_lo = layer_table[lo].ar_start > 0 ? layer_table[lo].ar_start : 1;
	temp = layer_table[layer_selected];
	layer_table[layer_selected] = layer_table[lv];
	layer_table[lv] = temp;
	if (seq > 0)
	{
		layer_table[lo].ar_start = s_lo;
		layer_table[lo + 1].ar_start = s_lo +
			(layer_table[lo].ar_dur > 0 ? layer_table[lo].ar_dur : 1);
	}
	newbkg = (layer_selected == 0) || (lv == 0);

	/* The "RGB / Idx" column (with the mark of the layer 0) goes by the places */
	lo = layer_selected;
	layer_selected = lv;
	layers_fill_kinds(FALSE);
	cmd_setv(dt->llist, (void *)lo, LISTCC_RESET_ROW);
	cmd_setv(dt->llist, (void *)lv, LISTCC_RESET_ROW);
	cmd_set(dt->llist, lv);
	layers_notify_changed();

	if (newbkg)	// Background layer changed
	{
		vw_realign();
		repaint_layers();
	}
	else repaint_layer(layer_selected);	// Regular layer shifted
	frames_layers_changed();
}

/* Put the layers in a new order in one pass: the layer which ends at place I
 * is PERM[I] of the old order (PERM[0] = 0: the background stays). The
 * current layer goes with its image. In a plain "Layers stay" sequence the
 * images follow the places, as in shift_layer(). Used by the Animation editor
 * to move a group of images */
void layers_reorder(const int *perm)
{
	layer_node *old;
	int i, seq, st, ncur = layer_selected, nb = -1;

	if (!layers_total || (perm[0] != 0)) return;
	old = malloc((layers_total + 1) * sizeof(*old));
	if (!old) return;
	layer_copy_from_main(layer_selected);
	seq = frames_seq_state();
	st = layer_table[1].ar_start > 0 ? layer_table[1].ar_start : 1;
	memcpy(old, layer_table, (layers_total + 1) * sizeof(*old));
	for (i = 0; i <= layers_total; i++)
	{
		layer_table[i] = old[perm[i]];
		if (perm[i] == layer_selected) ncur = i;
		if ((blend_src >= SRC_LAYER) && (blend_src == SRC_LAYER + perm[i])) nb = i;
	}
	free(old);
	if (nb >= 0) blend_src = SRC_LAYER + nb;
	if (seq > 0)
		for (i = 1; i <= layers_total; i++)
		{
			layer_table[i].ar_start = st;
			st += layer_table[i].ar_dur > 0 ? layer_table[i].ar_dur : 1;
		}
	layer_selected = ncur;
	layer_refresh_list(layer_selected);
	layers_notify_changed();
	repaint_layers();
	frames_layers_changed();
}

void layer_show_new()
{
	layer_refresh_list(layers_total);
	layers_notify_changed();
	frames_layers_changed();
}

int layer_add(int w, int h, int bpp, int cols, png_color *pal, int cmask)
{
	layer_image *lim;

	if (layers_total >= MAX_LAYERS) return (FALSE);

	lim = alloc_layer(w, h, bpp, cmask, NULL);
	if (!lim)
	{
		memory_errors(1);
		return (FALSE);
	}
	lim->state_.xbm_hot_x = lim->state_.xbm_hot_y = -1;
	lim->state_.channel = lim->image_.img[mem_channel] ? mem_channel : CHN_IMAGE;

	lim->image_.trans = -1;
	lim->image_.cols = cols;
	if (pal) mem_pal_copy(lim->image_.pal, pal);
	else mem_bw_pal(lim->image_.pal, 0, cols - 1);

	init_istate(&lim->state_, &lim->image_);
	update_undo(&lim->image_);

	layers_total++;
	layer_clear_slot(layers_total, TRUE);
	layer_table[layers_total].image = lim;

	/* Start with fresh animation data if new */
	if (layers_total == 1) ani_init();

	return (TRUE);
}

void layer_new(int w, int h, int bpp, int cols, png_color *pal, int cmask)
{
	if (layer_add(w, h, bpp, cols, pal, cmask)) layer_show_new();
}

/* !!! Same as above: modify structures, *then* show results - WJ */
void layer_press_duplicate()
{
	layer_image *lim, *ls;

	if (layers_total >= MAX_LAYERS) return;

	lim = alloc_layer(0, 0, 0, 0, &mem_image);
	if (!lim)
	{
		memory_errors(1);
		return;
	}

	// Copy layer info
	layer_copy_from_main(layer_selected);
	layers_total++;
	layer_table[layers_total] = layer_table[layer_selected];
	layer_table[layers_total].image = lim;
	ls = layer_table[layer_selected].image;

	lim->state_ = ls->state_;
	mem_pal_copy(lim->image_.pal, ls->image_.pal);
	lim->image_.cols = ls->image_.cols;
	lim->image_.trans = ls->image_.trans;
	update_undo(&lim->image_);

	// Copy across position data
	lim->ani_ = ls->ani_;

	layer_show_new();
}

/* Palette Shifter: the selected indexed layer is copied N - 1 times, one copy
 * for every STEP-th position of the cycle (rows: start, finish, delay), each
 * copy with its own turned palette; DELAY ms per image. The copies go at the
 * end. Returns how many were made */
int layer_cycle_expand(int n, int step, const int (*rows)[3], int nr, int delay)
{
	int i, made = 0;

	layer_copy_from_main(layer_selected);
	for (i = 1; (i < n) && (layers_total < MAX_LAYERS); i++)
	{
		layer_image *lim = alloc_layer(0, 0, 0, 0, &mem_image), *ls;

		if (!lim)
		{
			memory_errors(1);
			break;
		}
		layers_total++;
		layer_table[layers_total] = layer_table[layer_selected];
		layer_table[layers_total].image = lim;
		layer_table[layers_total].delay = delay;
		ls = layer_table[layer_selected].image;
		lim->state_ = ls->state_;
		mem_pal_copy(lim->image_.pal, ls->image_.pal);
		lim->image_.cols = ls->image_.cols;
		lim->image_.trans = ls->image_.trans;
		pal_cycle_apply(lim->image_.pal, nr, rows, i * step);
		update_undo(&lim->image_);
		lim->ani_ = ls->ani_;
		made++;
	}
	layer_table[layer_selected].delay = delay;
	if (made) layer_show_new();
	return (made);
}

void layer_delete(int item)
{
	layer_image *lp = layer_table[item].image;
	int i;

	free(lp->text_rec);
	mem_free_image(&lp->image_, FREE_ALL);
	free(lp);

	// If deleted item is not at the end shuffle rest down
	for (i = item; i < layers_total; i++)
		layer_table[i] = layer_table[i + 1];
	memset(layer_table + layers_total, 0, sizeof(layer_node));
	layers_total--;
}

/* Type of a layer's image: the current layer lives in the main image */
static int layer_bpp_of(int i)
{
	if (i == layer_selected) return (mem_img_bpp);
	return (layer_table[i].image ? layer_table[i].image->image_.bpp : 3);
}

/* Fill the "RGB"/"Idx" column; returns TRUE when something changed. With
 * rows set, the changed rows of the list are read again (selection stays) */
static int layers_fill_kinds(int rows)
{
	int i, chg = FALSE;

	for (i = 0; i <= layers_total; i++)
	{
		char tmp[LAYER_KINDLEN];

		strncpy0(tmp, layer_bpp_of(i) == 1 ? __("Idx") : __("RGB"),
			LAYER_KINDLEN);
		/* Layer 0 sets the size of the composition: marked */
		if (!i && (strlen(tmp) + 4 < LAYER_KINDLEN)) strcat(tmp, " \342\227\206");
		if (strcmp(tmp, layer_table[i].kind))
		{
			strcpy(layer_table[i].kind, tmp);
			chg = TRUE;
			/* Rows not yet in the list (layers just loaded) are
			 * filled when the list is rebuilt */
			if (rows && layers_box_ && !cmd_mode)
			{
				void **ll = ((layers_dd *)GET_DDATA(layers_box_))->llist;
				GtkTreeModel *tm = gtk_tree_view_get_model(GTK_TREE_VIEW(ll[0]));

				if (i < gtk_tree_model_iter_n_children(tm, NULL))
					cmd_setv(ll, (void *)i, LISTCC_RESET_ROW);
			}
		}
	}
	return (chg);
}

void layer_refresh_list(int slot)
{
	layers_dd *dt;

	if (!layers_box_) return;
	dt = GET_DDATA(layers_box_);
	layers_fill_kinds(FALSE);
	dt->nlayer = slot;
	dt->lnum = layers_total + 1;
	cmd_reset(dt->llist, dt);
	cmd_set(dt->llist, slot); // !!! For the rest of updates
}

/* Called when an image may have changed type (conversion, undo, ...) */
void layers_refresh_kinds()
{
	static int busy;

	if (!layers_box_ || cmd_mode || busy || !layers_total) return;
	busy = TRUE;
	layers_fill_kinds(TRUE);
	busy = FALSE;
}

/* Layers selected in the list (Shift/Ctrl + click), background excluded; the
 * current layer when nothing else is selected. Returns the count, filled
 * in ascending order */
static int layers_selected_list(int *sel)
{
	int n = 0, i, tot = layers_total + 1;

	if (layers_box_ && !cmd_mode)
	{
		layers_dd *dt = GET_DDATA(layers_box_);
		GtkTreeView *tv = GTK_TREE_VIEW(dt->llist[0]);
		GtkTreeSelection *ts = gtk_tree_view_get_selection(tv);
		GList *rows = gtk_tree_selection_get_selected_rows(ts, NULL), *l;
		char mark[MAX_LAYERS + 2] = { 0 };

		for (l = rows; l; l = l->next)
		{
			int r = gtk_tree_path_get_indices(l->data)[0];

			if ((r >= 0) && (r < tot)) mark[tot - 1 - r] = 1; // Rows are backward
		}
		g_list_free_full(rows, (GDestroyNotify)gtk_tree_path_free);
		for (i = 1; i < tot; i++) if (mark[i]) sel[n++] = i;
	}
	if (!n && layer_selected) sel[n++] = layer_selected;
	return (n);
}

/* Show the layers listed in SEL (ascending) as selected in the layers
 * window, the current layer staying where it is; used by the Animation editor
 * to mirror the images picked on its strip */
void layers_select_these(int *sel, int n)
{
	layers_dd *dt;
	GtkTreeSelection *ts;
	int i;

	if (!layers_box_ || cmd_mode || (n < 2)) return;
	dt = GET_DDATA(layers_box_);
	ts = gtk_tree_view_get_selection(GTK_TREE_VIEW(dt->llist[0]));
	gtk_tree_selection_unselect_all(ts);
	for (i = 0; i < n; i++)
	{
		GtkTreePath *p = gtk_tree_path_new_from_indices(layers_total - sel[i], -1);

		gtk_tree_selection_select_path(ts, p);
		gtk_tree_path_free(p);
	}
}

void layer_press_delete()
{
	int sel[MAX_LAYERS + 1], n;

	n = layers_selected_list(sel);
	layers_delete_these(sel, n);
}

/* Delete the layers listed in SEL (ascending, background excluded), after
 * asking; also used by the Animation editor for the images selected there */
void layers_delete_these(int *sel, int n)
{
	char txt[256];
	int k, i, first, seq;

	if (!n) return; // Deleting background is forbidden
	if (n == 1)
		snprintf(txt, 256, __("Do you really want to delete layer %i (%s) ?"),
			sel[0], layer_table[sel[0]].name);
	else snprintf(txt, 256, __("Do you really want to delete these %i layers ?"), n);

	i = alert_box(_("Warning"), txt, _("No"), _("Yes"), NULL);
	if ((i != 2) || (check_for_changes() == 1)) return;

	first = sel[0];
	seq = frames_seq_state();
	layer_copy_from_main(layer_selected);
	for (k = n - 1; k >= 0; k--) // From the top, so the numbers stay valid
	{
		if (blend_src == SRC_LAYER + sel[k]) blend_src = SRC_NORMAL;
		if (seq > 0) frames_seq_close(sel[k]); // The sequence of images closes up
		layer_delete(sel[k]);
	}
	/* The layer just before the first deleted one becomes the current one */
	layer_selected = first - 1;
	if (layer_selected > layers_total) layer_selected = layers_total;
	layer_copy_to_main(layer_selected);
	update_main_with_new_layer();

	layer_refresh_list(layer_selected);
	layers_notify_changed();
	frames_layers_changed();
	if (seq < 0) alert_box(_("Warning"),
		__("The layers have their own timing in the animation, which may now have a gap. Use the reset button of the animation window to put the images back in sequence"), NULL);
}

static void layer_show_position()
{
	layers_dd *dt = GET_DDATA(layers_box_);
	layer_node *t = layer_table + layer_selected;

	dt->lock++;
	cmd_set(dt->xspin, t->x);
	cmd_set(dt->yspin, t->y);
	dt->lock--;
	{
		char txt[64];
		int w = mem_width, h = mem_height;

		snprintf(txt, sizeof(txt), "%i, %i", t->x + w / 2, t->y + h / 2);
		cmd_setv(dt->ctrlbl, txt, LABEL_VALUE);
	}
}

/* Set a layer's opacity from outside the layers window (Animation window)
 * and keep the layers window in sync */
void layer_set_opacity(int l, int op)
{
	if ((l < 0) || (l > layers_total)) return;
	op = op < 1 ? 1 : op > 100 ? 100 : op;
	layer_table[l].opacity = op;
	layers_notify_changed();
	if (layers_box_ && (l == layer_selected))
	{
		layers_dd *dt = GET_DDATA(layers_box_);

		dt->lock++;
		cmd_set(dt->opslider, op);
		dt->lock--;
	}
	repaint_layer(l);
}

void layer_show_trans()
{
	layers_dd *dt = GET_DDATA(layers_box_);

	if (dt->trans != mem_xpm_trans)
	{
		dt->lock++;
		cmd_set(dt->trspin, mem_xpm_trans);
		dt->lock--;
	}
}

void layer_press_centre()
{
	if (!layer_selected) return; // Nothing to do
	layer_table[layer_selected].x = layer_table[0].x +
		layer_table[0].image->image_.width / 2 - mem_width / 2;
	layer_table[layer_selected].y = layer_table[0].y +
		layer_table[0].image->image_.height / 2 - mem_height / 2;
	layer_show_position();
	layers_notify_changed();
	repaint_layers();
}

/* Move a layer to a given position, and show it */
void layer_move_to(int l, int x, int y)
{
	if ((l < 0) || (l > layers_total)) return;
	layer_table[l].x = x;
	layer_table[l].y = y;
	if (l == layer_selected) layer_show_position();
	layers_notify_changed();
	repaint_layers();
}

/* Return 1 if some layers are modified, 2 if some are nameless, 3 if both,
 * 0 if neither */
static int layers_changed_tot()
{
	image_info *image;
	int j, k;

	for (j = k = 0; k <= layers_total; k++) // Check each layer for mem_changed
	{
		if ((k != layer_selected) && !layer_table[k].image) continue;
		image = k == layer_selected ? &mem_image :
			&layer_table[k].image->image_;
		j |= !!image->changed + !image->filename * 2;
	}

	return (j);
}

int layers_any_changed(void)		// Unsaved changes in the layers?
{
	return (!!(layers_changed_tot() + layers_changed));
}

int check_layers_for_changes()		// 1=STOP, 2=IGNORE, -10=NOT CHANGED
{
	if (!(layers_changed_tot() + layers_changed)) return (-10);
	return (alert_box(_("Warning"),
		_("One or more of the layers contains changes that have not been saved.  Do you really want to lose these changes?"),
		_("Cancel Operation"), _("Lose Changes"), NULL));
}

static void layer_update_filename( char *name )
{
	strncpy(layers_filename, name, PATHBUF);
	layers_changed = 1;		// Forces update of titlebar
	layers_notify_unchanged();
	update_titlebar();
}

static void layers_free_all()
{
	layer_node *t;

	frames_close_window();
	frames_defaults();
	if (blend_src > SRC_LAYER + 0) blend_src = SRC_NORMAL;

	if (layers_total && layer_selected)	// Copy over layer 0
	{
		layer_copy_from_main(layer_selected);
		layer_copy_to_main(0);
		layer_selected = 0;
	}

	for (t = layer_table + layers_total; t != layer_table; t--)
	{
		free(t->image->text_rec);
		mem_free_image(&t->image->image_, FREE_ALL);
		free(t->image);
	}
	free(layer_table[0].image->text_rec);
	layer_table[0].image->text_rec = NULL;
	memset(layer_table + 1, 0, sizeof(layer_node) * MAX_LAYERS);
	layers_total = 0;
	layers_filename[0] = 0;
	layers_changed = 0;
}

void string_chop( char *txt )
{
	char *cp = txt + strlen(txt) - 1;

	// Chop off unwanted non ASCII characters at end
	while ((cp - txt >= 0) && ((unsigned char)*cp < 32)) *cp-- = 0;
}

int read_file_num(FILE *fp, char *txt)
{
	int i;

	if (!fgets(txt, 32, fp)) return -987654321;
	sscanf(txt, "%i", &i);

	return i;
}


/* ---- .mtpz : a whole layers composition packed in one ZIP file ---- */

int layers_is_zip_name(const char *name)
{
	size_t l = name ? strlen(name) : 0;

	return (l > 5) && (!g_ascii_strcasecmp(name + l - 5, ".apop") ||
		!g_ascii_strcasecmp(name + l - 5, ".hpop") || // .hpop: read only
		!g_ascii_strcasecmp(name + l - 5, ".mtpz")); // .mtpz: read only
}

/* The extension that compositions are saved with */
int layers_is_apop_name(const char *name)
{
	size_t l = name ? strlen(name) : 0;

	return (l > 5) && !g_ascii_strcasecmp(name + l - 5, ".apop");
}

/* Delete a temporary directory and the plain files in it */
static void tempdir_clean(const char *dir)
{
	GDir *d = g_dir_open(dir, 0, NULL);
	const char *nm;

	if (d)
	{
		while ((nm = g_dir_read_name(d)))
		{
			char *p = g_build_filename(dir, nm, NULL);
			g_remove(p);
			g_free(p);
		}
		g_dir_close(d);
	}
	g_rmdir(dir);
}


/* Render the composition and store it as a PNG of at most 256x256 pixels.
 * Returns 1 if the file was written. A failure is harmless: no preview */
static int layers_preview_png(const char *dir, const char *name)
{
	image_info *image = layer_selected ? &layer_table[0].image->image_ :
		&mem_image;
	int w = image->width, h = image->height, dw, dh, x, y, ok = 0;
	unsigned char *src, *dst = NULL;
	ls_settings settings;
	char *path;

	if ((w < 1) || (h < 1)) return 0;
	src = calloc(1, (size_t)w * h * 3);
	if (!src) return 0;
	view_render_rgb(src, 0, 0, w, h, 1);

	dw = w; dh = h;
	if ((w > 256) || (h > 256))
	{
		int m = w > h ? w : h;
		dw = w * 256 / m; if (dw < 1) dw = 1;
		dh = h * 256 / m; if (dh < 1) dh = 1;
	}
	dst = malloc((size_t)dw * dh * 3);
	if (!dst) goto done;

	/* Box-filter reduction */
	for (y = 0; y < dh; y++)
	{
		int y0 = y * h / dh, y1 = (y + 1) * h / dh;
		if (y1 <= y0) y1 = y0 + 1;
		for (x = 0; x < dw; x++)
		{
			int x0 = x * w / dw, x1 = (x + 1) * w / dw;
			int xx, yy, k, cnt;
			unsigned long sum[3] = {0, 0, 0};

			if (x1 <= x0) x1 = x0 + 1;
			cnt = (x1 - x0) * (y1 - y0);
			for (yy = y0; yy < y1; yy++)
				for (xx = x0; xx < x1; xx++)
					for (k = 0; k < 3; k++)
						sum[k] += src[((size_t)yy * w + xx) * 3 + k];
			for (k = 0; k < 3; k++)
				dst[((size_t)y * dw + x) * 3 + k] = sum[k] / cnt;
		}
	}

	init_ls_settings(&settings, NULL);
	settings.ftype = FT_PNG;
	settings.mode = FS_LAYER_SAVE; // Silent mode
	settings.xpm_trans = -1;
	settings.hot_x = settings.hot_y = -1;
	settings.img[CHN_IMAGE] = dst;
	settings.pal = NULL;
	settings.width = dw;
	settings.height = dh;
	settings.bpp = 3;
	settings.colors = 0;
	path = g_build_filename(dir, name, NULL);
	ok = save_image(path, &settings) >= 0;
	g_free(path);
done:
	free(src);
	free(dst);
	return ok;
}

/* Saving only what changed. The images of the layers as they are in the last
 * .mtpz read or written are known by a fingerprint of their pixels (not by a
 * "changed" flag, which could miss something). At the next save a layer with
 * the same fingerprint takes its PNG from that file instead of encoding it
 * again, which is where nearly all the time goes. The file has to be exactly
 * as it was left (same size and date), else everything is encoded */

typedef struct {
	unsigned long long h;
	int w, ht, bpp;
	char name[48];		// Entry in the archive
} lz_ent;

static struct {
	char *path;
	gint64 size, mtime;
	int n;
	lz_ent e[MAX_LAYERS + 1];
} lz_known;

static char lz_loadnames[MAX_LAYERS + 1][48];	// Entries the layers just loaded came from

static unsigned long long lz_mix(unsigned long long h, const unsigned char *p, size_t n)
{
	size_t i = 0;
	unsigned long long w;

	for (; i + 8 <= n; i += 8)
	{
		memcpy(&w, p + i, 8);
		h = (h ^ w) * 0x9E3779B97F4A7C15ULL;
		h ^= h >> 29;
	}
	for (; i < n; i++) h = (h ^ p[i]) * 0x100000001b3ULL;
	return (h);
}

/* Fingerprint of everything the PNG of a layer holds: size, type, palette,
 * transparent colour and every channel */
static void lz_hash(int l, lz_ent *e)
{
	image_info *im = &layer_table[l].image->image_;
	unsigned long long h = 0xcbf29ce484222325ULL;
	int hdr[5] = { im->width, im->height, im->bpp, im->trans, im->cols }, c;
	size_t px = (size_t)im->width * im->height;

	h = lz_mix(h, (unsigned char *)hdr, sizeof(hdr));
	if (im->bpp == 1) h = lz_mix(h, (unsigned char *)im->pal, im->cols * 3);
	for (c = 0; c < NUM_CHANNELS; c++)
	{
		if (!im->img[c]) continue;
		h = lz_mix(h, (unsigned char *)&c, sizeof(c));
		h = lz_mix(h, im->img[c], c == CHN_IMAGE ? px * im->bpp : px);
	}
	e->h = h;
	e->w = im->width;
	e->ht = im->height;
	e->bpp = im->bpp;
}

static int lz_stat(const char *path, gint64 *size, gint64 *mtime)
{
	GStatBuf sb;

	if (g_stat(path, &sb)) return (FALSE);
	*size = sb.st_size;
	*mtime = sb.st_mtime;
	return (TRUE);
}

/* The file is now the reference: its layers are the present ones. NAMES: the
 * entry of each layer (NULL: "000.png", "001.png" ...) */
static void lz_record(const char *file_name, char names[][48])
{
	int i;

	g_free(lz_known.path);
	lz_known.path = NULL;
	lz_known.n = 0;
	if (!lz_stat(file_name, &lz_known.size, &lz_known.mtime)) return;
	for (i = 0; (i <= layers_total) && (i <= MAX_LAYERS); i++)
	{
		lz_ent *e = lz_known.e + i;

		lz_hash(i, e);
		if (names) snprintf(e->name, sizeof(e->name), "%s", names[i]);
		else snprintf(e->name, sizeof(e->name), "%03d.png", i);
	}
	lz_known.n = i;
	lz_known.path = g_strdup(file_name);
}

/* Is the reference file still the one that was recorded? */
static int lz_valid(void)
{
	gint64 sz, mt;

	return (lz_known.path && lz_stat(lz_known.path, &sz, &mt) &&
		(sz == lz_known.size) && (mt == lz_known.mtime));
}

/* Put in DIR, as FILE, the PNG that the reference file holds for a layer with
 * this fingerprint. TRUE when it was done */
static int lz_reuse(const lz_ent *want, const char *dir, const char *file)
{
	int i;

	for (i = 0; i < lz_known.n; i++)
	{
		lz_ent *e = lz_known.e + i;
		unsigned char *data;
		size_t len;
		char *path;
		FILE *fp;
		int ok;

		if ((e->h != want->h) || (e->w != want->w) || (e->ht != want->ht) ||
			(e->bpp != want->bpp)) continue;
		data = zip_read_file(lz_known.path, e->name, &len);
		if (!data) return (FALSE);
		path = g_build_filename(dir, file, NULL);
		fp = fopen(path, "wb");
		g_free(path);
		if (!fp) { free(data); return (FALSE); }
		ok = fwrite(data, 1, len, fp) == len;
		ok = (fclose(fp) == 0) && ok;
		free(data);
		return (ok);
	}
	return (FALSE);
}

/* The settings of the texts, in the layers file: for each layer that has
 * some, its number, the number of lines and the lines (name=value) */
static void texts_write_file(FILE *fp)
{
	int i, n = 0;

	for (i = 0; i <= layers_total; i++)
		if (layer_table[i].image->text_rec) n++;
	if (!n) return;
	fprintf(fp, "%s\n%i\n%i\n", TXTDATA_HEADER, TXTDATA_VERSION, n);
	for (i = 0; i <= layers_total; i++)
	{
		const char *r = layer_table[i].image->text_rec, *p;
		int m = 1;

		if (!r) continue;
		for (p = r; *p; p++) m += *p == '\n';
		fprintf(fp, "%i\n%i\n%s\n", i, m, r);
	}
}

/* Older files have no such block: the position is restored then */
static void texts_read_file(FILE *fp, int ok)
{
	char tin[300], line[16384];
	long pos = ftell(fp);
	int ver, n, k, i, m, j;

	if (!fgets(tin, 32, fp)) return;
	string_chop(tin);
	if (strcmp(tin, TXTDATA_HEADER))
	{
		fseek(fp, pos, SEEK_SET);
		return;
	}
	ver = read_file_num(fp, tin);
	if ((ver < 1) || (ver > TXTDATA_VERSION)) return;
	n = read_file_num(fp, tin);
	for (k = 0; k < n; k++)
	{
		GString *s = g_string_new(NULL);

		i = read_file_num(fp, tin);
		m = read_file_num(fp, tin);
		if (m < 0) m = 0;
		if (m > 200) m = 200;
		for (j = 0; j < m; j++)
		{
			size_t l;

			if (!fgets(line, sizeof(line), fp)) break;
			l = strlen(line);
			if (l && (line[l - 1] == '\n')) line[l - 1] = 0;
			else while ((l = fgetc(fp)) != '\n' && (l != (size_t)EOF)); // Too long: skip the rest
			if (j) g_string_append_c(s, '\n');
			g_string_append(s, line);
		}
		if (ok && (i >= 0) && (i <= layers_total) && s->len)
		{
			free(layer_table[i].image->text_rec);
			layer_table[i].image->text_rec = strdup(s->str);
		}
		g_string_free(s, TRUE);
	}
}

static int autosave_silent;	// Recovery file: no window, no side effect on the work

static int save_layers_zip(char *file_name)
{
	char *dir = NULL, *path, *names[MAX_LAYERS + 4], *aname = NULL;
	int i, n = 0, res = -1, prog = FALSE, stopped = FALSE, same = 0, can_reuse;
	FILE *fp;

	layer_copy_from_main(layer_selected);
	can_reuse = !autosave_silent && lz_valid();

	dir = g_dir_make_tmp("mtpz-XXXXXX", NULL);
	if (!dir) goto fail;

	/* Description file, same format as the layers text file */
	names[n++] = g_strdup("layers.txt");
	path = g_build_filename(dir, names[0], NULL);
	fp = fopen(path, "w");
	g_free(path);
	if (!fp) goto fail;
	fprintf(fp, "%s\n%i\n%i\n", LAYERS_HEADER, LAYERS_VERSION, layers_total);
	for (i = 0; i <= layers_total; i++)
	{
		layer_node *t = layer_table + i;
		int xpm = t->image->image_.trans;

		names[n++] = g_strdup_printf("%03d.png", i);
		fprintf(fp, "%s\n%s\n%i\n%i\n%i\n%i\n%i\n%i\n", names[n - 1],
			t->name, t->visible, t->x, t->y, xpm >= 0, xpm, t->opacity);
	}
	texts_write_file(fp);
	frames_write_file(fp);
	ani_write_file(fp);
	aname = audio_embed_copy(dir, autosave_silent);
	audio_write_file(fp, file_name, aname);
	if (fclose(fp)) goto fail;

	/* One PNG per layer - all channels are kept by the PNG writer. This is
	 * the slow part, so it has a counter and a STOP button (the steps are
	 * the layers, the preview and the archive) */
	if (!autosave_silent)
	{
		progress_init(_("Saving layers"), 1);
		prog = TRUE;
	}
	for (i = 0; i <= layers_total; i++)
	{
		image_info *im = &layer_table[i].image->image_;
		ls_settings settings;
		char *cnt;
		int r;

		if (prog)
		{
			if (same) cnt = g_strdup_printf(__("Saving layers: %i / %i (%i unchanged)"),
				i + 1, layers_total + 1, same);
			else cnt = g_strdup_printf(__("Saving layers: %i / %i"), i + 1, layers_total + 1);
			progress_text(cnt);
			g_free(cnt);
			if (progress_update((float)i / (layers_total + 2)))
			{
				stopped = TRUE;
				goto fail;
			}
		}

		/* The same pixels as in the file already on the disk: its PNG will do */
		if (can_reuse && (i <= MAX_LAYERS))
		{
			lz_ent fe;

			lz_hash(i, &fe);
			if (lz_reuse(&fe, dir, names[i + 1]))
			{
				same++;
				continue;
			}
		}

		init_ls_settings(&settings, NULL);
		settings.ftype = FT_PNG;
		settings.mode = FS_LAYER_SAVE; // Silent mode
		settings.xpm_trans = im->trans;
		settings.hot_x = layer_table[i].image->state_.xbm_hot_x;
		settings.hot_y = layer_table[i].image->state_.xbm_hot_y;
		memcpy(settings.img, im->img, sizeof(chanlist));
		settings.pal = im->pal;
		settings.width = im->width;
		settings.height = im->height;
		settings.bpp = im->bpp;
		settings.colors = im->cols;
		path = g_build_filename(dir, names[i + 1], NULL);
		r = save_image(path, &settings);
		g_free(path);
		if (r < 0) goto fail;
	}

	/* Small picture of the whole composition, for file browsers */
	if (prog)
	{
		progress_text(__("Writing the file"));
		progress_update((float)(layers_total + 1) / (layers_total + 2));
	}
	if (layers_preview_png(dir, "preview.png")) names[n++] = g_strdup("preview.png");
	if (aname) names[n++] = aname;
	aname = NULL;

	if (zip_write_dir(file_name, dir, names, n)) goto fail;

	/* Recovery file: the work itself is not saved, nothing else changes */
	if (autosave_silent)
	{
		res = 1;
		goto fail;
	}

	/* Everything is saved now */
	for (i = 0; i <= layers_total; i++)
	{
		image_info *im = &layer_table[i].image->image_;

		if (!im->filename) im->filename = strdup(file_name);
		im->changed = 0;
		if (i == layer_selected)
		{
			mem_filename = im->filename;
			mem_changed = 0;
		}
	}
	layer_update_filename(file_name);
	register_file(file_name);
	lz_record(file_name, NULL);	// This file is the reference now
	res = 1;
fail:
	if (prog) progress_end();
	if ((res < 0) && !stopped && !autosave_silent)
	{
		char *c = gtkuncpy(NULL, file_name, 0);
		char *msg = g_strdup_printf(__("Unable to save file: %s"), c);
		alert_box(_("Error"), msg, NULL);
		g_free(msg);
		g_free(c);
	}
	g_free(aname);
	while (n > 0) g_free(names[--n]);
	if (dir)
	{
		tempdir_clean(dir);
		g_free(dir);
	}
	return res;
}

/* The composition a layers file was extracted from: audio paths are relative to it */
static const char *layers_origin;

static int load_layers_zip(char *file_name)
{
	char *dir, *txt;
	int i, res = -1;

	dir = g_dir_make_tmp("mtpz-XXXXXX", NULL);
	if (!dir) return -1;
	if (zip_extract_all(file_name, dir) > 0)
	{
		txt = g_build_filename(dir, "layers.txt", NULL);
		layers_origin = file_name;
		res = load_layers(txt);
		layers_origin = NULL;
		g_free(txt);
	}
	if (res == 1)
	{
		/* The images come from the archive, not from the temporary files */
		for (i = 0; i <= layers_total; i++)
		{
			image_info *im = &layer_table[i].image->image_;
			int same = im->filename && (im->filename == mem_image.filename);

			free(im->filename);
			im->filename = strdup(file_name);
			if (same) mem_image.filename = im->filename;
			im->changed = 0;
		}
		mem_changed = 0;
		layer_update_filename(file_name);
		layer_copy_from_main(layer_selected);
		lz_record(file_name, lz_loadnames);	// Known by what the layers hold
	}
	tempdir_clean(dir);
	g_free(dir);
	return res;
}

int load_layers_any(char *file_name)
{
	return layers_is_zip_name(file_name) ? load_layers_zip(file_name) :
		load_layers(file_name);
}

int load_layers( char *file_name )
{
	layer_node *t;
	layer_image *lim2;
	char tin[300], load_name[PATHBUF], *c;
	int i, j, k, kk;
	int layers_to_read = -1, /*layer_file_version = -1,*/ lfail = 0, lplen = 0;
	long blocks_pos = -1;
	FILE *fp;

	c = strrchr(file_name, DIR_SEP);
	if (c) lplen = c - file_name + 1;

		// Try to save text file, return -1 if failure
	if ((fp = fopen(file_name, "r")) == NULL) goto fail;

	if (!fgets(tin, 32, fp)) goto fail2;

	string_chop( tin );
	if ( strcmp( tin, LAYERS_HEADER ) != 0 ) goto fail2;		// Bad header

	i = read_file_num(fp, tin);
	if ( i==-987654321 ) goto fail2;
//	layer_file_version = i;
	if ( i>LAYERS_VERSION ) goto fail2;		// Version number must be compatible

	i = read_file_num(fp, tin);
	if ( i==-987654321 ) goto fail2;
	layers_to_read = i < MAX_LAYERS ? i : MAX_LAYERS;

	/* !!! Can use lock field instead, but this is the original way */
	cmd_sensitive(GET_WINDOW(layers_box_), FALSE);

	if (layers_total) layers_free_all();	// Remove all current layers if any
	/* Counter: the layers are decoded one by one (no STOP button, the old
	 * layers are already gone) */
	if (layers_to_read >= 1) progress_init(_("Opening layers"), 0);
	for ( i=0; i<=layers_to_read; i++ )
	{
		if (layers_to_read >= 1)
		{
			char *cnt = g_strdup_printf(__("Opening layers: %i / %i"),
				i + 1, layers_to_read + 1);

			progress_text(cnt);
			g_free(cnt);
			progress_update((float)i / (layers_to_read + 1));
		}
		// Read filename, strip end chars & try to load (if name length > 0)
		(void)!fgets(tin, 256, fp);
		string_chop(tin);
		wjstrcat(load_name, PATHBUF, file_name, lplen, tin, NULL);
		k = 1;
		j = detect_image_format(load_name);
		if ((j > 0) && (j != FT_NONE) && (j != FT_LAYERS1))
			k = load_image(load_name, FS_LAYER_LOAD, j) != 1;

		if (k) /* Failure - skip this layer */
		{
			for ( j=0; j<7; j++ ) read_file_num(fp, tin);
			lfail++;
			continue;
		}

		/* Update image variables after load */
		t = layer_table + layers_total;
		lim2 = t->image;
		if (layers_total <= MAX_LAYERS) snprintf(lz_loadnames[layers_total], 48, "%s", tin);
		// !!! No old name so no fuss with saving it
		lim2->image_.filename = strdup(load_name);

		(void)!fgets(tin, 256, fp);
		string_chop(tin);
		strncpy0(t->name, tin, LAYER_NAMELEN);

		k = read_file_num(fp, tin);
		t->visible = k > 0;

		t->x = read_file_num(fp, tin);
		t->y = read_file_num(fp, tin);

		kk = read_file_num(fp, tin);
		k = read_file_num(fp, tin);
		lim2->image_.trans = kk <= 0 ? -1 : k < 0 ? 0 : k > 255 ? 255 : k;

		k = read_file_num(fp, tin);
		t->opacity = k < 1 ? 1 : k > 100 ? 100 : k;
		t->delay = t->tr_n = t->tr_mode = t->tr_ease = 0;
		t->ar_start = t->ar_dur = t->ar_pose = t->ar_x = t->ar_y = t->ar_op = t->ar_ease = t->ar_sc = t->ar_zm = t->ar_delay = t->ar_end = t->ar_rs = t->ar_rsset = t->ar_rt = 0; memset(t->wp, 0, sizeof(t->wp));

		init_istate(&lim2->state_, &lim2->image_);
		if (!layers_total++) layer_copy_to_main(0); // Update mem_state
	}
	if (layers_total) layers_total--;
	if (layers_to_read >= 1) progress_end();

	/* Read in animation data - only if all layers loaded OK
	 * (to do otherwise is likely to result in SIGSEGV) */
	blocks_pos = ftell(fp);	// The audio block is looked for from here, whatever the others held
	texts_read_file(fp, !lfail);
	if (!lfail) frames_read_file(fp);
	if (!lfail) ani_read_file(fp);
	if (!lfail)
	{
		char *sd = g_path_get_dirname(file_name);

		if (blocks_pos >= 0) fseek(fp, blocks_pos, SEEK_SET);
		audio_read_file(fp, layers_origin ? layers_origin : file_name,
			layers_origin ? sd : NULL);
		g_free(sd);
	}
	fclose(fp);

	layer_refresh_list(layers_total);
	cmd_sensitive(GET_WINDOW(layers_box_), TRUE);
	layer_update_filename( file_name );

	if (lfail) /* There were failures */
	{
		snprintf(tin, 300, __("%d layers failed to load"), lfail);
		alert_box(_("Error"), tin, NULL);
	}

	return 1;		// Success
fail2:
	fclose(fp);
fail:
	return -1;
}

/* Set by the video import just before load_to_layers(): the first image of the
 * video is layer 0 (no black background layer) and the animation is set to one
 * image per layer, with the delay of the video */
int layers_video_load = FALSE;
int layers_video_bg = 0;	/* Extra empty layer: 0 none, 1 = layer 0, 2 = on top */

int load_to_layers(char *file_name, int ftype, int ani_mode)
{
	char tail[32], *buf;
	image_frame *frm;
	image_info *image;
	image_state *state;
	layer_node *t;
	layer_image *lim;
	frameset fset;
	int anim = ani_mode > ANM_PAGE;
	int i, j, l, res, res0;
	int vid = layers_video_load && (ani_mode > ANM_PAGE);
	int vbg = vid && (layers_video_bg == 1);	/* Layer 0 is an empty layer */
	int vtop = vid && (layers_video_bg == 2);	/* An empty layer on top */

	layers_video_load = FALSE;
	layers_video_bg = 0;

	/* !!! Can use lock field instead, but this is the original way */
	cmd_sensitive(GET_WINDOW(layers_box_), FALSE);

	/* Remove old layers, load new frames */
	if (layers_total) layers_free_all();	// Remove all current layers
	res = res0 = load_frameset(&fset, ani_mode, file_name, FS_LAYER_LOAD, ftype);

	if (!fset.cnt) /* Failure - we have no image */
	{
		if (res == FILE_LIB_ERROR) res = -1; // Failure is complete
	}
	else /* Got some frames - convert into layers */
	{
		l = 0; // Start from layer 0
		if (anim && !vid) /* Animation */
		{
			int x0, y0, x1, y1, x, y;

			frm = fset.frames;
			/* Calculate a bounding box for the anim */
			x1 = (x0 = frm->x) + frm->width;
			y1 = (y0 = frm->y) + frm->height;
			for (i = 1; i < fset.cnt; i++)
			{
				frm++;
				x = frm->x; if (x0 > x) x0 = x;
				x += frm->width; if (x1 < x) x1 = x;
				y = frm->y; if (y0 > y) y0 = y;
				y += frm->height; if (y1 < y) y1 = y;
			}
			/* Create an empty indexed background of that size */
			do_new_one(x1 - x0, y1 - y0, 256, mem_pal_def, 1, FALSE);
			/* Remember the offsets */
			layer_table[0].x = x0;
			layer_table[0].y = y0;
			l = 1; // Frames start from layer 1
		}
		else if (vbg) /* Video: an empty layer 0 of the size of the images */
		{
			if (mem_new(fset.frames[0].width, fset.frames[0].height, 3, CMASK_IMAGE))
			{
				res = FILE_MEM_ERROR;
				mem_free_frames(&fset);
				layer_refresh_list(layer_selected);
				cmd_sensitive(GET_WINDOW(layers_box_), TRUE);
				return (res);
			}
			new_image_fill();
			layer_copy_from_main(0);
			layer_table[0].visible = TRUE;
			layer_table[0].opacity = 100;
			l = 1;	// The images start from layer 1
		}

		for (i = 0; i < fset.cnt; i++ , l++)
		{
			frm = fset.frames + i;

			t = layer_table + l;
			res = FILE_MEM_ERROR;
			if (!l) // Layer 0 aka current image
			{
				if (mem_new(frm->width, frm->height, frm->bpp, 0))
					break;
				layer_copy_from_main(0);
			}
			else
			{
				if (!(t->image = alloc_layer(frm->width, frm->height,
					frm->bpp, 0, NULL))) break;
			}
			res = res0;
			lim = t->image;
			t->visible = TRUE; /* animated imports: all frames visible (batch ops, no manual ticking) */
			t->opacity = 100;
			t->delay = (anim && (frm->delay > 0)) ? frm->delay * 10 : 0;
			t->tr_n = t->tr_mode = t->tr_ease = 0;
			t->ar_start = t->ar_dur = t->ar_pose = t->ar_x = t->ar_y = t->ar_op = t->ar_ease = t->ar_sc = t->ar_zm = t->ar_delay = t->ar_end = t->ar_rs = t->ar_rsset = t->ar_rt = 0; memset(t->wp, 0, sizeof(t->wp));
			if (vid) /* One image per layer: layer 0 is image 1, layer k image k + 1 */
			{
				t->ar_start = vbg ? l : l + 1;
				t->ar_dur = 1;
			}
			image = &lim->image_; state = &lim->state_;

			/* Move frame data to image */
			memcpy(image->img, frm->img, sizeof(chanlist));
			memset(frm->img, 0, sizeof(chanlist));
			image->trans = frm->trans;
			mem_pal_copy(image->pal, frm->pal ? frm->pal :
				fset.pal ? fset.pal : mem_pal_def);
			image->cols = frm->cols;
			t->x = frm->x; t->y = frm->y;
			/* Layered files (PSD): name, opacity, visibility */
			if (frm->opac > 0) t->opacity = frm->opac - 1;
			if (frm->flags & FM_HIDDEN) t->visible = FALSE;
			if (frm->name[0])
			{
				strncpy(t->name, frm->name, LAYER_NAMELEN - 1);
				t->name[LAYER_NAMELEN - 1] = '\0';
			}
			update_undo(image);

			/* Create a name for this frame */
			sprintf(tail, ".%03d", i);
			// !!! No old name so no fuss with saving it
			image->filename = tailed_name(NULL, file_name, tail, PATHBUF);

			init_istate(state, image);
			if (!l) layer_copy_to_main(0); // Update everything
		}
		layers_total = l ? l - 1 : 0;

		if (vid)
		{
			/* Animation: every layer, background included, in sequence */
			preserved_gif_delay = ani_gif_delay = fset.frames[0].delay;
			memset(ani_cycle_table, 0, sizeof(ani_cycle_table));
			j = vbg ? 1 : 0;	/* First image */
			ani_frame1 = ani_cycle_table[0].frame0 = j;
			ani_frame2 = ani_cycle_table[0].frame1 = l - 1;
			ani_cycle_table[0].len = l - j;
			for (; j < l; j++)
			{
				unsigned char *cp = layer_table[j].image->ani_.cycles;
				cp[0] = 1; // Cycle # + 1
				cp[1] = j - (vbg); // Position
			}
			/* "Layers stay" editor: one image per layer, delay of the video */
			frames_cn_set(l - (vbg) > STAY_MAX_IMAGES ? STAY_MAX_IMAGES : l - (vbg), "video import");
			if (fset.frames[0].delay > 0) frames_cdelay = fset.frames[0].delay * 10;
			layer_table[0].visible = TRUE;
			if (vtop && (layers_total < MAX_LAYERS) &&
				layer_add(fset.frames[0].width, fset.frames[0].height, 3, 0, NULL, CMASK_IMAGE))
			{
				/* Empty layer above the images, outside of the sequence: black is its
				 * transparent colour, so the video stays visible */
				layer_table[layers_total].image->image_.trans = 0;
				layer_table[layers_total].visible = TRUE;
				layer_table[layers_total].opacity = 100;
			}
		}
		else if (anim)
		{
// !!! These legacy things need be replaced by a per-layer field
			preserved_gif_delay = ani_gif_delay = fset.frames[0].delay;

			/* Clear stale cycles */
			memset(ani_cycle_table, 0, sizeof(ani_cycle_table));
			/* Build animation cycle for these layers */
			ani_frame1 = ani_cycle_table[0].frame0 = 1;
			ani_frame2 = ani_cycle_table[0].frame1 = l - 1;
			ani_cycle_table[0].len = l - 1;
			for (j = 1; j < l; j++)
			{
				unsigned char *cp = layer_table[j].image->ani_.cycles;
				cp[0] = 1; // Cycle # + 1
				cp[1] = j - 1; // Position
			}

			/* Display 1st layer in sequence */
			layer_table[1].visible = TRUE;
			layer_copy_from_main(0);
			layer_copy_to_main(layer_selected = 1);
		}
		update_main_with_new_layer();
	}
	mem_free_frames(&fset);

	layer_refresh_list(layer_selected);
	cmd_sensitive(GET_WINDOW(layers_box_), TRUE);

	/* Name change so that layers file would not overwrite the source */
	buf = tailed_name(NULL, file_name, ".txt", PATHBUF);
	layer_update_filename(buf);

	free(buf);
	return (res);
}

/* Put the layers of a layered file (PSD, XCF) on top of the current ones.
 * Returns 0 if at least one was added, 1 if nothing was */
int layers_add_file(char *file_name, int ftype)
{
	char tail[32];
	frameset fset;
	image_frame *frm;
	image_info *image;
	layer_node *t;
	layer_image *lim;
	int i, added = 0;

	load_frameset(&fset, ANM_PAGE, file_name, FS_LAYER_LOAD, ftype);
	for (i = 0; i < fset.cnt; i++)
	{
		frm = fset.frames + i;
		if (layers_total >= MAX_LAYERS) break;
		if (!layer_add(0, 0, 1, 0, mem_pal_def, 0)) break;
		t = layer_table + layers_total;
		lim = t->image;
		image = &lim->image_;
		image->width = frm->width;
		image->height = frm->height;
		image->bpp = frm->bpp;
		memcpy(image->img, frm->img, sizeof(chanlist));
		memset(frm->img, 0, sizeof(chanlist));
		image->trans = frm->trans;
		mem_pal_copy(image->pal, frm->pal ? frm->pal :
			fset.pal ? fset.pal : mem_pal_def);
		image->cols = frm->cols;
		t->x = frm->x; t->y = frm->y;
		t->visible = !(frm->flags & FM_HIDDEN);
		if (frm->opac > 0) t->opacity = frm->opac - 1;
		if (frm->name[0])
		{
			strncpy(t->name, frm->name, LAYER_NAMELEN - 1);
			t->name[LAYER_NAMELEN - 1] = '\0';
		}
		update_undo(image);
		init_istate(&lim->state_, image);
		sprintf(tail, ".%03d", i);
		image->filename = tailed_name(NULL, file_name, tail, PATHBUF);
		added++;
	}
	mem_free_frames(&fset);
	if (!added) return (1);

	layer_refresh_list(layers_total);
	layers_notify_changed();
	update_main_with_new_layer();
	return (0);
}

/* Several image files at once: each one becomes a layer (the first one is
 * layer 0), named after its file without the extension. Only the first image
 * of a multi-image file is taken. Returns how many were loaded */
int load_images_to_layers(char **names, int nf)
{
	int i, l = 0, fail = 0;

	set_image(FALSE);
	/* One window with a counter (and STOP) instead of one flicker per image */
	progress_init(_("Opening the images"), 1);
	load_batch_silent = TRUE;
	for (i = 0; (i < nf) && (l <= MAX_LAYERS); i++)
	{
		char nm[LAYER_NAMELEN], *dot, *base = strrchr(names[i], DIR_SEP);
		int ftype, res, lay;

		{
			char *cnt = g_strdup_printf(__("Image %i / %i"), i + 1, nf);

			progress_text(cnt);
			g_free(cnt);
			if (progress_update((float)i / nf)) break;
		}

		ftype = detect_image_format(names[i]);
		if ((ftype < 0) || (ftype == FT_NONE)) { fail++; continue; }

		if (!l) /* The first one replaces everything */
		{
			if (layers_total) layers_free_all();
			res = load_image(names[i], FS_PNG_LOAD, ftype);
			lay = 0;
		}
		else /* The others are added as layers (as when files are dropped) */
		{
			if (!layer_add(0, 0, 1, 0, mem_pal_def, 0)) { fail++; break; }
			res = load_image(names[i], FS_LAYER_LOAD, ftype);
			lay = layers_total;
			if ((res != 1) && (res != FILE_HAS_FRAMES) && (res != FILE_HAS_ANIM))
			{
				layer_delete(layers_total);
				fail++;
				continue;
			}
		}
		if ((res != 1) && (res != FILE_HAS_FRAMES) && (res != FILE_HAS_ANIM))
			{ fail++; continue; }
		set_new_filename(lay, names[i]);
		layer_table[lay].visible = TRUE;

		/* Name of the layer: the file name without its extension */
		base = base ? base + 1 : names[i];
		strncpy0(nm, base, LAYER_NAMELEN);
		dot = strrchr(nm, '.');
		if (dot && (dot != nm)) *dot = '\0';
		strncpy0(layer_table[lay].name, nm, LAYER_NAMELEN);
		l++;
	}
	load_batch_silent = FALSE;
	progress_end();

	if (l)
	{
		char *buf;

		update_main_with_new_layer();
		layer_refresh_list(0);
		buf = tailed_name(NULL, names[0], ".txt", PATHBUF);
		layer_update_filename(buf);
		free(buf);
		layers_notify_changed();
		frames_layers_changed();
	}
	set_image(TRUE);
	if (fail)
	{
		char *msg = g_strdup_printf(__("%i file(s) could not be opened"), fail);

		alert_box(_("Error"), msg, NULL);
		g_free(msg);
	}
	return (l);
}

int layer_save_composite(char *fname, ls_settings *settings)
{
	image_info *image;
	unsigned char *layer_rgb;
	int w, h, res = 0, tf = comp_need_alpha(settings->ftype);

	image = layer_selected ? &layer_table[0].image->image_ : &mem_image;
	w = image->width;
	h = image->height;
	layer_rgb = calloc(1, w * h * (3 + !!tf));
	if (layer_rgb)
	{
		view_render_rgb(layer_rgb, 0, 0, w, h, 1);	// Render layer
		if (tf)
		{
			unsigned char *alpha = layer_rgb + w * h * 3;
			collect_alpha(alpha, w, h);
			mem_demultiply(layer_rgb, alpha, w * h, 3);
			settings->img[CHN_ALPHA] = alpha;
		}
		settings->img[CHN_IMAGE] = layer_rgb;
		settings->width = w;
		settings->height = h;
		settings->bpp = 3;
		if (layers_total) /* Remember global offset */
		{
			settings->x = layer_table[0].x;
			settings->y = layer_table[0].y;
		}
		/* Set up palette to go with transparency */
		if (settings->xpm_trans >= 0)
		{
			settings->pal = image->pal;
			settings->colors = image->cols;
		}
		res = save_image(fname, settings);
		free( layer_rgb );
	}
	else memory_errors(1);

	return res;
}

void layer_add_composite()
{
	layer_image *lim;
	image_info *image = layer_selected ? &layer_table[0].image->image_ :
		&mem_image;
	unsigned char **img;
	int w = image->width, h = image->height;

	if (layers_total >= MAX_LAYERS) return;
	if (layer_add(w, h, 3, image->cols, image->pal,
		comp_need_alpha(FT_NONE) ? CMASK_RGBA : CMASK_IMAGE))
	{
		/* Render to an invisible layer */
		layer_table[layers_total].visible = FALSE;
		lim = layer_table[layers_total].image;
		img = lim->image_.img;
		view_render_rgb(img[CHN_IMAGE], 0, 0, w, h, 1);
		/* Add alpha if wanted */
		if (img[CHN_ALPHA])
		{
			collect_alpha(img[CHN_ALPHA], w, h);
			mem_demultiply(img[CHN_IMAGE], img[CHN_ALPHA], w * h, 3);
		}
		/* Copy background's transparency and position */
		lim->image_.trans = image->trans;
		layer_table[layers_total].x = layer_table[0].x;
		layer_table[layers_total].y = layer_table[0].y;
		/* Activate the result */
		layer_show_new();
	}
	else memory_errors(1);
}

int save_layers( char *file_name )		// Compositions are saved as .mtpz
{
	return save_layers_zip(file_name);
}

void layer_press_save()
{
	/* An old layers text file is never overwritten: it gets converted */
	if (layers_is_zip_name(layers_filename)) save_layers(layers_filename);
	else file_selector(FS_LAYER_SAVE);
}

void layer_press_remove_all()
{
	int i = check_layers_for_changes();

	if (i < 0) i = alert_box(_("Warning"),
		_("Do you really want to delete all of the layers?"),
		_("No"), _("Yes"), NULL);
	if (i != 2) return;

	layers_free_all();

	layer_refresh_list(0);
	update_main_with_new_layer();
	frames_layers_changed();
}

/* Close the whole composition, without asking (the caller has warned) */
void layers_close_all()
{
	if (!layers_total) return;
	layers_free_all();
	layer_refresh_list(0);
	update_main_with_new_layer();
	frames_layers_changed();
}

static int layers_sel_marks(char *mark);

/* Layers selected when the mouse button went down in the list: the click on
 * a check box also changes the selection, before the box toggles */
static char press_mark[MAX_LAYERS + 2];
static int press_n, press_restore;

static gboolean layer_list_press(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
	press_n = layers_sel_marks(press_mark);
	return (FALSE);
}

static gboolean layer_list_release(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
	/* The release of the click is what collapses a multiple selection to the
	 * clicked row; after a box was toggled for all of it, put it back */
	if (press_restore && press_n)
	{
		GtkTreeSelection *ts = gtk_tree_view_get_selection(GTK_TREE_VIEW(w));
		int i;

		for (i = 0; i <= layers_total; i++)
		{
			GtkTreePath *tp;

			if (!press_mark[i]) continue;
			tp = gtk_tree_path_new_from_indices(layers_total - i, -1);
			gtk_tree_selection_select_path(ts, tp);
			gtk_tree_path_free(tp);
		}
	}
	press_restore = FALSE;
	press_n = 0;
	return (FALSE);
}

static void layer_tog_visible(layers_dd *dt, void **wdata, int what,
	void **where, void *xdata)
{
	int i, row = (int)xdata, v;

	/* !!! Column is self-reading */
	if (dt->lock) return;
	layers_notify_changed();
	/* The box of a selected layer sets all the selected layers alike */
	if ((press_n >= 2) && (row >= 0) && (row <= layers_total) && press_mark[row])
	{
		v = layer_table[row].visible;
		for (i = 0; i <= layers_total; i++)
		{
			if (!press_mark[i] || (layer_table[i].visible == v)) continue;
			layer_table[i].visible = v;
			cmd_setv(dt->llist, (void *)i, LISTCC_RESET_ROW);
		}
		press_restore = TRUE; // See layer_list_release()
		repaint_layers();
		frames_layers_changed();
		return;
	}
	repaint_layer(row); // !!! row passed in there
}

static void layer_inputs_changed(layers_dd *dt, void **wdata, int what,
	void **where)
{
	layer_node *t = layer_table + layer_selected;
	void *cause;
	int dx, dy;

	cause = cmd_read(where, dt);
	if (cause == &show_layers_main)
	{
		update_stuff(UPD_RENDER);
		return;
	}
	if (dt->lock) return;

	layers_notify_changed();

	if (cause == &dt->lname) // Name entry
	{
		strncpy0(t->name, dt->lname, LAYER_NAMELEN);
		cmd_setv(dt->llist, (void *)layer_selected, LISTCC_RESET_ROW);
	}
	else if ((cause == &dt->x) || (cause == &dt->y)) // Position spin
	{
		dx = dt->x - t->x;
		dy = dt->y - t->y;
		if (dx | dy) move_layer_relative(layer_selected, dx, dy);
		frames_refresh();
	}
	else if (cause == &dt->opacity) // Opacity slider
	{
		t->opacity = dt->opacity;
		repaint_layer(layer_selected);
		frames_refresh();
	}
	else if (cause == &dt->vis) // Scripted visibility toggle
	{
		t->visible = dt->vis;
		cmd_setv(dt->llist, (void *)layer_selected, LISTCC_RESET_ROW);
		repaint_layer(layer_selected);
	}
	else /* if (cause == &dt->trans) */ // Transparency spin
	{
		mem_set_trans(dt->trans);
	}
}

void layer_choose(int l)	// Select a new layer from the list
{
	if ((l <= layers_total) && (l >= 0) && (l != layer_selected))
	{
		layers_dd *dt = GET_DDATA(layers_box_);
		cmd_set(dt->llist, l);
	}
}

void layer_step(int d)	// Previous/next layer, even with the layers window hidden
{
	if (layers_total > 0) layer_choose(layer_selected + d);
}

int vid_mem_mb = 170;	// Preference: memory (MB) the layers of an imported video may use
int share_colours;	// Preference: A/B colours and patterns common to all RGB layers

static void layer_select(layers_dd *dt, void **wdata, int what, void **where)
{
	extern void toolbar_update_settings(), toolbar_sync_channel_buttons();
	layer_node *t;
	int j;

	cmd_read(where, dt);
	if (dt->lock) return; // Paranoia

	j = dt->nlayer;
	if (j > layers_total) return; // Paranoia

	dt->lock++;
	if (j != layer_selected) /* Move data before doing anything else */
	{
		/* hide_image itself is a macro (memory.h: "#define hide_image
		 * mem_state.iover"), not a plain variable - no extern needed,
		 * already usable directly since memory.h is included above. */
		extern int channel_dis[NUM_CHANNELS];
		layer_node *old = layer_table + layer_selected, *new = layer_table + j;

		/* Save the outgoing layer's own "neutralize" toggle state
		 * (RGB/Alpha/Selection/Mask) before switching away - these
		 * used to be plain globals, shared (and left stale-looking)
		 * across every layer; now each layer remembers its own. */
		old->chan_dis[CHN_IMAGE] = hide_image;
		old->chan_dis[CHN_ALPHA] = channel_dis[CHN_ALPHA];
		old->chan_dis[CHN_SEL] = channel_dis[CHN_SEL];
		old->chan_dis[CHN_MASK] = channel_dis[CHN_MASK];

		/* Option "common colours and patterns": remember the A/B
		 * colours and patterns of the layer being left (RGB only -
		 * indexed colours are palette numbers, meaningless across
		 * layers with different palettes) */
		int share = share_colours && (mem_img_bpp == 3);
		png_color sa = mem_col_A24, sb = mem_col_B24;
		int sp = mem_tool_pat, spb = mem_tool_pat_B;

		layer_copy_from_main(layer_selected);
		layer_copy_to_main(layer_selected = j);
		if (share && (mem_img_bpp == 3))
		{
			mem_col_A24 = sa;
			mem_col_B24 = sb;
			mem_tool_pat = sp;
			mem_tool_pat_B = spb;
		}
		update_main_with_new_layer();
		update_titlebar();
		if (share && (mem_img_bpp == 3)) update_stuff(UPD_PAT);

		/* Restore the newly-selected layer's own saved state. */
		hide_image = new->chan_dis[CHN_IMAGE];
		channel_dis[CHN_ALPHA] = new->chan_dis[CHN_ALPHA];
		channel_dis[CHN_SEL] = new->chan_dis[CHN_SEL];
		channel_dis[CHN_MASK] = new->chan_dis[CHN_MASK];

		/* The new layer may have a different active channel (RGB/
		 * Alpha/Selection/Mask) than the one just left - keep the
		 * toolbar's channel radio buttons, the Channels menu, and the
		 * Settings tab's channel-value row all in sync with it. */
		toolbar_sync_channel_buttons();
		toolbar_update_settings();
	}

	t = layer_table + j;
	cmd_setv(dt->nmentry, t->name, ENTRY_VALUE);
	cmd_sensitive(dt->ltb_raise, j < layers_total);
	cmd_sensitive(dt->ltb_lower, j);
	cmd_sensitive(dt->ltb_del, j);
	cmd_sensitive(dt->ltb_center, j);
	// Disable new/duplicate if we have max layers
	cmd_sensitive(dt->ltb_new, layers_total < MAX_LAYERS);
	cmd_sensitive(dt->ltb_dup, layers_total < MAX_LAYERS);

	cmd_set(dt->opslider, t->opacity);
	layer_show_position();
	layer_show_trans();

	dt->lock--;
	frames_layer_selected(j);
}



void pressed_paste_layer()
{
	layer_image *lim;
	unsigned char *dest;
	int i, j, k, chan = mem_channel, cmask = CMASK_IMAGE;

	if (layers_total >= MAX_LAYERS)
	{
		alert_box(_("Error"), _("You cannot add any more layers."), NULL);
		return;
	}

	/* No way to put RGB clipboard into utility channel */
	if (mem_clip_bpp == 3) chan = CHN_IMAGE;

	if ((mem_clip_alpha || mem_clip_mask) && !channel_dis[CHN_ALPHA])
		cmask = CMASK_RGBA;
	cmask |= CMASK_FOR(chan);

	if (!layer_add(mem_clip_w, mem_clip_h, mem_clip_bpp, mem_cols, mem_pal,
		cmask)) return; // Failed

	layer_table[layers_total].x = layer_table[layer_selected].x + mem_clip_x;
	layer_table[layers_total].y = layer_table[layer_selected].y + mem_clip_y;
	lim = layer_table[layers_total].image;

	lim->state_ = mem_state;
	lim->state_.channel = chan;

	j = mem_clip_w * mem_clip_h;
	memcpy(lim->image_.img[chan], mem_clipboard, j * mem_clip_bpp);

	/* Image channel with alpha */
	dest = lim->image_.img[CHN_ALPHA];
	if (dest && (chan == CHN_IMAGE))
	{
		/* Fill alpha channel */
		if (mem_clip_alpha) memcpy(dest, mem_clip_alpha, j);
		else memset(dest, 255, j);
	}

	/* Image channel with mask */
	if (mem_clip_mask && (chan == CHN_IMAGE))
	{
		/* Mask image - fill unselected part with color A */
		dest = lim->image_.img[CHN_IMAGE];
		k = mem_clip_bpp == 1 ? mem_col_A : mem_col_A24.red;
		for (i = 0; i < j; i++ , dest += mem_clip_bpp)
		{
			if (mem_clip_mask[i]) continue;
			dest[0] = k;
			if (mem_clip_bpp == 1) continue;
			dest[1] = mem_col_A24.green;
			dest[2] = mem_col_A24.blue;
		}
	}

	/* Utility channel with mask */
	dest = lim->image_.img[CHN_ALPHA];
	if (chan != CHN_IMAGE) dest = lim->image_.img[chan];
	if (dest && mem_clip_mask)
	{
		/* Mask the channel */
		for (i = 0; i < j; i++)
		{
			k = dest[i] * mem_clip_mask[i];
			dest[i] = (k + (k >> 8) + 1) >> 8;
		}
	}

	set_new_filename(layers_total, NULL);

	layer_show_new();
}

/* Move a layer & update window labels */
void move_layer_relative(int l, int change_x, int change_y)
{
	image_info *image = l == layer_selected ? &mem_image :
		&layer_table[l].image->image_;
	int upd = 0;

	layer_table[l].x += change_x;
	layer_table[l].y += change_y;

	layers_notify_changed();
	if (l == layer_selected)
	{
		layer_show_position();
		// All layers get moved while the current one stays still
		if (show_layers_main) upd |= UPD_RENDER;
	}
	// All layers get moved while the background stays still
	if (l == 0) upd |= UPD_VIEW;

	lr_update_area(l, change_x < 0 ? 0 : -change_x, change_y < 0 ? 0 : -change_y,
		image->width + abs(change_x), image->height + abs(change_y));
	if (upd) update_stuff(upd);
}

static void layer_bar_click(layers_dd *dt, void **wdata, int what, void **where)
{
	int act_m = TOOL_ID(where);

	action_dispatch(act_m >> 16, (act_m & 0xFFFF) - 0x8000, TRUE, FALSE);
}

/* Genuinely does nothing - these buttons are purely decorative icons
 * replacing what used to be plain text labels (Layer Name/Position/
 * Transparent Colour); TLBUTTON (a plain GtkButton, not a toolbar item)
 * needs *some* handler, but no click behaviour was asked for. */
static void layer_label_noop(layers_dd *dt, void **wdata, int what, void **where)
{
}

static gboolean layer0_tooltip(GtkWidget *w, gint x, gint y, gboolean kbd,
	GtkTooltip *tip, gpointer data)
{
	GtkTreeModel *tm;
	GtkTreePath *path = NULL;
	gint bx, by;
	int r;

	gtk_tree_view_convert_widget_to_bin_window_coords(GTK_TREE_VIEW(w), x, y, &bx, &by);
	if (!gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), bx, by, &path, NULL, NULL, NULL))
		return (FALSE);
	r = gtk_tree_path_get_indices(path)[0];
	gtk_tree_path_free(path);
	tm = gtk_tree_view_get_model(GTK_TREE_VIEW(w));
	if (r != gtk_tree_model_iter_n_children(tm, NULL) - 1) return (FALSE);
	gtk_tooltip_set_text(tip, __("Layer 0 (background): its size sets the size "
		"of the final composition. It cannot be deleted."));
	return (TRUE);
}

#define WBbase layers_dd
static void *layers_code[] = {
	TOPVBOX,
	SCRIPTED, BORDER(SCROLL, 0), BORDER(LISTCC, 0),
	XSCROLL(1, 1), // auto/auto
	WLIST,
	IDXCOLUMN(0, 1, 40, 1), // center
	XTXTCOLUMNv(layer_table[0].name, sizeof(layer_table[0]), 0, 0), // left
	TXTCOLUMNv(layer_table[0].kind, sizeof(layer_table[0]), 0, 0), // RGB / Idx
	CHKCOLUMNv(layer_table[0].visible, sizeof(layer_table[0]), 0, 0,
		layer_tog_visible),
	REF(llist), LISTCCHr(nlayer, lnum, MAX_LAYERS + 1, layer_select), TRIGGER,
	BORDER(TOOLBAR, 0),
	TOOLBAR(layer_bar_click),
	REF(ltb_new), TBBUTTON(_("New Layer"), XPM_ICON(new),
		ACTMOD(ACT_LR_ADD, LR_NEW)),
	REF(ltb_raise), TBBUTTON(_("Raise"), XPM_ICON(up),
		ACTMOD(ACT_LR_SHIFT, 1)),
	REF(ltb_lower), TBBUTTON(_("Lower"), XPM_ICON(down),
		ACTMOD(ACT_LR_SHIFT, -1)),
	REF(ltb_dup), TBBUTTON(_("Duplicate Layer"), XPM_ICON(copy),
		ACTMOD(ACT_LR_ADD, LR_DUP)),
	REF(ltb_center), TBBUTTON(_("Centralise Layer"), XPM_ICON(centre),
		ACTMOD(ACT_LR_CENTER, 0)),
	REF(ltb_del), TBBUTTON(_("Delete Layer(s)"), XPM_ICON(cut),
		ACTMOD(ACT_LR_DEL, 0)),
	TBSPACE,
	REF(ltb_comp), TBBUTTON(_("Composite to New Layer"), XPM_ICON(composite),
		ACTMOD(ACT_LR_ADD, LR_COMP)),
	REF(ltb_savecomp), TBBUTTON(_("Save Composite Image ..."), XPM_ICON(save),
		ACTMOD(DLG_FSEL, FS_COMPOSITE_SAVE)),
	TBSPACE,
	TBBUTTON(_("Select All Layers"), XPM_ICON(laysel),
		ACTMOD(ACT_LR_SELECT, 0)),
	/* "Remove All Layers" button: no longer needed, now that several layers can
	 * be selected and deleted together (the code is kept)
	REF(ltb_delall), TBBUTTON(_("Remove All Layers"), XPM_ICON(deleteall),
		ACTMOD(ACT_LR_DEL, 1)),
	*/
	WDONE,
	TABLEs(3, 5, 2),
	BORDER(LABEL, 0), BORDER(ENTRY, 0),
	BORDER(SPIN, 0), BORDER(SPINSLIDE, 0),
	REF(lbl_name), TLBUTTON(_("Layer Name"), layer_label_noop, 0, 0),
	REF(nmentry), MINWIDTH(70), TLENTRY(lname, LAYER_NAMELEN - 1, 1, 0, 2),
	EVENT(CHANGE, layer_inputs_changed),
	REF(lbl_pos), TLBUTTON(_("Position"), layer_label_noop, 0, 1),
	REF(xspin), TLSPIN(x, -MAX_WIDTH, MAX_WIDTH, 1, 1),
	EVENT(CHANGE, layer_inputs_changed), OPNAME("X"),
	REF(yspin), TLSPIN(y, -MAX_HEIGHT, MAX_HEIGHT, 2, 1),
	EVENT(CHANGE, layer_inputs_changed), OPNAME("Y"),
	REF(lbl_opac), TLBUTTON(_("Opacity"), layer_label_noop, 0, 2),
	REF(opslider), TLSPINSLIDExl(opacity, 0, 100, 1, 2, 2),
	EVENT(CHANGE, layer_inputs_changed),
	REF(lbl_trans), TLBUTTON(_("Transparent Colour"), layer_label_noop, 0, 3),
	REF(trspin), TLSPIN(trans, -1, 255, 2, 3),
	EVENT(CHANGE, layer_inputs_changed),
	uCHECK("Visible", vis), EVENT(SCRIPT, layer_inputs_changed),
	/* The animation window gives the centre: shown here too */
	TLLABELx(_("Layer centre"), 0, 4, 0, 0, 0),
	REF(ctrlbl), TLLABELxr(" ", 1, 4, 0, 0, 0),
	WDONE,
	CHECKv(_("Show all layers in main window"), show_layers_main),
	EVENT(CHANGE, layer_inputs_changed), UNNAME,
	WEND
};
#undef WBbase

static gboolean layer_row_tooltip(GtkWidget *w, gint x, gint y, gboolean kb,
	GtkTooltip *tip, gpointer data)
{
	GtkTreePath *path = NULL;
	char txt[300];
	int r, l;

	if (kb || cmd_mode) return (FALSE);
	if (!gtk_tree_view_get_tooltip_context(GTK_TREE_VIEW(w), &x, &y, FALSE,
		NULL, &path, NULL)) return (FALSE);
	r = gtk_tree_path_get_indices(path)[0];
	gtk_tree_path_free(path);
	l = layers_total - r; // Rows are backward
	if ((l < 0) || (l > layers_total) || !layer_table[l].image) return (FALSE);

	/* Size of the current layer comes from the main image */
	snprintf(txt, 300, __("%s : %s, %i x %i"), layer_table[l].name,
		layer_bpp_of(l) == 1 ? __("Indexed") : __("RGB"),
		l == layer_selected ? mem_width : layer_table[l].image->image_.width,
		l == layer_selected ? mem_height : layer_table[l].image->image_.height);
	gtk_tooltip_set_text(tip, txt);
	return (TRUE);
}

/* The list takes all the height the window is given (the window is
 * resizable in height): the scrolled window of the list and all its
 * containers expand, the rest of the window (buttons, fields) keeps its
 * size. Called once the window is fully built, since the containers above
 * the layers box only exist then */
void layers_list_expand()
{
	layers_dd *dt;
	GtkWidget *c;

	if (!layers_box_ || cmd_mode) return;
	dt = GET_DDATA(layers_box_);
	c = gtk_widget_get_parent(GTK_WIDGET(dt->llist[0]));
	while (c && !GTK_IS_WINDOW(c))
	{
		GtkWidget *p = gtk_widget_get_parent(c);

		gtk_widget_set_vexpand(c, TRUE);
		/* A GtkAlignment centres its child unless told to fill */
		if (!strcmp(G_OBJECT_TYPE_NAME(c), "GtkAlignment"))
			g_object_set(c, "yscale", 1.0, NULL);
		if (p && GTK_IS_BOX(p))
		{
			gboolean ex, fi;
			guint pad;
			GtkPackType pt;

			gtk_box_query_child_packing(GTK_BOX(p), c, &ex, &fi, &pad, &pt);
			gtk_box_set_child_packing(GTK_BOX(p), c, TRUE, TRUE, pad, pt);
		}
		c = p;
	}
}

void **create_layers_box()
{
	static char *noscript;
	layers_dd tdata;
	void **res;
	layers_dd *dt;

	memset(&tdata, 0, sizeof(tdata));
	tdata.nlayer = layer_selected;
	tdata.lnum = layers_total + 1;
	tdata.lname = "";
	layers_box_ = res = run_create_(layers_code, &tdata, sizeof(tdata),
		cmd_mode ? &noscript : NULL);

	/* Swap the 4 field-label buttons' text for icons - TLBUTTON (a plain
	 * GtkButton, not a toolbar item, so no GtkToolbar ancestor needed)
	 * only takes a text label at construction; gtk_button_set_image()
	 * is the standard, non-deprecated GTK3 way to give a plain button
	 * an icon afterwards. Purely decorative - see layer_label_noop().
	 * gtk_button_set_image() alone ADDS the image alongside the existing
	 * text rather than replacing it - explicitly clearing the label too
	 * is what actually gets rid of the (much wider) original text; the
	 * same original text becomes the hover tooltip instead, so the
	 * field's purpose is still just as discoverable, in less width. */
	dt = GET_DDATA(res);

	/* Everything below is decoration made with direct GTK+ calls, which
	 * cannot work on the simulated widgets of commandline mode */
	if (cmd_mode) return (res);

	/* Position and transparent-colour fields: 4 characters wide, which
	 * is what sets the minimum width of the window */
	{
		void **sp[3] = { dt->xspin, dt->yspin, dt->trspin };
		int i;

		for (i = 0; i < 3; i++)
		{
			gtk_entry_set_width_chars(GTK_ENTRY(sp[i][0]), 4);
			gtk_entry_set_max_width_chars(GTK_ENTRY(sp[i][0]), 4);
		}
	}

	/* Tooltip of layer 0 (the last row: rows are backward) */
	gtk_widget_set_has_tooltip(GTK_WIDGET(dt->llist[0]), TRUE);
	g_signal_connect(dt->llist[0], "query-tooltip",
		G_CALLBACK(layer0_tooltip), NULL);

	/* Almost no padding around the icons of this toolbar, which is what
	 * sets the width of the window: styled through a class of that one
	 * toolbar only */
	if (dt->ltb_new && dt->ltb_new[0])
	{
		GtkWidget *bar = gtk_widget_get_parent(GTK_WIDGET(dt->ltb_new[0]));
		GtkCssProvider *prov = gtk_css_provider_new();

		gtk_style_context_add_class(gtk_widget_get_style_context(bar),
			"mtpaint-layertb");
		gtk_css_provider_load_from_data(prov,
			"toolbar.mtpaint-layertb { padding: 0; }"
			"toolbar.mtpaint-layertb toolbutton button,"
			"toolbar.mtpaint-layertb toolbutton button.flat {"
			" padding: 2px; margin: 0; min-width: 0; min-height: 0; }",
			-1, NULL);
		gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
			GTK_STYLE_PROVIDER(prov),
			GTK_STYLE_PROVIDER_PRIORITY_USER);
		g_object_unref(prov);
	}

#define SET_LABEL_ICON(SLOT, XPM, TIP) { \
	gtk_button_set_image(GTK_BUTTON(dt->SLOT[0]), \
		gtk_image_new_from_pixbuf(gdk_pixbuf_new_from_xpm_data((const char **)(XPM)))); \
	gtk_button_set_label(GTK_BUTTON(dt->SLOT[0]), ""); \
	gtk_widget_set_tooltip_text(GTK_WIDGET(dt->SLOT[0]), TIP); }
	/* TIP is passed already-wrapped by each call below - see toolbar.c's
	 * own copy of this macro for the full explanation: xgettext can't see
	 * through a wrapping done inside the macro body itself (it scans raw
	 * source text, without following macro parameter substitution), and
	 * gettext() is called directly rather than via this file's own _()
	 * (neutralised to a no-op for DSL-array use, same as every other .c
	 * file here) since this is direct, imperative C code, not part of a
	 * DSL array translated by vcode.c itself. */
	SET_LABEL_ICON(lbl_name, xpm_layername_xpm, gettext("Layer Name"));
	SET_LABEL_ICON(lbl_pos, xpm_position_xpm, gettext("Position of the top-left corner"));
	SET_LABEL_ICON(lbl_opac, xpm_opac_xpm, gettext("Layer opacity"));
	SET_LABEL_ICON(lbl_trans, xpm_transcol_xpm, gettext("Transparent Colour"));
#undef SET_LABEL_ICON

	/* The 9 layer-toolbar buttons are GtkToolButtons, which gtk_button_get_image()
	 * cannot read: a former attempt to shrink their icons here only produced
	 * warnings and never changed anything, so it is gone. Their icons keep
	 * their own size. */

	/* Several layers can be selected (Shift/Ctrl + click) to delete them
	 * together; the current layer still follows the cursor row */
	gtk_tree_selection_set_mode(gtk_tree_view_get_selection(
		GTK_TREE_VIEW(dt->llist[0])), GTK_SELECTION_MULTIPLE);

	/* The click on a check box: see layer_tog_visible() */
	g_signal_connect(dt->llist[0], "button-press-event",
		G_CALLBACK(layer_list_press), NULL);
	g_signal_connect_after(dt->llist[0], "button-release-event",
		G_CALLBACK(layer_list_release), NULL);

	/* Tooltip of a row: type and size of the layer */
	gtk_widget_set_has_tooltip(GTK_WIDGET(dt->llist[0]), TRUE);
	g_signal_connect(dt->llist[0], "query-tooltip",
		G_CALLBACK(layer_row_tooltip), NULL);

	/* Compact rows: no vertical padding in the cell renderers, so that
	 * more layers fit in the list (animation work) */
	{
		GtkTreeView *tv = GTK_TREE_VIEW(dt->llist[0]);
		GtkWidget *w = GTK_WIDGET(tv);
		GtkCssProvider *prov = gtk_css_provider_new();
		int i, n = gtk_tree_view_get_n_columns(tv);

		for (i = 0; i < n; i++)
		{
			GtkTreeViewColumn *c = gtk_tree_view_get_column(tv, i);
			GList *l, *rs = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(c));

			for (l = rs; l; l = l->next)
			{
				g_object_set(l->data, "ypad", 0, NULL);
				if (i == 2) // Type column: discreet grey
					g_object_set(l->data, "foreground", "#808080", NULL);
			}
			g_list_free(rs);
		}
		gtk_style_context_add_class(gtk_widget_get_style_context(w),
			"mtpaint-layerlist");
		gtk_css_provider_load_from_data(prov,
			"treeview.mtpaint-layerlist.view check,"
			"treeview.mtpaint-layerlist.view radio {"
			" min-height: 0; min-width: 0; margin: 0; padding: 0; }"
			"treeview.mtpaint-layerlist.view { padding: 0; }",
			-1, NULL);
		gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
			GTK_STYLE_PROVIDER(prov),
			GTK_STYLE_PROVIDER_PRIORITY_USER);
		g_object_unref(prov);
	}

	/* The list is at least ~7 rows high; see layers_list_expand() for the rest */
	gtk_widget_set_size_request(
		gtk_widget_get_parent(GTK_WIDGET(dt->llist[0])), -1, 190);

	return (res);
}



///	BATCH OPERATIONS ON ALL VISIBLE (OR SELECTED) LAYERS

int batch_all, batch_show, batch_sel, batch_any, batch_pal;
static int batch_use_sel, batch_sel_n;
static layer_image *batch_sel_img[MAX_LAYERS + 1];

/* Layers selected in the list (Shift/Ctrl + click), background included.
 * mark[] gets 1 for each of them; returns how many */
static int layers_sel_marks(char *mark)
{
	int n = 0, tot = layers_total + 1;

	memset(mark, 0, MAX_LAYERS + 2);
	if (layers_box_ && !cmd_mode)
	{
		layers_dd *dt = GET_DDATA(layers_box_);
		GtkTreeSelection *ts = gtk_tree_view_get_selection(
			GTK_TREE_VIEW(dt->llist[0]));
		GList *rows = gtk_tree_selection_get_selected_rows(ts, NULL), *l;

		for (l = rows; l; l = l->next)
		{
			int r = gtk_tree_path_get_indices(l->data)[0];

			if ((r >= 0) && (r < tot) && !mark[tot - 1 - r])
				mark[tot - 1 - r] = 1 , n++; // Rows are backward
		}
		g_list_free_full(rows, (GDestroyNotify)gtk_tree_path_free);
	}
	return (n);
}

/* Select all the layers of the list, or only the current one */
void layers_select_all(int all)
{
	layers_dd *dt;
	GtkTreeSelection *ts;

	if (!layers_box_ || cmd_mode) return;
	dt = GET_DDATA(layers_box_);
	ts = gtk_tree_view_get_selection(GTK_TREE_VIEW(dt->llist[0]));
	if (all) gtk_tree_selection_select_all(ts);
	else
	{
		GtkTreePath *tp = gtk_tree_path_new_from_indices(
			layers_total - layer_selected, -1);

		gtk_tree_selection_unselect_all(ts);
		gtk_tree_selection_select_path(ts, tp);
		gtk_tree_path_free(tp);
	}
}

/* Show / hide the layers selected in the list (the current one if none),
 * or show only them (mode 2) */
void layers_set_visible_sel(int mode)
{
	char mark[MAX_LAYERS + 2];
	int i, v, chg = FALSE;

	if (layers_total < 1) return;
	if (!layers_sel_marks(mark)) mark[layer_selected] = 1;
	for (i = 0; i <= layers_total; i++)
	{
		v = layer_table[i].visible;
		if (mark[i]) v = mode != 1;
		else if (mode == 2) v = FALSE;
		if (v == layer_table[i].visible) continue;
		layer_table[i].visible = v;
		chg = TRUE;
		/* Only this row of the list is read again: the selection stays */
		if (layers_box_) cmd_setv(((layers_dd *)GET_DDATA(layers_box_))->llist,
			(void *)i, LISTCC_RESET_ROW);
	}
	if (!chg) return;
	layers_notify_changed();
	repaint_layers();
	frames_layers_changed();
}

/* Called when a dialog with the "All layers" / "Selected layers" box opens */
void batch_begin()
{
	char mark[MAX_LAYERS + 2];
	int i;

	batch_use_sel = layers_sel_marks(mark) >= 2;
	batch_sel_n = 0;
	if (batch_use_sel)
		for (i = 0; i <= layers_total; i++)
			if (mark[i]) batch_sel_img[batch_sel_n++] = layer_table[i].image;
	batch_any = layers_total > 0;
	batch_sel = batch_any && batch_use_sel;
	batch_show = batch_any && !batch_use_sel;
}

/* The mask belongs to its layer: with one active, a change made to all the
 * layers would apply to everything on the others, so the box is not offered */
void batch_mask_hide(void)
{
	if (mem_img[CHN_MASK] && !channel_dis[CHN_MASK])
		batch_show = batch_sel = batch_any = FALSE;
}

int batch_picks(int l, int need)
{
	int k;

	if (!batch_use_sel) return (layer_table[l].visible || (need & BATCH_HIDDEN));
	/* The layers are recognized by their data: the list may have changed */
	for (k = 0; k < batch_sel_n; k++)
		if (batch_sel_img[k] == layer_table[l].image) return (TRUE);
	return (FALSE);
}


typedef struct {
	int n;				// Layers in the batch
	int state;			// 0 = done, 1 = undone
	int l[MAX_LAYERS + 1];		// Layer numbers
	layer_image *img[MAX_LAYERS + 1];	// Layer data, to detect reordering
	int done[MAX_LAYERS + 1];	// Undo level of each layer, right after the batch
	int pold[MAX_LAYERS + 1][BATCH_POSN];	// Positions before and after: not in the undo of the images
	int pnew[MAX_LAYERS + 1][BATCH_POSN];
} batch_rec;

static batch_rec batch_last;

/* Position of a layer and of the points of its animation (they are in layer
 * pixels, so a scaling of the image has to change them with it) */
void layer_pose_get(int l, int *v)
{
	layer_node *t = layer_table + l;

	v[0] = t->x; v[1] = t->y; v[2] = t->ar_x; v[3] = t->ar_y;
	v[4] = t->wp[0][2]; v[5] = t->wp[0][3];
	v[6] = t->wp[1][2]; v[7] = t->wp[1][3];
}

void layer_pose_set(int l, const int *v)
{
	layer_node *t = layer_table + l;

	t->x = v[0]; t->y = v[1]; t->ar_x = v[2]; t->ar_y = v[3];
	t->wp[0][2] = v[4]; t->wp[0][3] = v[5];
	t->wp[1][2] = v[6]; t->wp[1][3] = v[7];
}

/* Number of undo (or redo) steps held by a layer */
static int batch_undo_cnt(int l, int redo)
{
	undo_stack *u = l == layer_selected ? &mem_image.undo_ :
		&layer_table[l].image->image_.undo_;

	return (redo ? u->redo : u->done);
}

/* Can the operation run on the layer now in main memory? */
static int batch_layer_ok(int need)
{
	if (!mem_img[CHN_IMAGE]) return (FALSE);
	if (!(need & BATCH_NOCH) && !mem_img[mem_channel]) return (FALSE);
	if ((need & BATCH_RGB) && (mem_img_bpp == 1)) return (FALSE);
	if ((need & BATCH_IDX) && (mem_img_bpp != 1)) return (FALSE);
	return (TRUE);
}

/* Run fn(data) on the current layer, or on every visible layer when "all" is
 * set. Layers where the operation does not apply (indexed/RGB mismatch, missing
 * channel) are left alone. Returns the number of layers processed */
int layers_batch_run(void (*fn)(void *), void *data, int all, int need)
{
	int i, n = 0, skipped = 0, cur = layer_selected, before, ptr, pold[BATCH_POSN];
	int total, count = 0;

	memset(&batch_last, 0, sizeof(batch_last));
	if (!all || (layers_total < 1))
	{
		fn(data);
		return (1);
	}

	layer_copy_from_main(cur); // Park the current layer
	effect_sel_batch_begin(); // Its selection limits the effect on every layer
	/* One window for the whole batch, with a counter: the operation's own
	 * progress windows (one per layer) are folded into it */
	for (i = 0, total = 0; i <= layers_total; i++)
		if (batch_picks(i, need)) total++;
	if (total > 1)
	{
		progress_init(_("Processing layers"), 0);
		progress_update(0.0);
	}
	for (i = 0; i <= layers_total; i++)
	{
		if (!batch_picks(i, need)) continue;
		if (total > 1)
		{
			char txt[64];

			snprintf(txt, sizeof(txt), _("Layer %d / %d"), ++count, total);
			progress_text(txt);
			progress_update((float)(count - 1) / total);
		}
		layer_copy_to_main(i);
		layer_selected = i;
		if (!batch_layer_ok(need))
		{
			skipped++;
			continue;
		}
		before = mem_undo_done;
		ptr = mem_undo_pointer;
		layer_pose_get(i, pold);
		fn(data);
		layer_copy_from_main(i);
		/* Layers where the operation did nothing do not belong in the batch */
		if ((mem_undo_done == before) && (mem_undo_pointer == ptr)) continue;
		batch_last.l[n] = i;
		batch_last.img[n] = layer_table[i].image;
		batch_last.done[n] = mem_undo_done;
		memcpy(batch_last.pold[n], pold, sizeof(pold));
		layer_pose_get(i, batch_last.pnew[n]);
		n++;
	}
	effect_sel_batch_end();
	layer_selected = cur;
	layer_copy_to_main(cur);
	batch_last.n = n;
	if (total > 1) progress_end();

	update_stuff(UPD_ALL);
	if (skipped && !(need & BATCH_QUIET))
		alert_box(_("Information"), _("Some visible layers were skipped: the operation does not apply to their type."),
			NULL);
	return (n);
}

/* Is every layer of the batch still exactly as the batch left it? */
int batch_can_undo(int redo)
{
	int k, l;

	if (!batch_last.n || (batch_last.state != !!redo)) return (FALSE);
	for (k = 0; k < batch_last.n; k++)
	{
		l = batch_last.l[k];
		if ((l > layers_total) || (layer_table[l].image != batch_last.img[k]))
			return (FALSE);
		if (batch_undo_cnt(l, FALSE) != batch_last.done[k] - !!redo) return (FALSE);
		if (redo && !batch_undo_cnt(l, TRUE)) return (FALSE);
		if (!redo && !batch_undo_cnt(l, FALSE)) return (FALSE);
	}
	return (TRUE);
}

void batch_undo(int redo)
{
	int k, cur = layer_selected;

	if (!batch_can_undo(redo)) return;
	layer_copy_from_main(cur);
	for (k = 0; k < batch_last.n; k++)
	{
		layer_copy_to_main(batch_last.l[k]);
		layer_selected = batch_last.l[k];
		mem_do_undo(redo);
		layer_copy_from_main(batch_last.l[k]);
		/* Only what the batch itself moved: later moves by hand stay */
		if (memcmp(batch_last.pold[k], batch_last.pnew[k], sizeof(batch_last.pold[k])))
			layer_pose_set(batch_last.l[k], redo ? batch_last.pnew[k] : batch_last.pold[k]);
	}
	layer_selected = cur;
	layer_copy_to_main(cur);
	batch_last.state = !redo;
	update_stuff(UPD_ALL | CF_NAME);
}


/* ---- Automatic recovery file ----
 * Every few minutes (Preferences), if the work changed, the whole composition
 * is written to ~/.andypop_recovery.apop, apart from the work's own file. It is
 * removed when the work is saved, replaced or the program quits normally; if
 * it is still there at the next start, it is offered back. */

#include <sys/stat.h>
#include <time.h>

int autosave_min = 0;	// Preference: minutes between two copies, 0 = off

static char autosave_file[700];
static unsigned autosave_stamp;
static time_t autosave_last;
static int autosave_exists, autosave_hold;

const char *autosave_path(void)
{
	char *home = getenv("HOME");

	if (!autosave_file[0])
	{
		if (!home || (strlen(home) > 600)) return (NULL);
		snprintf(autosave_file, sizeof(autosave_file),
			"%s/.andypop_recovery.apop", home);
	}
	return (autosave_file);
}

int autosave_is_backup(const char *name)
{
	const char *p = autosave_path();

	return (p && name && !strcmp(p, name));
}

void autosave_discard(void)
{
	const char *p = autosave_path();
	char tmp[760];

	if (!p) return;
	snprintf(tmp, sizeof(tmp), "%s.part", p);
	remove(p);
	remove(tmp);
	autosave_exists = FALSE;
}

/* A number that changes whenever the work does */
static unsigned autosave_calc_stamp(void)
{
	unsigned h = 2166136261u;
	int k;
	char *c;

#define AS_MIX(V) h = (h ^ (unsigned)(V)) * 16777619u
	AS_MIX(layers_total);
	AS_MIX(layer_selected);
	AS_MIX(mem_undo_serial);
	for (k = 0; k <= layers_total; k++)
	{
		image_info *im;

		if ((k != layer_selected) && !layer_table[k].image) continue;
		im = k == layer_selected ? &mem_image :
			&layer_table[k].image->image_;

		AS_MIX(im->undo_.done);
		AS_MIX(im->changed);
		AS_MIX(im->width);
		AS_MIX(im->height);
		AS_MIX(layer_table[k].x);
		AS_MIX(layer_table[k].y);
		AS_MIX(layer_table[k].opacity);
		AS_MIX(layer_table[k].visible);
		for (c = layer_table[k].name; *c; c++) AS_MIX(*c);
	}
#undef AS_MIX
	return (h);
}

/* Write the recovery file, through a temporary name: an interruption leaves
 * the previous copy intact */
static int autosave_write(void)
{
	const char *p = autosave_path();
	char tmp[760];
	int res;

	if (!p) return (-1);
	snprintf(tmp, sizeof(tmp), "%s.part", p);
	autosave_silent = TRUE;
	res = save_layers_zip(tmp);
	autosave_silent = FALSE;
	if (res > 0)
	{
		if (rename(tmp, p)) res = -1;
	}
	else remove(tmp);
	return (res);
}

static gboolean autosave_tick(gpointer data)
{
	time_t now = time(NULL);
	int changed;

	/* Off, or the program is busy (a progress window is open: a file is
	 * being loaded or saved and the layers are half-built): do nothing */
	if (autosave_min <= 0) return (TRUE);
	if (progress_busy()) return (TRUE);
	if (!mem_img[CHN_IMAGE]) return (TRUE);
	changed = (layers_changed_tot() & 1) || layers_changed;
	if (!changed)	// Saved, or nothing done: no copy is needed
	{
		if (autosave_exists && !autosave_hold) autosave_discard();
		autosave_stamp = 0;
		return (TRUE);
	}
	autosave_hold = FALSE;
	if ((autosave_min <= 0) || (now - autosave_last < autosave_min * 60))
		return (TRUE);
	if (marq_status >= MARQUEE_PASTE) return (TRUE); // Floating selection: later
	autosave_last = now;
	{
		unsigned st = autosave_calc_stamp();

		if (st == autosave_stamp) return (TRUE); // Same as the last copy
		if (autosave_write() > 0)
		{
			autosave_stamp = st;
			autosave_exists = TRUE;
		}
	}
	return (TRUE);
}

/* The recovered work belongs to no file yet: saving asks for a name */
static void autosave_forget_file(void)
{
	int k;

	layers_filename[0] = '\0';
	for (k = 0; k <= layers_total; k++)
	{
		image_info *im = &layer_table[k].image->image_;

		if (im->filename)
		{
			if (im->filename == mem_image.filename) mem_image.filename = NULL;
			free(im->filename);
		}
		im->filename = NULL;
		im->changed = 1;
	}
	mem_image.filename = NULL;
	mem_changed = 1;
	layers_changed = 1;
	layer_copy_from_main(layer_selected);
	update_titlebar();
}

static gboolean autosave_startup(gpointer data)
{
	const char *p = autosave_path();

	if (p && g_file_test(p, G_FILE_TEST_EXISTS))
	{
		struct stat st;
		char when[64] = "", *msg, buf[760];
		int i;

		if (!stat(p, &st))
		{
			struct tm *tm = localtime(&st.st_mtime);

			if (tm) strftime(when, sizeof(when), "%d/%m/%Y %H:%M", tm);
		}
		msg = g_strdup_printf(_("A recovery file from a previous session was found (%s).\nDo you want to recover this work?\nIt comes back as a composition that is not saved yet."), when);
		i = alert_box(app_title(), msg, _("Discard"), _("Recover"), NULL);
		g_free(msg);
		if (i == 2)
		{
			snprintf(buf, sizeof(buf), "%s", p);
			if (!do_a_load(buf, FALSE))
			{
				autosave_forget_file();
				autosave_discard();
			}
		}
		else if (i == 1) autosave_discard();
		else autosave_hold = TRUE;	// Dialog closed: keep it for now
	}
	threads_timeout_add(20000, autosave_tick, NULL);
	return (FALSE);
}

void autosave_start(void)
{
	autosave_last = time(NULL);
	threads_timeout_add(600, autosave_startup, NULL);
}


/* ---- Export of every layer to a folder (other format, or CMYK JPEG) ---- */

#ifndef N_
#define N_(X) X
#endif

typedef struct {
	int fmt, quality, intent, comp;
	void **qL, **qS, **iL, **iS, **cL, **cS;
	void **ok, **res;
} lexp_dlg;

static char *lexp_fmt_txt[] = { "PNG", "JPEG", "TIFF", "WebP", "AVIF", "JPEG XL", N_("JPEG CMYK (ICC profiles)"), N_("TIFF CMYK (ICC profiles)") };
static char *lexp_comp_txt[] = { "LZW", "ZIP", N_("None") };
static char *lexp_int_txt[] = { N_("Perceptual"), N_("Relative") };
static const char *lexp_ext[] = { "png", "jpg", "tif", "webp", "avif", "jxl", "jpg", "tif" };

/* Each option is only available for the formats it concerns:
 * quality for JPEG, WebP, AVIF and CMYK JPEG; rendering intent for the two CMYK
 * formats; compression for CMYK TIFF only */
static void lexp_sens(lexp_dlg *d)
{
	int q = (d->fmt == 1) || (d->fmt == 3) || (d->fmt == 4) || (d->fmt == 5) || (d->fmt == 6);
	int i = d->fmt >= 6, c = d->fmt == 7;

	cmd_sensitive(d->qL, q); cmd_sensitive(d->qS, q);
	cmd_sensitive(d->iL, i); cmd_sensitive(d->iS, i);
	cmd_sensitive(d->cL, c); cmd_sensitive(d->cS, c);
}

static void lexp_changed(void *dt, void **wdata, int what, void **where)
{
	run_query(wdata);
	lexp_sens(GET_DDATA(wdata));
}

static void lexp_init(void *dt, void **wdata, int what, void **where)
{
	lexp_sens(GET_DDATA(wdata));
}

#define WBbase lexp_dlg
static void *lexp_code[] = {
	WINDOWm(N_("Export the layers to a folder")),
	TABLE(2, 4),
	TLLABEL(N_("Format"), 0, 0),
	TLOPTle(lexp_fmt_txt, 8, fmt, lexp_changed, 1, 0, 1),
	REF(qL), TLLABEL(N_("Quality (JPEG, WebP, AVIF, JPEG XL)"), 0, 1),
	REF(qS), TLSPIN(quality, 50, 100, 1, 1),
	REF(iL), TLLABEL(N_("Rendering intent (CMYK)"), 0, 2),
	REF(iS), TLOPTle(lexp_int_txt, 2, intent, lexp_changed, 1, 2, 1),
	REF(cL), TLLABEL(N_("Compression (TIFF CMYK)"), 0, 3),
	REF(cS), TLOPTle(lexp_comp_txt, 3, comp, lexp_changed, 1, 3, 1),
	WDONE,
	MTRIGGER(lexp_init), // right state as soon as the dialog opens
	XLABELcr(N_("Each layer becomes one image of the folder, at its own size")),
	XLABELcr(N_("Transparent parts become white for JPEG and CMYK")),
	XLABELcr(N_("CMYK profiles: Preferences, \"Paths\" tab")),
	HSEP,
	EQBOXB,
	CANCELBTN(N_("Cancel"), dialog_event),
	REF(ok), OKBTN(N_("Export ..."), dialog_event),
	WDONE,
	WDIALOG(res)
};
#undef WBbase

/* File name part that is safe on every system */
static void lexp_clean(const char *s, char *out, int n)
{
	int i, j = 0;

	for (i = 0; s[i] && (j < n - 1); i++)
	{
		unsigned char c = (unsigned char)s[i];

		out[j++] = ((c < 32) || strchr("/\\:*?\"<>|", c)) ? '_' : c;
	}
	out[j] = '\0';
	while ((j > 0) && ((out[j - 1] == ' ') || (out[j - 1] == '.'))) out[--j] = '\0';
	if (!j) strcpy(out, "layer");
}

/* A path in the folder that does not exist yet: nothing is ever overwritten */
static char *lexp_path(const char *dir, int idx, int width, const char *name, const char *ext)
{
	char nm[LAYER_NAMELEN * 2 + 4];
	char *p, *base;
	int k;

	lexp_clean(name, nm, sizeof(nm));
	base = g_strdup_printf("%0*d-%s", width, idx, nm);
	p = g_strdup_printf("%s%c%s.%s", dir, DIR_SEP, base, ext);
	for (k = 2; g_file_test(p, G_FILE_TEST_EXISTS) && (k < 1000); k++)
	{
		g_free(p);
		p = g_strdup_printf("%s%c%s_%d.%s", dir, DIR_SEP, base, k, ext);
	}
	g_free(base);
	return (p);
}

/* One layer to a file: 0 if all went well */
static int lexp_save(layer_node *t, const char *path, int fmt, int q, int intent, int comp)
{
	image_info *im = &t->image->image_;
	ls_settings st;
	unsigned char *rgb = NULL, *alp = NULL;
	size_t i, sz = (size_t)im->width * im->height;
	int flat = (fmt == 1) || (fmt >= 6), need_rgb, has_a, res;
	char *tmp = NULL;

	has_a = im->img[CHN_ALPHA] || ((im->bpp == 1) && (im->trans >= 0));
	/* Indexed layer: converted to RGB when the format has no palette, or when it has a
	 * transparency channel that a palette image cannot carry */
	need_rgb = flat || ((im->bpp == 1) && ((fmt == 3) || (fmt == 4) || (fmt == 5) || (im->img[CHN_ALPHA] && has_a)));
	init_ls_settings(&st, NULL);
	st.ftype = (const int[]){ FT_PNG, FT_JPEG, FT_TIFF, FT_WEBP, FT_AVIF, FT_JXL, FT_PNG, FT_PNG }[fmt];
	st.mode = FS_LAYER_SAVE;
	st.silent = TRUE;
	st.hot_x = st.hot_y = -1;
	st.jpeg_quality = q;
	st.webp_quality = q;
	st.avif_quality = q;
	st.jxl_quality = q;
	if ((st.jxl_effort < 1) || (st.jxl_effort > 9)) st.jxl_effort = 7;
	if (fmt >= 6) st.png_compression = 1;	/* Temporary file */
	st.width = im->width;
	st.height = im->height;
	memset(st.img, 0, sizeof(chanlist));
	if (need_rgb)
	{
		rgb = malloc(sz * 3);
		if (has_a && !flat) alp = malloc(sz);
		if (!rgb || (has_a && !flat && !alp)) { free(rgb); free(alp); return (-1); }
		for (i = 0; i < sz; i++)
		{
			unsigned char c[3];
			int a = 255, j;

			if (im->bpp == 3)
				c[0] = im->img[CHN_IMAGE][i * 3], c[1] = im->img[CHN_IMAGE][i * 3 + 1],
				c[2] = im->img[CHN_IMAGE][i * 3 + 2];
			else
			{
				int k = im->img[CHN_IMAGE][i];

				c[0] = im->pal[k].red, c[1] = im->pal[k].green, c[2] = im->pal[k].blue;
				if ((im->trans >= 0) && (k == im->trans)) a = 0;
			}
			if (im->img[CHN_ALPHA]) a = a * im->img[CHN_ALPHA][i] / 255;
			if (flat)
				for (j = 0; j < 3; j++) rgb[i * 3 + j] = (c[j] * a + 255 * (255 - a) + 127) / 255;
			else
			{
				for (j = 0; j < 3; j++) rgb[i * 3 + j] = c[j];
				if (alp) alp[i] = a;
			}
		}
		st.img[CHN_IMAGE] = rgb;
		st.img[CHN_ALPHA] = alp;
		st.bpp = 3;
		st.pal = NULL;
		st.colors = 0;
		st.xpm_trans = -1;
	}
	else
	{
		st.img[CHN_IMAGE] = im->img[CHN_IMAGE];
		st.img[CHN_ALPHA] = im->img[CHN_ALPHA];
		st.bpp = im->bpp;
		st.pal = im->pal;
		st.colors = im->cols;
		st.xpm_trans = im->trans;
	}

	if (fmt < 6) res = save_image((char *)path, &st);
	else
	{
		char src[PATHBUF], dst[PATHBUF], qs[16];
		char *argv[18];
		int fd = g_file_open_tmp("andypop_lexpXXXXXX.png", &tmp, NULL), argc = 0;
		gint status;
		GError *err = NULL;

		res = -1;
		if (fd >= 0)
		{
			close(fd);
			res = save_image(tmp, &st);
		}
		if (!res)
		{
			strncpy0(src, inifile_get(CMYK_SRC_INI, ""), PATHBUF);
			strncpy0(dst, inifile_get(CMYK_DEST_INI, ""), PATHBUF);
			snprintf(qs, sizeof(qs), "%d", q);
			argv[argc++] = "convert";
			argv[argc++] = tmp;
			argv[argc++] = "-profile";
			argv[argc++] = src;
			argv[argc++] = "-intent";
			argv[argc++] = intent ? "relative" : "perceptual";
			/* ImageMagick ignores "-set profile:bpc": only this option applies black
			 * point compensation, which is what makes Relative differ from Perceptual */
			if (intent) argv[argc++] = "-black-point-compensation";
			argv[argc++] = "-profile";
			argv[argc++] = dst;
			if (fmt == 7)	/* TIFF: lossless, the profile stays embedded */
			{
				argv[argc++] = "-compress";
				argv[argc++] = comp == 1 ? "Zip" : comp == 2 ? "None" : "LZW";
			}
			else
			{
				argv[argc++] = "-quality";
				argv[argc++] = qs;
			}
			argv[argc++] = (char *)path;
			argv[argc] = NULL;
			res = !(g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL,
				NULL, NULL, &status, &err) && g_spawn_check_wait_status(status, &err));
			if (err) g_error_free(err);
		}
		if (tmp) g_unlink(tmp);
		g_free(tmp);
	}
	free(rgb);
	free(alp);
	return (res);
}

/* Let the windows be mapped and painted at once: the file chooser must be gone
 * and the progress window shown (with its counter) before a long conversion */
static void lexp_pump(int rounds)
{
	int i;

	for (i = 0; i < rounds; i++)
	{
		int n = 0;

		while (gtk_events_pending() && (n++ < 500)) gtk_main_iteration();
		if (i < rounds - 1) g_usleep(15000);
	}
}

void layers_export_folder(void)
{
	lexp_dlg v, *dt;
	void **dd;
	GtkWidget *dlg;
	char *last, *parent = NULL, *def, *folder = NULL;
	const char *src;
	int ok, i, n, width, fails = 0, done = 0, stopped = 0;

	memset(&v, 0, sizeof(v));
	v.fmt = inifile_get_gint32("layersExpFormat", 1);
	v.quality = inifile_get_gint32("layersExpQuality", 90);
	v.intent = inifile_get_gint32("layersExpIntent", 0);
	v.comp = inifile_get_gint32("layersExpComp", 0);
	if ((v.comp < 0) || (v.comp > 2)) v.comp = 0;
	if ((v.fmt < 0) || (v.fmt > 7)) v.fmt = 1;
	if (v.quality < 50) v.quality = 50;
	if (v.quality > 100) v.quality = 100;
	if ((v.intent < 0) || (v.intent > 1)) v.intent = 0;
	dd = run_create(lexp_code, &v, sizeof(v));
	dt = GET_DDATA(dd);
	lexp_sens(dt);
	run_query(dd);
	ok = origin_slot(dt->res) == dt->ok;
	v = *dt;
	run_destroy(dd);
	if (!ok) return;

	if (v.fmt >= 6)
	{
		const char *a = inifile_get(CMYK_SRC_INI, ""), *b = inifile_get(CMYK_DEST_INI, "");

		if (!a[0] || !b[0])
		{
			alert_box(_("Error"), _("CMYK profile paths are not configured.\n"
				"Set them in Preferences, under the \"Paths\" tab."), NULL);
			return;
		}
	}

	/* The folder: the person chooses where and gives its name */
	src = layers_filename[0] ? layers_filename : mem_filename ? mem_filename : NULL;
	last = inifile_get("layersExpDir", "");
	if (src) parent = g_path_get_dirname(src);
	else if (last && last[0]) parent = g_strdup(last);
	else parent = g_strdup(g_get_home_dir());
	{
		char *b = g_path_get_basename(src ? src : "image"), *dot = strrchr(b, '.');

		if (dot && (dot != b)) *dot = '\0';
		def = g_strdup_printf("%s_%s", b, _("layers"));
		g_free(b);
	}
	dlg = gtk_file_chooser_dialog_new(_("Folder of the exported layers"),
		GTK_WINDOW(main_window), GTK_FILE_CHOOSER_ACTION_CREATE_FOLDER,
		_("Cancel"), GTK_RESPONSE_CANCEL, _("Create"), GTK_RESPONSE_ACCEPT, NULL);
	if (g_file_test(parent, G_FILE_TEST_IS_DIR))
		gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dlg), parent);
	gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dlg), def);
	if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT)
		folder = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
	gtk_widget_destroy(dlg);
	lexp_pump(3);
	g_free(parent);
	g_free(def);
	if (!folder) return;
	if (g_mkdir_with_parents(folder, 0755) || !g_file_test(folder, G_FILE_TEST_IS_DIR))
	{
		alert_box(_("Error"), _("The folder cannot be created"), NULL);
		g_free(folder);
		return;
	}

	layer_copy_from_main(layer_selected);	/* The layer being edited is up to date */
	n = layers_total + 1;
	width = n > 99 ? 3 : 2;
	progress_init(_("Exporting the layers"), 1);
	lexp_pump(4);
	for (i = 0; i < n; i++)
	{
		layer_node *t = layer_table + i;
		char *cnt, *path;

		cnt = g_strdup_printf(__("Exporting the layers: %i / %i"), i + 1, n);
		progress_text(cnt);
		g_free(cnt);
		if (progress_update((float)i / n)) { stopped = 1; break; }
		lexp_pump(2); /* The counter must be visible before the conversion */
		path = lexp_path(folder, i, width, t->name[0] ? t->name : (i ? "layer" : "background"),
			lexp_ext[v.fmt]);
		if (lexp_save(t, path, v.fmt, v.quality, v.intent, v.comp)) fails++;
		else done++;
		g_free(path);
	}
	progress_end();

	inifile_set_gint32("layersExpFormat", v.fmt);
	inifile_set_gint32("layersExpQuality", v.quality);
	inifile_set_gint32("layersExpIntent", v.intent);
	inifile_set_gint32("layersExpComp", v.comp);
	{
		char *p = g_path_get_dirname(folder);

		inifile_set("layersExpDir", p);
		g_free(p);
	}
	{
		char *msg = g_strdup_printf(__("%i image(s) exported to %s"), done, folder);

		if (fails || stopped)
		{
			char *m2 = g_strdup_printf("%s\n%s", msg, stopped ? __("Stopped before the end") :
				__("Some layers could not be exported"));

			g_free(msg);
			msg = m2;
		}
		alert_box(fails || stopped ? _("Error") : _("Success"), msg, NULL);
		g_free(msg);
	}
	g_free(folder);
	update_stuff(UPD_ALL); /* Menus (undo, batch undo...) in step with the layers */
}
