#include "gif_loader.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stb_image.h"
#define STBIR_NO_SIMD
#include "stb_image_resize2.h"

typedef enum {
	MAX_GIF_FRAMES = 60,
	DEFAULT_FRAME_DELAY_MS = 100,
	GIF_header_size = 6,
	GIF_MAX_FILE_SIZE = 50 * 1024 * 1024,
	CHANNELS_RGBA = 4
} GifLoaderConfig;

static unsigned char *
read_file_to_memory(const char *path, long *size_out)
{
	FILE *gif_file = fopen(path, "rb");
	if (!gif_file)
		return NULL;

	if (fseek(gif_file, 0, SEEK_END) != 0) {
		fclose(gif_file);
		return NULL;
	}
	long size = ftell(gif_file);
	if (size <= GIF_header_size || size > GIF_MAX_FILE_SIZE) {
		fclose(gif_file);
		return NULL;
	}
	if (fseek(gif_file, 0, SEEK_SET) != 0) {
		fclose(gif_file);
		return NULL;
	}

	unsigned char *file_buf = malloc((size_t)size);
	if (!file_buf) {
		fclose(gif_file);
		return NULL;
	}

	if (fread(file_buf, 1, (size_t)size, gif_file) != (size_t)size) {
		free(file_buf);
		fclose(gif_file);
		return NULL;
	}

	fclose(gif_file);
	*size_out = size;
	return file_buf;
}

static int
is_gif_data(const unsigned char *data, long size)
{
	return size >= 4 && memcmp(data, "GIF8", 4) == 0;
}

/* Frees delays on failure; on success ownership goes to the caller. */
static unsigned char *
decode_gif(const unsigned char *data, long size, int **delays, int *img_w,
	   int *img_h, int *num_frames)
{
	int comp;
	unsigned char *raw = stbi_load_gif_from_memory(data, (int)size, delays,
						       img_w, img_h, num_frames,
						       &comp, CHANNELS_RGBA);

	if (!raw || *num_frames <= 1 || *img_w <= 0 || *img_h <= 0) {
		stbi_image_free(raw);
		stbi_image_free(*delays);
		*delays = NULL;
		return NULL;
	}
	return raw;
}

static int
scale_frame(const unsigned char *src, int src_w, int src_h, unsigned char *dst,
	    int dst_w, int dst_h)
{
	if (src_w == dst_w && src_h == dst_h) {
		memcpy(dst, src, (size_t)dst_w * (size_t)dst_h * CHANNELS_RGBA);
		return 1;
	}
	return stbir_resize_uint8_linear(src, src_w, src_h, 0, dst, dst_w,
					 dst_h, 0, STBIR_RGBA) != NULL;
}

/* Takes ownership of delays; frees everything on failure. */
static GifAnim *
build_anim(const unsigned char *raw, int img_w, int img_h, int *delays,
	   int num_frames, int target_w, int target_h)
{
	GifAnim *anim = calloc(1, sizeof(*anim));
	if (!anim) {
		stbi_image_free(delays);
		return NULL;
	}

	anim->width = target_w;
	anim->height = target_h;
	anim->num_frames = num_frames;
	anim->cur_frame = 0;
	anim->delays = delays;
	anim->frames = (unsigned char **)calloc((size_t)num_frames,
						sizeof(*anim->frames));
	if (!anim->frames) {
		gif_free(anim);
		return NULL;
	}

	size_t src_bytes = (size_t)img_w * (size_t)img_h * CHANNELS_RGBA;
	size_t dst_bytes = (size_t)target_w * (size_t)target_h * CHANNELS_RGBA;

	for (int i = 0; i < num_frames; i++) {
		unsigned char *dst = malloc(dst_bytes);
		anim->frames[i] = dst;
		if (!dst || !scale_frame(raw + ((size_t)i * src_bytes), img_w,
					 img_h, dst, target_w, target_h)) {
			gif_free(anim);
			return NULL;
		}
	}
	return anim;
}

GifAnim *
gif_load(const char *path, int target_w, int target_h)
{
	unsigned char *file_buf;
	unsigned char *raw_frames;
	int *delays = NULL;
	int img_w = 0;
	int img_h = 0;
	int num_frames = 0;
	long size = 0;
	GifAnim *anim;

	if (!path || target_w <= 0 || target_h <= 0)
		return NULL;

	file_buf = read_file_to_memory(path, &size);
	if (!file_buf)
		return NULL;

	if (!is_gif_data(file_buf, size)) {
		free(file_buf);
		return NULL;
	}

	raw_frames = decode_gif(file_buf, size, &delays, &img_w, &img_h,
				&num_frames);
	free(file_buf);
	if (!raw_frames)
		return NULL;

	if (num_frames > MAX_GIF_FRAMES)
		num_frames = MAX_GIF_FRAMES;

	anim = build_anim(raw_frames, img_w, img_h, delays, num_frames,
			  target_w, target_h);
	stbi_image_free(raw_frames);
	return anim;
}

void
gif_free(GifAnim *anim)
{
	if (!anim)
		return;

	if (anim->frames) {
		for (int i = 0; i < anim->num_frames; i++)
			free(anim->frames[i]);
		free((void *)anim->frames);
	}

	stbi_image_free(anim->delays);
	free(anim);
}

int
gif_get_next_delay(const GifAnim *anim)
{
	if (!anim || anim->num_frames <= 1 || !anim->delays)
		return -1;
	int delay = anim->delays[anim->cur_frame];
	return (delay > 0) ? delay : DEFAULT_FRAME_DELAY_MS;
}

const unsigned char *
gif_get_current_frame(const GifAnim *anim)
{
	if (!anim || !anim->frames)
		return NULL;
	return anim->frames[anim->cur_frame];
}

void
gif_step_frame(GifAnim *anim)
{
	if (!anim || anim->num_frames <= 1)
		return;
	anim->cur_frame = (anim->cur_frame + 1) % anim->num_frames;
}
