//Releasing an inner lock must not break the outer lock. A failure here is a hang, stopped by the time limit in runall.sh.
#define _GNU_SOURCE
#include "test_util.h"
#include "mythread.h"
#include "lock.h"

spinlock outer, inner;
volatile int done[2];

void hold_both(void *arg){
    thread_lock(&outer);
    thread_lock(&inner);
    thread_unlock(&inner);
    busy(0.05);
    thread_unlock(&outer);
    done[0] = 1;
}

void want_outer(void *arg){
    thread_lock(&outer);
    thread_unlock(&outer);
    done[1] = 1;
}

int main(){
    mythread_t t1, t2;
    initlock(&outer);
    initlock(&inner);
    printf(WHITE"\tIf nothing follows this line, the threads are stuck\n"NONE);
    thread_create(&t1, NULL, hold_both, NULL);
    thread_create(&t2, NULL, want_outer, NULL);
    check(wait_for_all(done, 2, 3), "two threads can share nested locks");
    finish();
}
