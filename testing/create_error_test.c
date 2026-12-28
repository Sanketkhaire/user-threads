//If the kernel refuses a new kernel thread or timer, thread_create() must return an error, and must work again later.
#define _GNU_SOURCE
#include <errno.h>
#include <sched.h>
#include <stdarg.h>
#include <sys/resource.h>
#include "test_util.h"
#include "mythread.h"

#define ATTEMPTS 5
int refuse, clone_calls;
extern int __clone(int (*fn)(void *), void *stack, int flags, void *arg, ...);

//The library calls this version. All threads share errno, so another thread can set it to 0 before the library reads it.
int clone(int (*fn)(void *), void *stack, int flags, void *arg, ...){
    va_list list;
    va_start(list, arg);
    pid_t *parent_tid = va_arg(list, pid_t *);
    void *tls = va_arg(list, void *);
    pid_t *child_tid = va_arg(list, pid_t *);
    va_end(list);
    clone_calls++;
    if(refuse){
        errno = 0;
        return -1;
    }
    return __clone(fn, stack, flags, arg, parent_tid, tls, child_tid);
}

void f(void *arg){
    (*(int *)arg)++;
}

int count_errors(){
    int errors = 0, unused = 0;
    mythread_t t;
    for(int i = 0; i < ATTEMPTS; i++) errors += thread_create(&t, NULL, f, &unused) != 0;
    return errors;
}

int main(){
    mythread_t t;
    int ran = 0;
#ifndef MYTHREAD_H //many_one does not use clone
    refuse = 1;
    check(count_errors() == ATTEMPTS && clone_calls >= ATTEMPTS, "a refused kernel thread is reported");
    refuse = 0;
#endif
#ifndef ONEONE_MYTHREAD_H //one_one has no timer
    struct rlimit before, none;
    getrlimit(RLIMIT_SIGPENDING, &before);
    none = before;
    none.rlim_cur = 0; //every timer needs one entry of this limit
    setrlimit(RLIMIT_SIGPENDING, &none);
    check(count_errors() == ATTEMPTS, "a refused timer is reported");
    setrlimit(RLIMIT_SIGPENDING, &before);
#endif
    check(thread_create(&t, NULL, f, &ran) == 0 && thread_join(&t, NULL) == 0 && ran == 1, "afterwards threads can be created");
    finish();
}
