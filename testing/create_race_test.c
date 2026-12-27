//Very short threads on a single CPU: a new thread often runs before thread_create() has returned.
#define _GNU_SOURCE
#include <sched.h>
#include "test_util.h"
#include "mythread.h"
#include "lock.h"

#define COUNT 3000
volatile int ran[COUNT];

void mark(void *arg){
    ran[(long)arg] = 1;
}

int main(){
    cpu_set_t one;
    CPU_ZERO(&one);
    CPU_SET(0, &one);
    check(sched_setaffinity(0, sizeof(one), &one) == 0, "limited to one CPU");

    mythread_t t;
    int errors = 0;
    for(long i = 0; i < COUNT; i++){
        if(thread_create(&t, NULL, mark, (void *)i) != 0) errors++;
    }
    check(errors == 0, "3000 short threads created");
    check(wait_for_all(ran, COUNT, 5), "every thread ran");
    finish();
}
