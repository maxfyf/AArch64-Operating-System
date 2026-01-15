#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
    /* (Final) TODO BEGIN */
    if(argc != 1) {
	printf("Usage: cat file_path\n");
	return 1;
    }
    char *path = argv[0];
    FILE *f = fopen(path, "r");
    if(!f) {
	printf("cat: cannot open %s\n", path);
	return 1;
    }
    char ch;
    while ((ch = fgetc(file)) != EOF) putchar(ch);
    fclose(f);
    /* (Final) TODO END */
    return 0;
}
