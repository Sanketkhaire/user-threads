#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <errno.h>
#include <time.h>
#include <ucontext.h>
#include "mythread.h"
#include "lock.h"

#define TIME_SLICE 200      //microseconds
#define IDLE_TIME 1000000   //nanoseconds

enum threadState{RUNNABLE,TERMINATED,RUNNING,EMBRYO,WAITING};

//[scheduler] -> [main] -> [t1] -> [t2] ...
th_linked_list thread_chain;

//main already has a stack, so it only needs a node
static thDesc main_th = {.tid = 1};
static funcDesc main_fD = {.status = RUNNING};
static node main_node = {&main_th, &main_fD, NULL};

node* running_thread = &main_node;

//protects thread_chain
static spinlock lock = {0, -1};

void traverse(){
    //printf("jjj\n");
    node *n = thread_chain.start;
    while(n){
        printf("%lu is tid status : %d count : %lu\n",n->th->tid,n->fD->status,thread_chain.count);
        n = n->next;
    }
}

static double now(){
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

//Sends the signals that thread_kill queued while this thread was not running.
//A handler may switch threads or unblock the timer, so take one signal at a time and block again.
static void deliver_signals(node *self){
    thDesc *t = self->th;
    while(t->sigIndex > 0){
        int sig = t->signalArr[0];
        t->sigIndex--;
        memmove(t->signalArr, t->signalArr + 1, t->sigIndex * sizeof(int));
        tgkill(t->pid, t->kid, sig);
        blockSignal();
    }
}

//Gives up the CPU and returns when the scheduler picks this thread again.
//SIGALRM must be blocked in every switch. Otherwise the timer could fire halfway through and save the wrong context.
void switch_to_scheduler(){
    node *self = running_thread;
    if(!thread_chain.start) return;
    //WAITING and TERMINATED must stay as they are
    if(self->fD->status == RUNNING) self->fD->status = RUNNABLE;
    swapcontext(&self->th->myContext, &thread_chain.start->th->myContext);
    deliver_signals(self);
}

//The kernel blocks SIGALRM while this runs, and restores the thread's registers and signal mask when it returns.
static void sig_handler(int sig){
    int saved = errno;
    (void)sig;
    switch_to_scheduler();
    errno = saved;
}

//first function of every thread. The thread starts with SIGALRM blocked.
static void wrapper(){
    node *self = running_thread;
    deliver_signals(self);
    unblockSignal();
    self->fD->fPtr(self->fD->args);
    thread_exit(NULL);
}

static int is_ready(node *n, double time){
    if(n->fD->status == RUNNABLE) return 1;
    if(n->fD->status != WAITING) return 0;
    if(n->th->waitFor) return n->th->waitFor->fD->status == TERMINATED;
    return time >= n->th->wakeTime;
}

//Round robin over main and all threads. Runs on its own stack, always with SIGALRM blocked.
static void scheduler(){
    node *self = thread_chain.start;
    node *last = &main_node;
    while(1){
        node *n = last, *next = NULL;
        int alive = 0;
        double time = now();
        do{
            n = n->next ? n->next : &main_node;
            if(n->fD->status != TERMINATED) alive = 1;
            if(is_ready(n, time)) next = n;
        }while(!next && n != last);

        if(next){
            last = next;
            next->fD->status = RUNNING;
            running_thread = next;
            ualarm(TIME_SLICE, 0);
            swapcontext(&self->th->myContext, &next->th->myContext);
            running_thread = self;
        }
        else if(alive){
            //all threads are waiting
            struct timespec idle = {0, IDLE_TIME};
            syscall(SYS_nanosleep, &idle, NULL);
        }
        else exit(0); //main has called thread_exit and every thread has ended
    }
}

static int prepare_context(ucontext_t *context, char *stack, void (*entry)()){
    if(getcontext(context) == -1) return -1;
    context->uc_stack.ss_sp = stack;
    context->uc_stack.ss_size = DEFAULT_STACKSIZE;
    context->uc_link = NULL;
    makecontext(context, entry, 0);
    return 0;
}

//Creates a node with its own stack that will start in entry. Returns NULL on failure.
//The caller holds the lock, so SIGALRM is blocked in the saved context too.
static node *new_node(void (*entry)()){
    size_t size = GUARDPSIZE + DEFAULT_STACKSIZE;
    char *new_stack = mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_STACK,-1,0);
    if(new_stack == MAP_FAILED) return NULL;

    //the stack grows down, so an overflow runs into this page and faults
    int guarded = mprotect(new_stack,GUARDPSIZE,PROT_NONE) == 0;
    thDesc *t = (thDesc *)calloc(1,sizeof(thDesc));
    funcDesc *f = (funcDesc *)calloc(1,sizeof(funcDesc));
    node *newNode = (node *)calloc(1,sizeof(node));
    if(!guarded || !t || !f || !newNode || prepare_context(&t->myContext, new_stack + GUARDPSIZE, entry) == -1){
        free(t);
        free(f);
        free(newNode);
        munmap(new_stack,size);
        return NULL;
    }
    f->stack = new_stack;
    f->status = RUNNABLE;
    newNode->th = t;
    newNode->fD = f;
    return newNode;
}

//the caller holds the lock
static void add_thread_to_ll(node *newNode){
    newNode->th->pid = getpid();
    newNode->th->ppid = getppid();
    newNode->th->kid = getpid();
    newNode->th->tid = thread_chain.count++;
    if(thread_chain.end) thread_chain.end->next = newNode;
    else thread_chain.start = newNode;
    thread_chain.end = newNode;
}

//The caller has paused switching. The scheduler and main are never removed, so there is always a previous node.
//The scheduler only remembers the thread it ran last. That is the caller, so it cannot be the removed one.
static void remove_and_free(node *old){
    node *previous = thread_chain.start;
    while(previous->next != old) previous = previous->next;
    previous->next = old->next;
    if(thread_chain.end == old) thread_chain.end = previous;
    munmap(old->fD->stack,GUARDPSIZE + DEFAULT_STACKSIZE);
    free(old->th);
    free(old->fD);
    free(old);
}

//The caller has paused switching. If the thread was waiting in thread_join, its target can be joined again.
static void mark_ended(node *n){
    if(n->th->waitFor) n->th->waitFor->th->joined = 0;
    n->fD->status = TERMINATED;
}

//Runs in the first thread_create: adds the scheduler and main, and starts the timer. The caller holds the lock.
static int init(){
    if(thread_chain.start) return 0;
    node *sched = new_node(scheduler);
    if(!sched) return ENOMEM;
    sched->th->lockDepth = 1; //never let release unblock SIGALRM in the scheduler
    add_thread_to_ll(sched);
    add_thread_to_ll(&main_node);

    struct sigaction action = {0};
    action.sa_handler = sig_handler;
    action.sa_flags = SA_RESTART;
    sigaction(SIGALRM, &action, NULL);
    ualarm(TIME_SLICE, 0);
    return 0;
}

//Finds a thread made by thread_create, so never the scheduler or main.
//The caller has paused switching. Otherwise another thread could free the node.
static node *find_thread(mythread_t id){
    node *n = thread_chain.start ? main_node.next : NULL;
    while(n && n->th->tid != id){
        n = n->next;
    }
    return n;
}

//Returns 0, or ENOMEM.
int thread_create(mythread_t *tt,void *attr, void *func_ptr, void *arg){
    (void)attr;
    //the lock also keeps the timer from switching threads inside malloc
    acquire(&lock);
    node *newNode = init() == 0 ? new_node(wrapper) : NULL;
    if(newNode){
        newNode->fD->fPtr = func_ptr;
        newNode->fD->args = arg;
        add_thread_to_ll(newNode);
        *tt = newNode->th->tid;
    }
    release(&lock);
    return newNode ? 0 : ENOMEM;
}

//Waits for the thread, passes back its return value and frees its memory, so each thread can be joined once.
//Returns 0, ESRCH for an unknown or already joined thread, EINVAL if another thread is joining it,
//or EDEADLK if a thread joins itself.
int thread_join(mythread_t *t, void **retval){  
    int error = 0;
    pause_switching();
    node *self = running_thread;
    node *target = find_thread(*t);
    if(!target) error = ESRCH;
    else if(target == self) error = EDEADLK;
    else if(target->th->joined) error = EINVAL;
    else{
        target->th->joined = 1; //nobody else will free it now
        while(target->fD->status != TERMINATED){
            self->th->waitFor = target;
            self->fD->status = WAITING;
            switch_to_scheduler();
        }
        self->th->waitFor = NULL;
        if(retval) *retval = target->fD->retval;
        remove_and_free(target);
    }
    resume_switching();
    return error;
}

//Ends the calling thread and never returns. If main calls it, the other threads keep running.
void thread_exit(void *retval){
    if(!thread_chain.start) exit(0);
    pause_switching();
    running_thread->fD->retval = retval;
    mark_ended(running_thread);
    switch_to_scheduler();
}

//Returns 0, ESRCH if the thread is unknown or has ended, EINVAL for an invalid signal,
//or EAGAIN if too many signals are already waiting for the thread.
//TERM ends only the target thread. KILL, STOP, CONT and INT go to the whole process at once.
//Other signals are sent when the target thread runs next.
int thread_kill(mythread_t *t, int sig){
    if(sig < 0 || sig > SIGRTMAX) return EINVAL;
    int error = 0;
    pause_switching();
    node *target = find_thread(*t);
    thDesc *th = target ? target->th : NULL;
    if(!target || target->fD->status == TERMINATED) error = ESRCH;
    else if(sig == SIGTERM){
        if(target == running_thread) thread_exit(NULL);
        mark_ended(target);
    }
    else if(sig == 0 || sig == SIGKILL || sig == SIGSTOP || sig == SIGCONT || sig == SIGINT || target == running_thread){
        if(tgkill(th->pid, th->kid, sig) == -1) error = errno;
    }
    else if(th->sigIndex == MAX_SIGNALS) error = EAGAIN;
    else th->signalArr[th->sigIndex++] = sig;
    resume_switching();
    return error;
}

//The timer would interrupt the normal sleep functions, and they would stop all threads.
//These versions replace them: only the calling thread waits, always for the full time.
int nanosleep(const struct timespec *req, struct timespec *rem){
    if(!thread_chain.start) return syscall(SYS_nanosleep, req, rem);
    if(req->tv_sec < 0 || req->tv_nsec < 0 || req->tv_nsec > 999999999){
        errno = EINVAL;
        return -1;
    }
    double end = now() + req->tv_sec + req->tv_nsec / 1e9;
    pause_switching();
    node *self = running_thread;
    do{
        self->th->waitFor = NULL;
        self->th->wakeTime = end;
        self->fD->status = WAITING;
        switch_to_scheduler();
    }while(now() < end);
    resume_switching();
    return 0;
}

unsigned int sleep(unsigned int seconds){
    struct timespec t = {seconds, 0}, left = {0, 0};
    return nanosleep(&t, &left) == 0 ? 0 : left.tv_sec;
}

int usleep(useconds_t microseconds){
    struct timespec t = {microseconds / 1000000, microseconds % 1000000 * 1000};
    return nanosleep(&t, NULL);
}

void thread_lock(struct spinlock *t){
    acquire(t);
}

//Returns 0, or EPERM if the calling thread does not own the lock. The lock then stays as it is.
int thread_unlock(struct spinlock *t){
    return release(t);
}

//If the timer switched threads halfway through the C library's malloc, the next thread could corrupt its data.
//These versions replace it: they pause switching and call the original functions.
extern void *__libc_malloc(size_t size);
extern void *__libc_calloc(size_t count, size_t size);
extern void *__libc_realloc(void *old, size_t size);
extern void __libc_free(void *old);

void *malloc(size_t size){
    pause_switching();
    void *result = __libc_malloc(size);
    resume_switching();
    return result;
}

void *calloc(size_t count, size_t size){
    pause_switching();
    void *result = __libc_calloc(count, size);
    resume_switching();
    return result;
}

void *realloc(void *old, size_t size){
    pause_switching();
    void *result = __libc_realloc(old, size);
    resume_switching();
    return result;
}

void free(void *old){
    pause_switching();
    __libc_free(old);
    resume_switching();
}

/*
int main(){
    initlock(&lock);
    thread_chain.start = NULL;
    thread_chain.end = NULL;
    thread_chain.count = 0;
    int *ret = (int *)malloc(sizeof(int));
    void** re;
    mythread_t t,k;
    mythread_t arr[1000];

    thread_create(&t,NULL, f,NULL);
    thread_create(&k,NULL, g,NULL);
    
    for(int i = 0; i < 1000; i++){
        thread_create(&arr[i],NULL,g,NULL);
    }
    
    printf("jjjjjppp");
    //thread_join(&t,re);
    sleep(2);

    // thread_kill(&t,SIGTERM);
    // printf("hey");
    
    // sleep(10);
    // // exit(1);
    // thread_kill(&t,SIGCONT);    
    /*sleep(2);
    thread_kill(&t,SIGSTOP);
    printf("No");
    thread_kill(&t,SIGCONT);
    sleep(4);
    printf("\n%d is ",sanket.result);
    //thread_kill(&t, SIGKILL);
    printf("i am out\n");
    // while(1)
    sleep(50);
    // while(1){
    //     printf("Hello in main:");
    //     sleep(1);
    // }
    // while(1)
    sleep(15);
    printf("ouuuuut\n");
    // while(1);
    // while(1){
    // printf("i poiu\n");
    // sleep(10);
    // }
    return 0;
}*/
