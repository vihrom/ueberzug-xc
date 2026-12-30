#include "image_cache.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "stb_image.h"
#include "stb_image_write.h"
#define STBIR_NO_SIMD
#include "stb_image_resize2.h"

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

/* Bump when resize or encoding changes so old cache entries are ignored */
#define CACHE_VERSION "v2"

typedef enum { CACHE_DIR_PERMS = 0700, CHANNELS_RGBA = 4 } ImageCacheConfig;

static const uint64_t FNV_OFFSET_BASIS_64 = 0xcbf29ce484222325ULL;
static const uint64_t FNV_PRIME_64 = 0x100000001b3ULL;

static unsigned char *gbuf = NULL;
static size_t gbuf_cap = 0;

static uint64_t
fnv1a_update(uint64_t hash, const void *data, size_t len)
{
	const unsigned char *bytes = data;
	for (size_t i = 0; i < len; i++) {
		hash ^= bytes[i];
		hash *= FNV_PRIME_64;
	}
	return hash;
}

/* FNV-1a over cache version, path and each metadata field separately (no struct padding) */
uint64_t
hash_config(const char *path, const CacheMeta *meta)
{
	uint64_t hash = FNV_OFFSET_BASIS_64;

	hash = fnv1a_update(hash, CACHE_VERSION, sizeof(CACHE_VERSION));
	if (path)
		hash = fnv1a_update(hash, path, strlen(path));
	hash = fnv1a_update(hash, &meta->mtime, sizeof(meta->mtime));
	hash = fnv1a_update(hash, &meta->width, sizeof(meta->width));
	hash = fnv1a_update(hash, &meta->height, sizeof(meta->height));
	return hash;
}

static int
ensure_buffer_capacity(size_t req)
{
	if (gbuf_cap >= req && gbuf != NULL)
		return 1;

	size_t cap = req + (req / 4);
	unsigned char *new_buf = realloc(gbuf, cap);
	if (!new_buf)
		return 0;

	gbuf = new_buf;
	gbuf_cap = cap;
	return 1;
}

static int
try_load_cached_image(const char *cache_path, int target_width,
		      int target_height, size_t req_bytes)
{
	struct stat cache_st;
	if (stat(cache_path, &cache_st) != 0) {
		return 0; // Cache miss
	}

	int cached_w = 0;
	int cached_h = 0;
	int cached_ch = 0;

	unsigned char *cache_data = stbi_load(cache_path, &cached_w, &cached_h,
					      &cached_ch, CHANNELS_RGBA);
	if (!cache_data) {
		return 0;
	}

	int dimensions_match =
		(cached_w == target_width && cached_h == target_height);
	if (dimensions_match) {
		memcpy(gbuf, cache_data, req_bytes);
	}

	stbi_image_free(cache_data);
	return dimensions_match;
}

static int
render_and_cache_image(const char *path, const char *cache_path,
		       int target_width, int target_height)
{
	int img_w = 0;
	int img_h = 0;
	int channels = 0;

	unsigned char *orig_data =
		stbi_load(path, &img_w, &img_h, &channels, CHANNELS_RGBA);
	if (!orig_data || img_w <= 0 || img_h <= 0) {
		if (orig_data) {
			stbi_image_free(orig_data);
		}
		return 0;
	}

	stbir_resize_uint8_linear(orig_data, img_w, img_h, 0, gbuf,
				  target_width, target_height, 0, STBIR_RGBA);
	stbi_image_free(orig_data);

	int saved = stbi_write_png(cache_path, target_width, target_height,
				   CHANNELS_RGBA, gbuf,
				   target_width * CHANNELS_RGBA);
	return saved;
}

/* Resolves $XDG_CACHE_HOME/ueberzug-xc (or ~/.cache/ueberzug-xc) and creates it. */
static int
get_cache_dir(char *out, size_t out_size)
{
	char base_buf[PATH_MAX];
	const char *base = getenv("XDG_CACHE_HOME");

	if (!base || base[0] != '/') {
		const char *home = getenv("HOME");
		if (!home || home[0] == '\0')
			return 0;
		if (snprintf(base_buf, sizeof(base_buf), "%s/.cache", home) >=
		    (int)sizeof(base_buf))
			return 0;
		base = base_buf;
	}

	if (snprintf(out, out_size, "%s/ueberzug-xc", base) >= (int)out_size)
		return 0;

	if (mkdir(base, CACHE_DIR_PERMS) == -1 && errno != EEXIST)
		return 0;
	if (mkdir(out, CACHE_DIR_PERMS) == -1 && errno != EEXIST)
		return 0;

	return 1;
}

unsigned char *
load_or_render_image(const char *path, long mtime, int target_width,
		     int target_height, size_t *out_cap)
{
	if (!path || target_width <= 0 || target_height <= 0)
		return NULL;

	char cache_dir[PATH_MAX];
	if (!get_cache_dir(cache_dir, sizeof(cache_dir)))
		return NULL;

	CacheMeta meta = { .mtime = mtime,
			   .width = target_width,
			   .height = target_height };
	uint64_t cache_hash = hash_config(path, &meta);

	char cache_path[PATH_MAX];
	if (snprintf(cache_path, sizeof(cache_path), "%s/%016" PRIx64 ".png",
		     cache_dir, cache_hash) >= (int)sizeof(cache_path)) {
		return NULL;
	}

	size_t req_bytes = (size_t)target_width * target_height * CHANNELS_RGBA;
	if (!ensure_buffer_capacity(req_bytes))
		return NULL;

	/* Try loading from cache */
	if (try_load_cached_image(cache_path, target_width, target_height,
				  req_bytes)) {
		if (out_cap)
			*out_cap = gbuf_cap;
		return gbuf;
	}

	/* Fallback to render, resize and cache on miss */
	if (!render_and_cache_image(path, cache_path, target_width,
				    target_height)) {
		return NULL;
	}

	if (out_cap)
		*out_cap = gbuf_cap;
	return gbuf;
}

void
free_image_cache_buffer(void)
{
	if (gbuf) {
		free(gbuf);
		gbuf = NULL;
		gbuf_cap = 0;
	}
}
