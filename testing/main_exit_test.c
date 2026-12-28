//If main calls thread_exit(), the other threads continue. Then the program must end normally, so that no output is lost.
#include <string.h>
#include <sys/wait.h>
#include "test_util.h"
#include "mythread.h"

#define EXIT_REACHED 7

void at_exit(){
    fflush(stdout);
    _exit(EXIT_REACHED);
}

void print_later(void *arg){
    usleep(100000);
    printf("thread");
}

int main(){
    int ends[2], status = 0;
    char text[100] = "";
    if(pipe(ends) == -1) return 1;
    pid_t child = fork();
    if(child == 0){
        mythread_t t;
        dup2(ends[1], 1);
        close(ends[0]);
        close(ends[1]);
        alarm(5);
        atexit(at_exit); //runs before the one in test_util.h
        printf("main,"); //without a newline this stays in the buffer
        thread_create(&t, NULL, print_later, NULL);
        thread_exit(NULL);
    }
    close(ends[1]);
    int length = 0, got;
    while((got = read(ends[0], text + length, sizeof(text) - 1 - length)) > 0) length += got;
    waitpid(child, &status, 0);
    check(WIFEXITED(status) && WEXITSTATUS(status) == EXIT_REACHED, "the program ends through exit()");
    check(strcmp(text, "main,thread") == 0, "the output of main and of the thread is complete");
    finish();
}
