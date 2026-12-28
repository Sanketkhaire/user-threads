//thread_join() must free the thread's memory. Each thread can be joined once, and every thread has its own id.
#define _GNU_SOURCE
#include <errno.h>
#include "test_util.h"
#include "mythread.h"
#include "lock.h"

#define ROUNDS 100
#define BATCH 50
#define WARM_UP 10      //rounds before the first measurement
#define MAX_GROWTH 10   //MB. Without free the test needs far more.
mythread_t ids[ROUNDS * BATCH];
mythread_t target;
volatile int results[2];

void use_stack(void *arg){
    volatile char data[4096];  //a stack has only four pages
    for(int i = 0; i < (int)sizeof(data); i += 1024) data[i] = 1;
}

void wait_a_moment(void *arg){
    usleep(200000);
}

void join_target(void *arg){
    results[(long)arg] = thread_join(&target, NULL);
}

//memory in use, in MB
double memory(){
    long all = 0, resident = 0;
    FILE *f = fopen("/proc/self/statm", "r");
    if(!f || fscanf(f, "%ld %ld", &all, &resident) != 2) check(0, "/proc/self/statm can be read");
    if(f) fclose(f);
    return resident * (sysconf(_SC_PAGESIZE) / 1048576.0);
}

int main(){
    int errors = 0, same = 0;
    double before = 0;
    for(int round = 0; round < ROUNDS; round++){
        mythread_t *batch = ids + round * BATCH;
        if(round == WARM_UP) before = memory();
        for(int i = 0; i < BATCH; i++) errors += thread_create(&batch[i], NULL, use_stack, NULL) != 0;
        for(int i = 0; i < BATCH; i++) errors += thread_join(&batch[i], NULL) != 0;
    }
    double growth = memory() - before;
    printf("\tmemory growth: %.1f MB\n", growth);
    check(errors == 0, "all threads were created and joined");
    check(growth < MAX_GROWTH, "joined threads give their memory back");
    for(int i = 0; i < ROUNDS * BATCH; i++){
        for(int j = 0; j < i; j++) same += ids[i] == ids[j];
    }
    check(same == 0, "no id was used twice");
    check(thread_join(&ids[0], NULL) == ESRCH, "a thread cannot be joined again");
    check(thread_kill(&ids[0], 0) == ESRCH, "a joined thread cannot get signals");

    mythread_t joiners[2];
    thread_create(&target, NULL, wait_a_moment, NULL);
    for(long i = 0; i < 2; i++) thread_create(&joiners[i], NULL, join_target, (void *)i);
    for(int i = 0; i < 2; i++) thread_join(&joiners[i], NULL);
    check((results[0] == 0) != (results[1] == 0), "only one of two threads can join the same thread");
    finish();
}
