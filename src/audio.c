/*	audio.c
	Copyright (C) 2026 mtPaint contributors

	This file is part of mtPaint.

	mtPaint is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.
*/

/* The sound is played by miniaudio (public domain / MIT-0, one header file):
 * the audio back-end (PulseAudio, ALSA...) is found at run time */

#include <stdio.h>
#include <string.h>

#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_ENGINE_NODE_GRAPH_DEBUG
/* Ogg Vorbis: stb_vorbis (public domain), declared before miniaudio,
 * which then uses it, and its code comes after */
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

#include "audio.h"

static ma_engine eng;
static ma_sound snd;
static int eng_ok, snd_ok, snd_loop;

int audio_load(const char *path)
{
	audio_unload();
	if (!path || !path[0]) return (-1);
	if (!eng_ok)
	{
		if (ma_engine_init(NULL, &eng) != MA_SUCCESS) return (-2);
		eng_ok = 1;
	}
	if (ma_sound_init_from_file(&eng, path, MA_SOUND_FLAG_DECODE,
		NULL, NULL, &snd) != MA_SUCCESS) return (-3);
	snd_ok = 1;
	snd_loop = 0;
	return (0);
}

void audio_unload(void)
{
	if (!snd_ok) return;
	ma_sound_uninit(&snd);
	snd_ok = 0;
	snd_loop = 0;
}

int audio_loaded(void)
{
	return (snd_ok);
}

double audio_length(void)
{
	float len = 0;

	if (!snd_ok) return (0.0);
	if (ma_sound_get_length_in_seconds(&snd, &len) != MA_SUCCESS) return (0.0);
	return (len);
}

void audio_play_from(double sec)
{
	ma_uint32 rate = 0;

	if (!snd_ok) return;
	ma_sound_stop(&snd);
	if (ma_sound_get_data_format(&snd, NULL, NULL, &rate, NULL, 0) != MA_SUCCESS)
		return;
	if (sec < 0.0) sec = 0.0;
	if (sec >= audio_length()) return;	/* The sound is already over */
	ma_sound_seek_to_pcm_frame(&snd, (ma_uint64)(sec * rate));
	ma_sound_start(&snd);
}

/* The sound repeats by itself (no stop and restart: no gap at the junction) */
void audio_set_loop(int on)
{
	if (!snd_ok) return;
	ma_sound_set_looping(&snd, on ? MA_TRUE : MA_FALSE);
	snd_loop = on ? 1 : 0;
}

int audio_is_looping(void)
{
	return (snd_ok && snd_loop);
}

void audio_stop(void)
{
	if (snd_ok) ma_sound_stop(&snd);
}
