// Desktop (macOS) build only: force-included (clang -include) into every nextui, tool and
// common translation unit, ahead of any other header. Not used for the files in
// workspace/desktop/platform/, which implement the functions declared here.
//
// Function-like macros send each call to a desktop wrapper with no call site edits
// (an identifier not followed by '(' is left alone).
//
// libc first: macOS's <stdio.h>/<stdlib.h> declare popen/system with an asm label
// (__asm("_popen")), so a prototype renamed by the macros would still bind to the
// real libc symbol. Parsing them before the macros keeps their prototypes intact
// (their include guards make later #includes no-ops) and the calls below reach
// _desktop_*. SDL's prototypes carry no label, so SDL headers parsed later get
// SDL_RenderPresent/SDL_PollEvent renamed consistently to the bridge functions.
#ifndef NX_DESKTOP_H
#define NX_DESKTOP_H

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <spawn.h>

// Device shell commands (desktop_shell.c): system()/popen(), launcher.c's execvp, and
// every other exec / posix_spawn call (logged as skipped; nothing device-side runs).
int desktop_system(const char* cmd);
FILE* desktop_popen(const char* cmd, const char* mode);
int desktop_execvp(const char* file, char* const argv[]);
int desktop_execv(const char* path, char* const argv[]);
int desktop_execve(const char* path, char* const argv[], char* const envp[]);
int desktop_execl(const char* path, const char* arg0, ...);
int desktop_execlp(const char* file, const char* arg0, ...);
int desktop_execle(const char* path, const char* arg0, ...);
int desktop_posix_spawn(void* pid, const char* path, const void* file_actions, const void* attrp,
						char* const argv[], char* const envp[]);
// Desktop AutoArt helper (desktop_shell.c): fork-safe posix_spawn of sibling tools/scraper --worker.
pid_t desktop_spawn_scraper_worker(int stdin_fd, int stdout_fd);

// Frame export and input (desktop_bridge.c), same signatures as the SDL functions.
struct SDL_Renderer;
union SDL_Event;
void DesktopBridge_present(struct SDL_Renderer* renderer);
int DesktopBridge_pollEvent(union SDL_Event* event);

#define system(cmd) desktop_system(cmd)
#define popen(cmd, mode) desktop_popen(cmd, mode)
#define execvp(file, argv) desktop_execvp(file, argv)
#define execv(path, argv) desktop_execv(path, argv)
#define execve(path, argv, envp) desktop_execve(path, argv, envp)
#define execl(path, ...) desktop_execl(path, __VA_ARGS__)
#define execlp(file, ...) desktop_execlp(file, __VA_ARGS__)
#define execle(path, ...) desktop_execle(path, __VA_ARGS__)
#define posix_spawn(pid, path, fa, attr, argv, envp) desktop_posix_spawn(pid, path, fa, attr, argv, envp)
#define posix_spawnp(pid, file, fa, attr, argv, envp) desktop_posix_spawn(pid, file, fa, attr, argv, envp)
#define SDL_RenderPresent(renderer) DesktopBridge_present(renderer)
#define SDL_PollEvent(event) DesktopBridge_pollEvent(event)

#endif
