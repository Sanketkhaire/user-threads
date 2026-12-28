#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include "mythread.h"
#include "lock.h"



void initlock(spinlock *lk)
{
  lk->locked = 0;
  lk->tid = -1;
}

void
acquire(spinlock *lk)
{
  if(lk->locked && lk->tid == gettid()){
    perror("acquiring gandlay\n");

    exit(1);
  }

  //ACQUIRE and RELEASE keep the compiler and CPU from moving protected code out of the lock
  while(__atomic_exchange_n(&lk->locked, 1, __ATOMIC_ACQUIRE) != 0)
    ;

    lk->tid = gettid();
}



//Returns 0, or EPERM if the calling thread does not own the lock. The lock then stays as it is.
int
release(spinlock *lk)
{
  if(!(lk->locked && lk->tid == gettid())){
    return EPERM;
  }

  lk->tid = -1;
  __atomic_store_n(&lk->locked, 0, __ATOMIC_RELEASE);
  return 0;
}
