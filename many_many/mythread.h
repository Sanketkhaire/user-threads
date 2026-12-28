#ifndef MNMYTHREAD_H
#define MNMYTHREAD_H

#include <sys/types.h>
#include <signal.h>
#include <ucontext.h>
#define GUARDPSIZE (getpagesize())
#define DEFAULT_STACKSIZE (4*getpagesize())
#define MAX_SIGNALS 50
#define MAX_KTHREADS 64
#ifndef DEFAULT_KTHREADS
#define DEFAULT_KTHREADS 3
#endif

enum threadState{RUNNABLE,TERMINATED,RUNNING,EMBRYO,WAITING};

typedef unsigned long mythread_t;

struct spinlock;
#include "lock.h"

typedef struct funcDesc{
    void (*fPtr)(void *);
    void *args;
    void *stack;  
    int status;             //changed only while holding the list lock
    void *retval;           //set by thread_exit, read by thread_join
}funcDesc;

typedef struct thDesc{
    mythread_t tid;
    pid_t kid;              //kernel thread that runs this thread now, 0 if none
    int signalArr[MAX_SIGNALS];
    int sigIndex;
    ucontext_t myContext;
    sigset_t startMask;     //signals that are blocked when the thread starts, as in the thread that created it
    int nextStatus;         //status that the scheduler sets after it has saved the thread
    int stop;               //set by thread_kill(SIGTERM) while the thread is running
    int lockDepth;          //held locks and unfinished pauses. The timer stays blocked while this is above 0
    struct node *waitFor;   //the thread to join, or NULL
    int joined;             //a thread_join is waiting for this thread
    double wakeTime;        //when sleep ends, 0 if the thread is not sleeping
}thDesc;

//linked list node data structure for storing threads created.
typedef struct node{
    thDesc *th;
    funcDesc *fD;
    struct node *next;
}node;


//actual linked list structure enclosing head and tail pointer.
typedef struct linked_list{
    node *start;
    node *end;
    mythread_t count;       //threads created so far
}th_linked_list;

//Everything in here is used only by the kernel thread itself, except the fields that new_kthread sets.
typedef struct kthread{
    pid_t kid;              //Written by the kernel before the thread starts. 0 if it did not start or has ended.
    int timer;              //sends SIGALRM to this kernel thread only, -1 if it could not be created
    void *stack;
    node *current;          //user thread that is running here, NULL in the scheduler
    thDesc self;            //lock owner id and lockDepth of the scheduler
    sigset_t idleMask;      //signals that are blocked while no thread is ready
    ucontext_t scheduler_context;
    struct kthread *next;
}kthread;

typedef struct klinked_list{
    kthread *start;
    int count;              //kernel threads that run user threads
    int max_kernel_threads;
}kth_linked_list;

thDesc *current_thDesc();
void give_way(const sigset_t *mask);
int mythread_setkthreads(int no_of_kernel_threads);
int thread_create(mythread_t *t,void *attr, void *func_ptr, void *args);
int thread_join(mythread_t *t, void **retval);
void thread_exit(void *retval);
int thread_kill(mythread_t *T, int sig);
void thread_lock(struct spinlock *sl);
int thread_unlock(struct spinlock *sl);

#endif
