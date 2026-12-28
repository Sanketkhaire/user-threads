
#ifndef LOCK_H
#define LOCK_H

#include "mythread.h"

typedef struct spinlock{
    uint locked;
    mythread_t tid;
}spinlock;

void blockSignal();
void unblockSignal();
void pause_switching();
void resume_switching();
void initlock(struct spinlock *lk);
void acquire(struct spinlock *lk);
void release(struct spinlock *lk);

#endif
