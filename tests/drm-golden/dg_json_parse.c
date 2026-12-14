/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_json_parse.c - parse a fixture back into the value tree and compare two
 * trees by JSON path, for drm-golden(8) compare (Track #2381).
 */

#include "dg_json.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

struct parser {
	const char	*p;
	const char	*end;
	char		*err;
	size_t		errlen;
};

static void
set_error(struct parser *ps, const char *what)
{
	if (ps->err != NULL && ps->errlen > 0 && ps->err[0] == '\0')
		snprintf(ps->err, ps->errlen, "%s", what);
}

static int
has_error(const struct parser *ps)
{
	return (ps->err != NULL && ps->err[0] != '\0');
}

static void
skip_ws(struct parser *ps)
{
	while (ps->p < ps->end && isspace((unsigned char)*ps->p))
		ps->p++;
}

static int
hex_digit(int c)
{
	if (c >= '0' && c <= '9')
		return (c - '0');
	if (c >= 'a' && c <= 'f')
		return (c - 'a' + 10);
	if (c >= 'A' && c <= 'F')
		return (c - 'A' + 10);
	return (-1);
}

/* A growing text buffer for one string being decoded. */
struct sbuf {
	char	*b;
	size_t	len;
	size_t	cap;
};

static int
sb_put(struct parser *ps, struct sbuf *sb, int c)
{
	char *grown;

	if (sb->len + 1 >= sb->cap) {
		sb->cap *= 2;
		grown = realloc(sb->b, sb->cap);
		if (grown == NULL) {
			set_error(ps, "out of memory");
			return (-1);
		}
		sb->b = grown;
	}
	sb->b[sb->len++] = (char)c;
	return (0);
}

/* Encode the code point CP (the documents are ASCII; the rest is UTF-8). */
static int
sb_put_codepoint(struct parser *ps, struct sbuf *sb, unsigned cp)
{
	if (cp < 0x80)
		return (sb_put(ps, sb, (int)cp));
	if (cp < 0x800)
		return (sb_put(ps, sb, (int)(0xc0 | (cp >> 6))) |
		    sb_put(ps, sb, (int)(0x80 | (cp & 0x3f))));
	return (sb_put(ps, sb, (int)(0xe0 | (cp >> 12))) |
	    sb_put(ps, sb, (int)(0x80 | ((cp >> 6) & 0x3f))) |
	    sb_put(ps, sb, (int)(0x80 | (cp & 0x3f))));
}

static int
parse_unicode_escape(struct parser *ps, unsigned *cp)
{
	int digit[4], i;

	if (ps->end - ps->p < 4) {
		set_error(ps, "short \\u escape");
		return (-1);
	}
	*cp = 0;
	for (i = 0; i < 4; i++) {
		digit[i] = hex_digit((unsigned char)ps->p[i]);
		if (digit[i] < 0) {
			set_error(ps, "bad \\u escape");
			return (-1);
		}
		*cp = (*cp << 4) | (unsigned)digit[i];
	}
	ps->p += 4;
	return (0);
}

/* One escape, after the backslash: the plain ones, or \u. */
static int
parse_escape(struct parser *ps, struct sbuf *sb)
{
	static const char from[] = "\"\\/bfnrt";
	static const char to[] = "\"\\/\b\f\n\r\t";
	const char *hit;
	unsigned cp;
	int c;

	if (ps->p >= ps->end) {
		set_error(ps, "unfinished escape");
		return (-1);
	}
	c = (unsigned char)*ps->p++;
	if (c == 'u') {
		if (parse_unicode_escape(ps, &cp) != 0)
			return (-1);
		return (sb_put_codepoint(ps, sb, cp));
	}
	hit = c != '\0' ? strchr(from, c) : NULL;
	if (hit == NULL) {
		set_error(ps, "unknown escape");
		return (-1);
	}
	return (sb_put(ps, sb, to[hit - from]));
}

static char *
parse_string_raw(struct parser *ps)
{
	struct sbuf sb = { NULL, 0, 16 };
	int c, rc;

	if (ps->p >= ps->end || *ps->p != '"') {
		set_error(ps, "expected a string");
		return (NULL);
	}
	ps->p++;
	sb.b = malloc(sb.cap);
	if (sb.b == NULL) {
		set_error(ps, "out of memory");
		return (NULL);
	}
	while (ps->p < ps->end) {
		c = (unsigned char)*ps->p++;
		if (c == '"') {
			sb.b[sb.len] = '\0';
			return (sb.b);
		}
		if (c < 0x20) {
			set_error(ps, "control character in a string");
			break;
		}
		rc = c == '\\' ? parse_escape(ps, &sb) : sb_put(ps, &sb, c);
		if (rc != 0)
			break;
	}
	if (ps->p >= ps->end && !has_error(ps))
		set_error(ps, "unterminated string");
	free(sb.b);
	return (NULL);
}

static struct djv *parse_value(struct parser *ps, int depth);

/* Step over a run of digits. */
static void
skip_digits(struct parser *ps)
{
	while (ps->p < ps->end && isdigit((unsigned char)*ps->p))
		ps->p++;
}

/* Step over a number's text; sets *REAL when it has a fraction or exponent. */
static int
scan_number(struct parser *ps, int *real)
{
	*real = 0;
	if (*ps->p == '-')
		ps->p++;
	if (ps->p >= ps->end || !isdigit((unsigned char)*ps->p)) {
		set_error(ps, "expected a number");
		return (-1);
	}
	skip_digits(ps);
	if (ps->p < ps->end && *ps->p == '.') {
		*real = 1;
		ps->p++;
		skip_digits(ps);
	}
	if (ps->p < ps->end && (*ps->p == 'e' || *ps->p == 'E')) {
		*real = 1;
		ps->p++;
		if (ps->p < ps->end && (*ps->p == '+' || *ps->p == '-'))
			ps->p++;
		skip_digits(ps);
	}
	return (0);
}

static struct djv *
integer_value(struct parser *ps, const char *text)
{
	char *endp;
	int64_t i;
	uint64_t u;

	errno = 0;
	if (text[0] == '-') {
		i = strtoll(text, &endp, 10);
		if (errno == 0 && *endp == '\0')
			return (djv_int(i));
	} else {
		u = strtoull(text, &endp, 10);
		if (errno == 0 && *endp == '\0')
			return (u > (uint64_t)INT64_MAX ? djv_uint(u) :
			    djv_int((int64_t)u));
	}
	set_error(ps, "bad integer");
	return (NULL);
}

static struct djv *
parse_number(struct parser *ps)
{
	const char *start = ps->p;
	int real;
	char *text;
	struct djv *v;

	if (scan_number(ps, &real) != 0)
		return (NULL);
	text = strndup(start, (size_t)(ps->p - start));
	if (text == NULL) {
		set_error(ps, "out of memory");
		return (NULL);
	}
	v = real ? djv_real(strtod(text, NULL)) : integer_value(ps, text);
	free(text);
	return (v);
}

/*
 * After a member of an array or object: 1 for a comma (go on), 0 for the
 * closing character CLOSE, -1 for anything else (the error is set).
 */
static int
next_separator(struct parser *ps, char close, const char *what,
    const char *expected)
{
	skip_ws(ps);
	if (ps->p >= ps->end) {
		set_error(ps, what);
		return (-1);
	}
	if (*ps->p == ',') {
		ps->p++;
		return (1);
	}
	if (*ps->p == close) {
		ps->p++;
		return (0);
	}
	set_error(ps, expected);
	return (-1);
}

static struct djv *
parse_array(struct parser *ps, int depth)
{
	struct djv *arr = djv_arr();
	struct djv *item;
	int more;

	if (arr == NULL) {
		set_error(ps, "out of memory");
		return (NULL);
	}
	ps->p++;	/* '[' */
	skip_ws(ps);
	if (ps->p < ps->end && *ps->p == ']') {
		ps->p++;
		return (arr);
	}
	do {
		item = parse_value(ps, depth + 1);
		if (item == NULL)
			break;
		djv_push(arr, item);
		more = next_separator(ps, ']', "unterminated array",
		    "expected ',' or ']'");
		if (more == 0)
			return (arr);
	} while (more > 0);
	djv_free(arr);
	return (NULL);
}

/* One "key": value member into OBJ; 0, or -1 with the error set. */
static int
parse_member(struct parser *ps, struct djv *obj, int depth)
{
	char *key;
	struct djv *value;

	skip_ws(ps);
	key = parse_string_raw(ps);
	if (key == NULL)
		return (-1);
	skip_ws(ps);
	if (ps->p >= ps->end || *ps->p != ':') {
		set_error(ps, "expected ':'");
		free(key);
		return (-1);
	}
	ps->p++;
	value = parse_value(ps, depth + 1);
	if (value == NULL) {
		free(key);
		return (-1);
	}
	djv_put(obj, key, value);
	free(key);
	return (0);
}

static struct djv *
parse_object(struct parser *ps, int depth)
{
	struct djv *obj = djv_obj();
	int more;

	if (obj == NULL) {
		set_error(ps, "out of memory");
		return (NULL);
	}
	ps->p++;	/* '{' */
	skip_ws(ps);
	if (ps->p < ps->end && *ps->p == '}') {
		ps->p++;
		return (obj);
	}
	do {
		if (parse_member(ps, obj, depth) != 0)
			break;
		more = next_separator(ps, '}', "unterminated object",
		    "expected ',' or '}'");
		if (more == 0)
			return (obj);
	} while (more > 0);
	djv_free(obj);
	return (NULL);
}

static struct djv *
parse_value(struct parser *ps, int depth)
{
	struct djv *v;

	if (depth > 256) {
		set_error(ps, "nesting too deep");
		return (NULL);
	}
	skip_ws(ps);
	if (ps->p >= ps->end) {
		set_error(ps, "expected a value");
		return (NULL);
	}
	switch (*ps->p) {
	case '{':
		return (parse_object(ps, depth));
	case '[':
		return (parse_array(ps, depth));
	case '"': {
		char *s = parse_string_raw(ps);

		if (s == NULL)
			return (NULL);
		v = djv_str(s);
		free(s);
		return (v);
	}
	case 't':
		if (ps->end - ps->p >= 4 && memcmp(ps->p, "true", 4) == 0) {
			ps->p += 4;
			return (djv_bool(1));
		}
		break;
	case 'f':
		if (ps->end - ps->p >= 5 && memcmp(ps->p, "false", 5) == 0) {
			ps->p += 5;
			return (djv_bool(0));
		}
		break;
	case 'n':
		if (ps->end - ps->p >= 4 && memcmp(ps->p, "null", 4) == 0) {
			ps->p += 4;
			return (djv_null());
		}
		break;
	default:
		if (*ps->p == '-' || isdigit((unsigned char)*ps->p))
			return (parse_number(ps));
		break;
	}
	set_error(ps, "expected a value");
	return (NULL);
}

long
djv_parse_file(FILE *in, struct djv ***values, char *err, size_t errlen)
{
	struct parser ps;
	struct djv **list = NULL;
	size_t n = 0, cap = 0;
	char *buf = NULL;
	size_t len = 0, bcap = 0, got;

	*values = NULL;
	if (err != NULL && errlen > 0)
		err[0] = '\0';
	for (;;) {
		if (len == bcap) {
			char *grown;

			bcap = bcap == 0 ? 65536 : bcap * 2;
			grown = realloc(buf, bcap);
			if (grown == NULL) {
				if (err != NULL)
					snprintf(err, errlen, "out of memory");
				free(buf);
				return (-1);
			}
			buf = grown;
		}
		got = fread(buf + len, 1, bcap - len, in);
		len += got;
		if (len > DJV_INPUT_LIMIT) {
			if (err != NULL)
				snprintf(err, errlen, "too large (over %u MiB): is it a "
				    "recording?", (unsigned)(DJV_INPUT_LIMIT >> 20));
			free(buf);
			return (-1);
		}
		if (got == 0)
			break;
	}
	if (ferror(in)) {
		if (err != NULL)
			snprintf(err, errlen, "read error");
		free(buf);
		return (-1);
	}
	ps.p = buf;
	ps.end = buf + len;
	ps.err = err;
	ps.errlen = errlen;
	for (;;) {
		struct djv *value;

		skip_ws(&ps);
		if (ps.p >= ps.end)
			break;
		value = parse_value(&ps, 0);
		if (value == NULL) {
			djv_free_list(list, n);
			free(buf);
			return (-1);
		}
		if (n == cap) {
			struct djv **grown;

			cap = cap == 0 ? 16 : cap * 2;
			grown = realloc(list, cap * sizeof(*grown));
			if (grown == NULL) {
				djv_free(value);
				djv_free_list(list, n);
				free(buf);
				if (err != NULL)
					snprintf(err, errlen, "out of memory");
				return (-1);
			}
			list = grown;
		}
		list[n++] = value;
	}
	free(buf);
	*values = list;
	return ((long)n);
}

void
djv_free_list(struct djv **values, size_t n)
{
	size_t i;

	if (values == NULL)
		return;
	for (i = 0; i < n; i++)
		djv_free(values[i]);
	free(values);
}

