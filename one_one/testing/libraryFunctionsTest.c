#define _GNU_SOURCE
#include <signal.h>
#include <sys/wait.h>
#include "../../testing/test_util.h"
#include "../mythread.h"
#include "../lock.h"
#include "colors.h"

#define MODEL "one_one"
//each thread is a kernel thread, so SIGTERM ends the whole process (see expectations.txt)
#define SIGTERM_ENDS_PROCESS 1

#define THREADS 10
#define LIMIT 1000000

volatile int created[THREADS], joined[THREADS], exited[THREADS], after_exit[THREADS];

void mark_created(void *arg){
    created[(long)arg] = 1;
}

//still busy when thread_join is called, so join really has to wait
void slow_thread(void *arg){
    busy(0.05);
    joined[(long)arg] = 1;
}

void thread_exit_function(void *arg){
    exited[(long)arg] = 1;
    thread_exit(NULL);
    after_exit[(long)arg] = 1; //must never run
}

//functions for thread lock test
spinlock test_lock;
unsigned long c1,c2,c;
volatile int lock_done[2];

void f1(void *arg){
    for(int i = 0; i < LIMIT; i++){
        c1++;
        thread_lock(&test_lock);
        c++;
        thread_unlock(&test_lock);
    }
    lock_done[0] = 1;
}

void f2(void *arg){
    for(int i = 0; i < LIMIT; i++){
        c2++;
        thread_lock(&test_lock);
        c++;
        thread_unlock(&test_lock);
    }
    lock_done[1] = 1;
}

volatile unsigned long beats;
void run_forever(void *arg){
    while(1) beats++;
}

void thread_create_test(){
    printf(BYELLOW"\n\ttesting "MODEL" thread_create function:\n"NONE);
    mythread_t threads[THREADS];
    int errors = 0;
    for(long i = 0; i < THREADS; i++){
        if(thread_create(&threads[i], NULL, mark_created, (void *)i) != 0) errors++;
    }
    check(errors == 0, "thread_create reports success");
    check(wait_for_all(created, THREADS, 5), "every created thread runs");
}

void thread_join_test(){
    printf(BYELLOW"\n\ttesting "MODEL" thread_join function:\n"NONE);
    mythread_t threads[THREADS];
    int errors = 0, early = 0;
    for(long i = 0; i < THREADS; i++){
        if(thread_create(&threads[i], NULL, slow_thread, (void *)i) != 0) errors++;
    }
    for(int i = 0; i < THREADS; i++){
        if(thread_join(&threads[i], NULL) != 0) errors++;
        if(!joined[i]) early++;
    }
    printf(WHITE"\tthread_join returned too early for %d of %d threads\n"NONE, early, THREADS);
    check(errors == 0, "thread_create and thread_join report success");
    check(early == 0, "thread_join waits until the thread has finished");
    wait_for_all(joined, THREADS, 5);
}

void thread_exit_test(){
    printf(BYELLOW"\n\ttesting "MODEL" thread_exit function:\n"NONE);
    mythread_t threads[THREADS];
    int continued = 0;
    for(long i = 0; i < THREADS; i++){
        thread_create(&threads[i], NULL, thread_exit_function, (void *)i);
    }
    check(wait_for_all(exited, THREADS, 5), "every thread reaches thread_exit");
    busy(0.1); //time in which a thread could wrongly continue
    for(int i = 0; i < THREADS; i++){
        continued += after_exit[i];
    }
    printf(WHITE"\t%d of %d threads continued after thread_exit\n"NONE, continued, THREADS);
    check(continued == 0, "nothing runs after thread_exit");
}

void thread_lock_test(){
    printf(BYELLOW"\n\ttesting "MODEL" thread_lock unlock functions:\n"NONE);
    mythread_t t1,t2;
    initlock(&test_lock);
    thread_create(&t1, NULL, f1, NULL);
    thread_create(&t2, NULL, f2, NULL);
    thread_join(&t1, NULL);
    thread_join(&t2, NULL);
    //also wait on the flags, so that a broken join does not look like a broken lock
    check(wait_for_all(lock_done, 2, 25), "both threads finish");
    printf(WHITE"\tvalue of c1 = %ld, c2 = %ld, c = %ld\n"NONE, c1, c2, c);
    check(c1 == LIMIT && c2 == LIMIT && c == 2 * LIMIT, "no update is lost under the lock");
}

//runs in its own process, because SIGTERM may end it
void kill_child(){
    mythread_t t;
    thread_create(&t, NULL, run_forever, NULL);
    double end = now() + 2;
    while(!beats && now() < end);
    if(!beats) _exit(2);
    thread_kill(&t, SIGTERM);
    busy(0.1);
    unsigned long seen = beats;
    busy(0.1);
    _exit(beats == seen ? 0 : 3);
}

//must run before any thread is created, so that the child process starts clean
void thread_kill_test(){
    printf(BYELLOW"\n\ttesting "MODEL" thread_kill function with SIGTERM:\n"NONE);
    int status = 0;
    pid_t ended = 0, child = fork();
    if(child == 0) kill_child();
    double end = now() + 5;
    while(child > 0 && ended == 0 && now() < end){
        ended = waitpid(child, &status, WNOHANG);
        usleep(1000);
    }
    if(child > 0 && ended == 0){
        kill(child, SIGKILL);
        waitpid(child, &status, 0);
    }
    if(SIGTERM_ENDS_PROCESS)
        check(ended > 0 && WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM, "SIGTERM ends the process");
    else
        check(ended > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0, "SIGTERM stops only the target thread");
}

int main(){
    printf(BBLUE"<=============== "MODEL" library functions ===============>\n"NONE);
    thread_kill_test();
    thread_create_test();
    thread_join_test();
    thread_exit_test();
    thread_lock_test();
    finish();
}
