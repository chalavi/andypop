/*	music.h
	Copyright (C) 2026 mtPaint contributors

	This file is part of mtPaint.
*/

/* Small music generator for the soundtrack of the animations: the sound is
 * calculated here (no sample, no library, no rights); same settings and same
 * seed give the same music */

#define MUS_STYLE_CARTOON 0
#define MUS_STYLE_POP     1
#define MUS_STYLE_JAZZ    2
#define MUS_STYLE_COUNTRY 3
#define MUS_STYLE_WALTZ   4
#define MUS_STYLE_REGGAE  5
#define MUS_STYLE_BLUES   6
#define MUS_STYLE_SCIFI   7
#define MUS_STYLES        8

#define MUS_MOOD_HAPPY 0
#define MUS_MOOD_SAD   1
#define MUS_MOOD_CALM  2
#define MUS_MOOD_DYNAMIC 3
#define MUS_MOODS      4

#define MUS_BPM_MIN 50
#define MUS_BPM_MAX 200

/* Tempo that suits the style and the mood */
void music_set_choir(int level);
/* Instruments chosen by the person: melody 0..11, pad 0..3, drums 0..1 (0 = as the style wants) */
void music_set_voices(int melody, int pad, int drums);
int music_default_bpm(int style, int mood);

/* Writes a stereo WAV (44100 Hz, 16 bits) of that many seconds. 0 = success.
 * The tempo is adjusted a little so that whole bars fill the duration exactly.
 * loop = 0: the music ends with a closing chord; loop = 1: no ending, the end
 * joins the beginning without a seam */
int music_write_wav(const char *path, int style, int mood, int bpm,
	double seconds, unsigned seed, int loop);
/* Three draws: harmony (key and chords), melody, rhythm (patterns and
 * texture); key: 0 = chosen by the harmony draw, 1..12 = C, C#, ... B */
int music_write_wav3(const char *path, int style, int mood, int bpm,
	double seconds, unsigned seed_h, unsigned seed_m, unsigned seed_r, int key, int loop);
