#define _GNU_SOURCE
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <linux/sched.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <syscall.h>
#include <sys/wait.h>
#include <errno.h>
#include <limits.h>
#include <linux/futex.h>
#include "mythread.h"
#include "lock.h"

th_linked_list thread_chain;

//protects thread_chain
static struct spinlock test = {0, -1};

static int unfinished;      //threads that have not called thread_exit

enum threadState{RUNNABLE,TERMINATED,RUNNING,EMBRYO,WAITING};


void traverse(){
    node *n = thread_chain.start;
    while(n){
        if(!n->th)
            printf("lok\n");
        printf("%lu is tid \n",n->th->tid); 
        printf("%d is status\n",n->fD->status); 
        printf("kernel id is : %d\n",n->th->alive);
        n=n->next;
    }
    return;
}

//For a system call that has just failed. All threads share errno, so another thread may have set it to 0 meanwhile.
static int last_error(){
    int error = errno;
    return error ? error : EAGAIN;
}

//one thread less to wait for. main may be waiting in thread_exit.
static void count_ended(){
    if(__atomic_sub_fetch(&unfinished, 1, __ATOMIC_ACQ_REL) == 0)
        syscall(SYS_futex, &unfinished, FUTEX_WAKE, INT_MAX, NULL, NULL, 0);
}

int wrapper(void *arg){
    node *n ;
    n = (node*)arg;
	n->fD->fPtr(n->fD->args);
    thread_exit(NULL);
	return 0;
}

void add_thread_to_ll(node* newNode,thDesc *t, funcDesc *f){
    newNode->th = t;
    newNode->fD = f;
    acquire(&test);
    newNode->next = thread_chain.start;
    thread_chain.start = newNode;
    release(&test);
    return;
}

static void remove_thread_from_ll(node *old){
    acquire(&test);
    node **link = &thread_chain.start;
    while(*link && *link != old){
        link = &(*link)->next;
    }
    if(*link) *link = old->next;
    release(&test);
}

//the thread has ended or never started, and is no longer in the list
static void free_node(node *old){
    munmap(old->fD->stack,GUARDPSIZE + DEFAULT_STACKSIZE);
    free(old->th);
    free(old->fD);
    free(old);
}

//Finds a thread by the id that thread_create gave to the caller.
//The caller holds the lock. After it is released, only the thread itself or its joiner may use the node.
static node *find_thread(mythread_t id){
    node *n = thread_chain.start;
    while(n && n->th->tid != id){
        n = n->next;
    }
    //tid is 0 while thread_create is still working on the node
    return id ? n : NULL;
}

//finds the calling thread
static node *find_self(){
    pid_t self = gettid();
    acquire(&test);
    node *n = thread_chain.start;
    while(n && __atomic_load_n(&n->th->alive, __ATOMIC_ACQUIRE) != self){
        n = n->next;
    }
    release(&test);
    return n;
}

//Returns 0, or an error number such as ENOMEM or EAGAIN.
int thread_create(mythread_t *tt,void *attr, void *func_ptr, void *arg){
    size_t size = GUARDPSIZE + DEFAULT_STACKSIZE;
    char *new_stack = mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_STACK,-1,0);
    if(new_stack == MAP_FAILED) return ENOMEM;

    //the stack grows down, so an overflow runs into this page and faults
    int guarded = mprotect(new_stack,GUARDPSIZE,PROT_NONE) == 0;
    thDesc *t = (thDesc *)calloc(1,sizeof(thDesc));
    funcDesc *f = (funcDesc *)calloc(1,sizeof(funcDesc));
    node *newNode = (node *)calloc(1,sizeof(node));
    if(!guarded || !t || !f || !newNode){
        free(t);
        free(f);
        free(newNode);
        munmap(new_stack,size);
        return ENOMEM;
    }
    f->fPtr = func_ptr;
    f->args = arg;
    f->stack = new_stack;
    f->status = RUNNING;
    t->pid = getpid();
    t->ppid = getppid();

    //The node must be complete and listed before clone, because the new thread uses it at once.
    add_thread_to_ll(newNode,t,f);
    __atomic_add_fetch(&unfinished, 1, __ATOMIC_ACQ_REL);

    //The kernel writes the thread's id to alive before the thread starts (PARENT_SETTID).
    //When the thread has ended it sets alive to 0 and wakes thread_join (CHILD_CLEARTID).
    int kid = clone(wrapper, new_stack+size,CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD |CLONE_SYSVSEM|CLONE_PARENT_SETTID|CLONE_CHILD_CLEARTID, (void*)newNode, &t->alive, NULL, &t->alive);
    if(kid == -1){
        int error = last_error();
        count_ended();
        remove_thread_from_ll(newNode);
        free_node(newNode);
        return error;
    }

    //Our own number, because the kernel gives the ids of ended threads to new ones.
    //From here on other threads can find, join and free the node, so do not use it after release.
    acquire(&test);
    mythread_t id = ++thread_chain.count;
    t->tid = id;
    release(&test);
    *tt = id;
    return 0;
}

//Waits for the thread, passes back its return value and frees its memory, so each thread can be joined once.
//Returns 0, ESRCH for an unknown or already joined thread, EINVAL if another thread is joining it,
//or EDEADLK if a thread joins itself.
int thread_join(mythread_t *t, void **retval){  
    int error = 0;
    acquire(&test);
    node *target = find_thread(*t);
    if(!target) error = ESRCH;
    else if(__atomic_load_n(&target->th->alive, __ATOMIC_ACQUIRE) == gettid()) error = EDEADLK;
    else if(target->th->joined) error = EINVAL;
    else target->th->joined = 1; //nobody else will free it now
    release(&test);
    if(error) return error;

    //FUTEX_WAIT sleeps only if alive still equals id. It can also return early, so always check again.
    pid_t *alive = &target->th->alive, id;
    while((id = __atomic_load_n(alive, __ATOMIC_ACQUIRE)) != 0){
        syscall(SYS_futex,alive,FUTEX_WAIT,id,NULL,NULL,0);
    }

    //alive is 0, so the kernel has ended the thread and its stack is not used any more
    if(retval) *retval = target->fD->retval;
    remove_thread_from_ll(target);
    free_node(target);
    return 0;
}

//Ends the calling thread and never returns. If main calls it, the program ends after the last thread.
void thread_exit(void *retval){
    node *self = find_self();
    if(!self){
        //main has no node. exit also writes out what printf still holds back.
        int left;
        while((left = __atomic_load_n(&unfinished, __ATOMIC_ACQUIRE)) != 0)
            syscall(SYS_futex, &unfinished, FUTEX_WAIT, left, NULL, NULL, 0);
        exit(0);
    }
    self->fD->retval = retval;
    //with the lock, so that thread_kill cannot signal a kernel id that is no longer ours
    acquire(&test);
    __atomic_store_n(&self->fD->status, TERMINATED, __ATOMIC_RELEASE);
    release(&test);
    count_ended();
    syscall(SYS_exit,EXIT_SUCCESS);
}

//Returns 0, ESRCH if the thread is unknown or has ended, or EINVAL for an invalid signal.
//The default action of KILL, TERM, STOP and most other signals applies to the whole process.
int thread_kill(mythread_t *t, int sig){
    int error = 0, to_self = 0;
    acquire(&test);
    node *target = find_thread(*t);
    if(!target || target->fD->status == TERMINATED) error = ESRCH;
    else if(target->th->alive == gettid()) to_self = 1;
    //the target needs the lock to end, so its kernel id is still valid here
    else if(tgkill(target->th->pid,target->th->alive,sig) == -1) error = last_error();
    release(&test);
    //not while holding the lock, because the signal handler runs right here
    if(to_self && tgkill(getpid(),gettid(),sig) == -1) error = last_error();
    return error;
}


void thread_lock(struct spinlock* sl){
    acquire(sl);
    return;
}

//Returns 0, or EPERM if the calling thread does not own the lock. The lock then stays as it is.
int thread_unlock(struct spinlock* sl){
    return release(sl);
}

//The C library does not know about our threads, so its malloc does not protect itself against them.
//These versions replace it: they let in one thread at a time and call the original functions.
extern void *__libc_malloc(size_t size);
extern void *__libc_calloc(size_t count, size_t size);
extern void *__libc_realloc(void *old, size_t size);
extern void __libc_free(void *old);

static int malloc_busy;

static void enter_malloc(){
    while(__atomic_exchange_n(&malloc_busy, 1, __ATOMIC_ACQUIRE) != 0) sched_yield();
}

static void leave_malloc(){
    __atomic_store_n(&malloc_busy, 0, __ATOMIC_RELEASE);
}

void *malloc(size_t size){
    enter_malloc();
    void *result = __libc_malloc(size);
    leave_malloc();
    return result;
}

void *calloc(size_t count, size_t size){
    enter_malloc();
    void *result = __libc_calloc(count, size);
    leave_malloc();
    return result;
}

void *realloc(void *old, size_t size){
    enter_malloc();
    void *result = __libc_realloc(old, size);
    leave_malloc();
    return result;
}

void free(void *old){
    enter_malloc();
    __libc_free(old);
    leave_malloc();
}
