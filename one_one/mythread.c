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

enum threadState{RUNNABLE,TERMINATED,RUNNING,EMBRYO,WAITING};


void traverse(){
    node *n = thread_chain.start;
    while(n){
        if(!n->th)
            printf("lok\n");
        printf("%lu is tid \n",n->th->tid); 
        printf("%d is status\n",n->fD->status); 
        printf("kid is : %ld\n",n->th->kid);
        n=n->next;
    }
    return;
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
    t->tid = thread_chain.count++;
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

//finds a thread by the id that thread_create gave to the caller
static node *find_thread(mythread_t id){
    acquire(&test);
    node *n = thread_chain.start;
    while(n && n->th->kid != id){
        n = n->next;
    }
    release(&test);
    //kid is 0 while thread_create is still working on the node
    return id ? n : NULL;
}

//finds the calling thread. Uses alive and not kid, because the kernel can give the id of an ended thread to a new one.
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

    //The kernel writes the thread's id to alive before the thread starts (PARENT_SETTID).
    //When the thread has ended it sets alive to 0 and wakes thread_join (CHILD_CLEARTID).
    int kid = clone(wrapper, new_stack+size,CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD |CLONE_SYSVSEM|CLONE_PARENT_SETTID|CLONE_CHILD_CLEARTID, (void*)newNode, &t->alive, NULL, &t->alive);
    if(kid == -1){
        int error = errno;
        remove_thread_from_ll(newNode);
        free(t);
        free(f);
        free(newNode);
        munmap(new_stack,size);
        return error;
    }

    acquire(&test);
    t->kid = kid;
    release(&test);
    *tt = kid;
    return 0;
}

//Returns 0, ESRCH for an unknown thread, or EDEADLK if a thread joins itself.
int thread_join(mythread_t *t, void **retval){  
    node *target = find_thread(*t);
    if(!target) return ESRCH;

    pid_t *alive = &target->th->alive;
    pid_t id = __atomic_load_n(alive, __ATOMIC_ACQUIRE);
    if(id == gettid()) return EDEADLK;

    //FUTEX_WAIT sleeps only if alive still equals id. It can also return early, so always check again.
    while(id != 0){
        syscall(SYS_futex,alive,FUTEX_WAIT,id,NULL,NULL,0);
        id = __atomic_load_n(alive, __ATOMIC_ACQUIRE);
    }
    //the kernel wakes only one waiter, so pass it on in case several threads joined the same one
    syscall(SYS_futex,alive,FUTEX_WAKE,INT_MAX,NULL,NULL,0);

    if(retval) *retval = target->fD->retval;
    return 0;
}

//Ends only the calling thread. main has no node, so nobody can join it.
void thread_exit(void *retval){
    node *self = find_self();
    if(self){
        self->fD->retval = retval;
        __atomic_store_n(&self->fD->status, TERMINATED, __ATOMIC_RELEASE);
    }
    syscall(SYS_exit,EXIT_SUCCESS);
}

//Returns 0, ESRCH if the thread is unknown or has ended, or EINVAL for an invalid signal.
//The default action of KILL, TERM, STOP and most other signals applies to the whole process.
int thread_kill(mythread_t *t, int sig){
    node *target = find_thread(*t);
    if(!target) return ESRCH;

    //an ended thread's id may already belong to another thread
    pid_t id = __atomic_load_n(&target->th->alive, __ATOMIC_ACQUIRE);
    if(id == 0) return ESRCH;
    return tgkill(target->th->pid,id,sig) == -1 ? errno : 0;
}


void thread_lock(struct spinlock* sl){
    acquire(sl);
    return;
}

void thread_unlock(struct spinlock* sl){
    release(sl);
    return;
}
