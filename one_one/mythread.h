#ifndef ONEONE_MYTHREAD_H
#define ONEONE_MYTHREAD_H

#include <sys/types.h>
#define GUARDPSIZE (getpagesize())
#define DEFAULT_STACKSIZE (4*getpagesize())

typedef unsigned long mythread_t;

struct spinlock;
#include "lock.h"

typedef struct funcDesc{
    void (*fPtr)(void *);
    void *args;
    void *stack;  
    int status; 
    void *retval;   //set by thread_exit, read by thread_join
}funcDesc;

typedef struct thDesc{
    mythread_t tid;
    pid_t pid;
    pid_t ppid;
    pid_t alive;    //kernel thread id while the thread exists, 0 after it has ended. Written by the kernel.
    int joined;     //a thread_join is waiting for this thread
}thDesc;

//linked list node data structure for storing threads created.
typedef struct node{
    thDesc *th;
    funcDesc *fD;
    struct node *next;
}node;

typedef struct linked_list{
    node *start;
    mythread_t count;   //last id given to a thread
}th_linked_list;


void add_thread_to_ll(node* n,thDesc *t, funcDesc *f);
int wrapper(void *arg);
int thread_create(mythread_t *t,void *attr, void *func_ptr, void *args);
int thread_join(mythread_t *t, void **retval);
void thread_exit(void *retval);
int thread_kill(mythread_t *T, int sig);
void thread_lock(struct spinlock* sl);
int thread_unlock(struct spinlock* sl);

#endif
