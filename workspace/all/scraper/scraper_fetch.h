#ifndef SCRAPER_FETCH_H
#define SCRAPER_FETCH_H

// Headless single-ROM fetch (`scraper.elf --fetch <rom> --out <png> --system <TAG> --status <file>`).
// Runs without GFX_init/video and reports progress stages to the status file.
// Returns 0 on OK, 2 on not found / bad args, 1 on error.
int run_headless_fetch(int argc, char* argv[]);

// Persistent pipe worker (`scraper.elf --worker`): reads tab-separated requests
// `<mask_hex>\t<tag>\t<rom_path>\t<out_png>\n` from stdin and writes
// `OK\t<rom_path>\t<out_png>\n` or `MISS\t<rom_path>\t<out_png>\n` to stdout.
int run_headless_worker(void);

#endif // SCRAPER_FETCH_H
