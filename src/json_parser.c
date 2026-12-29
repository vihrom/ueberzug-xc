#include "json_parser.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JSMN_STATIC
#include "jsmn.h"

typedef enum {
	JSON_MAX_TOKENS = 128,
	JSON_ACTION_BUF_SIZE = 32,
	JSON_KEY_BUF_SIZE = 64,
	JSON_NUMBER_BUF_SIZE = 32,
	JSON_UNICODE_ESCAPE_LEN = 6,
	JSON_HEX_DIGITS = 4,
	STRING_BASE_DECIMAL = 10,
	HEX_LETTER_OFFSET = 10,
	UTF8_ASCII_MAX = 0x80,
	UTF8_2BYTE_MAX = 0x800,
	UTF8_3BYTE_MAX = 0x10000,
	UTF8_PAYLOAD_MASK = 0x3F,
	UTF8_CONT_TAG = 0x80,
	UTF8_2BYTE_TAG = 0xC0,
	UTF8_3BYTE_TAG = 0xE0,
	UTF8_4BYTE_TAG = 0xF0,
	UTF8_SHIFT_1 = 6,
	UTF8_SHIFT_2 = 12,
	UTF8_SHIFT_3 = 18,
	UTF16_HIGH_MIN = 0xD800,
	UTF16_HIGH_MAX = 0xDBFF,
	UTF16_LOW_MIN = 0xDC00,
	UTF16_LOW_MAX = 0xDFFF,
	UTF16_SUPPLEMENTARY_BASE = 0x10000,
	UTF16_HIGH_SHIFT = 10
} JsonParserConfig;

static int
json_skip_token(const jsmntok_t *tokens, int count, int index)
{
	if (index >= count)
		return count;

	int next = index + 1;
	if (tokens[index].type == JSMN_OBJECT) {
		for (int child = 0; child < tokens[index].size; child++) {
			next = json_skip_token(tokens, count, next);
			next = json_skip_token(tokens, count, next);
		}
	} else if (tokens[index].type == JSMN_ARRAY) {
		for (int child = 0; child < tokens[index].size; child++) {
			next = json_skip_token(tokens, count, next);
		}
	}
	return next;
}

static char
decode_simple_escape(char character)
{
	switch (character) {
	case '"':
		return '"';
	case '\\':
		return '\\';
	case '/':
		return '/';
	case 'b':
		return '\b';
	case 'f':
		return '\f';
	case 'n':
		return '\n';
	case 'r':
		return '\r';
	case 't':
		return '\t';
	default:
		return character;
	}
}

static int
parse_hex4(const char *src, unsigned int *out)
{
	unsigned int value = 0;
	for (int idx = 0; idx < JSON_HEX_DIGITS; idx++) {
		unsigned char character = (unsigned char)src[idx];
		if (!isxdigit(character))
			return 0;
		unsigned int digit =
			isdigit(character) ?
				(unsigned int)(character - '0') :
				(unsigned int)(tolower(character) - 'a' +
					       HEX_LETTER_OFFSET);
		value = (value << 4) | digit;
	}
	*out = value;
	return 1;
}

static size_t
encode_utf8(unsigned int codepoint, char *dest, size_t dest_idx,
	    size_t dest_len)
{
	unsigned char out[4];
	size_t len;

	if (codepoint < UTF8_ASCII_MAX) {
		out[0] = (unsigned char)codepoint;
		len = 1;
	} else if (codepoint < UTF8_2BYTE_MAX) {
		out[0] = (unsigned char)(UTF8_2BYTE_TAG |
					 (codepoint >> UTF8_SHIFT_1));
		out[1] = (unsigned char)(UTF8_CONT_TAG |
					 (codepoint & UTF8_PAYLOAD_MASK));
		len = 2;
	} else if (codepoint < UTF8_3BYTE_MAX) {
		out[0] = (unsigned char)(UTF8_3BYTE_TAG |
					 (codepoint >> UTF8_SHIFT_2));
		out[1] = (unsigned char)(UTF8_CONT_TAG |
					 ((codepoint >> UTF8_SHIFT_1) &
					  UTF8_PAYLOAD_MASK));
		out[2] = (unsigned char)(UTF8_CONT_TAG |
					 (codepoint & UTF8_PAYLOAD_MASK));
		len = 3;
	} else {
		out[0] = (unsigned char)(UTF8_4BYTE_TAG |
					 (codepoint >> UTF8_SHIFT_3));
		out[1] = (unsigned char)(UTF8_CONT_TAG |
					 ((codepoint >> UTF8_SHIFT_2) &
					  UTF8_PAYLOAD_MASK));
		out[2] = (unsigned char)(UTF8_CONT_TAG |
					 ((codepoint >> UTF8_SHIFT_1) &
					  UTF8_PAYLOAD_MASK));
		out[3] = (unsigned char)(UTF8_CONT_TAG |
					 (codepoint & UTF8_PAYLOAD_MASK));
		len = 4;
	}

	if (dest_idx + len >= dest_len)
		return dest_idx;

	memcpy(dest + dest_idx, out, len);
	return dest_idx + len;
}

static const char *
decode_unicode_escape(const char *cur, const char *end, char *dest,
		      size_t *dest_idx, size_t dest_len)
{
	unsigned int codepoint;
	if (cur + JSON_UNICODE_ESCAPE_LEN - 2 >= end)
		return end;
	if (!parse_hex4(cur + 1, &codepoint))
		return cur + 4;
	cur += 4;

	/* Surrogate pair: only consume the second escape if it is a low surrogate */
	if (codepoint >= UTF16_HIGH_MIN && codepoint <= UTF16_HIGH_MAX &&
	    cur + JSON_UNICODE_ESCAPE_LEN < end && cur[1] == '\\' &&
	    cur[2] == 'u') {
		unsigned int low;
		if (parse_hex4(cur + 3, &low) && low >= UTF16_LOW_MIN &&
		    low <= UTF16_LOW_MAX) {
			codepoint = UTF16_SUPPLEMENTARY_BASE +
				    ((codepoint - UTF16_HIGH_MIN)
				     << UTF16_HIGH_SHIFT) +
				    (low - UTF16_LOW_MIN);
			cur += JSON_UNICODE_ESCAPE_LEN;
		}
	}

	*dest_idx = encode_utf8(codepoint, dest, *dest_idx, dest_len);
	return cur;
}

static void
decode_json_string(const char *json, const jsmntok_t *tok, char *dest,
		   size_t dest_len)
{
	if (tok->type != JSMN_STRING || dest_len == 0) {
		if (dest_len > 0)
			dest[0] = '\0';
		return;
	}

	const char *cur = json + tok->start;
	const char *end = json + tok->end;
	size_t dest_idx = 0;

	while (cur < end && dest_idx < dest_len - 1) {
		if (*cur == '\\' && cur + 1 < end) {
			cur++;
			if (*cur == 'u') {
				cur = decode_unicode_escape(
					cur, end, dest, &dest_idx, dest_len);
			} else {
				dest[dest_idx++] = decode_simple_escape(*cur);
			}
		} else {
			dest[dest_idx++] = *cur;
		}
		cur++;
	}
	dest[dest_idx] = '\0';
}

static int
token_to_int(const char *json, const jsmntok_t *tok, int *val_out)
{
	if (tok->type != JSMN_PRIMITIVE && tok->type != JSMN_STRING)
		return 0;

	char temp[JSON_NUMBER_BUF_SIZE] = { 0 };
	int len = tok->end - tok->start;
	if (len <= 0 || len >= (int)sizeof(temp))
		return 0;

	memcpy(temp, json + tok->start, (size_t)len);
	temp[len] = '\0';

	char *endptr = NULL;
	errno = 0;
	long val = strtol(temp, &endptr, STRING_BASE_DECIMAL);
	if (endptr == temp || *endptr != '\0' || errno == ERANGE ||
	    val < INT_MIN || val > INT_MAX)
		return 0;

	*val_out = (int)val;
	return 1;
}

static void
parse_field_value(const char *json, const jsmntok_t *val_tok, const char *key,
		  Command *cmd, char *action_buf)
{
	if (strcmp(key, "action") == 0) {
		decode_json_string(json, val_tok, action_buf,
				   JSON_ACTION_BUF_SIZE);
	} else if (strcmp(key, "path") == 0) {
		decode_json_string(json, val_tok, cmd->path, sizeof(cmd->path));
	} else if (strcmp(key, "x") == 0 || strcmp(key, "max_x") == 0 ||
		   strcmp(key, "dx") == 0) {
		token_to_int(json, val_tok, &cmd->x);
	} else if (strcmp(key, "y") == 0 || strcmp(key, "max_y") == 0 ||
		   strcmp(key, "dy") == 0) {
		token_to_int(json, val_tok, &cmd->y);
	} else if (strcmp(key, "width") == 0 || strcmp(key, "max_width") == 0 ||
		   strcmp(key, "dw") == 0) {
		token_to_int(json, val_tok, &cmd->width);
	} else if (strcmp(key, "height") == 0 ||
		   strcmp(key, "max_height") == 0 || strcmp(key, "dh") == 0) {
		token_to_int(json, val_tok, &cmd->height);
	}
}

int
parse_json_line(const char *line, Command *cmd)
{
	jsmn_parser parser;
	jsmntok_t tokens[JSON_MAX_TOKENS] = { 0 };
	char action[JSON_ACTION_BUF_SIZE] = { 0 };

	if (!line || !cmd)
		return 0;

	memset(cmd, 0, sizeof(Command));
	cmd->action = ACTION_UNKNOWN;

	jsmn_init(&parser);
	int token_count = jsmn_parse(&parser, line, strlen(line), tokens,
				     sizeof(tokens) / sizeof(tokens[0]));
	if (token_count < 1 || tokens[0].type != JSMN_OBJECT)
		return 0;

	int pos = 1;
	for (int field = 0; field < tokens[0].size && pos + 1 < token_count;
	     field++) {
		const jsmntok_t *key_tok = &tokens[pos];
		const jsmntok_t *val_tok = &tokens[pos + 1];

		if (key_tok->type == JSMN_STRING) {
			char key_str[JSON_KEY_BUF_SIZE] = { 0 };
			int key_len = key_tok->end - key_tok->start;
			if (key_len > 0 && key_len < (int)sizeof(key_str)) {
				memcpy(key_str, line + key_tok->start,
				       (size_t)key_len);
				key_str[key_len] = '\0';
				parse_field_value(line, val_tok, key_str, cmd,
						  action);
			}
		}

		pos = json_skip_token(tokens, token_count, pos);
		pos = json_skip_token(tokens, token_count, pos);
	}

	if (strcmp(action, "add") == 0) {
		cmd->action = ACTION_ADD;
		if (cmd->path[0] == '\0')
			return 0;
	} else if (strcmp(action, "remove") == 0) {
		cmd->action = ACTION_REMOVE;
		return 1;
	} else {
		return 0;
	}

	return 1;
}

void
free_command(Command *cmd)
{
	(void)cmd;
}
