#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
    /* (Final) TODO BEGIN */
    if(argc != 1) {
	printf("Usage: mkdir directory_path\n");
	exit(1);
    }
    char *path = argv[0];
    mode_t umask = umask(0);
    mode_t mode = 0777 & ~umask;
    if(mkdir(path, mode)) {
	printf("mkdir: %s failed to create", path);
	exit(1);
    }
    /* (Final) TODO END */
    exit(0);
}
