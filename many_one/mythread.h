
#ifndef MYTHREAD_H
#define MYTHREAD_H

#include <sys/types.h>
#include <signal.h>
#include <ucontext.h>
#define GUARDPSIZE (getpagesize())
#define DEFAULT_STACKSIZE (4*getpagesize())
#define MAX_SIGNALS 50



typedef unsigned long mythread_t;

struct spinlock;
#include "lock.h"

typedef struct funcDesc{
    void (*fPtr)(void *);
    void *args;
    void *stack;  
    int status; 
    void *retval;       //set by thread_exit, read by thread_join
}funcDesc;

typedef struct thDesc{
    mythread_t tid;
    pid_t pid;
    pid_t ppid;
    mythread_t kid;
    int signalArr[MAX_SIGNALS];
    int sigIndex;
    ucontext_t myContext;
    sigset_t startMask;     //signals that are blocked when the thread starts, as in the thread that created it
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
    mythread_t count;       //next id
}th_linked_list;


void switch_to_scheduler(const sigset_t *mask);
int thread_create(mythread_t *t,void *attr, void *func_ptr, void *args);
int thread_join(mythread_t *t, void **retval);
void thread_exit(void *retval);
int thread_kill(mythread_t *t, int sig);
void thread_lock(struct spinlock *sl);
int thread_unlock(struct spinlock *sl);

#endif
