//A program that is started with exec must not be hit by the timer of our library.
#include <sys/wait.h>
#include "test_util.h"
#include "mythread.h"

void spin(void *arg){
    while(1);
}

int main(){
    int status = 0;
    pid_t child = fork();
    if(child == 0){
        mythread_t t;
        thread_create(&t, NULL, spin, NULL);
        busy(0.01);
        execl("/bin/sleep", "sleep", "0.3", (char *)NULL);
        _exit(1);
    }
    waitpid(child, &status, 0);
    if(WIFSIGNALED(status)) printf(WHITE"\tthe new program was ended by signal %d\n"NONE, WTERMSIG(status));
    check(WIFEXITED(status) && WEXITSTATUS(status) == 0, "a program started with exec runs to its end");
    finish();
}
