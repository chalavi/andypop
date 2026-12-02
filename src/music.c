/*	music.c
	Copyright (C) 2026 mtPaint contributors

	This file is part of mtPaint.

	mtPaint is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "music.h"

#define SR 44100
#define PI2 6.283185307179586

/* ---- Random numbers (xorshift): the same seed gives the same music ---- */

static unsigned rng_s, rng_m;	/* rng_s: harmony then texture, rng_m: melody */

static unsigned rnd(void)
{
	rng_s ^= rng_s << 13;
	rng_s ^= rng_s >> 17;
	rng_s ^= rng_s << 5;
	return (rng_s);
}

static int rndn(int n) { return (n > 0 ? (int)(rnd() % (unsigned)n) : 0); }
static double rndf(void) { return ((rnd() & 0xFFFFFF) / 16777216.0); }

/* The melody has its own random sequence */
static unsigned mrnd(void)
{
	rng_m ^= rng_m << 13;
	rng_m ^= rng_m >> 17;
	rng_m ^= rng_m << 5;
	return (rng_m);
}

static int mrndn(int n) { return (n > 0 ? (int)(mrnd() % (unsigned)n) : 0); }
static double mrndf(void) { return ((mrnd() & 0xFFFFFF) / 16777216.0); }

/* ---- Fast sine: table with interpolation (the notes need millions of them) ---- */

#define KSYNTH 1.45
#define KORGAN 0.58
#define KHARMO 0.78
#define KACCORD 1.3
#define KSAX 0.82
#define KTRUMP 0.75
#define KSTRINGS 0.23

#define TABN 4096
static float sin_tab[TABN + 1];

static void sin_init(void)
{
	int i;

	if (sin_tab[TABN / 4] > 0.5f) return;
	for (i = 0; i <= TABN; i++) sin_tab[i] = (float)sin(PI2 * i / TABN);
}

static double fsin(double rad)
{
	double u = rad * (TABN / PI2), fl = floor(u), fr;
	int k;

	fr = u - fl;
	k = (int)(fl - floor(fl / TABN) * TABN);
	return (sin_tab[k] + (sin_tab[k + 1] - sin_tab[k]) * fr);
}

/* ---- Buses ---- */

typedef struct {
	float *l, *r;
	int n;
} bus;

static int bus_init(bus *b, int n)
{
	b->n = n;
	b->l = calloc(n, sizeof(float));
	b->r = calloc(n, sizeof(float));
	return (b->l && b->r);
}

static void bus_free(bus *b)
{
	free(b->l);
	free(b->r);
}

/* ---- Instruments ---- */

enum { I_BASS, I_PLUCK, I_PAD, I_LEAD, I_BELL, I_KICK, I_SNARE, I_HAT, I_EPIANO, I_GUITAR, I_RIDE, I_BANJO, I_SEQ, I_SWEEP, I_CHOIR, I_RIM, I_OHAT, I_TOM,
	I_SYNTH, I_ORGAN, I_HARMO, I_ACCORD, I_SAX, I_TRUMP, I_STRINGS };
static int g_melody, g_pad, g_drums;	/* Choices of the person (0 = Auto) */
static int g_padeff;	/* Pad really used: 0 as the style wants, 1 pad, 2 strings, 3 none */
static int g_vowel, g_vowel2;	/* Choir: vowel at the start and at the end of a note */
static int g_choir = 2;	/* Choir level: 0 none, 1 light, 2 marked, 3 full */
static const double vow_f[5][2] = { { 800, 1200 }, { 320, 800 }, { 500, 1900 }, { 300, 2300 }, { 500, 900 } };
					/* ah, oo, eh, ee, oh */

/* melody: 0 auto, 1 lead, 2 synth, 3 bell, 4 organ, 5 harmonica, 6 accordion, 7 sax,
 * 8 trumpet, 9 guitar, 10 banjo, 11 electric piano; pad: 0 auto, 1 pad, 2 strings,
 * 3 none; drums: 0 auto, 1 none */
void music_set_voices(int melody, int pad, int drums)
{
	g_melody = melody < 0 || melody > 11 ? 0 : melody;
	g_pad = pad < 0 || pad > 3 ? 0 : pad;
	g_drums = drums ? 1 : 0;
}

void music_set_choir(int level) { g_choir = level < 0 ? 0 : level > 3 ? 3 : level; }

/* Harmonics and weights of a voice at f Hz whose vowel is between a and b (x = 0..1) */
static int choir_w(double f, int a, int b, double x, int *hh, double *ww)
{
	double f1 = vow_f[a][0] + (vow_f[b][0] - vow_f[a][0]) * x;
	double f2 = vow_f[a][1] + (vow_f[b][1] - vow_f[a][1]) * x;
	int h, n = 0;

	for (h = 1; h <= 24 && f * h < 5000.0; h++)
	{
		double hf = f * h, a1 = (hf - f1) / 200.0, a2 = (hf - f2) / 300.0;
		double w = exp(-a1 * a1) + 0.6 * exp(-a2 * a2) + 0.03;

		w /= (double)h * 0.35 + 0.65;	/* Glottal slope */
		if (w > 0.03) { hh[n] = h; ww[n++] = w; }
	}
	return (n);
}
static int g_drive;	/* Guitar: 1 = overdriven (blues solo) */

/* Harmonics of a saw (1/h) darkened by a low-pass at fc: the basis of the
 * synthesised winds, strings and leads. ph = phase of the fundamental (rad) */
static double saw_lp(double ph, double f, double fc)
{
	double v = 0.0;
	int h, H = (int)(7000.0 / f);

	if (H > 18) H = 18;
	if (H < 1) H = 1;
	for (h = 1; h <= H; h++)
	{
		double r = h * f / fc;

		v += fsin(ph * h) / (h * (1.0 + r * r));
	}
	return (v);
}

/* Instrument of the melody (it depends on the style and, for some, on the phrase) */
static int mel_inst(int style, int ph)
{
	static const int mm[12] = { 0, I_LEAD, I_SYNTH, I_BELL, I_ORGAN, I_HARMO, I_ACCORD, I_SAX,
		I_TRUMP, I_GUITAR, I_BANJO, I_EPIANO };

	if (g_melody > 0) return (mm[g_melody]);
	switch (style)
	{
	case MUS_STYLE_CARTOON: return (I_BELL);
	case MUS_STYLE_COUNTRY: return (I_BANJO);
	case MUS_STYLE_POP: return (I_SYNTH);
	case MUS_STYLE_JAZZ: return (ph == 3 ? I_TRUMP : I_SAX);
	case MUS_STYLE_WALTZ: return (I_ACCORD);
	case MUS_STYLE_REGGAE: return ((ph & 1) ? I_TRUMP : I_ORGAN);
	case MUS_STYLE_BLUES: return ((ph & 1) ? I_HARMO : I_GUITAR);
	default: return (I_LEAD);
	}
}

/* Sounds that go with the echo of the lead voice */
static int is_wind(int inst)
{
	return (inst == I_LEAD || inst == I_SYNTH || inst == I_ORGAN || inst == I_HARMO ||
		inst == I_ACCORD || inst == I_SAX || inst == I_TRUMP);
}

static double midi_hz(double m) { return (440.0 * pow(2.0, (m - 69.0) / 12.0)); }

/* One note: starts at t0 (s), lasts dur (s) before its release, amp 0..1,
 * pan -1..1 */
static void note(bus *b, int inst, double t0, double dur, double midi,
	double amp, double pan)
{
	double f, rel, tail, a_att, ph1 = 0, ph2 = 0, ph3 = 0;
	float *ks = NULL;	/* Plucked string: ring buffer of the delay line */
	double ksd = 0.0, ksy = 0.0;
	int ksm = 0, ksw = 0;
	int nch = 0, chh[24];	/* Choir: harmonics and their weights */
	double chw[24], chb = 0.0;
	double gl, gr;
	int i0 = (int)(t0 * SR), len, i;

	/* The person's choices: pad and drums */
	if (inst == I_PAD || inst == I_STRINGS)
	{
		if (g_padeff == 3) return;
		if (g_padeff == 1) inst = I_PAD;
		else if (g_padeff == 2) inst = I_STRINGS;
	}
	if (g_drums && (inst == I_KICK || inst == I_SNARE || inst == I_HAT || inst == I_RIM ||
		inst == I_OHAT || inst == I_TOM || inst == I_RIDE)) return;
	f = midi_hz(midi);
	gl = amp * (1.0 - 0.5 * pan);
	gr = amp * (1.0 + 0.5 * pan);

#ifdef MUS_DEBUG
	fprintf(stderr, "N %d %.3f %.0f\n", inst, t0, midi);
#endif

	if (inst == I_KICK) { rel = 0.0; tail = 0.28; }
	else if (inst == I_SNARE) { rel = 0.0; tail = 0.2; }
	else if (inst == I_HAT) { rel = 0.0; tail = 0.06; }
	else if (inst == I_EPIANO) { rel = 0.0; tail = 0.9; }
	else if (inst == I_GUITAR) { rel = 0.0; tail = 0.9; }
	else if (inst == I_BANJO) { rel = 0.0; tail = 0.6; }
	else if (inst == I_RIDE) { rel = 0.0; tail = 0.35; }
	else if (inst == I_SEQ) { rel = 0.0; tail = 0.35; }
	else if (inst == I_CHOIR) { rel = 0.4; tail = 0.0; }
	else if (inst == I_RIM) { rel = 0.0; tail = 0.1; }
	else if (inst == I_OHAT) { rel = 0.0; tail = 0.35; }
	else if (inst == I_TOM) { rel = 0.0; tail = 0.4; }
	else if (inst == I_SWEEP) { rel = 0.3; tail = 0.0; }
	else if (inst == I_PLUCK) { rel = 0.0; tail = 0.45; }
	else if (inst == I_BELL) { rel = 0.0; tail = 0.9; }
	else if (inst == I_BASS) { rel = 0.08; tail = 0.0; }
	else if (inst == I_PAD) { rel = 0.35; tail = 0.0; }
	else if (inst == I_STRINGS) { rel = 0.4; tail = 0.0; }
	else if (inst == I_ORGAN) { rel = 0.05; tail = 0.0; }
	else { rel = 0.12; tail = 0.0; }
	a_att = inst == I_STRINGS ? 0.25 : inst == I_SYNTH ? 0.02 : inst == I_ORGAN ? 0.008 :
		inst == I_HARMO ? 0.04 : inst == I_ACCORD ? 0.03 : inst == I_SAX ? 0.05 :
		inst == I_TRUMP ? 0.035 : inst == I_CHOIR ? 0.18 : inst == I_PAD ? 0.12 : inst == I_LEAD ? 0.015 : inst == I_BASS ? 0.01 : 0.002;
	len = (int)((dur + rel + tail) * SR);
	if (i0 < 0) return;
	if (inst == I_GUITAR || inst == I_BANJO)
	{
		double prev = 0.0;
		int j;

		/* Delay of the line: one period, minus the half sample of the filter */
		ksd = SR / f - 0.5;
		if (ksd < 2.0) ksd = 2.0;
		ksm = (int)ksd + 3;
		ks = malloc(ksm * sizeof(float));
		if (!ks) return;
		for (j = 0; j < ksm; j++)
		{
			double nz = rndf() * 2.0 - 1.0;

			if (inst == I_GUITAR) nz = 0.45 * nz + 0.55 * prev;	/* Softer attack */
			prev = nz;
			ks[j] = (float)nz;
		}
	}
	if (inst == I_CHOIR)
	{
		if (!g_choir) return;
		chb = 0.006 * f / 5.2;
	}
	for (i = 0; i < len; i++)
	{
		double t = (double)i / SR, e, v = 0.0;
		int k = i0 + i;

		if (k >= b->n) break;
		switch (inst)
		{
		case I_BASS:
			ph1 += PI2 * f / SR;
			v = fsin(ph1) + 0.5 * fsin(2.0 * ph1) + 0.25 * fsin(3.0 * ph1) + 0.12 * fsin(4.0 * ph1) + 0.06 * fsin(5.0 * ph1);
			e = 0.85 * exp(-t * 2.2);
			break;
		case I_SYNTH: /* Pop lead: two slightly detuned saws, a filter that closes */
		{
			double vib = 1.0 + 0.005 * fsin(PI2 * 5.0 * t) * (t > 0.25 ? 1.0 : t * 4.0);
			double fc = f * 2.5 + 900.0 + 2200.0 * exp(-t * 5.0);

			ph1 += PI2 * f * vib / SR;
			ph2 += PI2 * f * vib * 1.005 / SR;
			v = 0.5 * (saw_lp(ph1, f, fc) + saw_lp(ph2, f * 1.005, fc));
			e = KSYNTH * (0.7 + 0.3 * exp(-t * 3.0));
			break;
		}
		case I_ORGAN: /* Drawbar organ with a little tremolo and a click */
		{
			static const double dw[6] = { 1.0, 0.8, 0.6, 0.4, 0.3, 0.2 };
			static const int dm[6] = { 1, 2, 3, 4, 6, 8 };
			int h;

			ph1 += PI2 * f / SR;
			for (h = 0; h < 6; h++) v += dw[h] * fsin(ph1 * dm[h]);
			v += 0.4 * exp(-t * 60.0) * fsin(ph1 * 9.0);
			e = KORGAN * (1.0 + 0.05 * fsin(PI2 * 6.5 * t));
			break;
		}
		case I_HARMO: /* Harmonica: reed, a small bend from below, breath */
		{
			double vib = 1.0 + 0.006 * fsin(PI2 * 5.5 * t) * (t > 0.35 ? 1.0 : 0.0);
			double bend = 1.0 - 0.035 * exp(-t * 28.0);

			ph1 += PI2 * f * bend * vib / SR;
			v = saw_lp(ph1, f, 2400.0) + 0.45 * (rndf() * 2.0 - 1.0) * (0.15 + exp(-t * 12.0));
			e = KHARMO;
			break;
		}
		case I_ACCORD: /* Accordion (musette): three reeds, a little out of tune */
		{
			double w0 = PI2 * f * t;

			v = (saw_lp(w0, f, 3200.0) + saw_lp(w0 * 1.006 + 0.9, f * 1.006, 3200.0) +
				saw_lp(w0 * 0.994 + 2.1, f * 0.994, 3200.0)) / 3.0;
			e = KACCORD * (1.0 + 0.03 * fsin(PI2 * 5.0 * t));
			break;
		}
		case I_SAX: /* Saxophone: reed, formant a little nasal, breath */
		{
			double vib = 1.0 + 0.005 * fsin(PI2 * 5.3 * t) * (t > 0.3 ? 1.0 : t / 0.3);
			double fc = 1400.0 + 1000.0 * exp(-t * 8.0);

			ph1 += PI2 * f * vib / SR;
			v = saw_lp(ph1, f, fc) + 0.5 * fsin(ph1 * 3.0) * exp(-t * 2.0) + 0.3 * (rndf() * 2.0 - 1.0) * (0.1 + exp(-t * 10.0));
			e = KSAX;
			break;
		}
		case I_TRUMP: /* Trumpet: bright swell as the filter opens, a scoop from below */
		{
			double vib = 1.0 + 0.006 * fsin(PI2 * 5.6 * t) * (t > 0.3 ? 1.0 : 0.0);
			double sc = 1.0 - 0.025 * exp(-t * 35.0);
			double fc = f * (1.5 + 7.0 * (1.0 - exp(-t * 16.0)));

			if (fc > 6500.0) fc = 6500.0;
			ph1 += PI2 * f * sc * vib / SR;
			v = saw_lp(ph1, f, fc) + 0.2 * (rndf() * 2.0 - 1.0) * exp(-t * 20.0);
			e = KTRUMP;
			break;
		}
		case I_STRINGS: /* String section: four detuned saws, slow attack */
		{
			static const double dt4[4] = { 0.994, 0.998, 1.002, 1.006 };
			double w0 = PI2 * f * t;
			int q;

			for (q = 0; q < 4; q++) v += saw_lp(w0 * dt4[q] + q * 1.3, f * dt4[q], 2800.0);
			e = KSTRINGS * (1.0 + 0.02 * fsin(PI2 * 4.5 * t));
			break;
		}
		case I_PLUCK: /* Short, wooden: used for chords and arpeggios */
			ph1 += PI2 * f / SR;
			v = fsin(ph1) * exp(-t * 7.0) + 0.5 * fsin(2.0 * ph1) * exp(-t * 11.0) +
				0.25 * fsin(3.0 * ph1) * exp(-t * 16.0);
			e = 1.0;
			break;
		case I_BELL: /* Music box / xylophone: bright start, soft ring */
			ph1 += PI2 * f / SR;
			ph2 += PI2 * f * 2.76 / SR;
			ph3 += PI2 * f * 5.4 / SR;
			v = fsin(ph1) * exp(-t * 3.2) + 0.35 * fsin(ph2) * exp(-t * 9.0) +
				0.12 * fsin(ph3) * exp(-t * 18.0);
			e = 1.0;
			break;
		case I_PAD: /* Three slightly detuned voices, filtered saw */
		{
			int h;

			for (h = 1; h <= 6; h++)
			{
				double w = PI2 * f * h * t;

				v += (fsin(w) + fsin(w * 1.004 + 0.7) + fsin(w * 0.996 + 1.9)) / (h * h * 1.2);
			}
			e = 0.33;
			break;
		}
		case I_LEAD: /* Soft, a little breathing: triangle-like with vibrato */
		{
			double vib = 1.0 + 0.004 * fsin(PI2 * 5.2 * t) * (t > 0.2 ? 1.0 : t * 5.0);

			ph1 += PI2 * f * vib / SR;
			v = fsin(ph1) + 0.22 * fsin(3.0 * ph1) + 0.08 * fsin(5.0 * ph1);
			e = 0.8 + 0.2 * exp(-t * 3.0);
			break;
		}
		case I_EPIANO: /* Soft electric piano: bell-like attack, warm body */
			ph1 += PI2 * f / SR;
			v = fsin(ph1 + 0.7 * exp(-t * 6.0) * fsin(ph1 * 2.0)) +
				0.18 * fsin(ph1 * 4.0) * exp(-t * 9.0);
			e = exp(-t * 3.2);
			break;
		case I_GUITAR: case I_BANJO: /* Plucked string (Karplus-Strong) */
		{
			double pos = ksw - ksd, fr;
			int i0k, i1k;

			fr = pos - floor(pos);
			i0k = (int)floor(pos);
			i0k = ((i0k % ksm) + ksm) % ksm;
			i1k = (i0k + 1) % ksm;
			v = ks[i0k] * (1.0 - fr) + ks[i1k] * fr;
			ks[ksw] = (float)((inst == I_BANJO ? 0.992 : 0.9985) * 0.5 * (v + ksy));
			ksy = v;
			ksw = (ksw + 1) % ksm;
			v *= 1.8;
			if (g_drive && inst == I_GUITAR) v = tanh(v * 2.4) * 0.55;
			e = exp(-t * (inst == I_BANJO ? 6.5 : 2.4));
			break;
		}
		case I_CHOIR: /* Three voices with their own vibrato, vowel glide, a little breath */
		{
			int h;
			double w0 = PI2 * f * t, x = dur > 0.0 ? (t < dur ? t / dur : 1.0) : 1.0;
			double vt = t > 0.3 ? 1.0 : t / 0.3, v1, v2, v3, nz = rndf() * 2.0 - 1.0;
			static const double lvl[4] = { 0.0, 0.5, 1.0, 1.7 };

			if ((i % 441) == 0) nch = choir_w(f, g_vowel, g_vowel2, x * x * (3.0 - 2.0 * x), chh, chw);
			v1 = chb * fsin(PI2 * 5.0 * t) * vt;
			v2 = chb * fsin(PI2 * 5.6 * t + 1.7) * vt;
			v3 = chb * fsin(PI2 * 4.7 * t + 3.1) * vt;
			for (h = 0; h < nch; h++)
			{
				int q = chh[h];

				v += chw[h] * (fsin(w0 * q + q * v1) + fsin(w0 * 1.006 * q + q * v2 + 1.1 * q) +
					fsin(w0 * 0.994 * q + q * v3 + 2.3 * q));
			}
			v += 1.2 * nz * (0.12 + exp(-t * 7.0));	/* Breath and consonant at the attack */
			e = 0.3 * lvl[g_choir];
			break;
		}
		case I_RIM: /* Cross-stick: dry click and a short wood tone */
		{
			double nz = rndf() * 2.0 - 1.0;

			ph1 += PI2 * 820.0 / SR;
			v = 0.6 * fsin(ph1) * exp(-t * 90.0) + 0.5 * nz * exp(-t * 150.0);
			e = 1.0;
			break;
		}
		case I_OHAT: /* Open hi-hat */
		{
			double nz = rndf() * 2.0 - 1.0;
			static double lasto;

			v = nz - lasto;
			lasto = nz;
			e = exp(-t * 11.0);
			break;
		}
		case I_TOM:
			ph1 += PI2 * f * (1.0 + 0.5 * exp(-t * 20.0)) / SR;
			v = fsin(ph1);
			e = exp(-t * 7.0);
			break;
		case I_SEQ: /* Sequencer pluck: a filtered saw that closes quickly */
		{
			int h;

			ph1 += PI2 * f / SR;
			for (h = 1; h <= 5; h++)
				v += fsin(ph1 * h) / h * exp(-t * (7.0 + 4.0 * h));
			v += 0.5 * fsin(ph1 * 1.003 + 0.5) * exp(-t * 7.0);
			e = 0.8;
			break;
		}
		case I_SWEEP: /* Noise that opens slowly: a rising whoosh */
		{
			double nz = rndf() * 2.0 - 1.0, x = t < dur ? t / dur : 1.0;
			static double lps;

			lps += (0.02 + 0.5 * x * x) * (nz - lps);
			v = lps * 2.5;
			e = x * x;
			break;
		}
		case I_RIDE: /* Cymbal: filtered noise, a little ring */
		{
			double nz = rndf() * 2.0 - 1.0;
			static double lastr;

			v = nz - lastr;
			lastr = nz;
			e = exp(-t * 13.0);
			break;
		}
		case I_KICK:
		{
			double fr = 48.0 + 110.0 * exp(-t * 28.0);

			ph1 += PI2 * fr / SR;
			v = fsin(ph1);
			e = exp(-t * 11.0);
			break;
		}
		case I_SNARE:
		{
			double nz = rndf() * 2.0 - 1.0;

			ph1 += PI2 * 185.0 / SR;
			v = 0.7 * nz + 0.5 * fsin(ph1);
			e = exp(-t * 20.0);
			break;
		}
		default: /* I_HAT */
		{
			double nz = rndf() * 2.0 - 1.0;
			static double last;

			v = nz - last; /* Crude high pass */
			last = nz;
			e = exp(-t * 75.0);
		}
		}
		/* Attack and release */
		if (t < a_att) e *= t / a_att;
		if (rel > 0.0 && t > dur) e *= 1.0 - (t - dur) / rel > 0.0 ? 1.0 - (t - dur) / rel : 0.0;
		b->l[k] += (float)(v * e * gl);
		b->r[k] += (float)(v * e * gr);
	}
	free(ks);
}

/* ---- Harmony ---- */

static const int sc_major[7] = { 0, 2, 4, 5, 7, 9, 11 };
static const int sc_minor[7] = { 0, 2, 3, 5, 7, 8, 10 };

/* Pitch of the degree s (any integer) of the scale, starting from the root */
static int sc_midi(const int *sc, int root, int s)
{
	int o = s / 7, d = s % 7;

	if (d < 0) { d += 7; o--; }
	return (root + sc[d] + 12 * o);
}

/* Progressions (degrees of 4 bars) */
static const int prog_major[4][4] = {
	{ 0, 4, 5, 3 }, { 0, 5, 3, 4 }, { 0, 3, 4, 0 }, { 0, 5, 1, 4 } };
static const int prog_minor[4][4] = {
	{ 0, 5, 2, 6 }, { 0, 3, 6, 2 }, { 0, 6, 5, 6 }, { 0, 3, 4, 0 } };
static const int prog_calm[3][4] = {
	{ 0, 2, 3, 0 }, { 0, 3, 0, 4 }, { 0, 5, 3, 0 } };

/* Rhythms of one bar for the melody, in eighth notes (sum 8) */
static const int rhy_lively[8][8] = {
	{ 2, 2, 2, 2 }, { 1, 1, 2, 2, 2 }, { 3, 1, 2, 2 }, { 2, 1, 1, 2, 2 },
	{ 1, 1, 1, 1, 2, 2 }, { 2, 2, 1, 1, 2 }, { 3, 1, 3, 1 }, { 2, 2, 2, 1, 1 } };
/* Choice of the lively rhythms that move the most, for the dynamic mood */
static const int dyn_rhy[4] = { 1, 4, 5, 7 };
/* Rhythms of one bar of waltz (3 beats = 6 eighth notes) */
static const int rhy_waltz[6][8] = {
	{ 2, 2, 2 }, { 3, 3 }, { 2, 1, 1, 2 }, { 1, 1, 2, 2 }, { 4, 2 }, { 2, 4 } };
/* Progressions of jazz (ii-V-I...) and country (I-IV-V...) */
static const int blues12[12] = { 0, 0, 0, 0, 3, 3, 0, 0, 4, 3, 0, 4 };
static const int prog_jazz[3][4] = { { 1, 4, 0, 5 }, { 0, 5, 1, 4 }, { 1, 4, 0, 0 } };
static const int prog_country[4][4] = { { 0, 3, 4, 0 }, { 0, 0, 3, 4 }, { 0, 3, 0, 4 }, { 0, 4, 5, 3 } };

/* Brings a note into the window lo..hi, by octaves */
static int fold(int m, int lo, int hi)
{
	while (m > hi) m -= 12;
	while (m < lo) m += 12;
	return (m);
}

static const int rhy_slow[6][8] = {
	{ 4, 4 }, { 2, 2, 4 }, { 4, 2, 2 }, { 6, 2 }, { 8 }, { 3, 1, 4 } };

static const int *rhy_pick(int waltz, int lively, int i)
{
	return (waltz ? rhy_waltz[i] : lively ? rhy_lively[i] : rhy_slow[i]);
}


int music_default_bpm(int style, int mood)
{
	if (style == MUS_STYLE_JAZZ)
		return (mood == MUS_MOOD_SAD ? 66 : mood == MUS_MOOD_CALM ? 84 :
			mood == MUS_MOOD_DYNAMIC ? 168 : 138);
	if (style == MUS_STYLE_COUNTRY)
		return (mood == MUS_MOOD_SAD ? 66 : mood == MUS_MOOD_CALM ? 84 :
			mood == MUS_MOOD_DYNAMIC ? 140 : 116);
	if (style == MUS_STYLE_WALTZ)
		return (mood == MUS_MOOD_SAD ? 96 : mood == MUS_MOOD_CALM ? 108 :
			mood == MUS_MOOD_DYNAMIC ? 174 : 150);
	if (style == MUS_STYLE_REGGAE)
		return (mood == MUS_MOOD_SAD ? 66 : mood == MUS_MOOD_CALM ? 72 :
			mood == MUS_MOOD_DYNAMIC ? 96 : 84);
	if (style == MUS_STYLE_BLUES)
		return (mood == MUS_MOOD_SAD ? 60 : mood == MUS_MOOD_CALM ? 72 :
			mood == MUS_MOOD_DYNAMIC ? 132 : 108);
	if (style == MUS_STYLE_SCIFI)
		return (mood == MUS_MOOD_SAD ? 60 : mood == MUS_MOOD_CALM ? 70 :
			mood == MUS_MOOD_DYNAMIC ? 128 : 100);
	if (mood == MUS_MOOD_SAD) return (style == MUS_STYLE_CARTOON ? 76 : 72);
	if (mood == MUS_MOOD_CALM) return (style == MUS_STYLE_CARTOON ? 88 : 80);
	if (mood == MUS_MOOD_DYNAMIC) return (style == MUS_STYLE_CARTOON ? 144 : 126);
	return (style == MUS_STYLE_CARTOON ? 132 : 112);
}

/* Vowel (0..4) varying with the bar and the draw, without touching the random sequence */
static int vowel_of(int bar, unsigned seed, int k)
{
	return ((int)((bar * 2654435761u + seed * 40503u + k * 97u) >> 13) % 5);
}

/* ---- Composition and rendering ---- */

/* One draw for everything: three draws derived from the same number */
int music_write_wav(const char *path, int style, int mood, int bpm,
	double seconds, unsigned seed, int loop)
{
	return (music_write_wav3(path, style, mood, bpm, seconds, seed, seed * 7u + 3u,
		seed * 13u + 5u, 0, loop));
}

int music_write_wav3(const char *path, int style, int mood, int bpm,
	double seconds, unsigned seed_h, unsigned seed_m, unsigned seed_r, int key, int loop)
{
	bus main_b, lead_b;
	const int *sc;
	int root, n, bars, bar, i, minor = (mood == MUS_MOOD_SAD) || (style == MUS_STYLE_SCIFI && mood != MUS_MOOD_HAPPY);
	int nb, extra, N, waltz, e8, bpb, dyn, progn[4], oompah, arp, pad, drums, bassmode, lively;
	double beat, barlen, pk = 0.0, fo;
	int phr_rhy[4], phr_n[4][8], phr_len[4];
	int lastidx;
	FILE *fp;
	short *out;

	sin_init();
	if (seconds < 0.5) seconds = 0.5;
	if (bpm < MUS_BPM_MIN) bpm = MUS_BPM_MIN;
	if (bpm > MUS_BPM_MAX) bpm = MUS_BPM_MAX;
	n = (int)(seconds * SR);
	bpb = (style == MUS_STYLE_WALTZ) ? 3 : 4;
	/* Number of bars: whole phrases of 4 bars if the tempo changes little, and
	 * the tempo is adjusted so that the music takes exactly the duration */
	{
		double bl = bpb * 60.0 / bpm;
		int m;

		for (m = 4; m >= 1; m /= 2)
		{
			nb = (int)floor(seconds / bl / m + 0.5) * m;
			if (nb < m) nb = m;
			if (!loop && nb < 2) nb = 2;
			if (fabs(nb * bl / seconds - 1.0) <= 0.12) break;
		}
	}
	extra = loop ? (int)(1.8 * SR) : 0;	/* The tails of the last notes come back to the start */
	N = n + extra;
	/* Pad: the Blues has none unless it is asked for (it sounded like an organ) */
	g_padeff = g_pad ? g_pad : (style == MUS_STYLE_BLUES ? 3 : 0);

	/* Harmony draw (key, chords), melody draw, rhythm and texture draw */
	rng_s = seed_h * 2654435761u + 0x9E3779B9u;
	if (!rng_s) rng_s = 1;
	for (i = 0; i < 8; i++) rnd();
	rng_m = seed_m * 2246822519u + 0x85EBCA6Bu;
	if (!rng_m) rng_m = 1;
	for (i = 0; i < 8; i++) mrnd();

	if (!bus_init(&main_b, N) || !bus_init(&lead_b, N))
	{
		bus_free(&main_b);
		bus_free(&lead_b);
		return (-1);
	}

	/* Tonality: root between G2 and F#3 for the bass register */
	root = 43 + rndn(12);
	if (key >= 1 && key <= 12) root = 43 + (key - 1 + 5) % 12;	/* 1 = C ... 12 = B */
	sc = minor ? sc_minor : sc_major;
	if (style == MUS_STYLE_JAZZ) memcpy(progn, prog_jazz[rndn(3)], sizeof(progn));
	else if (style == MUS_STYLE_COUNTRY && !minor && mood != MUS_MOOD_CALM)
		memcpy(progn, prog_country[rndn(4)], sizeof(progn));
	else if (mood == MUS_MOOD_CALM) memcpy(progn, prog_calm[rndn(3)], sizeof(progn));
	else if (minor) memcpy(progn, prog_minor[rndn(4)], sizeof(progn));
	else memcpy(progn, prog_major[rndn(4)], sizeof(progn));

	/* Arrangement according to style and mood */
	dyn = (mood == MUS_MOOD_DYNAMIC);
	lively = (mood == MUS_MOOD_HAPPY) || dyn;
	waltz = (style == MUS_STYLE_WALTZ);
	e8 = waltz ? 6 : 8;
	oompah = (style == MUS_STYLE_CARTOON) && lively;
	arp = (style == MUS_STYLE_CARTOON) && !lively;
	pad = (style == MUS_STYLE_POP) || !lively;
	drums = (style == MUS_STYLE_POP) ? (dyn ? 3 : lively ? 2 : (mood == MUS_MOOD_SAD ? 1 : 0)) :
		(dyn ? 2 : lively ? 1 : 0);
	bassmode = oompah ? 2 : (style == MUS_STYLE_POP && lively ? 1 : 0);

	beat = seconds / (nb * bpb);
	barlen = bpb * beat;
	bars = nb;

	/* The melody: a phrase of 4 bars, the 3rd one repeats the 1st */
	for (i = 0; i < 4; i++)
	{
		const int *r;
		int k, tot = 0;

		phr_rhy[i] = waltz ? mrndn(6) : dyn ? dyn_rhy[mrndn(4)] : lively ? mrndn(8) : mrndn(6);
		if (i == 2) phr_rhy[i] = phr_rhy[0];
		r = rhy_pick(waltz, lively, phr_rhy[i]);
		for (k = 0; k < 8 && tot < e8; k++)
		{
			phr_len[i] = k + 1;
			tot += r[k];
		}
	}
	lastidx = 14 + mrndn(3);	/* Degree (above the root) where the melody starts */
	rng_s = seed_r * 2654435761u + 0x7F4A7C15u;	/* From here: the noise of the notes */
	if (!rng_s) rng_s = 1;
	for (i = 0; i < 8; i++) rnd();

	for (bar = 0; bar < bars; bar++)
	{
		double tb = bar * barlen;
		int fin = (!loop && bar == nb - 1), ph = bar % 4;
		int deg = fin ? 0 : (!loop && nb >= 3 && bar == nb - 2) ? 4 :
			(style == MUS_STYLE_BLUES) ? blues12[bar % 12] : progn[bar % 4];
		int ch[4], k, st;

		/* Chord: root, third, fifth (and seventh for the calm mood) */
		ch[0] = sc_midi(sc, root + 12, deg);
		ch[1] = sc_midi(sc, root + 12, deg + 2);
		ch[2] = sc_midi(sc, root + 12, deg + 4);
		ch[3] = sc_midi(sc, root + 12, deg + 6);
		if (style == MUS_STYLE_BLUES) ch[3] = ch[0] + 10;	/* Dominant seventh */
		if (fin)
		{
			/* Last bar: the tonic chord rings, with the bass and one note of the melody */
			int inst = mel_inst(style, 0);

			note(&main_b, I_BASS, tb, barlen * 0.8, sc_midi(sc, root, 0), 0.34, 0.0);
			for (k = 0; k < 3; k++)
			{
				note(&main_b, I_PAD, tb, barlen * 0.55, ch[k], 0.12, (k - 1) * 0.35);
				note(&main_b, style == MUS_STYLE_JAZZ ? I_EPIANO :
					(style == MUS_STYLE_COUNTRY || style == MUS_STYLE_BLUES) ? I_GUITAR : I_PLUCK,
					tb + k * 0.012, barlen * 0.5, ch[k], 0.15, (k - 1) * 0.3);
			}
			note(is_wind(inst) ? &lead_b : &main_b, inst, tb, barlen * 0.7,
				sc_midi(sc, root, 14), 0.26, 0.35);
			if (style == MUS_STYLE_POP || style == MUS_STYLE_CARTOON || style == MUS_STYLE_COUNTRY)
				note(&main_b, I_KICK, tb, 0.2, 0, 0.35, 0.0);
			break;
		}

		if (style >= MUS_STYLE_JAZZ)
		{
			int bm = sc_midi(sc, root, deg), fifth = sc_midi(sc, root, deg + 4);
			int v[4];

			for (k = 0; k < 4; k++) v[k] = fold(ch[k], 57, 76);

			if (style == MUS_STYLE_REGGAE)
			{
				/* Syncopated bass, off-beat chords (skank), one drop: beat 3 only */
				note(&main_b, I_BASS, tb, beat * 0.9, bm, 0.34, 0.0);
				note(&main_b, I_BASS, tb + 1.5 * beat, beat * 0.4, bm, 0.28, 0.0);
				note(&main_b, I_BASS, tb + 2 * beat, beat * 0.9, fifth, 0.30, 0.0);
				note(&main_b, I_BASS, tb + 3.5 * beat, beat * 0.4, bm + 12, 0.24, 0.0);
				for (st = 0; st < 4; st++)
					for (k = 0; k < 3; k++)
					{
						note(&main_b, I_PLUCK, tb + st * beat + beat * 0.5, beat * 0.25,
							v[k], dyn ? 0.15 : 0.12, (k - 1) * 0.35);
						if (k < 2)	/* Organ bubble on the off-beats */
							note(&main_b, I_ORGAN, tb + st * beat + beat * 0.5, beat * 0.2,
								v[k] - 12, 0.05, (k - 0.5) * 0.4);
					}
				for (st = 0; st < 8; st++)
				{
					if (st & 1)
						note(&main_b, I_OHAT, tb + st * beat * 0.5, 0.05, 0, 0.11, 0.3);
					else
						note(&main_b, I_HAT, tb + st * beat * 0.5, 0.03, 0, 0.12, 0.3);
				}
				/* One drop: kick and cross-stick together on beat 3 */
				note(&main_b, I_KICK, tb + 2 * beat, 0.25, 0, lively ? 0.85 : 0.60, 0.0);
				note(&main_b, I_RIM, tb + 2 * beat, 0.1, 0, lively ? 0.55 : 0.40, 0.2);
				if (dyn)
					for (st = 0; st < 4; st += 2)
						note(&main_b, I_KICK, tb + st * beat, 0.25, 0, 0.60, 0.0);
				if (ph == 3 && bar + 1 < nb)	/* Fill of toms */
				{
					note(&main_b, I_TOM, tb + 3 * beat, 0.3, 57, 0.40, -0.3);
					note(&main_b, I_TOM, tb + 3.5 * beat, 0.3, 52, 0.40, 0.0);
					note(&main_b, I_TOM, tb + 3.75 * beat, 0.3, 47, 0.42, 0.3);
				}
				/* Voices: "oo" answers on the off-beats, a held vowel */
				g_vowel = 1;
				g_vowel2 = vowel_of(bar, seed_r, 1);
				for (st = 1; st < 4; st += 2)
					for (k = 0; k < 2; k++)
						note(&main_b, I_CHOIR, tb + st * beat + beat * 0.5, beat * 0.35,
							fold(ch[k + 1], 64, 78), lively ? 0.20 : 0.14, (k ? 0.4 : -0.4));
				if (!lively || (bar & 1) || g_choir >= 3)
				{
					g_vowel = vowel_of(bar, seed_r, 2);
					g_vowel2 = vowel_of(bar, seed_r, 3);
					for (k = 0; k < 3; k++)
						note(&main_b, I_CHOIR, tb, barlen * 0.96, fold(ch[k], 62, 76), 0.16, (k - 1) * 0.5);
				}
				if (!lively)
					for (k = 0; k < 3; k++)
						note(&main_b, I_PAD, tb, barlen * 0.96, ch[k], 0.05, (k - 1) * 0.35);
			}
			else if (style == MUS_STYLE_BLUES)
			{
				/* Shuffle blues: walking bass, comping on 2 and 4, swung ride */
				int wk[4] = { 0, minor ? 3 : 4, 7, (bar & 1) ? 10 : 9 };

				for (st = 0; st < 4; st++)
					note(&main_b, I_BASS, tb + st * beat, beat * 0.85, bm + wk[st], 0.30, 0.0);
				for (st = 1; st < 4; st += 2)
					for (k = 0; k < 4; k++)
					{
						/* Strummed guitar chord */
						note(&main_b, I_GUITAR, tb + st * beat + k * 0.014, beat * 0.5,
							fold(ch[k], 52, 69), lively ? 0.17 : 0.13, (k - 1.5) * 0.3);
					}
				if (lively)	/* Shuffle: a light chop on the last triplet */
					for (st = 0; st < 4; st += 2)
						for (k = 0; k < 3; k++)
							note(&main_b, I_GUITAR, tb + st * beat + beat * 0.667 + k * 0.01, beat * 0.25,
								fold(ch[k], 52, 69), 0.08, (k - 1) * 0.3);
				/* Gospel voices holding the chord */
				if (!lively || (bar & 1) || g_choir >= 3)
				{
					g_vowel = (bar % 4 == 0) ? (mood == MUS_MOOD_HAPPY ? 0 : 1) : vowel_of(bar, seed_r, 4);
					g_vowel2 = vowel_of(bar, seed_r, 5);
					for (k = 0; k < 3; k++)
						note(&main_b, I_CHOIR, tb, barlen * 0.96, fold(ch[k], 62, 76),
							lively ? 0.12 : 0.16, (k - 1) * 0.5);
				}
				for (st = 0; st < 4; st++)
				{
					note(&main_b, I_RIDE, tb + st * beat, 0.1, 0, 0.08, 0.3);
					if (lively)
						note(&main_b, I_RIDE, tb + st * beat + beat * 0.667, 0.1, 0, 0.06, 0.3);
					if (lively && !(st & 1)) note(&main_b, I_KICK, tb + st * beat, 0.2, 0, dyn ? 0.40 : 0.30, 0.0);
					if (lively && (st & 1)) note(&main_b, I_SNARE, tb + st * beat, 0.1, 0, dyn ? 0.26 : 0.18, 0.1);
					if (!lively && (st & 1)) note(&main_b, I_HAT, tb + st * beat, 0.03, 0, 0.08, -0.2);
				}
				if (!lively)
					for (k = 0; k < 3; k++)
						note(&main_b, I_PAD, tb, barlen * 0.96, ch[k], 0.07, (k - 1) * 0.35);
			}
			else if (style == MUS_STYLE_SCIFI)
			{
				/* Drone, slow pad, sequencer arpeggios, a rising sweep every 4 bars */
				static const int ap[8] = { 0, 1, 2, 3, 2, 1, 2, 1 };
				int steps = dyn ? 16 : (mood == MUS_MOOD_HAPPY ? 8 : 0);

				note(&main_b, I_PAD, tb, barlen * 0.98, bm, 0.14, 0.0);
				for (k = 0; k < 3; k++)
					note(&main_b, I_PAD, tb, barlen * 0.98, ch[k], mood == MUS_MOOD_CALM ? 0.09 : 0.07, (k - 1) * 0.5);
				for (st = 0; st < steps; st++)
				{
					int idx = ap[st & 7], oc = ((st >> 3) & 1) || (st % 8 == 7) ? 12 : 0;

					note(&main_b, I_SEQ, tb + st * barlen / steps, barlen / steps * 0.9,
						v[idx] + oc, 0.10, (st & 1) ? 0.5 : -0.5);
				}
				if (dyn)
				{
					for (st = 0; st < 16; st++)
						note(&main_b, I_BASS, tb + st * barlen / 16, barlen / 16 * 0.8,
							bm - (st % 4 == 3 ? 0 : 12) + (st % 8 == 6 ? 7 : 0), st % 4 ? 0.16 : 0.24, 0.0);
					for (st = 0; st < 4; st++)
					{
						note(&main_b, I_KICK, tb + st * beat, 0.2, 0, 0.40, 0.0);
						note(&main_b, I_HAT, tb + st * beat + beat * 0.5, 0.03, 0, 0.14, 0.3);
					}
					note(&main_b, I_SNARE, tb + 2 * beat, 0.1, 0, 0.18, 0.1);
				}
				else if (mood == MUS_MOOD_HAPPY)
				{
					note(&main_b, I_KICK, tb, 0.2, 0, 0.32, 0.0);
					note(&main_b, I_KICK, tb + 2 * beat, 0.2, 0, 0.26, 0.0);
					for (st = 0; st < 4; st++)
						note(&main_b, I_HAT, tb + st * beat + beat * 0.5, 0.03, 0, 0.10, 0.3);
				}
				else if (mood == MUS_MOOD_CALM)
				{
					note(&main_b, I_BELL, tb, beat * 1.5, v[2] + 12, 0.10, -0.4);
					note(&main_b, I_BELL, tb + 2.5 * beat, beat * 1.5, v[1] + 24, 0.08, 0.4);
				}
				else /* Sad: a slow pulse and a few lonely notes */
				{
					note(&main_b, I_KICK, tb, 0.3, 0, 0.26, 0.0);
					note(&main_b, I_SEQ, tb + beat, beat * 1.5, v[1] + 12, 0.10, -0.4);
					if (bar & 1) note(&main_b, I_SEQ, tb + 3 * beat, beat * 1.0, v[2] + 12, 0.08, 0.4);
				}
				if (ph == 3 && bar + 1 < nb)
					note(&main_b, I_SWEEP, tb + barlen * 0.2, barlen * 0.75, 0, 0.16, 0.0);
			}
			else if (style == MUS_STYLE_JAZZ)
			{
				/* Walking bass: root, third, fifth, then a note leading to the next chord */
				int wb[4], nx = sc_midi(sc, root, (!loop && bar + 1 == nb - 1) ? 0 :
					(!loop && nb >= 3 && bar + 1 == nb - 2) ? 4 : progn[(bar + 1) % 4]);

				wb[0] = bm;
				wb[1] = fold(sc_midi(sc, root, deg + 2), root, root + 14);
				wb[2] = fold(fifth, root, root + 14);
				wb[3] = nx + ((bar & 1) ? 1 : -1);
				for (st = 0; st < 4; st++)
					note(&main_b, I_BASS, tb + st * beat, beat * 0.85, wb[st], 0.30, 0.0);
				/* Piano chords: on the beat, then just after the second one */
				for (k = 0; k < 4; k++)
				{
					note(&main_b, I_EPIANO, tb, beat * 0.5, v[k], 0.09, (k - 1.5) * 0.25);
					note(&main_b, I_EPIANO, lively ? tb + beat * 1.667 : tb + 2 * beat,
						beat * 0.4, v[k], lively ? 0.08 : 0.05, (k - 1.5) * 0.25);
				}
				/* Ride cymbal in swing, foot hat on 2 and 4 */
				for (st = 0; st < 4; st++)
				{
					note(&main_b, I_RIDE, tb + st * beat, 0.1, 0, 0.09, 0.3);
					if (st & 1)
					{
						note(&main_b, I_RIDE, tb + st * beat + beat * 0.667, 0.1, 0, 0.07, 0.3);
						note(&main_b, I_HAT, tb + st * beat, 0.03, 0, 0.08, -0.2);
					}
					if (dyn)
					{
						if (!(st & 1)) note(&main_b, I_KICK, tb + st * beat, 0.2, 0, 0.22, 0.0);
						else note(&main_b, I_SNARE, tb + st * beat, 0.1, 0, 0.12, 0.1);
					}
				}
				if (!lively)
					for (k = 0; k < 3; k++)
						note(&main_b, I_PAD, tb, barlen * 0.96, ch[k], 0.07, (k - 1) * 0.35);
			}
			else if (style == MUS_STYLE_COUNTRY)
			{
				/* Boom: bass on 1 and 3 (the fifth on 3) */
				note(&main_b, I_BASS, tb, beat * 0.85, bm, 0.32, 0.0);
				note(&main_b, I_BASS, tb + 2 * beat, beat * 0.85, fifth, 0.28, 0.0);
				if (lively)
				{
					/* Chick: strummed chord on 2 and 4 (a little arpeggiated) */
					for (st = 1; st < 4; st += 2)
						for (k = 0; k < 3; k++)
							note(&main_b, I_GUITAR, tb + st * beat + k * 0.012,
								beat * 0.35, ch[k], 0.14, (k - 1) * 0.3);
					if (dyn)	/* Up-strokes between the beats */
						for (st = 0; st < 4; st++)
							for (k = 1; k < 3; k++)
								note(&main_b, I_GUITAR, tb + st * beat + beat * 0.5 + k * 0.01,
									beat * 0.2, ch[k], 0.07, (k - 1) * 0.3);
					/* Brushes */
					for (st = 0; st < 4; st++)
					{
						if (!(st & 1)) note(&main_b, I_KICK, tb + st * beat, 0.2, 0, 0.26, 0.0);
						else note(&main_b, I_SNARE, tb + st * beat, 0.1, 0, 0.14, 0.1);
						if (dyn) note(&main_b, I_HAT, tb + st * beat + beat * 0.5, 0.03, 0, 0.10, 0.3);
					}
				}
				else
				{
					/* Finger picking */
					static const int pick[8] = { 0, 2, 1, 2, 0, 2, 1, 2 };

					for (st = 0; st < 8; st++)
						note(&main_b, I_GUITAR, tb + st * beat * 0.5, beat * 0.8,
							ch[pick[st]], 0.15, (st & 1) ? 0.35 : -0.35);
					for (k = 0; k < 3; k++)
						note(&main_b, I_PAD, tb, barlen * 0.96, ch[k], 0.06, (k - 1) * 0.35);
				}
			}
			else /* Waltz: oom-pah-pah */
			{
				note(&main_b, I_BASS, tb, beat * 1.7, bm, 0.34, 0.0);
				for (st = 1; st < 3; st++)
					for (k = 0; k < 3; k++)
						note(&main_b, I_PLUCK, tb + st * beat, beat * 0.3, ch[k],
							lively ? 0.17 : 0.11, (k - 1) * 0.3);
				if (!lively)
					for (k = 0; k < 3; k++)
						note(&main_b, I_PAD, tb, barlen * 0.96, ch[k], 0.10, (k - 1) * 0.35);
				if (dyn)
					for (st = 0; st < 3; st++)
					{
						if (st == 0) note(&main_b, I_KICK, tb, 0.2, 0, 0.30, 0.0);
						note(&main_b, I_HAT, tb + st * beat + beat * 0.5, 0.03, 0, 0.10, 0.3);
					}
			}
		}
		else
		{
		/* Pad */
		if (pad)
			for (k = 0; k < (mood == MUS_MOOD_CALM ? 4 : 3); k++)
				note(&main_b, style == MUS_STYLE_POP ? I_STRINGS : I_PAD, tb, barlen * 0.96, ch[k],
					style == MUS_STYLE_POP ? 0.10 : 0.13, (k - 1) * 0.35);

		/* Bass */
		{
			int bm = sc_midi(sc, root, deg), fifth = sc_midi(sc, root, deg + 4);

			if (bassmode == 2) /* Oom-pah */
			{
				note(&main_b, I_BASS, tb, beat * 0.8, bm, 0.34, 0.0);
				note(&main_b, I_BASS, tb + 2 * beat, beat * 0.8, fifth, 0.30, 0.0);
			}
			else if (bassmode == 1) /* Pop: driving eighths */
			{
				for (st = 0; st < 8; st++)
					note(&main_b, I_BASS, tb + st * beat * 0.5, beat * 0.42,
						(st == 3 || st == 7) ? bm + 12 : bm, st % 2 ? 0.20 : 0.30, 0.0);
			}
			else /* Long notes */
			{
				note(&main_b, I_BASS, tb, beat * 1.9, bm, 0.34, 0.0);
				note(&main_b, I_BASS, tb + 2 * beat, beat * 1.9, mood == MUS_MOOD_CALM ? fifth : bm, 0.26, 0.0);
			}
		}

		/* Chord stabs (oom-pah) or arpeggio (music box) */
		if (oompah)
			for (st = 1; st < 4; st += 2)
				for (k = 0; k < 3; k++)
					note(&main_b, I_PLUCK, tb + st * beat, beat * 0.3, ch[k],
						0.17, (k - 1) * 0.3);
		if (dyn && style == MUS_STYLE_POP)
			for (st = 0; st < 4; st++)	/* Off-beat chord stabs */
				for (k = 0; k < 3; k++)
					note(&main_b, I_PLUCK, tb + st * beat + beat * 0.5, beat * 0.22,
						ch[k] + 12, 0.05, (k - 1) * 0.4);
		if (style == MUS_STYLE_POP)
		{
			static const int strum[8] = { 1, 0, 1, 1, 0, 1, 1, 1 };	/* Eighths that are struck */
			static const int pickp[8] = { 0, 2, 1, 2, 0, 2, 1, 2 };
			int gn[4];

			for (k = 0; k < 4; k++) gn[k] = fold(ch[k < 3 ? k : 0] + (k == 3 ? 12 : 0), 52, 70);
			if (lively)
			{
				g_drive = dyn;
				for (st = 0; st < 8; st++)
				{
					if (!dyn && !strum[st]) continue;
					for (k = 0; k < 4; k++)
						note(&main_b, I_GUITAR, tb + st * beat * 0.5 + k * 0.012, beat * (st % 4 == 2 ? 0.25 : 0.4),
							gn[k], (dyn ? 0.12 : 0.11) * (st % 4 == 0 ? 1.3 : 1.0), (k - 1.5) * 0.3 + 0.2);
				}
				g_drive = 0;
			}
			else
			{
				int steps = (mood == MUS_MOOD_SAD) ? 4 : 8, mul = 8 / steps;

				for (st = 0; st < steps; st++)
					note(&main_b, I_GUITAR, tb + st * mul * beat * 0.5, beat * 0.9,
						gn[pickp[st * mul] ], 0.17, (st & 1) ? 0.4 : -0.4);
			}
		}
		if (arp)
			for (st = 0; st < 8; st++)
				note(&main_b, I_BELL, tb + st * beat * 0.5, beat * 0.5,
					ch[(int[]){0, 1, 2, 1, 0, 1, 2, 1}[st]] + (st % 4 == 3 ? 12 : 0), 0.16, (st % 2) ? 0.4 : -0.4);

		/* Drums */
		if (drums)
		{
			for (st = 0; st < 4; st++)
			{
				if (drums == 3)	/* Four on the floor, snare on 2 and 4, eighth hats */
				{
					note(&main_b, I_KICK, tb + st * beat, 0.2, 0, 0.58, 0.0);
					if (st == 1 || st == 3) note(&main_b, I_SNARE, tb + st * beat, 0.1, 0, 0.34, 0.1);
					note(&main_b, I_HAT, tb + st * beat, 0.03, 0, 0.12, 0.3);
					note(&main_b, I_HAT, tb + st * beat + beat * 0.5, 0.03, 0, 0.20, 0.3);
				}
				else if (drums == 2 && style == MUS_STYLE_CARTOON)
				{
					if (st == 0 || st == 2) note(&main_b, I_KICK, tb + st * beat, 0.2, 0, 0.45, 0.0);
					if (st == 1 || st == 3) note(&main_b, I_SNARE, tb + st * beat, 0.1, 0, 0.26, 0.1);
					note(&main_b, I_HAT, tb + st * beat, 0.03, 0, 0.10, 0.3);
					note(&main_b, I_HAT, tb + st * beat + beat * 0.5, 0.03, 0, 0.16, 0.3);
				}
				else if (drums == 2)
				{
					if (st == 0 || st == 2) note(&main_b, I_KICK, tb + st * beat, 0.2, 0, 0.55, 0.0);
					if (st == 1 || st == 3) note(&main_b, I_SNARE, tb + st * beat, 0.1, 0, 0.30, 0.1);
					note(&main_b, I_HAT, tb + st * beat, 0.03, 0, 0.12, 0.3);
					note(&main_b, I_HAT, tb + st * beat + beat * 0.5, 0.03, 0, 0.17, 0.3);
				}
				else if (drums == 1 && style == MUS_STYLE_CARTOON)
				{
					if (st == 0 || st == 2) note(&main_b, I_KICK, tb + st * beat, 0.2, 0, 0.35, 0.0);
					if (st == 1 || st == 3) note(&main_b, I_SNARE, tb + st * beat, 0.1, 0, 0.18, 0.1);
					note(&main_b, I_HAT, tb + st * beat + beat * 0.5, 0.03, 0, 0.12, 0.3);
				}
				else if (st == 0 || st == 2)
				{
					if (st == 0) note(&main_b, I_KICK, tb, 0.2, 0, 0.35, 0.0);
					note(&main_b, I_HAT, tb + st * beat, 0.03, 0, 0.10, 0.3);
				}
			}
		}

		}

		/* Melody */
		{
			const int *r = rhy_pick(waltz, lively, phr_rhy[ph]);
			int pos = 0, kk, lo = 7 + 7, hi = 7 + 15;

			for (kk = 0; kk < phr_len[ph] && pos < e8; kk++)
			{
				int l8 = r[kk], idx, nt, best, dd, dist, bd;
				double ts = tb + pos * beat * 0.5 + (((style == MUS_STYLE_JAZZ || style == MUS_STYLE_BLUES) && (pos & 1)) ? beat / 6.0 : 0.0), dur = l8 * beat * 0.5;
				int strong = (pos % (waltz ? 6 : 4) == 0);
				int rest = lively ? (mrndf() < 0.10) : (mrndf() < 0.28);

				/* The notes of bar 3 repeat those of bar 1 (same steps) */
				if (ph == 2) idx = phr_n[0][kk];
				else
				{
					/* Mostly steps, sometimes a skip, rarely the same note */
					static const int steps[10] = { -2, -1, -1, 1, 1, 2, 0, -3, 3, 1 };
					int step = steps[mrndn(10)];

					idx = lastidx + step;
					if (idx < lo) idx = lo + mrndn(2);
					if (idx > hi) idx = hi - mrndn(2);
				}
				/* Strong beats go to a note of the chord */
				if (strong || kk == 0)
				{
					best = idx;
					bd = 99;
					for (dd = -2; dd <= 2; dd++)
					{
						int c = idx + dd, rel = (c - deg + 70) % 7;

						dist = abs(dd);
						if ((rel == 0 || rel == 2 || rel == 4) && dist < bd)
						{
							bd = dist;
							best = c;
						}
					}
					idx = best;
				}
				/* End of the phrase: calm landing on the root, fifth or third */
				if (ph == 3 && kk == phr_len[ph] - 1)
				{
					int c = (deg + 700) % 7;

					while ((idx - c + 70) % 7 != 0 && (idx - c + 70) % 7 != 2 &&
						(idx - c + 70) % 7 != 4) idx--;
				}
				if (idx < lo) idx = lo;
				if (idx > hi) idx = hi;
				phr_n[ph][kk] = idx;
				lastidx = idx;
				nt = sc_midi(sc, root, idx);
				if (style == MUS_STYLE_BLUES)	/* Blues scale, with its blue note */
				{
					static const int bl[6] = { 0, 3, 5, 6, 7, 10 };

					nt = root + 12 * (idx / 6 - 1) + bl[idx % 6];
				}
				if (fin && kk == 0) nt = sc_midi(sc, root, 14); /* Final note: the tonic */
				if (!rest || fin)
				{
					int inst = mel_inst(style, ph);

					g_drive = (style == MUS_STYLE_BLUES);
					note((is_wind(inst) || style == MUS_STYLE_BLUES) ? &lead_b : &main_b, inst, ts,
						is_wind(inst) ? dur * 0.92 : dur * 0.8, nt,
						(is_wind(inst) ? 0.26 : style == MUS_STYLE_BLUES ? 0.32 : 0.24) * (dyn ? 1.15 : 1.0), 0.35);
					g_drive = 0;
				}
				pos += l8;
			}
		}
		if (fin) break;
	}

	/* Echo on the lead voice: space and softness */
	{
		int dly = (int)(beat * 0.75 * SR), k;
		double fb = lively ? 0.22 : 0.38;

		if (dly > 0)
			for (k = dly; k < N; k++)
			{
				lead_b.l[k] += (float)(lead_b.r[k - dly] * fb);
				lead_b.r[k] += (float)(lead_b.l[k - dly] * fb);
			}
		for (k = 0; k < N; k++)
		{
			main_b.l[k] += lead_b.l[k];
			main_b.r[k] += lead_b.r[k];
		}
		/* Loop: what rings after the end is heard again at the beginning */
		for (k = 0; k < extra && k < n; k++)
		{
			main_b.l[k] += main_b.l[n + k];
			main_b.r[k] += main_b.r[n + k];
		}
	}

	/* Beginning and end: only a very short fade to avoid a click; the music
	 * itself ends (or loops), the fades are left to the person */
	fo = loop ? 0.0 : (seconds * 0.1 < 0.3 ? seconds * 0.1 : 0.3);
	for (i = 0; i < n; i++)
	{
		double t = (double)i / SR, g = 1.0;

		if (!loop && t < 0.004) g = t / 0.004;
		if (fo > 0.0 && t > seconds - fo) g = (seconds - t) / fo < g ? (seconds - t) / fo : g;
		if (g < 0.0) g = 0.0;
		main_b.l[i] *= (float)g;
		main_b.r[i] *= (float)g;
		if (fabsf(main_b.l[i]) > pk) pk = fabsf(main_b.l[i]);
		if (fabsf(main_b.r[i]) > pk) pk = fabsf(main_b.r[i]);
	}

	/* Level: peak at 0.8 (-2 dB), then a soft clip that stays inaudible */
	out = malloc((size_t)n * 2 * sizeof(short));
	if (!out)
	{
		bus_free(&main_b);
		bus_free(&lead_b);
		return (-1);
	}
	{
		double gain = pk > 1e-6 ? 0.8 / pk : 1.0;

		for (i = 0; i < n; i++)
		{
			double a = tanh(main_b.l[i] * gain), b = tanh(main_b.r[i] * gain);

			out[2 * i] = (short)lrint(a * 32000.0);
			out[2 * i + 1] = (short)lrint(b * 32000.0);
		}
	}
	bus_free(&main_b);
	bus_free(&lead_b);

	fp = fopen(path, "wb");
	if (!fp)
	{
		free(out);
		return (-2);
	}
	{
		unsigned dlen = (unsigned)n * 4, v;
		unsigned char h[44];

#define PUT32(o, x) (v = (x), h[o] = v, h[o + 1] = v >> 8, h[o + 2] = v >> 16, h[o + 3] = v >> 24)
#define PUT16(o, x) (v = (x), h[o] = v, h[o + 1] = v >> 8)
		memcpy(h, "RIFF", 4);
		PUT32(4, 36 + dlen);
		memcpy(h + 8, "WAVEfmt ", 8);
		PUT32(16, 16);
		PUT16(20, 1);		/* PCM */
		PUT16(22, 2);		/* Stereo */
		PUT32(24, SR);
		PUT32(28, SR * 4);
		PUT16(32, 4);
		PUT16(34, 16);
		memcpy(h + 36, "data", 4);
		PUT32(40, dlen);
		fwrite(h, 1, 44, fp);
		/* Little endian samples, whatever the machine */
		for (i = 0; i < n * 2; i++)
		{
			unsigned char s[2] = { (unsigned short)out[i] & 255, (unsigned short)out[i] >> 8 };

			fwrite(s, 1, 2, fp);
		}
	}
	free(out);
	i = ferror(fp);
	if (fclose(fp)) i = 1;
	return (i ? -3 : 0);
}
