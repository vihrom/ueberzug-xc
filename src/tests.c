#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "image_cache.h"
#include "json_parser.h"

#define TEST_ASSERT(cond)                                                  \
	do {                                                               \
		if (!(cond)) {                                             \
			fprintf(stderr, "ASSERTION FAILED: %s at %s:%d\n", \
				#cond, __FILE__, __LINE__);                \
			exit(1);                                           \
		}                                                          \
	} while (0)

typedef enum {
	LINE_BUF_SIZE = 8192,
	/* dest is PATH_MAX bytes; decoding stops at dest_len - 1 */
	PATH_FILL_OVERFLOW = 4090, /* one more byte still fits */
	PATH_FILL_EXACT = 4095     /* buffer is full, nothing more fits */
} TestConfig;

/* Builds {"action":"add","path":"<fill 'a' chars><tail>"} into line. */
static void
make_path_line(char *line, size_t line_size, size_t fill, const char *tail)
{
	char path[PATH_MAX];
	memset(path, 'a', fill);
	path[fill] = '\0';
	snprintf(line, line_size, "{\"action\":\"add\",\"path\":\"%s%s\"}", path,
		 tail);
}

void
test_json_parse_add(void)
{
	const char *line =
		"{\"action\":\"add\",\"path\":\"/tmp/"
		"test.png\",\"x\":10,\"y\":20,\"width\":100,\"height\":200}";
	Command cmd;

	TEST_ASSERT(parse_json_line(line, &cmd) == 1);
	TEST_ASSERT(cmd.action == ACTION_ADD);
	TEST_ASSERT(strcmp(cmd.path, "/tmp/test.png") == 0);
	TEST_ASSERT(cmd.x == 10);
	TEST_ASSERT(cmd.y == 20);
	TEST_ASSERT(cmd.width == 100);
	TEST_ASSERT(cmd.height == 200);

	printf("[OK] test_json_parse_add passed\n");
}

void
test_json_parse_remove(void)
{
	const char *line = "{\"action\":\"remove\"}";
	Command cmd;

	TEST_ASSERT(parse_json_line(line, &cmd) == 1);
	TEST_ASSERT(cmd.action == ACTION_REMOVE);

	printf("[OK] test_json_parse_remove passed\n");
}

void
test_json_parse_nested_and_extra(void)
{
	const char *line = "{\"action\":\"add\",\"meta\":{\"path\":\"/wrong.png\"},"
			   "\"path\":\"/real.png\",\"width\":80,\"height\":60}";
	Command cmd;

	TEST_ASSERT(parse_json_line(line, &cmd) == 1);
	TEST_ASSERT(strcmp(cmd.path, "/real.png") == 0);

	printf("[OK] test_json_parse_nested_and_extra passed\n");
}

void
test_json_parse_unicode_path(void)
{
	const char *line =
		"{\"action\":\"add\",\"path\":\"/tmp/"
		"\\u043a\\u0430\\u0440\\u0442\\u0438\\u043d\\u043a\\u0430.png\","
		"\"width\":100,\"height\":100}";
	Command cmd;

	TEST_ASSERT(parse_json_line(line, &cmd) == 1);
	TEST_ASSERT(cmd.action == ACTION_ADD);
	TEST_ASSERT(strcmp(cmd.path, "/tmp/картинка.png") == 0);

	printf("[OK] test_json_parse_unicode_path passed\n");
}

void
test_json_path_exact_limit(void)
{
	char line[LINE_BUF_SIZE];
	Command cmd;

	/* Buffer is full after PATH_FILL_EXACT bytes; the escape is never decoded */
	make_path_line(line, sizeof(line), PATH_FILL_EXACT, "\\u0041");
	TEST_ASSERT(parse_json_line(line, &cmd) == 1);
	TEST_ASSERT(strlen(cmd.path) == PATH_FILL_EXACT);
	TEST_ASSERT(cmd.path[PATH_FILL_EXACT] == '\0');

	printf("[OK] test_json_path_exact_limit passed\n");
}

void
test_json_path_overflow_keeps_prefix(void)
{
	char line[LINE_BUF_SIZE];
	Command cmd;

	/* One byte of room left: the escaped 'A' must land at the last slot */
	make_path_line(line, sizeof(line), PATH_FILL_OVERFLOW, "\\u0041");
	TEST_ASSERT(parse_json_line(line, &cmd) == 1);
	TEST_ASSERT(strlen(cmd.path) == PATH_FILL_OVERFLOW + 1);
	TEST_ASSERT(cmd.path[PATH_FILL_OVERFLOW] == 'A');
	TEST_ASSERT(cmd.path[PATH_FILL_OVERFLOW + 1] == '\0');

	printf("[OK] test_json_path_overflow_keeps_prefix passed\n");
}

void
test_json_int_overflow_rejected(void)
{
	const char *line = "{\"action\":\"add\",\"path\":\"/tmp/a.png\","
			   "\"x\":999999999999}";
	Command cmd;

	TEST_ASSERT(parse_json_line(line, &cmd) == 1);
	TEST_ASSERT(cmd.x == 0);

	printf("[OK] test_json_int_overflow_rejected passed\n");
}

void
test_json_bad_hex_escape_rejected(void)
{
	/* jsmn validates hex digits after \u, so the whole line is refused */
	const char *line = "{\"action\":\"add\",\"path\":\"/tmp/\\u12ZZ.png\"}";
	Command cmd;

	TEST_ASSERT(parse_json_line(line, &cmd) == 0);

	printf("[OK] test_json_bad_hex_escape_rejected passed\n");
}

void
test_json_empty_input(void)
{
	Command cmd;

	TEST_ASSERT(parse_json_line(NULL, &cmd) == 0);
	TEST_ASSERT(parse_json_line("", &cmd) == 0);
	TEST_ASSERT(parse_json_line("   ", &cmd) == 0);

	printf("[OK] test_json_empty_input passed\n");
}

void
test_hash_config(void)
{
	CacheMeta meta1 = { .mtime = 12345678, .width = 100, .height = 200 };
	CacheMeta meta2 = { .mtime = 12345678, .width = 100, .height = 200 };
	CacheMeta meta3 = { .mtime = 12345678, .width = 101, .height = 200 };

	unsigned long h1 = hash_config("/tmp/test.png", &meta1);
	unsigned long h2 = hash_config("/tmp/test.png", &meta2);
	unsigned long h3 = hash_config("/tmp/test.png", &meta3);

	TEST_ASSERT(h1 == h2);
	TEST_ASSERT(h1 != h3);

	printf("[OK] test_hash_config passed\n");
}

void
test_parse_fallback_dimensions(void)
{
	const char *line = "{\"action\":\"add\",\"path\":\"/tmp/test.png\","
			   "\"max_width\":150,\"max_height\":250}";
	Command cmd;

	TEST_ASSERT(parse_json_line(line, &cmd) == 1);
	TEST_ASSERT(cmd.width == 150);
	TEST_ASSERT(cmd.height == 250);

	printf("[OK] test_parse_fallback_dimensions passed\n");
}

int
main(void)
{
	printf("=== Running Unit Tests ===\n");
	test_json_parse_add();
	test_json_parse_remove();
	test_json_parse_nested_and_extra();
	test_json_parse_unicode_path();
	test_json_path_exact_limit();
	test_json_path_overflow_keeps_prefix();
	test_json_int_overflow_rejected();
	test_json_bad_hex_escape_rejected();
	test_json_empty_input();
	test_hash_config();
	test_parse_fallback_dimensions();
	printf("All unit tests passed successfully!\n");
	return 0;
}
