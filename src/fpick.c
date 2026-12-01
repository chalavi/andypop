/*	fpick.c
	Copyright (C) 2007-2020 Mark Tyler and Dmitry Groshev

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
#include "fpick.h"
#include "vcode.h"

#ifdef U_FPICK_MTPAINT		/* mtPaint fpicker */

#include "inifile.h"
#include "memory.h"
#include "png.h"		// Needed by canvas.h
#include "canvas.h"
#include "mainwindow.h"
#include "icons.h"
#include "zipfile.h"

int layers_is_zip_name(const char *name); // layer.c

#define FP_KEY "mtPaint.fpick"

#define FPICK_ICON_UP 0
#define FPICK_ICON_HOME 1
#define FPICK_ICON_DIR 2
#define FPICK_ICON_HIDDEN 3
#define FPICK_ICON_CASE 4
#define FPICK_ICON_TOT 5

#define FPICK_COMBO_ITEMS 16

enum {
	COL_FILE = 0,
	COL_NAME,
	COL_SIZE,
	COL_TYPE,
	COL_TIME,
	COL_NOCASE,
	COL_CASE,

	COL_MAX
};

#define RELREF(X) ((char *)&X + X)

// ------ Main Data Structure ------

typedef struct {
	char *title;
	int flags;
	int entry_f;
	int allow_files, allow_dirs; // Allow the user to select files/directories
	int show_hidden;
	int cnt, cntx, idx;
	int fsort;		// Sort column/direction of list
	int *fcols, *fmap;
	char *cdir, **cpp, *cp[FPICK_COMBO_ITEMS + 1];
	void **combo, **list;
	void **hbox, **entry;
	void **ok, **cancel;
	void **listbox;
	GtkWidget *thumbview; // Single large preview of the list's current
			// selection - a plain GtkImage, updated from fpick_select()
	GtkWidget *prevwin; // The floating window holding thumbview, next to
			// the dialog
	memx2 files;
	char fname[PATHBUF];
	char txt_directory[PATHBUF];	// Current directory - Normal C string
	char txt_mask[PATHTXT];		// Filter mask - UTF8 in GTK+2
	char combo_items[FPICK_COMBO_ITEMS][PATHTXT];	// UTF8 in GTK+2
} fpick_dd;

static int case_insensitive;

static void fpick_btn(fpick_dd *dt, void **wdata, int what, void **where);
static void fpick_preview_update(fpick_dd *dt, char *fname, int is_dir);
static void fpick_preview_place(GtkWidget *prev);
static void fpick_enter_dir_via_list(fpick_dd *dt, char *name);

#if (GTK_MAJOR_VERSION == 2) && (GTK2VERSION < 4) /* GTK+ 2.0/2.2 */
#define fpick_fnmatch(mask, str) wjfnmatch(mask, str, TRUE)

#else
#define HAVE_FILEFILTER
#endif

/* Set by the caller (canvas.c, for the "Load Image File" dialog) right
 * before opening the picker, to restrict the file list to files mtPaint
 * actually recognises as images (plus directories, to keep browsing
 * possible) - not part of the existing FPICK_* flags bitfield, since its
 * exact layout isn't available here; a plain global keeps this self-
 * contained and avoids any risk of colliding with an existing flag bit. */
int fpick_images_only;

extern int video_file_name(const char *fname);	/* framewin.c */

static int ffmpeg_available(void)
{
	static int known, ok;

	if (!known)
	{
		char *p = g_find_program_in_path("ffmpeg");

		ok = p != NULL;
		g_free(p);
		known = TRUE;
	}
	return (ok);
}

static void filter_dir(fpick_dd *dt, const char *pattern)
{
#ifdef HAVE_FILEFILTER
	GtkFileFilter *filt = gtk_file_filter_new();
	GtkFileFilterInfo info;
	gtk_file_filter_add_pattern(filt, pattern);
	info.contains = GTK_FILE_FILTER_DISPLAY_NAME;
#endif
	int *cols = dt->fcols, *map = dt->fmap;
	int i, cnt = dt->cnt;
	char *s, *fname;

	for (i = 0; i < cnt; i++ , cols += COL_MAX)
	{
		s = RELREF(cols[COL_NAME]);
		/* Filter files, let directories pass */
		if (s[0] == 'F')
		{
			fname = s + 1;

			/* FF_LAYER (not just FF_IMAGE) so the layers/composition
			 * manifest file - a plain FT_LAYERS1/2 text file that
			 * references the actual layer images - stays visible too */
			/* Videos (MP4, WebM ...) are opened through ffmpeg, so they
			 * are listed too when it is installed */
			if (fpick_images_only &&
				!file_type_by_ext(fname, FF_IMAGE | FF_LAYER | FF_NOSAVE) &&
				!layers_is_zip_name(fname) &&
				!(video_file_name(fname) && ffmpeg_available()))
				continue;

			if (pattern[0])
			{
#ifdef HAVE_FILEFILTER
				info.display_name = fname;
				if (!gtk_file_filter_filter(filt, &info)) continue;
#else
				if (!fpick_fnmatch(pattern, fname)) continue;
#endif
			}
		}
		*map++ = i;
	}
	dt->cntx = map - dt->fmap;	

#if GTK_MAJOR_VERSION == 3
	g_object_ref_sink(filt);
	g_object_unref(filt);
#elif defined HAVE_FILEFILTER
	gtk_object_sink(GTK_OBJECT(filt));
#endif
}

static fpick_dd *mdt;
static int cmp_rows(const void *f1, const void *f2);

static void fpick_sort(fpick_dd *dt)
{
	if (dt->cntx <= 0) return; // Nothing to do
	/* Sort row map */
	mdt = dt;
	qsort(dt->fmap, dt->cntx, sizeof(dt->fmap[0]), cmp_rows);
}

/* *** A WORD OF WARNING ***
 * Collating string comparison functions consider letter case only *AFTER*
 * letter itself for any (usable) value of LC_COLLATE except LC_COLLATE=C, and
 * in that latter case, order by character codepoint which frequently is
 * unrelated to alphabetical ordering. And on GTK+1 with multibyte charset,
 * casefolding will break down horribly, too.
 * What this means in practice: don't expect anything sane out of alphabetical
 * sorting outside of strict ASCII, and don't expect anything sane out of
 * case-sensitive sorting at all. - WJ */


static char *isort_key(char *src)
{
	char *s;
	src = g_utf8_casefold(src, -1);
	s = g_utf8_collate_key(src, -1);
	g_free(src);
	return (s);
}

#define strkeycmp strcmp
#define strcollcmp g_utf8_collate


/* !!! Expects that "txt" points to PATHBUF-sized buffer */
static void fpick_cleanse_path(char *txt)	// Clean up null terminated path
{
	char *src, *dest;

#ifdef WIN32
	// Unify path separators
	reseparate(txt);
#endif
	// Expand home directory
	if ((txt[0] == '~') && (txt[1] == DIR_SEP))
	{
		src = file_in_homedir(NULL, txt + 2, PATHBUF);
		strncpy0(txt, src, PATHBUF - 1);
		free(src);
	}
	// Remove multiple consecutive occurences of DIR_SEP
	if ((dest = src = strstr(txt, DIR_SEP_STR DIR_SEP_STR)))
	{
		while (*src)
		{
			if (*src == DIR_SEP) while (src[1] == DIR_SEP) src++;
			*dest++ = *src++;
		}
		*dest++ = '\0';
	}
}


static int cmp_rows(const void *f1, const void *f2)
{
	static const signed char sort_order[] =
		{ COL_NAME, COL_TIME, COL_SIZE, -1 };
	int *r1, *r2;
	char *s1, *s2;
	int d, c, bits, lvl;

	r1 = mdt->fcols + *(int *)f1 * COL_MAX;
	r2 = mdt->fcols + *(int *)f2 * COL_MAX;

	/* "/ .." Directory always goes first, other dirs next, files last;
	 * and their type IDs are ordered to reflect that */
	s1 = RELREF(r1[COL_NAME]);
	s2 = RELREF(r2[COL_NAME]);
	if ((d = s1[0] - s2[0])) return (d);

	bits = lvl = 0;
	c = abs(mdt->fsort) - 1 + COL_NAME;

	while (c >= 0)
	{
		if (bits & (1 << c))
		{
			c = sort_order[lvl++];
			continue;
		}
		bits |= 1 << c;
		s1 = RELREF(r1[c]);
		s2 = RELREF(r2[c]);
		switch (c)
		{
		case COL_TYPE:
			if ((d = strcollcmp(s1, s2))) break;
			continue;
		case COL_SIZE:
			if ((d = strcmp(s1, s2))) break;
			continue;
		case COL_TIME:
			if ((d = strcmp(s2, s1))) break; // Newest first
			continue;
		default:
		case COL_NAME:
			c = case_insensitive ? COL_NOCASE : COL_CASE;
			continue;
		case COL_NOCASE:
		case COL_CASE:
			if ((d = strkeycmp(s1, s2))) break;
			c = COL_CASE;
			continue;
		}
		break;
	}
	return (mdt->fsort < 0 ? -d : d);
}


/* Register directory in combo */
static void fpick_directory_new(fpick_dd *dt, char *name)
{
	char *dest, **cpp, txt[PATHTXT];
	int i;

	gtkuncpy(txt, name, PATHTXT);

	/* Does this text already exist in the list? */
	cpp = dt->cpp;
	for (i = 0 ; i < FPICK_COMBO_ITEMS - 1; i++)
		if (!strcmp(txt, cpp[i])) break;
	dest = cpp[i];
	memmove(cpp + 1, cpp, i * sizeof(*cpp)); // Shuffle items down as needed
	memcpy(cpp[0] = dest, txt, PATHTXT); // Add item to list

	dt->cdir = txt;
	cmd_reset(dt->combo, dt);
}

#ifdef WIN32

#include <ctype.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static void scan_drives(fpick_dd *dt, int cdrive)
{
	static const unsigned char dmap[COL_MAX] = { 1, 0, 4, 4, 4, 1, 1 };
	memx2 mem = dt->files;
	char *cp, *dest, buf[PATHBUF]; // More than enough for 26 4-char strings
	int i, j, *tc;

	mem.here = 0;
	getmemx2(&mem, 8000); // default size
	mem.here += getmemx2(&mem, 26 * ((COL_MAX + 1) * sizeof(int) + 5)); // minimum size

	/* Get the current drive letter */
	if (!cdrive)
	{
		if (GetCurrentDirectory(sizeof(buf), buf) && (buf[1] == ':'))
			cdrive = buf[0];
	}
	cdrive = toupper(cdrive);
	/* Get all drives */
	GetLogicalDriveStrings(sizeof(buf), buf);

	tc = dt->fcols = (void *)mem.buf;
	dest = (void *)(tc + 26 * (COL_MAX + 1));
	dt->idx = -1;
	for (i = 0 , cp = buf; *cp; i++ , cp += strlen(cp) + 1)
	{
		for (j = 0; j < COL_MAX; j++)
		{
			*tc = dest + dmap[j] - (char *)tc;
			tc++;
		}
		strcpy(dest, "DC:\\"); // 'D' is type flag
		if ((dest[1] = toupper(cp[0])) == cdrive) dt->idx = i;
		dest += 5;
	}
	dt->cnt = i;

	// Setup mapping array
	dt->fmap = tc;
	for (j = 0; j < i; j++) *tc++ = j;
	dt->cntx = i;

	dt->files = mem;
}

static void fpick_scan_drives(fpick_dd *dt)	// Scan drives, populate widgets
{
	int cdrive = 0;

	/* Get the current drive letter */
	if (dt->txt_directory[1] == ':') cdrive = dt->txt_directory[0];

	dt->txt_directory[0] = '\0';
	cmd_setv(dt->combo, "", ENTRY_VALUE); // Just clear it

	scan_drives(dt, cdrive);
	cmd_reset(dt->list, dt);
}

#endif

#define MAX_DIR_FILES (16 * 1024 * 1024) /* 16+ million is when to say "Enough" */

static void scan_dir(fpick_dd *dt, DIR *dp, char *select)
{
	char full_name[PATHBUF], txt_size[64], txt_date[64], tmp_txt[64];
	char *nm, *src, *dest, *dir = dt->txt_directory;
	memx2 mem = dt->files;
	struct tm *lt;
	struct dirent *ep;
	struct stat buf;
	int *tc;
	int subdir, tf, n, l = strlen(dir), cnt = 0;

	mem.here = 0;
	getmemx2(&mem, 8000); // default size

	dt->idx = -1;
	if (strcmp(dir, DIR_SEP_STR)) // Have a parent dir to move to?
	{
		// Field #0 - original name
		addstr(&mem, "..", 0);
		// Field #1 - type flag (space) + name in GUI encoding
		addstr(&mem, " " DIR_SEP_STR " ..", 0);
		// Fields #2-4 empty for all dirs
		// Fields #5-6 are empty strings, to keep this sorted first
		addchars(&mem, 0, 3 + 2);
		cnt++;
	}

	while ((cnt < MAX_DIR_FILES) && (ep = readdir(dp)))
	{
		wjstrcat(full_name, PATHBUF, dir, l, ep->d_name, NULL);

		// Error getting file details
		if (stat(full_name, &buf) < 0) continue;

		if (!dt->show_hidden && (ep->d_name[0] == '.')) continue;

#ifdef WIN32
		subdir = S_ISDIR(buf.st_mode);
#else
		subdir = (ep->d_type == DT_DIR) || S_ISDIR(buf.st_mode);
#endif
		tf = 'F'; // Type flag: 'D' for dir, 'F' for file
		if (subdir)
		{
			if (!dt->allow_dirs) continue;
			// Don't look at '.' or '..'
			if (!strcmp(ep->d_name, ".") || !strcmp(ep->d_name, ".."))
				continue;
			tf = 'D';
		}
		else if (!dt->allow_files) continue;

		/* Remember which row has matching name */
		if (select && !strcmp(ep->d_name, select)) dt->idx = cnt;

		cnt++;

		// Field #0 - original name
		addstr(&mem, ep->d_name, 0);
		// Field #1 - type flag + name in GUI encoding
		addchars(&mem, tf, 1);
		nm = gtkuncpy(NULL, ep->d_name, 0);
		addstr(&mem, nm, 0);
		// Fields #2-4 empty for dirs
		if (subdir) addchars(&mem, 0, 3);
		else
		{
			// Field #2 - file size
#ifdef WIN32
			n = snprintf(tmp_txt, 64, "%I64u", (unsigned long long)buf.st_size);
#else
			n = snprintf(tmp_txt, 64, "%llu", (unsigned long long)buf.st_size);
#endif
			memset(txt_size, ' ', 20);
			dest = txt_size + 20; *dest-- = '\0';
			for (src = tmp_txt + n - 1; src - tmp_txt > 2; )
			{
				*dest-- = *src--;
				*dest-- = *src--;
				*dest-- = *src--;
				*dest-- = ',';
			}
			while (src - tmp_txt >= 0) *dest-- = *src--;
			addstr(&mem, txt_size, 0);
			// Field #3 - file type (extension)
			src = strrchr(nm, '.');
			if (src && (src != nm) && src[1])
			{
				src = g_utf8_strup(src + 1, -1);
				addstr(&mem, src, 0);
				g_free(src);
			}
			else addchars(&mem, 0, 1);
			// Field #4 - file modification time
			strcpy(txt_date, " "); // to sort failed files after dirs
			lt = localtime(&buf.st_mtime);
			/* !!! localtime() can fail and return NULL if given
			 * "wrong" input value */
			if (lt) strftime(txt_date, 60, "%Y-%m-%d   %H:%M.%S", lt);
			addstr(&mem, txt_date, 0);
		}
		// Field #5 - case-insensitive sort key
		src = isort_key(nm);
		addstr(&mem, src, 0);
		g_free(src);
		// Field #6 - alphabetic (case-sensitive) sort key
		src = g_utf8_collate_key(nm, -1);
		addstr(&mem, src, 0);
		g_free(src);
		g_free(nm);
	}
	dt->cnt = cnt;

	/* Now add index array and mapping arrays to all this */
	l = (~(unsigned)mem.here + 1) & (sizeof(int) - 1);
	n = cnt * COL_MAX;
	getmemx2(&mem, l + (n + cnt) * sizeof(int));
	// Fill index array
	tc = dt->fcols = (void *)(mem.buf + mem.here + l);
	src = mem.buf;
	while (n-- > 0)
	{
		*tc = src - (char *)tc;
		tc++;
		src += strlen(src) + 1;
	}
	// Setup mapping array
	dt->fmap = tc;

	dt->files = mem;
}

/* Scan directory, populate widgets; return 1 if success, 0 if total failure,
 * -1 if failed with original dir and scanned a different one */
#define PREVIEW_SIZE 220 /* Max width/height of the preview image, aspect
	 * ratio preserved */

/* Put the floating preview window right beside the dialog - on its right
 * side, or on its left if there is no room - level with its top. Only
 * works where the program may position its windows (X11, Windows). */
static void fpick_preview_place(GtkWidget *prev)
{
	GtkWindow *dlg = gtk_window_get_transient_for(GTK_WINDOW(prev));
	GdkWindow *gw;
	GdkRectangle fr;
	GdkRectangle mg;
	GdkMonitor *mon;
	int pw, ph, x, y;


	if (!dlg) return;
	gw = gtk_widget_get_window(GTK_WIDGET(dlg));
	if (!gw) return;
	gdk_window_get_frame_extents(gw, &fr);
	gtk_window_get_size(GTK_WINDOW(prev), &pw, &ph);
	(void)ph;
	mon = gdk_display_get_monitor_at_window(gdk_window_get_display(gw), gw);
	if (mon) gdk_monitor_get_geometry(mon, &mg);
	else mg.x = 0 , mg.width = 1 << 30;

	x = fr.x + fr.width + 6;
	if (x + pw > mg.x + mg.width)
	{
		x = fr.x - pw - 6;
		if (x < 0) x = 0;
	}
	y = fr.y;
	gtk_window_move(GTK_WINDOW(prev), x, y);
}

static gboolean fpick_dlg_moved(GtkWidget *dlg, GdkEventConfigure *ev,
	gpointer prev)
{
	if (gtk_widget_get_visible(GTK_WIDGET(prev)))
		fpick_preview_place(GTK_WIDGET(prev));
	return (FALSE);
}

/* The dialog got shown: bring the preview along, if it has a picture */
static void fpick_dlg_mapped(GtkWidget *dlg, gpointer prev)
{
	GtkWidget *img = g_object_get_data(G_OBJECT(prev), "fpick_thumb");

	if (img && (gtk_image_get_storage_type(GTK_IMAGE(img)) ==
		GTK_IMAGE_PIXBUF))
	{
		gtk_widget_show(GTK_WIDGET(prev));
		fpick_preview_place(GTK_WIDGET(prev));
	}
}

static void fpick_dlg_unmapped(GtkWidget *dlg, gpointer prev)
{
	gtk_widget_hide(GTK_WIDGET(prev));
}

static void fpick_dlg_destroyed(GtkWidget *dlg, gpointer prev)
{
	gtk_widget_destroy(GTK_WIDGET(prev));
}

/* Updates the single large preview to show the given file - or clears it,
 * for directories/non-image files/decode failures. Deliberately NOT using
 * any of mtPaint's own load_image()/load_image_scale() family: those load
 * into the user's actual open image (load_image_scale() is even
 * documented as "only allowed mode is FS_LAYER_LOAD" - not a generic
 * preview API) - GDK's own pixbuf loader is used instead, entirely
 * independent of mtPaint's image state. This means formats GDK doesn't
 * natively decode (e.g. AVIF) show no preview for now. */
static void fpick_preview_update(fpick_dd *dt, char *fname, int is_dir)
{
	GdkPixbuf *pic = NULL;

	if (!is_dir && file_type_by_ext(fname, FF_IMAGE))
	{
		char path[PATHBUF];

		snprintf(path, PATHBUF, "%s%s", dt->txt_directory, fname);
		pic = gdk_pixbuf_new_from_file_at_scale(path,
			PREVIEW_SIZE, PREVIEW_SIZE, TRUE, NULL);
	}
	else if (!is_dir && layers_is_zip_name(fname))
	{
		/* .mtpz: show the preview.png stored in the archive */
		char path[PATHBUF];
		unsigned char *buf;
		size_t len = 0;

		snprintf(path, PATHBUF, "%s%s", dt->txt_directory, fname);
		buf = zip_read_file(path, "preview.png", &len);
		if (buf)
		{
			GdkPixbufLoader *ld = gdk_pixbuf_loader_new();
			GdkPixbuf *src = NULL;

			if (gdk_pixbuf_loader_write(ld, buf, len, NULL) &
				gdk_pixbuf_loader_close(ld, NULL))
				src = gdk_pixbuf_loader_get_pixbuf(ld);
			if (src)
			{
				int w = gdk_pixbuf_get_width(src);
				int h = gdk_pixbuf_get_height(src);
				int m = w > h ? w : h;

				if (m > PREVIEW_SIZE)
					pic = gdk_pixbuf_scale_simple(src,
						w * PREVIEW_SIZE / m ? w * PREVIEW_SIZE / m : 1,
						h * PREVIEW_SIZE / m ? h * PREVIEW_SIZE / m : 1,
						GDK_INTERP_BILINEAR);
				else pic = g_object_ref(src);
			}
			g_object_unref(ld);
			free(buf);
		}
	}
	if (!dt->thumbview) return; // Not built yet
	gtk_image_set_from_pixbuf(GTK_IMAGE(dt->thumbview), pic);
	/* The floating window is there only while there is something to show */
	if (dt->prevwin)
	{
		GtkWindow *dlg = gtk_window_get_transient_for(
			GTK_WINDOW(dt->prevwin));

		if (pic && dlg && gtk_widget_get_mapped(GTK_WIDGET(dlg)))
		{
			gtk_widget_show(dt->prevwin);
			fpick_preview_place(dt->prevwin);
		}
		else gtk_widget_hide(dt->prevwin);
	}
	if (pic) g_object_unref(pic);
}

static int fpick_scan_directory(fpick_dd *dt, char *name, char *select)
{
	DIR	*dp;
	char	*cp, *parent = NULL;
	char	full_name[PATHBUF];
	int len, fail, res = 1;


	strncpy0(full_name, name, PATHBUF - 1);
	len = strlen(full_name);
	/* Ensure the invariant */
	if (!len || (full_name[len - 1] != DIR_SEP))
		full_name[len++] = DIR_SEP , full_name[len] = 0;
	/* Step up the path till a searchable dir is found */
	fail = 0;
	while (!(dp = opendir(full_name)))
	{
		res = -1; // Remember that original path was invalid
		full_name[len - 1] = 0;
		cp = strrchr(full_name, DIR_SEP);
		// Try to go one level up
		if (cp) len = cp - full_name + 1;
		// No luck - restart with current dir
		else if (!fail++)
                {
			(void)!getcwd(full_name, PATHBUF - 1);
			len = strlen(full_name);
			full_name[len++] = DIR_SEP;
                }
		// If current dir hasn't helped either, give up
		else return (0);
		full_name[len] = 0;
	}

	/* If we're going up the path and want to show from where */
	if (!select)
	{
		if (!strncmp(dt->txt_directory, full_name, len) &&
			dt->txt_directory[len])
		{
			cp = strchr(dt->txt_directory + len, DIR_SEP); // Guaranteed
			parent = dt->txt_directory + len;
			select = parent = g_strndup(parent, cp - parent);
		}
	}
	/* If we've nothing to show */
	else if (!select[0]) select = NULL; 

	strncpy(dt->txt_directory, full_name, PATHBUF);
	fpick_directory_new(dt, full_name);	// Register directory in combo

	scan_dir(dt, dp, select);
	g_free(parent);
	closedir(dp);
	filter_dir(dt, dt->txt_mask);

	cmd_reset(dt->list, dt);

	/* Clear the preview - the old selection (if any) no longer applies
	 * in the new directory; it'll repopulate as soon as something gets
	 * selected in the (freshly reset) list. */
	fpick_preview_update(dt, "", TRUE);

	return (res);
}

static void fpick_enter_dir_via_list(fpick_dd *dt, char *name)
{
	char ndir[PATHBUF], *c;
	int l;

	strncpy(ndir, dt->txt_directory, PATHBUF);
	l = strlen(ndir);
	if (!strcmp(name, ".."))	// Go to parent directory
	{
		if (l && (ndir[l - 1] == DIR_SEP)) ndir[--l] = '\0';
		c = strrchr(ndir, DIR_SEP);
		if (c) *c = '\0';
		else /* Already in root directory */
		{
#ifdef WIN32
			fpick_scan_drives(dt);
#endif
			return;
		}
	}
	else strnncat(ndir, name, PATHBUF);
	fpick_cleanse_path(ndir);
	fpick_scan_directory(dt, ndir, NULL);	// Enter new directory
}

static void fpick_ok(fpick_dd *dt)
{
	int *rp = dt->fcols + dt->idx * COL_MAX;
	char *txt_name = RELREF(rp[COL_FILE]), *txt_size = RELREF(rp[COL_SIZE]);

	/* Directory selected */
	if (!txt_size[0]) fpick_enter_dir_via_list(dt, txt_name);
	/* File selected */
	else fpick_btn(dt, NULL, op_EVT_OK, NULL);
}

static void fpick_select(fpick_dd *dt, void **wdata, int what, void **where)
{
	int *rp = dt->fcols + dt->idx * COL_MAX;
	char *txt_name = RELREF(rp[COL_FILE]), *txt_size = RELREF(rp[COL_SIZE]);

	// File selected
	if (txt_size[0]) cmd_setv(dt->entry, txt_name, PATH_VALUE);

	/* Update the single large preview to match - one-way sync only
	 * (list -> preview), as agreed; navigation stays list-only. */
	fpick_preview_update(dt, txt_name, !txt_size[0]);
}

/* Return 1 if changed directory, 0 if directory was the same, -1 if tried
 * to change but failed */
static int fpick_enter_dirname(fpick_dd *dt, const char *name, int l)
{
	char txt[PATHBUF], *ctxt;
	int res = 0;

	if (name) name = g_strndup(name, l);
	else
	{
		cmd_read(dt->combo, dt);
		name = g_strdup(dt->cdir);
	}
	gtkncpy(txt, name, PATHBUF);

	fpick_cleanse_path(txt); // Path might have been entered manually

	if (strcmp(txt, dt->txt_directory) &&
		// Only do something if the directory is new
		((res = fpick_scan_directory(dt, txt, NULL)) <= 0))
	{	// Directory doesn't exist so tell user
		ctxt = g_strdup_printf(__("Could not access directory %s"), name);
		alert_box(_("Error"), ctxt, NULL);
		g_free(ctxt);
		res = res < 0 ? 1 : -1;
	}
	g_free((char *)name);
	return (res);
}

static void fpick_combo_changed(fpick_dd *dt, void **wdata, int what, void **where)
{
	fpick_enter_dirname(dt, NULL, 0);
}

typedef struct {
	char *title, *what;
	void **xw; // parent widget-map
	void **cancel, **delete, **rename, **create;
	void **res;
	int dir;
	char fname[PATHBUF];
} fdialog_dd;

#define WBbase fdialog_dd
static void *fdialog_code[] = {
	ONTOP(xw), DIALOGpm(title),
	BORDER(LABEL, 8),
	WLABELp(what),
	XPENTRY(fname, PATHBUF), FOCUS,
	WDONE, // vbox
	BORDER(BUTTON, 2),
	REF(cancel), CANCELBTN(_("Cancel"), dialog_event),
	UNLESSx(dir, 1),
		REF(delete), BUTTON(_("Delete"), dialog_event),
		REF(rename), OKBTN(_("Rename"), dialog_event),
	ENDIF(1),
	IFx(dir, 1),
		REF(create), OKBTN(_("Create"), dialog_event),
	ENDIF(1),
	RAISED, WDIALOG(res)
};
#undef WBbase

static void fpick_file_dialog(fpick_dd *dt, void **wdata, int what, void **where,
	void *xdata)
{
	fdialog_dd tdata, *ddt;
	char fnm[PATHBUF], *tmp, *fname = NULL, *snm = NULL;
	void **dd;
	int uninit_(l), res, row = (int)xdata;


	memset(&tdata, 0, sizeof(tdata));
	tdata.xw = wdata;
	if (row >= 0) /* Doing things to selected file */
	{
		fname = RELREF(dt->fcols[COL_FILE + dt->idx * COL_MAX]);
		if (!strcmp(fname, "..")) return; // Up-dir
#ifdef WIN32
		if (fname[1] == ':') return; // Drive
#endif

		snprintf(tdata.title = fnm, sizeof(fnm),
			"%s / %s", __("Delete"), __("Rename"));
		tdata.what = _("Enter the new filename");
		strncpy0(tdata.fname, fname, PATHBUF);
	}
	else
	{
		tdata.title = _("Create Directory");
		tdata.what = _("Enter the name of the new directory");
		tdata.dir = TRUE;
	}
	dd = run_create(fdialog_code, &tdata, sizeof(tdata)); // run dialog

	/* Retrieve results */
	run_query(dd);
	ddt = GET_DDATA(dd);
	where = origin_slot(ddt->res);
	res = where == ddt->delete ? 2 : where == ddt->rename ? 3 :
		where == ddt->create ? 4 : 1;

	if (res > 1)
	{
		l = strlen(dt->txt_directory);
		wjstrcat(fnm, PATHBUF, dt->txt_directory, l, ddt->fname, NULL);
		// The source name SHOULD NOT get truncated, ever
		if (fname) snm = g_strconcat(dt->txt_directory, fname, NULL);
	}
	run_destroy(dd);

	tmp = NULL;
	if (res == 2) // Delete file or directory
	{
		char *ts = g_strdup_printf(__("Do you really want to delete \"%s\" ?"),
			RELREF(dt->fcols[COL_NAME + dt->idx * COL_MAX]) + 1);
		int r = alert_box(_("Warning"), ts, _("No"), _("Yes"), NULL);
		g_free(ts);
		if (r == 2)
		{
			if (remove(snm)) tmp = _("Unable to delete");
		}
		else res = 1;
	}
	else if (res == 3) // Rename file or directory
	{
		if (rename(snm, fnm)) tmp = _("Unable to rename");
	}
	else if (res == 4) // Create directory
	{
#ifdef WIN32
		if (mkdir(fnm))
#else
		if (mkdir(fnm, 0777))
#endif
			tmp = _("Unable to create directory");
	}
	g_free(snm);

	if (tmp) alert_box(_("Error"), tmp, NULL);
	else if (res > 1)
	{
		if (row >= 0) /* Deleted/renamed a file - move down */
		{
			if (++row >= dt->cntx) row = dt->cntx - 2;
			row = dt->fmap[row];
			row = COL_FILE + row * COL_MAX;
			// !!! "fcols" will get overwritten
			strncpy0(tmp = fnm, RELREF(dt->fcols[row]), PATHBUF);
		}
		else tmp = fnm + l; /* Created a directory - move to it */

		fpick_scan_directory(dt, dt->txt_directory, tmp);
	}
}

static int fpick_wildcard(fpick_dd *dt, int button)
{
	char ctxt[PATHTXT];
	char *ds, *nm, *mask = dt->txt_mask;

	cmd_peekv(dt->entry, ctxt, PATHTXT, PATH_RAW);
	/* Presume filename if called by user pressing "OK", pattern otherwise */
	if (button)
	{
		/* If user had changed directory in the combo */
		if (fpick_enter_dirname(dt, NULL, 0)) return (FALSE);
		/* If file entry is hidden anyway */
		if (!dt->allow_files) return (TRUE);
		/* Filename must have some chars and no wildcards in it */
		if (ctxt[0] && !ctxt[strcspn(ctxt, "?*")]) return (TRUE);
	}

	/* Do we have directory in here? */
	ds = strrchr(ctxt, DIR_SEP);
#ifdef WIN32 /* Allow '/' separator too */
	if ((nm = strrchr(ds ? ds : ctxt, '/'))) ds = nm;
#endif

	/* Store filename pattern */
	nm = ds ? ds + 1 : ctxt;
	strncpy0(mask, nm, PATHTXT - 1);
	if (mask[0] && !strchr(mask, '*'))
	{
		/* Add a '*' at end if one isn't present in string */
		int l = strlen(mask);
		mask[l++] = '*';
		mask[l] = '\0';
	}

	/* Have directory - enter it */
	if (ds && (fpick_enter_dirname(dt, ctxt, ds + 1 - ctxt) > 0))
	{	// Opened a new dir - skip redisplay
		cmd_setv(dt->entry, nm, PATH_RAW); // Cut dir off
	}
	else
	{	/* Redisplay only files that match pattern */
		filter_dir(dt, mask);
		cmd_reset(dt->list, dt);
	}

	/* Don't let pattern pass as filename */
	return (FALSE);
}

/* "Tab completion" for entry field, like in GtkFileSelection */
static int fpick_entry_key(fpick_dd *dt, void **wdata, int what, void **where,
	key_ext *keydata)
{
	if (keydata->key != KEY(Tab)) return (FALSE);
	fpick_wildcard(dt, FALSE);
	return (TRUE);
}

// !!! May get NULLs in "wdata" and "where" when called from other handlers
static void fpick_btn(fpick_dd *dt, void **wdata, int what, void **where)
{
	if (what == op_EVT_CANCEL) do_evt_1_d(dt->cancel);
	else if (fpick_wildcard(dt, TRUE)) do_evt_1_d(dt->ok);
}

static void set_fname(fpick_dd *dt, char *name, int raw)
{
	char txt[PATHTXT];

	if (!raw)
	{
		/* Ensure that path is absolute */
		resolve_path(txt, PATHBUF, name);
		/* Separate the filename */
		name = strrchr(txt, DIR_SEP);
		*name++ = '\0';
		// Scan directory, populate boxes if successful
		if (!fpick_scan_directory(dt, txt, "")) return;
	}
	cmd_setv(dt->entry, name, raw ? PATH_RAW : PATH_VALUE);
}

/* Store things to inifile */
static void fpick_destroy(fpick_dd *dt, void **wdata)
{
	char txt[64], buf[PATHBUF];
	int i;

	/* Remember recently used directories */
	for (i = 0; i < FPICK_COMBO_ITEMS; i++)
	{
		gtkncpy(buf, dt->cpp[i], PATHBUF);
		sprintf(txt, "fpick_dir_%i", i);
		inifile_set(txt, buf);
	}

	inifile_set_gboolean("fpick_case_insensitive", case_insensitive);
	inifile_set_gboolean("fpick_show_hidden", dt->show_hidden );
}

static void fpick_iconbar_click(fpick_dd *dt, void **wdata, int what, void **where)
{
	char fnm[PATHBUF];
	int id = TOOL_ID(where);

	cmd_read(where, dt);
	switch (id)
	{
	case FPICK_ICON_UP:
		fpick_enter_dir_via_list(dt, "..");
		break;
	case FPICK_ICON_HOME:
		cmd_read(dt->entry, dt);
		file_in_homedir(fnm, dt->fname, PATHBUF);
		set_fname(dt, fnm, FALSE);
		break;
	case FPICK_ICON_DIR:
		fpick_file_dialog(dt, wdata, 0, NULL, (void *)(-1));
		break;
	case FPICK_ICON_HIDDEN:
		fpick_scan_directory(dt, dt->txt_directory, "");
		break;
	case FPICK_ICON_CASE:
		cmd_setv(dt->list, (void *)dt->fsort, LISTC_SORT);
		break;
	}
}

void fpick_get_filename(GtkWidget *fp, char *buf, int len, int raw)
{
	fpick_dd *dt = GET_DDATA(get_wdata(fp, FP_KEY));
	if (raw) cmd_peekv(dt->entry, buf, len, PATH_RAW);
	else
	{
		cmd_read(dt->entry, dt);
		snprintf(buf, len, "%s%s", dt->txt_directory, dt->fname);
	}
}

void fpick_set_filename(GtkWidget *fp, char *name, int raw)
{
	set_fname(GET_DDATA(get_wdata(fp, FP_KEY)), name, raw);
}

#define WBbase fpick_dd
static void *fpick_code[] = {
	IDENT(FP_KEY),
	WPWHEREVER, WINDOWpm(title), EVENT(DESTROY, fpick_destroy),
	HBOXP,
	// ------- Combo Box -------
	REF(combo), COMBOENTRY(cdir, cpp, fpick_combo_changed),
	// ------- Toolbar -------
	TOOLBAR(fpick_iconbar_click),
	TBBUTTON(_("Up"), XPM_ICON(up), FPICK_ICON_UP),
	TBBUTTON(_("Home"), XPM_ICON(home), FPICK_ICON_HOME),
	TBBUTTON(_("Create New Directory"), XPM_ICON(newdir), FPICK_ICON_DIR),
	TBTOGGLE(_("Show Hidden Files"), XPM_ICON(hidden), FPICK_ICON_HIDDEN,
		show_hidden),
	TBTOGGLEv(_("Case Insensitive Sort"), XPM_ICON(case), FPICK_ICON_CASE,
		case_insensitive),
	WDONE, WDONE,
	// ------- File List -------
	REF(listbox), XHBOXP,
	XSCROLL(1, 2), // auto/always
	WLIST,
	NRFILECOLUMNDax(_("Name"), COL_NAME, 250, 0, "fpick_col1"),
	NRTXTCOLUMNDaxx(_("Size"), COL_SIZE, 64, 2, "fpick_col2", "8,888,888,888"),
	NRTXTCOLUMNDax(_("Type"), COL_TYPE, 80, 2, "fpick_col3"),
	NRTXTCOLUMNDax(_("Modified"), COL_TIME, 150, 1, "fpick_col4"),
	COLUMNDATA(fcols, COL_MAX * sizeof(int)),
	REF(list), LISTCX(idx, cntx, fsort, fmap, fpick_select, fpick_file_dialog),
	EVENT(OK, fpick_ok), EVENT(CHANGE, fpick_sort),
	UNLESS(entry_f), FOCUS,
	CLEANUP(files.buf),
	WDONE,
	// (The preview lives in its own floating window - see fpick() below)
	// ------- Extra widget section -------
	REF(hbox), HBOXPr, WDONE,
	// ------- Entry Box -------
	HBOXP,
	REF(entry), XPENTRY(fname, PATHBUF),
	EVENT(KEY, fpick_entry_key), EVENT(OK, fpick_btn),
	UNLESS(allow_files), HIDDEN, IF(entry_f), FOCUS,
	WDONE,
	// ------- Buttons -------
	HBOX,
	MINWIDTH(110), EBUTTON(_("OK"), fpick_btn),
	MINWIDTH(110), ECANCELBTN(_("Cancel"), fpick_btn),
	WEND
};
#undef WBbase

GtkWidget *fpick(GtkWidget **box, char *title, int flags, void **r)
{
	fpick_dd tdata, *dt;
	void **res;
	int i;

	memset(&tdata, 0, sizeof(tdata));
	tdata.title = title;
	tdata.flags = flags;
	tdata.ok = NEXT_SLOT(r);
	tdata.cancel = SLOT_N(r, 2);

	tdata.entry_f = tdata.flags & FPICK_ENTRY;

	tdata.fsort = 1; // By name column, ascending

	case_insensitive = inifile_get_gboolean("fpick_case_insensitive", TRUE );

	tdata.show_hidden = inifile_get_gboolean("fpick_show_hidden", FALSE );
	tdata.allow_files = !(tdata.flags & FPICK_DIRS_ONLY);
	tdata.allow_dirs = TRUE;

	// Pointers can't yet be properly prepared, so the combo is created empty
	tdata.cdir = "";
	tdata.cpp = tdata.cp;

	res = run_create(fpick_code, &tdata, sizeof(tdata));
	dt = GET_DDATA(res);

	/* Single large preview of the list's current selection - a plain
	 * GtkImage, since vcode's DSL has no such widget. It lives in its own
	 * small floating window, beside the dialog rather than inside it, so
	 * it takes no room from the file list nor from the per-format Save
	 * options (dt->hbox, below). */
	{
		GtkWidget *parent, *dlg = GET_REAL_WINDOW(res), *prev, *frame;

		dt->thumbview = gtk_image_new();
		gtk_widget_show(dt->thumbview);

		prev = dt->prevwin = gtk_window_new(GTK_WINDOW_TOPLEVEL);
		gtk_window_set_type_hint(GTK_WINDOW(prev),
			GDK_WINDOW_TYPE_HINT_UTILITY);
		gtk_window_set_decorated(GTK_WINDOW(prev), FALSE);
		gtk_window_set_resizable(GTK_WINDOW(prev), FALSE);
		gtk_window_set_accept_focus(GTK_WINDOW(prev), FALSE);
		gtk_window_set_focus_on_map(GTK_WINDOW(prev), FALSE);
		gtk_window_set_skip_taskbar_hint(GTK_WINDOW(prev), TRUE);
		gtk_window_set_transient_for(GTK_WINDOW(prev), GTK_WINDOW(dlg));
		gtk_window_set_default_size(GTK_WINDOW(prev),
			PREVIEW_SIZE + 12, PREVIEW_SIZE + 12);

		frame = gtk_frame_new(NULL);
		gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_OUT);
		gtk_widget_show(frame);
		gtk_container_add(GTK_CONTAINER(frame), dt->thumbview);
		gtk_container_add(GTK_CONTAINER(prev), frame);

		/* Follows the dialog: moves with it, hides when it is hidden,
		 * goes away when it is destroyed */
		g_signal_connect(G_OBJECT(dlg), "configure-event",
			G_CALLBACK(fpick_dlg_moved), prev);
		g_object_set_data(G_OBJECT(prev), "fpick_thumb", dt->thumbview);
		g_signal_connect(G_OBJECT(dlg), "map",
			G_CALLBACK(fpick_dlg_mapped), prev);
		g_signal_connect(G_OBJECT(dlg), "unmap",
			G_CALLBACK(fpick_dlg_unmapped), prev);
		g_signal_connect(G_OBJECT(dlg), "destroy",
			G_CALLBACK(fpick_dlg_destroyed), prev);

		/* dt->hbox (the "Extra widget section" canvas.c fills in with
		 * per-format Save options - quality/compression sliders, the
		 * transparent colour index, etc.) must stay at a compact,
		 * natural row height instead of growing with the window. */
		gtk_widget_set_vexpand(GTK_WIDGET(dt->hbox[0]), FALSE);
		parent = gtk_widget_get_parent(GTK_WIDGET(dt->hbox[0]));
		if (GTK_IS_BOX(parent)) gtk_container_child_set(
			GTK_CONTAINER(parent), GTK_WIDGET(dt->hbox[0]),
			"expand", FALSE, "fill", FALSE, NULL);
	}

	for (i = 0; i < FPICK_COMBO_ITEMS; i++)
	{
		char txt[64];
		sprintf(txt, "fpick_dir_%i", i);
		gtkuncpy(dt->cp[i] = dt->combo_items[i],
			inifile_get(txt, ""), PATHTXT);
	}
	dt->cpp = dt->cp;
	cmd_reset(dt->combo, dt);

	*box = dt->hbox[0];
	return (GET_REAL_WINDOW(res));
}

#endif				/* mtPaint fpicker */




#ifdef U_FPICK_GTKFILESEL		/* GtkFileSelection based dialog */

GtkWidget *fpick(GtkWidget **box, char *title, int flags, void **r)
{
	GtkWidget *fp;
	GtkFileSelection *fs;

	fp = gtk_file_selection_new(__(title));
	fs = GTK_FILE_SELECTION(fp);
	if ( flags & FPICK_DIRS_ONLY )
	{
		gtk_widget_hide(GTK_WIDGET(fs->selection_entry));
		gtk_widget_set_sensitive(GTK_WIDGET(fs->file_list),
			FALSE);		// Don't let the user select files
	}

	gtk_signal_connect_object(GTK_OBJECT(fs->ok_button), "clicked",
		GTK_SIGNAL_FUNC(do_evt_1_d), (gpointer)NEXT_SLOT(r));
	gtk_signal_connect_object(GTK_OBJECT(fs->cancel_button), "clicked",
		GTK_SIGNAL_FUNC(do_evt_1_d), (gpointer)SLOT_N(r, 2));

	*box = pack(fs->main_vbox, gtk_hbox_new(FALSE, 0));
	gtk_widget_show(*box);

	return (fp);
}

void fpick_get_filename(GtkWidget *fp, char *buf, int len, int raw)
{
	char *fname = (char *)gtk_entry_get_text(GTK_ENTRY(
		GTK_FILE_SELECTION(fp)->selection_entry));
	if (raw) strncpy0(buf, fname, len);
	else
	{
#ifdef WIN32 /* Widget returns filename in UTF8 */
		gtkncpy(buf, gtk_file_selection_get_filename(GTK_FILE_SELECTION(fp)), len);
#else
		strncpy0(buf, gtk_file_selection_get_filename(GTK_FILE_SELECTION(fp)), len);
#endif
		/* Make sure directory paths end with DIR_SEP */
		if (fname[0]) return;
		raw = strlen(buf);
		if (!raw || (buf[raw - 1] != DIR_SEP))
		{
			if (raw > len - 2) raw = len - 2;
			buf[raw] = DIR_SEP;
			buf[raw + 1] = '\0';
		}
	}
}

void fpick_set_filename(GtkWidget *fp, char *name, int raw)
{
	if (raw) gtk_entry_set_text(GTK_ENTRY(
		GTK_FILE_SELECTION(fp)->selection_entry), name);
#ifdef WIN32 /* Widget wants filename in UTF8 */
	else
	{
		name = gtkuncpy(NULL, name, 0);
		gtk_file_selection_set_filename(GTK_FILE_SELECTION(fp), name);
		g_free(name);
	}
#else
	else gtk_file_selection_set_filename(GTK_FILE_SELECTION(fp), name);
#endif
}

#endif		 /* GtkFileSelection based dialog */
