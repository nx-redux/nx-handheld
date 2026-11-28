// make -C workspace/desktop test
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "desktop_shell.h"

// ---------------------------------------------------------------------------
// Network commands (curl/wget, run as /usr/bin/curl with path args mapped)
// ---------------------------------------------------------------------------

static char* fmt(const char* f, const char* a) { // f with every "%R" -> a
	size_t n = strlen(f) + 1, al = strlen(a);
	for (const char* p = f; (p = strstr(p, "%R")); p += 2)
		n += al;
	char* out = malloc(n);
	assert(out);
	char* o = out;
	for (const char* p = f; *p;) {
		if (p[0] == '%' && p[1] == 'R') {
			memcpy(o, a, al);
			o += al;
			p += 2;
		} else {
			*o++ = *p++;
		}
	}
	*o = '\0';
	return out;
}

static int net_fails;

// desktop_shell_net_command(cmd, root) is a command holding every needle ("%R" = root);
// needles starting with '!' must NOT appear. NULL-terminated.
static void netHas(const char* root, const char* cmd_in, ...) {
	char* cmd = fmt(cmd_in, root ? root : "");
	char* got = desktop_shell_net_command(cmd, root);
	if (!got) {
		fprintf(stderr, "FAIL: not allowed as net: %s\n", cmd);
		net_fails++;
		free(cmd);
		return;
	}
	va_list ap;
	va_start(ap, cmd_in);
	for (const char* n; (n = va_arg(ap, const char*));) {
		bool neg = n[0] == '!';
		char* want = fmt(neg ? n + 1 : n, root ? root : "");
		if ((strstr(got, want) != NULL) == neg) {
			fprintf(stderr, "FAIL: %s\n  -> %s\n  %s: %s\n", cmd, got, neg ? "has" : "lacks", want);
			net_fails++;
		}
		free(want);
	}
	va_end(ap);
	free(got);
	free(cmd);
}

static void netNo(const char* root, const char* cmd) {
	char* got = desktop_shell_net_command(cmd, root);
	if (got) {
		fprintf(stderr, "FAIL: allowed as net (want skip): %s\n  -> %s\n", cmd, got);
		net_fails++;
		free(got);
	}
}

static bool fileHas(const char* path, const char* needle, bool nocase) {
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;
	static char buf[1 << 16];
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = '\0';
	return nocase ? strcasestr(buf, needle) != NULL : strstr(buf, needle) != NULL;
}

static bool exists(const char* path) {
	struct stat st;
	return lstat(path, &st) == 0;
}

#define WGET "/tmp/nxdesktop/SDCARD/.system/shared/bin/wget"
#define CA "/tmp/nxdesktop/SDCARD/.system/shared/ssl/ca-certificates.crt"
#define NET_ENV "export PATH=/bin:/usr/bin; unset SSLKEYLOGFILE CURL_CA_BUNDLE SSL_CERT_FILE CURL_HOME; "
#define PRE NET_ENV "exec /usr/bin/curl -q -g --proto =http,https --proto-redir =http,https "

// The net prefix really clears curl's file-reading/writing variables and keeps the
// proxies: run the produced command's prefix (up to "exec ") with `env` in curl's place.
static void netEnvTest(void) {
	setenv("SSLKEYLOGFILE", "/tmp/nx-keylog-should-not-exist", 1);
	setenv("CURL_CA_BUNDLE", "/x/ca.pem", 1);
	setenv("SSL_CERT_FILE", "/x/cert.pem", 1);
	setenv("CURL_HOME", "/x/home", 1);
	setenv("https_proxy", "http://proxy.example:3128", 1);
	char* got = desktop_shell_net_command("curl -s https://x", NULL);
	assert(got);
	char* ex = strstr(got, "exec ");
	assert(ex);
	char sh[1024];
	snprintf(sh, sizeof(sh), "%.*s/usr/bin/env", (int)(ex - got), got);
	free(got);
	FILE* f = popen(sh, "r");
	assert(f);
	char line[512];
	bool proxy = false;
	while (fgets(line, sizeof(line), f)) {
		if (!strncmp(line, "SSLKEYLOGFILE=", 14) || !strncmp(line, "CURL_CA_BUNDLE=", 15) ||
			!strncmp(line, "SSL_CERT_FILE=", 14) || !strncmp(line, "CURL_HOME=", 10)) {
			fprintf(stderr, "FAIL: net env keeps %s", line);
			net_fails++;
		}
		if (!strcmp(line, "https_proxy=http://proxy.example:3128\n"))
			proxy = true;
		if (!strncmp(line, "PATH=", 5) && strcmp(line, "PATH=/bin:/usr/bin\n") != 0) {
			fprintf(stderr, "FAIL: net env PATH %s", line);
			net_fails++;
		}
	}
	pclose(f);
	if (!proxy) {
		fprintf(stderr, "FAIL: net env dropped https_proxy\n");
		net_fails++;
	}
	unsetenv("SSLKEYLOGFILE");
	unsetenv("CURL_CA_BUNDLE");
	unsetenv("SSL_CERT_FILE");
	unsetenv("CURL_HOME");
	unsetenv("https_proxy");
}

static void netTests(void) {
	netEnvTest();
	// an instance dir like the app's: <root>/tmp and <root>/SDCARD -> an SD folder,
	// which has the shipped CA bundle (a copy of the Mac's, so a verified fetch works)
	char base[] = "/tmp/nxdesktop-nettest.XXXXXX";
	assert(mkdtemp(base));
	char root[256], cmd[1024];
	snprintf(root, sizeof(root), "%s/root", base);
	snprintf(cmd, sizeof(cmd), "mkdir -p '%s/tmp' '%s/sd/.system/shared/ssl' '%s/sd/Roms' && ln -s '%s/sd' '%s/SDCARD' && "
							   "cp /etc/ssl/cert.pem '%s/sd/.system/shared/ssl/ca-certificates.crt'",
			 root, base, base, base, root, base);
	assert(system(cmd) == 0);
	// a second root whose SD folder has no CA bundle
	char bare[256];
	snprintf(bare, sizeof(bare), "%s/bare", base);
	snprintf(cmd, sizeof(cmd), "mkdir -p '%s/tmp' '%s/baresd' && ln -s '%s/baresd' '%s/SDCARD'", bare, base, base, bare);
	assert(system(cmd) == 0);
	setenv("NXDESKTOP_ROOT", root, 1);

	// the brief's cases
	netHas(root, "curl -s -L https://x -o /tmp/a", PRE "'-s' '-L' '-o' '%R/tmp/a' -- 'https://x'", NULL);
	assert(desktop_shell_classify("curl -s -L https://x -o /tmp/a") == DESKTOP_SHELL_ALLOW_NET);
	assert(desktop_shell_classify("curl -s https://x ; rm -rf ~") == DESKTOP_SHELL_SKIP);
	netNo(root, "curl -s https://x ; rm -rf ~");
	netNo(root, "curl -s https://x; rm -rf /tmp/a");
	netNo(root, "rm -rf /tmp/a; curl -s https://x");
	assert(desktop_shell_classify("curl -s https://x; rm -rf /tmp/a") == DESKTOP_SHELL_SKIP);
	netNo(root, "curl -o ../../x https://x");
	assert(desktop_shell_classify("curl -o ../../x https://x") == DESKTOP_SHELL_SKIP);
	netHas(root, "wget -q -O /tmp/f https://x",
		   PRE "'-s' '-f' '-L' '-o' '%R/tmp/f' -- 'https://x'", NULL);
	assert(desktop_shell_classify("wget -q -O /tmp/f https://x") == DESKTOP_SHELL_ALLOW_NET);
	// anything else is still skipped under a root
	assert(desktop_shell_classify("killall -STOP x") == DESKTOP_SHELL_SKIP);
	assert(desktop_shell_classify("sha256sum '/mnt/SDCARD/.tmp_update.zip' 2>/dev/null") == DESKTOP_SHELL_SKIP);
	assert(desktop_shell_classify("iw dev wlan0 set power_save off 2>/dev/null") == DESKTOP_SHELL_SKIP);
	assert(desktop_shell_classify("mkdir -p /tmp/a") == DESKTOP_SHELL_ALLOW_FILEOP); // but not run (root)

	// --- every caller's exact shape (see the audit in desktop_shell.c) ---
	// common/wget_fetch.c fetch_to_tmpfile: no bundle / shipped bundle (exists: mapped)
	netHas(root, WGET " --no-check-certificate -q -T 15 -t 2 -O '/tmp/wget_Ab12Cd' 'https://api.github.com/repos/a/b/releases/latest' 2>/dev/null",
		   PRE "'-s' '-f' '-k' '--connect-timeout' '15' '--speed-limit' '1' '--speed-time' '15' '--retry' '1' "
			   "'-L' '-o' '%R/tmp/wget_Ab12Cd' -- 'https://api.github.com/repos/a/b/releases/latest' 2>/dev/null",
		   NULL);
	netHas(root, WGET " --check-certificate=on --ca-certificate='" CA "' -q -T 15 -t 2 -O '/tmp/wget_x' 'https://x' 2>/dev/null",
		   "'--cacert' '%R/SDCARD/.system/shared/ssl/ca-certificates.crt'", "!'-k'", "'-o' '%R/tmp/wget_x'", NULL);
	// ...a bundle path that does not exist on the Mac is dropped: the system trust store
	netHas(bare, WGET " --check-certificate=on --ca-certificate='" CA "' -q -T 15 -t 2 -O '/tmp/wget_x' 'https://x' 2>/dev/null",
		   "!--cacert", "!'-k'", "'-o' '%R/tmp/wget_x'", NULL);
	// wget_fetch_headers_noredirect: -S headers on stderr (into the caller's file), no redirects
	netHas(root, WGET " --no-check-certificate -S --max-redirect=0 -T 15 -t 2 -O /dev/null 'https://github.com/nx-redux/nx-handheld/releases/latest' 2>'/tmp/wget_hdr_Q1w2E3'",
		   "'-D' '/dev/stderr'", "'-o' '/dev/null'", "!'-L'",
		   "-- 'https://github.com/nx-redux/nx-handheld/releases/latest' 2>'%R/tmp/wget_hdr_Q1w2E3'", NULL);
	// wget_download_file: the background job with pid file and done marker (settings
	// updater: DOWNLOAD_PATH is /mnt/SDCARD/.tmp_update.zip)
	netHas(root,
		   "(" WGET " --no-check-certificate -S -T 30 -t 2 -O '/mnt/SDCARD/.tmp_update.zip' 'https://github.com/x/y.zip' "
		   "2>'/mnt/SDCARD/.tmp_update.zip.headers' & echo $! >'/mnt/SDCARD/.tmp_update.zip.pid'; wait $!; touch '/mnt/SDCARD/.tmp_update.zip.done') &",
		   NET_ENV "(/usr/bin/curl -q -g --proto =http,https --proto-redir =http,https ",
		   "'-D' '/dev/stderr'", "'-L'", "'-o' '%R/SDCARD/.tmp_update.zip' -- 'https://github.com/x/y.zip' "
										 "2>'%R/SDCARD/.tmp_update.zip.headers' & echo $! >'%R/SDCARD/.tmp_update.zip.pid'; wait $!; "
										 "/usr/bin/touch '%R/SDCARD/.tmp_update.zip.done') &",
		   NULL);
	netHas(root,
		   "(" WGET " --check-certificate=on --ca-certificate='" CA "' -S -T 30 -t 2 -O '/tmp/nxdesktop/SDCARD/Roms/a b.zip' 'https://x' "
		   "2>'/tmp/nxdesktop/SDCARD/Roms/a b.zip.headers' & echo $! >'/tmp/nxdesktop/SDCARD/Roms/a b.zip.pid'; wait $!; touch '/tmp/nxdesktop/SDCARD/Roms/a b.zip.done') &",
		   "'-o' '%R/SDCARD/Roms/a b.zip'", "'--cacert' '%R/SDCARD/.system/shared/ssl/ca-certificates.crt'", NULL);
	// the job form with anything else in it, or a path outside: skipped
	netNo(root, "(" WGET " -S -T 30 -t 2 -O '/tmp/a' 'https://x' 2>'/tmp/a.h' & echo $! >'/Users/x/pid'; wait $!; touch '/tmp/a.done') &");
	netNo(root, "(" WGET " -S -T 30 -t 2 -O '/tmp/a' 'https://x' 2>'/tmp/a.h' & echo $! >'/tmp/a.pid'; wait $!; touch '/Users/x') &");
	netNo(root, "(" WGET " -S -T 30 -t 2 -O '/tmp/a' 'https://x' 2>'/tmp/a.h' & echo $! >'/tmp/a.pid'; wait $!; rm -rf '/tmp/a') &");
	netNo(root, "(" WGET " -S -T 30 -t 2 -O '/tmp/a' 'https://x' 2>'/tmp/a.h' & echo $! >'/tmp/a.pid'; wait $!; touch '/tmp/a.done'; reboot) &");
	netNo(root, "(" WGET " -S -O '/tmp/a' 'https://x' 2>'/tmp/a.h'; reboot & echo $! >'/tmp/a.pid'; wait $!; touch '/tmp/a.done') &");
	netNo(root, "(reboot & echo $! >'/tmp/a.pid'; wait $!; touch '/tmp/a.done') &");
	netNo(root, "(" WGET " -S -O '/tmp/a' 'https://x' & echo $! >'/tmp/a.pid'; wait $!; touch '/tmp/a.done')");
	// cheatdb's spider probe (not a desktop tool) pipes into sed/head/tr: skipped
	netNo(root, "wget -S --spider --no-check-certificate --timeout=30 --tries=1 'https://x/cheats.zip' 2>&1 "
				"| sed -n 's/.*[Ll]ast-[Mm]odified: *//p' | head -1 | tr -d '\\r'");
	// ...its wget alone translates (-S --spider: HEAD, headers on stderr)
	netHas(root, "wget -S --spider --no-check-certificate --timeout=30 --tries=1 'https://x/cheats.zip' 2>&1",
		   "'-I'", "'-D' '/dev/stderr'", "'-o' '/dev/null'", "'-k'", "'--connect-timeout' '30'", "!--retry",
		   "-- 'https://x/cheats.zip' 2>&1", NULL);
	// common/http.c (RetroAchievements, ScreenScraper API): GET and POST, -k or --cacert
	netHas(root, "curl -s -k -L --connect-timeout 15 -m 30 -A 'NXRedux/v2.6.0 (tg5040) ratools/1' "
				 "-w '\\n%{http_code}' 'https://retroachievements.org/dorequest.php?r=gameid&m=abc' 2>/dev/null",
		   PRE "'-s' '-k' '-L' '--connect-timeout' '15' '-m' '30' '-A' 'NXRedux/v2.6.0 (tg5040) ratools/1' "
			   "'-w' '\\n%{http_code}' -- 'https://retroachievements.org/dorequest.php?r=gameid&m=abc' 2>/dev/null",
		   NULL);
	netHas(root, "curl -s --cacert '" CA "' -L --connect-timeout 15 -m 30 -A 'UA' -H 'Content-Type: application/x-www-form-urlencoded' "
				 "-d 'r=login2&u=me&p=it'\\''s' -w '\\n%{http_code}' 'https://retroachievements.org/dorequest.php' 2>/dev/null",
		   "'--cacert' '%R/SDCARD/.system/shared/ssl/ca-certificates.crt'", "'-H' 'Content-Type: application/x-www-form-urlencoded'",
		   "'-d' 'r=login2&u=me&p=it'\\''s'", NULL);
	netHas(bare, "curl -s --cacert '" CA "' -L 'https://x' 2>/dev/null", "!--cacert", "-- 'https://x' 2>/dev/null", NULL);
	// scraper/scraper_api.c media download (the URL carries credentials; it is never logged)
	netHas(root, "curl -s --fail --cacert '" CA "' -L -o '/tmp/nxdesktop/SDCARD/Roms/GBA/.media/a'\\''s.png' --connect-timeout 10 --max-time 30 "
				 "'https://api.screenscraper.fr/api2/mediaJeu.php?devpassword=x&ssid=y'",
		   "'--fail'", "'-o' '%R/SDCARD/Roms/GBA/.media/a'\\''s.png'", "'--max-time' '30'",
		   "-- 'https://api.screenscraper.fr/api2/mediaJeu.php?devpassword=x&ssid=y'", NULL);
	// common/stream_probe.c (media/music players)
	netHas(root, "curl -s -k -L -m 6 -o /dev/null -w '%{http_code}' -r 0-0 -- 'http://radio.example/stream' 2>/dev/null",
		   "'-o' '/dev/null'", "'-w' '%{http_code}'", "'-r' '0-0'", "-- 'http://radio.example/stream' 2>/dev/null", NULL);

	// --- path arguments ---
	netHas(root, "curl -o /tmp/nxdesktop/SDCARD/x https://x", "'-o' '%R/SDCARD/x'", NULL);
	netHas(root, "curl -o /mnt/SDCARD/x https://x", "'-o' '%R/SDCARD/x'", NULL);
	netHas(root, "curl -o /private/tmp/x https://x", "'-o' '%R/tmp/x'", NULL);
	netHas(root, "curl -o %R/tmp/x https://x", "'-o' '%R/tmp/x'", NULL); // already the instance's
	netHas(root, "curl -o - https://x", "'-o' '-'", NULL);
	netHas(root, "curl -s https://x >/tmp/out 2>/dev/null", "-- 'https://x' >'%R/tmp/out' 2>/dev/null", NULL);
	netHas(root, "curl -s https://x 2>'/tmp/err' >/dev/null", "2>'%R/tmp/err' >/dev/null", NULL);
	netHas(root, "curl -s -D /tmp/h https://x", "'-D' '%R/tmp/h'", NULL);
	netNo(root, "curl -o /tmp/../x https://x");
	netNo(root, "curl -o /tmp/a/../../x https://x");
	netNo(root, "curl -o /tmp/./x https://x");
	netNo(root, "curl -o /tmp//x https://x");
	netNo(root, "curl -o tmp/a https://x");
	netNo(root, "curl -o ./a https://x");
	netNo(root, "curl -o /Users/x/a https://x");
	netNo(root, "curl -o /etc/x https://x");
	netNo(root, "curl -o '' https://x");
	netNo(root, "curl -o https://x");
	netNo(root, "curl -s https://x -o");
	netNo(root, "curl -D /Users/x/h https://x");
	netNo(root, "curl -s https://x > /Users/x");
	netNo(root, "curl -s https://x 2>/Users/x");
	netNo(root, "curl -s https://x >>/Users/x");
	netNo(root, "curl -s https://x 2>/tmp/../x");
	netNo(root, "curl -s https://x < /etc/passwd");
	// wget's paths too
	netNo(root, "wget -q -O ../x https://x");
	netNo(root, "wget -q -O /Users/x https://x");
	netNo(root, "wget -q -O/tmp/x https://x"); // glued forms are not used: not understood
	netNo(root, "wget -q https://x");		   // no -O: would write into the cwd

	// --- options that read local files, upload, execute or change protocols ---
	netNo(root, "curl -K /tmp/cfg https://x");
	netNo(root, "curl --config /tmp/cfg https://x");
	netNo(root, "curl -T /tmp/a https://x");
	netNo(root, "curl --upload-file /tmp/a https://x");
	netNo(root, "curl -F 'a=@/etc/passwd' https://x");
	netNo(root, "curl -F a=b https://x");
	netNo(root, "curl -d @/etc/passwd https://x");
	netNo(root, "curl -d '@/tmp/a' https://x");
	netNo(root, "curl --data-binary @/tmp/a https://x");
	netNo(root, "curl --data-binary x https://x");
	netNo(root, "curl --data-urlencode a@/tmp/a https://x");
	netNo(root, "curl -H @/tmp/h https://x");
	netNo(root, "curl -w @/tmp/f https://x");
	netNo(root, "curl -w '%output{/Users/x}' https://x");
	netNo(root, "curl -w '%{stderr}%output{/Users/x}' https://x");
	netNo(root, "curl file:///etc/passwd");
	netNo(root, "curl -o /tmp/a file:///etc/passwd");
	netNo(root, "curl -o /tmp/a FILE:///etc/passwd");
	netNo(root, "curl -o /tmp/a ftp://x/y");
	netNo(root, "curl -o /tmp/a dict://x");
	netNo(root, "curl -o /tmp/a x.com");
	netNo(root, "curl --proto =file -o /tmp/a https://x");
	netNo(root, "curl --proto-redir =all -o /tmp/a https://x");
	netNo(root, "curl --create-dirs -o /tmp/a/b https://x");
	netNo(root, "curl --output-dir /Users/x -o a https://x");
	netNo(root, "curl -O https://x/a");
	netNo(root, "curl --remote-name https://x/a");
	netNo(root, "curl --libcurl /tmp/x.c https://x");
	netNo(root, "curl --trace /Users/x https://x");
	netNo(root, "curl --cookie-jar /Users/x https://x");
	netNo(root, "curl -c /Users/x https://x");
	netNo(root, "curl -b /etc/passwd https://x");
	netNo(root, "curl -x http://proxy https://x");
	netNo(root, "curl --unix-socket /var/run/docker.sock https://x");
	netNo(root, "curl -o /tmp/a https://x https://y");
	netNo(root, "curl -o /tmp/a");
	netNo(root, "curl");
	netNo(root, "curl -s -- -o https://x");
	netNo(root, "curl -sK /tmp/cfg https://x");
	netNo(root, "curl -sO https://x/a");
	netNo(root, "wget -e 'robots=off' -O /tmp/a https://x");
	netNo(root, "wget --execute=x -O /tmp/a https://x");
	netNo(root, "wget -i /tmp/list -O /tmp/a");
	netNo(root, "wget --post-file=/etc/passwd -O /tmp/a https://x");
	netNo(root, "wget --body-file=/etc/passwd -O /tmp/a https://x");
	netNo(root, "wget -O /tmp/a file:///etc/passwd");
	netNo(root, "wget -O /tmp/a https://x https://y");
	netNo(root, "wget -c -O /tmp/a https://x");
	netNo(root, "wget -q -T x -O /tmp/a https://x");
	netNo(root, "wget -q -t -1 -O /tmp/a https://x");
	netNo(root, "wget --max-redirect=x -O /tmp/a https://x");
	netNo(root, "wget --ca-certificate=../x -O /tmp/a https://x");
	// --- what runs, and how ---
	netNo(root, "curl -s https://x &");
	netNo(root, "curl -s https://x && reboot");
	netNo(root, "curl -s https://x || reboot");
	netNo(root, "curl -s https://x | sh");
	netNo(root, "curl -s https://x 2>&1 | sh");
	netNo(root, "curl -s \"https://x/$HOME\"");
	netNo(root, "curl -s https://x/$(id)");
	netNo(root, "curl -s https://x/`id`");
	netNo(root, "curl -s https://x/*");
	netNo(root, "curl -s 'https://x'\nreboot");
	netNo(root, "curlx https://x");
	netNo(root, "/usr/bin/curlx https://x");
	netNo(root, "sudo curl https://x");
	netNo(root, "X=1 curl https://x");
	netNo(root, "env curl https://x");
	netNo(root, "bash -c 'curl https://x'");
	netNo(root, NULL);
	netNo(root, "");
	// the command word may be any path to curl/wget (it is never run: /usr/bin/curl is)
	netHas(root, "/usr/local/bin/curl -s https://x", PRE "'-s' -- 'https://x'", NULL);
	netHas(root, "curl -s -- 'https://x'", PRE "'-s' -- 'https://x'", NULL);
	netHas(root, "curl -sL https://x", PRE "'-sL' -- 'https://x'", NULL);
	// URL globbing off (-g in the prefix): [] {} in a URL are literal, never expanded

	// no root (headless): paths unchanged and confined to /tmp/
	netHas(NULL, "curl -s -o /tmp/a https://x", PRE "'-s' '-o' '/tmp/a' -- 'https://x'", NULL);
	netHas(NULL, "curl -s -o /tmp/nxdesktop/SDCARD/x https://x", "'-o' '/tmp/nxdesktop/SDCARD/x'", NULL);
	netHas(NULL, "curl -s -o /dev/null https://x", "'-o' '/dev/null'", NULL);
	netNo(NULL, "curl -s -o /mnt/SDCARD/x https://x");
	netNo(NULL, "curl -s -o /Users/x https://x");
	netNo(NULL, "curl -s -o /tmp https://x");
	netNo(NULL, "curl -s -o /tmp/../x https://x");
	unsetenv("NXDESKTOP_ROOT");
	assert(desktop_shell_classify("curl -s -o /tmp/a https://x") == DESKTOP_SHELL_ALLOW_NET);
	assert(desktop_shell_classify("curl -s -o /mnt/SDCARD/x https://x") == DESKTOP_SHELL_SKIP);
	setenv("NXDESKTOP_ROOT", root, 1);
	assert(desktop_shell_classify("curl -s -o /mnt/SDCARD/x https://x") == DESKTOP_SHELL_ALLOW_NET);

	if (net_fails) {
		fprintf(stderr, "test_desktop_shell: %d net failure(s)\n", net_fails);
		exit(1);
	}

	// --- it really runs, under the root, with PATH pinned (offline: a refused port) ---
	char* saved_path = getenv("PATH") ? strdup(getenv("PATH")) : NULL;
	setenv("PATH", "/nonexistent-nxdesktop", 1);
	FILE* fp = desktop_popen("curl -s -w '%{http_code}' -o /tmp/never http://127.0.0.1:1/", "r");
	assert(fp);
	char buf[64] = "";
	assert(fgets(buf, sizeof(buf), fp) && strcmp(buf, "000") == 0);
	int st = pclose(fp);
	assert(WIFEXITED(st) && WEXITSTATUS(st) == 7); // curl's "couldn't connect", passed through
	assert(desktop_system("curl -s -o /tmp/never http://127.0.0.1:1/") == 7 << 8);
	if (saved_path) {
		setenv("PATH", saved_path, 1);
		free(saved_path);
	}
	// a file-op command is still skipped under a root
	snprintf(cmd, sizeof(cmd), "touch %s/fileop", base);
	assert(desktop_system(cmd) == 0);
	snprintf(cmd, sizeof(cmd), "%s/fileop", base);
	assert(!exists(cmd));

	// --- a real fetch into the root (skipped offline) ---
	if (system("/usr/bin/curl -q -s -m 10 -o /dev/null https://example.com") != 0) {
		printf("SKIP (offline: https://example.com unreachable): real fetches into the root\n");
	} else {
		char p[512], q[512];
		const char* name = strrchr(base, '/') + 1; // unique per run
		// curl, the brief's shape
		snprintf(cmd, sizeof(cmd), "curl -s -L https://example.com -o /tmp/%s.html", name);
		assert(desktop_system(cmd) == 0);
		snprintf(p, sizeof(p), "%s/tmp/%s.html", root, name);
		snprintf(q, sizeof(q), "/tmp/%s.html", name);
		assert(fileHas(p, "Example Domain", false));
		assert(!exists(q)); // never the real /tmp
		// wget_fetch.c's shape, verified against the (mapped) shipped bundle
		snprintf(cmd, sizeof(cmd), WGET " --check-certificate=on --ca-certificate='" CA "' -q -T 15 -t 2 -O '/tmp/%s.w' 'https://example.com' 2>/dev/null", name);
		assert(desktop_system(cmd) == 0);
		snprintf(p, sizeof(p), "%s/tmp/%s.w", root, name);
		assert(fileHas(p, "Example Domain", false));
		// a 404 fails like wget (exit != 0), not an error page saved as the body
		snprintf(cmd, sizeof(cmd), WGET " --no-check-certificate -q -T 15 -t 2 -O '/tmp/%s.404' 'https://example.com/nxdesktop-404' 2>/dev/null", name);
		assert(desktop_system(cmd) != 0);
		// the -S header dump on stderr, into the caller's file (updater: last Location:)
		snprintf(cmd, sizeof(cmd), WGET " --no-check-certificate -S --max-redirect=0 -T 15 -t 2 -O /dev/null 'https://example.com' 2>'/tmp/%s.hdr'", name);
		desktop_system(cmd);
		snprintf(p, sizeof(p), "%s/tmp/%s.hdr", root, name);
		assert(fileHas(p, "HTTP/", false) && fileHas(p, "content-type:", true));
		snprintf(q, sizeof(q), "/tmp/%s.hdr", name);
		assert(!exists(q));
		// --spider -S 2>&1 through popen: the headers come back on the pipe
		fp = desktop_popen("wget -S --spider --no-check-certificate --timeout=30 --tries=1 'https://example.com' 2>&1", "r");
		assert(fp);
		bool saw = false;
		char line[512];
		while (fgets(line, sizeof(line), fp))
			if (strncmp(line, "HTTP/", 5) == 0)
				saw = true;
		assert(pclose(fp) == 0 && saw);
		// the background job (settings updater download) into the SD folder
		snprintf(cmd, sizeof(cmd),
				 "(" WGET " --no-check-certificate -S -T 30 -t 2 -O '/mnt/SDCARD/%s.zip' 'https://example.com' "
				 "2>'/mnt/SDCARD/%s.zip.headers' & echo $! >'/mnt/SDCARD/%s.zip.pid'; wait $!; touch '/mnt/SDCARD/%s.zip.done') &",
				 name, name, name, name);
		assert(desktop_system(cmd) == 0);
		snprintf(p, sizeof(p), "%s/sd/%s.zip.done", base, name);
		for (int i = 0; i < 300 && !exists(p); i++)
			usleep(100000);
		assert(exists(p));
		snprintf(p, sizeof(p), "%s/sd/%s.zip", base, name);
		assert(fileHas(p, "Example Domain", false));
		snprintf(p, sizeof(p), "%s/sd/%s.zip.headers", base, name);
		assert(fileHas(p, "content-type:", true));
		snprintf(p, sizeof(p), "%s/sd/%s.zip.pid", base, name);
		FILE* pf = fopen(p, "r");
		long pid = 0;
		assert(pf && fscanf(pf, "%ld", &pid) == 1 && pid > 1);
		fclose(pf);
		printf("real fetches into the root: ok\n");
	}

	unsetenv("NXDESKTOP_ROOT");
	snprintf(cmd, sizeof(cmd), "rm -rf '%s'", base);
	assert(system(cmd) == 0);
}

int main(void) {
	// the allowlist mode below runs without NXDESKTOP_ROOT (headless / tests)
	unsetenv("NXDESKTOP_ROOT");
	// the brief's cases
	assert(!desktop_shell_allowed("killall -STOP musicplayer.elf"));
	assert(!desktop_shell_allowed("date -s '2026-01-01 00:00:00'; hwclock -w"));
	assert(!desktop_shell_allowed("gametimectl.elf start x"));
	assert(!desktop_shell_allowed("musicplayerctl.elf sleep >/dev/null 2>&1"));
	assert(!desktop_shell_allowed("reboot"));
	assert(!desktop_shell_allowed("rm -rf /Users/x"));
	assert(desktop_shell_allowed("mkdir -p /tmp/nxdesktop/SDCARD/.userdata/tg5040"));
	assert(desktop_system("killall -STOP x") == 0); // skipped, reports success

	// every command shape nextui's build can reach today (see the task 2 audit)
	assert(!desktop_shell_allowed("gametimectl.elf stop_all &"));
	assert(!desktop_shell_allowed("gametimectl.elf stop_all"));
	assert(!desktop_shell_allowed("gametimectl.elf resume"));
	assert(!desktop_shell_allowed("musicplayerctl.elf shutdown >/dev/null 2>&1"));
	assert(!desktop_shell_allowed("killall -TERM keymon.elf"));
	assert(!desktop_shell_allowed("killall -CONT audiomon.elf"));
	assert(!desktop_shell_allowed("'/mnt/SDCARD/.system/tg5040/bin/suspend'"));
	assert(!desktop_shell_allowed("date -s '2026-1-1 0:0:0'; hwclock --utc -w"));
	assert(!desktop_shell_allowed("poweroff"));
	assert(!desktop_shell_allowed("amixer sset 'DAC' 50%"));
	assert(!desktop_shell_allowed("wpa_cli -i wlan0 status"));
	assert(!desktop_shell_allowed("bluetoothctl power on"));

	// null / empty
	assert(!desktop_shell_allowed(NULL));
	assert(!desktop_shell_allowed(""));
	assert(!desktop_shell_allowed("   "));

	// the file operations, on /tmp/ only
	assert(desktop_shell_allowed("rm -rf /tmp/nxdesktop/SDCARD/.userdata/x"));
	assert(desktop_shell_allowed("rm -f '/tmp/nxdesktop/a b.txt'"));
	assert(desktop_shell_allowed("cp -r /tmp/a /tmp/b"));
	assert(desktop_shell_allowed("mv \"/tmp/a\" /tmp/nxdesktop/SDCARD/b"));
	assert(desktop_shell_allowed("touch /tmp/nxdesktop/x"));
	assert(desktop_shell_allowed("ln -sf /tmp/a /tmp/b"));
	assert(desktop_shell_allowed("mkdir -p /tmp/a && touch /tmp/a/b"));
	assert(desktop_shell_allowed("mkdir -p /tmp/a; rm -f /tmp/b >/dev/null 2>&1"));
	assert(desktop_shell_allowed("rm -f /tmp/a 2>/dev/null &"));
	assert(!desktop_shell_allowed("mkdir -p /tmp/a && reboot"));
	assert(!desktop_shell_allowed("mkdir -p /tmp/a; killall x"));
	assert(!desktop_shell_allowed("mkdir -p /tmp/a || killall x"));
	assert(!desktop_shell_allowed("touch /tmp/a | sh"));
	assert(!desktop_shell_allowed("touch /tmp/a\nreboot"));
	assert(!desktop_shell_allowed("mkdir -p /tmp/a;"));
	assert(!desktop_shell_allowed("cp /etc/passwd /tmp/x"));
	assert(!desktop_shell_allowed("cp /tmp/x /Users/x"));
	assert(!desktop_shell_allowed("rm -rf /tmp"));
	// empty / "." components that normalise to /tmp itself
	assert(!desktop_shell_allowed("rm -rf /tmp//"));
	assert(!desktop_shell_allowed("rm -rf /tmp/."));
	assert(!desktop_shell_allowed("rm -rf /tmp/./"));
	assert(!desktop_shell_allowed("cp -r /tmp/a/ /tmp//"));
	assert(!desktop_shell_allowed("rm -rf /tmp/a//b"));
	assert(!desktop_shell_allowed("rm -rf /tmp/a/./b"));
	assert(!desktop_shell_allowed("rm -rf /tmp/a/."));
	assert(!desktop_shell_allowed("rm -rf /tmp/a//"));
	assert(desktop_shell_allowed("rm -rf /tmp/a/"));
	assert(desktop_shell_allowed("rm -rf /tmp/.a/b.c"));
	assert(!desktop_shell_allowed("rm -rf /tmp/"));
	assert(!desktop_shell_allowed("rm -rf /tmpfoo"));
	assert(!desktop_shell_allowed("rm -rf /tmp/../Users/x"));
	assert(!desktop_shell_allowed("rm -rf /tmp/a/.."));
	assert(!desktop_shell_allowed("rm -rf tmp/a"));
	assert(!desktop_shell_allowed("rm -rf ~/x"));
	assert(!desktop_shell_allowed("rm -rf /tmp/*"));
	assert(!desktop_shell_allowed("rm -rf $HOME"));
	assert(!desktop_shell_allowed("rm -rf /tmp/$(whoami)"));
	assert(!desktop_shell_allowed("rm -rf /tmp/`whoami`"));
	assert(!desktop_shell_allowed("rm -rf \"/tmp/$X\""));
	assert(!desktop_shell_allowed("rm -rf /tmp/a > /Users/x"));
	assert(!desktop_shell_allowed("rm -rf /tmp/a >/tmp/../x"));
	assert(!desktop_shell_allowed("touch /tmp/a < /etc/passwd"));
	assert(!desktop_shell_allowed("rm 'unterminated"));
	assert(!desktop_shell_allowed("rm --no-preserve-root /tmp/a"));
	assert(!desktop_shell_allowed("cp -t /Users /tmp/a"));
	assert(!desktop_shell_allowed("rm"));
	assert(!desktop_shell_allowed("/bin/rm -f /tmp/a"));
	assert(!desktop_shell_allowed("sudo rm -f /tmp/a"));
	assert(!desktop_shell_allowed("X=1 rm -f /tmp/a"));

	// skipped popen: a real, empty pipe that pclose()s cleanly
	FILE* fp = desktop_popen("wpa_cli -i wlan0 status", "r");
	assert(fp);
	char buf[64];
	assert(fgets(buf, sizeof(buf), fp) == NULL);
	assert(pclose(fp) == 0);

	// allowed commands really run
	char dir[] = "/tmp/nxdesktop-shelltest.XXXXXX";
	assert(mkdtemp(dir));
	char cmd[256], path[200];
	snprintf(path, sizeof(path), "%s/a/b", dir);
	snprintf(cmd, sizeof(cmd), "mkdir -p %s", path);
	assert(desktop_system(cmd) == 0);
	struct stat st;
	assert(stat(path, &st) == 0 && S_ISDIR(st.st_mode));
	snprintf(cmd, sizeof(cmd), "touch %s/f", path);
	fp = desktop_popen(cmd, "r");
	assert(fp && pclose(fp) == 0);
	snprintf(cmd, sizeof(cmd), "%s/f", path);
	assert(stat(cmd, &st) == 0);
	// allowed commands run with a pinned PATH=/bin:/usr/bin, whatever the caller's PATH
	char* saved_path = getenv("PATH") ? strdup(getenv("PATH")) : NULL;
	setenv("PATH", "/nonexistent-nxdesktop", 1);
	snprintf(path, sizeof(path), "%s/pinned", dir);
	snprintf(cmd, sizeof(cmd), "mkdir -p %s", path);
	assert(desktop_system(cmd) == 0);
	assert(stat(path, &st) == 0 && S_ISDIR(st.st_mode));
	snprintf(cmd, sizeof(cmd), "touch %s/g", path);
	fp = desktop_popen(cmd, "r");
	assert(fp && pclose(fp) == 0);
	snprintf(cmd, sizeof(cmd), "%s/g", path);
	assert(stat(cmd, &st) == 0);
	assert(strcmp(getenv("PATH"), "/nonexistent-nxdesktop") == 0); // caller's env untouched
	if (saved_path) {
		setenv("PATH", saved_path, 1);
		free(saved_path);
	} else {
		unsetenv("PATH");
	}

	// with NXDESKTOP_ROOT set (the app) every command is skipped, allowed ones too:
	// /bin/sh would not load the path dylib and would act on the real /tmp
	setenv("NXDESKTOP_ROOT", "/nonexistent-nxdesktop-root", 1);
	snprintf(path, sizeof(path), "%s/rooted", dir);
	snprintf(cmd, sizeof(cmd), "mkdir -p %s", path);
	assert(desktop_shell_allowed(cmd)); // the classifier alone still accepts it
	assert(desktop_system(cmd) == 0);	// skipped, reports success
	assert(stat(path, &st) != 0);
	snprintf(cmd, sizeof(cmd), "touch %s/h", dir);
	fp = desktop_popen(cmd, "r");
	assert(fp && fgets(buf, sizeof(buf), fp) == NULL && pclose(fp) == 0);
	snprintf(cmd, sizeof(cmd), "%s/h", dir);
	assert(stat(cmd, &st) != 0);
	assert(desktop_system("killall -STOP x") == 0);
	// an empty NXDESKTOP_ROOT counts as unset
	setenv("NXDESKTOP_ROOT", "", 1);
	snprintf(cmd, sizeof(cmd), "mkdir -p %s", path);
	assert(desktop_system(cmd) == 0);
	assert(stat(path, &st) == 0 && S_ISDIR(st.st_mode));
	unsetenv("NXDESKTOP_ROOT");

	snprintf(cmd, sizeof(cmd), "rm -r %s", dir);
	assert(desktop_system(cmd) == 0);
	assert(stat(dir, &st) != 0);

	// execvp: always skipped, the (forked) child exits 127 like a failed exec
	pid_t pid = fork();
	assert(pid >= 0);
	if (pid == 0) {
		char* argv[] = {"reboot", NULL};
		desktop_execvp("reboot", argv);
		_exit(99);
	}
	int status = 0;
	assert(waitpid(pid, &status, 0) == pid);
	assert(WIFEXITED(status) && WEXITSTATUS(status) == 127);
	setenv("NXDESKTOP_ROOT", "/nonexistent-nxdesktop-root", 1);
	pid = fork();
	assert(pid >= 0);
	if (pid == 0) {
		char* argv[] = {"reboot", NULL};
		desktop_execvp("reboot", argv);
		_exit(99);
	}
	assert(waitpid(pid, &status, 0) == pid);
	assert(WIFEXITED(status) && WEXITSTATUS(status) == 127);
	unsetenv("NXDESKTOP_ROOT");

	netTests();

	printf("test_desktop_shell: OK\n");
	return 0;
}
