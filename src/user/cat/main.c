#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
    /* (Final) TODO BEGIN */
    if(!argv || strcmp(argv[0], "cat")) return 1;
    if(argc != 2) {
	printf("Usage: cat file_path\n");
	return 1;
    }
    char *path = argv[1];
    //char *buf = (char *)malloc(1234);
    //printf("==== allocated buf 0x%llx\n", (unsigned long long)buf);
    FILE *f = fopen(path, "r");
    if(!f) {
	printf("cat: cannot open %s\n", path);
	return 1;
    }
    char ch;
    while ((ch = fgetc(f)) != EOF) putchar(ch);
    fclose(f);
    /* (Final) TODO END */
    return 0;
}
