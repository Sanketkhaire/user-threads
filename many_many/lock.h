
#ifndef LOCK_H
#define LOCK_H

#include <signal.h>
#include "mythread.h"

typedef struct spinlock{
    unsigned int locked;
    mythread_t tid;
}spinlock;

void pause_switching(sigset_t *old);
void resume_switching(const sigset_t *old);
void let_signals_in(const sigset_t *old);
void initlock(struct spinlock *lk);
void acquire(struct spinlock *lk);
int release(struct spinlock *lk);

#endif
