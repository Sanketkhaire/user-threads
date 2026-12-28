
#ifndef LOCK_H
#define LOCK_H

#include "mythread.h"

typedef struct spinlock{
    unsigned int locked;
    mythread_t tid;
}spinlock;

void initlock(struct spinlock *lk);
void acquire(struct spinlock *lk);
int release(struct spinlock *lk);

#endif
