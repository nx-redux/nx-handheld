// Desktop build: system()/popen()/execvp() wrappers (see nx_desktop.h, desktop_shell.h).
//
// nextui's and the tools' shell commands are written for the device (killall, date -s +
// hwclock, gametimectl.elf, musicplayerctl.elf, the suspend binary, ...). None of them
// may run on the Mac. Two kinds of command do run:
//
// - File operations (ALLOW_FILEOP): every segment a plain mkdir/rm/cp/mv/touch/ln on
//   paths under /tmp/. Only without NXDESKTOP_ROOT: the app always sets it, and /bin/sh
//   is SIP-protected, so DYLD_INSERT_LIBRARIES is stripped from it and the command would
//   act on the real /tmp (another instance's state, the shared SDCARD link) instead of
//   this instance's redirected one.
// - Network fetches (ALLOW_NET), in both modes: exactly one curl or wget command (or
//   wget_fetch.c's background download job, below). It is not run as written: it is
//   rebuilt as /usr/bin/curl (wget's flags translated) from the parsed words, every
//   argument single-quoted, PATH pinned, and every file path (-o/-O, -D, --cacert/
//   --ca-certificate, output redirects) rewritten through the path mapper (nxdp_map)
//   into the instance dir, since curl (a SIP binary too) does not get the path dylib
//   either. A path that would not land inside the instance dir (or, without a root,
//   under /tmp/) makes the command a skip. Options that read local files, upload,
//   execute or widen the protocols are not in the allowlist and make it a skip.
//
// Everything else is logged ("[desktop] skipped: <cmd>") and reported as a success.
// This file is not force-included with nx_desktop.h, so the libc calls below are the
// real ones.
//
// The classifier is a small, deliberately strict shell lexer: anything it does not
// fully understand (expansions, globs, escapes other than '\'', subshells, input
// redirects, unknown flags, relative paths) makes the whole command a skip.
//
// Audit of the network commands in the tool sources (desktop handling in []):
//   common/http.c (RetroAchievements, ScreenScraper API, nextui's RA):
//     curl -s <-k | --cacert '<bundle>'> -L --connect-timeout N -m N -A '<ua>'
//       [-H '<ct>' -d '<data>'] -w '\n%{http_code}' '<url>' 2>/dev/null   (popen, "r")
//     [as is; --cacert mapped, dropped when the mapped bundle does not exist]
//   scraper/scraper_api.c media download:
//     curl -s --fail <tls> -L -o '<dest>' --connect-timeout 10 --max-time 30 '<url>'
//     [as is, -o mapped]
//   common/stream_probe.c (music/media players):
//     curl -s -k -L -m 6 -o /dev/null -w '%{http_code}' -r 0-0 -- '<url>' 2>/dev/null
//     [as is]
//   common/wget_fetch.c (settings updater, Xtras, music/podcasts), wget = the vendored
//   <SDCARD>/.system/shared/bin/wget, <tls> = --no-check-certificate or
//   --check-certificate=on --ca-certificate='<bundle>':
//     wget <tls> -q -T 15 -t 2 -O '<tmp>' '<url>' 2>/dev/null                 (system)
//     wget <tls> -S --max-redirect=0 -T 15 -t 2 -O /dev/null '<url>' 2>'<tmp>' (system;
//       the caller parses the last "Location:" of the -S dump)
//     (wget <tls> -S -T 30 -t 2 -O '<file>' '<url>' 2>'<file>.headers' & echo $!
//       >'<file>.pid'; wait $!; touch '<file>.done') &       (system; the caller polls
//       the file size, the last "Content-Length:" of .headers, kills the pid on cancel)
//     [translated: see wgetArgs; the job form is rebuilt with the same shape]
//   cheatdb/cheatdb_data.c (not a desktop tool): wget -S --spider ... 2>&1 | sed | head
//     | tr  [skipped: a pipeline]
#include "desktop_shell.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <stdarg.h>

extern char** environ;
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

// The path dylib's pure mapper (nxdp_map), compiled into this file under names of its
// own so nextui's binary never defines the dylib's symbols.
#define NXDP_MAP_ONLY
#define nxdp_map desktop_shell_nxdp_map
#define nxdp_unmap desktop_shell_nxdp_unmap
#include "nxdesktop_paths.c"
#undef nxdp_map
#undef nxdp_unmap

#define MAX_WORDS 48
#define MAX_WORD 4096
#define MAX_REDIRS 4

// One output redirection: [fd]>path, [fd]>>path or [fd]>&dup
typedef struct {
	int fd;
	int dup; // >= 0: a [fd]>&dup; -1: to path
	bool append;
	char path[MAX_WORD];
} Redir;

typedef struct {
	char words[MAX_WORDS][MAX_WORD];
	int count;
	Redir redirs[MAX_REDIRS];
	int nredirs;
} Segment;

// what ends a segment
enum { SEP_END = 0,
	   SEP_SEMI = ';',
	   SEP_BG = '&',
	   SEP_AND = 'A',
	   SEP_OR = 'O',
	   SEP_PIPE = '|' };

// called for every segment; false stops the lexer (the command is a skip)
typedef bool (*SegmentFn)(void* ctx, const Segment* s, int sep);

// "/<name>[/<name>...][/]": every component is a real name, never empty ("//"), "."
// or "..", so the path is what it says. A single trailing '/' is the only empty
// component allowed. c is the first component (after the leading "/").
static bool cleanComponents(const char* c) {
	if (*c == '\0' || *c == '/')
		return false;
	for (;;) {
		const char* e = strchr(c, '/');
		size_t n = e ? (size_t)(e - c) : strlen(c);
		if (n == 0)
			return e == NULL; // empty: only as the end, after a trailing '/'
		if ((n == 1 && c[0] == '.') || (n == 2 && c[0] == '.' && c[1] == '.'))
			return false;
		if (!e)
			return true;
		c = e + 1;
	}
}

// "/tmp/<name>[/<name>...][/]": can neither normalise to /tmp itself nor leave it
static bool tmpPath(const char* p) {
	return strncmp(p, "/tmp/", 5) == 0 && cleanComponents(p + 5);
}

// any absolute path with clean components
static bool cleanAbs(const char* p) {
	return p[0] == '/' && cleanComponents(p + 1);
}

// per command: the single-letter flags it may take (combinable, eg. -rf)
static const struct {
	const char* name;
	const char* flags;
} allowed_cmds[] = {
	{"mkdir", "p"},
	{"rm", "rf"},
	{"cp", "rRfpa"},
	{"mv", "f"},
	{"touch", ""},
	{"ln", "sfn"},
};

static bool fileOpSegment(void* ctx, const Segment* s, int sep) {
	(void)ctx;
	(void)sep;
	if (s->count < 2)
		return false;
	for (int i = 0; i < s->nredirs; i++)
		if (s->redirs[i].dup < 0 && strcmp(s->redirs[i].path, "/dev/null") != 0)
			return false;
	const char* flags = NULL;
	for (size_t i = 0; i < sizeof(allowed_cmds) / sizeof(allowed_cmds[0]); i++) {
		if (strcmp(s->words[0], allowed_cmds[i].name) == 0) {
			flags = allowed_cmds[i].flags;
			break;
		}
	}
	if (!flags)
		return false;
	int paths = 0;
	for (int i = 1; i < s->count; i++) {
		const char* w = s->words[i];
		if (w[0] == '-') {
			if (w[1] == '\0')
				return false;
			for (const char* f = w + 1; *f; f++)
				if (!strchr(flags, *f))
					return false; // includes "--", "--long" and unknown letters
		} else if (tmpPath(w)) {
			paths++;
		} else {
			return false;
		}
	}
	return paths > 0;
}

// Lexer state for one command.
typedef struct {
	const char* p;
	Segment seg;
	char word[MAX_WORD];
	int len;
	bool in_word;	  // a word has started (possibly an empty quoted one)
	bool quoted;	  // some of the current word was quoted
	int redir_target; // index into seg.redirs waiting for its path word, or -1
	SegmentFn fn;
	void* ctx;
} Lexer;

static bool addChar(Lexer* l, char c) {
	if (l->len >= MAX_WORD - 1)
		return false;
	l->word[l->len++] = c;
	l->in_word = true;
	return true;
}

static bool endWord(Lexer* l) {
	if (!l->in_word)
		return true;
	l->word[l->len] = '\0';
	if (l->redir_target >= 0) {
		memcpy(l->seg.redirs[l->redir_target].path, l->word, l->len + 1);
		l->redir_target = -1;
	} else {
		if (l->seg.count >= MAX_WORDS)
			return false;
		memcpy(l->seg.words[l->seg.count++], l->word, l->len + 1);
	}
	l->len = 0;
	l->in_word = false;
	l->quoted = false;
	return true;
}

static bool endSegment(Lexer* l, int sep) {
	if (!endWord(l) || l->redir_target >= 0) // a '>' with no path after it
		return false;
	if (!l->fn(l->ctx, &l->seg, sep))
		return false;
	l->seg.count = 0;
	l->seg.nredirs = 0;
	return true;
}

// at '>': "[12]>path", "[12]>>path", "[12]>&[12]"; the fd digit, if any, is the
// current unquoted word. A path is the next word (endWord files it).
static bool redirect(Lexer* l) {
	if (l->redir_target >= 0)
		return false; // "> >x" / ">x>y": not understood
	int fd = 1;
	if (l->in_word) {
		if (l->quoted || l->len != 1 || (l->word[0] != '1' && l->word[0] != '2'))
			return false; // "foo>x" or a quoted fd: not understood
		fd = l->word[0] - '0';
		l->len = 0;
		l->in_word = false;
	}
	if (l->seg.nredirs >= MAX_REDIRS)
		return false;
	Redir* r = &l->seg.redirs[l->seg.nredirs];
	r->fd = fd;
	r->dup = -1;
	r->append = false;
	r->path[0] = '\0';
	l->p++;
	if (*l->p == '>') {
		r->append = true;
		l->p++;
	}
	if (*l->p == '&') {
		l->p++;
		if (r->append || (*l->p != '1' && *l->p != '2'))
			return false;
		r->dup = *l->p - '0';
		l->p++;
		// the redirect must end here
		if (!(*l->p == '\0' || *l->p == ' ' || *l->p == '\t' || *l->p == ';' || *l->p == '&' ||
			  *l->p == '|'))
			return false;
	} else {
		while (*l->p == ' ' || *l->p == '\t')
			l->p++;
		l->redir_target = l->seg.nredirs;
	}
	l->seg.nredirs++;
	return true;
}

// Splits cmd into segments and hands each to fn; true when every segment was accepted.
static bool lex(const char* cmd, SegmentFn fn, void* ctx) {
	if (!cmd)
		return false;
	Lexer* l = calloc(1, sizeof(Lexer));
	if (!l)
		return false;
	l->p = cmd;
	l->redir_target = -1;
	l->fn = fn;
	l->ctx = ctx;
	bool ok = false;
	bool background = false; // the command ended with a lone '&'
	for (;;) {
		char c = *l->p;
		if (c == '\0') {
			// a trailing '&' leaves an empty last segment, which is fine
			if (background && !l->in_word && l->seg.count == 0 && l->seg.nredirs == 0)
				ok = true;
			else
				ok = endSegment(l, SEP_END);
			break;
		}
		background = false;
		if (c == ' ' || c == '\t') {
			if (!endWord(l))
				break;
			l->p++;
		} else if (c == '\'') {
			const char* e = strchr(l->p + 1, '\'');
			if (!e)
				break;
			bool fits = true;
			for (const char* q = l->p + 1; q < e && fits; q++)
				fits = addChar(l, *q);
			if (!fits)
				break;
			l->in_word = l->quoted = true;
			l->p = e + 1;
		} else if (c == '\\' && l->p[1] == '\'') {
			// '\'' (shellQuoteAlloc's quote inside a single-quoted word): a literal '
			if (!addChar(l, '\''))
				break;
			l->quoted = true;
			l->p += 2;
		} else if (c == '"') {
			const char* q = l->p + 1;
			bool fits = true;
			while (*q && *q != '"' && fits) {
				if (*q == '$' || *q == '`' || *q == '\\' || *q == '!')
					break;
				fits = addChar(l, *q++);
			}
			if (!fits || *q != '"')
				break;
			l->in_word = l->quoted = true;
			l->p = q + 1;
		} else if (c == ';' || c == '|' || c == '&') {
			char next = l->p[1];
			int sep = c == ';' ? SEP_SEMI : c == '|' ? (next == '|' ? SEP_OR : SEP_PIPE)
													 : (next == '&' ? SEP_AND : SEP_BG);
			if (sep == SEP_BG)
				background = true;
			if (!endSegment(l, sep))
				break;
			l->p += (c != ';' && next == c) ? 2 : 1;
		} else if (c == '>') {
			if (!redirect(l))
				break;
		} else if (strchr("<`$\\*?[]{}()~#!\n\r", c)) {
			break; // input redirects, expansions, globs, escapes, subshells, newlines
		} else {
			if (!addChar(l, c))
				break;
			l->p++;
		}
	}
	free(l);
	return ok;
}

static bool fileOp(const char* cmd) {
	return lex(cmd, fileOpSegment, NULL);
}

/*****************************************************************************
 * Network commands
 *****************************************************************************/

// growing string; on out of memory oom is set and nothing more is added
typedef struct {
	char* s;
	size_t len, cap;
	bool oom;
} Str;

static void addN(Str* b, const char* s, size_t n) {
	if (b->oom)
		return;
	if (b->len + n + 1 > b->cap) {
		size_t cap = b->cap ? b->cap : 256;
		while (cap < b->len + n + 1)
			cap *= 2;
		char* p = realloc(b->s, cap);
		if (!p) {
			b->oom = true;
			return;
		}
		b->s = p;
		b->cap = cap;
	}
	memcpy(b->s + b->len, s, n);
	b->len += n;
	b->s[b->len] = '\0';
}

static void add(Str* b, const char* s) {
	addN(b, s, strlen(s));
}

// s as one single-quoted shell word, a quote in it as '\''
static void addQuoted(Str* b, const char* s) {
	add(b, "'");
	for (const char* q; (q = strchr(s, '\''));) {
		addN(b, s, (size_t)(q - s));
		add(b, "'\\''");
		s = q + 1;
	}
	add(b, s);
	add(b, "'");
}

// one argument: a space and the quoted word
static void addArg(Str* b, const char* s) {
	add(b, " ");
	addQuoted(b, s);
}

// root as nxdp_map canonicalises it ("/private" off a /private/tmp root, trailing '/'
// off); 0 when there is none
static size_t rootLen(const char** root) {
	return (*root && **root) ? rootSpan(root) : 0;
}

// An output path (-o, -D, a redirect target) as curl gets it, into out (PATH_MAX).
// "/dev/null" stays. With a root: the mapped path, or the path itself when it is
// already inside the root; anything else is refused. Without: only /tmp/ paths, as is.
static bool outPath(const char* root, const char* p, char* out) {
	if (strcmp(p, "/dev/null") == 0) {
		snprintf(out, PATH_MAX, "%s", p);
		return true;
	}
	if (!cleanAbs(p) || strlen(p) >= PATH_MAX)
		return false;
	const char* r = root;
	size_t rlen = rootLen(&r);
	if (rlen == 0) {
		if (!tmpPath(p))
			return false;
		snprintf(out, PATH_MAX, "%s", p);
		return true;
	}
	if (desktop_shell_nxdp_map(root, p, out, PATH_MAX))
		return true;
	const char* q = under(p, "/private/tmp", 12) ? p + 8 : p;
	if (under(q, r, rlen)) {
		snprintf(out, PATH_MAX, "%s", p);
		return true;
	}
	return false;
}

// A CA bundle (--cacert / --ca-certificate): 1 = use out, 0 = drop it (curl then
// verifies against the macOS trust store), -1 = not a clean absolute path (refused).
// A device bundle path that does not map, or whose mapped file does not exist on the
// Mac, is dropped.
static int caPath(const char* root, const char* p, char* out) {
	if (!cleanAbs(p) || strlen(p) >= PATH_MAX)
		return -1;
	if (!outPath(root, p, out) || strcmp(out, "/dev/null") == 0)
		return 0;
	return access(out, R_OK) == 0 ? 1 : 0;
}

static bool httpUrl(const char* w) {
	return (strncmp(w, "http://", 7) == 0 && w[7]) || (strncmp(w, "https://", 8) == 0 && w[8]);
}

static bool number(const char* w) {
	if (!*w)
		return false;
	for (const char* c = w; *c; c++)
		if ((*c < '0' || *c > '9') && *c != '.')
			return false;
	return true;
}

// a non-negative integer that fits in an int
static int integer(const char* w) {
	if (!*w || strlen(w) > 6)
		return -1;
	for (const char* c = w; *c; c++)
		if (*c < '0' || *c > '9')
			return -1;
	return atoi(w);
}

static const char* basenameOf(const char* w) {
	const char* s = strrchr(w, '/');
	return s ? s + 1 : w;
}

// the command word: curl or wget, bare or any absolute clean path to one (it is never
// run itself: /usr/bin/curl is)
static int netTool(const char* w) {
	if (strchr(w, '/') && !cleanAbs(w))
		return 0;
	const char* b = basenameOf(w);
	return strcmp(b, "curl") == 0 ? 'c' : strcmp(b, "wget") == 0 ? 'w'
																 : 0;
}

typedef struct {
	const char* root;
	Str opts;				  // the curl options, each " '<word>'"
	char url[MAX_WORD];		  // the one URL
	char first_out[PATH_MAX]; // for the log line
	int segments;
	bool ok;
} Net;


static void noteOut(Net* n, const char* p) {
	if (!n->first_out[0] && strcmp(p, "/dev/null") != 0 && strcmp(p, "-") != 0)
		snprintf(n->first_out, sizeof(n->first_out), "%s", p);
}

static bool setUrl(Net* n, const char* w) {
	if (n->url[0] || !httpUrl(w))
		return false; // one http(s) URL only (no file://, ftp://, ...)
	snprintf(n->url, sizeof(n->url), "%s", w);
	return true;
}

// curl options a caller uses (see the audit); anything else is refused
enum { C_FLAG,
	   C_OUT,
	   C_CA,
	   C_NUM,
	   C_STR,
	   C_NOAT,
	   C_WFMT };
static const struct {
	const char* name;
	int kind;
} curl_opts[] = {
	{"-s", C_FLAG},
	{"--silent", C_FLAG},
	{"-S", C_FLAG},
	{"--show-error", C_FLAG},
	{"-k", C_FLAG},
	{"--insecure", C_FLAG},
	{"-L", C_FLAG},
	{"--location", C_FLAG},
	{"-f", C_FLAG},
	{"--fail", C_FLAG},
	{"-I", C_FLAG},
	{"--head", C_FLAG},
	{"-o", C_OUT},
	{"--output", C_OUT},
	{"-D", C_OUT},
	{"--dump-header", C_OUT},
	{"--cacert", C_CA},
	{"--connect-timeout", C_NUM},
	{"-m", C_NUM},
	{"--max-time", C_NUM},
	{"--retry", C_NUM},
	{"--max-redirs", C_NUM},
	{"-y", C_NUM},
	{"--speed-time", C_NUM},
	{"-Y", C_NUM},
	{"--speed-limit", C_NUM},
	{"-A", C_STR},
	{"--user-agent", C_STR},
	{"-r", C_STR},
	{"--range", C_STR},
	{"-H", C_NOAT},
	{"--header", C_NOAT},
	{"-d", C_NOAT},
	{"--data", C_NOAT},
	{"-w", C_WFMT},
	{"--write-out", C_WFMT},
};
#define CURL_SHORT_FLAGS "sSkLfI" // combinable as one word (-sL)

static bool curlArgs(Net* n, const Segment* s) {
	bool endopts = false;
	char path[PATH_MAX];
	for (int i = 1; i < s->count; i++) {
		const char* w = s->words[i];
		if (endopts || w[0] != '-' || w[1] == '\0') {
			if (!setUrl(n, w))
				return false;
			continue;
		}
		if (strcmp(w, "--") == 0) {
			endopts = true;
			continue;
		}
		int kind = -1;
		for (size_t k = 0; k < sizeof(curl_opts) / sizeof(curl_opts[0]); k++)
			if (strcmp(w, curl_opts[k].name) == 0)
				kind = curl_opts[k].kind;
		if (kind < 0) {
			if (w[1] == '-')
				return false; // an unknown long option
			for (const char* f = w + 1; *f; f++)
				if (!strchr(CURL_SHORT_FLAGS, *f))
					return false; // -K, -T, -F, -O, ... alone or combined
			kind = C_FLAG;
		}
		if (kind == C_FLAG) {
			addArg(&n->opts, w);
			continue;
		}
		if (i + 1 >= s->count)
			return false;
		const char* a = s->words[++i];
		switch (kind) {
		case C_OUT:
			if (strcmp(a, "-") == 0) { // stdout
				addArg(&n->opts, w);
				addArg(&n->opts, a);
				break;
			}
			if (!outPath(n->root, a, path))
				return false;
			addArg(&n->opts, w);
			addArg(&n->opts, path);
			noteOut(n, path);
			break;
		case C_CA: {
			int r = caPath(n->root, a, path);
			if (r < 0)
				return false;
			if (r > 0) {
				addArg(&n->opts, w);
				addArg(&n->opts, path);
			}
			break;
		}
		case C_NUM:
			if (!number(a))
				return false;
			addArg(&n->opts, w);
			addArg(&n->opts, a);
			break;
		case C_NOAT: // -H @file / -d @file read a local file
		case C_WFMT: // -w @file reads one; %output{file} writes one (curl 8.3+)
			if (a[0] == '@' || (kind == C_WFMT && strcasestr(a, "%output")))
				return false;
			// fall through
		case C_STR:
			addArg(&n->opts, w);
			addArg(&n->opts, a);
			break;
		}
	}
	return n->url[0] != '\0';
}

// wget's flags as the callers use them (see the audit), as curl:
//   (always)                  -s -f      (quiet; an HTTP error fails, like wget's exit 8)
//   -q                        (nothing more)
//   --no-check-certificate    -k
//   --check-certificate=on    (curl's default)
//   --ca-certificate=<p>      --cacert <mapped p>, or dropped (macOS trust store)
//   -T N / --timeout=N        --connect-timeout N --speed-limit 1 --speed-time N
//   -t N / --tries=N          --retry N-1 (when N > 1)
//   --header=H / --header H   -H H
//   -S                        -D /dev/stderr  (every response's headers on stderr, like
//                             wget's -S dump: the callers skip leading blanks, match
//                             names case-insensitively and take the last value)
//   --spider                  -I (HEAD), -o /dev/null unless -O is given
//   (follows redirects)       -L; --max-redirect=0: no -L; N > 0: -L --max-redirs N
//   -O <file> / -O -          -o <mapped file> / -o -  (required unless --spider: wget
//                             would otherwise name the file itself, in the cwd)
static bool wgetArgs(Net* n, const Segment* s) {
	char path[PATH_MAX];
	bool spider = false, headers = false, have_out = false;
	int max_redirect = -1; // wget's default: follow
	char out[PATH_MAX] = "";
	addArg(&n->opts, "-s");
	addArg(&n->opts, "-f");
	for (int i = 1; i < s->count; i++) {
		const char* w = s->words[i];
		const char* a = NULL;
		if (w[0] != '-' || w[1] == '\0') {
			if (!setUrl(n, w))
				return false;
		} else if (strcmp(w, "-q") == 0 || strcmp(w, "--quiet") == 0 || strcmp(w, "--check-certificate=on") == 0) {
		} else if (strcmp(w, "-S") == 0 || strcmp(w, "--server-response") == 0) {
			headers = true;
		} else if (strcmp(w, "--spider") == 0) {
			spider = true;
		} else if (strcmp(w, "--no-check-certificate") == 0) {
			addArg(&n->opts, "-k");
		} else if (strncmp(w, "--ca-certificate=", 17) == 0) {
			int r = caPath(n->root, w + 17, path);
			if (r < 0)
				return false;
			if (r > 0) {
				addArg(&n->opts, "--cacert");
				addArg(&n->opts, path);
			}
		} else if (strcmp(w, "-T") == 0 || strncmp(w, "--timeout=", 10) == 0) {
			a = w[1] == 'T' ? (i + 1 < s->count ? s->words[++i] : NULL) : w + 10;
			if (!a || !number(a))
				return false;
			addArg(&n->opts, "--connect-timeout");
			addArg(&n->opts, a);
			addArg(&n->opts, "--speed-limit");
			addArg(&n->opts, "1");
			addArg(&n->opts, "--speed-time");
			addArg(&n->opts, a);
		} else if (strcmp(w, "-t") == 0 || strncmp(w, "--tries=", 8) == 0) {
			a = w[1] == 't' ? (i + 1 < s->count ? s->words[++i] : NULL) : w + 8;
			int tries = a ? integer(a) : -1;
			if (tries < 1) // 0 is wget's "forever"
				return false;
			if (tries > 1) {
				char num[16];
				snprintf(num, sizeof(num), "%d", tries - 1);
				addArg(&n->opts, "--retry");
				addArg(&n->opts, num);
			}
		} else if (strncmp(w, "--max-redirect=", 15) == 0) {
			max_redirect = integer(w + 15);
			if (max_redirect < 0)
				return false;
		} else if (strcmp(w, "--header") == 0 || strncmp(w, "--header=", 9) == 0) {
			a = w[8] == '=' ? w + 9 : (i + 1 < s->count ? s->words[++i] : NULL);
			if (!a || a[0] == '@')
				return false;
			addArg(&n->opts, "-H");
			addArg(&n->opts, a);
		} else if (strcmp(w, "-O") == 0) {
			if (have_out || i + 1 >= s->count)
				return false;
			a = s->words[++i];
			if (strcmp(a, "-") == 0)
				snprintf(out, sizeof(out), "-");
			else if (!outPath(n->root, a, out))
				return false;
			have_out = true;
		} else {
			return false; // -e/--execute, -i, --post-file, -c, -O<glued>, ...
		}
	}
	if (!n->url[0] || (!have_out && !spider))
		return false;
	if (spider)
		addArg(&n->opts, "-I");
	if (headers) {
		addArg(&n->opts, "-D");
		addArg(&n->opts, "/dev/stderr");
	}
	if (max_redirect != 0)
		addArg(&n->opts, "-L");
	if (max_redirect > 0) {
		char num[16];
		snprintf(num, sizeof(num), "%d", max_redirect);
		addArg(&n->opts, "--max-redirs");
		addArg(&n->opts, num);
	}
	addArg(&n->opts, "-o");
	addArg(&n->opts, have_out ? out : "/dev/null");
	noteOut(n, out);
	return true;
}

static void freeNet(Net* n) {
	free(n->opts.s);
	n->opts = (Str){0};
}

// redirects as the rebuilt command writes them: ">/dev/null", "2>&1", "2>'<mapped>'"
static bool addRedirs(Net* n, const Segment* s, Str* out) {
	char path[PATH_MAX];
	for (int i = 0; i < s->nredirs; i++) {
		const Redir* r = &s->redirs[i];
		add(out, r->fd == 2 ? " 2>" : " >");
		if (r->dup >= 0) {
			if (r->dup == r->fd)
				return false;
			add(out, r->dup == 1 ? "&1" : "&2");
			continue;
		}
		if (r->append)
			add(out, ">");
		if (!outPath(n->root, r->path, path))
			return false;
		if (strcmp(path, "/dev/null") == 0) {
			add(out, path);
		} else {
			addQuoted(out, path);
			noteOut(n, path);
		}
	}
	return true;
}

#define CURL_RUN "/usr/bin/curl -q -g --proto =http,https --proto-redir =http,https"

// lex's context for a network command: its one segment, rebuilt into cmd
typedef struct {
	Net net;
	Str cmd; // "/usr/bin/curl ... -- '<url>' <redirs>"
} NetLex;

static bool netSegment(void* ctx, const Segment* s, int sep) {
	NetLex* nl = ctx;
	if (nl->net.segments++ > 0 || sep != SEP_END || s->count < 1)
		return false; // nothing before or after it (no ; && || | &)
	int tool = netTool(s->words[0]);
	if (!tool)
		return false;
	if (!(tool == 'c' ? curlArgs(&nl->net, s) : wgetArgs(&nl->net, s)))
		return false;
	add(&nl->cmd, CURL_RUN);
	add(&nl->cmd, nl->net.opts.s ? nl->net.opts.s : "");
	add(&nl->cmd, " --");
	addArg(&nl->cmd, nl->net.url);
	if (!addRedirs(&nl->net, s, &nl->cmd))
		return false;
	nl->net.ok = !nl->cmd.oom;
	return nl->net.ok;
}

// One curl/wget command as "/usr/bin/curl ..." (malloc'd), or NULL. first_out, if
// given, gets the first output path (PATH_MAX).
static char* netCurl(const char* cmd, const char* root, char* first_out) {
	NetLex* nl = calloc(1, sizeof(NetLex));
	if (!nl)
		return NULL;
	nl->net.root = root;
	char* out = NULL;
	if (lex(cmd, netSegment, nl) && nl->net.ok) {
		out = nl->cmd.s;
		nl->cmd.s = NULL;
		if (first_out)
			snprintf(first_out, PATH_MAX, "%s", nl->net.first_out);
	}
	free(nl->cmd.s);
	freeNet(&nl->net);
	free(nl);
	return out;
}

// One shell word as the job form writes them: '...' parts, '\'' and plain
// [A-Za-z0-9/._+=:,@%-] characters. Advances *p past it; false if there is none.
static bool jobWord(const char** p, char* out, size_t outsz) {
	size_t n = 0;
	const char* c = *p;
	for (;;) {
		if (*c == '\'') {
			const char* e = strchr(c + 1, '\'');
			if (!e)
				return false;
			for (const char* q = c + 1; q < e; q++) {
				if (n + 1 >= outsz)
					return false;
				out[n++] = *q;
			}
			c = e + 1;
		} else if (c[0] == '\\' && c[1] == '\'') {
			if (n + 1 >= outsz)
				return false;
			out[n++] = '\'';
			c += 2;
		} else if (*c && (strchr("/._+=:,@%-", *c) || (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') ||
						  (*c >= '0' && *c <= '9'))) {
			if (n + 1 >= outsz)
				return false;
			out[n++] = *c++;
		} else {
			break;
		}
	}
	if (c == *p)
		return false;
	out[n] = '\0';
	*p = c;
	return true;
}

// What every network command starts with: PATH pinned, and the variables that would
// make curl read or write a host file nobody asked for unset (SSLKEYLOGFILE writes TLS
// secrets; CURL_CA_BUNDLE / SSL_CERT_FILE replace the trust store; CURL_HOME points at
// a .curlrc, which -q already ignores). Proxy variables (http_proxy, HTTPS_PROXY,
// ALL_PROXY, NO_PROXY) are left alone on purpose: a Mac behind a proxy needs them.
#define NET_ENV "export PATH=/bin:/usr/bin; unset SSLKEYLOGFILE CURL_CA_BUNDLE SSL_CERT_FILE CURL_HOME; "

// wget_fetch.c's background download, exactly:
//   (<net command> & echo $! >'<pid>'; wait $!; touch '<done>') &
// rebuilt as
//   <NET_ENV>(/usr/bin/curl ... & echo $! >'<pid>'; wait $!;
//   /usr/bin/touch '<done>') &
// with <net command> translated and <pid>/<done> mapped like any output path.
static char* netJob(const char* cmd, const char* root, char* first_out) {
	size_t len = strlen(cmd);
	if (len < 5 || cmd[0] != '(' || strcmp(cmd + len - 3, ") &") != 0)
		return NULL;
	// the first '&' outside quotes ends the net command
	const char* amp = NULL;
	for (const char* c = cmd + 1; *c && !amp; c++) {
		if (*c == '\'') {
			c = strchr(c + 1, '\'');
			if (!c)
				return NULL;
		} else if (c[0] == '\\' && c[1] == '\'') {
			c++;
		} else if (*c == '&') {
			amp = c;
		}
	}
	if (!amp)
		return NULL;
	char* inner = strndup(cmd + 1, (size_t)(amp - cmd - 1));
	if (!inner)
		return NULL;
	char* curl = netCurl(inner, root, first_out);
	free(inner);
	if (!curl)
		return NULL;

	char* out = NULL;
	char pid[MAX_WORD], done[MAX_WORD], pidm[PATH_MAX], donem[PATH_MAX];
	const char* p = amp;
	static const char echo[] = "& echo $! >", wait_touch[] = "; wait $!; touch ";
	if (strncmp(p, echo, sizeof(echo) - 1) != 0)
		goto done;
	p += sizeof(echo) - 1;
	if (!jobWord(&p, pid, sizeof(pid)) || strncmp(p, wait_touch, sizeof(wait_touch) - 1) != 0)
		goto done;
	p += sizeof(wait_touch) - 1;
	if (!jobWord(&p, done, sizeof(done)) || p != cmd + len - 3)
		goto done;
	if (!outPath(root, pid, pidm) || !outPath(root, done, donem) || strcmp(pidm, "/dev/null") == 0 ||
		strcmp(donem, "/dev/null") == 0)
		goto done;
	Str b = {0};
	add(&b, NET_ENV "(");
	add(&b, curl);
	add(&b, " & echo $! >");
	addQuoted(&b, pidm);
	add(&b, "; wait $!; /usr/bin/touch ");
	addQuoted(&b, donem);
	add(&b, ") &");
	if (b.oom)
		free(b.s);
	else
		out = b.s;
done:
	free(curl);
	return out;
}

static char* netCommand(const char* cmd, const char* root, char* first_out) {
	if (!cmd)
		return NULL;
	if (root && !*root)
		root = NULL;
	if (cmd[0] == '(')
		return netJob(cmd, root, first_out);
	char* curl = netCurl(cmd, root, first_out);
	if (!curl)
		return NULL;
	// exec: the caller's pclose()/system() gets curl's own exit status
	Str b = {0};
	add(&b, NET_ENV "exec ");
	add(&b, curl);
	free(curl);
	if (b.oom) {
		free(b.s);
		return NULL;
	}
	return b.s;
}

char* desktop_shell_net_command(const char* cmd, const char* root) {
	return netCommand(cmd, root, NULL);
}

// The app sets NXDESKTOP_ROOT and redirects /tmp per instance through the path dylib,
// which a SIP-protected /bin/sh never loads.
static const char* redirectedRoot(void) {
	const char* r = getenv("NXDESKTOP_ROOT");
	return (r && *r) ? r : NULL;
}

DesktopShellClass desktop_shell_classify(const char* cmd) {
	if (fileOp(cmd))
		return DESKTOP_SHELL_ALLOW_FILEOP;
	char* net = netCommand(cmd, redirectedRoot(), NULL);
	if (net) {
		free(net);
		return DESKTOP_SHELL_ALLOW_NET;
	}
	return DESKTOP_SHELL_SKIP;
}

bool desktop_shell_allowed(const char* cmd) {
	return desktop_shell_classify(cmd) != DESKTOP_SHELL_SKIP;
}

static void logSkipped(const char* cmd) {
	fprintf(stderr, "[desktop] skipped: %s\n", cmd ? cmd : "(null)");
}

// The command itself is not logged: URLs can carry credentials (ScreenScraper's
// passwords, RA tokens in POST data)
static void logNet(const char* cmd, const char* first_out) {
	const char* w = cmd;
	while (*w == '(' || *w == ' ')
		w++;
	size_t n = strcspn(w, " ");
	const char* tool = (n >= 4 && strncmp(w + n - 4, "wget", 4) == 0) ? "wget (as /usr/bin/curl)" : "curl";
	fprintf(stderr, "[desktop] net: %s%s%s\n", tool, first_out[0] ? " -> " : "", first_out);
}

// An allowed file operation, run by the shell with PATH pinned to the system tools (so
// a Homebrew gnubin PATH can't change which rm/cp runs). The export sits in front of
// the command inside the shell, so it covers every segment and leaves nextui's env
// alone. Returns NULL when out of memory.
#define PINNED_PATH "export PATH=/bin:/usr/bin; "
static char* pinnedCommand(const char* cmd) {
	size_t n = strlen(PINNED_PATH) + strlen(cmd) + 1;
	char* full = malloc(n);
	if (full)
		snprintf(full, n, "%s%s", PINNED_PATH, cmd);
	return full;
}

// the shell command to run for cmd (malloc'd), or NULL to skip it; *oom on failure
static char* runnable(const char* cmd, bool* oom) {
	*oom = false;
	const char* root = redirectedRoot();
	if (!root && fileOp(cmd)) {
		char* full = pinnedCommand(cmd);
		*oom = !full;
		return full;
	}
	char first_out[PATH_MAX] = "";
	char* net = netCommand(cmd, root, first_out);
	if (net)
		logNet(cmd, first_out);
	return net;
}

int desktop_system(const char* cmd) {
	bool oom;
	char* full = runnable(cmd, &oom);
	if (full) {
		int ret = system(full);
		free(full);
		return ret;
	}
	if (oom)
		return -1;
	logSkipped(cmd);
	return 0;
}

FILE* desktop_popen(const char* cmd, const char* mode) {
	bool oom;
	char* full = runnable(cmd, &oom);
	if (full) {
		FILE* fp = popen(full, mode);
		free(full);
		return fp;
	}
	if (oom)
		return NULL;
	logSkipped(cmd);
	return popen(":", mode); // a real, empty pipe so the caller's pclose() works
}

// "[desktop] skipped: <path> <argv[1]> ..." on stderr (exec family, posix_spawn)
static void exec_skipped(const char* path, char* const argv[]) {
	fprintf(stderr, "[desktop] skipped: %s", path ? path : "(null)");
	for (int i = 1; argv && argv[0] && argv[i]; i++)
		fprintf(stderr, " %s", argv[i]);
	fprintf(stderr, "\n");
	fflush(stderr);
}

// Resolve <dir-of-current-binary>/tools/scraper (sibling of nextui in both the app
// bundle Resources/<plat>/ and workspace/desktop/build/<plat>/). Cached once at startup
// so post-fork callers (desktop_execvp for fetchart.sh) never call malloc/realpath.
static char cached_scraper_bin[PATH_MAX];

__attribute__((constructor)) static void initDesktopScraperBin(void) {
	char self[PATH_MAX];
	uint32_t len = sizeof(self);
	if (_NSGetExecutablePath(self, &len) != 0)
		return;
	char resolved[PATH_MAX];
	const char* base = realpath(self, resolved) ? resolved : self;
	const char* slash = strrchr(base, '/');
	if (!slash)
		return;
	char cand[PATH_MAX];
	int n = snprintf(cand, sizeof(cand), "%.*s/tools/scraper", (int)(slash - base), base);
	if (n > 0 && (size_t)n < sizeof(cand) && access(cand, X_OK) == 0)
		snprintf(cached_scraper_bin, sizeof(cached_scraper_bin), "%s", cand);
}

static bool hasSuffix(const char* s, const char* suffix) {
	if (!s || !suffix)
		return false;
	size_t sl = strlen(s), fl = strlen(suffix);
	return sl >= fl && strcmp(s + sl - fl, suffix) == 0;
}

// Fork-safe spawn of the native desktop tools/scraper --worker via posix_spawn,
// inheriting NXDESKTOP_ROOT / DYLD_INSERT_LIBRARIES while stripping NXDESKTOP_SHM.
pid_t desktop_spawn_scraper_worker(int stdin_fd, int stdout_fd) {
	if (!cached_scraper_bin[0]) {
		fprintf(stderr, "[desktop] autoart: tools/scraper binary not found beside nextui\n");
		return -1;
	}
	posix_spawn_file_actions_t actions;
	if (posix_spawn_file_actions_init(&actions) != 0)
		return -1;
	posix_spawn_file_actions_adddup2(&actions, stdin_fd, STDIN_FILENO);
	posix_spawn_file_actions_adddup2(&actions, stdout_fd, STDOUT_FILENO);
	posix_spawn_file_actions_addclose(&actions, stdin_fd);
	posix_spawn_file_actions_addclose(&actions, stdout_fd);
	posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);

	// Copy environ without NXDESKTOP_SHM so the worker never touches nextui's shared framebuffer.
	size_t count = 0;
	while (environ && environ[count])
		count++;
	char** child_env = malloc((count + 1) * sizeof(char*));
	if (!child_env) {
		posix_spawn_file_actions_destroy(&actions);
		return -1;
	}
	size_t out_n = 0;
	for (size_t i = 0; i < count; i++) {
		if (strncmp(environ[i], "NXDESKTOP_SHM=", 14) == 0)
			continue;
		child_env[out_n++] = environ[i];
	}
	child_env[out_n] = NULL;

	char* wargv[] = {cached_scraper_bin, "--worker", NULL};
	pid_t pid = -1;
	int rc = posix_spawn(&pid, cached_scraper_bin, &actions, NULL, wargv, child_env);
	free(child_env);
	posix_spawn_file_actions_destroy(&actions);
	if (rc != 0) {
		fprintf(stderr, "[desktop] autoart: posix_spawn failed: %s\n", strerror(rc));
		return -1;
	}
	fprintf(stderr, "[desktop] autoart: spawned %s --worker (pid=%d)\n", cached_scraper_bin, (int)pid);
	return pid;
}

int desktop_execv(const char* path, char* const argv[]) {
	// AutoArt background worker fallback if invoked via execv.
	if (hasSuffix(path, "/Artwork Manager.pak/scraper.elf") && argv && argv[1] && strcmp(argv[1], "--worker") == 0 &&
		cached_scraper_bin[0]) {
		char* wargv[] = {cached_scraper_bin, "--worker", NULL};
		execv(cached_scraper_bin, wargv);
	}
	exec_skipped(path, argv);
	_exit(127);
}

int desktop_execve(const char* path, char* const argv[], char* const envp[]) {
	(void)envp;
	exec_skipped(path, argv);
	_exit(127);
}

// the execl* argument list (arg0, ..., NULL) -> argv for the log (at most 63 args shown)
#define EXECL_SKIP(path, arg0)                                               \
	do {                                                                     \
		char* argv[64];                                                      \
		int n = 0;                                                           \
		va_list ap;                                                          \
		va_start(ap, arg0);                                                  \
		for (const char* a = arg0; a && n < 63; a = va_arg(ap, const char*)) \
			argv[n++] = (char*)a;                                            \
		va_end(ap);                                                          \
		argv[n] = NULL;                                                      \
		exec_skipped(path, argv);                                            \
		_exit(127);                                                          \
	} while (0)

int desktop_execl(const char* path, const char* arg0, ...) {
	EXECL_SKIP(path, arg0);
}
int desktop_execlp(const char* file, const char* arg0, ...) {
	EXECL_SKIP(file, arg0);
}
int desktop_execle(const char* path, const char* arg0, ...) {
	EXECL_SKIP(path, arg0);
}

int desktop_posix_spawn(void* pid, const char* path, const void* file_actions, const void* attrp,
						char* const argv[], char* const envp[]) {
	(void)pid, (void)file_actions, (void)attrp, (void)envp;
	exec_skipped(path, argv);
	return EPERM;
}

// launcher.c's runCommandAsync calls execvp in a forked grandchild to start a device
// script (eg. the Artwork Manager's fetchart.sh; nobody waits for it), the Settings
// updater's run_command to run 7zzs: Artwork Manager's fetchart.sh is redirected to
// the native desktop tools/scraper binary; everything else is skipped (exit 127).
int desktop_execvp(const char* file, char* const argv[]) {
	if (hasSuffix(file, "/Artwork Manager.pak/fetchart.sh") && argv && argv[1] && argv[2] && argv[3] && argv[4] &&
		cached_scraper_bin[0]) {
		char* fargv[] = {cached_scraper_bin, "--fetch", argv[1], "--out", argv[2], "--system", argv[3], "--status",
						 argv[4], NULL};
		execv(cached_scraper_bin, fargv);
	}
	exec_skipped(file, argv);
	_exit(127);
}
