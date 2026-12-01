/*	framewin.h
	Simple frame-per-layer animation editor ("Animation" window)

	This file is part of mtPaint.

	mtPaint is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.
*/

/* Block stored in the layers description file, just before the legacy
 * animation block, so older versions simply skip it */
#define FRMDATA_HEADER "# mtPaint frames"
#define FRMDATA_VERSION 10

/* Indices into layer_node.wp[i][] (intermediate points of a travel) */
#define WP_ON 0
#define WP_T  1		/* Moment, in thousandths of the travel */
#define WP_X  2
#define WP_Y  3
#define WP_O  4
#define WP_S  5		/* Zoom, percent */
#define WP_R  6		/* Rotation, degrees */

/* Transitions towards the next frame */
#define TR_FADE 1
#define TR_MOVE 2
#define TR_MAX  20

#define FRAME_DELAY_DEF 100	/* ms */
#define FRAME_DELAY_MIN 10
#define FRAME_DELAY_MAX 60000

/* Animation kinds */
#define FRAMES_SLIDE 0		/* One layer per image */
#define FRAMES_STAY  1		/* Layers arrive and stay */
#define STAY_MAX_IMAGES 2000
#define STAY_DELAY_DEF 50	/* ms */

extern int frames_bg, frames_fixbg;		/* Include background layer in every frame */
extern int frames_mode, frames_cn, frames_cdelay;
void frames_cn_set(int v, const char *where);
void frames_defaults(void);	/* Reset all of the above */

void frames_show_help(void);	/* How the durations are worked out */
void pressed_frames_window(void);	/* Open the Animation window */
void pressed_frames_mode(int mode);	/* Open it in FRAMES_STAY or FRAMES_SLIDE */
void frames_refresh(void);		/* Layer data changed elsewhere: redraw */
int frames_seq_state(void);	/* Before deleting layers: 1 plain sequence, -1 own timing, 0 none */
void frames_seq_close(int item);	/* Just before deleting layer ITEM of a plain sequence */
void frames_layer_selected(int l);	/* A layer was chosen elsewhere: follow it */
void frames_layers_changed(void);	/* Layers added, deleted or moved: rebuild */
int frames_space_key(GtkWidget *focus);	/* Space plays the docked editor */
void frames_image_changed(void);	/* The image was edited: refresh the editor */
void frames_close_window(void);		/* Close it, e.g. when layers are replaced */
void frames_write_file(FILE *fp);	/* Write per-layer delays (layers file) */
void audio_write_file(FILE *fp, const char *origin, const char *embedded);
char *audio_embed_copy(const char *dir, int silent);	/* Copy in the folder to pack */
extern int opt_audio_embed;	/* Preference: keep the audio inside the .apop file */	/* Audio track of the composition */
void audio_read_file(FILE *fp, const char *origin, const char *srcdir);	/* Absent in older files: none */
void frames_read_file(FILE *fp);	/* Read them back; rewinds if absent */

/* Video import (through ffmpeg): the video becomes a temporary animated APNG */
int video_file_name(const char *fname);		/* Name of a video file? */
char *video_import(const char *fname);		/* Dialog + extraction; temp file or NULL */
void video_import_cleanup(char *tmpf);		/* Remove that temporary file */
extern int vid_bg_pref;	/* Preference: extra layer at the import of a video */
