//If a thread is ended while it waits in thread_join(), its target must still be joinable.
//Not for one_one, where SIGTERM ends the whole process.
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include "test_util.h"
#include "mythread.h"
#include "lock.h"

mythread_t target;
volatile int joining, stop;

void run_until_stop(void *arg){
    while(!stop) usleep(1000);
    thread_exit((void *)42);
}

void join_target(void *arg){
    joining = 1;
    thread_join(&target, NULL);
}

int main(){
    mythread_t joiner;
    void *value = NULL;
    thread_create(&target, NULL, run_until_stop, NULL);
    thread_create(&joiner, NULL, join_target, NULL);
    check(wait_for_all(&joining, 1, 3), "the joiner has started");
    busy(0.05);
    check(thread_join(&target, NULL) == EINVAL, "a second joiner is refused");
    check(thread_kill(&joiner, SIGTERM) == 0, "the joiner is ended");
    check(thread_join(&joiner, NULL) == 0, "the joiner can be joined");
    stop = 1;
    check(thread_join(&target, &value) == 0 && value == (void *)42, "the target can be joined by another thread");
    finish();
}
