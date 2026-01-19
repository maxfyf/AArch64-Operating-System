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
    if(mkdir(path, 0755)) {
	printf("mkdir: %s failed to create", path);
	exit(1);
    }
    /* (Final) TODO END */
    exit(0);
}
