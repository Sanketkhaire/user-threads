//thread_exit() must end the calling thread only: finished threads must not run again, and running ones must continue.
#define _GNU_SOURCE
#include "test_util.h"
#include "mythread.h"
#include "lock.h"

extern th_linked_list thread_chain;

#define STATUS_TERMINATED 1 //same value in all three models
#define FINISHED 10
#define RUNNING_THREADS 3
volatile int runs[FINISHED];
volatile unsigned long beats[RUNNING_THREADS];
volatile int exiting, stop;

void run_once(void *arg){
    __atomic_add_fetch(&runs[(long)arg], 1, __ATOMIC_SEQ_CST);
}

void keep_running(void *arg){
    while(!stop) beats[(long)arg]++;
}

void leave(void *arg){
    exiting = 1;
    thread_exit(NULL);
}

int count_terminated(){
    int count = 0;
    for(node *n = thread_chain.start; n; n = n->next){
        if(__atomic_load_n(&n->fD->status, __ATOMIC_ACQUIRE) == STATUS_TERMINATED) count++;
    }
    return count;
}

int main(){
    mythread_t finished[FINISHED], running[RUNNING_THREADS], t;
    unsigned long before[RUNNING_THREADS];
    int wrong = 0, stuck = 0;
    for(long i = 0; i < FINISHED; i++) thread_create(&finished[i], NULL, run_once, (void *)i);
    for(int i = 0; i < FINISHED; i++) thread_join(&finished[i], NULL);
    for(long i = 0; i < RUNNING_THREADS; i++) thread_create(&running[i], NULL, keep_running, (void *)i);
    busy(0.1);

    thread_create(&t, NULL, leave, NULL);
    check(wait_for_all(&exiting, 1, 3), "a thread calls thread_exit()");
    thread_join(&t, NULL);
    check(count_terminated() == FINISHED + 1, "only finished threads are marked as terminated, and they stay so");
    for(int i = 0; i < RUNNING_THREADS; i++) before[i] = beats[i];
    busy(0.1);
    for(int i = 0; i < FINISHED; i++) wrong += runs[i] != 1;
    //on a busy computer Linux itself can pause a kernel thread for a while, so allow some time
    double end = now() + 5;
    do{
        stuck = 0;
        for(int i = 0; i < RUNNING_THREADS; i++) stuck += beats[i] == before[i];
    }while(stuck && now() < end);
    check(wrong == 0, "finished threads ran exactly once");
    check(stuck == 0, "running threads continue");

    stop = 1;
    for(int i = 0; i < RUNNING_THREADS; i++) thread_join(&running[i], NULL);
    finish();
}
