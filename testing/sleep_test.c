//sleep() must last its full time while another thread is running.
#define _GNU_SOURCE
#include "test_util.h"
#include "mythread.h"
#include "lock.h"

void spin(void *arg){
    while(1);
}

int main(){
    mythread_t t;
    check(thread_create(&t, NULL, spin, NULL) == 0, "thread created");
    double start = now();
    sleep(1);
    double elapsed = now() - start;
    printf(WHITE"\tsleep(1) lasted %.4f seconds\n"NONE, elapsed);
    check(elapsed > 0.95, "sleep() lasts its full time");
    finish();
}
