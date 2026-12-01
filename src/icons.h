/*	icons.h
	Copyright (C) 2007-2010 Mark Tyler and Dmitry Groshev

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


#define XPM_ICON(X) desc_##X##_xpm
#ifdef DEFINE_ICONS
#define DEF_XPM_ICON(X) xpm_icon_desc desc_##X##_xpm = { #X, xpm_##X##_xpm };
#else
#define DEF_XPM_ICON(X) extern xpm_icon_desc desc_##X##_xpm;
#endif

extern char *xpm_open_xpm[];
extern char *xpm_new_xpm[];


extern char *icon_xpm[];

DEF_XPM_ICON(brcosa);
DEF_XPM_ICON(case);
DEF_XPM_ICON(centre);
DEF_XPM_ICON(clone);
DEF_XPM_ICON(close);
DEF_XPM_ICON(copy);
DEF_XPM_ICON(cut);
DEF_XPM_ICON(down);
DEF_XPM_ICON(ellipse2);
DEF_XPM_ICON(ellipse);
DEF_XPM_ICON(flip_hs);
DEF_XPM_ICON(flip_vs);
DEF_XPM_ICON(flood);
DEF_XPM_ICON(grad_place);
DEF_XPM_ICON(hidden);
DEF_XPM_ICON(home);
DEF_XPM_ICON(lasso);
DEF_XPM_ICON(line);
DEF_XPM_ICON(mode_blend);
DEF_XPM_ICON(mode_cont);
DEF_XPM_ICON(mode_csel);
DEF_XPM_ICON(mode_mask);
DEF_XPM_ICON(mode_opac);
DEF_XPM_ICON(mode_tint2);
DEF_XPM_ICON(mode_tint);
DEF_XPM_ICON(new);
DEF_XPM_ICON(newdir);
DEF_XPM_ICON(open);
DEF_XPM_ICON(paint);
DEF_XPM_ICON(pan);
DEF_XPM_ICON(paste);
DEF_XPM_ICON(polygon);
DEF_XPM_ICON(rect1);
DEF_XPM_ICON(rect2);
DEF_XPM_ICON(redo);
DEF_XPM_ICON(rotate_as);
DEF_XPM_ICON(rotate_cs);
DEF_XPM_ICON(save);
DEF_XPM_ICON(select);
DEF_XPM_ICON(selinv);
DEF_XPM_ICON(selmask);
DEF_XPM_ICON(selalpha);
DEF_XPM_ICON(shuffle);
DEF_XPM_ICON(smudge);
DEF_XPM_ICON(text);
DEF_XPM_ICON(undo);
DEF_XPM_ICON(up);
DEF_XPM_ICON(cline);
DEF_XPM_ICON(layers);
DEF_XPM_ICON(picker);
//DEF_XPM_ICON(config);
/* Tool-settings icons, for the size/flow/opacity spinbuttons merged into
 * the Tools toolbar - see toolbar_code[] in toolbar.c */
DEF_XPM_ICON(size);
DEF_XPM_ICON(flow);
DEF_XPM_ICON(opac);
/* Icon for the "Gradient Mode" toggle button (TBBOXTOGxv, SETB_GRAD) -
 * distinct from grad_place, the "Place Gradient" TOOL icon (TTB_GRAD) */
DEF_XPM_ICON(mode_grad);
/* Icon for the file picker's "Thumbnail View" toggle (fpick.c) */
DEF_XPM_ICON(thumbs);
/* Icons for the active-channel indicator (Alpha/Selection/Mask) in the
 * Parameters toolbar - swapped at runtime based on mem_channel, see
 * toolbar.c's toolbar_update_settings() */
DEF_XPM_ICON(alpha);
DEF_XPM_ICON(selection);
DEF_XPM_ICON(mask);
/* Icons for the Layers window's field labels (Name/Position/Transparent
 * Colour) - purely decorative, no click action - see layer.c */
DEF_XPM_ICON(layername);
DEF_XPM_ICON(position);
DEF_XPM_ICON(transcol);
DEF_XPM_ICON(composite);
DEF_XPM_ICON(deleteall);
DEF_XPM_ICON(laysel);
DEF_XPM_ICON(animation);
DEF_XPM_ICON(anim_seq);
DEF_XPM_ICON(anim_stack);
DEF_XPM_ICON(rgbchan);
DEF_XPM_ICON(rgbchan_dis);
DEF_XPM_ICON(alpha_dis);
DEF_XPM_ICON(selection_dis);
DEF_XPM_ICON(mask_dis);
/* Simple grid icon (red background, black grid lines) for the "Choose
 * Pattern ..." menu item - see mainwindow.c's main_menu_code[] */
DEF_XPM_ICON(pattern);
/* Effects-menu icons for Invert / Greyscale (linear & gamma) / Sharpen &
 * Unsharp Mask / Soften & Gaussian Blur - see mainwindow.c's
 * main_menu_code[]. Each "stronger/enhanced" variant of a pair (Unsharp
 * Mask, Gaussian Blur) uses red; the milder one (Sharpen, Soften) and
 * the gamma-corrected greyscale variant use blue - consistent, at-a-
 * glance colour coding across the whole set. */
DEF_XPM_ICON(fx_invert);
DEF_XPM_ICON(fx_grey_lin);
DEF_XPM_ICON(fx_grey_gamma);
DEF_XPM_ICON(fx_sharpen);
DEF_XPM_ICON(fx_unsharp);
DEF_XPM_ICON(fx_soften);
DEF_XPM_ICON(fx_gauss);
/* Image-menu icons for Convert To RGB/Indexed, Scale/Resize Canvas, and
 * Free Rotate/Skew - see mainwindow.c's main_menu_code[]. */
DEF_XPM_ICON(fx_torgb);
DEF_XPM_ICON(fx_toindexed);
DEF_XPM_ICON(fx_scalecanvas);
DEF_XPM_ICON(fx_resizecanvas);
DEF_XPM_ICON(crop);
DEF_XPM_ICON(fx_freerotate);
DEF_XPM_ICON(fx_distort);
DEF_XPM_ICON(fx_skew);
DEF_XPM_ICON(fx_segment);
DEF_XPM_ICON(fx_map);
DEF_XPM_ICON(fx_threshold);
/* Effects-menu icons for Kuwahara-Nagao Blur, Emboss, Dilate, Erode, and
 * the Channels menu's "Delete ..." - see mainwindow.c's main_menu_code[]. */
DEF_XPM_ICON(fx_kuwahara);
DEF_XPM_ICON(fx_emboss);
DEF_XPM_ICON(fx_dilate);
DEF_XPM_ICON(fx_erode);
DEF_XPM_ICON(fx_chandelete);
/* Effects-menu / Effects-toolbar icon for "Auto-Adjust (aaRGB)". */
DEF_XPM_ICON(fx_autoadjust);
DEF_XPM_ICON(fx_photo);
DEF_XPM_ICON(fx_art);
DEF_XPM_ICON(coledit);
DEF_XPM_ICON(tolerance);
/* Distinct serif-font "T" icon for "Paste Text (FreeType)" - see
 * mainwindow.c's main_menu_code[] - to visually differentiate it from
 * the plain "text" icon already used by the GTK+-based "Paste Text". */
DEF_XPM_ICON(fx_textft);
/* Menu icons: Export CMYK, Script, Information, Preferences, Polygon from
 * Channel, Isometric Transformation, Edge Detect */
DEF_XPM_ICON(fx_cmyk);
DEF_XPM_ICON(script);
DEF_XPM_ICON(info);
DEF_XPM_ICON(prefs);
DEF_XPM_ICON(poly_chan);
DEF_XPM_ICON(fx_isometric);
DEF_XPM_ICON(fx_edge);

extern unsigned char
	xbm_backslash_bits[],
	xbm_backslash_mask_bits[],
	xbm_circle_bits[],
	xbm_circle_mask_bits[],
	xbm_clone_bits[],
	xbm_clone_mask_bits[],
	xbm_flood_bits[],
	xbm_flood_mask_bits[],
	xbm_grad_bits[],
	xbm_grad_mask_bits[],
	xbm_horizontal_bits[],
	xbm_horizontal_mask_bits[],
	xbm_line_bits[],
	xbm_line_mask_bits[],
	xbm_picker_bits[],
	xbm_picker_mask_bits[],
	xbm_polygon_bits[],
	xbm_polygon_mask_bits[],
	xbm_ring4_bits[],
	xbm_ring4_mask_bits[],
	xbm_select_bits[],
	xbm_select_mask_bits[],
	xbm_shuffle_bits[],
	xbm_shuffle_mask_bits[],
	xbm_slash_bits[],
	xbm_slash_mask_bits[],
	xbm_smudge_bits[],
	xbm_smudge_mask_bits[],
	xbm_spray_bits[],
	xbm_spray_mask_bits[],
	xbm_square_bits[],
	xbm_square_mask_bits[],
	xbm_vertical_bits[],
	xbm_vertical_mask_bits[];

#define xbm_ring4_width 9
#define xbm_ring4_height 9
#define xbm_ring4_x_hot 4
#define xbm_ring4_y_hot 4

#define xbm_picker_width 17
#define xbm_picker_height 17
#define xbm_picker_x_hot 2
#define xbm_picker_y_hot 16
