//The headers must work when they are included first, in any order and more than once.
#pragma GCC diagnostic error "-Wincompatible-pointer-types"
#include "lock.h"
#include "mythread.h"
#include "mythread.h"
#include "test_util.h"

void f(void *arg){
    *(int *)arg = 1;
}

int main(){
    mythread_t t;
    spinlock sl;
    int ran = 0;
    initlock(&sl);
    thread_lock(&sl);
    check(thread_unlock(&sl) == 0, "a lock can be used");
    check(thread_create(&t, NULL, f, &ran) == 0 && thread_join(&t, NULL) == 0 && ran, "a thread can be used");
    finish();
}
