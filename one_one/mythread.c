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
#include "mythread.h"
#include "lock.h"

th_linked_list thread_chain;

static struct spinlock test;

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
    newNode->next = NULL;
    acquire(&test);
    newNode->th->tid = thread_chain.count;
    (thread_chain.count)++;
    
    newNode->next = thread_chain.start;
    thread_chain.start = newNode;
    release(&test);
    return;
}

int thread_create(mythread_t *tt,void *attr, void *func_ptr, void *arg){
    static int flag = 0;
    if(!flag){
        flag = 1;
        initlock(&test);
    }
    void *new_stack = mmap(NULL,GUARDPSIZE + DEFAULT_STACKSIZE,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_STACK,-1,0);
    
    if(new_stack == MAP_FAILED){
	    printf("|mmap failed!|\n");
        return -1;
    }
    mprotect(new_stack,GUARDPSIZE,PROT_NONE);
    thDesc *t = (thDesc *)calloc(1,sizeof(thDesc));
    funcDesc *f = (funcDesc *)malloc(sizeof(funcDesc));
    node *newNode = (node *)malloc(sizeof(node));
    if(!t || !f || !newNode) exit(1);
    f->fPtr = func_ptr;
    f->args = arg;
    f->stack = new_stack;
    f->status = RUNNING;

    t->pid = getpid();
    t->ppid = getppid();
    
    //The new thread uses its node at once, so add it first. The kernel writes kid before the thread starts.
    add_thread_to_ll(newNode,t, f);
    int id = clone(wrapper, new_stack+GUARDPSIZE+DEFAULT_STACKSIZE,CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD |CLONE_SYSVSEM|CLONE_PARENT_SETTID, (void*)newNode, &t->kid);
    if(id == -1){
        printf("|Clone Failed!|\n");
        //adding error flag here 
        exit(1);
    }
    
    *tt = id;
     
    
    return 0;
}

int thread_join(mythread_t *t, void **retval){  
    node *temp = thread_chain.start;
    acquire(&test);
    while(temp){
        if(temp->th->kid == *t){
            break;
        }
        temp = temp->next;
    }
    release(&test);
    if(temp){
        while(temp->fD->status != TERMINATED)
            ;
        if(retval) *retval = temp->fD->retval;
        return 0;
    }
    else{
        return -1;
    }

}

void thread_exit(void *retval){
    mythread_t tid = (unsigned long)gettid();
    node* temp = thread_chain.start;
    
    acquire(&test);
    while(temp && temp->th->kid != tid){
        temp = temp->next;
    }
    release(&test);
    if(!temp){
        //main has no node. It waits for all threads and then ends the program.
        temp = thread_chain.start;
        while(temp)
            temp = temp->fD->status == TERMINATED ? temp->next : thread_chain.start;
        exit(0);
    }
    temp->fD->retval = retval;
    temp->fD->status = TERMINATED;
    syscall(SYS_exit,EXIT_SUCCESS);
    return;
}

int thread_kill(mythread_t *t, int sig){
    node *n = thread_chain.start;
    pid_t pid=0;

    acquire(&test);
    while(n){
        if(n->th->kid == *t){
            pid = n->th->pid;
            break;
        }
        n=n->next;
    }
    release(&test);
    if(!n || n->fD->status == TERMINATED) return -1;
    if(sig == SIGKILL || sig == SIGTERM){
        int m= tgkill(pid,*t,sig);
        if(m==-1)
            printf("Not killed!");
    }
    else if(sig == SIGSTOP){
        int m= tgkill(pid,*t,sig);
        if(m==-1)
            printf("Not Stopped!");

    }
    else if(sig == SIGCONT){
        int m= tgkill(pid,*t,sig);
        if(m==-1)
            printf("Not Continued!");

    }
    else return tgkill(pid,*t,sig);
    return 0;
}


void thread_lock(struct spinlock* sl){
    acquire(sl);
    return;
}

void thread_unlock(struct spinlock* sl){
    release(sl);
    return;
}

//The C library's malloc does not know about our threads, so let only one thread in at a time.
extern void *__libc_malloc(size_t);
extern void *__libc_calloc(size_t, size_t);
extern void *__libc_realloc(void *, size_t);
extern void __libc_free(void *);
static spinlock malloc_lock = {0, -1};

void *malloc(size_t size){
    acquire(&malloc_lock);
    void *p = __libc_malloc(size);
    release(&malloc_lock);
    return p;
}

void *calloc(size_t n, size_t size){
    acquire(&malloc_lock);
    void *p = __libc_calloc(n, size);
    release(&malloc_lock);
    return p;
}

void *realloc(void *old, size_t size){
    acquire(&malloc_lock);
    void *p = __libc_realloc(old, size);
    release(&malloc_lock);
    return p;
}

void free(void *p){
    acquire(&malloc_lock);
    __libc_free(p);
    release(&malloc_lock);
}
