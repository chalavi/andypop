/*	zipfile.h
	Minimal ZIP container support for mtPaint layer compositions (.mtpz)

	This file is part of mtPaint.

	mtPaint is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.
*/

#ifndef ZIPFILE_H
#define ZIPFILE_H

/* Create archive 'zipname' holding the 'n' files 'names[i]' found in directory
 * 'dir' (stored, no recompression). Returns 0 on success, -1 on failure */
int zip_write_dir(const char *zipname, const char *dir, char **names, int n);

/* Extract every plain-named file of archive 'zipname' into existing directory
 * 'dir' (names containing path parts are ignored). Returns the number of files
 * extracted, or -1 on failure */
int zip_extract_all(const char *zipname, const char *dir);

/* Read one file of the archive into memory (free() it afterwards).
 * Returns NULL if it is absent or damaged */
unsigned char *zip_read_file(const char *zipname, const char *name, size_t *len);

#endif
