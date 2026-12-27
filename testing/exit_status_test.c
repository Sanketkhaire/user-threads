//thread_exit() must change the status of the calling thread only. For many_many only.
//The list is built by hand and no scheduler runs, so the result does not depend on timing.
#define _GNU_SOURCE
#include "test_util.h"
#include "mythread.h"
#include "lock.h"

extern th_linked_list thread_chain;
extern spinlock sl;

int main(){
    int before[4] = {TERMINATED, RUNNING, RUNNING, TERMINATED};
    int expected[4] = {TERMINATED, TERMINATED, RUNNING, TERMINATED};
    int kid[4] = {0, gettid(), -1, 0}; //thread 1 is the caller
    int ok = 1;

    initlock(&sl);
    for(int i = 0; i < 4; i++){
        thDesc *t = calloc(1, sizeof(thDesc));
        funcDesc *f = calloc(1, sizeof(funcDesc));
        t->kid = kid[i];
        f->status = before[i];
        add_thread_to_ll(t, f);
    }
    thread_exit(NULL);
    for(node *n = thread_chain.start; n; n = n->next){
        int id = n->th->tid;
        if(n->fD->status != expected[id]){
            printf(WHITE"\tthread %d: status is %d, expected %d\n"NONE, id, n->fD->status, expected[id]);
            ok = 0;
        }
    }
    check(ok, "thread_exit() changes only the calling thread");
    finish();
}
