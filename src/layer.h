/*	layer.h
	Copyright (C) 2005-2025 Mark Tyler and Dmitry Groshev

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

#define MAX_LAYERS 252
#define LAYERS_HEADER "# mtPaint layers"
#define LAYERS_VERSION 1

#define TXTDATA_HEADER "AndyPop texts"
#define TXTDATA_VERSION 1

#define LAYER_NAMELEN 35
#define LAYER_KINDLEN 8

///	GLOBALS

typedef struct {
	image_info image_;
	image_state state_;
	ani_info ani_;
	unsigned char chan_col_[2][NUM_CHANNELS];	// Per-image channel values (A/B)
	char *text_rec;			// Settings of the last text pasted in this layer (NULL = none), kept in the composition
} layer_image;

typedef struct {
	char name[LAYER_NAMELEN];	// Layer text name
	char kind[LAYER_KINDLEN];	// Image type shown in the list (RGB / Idx), filled by layers_refresh_kinds()
	int x, y, opacity;		// Position of layer, opacity %
	int visible;			// Show layer
	int delay;			// Frame delay in ms for the Animation window (0 = default)
	int tr_n, tr_mode, tr_ease;	// Animation window: in-between images, kind, curve
	int ar_start, ar_dur, ar_pose, ar_x, ar_y, ar_op, ar_ease;	// Animation window, layers stay: start, travel, start pose
	int wp[2][7];			// Animation window: two intermediate points (on, time, x, y, opacity, zoom, rotation)
	int ar_rs, ar_rsset, ar_rt;	// Animation window, layers stay: rotation at the start (degrees, set or follows arrival), on arrival
	int ar_sc, ar_zm;		// Animation window: zoom at the start, on arrival (percent, 0 = unset / 100)
	int ar_end;			// Animation window, layers stay: last image where it is shown (0 = to the end)
	int ar_delay;			// Animation window, layers stay: delay of the images of its travel, ms (0 = general delay)
	layer_image *image;		// Pointer to image data - malloc'd when created, free'd after
	int chan_dis[4];		// Per-layer "neutralize" toggle state (RGB/
					// Alpha/Selection/Mask - see hide_image/
					// channel_dis[] in mainwindow.c, and
					// layer_select() in layer.c, which saves/
					// restores these on every layer switch)
} layer_node;


layer_node layer_table[(MAX_LAYERS + 1) * 2];	// Table of layer info & its backup
layer_node *layer_table_p;		// Unmodified layer table

int	layers_total,			// Layers currently in use
	layer_selected,			// Layer currently selected in the layers window
	layers_changed;			// 0=Unchanged

char layers_filename[PATHBUF];	// Current filename for layers file
extern int autosave_min;	// Preference: minutes between two recovery copies (0 = off)
void autosave_start(void);	// Offer the recovery file back, then start the timer
void autosave_discard(void);	// Remove the recovery file (normal quit)
int autosave_is_backup(const char *name);	// Is it the recovery file?
int	show_layers_main,		// Show all layers in main window
	layer_overlay;			// Toggle overlays per layer


///	PROCEDURES

void layers_init();
layer_image *alloc_layer(int w, int h, int bpp, int cmask, image_info *src);
void pressed_layers();
void pressed_paste_layer();
void delete_layers_window();
void **create_layers_box();

int load_layers( char *file_name );
int save_layers( char *file_name );
int layers_is_apop_name(const char *name);
int load_layers_any( char *file_name );	// Text layers file or .mtpz ZIP
int layers_is_zip_name(const char *name);
void layer_press_save();
int layer_save_composite(char *fname, ls_settings *settings);

int load_to_layers(char *file_name, int ftype, int ani_mode);
int layers_add_file(char *file_name, int ftype);	/* Layers of a PSD/XCF on top */
int load_images_to_layers(char **names, int nf);	/* Several files: a layer each */
extern int layers_video_bg;	/* Extra empty layer with the video: 0 none, 1 layer 0, 2 on top */
extern int layers_video_load;	/* Set before load_to_layers(): imported video */

#define update_main_with_new_layer() update_stuff(UPD_LAYER)

void layers_notify_changed();
int layers_any_changed(void);
void layer_move_to(int l, int x, int y);	// Position of a layer, shown at once
void layer_copy_from_main( int l );	// Copy info from main image to layer
void layer_set_opacity(int l, int op);	// Change opacity, keeping the layers window in sync
void layer_copy_to_main( int l );	// Copy info from layer to main image
void layer_refresh_list(int slot);
void layers_refresh_kinds();		// Update the RGB/Idx column of the list if a type changed
void layer_press_remove_all();
void layers_close_all();
int check_layers_for_changes();
void move_layer_relative(int l, int change_x, int change_y);	// Move a layer & update window labels
void layer_new(int w, int h, int bpp, int cols, png_color *pal, int cmask);
//	*Silently* add layer, return success
int layer_add(int w, int h, int bpp, int cols, png_color *pal, int cmask);
void layer_show_new();			// Show the last added layer
void layer_delete(int item);		// *Silently* delete layer
void layer_step(int d);			// Select the previous (-1) / next (+1) layer
extern int vid_mem_mb;		// Preference: memory (MB) the layers of an imported video may use
extern int share_colours;		// Preference: A/B colours and patterns common to RGB layers
void layer_choose( int l );		// Select a new layer from the list
void layer_add_composite();		// Composite layers to new (invisible) layer
void layers_reorder(const int *perm);	// New order of all the layers, in one pass
void shift_layer(int val);		// Move layer up or down
void layer_press_duplicate();
int layer_cycle_expand(int n, int step, const int (*rows)[3], int nr, int delay);	// Palette Shifter
void layer_press_centre();		// Center layer on background
void layers_select_these(int *sel, int n);	// Mirror a multiple selection in the layers window
void layers_delete_these(int *sel, int n);	// Delete the listed layers (asks first)
void layer_press_delete();		// Delete current layer

void string_chop( char *txt );
int read_file_num(FILE *fp, char *txt);

void layer_show_trans();		// Update transparency in layers window

/* Batch: apply one operation to every visible layer ("All layers" checkbox) */
extern int batch_all, batch_show, batch_sel, batch_any;	// Checkbox value, checkbox shown in dialog ("All layers" / "Selected layers" / either)
void layers_export_folder(void);	// Every layer to an image of a new folder (format or CMYK JPEG)
extern int batch_pal;			// Convert to indexed: 0 = common palette, 1 = one per layer
#define BATCH_ANY 0
#define BATCH_RGB 1			// Skip indexed layers
#define BATCH_IDX 2			// Skip RGB layers
#define BATCH_NOCH 4			// Operation ignores the current channel
#define BATCH_QUIET 8			// No message about skipped layers
#define BATCH_HIDDEN 16			// Hidden layers are processed too
/* Position of a layer and its animation points (x, y, start x, y, points 1 and 2) */
#define BATCH_POSN 8
void layer_pose_get(int l, int *v);
void layer_pose_set(int l, const int *v);
/* With two or more layers selected in the layers list, the box says "Selected
 * layers" and the operation takes those layers, hidden or not; otherwise it
 * says "All layers" and takes the visible ones */
void batch_begin();
#define batch_dialog_begin() (batch_all = FALSE , batch_begin())
#define batch_dialog_begin_sel() batch_dialog_begin()
void batch_mask_hide(void);
#define batch_dialog_end() (batch_show = batch_sel = batch_any = FALSE)
int batch_picks(int l, int need);	// Does the batch take this layer?
void layers_list_expand();		// Let the list take the height of its window
void layers_select_all(int all);	// Select all layers in the list, or only the current one
void layers_set_visible_sel(int mode);	// Selected layers: 0 show, 1 hide, 2 show only them
int layers_batch_run(void (*fn)(void *), void *data, int all, int need);
int batch_can_undo(int redo);		// Is "Undo/Redo batch" available?
void batch_undo(int redo);		// Undo/redo the last batch on all its layers
