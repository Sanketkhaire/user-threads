//User threads must really share several kernel threads. For many_many only.
//A thread that holds a lock is not switched out, so it keeps its kernel thread to itself.
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include "test_util.h"
#include "mythread.h"
#include "lock.h"

spinlock own[3];
volatile int arrived[3], together[3], holding[3], let_go, stop, moved[5], handled;
volatile unsigned long beats;

int count_kernel_threads(){
    int count = 0;
    DIR *dir = opendir("/proc/self/task");
    while(dir && readdir(dir)) count++;
    if(dir) closedir(dir);
    return count;
}

//can only finish if n threads run at the same moment
void meet(long id, int n){
    thread_lock(&own[id]);
    arrived[id] = 1;
    together[id] = wait_for_all(arrived, n, 3);
    thread_unlock(&own[id]);
}
void meet_three(void *arg){ meet((long)arg, 3); }
void meet_two(void *arg){ meet((long)arg, 2); }

void hold(void *arg){
    long id = (long)arg;
    thread_lock(&own[id]);
    holding[id] = 1;
    while(!let_go);
    thread_unlock(&own[id]);
}

void wait_then_meet(void *arg){
    while(!let_go);
    meet((long)arg, 2);
}

void watch_kernel_thread(void *arg){
    int first = gettid();
    while(!stop){
        if(gettid() != first) moved[(long)arg] = 1;
    }
}

void count_beats(void *arg){
    while(1) beats++;
}

void on_signal(int sig){
    handled++;
}

int main(){
    mythread_t t[5], extra;
    for(int i = 0; i < 3; i++) initlock(&own[i]);
    check(mythread_setkthreads(0) == EINVAL && mythread_setkthreads(3) == 0, "the number of kernel threads can be set");

    int before = count_kernel_threads(), wrong = 0;
    for(long i = 0; i < 3; i++){
        thread_create(&t[i], NULL, meet_three, (void *)i);
        wrong += count_kernel_threads() != before + i + 1;
    }
    check(wrong == 0, "each of the first three thread_create() calls starts a kernel thread");
    check(mythread_setkthreads(2) == EBUSY, "but not after the first thread_create()");
    for(int i = 0; i < 3; i++) thread_join(&t[i], NULL);
    check(together[0] && together[1] && together[2], "three threads run at the same moment");

    //two threads share one kernel thread until the other two become free
    for(long i = 0; i < 2; i++) thread_create(&t[i], NULL, hold, (void *)i);
    check(count_kernel_threads() == before + 3, "later calls do not");
    check(wait_for_all(holding, 2, 3), "two kernel threads are kept busy");
    arrived[0] = arrived[1] = 0;
    for(long i = 0; i < 2; i++) thread_create(&t[2 + i], NULL, wait_then_meet, (void *)i);
    busy(0.05);
    let_go = 1;
    for(int i = 0; i < 4; i++) thread_join(&t[i], NULL);
    check(together[0] && together[1], "a free kernel thread takes over a waiting thread");

    for(long i = 0; i < 5; i++) thread_create(&t[i], NULL, watch_kernel_thread, (void *)i);
    check(wait_for_all(moved, 5, 5), "threads move between kernel threads");
    stop = 1;
    for(int i = 0; i < 5; i++) thread_join(&t[i], NULL);

    //a thread that holds a lock cannot receive signals yet, so the queue fills up
    signal(SIGUSR1, on_signal);
    let_go = holding[0] = 0;
    thread_create(&extra, NULL, hold, (void *)0);
    wait_for_all(holding, 1, 3);
    int queued = 0, error;
    while((error = thread_kill(&extra, SIGUSR1)) == 0 && queued < 1000) queued++;
    check(queued == MAX_SIGNALS && error == EAGAIN, "a full signal queue is reported");
    thread_create(&t[0], NULL, count_beats, NULL);
    wait_for_all((volatile int *)&beats, 1, 3);
    check(thread_kill(&t[0], SIGTERM) == 0 && thread_join(&t[0], NULL) == 0, "SIGTERM ends a thread on another kernel thread");
    unsigned long seen = beats;
    busy(0.05);
    check(seen > 0 && beats == seen, "and it does not run again");
    let_go = 1;
    thread_join(&extra, NULL);
    finish();
}
