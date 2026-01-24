#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>

#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

char *argv[] = { "sh", 0 };
char *envp[] = { "TEST_ENV=FROM_INIT", 0 };

int main()
{
    int pid, wpid;

    if (open("console", O_RDWR) < 0) {
        mknod("console", 1, 1);
        open("console", O_RDWR);
    }
    dup(0); // stdout
    dup(0); // stderr

    while (1) {
        printf("init: starting sh\n");
        pid = fork();
	  //printf("successfully fork process %d\n", pid);
        if (pid < 0) {
            printf("init: fork failed\n");
            exit(1);
        }
        if (pid == 0) {
	      //printf("Child process: hello\n");
	      //printf("&argv = 0x%llx, &envp = 0x%llx\n", (long long unsigned)argv, (long long unsigned)envp);
            execve("sh", argv, envp);
            printf("init: exec sh failed\n");
            exit(1);
        }
        while ((wpid = wait(NULL)) >= 0 && wpid != pid) {
	      //printf("wpid = %d, pid = %d\n", wpid, pid);
            printf("zombie!\n");
	}
    }

    return 0;
}
