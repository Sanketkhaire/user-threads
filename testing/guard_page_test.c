//Writing to the lowest page of a thread's stack must fault, so that a stack overflow cannot go unnoticed.
#define _GNU_SOURCE
#include <signal.h>
#include "test_util.h"
#include "mythread.h"
#include "lock.h"

extern th_linked_list thread_chain;

void spin(void *arg){
    while(1);
}

void on_fault(int sig){
    static const char msg[] = "\tPASS: the guard page stopped the write\n"TEST_FINISHED;
    write(1, msg, sizeof(msg) - 1);
    _exit(0);
}

int main(){
    mythread_t t;
    check(thread_create(&t, NULL, spin, NULL) == 0, "thread created");
    signal(SIGSEGV, on_fault);
    *(volatile char *)thread_chain.start->fD->stack = 1;
    check(0, "the guard page stopped the write");
    finish();
}
