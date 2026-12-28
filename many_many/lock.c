#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include "mythread.h"
#include "lock.h"

#define SPINS 100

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

//Between these two calls the timer cannot switch the calling thread. Calls can be nested, so count them:
//only the last resume_switching unblocks SIGALRM.
//Block first: a thread that can still be switched may move to another kernel thread at any moment.
void pause_switching()
{
    blockSignal();
    current_thDesc()->lockDepth++;
}

void resume_switching()
{
    thDesc *self = current_thDesc();
    if(self->lockDepth > 0 && --self->lockDepth == 0) unblockSignal();
}

void
acquire(struct spinlock *lk)
{ 
  pause_switching();
  //this belongs to the user thread, so it stays valid if the thread moves in give_way
  mythread_t self = current_thDesc()->tid;
  if(lk->locked && lk->tid == self){
    perror("acquiring gandlay\n");
    exit(1);
  }

  //The owner is probably running on another kernel thread, so try a few times first.
  //It may also be sleeping with the lock held, so then let other threads run.
  int tries = 0;
  while(__atomic_exchange_n(&lk->locked, 1, __ATOMIC_ACQUIRE) != 0){
    if(++tries % SPINS == 0) give_way();
  }

  lk->tid = self;
}



//Returns 0, or EPERM if the calling thread does not own the lock. The lock then stays as it is.
int
release(struct spinlock *lk)
{   
  //A thread that does not own the lock could still be moved to another kernel thread during the check.
  pause_switching();
  int error = lk->locked && lk->tid == current_thDesc()->tid ? 0 : EPERM;
  if(!error){
    lk->tid = -1;
    __atomic_store_n(&lk->locked, 0, __ATOMIC_RELEASE);
    resume_switching(); //for the pause in acquire
  }
  resume_switching();
  return error;
}
