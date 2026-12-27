#define _GNU_SOURCE
#include "../../testing/test_util.h"
#include "../mythread.h"
#include "../lock.h"
#include "colors.h"

#define MODEL "many_many"

spinlock test_lock;
unsigned long c1,c2,c3,c;
volatile int done[3];

void f1(void *arg){
    unsigned long limit = 1000;
    while (limit--){
        c1++;
        thread_lock(&test_lock);
        c++;
        thread_unlock(&test_lock);
    }
    done[0] = 1;
}

void f2(void *arg){
    unsigned long limit = 1000000;
    while (limit--){
        c2++;
        thread_lock(&test_lock);
        c++;
        thread_unlock(&test_lock);
    }
    done[1] = 1;
}

void f3(void *arg){
    unsigned long limit = 1000000;
    while (limit--){
        c3++;
        thread_lock(&test_lock);
        c++;
        thread_unlock(&test_lock);
    }
    done[2] = 1;
}

int main(){
    printf(BBLUE"<=============== "MODEL" race conditions ===============>\n"NONE);
    printf(BYELLOW"\tTesting c=c1+c2+c3 for 3 threads\n"NONE);
    mythread_t t1,t2,t3;
    initlock(&test_lock);
    thread_create(&t1,NULL, f1,NULL);
    thread_create(&t2,NULL, f2,NULL);
    thread_create(&t3,NULL, f3,NULL);
    thread_join(&t1,NULL);
    thread_join(&t2,NULL);
    thread_join(&t3,NULL);

    //also wait on the flags, so that a broken join does not look like a broken lock
    check(wait_for_all(done, 3, 25), "all threads finish");
    printf(WHITE"\tvalue of c1 = %ld, c2 = %ld, c3 = %ld\n"NONE,c1,c2,c3);
    printf(WHITE"\tvalue of c = %ld\n"NONE,c);
    check(c1 == 1000 && c2 == 1000000 && c3 == 1000000, "every thread did all its work");
    check(c == c1+c2+c3, "no update is lost under the lock");
    finish();
}
