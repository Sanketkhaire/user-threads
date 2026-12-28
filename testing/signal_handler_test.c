//Signals from outside may arrive at any moment, also while the library switches threads or is inside malloc.
//Their handlers may call nanosleep(), which switches threads as well. Not for one_one, where only Linux switches threads.
#define _GNU_SOURCE
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include "test_util.h"
#include "mythread.h"
#include "lock.h"

#define THREADS 4
volatile int stop, handled, ready, blocked_part_done, wrong_thread, early;
volatile double handled_at, sleep_ended;
char *volatile target_stack;
spinlock sl;

void sleep_in_handler(int sig){
    struct timespec t = {0, 100000};
    handled++;
    nanosleep(&t, NULL);
}

void note_time(int sig){
    if(!handled_at) handled_at = now();
}

void note_thread(int sig){
    char here;
    if(!blocked_part_done) early = 1;
    if(&here > target_stack || &here < target_stack - 4 * getpagesize()) wrong_thread = 1;
    handled++;
}

//sends signals to this program from another process, first after the delay
pid_t send_signals(int sig, int count, useconds_t delay){
    pid_t parent = getpid(), child = fork();
    if(child == 0){
        for(int i = 0; i < count; i++){
            usleep(delay);
            if(kill(parent, sig) == -1) break;
        }
        _exit(0);
    }
    return child;
}

void use_malloc(void *arg){
    while(!stop){
        char *p = malloc(100);
        memset(p, 1, 100);
        free(p);
    }
}

void hold_and_sleep(void *arg){
    thread_lock(&sl);
    ready = 1;
    usleep(1000000);
    sleep_ended = now();
    thread_unlock(&sl);
}

void wait_for_lock(void *arg){
    thread_lock(&sl);
    thread_unlock(&sl);
}

void block_signal(void *arg){
    char here;
    sigset_t set;
    target_stack = &here;
    sigemptyset(&set);
    sigaddset(&set, SIGUSR2);
    sigprocmask(SIG_BLOCK, &set, NULL);
    ready = 1;
    busy(0.1);
    usleep(10000);
    blocked_part_done = 1;
    sigprocmask(SIG_UNBLOCK, &set, NULL);
    double end = now() + 3;
    while(!handled && now() < end);
}

void spin(void *arg){
    while(!stop);
}

int main(){
    mythread_t t[THREADS];
    initlock(&sl);

    signal(SIGUSR1, sleep_in_handler);
    for(int i = 0; i < THREADS; i++) thread_create(&t[i], NULL, use_malloc, NULL);
    pid_t sender = send_signals(SIGUSR1, 1000000, 300);
    busy(2);
    kill(sender, SIGKILL);
    waitpid(sender, NULL, 0);
    stop = 1;
    for(int i = 0; i < THREADS; i++) thread_join(&t[i], NULL);
    printf(WHITE"\t%d signals handled\n"NONE, handled);
    check(handled > 100, "handlers that sleep do not disturb the threads");

    //Ctrl-C must work at any time, so signals must not wait until the threads continue
    signal(SIGUSR1, note_time);
    thread_create(&t[0], NULL, hold_and_sleep, NULL);
    sender = send_signals(SIGUSR1, 1, 200000);
    thread_join(&t[0], NULL);
    check(handled_at && handled_at < sleep_ended, "a signal is handled while all threads are waiting");
    waitpid(sender, NULL, 0);

    handled_at = ready = 0;
    thread_create(&t[0], NULL, hold_and_sleep, NULL);
    wait_for_all(&ready, 1, 3);
    for(int i = 1; i < THREADS; i++) thread_create(&t[i], NULL, wait_for_lock, NULL);
    sender = send_signals(SIGUSR1, 1, 200000);
    thread_lock(&sl);
    thread_unlock(&sl);
    check(handled_at && handled_at < sleep_ended, "a signal is handled while the other threads wait for a lock");
    for(int i = 0; i < THREADS; i++) thread_join(&t[i], NULL);
    waitpid(sender, NULL, 0);

    //thread_kill() is for one thread. If that thread blocks the signal, no other thread may get it.
    handled = ready = stop = 0;
    signal(SIGUSR2, note_thread);
    thread_create(&t[0], NULL, block_signal, NULL);
    thread_create(&t[1], NULL, spin, NULL);
    wait_for_all(&ready, 1, 3);
    check(thread_kill(&t[0], SIGUSR2) == 0, "a signal is sent to a thread that blocks it");
    thread_join(&t[0], NULL);
    stop = 1;
    thread_join(&t[1], NULL);
    check(!early && handled == 1, "it is handled once, after the thread unblocks it");
    check(!wrong_thread, "and by that thread");
    finish();
}
