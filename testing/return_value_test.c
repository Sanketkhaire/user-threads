//The value given to thread_exit() must reach thread_join().
#define _GNU_SOURCE
#include "test_util.h"
#include "mythread.h"
#include "lock.h"

int answer = 42;

void give_answer(void *arg){
    thread_exit(&answer);
}

int main(){
    mythread_t t;
    void *result = NULL;
    check(thread_create(&t, NULL, give_answer, NULL) == 0, "thread created");
    check(thread_join(&t, &result) == 0, "thread joined");
    check(result == &answer, "thread_join() receives the value from thread_exit()");
    finish();
}
