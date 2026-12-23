// Host-compiled unit test for common/file_ops.c (promoted from imageviewer/iv_fileops.c).
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../file_ops.h"

static bool exists(const char* path) {
	return access(path, F_OK) == 0;
}

int main(void) {
	assert(system("rm -rf /tmp/nx-fops-test && mkdir -p /tmp/nx-fops-test/Sub") == 0);
	assert(system("printf x > /tmp/nx-fops-test/a.jpg") == 0);
	assert(system("printf x > /tmp/nx-fops-test/b.PNG") == 0);
	assert(system("printf x > /tmp/nx-fops-test/c.jpg") == 0);
	assert(system("printf x > /tmp/nx-fops-test/d.jpg") == 0);
	assert(system("printf x > /tmp/nx-fops-test/e.jpg") == 0);
	assert(system("printf x > /tmp/nx-fops-test/taken.jpg") == 0);
	assert(system("printf x > /tmp/nx-fops-test/Sub/inner.txt") == 0);

	char out[512];

	// Plain rename, extension kept.
	memset(out, 0, sizeof(out));
	assert(FileOps_renameFileKeepExt("/tmp/nx-fops-test/a.jpg", "newname", out, sizeof(out)));
	assert(strcmp(out, "/tmp/nx-fops-test/newname.jpg") == 0);
	assert(exists("/tmp/nx-fops-test/newname.jpg"));
	assert(!exists("/tmp/nx-fops-test/a.jpg"));

	// Case-preserving extension.
	memset(out, 0, sizeof(out));
	assert(FileOps_renameFileKeepExt("/tmp/nx-fops-test/b.PNG", "x", out, sizeof(out)));
	assert(strcmp(out, "/tmp/nx-fops-test/x.PNG") == 0);
	assert(exists("/tmp/nx-fops-test/x.PNG"));
	assert(!exists("/tmp/nx-fops-test/b.PNG"));

	// Typed-extension strip: typing the same extension back is not a double-extension.
	memset(out, 0, sizeof(out));
	assert(FileOps_renameFileKeepExt("/tmp/nx-fops-test/c.jpg", "photo.jpg", out, sizeof(out)));
	assert(strcmp(out, "/tmp/nx-fops-test/photo.jpg") == 0);
	assert(exists("/tmp/nx-fops-test/photo.jpg"));
	assert(!exists("/tmp/nx-fops-test/photo.jpg.jpg"));

	// Typed-extension strip is case-insensitive; original extension casing kept.
	memset(out, 0, sizeof(out));
	assert(FileOps_renameFileKeepExt("/tmp/nx-fops-test/d.jpg", "shot.JPG", out, sizeof(out)));
	assert(strcmp(out, "/tmp/nx-fops-test/shot.jpg") == 0);
	assert(exists("/tmp/nx-fops-test/shot.jpg"));

	// Refusal: empty base.
	memset(out, 0, sizeof(out));
	assert(!FileOps_renameFileKeepExt("/tmp/nx-fops-test/e.jpg", "", out, sizeof(out)));
	assert(exists("/tmp/nx-fops-test/e.jpg"));

	// Refusal: '/' in the typed name.
	memset(out, 0, sizeof(out));
	assert(!FileOps_renameFileKeepExt("/tmp/nx-fops-test/e.jpg", "a/b", out, sizeof(out)));
	assert(exists("/tmp/nx-fops-test/e.jpg"));

	// Refusal: rename onto an existing target populates out_path with colliding path.
	memset(out, 0, sizeof(out));
	assert(!FileOps_renameFileKeepExt("/tmp/nx-fops-test/e.jpg", "taken", out, sizeof(out)));
	assert(exists("/tmp/nx-fops-test/e.jpg"));
	assert(exists("/tmp/nx-fops-test/taken.jpg"));
	assert(out[0] != '\0' && exists(out));

	// renameDir: moved with contents intact.
	memset(out, 0, sizeof(out));
	assert(FileOps_renameDir("/tmp/nx-fops-test/Sub", "Renamed", out, sizeof(out)));
	assert(strcmp(out, "/tmp/nx-fops-test/Renamed") == 0);
	assert(exists("/tmp/nx-fops-test/Renamed/inner.txt"));
	assert(!exists("/tmp/nx-fops-test/Sub"));

	// renameDir refusal onto existing target, same out_path contract.
	assert(system("mkdir -p /tmp/nx-fops-test/AlreadyThere /tmp/nx-fops-test/MoveMe") == 0);
	memset(out, 0, sizeof(out));
	assert(!FileOps_renameDir("/tmp/nx-fops-test/MoveMe", "AlreadyThere", out, sizeof(out)));
	assert(exists("/tmp/nx-fops-test/MoveMe"));
	assert(out[0] != '\0' && exists(out));

	// Guard: out_sz too small refuses BEFORE mutating filesystem.
	assert(system("printf x > /tmp/nx-fops-test/trunc.jpg") == 0);
	memset(out, 0, sizeof(out));
	assert(!FileOps_renameFileKeepExt("/tmp/nx-fops-test/trunc.jpg", "trunclongname", out, 4));
	assert(exists("/tmp/nx-fops-test/trunc.jpg"));
	assert(!exists("/tmp/nx-fops-test/trunclongname.jpg"));

	// deleteFile: removes; missing file -> false.
	assert(FileOps_deleteFile("/tmp/nx-fops-test/newname.jpg"));
	assert(!exists("/tmp/nx-fops-test/newname.jpg"));
	assert(!FileOps_deleteFile("/tmp/nx-fops-test/newname.jpg"));

	// deleteTree: nested dirs with files at each level, fully removed.
	assert(system("mkdir -p /tmp/nx-fops-test/t/x/y") == 0);
	assert(system("printf x > /tmp/nx-fops-test/t/file0.txt") == 0);
	assert(system("printf x > /tmp/nx-fops-test/t/x/file1.txt") == 0);
	assert(system("printf x > /tmp/nx-fops-test/t/x/y/file2.txt") == 0);
	assert(FileOps_deleteTree("/tmp/nx-fops-test/t"));
	assert(!exists("/tmp/nx-fops-test/t"));

	// deleteTree on a missing path -> false; removeTree on a missing path -> true.
	assert(!FileOps_deleteTree("/tmp/nx-fops-test/does-not-exist"));
	assert(FileOps_removeTree("/tmp/nx-fops-test/does-not-exist"));

	// removeTree does not follow symlinks into external directories.
	assert(system("mkdir -p /tmp/nx-fops-test/ext /tmp/nx-fops-test/linktree") == 0);
	assert(system("printf keep > /tmp/nx-fops-test/ext/keep.txt") == 0);
	assert(symlink("/tmp/nx-fops-test/ext", "/tmp/nx-fops-test/linktree/sym") == 0);
	assert(FileOps_removeTree("/tmp/nx-fops-test/linktree"));
	assert(!exists("/tmp/nx-fops-test/linktree"));
	assert(exists("/tmp/nx-fops-test/ext/keep.txt"));

	assert(FileOps_removeTree("/tmp/nx-fops-test"));
	assert(!exists("/tmp/nx-fops-test"));

	printf("test_file_ops: OK\n");
	return 0;
}
