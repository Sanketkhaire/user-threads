#define _GNU_SOURCE
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <errno.h>
#include <limits.h>
#include <time.h>
#include <poll.h>
#include <linux/futex.h>
#include <ucontext.h>
#include "mythread.h"
#include "lock.h"

#define TIME_SLICE 200000   //nanoseconds
#define IDLE_TIME 1000000   //nanoseconds

//user threads, in creation order
th_linked_list thread_chain;
//kernel threads that run them. main is not in this list.
kth_linked_list kthread_chain = {NULL, 0, DEFAULT_KTHREADS};

//protects both lists, and the status, stop and signalArr fields of every thread
static spinlock lock = {0, -1};

static thDesc main_th = {.tid = 1};
static node *last_taken;    //where take_next continues
static int unfinished;      //user threads that have not ended

void traverse(){
    node *n = thread_chain.start;
    while(n){
        printf("%lu is tid status : %d\n",n->th->tid,n->fD->status);
        n=n->next;
    }
}

static double now(){
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static void futex_wait(int *address, int value){
    syscall(SYS_futex, address, FUTEX_WAIT, value, NULL, NULL, 0);
}

static void futex_wake(int *address){
    syscall(SYS_futex, address, FUTEX_WAKE, INT_MAX, NULL, NULL, 0);
}

//For a system call that has just failed. All threads share errno, so another thread may have set it to 0 meanwhile.
static int last_error(){
    int error = errno;
    return error ? error : EAGAIN;
}

//Finds the kernel thread that is running this code, or NULL in main.
//A thread-local variable cannot be used, because all threads made by our clone call share main's.
//Only valid while SIGALRM is blocked and until the next switch, because user threads move.
static kthread *my_kthread(){
    pid_t kid = gettid();
    kthread *k = __atomic_load_n(&kthread_chain.start, __ATOMIC_ACQUIRE);
    while(k && k->kid != kid){
        k = k->next;
    }
    return k;
}

//Lock owner id and lockDepth of the caller, which is main, a user thread or a scheduler.
thDesc *current_thDesc(){
    kthread *me = my_kthread();
    if(!me) return &main_th;
    return me->current ? me->current->th : &me->self;
}

//NULL in main
static node *current_node(){
    sigset_t mask;
    pause_switching(&mask);
    kthread *me = my_kthread();
    node *self = me ? me->current : NULL;
    resume_switching(&mask);
    return self;
}

//Takes the first queued signal that mask does not block, or returns 0.
static int take_signal(thDesc *t, const sigset_t *mask){
    int sig = 0;
    if(__atomic_load_n(&t->sigIndex, __ATOMIC_ACQUIRE) == 0) return 0;
    acquire(&lock);
    for(int i = 0; i < t->sigIndex && !sig; i++){
        if(sigismember(mask, t->signalArr[i]) == 1) continue;
        sig = t->signalArr[i];
        t->sigIndex--;
        memmove(t->signalArr + i, t->signalArr + i + 1, (t->sigIndex - i) * sizeof(int));
    }
    release(&lock);
    return sig;
}

//Sends the signals that thread_kill queued while this thread was not running.
//mask is the thread's own signal mask. Signals that it blocks stay in the queue.
//A handler may switch threads or queue more signals, so take one signal at a time.
static void deliver_signals(node *self, const sigset_t *mask){
    int sig;
    while((sig = take_signal(self->th, mask)) != 0){
        tgkill(getpid(), gettid(), sig);
        let_signals_in(mask); //the handler runs here
    }
}

//Gives up the kernel thread and returns when a scheduler picks this thread again, maybe on another kernel thread.
//mask is the thread's own signal mask. Switching must be paused. The status stays RUNNING until the scheduler
//has saved the thread, so that no other kernel thread can take it too early.
static void switch_to_scheduler(int nextStatus, const sigset_t *mask){
    kthread *me = my_kthread();
    node *self = me->current;
    self->th->nextStatus = nextStatus;
    swapcontext(&self->th->myContext, &me->scheduler_context);
    //me may now be the wrong kernel thread, so do not use it here
    deliver_signals(self, mask);
}

//used while waiting for a busy lock, with switching paused
void give_way(const sigset_t *mask){
    kthread *me = my_kthread();
    if(me && me->current) switch_to_scheduler(RUNNABLE, mask);
    else sched_yield();
}

//Runs on the kernel thread whose timer fired.
//The kernel blocks all signals meanwhile (sa_mask), and restores the thread's registers and signal mask
//when this returns. lockDepth keeps the timer blocked when release is called in here or in a queued signal's handler.
static void sig_handler(int sig, siginfo_t *info, void *context){
    (void)sig;
    (void)info;
    kthread *me = my_kthread();
    if(!me || !me->current) return;
    int saved = errno;
    node *self = me->current;
    self->th->lockDepth++;
    switch_to_scheduler(RUNNABLE, &((ucontext_t *)context)->uc_sigmask);
    self->th->lockDepth--;
    errno = saved;
}

//first function of every user thread. The thread starts paused.
static void wrapper(){
    node *self = my_kthread()->current;
    deliver_signals(self, &self->th->startMask);
    resume_switching(&self->th->startMask);
    self->fD->fPtr(self->fD->args);
    thread_exit(NULL);
}

static int get_status(node *n){
    return __atomic_load_n(&n->fD->status, __ATOMIC_ACQUIRE);
}

//The caller holds the lock, and the thread is not running.
static void end_thread(node *n){
    //if the thread was waiting in thread_join, its target can be joined again
    if(n->th->waitFor) n->th->waitFor->th->joined = 0;
    __atomic_store_n(&n->fD->status, TERMINATED, __ATOMIC_RELEASE);
    __atomic_sub_fetch(&unfinished, 1, __ATOMIC_RELEASE);
    futex_wake(&n->fD->status);
    futex_wake(&unfinished);
}

static int is_ready(node *n, double time){
    int status = n->fD->status;
    if(status == RUNNABLE) return 1;
    if(status != WAITING) return 0;
    if(n->th->wakeTime) return time >= n->th->wakeTime;
    return get_status(n->th->waitFor) == TERMINATED;
}

//Round robin over all user threads, shared by all kernel threads.
//Checking a thread and marking it RUNNING is one locked step, so two kernel threads cannot take the same one.
static node *take_next(kthread *me){
    node *next = NULL;
    acquire(&lock);
    if(thread_chain.start){
        double time = now();
        node *first = last_taken && last_taken->next ? last_taken->next : thread_chain.start;
        node *n = first;
        do{
            if(is_ready(n, time)) next = n;
            n = n->next ? n->next : thread_chain.start;
        }while(!next && n != first);
    }
    if(next){
        next->fD->status = RUNNING;
        next->th->kid = me->kid;
        last_taken = next;
    }
    release(&lock);
    return next;
}

//The thread is saved now, so other kernel threads may take it.
static void finish_turn(node *n){
    acquire(&lock);
    n->th->kid = 0;
    if(n->th->stop || n->th->nextStatus == TERMINATED) end_thread(n);
    else __atomic_store_n(&n->fD->status, n->th->nextStatus, __ATOMIC_RELEASE);
    release(&lock);
}

//One of these runs on every kernel thread and is always paused.
static int scheduler(void *arg){
    kthread *me = (kthread *)arg;
    //wait until new_kthread has set up the timer
    acquire(&lock);
    release(&lock);
    if(me->timer == -1) syscall(SYS_exit, 0);

    struct itimerspec slice = {{0, 0}, {0, TIME_SLICE}};
    struct timespec idle = {0, IDLE_TIME};
    while(1){
        node *next = take_next(me);
        if(!next){
            //signals such as Ctrl-C are let in only during this call
            ppoll(NULL, 0, &idle, &me->idleMask);
            continue;
        }
        me->current = next;
        syscall(SYS_timer_settime, me->timer, 0, &slice, NULL);
        swapcontext(&me->scheduler_context, &next->th->myContext);
        me->current = NULL;
        finish_turn(next);
    }
    return 0;
}

//Returns NULL on failure. The lowest page is protected: the stack grows down, so an overflow runs into it and faults.
static char *new_stack(){
    size_t size = GUARDPSIZE + DEFAULT_STACKSIZE;
    char *stack = mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_STACK,-1,0);
    if(stack == MAP_FAILED) return NULL;
    if(mprotect(stack,GUARDPSIZE,PROT_NONE) == -1){
        munmap(stack,size);
        return NULL;
    }
    return stack;
}

static void free_stack(char *stack){
    if(stack) munmap(stack,GUARDPSIZE + DEFAULT_STACKSIZE);
}

//Returns a list entry with a stack for a new kernel thread, or NULL. The caller holds the lock.
//my_kthread reads the list without the lock, so entries are never removed. One whose kernel thread
//did not start or has ended is used again.
static kthread *new_kthread_entry(){
    static int made;
    kthread *k = kthread_chain.start;
    while(k && __atomic_load_n(&k->kid, __ATOMIC_ACQUIRE) != 0) k = k->next;
    if(k) return k;

    char *stack = new_stack();
    k = (kthread *)calloc(1,sizeof(kthread));
    if(!stack || !k){
        free_stack(stack);
        free(k);
        return NULL;
    }
    k->stack = stack;
    k->self.tid = ULONG_MAX - 1 - made++; //ULONG_MAX means that a lock has no owner
    k->self.lockDepth = 1; //never let release unblock SIGALRM in the scheduler
    k->next = kthread_chain.start;
    __atomic_store_n(&kthread_chain.start, k, __ATOMIC_RELEASE);
    return k;
}

//Starts one kernel thread. mask is the caller's own signal mask. Returns 0 or an error number.
//The caller holds the lock and has paused switching, so the new thread starts with all signals blocked too.
static int new_kthread(const sigset_t *mask){
    kthread *k = new_kthread_entry();
    if(!k) return ENOMEM;
    k->timer = -1;
    k->idleMask = *mask;
    sigaddset(&k->idleMask, SIGALRM);

    //The entry must be complete and listed before clone, because the new thread looks for it at once.
    char *stack = k->stack;
    int kid = clone(scheduler, stack+GUARDPSIZE+DEFAULT_STACKSIZE,CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD |CLONE_SYSVSEM|CLONE_PARENT_SETTID|CLONE_CHILD_CLEARTID, k, &k->kid, NULL, &k->kid);
    if(kid == -1) return last_error();

    struct sigevent event = {0};
    event.sigev_notify = SIGEV_THREAD_ID;
    event.sigev_signo = SIGALRM;
    event._sigev_un._tid = kid;
    int timer;
    //without a timer the kernel thread ends again
    if(syscall(SYS_timer_create, CLOCK_MONOTONIC, &event, &timer) == -1) return last_error();
    k->timer = timer;
    kthread_chain.count++;
    return 0;
}

//Runs in every thread_create and starts one kernel thread, until there are max_kernel_threads.
//If that fails, the kernel threads that already exist do the work. The caller holds the lock.
static int add_kthread(const sigset_t *mask){
    if(kthread_chain.count >= kthread_chain.max_kernel_threads) return 0;
    if(kthread_chain.count == 0){
        struct sigaction action = {0};
        action.sa_sigaction = sig_handler;
        action.sa_flags = SA_RESTART | SA_SIGINFO;
        sigfillset(&action.sa_mask);
        sigaction(SIGALRM, &action, NULL);
    }
    int error = new_kthread(mask);
    return kthread_chain.count > 0 ? 0 : error;
}

//Sets the number of kernel threads. Returns 0, EINVAL for a bad number, or EBUSY after the first thread_create.
int mythread_setkthreads(int no_of_kthreads){
    if(no_of_kthreads < 1 || no_of_kthreads > MAX_KTHREADS) return EINVAL;
    int error = 0;
    acquire(&lock);
    if(kthread_chain.count > 0) error = EBUSY;
    else kthread_chain.max_kernel_threads = no_of_kthreads;
    release(&lock);
    return error;
}

static int prepare_context(ucontext_t *context, char *stack){
    if(getcontext(context) == -1) return -1;
    context->uc_stack.ss_sp = stack + GUARDPSIZE;
    context->uc_stack.ss_size = DEFAULT_STACKSIZE;
    context->uc_link = NULL;
    makecontext(context, wrapper, 0);
    return 0;
}

//Returns NULL on failure. The caller has paused switching, so all signals are blocked in the saved context too.
static node *new_node(void *func_ptr, void *arg, const sigset_t *mask){
    char *stack = new_stack();
    thDesc *t = (thDesc *)calloc(1,sizeof(thDesc));
    funcDesc *f = (funcDesc *)calloc(1,sizeof(funcDesc));
    node *newNode = (node *)calloc(1,sizeof(node));
    if(!stack || !t || !f || !newNode || prepare_context(&t->myContext, stack) == -1){
        free_stack(stack);
        free(t);
        free(f);
        free(newNode);
        return NULL;
    }
    f->fPtr = func_ptr;
    f->args = arg;
    f->stack = stack;
    f->status = RUNNABLE;
    t->lockDepth = 1; //it starts paused
    t->startMask = *mask;
    sigdelset(&t->startMask, SIGALRM);
    newNode->th = t;
    newNode->fD = f;
    return newNode;
}

//the caller holds the lock
static void add_thread_to_ll(node *newNode){
    newNode->th->tid = 2 + thread_chain.count++; //1 is main
    if(thread_chain.end) thread_chain.end->next = newNode;
    else thread_chain.start = newNode;
    thread_chain.end = newNode;
    __atomic_add_fetch(&unfinished, 1, __ATOMIC_RELEASE);
}

//The caller holds the lock. After it is released, only the thread itself or its joiner may use the node.
static node *find_thread(mythread_t id){
    node *n = thread_chain.start;
    while(n && n->th->tid != id){
        n = n->next;
    }
    return n;
}

//The caller holds the lock. The thread has ended, and its scheduler has left its stack.
static void remove_thread_from_ll(node *old){
    node *previous = NULL;
    if(thread_chain.start == old) thread_chain.start = old->next;
    else{
        previous = thread_chain.start;
        while(previous->next != old) previous = previous->next;
        previous->next = old->next;
    }
    if(thread_chain.end == old) thread_chain.end = previous;
    if(last_taken == old) last_taken = previous;
}

static void free_node(node *old){
    free_stack(old->fD->stack);
    free(old->th);
    free(old->fD);
    free(old);
}

//Returns 0, or an error number such as ENOMEM or EAGAIN.
int thread_create(mythread_t *tt,void *attr, void *func_ptr, void *arg){
    (void)attr;
    sigset_t mask;
    pause_switching(&mask);
    acquire(&lock);
    int error = add_kthread(&mask);
    if(!error){
        node *newNode = new_node(func_ptr, arg, &mask);
        if(newNode){
            add_thread_to_ll(newNode);
            *tt = newNode->th->tid;
        }
        else error = ENOMEM;
    }
    release(&lock);
    resume_switching(&mask);
    return error;
}

//Waits for the thread, passes back its return value and frees its memory, so each thread can be joined once.
//Returns 0, ESRCH for an unknown or already joined thread, EINVAL if another thread is joining it,
//or EDEADLK if a thread joins itself.
int thread_join(mythread_t *t, void **retval){  
    int error = 0, status;
    node *self = current_node();
    sigset_t mask;
    pause_switching(&mask);
    acquire(&lock);
    node *target = find_thread(*t);
    if(!target) error = ESRCH;
    else if(target == self) error = EDEADLK;
    else if(target->th->joined) error = EINVAL;
    else{
        target->th->joined = 1; //nobody else will free it now
        if(self) self->th->waitFor = target;
    }
    release(&lock);

    if(!error){
        while((status = get_status(target)) != TERMINATED){
            if(self){
                self->th->waitFor = target;
                switch_to_scheduler(WAITING, &mask);
            }
            //main has no scheduler, so the kernel puts it to sleep. Signals such as Ctrl-C must still work.
            else{
                resume_switching(&mask);
                futex_wait(&target->fD->status, status);
                pause_switching(&mask);
            }
        }
        if(retval) *retval = target->fD->retval;
        acquire(&lock);
        //Not earlier: if TERM ends this thread while it waits for the lock, end_thread needs waitFor.
        if(self) self->th->waitFor = NULL;
        remove_thread_from_ll(target);
        release(&lock);
        free_node(target);
    }
    resume_switching(&mask);
    return error;
}

//Ends the calling thread and never returns. If main calls it, the program ends after the last thread.
void thread_exit(void *retval){
    node *self = current_node();
    if(!self){
        int left;
        while((left = __atomic_load_n(&unfinished, __ATOMIC_ACQUIRE)) != 0) futex_wait(&unfinished, left);
        exit(0);
    }
    sigset_t mask;
    pause_switching(&mask);
    self->fD->retval = retval;
    switch_to_scheduler(TERMINATED, &mask);
}

//Returns 0, ESRCH if the thread is unknown or has ended, EINVAL for an invalid signal,
//or EAGAIN if too many signals are already waiting for the thread.
//TERM ends only the target thread. If it is running on another kernel thread, it ends at its next switch.
//KILL, STOP, CONT and INT go to the whole process at once.
//Other signals are sent when the target thread runs next.
int thread_kill(mythread_t *t, int sig){
    if(sig < 0 || sig > SIGRTMAX) return EINVAL;
    int error = 0, whole_process = 0;
    node *self = current_node();
    if(self && self->th->tid == *t){
        if(sig == SIGTERM) thread_exit(NULL);
        sigset_t mask;
        pause_switching(&mask); //stay on this kernel thread
        if(tgkill(getpid(), gettid(), sig) == -1) error = last_error();
        resume_switching(&mask); //the handler runs here
        return error;
    }

    acquire(&lock);
    node *target = find_thread(*t);
    int status = target ? target->fD->status : TERMINATED;
    thDesc *th = target ? target->th : NULL;
    if(status == TERMINATED) error = ESRCH;
    else if(sig == SIGTERM){
        if(status == RUNNING) th->stop = 1;
        else end_thread(target);
    }
    else if(sig == SIGKILL || sig == SIGSTOP || sig == SIGCONT || sig == SIGINT) whole_process = 1;
    else if(sig != 0){
        if(th->sigIndex == MAX_SIGNALS) error = EAGAIN;
        else{
            th->signalArr[th->sigIndex] = sig;
            __atomic_add_fetch(&th->sigIndex, 1, __ATOMIC_RELEASE);
        }
    }
    release(&lock);
    //not while holding the lock, because a signal handler may run right here
    if(whole_process && kill(getpid(), sig) == -1) error = last_error();
    return error;
}

void thread_lock(struct spinlock *sl){
    acquire(sl);
}

//Returns 0, or EPERM if the calling thread does not own the lock. The lock then stays as it is.
int thread_unlock(struct spinlock *sl){
    return release(sl);
}

//The timer would interrupt the normal sleep functions, and they would stop the whole kernel thread.
//These versions replace them: only the calling thread waits, always for the full time.
int nanosleep(const struct timespec *req, struct timespec *rem){
    node *self = current_node();
    if(!self) return syscall(SYS_nanosleep, req, rem);
    if(req->tv_sec < 0 || req->tv_nsec < 0 || req->tv_nsec > 999999999){
        errno = EINVAL;
        return -1;
    }
    double end = now() + req->tv_sec + req->tv_nsec / 1e9;
    sigset_t mask;
    pause_switching(&mask);
    do{
        self->th->wakeTime = end;
        switch_to_scheduler(WAITING, &mask);
    }while(now() < end);
    self->th->wakeTime = 0;
    resume_switching(&mask);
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

//The C library does not know about our threads, so its malloc does not protect itself against them.
//These versions replace it: they let in one thread at a time and call the original functions.
extern void *__libc_malloc(size_t size);
extern void *__libc_calloc(size_t count, size_t size);
extern void *__libc_realloc(void *old, size_t size);
extern void __libc_free(void *old);

static int malloc_busy;

static void enter_malloc(sigset_t *mask){
    pause_switching(mask);
    while(__atomic_exchange_n(&malloc_busy, 1, __ATOMIC_ACQUIRE) != 0) sched_yield();
}

static void leave_malloc(const sigset_t *mask){
    __atomic_store_n(&malloc_busy, 0, __ATOMIC_RELEASE);
    resume_switching(mask);
}

void *malloc(size_t size){
    sigset_t mask;
    enter_malloc(&mask);
    void *result = __libc_malloc(size);
    leave_malloc(&mask);
    return result;
}

void *calloc(size_t count, size_t size){
    sigset_t mask;
    enter_malloc(&mask);
    void *result = __libc_calloc(count, size);
    leave_malloc(&mask);
    return result;
}

void *realloc(void *old, size_t size){
    sigset_t mask;
    enter_malloc(&mask);
    void *result = __libc_realloc(old, size);
    leave_malloc(&mask);
    return result;
}

void free(void *old){
    sigset_t mask;
    enter_malloc(&mask);
    __libc_free(old);
    leave_malloc(&mask);
}
