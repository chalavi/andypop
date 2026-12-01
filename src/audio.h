/*	audio.h
	Copyright (C) 2026 mtPaint contributors

	This file is part of mtPaint.
*/

/* One audio track for the preview of the animation (WAV, MP3, FLAC) */

int audio_load(const char *path);	/* 0 = loaded, else an error */
void audio_unload(void);
int audio_loaded(void);
double audio_length(void);		/* In seconds, 0 if none */
void audio_play_from(double sec);	/* Starts (or restarts) at that point */
void audio_stop(void);

/* Looping by itself, for a sound as long as the animation */
void audio_set_loop(int on);
int audio_is_looping(void);
