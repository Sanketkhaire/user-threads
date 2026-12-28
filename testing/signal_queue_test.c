//Signals queued for a waiting thread must never be written past the end of its queue. For many_one only.
#define _GNU_SOURCE
#include <signal.h>
#include "test_util.h"
#include "mythread.h"
#include "lock.h"

extern th_linked_list thread_chain;

void spin(void *arg){
    while(1);
}

int main(){
    mythread_t t;
    sigset_t timer;
    sigemptyset(&timer);
    sigaddset(&timer, SIGALRM);
    signal(SIGUSR2, SIG_IGN);
    check(thread_create(&t, NULL, spin, NULL) == 0, "thread created");
    sigprocmask(SIG_BLOCK, &timer, NULL); //stop switching, so that the signals stay queued

    node *n = thread_chain.start;
    while(n && n->th->tid != t) n = n->next;
    check(n != NULL, "thread found in the list");
    if(!n) finish();

    int limit = sizeof(n->th->signalArr) / sizeof(n->th->signalArr[0]);
    int before = n->th->sigIndex, ok = 1;
    for(int i = 0; ok && i < limit + 10; i++){
        thread_kill(&t, SIGUSR2);
        int after = n->th->sigIndex;
        //an overflow overwrites sigIndex itself, so it jumps backwards or past the limit
        ok = after >= before && after <= limit;
        if(!ok) printf(WHITE"\tsignal %d changed sigIndex from %d to %d\n"NONE, i + 1, before, after);
        before = after;
    }
    check(ok, "a full signal queue is not overrun");
    finish();
}
