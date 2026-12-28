//Threads may call malloc, calloc, realloc and free at any time, and printf while they hold one shared lock.
#define _GNU_SOURCE
#include <string.h>
#include "test_util.h"
#include "mythread.h"
#include "lock.h"

#define THREADS 6
#define ROUNDS 20000
volatile int damaged;
spinlock print_lock;
FILE *out;

int all_equal(unsigned char *p, int n, int value){
    for(int i = 0; i < n; i++){
        if(p[i] != value) return 0;
    }
    return 1;
}

void use_memory(void *arg){
    int id = (long)arg + 1;
    for(int i = 0; i < ROUNDS; i++){
        int size = 16 + (i * 37 + id * 101) % 3000;
        //volatile, so that the compiler does not remove the calls
        unsigned char *volatile a = malloc(size);
        unsigned char *volatile b = calloc(1, size);
        memset(a, id, size);
        if(!all_equal(b, size, 0)) damaged = 1;
        a = realloc(a, size * 2);
        if(!all_equal(a, size, id)) damaged = 1;
        free(a);
        free(b);
        if(i % 100 == 0){
            thread_lock(&print_lock);
            fprintf(out, "thread %d round %d %f\n", id, i, i / 3.0);
            thread_unlock(&print_lock);
        }
    }
}

int main(){
    mythread_t threads[THREADS];
    int errors = 0, lines = 0, id, round;
    double value;
    initlock(&print_lock);
    out = tmpfile();
    for(long i = 0; i < THREADS; i++) errors += thread_create(&threads[i], NULL, use_memory, (void *)i) != 0;
    for(int i = 0; i < THREADS; i++) errors += thread_join(&threads[i], NULL) != 0;
    check(errors == 0, "all threads finished");
    check(!damaged, "no thread changed another thread's memory");
    rewind(out);
    while(fscanf(out, "thread %d round %d %lf\n", &id, &round, &value) == 3) lines++;
    check(lines == THREADS * ROUNDS / 100, "every printed line is complete");
    finish();
}
