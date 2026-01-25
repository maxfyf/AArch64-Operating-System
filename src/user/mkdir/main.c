#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
    /* (Final) TODO BEGIN */
    if(!argc || strcmp(argv[0], "mkdir")) return 1;

    if(argc != 2) {
	printf("Usage: mkdir directory_path\n");
	return 1;
    }
    char *path = argv[1];
    if(mkdir(path, 0)) {
	printf("mkdir: %s failed to create\n", path);
	return 1;
    }
    /* (Final) TODO END */
    return 0;
}
