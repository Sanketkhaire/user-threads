//Only the thread that took a lock may release it. thread_unlock() must refuse everyone else.
#define _GNU_SOURCE
#include <errno.h>
#include "test_util.h"
#include "mythread.h"
#include "lock.h"

spinlock lock;
volatile int locked, in_critical_part, overlap;

void owner(void *arg){
    thread_lock(&lock);
    in_critical_part = 1;
    locked = 1;
    usleep(100000);
    in_critical_part = 0;
    thread_unlock(&lock);
}

void other(void *arg){
    thread_lock(&lock);
    if(in_critical_part) overlap = 1;
    thread_unlock(&lock);
}

int main(){
    mythread_t t, u;
    initlock(&lock);
    check(thread_unlock(&lock) == EPERM, "a free lock cannot be released");
    thread_create(&t, NULL, owner, NULL);
    check(wait_for_all(&locked, 1, 3), "the owner has the lock");
    check(thread_unlock(&lock) == EPERM, "another thread cannot release it");
    thread_create(&u, NULL, other, NULL);
    thread_join(&u, NULL);
    thread_join(&t, NULL);
    check(!overlap, "the lock still protected its owner");
    thread_lock(&lock);
    check(thread_unlock(&lock) == 0, "the owner can release it");
    finish();
}
