#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include "mythread.h"
#include "lock.h"

extern node* running_thread;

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
    sigprocmask(SIG_UNBLOCK, &__signalList, NULL);
    return;
}

void blockSignal()
{
    sigset_t __signalList;
    sigemptyset(&__signalList);
    sigaddset(&__signalList, SIGALRM);
    sigprocmask(SIG_BLOCK, &__signalList, NULL);
    return;
}

//Between these two calls the timer cannot switch threads. Calls can be nested, so count them:
//only the last resume_switching unblocks SIGALRM.
void pause_switching()
{
    blockSignal();
    running_thread->th->lockDepth++;
}

void resume_switching()
{
    thDesc *self = running_thread->th;
    if(self->lockDepth > 0 && --self->lockDepth == 0) unblockSignal();
}

void
acquire(struct spinlock *lk)
{ 
  pause_switching();
  mythread_t self = running_thread->th->tid;
  if(lk->locked && lk->tid == self){
    perror("acquiring gandlay\n");

    exit(1);
  }
  //The owner is only switched out if it sleeps or joins while holding the lock.
  //Spinning would never let it continue, so let other threads run.
  while(__atomic_exchange_n(&lk->locked, 1, __ATOMIC_ACQUIRE) != 0)
    switch_to_scheduler();

  lk->tid = self;
}



//Returns 0, or EPERM if the calling thread does not own the lock. The lock then stays as it is.
int
release(struct spinlock *lk)
{ 
  if(!(lk->locked && lk->tid == running_thread->th->tid)){
    return EPERM;
  }

  lk->tid = -1;
  __atomic_store_n(&lk->locked, 0, __ATOMIC_RELEASE);

  resume_switching();
  return 0;
}
