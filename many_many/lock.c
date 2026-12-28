#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <limits.h>
#include "mythread.h"
#include "lock.h"

static int main_depth; //main has no kthread entry
// extern enum threadState{RUNNABLE,TERMINATED,RUNNING,EMBRYO};

void initlock(struct spinlock *lk)
{
  lk->locked = 0;
  lk->tid = -1;
}

void unblockSignal()
{
    sigset_t __signalList;
    sigemptyset(&__signalList);
    sigaddset(&__signalList, SIGALRM);
    sigaddset(&__signalList, SIGUSR1);
    sigprocmask(SIG_UNBLOCK, &__signalList, NULL);
    return;
}

void blockSignal()
{
    sigset_t __signalList;
    sigemptyset(&__signalList);
    sigaddset(&__signalList, SIGALRM);
    sigaddset(&__signalList, SIGUSR1);
    sigprocmask(SIG_BLOCK, &__signalList, NULL);
    return;
}

static inline uint
xchg(volatile uint *addr, uint newval)
{
  uint result;

  asm volatile("lock; xchgl %0, %1" :
               "+m" (*addr), "=a" (result) :
               "1" (newval) :
               "cc", "memory");
  return result;
}

//A thread that holds a lock stays on its kernel thread, so the kernel thread's id is the owner.
void
acquire(struct spinlock *lk)
{ 

  blockSignal();
  int ktid = gettid();
  kthread *k = find_kthread();
  if(k) k->depth++;
  else main_depth++;

  if(lk->locked && lk->tid == ktid){
    perror("acquiring gandlay\n");
    exit(1);
  }

  while(xchg(&lk->locked, 1) != 0)
    ;

  lk->tid = ktid;
}



void
release(struct spinlock *lk)
{   
  if(!(lk->locked && lk->tid == gettid())){
    perror("release gandly\n");
    return;
  }

  lk->tid = -1;
  asm volatile("movl $0, %0" : "+m" (lk->locked) : : "memory");

  kthread *k = find_kthread();
  int depth = k ? --k->depth : --main_depth;
  if(depth == 0) unblockSignal();

}
