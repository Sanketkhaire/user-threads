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
#include <sys/wait.h>
#include <limits.h>
#include<limits.h>
#include <setjmp.h>
#include <time.h>
#include "mythread.h"
#include "lock.h"

th_linked_list thread_chain;
kth_linked_list kthread_chain={NULL,NULL,3};
static spinlock sl;



// extern enum threadState state;

//the kernel thread that runs this code, NULL in main. Signals must be blocked, or the caller may move to another one.
kthread *find_kthread(){
    int ktid = gettid();
    kthread *k = kthread_chain.start;
    while(k && k->kid != ktid)
        k = k->next;
    return k;
}

//a new thread starts with the signals blocked, release unblocks them
static int wrapper(){
    node *curr = thread_chain.start;
    int ktid = gettid();

    acquire(&sl);
    while(curr){
        if(curr->fD->status == RUNNING && curr->th->kid == ktid){
            break;
        }   
        curr = curr->next;
    }
    release(&sl);
    if(curr!=NULL){
        funcDesc *f =(funcDesc *)curr->fD;
        f->fPtr(f->args);
        thread_exit(NULL);
    }
	return 0;
}

void traverse(){
    printf("lll\n");
    node *n = thread_chain.start;
    while(n){
        printf("%ld is tid\n",n->th->tid);
        n=n->next;
    }
}

void add_thread_to_ll(thDesc *t, funcDesc *f){
    node *newNode = (node *)malloc(sizeof(node));
    newNode->th = t;
    newNode->fD = f;
    newNode->next = NULL;
    acquire(&sl);
    newNode->th->tid = thread_chain.count;
    (thread_chain.count)++;
    newNode->next = thread_chain.start;
    thread_chain.start=newNode;
    release(&sl);
    return;
}

void add_kthread_to_ll(kthread *k){
    if(kthread_chain.start== NULL){
        kthread_chain.start = k;
    }
    else{
        //printf("last\n");
        k->next=kthread_chain.start;
        kthread_chain.start=k;
    }
    return;
}
//Runs on the kernel thread that has to switch: saves its user thread and goes to its own scheduler.
void sig_handler2(){
    blockSignal();
    int ktid = gettid();
    node *start = thread_chain.start;
    
    while(start){
        if(start->fD->status == RUNNING && start->th->kid==ktid){
            break;
        }
        start=start->next;
    }
    if(start!=NULL){
        if(setjmp(start->th->myContext)==0)
            longjmp(find_kthread()->scheduler_context,1);
        //the thread goes on here, maybe on another kernel thread
    }
    else{
        longjmp(find_kthread()->scheduler_context,1);
    }
}

//Runs on any thread and asks one kernel thread after the other to switch.
void sig_handler(){
    ualarm(100,0); //next tick, also if the chosen kernel thread has nothing to run
    //read current only once, because on a slow computer the next tick can change it already
    kthread *next = kthread_chain.current;
    if(next!=NULL)
        next = next->next;
    if(next==NULL)
        next = kthread_chain.start;
    kthread_chain.current = next;
    tgkill(getpid(),next->kid,SIGUSR1);
    return;
}

void my_signal_handler(node *curr){
    int temp = 0;
    while(temp < curr->th->sigIndex){
        tgkill(getpid(),gettid(),curr->th->signalArr[temp]);
        temp++;
    }
    curr->th->sigIndex = 0;
    return;
}

//SIGALRM and SIGUSR1 are always blocked in here, because depth is 1.
int scheduler(void *arg){
    /*Ref:https://stackoverflow.com/questions/16826898/error-struct-sigevent-has-no-member-named-sigev-notify-thread-id*/
    /*https://linux.kernel.narkive.com/nVHaTOMT/setitimer-vs-threads-sigalrm-returned-to-which-thread-process-master-or-individual-child*/
    int ktid = gettid();
    kthread *start = find_kthread();
    //the first user thread is added just after the first kernel thread
    while(!thread_chain.start)
        sched_yield();
    ualarm(100,0);
    node *current = thread_chain.start;
    while(current){
        node *temp = current;
        current = current->next;
        if(!current) current = thread_chain.start;
        //traverse();
        if(temp->fD->status != RUNNABLE) continue;
        acquire(&sl); //and check again, another kernel thread may have taken it
        if(temp->fD->status == RUNNABLE){
            //take it before release, so that no other kernel thread can take it too
            temp->fD->status = RUNNING;
            temp->th->kid = ktid;
            start->tid = temp->th->tid;
            my_signal_handler(temp);
            release(&sl);
            start->depth = 0;
            if(setjmp(start->scheduler_context)==0)
                longjmp(temp->th->myContext,1);
            start->depth = 1;
            acquire(&sl);
            temp->th->kid = 0;
            if(temp->th->stop)
                temp->fD->status = TERMINATED;
            if(temp->fD->status != TERMINATED)
                temp->fD->status = RUNNABLE;
        }
        release(&sl);
    }
    return 0;
}

/*Ref:https://stackoverflow.com/questions/69148708/alternative-to-mangling-jmp-buf-in-c-for-a-context-switch*/
unsigned long int mangle(unsigned long int p) {
    unsigned long int ret;
    asm(" mov %1, %%rax;\n"
        " xor %%fs:0x30, %%rax;"
        " rol $0x11, %%rax;"
        " mov %%rax, %0;"
        : "=r"(ret)
        : "r"(p)
        : "%rax"
    );
    return ret;
}

void mythread_setkthreads(int no_of_kthreads){
    kthread_chain.max_kernel_threads = no_of_kthreads;
    return;
}

int thread_create(mythread_t *tt,void *attr, void *func_ptr, void *arg){
    static int kthread_no = 1;
    static int flag = 0;
    if(flag==0){
        flag=1;
        initlock(&sl);
        signal(SIGALRM,sig_handler);
        signal(SIGUSR1,sig_handler2);
    }
    acquire(&sl); //the new kernel thread also starts with the signals blocked
    if(kthread_no <= kthread_chain.max_kernel_threads){
        void *new_stack = mmap(NULL,GUARDPSIZE + DEFAULT_STACKSIZE,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_STACK,-1,0);
        if(new_stack == MAP_FAILED)
             exit(1);
        mprotect(new_stack,GUARDPSIZE,PROT_NONE);
        kthread *k = (kthread *)calloc(1,sizeof(kthread));
        k->stack = new_stack;
        k->depth = 1;
        //add it first, because the new thread looks for it. The kernel writes kid before the thread starts.
        add_kthread_to_ll(k);
        
        int id = clone(scheduler, new_stack+GUARDPSIZE+DEFAULT_STACKSIZE,CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD |CLONE_SYSVSEM|CLONE_PARENT_SETTID, NULL, &k->kid);
        if(id == -1){
            printf("|Clone Failed!|\n");
            //adding error flag here 
            exit(1);
        } 
        kthread_no++;
        //userthread creatiowhile(1){
    // //    printf("Hello in f:");
    //     sleep(2);
    // }n
    }
    release(&sl);
    void *u_stack = mmap(NULL,GUARDPSIZE + DEFAULT_STACKSIZE,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_STACK,-1,0);
    if(u_stack == MAP_FAILED) return -1;
    mprotect(u_stack,GUARDPSIZE,PROT_NONE);
    //calloc, because longjmp also reads the part of myContext that is not filled in below
    thDesc *t = (thDesc *)calloc(1,sizeof(thDesc));
    funcDesc *f = (funcDesc *)malloc(sizeof(funcDesc));
    f->fPtr = func_ptr;
    f->args = arg;
    f->stack = u_stack;
    t->myContext->__jmpbuf[6] = mangle((long int)(u_stack+GUARDPSIZE+DEFAULT_STACKSIZE-8)); //-8: alignment that x86-64 expects at the start of a function
    t->myContext->__jmpbuf[7] = mangle((long int)wrapper);
    /*
    t->sigIndex = 0;
    for(int j = 0; j < 50; j++){
        t->signalArr[j] = 0;
    }
    */
    t->pid = getpid();
    t->ppid = getppid();
    f->status = RUNNABLE;
    add_thread_to_ll(t, f);
    *tt = t->tid;
    return 0;
}

int thread_join(mythread_t *t, void **retval){  
    node *temp = thread_chain.start;
    
    acquire(&sl);
    while(temp){
        if(temp->th->tid == *t){
            break;
        }
        temp = temp->next;
    }
    release(&sl);

    if(temp){
        while(temp->fD->status != TERMINATED)
            ;
        if(retval) *retval = temp->fD->retval;
        return 0;
    }
    else{
        printf("not found!");
        return -1;
    }

}



void thread_exit(void *retval){
    
    node *temp = thread_chain.start;

    acquire(&sl);
    int ktid = gettid(); //after acquire, because until then the thread may move to another kernel thread
    while(temp){
        if(temp->fD->status == RUNNING && temp->th->kid == ktid){
            temp->fD->retval = retval;
            temp->fD->status = TERMINATED;
            break;
        }
        temp=temp->next;
    }
    release(&sl);

    if(!temp){
        //main waits for all threads and then ends the program
        temp = thread_chain.start;
        while(temp)
            temp = temp->fD->status == TERMINATED ? temp->next : thread_chain.start;
        exit(0);
    }
    blockSignal();
    longjmp(find_kthread()->scheduler_context,1); //no scheduler picks this thread again
}



int thread_kill(mythread_t *t, int sig){
    int ret = 0;
    acquire(&sl); //no thread changes its status or kernel thread meanwhile
    node *temp = thread_chain.start;

    while(temp){
        if(temp->th->tid == *t){
            break;
        }
        temp=temp->next;
    }

    if(!temp || temp->fD->status == TERMINATED) ret = -1;
    else if(sig == SIGKILL || sig == SIGCONT || sig == SIGSTOP || sig == SIGINT){
        ret = kill(getpid(),sig); //these are for the whole process
    }
    else if(temp->fD->status == RUNNING){
        if(sig != SIGTERM)
            ret = tgkill(temp->th->pid,temp->th->kid,sig);
        else if(temp->th->kid == gettid()){
            release(&sl);
            thread_exit(NULL);
        }
        else temp->th->stop = 1; //its scheduler ends it at the next switch
    }
    else if(sig == SIGTERM){
        temp->fD->status = TERMINATED;
    }
    else if(temp->th->sigIndex == 50) ret = -1;
    else temp->th->signalArr[temp->th->sigIndex++] = sig;
    release(&sl);
    return ret;
}

void thread_lock(struct spinlock *t){
    acquire(t);
}

void thread_unlock(struct spinlock *t){
    release(t);
}

//The timer signal interrupts the normal sleep functions, so continue until the time is really over.
static void sleep_for(long sec, long nsec){
    struct timespec end;
    clock_gettime(CLOCK_MONOTONIC, &end);
    end.tv_sec += sec + (end.tv_nsec + nsec) / 1000000000;
    end.tv_nsec = (end.tv_nsec + nsec) % 1000000000;
    while(clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &end, NULL) != 0)
        ;
}

unsigned int sleep(unsigned int seconds){
    sleep_for(seconds, 0);
    return 0;
}

int usleep(useconds_t usec){
    sleep_for(usec / 1000000, usec % 1000000 * 1000);
    return 0;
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

/*

//     node *n = thread_chain.start->next;
//     pid_t pid=getpid();
//     while(n){
//         if(n->th->
//         n=n->next;
//     }
//     if(sig == SIGKILL || sig == SIGTERM){
//         int m= tgkill(pid,*t,sig);
//         if(m==-1)
//             printf("Not killed!");
//     }
//     else if(sig == SIGSTOP){
//         int m= tgkill(pid,*t,sig);
//         if(m==-1)
//             printf("Not Stopped!");

//     }
//     else if(sig == SIGCONT){
//          int m= tgkill(pid,*t,sig);
//         if(m==-1)
//             printf("Not Continued!");

//     }

// }
*/

