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

//Blocks every signal except those that report an error in the running code, such as SIGSEGV.
static void block_signals(sigset_t *old)
{
    const int errors[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGTRAP, SIGSYS};
    sigset_t all;
    sigfillset(&all);
    for(unsigned int i = 0; i < sizeof(errors) / sizeof(errors[0]); i++) sigdelset(&all, errors[i]);
    sigprocmask(SIG_BLOCK, &all, old);
}

//Between these two calls neither the timer nor a signal handler can interrupt the library.
//A handler may sleep, and that would switch threads in the middle of another switch or of malloc.
//Each caller keeps the old mask itself, so calls can be nested. lockDepth counts them, for release.
//Block first: a thread that can still be switched may move to another kernel thread at any moment.
void pause_switching(sigset_t *old)
{
    block_signals(old);
    current_thDesc()->lockDepth++;
}

void resume_switching(const sigset_t *old)
{
    current_thDesc()->lockDepth--;
    sigprocmask(SIG_SETMASK, old, NULL);
}

//Handles waiting signals now, for code that may stay paused for a long time. Only the timer stays blocked.
//old is the mask from before the pause, so signals that the program itself has blocked keep waiting.
void let_signals_in(const sigset_t *old)
{
    sigset_t open = *old, paused;
    sigaddset(&open, SIGALRM);
    sigprocmask(SIG_SETMASK, &open, &paused);
    sigprocmask(SIG_SETMASK, &paused, NULL);
}

void
acquire(struct spinlock *lk)
{ 
  sigset_t old;
  pause_switching(&old);
  //this belongs to the user thread, so it stays valid if the thread moves in give_way
  thDesc *self = current_thDesc();
  if(lk->locked && lk->tid == self->tid){
    perror("acquiring gandlay\n");
    exit(1);
  }

  //The owner is probably running on another kernel thread, so try a few times first.
  //It may also be sleeping with the lock held, so then let other threads run.
  int tries = 0;
  while(__atomic_exchange_n(&lk->locked, 1, __ATOMIC_ACQUIRE) != 0){
    if(++tries % SPINS == 0){
      give_way(&old);
      let_signals_in(&old);
    }
  }

  lk->tid = self->tid;
  self->lockDepth++;
  sigaddset(&old, SIGALRM); //the timer stays blocked until release, other signals do not
  resume_switching(&old);
}



//Returns 0, or EPERM if the calling thread does not own the lock. The lock then stays as it is.
int
release(struct spinlock *lk)
{   
  sigset_t old;
  //A thread that does not own the lock could still be moved to another kernel thread during the check.
  pause_switching(&old);
  thDesc *self = current_thDesc();
  int error = lk->locked && lk->tid == self->tid ? 0 : EPERM;
  if(!error){
    lk->tid = -1;
    __atomic_store_n(&lk->locked, 0, __ATOMIC_RELEASE);
    //if only the pause in here is left, this was the last lock
    if(--self->lockDepth == 1) sigdelset(&old, SIGALRM);
  }
  resume_switching(&old);
  return error;
}
