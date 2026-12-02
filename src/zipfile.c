/*	zipfile.c
	Minimal ZIP container support for mtPaint layer compositions (.mtpz)

	This file is part of mtPaint.

	mtPaint is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

#include "zipfile.h"

#define ZBUF 65536
#define ZMAX 0x7FFFFFFFUL

typedef struct {
	char *name;
	unsigned long crc, size, off;
	unsigned dtime, ddate;
} zentry;

static void put16(unsigned char *p, unsigned v)
{
	p[0] = v & 255;
	p[1] = (v >> 8) & 255;
}

static void put32(unsigned char *p, unsigned long v)
{
	p[0] = v & 255;
	p[1] = (v >> 8) & 255;
	p[2] = (v >> 16) & 255;
	p[3] = (v >> 24) & 255;
}

static unsigned get16(const unsigned char *p)
{
	return p[0] | (p[1] << 8);
}

static unsigned long get32(const unsigned char *p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned long)p[3] << 24);
}

static char *join_path(const char *dir, const char *name)
{
	size_t l = strlen(dir);
	char *s = malloc(l + strlen(name) + 2);

	if (!s) return (NULL);
	strcpy(s, dir);
	if (l && (s[l - 1] != '/') && (s[l - 1] != '\\')) s[l++] = '/';
	strcpy(s + l, name);
	return (s);
}

/* ---------------------------------------------------------------- Writing */

static int write_local(FILE *fp, zentry *e)
{
	unsigned char h[30];
	size_t nl = strlen(e->name);

	put32(h, 0x04034b50UL);
	put16(h + 4, 20);		// Version needed
	put16(h + 6, 0);		// Flags
	put16(h + 8, 0);		// Stored
	put16(h + 10, e->dtime);
	put16(h + 12, e->ddate);
	put32(h + 14, e->crc);
	put32(h + 18, e->size);
	put32(h + 22, e->size);
	put16(h + 26, nl);
	put16(h + 28, 0);
	return (fwrite(h, 1, 30, fp) == 30) && (fwrite(e->name, 1, nl, fp) == nl);
}

static int write_central(FILE *fp, zentry *e)
{
	unsigned char h[46];
	size_t nl = strlen(e->name);

	put32(h, 0x02014b50UL);
	put16(h + 4, 20);		// Made by
	put16(h + 6, 20);		// Version needed
	put16(h + 8, 0);
	put16(h + 10, 0);
	put16(h + 12, e->dtime);
	put16(h + 14, e->ddate);
	put32(h + 16, e->crc);
	put32(h + 20, e->size);
	put32(h + 24, e->size);
	put16(h + 28, nl);
	put16(h + 30, 0);		// Extra
	put16(h + 32, 0);		// Comment
	put16(h + 34, 0);		// Disk
	put16(h + 36, 0);		// Internal attributes
	put32(h + 38, 0);		// External attributes
	put32(h + 42, e->off);
	return (fwrite(h, 1, 46, fp) == 46) && (fwrite(e->name, 1, nl, fp) == nl);
}

int zip_write_dir(const char *zipname, const char *dir, char **names, int n)
{
	zentry *ent;
	unsigned char *buf;
	FILE *fp = NULL;
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);
	unsigned dtime = 0, ddate = (1 << 5) | 1; // 1980-01-01
	unsigned long pos = 0, cdpos, cdsize;
	int i, res = -1;

	if ((n < 1) || (n > 65000)) return (-1);
	ent = calloc(n, sizeof(zentry));
	buf = malloc(ZBUF);
	if (!ent || !buf) goto done;

	if (tm && (tm->tm_year >= 80))
	{
		dtime = (tm->tm_hour << 11) | (tm->tm_min << 5) | (tm->tm_sec >> 1);
		ddate = ((tm->tm_year - 80) << 9) | ((tm->tm_mon + 1) << 5) | tm->tm_mday;
	}

	/* First pass: sizes and checksums */
	for (i = 0; i < n; i++)
	{
		char *path = join_path(dir, names[i]);
		FILE *in;
		size_t l;

		if (!path) goto done;
		in = fopen(path, "rb");
		free(path);
		if (!in) goto done;
		ent[i].name = names[i];
		ent[i].crc = crc32(0L, Z_NULL, 0);
		while ((l = fread(buf, 1, ZBUF, in)) > 0)
		{
			ent[i].crc = crc32(ent[i].crc, buf, l);
			ent[i].size += l;
			if (ent[i].size > ZMAX) break;
		}
		l = ferror(in) || (ent[i].size > ZMAX);
		fclose(in);
		if (l) goto done;
		ent[i].dtime = dtime;
		ent[i].ddate = ddate;
	}

	fp = fopen(zipname, "wb");
	if (!fp) goto done;

	/* Second pass: write the entries */
	for (i = 0; i < n; i++)
	{
		char *path = join_path(dir, names[i]);
		FILE *in;
		unsigned long left = ent[i].size;

		if (!path) goto done;
		in = fopen(path, "rb");
		free(path);
		if (!in) goto done;
		ent[i].off = pos;
		if (!write_local(fp, ent + i)) { fclose(in); goto done; }
		while (left > 0)
		{
			size_t l = left > ZBUF ? ZBUF : left;

			if ((fread(buf, 1, l, in) != l) ||
				(fwrite(buf, 1, l, fp) != l))
			{
				fclose(in);
				goto done;
			}
			left -= l;
		}
		fclose(in);
		pos += 30 + strlen(names[i]) + ent[i].size;
		if (pos > ZMAX) goto done;
	}

	/* Central directory */
	cdpos = pos;
	for (i = 0; i < n; i++)
	{
		if (!write_central(fp, ent + i)) goto done;
		pos += 46 + strlen(names[i]);
	}
	cdsize = pos - cdpos;

	{
		unsigned char h[22];

		put32(h, 0x06054b50UL);
		put16(h + 4, 0);
		put16(h + 6, 0);
		put16(h + 8, n);
		put16(h + 10, n);
		put32(h + 12, cdsize);
		put32(h + 16, cdpos);
		put16(h + 20, 0);
		if (fwrite(h, 1, 22, fp) != 22) goto done;
	}
	if (fflush(fp)) goto done;
	res = 0;
done:
	if (fp && (fclose(fp) != 0)) res = -1;
	if (res < 0 && fp) remove(zipname);
	free(buf);
	free(ent);
	return (res);
}

/* ---------------------------------------------------------------- Reading */

/* Names allowed in extraction: plain, no path parts */
static int safe_name(const char *s, size_t l)
{
	size_t i;

	if (!l || (l > 64) || (s[0] == '.')) return (0);
	for (i = 0; i < l; i++)
	{
		unsigned char c = s[i];
		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
			(c >= 'A' && c <= 'Z') || (c == '.') || (c == '_') ||
			(c == '-'))) return (0);
	}
	return (1);
}

static int extract_entry(FILE *zf, FILE *out, unsigned method,
	unsigned long csize, unsigned long usize, unsigned long crc,
	unsigned char *ibuf, unsigned char *obuf)
{
	unsigned long done = 0, got = crc32(0L, Z_NULL, 0);
	int ok = 0;

	if (method == 0)
	{
		unsigned long left = csize;

		if (csize != usize) goto fail;
		while (left > 0)
		{
			size_t l = left > ZBUF ? ZBUF : left;

			if (fread(ibuf, 1, l, zf) != l) goto fail;
			if (fwrite(ibuf, 1, l, out) != l) goto fail;
			got = crc32(got, ibuf, l);
			left -= l;
		}
		done = usize;
		ok = 1;
	}
	else /* Deflate */
	{
		z_stream zs;
		unsigned long left = csize;
		int zr = Z_OK;

		memset(&zs, 0, sizeof(zs));
		if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) goto fail;
		while (zr == Z_OK)
		{
			if (!zs.avail_in)
			{
				size_t l = left > ZBUF ? ZBUF : left;

				if (!l) break;
				if (fread(ibuf, 1, l, zf) != l) break;
				left -= l;
				zs.next_in = ibuf;
				zs.avail_in = l;
			}
			zs.next_out = obuf;
			zs.avail_out = ZBUF;
			zr = inflate(&zs, Z_NO_FLUSH);
			if ((zr != Z_OK) && (zr != Z_STREAM_END)) break;
			{
				size_t l = ZBUF - zs.avail_out;

				if (l)
				{
					if (fwrite(obuf, 1, l, out) != l) break;
					got = crc32(got, obuf, l);
					done += l;
					if (done > ZMAX) break;
				}
			}
		}
		inflateEnd(&zs);
		ok = (zr == Z_STREAM_END);
	}
	if (ok && ((done != usize) || (got != crc))) ok = 0;
fail:
	if (fflush(out)) ok = 0;
	return (ok);
}

/* 'only' == NULL: extract every file into 'dir';
 * otherwise extract just that file into a temporary stream returned in *mem */
static int zip_extract_x(const char *zipname, const char *dir,
	const char *only, FILE **mem)
{
	FILE *zf;
	unsigned char tail[22 + 65535], *cd = NULL, *ibuf = NULL, *obuf = NULL;
	long fsize;
	size_t tl, i;
	unsigned long cdsize, cdoff, p;
	unsigned total, k;
	int count = 0, bad = 0;

	zf = fopen(zipname, "rb");
	if (!zf) return (-1);
	if (fseek(zf, 0, SEEK_END) || ((fsize = ftell(zf)) < 22)) goto fail;
	tl = fsize < (long)sizeof(tail) ? (size_t)fsize : sizeof(tail);
	if (fseek(zf, fsize - tl, SEEK_SET) || (fread(tail, 1, tl, zf) != tl))
		goto fail;

	/* Find end of central directory */
	for (i = tl - 22; ; i--)
	{
		if (get32(tail + i) == 0x06054b50UL) break;
		if (!i) goto fail;
	}
	total = get16(tail + i + 10);
	cdsize = get32(tail + i + 12);
	cdoff = get32(tail + i + 16);
	if (!total || (cdsize > 0x1000000UL) || (cdoff + cdsize > (unsigned long)fsize))
		goto fail;

	cd = malloc(cdsize + 1);
	ibuf = malloc(ZBUF);
	obuf = malloc(ZBUF);
	if (!cd || !ibuf || !obuf) goto fail;
	if (fseek(zf, cdoff, SEEK_SET) || (fread(cd, 1, cdsize, zf) != cdsize))
		goto fail;

	for (k = 0, p = 0; k < total; k++)
	{
		unsigned flags, method, nl, el, cl;
		unsigned long crc, csize, usize, lho;
		unsigned char lh[30];
		char *path;

		if ((p + 46 > cdsize) || (get32(cd + p) != 0x02014b50UL)) goto fail;
		flags = get16(cd + p + 8);
		method = get16(cd + p + 10);
		crc = get32(cd + p + 16);
		csize = get32(cd + p + 20);
		usize = get32(cd + p + 24);
		nl = get16(cd + p + 28);
		el = get16(cd + p + 30);
		cl = get16(cd + p + 32);
		lho = get32(cd + p + 42);
		if (p + 46 + nl + el + cl > cdsize) goto fail;

		if (safe_name((char *)cd + p + 46, nl) && !(flags & 1) &&
			((method == 0) || (method == 8)) &&
			(csize <= ZMAX) && (usize <= ZMAX) &&
			(lho + 30 <= (unsigned long)fsize))
		{
			char name[80];
			FILE *out;
			int okx;

			memcpy(name, cd + p + 46, nl);
			name[nl] = 0;
			if (only && strcmp(name, only))
			{
				p += 46 + nl + el + cl;
				continue;
			}
			if (fseek(zf, lho, SEEK_SET) || (fread(lh, 1, 30, zf) != 30) ||
				(get32(lh) != 0x04034b50UL) ||
				fseek(zf, get16(lh + 26) + get16(lh + 28), SEEK_CUR))
				goto fail;
			if (only) out = tmpfile();
			else
			{
				path = join_path(dir, name);
				if (!path) goto fail;
				out = fopen(path, "wb");
				free(path);
			}
			if (!out) goto fail;
			okx = extract_entry(zf, out, method, csize, usize, crc,
				ibuf, obuf);
			if (only && okx)
			{
				rewind(out);
				*mem = out;
				count = 1;
				break;
			}
			if (fclose(out)) okx = 0;
			if (okx) count++;
			else bad++;
		}
		p += 46 + nl + el + cl;
	}
	if (bad) count = -1;
	free(cd); free(ibuf); free(obuf);
	fclose(zf);
	return (count > 0 ? count : -1);
fail:
	free(cd); free(ibuf); free(obuf);
	fclose(zf);
	return (-1);
}

int zip_extract_all(const char *zipname, const char *dir)
{
	return (zip_extract_x(zipname, dir, NULL, NULL));
}

unsigned char *zip_read_file(const char *zipname, const char *name, size_t *len)
{
	FILE *mem = NULL;
	unsigned char *buf = NULL;
	long l;

	if (zip_extract_x(zipname, NULL, name, &mem) < 1) return (NULL);
	if (!fseek(mem, 0, SEEK_END) && ((l = ftell(mem)) > 0) &&
		!fseek(mem, 0, SEEK_SET) && (buf = malloc(l)))
	{
		if (fread(buf, 1, l, mem) == (size_t)l) *len = l;
		else free(buf), buf = NULL;
	}
	fclose(mem);
	return (buf);
}
