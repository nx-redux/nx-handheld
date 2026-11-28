// A stand-in process for the app tests' reap case (LaunchLoopTests case 10): copied to
// .../tg5040/nextui and .../tg5050/nextui. Copies of /bin/sleep can't be used: macOS
// kills copied platform binaries. Sleeps argv[1] seconds (default 30).
#include <stdlib.h>
#include <unistd.h>

int main(int argc, char** argv) {
	sleep(argc > 1 ? (unsigned)atoi(argv[1]) : 30);
	return 0;
}
